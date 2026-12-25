// Battery desk lamp on a XIAO MG24 Sense: Zigbee colour-temperature light, sleepy end device.
// One endpoint with On/Off, Level Control and Colour Control (colour temperature only).
// A tap on the lamp toggles it unless a rule program (../common/h2_rules.h) takes the tap over.
// See RESEARCH.md.
#include "app/framework/include/af.h"
#include "network-steering.h"
#include "slot-manager.h"
#include "lamp_hw.h"
#include "h2_safe.h"
#include "h2_rules.h"
#include "h2_rules_zcl.h"
#include "lamp_capture.h"
#include "h2_variant.h"
#include "h2_build.h"
#include "sl_sleeptimer.h"
#include "nvm3_default.h"
#include "btl_interface.h"
#include "btl_interface_storage.h"

// The OTA build step reads this line (common/create_ota.cmake), hence the shared name.
#define H2_FIRMWARE_VERSION  0x00000018  // increment for each OTA release
#define LAMP_MANUFACTURER_ID 0x115F      // same as the H2 images, so the same OTA setup serves both
#define LAMP_IMAGE_TYPE_ID   0x4C50

#define LAMP_ENDPOINT        1
#define RULES_CLUSTER_ID     0xFCC0
#define MIREDS_COOL          153         // white LEDs only
#define MIREDS_WARM          555         // amber LEDs only
#define TAP_THRESHOLD        8           // 62.5 mg steps
#define TAP_POLL_MS          100         // how often the tap flag is read (in a timer interrupt)
#define TAP_RATE             3           // sensor at 52 Hz low-power: taps register, least current
#define STATUS_PERIOD_MS     60000
#define JOIN_RETRY_MS        10000
#define JOIN_WINDOW_MS       180000      // off a network: look for one this long after power-up or leaving
#define CYCLES_FOR_RESET     5           // this many short power-ups in a row erase everything
#define CYCLE_SHORT_MS       5000        // a power-up that lasts this long is not "short"
#define CYCLE_MIN_MS         250         // a power-up shorter than this is not counted at all: a
                                         // chattering battery contact must not complete the gesture
#define STATE_SAVE_DELAY_MS  2000
#define FADE_TICK_MS         10
#define FADE_STEP            40          // per tick, of 1000: full scale in 250 ms
#define NVM3_KEY_LAMP_CYCLES 0x0300      // H2 code uses 0x0100..0x02FF
#define NVM3_KEY_LAMP_STATE  0x0301
#define NVM3_KEY_LAMP_ERASE  0x0302      // set while an erase of everything is under way
#define NVM3_KEY_LAMP_TAP    0x0303      // the tap sensor setting (LAMP_ATTR_TAP_SENSOR)
#define LAMP_ATTR_TAP_SENSOR 0xFFD0      // on the rules cluster: 1 = tap sensor on (default), 0 = off
#define LAMP_ATTR_BATTERY_MV  0xFFD5      // read only: cell voltage in mV
#define LAMP_ATTR_USB_POWER   0xFFD6      // read only, reported on change: 1 = the XIAO's USB socket is powered
#define REJOIN_RETRY_MS      300000      // parent lost and the stack gave up: try again this often,
#define REJOIN_FIRST_MS      30000       // ... after a first try this soon and a second after twice that
#define POLL_MAX_MS          3000        // longest idle poll a program may ask for (parents drop held messages)
#define BATTERY_LOW_MV       3200        // below this the light is kept off and the erase gesture is ignored
#define BATTERY_OK_MV        3400        // ... until the cell is back above this
#define TAP_FAILS_BEFORE_BACKOFF 10
#define TAP_BACKOFF_MS       2000
#define LONG_POLL_MS         1000        // asking the parent for messages while idle
#define SHORT_POLL_MS        250         // ... and while a download or an exchange is in progress
#define FAST_POLL_AFTER_MS   3000        // stay on the short interval this long after a message


static sl_zigbee_af_event_t tap_event, status_event, join_event, fast_poll_event;
static sl_zigbee_af_event_t startup_event, cycles_event, state_save_event, pattern_event, reset_event, fade_event;
static bool output_ready;          // false until the start-up behaviour is settled: LEDs stay dark
static bool power_up;              // this start followed a power-up (not an update, crash or reset)
static bool brown_out;             // this start followed a brown-out: the cell could not hold the load
static uint32_t join_deadline;     // millisecond tick after which an unjoined lamp stops searching
static sl_zigbee_af_event_t rejoin_event;
static bool engine_ready;          // the rule engine has been initialised (not on the erase path)
static bool battery_low;
static uint8_t tap_threshold = TAP_THRESHOLD;
static uint8_t tap_rate = TAP_RATE; // lamp_hw_tap_start() rate
static bool tap_off;                // the sensor is unpowered right now
// Whether the sensor runs is a Zigbee setting (LAMP_ATTR_TAP_SENSOR, kept in the settings
// store), which a rule program can take over for as long as it runs (rules/lib/lamp.h).
static bool tap_setting = true;
static int8_t tap_program = -1;     // -1: the program leaves it alone; 0 = off, 1 = on
static uint16_t tap_poll_ms = TAP_POLL_MS;
// Which of the sensor's detectors counts as a tap: its wake-up detector (any jolt over the
// threshold) or its tap detector (a jolt that ends quickly and is followed by quiet; on this
// lamp it rejects about half of the real taps, see RESEARCH.md).
#define TAP_DETECTOR_WAKE    1
#define TAP_HOLDOFF_MS       500         // after a tap, ignore further jolts this long: the lamp rings
static uint8_t tap_detector = TAP_DETECTOR_WAKE;
static uint16_t tap_holdoff_ms = TAP_HOLDOFF_MS;
static uint32_t tap_acted_ms;
static bool tap_acted_once;
// A rule program can ask to judge each jolt itself from the raw samples: the lamp then waits
// this long after the jolt (for the ringing to be in the sensor's buffer) and raises
// H2_RULES_EV_JOLT. 0 = not asked for: a jolt is a tap at once.
static uint16_t jolt_wait_ms;
static bool jolt_waiting;
static uint8_t jolt_source;
static sl_zigbee_af_event_t jolt_event;
static uint32_t idle_poll_ms = LONG_POLL_MS;

// The light as it last was, kept across power loss: the Zigbee plugins overwrite the on/off
// and level attributes with their start-up settings at every start, power-up or not.
typedef struct { uint8_t on; uint8_t level; uint16_t mireds; } lamp_state_t;
static lamp_state_t saved_state;
static bool saved_state_valid;

static uint32_t now_ms(void)
{
  return halCommonGetInt32uMillisecondTick();      // wraps at 2^32, so differences are safe
}
static bool tap_ready;
static bool fast_polling;
static bool local_change;          // an on/off change in progress was made here, not from outside
static bool last_on;

// ---------------------------------------------------------------- light output
static bool light_is_on(void)
{
  bool on = false;
  sl_zigbee_af_read_server_attribute(LAMP_ENDPOINT, ZCL_ON_OFF_CLUSTER_ID, ZCL_ON_OFF_ATTRIBUTE_ID, (uint8_t *)&on, sizeof(on));
  return on;
}
static uint8_t light_level(void)
{
  uint8_t level = 0;
  sl_zigbee_af_read_server_attribute(LAMP_ENDPOINT, ZCL_LEVEL_CONTROL_CLUSTER_ID, ZCL_CURRENT_LEVEL_ATTRIBUTE_ID, &level, sizeof(level));
  return level;
}
static uint16_t light_mireds(void)
{
  uint16_t mireds = (MIREDS_COOL + MIREDS_WARM) / 2;
  sl_zigbee_af_read_server_attribute(LAMP_ENDPOINT, ZCL_COLOR_CONTROL_CLUSTER_ID, ZCL_COLOR_CONTROL_COLOR_TEMPERATURE_ATTRIBUTE_ID, (uint8_t *)&mireds, sizeof(mireds));
  return mireds;
}

// Zigbee state -> the two LED channels. Level is made quadratic so the low end is usable.
// Colour: both channels full in the middle of the range, one fading out towards each end.
// ---- output with a short fade: the LEDs move towards the target instead of jumping ----------
static uint32_t out_white, out_amber, target_white, target_amber;

