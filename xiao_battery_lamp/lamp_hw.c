// Hardware of the lamp. See lamp_board.h for the pins and RESEARCH.md for where they come from.
#include <stddef.h>
#include "em_gpio.h"
#include "em_cmu.h"
#include "em_timer.h"
#include "em_i2c.h"
#include "em_iadc.h"
#include "em_prs.h"
#include "sl_udelay.h"
#include "sl_power_manager.h"
#include "lamp_board.h"
#include "lamp_hw.h"
#include "h2_build.h"

#define PWM_HZ 1000

static uint32_t pwm_top;
static bool leds_lit;

static void pwm_init(void)
{
  CMU_ClockEnable(cmuClock_TIMER0, true);
  TIMER_Init_TypeDef init = TIMER_INIT_DEFAULT;
  init.enable = false;
  TIMER_Init(TIMER0, &init);
  TIMER_InitCC_TypeDef cc = TIMER_INITCC_DEFAULT;
  cc.mode = timerCCModePWM;
  TIMER_InitCC(TIMER0, 0, &cc);
  TIMER_InitCC(TIMER0, 1, &cc);
  pwm_top = CMU_ClockFreqGet(cmuClock_TIMER0) / PWM_HZ - 1;
  TIMER_TopSet(TIMER0, pwm_top);
  TIMER_CompareSet(TIMER0, 0, 0);
  TIMER_CompareSet(TIMER0, 1, 0);
  GPIO->TIMERROUTE[0].CC0ROUTE = (LAMP_WHITE_PORT << _GPIO_TIMER_CC0ROUTE_PORT_SHIFT) | (LAMP_WHITE_PIN << _GPIO_TIMER_CC0ROUTE_PIN_SHIFT);
  GPIO->TIMERROUTE[0].CC1ROUTE = (LAMP_AMBER_PORT << _GPIO_TIMER_CC1ROUTE_PORT_SHIFT) | (LAMP_AMBER_PIN << _GPIO_TIMER_CC1ROUTE_PIN_SHIFT);
}

void lamp_hw_set_leds(uint32_t white, uint32_t amber)
{
  bool lit = (white != 0) || (amber != 0);
  if (lit && !leds_lit) {
    // The timer only runs in the lighter sleep mode, so hold the processor there while lit.
    sl_power_manager_add_em_requirement(SL_POWER_MANAGER_EM1);
    TIMER_CompareSet(TIMER0, 0, 0);
    TIMER_CompareSet(TIMER0, 1, 0);
    GPIO->TIMERROUTE[0].ROUTEEN = GPIO_TIMER_ROUTEEN_CC0PEN | GPIO_TIMER_ROUTEEN_CC1PEN;
    TIMER_Enable(TIMER0, true);
  }
  if (lit) {
    TIMER_CompareBufSet(TIMER0, 0, (uint32_t)((uint64_t)(pwm_top + 1) * white / 1000u));
    TIMER_CompareBufSet(TIMER0, 1, (uint32_t)((uint64_t)(pwm_top + 1) * amber / 1000u));
  } else if (leds_lit) {
    // Off: stop the timer and hand the pins back to plain outputs, which are low and stay low in sleep.
    TIMER_Enable(TIMER0, false);
    GPIO->TIMERROUTE[0].ROUTEEN = 0;
    GPIO_PinOutClear(LAMP_WHITE_PORT, LAMP_WHITE_PIN);
    GPIO_PinOutClear(LAMP_AMBER_PORT, LAMP_AMBER_PIN);
    sl_power_manager_remove_em_requirement(SL_POWER_MANAGER_EM1);
  }
  leds_lit = lit;
}

