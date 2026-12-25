#pragma once

#include <arm_neon.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Swiscord {

// AES-128-GCM with the instructions of the processor: every frame of a stream
// goes through it, and tables cost it thirty times as much.
// tests/test_aes_gcm.py runs it on the host, with the instructions in software.
class AesGcm {
 public:
  static constexpr size_t key_size = 16, nonce_size = 12, tag_size = 16;

  explicit AesGcm(const uint8_t *key) {
    uint32_t words[44];
    std::memcpy(words, key, key_size);
    uint8_t round = 1;
    for (int i = 4; i < 44; ++i) {
      uint32_t word = words[i - 1];
      if (i % 4 == 0) {
        // Four equal columns: only the substitution is left of a round.
        const uint8x16_t mixed = vaeseq_u8(
            vreinterpretq_u8_u32(vdupq_n_u32(word)), vdupq_n_u8(0));
        word = vgetq_lane_u32(vreinterpretq_u32_u8(mixed), 0);
        word = (word >> 8 | word << 24) ^ round;
        round = static_cast<uint8_t>(round << 1 ^ (round & 0x80 ? 0x1B : 0));
      }
      words[i] = words[i - 4] ^ word;
    }
    for (int i = 0; i < 11; ++i)
      _keys[i] = vld1q_u8(reinterpret_cast<const uint8_t *>(words + i * 4));
    _powers[0] = vrbitq_u8(cipher(vdupq_n_u8(0)));
    for (int i = 1; i < 4; ++i) _powers[i] = multiply(_powers[i - 1], _powers[0]);
  }

  // out can be the same memory as in, not a part of it.
  void encrypt(const uint8_t *nonce, const uint8_t *extra, size_t extra_size,
               const uint8_t *in, size_t size, uint8_t *out, uint8_t *tag) const {
    run<true>(nonce, extra, extra_size, in, size, out, tag);
  }
  // Compares only the first bytes of the tag, as many as the sender kept.
  bool decrypt(const uint8_t *nonce, const uint8_t *extra, size_t extra_size,
               const uint8_t *in, size_t size, uint8_t *out,
               const uint8_t *tag, size_t kept) const {
    uint8_t expected[tag_size];
    run<false>(nonce, extra, extra_size, in, size, out, expected);
    uint8_t wrong = 0;
    for (size_t i = 0; i < kept && i < tag_size; ++i) wrong |= expected[i] ^ tag[i];
    return !wrong && kept;
  }

 private:
  uint8x16_t _keys[11];
  uint8x16_t _powers[4];  // of the hash key, bits in the order of the processor

  uint8x16_t cipher(uint8x16_t block) const {
    for (int i = 0; i < 9; ++i) block = vaesmcq_u8(vaeseq_u8(block, _keys[i]));
    return veorq_u8(vaeseq_u8(block, _keys[9]), _keys[10]);
  }

  struct Product {
    uint8x16_t low, middle, high;
  };
  static uint8x16_t times(uint64_t a, uint64_t b) {
    return vreinterpretq_u8_p128(vmull_p64(a, b));
  }
  static Product product(uint8x16_t a, uint8x16_t b) {
    const uint64x2_t x = vreinterpretq_u64_u8(a), y = vreinterpretq_u64_u8(b);
    const uint64_t x0 = vgetq_lane_u64(x, 0), x1 = vgetq_lane_u64(x, 1);
    const uint64_t y0 = vgetq_lane_u64(y, 0), y1 = vgetq_lane_u64(y, 1);
    return {times(x0, y0), veorq_u8(times(x0, y1), times(x1, y0)), times(x1, y1)};
  }
  static void add(Product &to, const Product &other) {
    to.low = veorq_u8(to.low, other.low);
    to.middle = veorq_u8(to.middle, other.middle);
    to.high = veorq_u8(to.high, other.high);
  }
  // Modulo x^128 + x^7 + x^2 + x + 1.
  static uint8x16_t reduce(const Product &p) {
    const uint8x16_t zero = vdupq_n_u8(0);
    uint8x16_t low = veorq_u8(p.low, vextq_u8(zero, p.middle, 8));
    uint8x16_t high = veorq_u8(p.high, vextq_u8(p.middle, zero, 8));
    const uint8x16_t top =
        times(vgetq_lane_u64(vreinterpretq_u64_u8(high), 1), 0x87);
    low = veorq_u8(low, vextq_u8(zero, top, 8));
    high = veorq_u8(high, vextq_u8(top, zero, 8));
    return veorq_u8(
        low, times(vgetq_lane_u64(vreinterpretq_u64_u8(high), 0), 0x87));
  }
  static uint8x16_t multiply(uint8x16_t a, uint8x16_t b) {
    return reduce(product(a, b));
  }

