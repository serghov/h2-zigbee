#include "app/framework/include/af.h"
#include "app/framework/util/common.h"

#include "h2_rules.h"
#include "h2_rules_zcl.h"

#define MFG_CODE        0x115F
#define CLUSTER_ID      0xFCC0
#define FC_MFG_SPECIFIC 0x04
#define RESP_FC         (0x00 | FC_MFG_SPECIFIC | 0x08 | 0x10)   // global, mfg, to client, no default response
#define CMD_READ            0x00
#define CMD_READ_RESPONSE   0x01
#define CMD_WRITE           0x02
#define CMD_WRITE_RESPONSE  0x04
#define ST_SUCCESS               0x00
#define ST_UNSUPPORTED_ATTRIBUTE 0x86
#define ST_INVALID_VALUE         0x87
#define TYPE_UINT32        0x23
#define TYPE_INT32         0x2B
#define TYPE_OCTET_STRING  0x41

// Defaults for devices without attributes of their own.
__attribute__((weak)) bool h2_rules_zcl_device_attr_get(uint16_t attr_id, uint32_t *value)
{
  (void)attr_id; (void)value;
  return false;
}
__attribute__((weak)) bool h2_rules_zcl_device_attr_set(uint16_t attr_id, uint32_t value, bool *ok)
{
  (void)attr_id; (void)value; (void)ok;
  return false;
}

__attribute__((weak)) int h2_rules_zcl_device_attr_bytes(uint16_t attr_id, uint8_t *out, uint8_t max)
{
  (void)attr_id; (void)out; (void)max;
  return -1;
}

// Value of an unsigned or boolean ZCL type of 1, 2 or 4 bytes; false for anything else.
static bool read_unsigned(uint8_t zcl_type, const uint8_t *data, uint16_t len, uint32_t *value)
{
  uint8_t size = (zcl_type == 0x10 || zcl_type == 0x20 || zcl_type == 0x30) ? 1
                 : (zcl_type == 0x21) ? 2 : (zcl_type == TYPE_UINT32) ? 4 : 0;
  if (size == 0 || len < size) return false;
  *value = 0;
  for (uint8_t i = 0; i < size; i++) *value |= (uint32_t)data[i] << (8 * i);
  return true;
}

static sl_zigbee_aps_frame_t reply_aps_frame(uint8_t endpoint)
{
  sl_zigbee_aps_frame_t aps = {
    .profileId           = HA_PROFILE_ID,
    .clusterId           = CLUSTER_ID,
    .sourceEndpoint      = endpoint,
    .destinationEndpoint = 1,
    .options             = SL_ZIGBEE_AF_DEFAULT_APS_OPTIONS | SL_ZIGBEE_APS_OPTION_ENCRYPTION,
  };
  return aps;
}

static void reply_begin(uint8_t seq_no, uint8_t command)
{
  appResponseLength = 0;
  appResponseData[appResponseLength++] = RESP_FC;
  appResponseData[appResponseLength++] = (uint8_t)(MFG_CODE & 0xFF);
  appResponseData[appResponseLength++] = (uint8_t)(MFG_CODE >> 8);
  appResponseData[appResponseLength++] = seq_no;
  appResponseData[appResponseLength++] = command;
}

static void reply_send(uint8_t endpoint, uint16_t dest_node)
{
  sl_zigbee_aps_frame_t aps = reply_aps_frame(endpoint);
  sl_zigbee_af_send_unicast(SL_ZIGBEE_OUTGOING_DIRECT, dest_node, &aps, appResponseLength, appResponseData);
}

