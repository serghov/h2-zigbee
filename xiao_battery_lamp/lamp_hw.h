// Hardware of the lamp: LED channels, battery voltage, motion sensor, external flash, antenna switch.
#ifndef LAMP_HW_H
#define LAMP_HW_H

#include <stdbool.h>
#include <stdint.h>

// Gates low, unused parts of the board switched off, antenna switch set. Call first thing at start.
void lamp_hw_init(void);

// LED channels, each 0 (off) to 1000 (full duty). While either is above zero the processor is
// kept out of the sleep modes that would stop the PWM timer.
void lamp_hw_set_leds(uint32_t white, uint32_t amber);

// Cell voltage in millivolts, 0 if the conversion did not finish.
uint32_t lamp_hw_battery_mv(void);
// True while a computer on the XIAO's USB socket has the serial port open (the only sign of
// USB the board gives: plugged in with the port closed looks the same as unplugged).
bool lamp_hw_usb_present(void);

// Motion sensor. Start returns false if the sensor does not answer.
// rate: how fast the sensor samples, which sets its current and how well it catches taps:
//   0 = 416 Hz high-performance (about 150 uA by the datasheet), 1 = 208 Hz, 2 = 104 Hz,
//   3 = 52 Hz low-power (a few tens of uA).
bool lamp_hw_tap_start(uint8_t threshold, uint8_t rate);   // threshold in 62.5 mg steps
void lamp_hw_tap_stop(void);                     // sensor unpowered (a diagnostic: no taps)
// The same check for use in an interrupt handler: returns 1 tap (source set), 0 no tap,
// -1 sensor did not answer, -2 skipped because the main code is using the sensor right now.
int lamp_hw_tap_poll_isr(uint8_t *source);
// The sensor's simpler wake-up detector runs next to its tap detector: any jolt over the
// same threshold, with no rules about what follows. Both flags are read together; after a
// check that returned >= 0 this gives the wake-up source byte of that check (bit 3 set = a
// jolt since the last check, bits 2..0 = which axes), also from the interrupt.
uint8_t lamp_hw_wake_source(void);
void lamp_hw_wake_source_clear(void);
bool lamp_hw_tap_poll(uint8_t *source);          // true if a tap happened since the last call; on false,
                                                 // *source is 0xFF if the sensor did not answer, else 0
bool lamp_hw_tap_configured(void);               // false if the sensor lost its set-up or does not answer
bool lamp_hw_acceleration_mg(int16_t xyz[3]);

// The sensor's own sample buffer (FIFO), for recording a time series of the acceleration.
// The sensor fills it at its sample rate (the rate given to lamp_hw_tap_start) and keeps the
// newest samples when it is full (about 680 of them); the lamp empties it a few times a second.
bool lamp_hw_fifo_start(void);
void lamp_hw_fifo_stop(void);
// Read up to max complete samples (x, y, z each, raw: 0.061 mg per count) into out.
// Returns the number of samples read, or -1 if the sensor did not answer.
int lamp_hw_fifo_read(int16_t *out, int max);
uint16_t lamp_hw_tap_rate_hz(uint8_t rate);      // sample rate in Hz for a rate number 0..3

// Antenna switch supply. gated = powered by the radio itself, only while it receives or
// transmits (the default); not gated = powered all the time.
void lamp_hw_rf_switch(bool gated);

// External SPI flash: read its ID, send it to deep power-down, read again.
void lamp_hw_flash_power_down(uint8_t id_before[3], uint8_t id_after[3]);

#endif
