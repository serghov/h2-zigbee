// One button for lamps that the hub has bound this switch to.
//
// For lamps a group message does not reach, such as a battery lamp that sleeps: bind the
// switch to each lamp in the hub (in Home Assistant: the switch's device page, "Manage
// Zigbee device", "Bindings", pick the lamp, "Bind"). Every bound lamp is then known to
// this program from the start, gets its commands one by one, and is asked to report its
// on/off state here.
//
//   button 0 (the dimmer's knob, or a switch's upper button)   all bound lamps on, or off
//   LED 0 purple while any of them is on
//
// Public variable 0 is 1 while any bound lamp is on; writing it switches them.
// Needs firmware 0x8E (switch) / 0x62 (dimmer) or later.
#include "../lib/sync.h"
#include "../lib/each.h"

#define BUTTON       H2_SRC_BUTTON(0)
#define VAR_ON       0                // public
#define VAR_ON_MASK  1                // one bit per lamp that is on
#define VAR_KNOWN    2                // one bit per lamp that is known

H2_PANEL_VAR(VAR_ON, "Bound lamps", "off|on")

static __attribute__((noinline)) void show(void)
{
  long on = var_get(VAR_ON_MASK) != 0;
  var_set(VAR_ON, on);                // reported to the hub when it changes
  led_set(0, on ? 255 : 0, on ? 255 : 0);
}

// The program takes its own command as the new state straight away; the lamps' reports
// correct it afterwards. So the button still alternates when a lamp cannot report here.
// Two limits: a command that is lost leaves the state wrong until the lamp next changes
// (one press then does nothing), and a write from the hub reaches four lamps at most.
static __attribute__((noinline)) void lamps(long on)
{
  long known = var_get(VAR_KNOWN);
  each_send(known, CL_ON_OFF, on ? CMD_ON : CMD_OFF, 0, 0);
  var_set(VAR_ON_MASK, on ? known : 0);
  show();
}

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    var_public(1 << VAR_ON);
    watch(CL_ON_OFF, ATTR_ON_OFF);
    show();
    return 1;
  }

  // A lamp appeared (it is asked to report here), reported, or went away.
  each_track(ev, VAR_KNOWN);
  if (H2_IS_REMOTE(ev->source) && ev->type == H2_EV_FOUND) {
    // Ask it for its state now: a lamp that is already on would otherwise count as off
    // until it changes.
    unsigned char attr[2] = { ATTR_ON_OFF & 0xFF, ATTR_ON_OFF >> 8 };
    zcl_send(H2_TO_DEVICE(ev->source - H2_SRC_REMOTE(0)), CL_ON_OFF, H2_ZCL_GENERAL | 0x00, attr, 2);
  }
  long news = sync_report(ev, VAR_ON_MASK, -1);
  if (news) {
    if (news != 3) show();
    return 1;
  }

  if (ev->source == H2_SRC_SYSTEM && ev->type == H2_EV_VAR && ev->value == VAR_ON) {
    lamps(var_get(VAR_ON));
    return 1;
  }

  if (ev->source != BUTTON) return 0;
  // The dimmer's knob gives SINGLE; a switch button gives PRESS first, as it goes down.
  if (ev->type == H2_EV_PRESS || (ev->type == H2_EV_SINGLE && !var_get(3))) {
    var_set(3, ev->type == H2_EV_PRESS);            // a PRESS was seen: its SINGLE is not another press
    lamps(!var_get(VAR_ON));
  } else if (ev->type == H2_EV_SINGLE) {
    var_set(3, 0);
  }
  return 1;
}
