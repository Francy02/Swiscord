#pragma once
// The few ARM instructions used by include/swiscord/aes_gcm.hpp, in software,
// to test it on any computer. Written from their description, one at a time.
#include <cstdint>
#include <cstring>
struct Vector { uint8_t b[16]; };
using uint8x16_t = Vector;
struct uint32x4_t { uint32_t w[4]; };
struct uint64x2_t { uint64_t d[2]; };
struct poly128_t { uint64_t d[2]; };
template <typename To, typename From> To cast_vector(From v) {
  static_assert(sizeof(To) == 16 && sizeof(From) == 16);
  To out; std::memcpy(&out, &v, 16); return out;
}
inline uint8x16_t vreinterpretq_u8_u32(uint32x4_t v) { return cast_vector<uint8x16_t>(v); }
inline uint32x4_t vreinterpretq_u32_u8(uint8x16_t v) { return cast_vector<uint32x4_t>(v); }
inline uint64x2_t vreinterpretq_u64_u8(uint8x16_t v) { return cast_vector<uint64x2_t>(v); }
inline uint8x16_t vreinterpretq_u8_p128(poly128_t v) { return cast_vector<uint8x16_t>(v); }
inline uint32x4_t vdupq_n_u32(uint32_t x) { return {{x, x, x, x}}; }
inline uint8x16_t vdupq_n_u8(uint8_t x) { uint8x16_t v; std::memset(v.b, x, 16); return v; }
inline uint32_t vgetq_lane_u32(uint32x4_t v, int i) { return v.w[i]; }
inline uint64_t vgetq_lane_u64(uint64x2_t v, int i) { return v.d[i]; }
inline uint32x4_t vsetq_lane_u32(uint32_t x, uint32x4_t v, int i) { v.w[i] = x; return v; }
inline uint8x16_t vld1q_u8(const uint8_t *p) { uint8x16_t v; std::memcpy(v.b, p, 16); return v; }
inline void vst1q_u8(uint8_t *p, uint8x16_t v) { std::memcpy(p, v.b, 16); }
inline uint8x16_t veorq_u8(uint8x16_t a, uint8x16_t b) {
  for (int i = 0; i < 16; ++i) a.b[i] ^= b.b[i];
  return a;
}
inline uint8x16_t vrbitq_u8(uint8x16_t v) {
  for (auto &x : v.b) { uint8_t r = 0; for (int i = 0; i < 8; ++i) r |= (x >> i & 1) << (7 - i); x = r; }
  return v;
}
inline uint8x16_t vextq_u8(uint8x16_t a, uint8x16_t b, int n) {
  uint8x16_t out;
  for (int i = 0; i < 16; ++i) out.b[i] = i + n < 16 ? a.b[i + n] : b.b[i + n - 16];
  return out;
}
inline poly128_t vmull_p64(uint64_t a, uint64_t b) {
  poly128_t out{{0, 0}};
  for (int i = 0; i < 64; ++i)
    if (b >> i & 1) { out.d[0] ^= a << i; if (i) out.d[1] ^= a >> (64 - i); }
  return out;
}
inline uint8_t field(uint8_t a, uint8_t b) {
  uint8_t out = 0;
  for (; b; b >>= 1) { if (b & 1) out ^= a; a = uint8_t(a << 1 ^ (a & 0x80 ? 0x1B : 0)); }
  return out;
}
inline uint8_t substitute(uint8_t x) {
  uint8_t inverse = 0;
  for (int i = 1; x && i < 256; ++i) if (field(x, uint8_t(i)) == 1) inverse = uint8_t(i);
  uint8_t out = 0x63;
  for (int i = 0; i < 5; ++i) out ^= uint8_t(inverse << i | inverse >> (8 - i));
  return out;
}
// AddRoundKey, ShiftRows, SubBytes.
inline uint8x16_t vaeseq_u8(uint8x16_t state, uint8x16_t key) {
  static const struct Box { uint8_t s[256]; Box() { for (int i = 0; i < 256; ++i) s[i] = substitute(uint8_t(i)); } } box;
  state = veorq_u8(state, key);
  uint8x16_t out;
  for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) out.b[c * 4 + r] = box.s[state.b[(c + r) % 4 * 4 + r]];
  return out;
}
inline uint8x16_t vaesmcq_u8(uint8x16_t v) {
  uint8x16_t out;
  for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r)
    out.b[c * 4 + r] = field(v.b[c * 4 + r], 2) ^ field(v.b[c * 4 + (r + 1) % 4], 3) ^ v.b[c * 4 + (r + 2) % 4] ^ v.b[c * 4 + (r + 3) % 4];
  return out;
}
