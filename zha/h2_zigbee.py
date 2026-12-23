"""ZHA quirk for the h2-zigbee custom firmware on the Aqara H2 EU dimmer and switches.

The firmware reports manufacturer "h2-zigbee" and the stock model (dimmer
"lumi.switch.agl011", switch "lumi.switch.agl009" / "lumi.switch.agl010"),
so ZHA's own quirk for the stock firmware (manufacturer "Aqara") does not apply.
Copy this file into the directory named by `zha: custom_quirks_path:`.
"""

from zigpy import types as t
from zigpy.profiles import zha
from zigpy.zcl.clusters.general import DeviceTemperature
from zigpy.zcl.clusters.homeautomation import ElectricalMeasurement
from zigpy.zcl.clusters.smartenergy import Metering
from zigpy.zcl.foundation import BaseAttributeDefs, ZCLAttributeDef

from zhaquirks.builder import QuirkBuilder
from zhaquirks.xiaomi import (
    DeviceTemperatureCluster,
    ElectricalMeasurementCluster,
    MeteringCluster,
    XiaomiAqaraE1Cluster,
)


class HexBytes(t.LVBytes):
    """Octet string that can also be given as a hex string.

    Home Assistant's `zha.set_zigbee_cluster_attribute` action only passes numbers and
    strings, so rule program chunks are written as hex text, and read back as hex text.
    """

    def __new__(cls, value=b""):
        if isinstance(value, str):
            value = bytes.fromhex(value)
        return super().__new__(cls, value)

    def __str__(self):
        # What Home Assistant hands out when the attribute is read: hex text, like on writing.
        return bytes(self).hex()

    __repr__ = __str__


def _attr(attr_id, attr_type, access="rw"):
    return ZCLAttributeDef(id=attr_id, type=attr_type, access=access, is_manufacturer_specific=True)


def _is_demand_entity(entity):
    """The metering cluster's "instantaneous demand" sensor duplicates the power sensor."""
    return not str(getattr(entity, "unique_id", "")).endswith("summation_delivered")


class H2ElectricalMeasurement(ElectricalMeasurementCluster):
    """Local electrical measurement: power in 0.1 W, current in mA, voltage in V."""

    _CONSTANT_ATTRIBUTES = {
        **ElectricalMeasurementCluster._CONSTANT_ATTRIBUTES,
        ElectricalMeasurement.AttributeDefs.ac_current_multiplier.id: 1,
        ElectricalMeasurement.AttributeDefs.ac_current_divisor.id: 1000,
    }


