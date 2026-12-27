#pragma once

#include <algorithm>
#include <common/ipc_structures.hpp>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chat_feed.hpp"

// The calls of the private chats: which ones are going on, whose phone is
// ringing, and the requests that make it ring or stop.
// No platform dependencies: tests/test_private_calls.py builds it on the host.
class PrivateCalls {
 public:
  using Fetch = ChatService::Fetch;
  using Clock = ChatService::Clock;

  static constexpr size_t most = 16;          // calls at the same time
  static constexpr size_t most_ringing = 25;  // people in one of them

  struct State {
    int64_t user = 0;
    uint32_t flags = 0;  // IPCStruct::MemberFlag
  };
  struct Event {
    enum class Kind { None, Created, Updated, Deleted } kind = Kind::None;
    int64_t channel = 0;
    bool outage = false;        // Deleted, but only because of a breakdown
    std::vector<State> people;  // Created: who is already in
    int listed = -1;            // how many phones ring for Discord. -1 = not said
  };
  struct Answer {
    int64_t channel = 0;
    bool allowed = false;
  };

  PrivateCalls(Fetch fetch, Clock clock)
      : _fetch(std::move(fetch)), _clock(std::move(clock)) {}

  static bool is_call(const std::string &raw) {
    return raw.find("\"t\":\"CALL_") != std::string::npos;
  }

  // ---- what the Gateway says. With the lock of the client.

  Event gateway(const std::string &raw) {
    using Kind = Event::Kind;
    Event out;
    rapidjson::Document document;
    document.Parse(raw.data(), raw.size());
    if (document.HasParseError()) return out;
    const auto *data = ChatFeed::member(document, "d");
    const std::string name = ChatFeed::text(document, "t");
    if (!data) return out;
    out.channel = ChatFeed::id(*data, "channel_id");
    if (out.channel <= 0) return out;
    if (name == "CALL_DELETE") {
      const auto *outage = ChatFeed::member(*data, "unavailable");
      out.outage = outage && outage->IsBool() && outage->GetBool();
      _assumed.erase(out.channel);
      if (out.outage && has(out.channel))
        _ringing[out.channel].clear();  // it comes back by itself
      else
        _ringing.erase(out.channel);
      out.kind = Kind::Deleted;
      return out;
    }
    if (name != "CALL_CREATE" && name != "CALL_UPDATE") return out;
    if (!_ringing.count(out.channel) && _ringing.size() >= most) return out;
    auto &ringing = _ringing[out.channel];
    ringing.clear();
    if (const auto *list = ChatFeed::member(*data, "ringing"))
      if (list->IsArray()) {
        out.listed = static_cast<int>(list->Size());
        for (const auto &user : list->GetArray())
          if (user.IsString() && ringing.size() < most_ringing)
            ringing.push_back(DiscordLists::snowflake(user.GetString(),
                                                      user.GetStringLength()));
      }
    if (!ringing.empty()) _assumed.erase(out.channel);  // now it is known
    out.kind = name == "CALL_CREATE" ? Kind::Created : Kind::Updated;
    if (out.kind == Kind::Created)
      if (const auto *list = ChatFeed::member(*data, "voice_states"))
        if (list->IsArray())
          for (const auto &item : list->GetArray()) {
            const int64_t user = ChatFeed::id(item, "user_id");
            if (user > 0 && out.people.size() < most_ringing)
              out.people.push_back({user, flags(item)});
          }
    return out;
  }

  void clear() {
    _ringing.clear();
    _assumed.clear();
  }
  void drop(int64_t channel) {
    _ringing.erase(channel);
    _assumed.erase(channel);
  }
  // Somebody is calling us, but Discord does not say that our phone rings: it
  // happens, for example, between people who are not friends. Returns false when
  // there is nothing new.
  bool assume(int64_t channel) {
    return has(channel) && ringing(channel).empty() &&
           _assumed.insert(channel).second;
  }
  bool assumed(int64_t channel) const { return _assumed.count(channel) > 0; }
  // Our phone does not ring any more, before Discord says so.
  void quiet(int64_t channel, int64_t user) {
    _assumed.erase(channel);
    const auto it = _ringing.find(channel);
    if (it == _ringing.end()) return;
    auto &list = it->second;
    list.erase(std::remove(list.begin(), list.end(), user), list.end());
  }
  bool has(int64_t channel) const { return _ringing.count(channel) > 0; }
  const std::map<int64_t, std::vector<int64_t>> &all() const {
    return _ringing;
  }
  const std::vector<int64_t> &ringing(int64_t channel) const {
    static const std::vector<int64_t> nobody;
    const auto it = _ringing.find(channel);
    return it == _ringing.end() ? nobody : it->second;
  }
  bool rings(int64_t channel, int64_t user) const {
    const auto &list = ringing(channel);
    return std::find(list.begin(), list.end(), user) != list.end();
  }

