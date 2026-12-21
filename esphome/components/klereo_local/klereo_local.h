#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#ifdef USE_ESP32
#include "esphome/core/helpers.h"
#endif

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif
#ifdef USE_NUMBER
#include "esphome/components/number/number.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#endif
#ifdef USE_UPDATE
#include "esphome/components/update/update_entity.h"
#endif
#ifdef USE_EVENT
#include "esphome/components/event/event.h"
#endif
#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

#include "duty_cycle.h"
#include "klereo_fw_checker.h"
#include "klink_codec.h"
#include "sx1262_fsk.h"
#include "usb_virtual_key.h"

namespace esphome {
namespace klereo_local {

// Outputs with a user schedule, and the number of their schedule (not the same numbering: 4 = flocculant)
// Last three: filtration not allowed, heating not allowed, skimming
static constexpr uint8_t kScheduleCount = 9;
static constexpr uint8_t kSkimmingSchedule = 8;
static constexpr uint8_t kScheduleOutIdx[kScheduleCount] = {0, 1, 5, 6, 7, 9, 1, 4, 1};
static constexpr uint8_t kSchedulePlanIdx[kScheduleCount] = {0, 1, 5, 6, 7, 8, 17, 16, 18};


enum class BridgeMode : uint8_t {
  COEXISTENCE = 0,
  STANDALONE = 1,
};

enum class KlereoFirmwareTarget : uint8_t {
  M9_MKPC = 0,
  DISPLAY_MKAF = 1,
};

#ifdef USE_UPDATE
class KlereoFirmwareUpdate;
#endif

struct TxJob {
  std::vector<uint8_t> body_no_ck;
  uint8_t expected_reply_cmd = RESP_ACK_OK;
  uint8_t expected_rx_raw_len = 38;  // L=5 ACK -> 17*2+2 = 36 B raw (+margin)
  uint8_t retries_left = 3;
  bool background = false;   // Autonomous read (polling, USB status): silent, lowest priority
  uint32_t created_ms = 0;
  // Read-modify-write of a shared register: the final bytes are computed from the cache just before transmitting,
  // so that two consecutive changes of the same register never overwrite each other.
  uint32_t rmw_mask = 0;
  uint32_t rmw_bits = 0;
};

enum class TxState : uint8_t { IDLE, CCA, TX_WAIT, RX_WAIT };

static constexpr uint8_t HW_FLAG_VF_PUMP = 0x01;
static constexpr uint8_t HW_FLAG_ELECTROLYZER = 0x02;
static constexpr uint8_t HW_FLAG_HAS_M9 = 0x04;
static constexpr uint8_t HW_FLAG_KLEREOFLO = 0x08;  // Bus KlereoFlô (PUMP_AQUAGEM): VF1..4Map holds % speeds (30..120%)

struct M9HardwareProfile {
  bool valid = false;
  uint32_t probes_mask = 0;  // bit i = probe i active (0x89 fval > -900 or 0x8A type 0xF_)
  uint16_t outs_mask = 0;    // bit i = output i mapped (0x96 map != 31)
  uint8_t flags = 0;         // HW_FLAG_*
};

// Hardware observed on the air for one M9. The Connect needs ~110 s to poll everything once.
struct HwObservation {
  M9HardwareProfile hw;
  uint32_t cfg_active_probes = 0;
  uint32_t first_ms = 0;
  bool started = false;
  bool seen_probe = false;
  bool seen_out = false;
  bool seen_extra = false;
  std::string m9_ver;       // Installed versions, from 0xAD
  std::string display_ver;
};

// One M9 heard during discovery (a neighbour's pool may be in range as well).
struct DiscoveredM9 {
  uint32_t replies = 0;       // Frames emitted by this M9
  float avg_rssi = -127.0f;   // Of the M9's own frames
  uint32_t display_addr = 0;
  uint32_t paired_connect = 0;  // From this M9's own 0xAD pairing table
  std::map<uint32_t, uint32_t> masters;  // Request source -> frames
  HwObservation obs;

  uint32_t connect_addr() const;
};

const char *access_level_label(AccessLevel lvl);

class KlereoLocalHub : public esphome::Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return esphome::setup_priority::DATA; }

  // Radio & protocol configuration setters (called by generated ESPHome Python code)
  Sx1262Fsk &radio() { return radio_; }
  void set_radio_override(IKlinkRadio *r) { radio_iface_ = (r != nullptr) ? r : &radio_; }
  void set_radio_config(const Sx1262Config &cfg) { radio_cfg_ = cfg; }
  void set_m9_address(uint32_t addr) { m9_addr_ = addr & 0xFFFFFFu; }
  void set_connect_address(uint32_t addr) { connect_addr_ = addr & 0xFFFFFFu; }
  // STANDALONE stays locked until it is validated on a real M9 (issue #2): every path that sets the mode
  // (YAML, NVS, HA select) goes through set_mode(). Only tests call set_standalone_allowed(true) for now.
  void set_standalone_allowed(bool allowed) { standalone_allowed_ = allowed; }
  void set_mode(BridgeMode mode) {
    mode_ = (mode == BridgeMode::STANDALONE && !standalone_allowed_) ? BridgeMode::COEXISTENCE : mode;
  }
  void set_discovery_mode(bool en) { discovery_mode_ = en; }
  void set_access_level(AccessLevel lvl) {
    access_level_ = lvl;
  }
  void set_enable_usb_key(bool en) { enable_usb_key_ = en; }
#ifdef USE_TIME
  void set_time(esphome::time::RealTimeClock *time) { time_ = time; }
#endif

  AccessLevel effective_access_level() const { return access_level_; }

  // Native HA runtime configuration (persisted in NVS — zero YAML recompile needed)
  bool set_runtime_access_level(AccessLevel target);
  bool set_runtime_mode(BridgeMode mode);
  BridgeMode mode() const { return mode_; }
  void set_runtime_discovery_mode(bool enabled);
  bool discovery_mode() const { return discovery_mode_; }
  uint32_t m9_address() const { return m9_addr_; }
  uint32_t connect_address() const { return connect_addr_; }
  bool apply_discovered_rf_ids();
  void set_online_fw_check(bool enabled);
  bool online_fw_check() const { return online_fw_check_; }
  void set_web_server_enabled(bool enabled);
  bool web_server_enabled() const { return web_server_enabled_; }
  bool web_server_applied() const { return web_server_applied_; }
  void poll_web_server_state();

