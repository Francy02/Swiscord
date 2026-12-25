#pragma once

#include <atomic>
#include <common/ipc_structures.hpp>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

class PhoneKey;

// Signing in with a code that the Discord app reads with the camera of the
// phone: nothing to type. It works only while the app or the panel ask for the
// code, and starts again by itself when the code is too old.
class PhoneSignIn {
 public:
  // A connection to the part of Discord that waits for the phone.
  class Line {
   public:
    virtual ~Line() = default;
    virtual void send(const std::string &text) = 0;
    // Gives what arrived. False when it is over.
    virtual bool step(const std::function<void(const std::string &)> &give) = 0;
  };
  struct Reply {
    int status = 0;  // of HTTP; 0 = no connection
    std::string text;
  };
  using Open = std::function<std::unique_ptr<Line>()>;
  using Exchange = std::function<Reply(const std::string &ticket)>;
  // Uses the token. When it cannot, the text tells why.
  using Finish = std::function<bool(const std::string &token, std::string &)>;
  using Clock = std::function<int64_t()>;  // milliseconds

  PhoneSignIn(Open open, Exchange exchange, Finish finish, Clock clock);
  ~PhoneSignIn();

  // From any thread, again and again while the code is on the screen.
  void ask(IPCStruct::PhoneSignIn &out);

  // From one thread, all the time. It waits for the network and, when it makes
  // the keys, for the processor.
  void step();

 private:
  enum class End { None, Broken, Cancelled, Ticket };

  Open _open;
  Exchange _exchange;
  Finish _finish;
  Clock _clock;

  std::atomic<int64_t> _asked;
  std::mutex _mutex;
  IPCStruct::PhoneSignIn _state{};

  // Used by step() only
  std::unique_ptr<PhoneKey> _key;
  std::unique_ptr<Line> _line;
  End _end = End::None;
  std::string _ticket;
  bool _answered = true;  // to the last heartbeat
  bool _ready = false;    // a code was shown
  bool _keep_error = false;  // also with the next code
  int64_t _interval = 0, _beat_at = 0, _limit = 0;
  int64_t _next = 0, _wait = 0, _began = 0;

  bool begin();
  void receive(const std::string &text);
  void signIn();
  void close();
  // Tries again later, always a little later.
  void retry(const std::string &error, bool keep = false);
  void show(IPCStruct::PhoneStep step, const std::string &link = "",
            const std::string &name = "");
  void error(const std::string &text);
};

// The real ones.
std::unique_ptr<PhoneSignIn::Line> open_phone_line();
PhoneSignIn::Reply exchange_phone_ticket(const std::string &ticket);