static uint32_t approach(uint32_t from, uint32_t to)
{
  if (from < to) return (to - from <= FADE_STEP) ? to : from + FADE_STEP;
  return (from - to <= FADE_STEP) ? to : from - FADE_STEP;
}
static void fade_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  out_white = approach(out_white, target_white);
  out_amber = approach(out_amber, target_amber);
  lamp_hw_set_leds(out_white, out_amber);
  if (out_white != target_white || out_amber != target_amber) {
    sl_zigbee_af_event_set_delay_ms(event, FADE_TICK_MS);
  }
}
static void output_set(uint32_t white, uint32_t amber)
{
  target_white = white;
  target_amber = amber;
  if (!sl_zigbee_af_event_is_scheduled(&fade_event)) {
    sl_zigbee_af_event_set_active(&fade_event);
  }
}

// ---- blink patterns: leaving a network / erased, and joined a new network -----------------
typedef struct { uint16_t white, amber, ms; } pattern_step_t;
static const pattern_step_t PATTERN_ERASED[] = {     // three quick amber blinks
  { 0, 400, 150 }, { 0, 0, 150 }, { 0, 400, 150 }, { 0, 0, 150 }, { 0, 400, 150 }, { 0, 0, 300 },
};
static const pattern_step_t PATTERN_JOINED[] = {     // two slow white pulses
  { 0, 0, 200 }, { 300, 0, 400 }, { 0, 0, 300 }, { 300, 0, 400 }, { 0, 0, 300 },
};
static const pattern_step_t *pattern;
static uint8_t pattern_len, pattern_pos;
static void apply_light(void);
static uint32_t battery_settled_mv(void);
static uint32_t battery_read_best(void);
static bool usb_power_state(void);

static void pattern_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  if (pattern == NULL || pattern_pos >= pattern_len) {
    pattern = NULL;
    lamp_hw_set_leds(0, 0);
    out_white = out_amber = 0;
    apply_light();                   // back to what the light should show
    return;
  }
  lamp_hw_set_leds(pattern[pattern_pos].white, pattern[pattern_pos].amber);
  sl_zigbee_af_event_set_delay_ms(event, pattern[pattern_pos].ms);
  pattern_pos++;
}
static uint32_t pattern_play(const pattern_step_t *steps, uint8_t count)
{
  uint32_t total = 0;
  for (uint8_t i = 0; i < count; i++) total += steps[i].ms;
  pattern = steps; pattern_len = count; pattern_pos = 0;
  sl_zigbee_af_event_set_active(&pattern_event);
  return total;
}

static void apply_light(void)
{
  if (!output_ready || pattern != NULL) {
    return;
  }
  if (battery_low) {
    output_set(0, 0);
    return;
  }
  uint8_t level = light_level();
  uint16_t mireds = light_mireds();
  if (!light_is_on() || level == 0) {
    output_set(0, 0);
    return;
  }
  if (mireds < MIREDS_COOL) mireds = MIREDS_COOL;
  if (mireds > MIREDS_WARM) mireds = MIREDS_WARM;
  uint32_t warm = (uint32_t)(mireds - MIREDS_COOL) * 2000u / (MIREDS_WARM - MIREDS_COOL);   // 0..2000
  uint32_t amber = warm > 1000 ? 1000 : warm;
  uint32_t white = warm < 1000 ? 1000 : 2000 - warm;
  uint32_t bright = (uint32_t)level * level * 1000u / (254u * 254u);                          // 0..1000
  if (bright == 0) bright = 1;
  white = white * bright / 1000u;
  amber = amber * bright / 1000u;
  if (white == 0 && amber == 0) white = 1;
  output_set(white, amber);
}

// Switch the light from here (tap, rule program). The On/Off attribute is written directly: the
// SDK's on/off helper for this goes through the Level Control plugin, which assumes an incoming
// command is being handled and dereferences a null pointer when none has arrived since start.
static void light_switch(uint8_t command)       // ZCL_ON/OFF/TOGGLE_COMMAND_ID
{
  bool on = (command == ZCL_TOGGLE_COMMAND_ID) ? !light_is_on() : (command == ZCL_ON_COMMAND_ID);
  if (on && light_level() == 0) {
    // A cancelled fade of the plugin can leave the level at 0: on would then be dark.
    uint8_t level = (saved_state_valid && saved_state.level != 0) ? saved_state.level : 254;
    sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_LEVEL_CONTROL_CLUSTER_ID, ZCL_CURRENT_LEVEL_ATTRIBUTE_ID,
                                        &level, ZCL_INT8U_ATTRIBUTE_TYPE);
  }
  // A fade the Level Control plugin is running would switch the light back at its end.
  (void)sl_zigbee_zcl_deactivate_server_tick(LAMP_ENDPOINT, ZCL_LEVEL_CONTROL_CLUSTER_ID);
  local_change = true;
  sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_ON_OFF_CLUSTER_ID, ZCL_ON_OFF_ATTRIBUTE_ID,
                                      (uint8_t *)&on, ZCL_BOOLEAN_ATTRIBUTE_TYPE);
  local_change = false;
}

void sl_zigbee_af_post_attribute_change_cb(uint8_t endpoint, sl_zigbee_af_cluster_id_t clusterId,
                                           sl_zigbee_af_attribute_id_t attributeId, uint8_t mask,
                                           uint16_t manufacturerCode, uint8_t type, uint8_t size, uint8_t *value)
{
  (void)manufacturerCode; (void)type; (void)size; (void)value;
  if (endpoint != LAMP_ENDPOINT || mask != CLUSTER_MASK_SERVER) {
    return;
  }
  if (clusterId == ZCL_ON_OFF_CLUSTER_ID || clusterId == ZCL_LEVEL_CONTROL_CLUSTER_ID
      || clusterId == ZCL_COLOR_CONTROL_CLUSTER_ID) {
    apply_light();
  }
  if (output_ready && (clusterId == ZCL_ON_OFF_CLUSTER_ID || clusterId == ZCL_LEVEL_CONTROL_CLUSTER_ID
                       || clusterId == ZCL_COLOR_CONTROL_CLUSTER_ID)) {
    sl_zigbee_af_event_set_delay_ms(&state_save_event, STATE_SAVE_DELAY_MS);
  }
  if (clusterId == ZCL_ON_OFF_CLUSTER_ID && attributeId == ZCL_ON_OFF_ATTRIBUTE_ID) {
    bool on = light_is_on();
    if (on != last_on) {
      last_on = on;
      if (output_ready && !local_change && !h2_safe_mode_active()) {
        (void)h2_rules_relay_changed(0);         // switched from outside: tell the rule program
      }
    }
  }
}

void sl_zigbee_af_on_off_cluster_server_post_init_cb(uint8_t endpoint)
{
  (void)endpoint;
  last_on = light_is_on();
  apply_light();
}

// ---------------------------------------------------------------- polling
// A sleepy device only hears from the network when it asks its parent. After any message for
// us, ask often for a few seconds: commands tend to come in groups (level, then colour), and
// a rule program upload is hundreds of messages.
static void fast_poll_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  if (fast_polling) {
    sl_zigbee_af_remove_from_current_app_tasks_cb(SL_ZIGBEE_AF_FORCE_SHORT_POLL);
    fast_polling = false;
  }
}
static void fast_poll_for_a_while(void)
{
  if (!fast_polling) {
    sl_zigbee_af_add_to_current_app_tasks_cb(SL_ZIGBEE_AF_FORCE_SHORT_POLL);
    fast_polling = true;
  }
  sl_zigbee_af_event_set_delay_ms(&fast_poll_event, FAST_POLL_AFTER_MS);
}

// ---------------------------------------------------------------- incoming messages
bool sl_zigbee_af_pre_message_received_cb(sl_zigbee_af_incoming_message_t *msg)
{
  fast_poll_for_a_while();
  if (!engine_ready) {
    return false;                    // erase under way: nothing is served
  }
  if (msg->apsFrame->clusterId == RULES_CLUSTER_ID) {
    // Boot diagnostics and the rule program are reachable in every mode, safe mode included,
    // so a faulty program can be erased or replaced.
    if (h2_safe_handle_diag_read(msg->apsFrame->destinationEndpoint, msg->source, msg->message, msg->msgLen)) {
      return true;
    }
    return h2_rules_zcl_message(msg->apsFrame->destinationEndpoint, msg->source, msg->message, msg->msgLen);
  }
  if (!h2_safe_mode_active()) {
    // Reports and read responses from other devices, for the rule program.
    h2_rules_incoming(msg->source, msg->apsFrame->sourceEndpoint, msg->apsFrame->clusterId, msg->message, msg->msgLen);
  }
  return false;
}

