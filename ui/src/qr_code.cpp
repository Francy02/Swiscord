#include "qr_code.hpp"

#include <algorithm>
#include <cstdlib>
#include <vector>

// ISO/IEC 18004, only what this size needs.
namespace Discord {
namespace {
constexpr int kBlocks = 2, kData = 43, kCheck = 24;

uint8_t times(uint8_t a, uint8_t b) {
  int result = 0;
  for (int i = 7; i >= 0; --i) {
    result = (result << 1) ^ ((result >> 7) * 0x11D);
    if (b >> i & 1) result ^= a;
  }
  return static_cast<uint8_t>(result);
}

// The letters that repair a dirty code.
std::array<uint8_t, kCheck> check(const uint8_t *data) {
  std::array<uint8_t, kCheck> divisor{}, rest{};
  divisor[kCheck - 1] = 1;
  uint8_t root = 1;
  for (int i = 0; i < kCheck; ++i) {
    for (int j = 0; j < kCheck; ++j) {
      divisor[j] = times(divisor[j], root);
      if (j + 1 < kCheck) divisor[j] ^= divisor[j + 1];
    }
    root = times(root, 2);
  }
  for (int i = 0; i < kData; ++i) {
    const uint8_t factor = data[i] ^ rest[0];
    std::rotate(rest.begin(), rest.begin() + 1, rest.end());
    rest[kCheck - 1] = 0;
    for (int j = 0; j < kCheck; ++j) rest[j] ^= times(divisor[j], factor);
  }
  return rest;
}

bool masked(int mask, int x, int y) {
  switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
  }
}
}  // namespace

void QrCode::put(int x, int y, bool dark) {
  _dark[y][x] = dark;
  _fixed[y][x] = true;
}

void QrCode::patterns() {
  for (int i = 0; i < size; ++i) {
    put(6, i, i % 2 == 0);
    put(i, 6, i % 2 == 0);
  }
  // Three large squares and a small one.
  for (const auto &at : {std::pair{3, 3}, {size - 4, 3}, {3, size - 4}})
    for (int dy = -4; dy <= 4; ++dy)
      for (int dx = -4; dx <= 4; ++dx) {
        const int x = at.first + dx, y = at.second + dy;
        const int far = std::max(std::abs(dx), std::abs(dy));
        if (x >= 0 && x < size && y >= 0 && y < size)
          put(x, y, far != 2 && far != 4);
      }
  for (int dy = -2; dy <= 2; ++dy)
    for (int dx = -2; dx <= 2; ++dx)
      put(size - 7 + dx, size - 7 + dy,
          std::max(std::abs(dx), std::abs(dy)) != 1);
}

void QrCode::format(int mask) {
  int rest = mask;  // correction M is 00
  for (int i = 0; i < 10; ++i) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
  const int bits = (mask << 10 | rest) ^ 0x5412;
  const auto bit = [bits](int i) { return (bits >> i & 1) != 0; };
  for (int i = 0; i < 6; ++i) put(8, i, bit(i));
  put(8, 7, bit(6));
  put(8, 8, bit(7));
  put(7, 8, bit(8));
  for (int i = 9; i < 15; ++i) put(14 - i, 8, bit(i));
  for (int i = 0; i < 8; ++i) put(size - 1 - i, 8, bit(i));
  for (int i = 8; i < 15; ++i) put(8, size - 15 + i, bit(i));
  put(8, size - 8, true);
}

void QrCode::apply(int mask) {
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x)
      if (!_fixed[y][x] && masked(mask, x, y)) _dark[y][x] = !_dark[y][x];
}

// How hard it is to read.
int QrCode::penalty() const {
  int result = 0, total = 0;
  for (const bool turned : {false, true}) {
    const auto at = [&](int line, int i) {
      return turned ? _dark[i][line] : _dark[line][i];
    };
    for (int line = 0; line < size; ++line) {
      int run = 1;
      for (int i = 1; i <= size; ++i) {
        if (i < size && at(line, i) == at(line, i - 1)) {
          ++run;
          continue;
        }
        if (run >= 5) result += run - 2;
        run = 1;
      }
      // Something that looks like one of the large squares.
      for (int i = 0; i + 11 <= size; ++i) {
        int bits = 0;
        for (int j = 0; j < 11; ++j) bits = bits << 1 | at(line, i + j);
        if (bits == 0x5D0 || bits == 0x05D) result += 40;
      }
    }
  }
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x) {
      total += _dark[y][x];
      if (x && y && _dark[y][x] == _dark[y][x - 1] &&
          _dark[y][x] == _dark[y - 1][x] && _dark[y][x] == _dark[y - 1][x - 1])
        result += 3;
    }
  return result + std::abs(total * 20 - size * size * 10) / (size * size) * 10;
}

bool QrCode::make(const std::string &text) {
  if (text.size() > most) return false;
  // 0100, the length, the letters, 0000 and something to fill.
  std::array<uint8_t, kBlocks * kData> data{};
  const auto length = static_cast<uint8_t>(text.size());
  data[0] = 0x40 | length >> 4;
  data[1] = static_cast<uint8_t>(length << 4);
  for (size_t i = 0; i < text.size(); ++i) {
    const auto letter = static_cast<uint8_t>(text[i]);
    data[i + 1] |= letter >> 4;
    data[i + 2] = static_cast<uint8_t>(letter << 4);
  }
  for (size_t i = text.size() + 2, n = 0; i < data.size(); ++i, ++n)
    data[i] = n % 2 ? 0x11 : 0xEC;

  std::vector<uint8_t> all;
  const std::array<uint8_t, kCheck> repair[kBlocks] = {check(&data[0]),
                                                       check(&data[kData])};
  for (int i = 0; i < kData; ++i)
    for (int block = 0; block < kBlocks; ++block)
      all.push_back(data[block * kData + i]);
  for (int i = 0; i < kCheck; ++i)
    for (const auto &block : repair) all.push_back(block[i]);

  _dark = {};
  _fixed = {};
  patterns();
  format(0);  // keeps its place
  // Two columns at a time from the right, up and then down.
  size_t bit = 0;
  bool up = true;
  for (int right = size - 1; right > 0; right -= 2, up = !up) {
    if (right == 6) --right;  // the dotted line
    for (int i = 0; i < size; ++i)
      for (const int x : {right, right - 1}) {
        const int y = up ? size - 1 - i : i;
        if (_fixed[y][x]) continue;
        if (bit < all.size() * 8)
          _dark[y][x] = all[bit / 8] >> (7 - bit % 8) & 1;
        ++bit;
      }
  }
  int best = 0, lowest = 1 << 30;
  for (int mask = 0; mask < 8; ++mask) {
    apply(mask);
    format(mask);
    const int now = penalty();
    if (now < lowest) lowest = now, best = mask;
    apply(mask);
  }
  apply(best);
  format(best);
  return true;
}

}  // namespace Discord
