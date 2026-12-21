import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor
from esphome.const import (
    DEVICE_CLASS_CURRENT,
    DEVICE_CLASS_DURATION,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_PRESSURE,
    DEVICE_CLASS_SIGNAL_STRENGTH,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLTAGE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_AMPERE,
    UNIT_CELSIUS,
    UNIT_DECIBEL_MILLIWATT,
    UNIT_HOUR,
    UNIT_MINUTE,
    UNIT_PERCENT,
    UNIT_REVOLUTIONS_PER_MINUTE,
    UNIT_SECOND,
    UNIT_VOLT,
    UNIT_WATT,
)

from . import CONF_KLEREO_ID, KlereoLocalHub

DEPENDENCIES = ["klereo_local"]

SENSORS = {
    "water_temperature": (
        "set_water_temp_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "air_temperature": (
        "set_air_temp_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "air2_temperature": (
        "set_air2_temp_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "air3_temperature": (
        "set_air3_temp_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "box_temperature": (
        "set_box_temp_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_TEMPERATURE,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "ph": (
        "set_ph_sensor",
        sensor.sensor_schema(
            unit_of_measurement="pH",
            accuracy_decimals=2,
            icon="mdi:ph",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "redox": (
        "set_redox_sensor",
        sensor.sensor_schema(
            unit_of_measurement="mV",
            accuracy_decimals=0,
            icon="mdi:flash",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "chlorine": (
        "set_chlorine_sensor",
        sensor.sensor_schema(
            unit_of_measurement="ppm",
            accuracy_decimals=2,
            icon="mdi:flask",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "pressure": (
        "set_pressure_sensor",
        sensor.sensor_schema(
            unit_of_measurement="mbar",
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_PRESSURE,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "ph_tank_level": (
        "set_ph_tank_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_PERCENT,
            accuracy_decimals=0,
            icon="mdi:bottle-tonic",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "chlorine_tank_level": (
        "set_chlorine_tank_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_PERCENT,
            accuracy_decimals=0,
            icon="mdi:bottle-tonic",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "flocculant_tank_level": (
        "set_flocculant_tank_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_PERCENT,
            accuracy_decimals=0,
            icon="mdi:bottle-tonic",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "flow1": (
        "set_flow1_sensor",
        sensor.sensor_schema(
            unit_of_measurement="m³/h",
            accuracy_decimals=1,
            icon="mdi:water-pump",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "flow2": (
        "set_flow2_sensor",
        sensor.sensor_schema(
            unit_of_measurement="m³/h",
            accuracy_decimals=1,
            icon="mdi:water-pump",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "pump_watts": (
        "set_pump_watts_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_WATT,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_POWER,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "pump_rpm": (
        "set_pump_rpm_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_REVOLUTIONS_PER_MINUTE,
            accuracy_decimals=0,
            icon="mdi:speedometer",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "pump_flow": (
        "set_pump_flow_sensor",
        sensor.sensor_schema(
            unit_of_measurement="m³/h",
            accuracy_decimals=1,
            icon="mdi:waves",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "pump_speed_percent": (
        "set_pump_speed_pct_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_PERCENT,
            accuracy_decimals=0,
            icon="mdi:gauge",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "pump_error": (
        "set_pump_error_sensor",
        sensor.sensor_schema(
            accuracy_decimals=0,
            icon="mdi:alert-circle-outline",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    ),
    "cell_voltage": (
        "set_cell_voltage_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_VOLT,
            accuracy_decimals=2,
            device_class=DEVICE_CLASS_VOLTAGE,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "cell_current": (
        "set_cell_current_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_AMPERE,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_CURRENT,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "salt_grams_today": (
        "set_salt_grams_today_sensor",
        sensor.sensor_schema(
            unit_of_measurement="g",
            accuracy_decimals=1,
            icon="mdi:shaker-outline",
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "cell_lifetime_hours": (
        "set_cell_lifetime_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "filtration_today_hours": (
        "set_filtration_today_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=2,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "filtration_total_hours": (
        "set_filtration_total_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "heating_today_hours": (
        "set_heating_today_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=2,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "heating_total_hours": (
        "set_heating_total_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "ph_today_ml": (
        "set_ph_today_ml_sensor",
        sensor.sensor_schema(
            unit_of_measurement="mL",
            accuracy_decimals=0,
            icon="mdi:eyedropper",
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "ph_total_liters": (
        "set_ph_total_liters_sensor",
        sensor.sensor_schema(
            unit_of_measurement="L",
            accuracy_decimals=2,
            icon="mdi:eyedropper",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "disinfectant_today_ml": (
        "set_disinfectant_today_ml_sensor",
        sensor.sensor_schema(
            unit_of_measurement="mL",
            accuracy_decimals=0,
            icon="mdi:flask-outline",
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "disinfectant_total_liters": (
        "set_disinfectant_total_liters_sensor",
        sensor.sensor_schema(
            unit_of_measurement="L",
            accuracy_decimals=2,
            icon="mdi:flask-outline",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "regul_duration_hours": (
        "set_regul_duration_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "hybrid_today_ml": (
        "set_hybrid_today_ml_sensor",
        sensor.sensor_schema(
            unit_of_measurement="mL",
            accuracy_decimals=0,
            icon="mdi:flask-outline",
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "hybrid_total_liters": (
        "set_hybrid_total_liters_sensor",
        sensor.sensor_schema(
            unit_of_measurement="L",
            accuracy_decimals=2,
            icon="mdi:flask-outline",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "active_alerts": (
        "set_active_alerts_sensor",
        sensor.sensor_schema(
            accuracy_decimals=0,
            icon="mdi:alert-circle-outline",
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "clock_offset": (
        "set_clock_offset_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_SECOND,
            accuracy_decimals=0,
            icon="mdi:clock-alert-outline",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "electrolyser_gas": (
        "set_electrolyser_gas_sensor",
        sensor.sensor_schema(
            accuracy_decimals=0,
            icon="mdi:gas-cylinder",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "electrolyser_min_temp": (
        "set_electrolyser_min_temp_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_TEMPERATURE,
            icon="mdi:thermometer-low",
        ),
    ),
    "electrolyser_lifetime": (
        "set_electrolyser_lifetime_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_DURATION,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "electrolyser_temp_a": (
        "set_electrolyser_temp_a_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_TEMPERATURE,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "electrolyser_temp_c": (
        "set_electrolyser_temp_c_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_TEMPERATURE,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "electrolyser_temp_r": (
        "set_electrolyser_temp_r_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_CELSIUS,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_TEMPERATURE,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "lighting_today": (
        "set_lighting_today_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "lighting_remaining": (
        "set_lighting_remaining_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_MINUTE,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "aux1_today": (
        "set_aux1_today_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "aux1_remaining": (
        "set_aux1_remaining_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_MINUTE,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "aux2_today": (
        "set_aux2_today_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "aux2_remaining": (
        "set_aux2_remaining_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_MINUTE,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "aux3_today": (
        "set_aux3_today_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "aux3_remaining": (
        "set_aux3_remaining_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_MINUTE,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "aux4_today": (
        "set_aux4_today_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=1,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_TOTAL_INCREASING,
        ),
    ),
    "aux4_remaining": (
        "set_aux4_remaining_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_MINUTE,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_DURATION,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
    "rssi": (
        "set_rssi_sensor",
        sensor.sensor_schema(
            unit_of_measurement=UNIT_DECIBEL_MILLIWATT,
            accuracy_decimals=0,
            device_class=DEVICE_CLASS_SIGNAL_STRENGTH,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            state_class=STATE_CLASS_MEASUREMENT,
        ),
    ),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        **{cv.Optional(k): schema for k, (_, schema) in SENSORS.items()},
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    for key, (setter, _) in SENSORS.items():
        if key in config:
            sens = await sensor.new_sensor(config[key])
            cg.add(getattr(hub, setter)(sens))
