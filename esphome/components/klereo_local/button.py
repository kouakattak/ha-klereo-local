import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_KLEREO_ID, KlereoLocalHub, klereo_ns

DEPENDENCIES = ["klereo_local"]

KlereoSyncClockButton = klereo_ns.class_("KlereoSyncClockButton", button.Button)
KlereoApplyDiscoveryButton = klereo_ns.class_("KlereoApplyDiscoveryButton", button.Button)
KlereoCheckFwButton = klereo_ns.class_("KlereoCheckFwButton", button.Button)
KlereoUsbBackupButton = klereo_ns.class_("KlereoUsbBackupButton", button.Button)
KlereoRefreshM9HardwareButton = klereo_ns.class_("KlereoRefreshM9HardwareButton", button.Button)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        cv.Optional("sync_clock"): button.button_schema(
            KlereoSyncClockButton,
            icon="mdi:clock-sync",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional("apply_discovered_ids"): button.button_schema(
            KlereoApplyDiscoveryButton,
            icon="mdi:check-network",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional("check_klereo_updates"): button.button_schema(
            KlereoCheckFwButton,
            icon="mdi:update",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional("usb_backup"): button.button_schema(
            KlereoUsbBackupButton,
            icon="mdi:content-save-all",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional("refresh_m9_hardware"): button.button_schema(
            KlereoRefreshM9HardwareButton,
            icon="mdi:auto-fix",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    if "sync_clock" in config:
        btn = await button.new_button(config["sync_clock"], hub)
        cg.add(hub.set_sync_clock_button(btn))
    if "apply_discovered_ids" in config:
        await button.new_button(config["apply_discovered_ids"], hub)
    if "check_klereo_updates" in config:
        await button.new_button(config["check_klereo_updates"], hub)
    if "usb_backup" in config:
        btn = await button.new_button(config["usb_backup"], hub)
        cg.add(hub.set_usb_backup_button(btn))
    if "refresh_m9_hardware" in config:
        await button.new_button(config["refresh_m9_hardware"], hub)
