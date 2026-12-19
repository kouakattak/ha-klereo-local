import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_KLEREO_ID, KlereoLocalHub, klereo_ns

DEPENDENCIES = ["klereo_local"]

KlereoOutputSwitch = klereo_ns.class_("KlereoOutputSwitch", switch.Switch)
KlereoUsbKeySwitch = klereo_ns.class_("KlereoUsbKeySwitch", switch.Switch)
KlereoDiscoveryModeSwitch = klereo_ns.class_("KlereoDiscoveryModeSwitch", switch.Switch)
KlereoOnlineFwCheckSwitch = klereo_ns.class_("KlereoOnlineFwCheckSwitch", switch.Switch)
KlereoWebServerSwitch = klereo_ns.class_("KlereoWebServerSwitch", switch.Switch, cg.Component)
KlereoFilterM9Switch = klereo_ns.class_("KlereoFilterM9Switch", switch.Switch)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        cv.Optional("lighting"): switch.switch_schema(KlereoOutputSwitch, icon="mdi:lightbulb"),
        cv.Optional("aux1"): switch.switch_schema(KlereoOutputSwitch, icon="mdi:electric-switch"),
        cv.Optional("aux2"): switch.switch_schema(KlereoOutputSwitch, icon="mdi:electric-switch"),
        cv.Optional("aux3"): switch.switch_schema(KlereoOutputSwitch, icon="mdi:electric-switch"),
        cv.Optional("aux4"): switch.switch_schema(KlereoOutputSwitch, icon="mdi:electric-switch"),
        cv.Optional("usb_virtual_key"): switch.switch_schema(
            KlereoUsbKeySwitch,
            icon="mdi:usb-flash-drive",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional("discovery_mode"): switch.switch_schema(
            KlereoDiscoveryModeSwitch,
            icon="mdi:radar",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional("online_firmware_check"): switch.switch_schema(
            KlereoOnlineFwCheckSwitch,
            icon="mdi:cloud-refresh",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional("web_server_enabled"): switch.switch_schema(
            KlereoWebServerSwitch,
            icon="mdi:web",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ).extend(cv.COMPONENT_SCHEMA),
        cv.Optional("filter_m9_entities"): switch.switch_schema(
            KlereoFilterM9Switch,
            icon="mdi:filter-check",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    if "lighting" in config:
        sw = await switch.new_switch(config["lighting"], hub, 0)
        cg.add(hub.set_lighting_switch(sw))
    for key, out_idx, setter in [
        ("aux1", 5, "set_aux1_switch"),
        ("aux2", 6, "set_aux2_switch"),
        ("aux3", 7, "set_aux3_switch"),
        ("aux4", 9, "set_aux4_switch"),
    ]:
        if key in config:
            sw = await switch.new_switch(config[key], hub, out_idx)
            cg.add(getattr(hub, setter)(sw))
    if "usb_virtual_key" in config:
        sw = await switch.new_switch(config["usb_virtual_key"], hub)
        cg.add(hub.set_usb_key_switch(sw))
    if "discovery_mode" in config:
        sw = await switch.new_switch(config["discovery_mode"], hub)
        cg.add(hub.set_discovery_mode_switch(sw))
    if "online_firmware_check" in config:
        sw = await switch.new_switch(config["online_firmware_check"], hub)
        cg.add(hub.set_online_fw_check_switch(sw))
    if "web_server_enabled" in config:
        sw = await switch.new_switch(config["web_server_enabled"], hub)
        await cg.register_component(sw, config["web_server_enabled"])
        cg.add(hub.set_web_server_switch(sw))
    if "filter_m9_entities" in config:
        sw = await switch.new_switch(config["filter_m9_entities"], hub)
        cg.add(hub.set_filter_m9_entities_switch(sw))