  // Dynamic boot-time M9 entity filtering via EntityBase::set_internal() + NVS
  void set_filter_m9_entities(bool enabled);
  bool filter_m9_entities() const { return filter_m9_entities_; }
  bool apply_detected_m9_hardware();
  void set_saved_m9_hardware_profile(const M9HardwareProfile &prof) { hw_profile_ = prof; }
  const M9HardwareProfile &saved_m9_hardware_profile() const { return hw_profile_; }
  const M9HardwareProfile &detected_m9_hardware_profile() const { return observed_.hw; }
  void apply_hardware_entity_filtering();

  // Klereo official firmware check (https://connect.klereo.fr/software/) & native HA update entities
  void set_installed_versions(const std::string &m9_ver, const std::string &display_ver);
  void trigger_klereo_fw_check(bool force = false);
  void poll_fw_check_result();
  void apply_software_index(const KlereoSoftwareIndex &idx);
  const KlereoSoftwareIndex &latest_software_index() const { return latest_sw_; }
  const std::string &installed_m9_version() const { return installed_m9_ver_; }
  const std::string &installed_display_version() const { return installed_display_ver_; }
  const std::string &electrolyser_version() const { return electrolyser_ver_; }
  const std::string &sensor_board_version() const { return sensor_board_ver_; }

  // Command API (enforces RBAC + safety bounds + EEPROM deduplication + priority TX queue).
  // Arguments are plain ints so that out-of-range Home Assistant values are refused instead of being truncated.
  // Returning true means "accepted": the final result (ACK / failure) is reported through last_command_status().
  // On/off switch: an output already in timer mode stays in it (on = countdown), any other goes to manual mode
  bool send_output_switch(int out_idx, bool on);
  bool send_set_out(int out_idx, int mode, int state, bool apply_flags = false, uint16_t cust_flags = 0,
                    uint16_t recur_date = 0);
  bool send_set_auto_off(int out_idx, int minutes);
  bool send_write_param_f32(int offset, float value);
  bool send_write_param_u8(int offset, int value);
  bool send_write_param_u16(int offset, int value);
  bool send_write_param_raw(int offset, const std::vector<uint8_t> &bytes);
  bool send_write_param_hex(int offset, const std::string &hex_bytes);
  bool send_set_regul_mode_nibble(int nibble_0_to_3, int value);
  bool send_write_extra_u8(int offset, int value);
  bool send_write_extra_raw(int offset, const std::vector<uint8_t> &bytes);
  bool send_write_extra_hex(int offset, const std::string &hex_bytes);
  bool send_set_vf_speed_percent(int speed_1_to_4, int percent_30_to_120);
  bool send_set_vf_function_speed(int func_idx, int speed_0_to_4);
  bool send_set_plages(int plan_idx, const std::vector<uint8_t> &slots);
  bool send_set_plages_spec(int plan_idx, const std::string &spec);
  // Schedule of an output (index in kScheduleOutIdx). Filtration uses the per-speed schedule when the pump has speeds
  bool send_output_schedule(uint8_t idx, const std::string &spec);
  bool filtration_has_speed_schedule() const;
  static std::string format_schedule(const uint8_t *slots, bool with_speed);
  static bool parse_hex_bytes(const std::string &hex, std::vector<uint8_t> &out);
  static bool parse_schedule_spec(int plan_idx, const std::string &spec, std::vector<uint8_t> &out);
  bool send_trait_hold(int hours, int target = 0);
  bool send_sync_clock();
  bool send_enable_probe(int probe_idx, bool enabled);
  bool send_calibrate_probe(int probe_idx, float ref_value);
  bool send_set_probe_thresholds(int probe_idx, float min_val, float max_val);

  // USB / Backup / Restore / Reboot K-Link commands (MKAF213A <-> MKPC213A)
  bool send_usb_backup();
  bool send_usb_restore(uint8_t mode = 0);
  bool send_delayed_reboot();

  // Virtual USB key controls (ESP32-S3 TinyUSB MSC — requires ESP32-S3 OTG + direct USB link to M9)
  bool mount_usb_key(bool persist_on_reboot = true);
  bool unmount_usb_key();
  bool is_usb_supported() const { return usb_key_.is_supported(); }
  bool is_usb_ready_for_m9() const;
  UsbVirtualKey &usb_key() { return usb_key_; }
  void report_command_status(const std::string &msg) { publish_command_status(msg); }
  const std::string &last_command_status() const { return last_cmd_status_; }
  bool last_command_ok() const { return last_cmd_ok_; }
  // True when the last accepted command is waiting for the M9 (false = nothing to send, value already identical)
  bool last_command_queued() const { return last_cmd_queued_; }
  // True while a frame is being received or sent: not the time to block loop()
  bool is_radio_busy() const { return sync_pending_ || tx_state_ != TxState::IDLE; }
  bool is_tx_idle() const { return tx_state_ == TxState::IDLE && user_queue_.empty(); }
  uint32_t tx_airtime_last_hour_ms();
  float noise_floor_dbm() const;

  const KlinkState &state() const { return state_; }