  void hash(uint8x16_t &state, uint8x16_t block) const {
    state = multiply(veorq_u8(state, vrbitq_u8(block)), _powers[0]);
  }
  void hash(uint8x16_t &state, const uint8_t *data, size_t size) const {
    for (; size >= 16; data += 16, size -= 16) hash(state, vld1q_u8(data));
    if (size) {
      uint8_t last[16] = {};
      std::memcpy(last, data, size);
      hash(state, vld1q_u8(last));
    }
  }

  template <bool Encrypting>
  void run(const uint8_t *nonce, const uint8_t *extra, size_t extra_size,
           const uint8_t *in, size_t size, uint8_t *out, uint8_t *tag) const {
    uint8_t first[16] = {};
    std::memcpy(first, nonce, nonce_size);
    const uint32x4_t base = vreinterpretq_u32_u8(vld1q_u8(first));
    const auto counter = [&base](uint32_t value) {
      return vreinterpretq_u8_u32(
          vsetq_lane_u32(__builtin_bswap32(value), base, 3));
    };
    uint8x16_t state = vdupq_n_u8(0);
    hash(state, extra, extra_size);

    uint32_t next = 2;
    size_t at = 0;
    for (; at + 64 <= size; at += 64, next += 4) {
      uint8x16_t a = counter(next), b = counter(next + 1);
      uint8x16_t c = counter(next + 2), d = counter(next + 3);
      for (int i = 0; i < 9; ++i) {
        a = vaesmcq_u8(vaeseq_u8(a, _keys[i]));
        b = vaesmcq_u8(vaeseq_u8(b, _keys[i]));
        c = vaesmcq_u8(vaeseq_u8(c, _keys[i]));
        d = vaesmcq_u8(vaeseq_u8(d, _keys[i]));
      }
      const uint8x16_t in0 = vld1q_u8(in + at), in1 = vld1q_u8(in + at + 16);
      const uint8x16_t in2 = vld1q_u8(in + at + 32), in3 = vld1q_u8(in + at + 48);
      a = veorq_u8(in0, veorq_u8(vaeseq_u8(a, _keys[9]), _keys[10]));
      b = veorq_u8(in1, veorq_u8(vaeseq_u8(b, _keys[9]), _keys[10]));
      c = veorq_u8(in2, veorq_u8(vaeseq_u8(c, _keys[9]), _keys[10]));
      d = veorq_u8(in3, veorq_u8(vaeseq_u8(d, _keys[9]), _keys[10]));
      vst1q_u8(out + at, a);
      vst1q_u8(out + at + 16, b);
      vst1q_u8(out + at + 32, c);
      vst1q_u8(out + at + 48, d);
      // Four blocks, one reduction.
      Product sum = product(veorq_u8(state, vrbitq_u8(Encrypting ? a : in0)),
                            _powers[3]);
      add(sum, product(vrbitq_u8(Encrypting ? b : in1), _powers[2]));
      add(sum, product(vrbitq_u8(Encrypting ? c : in2), _powers[1]));
      add(sum, product(vrbitq_u8(Encrypting ? d : in3), _powers[0]));
      state = reduce(sum);
    }
    for (; at < size; at += 16, ++next) {
      const size_t part = std::min<size_t>(16, size - at);
      uint8_t block[16] = {};
      std::memcpy(block, in + at, part);
      if (!Encrypting) hash(state, vld1q_u8(block));
      vst1q_u8(block, veorq_u8(vld1q_u8(block), cipher(counter(next))));
      std::memcpy(out + at, block, part);
      if (Encrypting) {
        std::memset(block + part, 0, 16 - part);
        hash(state, vld1q_u8(block));
      }
    }

    uint8_t sizes[16];
    const uint64_t bits[2] = {__builtin_bswap64(uint64_t(extra_size) * 8),
                              __builtin_bswap64(uint64_t(size) * 8)};
    std::memcpy(sizes, bits, 16);
    hash(state, vld1q_u8(sizes));
    vst1q_u8(tag, veorq_u8(vrbitq_u8(state), cipher(counter(1))));
  }
};

}  // namespace Swiscord
