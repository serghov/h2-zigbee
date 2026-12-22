// Battery desk lamp: lamp_demo.c plus a filter on the raw sensor samples, to tell a tap on
// the lamp from a knock on the table. A first try, made for tuning: the numbers it works
// with, and what it measured on the last jolt, are public variables.
//
// The idea (from bench recordings; to be checked on the closed lamp): the lamp's head rings
// for a while after a tap, a knock on the table is over sooner. So: count the samples after
// the jolt in which the signal still jumps by more than a level.
#include "../lib/lamp.h"

#define V_STEP        0    // 0 off, 1 night, 2 reading
#define V_NIGHT_LEVEL 1
#define V_NIGHT_COLOR 2
#define V_READ_LEVEL  3
#define V_READ_COLOR  4
#define V_TAP         5    // sensor threshold, steps of 62.5 mg
#define V_WAIT        6    // ms to wait after a jolt before judging it; 0 = no filter
#define V_BUSY_LEVEL  7    // mg: a sample is "busy" if it jumps by more than this
#define V_MIN_BUSY    8    // a tap needs at least this many busy samples (0 = anything passes)
#define V_MAX_BUSY    9    // and at most this many (0 = no upper limit)
#define V_LAST_PEAK   10   // measured on the last jolt: largest jump, mg
#define V_LAST_BUSY   11   // busy samples
#define V_LAST_N      12   // samples looked at
#define V_LAST_TAP    13   // 1 = it counted as a tap
#define V_JOLTS       14   // jolts judged since the program started

H2_PANEL_VAR(V_STEP, "Step", "off|night|reading")
H2_PANEL_VAR(V_NIGHT_LEVEL, "Night level", "")
H2_PANEL_VAR(V_NIGHT_COLOR, "Night colour (mireds)", "")
H2_PANEL_VAR(V_READ_LEVEL, "Reading level", "")
H2_PANEL_VAR(V_READ_COLOR, "Reading colour (mireds)", "")
H2_PANEL_VAR(V_TAP, "Tap threshold", "")
H2_PANEL_VAR(V_WAIT, "Filter wait (ms)", "")
H2_PANEL_VAR(V_BUSY_LEVEL, "Busy level (mg)", "")
H2_PANEL_VAR(V_MIN_BUSY, "Tap: busy samples at least", "")
H2_PANEL_VAR(V_MAX_BUSY, "Tap: busy samples at most", "")
H2_PANEL_VAR(V_LAST_PEAK, "Last jolt: peak (mg)", "")
H2_PANEL_VAR(V_LAST_BUSY, "Last jolt: busy samples", "")
H2_PANEL_VAR(V_LAST_N, "Last jolt: samples", "")
H2_PANEL_VAR(V_LAST_TAP, "Last jolt: tap", "no|yes")
H2_PANEL_VAR(V_JOLTS, "Jolts judged", "")

static void show(long step)
{
  var_set(V_STEP, step);
  if (step == 0) {
    relay_set(0, H2_OFF);
    return;
  }
  lamp_color_set(var_get(step == 1 ? V_NIGHT_COLOR : V_READ_COLOR));
  level_set(0, var_get(step == 1 ? V_NIGHT_LEVEL : V_READ_LEVEL));
  relay_set(0, H2_ON);
}

static long absdiff(long a, long b) { return a > b ? a - b : b - a; }

// 1 if the jolt in the window is a tap.
static long judge(long n)
{
  if (n < 8) {                         // no samples to go by (the lamp could not get them): let it pass
    var_set(V_LAST_N, n);
    var_set(V_LAST_TAP, 1);
    return 1;
  }
  // Only the end of the window belongs to this jolt: the wait, one tap check, and a little before.
  long span = (var_get(V_WAIT) + 250) * lamp_jolt_rate() / 1000;
  long first = n > span ? n - span : 0;
  long level = var_get(V_BUSY_LEVEL);
  long peak = 0, busy = 0;
  long px = lamp_jolt_sample(first, 0), py = lamp_jolt_sample(first, 1), pz = lamp_jolt_sample(first, 2);
  for (long i = first + 1; i < n; i++) {
    long x = lamp_jolt_sample(i, 0), y = lamp_jolt_sample(i, 1), z = lamp_jolt_sample(i, 2);
    long j = absdiff(x, px), jy = absdiff(y, py), jz = absdiff(z, pz);
    if (jy > j) j = jy;
    if (jz > j) j = jz;
    if (j > peak) peak = j;
    if (j > level) busy++;
    px = x; py = y; pz = z;
  }
  long tap = 1;
  if (var_get(V_MIN_BUSY) != 0 && busy < var_get(V_MIN_BUSY)) tap = 0;
  if (var_get(V_MAX_BUSY) != 0 && busy > var_get(V_MAX_BUSY)) tap = 0;
  var_set(V_LAST_PEAK, peak);
  var_set(V_LAST_BUSY, busy);
  var_set(V_LAST_N, n - first);
  var_set(V_LAST_TAP, tap);
  var_set(V_JOLTS, var_get(V_JOLTS) + 1);
  return tap;
}

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    var_public(0x7FFF);
    var_set(V_NIGHT_LEVEL, 40);
    var_set(V_NIGHT_COLOR, LAMP_MIREDS_WARM);
    var_set(V_READ_LEVEL, 254);
    var_set(V_READ_COLOR, 300);
    // First values from recordings of lamp 1 with the board glued in (2026-12-22, top off):
    // taps on the head gave 16 to 24 busy samples, knocks on the desk 3 to 7.
    var_set(V_TAP, 4);                 // 250 mg: light taps count too, the filter sorts out the rest
    var_set(V_WAIT, 300);
    var_set(V_BUSY_LEVEL, 100);
    var_set(V_MIN_BUSY, 10);
    var_set(V_MAX_BUSY, 0);
    lamp_tap_threshold(4);
    lamp_tap_holdoff_ms(700);          // the head swings back about half a second after a tap
    var_set(V_STEP, relay_get(0) ? 2 : 0);
    lamp_jolt_window(300);
    return 0;
  }
  if (ev->source == H2_SRC_BUTTON(0) && ev->type == H2_EV_JOLT) {
    return judge(ev->value) ? 0 : 1;   // 0: a tap, H2_EV_SINGLE follows; 1: ignored
  }
  if (ev->source == H2_SRC_BUTTON(0) && ev->type == H2_EV_SINGLE) {
    long step = var_get(V_STEP) + 1;
    show(step > 2 ? 0 : step);
    return 1;
  }
  if (ev->type == H2_EV_RELAY) {                 // switched from the hub
    var_set(V_STEP, relay_get(0) ? 2 : 0);
    return 0;
  }
  if (ev->type == H2_EV_VAR) {
    if (ev->value == V_TAP) lamp_tap_threshold(var_get(V_TAP));
    else if (ev->value == V_WAIT) lamp_jolt_window(var_get(V_WAIT));
    else if (ev->value == V_STEP) show(var_get(V_STEP));
    else if (ev->value <= V_READ_COLOR && var_get(V_STEP) != 0) show(var_get(V_STEP));
    return 1;
  }
  return 0;
}