  // Entity registration setters
#ifdef USE_SENSOR
  void set_water_temp_sensor(esphome::sensor::Sensor *s) { s_water_temp_ = s; }
  void set_air_temp_sensor(esphome::sensor::Sensor *s) { s_air_temp_ = s; }
  void set_air2_temp_sensor(esphome::sensor::Sensor *s) { s_air2_temp_ = s; }
  void set_air3_temp_sensor(esphome::sensor::Sensor *s) { s_air3_temp_ = s; }
  void set_box_temp_sensor(esphome::sensor::Sensor *s) { s_box_temp_ = s; }
  void set_ph_sensor(esphome::sensor::Sensor *s) { s_ph_ = s; }
  void set_redox_sensor(esphome::sensor::Sensor *s) { s_redox_ = s; }
  void set_chlorine_sensor(esphome::sensor::Sensor *s) { s_chlorine_ = s; }
  void set_pressure_sensor(esphome::sensor::Sensor *s) { s_pressure_ = s; }
  void set_ph_tank_sensor(esphome::sensor::Sensor *s) { s_ph_tank_ = s; }
  void set_chlorine_tank_sensor(esphome::sensor::Sensor *s) { s_chlorine_tank_ = s; }
  void set_flocculant_tank_sensor(esphome::sensor::Sensor *s) { s_floc_tank_ = s; }
  void set_flow1_sensor(esphome::sensor::Sensor *s) { s_flow1_ = s; }
  void set_flow2_sensor(esphome::sensor::Sensor *s) { s_flow2_ = s; }
  void set_pump_watts_sensor(esphome::sensor::Sensor *s) { s_pump_watts_ = s; }
  void set_pump_rpm_sensor(esphome::sensor::Sensor *s) { s_pump_rpm_ = s; }
  void set_pump_flow_sensor(esphome::sensor::Sensor *s) { s_pump_flow_ = s; }
  void set_pump_speed_pct_sensor(esphome::sensor::Sensor *s) { s_pump_speed_pct_ = s; }
  void set_pump_error_sensor(esphome::sensor::Sensor *s) { s_pump_error_ = s; }
  void set_cell_voltage_sensor(esphome::sensor::Sensor *s) { s_cell_voltage_ = s; }
  void set_cell_current_sensor(esphome::sensor::Sensor *s) { s_cell_current_ = s; }
  void set_salt_grams_today_sensor(esphome::sensor::Sensor *s) { s_salt_grams_today_ = s; }
  void set_cell_lifetime_sensor(esphome::sensor::Sensor *s) { s_cell_lifetime_ = s; }
  void set_filtration_today_sensor(esphome::sensor::Sensor *s) { s_filtration_today_ = s; }
  void set_filtration_total_sensor(esphome::sensor::Sensor *s) { s_filtration_total_ = s; }
  void set_heating_today_sensor(esphome::sensor::Sensor *s) { s_heating_today_ = s; }
  void set_heating_total_sensor(esphome::sensor::Sensor *s) { s_heating_total_ = s; }
  void set_ph_today_ml_sensor(esphome::sensor::Sensor *s) { s_ph_today_ml_ = s; }
  void set_ph_total_liters_sensor(esphome::sensor::Sensor *s) { s_ph_total_l_ = s; }
  void set_disinfectant_today_ml_sensor(esphome::sensor::Sensor *s) { s_trait_today_ml_ = s; }
  void set_disinfectant_total_liters_sensor(esphome::sensor::Sensor *s) { s_trait_total_l_ = s; }
  void set_hybrid_today_ml_sensor(esphome::sensor::Sensor *s) { s_hybrid_today_ml_ = s; }
  void set_hybrid_total_liters_sensor(esphome::sensor::Sensor *s) { s_hybrid_total_l_ = s; }
  void set_active_alerts_sensor(esphome::sensor::Sensor *s) { s_active_alerts_ = s; }
  void set_clock_offset_sensor(esphome::sensor::Sensor *s) { s_clock_offset_ = s; }
  void set_electrolyser_temp_a_sensor(esphome::sensor::Sensor *s) { s_elec_temp_[0] = s; }
  void set_electrolyser_temp_c_sensor(esphome::sensor::Sensor *s) { s_elec_temp_[1] = s; }
  void set_electrolyser_temp_r_sensor(esphome::sensor::Sensor *s) { s_elec_temp_[2] = s; }
  void set_electrolyser_gas_sensor(esphome::sensor::Sensor *s) { s_elec_gas_ = s; }
  void set_electrolyser_lifetime_sensor(esphome::sensor::Sensor *s) { s_elec_lifetime_ = s; }
  void set_electrolyser_min_temp_sensor(esphome::sensor::Sensor *s) { s_elec_min_temp_ = s; }
  void set_lighting_today_sensor(esphome::sensor::Sensor *s) { s_out_today_[0] = s; }
  void set_lighting_remaining_sensor(esphome::sensor::Sensor *s) { s_out_remaining_[0] = s; }
  void set_aux1_today_sensor(esphome::sensor::Sensor *s) { s_out_today_[1] = s; }
  void set_aux1_remaining_sensor(esphome::sensor::Sensor *s) { s_out_remaining_[1] = s; }
  void set_aux2_today_sensor(esphome::sensor::Sensor *s) { s_out_today_[2] = s; }
  void set_aux2_remaining_sensor(esphome::sensor::Sensor *s) { s_out_remaining_[2] = s; }
  void set_aux3_today_sensor(esphome::sensor::Sensor *s) { s_out_today_[3] = s; }
  void set_aux3_remaining_sensor(esphome::sensor::Sensor *s) { s_out_remaining_[3] = s; }
  void set_aux4_today_sensor(esphome::sensor::Sensor *s) { s_out_today_[4] = s; }
  void set_aux4_remaining_sensor(esphome::sensor::Sensor *s) { s_out_remaining_[4] = s; }
  void set_regul_duration_sensor(esphome::sensor::Sensor *s) { s_regul_duration_ = s; }
  void set_rssi_sensor(esphome::sensor::Sensor *s) { s_rssi_ = s; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_cover_open_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_cover_ = s; }
  void set_filtration_running_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_filtration_ = s; }
  void set_ph_running_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_ph_running_ = s; }
  void set_disinfectant_running_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_disinf_running_ = s; }
  void set_heater_running_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_heater_running_ = s; }
  void set_flocculant_running_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_floc_running_ = s; }
  void set_input_flow_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::FLOW, s); }
  void set_input_ab_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::AB, s); }
  void set_input_cd_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::CD, s); }
  void set_input_ef_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::EF, s); }
  void set_input_yz_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::YZ, s); }
  void set_input_gh_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::GH, s); }
  void set_input_ij_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::IJ, s); }
  void set_input_mc1_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::MC1, s); }
  void set_input_mc2_binary_sensor(esphome::binary_sensor::BinarySensor *s) { set_input(M9Input::MC2, s); }
  void set_input(M9Input in, esphome::binary_sensor::BinarySensor *s) { bs_input_[static_cast<size_t>(in)] = s; }
  void set_hybrid_running_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_hybrid_running_ = s; }
  void set_shock_active_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_shock_ = s; }
  void set_link_ok_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_link_ok_ = s; }
  void set_usb_connected_m9_binary_sensor(esphome::binary_sensor::BinarySensor *s) { bs_usb_connected_m9_ = s; }