// ---------------------------------------------------------------- tap control
// The sensor latches a tap until its flag is read. Reading it is done in a sleep-timer
// interrupt, and if there was no tap the processor goes straight back to sleep
// (app_sleep_on_isr_exit): waking the whole Zigbee main loop for every check cost about as
// much as 5 ms of full activity each time. Only a tap, or a sensor that stopped answering,
// wakes the main loop, through tap_event.
static sl_sleeptimer_timer_handle_t tap_timer;
static volatile bool tap_isr_idle;         // the last tap-timer interrupt found nothing to do
static volatile uint8_t tap_pending_source;
static volatile bool tap_pending, tap_fault, tap_recovered;
static volatile bool tap_backed_off;      // the timer runs slowly because the sensor was silent
static volatile bool tap_check_missed;    // a check was skipped because the main code was using the sensor
static volatile bool wake_pending;        // the wake-up detector fired
static volatile uint8_t wake_pending_source;
static volatile uint8_t tap_isr_fails;

static void tap_timer_callback(sl_sleeptimer_timer_handle_t *handle, void *data)
{
  (void)handle; (void)data;
  tap_isr_idle = false;
  uint8_t source = 0;
  int r = lamp_hw_tap_poll_isr(&source);
  if (r >= 0 && tap_backed_off) {
    // The sensor answers again: have the main loop put the check back to its normal pace.
    tap_backed_off = false;
    tap_recovered = true;
    sl_zigbee_af_event_set_active(&tap_event);
  }
  if (r >= 0 && (lamp_hw_wake_source() & 0x08) && (tap_detector == TAP_DETECTOR_WAKE || lamp_capture_recording())) {
    // The wake-up detector fired. If it is not the detector in use, it is only noted in a
    // running recording.
    wake_pending_source = lamp_hw_wake_source();
    wake_pending = true;
    sl_zigbee_af_event_set_active(&tap_event);
    if (r == 0) {
      tap_isr_fails = 0;
      return;
    }
  }
  if (r == 1) {
    tap_isr_fails = 0;
    if (tap_detector != TAP_DETECTOR_WAKE || lamp_capture_recording()) {
      tap_pending_source = source;
      tap_pending = true;
      sl_zigbee_af_event_set_active(&tap_event);
      return;
    }
    if (wake_pending) {
      return;                             // the main loop has the wake-up event to handle
    }
    r = 0;                                // the tap detector is not in use: nothing to do
  }
  if (r == -1 && ++tap_isr_fails >= TAP_FAILS_BEFORE_BACKOFF) {
    tap_isr_fails = 0;
    tap_fault = true;
    sl_zigbee_af_event_set_active(&tap_event);
    return;
  }
  if (r == 0) {
    tap_isr_fails = 0;
  }
  if (r == -2) {
    // The main code is talking to the sensor (a recording reads its buffer every 100 ms, the
    // same pace as this timer, so the two can keep colliding). Have the main loop do this
    // check itself as soon as it is done, or taps go unseen for as long as that lasts.
    tap_check_missed = true;
    sl_zigbee_af_event_set_active(&tap_event);
    return;
  }
  if (!tap_recovered) {
    tap_isr_idle = true;
  }
}

// Asked by the power manager after an interrupt: may the processor go back to sleep without
// running the main loop? Yes if the interrupt was the tap timer with nothing to report. The
// Zigbee stack's own hooks still force a wake-up when it has work due.
sl_power_manager_on_isr_exit_t app_sleep_on_isr_exit(void)
{
  if (tap_isr_idle) {
    tap_isr_idle = false;
    return SL_POWER_MANAGER_SLEEP;
  }
  return SL_POWER_MANAGER_IGNORE;
}

static void tap_timer_set(uint32_t period_ms)
{
  (void)sl_sleeptimer_stop_timer(&tap_timer);
  if (period_ms != 0) {
    (void)sl_sleeptimer_start_periodic_timer_ms(&tap_timer, period_ms, tap_timer_callback, NULL, 0,
                                                SL_SLEEPTIMER_NO_HIGH_PRECISION_HF_CLOCKS_REQUIRED_FLAG);
  }
}

static void tap_act(uint8_t source)
{
  lamp_capture_event(LAMP_CAPTURE_MARK_ACTED, source, false);
  // For a rule program a tap is a click of button 0. Without one, or if it leaves the
  // event alone, the lamp toggles.
  bool handled = h2_rules_event(H2_RULES_SRC_BUTTON0, H2_RULES_EV_SINGLE, source);
  sl_zigbee_app_debug_println("tap 0x%02X -> %s", source, handled ? "rule program" : "toggle");
  if (!handled) {
    light_switch(ZCL_TOGGLE_COMMAND_ID);
  }
}

static void tap_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  tap_isr_idle = false;
  if (tap_recovered) {
    tap_recovered = false;
    if (!tap_off) tap_timer_set(tap_poll_ms);
  }
  if (tap_fault) {
    // The sensor stopped answering: set it up again and check rarely until it is back.
    tap_fault = false;
    if (!tap_off) {
      // Switch its supply off and on as well: that also frees a sensor that holds the bus.
      lamp_hw_tap_stop();
      halCommonDelayMilliseconds(20);
      bool ok = lamp_hw_tap_start(tap_threshold, tap_rate);
      sl_zigbee_app_debug_println("tap sensor not answering: %s", ok ? "set up again" : "still silent");
      tap_backed_off = !ok;
      tap_timer_set(ok ? tap_poll_ms : TAP_BACKOFF_MS);
      if (ok) lamp_capture_sensor_changed();
    }
  }
  if (tap_check_missed) {
    tap_check_missed = false;
    uint8_t source = 0;
    if (!tap_off && !tap_pending && lamp_hw_tap_poll(&source)) {
      tap_pending_source = source;
      tap_pending = true;
    }
    if (!tap_off && (lamp_hw_wake_source() & 0x08)) {
      wake_pending_source = lamp_hw_wake_source();
      wake_pending = true;
      lamp_hw_wake_source_clear();                          // seen once: a failed read must not show it again
    }
  }
  bool fired = false;
  uint8_t fired_source = 0;
  if (wake_pending) {
    wake_pending = false;
    uint8_t source = wake_pending_source;
    lamp_capture_event(LAMP_CAPTURE_MARK_WAKE, source, tap_detector == TAP_DETECTOR_WAKE);
    if (tap_detector == TAP_DETECTOR_WAKE) {
      fired = true;
      fired_source = source;
    }
  }
  if (tap_pending) {
    uint8_t source = tap_pending_source;
    tap_pending = false;
    lamp_capture_event(LAMP_CAPTURE_MARK_TAP, source, tap_detector != TAP_DETECTOR_WAKE);
    if (tap_detector != TAP_DETECTOR_WAKE) {
      fired = true;
      fired_source = source;
    }
  }
  if (fired && !tap_off) {
    uint32_t now = halCommonGetInt32uMillisecondTick();
    if (jolt_waiting || (tap_acted_once && (uint32_t)(now - tap_acted_ms) < tap_holdoff_ms)) {
      return;                             // the same knock still ringing
    }
    tap_acted_once = true;
    tap_acted_ms = now;
    if (jolt_wait_ms != 0 && h2_rules_active()) {
      jolt_waiting = true;
      jolt_source = fired_source;
      sl_zigbee_af_event_set_delay_ms(&jolt_event, jolt_wait_ms);
      return;
    }
    tap_act(fired_source);
  }
}

// The wait after a jolt is over: let the program look at the samples.
static void jolt_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  if (!jolt_waiting) return;
  jolt_waiting = false;
  int samples = lamp_capture_window_take();
  bool taken = h2_rules_event(H2_RULES_SRC_BUTTON0, H2_RULES_EV_JOLT, samples);
  sl_zigbee_app_debug_println("jolt 0x%02X, %d samples -> %s", jolt_source, samples, taken ? "taken by the program" : "tap");
  if (taken) {
    lamp_capture_event(LAMP_CAPTURE_MARK_TAKEN, jolt_source, false);
  } else {
    tap_act(jolt_source);
  }
}

