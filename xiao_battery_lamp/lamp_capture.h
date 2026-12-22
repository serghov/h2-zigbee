// Recordings of the motion sensor, for tuning tap detection with the lamp closed.
//
// Two kinds, kept together in one store in RAM (lost at a restart):
//   - a recording on request: the next N seconds, whatever happens in them (also taps the
//     detector misses);
//   - snapshots, when switched on: every time a tap is detected, the second or so of samples
//     that led up to it plus a short tail. The newest few are kept.
// Each record carries the sample rate, the tap settings in force, the time since start, and
// marks where the sensor's own detector fired. The store is read out over Zigbee piece by
// piece (zha/tap_capture.py).
//
// Store layout: records one after another. Record: 20-byte header, then the samples
// (x, y, z as little-endian int16, 0.061 mg per count), then the marks (4 bytes each).
//   header: 'T' 'P', version (1), kind (0 request, 1 snapshot), rate Hz (u16), samples (u16),
//           marks (u8), tap threshold (u8), tap check interval in ms / 10 (u8), flags (u8,
//           bit 0 = the store was full and the record was cut short), seconds since start
//           (u32), record length in bytes (u16), reserved (u16)
//   mark:   sample index (u16), source byte (u8), kind (u8):
//           0 = the sensor's tap detector fired (source = TAP_SRC)
//           1 = the sensor's wake-up detector fired (source = WAKE_UP_SRC)
//           2 = the lamp acted on it as a tap (source as given to the rule program)
//           3 = a rule program looked at the samples and took the jolt: no tap
#ifndef LAMP_CAPTURE_H
#define LAMP_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>

// Attributes on the rules cluster (manufacturer-specific, like the rule attributes).
//   CONTROL  uint32. Write (operation << 24) | argument:
//              RECORD     argument = seconds (1..120) | ((rate + 1) << 8); rate 0..3 as in
//                         lamp_hw.h, or no rate field to record at the rate in use. The
//                         store is emptied first. The sensor must be on. A recording ends
//                         early, marked as cut short, when the store is full: 4200 samples,
//                         which is 10 s at 416 Hz and 80 s at 52 Hz.
//              STOP       end a recording now
//              READ       argument = offset: the next reads of DATA start there
//              SNAPSHOTS  argument 1 = take a snapshot at every detected tap, 0 = stop
//              CLEAR      empty the store
//            Read: (state << 24) | (snapshots on << 16) | bytes in the store
//              state 0 idle, 1 recording, 2 finishing a snapshot
//   DATA     octet string, read: [offset lo][offset hi][up to 48 bytes], each read continuing
//            where the last ended; at the end the offset alone
//   INFO     uint32, read: (CRC-16/MODBUS of the store << 16) | bytes in the store
//   UPTIME   uint32, read: seconds since start, to place the records in time
#define LAMP_CAPTURE_ATTR_CONTROL  0xFFD1
#define LAMP_CAPTURE_ATTR_DATA     0xFFD2
#define LAMP_CAPTURE_ATTR_INFO     0xFFD3
#define LAMP_CAPTURE_ATTR_UPTIME   0xFFD4

#define LAMP_CAPTURE_OP_RECORD     1
#define LAMP_CAPTURE_OP_STOP       2
#define LAMP_CAPTURE_OP_READ       3
#define LAMP_CAPTURE_OP_SNAPSHOTS  4
#define LAMP_CAPTURE_OP_CLEAR      5

void lamp_capture_init(void);                     // once, from sl_zigbee_af_main_init_cb()
#define LAMP_CAPTURE_MARK_TAP    0
#define LAMP_CAPTURE_MARK_WAKE   1
#define LAMP_CAPTURE_MARK_ACTED  2
#define LAMP_CAPTURE_MARK_TAKEN  3       // a rule program looked at the jolt and took it (no tap)
// Something to mark in a running record. With trigger set, and snapshots on, it starts a
// snapshot if nothing is being recorded.
void lamp_capture_event(uint8_t kind, uint8_t source, bool trigger);
bool lamp_capture_recording(void);

// The window: the latest samples, for a rule program that judges a jolt itself. While it is
// enabled the sensor's buffer runs all the time. take() fetches what the sensor has buffered
// and returns how many samples the window holds (at most LAMP_CAPTURE_WINDOW); sample() gives
// one of them in mg, index 0 = the oldest, axis 0..2 = x, y, z.
#define LAMP_CAPTURE_WINDOW  128
void lamp_capture_window_enable(bool on);
int lamp_capture_window_take(void);
int lamp_capture_window_sample(int index, int axis);
                // a record is being written right now
void lamp_capture_sensor_changed(void);           // the sensor was set up again, or switched off

// Attribute access, in the form of the hooks of ../common/h2_rules_zcl.h. Each returns
// "not mine" (false / negative) for other attributes.
bool lamp_capture_attr_get(uint16_t attr_id, uint32_t *value);
bool lamp_capture_attr_set(uint16_t attr_id, uint32_t value, bool *ok);
int lamp_capture_attr_bytes(uint16_t attr_id, uint8_t *out, uint8_t max);

// ---- provided by app.c ----------------------------------------------------------------
bool lamp_app_tap_running(void);                  // the sensor is on and set up
uint8_t lamp_app_tap_rate(void);                  // its rate number, 0..3
uint8_t lamp_app_tap_threshold(void);
uint16_t lamp_app_tap_check_ms(void);
// Run the sensor at another rate for a recording (true), or go back to the rate that was in
// force before (false). Returns false if the sensor could not be set up.
bool lamp_app_tap_rate_for_recording(bool recording, uint8_t rate);

#endif