#endif
#ifdef USE_SWITCH
  void set_lighting_switch(esphome::switch_::Switch *s) { sw_lighting_ = s; }
  void set_aux1_switch(esphome::switch_::Switch *s) { sw_aux_[0] = s; }
  void set_aux2_switch(esphome::switch_::Switch *s) { sw_aux_[1] = s; }
  void set_aux3_switch(esphome::switch_::Switch *s) { sw_aux_[2] = s; }
  void set_aux4_switch(esphome::switch_::Switch *s) { sw_aux_[3] = s; }
  void set_usb_key_switch(esphome::switch_::Switch *s) { sw_usb_key_ = s; }
  void set_discovery_mode_switch(esphome::switch_::Switch *s) { sw_discovery_mode_ = s; }
  void set_online_fw_check_switch(esphome::switch_::Switch *s) { sw_online_fw_check_ = s; }
  void set_web_server_switch(esphome::switch_::Switch *s) { sw_web_server_ = s; }
  void set_filter_m9_entities_switch(esphome::switch_::Switch *s) { sw_filter_m9_ = s; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_schedule_text_sensor(uint8_t idx, esphome::text_sensor::TextSensor *t) {
    if (idx < kScheduleCount) ts_schedule_[idx] = t;
  }
#endif
#ifdef USE_SELECT
  void set_filtration_mode_select(esphome::select::Select *s) { sel_filtration_mode_ = s; }
  void set_lighting_mode_select(esphome::select::Select *s) { sel_lighting_mode_ = s; }
  void set_heater_mode_select(esphome::select::Select *s) { sel_heater_mode_ = s; }
  void set_ph_mode_select(esphome::select::Select *s) { sel_ph_mode_ = s; }
  void set_disinfectant_mode_select(esphome::select::Select *s) { sel_disinf_mode_ = s; }
  void set_flocculant_mode_select(esphome::select::Select *s) { sel_floc_mode_ = s; }
  void set_aux1_mode_select(esphome::select::Select *s) { sel_aux_mode_[0] = s; }
  void set_aux2_mode_select(esphome::select::Select *s) { sel_aux_mode_[1] = s; }
  void set_aux3_mode_select(esphome::select::Select *s) { sel_aux_mode_[2] = s; }
  void set_aux4_mode_select(esphome::select::Select *s) { sel_aux_mode_[3] = s; }
  void set_pool_mode_select(esphome::select::Select *s) { sel_pool_mode_ = s; }
  void set_trait_type_select(esphome::select::Select *s) { sel_trait_type_ = s; }
  void set_ph_type_select(esphome::select::Select *s) { sel_ph_type_ = s; }
  void set_heater_type_select(esphome::select::Select *s) { sel_heater_type_ = s; }
  void set_access_level_select(esphome::select::Select *s) { sel_access_level_ = s; }
  void set_bridge_mode_select(esphome::select::Select *s) { sel_bridge_mode_ = s; }
#endif
#ifdef USE_NUMBER
  void set_ph_setpoint_number(esphome::number::Number *n) { num_ph_setpoint_ = n; }
  void set_redox_setpoint_number(esphome::number::Number *n) { num_redox_setpoint_ = n; }
  void set_water_setpoint_number(esphome::number::Number *n) { num_water_setpoint_ = n; }
  void set_chlorine_setpoint_number(esphome::number::Number *n) { num_chlorine_setpoint_ = n; }
  void set_clean_filter_number(esphome::number::Number *n) { num_clean_filter_ = n; }
  void set_frost_threshold_number(esphome::number::Number *n) { num_frost_threshold_ = n; }
  void set_max_filter_time_number(esphome::number::Number *n) { num_max_filter_time_ = n; }
  void set_heat_control_time_number(esphome::number::Number *n) { num_heat_control_time_ = n; }
  void set_vf1_percent_number(esphome::number::Number *n) { num_vf_pct_[0] = n; }
  void set_vf2_percent_number(esphome::number::Number *n) { num_vf_pct_[1] = n; }
  void set_vf3_percent_number(esphome::number::Number *n) { num_vf_pct_[2] = n; }
  void set_vf4_percent_number(esphome::number::Number *n) { num_vf_pct_[3] = n; }
  void set_lighting_auto_off_number(esphome::number::Number *n) { num_light_auto_off_ = n; }
  void set_aux1_auto_off_number(esphome::number::Number *n) { num_aux_auto_off_[0] = n; }
  void set_aux2_auto_off_number(esphome::number::Number *n) { num_aux_auto_off_[1] = n; }
  void set_aux3_auto_off_number(esphome::number::Number *n) { num_aux_auto_off_[2] = n; }
  void set_aux4_auto_off_number(esphome::number::Number *n) { num_aux_auto_off_[3] = n; }
  void set_trait_hold_number(esphome::number::Number *n) { num_trait_hold_ = n; }
  void set_ph_hold_number(esphome::number::Number *n) { num_ph_hold_ = n; }
  void set_pool_volume_number(esphome::number::Number *n) { num_pool_volume_ = n; }
  void set_pump_flow_config_number(esphome::number::Number *n) { num_pump_flow_cfg_ = n; }
  void set_ph_max_day_number(esphome::number::Number *n) { num_ph_max_day_ = n; }
  void set_disinfectant_max_day_number(esphome::number::Number *n) { num_trait_max_day_ = n; }
  void set_shock_offset_number(esphome::number::Number *n) { num_shock_offset_ = n; }
  void set_display_brightness_number(esphome::number::Number *n) { num_display_brightness_ = n; }
  void set_display_contrast_number(esphome::number::Number *n) { num_display_contrast_ = n; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_last_alert_text_sensor(esphome::text_sensor::TextSensor *t) { ts_last_alert_ = t; }
  void set_input_flow_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::FLOW, t); }
  void set_input_ab_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::AB, t); }
  void set_input_cd_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::CD, t); }
  void set_input_ef_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::EF, t); }
  void set_input_yz_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::YZ, t); }
  void set_input_gh_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::GH, t); }
  void set_input_ij_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::IJ, t); }
  void set_input_mc1_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::MC1, t); }
  void set_input_mc2_role_text_sensor(esphome::text_sensor::TextSensor *t) { set_input_role(M9Input::MC2, t); }
  void set_input_role(M9Input in, esphome::text_sensor::TextSensor *t) { ts_input_role_[static_cast<size_t>(in)] = t; }
  void set_alert_list_text_sensor(esphome::text_sensor::TextSensor *t) { ts_alert_list_ = t; }
  void set_discovery_text_sensor(esphome::text_sensor::TextSensor *t) { ts_discovery_ = t; }
  void set_usb_status_text_sensor(esphome::text_sensor::TextSensor *t) { ts_usb_status_ = t; }
  void set_electrolyser_version_text_sensor(esphome::text_sensor::TextSensor *t) { ts_electrolyser_ver_ = t; }
  void set_sensor_board_version_text_sensor(esphome::text_sensor::TextSensor *t) { ts_sensor_board_ver_ = t; }
  void set_klereo_latest_fw_text_sensor(esphome::text_sensor::TextSensor *t) { ts_klereo_latest_fw_ = t; }
  void set_last_command_status_text_sensor(esphome::text_sensor::TextSensor *t) { ts_last_cmd_status_ = t; }
  void set_regulated_schedule_text_sensor(esphome::text_sensor::TextSensor *s) { ts_regul_schedule_ = s; }
  void set_hybrid_mode_text_sensor(esphome::text_sensor::TextSensor *s) { ts_hybrid_mode_ = s; }
  void set_filtration_speed_text_sensor(esphome::text_sensor::TextSensor *s) { ts_filt_speed_ = s; }
