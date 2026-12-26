// Header for H2 rule programs. Compile with:
//   clang -target bpf -mcpu=v4 -O2 -c rules.c -o rules.o        (or use rules/h2rules.py)
//
// A rule program is one function, on_event(), called for every event. Return 1 if the
// program handled the event (the firmware then skips its built-in behaviour for it), or 0
// to let the firmware do what it normally does.
//
// On the 2- and 4-button switch the firmware acts on a button the moment it goes down
// (relay or bound lights), before any click is known. To take a button over, return 1 for
// its PRESS event; the firmware then stays out of that whole gesture and only the program
// acts on SINGLE, DOUBLE, HOLD and HOLD_RELEASE. Buttons there are numbered
// gang * 2 + side (0 = up, 1 = down); a double click always follows a single click, and
// triple clicks and max_clicks() do not apply. See examples/switch_demo.c.
//
// What the firmware's interpreter provides: functions of the file calling each other
// (up to five calls deep, 128 bytes of stack per call), and constant data ('static const'
// tables and strings). Not provided: writable global variables. Keep state with
// var_get()/var_set().
#ifndef H2_RULES_H
#define H2_RULES_H

// Marks the helper functions of rule files and headers. The compiler is free to keep a
// helper as a real function and call it; nothing forces inlining any more.
#define H2_INLINE static inline

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef int            s32;

// ---- events ---------------------------------------------------------------------------
struct h2_event {
  u8  source;      // H2_SRC_*
  u8  type;        // H2_EV_*
  s32 value;       // knob steps (signed), timer id, ...
  u32 millis;      // time since boot
  u16 cluster;     // H2_EV_REPORT: the cluster and attribute that was reported
  u16 attr;
};

#define H2_SRC_BUTTON(n)   (n)        // buttons 0..7 (the dimmer's knob button is 0)
#define H2_SRC_KNOB        16
#define H2_SRC_TIMER       32
#define H2_SRC_SYSTEM      48
#define H2_SRC_REMOTE(n)   (64 + (n)) // another device, n = 0..7 in order of first report
#define H2_IS_REMOTE(s)    ((s) >= 64 && (s) < 72)

#define H2_EV_PRESS         1         // went down
#define H2_EV_RELEASE       2         // came up
#define H2_EV_SINGLE        3         // one click
#define H2_EV_DOUBLE        4         // needs max_clicks(button, 2, ...) or more
#define H2_EV_TRIPLE        5         // needs max_clicks(button, 3, ...)
#define H2_EV_HOLD          6         // held past the hold threshold
#define H2_EV_HOLD_RELEASE  7         // released after a hold
#define H2_EV_ROTATE        8         // knob: value = steps, positive clockwise
#define H2_EV_TIMER         9         // value = timer id
#define H2_EV_BOOT         10         // once after start-up, and after a program is installed
#define H2_EV_ROTATE_PRESSED 11       // knob turned while pressed: value = steps
#define H2_EV_VAR          12         // source H2_SRC_SYSTEM: a public variable was written
                                      // from outside; value = its index (read it with var_get)
#define H2_EV_TRIGGER      13         // source H2_SRC_SYSTEM: a trigger arrived; value = its number
#define H2_EV_REPORT       14         // source H2_SRC_REMOTE(n): that device's attribute
                                      // ev->cluster / ev->attr now has the value ev->value
#define H2_EV_FOUND        16         // source H2_SRC_REMOTE(n): that device is known from now on.
                                      // value 0: it was heard (answered a read, or reported);
                                      // value 1: the hub bound this switch to it (firmware
                                      // 0x93 / 0x6F or later; 0 before that)
#define H2_EV_POWER        18         // battery lamp only. source H2_SRC_SYSTEM: the lamp was switched on at its
                                      // supply; value = 1 if the light was on when it lost power. Return 1 after
                                      // setting the light yourself; with 0 the Zigbee start-up settings apply.
#define H2_EV_JOLT         19         // battery lamp only, after lamp_jolt_window(). source H2_SRC_BUTTON(0): the
                                      // tap sensor felt a jolt; value = samples in the window (lib/lamp.h).
                                      // Return 0 and it counts as a tap (H2_EV_SINGLE follows); return 1 and
                                      // nothing more happens.
#define H2_EV_RELAY        17         // switches only. source H2_SRC_SYSTEM: something other than this program
                                      // switched a relay (hub, binding); value = the relay.
                                      // Radio messages here come from the small allowance.
#define H2_EV_LOST         15         // source H2_SRC_REMOTE(n): that device is gone (silent for
                                      // an hour, or back under a new number): forget its state

// ---- host functions ----------------------------------------------------------------------
#define H2_FN(id, ret, name, ...) static ret (*name)(__VA_ARGS__) = (void *)id

#define H2_OFF     0
#define H2_ON      1
#define H2_TOGGLE  2

