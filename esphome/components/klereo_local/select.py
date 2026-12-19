import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_KLEREO_ID, KlereoLocalHub, klereo_ns

DEPENDENCIES = ["klereo_local"]

KlereoFiltrationModeSelect = klereo_ns.class_("KlereoFiltrationModeSelect", select.Select)
KlereoAuxModeSelect = klereo_ns.class_("KlereoAuxModeSelect", select.Select)
KlereoHeaterModeSelect = klereo_ns.class_("KlereoHeaterModeSelect", select.Select)
KlereoPhModeSelect = klereo_ns.class_("KlereoPhModeSelect", select.Select)
KlereoDisinfectantModeSelect = klereo_ns.class_("KlereoDisinfectantModeSelect", select.Select)
KlereoFlocculantModeSelect = klereo_ns.class_("KlereoFlocculantModeSelect", select.Select)
KlereoRegulModeSelect = klereo_ns.class_("KlereoRegulModeSelect", select.Select)
KlereoAccessLevelSelect = klereo_ns.class_("KlereoAccessLevelSelect", select.Select)
KlereoBridgeModeSelect = klereo_ns.class_("KlereoBridgeModeSelect", select.Select)

FILTRATION_OPTIONS = [
    "Arrêt",
    "Vitesse 1",
    "Vitesse 2",
    "Vitesse 3",
    "Vitesse 4",
    "Plages horaires",
    "Régulé",
    "Contre-lavage",
]

AUX_OPTIONS = [
    "Arrêt",
    "Marche",
    "Minuterie",
    "Impulsion",
    "Plages horaires",
    "Synchro",
]

HEATER_OPTIONS = [
    "Arrêt",
    "Chauffage",
    "Refroidissement",
    "Auto",
]

PH_MODE_OPTIONS = [
    "Arrêt",
    "Régulé",
    "Proportionnel",
    "Synchro",
]

DISINFECTANT_MODE_OPTIONS = [
    "Arrêt",
    "Régulé",
    "Température / Éco",
    "Plages horaires",
    "Synchro",
    "Traitement Choc",
]

HYBRID_MODE_OPTIONS = DISINFECTANT_MODE_OPTIONS[:-1]  # The M9 only runs a shock on output 3

FLOCCULANT_MODE_OPTIONS = [
    "Arrêt",
    "Proportionnel",
]

POOL_MODE_OPTIONS = [
    "Arrêt",
    "Éco",
    "Confort",
    "Hivernage",
]

TRAIT_TYPE_OPTIONS = [
    "Aucun",
    "Chlore liquide",
    "Électrolyseur",
    "Électrolyseur KL1",
    "Oxygène actif",
    "Brome",
    "Électrolyseur KL2",
    "Électrolyseur KL3",
]

PH_TYPE_OPTIONS = [
    "Aucun",
    "pH-Minus",
    "pH-Plus",
]

HEATER_TYPE_OPTIONS = [
    "Aucun",
    "Chauffage / PAC ON-OFF",
    "PAC EasyTherm",
    "ON-OFF sans consigne",
    "PAC KlereoTherm / InoPac",
]

ACCESS_LEVEL_OPTIONS = [
    "Readonly (0)",
    "Client (10)",
    "Avancé (16)",
    "Piscinier (18)",
    "Expert (20)",
    "S.A.V. (30)",
    "B.E. (40)",
]