#endif
#ifdef USE_BUTTON
  void set_sync_clock_button(esphome::button::Button *b) { btn_sync_clock_ = b; }
  void set_usb_backup_button(esphome::button::Button *b) { btn_usb_backup_ = b; }
#endif
#ifdef USE_EVENT
  void set_alert_event(esphome::event::Event *e) { ev_alert_ = e; }
#endif
#ifdef USE_UPDATE
  void set_m9_firmware_update(KlereoFirmwareUpdate *u) { upd_m9_fw_ = u; }
  void set_display_firmware_update(KlereoFirmwareUpdate *u) { upd_display_fw_ = u; }
#endif

 protected:
  void load_runtime_config_from_nvs();
  void save_runtime_config_to_nvs();
  void publish_config_entities();
  void publish_command_status(const std::string &msg);
  void process_alerts();
  void publish_inputs(uint8_t cmd);
  void publish_schedules(uint8_t cmd);
  void save_known_alerts_to_nvs();
  void poll_m9_clock(uint32_t now);
  void on_m9_clock();
  void save_installed_versions_to_nvs();
  void poll_module_versions(uint32_t now);
  void on_module_version(const ModuleVersion &v);
  void publish_module_versions();
  static void observe_m9_hardware(const Frame &f, HwObservation &obs);
  // 0 = a full cycle was observed, otherwise the remaining seconds
  static uint32_t observation_remaining_s(const HwObservation &obs);
  void poll_pending_hardware_profile();
  void poll_pending_reboot();
  void schedule_safe_reboot(uint32_t delay_ms = 500u);
  static void fw_check_task_entry(void *param);
  bool enqueue_tx(TxJob job);
  bool refuse(const std::string &reason);
  bool require_level(AccessLevel req);
  void process_rx();
  void read_passive_frames();
  void peek_passive_frames(uint32_t now);
  void attach_radio_interrupt();
  void set_sync_pending(bool pending);

  // Non-blocking transmitter: CCA -> TX -> RX, one step per loop(). Only the TX -> RX turnaround is awaited.
  void process_tx();
  bool activate_next_job();
  void step_cca(uint32_t now);
  void poll_output_recheck(uint32_t now);
  // Suspensions (0: pH + disinfectant, 1: pH): the M9 keeps the timer in RAM and never reports it
  void start_hold(int which, uint8_t hours, uint32_t now);
  void publish_hold(int which, uint32_t now);
  void poll_holds(uint32_t now);
  void on_alerts_complete(bool suspended, uint32_t now);
  void begin_transmission(uint32_t now);
  void step_tx_wait();
  void step_rx_wait();
  enum class AttemptResult : uint8_t { ACK, NACK, NO_REPLY };
  void finish_attempt(AttemptResult result);
  void finish_job();
  void fail_job(const std::string &reason);
  void cancel_all_jobs(const char *reason);
  void set_tx_state(TxState st);
  static bool materialize_rmw(TxJob &job, const KlinkState &st);
  void commit_write(const uint8_t *body, size_t len);
  void forget_write(const uint8_t *body, size_t len);
  // Cached value + every write still waiting in the queue
  bool effective_bytes(uint8_t write_cmd, uint16_t off, size_t len, uint8_t *out) const;
  bool enqueue_write(uint8_t write_cmd, uint16_t off, const uint8_t *data, size_t len);
  bool enqueue_rmw(uint8_t write_cmd, uint16_t off, size_t len, uint32_t mask, uint32_t bits);
  const char *check_param_bounds(uint8_t off, const std::vector<uint8_t> &bytes) const;
  const char *check_extra_bounds(uint8_t off, const std::vector<uint8_t> &bytes) const;

  void sample_noise_floor(uint32_t now);
  void poll_radio_health(uint32_t now);
  void poll_usb_status(uint32_t now);
  void poll_diagnostics(uint32_t now);
  void on_link_lost();
  void process_standalone_poll();
  void handle_decoded_frame(const Frame &f, int8_t rssi);
  void publish_state_updates(uint8_t cmd);
  void update_discovery_info(const Frame &f, int8_t rssi);
  void publish_discovery_summary(bool force);
  uint8_t next_cnt() { return ++tx_cnt_; }

  Sx1262Fsk radio_;
  IKlinkRadio *radio_iface_ = &radio_;
  Sx1262Config radio_cfg_;
  UsbVirtualKey usb_key_;
  KlinkState state_;

  uint32_t m9_addr_ = 0;
  uint32_t connect_addr_ = 0;
  BridgeMode mode_ = BridgeMode::COEXISTENCE;
  bool standalone_allowed_ = false;
  bool discovery_mode_ = false;
  bool enable_usb_key_ = false;
  AccessLevel access_level_ = AccessLevel::CLIENT;
  bool online_fw_check_ = true;      // Switchable OFF in HA for 100% offline mode
  bool web_server_enabled_ = false;  // Unauthenticated local web UI (port 80): opt-in from HA, persisted in NVS
  bool web_server_applied_ = true;   // Mirrors WebServerBase refcount acquired by WebServer::setup()
  bool web_server_dirty_ = false;
  uint32_t web_server_apply_at_ms_ = 0;
  bool filter_m9_entities_ = true;   // Hide M9 entities absent from detected hardware at boot (NVS persisted)
  M9HardwareProfile hw_profile_;     // Loaded from NVS at boot -> applied via set_internal()
  HwObservation observed_;           // Live hardware observed from our M9's radio frames
  bool hw_save_pending_ = false;     // IDs applied: save the profile & reboot once a full cycle was observed
  bool reboot_pending_ = false;
  uint32_t reboot_at_ms_ = 0;
  std::string last_cmd_status_;
  bool last_cmd_ok_ = true;
  bool last_cmd_queued_ = false;
  uint64_t known_alerts_[16] = {};  // Last content seen in each slot of the M9 (AlertEntry::key), persisted in NVS
  uint16_t known_alerts_mask_ = 0;  // Slots read at least once
  std::string last_alert_text_;
  std::string alert_list_text_;
  uint8_t alert_poll_idx_ = 0;
  bool clock_poll_armed_ = false;
  uint32_t next_clock_poll_ms_ = 0;

  KlereoSoftwareIndex latest_sw_;
  KlereoSoftwareIndex fw_pending_result_;
  std::string installed_m9_ver_;
  std::string installed_display_ver_;
  std::string electrolyser_ver_;     // Read with 0x73, kept in NVS like the two above
  std::string sensor_board_ver_;
  bool no_sensor_board_ = false;     // Every sensor board was asked and none exists
  uint8_t module_step_ = 0;          // Two questions per module
  uint8_t module_empty_replies_ = 0;
  bool module_round_hit_ = false;    // At least one version read in this round
  bool module_sensor_hit_ = false;
  bool module_poll_armed_ = false;
  uint32_t next_module_poll_ms_ = 0;
  std::atomic<bool> fw_task_running_{false};
  std::atomic<bool> fw_result_ready_{false};
  uint32_t last_fw_check_ms_ = 0;

  bool radio_ok_ = false;
  bool sync_pending_ = false;
  uint32_t sync_detected_ms_ = 0;
  uint32_t last_peek_ms_ = 0;
  int8_t reply_rssi_ = 0;  // Sampled while the M9 replies (0 = not yet)
  uint32_t last_m9_rx_ms_ = 0;
  uint32_t last_rssi_publish_ms_ = 0;
  uint32_t last_tx_end_ms_ = 0;
  uint32_t next_poll_ms_ = 0;
  uint16_t poll_step_ = 0;
  uint8_t tx_cnt_ = 0x40;
  bool link_state_ = false;

  TxState tx_state_ = TxState::IDLE;
  std::deque<TxJob> user_queue_;        // FIFO, always served before background reads
  std::deque<TxJob> background_queue_;
  TxJob active_job_;                    // Valid while tx_state_ != IDLE or job_active_
  bool job_active_ = false;
  bool rx_saw_sync_ = false;
  uint32_t step_started_ms_ = 0;        // Start of the current CCA / TX / RX step
  uint8_t loud_samples_ = 0;
  uint8_t recheck_out_ = 0;
  uint32_t recheck_out_ms_ = 0;  // 0 = nothing to read again
  bool hold_known_[2] = {false, false};
  uint32_t hold_start_ms_[2] = {0, 0};
  uint32_t hold_end_ms_[2] = {0, 0};
  bool hold_running_[2] = {false, false};
  uint32_t next_hold_tick_ms_ = 0;
  uint32_t quiet_since_ms_ = 0;
  uint32_t last_cca_sample_ms_ = 0;
  uint32_t tx_airtime_ms_ = 0;
  uint32_t rx_timeout_ms_ = 0;
  DutyCycleLimiter duty_;
