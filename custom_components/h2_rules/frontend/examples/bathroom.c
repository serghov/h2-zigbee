// Bathroom: a 4-button switch with the ceiling light on one relay, the fan on the other, and a
// night light: a lamp the hub has bound this switch to (see bound_lamps.c for how to
// bind). Made for the battery desk lamp, which sleeps and never hears a group message.
//
//   upper left    fan on / off
//   upper right   Day: the ceiling light. Again while in Day: off.
//   lower right   Night: the night light, warm at full brightness. Again while in Night: off.
//                 The other of the two while a light is on switches mode.
//   lower left    nothing
//   Buttons act as they go down.
//
//   upper left LED    purple while the fan runs
//   upper right LED   purple in Day
//   lower right LED   purple in Night
//
// The switch follows what really happens: the fan or the ceiling light switched from the
// hub, the lamp switched from the hub or switching itself off after its hour. The LEDs and
// the next press go by that.
// Public variable 0 is the mode (0 off, 1 Day, 2 Night): the hub can read it, and writing
// it switches mode. With both lights on (only the hub can do that) it reads Day.
// Needs firmware 0x93 or later (bound devices are marked as such).
#include "../lib/sync.h"
#include "../lib/each.h"

// Buttons and LEDs share numbers: 0 upper left, 1 lower left, 2 upper right, 3 lower right.
#define BTN_FAN      0
#define BTN_SPARE    1
#define BTN_DAY      2
#define BTN_NIGHT    3
#define RELAY_LIGHT  1                // relay_set/relay_get numbers. In Home Assistant relay 1 is
#define RELAY_FAN    0                // the entity "Switch" and relay 0 is "Switch 2".
#define NIGHT_LEVEL  254              // brightness of the night light, 1..254
#define NIGHT_MIREDS 555              // its colour. On the battery lamp 555 is the warmest: amber
                                      // LEDs only. 354 = white and amber both fully on (twice
                                      // the light, but it looks white). 153 = white only.
#define MODE_OFF     0
#define MODE_DAY     1
#define MODE_NIGHT   2
#define VAR_MODE     0                // public
#define VAR_ON_MASK  1                // one bit per night light that is on
#define VAR_KNOWN    2                // one bit per night light that is known

H2_PANEL_VAR(VAR_MODE, "Mode", "off|Day|Night")

static __attribute__((noinline)) void led(long n, long on)
{
  led_set(n, on ? 255 : 0, on ? 255 : 0);     // red + blue = purple
}

static __attribute__((noinline)) void show(void)
{
  long day = relay_get(RELAY_LIGHT), night = var_get(VAR_ON_MASK) != 0;
  var_set(VAR_MODE, day ? MODE_DAY : night ? MODE_NIGHT : MODE_OFF);   // reported to the hub when it changes
  led(BTN_FAN, relay_get(RELAY_FAN));
  led(BTN_DAY, day);
  led(BTN_NIGHT, night);
  led(BTN_SPARE, 0);
}

// The night light. The program takes its own command as the new state straight away; the
// lamp's reports correct it afterwards. Nothing is sent if it is where it should be.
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
  } else if (var_get(VAR_ON_MASK)) {
    each_send(known, CL_ON_OFF, CMD_OFF, 0, 0);
  }
  var_set(VAR_ON_MASK, on ? known : 0);
}

static __attribute__((noinline)) void mode_set(long mode)
{
  // The light that is to go on first, so the room is not dark in between.
  if (mode == MODE_DAY) relay_set(RELAY_LIGHT, H2_ON);
  night_light(mode == MODE_NIGHT);
  if (mode != MODE_DAY) relay_set(RELAY_LIGHT, H2_OFF);
  show();
}

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    press_times(0, 100);              // hold time unchanged, double-click window 100 ms
    var_public(1 << VAR_MODE);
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
    if (sync_report(ev, VAR_ON_MASK, -1) != 3) show();
    return 1;
  }

  if (ev->source == H2_SRC_SYSTEM) {
    if (ev->type == H2_EV_VAR && ev->value == VAR_MODE) {
      long mode = var_get(VAR_MODE);
      mode_set(mode == MODE_DAY || mode == MODE_NIGHT ? mode : MODE_OFF);
      return 1;
    }
    if (ev->type == H2_EV_RELAY) show();   // the fan or the ceiling light switched from the hub
    return 0;
  }

  if (ev->source > H2_SRC_BUTTON(3)) return 0;
  // All four buttons are taken over and act as they go down. A second tap within 100 ms of
  // the first release arrives as DOUBLE and counts as a press too.
  if (ev->type != H2_EV_PRESS && ev->type != H2_EV_DOUBLE) return 1;
  if (ev->source == BTN_FAN) {
    relay_set(RELAY_FAN, H2_TOGGLE);
    show();
  } else if (ev->source == BTN_DAY) {
    mode_set(relay_get(RELAY_LIGHT) ? MODE_OFF : MODE_DAY);
  } else if (ev->source == BTN_NIGHT) {
    mode_set(var_get(VAR_ON_MASK) && !relay_get(RELAY_LIGHT) ? MODE_OFF : MODE_NIGHT);
  }
  return 1;
}
