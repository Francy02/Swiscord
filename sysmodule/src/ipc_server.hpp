#pragma once

#include <common/ipc_structures.hpp>
#include <common/loop_thread.hpp>
#include <mutex>
#include <swiscord/chat_feed.hpp>
#include <swiscord/phone_sign_in.hpp>
#include <swiscord/swiscord_client.hpp>
#include <swiscord/picture_store.hpp>

#include "ipc_port.hpp"

// Answers the app and the panel.
class IPCServer {
 public:
  IPCServer(SwiscordClient &client, std::mutex &client_mutex, ChatService &chat,
            PictureStore &pictures, PhoneSignIn &phone);

 private:
  SwiscordClient &_client;
  std::mutex &_client_mutex;
  ChatService &_chat;
  PictureStore &_pictures;
  PhoneSignIn &_phone;
  IpcPort _port;
  LoopThread<IPCServer *> _thread;

  bool answer(const IpcPort::Call &call);
  // These do not wait for the client, which may be busy with the network.
  bool answerAtOnce(const IpcPort::Call &call, bool &known);
  void openChat(const IPCStruct::ChatTarget &target);
  void savePicture(const IPCStruct::PictureSave &picture);
};