#ifdef USE_ESP32
  esphome::HighFrequencyLoopRequester high_freq_;
  esphome::HighFrequencyLoopRequester rx_high_freq_;  // While a frame is being received
#endif

  int8_t noise_samples_[32] = {};
  uint8_t noise_count_ = 0;
  uint8_t noise_pos_ = 0;
  uint32_t last_noise_ms_ = 0;
  uint32_t last_diag_ms_ = 0;
  uint32_t last_radio_retry_ms_ = 0;

  bool usb_was_enumerated_ = false;
  uint32_t usb_status_ms_ = 0;
  uint32_t next_usb_poll_ms_ = 0;

  std::map<uint32_t, DiscoveredM9> discovered_;
  uint32_t last_discovery_publish_ms_ = 0;

#ifdef USE_TIME
  esphome::time::RealTimeClock *time_ = nullptr;
#endif
#ifdef USE_SENSOR
  esphome::sensor::Sensor *s_water_temp_ = nullptr;
  esphome::sensor::Sensor *s_air_temp_ = nullptr;
  esphome::sensor::Sensor *s_air2_temp_ = nullptr;
  esphome::sensor::Sensor *s_air3_temp_ = nullptr;
  esphome::sensor::Sensor *s_box_temp_ = nullptr;
  esphome::sensor::Sensor *s_ph_ = nullptr;
  esphome::sensor::Sensor *s_redox_ = nullptr;
  esphome::sensor::Sensor *s_chlorine_ = nullptr;
  esphome::sensor::Sensor *s_pressure_ = nullptr;
  esphome::sensor::Sensor *s_ph_tank_ = nullptr;
  esphome::sensor::Sensor *s_chlorine_tank_ = nullptr;
  esphome::sensor::Sensor *s_floc_tank_ = nullptr;
  esphome::sensor::Sensor *s_flow1_ = nullptr;
  esphome::sensor::Sensor *s_flow2_ = nullptr;
  esphome::sensor::Sensor *s_pump_watts_ = nullptr;
  esphome::sensor::Sensor *s_pump_rpm_ = nullptr;
  esphome::sensor::Sensor *s_pump_flow_ = nullptr;
  esphome::sensor::Sensor *s_pump_speed_pct_ = nullptr;
  esphome::sensor::Sensor *s_pump_error_ = nullptr;
  esphome::sensor::Sensor *s_cell_voltage_ = nullptr;
  esphome::sensor::Sensor *s_cell_current_ = nullptr;
  esphome::sensor::Sensor *s_salt_grams_today_ = nullptr;
  esphome::sensor::Sensor *s_cell_lifetime_ = nullptr;
  esphome::sensor::Sensor *s_filtration_today_ = nullptr;
  esphome::sensor::Sensor *s_filtration_total_ = nullptr;
  esphome::sensor::Sensor *s_heating_today_ = nullptr;
  esphome::sensor::Sensor *s_heating_total_ = nullptr;
  esphome::sensor::Sensor *s_ph_today_ml_ = nullptr;
  esphome::sensor::Sensor *s_ph_total_l_ = nullptr;
  esphome::sensor::Sensor *s_trait_today_ml_ = nullptr;
  esphome::sensor::Sensor *s_trait_total_l_ = nullptr;
  esphome::sensor::Sensor *s_hybrid_today_ml_ = nullptr;
  esphome::sensor::Sensor *s_hybrid_total_l_ = nullptr;
  esphome::sensor::Sensor *s_active_alerts_ = nullptr;
  esphome::sensor::Sensor *s_clock_offset_ = nullptr;
  esphome::sensor::Sensor *s_elec_gas_ = nullptr;
  esphome::sensor::Sensor *s_elec_lifetime_ = nullptr;
  esphome::sensor::Sensor *s_elec_min_temp_ = nullptr;
  esphome::sensor::Sensor *s_elec_temp_[3] = {};
  esphome::sensor::Sensor *s_out_today_[5] = {};      // Lighting, auxiliaries 1..4
  esphome::sensor::Sensor *s_out_remaining_[5] = {};
  esphome::sensor::Sensor *s_regul_duration_ = nullptr;
  esphome::sensor::Sensor *s_rssi_ = nullptr;
