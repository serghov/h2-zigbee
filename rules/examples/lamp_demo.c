// Battery desk lamp: tap to step through off -> night light -> reading light -> off.
// The two presets and the tap sensitivity are public variables, so they can be changed from
// Home Assistant without touching the program.
#include "../lib/lamp.h"

#define V_STEP        0    // 0 off, 1 night, 2 reading
#define V_NIGHT_LEVEL 1
#define V_NIGHT_COLOR 2
#define V_READ_LEVEL  3
#define V_READ_COLOR  4
#define V_TAP         5
#define V_TAP_RATE    6    // 0..3, see lib/lamp.h
#define V_TAP_CHECK   7    // ms
#define V_POLL        8    // idle poll, ms
#define V_ANTENNA     9    // 1 = antenna switch always powered (for measuring)

H2_PANEL_VAR(V_STEP, "Step", "off|night|reading")
H2_PANEL_VAR(V_NIGHT_LEVEL, "Night level", "")
H2_PANEL_VAR(V_NIGHT_COLOR, "Night colour (mireds)", "")
H2_PANEL_VAR(V_READ_LEVEL, "Reading level", "")
H2_PANEL_VAR(V_READ_COLOR, "Reading colour (mireds)", "")
H2_PANEL_VAR(V_TAP, "Tap threshold", "")
H2_PANEL_VAR(V_TAP_RATE, "Tap sensor rate", "416 Hz|208 Hz|104 Hz|52 Hz|off")
H2_PANEL_VAR(V_TAP_CHECK, "Tap check (ms)", "")
H2_PANEL_VAR(V_POLL, "Idle poll (ms)", "")
H2_PANEL_VAR(V_ANTENNA, "Antenna switch", "radio only|always on")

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

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    var_public(0x3FF);
    var_set(V_NIGHT_LEVEL, 40);
    var_set(V_NIGHT_COLOR, LAMP_MIREDS_WARM);
    var_set(V_READ_LEVEL, 254);
    var_set(V_READ_COLOR, 300);
    var_set(V_TAP, 8);
    var_set(V_TAP_RATE, 3);
    var_set(V_TAP_CHECK, 100);
    var_set(V_POLL, 1000);
    var_set(V_STEP, relay_get(0) ? 2 : 0);
    return 0;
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
    else if (ev->value == V_TAP_RATE) lamp_tap_rate(var_get(V_TAP_RATE));
    else if (ev->value == V_TAP_CHECK) lamp_tap_check_ms(var_get(V_TAP_CHECK));
    else if (ev->value == V_POLL) lamp_poll_ms(var_get(V_POLL));
    else if (ev->value == V_ANTENNA) lamp_antenna_always(var_get(V_ANTENNA));
    else if (ev->value == V_STEP) show(var_get(V_STEP));
    else if (var_get(V_STEP) != 0) show(var_get(V_STEP));
    return 1;
  }
  return 0;
}
