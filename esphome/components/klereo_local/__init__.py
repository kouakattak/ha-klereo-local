import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.components import esp32, spi, time as time_comp
from esphome.const import CONF_CS_PIN, CONF_ID, CONF_MODE, CONF_RESET_PIN, CONF_TIME_ID
from esphome.core import CORE

DEPENDENCIES = ["spi"]
AUTO_LOAD = ["sensor", "binary_sensor", "switch", "select", "number", "text", "text_sensor", "button", "update"]

CONF_KLEREO_ID = "klereo_local_id"
M9_INPUTS = ("flow", "ab", "cd", "ef", "yz", "gh", "ij", "mc1", "mc2")
CONF_DIO1_PIN = "dio1_pin"
CONF_BUSY_PIN = "busy_pin"
CONF_RF_SWITCH_PIN = "rf_switch_pin"
CONF_TCXO_VOLTAGE = "tcxo_voltage"
CONF_TX_POWER_DBM = "tx_power_dbm"
CONF_FREQUENCY = "frequency"
CONF_M9_ADDRESS = "m9_address"
CONF_CONNECT_ADDRESS = "connect_address"
CONF_DISCOVERY_MODE = "discovery_mode"
CONF_ACCESS_LEVEL = "access_level"
CONF_ENABLE_USB_KEY = "enable_usb_key"
CONF_DIO2_RF_SWITCH = "dio2_rf_switch"
CONF_REGULATOR = "regulator"
CONF_TXEN_PIN = "txen_pin"
CONF_RXEN_PIN = "rxen_pin"

klereo_ns = cg.esphome_ns.namespace("klereo_local")
KlereoLocalHub = klereo_ns.class_("KlereoLocalHub", cg.Component)
Sx1262Config = klereo_ns.struct("Sx1262Config")
TcxoVoltage = klereo_ns.enum("TcxoVoltage", is_class=True)
BridgeMode = klereo_ns.enum("BridgeMode", is_class=True)
AccessLevel = klereo_ns.enum("AccessLevel", is_class=True)

TCXO_OPTIONS = {
    "none": TcxoVoltage.NONE,
    "1.6V": TcxoVoltage.V1_6,
    "1.7V": TcxoVoltage.V1_7,
    "1.8V": TcxoVoltage.V1_8,
    "2.2V": TcxoVoltage.V2_2,
    "2.4V": TcxoVoltage.V2_4,
    "2.7V": TcxoVoltage.V2_7,
    "3.0V": TcxoVoltage.V3_0,
    "3.3V": TcxoVoltage.V3_3,
}

MODE_OPTIONS = {
    "coexistence": BridgeMode.COEXISTENCE,
    "standalone": BridgeMode.STANDALONE,
}

ACCESS_LEVEL_OPTIONS = {
    "readonly": AccessLevel.READONLY,
    "client": AccessLevel.CLIENT,
    "advanced": AccessLevel.ADVANCED,
    "piscinier": AccessLevel.PISCINIER,
    "expert": AccessLevel.EXPERT,
    "sav": AccessLevel.SAV,
    "be": AccessLevel.BE,
}


def validate_rf_addr(value):
    if isinstance(value, str):
        value = int(value.strip(), 0)
    return cv.int_range(min=0x000000, max=0xFFFFFF)(value)


