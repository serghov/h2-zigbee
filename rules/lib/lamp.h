// The battery desk lamp (xiao_battery_lamp) for rule programs.
//
// The lamp has no buttons. A tap on it arrives as button 0: H2_EV_SINGLE from H2_SRC_BUTTON(0).
// Return 1 for it to take the tap over; otherwise the firmware toggles the light.
// relay_set(0, H2_ON / H2_OFF / H2_TOGGLE) switches the light, relay_get(0) reads it, and
// level_set(0, 1..254) sets the brightness. A change of on/off made from outside (hub, another
// device) arrives as H2_EV_RELAY.
#ifndef H2_LIB_LAMP_H
#define H2_LIB_LAMP_H

#include "../h2_rules.h"

#define LAMP_MIREDS_COOL   153      // white LEDs only
#define LAMP_MIREDS_WARM   555      // amber LEDs only

// Colour temperature in mireds (153 cool .. 555 warm).
H2_INLINE long lamp_color_set(long mireds)   { return device(1, mireds, 0, 0); }
H2_INLINE long lamp_color_get(void)          { return device(2, 2, 0, 0); }
H2_INLINE long lamp_level_get(void)          { return device(2, 1, 0, 0); }   // 1..254
H2_INLINE long lamp_battery_mv(void)         { return device(2, 3, 0, 0); }
// Tap sensitivity: threshold in steps of 62.5 mg (1..31, lower = more sensitive); 0 = the
// firmware default. Back to the default when the program is replaced or erased.
H2_INLINE long lamp_tap_threshold(long steps) { return device(3, steps, 0, 0); }
// How often the lamp asks its parent for messages while idle, in milliseconds (250..3000);
// 0 = the firmware default. Shorter reacts faster and uses more battery.
H2_INLINE long lamp_poll_ms(long ms)          { return device(4, ms, 0, 0); }

// Power against responsiveness of the tap. Both go back to the defaults when the program is
// replaced or erased.
//   rate: 0 = 416 Hz (most current), 1 = 208 Hz, 2 = 104 Hz, 3 = 52 Hz low-power (the default).
//         Whether the sensor runs at all is a setting of the lamp (a switch in Home Assistant).
//         A program takes it over by calling this: 0..3 = on at that rate, 4 = off (no taps,
//         least current), 5 = hand it back to the setting. Handed back when the program stops.
//   check: how often the lamp looks whether a tap happened, in ms (20..1000; 0 = default 100).
//          The sensor remembers a tap until it is read, so this is only the reaction time.
H2_INLINE long lamp_tap_rate(long rate)       { return device(5, rate, 0, 0); }
H2_INLINE long lamp_tap_check_ms(long ms)     { return device(6, ms, 0, 0); }
// What counts as a tap. Both go back to the defaults when the program is replaced or erased.
//   detector: 1 = any jolt over the threshold (the sensor's wake-up detector; the default),
//             0 = the sensor's own tap detector (rejects jolts that ring on; on this lamp it
//             misses about half of the real taps).
//   holdoff:  after a tap, further jolts are ignored for this long, in ms (100..3000;
//             0 = default 500), so that one knock on a ringing lamp is one tap.
H2_INLINE long lamp_tap_detector(long which)  { return device(8, which, 0, 0); }
H2_INLINE long lamp_tap_holdoff_ms(long ms)   { return device(9, ms, 0, 0); }
// Antenna switch supply: 0 = only while the radio is on (default), 1 = always (for measuring).
H2_INLINE long lamp_antenna_always(long on)   { return device(7, on, 0, 0); }

#endif