// Bring the sensor in line with the setting, or with the program if it took the sensor over.
static bool tap_apply(void)
{
  if (!tap_ready) {
    return false;
  }
  bool want_on = (tap_program >= 0) ? (tap_program != 0) : tap_setting;
  if (!want_on) {
    if (!tap_off) {
      tap_off = true;
      tap_timer_set(0);
      lamp_hw_tap_stop();
    }
    return true;
  }
  tap_off = false;
  if (!lamp_hw_tap_start(tap_threshold, tap_rate)) {
    // Keep trying at the slow pace, as after a sensor that stopped answering: without the
    // timer nothing would ever set the sensor up again.
    tap_backed_off = true;
    tap_timer_set(TAP_BACKOFF_MS);
    return false;
  }
  tap_timer_set(tap_poll_ms);
  lamp_capture_sensor_changed();
  return true;
}

// For lamp_capture.c
bool lamp_app_tap_running(void) { return tap_ready && !tap_off; }
uint8_t lamp_app_tap_rate(void) { return tap_rate; }
uint8_t lamp_app_tap_threshold(void) { return tap_threshold; }
uint16_t lamp_app_tap_check_ms(void) { return tap_poll_ms; }
bool lamp_app_tap_rate_for_recording(bool recording, uint8_t rate)
{
  static uint8_t rate_before;
  if (recording) {
    rate_before = tap_rate;
    tap_rate = rate;
  } else {
    tap_rate = rate_before;
  }
  return tap_apply();
}

// The lamp's own attributes on the rules cluster (h2_rules_zcl.h).
int h2_rules_zcl_device_attr_bytes(uint16_t attr_id, uint8_t *out, uint8_t max)
{
  return lamp_capture_attr_bytes(attr_id, out, max);
}
bool h2_rules_zcl_device_attr_get(uint16_t attr_id, uint32_t *value)
{
  if (lamp_capture_attr_get(attr_id, value)) return true;
  if (attr_id == LAMP_ATTR_BATTERY_MV) {
    // The cell voltage in mV, for logging: the standard attribute only has 100 mV steps.
    // The settled value of the last minutes if there is one (a reading taken while the radio
    // answers this very request comes out low); 0 = no reading.
    uint32_t mv = battery_settled_mv();
    *value = mv != 0 ? mv : battery_read_best();
    return true;
  }
  if (attr_id == LAMP_ATTR_USB_POWER) {
    *value = usb_power_state() ? 1 : 0;                      // as of the last check, at most a minute old
    return true;
  }
  if (attr_id != LAMP_ATTR_TAP_SENSOR) return false;
  *value = tap_setting ? 1 : 0;
  return true;
}
bool h2_rules_zcl_device_attr_set(uint16_t attr_id, uint32_t value, bool *ok)
{
  if (lamp_capture_attr_set(attr_id, value, ok)) return true;
  if (attr_id != LAMP_ATTR_TAP_SENSOR) return false;
  *ok = (value <= 1);
  if (*ok && tap_setting != (value != 0)) {
    uint8_t stored = (uint8_t)value;
    tap_setting = (value != 0);
    nvm3_writeData(nvm3_defaultHandle, NVM3_KEY_LAMP_TAP, &stored, sizeof(stored));
    (void)tap_apply();
  }
  return true;
}

// ---------------------------------------------------------------- rule engine host functions
void h2_rules_host_relay_set(uint8_t gang, uint8_t mode)
{
  (void)gang;
  light_switch(mode == 0 ? ZCL_OFF_COMMAND_ID : (mode == 1 ? ZCL_ON_COMMAND_ID : ZCL_TOGGLE_COMMAND_ID));
}
bool h2_rules_host_relay_get(uint8_t gang)
{
  (void)gang;
  return light_is_on();
}
void h2_rules_host_level_set(uint8_t gang, uint8_t level)
{
  (void)gang;
  // Stop a fade the Level Control plugin is running: it asserts (and resets the lamp) if the
  // level is moved past its target behind its back.
  (void)sl_zigbee_zcl_deactivate_server_tick(LAMP_ENDPOINT, ZCL_LEVEL_CONTROL_CLUSTER_ID);
  sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_LEVEL_CONTROL_CLUSTER_ID, ZCL_CURRENT_LEVEL_ATTRIBUTE_ID,
                                      &level, ZCL_INT8U_ATTRIBUTE_TYPE);
}
void h2_rules_host_max_clicks(uint8_t button, uint8_t clicks, bool wait) { (void)button; (void)clicks; (void)wait; }
// The lamp has no press times. The engine calls this with 0, 0 when a program stops or is
// replaced; that is the moment to undo what the program set.
void h2_rules_host_press_times(uint16_t hold_ms, uint16_t double_ms)
{
  if (hold_ms == 0 && double_ms == 0) {
    tap_detector = TAP_DETECTOR_WAKE;
    tap_holdoff_ms = TAP_HOLDOFF_MS;
    jolt_wait_ms = 0;
    jolt_waiting = false;
    lamp_capture_window_enable(false);
    if (tap_threshold != TAP_THRESHOLD || tap_rate != TAP_RATE || tap_poll_ms != TAP_POLL_MS || tap_program >= 0) {
      tap_threshold = TAP_THRESHOLD;
      tap_rate = TAP_RATE;
      tap_poll_ms = TAP_POLL_MS;
      tap_program = -1;                  // the sensor goes back to the Zigbee setting
      (void)tap_apply();
    }
    lamp_hw_rf_switch(true);
    if (idle_poll_ms != LONG_POLL_MS) {
      idle_poll_ms = LONG_POLL_MS;
      sl_zigbee_af_set_long_poll_interval_ms_cb(idle_poll_ms);
    }
  }
}
uint8_t h2_rules_host_source_endpoint(void) { return LAMP_ENDPOINT; }

// Functions of this device for rule programs (rules/lib/lamp.h).
// Reading the light, the battery or the sample window drives nothing: not limited per event
// (a program goes through up to 128 samples on three axes for one jolt).
bool h2_rules_host_device_reads_only(uint32_t function)
{
  return function == 2 || function == 11 || function == 12;
}

bool h2_rules_host_device(uint32_t function, int32_t a, int32_t b, int32_t c, int32_t *result)
{
  (void)b; (void)c;
  *result = 0;
  switch (function) {
    case 1: {   // colour temperature, mireds
      if (a < MIREDS_COOL || a > MIREDS_WARM) return false;
      uint16_t mireds = (uint16_t)a;
      sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_COLOR_CONTROL_CLUSTER_ID, ZCL_COLOR_CONTROL_COLOR_TEMPERATURE_ATTRIBUTE_ID,
                                          (uint8_t *)&mireds, ZCL_INT16U_ATTRIBUTE_TYPE);
      return true;
    }
    case 2:     // read: 1 level, 2 mireds, 3 battery mV
      if (a == 1) { *result = light_level(); return true; }
      if (a == 2) { *result = light_mireds(); return true; }
      if (a == 3) { *result = (int32_t)lamp_hw_battery_mv(); return true; }
      return false;
    case 3:     // tap threshold, 62.5 mg steps; 0 = default
      if (a < 0 || a > 31 || !tap_ready) return false;
      if ((a == 0 ? TAP_THRESHOLD : (uint8_t)a) == tap_threshold) return true;     // nothing to do
      tap_threshold = (a == 0) ? TAP_THRESHOLD : (uint8_t)a;
      return tap_off ? true : lamp_hw_tap_start(tap_threshold, tap_rate);
    case 4:     // idle poll interval, ms; 0 = default
      if (a != 0 && (a < 250 || a > POLL_MAX_MS)) return false;
      idle_poll_ms = (a == 0) ? LONG_POLL_MS : (uint32_t)a;
      sl_zigbee_af_set_long_poll_interval_ms_cb(idle_poll_ms);
      return true;
    case 5:     // tap sensor: 0..3 = on at that rate (lamp_hw.h), 4 = off, 5 = back to the Zigbee setting
      if (a < 0 || a > 5 || !tap_ready) return false;
      if (a == 5) {
        tap_program = -1;
      } else if (a == 4) {
        tap_program = 0;
      } else {
        tap_program = 1;
        tap_rate = (uint8_t)a;
      }
      return tap_apply();
    case 6:     // how often the tap flag is read, ms; 0 = default
      if (a != 0 && (a < 20 || a > 1000)) return false;
      if (((a == 0) ? TAP_POLL_MS : (uint16_t)a) == tap_poll_ms) return true;
      tap_poll_ms = (a == 0) ? TAP_POLL_MS : (uint16_t)a;
      if (tap_ready && !tap_off) tap_timer_set(tap_poll_ms);
      return true;
    case 7:     // antenna switch supply: 0 = only while the radio is on (default), 1 = always (diagnostic)
      if (a != 0 && a != 1) return false;
      lamp_hw_rf_switch(a == 0);
      return true;
    case 8:     // which detector counts as a tap: 0 = the sensor's tap detector, 1 = its wake-up detector (default)
      if (a != 0 && a != 1) return false;
      tap_detector = (uint8_t)a;
      return true;
    case 10:    // judge jolts in the program: wait this long after a jolt, then H2_RULES_EV_JOLT; 0 = off
      if (a != 0 && (a < 20 || a > 2000)) return false;
      jolt_wait_ms = (uint16_t)a;
      lamp_capture_window_enable(a != 0);
      return true;
    case 11:    // one sample of the window in mg: a = index (0 = oldest), b = axis (0 x, 1 y, 2 z)
      *result = lamp_capture_window_sample((int)a, (int)b);
      return true;
    case 12:    // about the window: 0 = sample rate in Hz
      if (a == 0) { *result = lamp_hw_tap_rate_hz(tap_rate); return true; }
      return false;
    case 9:     // after a tap, ignore further jolts this long, ms; 0 = default
      if (a != 0 && (a < 100 || a > 3000)) return false;
      tap_holdoff_ms = (a == 0) ? TAP_HOLDOFF_MS : (uint16_t)a;
      return true;
    default:
      return false;
  }
}

