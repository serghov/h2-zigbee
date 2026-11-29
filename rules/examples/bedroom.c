// Bedroom: a 2-button switch whose relay feeds three Zigbee ceiling bulbs (group 16).
// The relay stays on so the bulbs always have mains; the buttons only talk to the bulbs.
//
//   upper button   Day: full brightness, cool. Again while in Day: off.
//   lower button   Night: 60 %, warm. Again while in Night: off.
//   The other button while the bulbs are on switches mode.
//   Buttons act as they go down.
//   upper LED purple in Day, lower LED purple in Night, both dark when off.
//
// The mode follows the bulbs: if something else turns them off, on, or changes their
// colour, the LEDs and the next press go by what the bulbs report. The mode is public
// variable 0 (0 off, 1 Day, 2 Night): the hub can read it, and writing it switches mode.
#include "../lib/lights_tradfri.h"
#include "../lib/sync.h"
#include "../lib/reporting.h"

#ifndef GROUP
#define GROUP        16
#endif
#define UPPER        H2_SRC_BUTTON(0)
#define LOWER        H2_SRC_BUTTON(1)

#define MODE_OFF     0
#define MODE_DAY     1
#define MODE_NIGHT   2

// What each mode means for the bulbs. Brightness 1..254, colour temperature in mireds.
static const struct { u8 level; u16 mireds; } MODES[] = {
  [MODE_DAY]   = { PERCENT(100), KELVIN(4000) },
  [MODE_NIGHT] = { PERCENT(60),  KELVIN(2200) },
};
#define DAY_IF_BELOW KELVIN(3000)     // a reported colour cooler than this counts as Day

#define VAR_MODE     0                // public
#define VAR_ON_MASK  1                // one bit per bulb that is on
#define VAR_MIREDS   2                // last colour temperature a bulb reported
#define VAR_HOURS    3                // hours since the reporting interval was last set

#define TIMER_HOURLY 3
#define HOUR_MS      3600000

// The bulbs should report a colour change within a second (the hub sets 30 s), and at
// least every 15 minutes. Sent at start and once a day, in case the hub put its value back.
H2_INLINE void prompt_colour_reports(void)
{
  report_within(GROUP, CL_COLOUR, ATTR_COLOUR_TEMP, 1, 900);
  var_set(VAR_HOURS, 0);
}

H2_PANEL_VAR(VAR_MODE, "Mode", "off|Day|Night")

// red + blue = purple
H2_INLINE void show(long mode)
{
  led_set(0, mode == MODE_DAY ? 255 : 0, mode == MODE_DAY ? 255 : 0);
  led_set(1, mode == MODE_NIGHT ? 255 : 0, mode == MODE_NIGHT ? 255 : 0);
}

H2_INLINE void set_mode(long mode)
{
  var_set(VAR_MODE, mode);            // reported to the hub when it changes
  show(mode);
}

H2_INLINE void command(long mode)
{
  if (mode == MODE_DAY || mode == MODE_NIGHT) {
    lights_on(GROUP, MODES[mode].level, MODES[mode].mireds);
  } else {
    lights_off(GROUP);
    var_set(VAR_ON_MASK, 0);          // do not wait for every bulb to report "off"
  }
}

H2_INLINE long mode_of_colour(void)
{
  long mireds = var_get(VAR_MIREDS);
  return (mireds && mireds < DAY_IF_BELOW) ? MODE_DAY : MODE_NIGHT;
}

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    relay_set(0, H2_ON);              // the bulbs need mains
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

  // News from the bulbs: follow it, send nothing.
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
    if (mode < MODE_OFF || mode > MODE_NIGHT) mode = MODE_OFF;
    command(mode);
    set_mode(mode);
    return 1;
  }

  if (ev->source != UPPER && ev->source != LOWER) return 0;
  // Ours whatever the gesture: the firmware must not switch the relay. Act the moment the
  // button goes down (PRESS), not when it comes up. A second tap within 100 ms of the first
  // release is only reported when it is released (DOUBLE); it counts too.
  if (ev->type != H2_EV_PRESS && ev->type != H2_EV_DOUBLE) return 1;

  long wanted = (ev->source == UPPER) ? MODE_DAY : MODE_NIGHT;
  long mode = (var_get(VAR_MODE) == wanted) ? MODE_OFF : wanted;
  command(mode);
  set_mode(mode);                                   // at once; the bulbs' reports confirm it
  return 1;
}
