// Battery desk lamp: a tap toggles between off and everything on (both LED colours at full).
// No filter: any jolt over the sensor threshold is a tap, acted on at once.
#include "../lib/lamp.h"

#define MIREDS_BOTH  354   // the middle of the colour range: white and amber LEDs both at full

int on_event(struct h2_event *ev)
{
  if (ev->type == H2_EV_BOOT) {
    lamp_tap_holdoff_ms(700);          // the head swings back about half a second after a tap
    return 0;
  }
  if (ev->source == H2_SRC_BUTTON(0) && ev->type == H2_EV_SINGLE) {
    if (relay_get(0)) {
      relay_set(0, H2_OFF);
    } else {
      lamp_color_set(MIREDS_BOTH);
      level_set(0, 254);
      relay_set(0, H2_ON);
    }
    return 1;
  }
  return 0;
}
