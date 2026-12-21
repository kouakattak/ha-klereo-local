#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome {
namespace klereo_local {

// K-Link 868 MHz wire constants (verified RX + TX on Klereo Kompact M9)
static constexpr uint8_t KLINK_SYNC_WORD[4] = {0x55, 0x57, 0x55, 0x99};  // pre + "111" + Manchester(0xF5)
static constexpr uint8_t KLINK_HDR_MAGIC = 0xF5;
static constexpr uint8_t KLINK_HDR_SEP = 0x87;
static constexpr uint8_t KLINK_KIND_REQ = 0x5A;
static constexpr uint8_t KLINK_KIND_RESP = 0x54;
static constexpr uint8_t KLINK_TRAILER = 0x01;
static constexpr uint8_t KLINK_EOP_BYTE = 0xF8;  // "11111" + 000 padding

// K-Link request opcodes
enum RequestCmd : uint8_t {
  CMD_SET_CLOCK = 0x04,
  CMD_READ_PROBE_VAL = 0x05,
  CMD_READ_PROBE_CFG = 0x06,
  CMD_READ_CLOCK = 0x02,
  CMD_READ_PLAN = 0x09,
  CMD_SET_PLAGES = 0x0D,
  CMD_READ_ALL_OUTS = 0x0E,
  CMD_WRITE_ALL_OUTS = 0x0F,
  CMD_WRITE_PROBE_CFG = 0x12,
  CMD_READ_PARAMS = 0x13,
  CMD_WRITE_PARAMS = 0x14,
  CMD_READ_OUT = 0x1E,
  CMD_SET_OUT = 0x21,
  CMD_SET_AUTO_OFF = 0x23,
  CMD_READ_ALERT = 0x26,
  CMD_FLASH_INIT = 0x2C,
  CMD_FLASH_DATA = 0x2D,
  CMD_USB_STATUS_ALT = 0x2F,
  CMD_SET_PRIVILEGE = 0x30,
  CMD_USB_BACKUP_RESTORE = 0x31,
  CMD_DELAYED_REBOOT = 0x34,
  CMD_USB_STATUS = 0x3A,
  CMD_KEEPALIVE = 0x56,
  CMD_TRAIT_HOLD = 0x5B,
  CMD_READ_EXTRA_PARAMS = 0x5C,
  CMD_WRITE_EXTRA_PARAMS = 0x5D,
  CMD_READ_MODULE_VERSION = 0x73,
  CMD_INSTALLER_CFG = 0x74,
};

// K-Link response opcodes
enum ResponseCmd : uint8_t {
  RESP_BROADCAST_OUTS = 0x0F,
  RESP_PERIODIC_76 = 0x76,
  RESP_ACK_OK = 0x84,
  RESP_ACK_ERR = 0x85,
  RESP_CLOCK = 0x87,
  RESP_PROBE_VAL = 0x89,
  RESP_PROBE_CFG = 0x8A,
  RESP_PLAN = 0x8D,
  RESP_ALL_OUTS = 0x90,
  RESP_PARAMS = 0x91,
  RESP_OUT = 0x96,
  RESP_ALERT = 0x9A,
  RESP_USB_STATUS = 0xA1,
  RESP_SESSION = 0xAD,
  RESP_SET_OUT_ACK = 0xAE,
  RESP_EXTRA_PARAMS = 0xB0,
  RESP_MODULE_VERSION = 0xB4,
};

// Local display RBAC levels (exact match with MKAF213A.klr AffPriv + HA readonly=0)
enum class AccessLevel : uint8_t {
  READONLY = 0,
  CLIENT = 10,
  ADVANCED = 16,
  PISCINIER = 18,
  EXPERT = 20,
  SAV = 30,
  BE = 40,
};

struct Frame {
  uint32_t src = 0;         // 24-bit big-endian RF address
  uint32_t dst = 0;         // 24-bit big-endian RF address
  uint16_t hdr_flags = 0;   // 0x0043 = Q, 0x0000 = R
  uint8_t kind = 0;         // 0x5A = Q, 0x54 = R
  uint8_t cnt = 0;          // 8-bit rolling counter
  uint8_t arglen = 0;
  uint8_t cmd = 0;
  uint8_t body[112] = {};   // Complete body: kind, cnt, arglen, cmd, args..., ck_body
  uint8_t body_len = 0;     // L in header
  bool valid = false;

