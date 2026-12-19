import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import update
from esphome.const import DEVICE_CLASS_FIRMWARE, ENTITY_CATEGORY_CONFIG

from . import CONF_KLEREO_ID, KlereoLocalHub, klereo_ns

DEPENDENCIES = ["klereo_local"]

KlereoFirmwareUpdate = klereo_ns.class_("KlereoFirmwareUpdate", update.UpdateEntity, cg.PollingComponent)
KlereoFirmwareTarget = klereo_ns.enum("KlereoFirmwareTarget", is_class=True)

UPDATE_SCHEMA = update.update_schema(
    KlereoFirmwareUpdate,
    device_class=DEVICE_CLASS_FIRMWARE,
    entity_category=ENTITY_CATEGORY_CONFIG,
).extend(cv.polling_component_schema("24h"))

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        cv.Optional("m9_firmware"): UPDATE_SCHEMA,
        cv.Optional("display_firmware"): UPDATE_SCHEMA,
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    if "m9_firmware" in config:
        upd = await update.new_update(config["m9_firmware"])
        await cg.register_component(upd, config["m9_firmware"])
        cg.add(upd.set_hub(hub))
        cg.add(upd.set_target(KlereoFirmwareTarget.M9_MKPC))
        cg.add(hub.set_m9_firmware_update(upd))
    if "display_firmware" in config:
        upd = await update.new_update(config["display_firmware"])
        await cg.register_component(upd, config["display_firmware"])
        cg.add(upd.set_hub(hub))
        cg.add(upd.set_target(KlereoFirmwareTarget.DISPLAY_MKAF))
        cg.add(hub.set_display_firmware_update(upd))
