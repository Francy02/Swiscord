#!/usr/bin/env python3
"""Signing in with the phone, against an imitation of Discord with real keys.

Needs OpenSSL 3. When it is not in the usual place, OPENSSL_CFLAGS and
OPENSSL_LIBS tell where it is. With --talk it only speaks on standard input and
output, one message for each line.
"""
from pathlib import Path
import os
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
STUBS = {
    "common/logger.hpp": '''#pragma once
#include <cstdarg>
#include <cstdio>
#include <string>
namespace Logger { inline std::string all; inline void write(const char *format, ...) { char line[1024]; va_list values; va_start(values, format); vsnprintf(line, sizeof(line), format, values); va_end(values); all += line; } }
''',
}
CHECKS = r'''
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <openssl/sha.h>
#undef NDEBUG
#include <cassert>
#include <chrono>
#include <common/language.hpp>
#include <common/logger.hpp>
#include <iostream>
#include <swiscord/phone_key.hpp>
#include <swiscord/phone_sign_in.hpp>
#include <thread>
#include <vector>
using IPCStruct::PhoneStep;
int64_t now = 1000;
std::string base64(const std::string &d) { std::string t((d.size() + 2) / 3 * 4 + 1, 0); t.resize(EVP_EncodeBlock((unsigned char *)&t[0], (const unsigned char *)d.data(), d.size())); return t; }
std::string field(const std::string &json, const std::string &name) { const auto at = json.find("\"" + name + "\":\""); if (at == std::string::npos) return ""; const auto from = at + name.size() + 4; return json.substr(from, json.find('"', from) - from); }

// Discord, as its documentation describes it.
struct Discord {
  EVP_PKEY *key = nullptr;
  std::string print, nonce, last_op;
  std::vector<std::string> out, prints;
  std::vector<int> lines;  // of each print
  bool open = false, refuse = false, alive = true, liar = false;
  int opened = 0, beats = 0;
  void say(const std::string &text) { out.push_back(text); }
  std::string close_with_key(const std::string &text) {
    EVP_PKEY_CTX *c = EVP_PKEY_CTX_new(key, nullptr); assert(EVP_PKEY_encrypt_init(c) > 0 && EVP_PKEY_CTX_set_rsa_padding(c, RSA_PKCS1_OAEP_PADDING) > 0 && EVP_PKEY_CTX_set_rsa_oaep_md(c, EVP_sha256()) > 0 && EVP_PKEY_CTX_set_rsa_mgf1_md(c, EVP_sha256()) > 0);
    unsigned char data[256]; size_t size = sizeof(data); assert(EVP_PKEY_encrypt(c, data, &size, (const unsigned char *)text.data(), text.size()) > 0); EVP_PKEY_CTX_free(c);
    return base64(std::string(data, data + size));
  }
  void hear(const std::string &text) {
    const std::string op = last_op = field(text, "op");
    if (op == "init") {
      const std::string sent = field(text, "encoded_public_key"); assert(sent.size() == 392);
      unsigned char der[294]; assert(EVP_DecodeBlock(der, (const unsigned char *)sent.data(), sent.size()) == 294);
      const unsigned char *at = der; EVP_PKEY_free(key); key = d2i_PUBKEY(nullptr, &at, 294); assert(key && at == der + 294 && EVP_PKEY_get_bits(key) == 2048);
      unsigned char digest[32]; SHA256(der, 294, digest); print = PhoneKey::linkLetters(std::string(digest, digest + 32)); assert(print.size() == 43);
      for (size_t i = 0; i < prints.size(); ++i) assert(prints[i] != print || lines[i] == opened);  // never the same keys on two lines
      prints.push_back(print); lines.push_back(opened);
      nonce.clear(); for (int i = 0; i < 32; ++i) nonce += char(i * 37 + opened);
      say("{\"op\":\"nonce_proof\",\"encrypted_nonce\":\"" + close_with_key(nonce) + "\"}");
    } else if (op == "nonce_proof") {
      assert(field(text, "nonce") == PhoneKey::linkLetters(nonce));
      say("{\"op\":\"pending_remote_init\",\"fingerprint\":\"" + (liar ? std::string(43, 'A') : print) + "\"}");
    } else if (op == "heartbeat") {
      ++beats; if (alive) say("{\"op\":\"heartbeat_ack\"}");
    } else assert(false);
  }
  void scan(const std::string &who) { say("{\"op\":\"pending_ticket\",\"encrypted_user_payload\":\"" + close_with_key(who) + "\"}"); }
} discord;
struct Line : PhoneSignIn::Line {
  Line() { discord.open = true; ++discord.opened; discord.out.clear(); discord.say("{\"op\":\"hello\",\"timeout_ms\":142637,\"heartbeat_interval\":41250}"); }
  ~Line() override { discord.open = false; }
  void send(const std::string &text) override { discord.hear(text); }
  bool step(const std::function<void(const std::string &)> &give) override { if (!discord.open) return false; auto all = std::move(discord.out); discord.out.clear(); for (auto &m : all) give(m); return true; }
};
struct Pipe : PhoneSignIn::Line {
  void send(const std::string &text) override { std::cout << text << std::endl; }
  bool step(const std::function<void(const std::string &)> &give) override { std::string line; if (!std::getline(std::cin, line)) return false; give(line); return true; }
};

int main(int argc, char **) {
  std::string ticket, token, refused; PhoneSignIn::Reply reply; int done = 0;
  PhoneSignIn phone([]() -> std::unique_ptr<PhoneSignIn::Line> { if (discord.refuse) { ++discord.opened; return nullptr; } return std::make_unique<Line>(); },
                    [&](const std::string &t) { ticket = t; assert(!discord.open); return reply; },
                    [&](const std::string &t, std::string &why) { token = t; ++done; why = refused; return refused.empty(); }, [] { return now; });
  IPCStruct::PhoneSignIn s{};
  if (argc > 1) {  // a real server at the other end of the pipe
    PhoneSignIn real([] { return std::make_unique<Pipe>(); }, nullptr, nullptr, [] { return now; });
    for (int i = 0; i < 20 && s.step != PhoneStep::Ready && !s.error[0]; ++i) { real.ask(s); real.step(); real.ask(s); }
    std::cerr << (s.step == PhoneStep::Ready ? "the code is ready" : "no code") << "\n" << Logger::all; return s.step != PhoneStep::Ready;
  }
  Language::use("en");
  const auto look = [&] { phone.ask(s); };
  // As the screen does: a question four times a second.
  const auto pass = [&](int64_t ms) { for (const int64_t end = now + ms; now < end; now += 250) { look(); phone.step(); } look(); };
  const auto ready = [&] { return s.step == PhoneStep::Ready && s.link == "https://discord.com/ra/" + discord.print; };

  for (int i = 0; i < 50; ++i) { phone.step(); now += 100; }
  assert(!discord.opened);  // nobody is looking
  pass(1500); assert(discord.opened == 1 && ready() && !s.error[0]);
  pass(130000); assert(discord.opened == 1 && discord.beats == 3 && ready());
  // Too old: another one, without a word.
  discord.open = false; pass(1500); assert(discord.opened == 2 && ready() && !s.error[0]);
  // The connection is dead but nobody says so.
  discord.alive = false; pass(84000); discord.alive = true; pass(3000); assert(discord.opened == 3 && ready());

  // Read, then cancelled: the code changes and the reason stays.
  discord.scan("111111111111111111:0:05145cc5646fbcba277b6d5ea2030610:marco92"); pass(500);
  assert(s.step == PhoneStep::Scanned && std::string(s.name) == "marco92" && !s.link[0]);
  discord.say("{\"op\":\"cancel\"}"); pass(3000);
  assert(discord.opened == 4 && ready() && std::string(s.error) == "Cancelled on the phone." && !s.name[0]);

  // Discord wants a captcha: we say it, and do nothing else.
  discord.scan("1:0:0:a"); pass(500); assert(s.step == PhoneStep::Scanned && !s.error[0]);
  reply = {400, "{\"captcha_key\":[\"captcha-required\"]}"}; discord.say("{\"op\":\"pending_login\",\"ticket\":\"MTIz.secret-ticket\"}"); pass(500);
  assert(ticket == "MTIz.secret-ticket" && !done && s.step == PhoneStep::Preparing && std::string(s.error).find("captcha") != std::string::npos);
  pass(8000); assert(discord.opened == 5 && ready() && std::string(s.error).find("captcha") != std::string::npos);
  // Answers that make no sense, and no network.
  for (const PhoneSignIn::Reply &bad : {PhoneSignIn::Reply{502, "<html>"}, {200, "{}"}, {200, "{\"encrypted_token\":\"AAAA\"}"}, {200, "{\"encrypted_token\":5}"}, {0, ""}}) {
    reply = bad; discord.scan("1:0:0:a"); discord.say("{\"op\":\"pending_login\",\"ticket\":\"x\"}"); pass(500);
    assert(!done && s.error[0] && s.step == PhoneStep::Preparing); pass(62000); assert(ready()); }

  // Everything goes well.
  reply = {200, "{\"encrypted_token\":\"" + discord.close_with_key("a-very-secret-token") + "\"}"}; const int before = discord.opened;
  discord.scan("77:0:0:filiberto"); pass(250); discord.say("{\"op\":\"pending_login\",\"ticket\":\"ok\"}"); pass(5000);
  assert(done == 1 && token == "a-very-secret-token" && ticket == "ok" && !s.error[0] && !s.link[0] && discord.opened == before && !discord.open);
  // The token does not work: the reason comes from who tried it.
  pass(8000); assert(ready()); refused = "not good"; reply = {200, "{\"encrypted_token\":\"" + discord.close_with_key("t") + "\"}"};
  discord.say("{\"op\":\"pending_login\",\"ticket\":\"ok\"}"); pass(500); assert(done == 2 && std::string(s.error) == "not good"); refused.clear();

  // The screen is closed: everything is forgotten, and opened again it is new.
  pass(8000); assert(ready() && s.error[0]);
  for (int i = 0; i < 60; ++i) { phone.step(); now += 100; }
  assert(!discord.open); const int closed = discord.opened; look(); assert(!s.link[0] && !s.error[0] && s.step == PhoneStep::Preparing);
  pass(1500); assert(discord.opened == closed + 1 && ready());

  // Nonsense from the network never breaks it.
  for (const char *text : {"", "{", "[]", "{}", "{\"op\":3}", "{\"op\":\"what\"}", "{\"op\":\"hello\",\"heartbeat_interval\":-4}", "{\"op\":\"pending_ticket\"}", "{\"op\":\"pending_ticket\",\"encrypted_user_payload\":\"=====\"}"}) { discord.say(text); pass(250); }
  assert(discord.open); discord.scan("no colons"); pass(250); assert(s.step == PhoneStep::Scanned && !s.name[0]);
  discord.say("{\"op\":\"nonce_proof\",\"encrypted_nonce\":\"" + std::string(344, 'A') + "\"}"); pass(250); assert(!discord.open && s.error[0]);

  // Somebody in the middle: a code that is not ours is never shown.
  pass(6000); assert(ready()); discord.liar = true; discord.open = false;
  for (int i = 0; i < 100; ++i) { pass(250); assert(s.step == PhoneStep::Preparing || discord.print == discord.prints.front() || !discord.liar || now < 0 || !s.link[0]); }
  assert(s.error[0]); discord.liar = false;

  // Without a network it waits longer and longer, up to a minute.
  for (int i = 0; i < 60; ++i) { phone.step(); now += 100; }
  discord.refuse = true; std::vector<int64_t> when; int seen = discord.opened;
  for (int i = 0; i < 1200; ++i) { pass(250); if (discord.opened != seen) { seen = discord.opened; when.push_back(now); } }
  assert(when.size() > 5 && std::string(s.error) == "No connection to Discord.");
  for (size_t i = 1; i < when.size(); ++i) { const int64_t want = std::min<int64_t>(5000 << (i - 1), 60000); assert(when[i] - when[i - 1] >= want && when[i] - when[i - 1] <= want + 500); }
  discord.refuse = false; pass(62000); assert(ready() && !s.error[0]);

  // Nothing private in the log.
  for (const std::string &secret : {std::string("secret"), std::string("marco92"), std::string("filiberto"), std::string("/ra/"), discord.print, discord.prints[0]}) assert(Logger::all.find(secret) == std::string::npos);
  puts("Phone sign-in: tests passed");
}
'''

with tempfile.TemporaryDirectory(prefix="swiscord-phone-") as temp:
    temp = Path(temp)
    for name, text in STUBS.items():
        (temp / name).parent.mkdir(parents=True, exist_ok=True)
        (temp / name).write_text(text)
    (temp / "test.cpp").write_text(CHECKS, encoding="utf-8")
    subprocess.run(["g++", "-std=c++17", "-Wall", "-fsanitize=address,undefined", f"-I{temp}", f"-I{ROOT / 'include'}",
                    f"-I{ROOT / 'third_party/sleepy-discord/include'}", *shlex.split(os.environ.get("OPENSSL_CFLAGS", "")),
                    str(temp / "test.cpp"), *(str(ROOT / name) for name in (
                        "core/src/phone_sign_in.cpp", "core/src/phone_key.cpp", "core/src/dave_crypto.cpp",
                        "common/src/ipc_structures.cpp", "common/src/language.cpp")),
                    "-pthread", *shlex.split(os.environ.get("OPENSSL_LIBS", "-lcrypto")), "-o", str(temp / "test")], check=True)
    # Not its number: some systems cut it, and a failure would look like a success.
    subprocess.run([str(temp / "test"), *(["talk"] if "--talk" in sys.argv else [])], check=True)
