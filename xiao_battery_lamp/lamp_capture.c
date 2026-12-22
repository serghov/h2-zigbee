#include "app/framework/include/af.h"
#include "lamp_capture.h"
#include "lamp_hw.h"

#define STORE_BYTES        (20 + 4200 * 6 + 64)     // one recording of 10 s at 416 Hz
#define HEADER_BYTES       20
#define MAX_MARKS          64
#define READ_PERIOD_MS     100
#define SNAPSHOT_TAIL_MS   500
#define SNAPSHOT_MAX_SAMPLES 800                    // what the sensor's buffer holds, plus the tail
#define DATA_CHUNK         48

enum { IDLE = 0, RECORDING = 1, SNAPSHOT_TAIL = 2 };

static uint8_t store[STORE_BYTES];
static uint16_t store_len;         // bytes of finished records
static uint16_t read_pos;
static uint8_t state;
static bool snapshots_on;
static bool window_on;

// The latest samples, whoever fetched them from the sensor (a recording, a snapshot, or the
// window itself).
static int16_t ring[LAMP_CAPTURE_WINDOW * 3];
static uint16_t ring_head, ring_count;

static void ring_feed(const int16_t *samples, int n)
{
  for (int i = 0; i < n; i++) {
    memcpy(&ring[ring_head * 3], &samples[i * 3], 6);
    ring_head = (uint16_t)((ring_head + 1) % LAMP_CAPTURE_WINDOW);
    if (ring_count < LAMP_CAPTURE_WINDOW) ring_count++;
  }
}

static bool fifo_wanted(void) { return snapshots_on || window_on; }

// The record being written starts at store_len.
static uint16_t rec_samples, rec_max_samples;
static uint8_t rec_kind, rec_flags;
static uint32_t rec_end_ms;
static struct { uint16_t index; uint8_t source; uint8_t kind; } marks[MAX_MARKS];
static uint8_t mark_count;
static bool rate_changed;

static sl_zigbee_af_event_t capture_event;

static uint16_t crc16(const uint8_t *data, uint16_t len)
{
  uint16_t crc = 0xFFFF;
  for (uint16_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t b = 0; b < 8; b++) {
      crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
    }
  }
  return crc;
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

// Make room for a record of the given size by dropping the oldest records.
static bool make_room(uint16_t bytes)
{
  if (bytes > STORE_BYTES) return false;
  while (store_len + bytes > STORE_BYTES && store_len >= HEADER_BYTES) {
    uint16_t first = rd16(&store[16]);
    if (first < HEADER_BYTES || first > store_len) {          // should not happen: start afresh
      store_len = 0;
      break;
    }
    memmove(store, store + first, store_len - first);
    store_len = (uint16_t)(store_len - first);
  }
  read_pos = 0;
  return store_len + bytes <= STORE_BYTES;
}

static int16_t *rec_sample_ptr(uint16_t index)
{
  return (int16_t *)(void *)&store[store_len + HEADER_BYTES + (uint32_t)index * 6];
}

static void rec_begin(uint8_t kind, uint16_t max_samples)
{
  rec_kind = kind;
  rec_flags = 0;
  rec_samples = 0;
  rec_max_samples = max_samples;
  mark_count = 0;
}

// Take what the sensor's buffer holds into the record. False if the sensor did not answer.
static bool rec_pull(void)
{
  int room = (int)rec_max_samples - (int)rec_samples;
  if (room <= 0) {
    rec_flags |= 1;
    return true;
  }
  // The store is byte-aligned; samples go through a small aligned buffer.
  int16_t buf[3 * 40];
  for (;;) {
    int want = room < 40 ? room : 40;
    int n = lamp_hw_fifo_read(buf, want);
    if (n < 0) return false;
    memcpy(rec_sample_ptr(rec_samples), buf, (size_t)n * 6);
    ring_feed(buf, n);
    rec_samples = (uint16_t)(rec_samples + n);
    room -= n;
    if (n < want || room <= 0) break;
  }
  return true;
}

