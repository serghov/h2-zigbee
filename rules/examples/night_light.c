// Rules for a 2-button switch with a room light on its relay and a night light: a lamp
// that the hub has bound this switch to (see bound_lamps.c for how to bind). Made for the
// battery desk lamp, which sleeps and never hears a group message.
//
//   upper button   toggles the room light (the relay)
//   lower button   toggles the night light: on at full brightness with both sets of LEDs, off
//
//   upper LED      purple while the room light is on
//   lower LED      purple while the night light is on
//
// The switch follows the lamp: a tap on the lamp or a change made in the hub shows on the
// lower LED, and the next press does the opposite of what the lamp is doing.
// Public variable 0 is 1 while the night light is on; writing it switches the lamp.
// Only lamps the hub has bound this switch to count. A lamp that merely reports here (an
// earlier program on this switch may have asked it to) is left alone.
// Needs firmware 0x93 or later (bound devices are marked as such).
#include "../lib/sync.h"
#include "../lib/each.h"

#define UPPER        H2_SRC_BUTTON(0)
#define LOWER        H2_SRC_BUTTON(1)
#define LED_UPPER    0
#define LED_LOWER    1
#define NIGHT_LEVEL  254              // brightness of the night light, 1..254
#define NIGHT_MIREDS 354              // its colour. On the battery lamp 354 is the middle: white and
                                      // amber LEDs both fully on, the most light it gives (about
                                      // 2800 K). 555 = amber only (warmest), 153 = white only.
#define NIGHT_MS     0                // switch it off again after this many ms (up to 3600000, an
                                      // hour); 0 = stays on. The battery lamp's own program
                                      // (lamp_night.c) switches it off by itself, so 0 here.
#define TIMER_NIGHT  0
#define VAR_ON       0                // public: 1 while the night light is on
#define VAR_ON_MASK  1                // one bit per lamp that is on
#define VAR_KNOWN    2                // one bit per lamp that is known

H2_PANEL_VAR(VAR_ON, "Night light", "off|on")

static __attribute__((noinline)) void show(void)
{
  long on = var_get(VAR_ON_MASK) != 0;
  var_set(VAR_ON, on);                // reported to the hub when it changes
  led_set(LED_LOWER, on ? 255 : 0, on ? 255 : 0);
  on = relay_get(0);
  led_set(LED_UPPER, on ? 255 : 0, on ? 255 : 0);
}

// The program takes its own command as the new state straight away; the lamp's reports
// correct it afterwards.
static __attribute__((noinline)) void night_light(long on)
{
  long known = var_get(VAR_KNOWN);
  if (on) {
    u8 p[4];
    p[0] = NIGHT_LEVEL;
    p[1] = 0;                         // transition time, 16 bit: none
    p[2] = 0;
    each_send(known, CL_LEVEL, CMD_LEVEL_ON_OFF, p, 3);   // sets the level and switches on
    p[0] = (u8)(NIGHT_MIREDS & 0xFF); // the colour after that: a lamp that is off ignores it
    p[1] = (u8)(NIGHT_MIREDS >> 8);
    p[2] = 0;
    p[3] = 0;
    each_send(known, CL_COLOUR, CMD_COLOUR_TEMP, p, 4);
    if (NIGHT_MS) timer_start(TIMER_NIGHT, NIGHT_MS);
  } else {
    each_send(known, CL_ON_OFF, CMD_OFF, 0, 0);
    timer_stop(TIMER_NIGHT);
  }
  var_set(VAR_ON_MASK, on ? known : 0);
  show();
}

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    press_times(0, 100);              // hold time unchanged, double-click window 100 ms
    var_public(1 << VAR_ON);
    watch(CL_ON_OFF, ATTR_ON_OFF);
    show();
    return 1;
  }

  // The lamp appeared (it is asked for its state and to report here), reported, or went away.
  if (H2_IS_REMOTE(ev->source)) {
    long bit = 1 << (ev->source - H2_SRC_REMOTE(0));
    if (ev->type == H2_EV_FOUND && ev->value == 1) {       // bound by the hub: one of ours
      unsigned char attr[2] = { ATTR_ON_OFF & 0xFF, ATTR_ON_OFF >> 8 };
      var_set(VAR_KNOWN, var_get(VAR_KNOWN) | bit);
      zcl_send(H2_TO_DEVICE(ev->source - H2_SRC_REMOTE(0)), CL_ON_OFF, H2_ZCL_GENERAL | 0x00, attr, 2);
    } else if (!(var_get(VAR_KNOWN) & bit)) {
      return 1;                                            // some other device: not a night light
    } else if (ev->type == H2_EV_LOST) {
      var_set(VAR_KNOWN, var_get(VAR_KNOWN) & ~bit);
    }
  }
  long news = sync_report(ev, VAR_ON_MASK, -1);
  if (news) {
    if (news != 3) show();
    if (!var_get(VAR_ON)) timer_stop(TIMER_NIGHT);   // switched off some other way: no hour to wait for
    return 1;
  }

  if (ev->source == H2_SRC_TIMER) {
    if (ev->value == TIMER_NIGHT && var_get(VAR_ON)) night_light(0);
    return 1;
  }

  if (ev->source == H2_SRC_SYSTEM) {
    if (ev->type == H2_EV_VAR && ev->value == VAR_ON) {
      night_light(var_get(VAR_ON));
      return 1;
    }
    if (ev->type == H2_EV_RELAY) show();   // the room light was switched from the hub
    return 0;
  }

  if (ev->source != UPPER && ev->source != LOWER) return 0;
  // Both buttons are taken over and act as they go down. A second tap within 100 ms of the
  // first release arrives as DOUBLE and counts as a press too.
  if (ev->type != H2_EV_PRESS && ev->type != H2_EV_DOUBLE) return 1;
  if (ev->source == UPPER) {
    relay_set(0, H2_TOGGLE);
    show();
  } else {
    night_light(!var_get(VAR_ON));
  }
  return 1;
}