  bool is_request() const { return kind == KLINK_KIND_REQ; }
  bool is_response() const { return kind == KLINK_KIND_RESP; }
  const uint8_t *args() const { return body + 4; }
};

struct ProbeData {
  bool valid_val = false;
  bool valid_cfg = false;
  uint8_t index = 0;
  uint8_t flags[3] = {};
  float direct_value = -1000.0f;
  uint16_t direct_time = 0;
  float filtered_value = -1000.0f;
  uint16_t filtered_time = 0;
  float last_direct_value = -1000.0f;
  // Config (0x8A)
  uint8_t mask = 0;
  int16_t calib1 = 0;
  int16_t calib2 = 0;
  int16_t calib3 = 0;
  float seuil_min = 0.0f;
  float seuil_max = 0.0f;
  uint8_t type = 0;
};

struct OutputData {
  bool valid = false;
  uint8_t index = 0;
  uint8_t mode = 0;
  uint8_t map = 31;
  uint8_t run_speed = 0;  // Speed the pump is running at (map byte bits 5..7), 0 = none
  uint8_t status_flags = 0;
  uint16_t flags = 0;
  uint16_t off_delay = 0;
  bool off_delay_valid = false;  // Only 0x96 carries off_delay (not 0xAE / 0x0F)
  uint16_t off_timer = 0;
  uint32_t total_time = 0;
  uint32_t today_time = 0;
  uint16_t recur_date = 0;
  uint16_t clone_src = 0;

  bool is_on() const { return (flags & 0x0001u) != 0; }
};

// Flags of the disinfectant output (3). The M9 clears "start" once it has armed its 24 h timer, then sets "running".
static constexpr uint16_t kShockRunning = 0x0008;
static constexpr uint16_t kShockStart = 0x0010;

// Outputs whose daily running time and countdown are exposed: lighting, auxiliaries 1..4
static constexpr uint8_t kTimedOutIdx[5] = {0, 5, 6, 7, 9};

// One of the 16 alert slots of the M9. A new alert takes the first free slot, which is freed (code 0) when it ends:
// the slots are not sorted, and any of them may hold an active alert.
struct AlertEntry {
  bool valid = false;
  uint8_t index = 0;
  uint8_t code = 0;
  uint16_t param = 0;
  uint16_t flags = 0;
  uint32_t timestamp = 0;  // Increasing, but not a Unix time: position in the year (16 bits), then year - 2000

  bool active() const { return valid && code != 0; }
  uint64_t key() const {
    return code == 0 ? 0u : (static_cast<uint64_t>(timestamp) << 32) | (static_cast<uint32_t>(param) << 16) | code;
  }
};

// Contact inputs. FLOW is the flow switch wired to the Gen3 / Gen4 sensor module, MC1 / MC2 the contact of the older
// Gen1 / Gen2 ones; the others are terminals of the M9 itself.
enum class M9Input : uint8_t { FLOW, AB, CD, EF, YZ, GH, IJ, MC1, MC2 };
static constexpr size_t kInputCount = 9;

// Local date and time of the M9
struct M9Clock {
  bool valid = false;
  uint8_t year = 0;  // Since 2000
  uint8_t month = 0, day = 0, hour = 0, minute = 0, second = 0;
};
// a - b in seconds
int32_t clock_difference_s(const M9Clock &a, const M9Clock &b);

struct KlinkState {
  ProbeData probes[32];
  OutputData outs[16];
  AlertEntry alerts[16];

  M9Clock clock;

  uint8_t params[256] = {};
  uint8_t params_mask[32] = {};  // 1 bit per byte received
  uint8_t extra[256] = {};
  uint8_t extra_mask[32] = {};
  uint8_t pmp_raw[20] = {};      // ExtraParams 0x0500..0x0513
  bool pmp_valid = false;

  uint8_t plans[19][12] = {};
  bool plan_valid[19] = {};
  uint8_t plan_vf[36] = {};
  bool plan_vf_valid = false;
  uint8_t plan_filtre_auto[12] = {};
  bool plan_filtre_auto_valid = false;

  bool session_valid = false;
  uint32_t session_id1 = 0;
  uint32_t session_id2 = 0;
  // session_id1 / session_id2 of 0xAD are the M9 / display [board, software number, letter, bootloader low byte]:
  // 77 D5 41 37 = P119, 213A, boot 311. Empty when absent or implausible.
  static std::string version_from_session_id(uint32_t id);
  uint32_t pairing[3] = {};      // [M9, Display, Connect]
  uint32_t status_global = 0;

  // Contact inputs: raw state (closed, or 230 V present on GH / IJ) from status_global, and configured role.
  // The role is nullptr while what it depends on has not been read; installed_probes = bit mask of the probes of the M9.
  bool input_active(M9Input in) const;
  const char *input_role(M9Input in, uint32_t installed_probes) const;

  // USB status reported by M9 on 0x3A / 0x2F -> 0xA1 (MKPC213A @0x095AC)
  bool usb_status_valid = false;
  bool usb_key_present = false;
  bool usb_has_fprofile = false;
  bool usb_has_mkaf = false;
  bool usb_has_mkpc = false;
  std::string usb_detected_file;