// ---------------------------------------------------------------- network
// Off a network the lamp looks for an open one for JOIN_WINDOW_MS after power-up (or after
// leaving), silently, then stops and stays usable as a plain lamp.
static bool join_window_open(void)
{
  return (int32_t)(join_deadline - now_ms()) > 0;
}
static void join_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  if (sl_zigbee_af_network_state() != SL_ZIGBEE_NO_NETWORK) {
    return;
  }
  if (!join_window_open()) {
    sl_zigbee_app_debug_println("join: search window over");
    return;
  }
  sl_status_t status = sl_zigbee_af_network_steering_start();
  sl_zigbee_app_debug_println("join: steering start 0x%04X", (unsigned)status);
}

void sl_zigbee_af_network_steering_complete_cb(sl_status_t status, uint8_t totalBeacons, uint8_t joinAttempts, uint8_t finalState)
{
  sl_zigbee_app_debug_println("join: done 0x%04X, beacons %d, attempts %d, state %d", (unsigned)status, totalBeacons, joinAttempts, finalState);
  if (status == SL_STATUS_OK) {
    (void)pattern_play(PATTERN_JOINED, sizeof(PATTERN_JOINED) / sizeof(PATTERN_JOINED[0]));
  } else if (join_window_open()) {
    sl_zigbee_af_event_set_delay_ms(&join_event, JOIN_RETRY_MS);
  }
}

// Once per start, before the update client looks at its storage: drop whatever is stored
// there unless it is the version that is running. The client installs any stored image of
// another version, also an older one (0x15 flashed over USB was replaced by the 0x14 left in
// storage, 38 s after the start), and it resumes a download from a position it remembers
// wrongly (0x11 to 0x12). A download cut short by a restart starts again from nothing; the
// hub offers the image again.
static void update_drop_stale_image(void)
{
  static bool done;
  if (done) return;
  done = true;
  uint32_t offset = 0, total = 0;
  sl_zigbee_af_ota_image_id_t stored;
  memset(&stored, 0, sizeof(stored));
  sl_zigbee_af_ota_storage_status_t found = sl_zigbee_af_ota_storage_check_temp_data_cb(&offset, &total, &stored);
  if (found != SL_ZIGBEE_AF_OTA_STORAGE_SUCCESS && found != SL_ZIGBEE_AF_OTA_STORAGE_PARTIAL_FILE_FOUND) {
    return;                            // nothing stored
  }
  if (found == SL_ZIGBEE_AF_OTA_STORAGE_SUCCESS && stored.firmwareVersion == H2_FIRMWARE_VERSION) {
    return;                            // the image this firmware was installed from: harmless
  }
  sl_zigbee_app_debug_println("update: dropping the stored image 0x%08lX (%s)", (unsigned long)stored.firmwareVersion,
                              found == SL_ZIGBEE_AF_OTA_STORAGE_SUCCESS ? "complete" : "partial");
  halResetWatchdog();
  (void)sl_zigbee_af_ota_storage_clear_temp_data_cb();
  (void)bootloader_eraseStorageSlot(0);
  halResetWatchdog();
}

void sl_zigbee_af_stack_status_cb(sl_status_t status)
{
  sl_zigbee_app_debug_println("stack status 0x%04X", (unsigned)status);
  if (status == SL_STATUS_NETWORK_UP) {
    update_drop_stale_image();
    sl_zigbee_af_ota_client_start_cb();
  } else if (status == SL_STATUS_NETWORK_DOWN && sl_zigbee_af_network_state() == SL_ZIGBEE_NO_NETWORK) {
    join_deadline = now_ms() + JOIN_WINDOW_MS;       // removed from its network: look for another
    sl_zigbee_af_event_set_delay_ms(&join_event, JOIN_RETRY_MS);
  }
}

// On a network but without a parent: the stack tries a few times to find one and then stops
// for good. Keep trying at a slow pace, or a lamp that was on while its network was down
// would stay unreachable until it is switched off and on.
static void rejoin_event_handler(sl_zigbee_af_event_t *event)
{
  static uint8_t tries;              // consecutive checks that found the lamp without a parent
  if (sl_zigbee_af_network_state() == SL_ZIGBEE_JOINED_NETWORK_NO_PARENT) {
    sl_zigbee_app_debug_println("no parent: trying to rejoin");
    (void)sl_zigbee_af_start_move_cb();
    if (tries < 255) tries++;
  } else {
    tries = 0;
  }
  // Checked every 30 s. While without a parent: tries after 30 s and 60 s more, then every 5 min.
  sl_zigbee_af_event_set_delay_ms(event, tries == 0 ? REJOIN_FIRST_MS
                                         : (tries == 1 ? 2 * REJOIN_FIRST_MS : REJOIN_RETRY_MS));
}

void sl_zigbee_af_radio_needs_calibrating_cb(void)
{
  sl_mac_calibrate_current_channel();
}

// ---------------------------------------------------------------- low battery
// The base board has no low-voltage cutoff as far as is known. Below BATTERY_LOW_MV the light
// is kept off (the Zigbee state is left alone); it comes back above BATTERY_OK_MV.
// Battery level over Zigbee (Power Configuration cluster): voltage in 100 mV steps and the
// charge left in half percent, estimated from the resting cell voltage. Only updated while the
// light is off, because the LED current pulls the reading down.
static uint8_t battery_half_percent(uint32_t mv)
{
  static const struct { uint16_t mv; uint8_t percent; } CURVE[] = {
    { 4150, 100 }, { 4000, 85 }, { 3900, 70 }, { 3800, 55 }, { 3700, 40 },
    { 3600, 25 }, { 3500, 15 }, { 3400, 8 }, { 3300, 3 }, { 3200, 0 },
  };
  if (mv >= CURVE[0].mv) return 200;
  for (unsigned i = 1; i < sizeof(CURVE) / sizeof(CURVE[0]); i++) {
    if (mv >= CURVE[i].mv) {
      uint32_t span = CURVE[i - 1].mv - CURVE[i].mv;
      uint32_t percent2 = 2u * CURVE[i].percent
                          + 2u * (CURVE[i - 1].percent - CURVE[i].percent) * (mv - CURVE[i].mv) / span;
      return (uint8_t)percent2;
    }
  }
  return 0;
}
// The battery level is also sent to the hub once an hour whether it changed or not, so that
// it never looks stale there (the reports the hub sets up only come when the value moves,
// and that set-up is lost when the lamp is erased).
#define BATTERY_SEND_PERIOD_MIN  60
static bool battery_level_fresh;
static bool battery_send(void)
{
  if (sl_zigbee_af_network_state() != SL_ZIGBEE_JOINED_NETWORK) return false;
  uint8_t volts = 0, percent = 0;
  if (sl_zigbee_af_read_server_attribute(LAMP_ENDPOINT, ZCL_POWER_CONFIG_CLUSTER_ID, ZCL_BATTERY_VOLTAGE_ATTRIBUTE_ID,
                                         &volts, sizeof(volts)) != SL_ZIGBEE_ZCL_STATUS_SUCCESS
      || sl_zigbee_af_read_server_attribute(LAMP_ENDPOINT, ZCL_POWER_CONFIG_CLUSTER_ID, ZCL_BATTERY_PERCENTAGE_REMAINING_ATTRIBUTE_ID,
                                            &percent, sizeof(percent)) != SL_ZIGBEE_ZCL_STATUS_SUCCESS
      || volts == 0 || !battery_level_fresh) {
    return false;                      // nothing measured yet, or only from before the light or USB was on
  }
  uint8_t frame[] = {
    0x18,                              // global command, server to client, no default response
    sl_zigbee_af_next_sequence(),
    0x0A,                              // report attributes
    0x20, 0x00, ZCL_INT8U_ATTRIBUTE_TYPE, volts,
    0x21, 0x00, ZCL_INT8U_ATTRIBUTE_TYPE, percent,
  };
  sl_zigbee_aps_frame_t aps = {
    .profileId           = 0x0104,
    .clusterId           = ZCL_POWER_CONFIG_CLUSTER_ID,
    .sourceEndpoint      = LAMP_ENDPOINT,
    .destinationEndpoint = 1,
    .options             = SL_ZIGBEE_AF_DEFAULT_APS_OPTIONS | SL_ZIGBEE_APS_OPTION_ENCRYPTION,
  };
  (void)sl_zigbee_af_send_unicast(SL_ZIGBEE_OUTGOING_DIRECT, 0x0000, &aps, sizeof(frame), frame);
  return true;
}