// ---------------------------------------------------------------- battery voltage
static void vbat_init(void)
{
  GPIO_PinModeSet(LAMP_VBAT_EN_PORT, LAMP_VBAT_EN_PIN, gpioModePushPull, 0);
  CMU_ClockEnable(cmuClock_IADC0, true);
  CMU_ClockSelectSet(cmuClock_IADCCLK, cmuSelect_FSRCO);
  IADC_Init_t init = IADC_INIT_DEFAULT;
  IADC_AllConfigs_t configs = IADC_ALLCONFIGS_DEFAULT;
  IADC_InitSingle_t single = IADC_INITSINGLE_DEFAULT;
  IADC_SingleInput_t input = IADC_SINGLEINPUT_DEFAULT;
  init.srcClkPrescale = IADC_calcSrcClkPrescale(IADC0, 20000000, 0);
  configs.configs[0].reference = iadcCfgReferenceInt1V2;
  configs.configs[0].vRef = 1210;
  configs.configs[0].analogGain = iadcCfgAnalogGain0P5x;      // full scale 2.42 V at the pin
  configs.configs[0].adcClkPrescale = IADC_calcAdcClkPrescale(IADC0, 10000000, 0, iadcCfgModeNormal, init.srcClkPrescale);
  input.posInput = iadcPosInputPortDPin4;
  input.negInput = iadcNegInputGnd;
  IADC_init(IADC0, &init, &configs);
  IADC_initSingle(IADC0, &single, &input);
  GPIO->CDBUSALLOC |= GPIO_CDBUSALLOC_CDEVEN0_ADC0;           // PD04 is an even pin on the C/D bus
  IADC0->EN_CLR = IADC_EN_EN;
}

uint32_t lamp_hw_battery_mv(void)
{
  GPIO_PinOutSet(LAMP_VBAT_EN_PORT, LAMP_VBAT_EN_PIN);
  IADC0->EN_SET = IADC_EN_EN;
  sl_udelay_wait(3000);
  IADC_command(IADC0, iadcCmdStartSingle);
  uint32_t guard = 100000;
  while (!(IADC0->STATUS & IADC_STATUS_SINGLEFIFODV) && --guard) {
  }
  uint32_t raw = guard ? IADC_pullSingleFifoResult(IADC0).data : 0;
  IADC0->EN_CLR = IADC_EN_EN;                                 // off between readings, so nothing of it runs in sleep
  GPIO_PinOutClear(LAMP_VBAT_EN_PORT, LAMP_VBAT_EN_PIN);
  return raw * 2u * 2420u / 4095u;                            // the divider halves the cell voltage
}

bool lamp_hw_usb_present(void)
{
#if H2_BENCH
  // The console uses the pin as its input (with a pull-up), so off USB this reads high as
  // well: a bench build always says "USB". The detection can only be tried on a battery build.
  return GPIO_PinInGet(LAMP_CONSOLE_RX_PORT, LAMP_CONSOLE_RX_PIN) != 0;
#else
  // The pin is off to save power. Switch it on with a pull-down for a moment. Measured:
  // the USB chip drives the line high only while a computer has the serial port open.
  // Otherwise the line floats, the same with USB in and with USB out (0x17 read it with a
  // pull-up and saw "high" on the battery too). So this is "a computer is using the console",
  // not "USB is plugged in"; the board gives the processor no other sign of USB.
  GPIO_PinModeSet(LAMP_CONSOLE_RX_PORT, LAMP_CONSOLE_RX_PIN, gpioModeInputPull, 0);
  sl_udelay_wait(200);
  bool high = GPIO_PinInGet(LAMP_CONSOLE_RX_PORT, LAMP_CONSOLE_RX_PIN) != 0;
  GPIO_PinModeSet(LAMP_CONSOLE_RX_PORT, LAMP_CONSOLE_RX_PIN, gpioModeDisabled, 0);
  return high;
#endif
}

// ---------------------------------------------------------------- motion sensor
// Set while a transfer runs, so the tap check in the timer interrupt does not start one in
// the middle of another.
static volatile bool imu_busy;

static bool imu_xfer_guarded(uint16_t flags, uint8_t *a, uint16_t alen, uint8_t *b, uint16_t blen, uint32_t guard);
static bool imu_xfer_raw(uint16_t flags, uint8_t *a, uint16_t alen, uint8_t *b, uint16_t blen)
{
  // a stuck bus must not hold the processor for long
  return imu_xfer_guarded(flags, a, alen, b, blen, 20000u + 400u * (uint32_t)(alen + blen));
}
static bool imu_xfer_guarded(uint16_t flags, uint8_t *a, uint16_t alen, uint8_t *b, uint16_t blen, uint32_t guard)
{
  I2C_TransferSeq_TypeDef seq;
  seq.addr = LAMP_IMU_I2C_ADDR << 1;
  seq.flags = flags;
  seq.buf[0].data = a; seq.buf[0].len = alen;
  seq.buf[1].data = b; seq.buf[1].len = blen;
  I2C_TransferReturn_TypeDef r = I2C_TransferInit(I2C0, &seq);
  while (r == i2cTransferInProgress && --guard) {
    r = I2C_Transfer(I2C0);
  }
  if (r != i2cTransferDone) {
    I2C0->CMD = I2C_CMD_ABORT;
  }
  return r == i2cTransferDone;
}
static bool imu_xfer(uint16_t flags, uint8_t *a, uint16_t alen, uint8_t *b, uint16_t blen)
{
  bool was_busy = imu_busy;
  imu_busy = true;
  bool ok = imu_xfer_raw(flags, a, alen, b, blen);
  imu_busy = was_busy;
  return ok;
}
static bool imu_write(uint8_t reg, uint8_t value)
{
  uint8_t buf[2] = { reg, value };
  return imu_xfer(I2C_FLAG_WRITE, buf, 2, NULL, 0);
}
static bool imu_read(uint8_t reg, uint8_t *data, uint16_t len)
{
  return imu_xfer(I2C_FLAG_WRITE_READ, &reg, 1, data, len);
}

