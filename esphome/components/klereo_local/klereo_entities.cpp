// Home Assistant entities of KlereoLocalHub: state publishing and entity controls.
#include "klereo_local.h"

#include <algorithm>
#include <iterator>
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#ifdef USE_NETWORK
#include "esphome/components/network/util.h"
#endif

namespace esphome {
namespace klereo_local {

static const char *const TAG = "klereo_local";

// ============================================================================
// Publish state updates to registered ESPHome entities
// ============================================================================

static constexpr uint8_t kAuxOutIdx[4] = {5, 6, 7, 9};

// Each M9 frame refreshes a whole block of entities: only forward real changes to Home Assistant.
// NAN means "unknown" and is published once, when a known value is lost.
template<typename Entity> static void publish_number_if_changed(Entity *e, float value) {
  if (e == nullptr) return;
  if (std::isnan(value) ? (!e->has_state() || std::isnan(e->state)) : (e->has_state() && e->state == value)) return;
  e->publish_state(value);
}

#ifdef USE_SENSOR
static void publish_probe(esphome::sensor::Sensor *s, const KlinkState &st, std::initializer_list<uint8_t> candidates) {
  bool received = false;
  for (uint8_t idx : candidates) {
    const auto &p = st.probes[idx];
    received |= p.valid_val;
    if (p.valid_val && p.filtered_value > -900.0f) {
      publish_number_if_changed(s, p.filtered_value);
      return;
    }
  }
  if (received) publish_number_if_changed(s, NAN);  // Probe removed or faulty: do not freeze the last measurement
}
#endif

#ifdef USE_SELECT
static bool parse_access_level_label(const std::string &label, AccessLevel &out) {
  if (label == "Readonly (0)") { out = AccessLevel::READONLY; return true; }
  if (label == "Client (10)") { out = AccessLevel::CLIENT; return true; }
  if (label == "Avancé (16)") { out = AccessLevel::ADVANCED; return true; }
  if (label == "Piscinier (18)") { out = AccessLevel::PISCINIER; return true; }
  if (label == "Expert (20)") { out = AccessLevel::EXPERT; return true; }
  if (label == "S.A.V. (30)") { out = AccessLevel::SAV; return true; }
  if (label == "B.E. (40)") { out = AccessLevel::BE; return true; }
  return false;
}

static void publish_option_if_changed(esphome::select::Select *sel, const char *label) {
  if (!sel->has_state() || std::string(sel->current_option().c_str()) != label) sel->publish_state(label);
}

// Entities never anticipate the result: an accepted command is published when the M9 acknowledges it.
static void settle_select(esphome::select::Select *sel, const KlereoLocalHub *hub, bool accepted,
                          const std::string &value) {
  if (!accepted && sel->has_state()) {
    sel->publish_state(std::string(sel->current_option().c_str()));  // Snap back
  } else if (accepted && !hub->last_command_queued()) {
    sel->publish_state(value);
  }
}

static const char *aux_mode_to_label(const OutputData &o) {
  uint8_t m = o.mode & 0x0Fu;
  uint8_t st = (o.mode >> 4) & 0x0Fu;
  switch (m) {
    case 0: return (st == 0 && !o.is_on()) ? "Arrêt" : "Marche";
    case 1: return "Plages horaires";
    case 2: return "Minuterie";
    case 4: return "Synchro";
    case 8: return "Impulsion";
    default: return nullptr;
  }
}

static const char *heater_mode_to_label(const OutputData &o) {
  switch (o.mode & 0x0Fu) {
    case 0: return "Arrêt";
    case 1: return "Auto";
    case 2: return "Refroidissement";
    case 3: return "Chauffage";
    default: return nullptr;
  }
}

static const char *ph_mode_to_label(const OutputData &o) {
  switch (o.mode & 0x0Fu) {
    case 0: return "Arrêt";
    case 2: return "Proportionnel";
    case 3: return "Régulé";
    case 4: return "Synchro";
    default: return nullptr;
  }
}

static const char *disinf_mode_to_label(const OutputData &o) {
  switch (o.mode & 0x0Fu) {
    case 0: return "Arrêt";
    case 1: return "Plages horaires";
    case 2: return "Température / Éco";
    case 3: return "Régulé";
    case 4: return "Synchro";
    case 5: return "Traitement Choc";
    default: return nullptr;
  }
}

static const char *floc_mode_to_label(const OutputData &o) {
  switch (o.mode & 0x0Fu) {
    case 0: return "Arrêt";
    case 2: return "Proportionnel";
    default: return nullptr;
  }
}

static const char *pool_mode_to_label(uint8_t v) {
  switch (v) {
    case 0: return "Arrêt";
    case 1: return "Éco";
    case 2: return "Confort";
    case 4: return "Hivernage";
    default: return nullptr;
  }
}

static const char *trait_type_to_label(uint8_t v) {
  switch (v) {
    case 0: return "Aucun";
    case 1: return "Chlore liquide";
    case 2: return "Électrolyseur";
    case 3: return "Électrolyseur KL1";
    case 4: return "Oxygène actif";
    case 5: return "Brome";
    case 6: return "Électrolyseur KL2";
    case 8: return "Électrolyseur KL3";
    default: return nullptr;
  }
}

static const char *ph_type_to_label(uint8_t v) {
  switch (v) {
    case 0: return "Aucun";
    case 1: return "pH-Minus";
    case 2: return "pH-Plus";
    default: return nullptr;
  }
}

static const char *heater_type_to_label(uint8_t v) {
  switch (v) {
    case 0: return "Aucun";
    case 1: return "Chauffage / PAC ON-OFF";
    case 2: return "PAC EasyTherm";
    case 3: return "ON-OFF sans consigne";
    case 4: return "PAC KlereoTherm / InoPac";
    default: return nullptr;
  }
}
#endif

void KlereoLocalHub::publish_state_updates(uint8_t cmd) {
  if (cmd == RESP_PROBE_VAL) {
#ifdef USE_SENSOR
    publish_probe(s_water_temp_, state_, {16, 2, 12});
    publish_probe(s_air_temp_, state_, {1});
    publish_probe(s_air2_temp_, state_, {19});
    publish_probe(s_air3_temp_, state_, {20});
    publish_probe(s_box_temp_, state_, {0});
    publish_probe(s_ph_, state_, {17, 3, 9});
    publish_probe(s_redox_, state_, {18, 4, 10});
    publish_probe(s_chlorine_, state_, {11, 22});
    publish_probe(s_pressure_, state_, {5, 13, 14, 21});
    publish_probe(s_ph_tank_, state_, {6});
    publish_probe(s_chlorine_tank_, state_, {7});
    publish_probe(s_floc_tank_, state_, {23});
    publish_probe(s_flow1_, state_, {15});
    publish_probe(s_flow2_, state_, {24});
#endif
#ifdef USE_BINARY_SENSOR
    if (bs_cover_ && state_.probes[8].valid_val) {
      if (state_.probes[8].filtered_value > -900.0f) bs_cover_->publish_state(state_.probes[8].filtered_value <= 50.0f);  // Contact x 100: 0 = open, 100 = closed, same threshold as the M9
      else bs_cover_->invalidate_state();
    }
#endif
  }

  if (cmd == RESP_OUT || cmd == RESP_SET_OUT_ACK || cmd == RESP_BROADCAST_OUTS) {
#ifdef USE_TEXT_SENSOR
    // Hybrid pump (output 15): slaved to the treatment, Klereo never lets the user set it, so shown read-only
    if (ts_hybrid_mode_ != nullptr && state_.outs[15].valid) {
      if (const char *lbl = disinf_mode_to_label(state_.outs[15])) {
        if (ts_hybrid_mode_->state != lbl) ts_hybrid_mode_->publish_state(lbl);
      }
    }
    if (ts_filt_speed_ != nullptr && state_.outs[1].valid) {
      const auto &o = state_.outs[1];
      const std::string txt = !o.is_on() ? "Arrêt" : o.run_speed == 0 ? "Marche" : "Vitesse " + std::to_string(o.run_speed);
      if (ts_filt_speed_->state != txt) ts_filt_speed_->publish_state(txt);
    }
#endif
#ifdef USE_BINARY_SENSOR
    if (bs_filtration_ && state_.outs[1].valid) bs_filtration_->publish_state(state_.outs[1].is_on());
    if (bs_ph_running_ && state_.outs[2].valid) bs_ph_running_->publish_state(state_.outs[2].is_on());
    if (bs_disinf_running_ && state_.outs[3].valid) bs_disinf_running_->publish_state(state_.outs[3].is_on());
    if (bs_heater_running_ && state_.outs[4].valid) bs_heater_running_->publish_state(state_.outs[4].is_on());
    if (bs_floc_running_ && state_.outs[8].valid) bs_floc_running_->publish_state(state_.outs[8].is_on());
    if (bs_hybrid_running_ && state_.outs[15].valid) bs_hybrid_running_->publish_state(state_.outs[15].is_on());
    if (bs_shock_) bs_shock_->publish_state(state_.shock_active());
#endif
#ifdef USE_SENSOR
    for (uint8_t i = 0; i < 5; ++i) {
      const auto &o = state_.outs[kTimedOutIdx[i]];
      if (!o.valid) continue;
      if (cmd == RESP_OUT && s_out_today_[i]) publish_number_if_changed(s_out_today_[i], o.today_time / 3600.0f);
      // The M9 only counts down (in minutes) in timer mode; the rest of the time this field holds the full duration
      const bool counting = o.is_on() && (o.mode & 0x0Fu) == 2u;
      if (s_out_remaining_[i] && (cmd == RESP_OUT || !counting))
        publish_number_if_changed(s_out_remaining_[i], counting ? o.off_timer : 0.0f);
    }
#endif
#ifdef USE_SWITCH
    if (sw_lighting_ && state_.outs[0].valid) sw_lighting_->publish_state(state_.outs[0].is_on());
    for (uint8_t i = 0; i < 4; ++i) {
      if (sw_aux_[i] && state_.outs[kAuxOutIdx[i]].valid) sw_aux_[i]->publish_state(state_.outs[kAuxOutIdx[i]].is_on());
    }
#endif
#ifdef USE_NUMBER
    if (cmd == RESP_OUT) {
      if (num_light_auto_off_ && state_.outs[0].off_delay_valid) publish_number_if_changed(num_light_auto_off_, state_.outs[0].off_delay);
      for (uint8_t i = 0; i < 4; ++i) {
        if (num_aux_auto_off_[i] && state_.outs[kAuxOutIdx[i]].off_delay_valid)
          publish_number_if_changed(num_aux_auto_off_[i], state_.outs[kAuxOutIdx[i]].off_delay);
      }
    }
#endif
#ifdef USE_SELECT
    if (sel_filtration_mode_ && state_.outs[1].valid) {
      uint8_t m = state_.outs[1].mode & 0x0Fu;
      uint8_t st = (state_.outs[1].mode >> 4) & 0x0Fu;
      if (m == 3) publish_option_if_changed(sel_filtration_mode_, "Régulé");
      else if (m == 1) publish_option_if_changed(sel_filtration_mode_, "Plages horaires");
      else if (m == 2) publish_option_if_changed(sel_filtration_mode_, "Contre-lavage");
      else if (m == 0 && st == 0) publish_option_if_changed(sel_filtration_mode_, "Arrêt");
      else if (m == 0 && st >= 1 && st <= 4) {
        char buf[16];
        snprintf(buf, sizeof(buf), "Vitesse %u", st);
        publish_option_if_changed(sel_filtration_mode_, buf);
      }
    }
    if (sel_lighting_mode_ && state_.outs[0].valid) {
      if (const char *lbl = aux_mode_to_label(state_.outs[0])) publish_option_if_changed(sel_lighting_mode_, lbl);
    }
    if (sel_heater_mode_ && state_.outs[4].valid) {
      if (const char *lbl = heater_mode_to_label(state_.outs[4])) publish_option_if_changed(sel_heater_mode_, lbl);
    }
    if (sel_ph_mode_ && state_.outs[2].valid) {
      if (const char *lbl = ph_mode_to_label(state_.outs[2])) publish_option_if_changed(sel_ph_mode_, lbl);
    }
    if (sel_disinf_mode_ && state_.outs[3].valid) {
      if (const char *lbl = disinf_mode_to_label(state_.outs[3])) publish_option_if_changed(sel_disinf_mode_, lbl);
    }
    if (sel_floc_mode_ && state_.outs[8].valid) {
      if (const char *lbl = floc_mode_to_label(state_.outs[8])) publish_option_if_changed(sel_floc_mode_, lbl);
    }
    for (uint8_t i = 0; i < 4; ++i) {
      if (sel_aux_mode_[i] && state_.outs[kAuxOutIdx[i]].valid) {
        if (const char *lbl = aux_mode_to_label(state_.outs[kAuxOutIdx[i]])) publish_option_if_changed(sel_aux_mode_[i], lbl);
      }
    }
#endif
  }

  if (cmd == RESP_PARAMS) {
#ifdef USE_NUMBER
    if (num_chlorine_setpoint_ && state_.has_param_range(6, 4))
      publish_number_if_changed(num_chlorine_setpoint_, state_.chlorine_setpoint());
    if (num_ph_setpoint_ && state_.has_param_range(10, 4)) publish_number_if_changed(num_ph_setpoint_, state_.ph_setpoint());
    if (num_redox_setpoint_ && state_.has_param_range(14, 4))
      publish_number_if_changed(num_redox_setpoint_, state_.redox_setpoint());
    if (num_water_setpoint_ && state_.has_param_range(18, 4))
      publish_number_if_changed(num_water_setpoint_, state_.water_setpoint() > -900.0f ? state_.water_setpoint() : NAN);
    if (num_clean_filter_ && state_.has_param_range(22, 4)) publish_number_if_changed(num_clean_filter_, state_.param_f32(22));
    if (num_frost_threshold_ && state_.has_param_range(26, 4))
      publish_number_if_changed(num_frost_threshold_, state_.param_f32(26));
    // Stored in quarter hours, like schedules (96 = 24 h)
    if (num_max_filter_time_ && state_.has_param_range(5, 1))
      publish_number_if_changed(num_max_filter_time_, state_.param_u8(5) / 4.0f);
    if (num_heat_control_time_ && state_.has_param_range(4, 1)) {
      const uint8_t quarters = state_.param_u8(4);  // 255 = disabled (shown as 0), the M9 clamps the rest to 12 h
      publish_number_if_changed(num_heat_control_time_, quarters == 255 ? 0.0f : std::fmin(quarters / 4.0f, 12.0f));
    }
    if (num_pool_volume_ && state_.has_param_range(2, 1)) publish_number_if_changed(num_pool_volume_, state_.param_u8(2));
    if (num_pump_flow_cfg_ && state_.has_param_range(3, 1)) publish_number_if_changed(num_pump_flow_cfg_, state_.param_u8(3));
    if (num_ph_max_day_ && state_.has_param_range(74, 2)) publish_number_if_changed(num_ph_max_day_, state_.param_u16(74));
    if (num_trait_max_day_ && state_.has_param_range(88, 2)) publish_number_if_changed(num_trait_max_day_, state_.param_u16(88));
    if (num_shock_offset_ && state_.has_param_range(140, 4)) publish_number_if_changed(num_shock_offset_, state_.param_f32(140));
#endif
#ifdef USE_SELECT
    if (state_.has_param_range(130, 2)) {
      if (sel_pool_mode_) {
        if (const char *lbl = pool_mode_to_label(state_.pool_mode())) publish_option_if_changed(sel_pool_mode_, lbl);
      }
      if (sel_trait_type_) {
        if (const char *lbl = trait_type_to_label(state_.trait_mode())) publish_option_if_changed(sel_trait_type_, lbl);
      }
      if (sel_ph_type_) {
        if (const char *lbl = ph_type_to_label(state_.ph_mode())) publish_option_if_changed(sel_ph_type_, lbl);
      }
      if (sel_heater_type_) {
        if (const char *lbl = heater_type_to_label(state_.heater_mode())) publish_option_if_changed(sel_heater_type_, lbl);
      }
    }
#endif
#ifdef USE_SENSOR
    // Elec_TempSecurity: below this water temperature the electrolyser stops (-128: no limit)
    if (s_elec_min_temp_ && state_.has_param_range(126, 1)) {
      const int8_t t = static_cast<int8_t>(state_.param_u8(126));
      publish_number_if_changed(s_elec_min_temp_, t == -128 ? NAN : static_cast<float>(t));
    }
    if (s_filtration_today_ && state_.has_param_range(188, 4))
      publish_number_if_changed(s_filtration_today_, state_.param_u32(188) / 3600.0f);
    if (s_filtration_total_ && state_.has_param_range(102, 4))
      publish_number_if_changed(s_filtration_total_, state_.param_u32(102) / 3600.0f);
    if (s_heating_today_ && state_.has_param_range(202, 2))
      publish_number_if_changed(s_heating_today_, state_.param_u16(202) / 3600.0f);
    if (s_heating_total_ && state_.has_param_range(98, 4))
      publish_number_if_changed(s_heating_total_, state_.param_u32(98) / 3600.0f);
    if (s_ph_today_ml_ && state_.has_param_range(192, 2) && state_.has_param_range(71, 1))
      publish_number_if_changed(s_ph_today_ml_, state_.param_u16(192) * state_.param_u8(71) / 36.0f);
    if (s_ph_total_l_ && state_.has_param_range(76, 4) && state_.has_param_range(71, 1))
      publish_number_if_changed(s_ph_total_l_, state_.param_u32(76) * static_cast<float>(state_.param_u8(71)) / 36000.0f);
    if (s_trait_today_ml_ && state_.has_param_range(196, 2) && state_.has_param_range(85, 1))
      publish_number_if_changed(s_trait_today_ml_, state_.param_u16(196) * static_cast<float>(state_.param_u8(85)) / 36.0f);
    if (s_trait_total_l_ && state_.has_param_range(90, 4) && state_.has_param_range(85, 1))
      publish_number_if_changed(s_trait_total_l_, state_.param_u32(90) * static_cast<float>(state_.param_u8(85)) / 36000.0f);
    if (s_salt_grams_today_ && state_.has_param_range(234, 4))
      publish_number_if_changed(s_salt_grams_today_, state_.param_u32(234) / 1000.0f);
    if (s_regul_duration_ && state_.has_param_range(136, 4)) publish_number_if_changed(s_regul_duration_, state_.param_f32(136));
#endif
#ifdef USE_BINARY_SENSOR
    if (bs_shock_) bs_shock_->publish_state(state_.shock_active());
#endif
  }

  if (cmd == RESP_EXTRA_PARAMS) {
#ifdef USE_SENSOR
    if (state_.pmp_valid) {
      // PmpError bit 15: no data link with the pump (relay-driven pump; the cloud then shows -1000 W). Its
      // power, speed and flow are not measured: unknown rather than 0
      const bool linked = (state_.pmp_error() & 0x8000u) == 0;
      if (s_pump_watts_) publish_number_if_changed(s_pump_watts_, linked ? state_.pmp_watts() : NAN);
      if (s_pump_rpm_) publish_number_if_changed(s_pump_rpm_, linked ? state_.pmp_rpm() : NAN);
      if (s_pump_flow_) publish_number_if_changed(s_pump_flow_, linked ? state_.pmp_flow() : NAN);
      if (s_pump_speed_pct_) {
        // The M9 does not fill this field for a Pentair pump
        publish_number_if_changed(s_pump_speed_pct_, !linked || state_.pump_type() == 2u ? NAN : state_.pmp_speed_pct());
      }
      if (s_pump_error_) publish_number_if_changed(s_pump_error_, state_.pmp_error());
    }
    if (state_.has_param_range(85, 1)) {  // Same pump flow rate (Chlore_Debit) as the main disinfectant
      const float rate = state_.param_u8(85);
      if (s_hybrid_today_ml_ && state_.has_extra_range(93, 2))
        publish_number_if_changed(s_hybrid_today_ml_, state_.extra_u16(93) * rate / 36.0f);
      if (s_hybrid_total_l_ && state_.has_extra_range(95, 4))
        publish_number_if_changed(s_hybrid_total_l_, state_.extra_u32(95) * rate / 36000.0f);
    }
    for (uint8_t i = 0; i < 3; ++i) {
      if (s_elec_temp_[i] && state_.has_extra_range(100 + i, 1))
        publish_number_if_changed(s_elec_temp_[i], static_cast<int8_t>(state_.extra_u8(100 + i)));
    }
    if (s_elec_gas_ && state_.has_extra_range(111, 2)) publish_number_if_changed(s_elec_gas_, state_.extra_u16(111));
    if (s_elec_lifetime_ && state_.has_extra_range(121, 4))
      publish_number_if_changed(s_elec_lifetime_, state_.extra_u32(121) / 3600.0f);
    if (s_cell_voltage_ && state_.has_extra_range(107, 2))
      publish_number_if_changed(s_cell_voltage_, state_.extra_u16(107) / 100.0f);
    if (s_cell_current_ && state_.has_extra_range(109, 2)) {
      // A producing cell draws several amps: below 0.2 A it is offset noise, shown as 0 so it reads as stopped
      const float amps = state_.extra_u16(109) / 100.0f;
      publish_number_if_changed(s_cell_current_, amps < 0.2f ? 0.0f : amps);
    }
    if (s_cell_lifetime_ && state_.has_extra_range(113, 8))
      publish_number_if_changed(s_cell_lifetime_, (state_.extra_u32(113) + state_.extra_u32(117)) / 3600.0f);
#endif
#ifdef USE_NUMBER
    if (state_.has_extra_range(1, 10)) {
      for (uint8_t i = 0; i < 4; ++i) {
        // On a wired pump these bytes are relay numbers, not speeds
        publish_number_if_changed(num_vf_pct_[i], state_.pump_type() == 1u ? state_.vf_percent(i + 1) : NAN);
      }
    }
    if (num_display_contrast_ && state_.has_extra_range(17, 1))
      publish_number_if_changed(num_display_contrast_, state_.extra_u8(17));
    if (num_display_brightness_ && state_.has_extra_range(18, 1))
      publish_number_if_changed(num_display_brightness_, state_.extra_u8(18));
#endif
  }

  publish_inputs(cmd);
  if (cmd == RESP_PLAN || cmd == RESP_EXTRA_PARAMS) publish_schedules(cmd);

  if (cmd == RESP_ALERT) {
    process_alerts();
  }

  if (cmd == RESP_USB_STATUS) {
#ifdef USE_BINARY_SENSOR
    if (bs_usb_connected_m9_ != nullptr) bs_usb_connected_m9_->publish_state(is_usb_ready_for_m9());
#endif
#ifdef USE_TEXT_SENSOR
    if (ts_usb_status_ != nullptr) ts_usb_status_->publish_state(usb_key_.summary_string());
#endif
  }
}

void KlereoLocalHub::publish_inputs(uint8_t cmd) {
#ifdef USE_BINARY_SENSOR
  if (cmd == RESP_SESSION) {
    for (size_t i = 0; i < kInputCount; ++i) {
      if (bs_input_[i] != nullptr) bs_input_[i]->publish_state(state_.input_active(static_cast<M9Input>(i)));
    }
  }
#endif
#ifdef USE_TEXT_SENSOR
  if (!hw_profile_.valid) return;  // Which probes are fitted is not known yet
  for (size_t i = 0; i < kInputCount; ++i) {
    if (ts_input_role_[i] == nullptr) continue;
    const char *role = state_.input_role(static_cast<M9Input>(i), hw_profile_.probes_mask);
    if (role != nullptr && (!ts_input_role_[i]->has_state() || ts_input_role_[i]->state != role))
      ts_input_role_[i]->publish_state(role);
  }
#endif
  (void) cmd;
}

void KlereoLocalHub::process_alerts() {
  uint8_t fresh[16];
  size_t n_fresh = 0;
  bool changed = false;
  for (uint8_t i = 0; i < 16; ++i) {
    const auto &a = state_.alerts[i];
    const uint16_t bit = static_cast<uint16_t>(1u << i);
    const bool slot_known = (known_alerts_mask_ & bit) != 0;
    if (!a.valid || (slot_known && known_alerts_[i] == a.key())) continue;
    // What is found the very first time a slot is read is history, not news
    if (slot_known && a.active() &&
        std::find(std::begin(known_alerts_), std::end(known_alerts_), a.key()) == std::end(known_alerts_)) {
      fresh[n_fresh++] = a.code;
    }
    known_alerts_[i] = a.key();
    known_alerts_mask_ |= bit;
    changed = true;
  }
  if (changed) save_known_alerts_to_nvs();

  const AlertEntry *latest = nullptr;
  bool complete = true;
  uint8_t count = 0;
  std::string list;
  for (const auto &a : state_.alerts) {
    if (!a.valid) complete = false;
    if (!a.active()) continue;
    count++;
    if (latest == nullptr || a.timestamp >= latest->timestamp) latest = &a;
    const std::string text = describe_alert(a);
    if (list.size() + text.size() + 4 <= 250) list += (list.empty() ? "" : " ; ") + text;  // Home Assistant: 255 max
  }
  if (latest != nullptr || complete) {
    const std::string text = latest != nullptr ? describe_alert(*latest) : alert_code_label(0);
    if (text != last_alert_text_) {
      last_alert_text_ = text;
#ifdef USE_TEXT_SENSOR
      if (ts_last_alert_ != nullptr) ts_last_alert_->publish_state(text);
#endif
    }
  }
  if (complete) {  // "None" is only claimed once the 16 slots have been read
    bool suspended = false;
    for (const auto &a : state_.alerts) suspended |= a.active() && a.code == 34;
    on_alerts_complete(suspended, esphome::millis());
    if (list.empty()) list = alert_code_label(0);
#ifdef USE_SENSOR
    if (s_active_alerts_ != nullptr) publish_number_if_changed(s_active_alerts_, count);
#endif
    if (list != alert_list_text_) {
      alert_list_text_ = list;
#ifdef USE_TEXT_SENSOR
      if (ts_alert_list_ != nullptr) ts_alert_list_->publish_state(list);
#endif
    }
  }
#ifdef USE_EVENT
  for (size_t i = 0; i < n_fresh; ++i) {  // After the text sensors: an automation can read them
    if (ev_alert_ != nullptr) ev_alert_->trigger(alert_code_event_type(fresh[i]));
  }
#else
  (void) fresh;
#endif
}

void KlereoLocalHub::publish_schedules(uint8_t cmd) {
#ifdef USE_TEXT_SENSOR
  auto show = [](esphome::text_sensor::TextSensor *t, const std::string &v) {
    if (t != nullptr && t->state != v) t->publish_state(v);
  };
  for (uint8_t i = 0; i < kScheduleCount && cmd == RESP_PLAN; ++i) {
    const uint8_t plan = kSchedulePlanIdx[i];
    if (plan != 1 && state_.plan_valid[plan]) show(ts_schedule_[i], format_schedule(state_.plans[plan], false));
  }
  if (filtration_has_speed_schedule()) {
    if (state_.plan_vf_valid) show(ts_schedule_[1], format_schedule(state_.plan_vf, true));
  } else if (state_.plan_valid[1]) {
    show(ts_schedule_[1], format_schedule(state_.plans[1], false));
  }
  // Times worked out by the M9 in regulated mode. The speed is the same for the whole day (pump settings)
  if (ts_regul_schedule_ != nullptr && state_.plan_filtre_auto_valid) {
    std::string txt = format_schedule(state_.plan_filtre_auto, false);
    const uint8_t speed = state_.vf_function_speed(1);
    if (txt != "Aucune" && state_.has_extra_range(1, 10) && state_.pump_speed_count() > 1 && speed > 0) {
      char buf[24];
      if (state_.pump_type() == 1u) {
        std::snprintf(buf, sizeof(buf), " (V%u, %u %%)", static_cast<unsigned>(speed),
                      static_cast<unsigned>(state_.vf_percent(speed)));
      } else {
        std::snprintf(buf, sizeof(buf), " (V%u)", static_cast<unsigned>(speed));
      }
      txt += buf;
    }
    if (ts_regul_schedule_->state != txt) ts_regul_schedule_->publish_state(txt);
  }
#endif
}

// No valid M9 frame for 180 s: a pH automation must not keep acting on an old measurement.
void KlereoLocalHub::on_link_lost() {
  state_.forget_all();
  last_alert_text_.clear();
  alert_list_text_.clear();
#ifdef USE_SENSOR
  for (auto *s : {s_water_temp_,       s_air_temp_,       s_air2_temp_,     s_air3_temp_,     s_box_temp_,
                  s_ph_,               s_redox_,          s_chlorine_,      s_pressure_,
                  s_ph_tank_,          s_chlorine_tank_,  s_floc_tank_,     s_flow1_,         s_flow2_,
                  s_pump_watts_,       s_pump_rpm_,       s_pump_flow_,     s_pump_speed_pct_, s_pump_error_,
                  s_cell_voltage_,     s_cell_current_,   s_salt_grams_today_, s_cell_lifetime_, s_filtration_today_,
                  s_filtration_total_, s_heating_today_,  s_heating_total_, s_ph_today_ml_,   s_ph_total_l_,
                  s_trait_today_ml_,   s_trait_total_l_,  s_regul_duration_, s_rssi_,
                  s_hybrid_today_ml_,  s_hybrid_total_l_, s_active_alerts_, s_clock_offset_, s_elec_gas_, s_elec_lifetime_, s_elec_min_temp_,
                  s_elec_temp_[0],     s_elec_temp_[1],   s_elec_temp_[2]}) {
    publish_number_if_changed(s, NAN);
  }
  for (auto *s : s_out_today_) publish_number_if_changed(s, NAN);
  for (auto *s : s_out_remaining_) publish_number_if_changed(s, NAN);
#endif
#ifdef USE_BINARY_SENSOR
  for (auto *b : {bs_cover_, bs_filtration_, bs_ph_running_, bs_disinf_running_, bs_heater_running_, bs_floc_running_,
                  bs_hybrid_running_, bs_shock_}) {
    if (b != nullptr) b->invalidate_state();
  }
  for (auto *b : bs_input_) {
    if (b != nullptr) b->invalidate_state();
  }
  if (bs_usb_connected_m9_ != nullptr) bs_usb_connected_m9_->publish_state(false);
#endif
}

#ifdef USE_SELECT
void KlereoFiltrationModeSelect::control(const std::string &value) {
  bool ok = false;
  if (value == "Arrêt") ok = hub_->send_set_out(1, 0, 0);
  else if (value == "Vitesse 1") ok = hub_->send_set_out(1, 0, 1);
  else if (value == "Vitesse 2") ok = hub_->send_set_out(1, 0, 2);
  else if (value == "Vitesse 3") ok = hub_->send_set_out(1, 0, 3);
  else if (value == "Vitesse 4") ok = hub_->send_set_out(1, 0, 4);
  else if (value == "Régulé") ok = hub_->send_set_out(1, 3, 2);
  else if (value == "Plages horaires") ok = hub_->send_set_out(1, 1, 2);
  else if (value == "Contre-lavage") ok = hub_->send_set_out(1, 2, 1);  // Same frame as the display: runs the pump for offDelay
  settle_select(this, hub_, ok, value);
}

void KlereoAuxModeSelect::control(const std::string &value) {
  bool ok = false;
  if (value == "Arrêt") ok = hub_->send_set_out(out_idx_, 0, 0);
  else if (value == "Marche") ok = hub_->send_set_out(out_idx_, 0, 1);
  else if (value == "Plages horaires") ok = hub_->send_set_out(out_idx_, 1, 2);
  else if (value == "Minuterie") ok = hub_->send_set_out(out_idx_, 2, 1);  // State 2 would not start it
  else if (value == "Synchro") ok = hub_->send_set_out(out_idx_, 4, 2);
  else if (value == "Impulsion") ok = hub_->send_set_out(out_idx_, 8, 2);
  settle_select(this, hub_, ok, value);
}

void KlereoHeaterModeSelect::control(const std::string &value) {
  bool ok = false;
  if (value == "Arrêt") ok = hub_->send_set_out(4, 0, 0);
  else if (value == "Auto") ok = hub_->send_set_out(4, 1, 2);
  else if (value == "Refroidissement") ok = hub_->send_set_out(4, 2, 2);
  else if (value == "Chauffage") ok = hub_->send_set_out(4, 3, 2);
  settle_select(this, hub_, ok, value);
}

void KlereoPhModeSelect::control(const std::string &value) {
  bool ok = false;
  if (value == "Arrêt") ok = hub_->send_set_out(2, 0, 0);
  else if (value == "Proportionnel") ok = hub_->send_set_out(2, 2, 2);
  else if (value == "Régulé") ok = hub_->send_set_out(2, 3, 2);
  else if (value == "Synchro") ok = hub_->send_set_out(2, 4, 2);
  settle_select(this, hub_, ok, value);
}

void KlereoDisinfectantModeSelect::control(const std::string &value) {
  bool ok = false;
  if (value == "Arrêt") ok = hub_->send_set_out(out_idx_, 0, 0);
  else if (value == "Plages horaires") ok = hub_->send_set_out(out_idx_, 1, 2);
  else if (value == "Température / Éco") ok = hub_->send_set_out(out_idx_, 2, 2);
  else if (value == "Régulé") ok = hub_->send_set_out(out_idx_, 3, 2);
  else if (value == "Synchro") ok = hub_->send_set_out(out_idx_, 4, 2);
  else if (value == "Traitement Choc") ok = hub_->send_set_out(out_idx_, 5, 0);
  settle_select(this, hub_, ok, value);
}

void KlereoFlocculantModeSelect::control(const std::string &value) {
  bool ok = false;
  if (value == "Arrêt") ok = hub_->send_set_out(8, 0, 0);
  else if (value == "Proportionnel") ok = hub_->send_set_out(8, 2, 2);
  settle_select(this, hub_, ok, value);
}

void KlereoRegulModeSelect::control(const std::string &value) {
  uint8_t code = 0xFF;
  if (nibble_idx_ == 0) {
    if (value == "Arrêt") code = 0;
    else if (value == "Éco") code = 1;
    else if (value == "Confort") code = 2;
    else if (value == "Hivernage") code = 4;
  } else if (nibble_idx_ == 1) {
    if (value == "Aucun") code = 0;
    else if (value == "Chlore liquide") code = 1;
    else if (value == "Électrolyseur") code = 2;
    else if (value == "Électrolyseur KL1") code = 3;
    else if (value == "Oxygène actif") code = 4;
    else if (value == "Brome") code = 5;
    else if (value == "Électrolyseur KL2") code = 6;
    else if (value == "Électrolyseur KL3") code = 8;
  } else if (nibble_idx_ == 2) {
    if (value == "Aucun") code = 0;
    else if (value == "pH-Minus") code = 1;
    else if (value == "pH-Plus") code = 2;
  } else if (nibble_idx_ == 3) {
    if (value == "Aucun") code = 0;
    else if (value == "Chauffage / PAC ON-OFF") code = 1;
    else if (value == "PAC EasyTherm") code = 2;
    else if (value == "ON-OFF sans consigne") code = 3;
    else if (value == "PAC KlereoTherm / InoPac") code = 4;
  }
  settle_select(this, hub_, code != 0xFF && hub_->send_set_regul_mode_nibble(nibble_idx_, code), value);
}

void KlereoAccessLevelSelect::control(const std::string &value) {
  AccessLevel lvl = AccessLevel::READONLY;
  if (parse_access_level_label(value, lvl)) {
    hub_->set_runtime_access_level(lvl);
  }
}

void KlereoBridgeModeSelect::control(const std::string &value) {
  if (value == "Autonome (expérimental)") {
    hub_->set_runtime_mode(BridgeMode::STANDALONE);
  } else {
    hub_->set_runtime_mode(BridgeMode::COEXISTENCE);
  }
}
#endif

#ifdef USE_NUMBER
void KlereoNumber::control(float value) {
  if (!std::isfinite(value) || std::fabs(value) > 65535.0f) {
    hub_->report_command_status("Refusé : valeur non numérique ou hors limites");
    return;
  }
  bool ok = false;
  switch (kind_) {
    case KlereoNumberKind::PH_SETPOINT: ok = hub_->send_write_param_f32(10, value); break;
    case KlereoNumberKind::REDOX_SETPOINT: ok = hub_->send_write_param_f32(14, value); break;
    case KlereoNumberKind::WATER_SETPOINT: ok = hub_->send_write_param_f32(18, value); break;
    case KlereoNumberKind::CHLORINE_SETPOINT: ok = hub_->send_write_param_f32(6, value); break;
    case KlereoNumberKind::CLEAN_FILTER_PRESSURE: ok = hub_->send_write_param_f32(22, value); break;
    case KlereoNumberKind::FROST_THRESHOLD: ok = hub_->send_write_param_f32(26, value); break;
    case KlereoNumberKind::MAX_FILTER_TIME:
      ok = hub_->send_write_param_u8(5, static_cast<int>(std::lround(value * 4.0f)));
      break;
    case KlereoNumberKind::HEAT_CONTROL_TIME:
      ok = hub_->send_write_param_u8(4, value <= 0.0f ? 255 : static_cast<int>(std::lround(value * 4.0f)));
      break;
    case KlereoNumberKind::VF1_PERCENT:
    case KlereoNumberKind::VF2_PERCENT:
    case KlereoNumberKind::VF3_PERCENT:
    case KlereoNumberKind::VF4_PERCENT: {
      uint8_t idx = static_cast<uint8_t>(kind_) - static_cast<uint8_t>(KlereoNumberKind::VF1_PERCENT);
      ok = hub_->send_set_vf_speed_percent(static_cast<uint8_t>(idx + 1u),
                                           static_cast<int>(std::lround(value)));
      break;
    }
    case KlereoNumberKind::LIGHTING_AUTO_OFF:
      ok = hub_->send_set_auto_off(0, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::AUX1_AUTO_OFF:
      ok = hub_->send_set_auto_off(5, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::AUX2_AUTO_OFF:
      ok = hub_->send_set_auto_off(6, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::AUX3_AUTO_OFF:
      ok = hub_->send_set_auto_off(7, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::AUX4_AUTO_OFF:
      ok = hub_->send_set_auto_off(9, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::TRAIT_HOLD_HOURS:
      ok = hub_->send_trait_hold(static_cast<int>(std::lround(value)), 0);
      break;
    case KlereoNumberKind::PH_HOLD_HOURS:
      ok = hub_->send_trait_hold(static_cast<int>(std::lround(value)), 2);
      break;
    case KlereoNumberKind::POOL_VOLUME:
      ok = hub_->send_write_param_u8(2, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::PUMP_FLOW_CONFIG:
      ok = hub_->send_write_param_u8(3, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::PH_MAX_DAY:
      ok = hub_->send_write_param_u16(74, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::DISINFECTANT_MAX_DAY:
      ok = hub_->send_write_param_u16(88, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::SHOCK_OFFSET:
      ok = hub_->send_write_param_f32(140, value);
      break;
    case KlereoNumberKind::DISPLAY_BRIGHTNESS:
      ok = hub_->send_write_extra_u8(0x0012, static_cast<int>(std::lround(value)));
      break;
    case KlereoNumberKind::DISPLAY_CONTRAST:
      ok = hub_->send_write_extra_u8(0x0011, static_cast<int>(std::lround(value)));
      break;
  }
  if (ok && !hub_->last_command_queued()) {
    this->publish_state(value);
  } else if (!ok && this->has_state()) {
    this->publish_state(this->state);  // Snap back
  }
}
#endif

#ifdef USE_UPDATE
void KlereoFirmwareUpdate::setup() {
  this->update_info_.title =
      (target_ == KlereoFirmwareTarget::M9_MKPC) ? "Klereo Kompact M9 (MKPC)" : "Klereo Afficheur (MKAF)";
  this->update_info_.release_url = KLEREO_WHATSNEW_URL;
  this->state_ = esphome::update::UPDATE_STATE_UNKNOWN;
  this->refresh_from_hub();  // Installed version kept in NVS
}

void KlereoFirmwareUpdate::loop() {
  if (hub_ == nullptr) return;
  hub_->poll_fw_check_result();

  if (!initial_check_done_ && hub_->online_fw_check()) {
#ifdef USE_NETWORK
    if (!esphome::network::is_connected()) return;
#endif
    uint32_t now = esphome::millis();
    if (wifi_connected_ms_ == 0) {
      wifi_connected_ms_ = now;
      return;
    }
    if ((now - wifi_connected_ms_) >= 10000u) {
      initial_check_done_ = true;
      hub_->trigger_klereo_fw_check(false);
    }
  }
}

void KlereoFirmwareUpdate::update() {
  if (hub_ != nullptr && hub_->online_fw_check()) {
    hub_->trigger_klereo_fw_check(false);
  }
}

void KlereoFirmwareUpdate::check() {
  if (hub_ != nullptr) {
    hub_->trigger_klereo_fw_check(true);
  }
}

void KlereoFirmwareUpdate::perform(bool force) {
  (void) force;
  if (hub_ == nullptr) return;
  if (!hub_->is_usb_supported()) {
    ESP_LOGW(TAG, "Klereo USB firmware update blocked (%s): ESP32-S3 with USB OTG required",
             this->update_info_.title.c_str());
    hub_->report_command_status("Refusé : MAJ USB non supportée sur cet ESP (ESP32-S3 requis)");
    this->publish_state();
    return;
  }
  if (!hub_->is_usb_ready_for_m9()) {
    ESP_LOGW(TAG, "Klereo USB firmware update blocked (%s): ESP32-S3 not directly connected to M9 USB port",
             this->update_info_.title.c_str());
    hub_->report_command_status("Refusé : branchez l'ESP32-S3 directement sur le port USB du M9");
    this->publish_state();
    return;
  }
  ESP_LOGW(TAG,
           "Remote Klereo USB firmware flash (%s) is gated pending real M9 bootloader validation "
           "(issue #3). Download %s manually or wait for USB bootloader validation.",
           this->update_info_.title.c_str(), this->update_info_.firmware_url.c_str());
  hub_->report_command_status("Bloqué : validation bootloader M9 terrain requise (issue #3)");
  this->publish_state();
}

void KlereoFirmwareUpdate::refresh_from_hub() {
  if (hub_ == nullptr) return;
  const auto &idx = hub_->latest_software_index();
  const auto &entry = (target_ == KlereoFirmwareTarget::M9_MKPC) ? idx.m9_mkpc : idx.display_mkaf;
  const auto &installed =
      (target_ == KlereoFirmwareTarget::M9_MKPC) ? hub_->installed_m9_version() : hub_->installed_display_version();

  // Never publish without an installed version: Home Assistant would show an available update. The entity stays
  // hidden in that case (see apply_hardware_entity_filtering).
  if (installed.empty()) {
    this->update_info_.current_version.clear();
    this->update_info_.latest_version.clear();
    this->state_ = esphome::update::UPDATE_STATE_UNKNOWN;
    return;
  }

  this->update_info_.current_version = installed;
  if (!entry.found) {  // Online check disabled, pending or failed: show the installed version without any claim
    this->update_info_.latest_version = installed;
    this->update_info_.summary = "Dernière version en ligne non vérifiée";
    this->state_ = esphome::update::UPDATE_STATE_NO_UPDATE;
    this->publish_state();
    return;
  }
  this->update_info_.firmware_url = entry.url;
  this->update_info_.release_url = idx.release_url;
  this->update_info_.summary = entry.filename + " (officiel connect.klereo.fr/software/)";
  this->update_info_.latest_version = entry.version;
  this->state_ = (compare_klereo_version(installed, entry.version) < 0) ? esphome::update::UPDATE_STATE_AVAILABLE
                                                                        : esphome::update::UPDATE_STATE_NO_UPDATE;
  this->publish_state();
}
#endif

}  // namespace klereo_local
}  // namespace esphome