// The XIAO's own USB socket (used for flashing and the console; the lamp's charger is in its
// base and is not seen here). While it is powered the XIAO's charger feeds the cell and the
// reading says nothing about the charge: no battery values go out, and the lamp calls itself
// mains powered. A few minutes after it is unplugged the values resume.
#define USB_SETTLE_MINUTES  5
static bool usb_power;
static uint8_t usb_settle;

static bool usb_power_send(void)
{
  if (sl_zigbee_af_network_state() != SL_ZIGBEE_JOINED_NETWORK) return false;
  uint8_t frame[] = {
    0x1C,                              // global command, manufacturer specific, server to client, no default response
    0x5F, 0x11,                        // manufacturer code of the rules cluster
    sl_zigbee_af_next_sequence(),
    0x0A,                              // report attributes
    (uint8_t)LAMP_ATTR_USB_POWER, (uint8_t)(LAMP_ATTR_USB_POWER >> 8), ZCL_INT32U_ATTRIBUTE_TYPE,
    usb_power ? 1 : 0, 0, 0, 0,
  };
  sl_zigbee_aps_frame_t aps = {
    .profileId           = 0x0104,
    .clusterId           = 0xFCC0,
    .sourceEndpoint      = LAMP_ENDPOINT,
    .destinationEndpoint = 1,
    .options             = SL_ZIGBEE_AF_DEFAULT_APS_OPTIONS | SL_ZIGBEE_APS_OPTION_ENCRYPTION,
  };
  (void)sl_zigbee_af_send_unicast(SL_ZIGBEE_OUTGOING_DIRECT, 0x0000, &aps, sizeof(frame), frame);
  return true;
}

static bool usb_power_state(void) { return usb_power; }

// Once a minute. The state goes to the hub when it changes, and again every hour (also the
// first time the lamp is on the network): one message can get lost, and the hub has no other
// way to learn it.
//
// The supply voltage is no help here: with USB in and the cell disconnected the XIAO's
// charger has nothing to hold and its output wanders (4032 to 4199 mV seen), and a full cell
// on the lamp's own charger reads the same as USB.
static bool usb_power_now(void)
{
  return lamp_hw_usb_present();
}

static void usb_power_check(void)
{
  static uint8_t minutes_since_send = 255;                   // due
  bool now = usb_power_now();
  if (usb_settle > 0) usb_settle--;
  if (minutes_since_send < 255) minutes_since_send++;
  if (now != usb_power) {
    usb_power = now;
    if (!now) usb_settle = USB_SETTLE_MINUTES;
    uint8_t source = now ? 0x01 : 0x03;  // Basic cluster PowerSource: mains (single phase) / battery
    sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_BASIC_CLUSTER_ID, ZCL_POWER_SOURCE_ATTRIBUTE_ID,
                                        &source, ZCL_ENUM8_ATTRIBUTE_TYPE);
    minutes_since_send = 255;          // due now
  }
  if (minutes_since_send >= 60 && usb_power_send()) {
    minutes_since_send = 0;
  }
}

// A reading is only ever too low, never too high: current drawn through the lamp's wiring
// (the radio sending, the LEDs) pulls the voltage at the board down for its duration; 10 of
// 128 single readings in a night were 20 to 90 mV low (RESEARCH.md). So: the highest of a few
// readings a few milliseconds apart, and for the level sent to the hub the highest of the
// last minutes with the light off.
#define BATTERY_WINDOW      5          // minutes
#define BATTERY_WINDOW_MIN  3          // this many before a level is given
static uint16_t battery_window[BATTERY_WINDOW];
static uint8_t battery_window_n, battery_window_pos;
static bool battery_first_level_given;  // since the start
// battery_level_fresh (declared above): the attributes hold a level from the current stretch at rest

static uint32_t battery_read_best(void)
{
  uint32_t best = 0;
  for (int i = 0; i < 4; i++) {
    if (i) halCommonDelayMilliseconds(5);
    uint32_t mv = lamp_hw_battery_mv();
    if (mv > best) best = mv;
  }
  return best;
}

static uint32_t battery_settled_mv(void)
{
  if (battery_window_n < BATTERY_WINDOW_MIN) return 0;
  uint32_t best = 0;
  for (uint8_t i = 0; i < battery_window_n; i++) {
    if (battery_window[i] > best) best = battery_window[i];
  }
  return best;
}

static void battery_report(uint32_t mv)
{
  static uint8_t reported_percent = 0xFF;
  if (mv == 0 || target_white != 0 || target_amber != 0 || out_white != 0 || out_amber != 0
      || usb_power || usb_settle > 0) {
    battery_window_n = 0;              // start afresh once the light is off and USB is out
    battery_window_pos = 0;
    battery_level_fresh = false;       // what the attributes hold is from before
    return;
  }
  battery_window[battery_window_pos] = (uint16_t)(mv > 65535u ? 65535u : mv);
  battery_window_pos = (uint8_t)((battery_window_pos + 1) % BATTERY_WINDOW);
  if (battery_window_n < BATTERY_WINDOW) battery_window_n++;
  uint32_t settled = battery_settled_mv();
  if (settled == 0 && battery_first_level_given) {
    return;                            // not enough minutes at rest yet
  }
  // The very first level after a start is given at once, from this one reading: until then
  // the attribute says "unknown", and a lamp that was just switched on should not stay
  // without a level for minutes.
  battery_first_level_given = true;
  if (settled != 0) mv = settled;
  battery_level_fresh = true;          // also when the level below is close enough to the old one to stay
  uint8_t volts = (uint8_t)((mv + 50) / 100);
  uint8_t percent = battery_half_percent(mv);
  // Small changes are noise: move the reported level only by 2 % or more (or to an end).
  int diff = (int)percent - (int)reported_percent;
  if (reported_percent != 0xFF && diff > -4 && diff < 4 && percent != 0 && percent != 200) {
    return;
  }
  if (percent == reported_percent) {
    return;                            // at an end and unchanged: a write would be reported every minute
  }
  reported_percent = percent;
  sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_POWER_CONFIG_CLUSTER_ID, ZCL_BATTERY_VOLTAGE_ATTRIBUTE_ID,
                                      &volts, ZCL_INT8U_ATTRIBUTE_TYPE);
  sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_POWER_CONFIG_CLUSTER_ID, ZCL_BATTERY_PERCENTAGE_REMAINING_ATTRIBUTE_ID,
                                      &percent, ZCL_INT8U_ATTRIBUTE_TYPE);
}