static uint8_t fifo_rate_code;       // output data rate field of CTRL1_XL, as last set

// Per rate: CTRL1_XL (output data rate, +-2 g), CTRL6_C (bit 4 = high-performance mode off),
// INT_DUR2 (quiet and shock windows, which count in samples: about 38 ms shock at every
// rate except 52 Hz, where the shortest is 77 ms).
static const uint8_t TAP_RATES[4][3] = {
  { 0x60, 0x00, 0x06 },   // 416 Hz, high-performance
  { 0x50, 0x10, 0x05 },   // 208 Hz, normal
  { 0x40, 0x10, 0x00 },   // 104 Hz, normal
  { 0x30, 0x10, 0x00 },   // 52 Hz, low-power
};

static bool tap_setup(uint8_t threshold, uint8_t rate);

bool lamp_hw_tap_start(uint8_t threshold, uint8_t rate)
{
  // The tap check in the timer interrupt stays out for the whole set-up, not just each transfer.
  imu_busy = true;
  bool ok = tap_setup(threshold, rate);
  imu_busy = false;
  return ok;
}

static bool tap_setup(uint8_t threshold, uint8_t rate)
{
  if (rate > 3) rate = 0;
  // The sensor and its I2C pull-ups are powered from this pin.
  GPIO_PinModeSet(LAMP_IMU_PWR_PORT, LAMP_IMU_PWR_PIN, gpioModePushPull, 1);
  GPIO_PinModeSet(LAMP_IMU_SDA_PORT, LAMP_IMU_SDA_PIN, gpioModeWiredAnd, 1);
  GPIO_PinModeSet(LAMP_IMU_SCL_PORT, LAMP_IMU_SCL_PIN, gpioModeWiredAnd, 1);
  sl_udelay_wait(40000);                                      // sensor start-up
  CMU_ClockEnable(cmuClock_I2C0, true);
  GPIO->I2CROUTE[0].SDAROUTE = (LAMP_IMU_SDA_PORT << _GPIO_I2C_SDAROUTE_PORT_SHIFT) | (LAMP_IMU_SDA_PIN << _GPIO_I2C_SDAROUTE_PIN_SHIFT);
  GPIO->I2CROUTE[0].SCLROUTE = (LAMP_IMU_SCL_PORT << _GPIO_I2C_SCLROUTE_PORT_SHIFT) | (LAMP_IMU_SCL_PIN << _GPIO_I2C_SCLROUTE_PIN_SHIFT);
  GPIO->I2CROUTE[0].ROUTEEN = GPIO_I2C_ROUTEEN_SDAPEN | GPIO_I2C_ROUTEEN_SCLPEN;
  I2C_Init_TypeDef init = I2C_INIT_DEFAULT;
  init.freq = I2C_FREQ_FAST_MAX;                              // 400 kHz: the tap check is a third as long
  I2C_Init(I2C0, &init);

  uint8_t who = 0;
  if (!imu_read(0x0F, &who, 1) || who != 0x6A) {              // WHO_AM_I of the LSM6DS3TR-C
    return false;
  }
  // Tap detection inside the sensor, flag latched until read (ST application note AN5130).
  fifo_rate_code = (uint8_t)(TAP_RATES[rate][0] >> 4);
  return imu_write(0x15, TAP_RATES[rate][1])                  // CTRL6_C
         && imu_write(0x10, TAP_RATES[rate][0])               // CTRL1_XL
         && imu_write(0x58, 0x8F)                             // TAP_CFG: functions on, tap on X/Y/Z, latched
         && imu_write(0x59, threshold & 0x1F)                 // TAP_THS_6D
         && imu_write(0x5A, TAP_RATES[rate][2])               // INT_DUR2
         && imu_write(0x5B, (uint8_t)((threshold & 0x1F) * 2 > 63 ? 63 : (threshold & 0x1F) * 2))
                                                              // WAKE_UP_THS: single taps only; wake-up threshold in
                                                              // 31.25 mg steps, the same level as the tap threshold
         && imu_write(0x5C, 0x00)                             // WAKE_UP_DUR: one sample over the threshold is enough
         && imu_write(0x5E, 0x60)                             // MD1_CFG: single tap and wake-up to the INT1 pin. The pin
                                                              // is not connected on this board, but without this the
                                                              // sensor does not hold the flags until they are read
                                                              // (measured, see RESEARCH.md)
         && imu_read(0x1B, &who, 1)                           // WAKE_UP_SRC: discard
         && imu_read(0x1C, &who, 1);                          // TAP_SRC: discard a tap latched by the set-up itself
}