def validate_mode(value):
    value = cv.enum(MODE_OPTIONS, lower=True)(value)
    if value == "standalone":
        raise cv.Invalid("mode 'standalone' is locked until it is validated on real M9 hardware; use 'coexistence'")
    return value


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(KlereoLocalHub),
        cv.Required(CONF_CS_PIN): pins.gpio_output_pin_schema,
        cv.Required(CONF_DIO1_PIN): pins.gpio_input_pin_schema,
        cv.Required(CONF_BUSY_PIN): pins.gpio_input_pin_schema,
        cv.Optional(CONF_RESET_PIN): pins.gpio_output_pin_schema,
        cv.Optional(CONF_RF_SWITCH_PIN): pins.gpio_output_pin_schema,
        cv.Optional(CONF_TXEN_PIN): pins.gpio_output_pin_schema,
        cv.Optional(CONF_RXEN_PIN): pins.gpio_output_pin_schema,
        cv.Optional(CONF_DIO2_RF_SWITCH, default=True): cv.boolean,
        cv.Optional(CONF_REGULATOR, default="dcdc"): cv.one_of("dcdc", "ldo", lower=True),
        cv.Optional(CONF_TCXO_VOLTAGE, default="1.8V"): cv.enum(TCXO_OPTIONS),
        cv.Optional(CONF_TX_POWER_DBM, default=14): cv.int_range(min=-9, max=22),
        cv.Optional(CONF_FREQUENCY, default=868249000): cv.int_range(min=863000000, max=870000000),
        cv.Optional(CONF_M9_ADDRESS, default=0): validate_rf_addr,
        cv.Optional(CONF_CONNECT_ADDRESS, default=0): validate_rf_addr,
        cv.Optional(CONF_MODE, default="coexistence"): validate_mode,
        cv.Optional(CONF_DISCOVERY_MODE, default=False): cv.boolean,
        cv.Optional(CONF_ACCESS_LEVEL, default="client"): cv.enum(ACCESS_LEVEL_OPTIONS, lower=True),
        cv.Optional(CONF_ENABLE_USB_KEY, default=False): cv.boolean,
        cv.Optional(CONF_TIME_ID): cv.use_id(time_comp.RealTimeClock),
    }
).extend(cv.COMPONENT_SCHEMA).extend(spi.spi_device_schema(cs_pin_required=False))


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    # Bind SPI bus + CS pin onto hub->radio()
    spi_parent = await cg.get_variable(config[spi.CONF_SPI_ID])
    cg.add(var.radio().set_spi_parent(spi_parent))
    cs = await cg.gpio_pin_expression(config[CONF_CS_PIN])
    cg.add(var.radio().set_cs_pin(cs))

    cfg = cg.StructInitializer(
        Sx1262Config,
        ("dio1_pin", await cg.gpio_pin_expression(config[CONF_DIO1_PIN])),
        ("busy_pin", await cg.gpio_pin_expression(config[CONF_BUSY_PIN])),
        ("reset_pin", await cg.gpio_pin_expression(config[CONF_RESET_PIN]) if CONF_RESET_PIN in config else cg.nullptr),
        (
            "rf_switch_pin",
            await cg.gpio_pin_expression(config[CONF_RF_SWITCH_PIN]) if CONF_RF_SWITCH_PIN in config else cg.nullptr,
        ),
        ("tcxo_voltage", config[CONF_TCXO_VOLTAGE]),
        ("tx_power_dbm", config[CONF_TX_POWER_DBM]),
        ("frequency_hz", config[CONF_FREQUENCY]),
        ("dio2_rf_switch", config[CONF_DIO2_RF_SWITCH]),
        ("use_dcdc", config[CONF_REGULATOR] == "dcdc"),
        ("txen_pin", await cg.gpio_pin_expression(config[CONF_TXEN_PIN]) if CONF_TXEN_PIN in config else cg.nullptr),
        ("rxen_pin", await cg.gpio_pin_expression(config[CONF_RXEN_PIN]) if CONF_RXEN_PIN in config else cg.nullptr),
    )
    cg.add(var.set_radio_config(cfg))
    cg.add(var.set_m9_address(config[CONF_M9_ADDRESS]))
    cg.add(var.set_connect_address(config[CONF_CONNECT_ADDRESS]))
    cg.add(var.set_mode(config[CONF_MODE]))
    cg.add(var.set_discovery_mode(config[CONF_DISCOVERY_MODE]))
    cg.add(var.set_access_level(config[CONF_ACCESS_LEVEL]))
    cg.add(var.set_enable_usb_key(config[CONF_ENABLE_USB_KEY]))

    if CORE.is_esp32:
        esp32.add_idf_sdkconfig_option("CONFIG_MBEDTLS_CERTIFICATE_BUNDLE", True)
        esp32.include_builtin_idf_component("esp_http_client")
        esp32.include_builtin_idf_component("esp-tls")
        esp32.include_builtin_idf_component("tcp_transport")

    if config[CONF_ENABLE_USB_KEY] and CORE.is_esp32 and esp32.get_esp32_variant() == esp32.VARIANT_ESP32S3:
        cg.add_define("KLEREO_ENABLE_USB_MSC")
        esp32.require_vfs_dir()  # opendir/readdir are stubbed out by ESPHome unless requested
        esp32.include_builtin_idf_component("fatfs")
        esp32.include_builtin_idf_component("wear_levelling")
        esp32.include_builtin_idf_component("sdmmc")
        esp32.include_builtin_idf_component("esp_driver_sdmmc")
        esp32.include_builtin_idf_component("driver")
        esp32.add_idf_component(name="espressif/esp_tinyusb", ref="3.0.1")
        esp32.add_idf_sdkconfig_option("CONFIG_TINYUSB_MSC_ENABLED", True)
        esp32.add_idf_sdkconfig_option("CONFIG_TINYUSB_MSC_BUFSIZE", 4096)

    if CONF_TIME_ID in config:
        t = await cg.get_variable(config[CONF_TIME_ID])
        cg.add(var.set_time(t))