// A single low reading does not count (one of 3246 mV was seen on a full supply just after
// the light came on): it takes BATTERY_LOW_READINGS in a row, checked a few seconds apart.
// Returns true while a low reading is waiting to be confirmed.
#define BATTERY_LOW_READINGS 3
static bool battery_check(void)
{
  static uint8_t low_readings;
  uint32_t mv = battery_read_best();
  if (mv == 0) {
    return false;                    // no reading
  }
  battery_report(mv);
  bool low = battery_low ? (mv < BATTERY_OK_MV) : (mv < BATTERY_LOW_MV);
  if (low && !battery_low && ++low_readings < BATTERY_LOW_READINGS) {
    return true;
  }
  low_readings = 0;
  if (low != battery_low) {
    battery_low = low;
    sl_zigbee_app_debug_println("battery %lu mV: %s", (unsigned long)mv, low ? "LOW, light off" : "ok again");
    apply_light();
  }
  return false;
}

// ---------------------------------------------------------------- status
// Attributes that are set once after a start. Not from the start-up callback: what is written
// there is replaced by the attributes' start values when the stack sets them up afterwards
// (the build marker read back empty, and the battery level 0 instead of "unknown").
static void start_attributes(void)
{
  {
    // Which build this is, readable over Zigbee (Basic cluster, software build id): a bench
    // build never sleeps deeply and must not be left on a lamp running from its battery.
#if H2_BENCH
    static const uint8_t build_id[] = "\x05" "bench";
#else
    static const uint8_t build_id[] = "\x07" "battery";
#endif
    sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_BASIC_CLUSTER_ID, ZCL_SW_BUILD_ID_ATTRIBUTE_ID,
                                        (uint8_t *)build_id, ZCL_CHAR_STRING_ATTRIBUTE_TYPE);
    // No battery level yet: 0xFF is "unknown" in the Zigbee cluster library. Left at its
    // start value of 0 it read as 0 % until the first level was there.
    uint8_t unknown = 0xFF;
    sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_POWER_CONFIG_CLUSTER_ID, ZCL_BATTERY_PERCENTAGE_REMAINING_ATTRIBUTE_ID,
                                        &unknown, ZCL_INT8U_ATTRIBUTE_TYPE);
  }
}

static void status_event_handler(sl_zigbee_af_event_t *event)
{
  static bool started;
  if (!started) {
    started = true;
    start_attributes();
  }
#if H2_BENCH
  int16_t xyz[3] = { 0, 0, 0 };
  lamp_hw_acceleration_mg(xyz);
  sl_zigbee_app_debug_println("battery %lu mV, network state %d, acceleration %d %d %d mg",
                              (unsigned long)lamp_hw_battery_mv(), sl_zigbee_af_network_state(), xyz[0], xyz[1], xyz[2]);
#endif
  usb_power_check();                                         // before the battery, which depends on it
  bool recheck = battery_check();
  static uint8_t minutes_since_send = BATTERY_SEND_PERIOD_MIN - 2;   // the first one a few minutes after start
  if (!recheck && minutes_since_send < 255) minutes_since_send++;
  if (!recheck && minutes_since_send >= BATTERY_SEND_PERIOD_MIN && !usb_power && usb_settle == 0) {
    // Due, and the level means something. If there is no fresh level (the first minutes
    // after a start, with the light on, or just after the light or USB went off) it stays due
    // and goes out as soon as there is one.
    if (battery_send()) {
      minutes_since_send = 0;
    }
  }
  if (!tap_ready && !h2_safe_mode_active()) {
    // The sensor did not answer at start: keep trying, once a minute.
    lamp_hw_tap_stop();
    halCommonDelayMilliseconds(20);
    tap_ready = lamp_hw_tap_start(tap_threshold, tap_rate);
    if (tap_ready) {
      tap_off = true;                // tap_apply() decides whether it stays on
      lamp_hw_tap_stop();
      (void)tap_apply();
    }
  }
  if (tap_ready && !tap_off && !lamp_hw_tap_configured()) {
    bool restored = lamp_hw_tap_start(tap_threshold, tap_rate);
    sl_zigbee_app_debug_println("tap sensor lost its set-up: %s", restored ? "restored" : "no answer");
    if (restored) lamp_capture_sensor_changed();           // its sample buffer was lost with it
  }
  sl_zigbee_af_event_set_delay_ms(event, recheck ? 5000 : STATUS_PERIOD_MS);
}

// ---------------------------------------------------------------- state kept across power loss
static void state_save_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  lamp_state_t now = { .on = light_is_on() ? 1 : 0, .level = light_level(), .mireds = light_mireds() };
  if (!saved_state_valid || memcmp(&now, &saved_state, sizeof(now)) != 0) {
    saved_state = now;
    saved_state_valid = true;
    nvm3_writeData(nvm3_defaultHandle, NVM3_KEY_LAMP_STATE, &saved_state, sizeof(saved_state));
  }
}

// ---------------------------------------------------------------- start-up behaviour
// Runs once, shortly after start, when the Zigbee plugins have applied their start-up settings
// (StartUpOnOff, StartUpCurrentLevel, StartUpColorTemperature) and a rule program has had its
// start-up event. Until then the LEDs are dark.
//   - Not a power-up (update, crash, reset): put the light back as it was.
//   - Power-up: a rule program may decide (H2_RULES_EV_POWER); otherwise the Zigbee settings stand.
static uint8_t startup_stage;

static void startup_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  if (startup_stage++ == 0 && power_up && h2_rules_active() && !h2_safe_mode_active()) {
    // Let the program have its start-up event first (BOOT_EVENT_DELAY_MS), then ask it.
    sl_zigbee_af_event_set_delay_ms(event, 2 * BOOT_EVENT_DELAY_MS);
    return;
  }
  if (!power_up && saved_state_valid) {
    (void)sl_zigbee_zcl_deactivate_server_tick(LAMP_ENDPOINT, ZCL_LEVEL_CONTROL_CLUSTER_ID);
    // After a brown-out the light stays off (level and colour are kept): relighting it would
    // pull the cell down again, in a loop. A tap or a command switches it on as usual.
    bool on = saved_state.on != 0 && !brown_out;
    sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_LEVEL_CONTROL_CLUSTER_ID, ZCL_CURRENT_LEVEL_ATTRIBUTE_ID,
                                        &saved_state.level, ZCL_INT8U_ATTRIBUTE_TYPE);
    sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_COLOR_CONTROL_CLUSTER_ID, ZCL_COLOR_CONTROL_COLOR_TEMPERATURE_ATTRIBUTE_ID,
                                        (uint8_t *)&saved_state.mireds, ZCL_INT16U_ATTRIBUTE_TYPE);
    sl_zigbee_af_write_server_attribute(LAMP_ENDPOINT, ZCL_ON_OFF_CLUSTER_ID, ZCL_ON_OFF_ATTRIBUTE_ID,
                                        (uint8_t *)&on, ZCL_BOOLEAN_ATTRIBUTE_TYPE);
  } else if (power_up && !h2_safe_mode_active()) {
    local_change = true;             // whatever the program switches now is not "from outside"
    bool handled = h2_rules_event(H2_RULES_SRC_SYSTEM, H2_RULES_EV_POWER, saved_state_valid && saved_state.on);
    local_change = false;
    sl_zigbee_app_debug_println("power-up: light decided by %s", handled ? "the rule program" : "the Zigbee start-up settings");
  }
  last_on = light_is_on();
  output_ready = true;
  apply_light();
  sl_zigbee_af_event_set_delay_ms(&state_save_event, STATE_SAVE_DELAY_MS);
}

// ---------------------------------------------------------------- five power cycles: erase everything
static uint8_t reset_stage;

// Count short power-ups in a row. Returns true on the one that completes the gesture.
static bool count_power_cycle(void)
{
  uint8_t cycles = 0;
  (void)nvm3_readData(nvm3_defaultHandle, NVM3_KEY_LAMP_CYCLES, &cycles, sizeof(cycles));
  if (!power_up) {
    cycles = 0;
  } else if (cycles < 255) {
    cycles++;
  }
  bool gesture = cycles >= CYCLES_FOR_RESET;
  if (gesture) {
    // Marked before anything is shown, so the erase is finished at the next start if the
    // lamp is switched off again before it is done.
    uint8_t one = 1;
    cycles = 0;
    nvm3_writeData(nvm3_defaultHandle, NVM3_KEY_LAMP_ERASE, &one, sizeof(one));
  }
  nvm3_writeData(nvm3_defaultHandle, NVM3_KEY_LAMP_CYCLES, &cycles, sizeof(cycles));
  return gesture;
}

static bool cycle_counted;