#endif
#ifdef USE_BINARY_SENSOR
  esphome::binary_sensor::BinarySensor *bs_cover_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_filtration_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_ph_running_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_disinf_running_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_heater_running_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_floc_running_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_hybrid_running_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_shock_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_input_[kInputCount] = {};
  esphome::binary_sensor::BinarySensor *bs_link_ok_ = nullptr;
  esphome::binary_sensor::BinarySensor *bs_usb_connected_m9_ = nullptr;
#endif
#ifdef USE_SWITCH
  esphome::switch_::Switch *sw_lighting_ = nullptr;
  esphome::switch_::Switch *sw_aux_[4] = {nullptr, nullptr, nullptr, nullptr};
  esphome::switch_::Switch *sw_usb_key_ = nullptr;
  esphome::switch_::Switch *sw_discovery_mode_ = nullptr;
  esphome::switch_::Switch *sw_online_fw_check_ = nullptr;
  esphome::switch_::Switch *sw_web_server_ = nullptr;
  esphome::switch_::Switch *sw_filter_m9_ = nullptr;
#endif
#ifdef USE_TEXT_SENSOR
  esphome::text_sensor::TextSensor *ts_schedule_[kScheduleCount] = {};
#endif
#ifdef USE_SELECT
  esphome::select::Select *sel_filtration_mode_ = nullptr;
  esphome::select::Select *sel_lighting_mode_ = nullptr;
  esphome::select::Select *sel_heater_mode_ = nullptr;
  esphome::select::Select *sel_ph_mode_ = nullptr;
  esphome::select::Select *sel_disinf_mode_ = nullptr;
  esphome::select::Select *sel_floc_mode_ = nullptr;
  esphome::select::Select *sel_aux_mode_[4] = {nullptr, nullptr, nullptr, nullptr};
  esphome::select::Select *sel_pool_mode_ = nullptr;
  esphome::select::Select *sel_trait_type_ = nullptr;
  esphome::select::Select *sel_ph_type_ = nullptr;
  esphome::select::Select *sel_heater_type_ = nullptr;
  esphome::select::Select *sel_access_level_ = nullptr;
  esphome::select::Select *sel_bridge_mode_ = nullptr;
#endif
#ifdef USE_NUMBER
  esphome::number::Number *num_ph_setpoint_ = nullptr;
  esphome::number::Number *num_redox_setpoint_ = nullptr;
  esphome::number::Number *num_water_setpoint_ = nullptr;
  esphome::number::Number *num_chlorine_setpoint_ = nullptr;
  esphome::number::Number *num_clean_filter_ = nullptr;
  esphome::number::Number *num_frost_threshold_ = nullptr;
  esphome::number::Number *num_max_filter_time_ = nullptr;
  esphome::number::Number *num_heat_control_time_ = nullptr;
  esphome::number::Number *num_vf_pct_[4] = {nullptr, nullptr, nullptr, nullptr};
  esphome::number::Number *num_light_auto_off_ = nullptr;
  esphome::number::Number *num_aux_auto_off_[4] = {nullptr, nullptr, nullptr, nullptr};
  esphome::number::Number *num_trait_hold_ = nullptr;
  esphome::number::Number *num_ph_hold_ = nullptr;
  esphome::number::Number *num_pool_volume_ = nullptr;
  esphome::number::Number *num_pump_flow_cfg_ = nullptr;
  esphome::number::Number *num_ph_max_day_ = nullptr;
  esphome::number::Number *num_trait_max_day_ = nullptr;
  esphome::number::Number *num_shock_offset_ = nullptr;
  esphome::number::Number *num_display_brightness_ = nullptr;
  esphome::number::Number *num_display_contrast_ = nullptr;
#endif
#ifdef USE_TEXT_SENSOR
  esphome::text_sensor::TextSensor *ts_last_alert_ = nullptr;
  esphome::text_sensor::TextSensor *ts_regul_schedule_ = nullptr;
  esphome::text_sensor::TextSensor *ts_hybrid_mode_ = nullptr;
  esphome::text_sensor::TextSensor *ts_filt_speed_ = nullptr;
  esphome::text_sensor::TextSensor *ts_alert_list_ = nullptr;
  esphome::text_sensor::TextSensor *ts_input_role_[kInputCount] = {};
  esphome::text_sensor::TextSensor *ts_discovery_ = nullptr;
  esphome::text_sensor::TextSensor *ts_usb_status_ = nullptr;
  esphome::text_sensor::TextSensor *ts_klereo_latest_fw_ = nullptr;
  esphome::text_sensor::TextSensor *ts_electrolyser_ver_ = nullptr;
  esphome::text_sensor::TextSensor *ts_sensor_board_ver_ = nullptr;
  esphome::text_sensor::TextSensor *ts_last_cmd_status_ = nullptr;
#endif
#ifdef USE_BUTTON
  esphome::button::Button *btn_sync_clock_ = nullptr;
  esphome::button::Button *btn_usb_backup_ = nullptr;
#endif
#ifdef USE_EVENT
  esphome::event::Event *ev_alert_ = nullptr;
#endif
#ifdef USE_UPDATE
  KlereoFirmwareUpdate *upd_m9_fw_ = nullptr;
  KlereoFirmwareUpdate *upd_display_fw_ = nullptr;
#endif
};

// ============================================================================
// Lightweight entity wrapper classes (switch / select / number / button)
// ============================================================================

#ifdef USE_SWITCH
class KlereoOutputSwitch : public esphome::switch_::Switch {
 public:
  KlereoOutputSwitch(KlereoLocalHub *hub, uint8_t out_idx) : hub_(hub), out_idx_(out_idx) {}
 protected:
  void write_state(bool state) override {
    // Accepted: the real state is published when the M9 acknowledges (0xAE), never before.
    if (!hub_->send_output_switch(out_idx_, state)) {
      // Force immediate snap-back to HA even when state didn't change (bypass ESPHome publish_dedup_)
#ifdef USE_ESP32
      this->publish_dedup_.next_unknown();
#endif
      this->publish_state(this->state);
    }
  }
  KlereoLocalHub *hub_;
  uint8_t out_idx_;
};