// Public variables: the hub (or anything on the network) can read and write the variables
// a program declares public, each as attribute 0xFFA0 + index on the Aqara cluster. Call
// var_public() on H2_EV_BOOT. A write with a new value raises H2_EV_VAR; when the program
// itself changes a public variable, the switch reports it to the hub. Writing attribute
// 0xFFB0 raises H2_EV_TRIGGER. Radio messages sent while handling these two events come
// from a small allowance (about 4 per 10 s); use them to update state and LEDs, not to
// send commands.
// A device that the hub has bound this switch to (the hub's ordinary "bind" between the two
// devices) is known from the start: it shows up as H2_EV_FOUND shortly after H2_EV_BOOT
// without having to answer anything. Use this for devices that never hear a group message,
// such as a battery device that sleeps. (Firmware 0x8E / 0x62 or later, plates only.)
// State of other devices. group_read() asks all members of a group for a value. Each
// device that answers shows up as H2_EV_FOUND; report_here() then asks it to send its
// changes of a cluster to this switch from then on, so the lamps keep the switch informed
// whoever switches them. Nothing has to be bound on the hub. (lib/sync.h does all this.) Name the attributes of interest with watch() on H2_EV_BOOT (at
// most 4); each change then arrives as H2_EV_REPORT, only when the value differs from the
// last one delivered, and at most every 250 ms per device and attribute. Treat a report
// as news about the state: update variables and LEDs. Radio messages sent while handling
// one come from the same small allowance as for H2_EV_VAR.
// Send any ZCL command. dest is H2_TO_GROUP(group) or H2_TO_DEVICE(n) for a device that
// has reported here (n as in H2_SRC_REMOTE(n)). Add H2_ZCL_GENERAL to the command for the
// general commands every cluster has (0x00 read attributes, 0x06 configure reporting, ...);
// without it the command is one of the cluster's own, as with zcl_group().
#define H2_TO_GROUP(g)     (g)
#define H2_TO_DEVICE(n)    (0x10000 + (n))
#define H2_ZCL_GENERAL     0x100
H2_FN(17, long, zcl_send,     long dest, long cluster, long command, const void *payload, long len);

H2_FN(15, long, watch,        long cluster, long attr);
H2_FN(18, long, report_here,  long device, long cluster);             // device n as in H2_SRC_REMOTE(n)
H2_FN(16, long, group_read,   long group, long cluster, long attr);

H2_FN(14, long, var_public,   long mask);                              // bit n = variable n is public
H2_FN( 1, long, relay_set,    long gang, long mode);                  // H2_OFF / H2_ON / H2_TOGGLE
H2_FN( 2, long, relay_get,    long gang);                             // 1 if on
H2_FN( 3, long, level_set,    long gang, long level);                 // dimmer output level 1..254
H2_FN( 4, long, scene_recall, long group, long scene);                // Recall Scene to a group
H2_FN( 5, long, zcl_group,    long group, long cluster, long command, const void *payload, long len);
H2_FN( 6, long, led_set,      long led, long red, long blue);         // 0..255 each; LED becomes manual
H2_FN( 7, long, led_release,  long led);                              // back to the normal indicator
H2_FN( 8, long, var_get,      long index);                            // 16 variables, zero at boot
H2_FN( 9, long, var_set,      long index, long value);
H2_FN(10, long, timer_start,  long id, long milliseconds);            // H2_EV_TIMER later; restarts if running
H2_FN(11, long, timer_stop,   long id);
H2_FN(12, long, log_value,    long tag, long value);                  // debug print on the bench console
// Multi-click detection for a button; call it on H2_EV_BOOT. clicks = 1 (default), 2 or 3.
//   wait = H2_CLICKS_INSTANT  every click is reported at once: SINGLE, then DOUBLE for a
//                             second click within 300 ms, then TRIPLE. Nothing is delayed,
//                             but a DOUBLE always follows a SINGLE.
//   wait = H2_CLICKS_WAIT     one event per gesture, 300 ms after the last click. A DOUBLE
//                             arrives alone, but a SINGLE is delayed by 300 ms.
#define H2_CLICKS_INSTANT  0
#define H2_CLICKS_WAIT     1
H2_FN(13, long, max_clicks,   long button, long clicks, long wait);
// How long a press is held before it counts as HOLD, and how long a second click may
// follow for DOUBLE, in milliseconds (hold 150..3000, double 100..1000; 0 = the default,
// 300 each). For all buttons; back to the defaults when the program is replaced. The
// hold time also applies to the long press that starts joining while off the network.
H2_FN(19, long, press_times,  long hold_ms, long double_ms);

// Functions that only one kind of device has; -1 if this device does not have the function.
// Use the named wrappers of the device's header (for the battery lamp: lib/lamp.h).
H2_FN(20, long, device,       long function, long a, long b, long c);

// ---- for the Home Assistant panel ----------------------------------------------------------
// These say what the panel shows for a program besides its source. They compile to
// nothing: the panel reads them from the source text. Write them at file level, without a
// semicolon, one per line.
//
//   H2_PANEL_VAR(index, "Label", "names")
//       A public variable (declare it with var_public as well). "names" gives its values
//       names, separated by | and counted from 0: "off|half|full". With "" the panel shows
//       the number. The panel shows the value and can write it (H2_EV_VAR in the program).
//   H2_PANEL_ACTION(number, "Label")
//       A button. Pressing it raises H2_EV_TRIGGER with this number (ev->value) in the
//       program. Remember that radio messages sent for a trigger, and by timers started
//       for one, come from the small allowance (4, then one per 2.5 s).
//
// index and number may be a number or a name given a number with #define in the same file.
#define H2_PANEL_VAR(index, label, names)
#define H2_PANEL_ACTION(number, label)

int on_event(struct h2_event *ev);

#endif // H2_RULES_H