void lamp_hw_tap_stop(void)
{
  imu_busy = true;                                            // released by the next lamp_hw_tap_start()
  GPIO->I2CROUTE[0].ROUTEEN = 0;
  GPIO_PinModeSet(LAMP_IMU_SDA_PORT, LAMP_IMU_SDA_PIN, gpioModeDisabled, 0);
  GPIO_PinModeSet(LAMP_IMU_SCL_PORT, LAMP_IMU_SCL_PIN, gpioModeDisabled, 0);
  GPIO_PinOutClear(LAMP_IMU_PWR_PORT, LAMP_IMU_PWR_PIN);
}

static volatile uint8_t wake_source;

uint8_t lamp_hw_wake_source(void)
{
  return wake_source;
}

void lamp_hw_wake_source_clear(void)
{
  wake_source = 0;
}

int lamp_hw_tap_poll_isr(uint8_t *source)
{
  if (imu_busy) {
    return -2;
  }
  uint8_t reg = 0x1B, src[2] = { 0, 0 };                      // WAKE_UP_SRC, TAP_SRC
  // In the interrupt the wait is kept short: a few milliseconds at most with a stuck bus.
  if (!imu_xfer_guarded(I2C_FLAG_WRITE_READ, &reg, 1, src, 2, 1800)) {
    wake_source = 0;
    return -1;
  }
  wake_source = src[0];
  if (!(src[1] & 0x40)) {                                     // bit 6: tap since the last read
    return 0;
  }
  *source = src[1];
  return 1;
}

bool lamp_hw_tap_poll(uint8_t *source)
{
  uint8_t src[2] = { 0, 0 };
  if (!imu_read(0x1B, src, 2)) {                              // WAKE_UP_SRC, TAP_SRC
    wake_source = 0;
    if (source) *source = 0xFF;                               // the sensor did not answer
    return false;
  }
  wake_source = src[0];
  if (!(src[1] & 0x40)) {                                     // bit 6: tap since the last read
    if (source) *source = 0;
    return false;
  }
  if (source) *source = src[1];
  return true;
}

// ---- sample buffer (FIFO) ---------------------------------------------------------------
uint16_t lamp_hw_tap_rate_hz(uint8_t rate)
{
  static const uint16_t HZ[4] = { 416, 208, 104, 52 };
  return HZ[rate & 3];
}

bool lamp_hw_fifo_start(void)
{
  // Continuous mode at the accelerometer's own rate, accelerometer data only, no decimation.
  return imu_write(0x0A, 0x00)                                // FIFO_CTRL5: bypass, which empties it
         && imu_write(0x12, 0x44)                             // CTRL3_C: block data update, address auto-increment
         && imu_write(0x08, 0x01)                             // FIFO_CTRL3: accelerometer, no decimation; no gyro
         && imu_write(0x09, 0x00)                             // FIFO_CTRL4: nothing else
         && imu_write(0x0A, (uint8_t)((fifo_rate_code << 3) | 0x06));   // FIFO_CTRL5: rate, continuous mode
}

void lamp_hw_fifo_stop(void)
{
  (void)imu_write(0x0A, 0x00);
}

