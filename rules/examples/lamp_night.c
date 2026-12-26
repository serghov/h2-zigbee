// Battery desk lamp as a night light that is switched from elsewhere (a wall switch, the
// hub): no tap, and it switches itself off after a while.
//
//   - The motion sensor is off, so a tap or a knock does nothing and costs no battery.
//   - However the light was switched on, it goes off by itself after 60 minutes. Public
//     variable 0 is that time in minutes (1..60; 0 = stays on); it is back at 60 after the
//     lamp restarts.
//
// Colour and brightness are whatever the sender sets (night_light.c on a wall switch sends
// warm light at full brightness).
#include "../lib/lamp.h"

#define V_OFF_MIN     0    // minutes until the lamp switches itself off
#define TIMER_OFF     0

H2_PANEL_VAR(V_OFF_MIN, "Off by itself after (minutes)", "")

// Call whenever the light went on or off: starts the time to the automatic switch-off
// afresh, or ends it. A timer runs 60 minutes at most.
static void auto_off(long on)
{
  long minutes = var_get(V_OFF_MIN);
  if (minutes > 60) minutes = 60;
  if (on && minutes > 0) timer_start(TIMER_OFF, minutes * 60000);
  else timer_stop(TIMER_OFF);
}

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    var_public(1 << V_OFF_MIN);
    var_set(V_OFF_MIN, 60);
    lamp_tap_rate(4);                  // sensor off: no taps, least current
    auto_off(relay_get(0));
    return 0;
  }
  if (ev->source == H2_SRC_BUTTON(0)) {
    return 1;                          // a tap, should one arrive after all: ignored
  }
  if (ev->type == H2_EV_RELAY) {       // switched from the hub or by a wall switch
    auto_off(relay_get(0));
    return 0;
  }
  if (ev->source == H2_SRC_TIMER) {
    if (ev->value == TIMER_OFF) relay_set(0, H2_OFF);
    return 1;
  }
  if (ev->type == H2_EV_VAR) {
    if (ev->value == V_OFF_MIN) auto_off(relay_get(0));
    return 1;
  }
  return 0;
}
