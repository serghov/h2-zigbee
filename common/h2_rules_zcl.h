#ifndef H2_RULES_ZCL_H
#define H2_RULES_ZCL_H
// The rule engine's attributes (h2_rules.h) over Zigbee, by themselves: manufacturer-specific
// Read Attributes and Write Attributes on the Aqara cluster 0xFCC0. For devices that have no
// other attributes on that cluster. The H2 variants serve the same attributes from h2_opple.c
// together with their own.
#include <stdint.h>
#include <stdbool.h>

// Call from sl_zigbee_af_pre_message_received_cb() for messages on cluster 0xFCC0, in normal
// and in safe mode. Returns true if the message was answered.
bool h2_rules_zcl_message(uint8_t endpoint, uint16_t source_node, const uint8_t *msg, uint16_t msg_len);

// Optional: attributes of the device itself on the same cluster (unsigned, up to 32 bits),
// served next to the rule attributes. Return false for an attribute that is not yours.
// For a write, *ok says whether the value was accepted.
bool h2_rules_zcl_device_attr_get(uint16_t attr_id, uint32_t *value);
bool h2_rules_zcl_device_attr_set(uint16_t attr_id, uint32_t value, bool *ok);
// Optional: a device attribute read as an octet string (for data read out piece by piece).
// Writes up to max bytes to out and returns the length; a negative value means "not mine".
#define H2_RULES_ZCL_DEVICE_BYTES_MAX  50
int h2_rules_zcl_device_attr_bytes(uint16_t attr_id, uint8_t *out, uint8_t max);

#endif
