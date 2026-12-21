#include "klink_codec.h"

#include <cstdio>
#include <cstring>

namespace esphome {
namespace klereo_local {

namespace {

// Decode 1 raw byte (4 Manchester symbol pairs) into a 4-bit nibble (0..15), or 0xFF if invalid.
// Wire encoding (MSB first): bit 1 = 01 (b1=0,b0=1), bit 0 = 10 (b1=1,b0=0).
static uint8_t decode_nibble_lut_entry(uint8_t raw) {
  uint8_t nib = 0;
  for (int i = 3; i >= 0; --i) {
    uint8_t pair = (raw >> (i * 2)) & 0x03u;
    if (pair == 0x01u) {
      nib = static_cast<uint8_t>((nib << 1) | 1u);
    } else if (pair == 0x02u) {
      nib = static_cast<uint8_t>(nib << 1);
    } else {
      return 0xFFu;  // Manchester violation (00 or 11)
    }
  }
  return nib;
}

struct ManchesterTables {
  uint8_t dec_nibble[256];
  uint8_t enc_nibble[16];

  ManchesterTables() {
    for (int i = 0; i < 256; ++i) {
      dec_nibble[i] = decode_nibble_lut_entry(static_cast<uint8_t>(i));
    }
    for (int n = 0; n < 16; ++n) {
      uint8_t out = 0;
      for (int b = 3; b >= 0; --b) {
        out = static_cast<uint8_t>((out << 2) | (((n >> b) & 1) ? 0x01u : 0x02u));
      }
      enc_nibble[n] = out;
    }
  }
};

static const ManchesterTables &lut() {
  static const ManchesterTables tables;
  return tables;
}

static inline uint16_t rd_u16_le(const uint8_t *p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static inline int16_t rd_i16_le(const uint8_t *p) {
  return static_cast<int16_t>(rd_u16_le(p));
}

static inline uint32_t rd_u32_le(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

static inline uint32_t rd_u24_be(const uint8_t *p) {
  return (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | static_cast<uint32_t>(p[2]);
}

static inline float rd_f32_le(const uint8_t *p) {
  uint32_t u = rd_u32_le(p);
  float f = 0.0f;
  std::memcpy(&f, &u, sizeof(f));
  return f;
}

static inline void wr_f32_le(std::vector<uint8_t> &dst, float v) {
  uint32_t u = 0;
  std::memcpy(&u, &v, sizeof(u));
  dst.push_back(static_cast<uint8_t>(u & 0xFFu));
  dst.push_back(static_cast<uint8_t>((u >> 8) & 0xFFu));
  dst.push_back(static_cast<uint8_t>((u >> 16) & 0xFFu));
  dst.push_back(static_cast<uint8_t>((u >> 24) & 0xFFu));
}

static inline void set_bit(uint8_t *mask, uint8_t idx) { mask[idx >> 3] |= static_cast<uint8_t>(1u << (idx & 7u)); }
static inline bool get_bit(const uint8_t *mask, uint8_t idx) {
  return (mask[idx >> 3] & static_cast<uint8_t>(1u << (idx & 7u))) != 0;
}

}  // namespace

uint8_t checksum(const uint8_t *data, size_t len) {
  uint32_t s = 0;
  for (size_t i = 0; i < len; ++i) {
    s += data[i];
  }
  return static_cast<uint8_t>((0xFFu - (s & 0xFFu)) & 0xFFu);
}

bool manchester_decode_byte(uint8_t raw_hi, uint8_t raw_lo, uint8_t &out_byte) {
  const auto &t = lut();
  uint8_t hi = t.dec_nibble[raw_hi];
  uint8_t lo = t.dec_nibble[raw_lo];
  if (hi == 0xFFu || lo == 0xFFu) {
    return false;
  }
  out_byte = static_cast<uint8_t>((hi << 4) | lo);
  return true;
}

void manchester_encode_byte(uint8_t in_byte, uint8_t &raw_hi, uint8_t &raw_lo) {
  const auto &t = lut();
  raw_hi = t.enc_nibble[(in_byte >> 4) & 0x0Fu];
  raw_lo = t.enc_nibble[in_byte & 0x0Fu];
}

bool decode_wire_bytes(const uint8_t *wire, size_t wire_len, Frame &out) {
  out = Frame{};
  if (wire_len < 12 + 5) {
    return false;
  }
  if (wire[0] != KLINK_HDR_MAGIC || wire[4] != KLINK_HDR_SEP) {
    return false;
  }
  if (checksum(wire, 11) != wire[11]) {
    return false;
  }
  uint8_t L = wire[8];
  if (L < 5 || L > sizeof(out.body)) {
    return false;
  }
  if (wire_len < static_cast<size_t>(12u + L)) {
    return false;
  }
  const uint8_t *body = wire + 12;
  if (checksum(body, L - 1) != body[L - 1]) {
    return false;
  }
  if (body[0] != KLINK_KIND_REQ && body[0] != KLINK_KIND_RESP) {
    return false;
  }
  if (static_cast<size_t>(body[2]) + 5u != static_cast<size_t>(L)) {
    return false;
  }
  out.src = rd_u24_be(wire + 1);
  out.dst = rd_u24_be(wire + 5);
  out.hdr_flags = (static_cast<uint16_t>(wire[9]) << 8) | wire[10];
  out.kind = body[0];
  out.cnt = body[1];
  out.arglen = body[2];
  out.cmd = body[3];
  out.body_len = L;
  std::memcpy(out.body, body, L);
  out.valid = true;
  return true;
}

bool decode_raw_after_sync(const uint8_t *raw, size_t raw_len, Frame &out, size_t *consumed_raw) {
  out = Frame{};
  // Need at least 11 header bytes after 0xF5 -> 22 raw bytes
  if (raw_len < 22) {
    return false;
  }
  uint8_t wire[12 + sizeof(out.body) + 1];
  wire[0] = KLINK_HDR_MAGIC;
  for (size_t i = 0; i < 11; ++i) {
    if (!manchester_decode_byte(raw[2 * i], raw[2 * i + 1], wire[1 + i])) {
      return false;
    }
  }
  if (wire[4] != KLINK_HDR_SEP || checksum(wire, 11) != wire[11]) {
    return false;
  }
  uint8_t L = wire[8];
  if (L < 5 || L > sizeof(out.body)) {
    return false;
  }
  // Need L body bytes (+ optional trailing 0x01 byte)
  size_t need_bytes = static_cast<size_t>(11u + L);
  if (raw_len < need_bytes * 2) {
    return false;
  }
  for (size_t i = 0; i < L; ++i) {
    if (!manchester_decode_byte(raw[22 + 2 * i], raw[22 + 2 * i + 1], wire[12 + i])) {
      return false;
    }
  }
  if (!decode_wire_bytes(wire, 12u + L, out)) {
    return false;
  }
  size_t total_raw = need_bytes * 2;
  // Verify optional trailing 0x01 byte if present in raw buffer
  if (raw_len >= total_raw + 2) {
    uint8_t trailer = 0;
    if (manchester_decode_byte(raw[total_raw], raw[total_raw + 1], trailer) && trailer == KLINK_TRAILER) {
      total_raw += 2;
    }
  }
  if (consumed_raw != nullptr) {
    *consumed_raw = total_raw;
  }
  return true;
}

std::vector<Frame> scan_raw_rx_buffer(const uint8_t *raw, size_t raw_len) {
  std::vector<Frame> frames;
  if (raw == nullptr || raw_len < 22) {
    return frames;
  }

  // First frame is guaranteed byte-aligned at offset 0 right after hardware Sync Word 0x55575599
  Frame first;
  size_t consumed = 0;
  if (decode_raw_after_sync(raw, raw_len, first, &consumed)) {
    frames.push_back(first);
  } else {
    consumed = 0;
  }

  // Scan remaining bits for any second frame (e.g. tight M9 reply 0.25 ms after Connect query).
  // The second frame can land at any bit offset 0..7!
  const size_t start_bit = consumed * 8;
  const size_t total_bits = raw_len * 8;
  if (total_bits < start_bit + 32 + 22 * 8) {
    return frames;
  }

  auto get_bit_msb = [&](size_t bit_idx) -> uint32_t {
    return (raw[bit_idx >> 3] >> (7u - (bit_idx & 7u))) & 1u;
  };

  uint32_t win = 0;
  const uint32_t target_sync = 0x55575599u;
  size_t b = start_bit;
  while (b < total_bits) {
    win = (win << 1) | get_bit_msb(b);
    ++b;
    if (b - start_bit >= 32 && win == target_sync) {
      // Extract bit-aligned bytes starting at bit `b`
      size_t rem_bytes = (total_bits - b) / 8;
      if (rem_bytes >= 22) {
        std::vector<uint8_t> aligned(rem_bytes);
        size_t byte_off = b >> 3;
        unsigned shift = static_cast<unsigned>(b & 7u);
        if (shift == 0) {
          std::memcpy(aligned.data(), raw + byte_off, rem_bytes);
        } else {
          for (size_t i = 0; i < rem_bytes; ++i) {
            uint16_t pair = (static_cast<uint16_t>(raw[byte_off + i]) << 8) | raw[byte_off + i + 1];
            aligned[i] = static_cast<uint8_t>((pair >> (8u - shift)) & 0xFFu);
          }
        }
        Frame next;
        size_t next_consumed = 0;
        if (decode_raw_after_sync(aligned.data(), aligned.size(), next, &next_consumed)) {
          frames.push_back(next);
          b += next_consumed * 8;
          win = 0;
        }
      }
    }
  }

  return frames;
}

std::vector<uint8_t> encode_tx_after_sync(uint32_t src, uint32_t dst, const uint8_t *body_no_ck, size_t body_no_ck_len,
                                          uint16_t hdr_flags) {
  std::vector<uint8_t> wire;
  uint8_t L = static_cast<uint8_t>(body_no_ck_len + 1u);
  wire.reserve(12u + L + 1u);

  uint8_t hdr[12];
  hdr[0] = KLINK_HDR_MAGIC;
  hdr[1] = static_cast<uint8_t>((src >> 16) & 0xFFu);
  hdr[2] = static_cast<uint8_t>((src >> 8) & 0xFFu);
  hdr[3] = static_cast<uint8_t>(src & 0xFFu);
  hdr[4] = KLINK_HDR_SEP;
  hdr[5] = static_cast<uint8_t>((dst >> 16) & 0xFFu);
  hdr[6] = static_cast<uint8_t>((dst >> 8) & 0xFFu);
  hdr[7] = static_cast<uint8_t>(dst & 0xFFu);
  hdr[8] = L;
  hdr[9] = static_cast<uint8_t>((hdr_flags >> 8) & 0xFFu);
  hdr[10] = static_cast<uint8_t>(hdr_flags & 0xFFu);
  hdr[11] = checksum(hdr, 11);

  // Skip hdr[0] (0xF5) because SX1262 hardware Sync Word 0x55575599 emits it!
  for (size_t i = 1; i < 12; ++i) {
    wire.push_back(hdr[i]);
  }
  for (size_t i = 0; i < body_no_ck_len; ++i) {
    wire.push_back(body_no_ck[i]);
  }
  wire.push_back(checksum(body_no_ck, body_no_ck_len));
  wire.push_back(KLINK_TRAILER);  // Mandatory trailing 0x01 byte

  std::vector<uint8_t> raw;
  raw.reserve(wire.size() * 2 + 1);
  for (uint8_t b : wire) {
    uint8_t hi = 0, lo = 0;
    manchester_encode_byte(b, hi, lo);
    raw.push_back(hi);
    raw.push_back(lo);
  }
  raw.push_back(KLINK_EOP_BYTE);  // "11111" EOP (~0.32 ms high tone)
  return raw;
}

// ============================================================================
// State application (all verified K-Link response opcodes)
// ============================================================================

std::string KlinkState::version_from_session_id(uint32_t id) {
  const uint8_t number = (id >> 8) & 0xFFu;
  const char letter = static_cast<char>((id >> 16) & 0xFFu);
  if (number < 100 || letter < 'A' || letter > 'Z') return "";
  return std::to_string(number) + letter;
}

bool KlinkState::apply_frame(const Frame &f) {
  if (!f.valid || !f.is_response()) {
    return false;
  }
  const uint8_t *b = f.body;
  const uint8_t L = f.body_len;

  switch (f.cmd) {
    case RESP_PROBE_VAL: {  // 0x89 (27 B)
      if (L < 27) return false;
      uint8_t idx = b[4];
      if (idx >= 32) return false;
      auto &p = probes[idx];
      p.index = idx;
      p.flags[0] = b[5];
      p.flags[1] = b[6];
      p.flags[2] = b[7];
      p.direct_value = rd_f32_le(b + 8);
      p.direct_time = rd_u16_le(b + 14);
      p.filtered_value = rd_f32_le(b + 16);
      p.filtered_time = rd_u16_le(b + 20);
      p.last_direct_value = rd_f32_le(b + 22);
      p.valid_val = true;
      return true;
    }

    case RESP_PROBE_CFG: {  // 0x8A (22 B)
      if (L < 22) return false;
      uint8_t idx = b[4];
      if (idx >= 32) return false;
      auto &p = probes[idx];
      p.index = idx;
      p.mask = b[5];
      p.calib1 = rd_i16_le(b + 6);
      p.calib2 = rd_i16_le(b + 8);
      p.calib3 = rd_i16_le(b + 10);
      p.seuil_min = rd_f32_le(b + 12);
      p.seuil_max = rd_f32_le(b + 16);
      p.type = b[20] & 0x0Fu;
      p.valid_cfg = true;
      return true;
    }

    case RESP_OUT: {  // 0x96 (27 B)
      if (L < 27) return false;
      uint8_t idx = b[4];
      if (idx >= 16) return false;
      auto &o = outs[idx];
      o.index = idx;
      // Bits 0..2 = mode, 3..5 = state, and bit 3 of the mode (pulse = 8) is apart, in bit 7 of b[7].
      // Stored as (state << 4) | mode, like 0xAE and 0x0F.
      o.mode = static_cast<uint8_t>(((b[5] & 0x38u) << 1) | (b[5] & 0x07u) | ((b[7] & 0x80u) >> 4));
      o.map = b[6] & 0x1Fu;
      o.run_speed = static_cast<uint8_t>(b[6] >> 5);  // Bits 5..7: speed the pump is running at
      o.status_flags = b[7];
      o.flags = rd_u16_le(b + 8);
      o.off_delay = rd_u16_le(b + 10);
      o.off_delay_valid = true;
      o.off_timer = rd_u16_le(b + 12);
      o.total_time = rd_u32_le(b + 14);
      o.today_time = rd_u32_le(b + 18);
      o.recur_date = rd_u16_le(b + 22);
      o.clone_src = rd_u16_le(b + 24);
      o.valid = true;
      return true;
    }

    case RESP_SET_OUT_ACK: {  // 0xAE (69 B = 16 x 4 B compact state)
      if (L < 69) return false;
      for (uint8_t i = 0; i < 16; ++i) {
        const uint8_t *e = b + 4 + i * 4;
        outs[i].index = i;
        outs[i].flags = rd_u16_le(e);
        outs[i].map = e[2] & 0x1Fu;
        outs[i].run_speed = static_cast<uint8_t>(e[2] >> 5);
        outs[i].mode = e[3] & 0x7Fu;  // (state << 4) | mode; bit 7 is something else
        outs[i].valid = true;
      }
      return true;
    }

    case RESP_BROADCAST_OUTS: {  // 0x0F (101 B = 16 x 6 B broadcast M9 -> Display)
      if (L < 101) return false;
      for (uint8_t i = 0; i < 16; ++i) {
        const uint8_t *e = b + 4 + i * 6;
        outs[i].index = i;
        outs[i].mode = e[0];
        outs[i].run_speed = static_cast<uint8_t>(e[1] >> 5);  // Same map byte as 0x96
        outs[i].flags = rd_u16_le(e + 2);
        outs[i].valid = true;
      }
      return true;
    }

    case RESP_PLAN: {  // 0x8D (18 B standard or 42 B for 0xFE VF pump)
      return L >= 18 && store_plan(b[4], b + 5, static_cast<size_t>(L) - 6u);  // Without the checksum
    }

    case RESP_PARAMS: {  // 0x91 (7 + len B)
      if (L < 8) return false;
      uint8_t off = b[4];
      uint8_t cnt = b[5];
      if (static_cast<size_t>(7u + cnt) > L) return false;
      for (uint8_t i = 0; i < cnt; ++i) {
        if (static_cast<uint16_t>(off) + i < 256u) {
          uint8_t pos = static_cast<uint8_t>(off + i);
          params[pos] = b[6 + i];
          set_bit(params_mask, pos);
        }
      }
      return true;
    }

    case RESP_EXTRA_PARAMS: {  // 0xB0 (8 + len B)
      if (L < 9) return false;
      uint16_t off = rd_u16_le(b + 4);
      uint8_t cnt = b[6];
      if (static_cast<size_t>(8u + cnt) > L) return false;
      for (uint8_t i = 0; i < cnt; ++i) {
        uint16_t pos = static_cast<uint16_t>(off + i);
        if (pos < 256u) {
          extra[pos] = b[7 + i];
          set_bit(extra_mask, static_cast<uint8_t>(pos));
        } else if (pos >= 0x0500u && pos < 0x0514u) {
          pmp_raw[pos - 0x0500u] = b[7 + i];
          pmp_valid = true;
        }
      }
      return true;
    }

    case RESP_ALERT: {  // 0x9A (18 B)
      if (L < 18) return false;
      uint8_t idx = b[4];
      if (idx >= 16) return false;
      auto &a = alerts[idx];
      a.index = idx;
      a.code = b[5];
      a.param = rd_u16_le(b + 7);
      a.flags = rd_u16_le(b + 11);
      a.timestamp = rd_u32_le(b + 13);
      a.valid = true;
      return true;
    }

    case RESP_CLOCK: {  // 0x87 (13 B): day of week, day, month, year, hour, minute, second
      if (L < 12) return false;
      M9Clock c;
      c.day = b[5];
      c.month = b[6];
      c.year = b[7];
      c.hour = b[8];
      c.minute = b[9];
      c.second = b[10];
      c.valid = c.day >= 1 && c.day <= 31 && c.month >= 1 && c.month <= 12 && c.hour < 24 && c.minute < 60 && c.second < 60;
      clock = c;
      return c.valid;
    }

    case RESP_SESSION: {  // 0xAD (35 B)
      if (L < 26) return false;
      session_id1 = rd_u32_le(b + 4);
      session_id2 = rd_u32_le(b + 8);
      pairing[0] = rd_u24_be(b + 12);
      pairing[1] = rd_u24_be(b + 15);
      pairing[2] = rd_u24_be(b + 18);
      status_global = rd_u32_le(b + 21);
      session_valid = true;
      return true;
    }

    case RESP_USB_STATUS: {  // 0xA1 (reply to 0x3A / 0x2F)
      if (L < 6) return false;
      uint8_t sub = b[4];
      if (sub == 0 && L >= 13) {
        // 8 bytes presence flags starting at b[5] (0x3DDA..0x3DE0 in MKPC213A)
        usb_key_present = (b[5] != 0);
        usb_has_fprofile = (b[7] != 0);
        usb_has_mkaf = (b[8] != 0);
        usb_has_mkpc = (b[9] != 0);
        usb_status_valid = true;
        return true;
      }
      if (sub >= 1 && sub <= 3 && L >= 8) {
        std::string name;
        for (size_t i = 5; i + 1 < L && b[i] != 0; ++i) {
          if (b[i] >= 0x20 && b[i] <= 0x7E) name.push_back(static_cast<char>(b[i]));
        }
        if (!name.empty()) usb_detected_file = name;
        usb_status_valid = true;
        return true;
      }
      return true;
    }

    case RESP_ACK_OK:
    case RESP_ACK_ERR:
    case RESP_PERIODIC_76:
      return true;

    default:
      return false;
  }
}

bool KlinkState::has_param_range(uint8_t off, uint8_t len) const {
  if (static_cast<uint16_t>(off) + len > 256u) return false;
  for (uint8_t i = 0; i < len; ++i) {
    if (!get_bit(params_mask, static_cast<uint8_t>(off + i))) return false;
  }
  return true;
}

bool KlinkState::has_extra_range(uint8_t off, uint8_t len) const {
  if (static_cast<uint16_t>(off) + len > 256u) return false;
  for (uint8_t i = 0; i < len; ++i) {
    if (!get_bit(extra_mask, static_cast<uint8_t>(off + i))) return false;
  }
  return true;
}

uint8_t KlinkState::param_u8(uint8_t off) const { return params[off]; }
uint16_t KlinkState::param_u16(uint8_t off) const { return rd_u16_le(params + off); }
uint32_t KlinkState::param_u32(uint8_t off) const { return rd_u32_le(params + off); }
float KlinkState::param_f32(uint8_t off) const { return rd_f32_le(params + off); }
uint8_t KlinkState::extra_u8(uint8_t off) const { return extra[off]; }
uint16_t KlinkState::extra_u16(uint8_t off) const { return rd_u16_le(extra + off); }
uint32_t KlinkState::extra_u32(uint8_t off) const { return rd_u32_le(extra + off); }

static void clear_bit(uint8_t *mask, uint8_t pos) { mask[pos >> 3] &= static_cast<uint8_t>(~(1u << (pos & 7u))); }

void KlinkState::store_params(uint8_t off, const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len && off + i < sizeof(params); ++i) {
    params[off + i] = data[i];
    set_bit(params_mask, static_cast<uint8_t>(off + i));
  }
}

void KlinkState::store_extra(uint16_t off, const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len && off + i < sizeof(extra); ++i) {
    extra[off + i] = data[i];
    set_bit(extra_mask, static_cast<uint8_t>(off + i));
  }
}

void KlinkState::forget_params(uint8_t off, size_t len) {
  for (size_t i = 0; i < len && off + i < sizeof(params); ++i) clear_bit(params_mask, static_cast<uint8_t>(off + i));
}

void KlinkState::forget_extra(uint16_t off, size_t len) {
  for (size_t i = 0; i < len && off + i < sizeof(extra); ++i) clear_bit(extra_mask, static_cast<uint8_t>(off + i));
}

void KlinkState::forget_all() {
  for (auto &p : probes) p.valid_val = false;
  for (auto &o : outs) o.valid = o.off_delay_valid = false;
  for (auto &a : alerts) a.valid = false;
  clock.valid = false;
  std::memset(params_mask, 0, sizeof(params_mask));
  std::memset(extra_mask, 0, sizeof(extra_mask));
  pmp_valid = false;
  usb_status_valid = false;
}

bool KlinkState::input_active(M9Input in) const {
  // Not in alphabetical order: checked in the M9 (@0x08320) and in the display, which shows AB / CD / EF / YZ / GH / IJ
  static const uint8_t bit[kInputCount] = {4, 10, 8, 9, 5, 11, 12, 2, 3};
  return ((status_global >> bit[static_cast<size_t>(in)]) & 1u) != 0;
}

const char *KlinkState::input_role(M9Input in, uint32_t installed_probes) const {
  static const char *const contact[8] = {"Non utilisé", "Protection pompe", "Valide traitement", "Valide analyse",
                                         "Couverture", "Test", nullptr, nullptr};
  static const char *const mains[8] = {"Va et vient",          "Bouton poussoir",     "Interdit la filtration",
                                       "Force la filtration",  "Autorise la filtration", "Filtration esclave",
                                       "Relecture filtration", "Relecture filtration M1"};
  static const char *const movement_role = "Mouvement couverture";
  auto installed = [installed_probes](uint8_t i) { return ((installed_probes >> i) & 1u) != 0; };
  auto pool_config = [this](uint8_t shift) -> const char * {
    return has_param_range(164, 4) ? contact[(param_u32(164) >> shift) & 7u] : nullptr;
  };
  // Cover probe, bits 7..6 of calib1: movement detected on YZ (1), on YZ inverted (2) or on GH (3)
  const bool movement_known = !installed(8) || probes[8].valid_cfg;
  const uint8_t movement = installed(8) ? (static_cast<uint16_t>(probes[8].calib1) >> 6) & 3u : 0u;

  switch (in) {
    case M9Input::FLOW: return pool_config(16);
    case M9Input::MC1: return pool_config(19);
    case M9Input::MC2: return pool_config(22);
    case M9Input::AB: return pool_config(25);
    case M9Input::CD: return installed(7) ? "Bidon désinfectant" : contact[0];
    case M9Input::EF: return installed(6) ? "Bidon pH" : contact[0];
    case M9Input::YZ:
      if (!movement_known) return nullptr;
      if (movement == 1 || movement == 2) return movement_role;
      return installed(23) ? "Bidon floculant" : contact[0];
    case M9Input::GH:
      if (!movement_known) return nullptr;
      if (movement == 3) return movement_role;
      return outs[0].valid ? mains[(outs[0].flags >> 4) & 7u] : nullptr;
    case M9Input::IJ: return outs[5].valid ? mains[(outs[5].flags >> 4) & 7u] : nullptr;
  }
  return nullptr;
}

int32_t clock_difference_s(const M9Clock &a, const M9Clock &b) {
  auto seconds = [](const M9Clock &c) {
    static const uint16_t before_month[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int64_t days = c.year * 365 + (c.year + 3) / 4 + before_month[(c.month - 1) % 12] + c.day;  // 2000..2099
    if (c.month > 2 && c.year % 4 == 0) days++;
    return ((days * 24 + c.hour) * 60 + c.minute) * 60 + c.second;
  };
  const int64_t diff = seconds(a) - seconds(b);
  return static_cast<int32_t>(diff > INT32_MAX ? INT32_MAX : diff < INT32_MIN ? INT32_MIN : diff);
}

bool KlinkState::store_plan(uint8_t idx, const uint8_t *slots, size_t len) {
  if (idx == 0xFE && len >= 36) {
    std::memcpy(plan_vf, slots, 36);
    plan_vf_valid = true;
    return true;
  }
  if (idx == 0xFF && len >= 12) {
    std::memcpy(plan_filtre_auto, slots, 12);
    plan_filtre_auto_valid = true;
    return true;
  }
  if (idx < 19 && len >= 12) {
    std::memcpy(plans[idx], slots, 12);
    plan_valid[idx] = true;
    return true;
  }
  return false;
}

bool KlinkState::shock_active() const {
  if (has_param_range(206, 4) && param_u32(206) > 0) return true;
  if (outs[3].valid && (outs[3].mode & 0x0Fu) == 5u) return true;
  return false;
}

uint8_t KlinkState::pump_speed_count() const {
  uint8_t raw_cnt = extra_u8(1) & 0x07u;
  uint8_t ptype = pump_type();
  if (ptype == 0) {  // PUMP_WIRED
    return (pump_has_contactor() && raw_cnt > 1) ? static_cast<uint8_t>(raw_cnt - 1) : raw_cnt;
  }
  if (ptype == 1 || ptype == 2) {  // PUMP_AQUAGEM / PUMP_PENTAIR
    return (pump_has_contactor() && raw_cnt > 0) ? static_cast<uint8_t>(raw_cnt - 1) : raw_cnt;
  }
  return 0;
}

uint8_t KlinkState::vf_percent(uint8_t speed_1_to_4) const {
  if (speed_1_to_4 < 1 || speed_1_to_4 > 4) return 0;
  uint8_t base = pump_has_contactor() ? 3u : 2u;  // VF1Map @0x0003 if contactor else VF0Map @0x0002
  return extra_u8(static_cast<uint8_t>(base + speed_1_to_4 - 1));
}

uint8_t KlinkState::vf_function_speed(uint8_t func_idx_0_to_31) const {
  if (func_idx_0_to_31 >= 32) return 0;
  static const uint8_t reg_offs[4] = {7, 11, 177, 181};
  uint32_t reg = extra_u32(reg_offs[func_idx_0_to_31 / 10]);
  uint8_t shift = static_cast<uint8_t>((func_idx_0_to_31 % 10) * 3);
  uint8_t v = static_cast<uint8_t>((reg >> shift) & 0x07u);
  uint8_t max_spd = pump_speed_count();
  if (v > max_spd) {
    v = (func_idx_0_to_31 <= 9) ? max_spd : 0;
  }
  return v;
}

int16_t KlinkState::pmp_watts() const {
  int16_t w = rd_i16_le(pmp_raw + 4);
  return (w < 0) ? 0 : w;
}
uint16_t KlinkState::pmp_rpm() const { return rd_u16_le(pmp_raw + 6); }
uint16_t KlinkState::pmp_flow() const { return pmp_raw[8]; }  // u8; @9 = requested speed
uint16_t KlinkState::pmp_error() const { return rd_u16_le(pmp_raw + 10); }
uint16_t KlinkState::pmp_speed_pct() const { return rd_u16_le(pmp_raw + 12); }

// ============================================================================
// Request Builders
// ============================================================================

std::vector<uint8_t> build_read_probe_val(uint8_t cnt, uint8_t probe_idx) {
  return {KLINK_KIND_REQ, cnt, 0x01, CMD_READ_PROBE_VAL, probe_idx};
}

std::vector<uint8_t> build_read_probe_cfg(uint8_t cnt, uint8_t probe_idx) {
  return {KLINK_KIND_REQ, cnt, 0x01, CMD_READ_PROBE_CFG, probe_idx};
}

std::vector<uint8_t> build_read_out(uint8_t cnt, uint8_t out_idx) {
  return {KLINK_KIND_REQ, cnt, 0x01, CMD_READ_OUT, out_idx};
}

std::vector<uint8_t> build_read_plan(uint8_t cnt, uint8_t plan_idx) {
  return {KLINK_KIND_REQ, cnt, 0x01, CMD_READ_PLAN, plan_idx};
}

std::vector<uint8_t> build_read_params(uint8_t cnt, uint8_t offset, uint8_t len) {
  return {KLINK_KIND_REQ, cnt, 0x02, CMD_READ_PARAMS, offset, len};
}

std::vector<uint8_t> build_read_extra_params(uint8_t cnt, uint16_t offset, uint8_t len) {
  return {KLINK_KIND_REQ, cnt, 0x03, CMD_READ_EXTRA_PARAMS, static_cast<uint8_t>(offset & 0xFFu),
          static_cast<uint8_t>((offset >> 8) & 0xFFu), len};
}

std::vector<uint8_t> build_read_clock(uint8_t cnt) { return {KLINK_KIND_REQ, cnt, 0x00, CMD_READ_CLOCK}; }

std::vector<uint8_t> build_read_alert(uint8_t cnt, uint8_t alert_idx) {
  return {KLINK_KIND_REQ, cnt, 0x01, CMD_READ_ALERT, alert_idx};
}

std::vector<uint8_t> build_set_out(uint8_t cnt, uint8_t out_idx, uint8_t mode, uint8_t state, bool apply_flags,
                                   uint16_t cust_flags, uint16_t recur_date) {
  uint8_t ms = static_cast<uint8_t>(((state & 0x0Fu) << 4) | (mode & 0x0Fu));
  if (!apply_flags) {
    return {KLINK_KIND_REQ, cnt, 0x07, CMD_SET_OUT, out_idx, ms, 0xC0, 0x00, 0x00, 0x00, 0x00};
  }
  return {KLINK_KIND_REQ,
          cnt,
          0x07,
          CMD_SET_OUT,
          out_idx,
          ms,
          0x80,
          static_cast<uint8_t>(cust_flags & 0xFFu),
          static_cast<uint8_t>((cust_flags >> 8) & 0xFFu),
          static_cast<uint8_t>((recur_date >> 8) & 0xFFu),
          static_cast<uint8_t>(recur_date & 0xFFu)};
}

std::vector<uint8_t> build_set_auto_off(uint8_t cnt, uint8_t out_idx, uint16_t minutes) {
  return {KLINK_KIND_REQ, cnt, 0x03, CMD_SET_AUTO_OFF, out_idx, static_cast<uint8_t>(minutes & 0xFFu),
          static_cast<uint8_t>((minutes >> 8) & 0xFFu)};
}

std::vector<uint8_t> build_write_params(uint8_t cnt, uint8_t offset, const uint8_t *data, uint8_t len) {
  std::vector<uint8_t> out = {KLINK_KIND_REQ, cnt, static_cast<uint8_t>(2u + len), CMD_WRITE_PARAMS, offset, len};
  out.insert(out.end(), data, data + len);
  return out;
}

std::vector<uint8_t> build_write_param_f32(uint8_t cnt, uint8_t offset, float val) {
  std::vector<uint8_t> out = {KLINK_KIND_REQ, cnt, 0x06, CMD_WRITE_PARAMS, offset, 0x04};
  wr_f32_le(out, val);
  return out;
}

std::vector<uint8_t> build_write_extra_params(uint8_t cnt, uint16_t offset, const uint8_t *data, uint8_t len) {
  std::vector<uint8_t> out = {KLINK_KIND_REQ,
                              cnt,
                              static_cast<uint8_t>(3u + len),
                              CMD_WRITE_EXTRA_PARAMS,
                              static_cast<uint8_t>(offset & 0xFFu),
                              static_cast<uint8_t>((offset >> 8) & 0xFFu),
                              len};
  out.insert(out.end(), data, data + len);
  return out;
}

std::vector<uint8_t> build_write_extra_u8(uint8_t cnt, uint16_t offset, uint8_t val) {
  return build_write_extra_params(cnt, offset, &val, 1);
}

std::vector<uint8_t> build_write_extra_u32(uint8_t cnt, uint16_t offset, uint32_t val) {
  uint8_t raw[4] = {
      static_cast<uint8_t>(val & 0xFFu),
      static_cast<uint8_t>((val >> 8) & 0xFFu),
      static_cast<uint8_t>((val >> 16) & 0xFFu),
      static_cast<uint8_t>((val >> 24) & 0xFFu),
  };
  return build_write_extra_params(cnt, offset, raw, 4);
}

std::vector<uint8_t> build_set_plages(uint8_t cnt, uint8_t plan_idx, const uint8_t *slots, uint8_t slots_len) {
  std::vector<uint8_t> out = {KLINK_KIND_REQ, cnt, static_cast<uint8_t>(1u + slots_len), CMD_SET_PLAGES, plan_idx};
  out.insert(out.end(), slots, slots + slots_len);
  return out;
}

std::vector<uint8_t> build_set_clock(uint8_t cnt, uint8_t dow_0_sun, uint8_t day, uint8_t month, uint8_t year_2000,
                                     uint8_t hour, uint8_t minute, uint8_t second) {
  return {KLINK_KIND_REQ, cnt, 0x07, CMD_SET_CLOCK, dow_0_sun, day, month, year_2000, hour, minute, second};
}

std::vector<uint8_t> build_trait_hold(uint8_t cnt, uint8_t hours, uint8_t target) {
  if (target == 2 || target == 3) {
    return {KLINK_KIND_REQ, cnt, 0x02, CMD_TRAIT_HOLD, hours, target};
  }
  return {KLINK_KIND_REQ, cnt, 0x01, CMD_TRAIT_HOLD, hours};
}

std::vector<uint8_t> build_enable_probe(uint8_t cnt, uint8_t probe_idx, bool enabled) {
  return {KLINK_KIND_REQ, cnt, 0x03, CMD_INSTALLER_CFG, 0x04, probe_idx, static_cast<uint8_t>(enabled ? 1u : 0u)};
}

std::vector<uint8_t> build_calibrate_probe(uint8_t cnt, uint8_t probe_idx, float ref_value) {
  std::vector<uint8_t> out = {KLINK_KIND_REQ, cnt, 0x06, CMD_INSTALLER_CFG, 0x05, probe_idx};
  wr_f32_le(out, ref_value);
  return out;
}

std::vector<uint8_t> build_set_probe_thresholds(uint8_t cnt, uint8_t probe_idx, float min_val, float max_val) {
  std::vector<uint8_t> out = {KLINK_KIND_REQ, cnt, 0x0A, CMD_INSTALLER_CFG, 0x06, probe_idx};
  wr_f32_le(out, min_val);
  wr_f32_le(out, max_val);
  return out;
}

std::vector<uint8_t> build_read_module_version(uint8_t cnt, uint8_t module, uint8_t index) {
  return {KLINK_KIND_REQ, cnt, 0x02, CMD_READ_MODULE_VERSION, module, index};
}

bool parse_module_version(const Frame &f, ModuleVersion &out) {
  // 0xB4: board @4, revision @5, bootloader @6..7, software minor @8 / major @9 / letter @10, build date @11..29, index @30
  if (!f.valid || !f.is_response() || f.cmd != RESP_MODULE_VERSION || f.body_len < 32) return false;
  const uint8_t *b = f.body;
  out = ModuleVersion();
  out.index = b[30];
  if (b[4] == 0) return true;
  auto is_letter = [](uint8_t c) { return c >= 'A' && c <= 'Z'; };
  if (!is_letter(b[5]) || !is_letter(b[10]) || b[8] > 99 || b[9] > 99) return false;
  char txt[24];
  std::snprintf(txt, sizeof(txt), "%u.%02u%c (P%u-%c)", b[9], b[8], b[10], b[4], b[5]);
  out.board = b[4];
  out.text = txt;
  return true;
}

std::vector<uint8_t> build_usb_status(uint8_t cnt, uint8_t sub) {
  return {KLINK_KIND_REQ, cnt, 0x01, CMD_USB_STATUS, static_cast<uint8_t>(sub & 0x03u)};
}

std::vector<uint8_t> build_usb_backup(uint8_t cnt) {
  return {KLINK_KIND_REQ, cnt, 0x02, CMD_USB_BACKUP_RESTORE, 0x01, 0x00};
}

std::vector<uint8_t> build_usb_restore(uint8_t cnt, uint8_t mode) {
  uint8_t flags = static_cast<uint8_t>(0x02u | ((mode & 0x03u) << 3));
  return {KLINK_KIND_REQ, cnt, 0x02, CMD_USB_BACKUP_RESTORE, flags, 0x00};
}

std::vector<uint8_t> build_set_privilege(uint8_t cnt, AccessLevel level, uint8_t flags) {
  uint16_t packed = static_cast<uint16_t>((static_cast<uint16_t>(level) << 2) | (flags & 0x03u));
  return {KLINK_KIND_REQ,
          cnt,
          0x04,
          CMD_SET_PRIVILEGE,
          static_cast<uint8_t>(packed & 0xFFu),
          static_cast<uint8_t>((packed >> 8) & 0xFFu),
          0x00,
          0x00};
}

std::vector<uint8_t> build_delayed_reboot(uint8_t cnt) {
  return {KLINK_KIND_REQ, cnt, 0x00, CMD_DELAYED_REBOOT};
}

// ============================================================================
// RBAC (exact match with MKAF213A.klr local display privileges)
// ============================================================================

bool is_chemical_output(uint8_t out_idx) { return out_idx == 2 || out_idx == 3 || out_idx == 8 || out_idx == 15; }

AccessLevel required_level_for_set_out(uint8_t out_idx, uint8_t mode) {
  if (is_chemical_output(out_idx) || mode == 5u) {
    return AccessLevel::PISCINIER;  // 18: dosing outputs & shock treatment
  }
  if (mode == 6u) {
    return AccessLevel::PISCINIER;  // Maintenance / Test mode
  }
  return AccessLevel::CLIENT;       // 10: lighting, filtration, heater, aux
}

AccessLevel required_level_for_param(uint8_t off) {
  // Client (10): ConsigneEau (18), MaxFilterTime (5), SeuilHorsGel (26), HorsGelTMax/TOn (152..155), Eau/Air (30..37, 54..61)
  if (off == 5 || (off >= 18 && off <= 21) || (off >= 26 && off <= 37) || (off >= 54 && off <= 61) ||
      (off >= 152 && off <= 155)) {
    return AccessLevel::CLIENT;
  }
  // Advanced (16): ConsigneChlore (6), ConsignePH (10), ConsigneRedox (14), CleanFilter (22), HeatControlTime (4)
  if (off == 4 || (off >= 6 && off <= 17) || (off >= 22 && off <= 25)) {
    return AccessLevel::ADVANCED;
  }
  // Piscinier (18): VolumeEau (2), DebitPompe (3), PHMinus_MaxDay (74), ElectroChlore_MaxDay (88), PoolConfig (164)
  if (off == 2 || off == 3 || (off >= 74 && off <= 75) || (off >= 88 && off <= 89) || (off >= 164 && off <= 167)) {
    return AccessLevel::PISCINIER;
  }
  // Expert (20): MidJour1 (95), Filtration curve (144..151), RegulModes (130), ChloreChocOffset (140), Elec_Prod/Throttle/Couv/Interior/Mode
  if (off == 1 || off == 95 || (off >= 106 && off <= 131) || (off >= 140 && off <= 151)) {
    return AccessLevel::EXPERT;
  }
  // SAV (30): PHMinus_Concentration/Debit (70..71), Chlore_Concentration/Debit (84..85), CfgSalt (94), PressureSecurite (160)
  if (off == 70 || off == 71 || off == 84 || off == 85 || off == 94 || (off >= 160 && off <= 163)) {
    return AccessLevel::SAV;
  }
  // Default / B.E. (40): Cycles, Oxy_*, PressureOffset, alert bounds, internal timers
  return AccessLevel::BE;
}

AccessLevel required_level_for_extra_param(uint16_t off) {
  if (off > 0x00FFu) return AccessLevel::BE;
  // Client (10): AffLang/Contrast/Light/Sound (16..19)
  if (off >= 16 && off <= 19) return AccessLevel::CLIENT;
  // Piscinier (18): VFOutsCount (1), ColorChangeDly/ColorSyncDly (125..128)
  if (off == 1 || (off >= 125 && off <= 128)) return AccessLevel::PISCINIER;
  // Expert (20): VF1..4Map (3..6), VFSpeed1..4 (7..14, 177..184), Dly* (185..192), Debit1/2 (31..90), P1..3 (159..176)
  if ((off >= 3 && off <= 14) || (off >= 31 && off <= 90) || (off >= 159 && off <= 192)) {
    return AccessLevel::EXPERT;
  }
  // SAV (30): VF0Map (2), AffPriv/AffEEPFlags (20..22), HybChl_MaxDay (91..92), KLRFlags (103..106)
  if (off == 2 || (off >= 20 && off <= 22) || (off >= 91 && off <= 92) || (off >= 103 && off <= 106)) {
    return AccessLevel::SAV;
  }
  // B.E. (40): AdPH* / AdTr* adaptive regulation (193..227) & everything else
  return AccessLevel::BE;
}

AccessLevel required_level_for_vf_function(uint8_t func_idx_0_to_31) {
  // In MKAF213A.klr Cfg.Vitesses Pompe: Protection (16) and Mesure (17) are SAV (30), others Expert (20).
  if (func_idx_0_to_31 == 16 || func_idx_0_to_31 == 17) return AccessLevel::SAV;
  return AccessLevel::EXPERT;
}

AccessLevel required_level_for_installer_sub(uint8_t sub_cmd) {
  switch (sub_cmd) {
    case 0x05: return AccessLevel::CLIENT;     // SetCalib 1-point
    case 0x04: return AccessLevel::PISCINIER;  // EnableProbe
    case 0x00:                                 // RenameIO
    case 0x01:                                 // SetClone
    case 0x06:                                 // SetSeuils
      return AccessLevel::SAV;
    default:
      return AccessLevel::BE;
  }
}

bool check_access(AccessLevel active, AccessLevel required) {
  return static_cast<uint8_t>(active) >= static_cast<uint8_t>(required);
}

const char *access_level_name(AccessLevel lvl) {
  switch (lvl) {
    case AccessLevel::READONLY:  return "readonly";
    case AccessLevel::CLIENT:    return "client";
    case AccessLevel::ADVANCED:  return "advanced";
    case AccessLevel::PISCINIER: return "piscinier";
    case AccessLevel::EXPERT:    return "expert";
    case AccessLevel::SAV:       return "sav";
    case AccessLevel::BE:        return "be";
    default:                     return "unknown";
  }
}

// Codes 1, 5, 7, 8, 10, 13, 14: raised once per probe in MKPC213A (0x164E2). Meanings cross-checked with the
// Klereo user manual (980063 V4, chapter 16); the codes missing there come from the Klereo plugin for Jeedom.
const char *alert_code_label(uint8_t code) {
  switch (code) {
    case 0:  return "Aucune alerte";
    case 1:  return "Capteur HS";
    case 2:  return "Configuration des relais incorrecte";
    case 3:  return "Sondes pH et Redox inversées";
    case 5:  return "Pile faible";
    case 6:  return "Étalonnage";
    case 7:  return "Seuil minimum";
    case 8:  return "Seuil maximum";
    case 10: return "Sonde non reçue";
    case 11: return "Hors-gel";
    case 13: return "Consommation d'eau excessive";
    case 14: return "Fuite d'eau";
    case 21: return "Défaut mémoire interne";
    case 22: return "Problème de circulation d'eau";
    case 23: return "Plages de filtration insuffisantes";
    case 25: return "pH élevé, désinfectant inefficace";
    case 26: return "Filtration sous-dimensionnée";
    case 28: return "Régulation arrêtée";
    case 29: return "Filtration en arrêt manuel";
    case 30: return "Mode installation";
    case 31: return "Traitement choc";
    case 34: return "Régulation suspendue ou désactivée";
    case 35: return "Maintenance";
    case 36: return "Limite d'injection journalière atteinte";
    case 37: return "Multicapteur en panne";
    case 38: return "Liaison électrolyseur perdue";
    case 39: return "Problème brome";
    case 40: return "Électrolyseur";
    case 41: return "Liaison pompe à chaleur perdue";
    case 42: return "Configuration des sondes incohérente";
    case 43: return "Électrolyseur en mode sécurité";
    case 44: return "Maintenance pompe doseuse";
    case 45: return "Appairage non effectué";
    case 46: return "Pas de débit d'eau d'analyse";
    case 47: return "Configuration du volet incohérente";
    case 48: return "Filtration non contrôlée";
    case 49: return "Horloge à vérifier";
    case 50: return "Pompe à chaleur";
    case 51: return "Pompe à chaleur";
    case 52: return "Pompe à chaleur";
    case 53: return "Liaison pompe de filtration perdue";
    case 54: return "Pompe de filtration";
    case 55: return "Multicapteur Gen3 ou Gen5 absent";
    case 56: return "Traitement non supervisé";
    case 57: return "Multicapteur Gen3 ou Gen4 absent";
    case 58: return "Configuration de la pompe incorrecte";
    case 59: return "Module de mesure de consommation";
    case 60: return "Afficheur de la pompe verrouillé";
    case 61: return "Défaut pompe à chaleur";
    case 62: return "Pompe de filtration inconnue";
    case 63: return "Liaison balance perdue";
    case 64: return "Injection hors tolérance";
    case 65: return "Injection sans débit";
    case 66: return "Balances permutées";
    case 67: return "Balance non étalonnée";
    default: return "Alerte inconnue";
  }
}

static const char *probe_label(uint16_t idx) {
  switch (idx) {
    case 0:  return "coffret";
    case 1:  return "air";
    case 2:
    case 12:
    case 16: return "eau";
    case 3:
    case 9:
    case 17: return "pH";
    case 4:
    case 10:
    case 18: return "redox";
    case 5:
    case 13:
    case 14:
    case 21: return "pression";
    case 6:  return "bidon pH";
    case 7:  return "bidon désinfectant";
    case 8:  return "volet";
    case 11:
    case 22: return "chlore";
    case 15: return "débitmètre 1";
    case 19: return "air 2";
    case 20: return "air 3";
    case 23: return "bidon floculant";
    case 24: return "débitmètre 2";
    default: return nullptr;
  }
}

// Meaning of the parameter for each code, from the alert screen of the display (MKAF213A @0x56076)
static const char *alert_detail(uint8_t code, uint16_t param) {
  static const char *const devices[] = {"multicapteur Gen1", "air extérieur", "électrolyseur Klereo 1", "pompe à chaleur",
                                        "électrolyseur Klereo 2", "multicapteur Gen2", "air extérieur 2",
                                        "air extérieur 3"};
  static const char *const electrolyser[] = {"cellule", "sécurisé", "redox saturé", "surchauffe", "alerte gaz",
                                             "cellule en court-circuit", "cellule non connectée", "manque de sel",
                                             "trop de sel", "trop froid", "défaut ventilateur", "courant limité",
                                             "réglage faible", "problème de connexion"};
  switch (code) {
    case 1:
    case 7:
    case 8:
    case 10:
    case 13:
    case 14: return probe_label(param);
    case 5:
    case 45: return param < sizeof(devices) / sizeof(devices[0]) ? devices[param] : nullptr;
    case 6: return param == 0 ? "pH" : param == 1 ? "désinfectant" : nullptr;
    case 36: return param == 3 ? "pH" : param == 4 ? "désinfectant" : nullptr;
    case 40: return param < sizeof(electrolyser) / sizeof(electrolyser[0]) ? electrolyser[param] : nullptr;
    default: return nullptr;
  }
}

std::string describe_alert(const AlertEntry &a) {
  std::string out = alert_code_label(a.code);
  if (a.code == 0) return out;
  const char *detail = alert_detail(a.code, a.param);
  if (detail != nullptr) out += std::string(" : ") + detail;
  out += " (code " + std::to_string(a.code);
  if (detail == nullptr && a.param != 0) out += ", paramètre " + std::to_string(a.param);
  return out + ")";
}

const char *alert_code_event_type(uint8_t code) {
  switch (code) {
    case 0:  return nullptr;
    case 1:
    case 3:
    case 10:
    case 37:
    case 42:
    case 55:
    case 57: return "defaut_sonde";
    case 5:  return "pile_faible";
    case 7:  return "seuil_minimum";
    case 8:  return "seuil_maximum";
    case 11: return "hors_gel";
    case 13:
    case 14: return "fuite_eau";
    case 22:
    case 23:
    case 26:
    case 29:
    case 48:
    case 53:
    case 54:
    case 56:
    case 58:
    case 60:
    case 62: return "filtration";
    case 28:
    case 34: return "suspension_regulation";
    case 36:
    case 39: return "max_injection_atteint";
    case 38:
    case 40:
    case 43: return "electrolyseur";
    case 41:
    case 50:
    case 51:
    case 52:
    case 61: return "pompe_a_chaleur";
    default: return "alerte_systeme";
  }
}

}  // namespace klereo_local
}  // namespace esphome