BRIDGE_MODE_OPTIONS = [
    "Coexistence (Connect)",
    "Autonome (expérimental)",
]

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_KLEREO_ID): cv.use_id(KlereoLocalHub),
        cv.Optional("filtration_mode"): select.select_schema(KlereoFiltrationModeSelect, icon="mdi:pump"),
        cv.Optional("lighting_mode"): select.select_schema(KlereoAuxModeSelect, icon="mdi:lightbulb-auto"),
        cv.Optional("heater_mode"): select.select_schema(KlereoHeaterModeSelect, icon="mdi:fire"),
        cv.Optional("ph_mode"): select.select_schema(KlereoPhModeSelect, icon="mdi:ph"),
        cv.Optional("disinfectant_mode"): select.select_schema(KlereoDisinfectantModeSelect, icon="mdi:flask"),
        cv.Optional("flocculant_mode"): select.select_schema(
            KlereoFlocculantModeSelect, icon="mdi:water-opacity", entity_category=ENTITY_CATEGORY_CONFIG
        ),
        cv.Optional("hybrid_mode"): select.select_schema(
            KlereoDisinfectantModeSelect, icon="mdi:flask-plus", entity_category=ENTITY_CATEGORY_CONFIG
        ),
        cv.Optional("aux1_mode"): select.select_schema(KlereoAuxModeSelect, icon="mdi:tune"),
        cv.Optional("aux2_mode"): select.select_schema(KlereoAuxModeSelect, icon="mdi:tune"),
        cv.Optional("aux3_mode"): select.select_schema(KlereoAuxModeSelect, icon="mdi:tune"),
        cv.Optional("aux4_mode"): select.select_schema(KlereoAuxModeSelect, icon="mdi:tune"),
        cv.Optional("pool_mode"): select.select_schema(KlereoRegulModeSelect, icon="mdi:pool"),
        cv.Optional("trait_type"): select.select_schema(
            KlereoRegulModeSelect, icon="mdi:flask-outline", entity_category=ENTITY_CATEGORY_CONFIG
        ),
        cv.Optional("ph_type"): select.select_schema(
            KlereoRegulModeSelect, icon="mdi:ph", entity_category=ENTITY_CATEGORY_CONFIG
        ),
        cv.Optional("heater_type"): select.select_schema(
            KlereoRegulModeSelect, icon="mdi:heat-pump", entity_category=ENTITY_CATEGORY_CONFIG
        ),
        cv.Optional("access_level"): select.select_schema(
            KlereoAccessLevelSelect, icon="mdi:shield-account", entity_category=ENTITY_CATEGORY_CONFIG
        ),
        cv.Optional("bridge_mode"): select.select_schema(
            KlereoBridgeModeSelect, icon="mdi:radio-tower", entity_category=ENTITY_CATEGORY_CONFIG
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_KLEREO_ID])
    if "filtration_mode" in config:
        sel = await select.new_select(config["filtration_mode"], hub, options=FILTRATION_OPTIONS)
        cg.add(hub.set_filtration_mode_select(sel))
    if "lighting_mode" in config:
        sel = await select.new_select(config["lighting_mode"], hub, 0, options=AUX_OPTIONS)
        cg.add(hub.set_lighting_mode_select(sel))
    if "heater_mode" in config:
        sel = await select.new_select(config["heater_mode"], hub, options=HEATER_OPTIONS)
        cg.add(hub.set_heater_mode_select(sel))
    if "ph_mode" in config:
        sel = await select.new_select(config["ph_mode"], hub, options=PH_MODE_OPTIONS)
        cg.add(hub.set_ph_mode_select(sel))
    if "disinfectant_mode" in config:
        sel = await select.new_select(config["disinfectant_mode"], hub, 3, options=DISINFECTANT_MODE_OPTIONS)
        cg.add(hub.set_disinfectant_mode_select(sel))
    if "flocculant_mode" in config:
        sel = await select.new_select(config["flocculant_mode"], hub, options=FLOCCULANT_MODE_OPTIONS)
        cg.add(hub.set_flocculant_mode_select(sel))
    if "hybrid_mode" in config:
        sel = await select.new_select(config["hybrid_mode"], hub, 15, options=HYBRID_MODE_OPTIONS)
        cg.add(hub.set_hybrid_mode_select(sel))
    for key, out_idx, setter in [
        ("aux1_mode", 5, "set_aux1_mode_select"),
        ("aux2_mode", 6, "set_aux2_mode_select"),
        ("aux3_mode", 7, "set_aux3_mode_select"),
        ("aux4_mode", 9, "set_aux4_mode_select"),
    ]:
        if key in config:
            sel = await select.new_select(config[key], hub, out_idx, options=AUX_OPTIONS)
            cg.add(getattr(hub, setter)(sel))
    for key, nibble_idx, opts, setter in [
        ("pool_mode", 0, POOL_MODE_OPTIONS, "set_pool_mode_select"),
        ("trait_type", 1, TRAIT_TYPE_OPTIONS, "set_trait_type_select"),
        ("ph_type", 2, PH_TYPE_OPTIONS, "set_ph_type_select"),
        ("heater_type", 3, HEATER_TYPE_OPTIONS, "set_heater_type_select"),
    ]:
        if key in config:
            sel = await select.new_select(config[key], hub, nibble_idx, options=opts)
            cg.add(getattr(hub, setter)(sel))
    if "access_level" in config:
        sel = await select.new_select(config["access_level"], hub, options=ACCESS_LEVEL_OPTIONS)
        cg.add(hub.set_access_level_select(sel))
    if "bridge_mode" in config:
        sel = await select.new_select(config["bridge_mode"], hub, options=BRIDGE_MODE_OPTIONS)
        cg.add(hub.set_bridge_mode_select(sel))