static void rec_finish(void)
{
  uint8_t *h = &store[store_len];
  uint16_t bytes = (uint16_t)(HEADER_BYTES + rec_samples * 6u + mark_count * 4u);
  uint8_t *m = h + HEADER_BYTES + rec_samples * 6u;
  for (uint8_t i = 0; i < mark_count; i++) {
    wr16(&m[4 * i], marks[i].index);
    m[4 * i + 2] = marks[i].source;
    m[4 * i + 3] = marks[i].kind;
  }
  uint32_t uptime = halCommonGetInt32uMillisecondTick() / 1000u;
  uint16_t check = lamp_app_tap_check_ms() / 10u;
  h[0] = 'T'; h[1] = 'P'; h[2] = 1; h[3] = rec_kind;
  wr16(&h[4], lamp_hw_tap_rate_hz(lamp_app_tap_rate()));
  wr16(&h[6], rec_samples);
  h[8] = mark_count;
  h[9] = lamp_app_tap_threshold();
  h[10] = check > 255 ? 255 : (uint8_t)check;
  h[11] = rec_flags;
  h[12] = (uint8_t)uptime; h[13] = (uint8_t)(uptime >> 8); h[14] = (uint8_t)(uptime >> 16); h[15] = (uint8_t)(uptime >> 24);
  wr16(&h[16], bytes);
  wr16(&h[18], 0);
  store_len = (uint16_t)(store_len + bytes);
  read_pos = 0;
  state = IDLE;
  sl_zigbee_app_debug_println("capture: %s record, %u samples, %u marks, store %u bytes",
                              rec_kind ? "snapshot" : "requested", rec_samples, mark_count, store_len);
}

static void stop_recording(void)
{
  sl_zigbee_af_event_set_inactive(&capture_event);
  (void)rec_pull();
  rec_finish();
  if (rate_changed) {
    rate_changed = false;
    (void)lamp_app_tap_rate_for_recording(false, 0);          // also restarts the buffer if snapshots are on
  } else if (!fifo_wanted()) {
    lamp_hw_fifo_stop();
  } else {
    (void)lamp_hw_fifo_start();              // in case the sensor was set up again during the record
  }
}

static void capture_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  if (state == IDLE) return;
  bool ok = rec_pull();
  bool full = rec_samples >= rec_max_samples;
  if (!ok || full || (int32_t)(halCommonGetInt32uMillisecondTick() - rec_end_ms) >= 0) {
    if (full) rec_flags |= 1;
    stop_recording();
    return;
  }
  sl_zigbee_af_event_set_delay_ms(event, READ_PERIOD_MS);
}

static bool start_recording(uint8_t seconds, uint8_t rate_plus1)
{
  if (state != IDLE || seconds < 1 || seconds > 120 || rate_plus1 > 4 || !lamp_app_tap_running()) {
    return false;
  }
  store_len = 0;                                              // a requested recording gets the whole store
  read_pos = 0;
  if (rate_plus1 != 0 && (uint8_t)(rate_plus1 - 1) != lamp_app_tap_rate()) {
    if (!lamp_app_tap_rate_for_recording(true, (uint8_t)(rate_plus1 - 1))) return false;
    rate_changed = true;
  }
  if (!lamp_hw_fifo_start()) {
    if (rate_changed) { rate_changed = false; (void)lamp_app_tap_rate_for_recording(false, 0); }
    return false;
  }
  rec_begin(0, (STORE_BYTES - HEADER_BYTES - MAX_MARKS * 4) / 6);
  rec_end_ms = halCommonGetInt32uMillisecondTick() + 1000u * seconds;
  state = RECORDING;
  sl_zigbee_af_event_set_delay_ms(&capture_event, READ_PERIOD_MS);
  return true;
}

static void mark_add(uint8_t kind, uint8_t source)
{
  if (mark_count < MAX_MARKS) {
    marks[mark_count].index = rec_samples;
    marks[mark_count].source = source;
    marks[mark_count].kind = kind;
    mark_count++;
  }
}

void lamp_capture_event(uint8_t kind, uint8_t source, bool trigger)
{
  if (state != IDLE) {
    // A recording or a snapshot's tail is running: note where this happened. The sensor's
    // flags are read every check interval, so a mark is late by up to that long.
    (void)rec_pull();
    mark_add(kind, source);
    return;
  }
  if (!trigger || !snapshots_on || !lamp_app_tap_running()) return;
  // Snapshot: the sensor's buffer holds what led up to this event. Take it, mark its end, and
  // keep recording a short tail.
  if (!make_room(HEADER_BYTES + SNAPSHOT_MAX_SAMPLES * 6 + MAX_MARKS * 4)) return;
  rec_begin(1, SNAPSHOT_MAX_SAMPLES);
  if (!rec_pull()) return;
  mark_count = 0;
  mark_add(kind, source);
  rec_end_ms = halCommonGetInt32uMillisecondTick() + SNAPSHOT_TAIL_MS;
  state = SNAPSHOT_TAIL;
  sl_zigbee_af_event_set_delay_ms(&capture_event, READ_PERIOD_MS);
}

bool lamp_capture_recording(void)
{
  return state != IDLE;
}

void lamp_capture_sensor_changed(void)
{
  // The sensor was set up again (its buffer keeps running, but the rate may have changed) or
  // switched off. Keep the buffer running if snapshots want it.
  ring_count = 0;
  if (state == IDLE && fifo_wanted() && lamp_app_tap_running()) {
    (void)lamp_hw_fifo_start();
  }
}

