#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace Discord {

// A QR code of one size only (version 5, correction M): 37 x 37 squares, enough
// for a link of 84 letters.
class QrCode {
 public:
  static constexpr int size = 37;
  static constexpr size_t most = 84;

  // False when the text is too long.
  bool make(const std::string &text);
  bool dark(int x, int y) const { return _dark[y][x]; }

 private:
  using Grid = std::array<std::array<bool, size>, size>;
  Grid _dark{}, _fixed{};

  void put(int x, int y, bool dark);
  void patterns();
  void format(int mask);
  void apply(int mask);
  int penalty() const;
};

}  // namespace Discord