static void cycles_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  if (!cycle_counted) {
    // The lamp has been on for CYCLE_MIN_MS: this power-up counts.
    cycle_counted = true;
    if (!battery_low && count_power_cycle()) {
      // The gesture is complete and marked in the store. Restart: the erase then runs from a
      // clean start, with nothing else going on (the same path as an interrupted erase).
      halReboot();
      return;
    }
    sl_zigbee_af_event_set_delay_ms(event, CYCLE_SHORT_MS - CYCLE_MIN_MS);
    return;
  }
  uint8_t zero = 0;                  // stayed up long enough: this was not a short power-up
  nvm3_writeData(nvm3_defaultHandle, NVM3_KEY_LAMP_CYCLES, &zero, sizeof(zero));
}

// Blink, tell the network we are leaving, erase all settings (network, rule program, light
// state, everything else in the store), restart.
static void reset_event_handler(sl_zigbee_af_event_t *event)
{
  sl_zigbee_af_event_set_inactive(event);
  switch (reset_stage++) {
    case 0:
      sl_zigbee_app_debug_println("*** five power cycles: erasing everything ***");
      sl_zigbee_af_event_set_delay_ms(event, pattern_play(PATTERN_ERASED, sizeof(PATTERN_ERASED) / sizeof(PATTERN_ERASED[0])) + 100);
      break;
    case 1:
      if (sl_zigbee_af_network_state() != SL_ZIGBEE_NO_NETWORK) {
        (void)sl_zigbee_leave_network(SL_ZIGBEE_LEAVE_NWK_WITH_NO_OPTION);
        sl_zigbee_af_event_set_delay_ms(event, 1500);       // time for the leave message to go out
      } else {
        sl_zigbee_af_event_set_active(event);
      }
      break;
    default:
      lamp_hw_set_leds(0, 0);
      sl_zigbee_clear_binding_table();
      nvm3_eraseAll(nvm3_defaultHandle);
      halReboot();
      break;
  }
}

// ---------------------------------------------------------------- start
void sl_zigbee_af_main_init_cb(void)
{
  // Gates low first, in every mode.
  lamp_hw_init();
  // Only a real power-on counts as "switched on": a brown-out reset is a cell that is running
  // down, and must neither relight the lamp nor count towards the erase gesture.
  uint8_t cause = (uint8_t)(halGetExtendedResetInfo() >> 8);
  power_up = (cause == RESET_POWERON);
  brown_out = (cause == RESET_BROWNOUT);
  bool safe_mode = h2_safe_boot(H2_FIRMWARE_VERSION);
  h2_safe_start();

  sl_zigbee_af_event_init(&fade_event, fade_event_handler);
  sl_zigbee_af_event_init(&pattern_event, pattern_event_handler);
  sl_zigbee_af_event_init(&reset_event, reset_event_handler);
  sl_zigbee_af_event_init(&cycles_event, cycles_event_handler);
  sl_zigbee_af_event_init(&jolt_event, jolt_event_handler);
  sl_zigbee_af_event_init(&startup_event, startup_event_handler);
  sl_zigbee_af_event_init(&state_save_event, state_save_event_handler);
  sl_zigbee_af_event_init(&join_event, join_event_handler);
  sl_zigbee_af_event_init(&fast_poll_event, fast_poll_event_handler);
  sl_zigbee_af_isr_event_init(&tap_event, tap_event_handler);     // set from the tap timer interrupt
  sl_zigbee_af_event_init(&status_event, status_event_handler);
  sl_zigbee_af_event_init(&rejoin_event, rejoin_event_handler);
  saved_state_valid = nvm3_readData(nvm3_defaultHandle, NVM3_KEY_LAMP_STATE, &saved_state, sizeof(saved_state)) == ECODE_NVM3_OK;
  join_deadline = now_ms() + JOIN_WINDOW_MS;
  uint32_t mv = lamp_hw_battery_mv();
  battery_low = (mv != 0 && mv < BATTERY_LOW_MV);
  uint8_t erase_pending = 0;
  (void)nvm3_readData(nvm3_defaultHandle, NVM3_KEY_LAMP_ERASE, &erase_pending, sizeof(erase_pending));
  if (erase_pending == 1) {
    // The gesture was completed (see cycles_event_handler) or an erase was interrupted. It
    // works in every mode, safe mode included. Nothing else starts.
    sl_zigbee_af_event_set_delay_ms(&reset_event, 300);
    return;
  }
  engine_ready = true;
  sl_zigbee_af_event_set_delay_ms(&rejoin_event, REJOIN_FIRST_MS);
  sl_zigbee_af_event_set_delay_ms(&cycles_event, CYCLE_MIN_MS);

  uint8_t before[3], after[3];
  lamp_hw_flash_power_down(before, after);
  sl_zigbee_af_set_long_poll_interval_ms_cb(LONG_POLL_MS);
  sl_zigbee_af_set_short_poll_interval_ms_cb(SHORT_POLL_MS);
  sl_zigbee_af_event_set_delay_ms(&join_event, 1000);

  if (safe_mode) {
    // Crash fallback (h2_safe.h): the Zigbee stack and the OTA client only. The rule engine is
    // initialised stopped, so a program can still be erased or replaced. The light stays off.
    sl_zigbee_app_debug_println("\r\nxiao_battery_lamp 0x%08X: SAFE MODE", H2_FIRMWARE_VERSION);
    h2_rules_init(true);
    return;
  }

  uint8_t stored_tap = 1;
  (void)nvm3_readData(nvm3_defaultHandle, NVM3_KEY_LAMP_TAP, &stored_tap, sizeof(stored_tap));
  tap_setting = (stored_tap != 0);
  tap_ready = lamp_hw_tap_start(TAP_THRESHOLD, TAP_RATE);       // also tells whether the sensor is there
  sl_zigbee_app_debug_println("\r\nxiao_battery_lamp 0x%08X: battery %lu mV, flash %02X%02X%02X -> %02X%02X%02X, tap sensor %s",
                              H2_FIRMWARE_VERSION, (unsigned long)lamp_hw_battery_mv(),
                              before[0], before[1], before[2], after[0], after[1], after[2], tap_ready ? "ok" : "MISSING");
  lamp_capture_init();
  h2_rules_init(false);
  // With a rule program, wait until it has had its start-up event (BOOT_EVENT_DELAY_MS).
  // After a restart that was not a power-up the light is put back before the program's
  // start-up event (which reads it); after a power-up the program is asked after that event.
  sl_zigbee_af_event_set_delay_ms(&startup_event, 1);

  (void)tap_apply();
  sl_zigbee_af_event_set_delay_ms(&status_event, 5000);
}

// ---------------------------------------------------------------- OTA
// The update client hands over a downloaded image for installing. The client itself does not
// check the image's contents (no signature in use), and it has taken an incomplete download
// for a complete one: the bootloader then refused it at every start and the lamp restarted
// every 39 s (0x11 to 0x12, RESEARCH.md). So the image is checked here first, with the
// bootloader's own check; a bad one is erased, and the client goes back to asking for one.
void sl_zigbee_af_ota_client_bootload_cb(const sl_zigbee_af_ota_image_id_t *id)
{
  (void)id;
  halResetWatchdog();
  // Checks the whole image with the bootloader's own parser (its working memory is static in
  // the slot manager, not on the stack) and, if it is good, restarts into the bootloader.
  sl_status_t status = sl_util_af_slot_manager_verify_and_bootload_slot(0);
  // Still here: the image is not valid, or could not be handed over.
  halResetWatchdog();
  sl_zigbee_app_debug_println("update: the downloaded image was not installed (0x%lX), erasing it", (unsigned long)status);
  (void)bootloader_eraseStorageSlot(0);
  halResetWatchdog();
}

void sl_zigbee_af_ota_client_version_info_cb(sl_zigbee_af_ota_image_id_t *currentImageInfo, uint16_t *hardwareVersion)
{
  if (currentImageInfo != NULL) {
    memset(currentImageInfo, 0, sizeof(sl_zigbee_af_ota_image_id_t));
    currentImageInfo->manufacturerId  = LAMP_MANUFACTURER_ID;
    currentImageInfo->imageTypeId     = LAMP_IMAGE_TYPE_ID;
    currentImageInfo->firmwareVersion = H2_FIRMWARE_VERSION;
  }
  if (hardwareVersion != NULL) {
    *hardwareVersion = 0xFFFF;
  }
}