int lamp_hw_fifo_read(int16_t *out, int max)
{
  uint8_t status[4];
  if (!imu_read(0x3A, status, 4)) {                           // FIFO_STATUS1..4: unread 16-bit words, pattern
    return -1;
  }
  int words = status[0] | ((status[1] & 0x07) << 8);
  if (words == 0 && !(status[1] & 0x10) && (status[1] & 0x60)) {
    words = 2046;                                             // not empty, but full or overrun: the count wrapped
  }
  // The pattern says which word of a sample comes next (0 = x). After the buffer has
  // overrun it may not be 0: drop words until a sample starts.
  int pattern = (status[2] | ((status[3] & 0x03) << 8)) % 3;
  if (pattern != 0 && words >= 3 - pattern) {
    uint8_t skip[4];
    if (!imu_read(0x3E, skip, (uint16_t)((3 - pattern) * 2))) {
      return -1;
    }
    words -= 3 - pattern;
  }
  int samples = words / 3;
  if (samples > max) samples = max;
  int done = 0;
  while (done < samples) {
    uint8_t raw[60];                                          // 10 samples per transfer
    int n = samples - done;
    if (n > 10) n = 10;
    if (!imu_read(0x3E, raw, (uint16_t)(n * 6))) {            // FIFO_DATA_OUT_L/H, the address wraps between the two
      return done > 0 ? done : -1;
    }
    for (int i = 0; i < n * 3; i++) {
      out[done * 3 + i] = (int16_t)(raw[2 * i] | (raw[2 * i + 1] << 8));
    }
    done += n;
  }
  return done;
}

// True if the sensor still has the tap set-up (it loses it if its supply dips).
bool lamp_hw_tap_configured(void)
{
  uint8_t cfg = 0;
  return imu_read(0x58, &cfg, 1) && cfg == 0x8F;
}

bool lamp_hw_acceleration_mg(int16_t xyz[3])
{
  uint8_t a[6];
  if (!imu_read(0x28, a, 6)) {                                // OUTX_L_XL .. OUTZ_H_XL, 0.061 mg per count
    return false;
  }
  for (int i = 0; i < 3; i++) {
    xyz[i] = (int16_t)((int32_t)(int16_t)(a[2 * i] | (a[2 * i + 1] << 8)) * 61 / 1000);
  }
  return true;
}

// ---------------------------------------------------------------- external flash
static void flash_clock_byte(uint8_t out, uint8_t *in)
{
  uint8_t v = 0;
  for (int i = 7; i >= 0; i--) {
    if (out & (1u << i)) GPIO_PinOutSet(LAMP_FLASH_MOSI_PORT, LAMP_FLASH_MOSI_PIN);
    else GPIO_PinOutClear(LAMP_FLASH_MOSI_PORT, LAMP_FLASH_MOSI_PIN);
    sl_udelay_wait(2);
    GPIO_PinOutSet(LAMP_FLASH_CLK_PORT, LAMP_FLASH_CLK_PIN);
    v = (uint8_t)((v << 1) | GPIO_PinInGet(LAMP_FLASH_MISO_PORT, LAMP_FLASH_MISO_PIN));
    sl_udelay_wait(2);
    GPIO_PinOutClear(LAMP_FLASH_CLK_PORT, LAMP_FLASH_CLK_PIN);
  }
  if (in) *in = v;
}
static void flash_read_id(uint8_t id[3])
{
  GPIO_PinOutClear(LAMP_FLASH_CS_PORT, LAMP_FLASH_CS_PIN);
  flash_clock_byte(0x9F, NULL);
  for (int i = 0; i < 3; i++) flash_clock_byte(0, &id[i]);
  GPIO_PinOutSet(LAMP_FLASH_CS_PORT, LAMP_FLASH_CS_PIN);
}
void lamp_hw_flash_power_down(uint8_t id_before[3], uint8_t id_after[3])
{
  GPIO_PinModeSet(LAMP_FLASH_CS_PORT, LAMP_FLASH_CS_PIN, gpioModePushPull, 1);
  GPIO_PinModeSet(LAMP_FLASH_CLK_PORT, LAMP_FLASH_CLK_PIN, gpioModePushPull, 0);
  GPIO_PinModeSet(LAMP_FLASH_MOSI_PORT, LAMP_FLASH_MOSI_PIN, gpioModePushPull, 0);
  GPIO_PinModeSet(LAMP_FLASH_MISO_PORT, LAMP_FLASH_MISO_PIN, gpioModeInputPull, 1);
  flash_read_id(id_before);
  GPIO_PinOutClear(LAMP_FLASH_CS_PORT, LAMP_FLASH_CS_PIN);
  flash_clock_byte(0xB9, NULL);                               // deep power-down
  GPIO_PinOutSet(LAMP_FLASH_CS_PORT, LAMP_FLASH_CS_PIN);
  sl_udelay_wait(100);
  flash_read_id(id_after);
  // Leave the lines quiet: chip select high (it also has a pull-up), the rest low, no pull on the input.
  GPIO_PinModeSet(LAMP_FLASH_MISO_PORT, LAMP_FLASH_MISO_PIN, gpioModeDisabled, 0);
}

