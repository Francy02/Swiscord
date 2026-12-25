#pragma once

#include <memory>
#include <string>

typedef struct evp_pkey_st EVP_PKEY;

// The keys of one sign-in with the phone: what Discord sends can only be read
// by who made them. The private one never leaves the memory of the console.
class PhoneKey {
 public:
  // It takes some seconds on the console. nullptr when it cannot.
  static std::unique_ptr<PhoneKey> create();
  ~PhoneKey();
  PhoneKey(const PhoneKey &) = delete;
  PhoneKey &operator=(const PhoneKey &) = delete;

  // The public one, in base64.
  const std::string &text() const { return _text; }
  // Its SHA-256, in the letters used in links.
  const std::string &fingerprint() const { return _fingerprint; }
  // Opens something in base64 that was closed with the public one.
  bool read(const std::string &closed, std::string &out) const;

  static std::string linkLetters(const std::string &data);

 private:
  explicit PhoneKey(EVP_PKEY *key) : _key(key) {}

  EVP_PKEY *_key;
  std::string _text, _fingerprint;
};