void lamp_capture_window_enable(bool on)
{
  if (on == window_on) return;
  window_on = on;
  ring_count = 0;
  if (state != IDLE) return;                // a record is running: its end sorts the buffer out
  if (fifo_wanted() && lamp_app_tap_running()) {
    if (on && !snapshots_on) (void)lamp_hw_fifo_start();
  } else {
    lamp_hw_fifo_stop();
  }
}

int lamp_capture_window_take(void)
{
  if (!window_on) return 0;
  if (state != IDLE) {
    (void)rec_pull();                       // the record takes the samples, the window sees them too
  } else {
    int16_t buf[3 * 40];
    int got = 0;
    for (int guard = 0; guard < 40; guard++) {              // at most what the sensor can hold
      int n = lamp_hw_fifo_read(buf, 40);
      if (n <= 0) break;
      ring_feed(buf, n);
      got += n;
      if (n < 40) break;
    }
    if (got == 0) {
      // Nothing new: the buffer is not running (the sensor was set up again, or does not
      // answer). Old samples say nothing about this jolt. Start it for the next one.
      ring_count = 0;
      if (lamp_app_tap_running()) (void)lamp_hw_fifo_start();
    }
  }
  return ring_count;
}

int lamp_capture_window_sample(int index, int axis)
{
  if (index < 0 || index >= ring_count || axis < 0 || axis > 2) return 0;
  uint16_t pos = (uint16_t)((ring_head + LAMP_CAPTURE_WINDOW - ring_count + index) % LAMP_CAPTURE_WINDOW);
  return (int)ring[pos * 3 + axis] * 61 / 1000;             // 0.061 mg per count at +-2 g
}

void lamp_capture_init(void)
{
  sl_zigbee_af_event_init(&capture_event, capture_event_handler);
}

bool lamp_capture_attr_get(uint16_t attr_id, uint32_t *value)
{
  switch (attr_id) {
    case LAMP_CAPTURE_ATTR_CONTROL:
      *value = ((uint32_t)state << 24) | ((uint32_t)(snapshots_on ? 1 : 0) << 16) | store_len;
      return true;
    case LAMP_CAPTURE_ATTR_INFO:
      *value = ((uint32_t)crc16(store, store_len) << 16) | store_len;
      return true;
    case LAMP_CAPTURE_ATTR_UPTIME:
      *value = halCommonGetInt32uMillisecondTick() / 1000u;
      return true;
    default:
      return false;
  }
}

bool lamp_capture_attr_set(uint16_t attr_id, uint32_t value, bool *ok)
{
  if (attr_id != LAMP_CAPTURE_ATTR_CONTROL) return false;
  uint32_t arg = value & 0x00FFFFFFu;
  *ok = false;
  switch (value >> 24) {
    case LAMP_CAPTURE_OP_RECORD:
      *ok = start_recording((uint8_t)(arg & 0xFF), (uint8_t)((arg >> 8) & 0xFF));
      break;
    case LAMP_CAPTURE_OP_STOP:
      if (state != IDLE) stop_recording();
      *ok = true;
      break;
    case LAMP_CAPTURE_OP_READ:
      if (arg <= store_len) { read_pos = (uint16_t)arg; *ok = true; }
      break;
    case LAMP_CAPTURE_OP_SNAPSHOTS:
      if (arg <= 1) {
        snapshots_on = (arg == 1);
        if (state == IDLE) {
          if (snapshots_on && lamp_app_tap_running()) *ok = window_on ? true : lamp_hw_fifo_start();
          else { if (!fifo_wanted()) lamp_hw_fifo_stop(); *ok = true; }
        } else {
          *ok = true;
        }
      }
      break;
    case LAMP_CAPTURE_OP_CLEAR:
      if (state == IDLE) { store_len = 0; read_pos = 0; *ok = true; }
      break;
    default:
      break;
  }
  return true;
}

int lamp_capture_attr_bytes(uint16_t attr_id, uint8_t *out, uint8_t max)
{
  if (attr_id != LAMP_CAPTURE_ATTR_DATA) return -1;
  if (max < 2) return 0;
  uint16_t n = (uint16_t)(store_len - read_pos);
  if (state != IDLE) n = 0;                                   // nothing is handed out while a record is written
  if (n > DATA_CHUNK) n = DATA_CHUNK;
  if (n > (uint16_t)(max - 2)) n = (uint16_t)(max - 2);
  wr16(out, read_pos);
  memcpy(out + 2, store + read_pos, n);
  read_pos = (uint16_t)(read_pos + n);
  return (int)(n + 2);
}