class H2Cluster(XiaomiAqaraE1Cluster):
    """Aqara manufacturer cluster (0xFCC0) with the h2-zigbee additions."""

    # The firmware reports its measurements as single attributes on this cluster, as the
    # stock firmware does. They are passed on to standard clusters that exist only in
    # Home Assistant, which gives the usual power, energy, current and temperature sensors.
    ATTR_TEMPERATURE = 0x0003   # whole degrees Celsius, signed
    ATTR_ENERGY = 0x0095        # kWh
    ATTR_VOLTAGE = 0x0096       # volts x 100 (dimmer only)
    ATTR_CURRENT = 0x0097       # mA
    ATTR_POWER = 0x0098         # W

    def _update_attribute(self, attrid, value):
        super()._update_attribute(attrid, value)
        attr_id = attrid if isinstance(attrid, int) else getattr(attrid, "id", None)
        if value is None or attr_id is None:
            return
        ep = self.endpoint
        try:
            if attr_id == self.ATTR_POWER:
                ep.electrical_measurement.update_attribute(
                    ElectricalMeasurement.AttributeDefs.active_power.id, round(value * 10)
                )
            elif attr_id == self.ATTR_CURRENT:
                ep.electrical_measurement.update_attribute(
                    ElectricalMeasurement.AttributeDefs.rms_current.id, round(value)
                )
            elif attr_id == self.ATTR_VOLTAGE:
                ep.electrical_measurement.update_attribute(
                    ElectricalMeasurement.AttributeDefs.rms_voltage.id, round(value / 100)
                )
            elif attr_id == self.ATTR_ENERGY:
                ep.smartenergy_metering.update_attribute(
                    Metering.AttributeDefs.current_summ_delivered.id, round(value * 1000)
                )
            elif attr_id == self.ATTR_TEMPERATURE:
                ep.device_temperature.update_attribute(
                    DeviceTemperature.AttributeDefs.current_temperature.id, value * 100
                )
        except AttributeError:
            pass   # the endpoint this report came from has no such local cluster

    class AttributeDefs(BaseAttributeDefs):
        # Stock attributes the firmware implements
        flip_indicator_light = _attr(0x00F0, t.uint8_t)
        operation_mode = _attr(0x0200, t.uint8_t)
        led_indicator = _attr(0x0203, t.uint8_t)
        # Rule engine (common/h2_rules.h)
        rules_control = _attr(0xFFC0, t.uint32_t)
        rules_data = _attr(0xFFC1, HexBytes, "rw")
        rules_info = _attr(0xFFC2, t.uint32_t, "r")
        rules_fault = _attr(0xFFC3, t.uint32_t, "r")
        # LED ownership bitmask (common/h2_led_ep.h)
        led_manual = _attr(0xFFD0, t.uint32_t)
        # Public rule variables, trigger and limit counter (common/h2_rules.h). Only the
        # variables the installed program declares public exist on the device.
        # Battery lamp only: 1 = the motion sensor is on and a tap works, 0 = sensor off
        tap_sensor = _attr(0xFFD0, t.uint32_t)
        # Battery lamp only: recording of the motion sensor (zha/tap_capture.py)
        tap_capture_control = _attr(0xFFD1, t.uint32_t)
        tap_capture_data = _attr(0xFFD2, HexBytes, "r")
        tap_capture_info = _attr(0xFFD3, t.uint32_t, "r")
        tap_capture_uptime = _attr(0xFFD4, t.uint32_t, "r")
        # Battery lamp only: cell voltage in mV (the standard attribute has 100 mV steps)
        lamp_battery_mv = _attr(0xFFD5, t.uint32_t, "r")
        # Battery lamp only: 1 = the XIAO's own USB socket is powered (no battery values then)
        lamp_usb_power = _attr(0xFFD6, t.uint32_t, "r")
        rule_var_0 = _attr(0xFFA0, t.int32s)
        rule_var_1 = _attr(0xFFA1, t.int32s)
        rule_var_2 = _attr(0xFFA2, t.int32s)
        rule_var_3 = _attr(0xFFA3, t.int32s)
        rule_var_4 = _attr(0xFFA4, t.int32s)
        rule_var_5 = _attr(0xFFA5, t.int32s)
        rule_var_6 = _attr(0xFFA6, t.int32s)
        rule_var_7 = _attr(0xFFA7, t.int32s)
        rule_var_8 = _attr(0xFFA8, t.int32s)
        rule_var_9 = _attr(0xFFA9, t.int32s)
        rule_var_10 = _attr(0xFFAA, t.int32s)
        rule_var_11 = _attr(0xFFAB, t.int32s)
        rule_var_12 = _attr(0xFFAC, t.int32s)
        rule_var_13 = _attr(0xFFAD, t.int32s)
        rule_var_14 = _attr(0xFFAE, t.int32s)
        rule_var_15 = _attr(0xFFAF, t.int32s)
        rule_trigger = _attr(0xFFB0, t.uint32_t, "w")
        rules_dropped = _attr(0xFFC4, t.uint32_t, "r")
        # Wall-module link diagnostics (common/h2_relay.h)
        relay_link = _attr(0xFFC8, t.uint32_t, "r")
        # Boot diagnostics, answered in safe mode too (common/h2_safe.h)
        boot_diag = _attr(0xFFF4, HexBytes, "r")
        relay_event = _attr(0xFFC9, t.uint32_t, "r")
        relay_recovery = _attr(0xFFCA, t.uint32_t, "r")
        # Bench builds only (common/h2_tap.h)
        tap_mode = _attr(0xFFF1, t.uint8_t)
        tap_pin = _attr(0xFFF5, t.uint32_t, "w")
        # Scene slots (common/h2_scenes.h)
        scene_slot_0 = _attr(0xFFE0, t.uint32_t)
        scene_slot_1 = _attr(0xFFE1, t.uint32_t)
        scene_slot_2 = _attr(0xFFE2, t.uint32_t)
        scene_slot_3 = _attr(0xFFE3, t.uint32_t)
        scene_slot_4 = _attr(0xFFE4, t.uint32_t)
        scene_slot_5 = _attr(0xFFE5, t.uint32_t)
        scene_slot_6 = _attr(0xFFE6, t.uint32_t)
        scene_slot_7 = _attr(0xFFE7, t.uint32_t)


(
    # Dimmer
    QuirkBuilder("h2-zigbee", "lumi.switch.agl011")
    .replaces_endpoint(1, device_type=zha.DeviceType.DIMMABLE_LIGHT)
    .replaces(H2Cluster)
    .adds(H2ElectricalMeasurement)
    .adds(MeteringCluster)
    .adds(DeviceTemperatureCluster)
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0B04, unique_id_suffix="apparent_power")
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0B04, unique_id_suffix="ac_frequency")
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0B04, unique_id_suffix="power_factor")
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0702, function=_is_demand_entity)
    .add_to_registry()
)

(
    # Switch, one gang (2 buttons) and two gangs (4 buttons). Not yet tried on hardware.
    QuirkBuilder("h2-zigbee", "lumi.switch.agl009")
    .applies_to("h2-zigbee", "lumi.switch.agl010")
    .replaces(H2Cluster)
    .adds(H2ElectricalMeasurement)
    .adds(MeteringCluster)
    .adds(DeviceTemperatureCluster)
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0B04, unique_id_suffix="apparent_power")
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0B04, unique_id_suffix="ac_frequency")
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0B04, unique_id_suffix="power_factor")
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0702, function=_is_demand_entity)
    .prevent_default_entity_creation(endpoint_id=1, cluster_id=0x0B04, unique_id_suffix="rms_voltage")
    .add_to_registry()
)

(
    # Battery desk lamp (xiao_battery_lamp). ZHA handles the light without a quirk; this adds
    # the rule program and boot diagnostics attributes on the manufacturer cluster.
    QuirkBuilder("h2-zigbee", "xiao_battery_lamp")
    .replaces(H2Cluster)
    .switch("tap_sensor", H2Cluster.cluster_id, endpoint_id=1,
            translation_key="tap_sensor", fallback_name="Tap sensor")
    .binary_sensor("lamp_usb_power", H2Cluster.cluster_id, endpoint_id=1,
                   translation_key="lamp_usb_power", fallback_name="USB power")
    .add_to_registry()
)