class KlereoUsbKeySwitch : public esphome::switch_::Switch {
 public:
  explicit KlereoUsbKeySwitch(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void write_state(bool state) override {
    bool ok = state ? hub_->mount_usb_key(true) : hub_->unmount_usb_key();
    if (ok) {
      this->publish_state(state);
    } else {
#ifdef USE_ESP32
      this->publish_dedup_.next_unknown();
#endif
      this->publish_state(this->state);
    }
  }
  KlereoLocalHub *hub_;
};

class KlereoDiscoveryModeSwitch : public esphome::switch_::Switch {
 public:
  explicit KlereoDiscoveryModeSwitch(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void write_state(bool state) override { hub_->set_runtime_discovery_mode(state); }
  KlereoLocalHub *hub_;
};

class KlereoOnlineFwCheckSwitch : public esphome::switch_::Switch {
 public:
  explicit KlereoOnlineFwCheckSwitch(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void write_state(bool state) override { hub_->set_online_fw_check(state); }
  KlereoLocalHub *hub_;
};

class KlereoWebServerSwitch : public esphome::switch_::Switch, public esphome::Component {
 public:
  explicit KlereoWebServerSwitch(KlereoLocalHub *hub) : hub_(hub) {}
  float get_setup_priority() const override { return esphome::setup_priority::LATE; }
  void loop() override {
    if (hub_ != nullptr) hub_->poll_web_server_state();
  }
 protected:
  void write_state(bool state) override {
    if (hub_ != nullptr) hub_->set_web_server_enabled(state);
  }
  KlereoLocalHub *hub_;
};

class KlereoFilterM9Switch : public esphome::switch_::Switch {
 public:
  explicit KlereoFilterM9Switch(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void write_state(bool state) override {
    if (hub_ != nullptr) hub_->set_filter_m9_entities(state);
  }
  KlereoLocalHub *hub_;
};
#endif


#ifdef USE_SELECT
class KlereoFiltrationModeSelect : public esphome::select::Select {
 public:
  explicit KlereoFiltrationModeSelect(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
};

class KlereoAuxModeSelect : public esphome::select::Select {
 public:
  KlereoAuxModeSelect(KlereoLocalHub *hub, uint8_t out_idx) : hub_(hub), out_idx_(out_idx) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
  uint8_t out_idx_;
};

class KlereoHeaterModeSelect : public esphome::select::Select {
 public:
  explicit KlereoHeaterModeSelect(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
};

class KlereoPhModeSelect : public esphome::select::Select {
 public:
  explicit KlereoPhModeSelect(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
};

class KlereoDisinfectantModeSelect : public esphome::select::Select {
 public:
  KlereoDisinfectantModeSelect(KlereoLocalHub *hub, uint8_t out_idx) : hub_(hub), out_idx_(out_idx) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
  uint8_t out_idx_;
};

class KlereoFlocculantModeSelect : public esphome::select::Select {
 public:
  explicit KlereoFlocculantModeSelect(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
};

class KlereoRegulModeSelect : public esphome::select::Select {
 public:
  KlereoRegulModeSelect(KlereoLocalHub *hub, uint8_t nibble_idx) : hub_(hub), nibble_idx_(nibble_idx) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
  uint8_t nibble_idx_;
};

class KlereoAccessLevelSelect : public esphome::select::Select {
 public:
  explicit KlereoAccessLevelSelect(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
};

class KlereoBridgeModeSelect : public esphome::select::Select {
 public:
  explicit KlereoBridgeModeSelect(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void control(const std::string &value) override;
  KlereoLocalHub *hub_;
};
#endif

#ifdef USE_NUMBER
enum class KlereoNumberKind : uint8_t {
  PH_SETPOINT,
  REDOX_SETPOINT,
  WATER_SETPOINT,
  CHLORINE_SETPOINT,
  CLEAN_FILTER_PRESSURE,
  FROST_THRESHOLD,
  MAX_FILTER_TIME,
  HEAT_CONTROL_TIME,
  VF1_PERCENT,
  VF2_PERCENT,
  VF3_PERCENT,
  VF4_PERCENT,
  LIGHTING_AUTO_OFF,
  AUX1_AUTO_OFF,
  AUX2_AUTO_OFF,
  AUX3_AUTO_OFF,
  AUX4_AUTO_OFF,
  TRAIT_HOLD_HOURS,
  PH_HOLD_HOURS,
  POOL_VOLUME,
  PUMP_FLOW_CONFIG,
  PH_MAX_DAY,
  DISINFECTANT_MAX_DAY,
  SHOCK_OFFSET,
  DISPLAY_BRIGHTNESS,
  DISPLAY_CONTRAST,
};

class KlereoNumber : public esphome::number::Number {
 public:
  KlereoNumber(KlereoLocalHub *hub, KlereoNumberKind kind) : hub_(hub), kind_(kind) {}
 protected:
  void control(float value) override;
  KlereoLocalHub *hub_;
  KlereoNumberKind kind_;
};
#endif

#ifdef USE_BUTTON
class KlereoSyncClockButton : public esphome::button::Button {
 public:
  explicit KlereoSyncClockButton(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void press_action() override { hub_->send_sync_clock(); }
  KlereoLocalHub *hub_;
};

class KlereoApplyDiscoveryButton : public esphome::button::Button {
 public:
  explicit KlereoApplyDiscoveryButton(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void press_action() override { hub_->apply_discovered_rf_ids(); }
  KlereoLocalHub *hub_;
};

class KlereoCheckFwButton : public esphome::button::Button {
 public:
  explicit KlereoCheckFwButton(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void press_action() override { hub_->trigger_klereo_fw_check(true); }
  KlereoLocalHub *hub_;
};

class KlereoUsbBackupButton : public esphome::button::Button {
 public:
  explicit KlereoUsbBackupButton(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void press_action() override { hub_->send_usb_backup(); }
  KlereoLocalHub *hub_;
};

class KlereoRefreshM9HardwareButton : public esphome::button::Button {
 public:
  explicit KlereoRefreshM9HardwareButton(KlereoLocalHub *hub) : hub_(hub) {}
 protected:
  void press_action() override { hub_->apply_detected_m9_hardware(); }
  KlereoLocalHub *hub_;
};
#endif

#ifdef USE_UPDATE
class KlereoFirmwareUpdate : public esphome::update::UpdateEntity, public esphome::PollingComponent {
 public:
  void set_hub(KlereoLocalHub *hub) { hub_ = hub; }
  void set_target(KlereoFirmwareTarget target) { target_ = target; }

  void setup() override;
  void loop() override;
  void update() override;
  float get_setup_priority() const override { return esphome::setup_priority::AFTER_WIFI; }

  void perform(bool force) override;
  void check() override;
  void refresh_from_hub();

 protected:
  KlereoLocalHub *hub_ = nullptr;
  KlereoFirmwareTarget target_ = KlereoFirmwareTarget::M9_MKPC;
  bool initial_check_done_ = false;
  uint32_t wifi_connected_ms_ = 0;
};
#endif

}  // namespace klereo_local
}  // namespace esphome