  // ---- requests. They leave from step(), which runs in the thread of the
  // chat: voice never waits for them.

  // Secret: only for the requests.
  void account(const std::string &authorization) {
    std::scoped_lock lock(_mutex);
    _authorization = authorization;
  }
  void forget() {
    clear();
    std::scoped_lock lock(_mutex);
    _authorization.clear();
    _jobs.clear();
    _answers.clear();
  }

  // Would Discord let that person's phone ring? Read it with answer().
  void check(int64_t channel) { push(Job::Check, channel); }
  void ring(int64_t channel) { push(Job::Ring, channel); }
  // On every device of ours.
  void decline(int64_t channel, int64_t self) {
    quiet(channel, self);
    push(Job::Decline, channel);
  }

  bool answer(Answer &out) {
    std::scoped_lock lock(_mutex);
    if (_answers.empty()) return false;
    out = _answers.front();
    _answers.pop_front();
    return true;
  }

  // One request at most. Returns false when there was nothing to do.
  bool step() {
    Waiting job;
    std::string authorization;
    {
      std::scoped_lock lock(_mutex);
      if (_jobs.empty() || _authorization.empty() || _clock() < _next_try)
        return false;
      job = _jobs.front();
      _jobs.pop_front();
      authorization = _authorization;
    }
    const std::string path =
        "channels/" + std::to_string(job.channel) + "/call";
    const auto reply =
        job.job == Job::Check ? _fetch(authorization, "GET", path, "")
        : job.job == Job::Ring
            ? _fetch(authorization, "POST", path + "/ring",
                     "{\"recipients\":null}")
            : _fetch(authorization, "POST", path + "/stop-ringing", "{}");

    std::scoped_lock lock(_mutex);
    if (_authorization != authorization) return true;  // another account
    // Asked to slow down, no network, or a breakdown on their side.
    const bool again =
        reply.status == 429 || reply.status < 100 || reply.status >= 500;
    if (again && job.tries < 2) {
      ++job.tries;
      _next_try = _clock() + std::clamp(reply.retry_ms, 500, 10000);
      _jobs.push_front(job);
      return true;
    }
    if (job.job == Job::Check) {
      // Only a clear no stops the call: with anything else, try.
      bool allowed = true;
      rapidjson::Document document;
      document.Parse(reply.text.data(), reply.text.size());
      if (reply.status == 200 && !document.HasParseError()) {
        const auto *ringable = ChatFeed::member(document, "ringable");
        allowed = !ringable || !ringable->IsBool() || ringable->GetBool();
      }
      _answers.push_back({job.channel, allowed});
    }
    return true;
  }

 private:
  enum class Job { Check, Ring, Decline };
  struct Waiting {
    Job job = Job::Check;
    int64_t channel = 0;
    int tries = 0;
  };

  const Fetch _fetch;
  const Clock _clock;
  std::map<int64_t, std::vector<int64_t>> _ringing;  // by channel
  std::set<int64_t> _assumed;  // those that ring for us without being told

  std::mutex _mutex;  // from here on. Never held during a request.
  std::string _authorization;
  std::deque<Waiting> _jobs;
  std::deque<Answer> _answers;
  int64_t _next_try = 0;

  void push(Job job, int64_t channel) {
    std::scoped_lock lock(_mutex);
    for (const auto &waiting : _jobs)
      if (waiting.job == job && waiting.channel == channel) return;
    if (channel > 0 && _jobs.size() < 8) _jobs.push_back({job, channel, 0});
  }

  static uint32_t flags(const rapidjson::Value &item) {
    const auto on = [&item](const char *key) {
      const auto *value = ChatFeed::member(item, key);
      return value && value->IsBool() && value->GetBool();
    };
    return (on("self_mute") || on("mute") ? IPCStruct::MemberFlag::Muted : 0) |
           (on("self_deaf") || on("deaf") ? IPCStruct::MemberFlag::Deafened
                                          : 0) |
           (on("self_stream") ? IPCStruct::MemberFlag::Streaming : 0);
  }
};