bool h2_rules_zcl_message(uint8_t endpoint, uint16_t source_node, const uint8_t *msg, uint16_t msg_len)
{
  if (msg_len < 5) return false;
  if ((msg[0] & 0x03) != 0x00 || !(msg[0] & FC_MFG_SPECIFIC)) return false;
  if ((msg[0] & 0x08) != 0) return false;                     // only requests, not replies
  if ((msg[1] | ((uint16_t)msg[2] << 8)) != MFG_CODE) return false;

  uint8_t seq_no = msg[3];
  const uint8_t *payload = &msg[5];
  uint16_t payload_len = (uint16_t)(msg_len - 5);

  if (msg[4] == CMD_WRITE) {             // one attribute per write
    if (payload_len < 3) return false;
    uint16_t attr_id = (uint16_t)(payload[0] | ((uint16_t)payload[1] << 8));
    bool ok = false;
    bool known = h2_rules_attr_write(attr_id, payload[2], &payload[3], (uint16_t)(payload_len - 3), &ok);
    if (!known) {
      uint32_t value;
      if (read_unsigned(payload[2], &payload[3], (uint16_t)(payload_len - 3), &value)) {
        known = h2_rules_zcl_device_attr_set(attr_id, value, &ok);
      } else {
        uint32_t current;
        known = h2_rules_zcl_device_attr_get(attr_id, &current);      // ours, but the wrong type: refused
      }
    }
    reply_begin(seq_no, CMD_WRITE_RESPONSE);
    appResponseData[appResponseLength++] = !known ? ST_UNSUPPORTED_ATTRIBUTE
                                           : (ok ? ST_SUCCESS : ST_INVALID_VALUE);
    if (!known || !ok) {
      appResponseData[appResponseLength++] = (uint8_t)(attr_id & 0xFF);
      appResponseData[appResponseLength++] = (uint8_t)(attr_id >> 8);
    }
    reply_send(endpoint, source_node);
    return true;
  }
  if (msg[4] != CMD_READ) return false;

  reply_begin(seq_no, CMD_READ_RESPONSE);
  sl_zigbee_aps_frame_t aps = reply_aps_frame(endpoint);
  uint16_t limit = sl_zigbee_af_maximum_aps_payload_length(SL_ZIGBEE_OUTGOING_DIRECT, source_node, &aps);
  if (limit > SL_ZIGBEE_AF_RESPONSE_BUFFER_LEN) limit = SL_ZIGBEE_AF_RESPONSE_BUFFER_LEN;

  for (uint16_t off = 0; off + 2 <= payload_len; off += 2) {
    uint16_t attr_id = (uint16_t)(payload[off] | ((uint16_t)payload[off + 1] << 8));
    // Largest plain record: 2 (id) + 1 (status) + 1 (type) + 4 (value). What does not fit is
    // left out; the reader asks for it again.
    if (appResponseLength + 8 > limit) break;
    appResponseData[appResponseLength++] = (uint8_t)(attr_id & 0xFF);
    appResponseData[appResponseLength++] = (uint8_t)(attr_id >> 8);

    if (attr_id == H2_RULES_ATTR_DATA) {                      // the installed program, a piece per read
      // status, type, string length, then the piece: 2 bytes of offset and the data
      if (appResponseLength + 3 + 2 + H2_RULES_READ_CHUNK > limit) {
        appResponseLength -= 2;
        break;
      }
      appResponseData[appResponseLength++] = ST_SUCCESS;
      appResponseData[appResponseLength++] = TYPE_OCTET_STRING;
      uint8_t n = h2_rules_read_chunk(&appResponseData[appResponseLength + 1], 2 + H2_RULES_READ_CHUNK);
      appResponseData[appResponseLength++] = n;
      appResponseLength += n;
      continue;
    }
    if (appResponseLength + 3 + H2_RULES_ZCL_DEVICE_BYTES_MAX <= limit) {
      int n = h2_rules_zcl_device_attr_bytes(attr_id, &appResponseData[appResponseLength + 3], H2_RULES_ZCL_DEVICE_BYTES_MAX);
      if (n >= 0) {
        appResponseData[appResponseLength++] = ST_SUCCESS;
        appResponseData[appResponseLength++] = TYPE_OCTET_STRING;
        appResponseData[appResponseLength++] = (uint8_t)n;
        appResponseLength += (uint16_t)n;
        continue;
      }
    }
    uint32_t value;
    if (h2_rules_attr_get(attr_id, &value) || h2_rules_zcl_device_attr_get(attr_id, &value)) {
      appResponseData[appResponseLength++] = ST_SUCCESS;
      // Rule variables are signed; the rest are bit fields or counts.
      appResponseData[appResponseLength++] =
        (attr_id >= H2_RULES_ATTR_VAR0 && attr_id < H2_RULES_ATTR_VAR0 + H2_RULES_VARS)
        ? TYPE_INT32 : TYPE_UINT32;
      memcpy(&appResponseData[appResponseLength], &value, 4);
      appResponseLength += 4;
    } else {
      appResponseData[appResponseLength++] = ST_UNSUPPORTED_ATTRIBUTE;
    }
  }
  reply_send(endpoint, source_node);
  return true;
}
