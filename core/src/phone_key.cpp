#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rsa.h>

#include <algorithm>
#include <swiscord/phone_key.hpp>
#include <vector>

bool swiscord_init_dave_crypto();

namespace {
constexpr int kBits = 2048, kBytes = kBits / 8;

std::string base64(const std::string &data) {
  std::vector<unsigned char> text((data.size() + 2) / 3 * 4 + 1);
  const int size = EVP_EncodeBlock(
      text.data(), reinterpret_cast<const unsigned char *>(data.data()),
      static_cast<int>(data.size()));
  return {text.begin(), text.begin() + std::max(size, 0)};
}

bool plain(const std::string &text, std::string &out) {
  if (text.empty() || text.size() % 4 || text.size() > 4096) return false;
  std::vector<unsigned char> data(text.size() / 4 * 3);
  int size = EVP_DecodeBlock(
      data.data(), reinterpret_cast<const unsigned char *>(text.data()),
      static_cast<int>(text.size()));
  for (size_t i = text.size(); size > 0 && i > text.size() - 2; --i)
    if (text[i - 1] == '=') --size;
  if (size <= 0) return false;
  out.assign(data.begin(), data.begin() + size);
  return true;
}

using Context = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
}  // namespace

std::string PhoneKey::linkLetters(const std::string &data) {
  std::string text = base64(data);
  while (!text.empty() && text.back() == '=') text.pop_back();
  std::replace(text.begin(), text.end(), '+', '-');
  std::replace(text.begin(), text.end(), '/', '_');
  return text;
}

std::unique_ptr<PhoneKey> PhoneKey::create() {
  if (!swiscord_init_dave_crypto()) return nullptr;
  const Context context(EVP_PKEY_CTX_new_from_name(nullptr, "RSA", nullptr),
                        EVP_PKEY_CTX_free);
  EVP_PKEY *made = nullptr;
  if (!context || EVP_PKEY_keygen_init(context.get()) <= 0 ||
      EVP_PKEY_CTX_set_rsa_keygen_bits(context.get(), kBits) <= 0 ||
      EVP_PKEY_generate(context.get(), &made) <= 0)
    return nullptr;
  std::unique_ptr<PhoneKey> key(new PhoneKey(made));

  // SubjectPublicKeyInfo of an RSA key of this size, with 65537 as exponent.
  static constexpr unsigned char head[] = {
      0x30, 0x82, 0x01, 0x22, 0x30, 0x0D, 0x06, 0x09, 0x2A, 0x86, 0x48,
      0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x82, 0x01,
      0x0F, 0x00, 0x30, 0x82, 0x01, 0x0A, 0x02, 0x82, 0x01, 0x01, 0x00};
  static constexpr unsigned char tail[] = {0x02, 0x03, 0x01, 0x00, 0x01};
  unsigned char number[kBytes], digest[EVP_MAX_MD_SIZE];
  BIGNUM *n = nullptr, *e = nullptr;
  const bool good =
      EVP_PKEY_get_bn_param(made, OSSL_PKEY_PARAM_RSA_N, &n) == 1 &&
      EVP_PKEY_get_bn_param(made, OSSL_PKEY_PARAM_RSA_E, &e) == 1 &&
      BN_is_word(e, 65537) && BN_num_bits(n) == kBits &&
      BN_bn2binpad(n, number, kBytes) == kBytes;
  BN_free(n);
  BN_free(e);
  if (!good) return nullptr;
  std::string der(head, head + sizeof(head));
  der.append(number, number + kBytes).append(tail, tail + sizeof(tail));
  size_t size = 0;
  if (EVP_Q_digest(nullptr, "SHA256", nullptr, der.data(), der.size(), digest,
                   &size) != 1)
    return nullptr;
  key->_text = base64(der);
  key->_fingerprint = linkLetters(std::string(digest, digest + size));
  return key;
}

PhoneKey::~PhoneKey() { EVP_PKEY_free(_key); }

bool PhoneKey::read(const std::string &closed, std::string &out) const {
  std::string data;
  if (!plain(closed, data)) return false;
  const Context context(EVP_PKEY_CTX_new_from_pkey(nullptr, _key, nullptr),
                        EVP_PKEY_CTX_free);
  unsigned char text[kBytes];
  size_t size = sizeof(text);
  // Discord uses SHA-256 in both places.
  if (!context || EVP_PKEY_decrypt_init(context.get()) <= 0 ||
      EVP_PKEY_CTX_set_rsa_padding(context.get(), RSA_PKCS1_OAEP_PADDING) <= 0 ||
      EVP_PKEY_CTX_set_rsa_oaep_md(context.get(), EVP_sha256()) <= 0 ||
      EVP_PKEY_CTX_set_rsa_mgf1_md(context.get(), EVP_sha256()) <= 0 ||
      EVP_PKEY_decrypt(context.get(), text, &size,
                       reinterpret_cast<const unsigned char *>(data.data()),
                       data.size()) <= 0)
    return false;
  out.assign(text, text + size);
  OPENSSL_cleanse(text, sizeof(text));
  return true;
}
