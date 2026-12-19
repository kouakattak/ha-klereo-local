import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text

from . import CONF_KLEREO_ID, KlereoLocalHub, klereo_ns

DEPENDENCIES = ["klereo_local"]

KlereoScheduleText = klereo_ns.class_("KlereoScheduleText", text.Text)

# Position in kScheduleOutIdx (klereo_local.h)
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
        **{
            cv.Optional(k): text.text_schema(KlereoScheduleText, icon=icon, mode="TEXT")
            for k, (_, icon) in SCHEDULES.items()
        },
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    for key, (idx, _) in SCHEDULES.items():
        if key in config:
            var = await text.new_text(config[key], hub, idx)
            cg.add(hub.set_schedule_text(idx, var))