// ---------------------------------------------------------------- antenna switch
// The switch chip is powered from a pin. The radio has two signals that are high exactly
// while its receiver or its transmitter is on; their OR is routed to that pin in hardware
// (PRS), so the switch is powered only then, also in sleep, with no code involved.
static int prs_rx = -1, prs_any = -1;

void lamp_hw_rf_switch(bool gated)
{
  if (gated && prs_any < 0) {
    CMU_ClockEnable(cmuClock_PRS, true);
    prs_rx = PRS_GetFreeChannel(prsTypeAsync);
    if (prs_rx >= 0) {
      PRS_ConnectSignal((unsigned)prs_rx, prsTypeAsync, prsSignalRACL_LNAEN);
      prs_any = PRS_GetFreeChannel(prsTypeAsync);
    }
    if (prs_any >= 0) {
      PRS_ConnectSignal((unsigned)prs_any, prsTypeAsync, prsSignalRACL_PAEN);
      PRS_Combine((unsigned)prs_any, (unsigned)prs_rx, prsLogic_A_OR_B);
    }
  }
  // Only asynchronous channels 0 to 5 can be routed to port B.
  if (gated && prs_any >= 0 && prs_any <= 5) {
    GPIO_PinModeSet(LAMP_RFSW_PWR_PORT, LAMP_RFSW_PWR_PIN, gpioModePushPull, 0);
    PRS_PinOutput((unsigned)prs_any, prsTypeAsync, LAMP_RFSW_PWR_PORT, LAMP_RFSW_PWR_PIN);
  } else {
    if (prs_any >= 0) {
      GPIO->PRSROUTE[0].ROUTEEN &= ~(1u << (prs_any + _GPIO_PRS_ROUTEEN_ASYNCH0PEN_SHIFT));   // pin back to plain GPIO
    }
    GPIO_PinModeSet(LAMP_RFSW_PWR_PORT, LAMP_RFSW_PWR_PIN, gpioModePushPull, 1);
  }
}

// ---------------------------------------------------------------- start
void lamp_hw_init(void)
{
  CMU_ClockEnable(cmuClock_GPIO, true);
  // Gates low before anything else: there are no pull-down resistors on the board.
  GPIO_PinModeSet(LAMP_WHITE_PORT, LAMP_WHITE_PIN, gpioModePushPull, 0);
  GPIO_PinModeSet(LAMP_AMBER_PORT, LAMP_AMBER_PIN, gpioModePushPull, 0);
  // User LED off and left off. (The red charge LED is wired to the charger and only lights on USB power.)
  GPIO_PinModeSet(LAMP_USERLED_PORT, LAMP_USERLED_PIN, gpioModePushPull, 1);
  // Microphone supply off (the board also pulls this low).
  GPIO_PinModeSet(LAMP_MIC_EN_PORT, LAMP_MIC_EN_PIN, gpioModePushPull, 0);
  // Onboard antenna selected; the switch powered only while the radio is on.
  GPIO_PinModeSet(LAMP_RFSW_SEL_PORT, LAMP_RFSW_SEL_PIN, gpioModePushPull, 0);
  lamp_hw_rf_switch(true);
#if !H2_BENCH
  // No console outside bench builds: on battery the USB bridge chip is unpowered, and a
  // driven transmit pin or a pulled-up receive pin would feed current into it.
  GPIO->USARTROUTE[0].ROUTEEN = 0;
  GPIO_PinModeSet(LAMP_CONSOLE_TX_PORT, LAMP_CONSOLE_TX_PIN, gpioModeDisabled, 0);
  GPIO_PinModeSet(LAMP_CONSOLE_RX_PORT, LAMP_CONSOLE_RX_PIN, gpioModeDisabled, 0);
#endif
  pwm_init();
  vbat_init();
}