  // Apply a decoded response frame into state; returns true if recognized
  bool apply_frame(const Frame &f);

  // Cache maintenance around writes: store what the M9 acknowledged, forget what may or may not have been applied
  void store_params(uint8_t off, const uint8_t *data, size_t len);
  void store_extra(uint16_t off, const uint8_t *data, size_t len);
  void forget_params(uint8_t off, size_t len);
  void forget_extra(uint16_t off, size_t len);
  // Drop every cached measurement / setting (radio link lost): nothing may be deduplicated against it any more
  void forget_all();

  // Typed readers for params[0..255] & extra[0..255]
  bool has_param_range(uint8_t off, uint8_t len) const;
  bool has_extra_range(uint8_t off, uint8_t len) const;
  uint8_t param_u8(uint8_t off) const;
  uint16_t param_u16(uint8_t off) const;
  uint32_t param_u32(uint8_t off) const;
  float param_f32(uint8_t off) const;
  uint8_t extra_u8(uint8_t off) const;
  uint16_t extra_u16(uint8_t off) const;
  uint32_t extra_u32(uint8_t off) const;

  // High-level convenience accessors (100% verified spec)
  float ph_setpoint() const { return param_f32(10); }
  float redox_setpoint() const { return param_f32(14); }
  float water_setpoint() const { return param_f32(18); }
  float chlorine_setpoint() const { return param_f32(6); }
  uint8_t pool_mode() const { return param_u16(130) & 0x0F; }
  uint8_t trait_mode() const { return (param_u16(130) >> 4) & 0x0F; }
  uint8_t ph_mode() const { return (param_u16(130) >> 8) & 0x0F; }
  uint8_t heater_mode() const { return (param_u16(130) >> 12) & 0x0F; }
  bool shock_active() const;
  bool store_plan(uint8_t idx, const uint8_t *slots, size_t len);

  // Variable-speed pump helpers (ExtraParams @0x0001..0x000E, @0x00B1..0x00B8)
  uint8_t pump_type() const { return (extra_u8(1) >> 3) & 0x07; }
  bool pump_has_contactor() const { return (extra_u32(7) >> 31) & 1u; }
  uint8_t pump_speed_count() const;
  uint8_t vf_percent(uint8_t speed_1_to_4) const;
  uint8_t vf_function_speed(uint8_t func_idx_0_to_31) const;

