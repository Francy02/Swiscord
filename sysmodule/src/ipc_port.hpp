#pragma once

#include <switch.h>

#include <functional>
#include <utility>

// A small system service: one thread answers the programs that opened it, one
// request at a time. A request carries a number and at most one buffer in and
// one out, mapped straight from the memory of who asks.
// tests/test_ipc.py runs it on the host against libnx's own client code.
class IpcPort {
 public:
  struct Call {
    u32 command = 0;
    const void *in = nullptr;
    size_t in_size = 0;
    void *out = nullptr;
    size_t out_size = 0;
    Handle session = 0;  // who asks
  };
  // Returns false when it does not know the command or its buffers are wrong.
  using Handler = std::function<bool(const Call &)>;
  // Somebody left, on purpose or not.
  using Farewell = std::function<void(Handle session)>;

  static constexpr s32 max_sessions = 8;

  explicit IpcPort(Handler handler, Farewell farewell = {})
      : _handler(std::move(handler)), _farewell(std::move(farewell)) {}
  IpcPort(const IpcPort &) = delete;
  IpcPort &operator=(const IpcPort &) = delete;

  ~IpcPort() {
    while (_count > 0) svcCloseHandle(_handles[--_count]);
    if (_open) smUnregisterService(_name);
  }

  Result open(const char *name) {
    _name = smEncodeName(name);
    const Result rc =
        smRegisterService(&_handles[0], _name, false, max_sessions);
    _open = R_SUCCEEDED(rc);
    _count = _open ? 1 : 0;
    return rc;
  }

  // Waits for a program that arrives, asks or leaves, and serves it.
  void step(u64 timeout_ns) {
    s32 index = -1;
    if (R_FAILED(
            svcWaitSynchronization(&index, _handles, _count, timeout_ns)) ||
        index < 0 || index >= _count)
      return;
    if (index == 0)
      welcome();
    else if (!serve(_handles[index]))
      dismiss(index);
  }

  s32 sessions() const { return _count > 0 ? _count - 1 : 0; }

 private:
  static constexpr Result unknown_command = MAKERESULT(10, 221);

  Handler _handler;
  Farewell _farewell;
  SmServiceName _name{};
  bool _open = false;
  Handle _handles[1 + max_sessions]{};  // the door, then who is inside
  s32 _count = 0;

  void welcome() {
    Handle session;
    if (R_FAILED(svcAcceptSession(&session, _handles[0]))) return;
    if (_count > max_sessions) {
      svcCloseHandle(session);
      return;
    }
    _handles[_count++] = session;
  }

  void dismiss(s32 index) {
    const Handle session = _handles[index];
    svcCloseHandle(session);
    _handles[index] = _handles[--_count];
    if (_farewell) _farewell(session);
  }

  // Returns false when the session is over.
  bool serve(Handle session) {
    void *message = armGetTls();
    // What is written here says where to put incoming data: nowhere.
    *static_cast<u64 *>(message) = 0;
    s32 index = -1;
    if (R_FAILED(svcReplyAndReceive(&index, &session, 1, 0, UINT64_MAX)))
      return false;

    const HipcParsedRequest request = hipcParseRequest(message);
    const bool command = request.meta.type == CmifCommandType_Request ||
                         request.meta.type == CmifCommandType_RequestWithContext;
    const bool control = request.meta.type == CmifCommandType_Control ||
                         request.meta.type == CmifCommandType_ControlWithContext;
    if (!command && !control) return false;  // goodbye
    if (request.meta.num_data_words * 4 < sizeof(CmifInHeader) + 0x10)
      return false;
    const auto *header = static_cast<const CmifInHeader *>(
        cmifGetAlignedDataStart(request.data.data_words, message));
    if (header->magic != CMIF_IN_HEADER_MAGIC) return false;

    // The handler makes requests of its own, which reuse the message.
    const u32 number = header->command_id, token = header->token;
    Result result = 0;
    if (command) {
      Call call;
      call.command = number;
      call.session = session;
      if (request.meta.num_send_buffers) {
        call.in = hipcGetBufferAddress(request.data.send_buffers);
        call.in_size = hipcGetBufferSize(request.data.send_buffers);
      }
      if (request.meta.num_recv_buffers) {
        call.out = hipcGetBufferAddress(request.data.recv_buffers);
        call.out_size = hipcGetBufferSize(request.data.recv_buffers);
      }
      if (!_handler(call)) result = unknown_command;
    } else if (number != 3) {  // the size of our pointer buffer: there is none
      result = unknown_command;
    }

    message = armGetTls();
    HipcMetadata meta{};
    meta.type = CmifCommandType_Invalid;
    meta.num_data_words = (0x10 + sizeof(CmifOutHeader) + 0x10) / 4;
    const HipcRequest answer = hipcMakeRequest(message, meta);
    auto *out = static_cast<CmifOutHeader *>(
        cmifGetAlignedDataStart(answer.data_words, message));
    *out = {};
    out->magic = CMIF_OUT_HEADER_MAGIC;
    out->result = result;
    out->token = token;
    *reinterpret_cast<u64 *>(out + 1) = 0;
    // Nothing to wait for: when the answer has left, the time is over.
    const Result rc = svcReplyAndReceive(&index, &session, 0, session, 0);
    return R_SUCCEEDED(rc) || rc == KERNELRESULT(TimedOut);
  }
};
