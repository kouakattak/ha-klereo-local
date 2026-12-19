import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import (
    DEVICE_CLASS_CONNECTIVITY,
    DEVICE_CLASS_HEAT,
    DEVICE_CLASS_OPENING,
    DEVICE_CLASS_RUNNING,
    ENTITY_CATEGORY_DIAGNOSTIC,
)

from . import CONF_KLEREO_ID, M9_INPUTS, KlereoLocalHub

DEPENDENCIES = ["klereo_local"]

BINARY_SENSORS = {
    "cover_open": (
        "set_cover_open_binary_sensor",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_OPENING),
    ),
    "filtration_running": (
        "set_filtration_running_binary_sensor",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_RUNNING),
    ),
    "ph_running": (
        "set_ph_running_binary_sensor",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_RUNNING, icon="mdi:ph"),
    ),
    "disinfectant_running": (
        "set_disinfectant_running_binary_sensor",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_RUNNING, icon="mdi:flask"),
    ),
    "heater_running": (
        "set_heater_running_binary_sensor",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_HEAT),
    ),
    "flocculant_running": (
        "set_flocculant_running_binary_sensor",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_RUNNING, icon="mdi:water-opacity"),
    ),
    "hybrid_running": (
        "set_hybrid_running_binary_sensor",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_RUNNING, icon="mdi:flask-plus"),
    ),
    "shock_active": (
        "set_shock_active_binary_sensor",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_RUNNING, icon="mdi:lightning-bolt"),
    ),
    **{
        f"input_{name}": (
            f"set_input_{name}_binary_sensor",
            binary_sensor.binary_sensor_schema(
                icon="mdi:electric-switch", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
            ),
        )
        for name in M9_INPUTS
    },
    "link_ok": (
        "set_link_ok_binary_sensor",
        binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    ),
    "usb_connected_to_m9": (
        "set_usb_connected_m9_binary_sensor",
        binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY,
            icon="mdi:usb-port",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    ),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        **{cv.Optional(k): schema for k, (_, schema) in BINARY_SENSORS.items()},
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    for key, (setter, _) in BINARY_SENSORS.items():
        if key in config:
            bs = await binary_sensor.new_binary_sensor(config[key])
            cg.add(getattr(hub, setter)(bs))