  // Real-time variable pump telemetry (0x0500..0x0513)
  int16_t pmp_watts() const;
  uint16_t pmp_rpm() const;
  uint16_t pmp_flow() const;
  uint16_t pmp_error() const;
  uint16_t pmp_speed_pct() const;
};

// Checksum helper: (0xFF - sum(data)) & 0xFF
uint8_t checksum(const uint8_t *data, size_t len);

// Manchester codec (MSB first: bit 1 -> 01, bit 0 -> 10)
// Decodes 2 raw bytes into 1 byte; returns false on any Manchester violation.
bool manchester_decode_byte(uint8_t raw_hi, uint8_t raw_lo, uint8_t &out_byte);
void manchester_encode_byte(uint8_t in_byte, uint8_t &raw_hi, uint8_t &raw_lo);

// Decode a single K-Link frame from raw bytes immediately following Sync Word 0x55575599
// (so raw[0..1] is Manchester(src[0])). Writes consumed raw bytes into consumed_raw if non-null.
bool decode_raw_after_sync(const uint8_t *raw, size_t raw_len, Frame &out, size_t *consumed_raw = nullptr);

// Decode a frame from already-decoded wire bytes starting at 0xF5 (useful for testing against text captures).
bool decode_wire_bytes(const uint8_t *wire, size_t wire_len, Frame &out);

// Scan a raw RX buffer (after the first hardware Sync Word 0x55575599) and extract 1 or more valid frames
// (handles tight Q + 0.25 ms + R pairs captured in a single 240 B SX1262 RX buffer).
std::vector<Frame> scan_raw_rx_buffer(const uint8_t *raw, size_t raw_len);

// Encode a K-Link request body (without ck_body) into raw TX bytes to load into SX1262 TX buffer
// (hardware emits Preamble 0xAA*4 + Sync Word 0x55575599; output starts at Manchester(src[0]) and ends with 0xF8).
std::vector<uint8_t> encode_tx_after_sync(uint32_t src, uint32_t dst, const uint8_t *body_no_ck, size_t body_no_ck_len,
                                          uint16_t hdr_flags = 0x0043);

// Request body builders (return body WITHOUT ck_body, ready for encode_tx_after_sync)
std::vector<uint8_t> build_read_probe_val(uint8_t cnt, uint8_t probe_idx);
std::vector<uint8_t> build_read_probe_cfg(uint8_t cnt, uint8_t probe_idx);
std::vector<uint8_t> build_read_out(uint8_t cnt, uint8_t out_idx);
std::vector<uint8_t> build_read_plan(uint8_t cnt, uint8_t plan_idx);
std::vector<uint8_t> build_read_params(uint8_t cnt, uint8_t offset, uint8_t len);
std::vector<uint8_t> build_read_extra_params(uint8_t cnt, uint16_t offset, uint8_t len);
std::vector<uint8_t> build_read_alert(uint8_t cnt, uint8_t alert_idx);
std::vector<uint8_t> build_read_clock(uint8_t cnt);

std::vector<uint8_t> build_set_out(uint8_t cnt, uint8_t out_idx, uint8_t mode, uint8_t state,
                                   bool apply_flags = false, uint16_t cust_flags = 0, uint16_t recur_date = 0);
std::vector<uint8_t> build_set_auto_off(uint8_t cnt, uint8_t out_idx, uint16_t minutes);
std::vector<uint8_t> build_write_params(uint8_t cnt, uint8_t offset, const uint8_t *data, uint8_t len);
std::vector<uint8_t> build_write_param_f32(uint8_t cnt, uint8_t offset, float val);
std::vector<uint8_t> build_write_extra_params(uint8_t cnt, uint16_t offset, const uint8_t *data, uint8_t len);
std::vector<uint8_t> build_write_extra_u8(uint8_t cnt, uint16_t offset, uint8_t val);
std::vector<uint8_t> build_write_extra_u32(uint8_t cnt, uint16_t offset, uint32_t val);
std::vector<uint8_t> build_set_plages(uint8_t cnt, uint8_t plan_idx, const uint8_t *slots, uint8_t slots_len);
std::vector<uint8_t> build_set_clock(uint8_t cnt, uint8_t dow_0_sun, uint8_t day, uint8_t month, uint8_t year_2000,
                                     uint8_t hour, uint8_t minute, uint8_t second);
std::vector<uint8_t> build_trait_hold(uint8_t cnt, uint8_t hours, uint8_t target = 0);  // 0=both, 2=pH, 3=Trait
std::vector<uint8_t> build_enable_probe(uint8_t cnt, uint8_t probe_idx, bool enabled);
std::vector<uint8_t> build_calibrate_probe(uint8_t cnt, uint8_t probe_idx, float ref_value);
std::vector<uint8_t> build_set_probe_thresholds(uint8_t cnt, uint8_t probe_idx, float min_val, float max_val);

// USB, Backup/Restore, Privilege & Reboot builders (MKAF213A <-> MKPC213A)
std::vector<uint8_t> build_usb_status(uint8_t cnt, uint8_t sub = 0);

// Version of a module behind the M9 (electrolyser, sensor boards...). The M9 answers with its cached value and only then
// asks the module: the first answer after an M9 start is empty, so the question must be sent twice.
struct ModuleVersion {
  uint8_t board = 0;   // Klereo board number (P124 -> 124), 0 = module absent or not read yet
  uint8_t index = 0;   // 0 / 1: first / second electrolyser
  std::string text;    // "2.13A (P124-A)"
};
std::vector<uint8_t> build_read_module_version(uint8_t cnt, uint8_t module, uint8_t index = 0);
bool parse_module_version(const Frame &f, ModuleVersion &out);
std::vector<uint8_t> build_usb_backup(uint8_t cnt);
std::vector<uint8_t> build_usb_restore(uint8_t cnt, uint8_t mode = 0);
std::vector<uint8_t> build_set_privilege(uint8_t cnt, AccessLevel level, uint8_t flags = 0);
std::vector<uint8_t> build_delayed_reboot(uint8_t cnt);

// RBAC permission checks (exact match with MKAF213A.klr local display privileges)
bool is_chemical_output(uint8_t out_idx);
AccessLevel required_level_for_set_out(uint8_t out_idx, uint8_t mode);
AccessLevel required_level_for_param(uint8_t offset);
AccessLevel required_level_for_extra_param(uint16_t offset);
AccessLevel required_level_for_vf_function(uint8_t func_idx_0_to_31);
AccessLevel required_level_for_installer_sub(uint8_t sub_cmd);
bool check_access(AccessLevel active, AccessLevel required);
const char *access_level_name(AccessLevel lvl);
const char *alert_code_label(uint8_t code);
// Label + what the parameter designates + code, e.g. "Seuil minimum : pH (code 7)"
std::string describe_alert(const AlertEntry &a);
const char *alert_code_event_type(uint8_t code);

}  // namespace klereo_local
}  // namespace esphome
