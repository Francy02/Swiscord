// Takes the place of libdave's cryptor.cpp on the console: same encryption, made
// by the processor instead of by tables.
#include <array>
#include <cstring>
#include <memory>
#include <swiscord/aes_gcm.hpp>
#include <swiscord/media_cryptor.hpp>
#include <vector>

#include <bytes/bytes.h>

#include "common.h"
#include "cryptor.h"
#include "openssl_cryptor.h"

namespace discord {
namespace dave {
namespace {

class HardwareCryptor : public ICryptor {
 public:
  explicit HardwareCryptor(const EncryptionKey &key) : _gcm(key.data()) {}

  bool Encrypt(ArrayView<uint8_t> out, ArrayView<const uint8_t> in,
               ArrayView<const uint8_t> nonce, ArrayView<const uint8_t> extra,
               ArrayView<uint8_t> tag) override {
    uint8_t whole[Swiscord::AesGcm::tag_size];
    if (nonce.size() < kAesGcm128NonceBytes || out.size() < in.size() ||
        tag.size() < kAesGcm128TruncatedTagBytes)
      return false;
    _gcm.encrypt(nonce.data(), extra.data(), extra.size(), in.data(), in.size(),
                 out.data(), whole);
    std::memcpy(tag.data(), whole, kAesGcm128TruncatedTagBytes);
    return true;
  }
  bool Decrypt(ArrayView<uint8_t> out, ArrayView<const uint8_t> in,
               ArrayView<const uint8_t> tag, ArrayView<const uint8_t> nonce,
               ArrayView<const uint8_t> extra) override {
    if (nonce.size() < kAesGcm128NonceBytes || out.size() < in.size() ||
        tag.size() < kAesGcm128TruncatedTagBytes)
      return false;
    return _gcm.decrypt(nonce.data(), extra.data(), extra.size(), in.data(),
                        in.size(), out.data(), tag.data(),
                        kAesGcm128TruncatedTagBytes);
  }

 private:
  const Swiscord::AesGcm _gcm;
};

// Once, before trusting it with anything: the results of OpenSSL, both ways.
bool check() {
  EncryptionKey key(16);
  std::array<uint8_t, 12> nonce;
  std::vector<uint8_t> in(4099), extra(33);
  uint32_t seed = 20261224;
  const auto fill = [&seed](auto &bytes) {
    for (auto &byte : bytes) {
      seed = seed * 1664525u + 1013904223u;
      byte = static_cast<uint8_t>(seed >> 24);
    }
  };
  for (const size_t size : {1, 16, 63, 64, 200, 1155, 4099})
    for (const size_t more : {0, 7, 33}) {
      fill(key);
      fill(nonce);
      fill(in);
      fill(extra);
      OpenSSLCryptor known(key);
      HardwareCryptor ours(key);
      std::vector<uint8_t> a(size), b(size);
      std::array<uint8_t, kAesGcm128TruncatedTagBytes> ta{}, tb{};
      const auto plain = MakeArrayView<const uint8_t>(in.data(), size);
      const auto iv = MakeArrayView<const uint8_t>(nonce.data(), nonce.size());
      const auto aad = MakeArrayView<const uint8_t>(extra.data(), more);
      if (!known.IsValid() ||
          !known.Encrypt(MakeArrayView(a.data(), size), plain, iv, aad,
                         MakeArrayView(ta.data(), ta.size())) ||
          !ours.Encrypt(MakeArrayView(b.data(), size), plain, iv, aad,
                        MakeArrayView(tb.data(), tb.size())) ||
          a != b || ta != tb)
        return false;
      const auto sealed = MakeArrayView<const uint8_t>(a.data(), size);
      const auto tag = MakeArrayView<const uint8_t>(tb.data(), tb.size());
      if (!ours.Decrypt(MakeArrayView(b.data(), size), sealed, tag, iv, aad) ||
          std::memcmp(b.data(), in.data(), size))
        return false;
      tb[0] ^= 1;
      if (ours.Decrypt(MakeArrayView(b.data(), size), sealed, tag, iv, aad))
        return false;
    }
  return true;
}

bool trusted() {
  static const bool good = check();
  return good;
}

}  // namespace

std::unique_ptr<ICryptor> CreateCryptor(const EncryptionKey &key) {
  if (key.size() == Swiscord::AesGcm::key_size && trusted())
    return std::make_unique<HardwareCryptor>(key);
  auto cryptor = std::make_unique<OpenSSLCryptor>(key);
  return cryptor->IsValid() ? std::move(cryptor) : nullptr;
}

}  // namespace dave
}  // namespace discord

bool swiscord_hardware_encryption() { return discord::dave::trusted(); }
