// Battery desk lamp on a XIAO MG24 Sense: Zigbee colour-temperature light, sleepy end device.
// One endpoint with On/Off, Level Control and Colour Control (colour temperature only);
// a tap on the lamp toggles it. See RESEARCH.md.
#include "app/framework/include/af.h"
#include "network-steering.h"
#include "slot-manager.h"
#include "lamp_hw.h"

// The OTA build step reads this line (common/create_ota.cmake), hence the shared name.
#define H2_FIRMWARE_VERSION  0x00000001  // increment for each OTA release
#define LAMP_MANUFACTURER_ID 0x115F      // same as the H2 images, so the same OTA setup serves both
#define LAMP_IMAGE_TYPE_ID   0x4C50

#define LAMP_ENDPOINT        1
#define MIREDS_COOL          153         // white LEDs only
#define MIREDS_WARM          555         // amber LEDs only
#define TAP_THRESHOLD        8           // 62.5 mg steps
#define TAP_POLL_MS          50
#define STATUS_PERIOD_MS     60000
#define JOIN_RETRY_MS        10000

extern sl_zigbee_af_status_t sl_zigbee_af_on_off_cluster_set_value_cb(uint8_t endpoint, uint8_t command, bool initiatedByLevelChange);

static sl_zigbee_af_event_t tap_event, status_event, join_event;
static bool tap_ready;

// ---------------------------------------------------------------- light output
// Zigbee state -> the two LED channels. Level is made quadratic so the low end is usable.
// Colour: both channels full in the middle of the range, one fading out towards each end.
static void apply_light(void)
{
  bool on = false;
  uint8_t level = 0;
  uint16_t mireds = (MIREDS_COOL + MIREDS_WARM) / 2;
  sl_zigbee_af_read_server_attribute(LAMP_ENDPOINT, ZCL_ON_OFF_CLUSTER_ID, ZCL_ON_OFF_ATTRIBUTE_ID, (uint8_t *)&on, sizeof(on));
  sl_zigbee_af_read_server_attribute(LAMP_ENDPOINT, ZCL_LEVEL_CONTROL_CLUSTER_ID, ZCL_CURRENT_LEVEL_ATTRIBUTE_ID, &level, sizeof(level));
  sl_zigbee_af_read_server_attribute(LAMP_ENDPOINT, ZCL_COLOR_CONTROL_CLUSTER_ID, ZCL_COLOR_CONTROL_COLOR_TEMPERATURE_ATTRIBUTE_ID, (uint8_t *)&mireds, sizeof(mireds));
  if (!on || level == 0) {
    lamp_hw_set_leds(0, 0);
    return;
  }
  if (mireds < MIREDS_COOL) mireds = MIREDS_COOL;
  if (mireds > MIREDS_WARM) mireds = MIREDS_WARM;
  uint32_t warm = (uint32_t)(mireds - MIREDS_COOL) * 2000u / (MIREDS_WARM - MIREDS_COOL);   // 0..2000
  uint32_t amber = warm > 1000 ? 1000 : warm;
  uint32_t white = warm < 1000 ? 1000 : 2000 - warm;
  uint32_t bright = (uint32_t)level * level * 1000u / (254u * 254u);                          // 0..1000
  if (bright == 0) bright = 1;
  white = white * bright / 1000u;
  amber = amber * bright / 1000u;
  if (white == 0 && amber == 0) white = 1;
  lamp_hw_set_leds(white, amber);
}

void sl_zigbee_af_post_attribute_change_cb(uint8_t endpoint, sl_zigbee_af_cluster_id_t clusterId,
                                           sl_zigbee_af_attribute_id_t attributeId, uint8_t mask,
                                           uint16_t manufacturerCode, uint8_t type, uint8_t size, uint8_t *value)
{
  (void)attributeId; (void)manufacturerCode; (void)type; (void)size; (void)value;
  if (endpoint == LAMP_ENDPOINT && mask == CLUSTER_MASK_SERVER
      && (clusterId == ZCL_ON_OFF_CLUSTER_ID || clusterId == ZCL_LEVEL_CONTROL_CLUSTER_ID
          || clusterId == ZCL_COLOR_CONTROL_CLUSTER_ID)) {
    apply_light();
  }
}

void sl_zigbee_af_on_off_cluster_server_post_init_cb(uint8_t endpoint)
{
  (void)endpoint;
  apply_light();
}

