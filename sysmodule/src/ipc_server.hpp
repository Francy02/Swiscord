#pragma once

#include <common/ipc_structures.hpp>
#include <common/loop_thread.hpp>
#include <mutex>
#include <swiscord/album.hpp>
#include <swiscord/chat_feed.hpp>
#include <swiscord/gif_search.hpp>
#include <swiscord/phone_sign_in.hpp>
#include <swiscord/swiscord_client.hpp>
#include <swiscord/picture_store.hpp>

#include "ipc_port.hpp"
#include "panel_guard.hpp"

// Answers the app and the panel.
class IPCServer {
 public:
  IPCServer(SwiscordClient &client, std::mutex &client_mutex, ChatService &chat,
            PictureStore &pictures, Album &album, GifSearch &gifs,
            PhoneSignIn &phone, PanelGuard::Console console);

 private:
  SwiscordClient &_client;
  std::mutex &_client_mutex;
  ChatService &_chat;
  PictureStore &_pictures;
  Album &_album;
  GifSearch &_gifs;
  PhoneSignIn &_phone;
  PanelGuard _guard;  // used by the thread only
  IpcPort _port;
  LoopThread<IPCServer *> _thread;

  bool answer(const IpcPort::Call &call);
  // These do not wait for the client, which may be busy with the network.
  bool answerAtOnce(const IpcPort::Call &call, bool &known);
  void openChat(const IPCStruct::ChatTarget &target);
  void searchGifs(const IPCStruct::GifQuery &query);
  void savePicture(const IPCStruct::PictureSave &picture);
  void loadPicture(const std::string &key, IPCStruct::PictureData &data);
};
