import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text_sensor
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_KLEREO_ID, M9_INPUTS, KlereoLocalHub

DEPENDENCIES = ["klereo_local"]

TEXT_SENSORS = {
    "last_alert": (
        "set_last_alert_text_sensor",
        text_sensor.text_sensor_schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
    "discovery": (
        "set_discovery_text_sensor",
        text_sensor.text_sensor_schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
    "usb_key_status": (
        "set_usb_status_text_sensor",
        text_sensor.text_sensor_schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
    "klereo_latest_firmware": (
        "set_klereo_latest_fw_text_sensor",
        text_sensor.text_sensor_schema(icon="mdi:chip", entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
    "alert_list": (
        "set_alert_list_text_sensor",
        text_sensor.text_sensor_schema(icon="mdi:format-list-bulleted"),
    ),
    **{
        f"input_{name}_role": (
            f"set_input_{name}_role_text_sensor",
            text_sensor.text_sensor_schema(
                icon="mdi:electric-switch", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
            ),
        )
        for name in M9_INPUTS
    },
    "electrolyser_version": (
        "set_electrolyser_version_text_sensor",
        text_sensor.text_sensor_schema(icon="mdi:chip", entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
    "sensor_board_version": (
        "set_sensor_board_version_text_sensor",
        text_sensor.text_sensor_schema(icon="mdi:chip", entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
    "regulated_schedule": (
        "set_regulated_schedule_text_sensor",
        text_sensor.text_sensor_schema(icon="mdi:calendar-clock"),
    ),
    "last_command_status": (
        "set_last_command_status_text_sensor",
        text_sensor.text_sensor_schema(icon="mdi:message-alert-outline"),
    ),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        **{cv.Optional(k): schema for k, (_, schema) in TEXT_SENSORS.items()},
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    for key, (setter, _) in TEXT_SENSORS.items():
        if key in config:
            ts = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, setter)(ts))
