import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text_sensor
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_KLEREO_ID, M9_INPUTS, KlereoLocalHub

DEPENDENCIES = ["klereo_local"]

TEXT_SENSORS = {
    "filtration_speed": (
        "set_filtration_speed_text_sensor",
        text_sensor.text_sensor_schema(icon="mdi:speedometer"),
    ),
    "hybrid_mode": (
        "set_hybrid_mode_text_sensor",
        text_sensor.text_sensor_schema(icon="mdi:flask-plus", entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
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

# Schedules, read only: they are changed with the schedule editor (select.py / button.py). Index in kScheduleOutIdx
SCHEDULES = {
    "lighting_schedule": (0, "mdi:lightbulb-on-outline"),
    "filtration_schedule": (1, "mdi:pump"),
    "aux1_schedule": (2, "mdi:calendar-clock"),
    "aux2_schedule": (3, "mdi:calendar-clock"),
    "aux3_schedule": (4, "mdi:calendar-clock"),
    "aux4_schedule": (5, "mdi:calendar-clock"),
    "filtration_forbidden": (6, "mdi:pump-off"),
    "heating_forbidden": (7, "mdi:radiator-off"),
    "skimming_schedule": (8, "mdi:waves-arrow-up"),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        **{cv.Optional(k): schema for k, (_, schema) in TEXT_SENSORS.items()},
        **{cv.Optional(k): text_sensor.text_sensor_schema(icon=icon) for k, (_, icon) in SCHEDULES.items()},
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    for key, (setter, _) in TEXT_SENSORS.items():
        if key in config:
            ts = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, setter)(ts))
    for key, (idx, _) in SCHEDULES.items():
        if key in config:
            ts = await text_sensor.new_text_sensor(config[key])
            cg.add(hub.set_schedule_text_sensor(idx, ts))
