import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import ENTITY_CATEGORY_CONFIG, UNIT_CELSIUS, UNIT_HOUR, UNIT_MINUTE, UNIT_PERCENT

from . import CONF_KLEREO_ID, KlereoLocalHub, klereo_ns

DEPENDENCIES = ["klereo_local"]

KlereoNumber = klereo_ns.class_("KlereoNumber", number.Number)
KlereoNumberKind = klereo_ns.enum("KlereoNumberKind", is_class=True)

NUMBERS = {
    "ph_setpoint": (
        "set_ph_setpoint_number",
        KlereoNumberKind.PH_SETPOINT,
        6.5,
        8.0,
        0.1,
        number.number_schema(KlereoNumber, unit_of_measurement="pH", icon="mdi:ph"),
    ),
    "redox_setpoint": (
        "set_redox_setpoint_number",
        KlereoNumberKind.REDOX_SETPOINT,
        500.0,
        850.0,
        10.0,
        number.number_schema(KlereoNumber, unit_of_measurement="mV", icon="mdi:flash"),
    ),
    "water_setpoint": (
        "set_water_setpoint_number",
        KlereoNumberKind.WATER_SETPOINT,
        10.0,
        35.0,
        0.5,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_CELSIUS, icon="mdi:thermometer"),
    ),
    "chlorine_setpoint": (
        "set_chlorine_setpoint_number",
        KlereoNumberKind.CHLORINE_SETPOINT,
        0.2,
        5.0,
        0.1,
        number.number_schema(KlereoNumber, unit_of_measurement="ppm", icon="mdi:flask"),
    ),
    "trait_hold_hours": (
        "set_trait_hold_number",
        KlereoNumberKind.TRAIT_HOLD_HOURS,
        0.0,
        48.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_HOUR, icon="mdi:pause-circle-outline"),
    ),
    "ph_hold_hours": (
        "set_ph_hold_number",
        KlereoNumberKind.PH_HOLD_HOURS,
        0.0,
        48.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_HOUR, icon="mdi:pause-circle-outline"),
    ),
    "clean_filter_pressure": (
        "set_clean_filter_number",
        KlereoNumberKind.CLEAN_FILTER_PRESSURE,
        100.0,
        2500.0,
        50.0,
        number.number_schema(KlereoNumber, unit_of_measurement="mbar", entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "frost_threshold": (
        "set_frost_threshold_number",
        KlereoNumberKind.FROST_THRESHOLD,
        -5.0,
        10.0,
        0.5,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_CELSIUS, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "max_filter_time": (
        "set_max_filter_time_number",
        KlereoNumberKind.MAX_FILTER_TIME,
        8.0,
        24.0,
        0.25,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_HOUR, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "heat_control_time": (
        "set_heat_control_time_number",
        KlereoNumberKind.HEAT_CONTROL_TIME,
        0.0,
        12.0,
        0.25,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_HOUR, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "vf1_percent": (
        "set_vf1_percent_number",
        KlereoNumberKind.VF1_PERCENT,
        30.0,
        120.0,
        5.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_PERCENT, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "vf2_percent": (
        "set_vf2_percent_number",
        KlereoNumberKind.VF2_PERCENT,
        30.0,
        120.0,
        5.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_PERCENT, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "vf3_percent": (
        "set_vf3_percent_number",
        KlereoNumberKind.VF3_PERCENT,
        30.0,
        120.0,
        5.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_PERCENT, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "vf4_percent": (
        "set_vf4_percent_number",
        KlereoNumberKind.VF4_PERCENT,
        30.0,
        120.0,
        5.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_PERCENT, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "lighting_auto_off": (
        "set_lighting_auto_off_number",
        KlereoNumberKind.LIGHTING_AUTO_OFF,
        2.0,
        240.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_MINUTE, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "aux1_auto_off": (
        "set_aux1_auto_off_number",
        KlereoNumberKind.AUX1_AUTO_OFF,
        2.0,
        240.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_MINUTE, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "aux2_auto_off": (
        "set_aux2_auto_off_number",
        KlereoNumberKind.AUX2_AUTO_OFF,
        2.0,
        240.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_MINUTE, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "aux3_auto_off": (
        "set_aux3_auto_off_number",
        KlereoNumberKind.AUX3_AUTO_OFF,
        2.0,
        240.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_MINUTE, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "aux4_auto_off": (
        "set_aux4_auto_off_number",
        KlereoNumberKind.AUX4_AUTO_OFF,
        2.0,
        240.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_MINUTE, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "pool_volume": (
        "set_pool_volume_number",
        KlereoNumberKind.POOL_VOLUME,
        5.0,
        250.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement="m³", entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "pump_flow_config": (
        "set_pump_flow_config_number",
        KlereoNumberKind.PUMP_FLOW_CONFIG,
        1.0,
        60.0,
        1.0,
        number.number_schema(KlereoNumber, unit_of_measurement="m³/h", entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "ph_max_day": (
        "set_ph_max_day_number",
        KlereoNumberKind.PH_MAX_DAY,
        0.0,
        5000.0,
        50.0,
        number.number_schema(KlereoNumber, unit_of_measurement="mL", entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "disinfectant_max_day": (
        "set_disinfectant_max_day_number",
        KlereoNumberKind.DISINFECTANT_MAX_DAY,
        0.0,
        5000.0,
        50.0,
        number.number_schema(KlereoNumber, unit_of_measurement="mL", entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "shock_offset": (
        "set_shock_offset_number",
        KlereoNumberKind.SHOCK_OFFSET,
        0.0,
        200.0,
        10.0,
        number.number_schema(KlereoNumber, unit_of_measurement="mV", entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "display_brightness": (
        "set_display_brightness_number",
        KlereoNumberKind.DISPLAY_BRIGHTNESS,
        0.0,
        100.0,
        5.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_PERCENT, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
    "display_contrast": (
        "set_display_contrast_number",
        KlereoNumberKind.DISPLAY_CONTRAST,
        0.0,
        100.0,
        5.0,
        number.number_schema(KlereoNumber, unit_of_measurement=UNIT_PERCENT, entity_category=ENTITY_CATEGORY_CONFIG),
    ),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        **{cv.Optional(k): item[5] for k, item in NUMBERS.items()},
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    for key, (setter, kind, min_v, max_v, step_v, _) in NUMBERS.items():
        if key in config:
            num = await number.new_number(config[key], hub, kind, min_value=min_v, max_value=max_v, step=step_v)
            cg.add(getattr(hub, setter)(num))