// ---------------------------------------------------------------- tap control
static void tap_event_handler(sl_zigbee_af_event_t *event)
{
  uint8_t source;
  if (lamp_hw_tap_poll(&source)) {
    sl_zigbee_app_debug_println("tap 0x%02X -> toggle", source);
    sl_zigbee_af_on_off_cluster_set_value_cb(LAMP_ENDPOINT, ZCL_TOGGLE_COMMAND_ID, false);
  }
  sl_zigbee_af_event_set_delay_ms(event, TAP_POLL_MS);
}

// ---------------------------------------------------------------- network
static void join_event_handler(sl_zigbee_af_event_t *event)
{
  (void)event;
  if (sl_zigbee_af_network_state() == SL_ZIGBEE_NO_NETWORK) {
    sl_status_t status = sl_zigbee_af_network_steering_start();
    sl_zigbee_app_debug_println("join: steering start 0x%04X", (unsigned)status);
  }
}

void sl_zigbee_af_network_steering_complete_cb(sl_status_t status, uint8_t totalBeacons, uint8_t joinAttempts, uint8_t finalState)
{
  sl_zigbee_app_debug_println("join: done 0x%04X, beacons %d, attempts %d, state %d", (unsigned)status, totalBeacons, joinAttempts, finalState);
  if (status != SL_STATUS_OK) {
    sl_zigbee_af_event_set_delay_ms(&join_event, JOIN_RETRY_MS);
  }
}

void sl_zigbee_af_stack_status_cb(sl_status_t status)
{
  sl_zigbee_app_debug_println("stack status 0x%04X", (unsigned)status);
  if (status == SL_STATUS_NETWORK_UP) {
    sl_zigbee_af_ota_client_start_cb();
  } else if (status == SL_STATUS_NETWORK_DOWN && sl_zigbee_af_network_state() == SL_ZIGBEE_NO_NETWORK) {
    sl_zigbee_af_event_set_delay_ms(&join_event, JOIN_RETRY_MS);
  }
}

void sl_zigbee_af_radio_needs_calibrating_cb(void)
{
  sl_mac_calibrate_current_channel();
}

// ---------------------------------------------------------------- status
static void status_event_handler(sl_zigbee_af_event_t *event)
{
  int16_t xyz[3] = { 0, 0, 0 };
  lamp_hw_acceleration_mg(xyz);
  sl_zigbee_app_debug_println("battery %lu mV, network state %d, acceleration %d %d %d mg",
                              (unsigned long)lamp_hw_battery_mv(), sl_zigbee_af_network_state(), xyz[0], xyz[1], xyz[2]);
  sl_zigbee_af_event_set_delay_ms(event, STATUS_PERIOD_MS);
}

// ---------------------------------------------------------------- start
void sl_zigbee_af_main_init_cb(void)
{
  lamp_hw_init();
  uint8_t before[3], after[3];
  lamp_hw_flash_power_down(before, after);
  tap_ready = lamp_hw_tap_start(TAP_THRESHOLD);
  sl_zigbee_app_debug_println("\r\nxiao_battery_lamp 0x%08X: battery %lu mV, flash %02X%02X%02X -> %02X%02X%02X, tap sensor %s",
                              H2_FIRMWARE_VERSION, (unsigned long)lamp_hw_battery_mv(),
                              before[0], before[1], before[2], after[0], after[1], after[2], tap_ready ? "ok" : "MISSING");

  sl_zigbee_af_event_init(&tap_event, tap_event_handler);
  sl_zigbee_af_event_init(&status_event, status_event_handler);
  sl_zigbee_af_event_init(&join_event, join_event_handler);
  if (tap_ready) {
    sl_zigbee_af_event_set_delay_ms(&tap_event, TAP_POLL_MS);
  }
  sl_zigbee_af_event_set_delay_ms(&status_event, 5000);
  sl_zigbee_af_event_set_delay_ms(&join_event, 1000);
}

// ---------------------------------------------------------------- OTA
void sl_zigbee_af_ota_client_bootload_cb(const sl_zigbee_af_ota_image_id_t *id)
{
  (void)id;
  sl_util_af_slot_manager_boot_slot(0);
}

void sl_zigbee_af_ota_client_version_info_cb(sl_zigbee_af_ota_image_id_t *currentImageInfo, uint16_t *hardwareVersion)
{
  if (currentImageInfo != NULL) {
    memset(currentImageInfo, 0, sizeof(sl_zigbee_af_ota_image_id_t));
    currentImageInfo->manufacturerId  = LAMP_MANUFACTURER_ID;
    currentImageInfo->imageTypeId     = LAMP_IMAGE_TYPE_ID;
    currentImageInfo->firmwareVersion = H2_FIRMWARE_VERSION;
  }
  if (hardwareVersion != NULL) {
    *hardwareVersion = 0xFFFF;
  }
}
