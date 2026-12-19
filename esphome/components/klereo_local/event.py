import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import event

from . import CONF_KLEREO_ID, KlereoLocalHub

DEPENDENCIES = ["klereo_local"]

ALERT_EVENT_TYPES = [
    "defaut_sonde",
    "pile_faible",
    "seuil_minimum",
    "seuil_maximum",
    "hors_gel",
    "fuite_eau",
    "filtration",
    "suspension_regulation",
    "max_injection_atteint",
    "electrolyseur",
    "pompe_a_chaleur",
    "alerte_systeme",
]

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        cv.Optional("alert"): event.event_schema(icon="mdi:alert-circle"),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    if "alert" in config:
        ev = await event.new_event(config["alert"], event_types=ALERT_EVENT_TYPES)
        cg.add(hub.set_alert_event(ev))
