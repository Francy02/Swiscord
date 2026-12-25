#!/usr/bin/env python3
"""AES-128-GCM of streams: published vectors, long messages, wrong tags."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
code = r"""
#include <swiscord/aes_gcm.hpp>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using Bytes = std::vector<uint8_t>;
Bytes hex(const std::string& s) { Bytes b; for (size_t i = 0; i < s.size(); i += 2) b.push_back(uint8_t(std::stoi(s.substr(i, 2), nullptr, 16))); return b; }
void both(const Bytes& key, const Bytes& nonce, Bytes aad, Bytes plain, const Bytes* cipher, const Bytes& tag) {
  const size_t size = plain.size(), extra = aad.size();
  aad.push_back(0); plain.push_back(0xAB);
  const Swiscord::AesGcm gcm(key.data());
  Bytes out(size + 1, 0xCD), made(16);
  gcm.encrypt(nonce.data(), aad.data(), extra, plain.data(), size, out.data(), made.data());
  CHECK(made == tag && out[size] == 0xCD);
  if (cipher) CHECK(std::equal(cipher->begin(), cipher->end(), out.begin()));
  Bytes same = out;  // in its own place, with the short tag of DAVE
  CHECK(gcm.decrypt(nonce.data(), aad.data(), extra, same.data(), size, same.data(), made.data(), 8));
  CHECK(std::equal(plain.begin(), plain.end() - 1, same.begin()));
  for (const size_t wrong : {0, 7}) {
    Bytes bad = made; bad[wrong] ^= 0x10;
    CHECK(!gcm.decrypt(nonce.data(), aad.data(), extra, out.data(), size, same.data(), bad.data(), 8));
  }
  CHECK(!gcm.decrypt(nonce.data(), aad.data(), extra, out.data(), size, same.data(), made.data(), 0));
}
int main() {
  // Test cases 1 to 4 of the GCM specification.
  const Bytes zero(16), nonce0(12);
  both(zero, nonce0, {}, {}, nullptr, hex("58e2fccefa7e3061367f1d57a4e7455a"));
  Bytes c = hex("0388dace60b6a392f328c2b971b2fe78");
  both(zero, nonce0, {}, zero, &c, hex("ab6e47d42cec13bdf53a67b21257bddf"));
  const Bytes key = hex("feffe9928665731c6d6a8f9467308308"), nonce = hex("cafebabefacedbaddecaf888");
  Bytes plain = hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255");
  c = hex("42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091473f5985");
  both(key, nonce, {}, plain, &c, hex("4d5c2af327cd64a62cf35abd2ba6fab4"));
  plain.resize(60); c.resize(60);
  both(key, nonce, hex("feedfacedeadbeeffeedfacedeadbeefabaddad2"), plain, &c, hex("5bc94fbc3221a5db94fae95ae7121a47"));
  // Longer ones, with the tags given by OpenSSL.
  const std::pair<size_t, const char*> longer[] = {
    {60, "841c6196383b797658be1e2fea681939"}, {1000, "92ae3e3564cbc99ff16d2ece53af1bac"}, {4099, "5691080f012207771a367593e21ace22"}};
  for (const auto& item : longer) {
    Bytes k(16), n(12), a(20), p(item.first);
    for (size_t i = 0; i < 16; ++i) k[i] = uint8_t(i);
    for (size_t i = 0; i < 12; ++i) n[i] = uint8_t(16 + i);
    for (size_t i = 0; i < 20; ++i) a[i] = uint8_t(i);
    for (size_t i = 0; i < p.size(); ++i) p[i] = uint8_t(i * 7);
    both(k, n, a, p, nullptr, hex(item.second));
  }
  puts("AES-GCM tests passed");
}
"""
with tempfile.TemporaryDirectory(prefix="swiscord-aes-gcm-") as temp:
    cpp = Path(temp) / "gcm.cpp"
    cpp.write_text(code)
    binary = Path(temp) / "gcm"
    subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-fsanitize=address,undefined",
                    "-I" + str(ROOT / "include"), "-I" + str(ROOT / "tests/arm"), str(cpp), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
