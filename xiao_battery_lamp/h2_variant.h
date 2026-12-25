// What the shared code in ../common needs to know about this device (the battery lamp).
#ifndef H2_VARIANT_H
#define H2_VARIANT_H

#define H2_SWITCH_GANG_COUNT   1      // the light is "relay 0" for rule programs
#define H2_HAS_RELAY           0
#define H2_HAS_DIMMER          0
// A program may go through a window of raw sensor samples (up to 128 samples, three axes, one
// host call per value), which does not fit the 4000 instructions the switches allow per event.
#define H2_RULES_BUDGET_INSTRUCTIONS 60000
#define H2_HAS_WALL_MODULE     0
#define H2_HAS_LED_ENDPOINTS   0
#define H2_HAS_RULES           1

// The start-up event of a rule program comes this long after start (500 ms on the switches).
// Short here, because the lamp waits for it before it decides whether to light up.
#define BOOT_EVENT_DELAY_MS    50

// Safe mode (../common/h2_safe.h): the lamp is switched at its supply all the time, so boots
// after a power-up do not count towards it. A start counts as healthy after 60 s (it was 10 s
// until 0x12: the restart loop of the failed update, one restart every 39 s, never counted).
#define H2_SAFE_POWER_WEIGHT   0
#define H2_SAFE_HEALTHY_S      60

#endif // H2_VARIANT_H
