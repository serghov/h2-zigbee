// Spare bedroom: a 2-button switch whose relay feeds one Zigbee bulb (group 19).
// The relay stays on so the bulb always has mains; the buttons only talk to the bulb.
//
//   upper button   Cool: full brightness, 4000 K. Again while in Cool: off.
//   lower button   Warm: full brightness, 2200 K. Again while in Warm: off.
//   The other button while the bulb is on switches mode.
//   Buttons act as they go down.
//   upper LED purple in Cool, lower LED purple in Warm, both dark when off.
//
// The mode follows the bulb: if something else turns it off, on, or changes its colour,
// the LEDs and the next press go by what the bulb reports. The mode is public variable 0
// (0 off, 1 Cool, 2 Warm): the hub can read it, and writing it switches mode.
//
// A grow light on a plug (alone in group 20) shares the room: when a button turns the room
// light on, the plug is switched off from here, at once. Switching it back on when the
// room goes dark is left to the hub, which knows the time of day; the hub also switches
// it off, a moment later, in case the message from here was lost.
//
// Otherwise the same program as bedroom.c with other names and levels.
#include "../lib/lights_tradfri.h"
#include "../lib/sync.h"
#include "../lib/reporting.h"

#ifndef GROUP
#define GROUP        19
#endif
#define GROW_GROUP   20
#define UPPER        H2_SRC_BUTTON(0)
#define LOWER        H2_SRC_BUTTON(1)

#define MODE_OFF     0
#define MODE_COOL     1
#define MODE_WARM   2

// What each mode means for the bulb. Brightness 1..254, colour temperature in mireds.
static const struct { u8 level; u16 mireds; } MODES[] = {
  [MODE_COOL] = { PERCENT(100), KELVIN(4000) },
  [MODE_WARM] = { PERCENT(100), KELVIN(2200) },
};
#define COOL_IF_BELOW KELVIN(3000)    // a reported colour cooler than this counts as Cool

#define VAR_MODE     0                // public
#define VAR_ON_MASK  1                // one bit per bulb that is on
#define VAR_MIREDS   2                // last colour temperature a bulb reported
#define VAR_HOURS    3                // hours since the reporting interval was last set

#define TIMER_HOURLY 3
#define HOUR_MS      3600000

// The bulb should report a colour change within a second (the hub sets 30 s), and at
// least every 15 minutes. Sent at start and once a day, in case the hub put its value back.
H2_INLINE void prompt_colour_reports(void)
{
  report_within(GROUP, CL_COLOUR, ATTR_COLOUR_TEMP, 1, 900);
  var_set(VAR_HOURS, 0);
}

H2_PANEL_VAR(VAR_MODE, "Mode", "off|Cool|Warm")

// red + blue = purple
H2_INLINE void show(long mode)
{
  led_set(0, mode == MODE_COOL ? 255 : 0, mode == MODE_COOL ? 255 : 0);
  led_set(1, mode == MODE_WARM ? 255 : 0, mode == MODE_WARM ? 255 : 0);
}

H2_INLINE void set_mode(long mode)
{
  var_set(VAR_MODE, mode);            // reported to the hub when it changes
  show(mode);
}

H2_INLINE void command(long mode)
{
  if (mode == MODE_COOL || mode == MODE_WARM) {
    lights_on(GROUP, MODES[mode].level, MODES[mode].mireds);
    zcl_group(GROW_GROUP, CL_ON_OFF, CMD_OFF, 0, 0);    // room light on: grow light off
  } else {
    lights_off(GROUP);
    var_set(VAR_ON_MASK, 0);          // do not wait for every bulb to report "off"
  }
}

H2_INLINE long mode_of_colour(void)
{
  long mireds = var_get(VAR_MIREDS);
  return (mireds && mireds < COOL_IF_BELOW) ? MODE_COOL : MODE_WARM;
}

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    relay_set(0, H2_ON);              // the bulb needs mains
    var_public(1 << VAR_MODE);
    press_times(0, 100);              // hold time unchanged, double-click window 100 ms
    sync_start(GROUP, 1);
    prompt_colour_reports();
    timer_start(TIMER_HOURLY, HOUR_MS);
    show(var_get(VAR_MODE));
    return 1;
  }
  if (ev->source == H2_SRC_TIMER && ev->value == TIMER_HOURLY) {
    var_set(VAR_HOURS, var_get(VAR_HOURS) + 1);
    if (var_get(VAR_HOURS) >= 24) prompt_colour_reports();
    timer_start(TIMER_HOURLY, HOUR_MS);
    return 1;
  }

  // News from the bulb: follow it, send nothing.
  long news = sync_report(ev, VAR_ON_MASK, VAR_MIREDS);
  if (news == 3) return 1;                         // a new bulb: its state follows
  if (news) {
    long mode = var_get(VAR_MODE);
    // From off, only a bulb reported coming on raises the mode: an "off" report while the
    // others have yet to send theirs must not.
    long came_on = (news == 1 && ev->type == H2_EV_REPORT && ev->value);
    if (!sync_any_on(VAR_ON_MASK))                 set_mode(MODE_OFF);
    else if (mode ? news == 2 : came_on)           set_mode(mode_of_colour());
    return 1;
  }

  // The hub wrote the mode: do what a button press would.
  if (ev->source == H2_SRC_SYSTEM && ev->type == H2_EV_VAR && ev->value == VAR_MODE) {
    long mode = var_get(VAR_MODE);
    if (mode < MODE_OFF || mode > MODE_WARM) mode = MODE_OFF;
    command(mode);
    set_mode(mode);
    return 1;
  }

  if (ev->source != UPPER && ev->source != LOWER) return 0;
  // Ours whatever the gesture: the firmware must not switch the relay. Act the moment the
  // button goes down (PRESS), not when it comes up. A second tap within 100 ms of the first
  // release is only reported when it is released (DOUBLE); it counts too.
  if (ev->type != H2_EV_PRESS && ev->type != H2_EV_DOUBLE) return 1;

  long wanted = (ev->source == UPPER) ? MODE_COOL : MODE_WARM;
  long mode = (var_get(VAR_MODE) == wanted) ? MODE_OFF : wanted;
  command(mode);
  set_mode(mode);                                   // at once; the bulb's reports confirm it
  return 1;
}
