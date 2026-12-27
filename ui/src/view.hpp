#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "backend.hpp"
#include "canvas.hpp"
#include "qr_code.hpp"

namespace Discord {

struct Input {
  // Pressed in this frame. Directions also repeat while they are held.
  bool up = false, down = false, left = false, right = false;
  bool a = false, b = false, x = false, y = false;
  bool l = false, r = false, plus = false, minus = false;

  bool touching = false;
  float tx = 0, ty = 0;

  // The right stick, from -1 to 1: it moves what is on screen, not the focus.
  float rx = 0, ry = 0;
};

// The whole interface: server bar, channels with the people inside, the call
// and the account panel. Drawn from scratch at every frame.
// Narrow, it is the panel over the game: servers and channels only.
class View {
 public:
  View(Canvas &canvas, Backend &backend, float screen_width = 1280,
       float screen_height = 720)
      : _c(canvas), _backend(backend), width(screen_width),
        height(screen_height) {}

  // time in seconds. Returns false when the app must close.
  bool frame(const Input &input, const Model &model, double time);

  // How many pixels an enlarged picture may have.
  void setLargestPhoto(size_t pixels) { _largest_photo = pixels; }

  // Something moves by itself: draw again even without news.
  bool animating() const { return _animating || _time < _toast_until; }

 private:
  enum class Group : int {
    None,
    Servers,
    Channels,
    Voice,    // buttons above the account
    Account,  // account buttons
    Tiles,
    Call,
    Chat,   // the messages: up and down scroll them
    Write,  // the box under them
    Keys,   // our keyboard: the system one does not open over a game
    Viewer,  // a picture as large as the screen
    Album,  // the screenshots of the console
    Gifs,   // the answer to a search
    Leave,  // the arrow above them, and the box to search
    Popup,
    Card,  // somebody is calling, or "call Marco?"
    Settings,
    Form,
  };

  struct Id {
    Group group = Group::None;
    int64_t key = 0;
    bool operator==(const Id &o) const {
      return group == o.group && key == o.key;
    }
    bool operator!=(const Id &o) const { return !(*this == o); }
  };

  struct Item {
    Id id;
    Rect rect;
    bool visible;  // inside its list
    bool slider;
  };

  struct Scroll {
    Rect view;
    float offset = 0, content = 0;
  };

  Canvas &_c;
  Backend &_backend;
  const float width, height;
  const bool _panel = width < 800;           // over the game
  const float _side = _panel ? width - 72 : 268;  // channel list
  bool _animating = false;
  bool _placed = false;  // the panel chose where to start
  const Model *_m = nullptr;
  Input _in;
  double _time = 0, _last_time = 0;

  // Focus and touch
  std::vector<Item> _items, _next_items;
  std::map<Group, Id> _last_focus;
  std::map<Group, Scroll> _scroll;
  Id _focus{Group::Servers, 0}, _activated;
  bool _slider_left = false, _slider_right = false;
  bool _touching = false, _dragged = false;
  float _touch_x = 0, _touch_y = 0, _last_y = 0;
  Id _touch_id;
  Group _touch_scroll = Group::None;
  bool _show_focus = true;  // hidden while the screen is touched

  // Navigation
  int64_t _server = 0;
  int64_t _channel = 0;  // highlighted, for the preview
  std::set<int64_t> _collapsed;
  bool _settings = false;
  int64_t _popup_user = 0;
  float _popup_volume = 1, _popup_restore = 1;
  Rect _popup_rect;
  Id _popup_return;
  bool _was_muted = false;  // before deafening
  int64_t _seen_call = 0;

  // Private calls. A card in the middle waits for a choice.
  struct Card {
    enum class Kind { None, Incoming, Ask, Send } kind = Kind::None;
    int64_t channel = 0;
  } _card;
  int64_t _ask_call = 0;     // the chat to call, if the answer is yes
  bool _answer = false;  // with −, without going to the button
  int64_t _ring_hidden = 0;  // "not now": it rings, but out of the way
  double _card_at = 0;
  Id _card_return;

  // Text chat
  struct Wrapped {  // one message on several lines
    size_t check = 0;
    std::vector<std::string> lines;
  };
  struct Row {
    const ChatLine *line = nullptr;
    const std::vector<std::string> *words = nullptr;
    bool first = false;  // with picture and name
    std::string day, time;
    std::vector<Rect> pictures;  // from the end of the words
    float y = 0, h = 0;
  };
  int64_t _chat = 0, _chat_server = 0;
  std::string _chat_name, _draft, _sending;
  std::string _draft_seen;  // of these lines
  float _draft_width = -1;
  std::vector<std::string> _draft_lines;
  bool _enter_chat = false, _leave_chat = false;
  bool _typing = false, _shift = false;
  int _page = 0;  // of the keyboard: letters, symbols, other letters
  bool _failed_known = false;
  uint32_t _seen_failed = 0;
  bool _at_bottom = true;
  double _older_asked = 0;
  std::shared_ptr<const std::vector<ChatLine>> _laid;
  int64_t _laid_day = 0;
  std::vector<Row> _rows;
  std::map<int64_t, Wrapped> _wrapped;
  float _rows_height = 0, _chat_height = 0, _words_width = 0;

  // The pictures of the messages: those on screen, the one that is chosen and
  // the one that is enlarged.
  struct Shot {
    int64_t message = 0;
    int index = 0;
    Rect place;
    bool same(const Shot &o) const {
      return message == o.message && index == o.index;
    }
  };
  std::vector<Shot> _shots;
  Shot _picked;
  struct Viewer {
    int64_t message = 0;  // 0 = closed
    int index = 0;
    bool close_up = false, moved = false;
    float x = 0, y = 0;  // how far from the middle
    float from_x = 0;    // where the finger came down
  } _viewer;
  size_t _largest_photo = 2560 * 1440;

  // The screenshots of the console, over the chat.
  bool _album = false, _album_placed = false;
  double _album_asked = 0;
  std::string _to_send;  // the one to send, if the answer is yes

  // The GIFs, over the chat. The keyboard is the one of the messages.
  bool _gifs = false, _gifs_placed = false;
  std::string _gif_words;
  double _hang_up_until = 0;  // the second press counts

  // Values we just changed win over the model for a moment.
  struct Pending {
    double until = 0;
    bool muted = false, deafened = false;
  } _pending_mode;
  struct PendingValue {
    double until = 0;
    float value = 0;
  } _pending_gain, _pending_output, _pending_threshold, _pending_notices,
      _pending_sounds, _pending_chats;
  std::map<int64_t, PendingValue> _pending_volumes;

  std::string _email, _password, _code, _toast;
  QrCode _qr;
  std::string _qr_text;
  double _toast_until = 0;

  // Focus
  void handleInput();
  void navigate(int dx, int dy);
  bool walkChat(int dx, int dy);
  void handleViewer();
  void focusOn(const Id &id, bool scroll = true);
  const Item *item(const Id &id) const;
  bool widget(const Id &id, const Rect &rect, bool slider = false);
  bool focused(const Id &id) const { return _show_focus && _focus == id; }
  void ring(const Id &id, const Rect &rect, float radius);
  bool allowed(Group group) const;
  static void roll(Scroll &list, float by);
  void rollFocus(Group group, float by);
  void beginScroll(Group group, const Rect &view);
  void endScroll(Group group, float content);

  // Pieces
  std::string fit(std::string text, int size, float width,
                  Font font = Font::Regular);
  void centered(const std::string &text, float cx, float y, int size,
                Color color, Font font = Font::Regular);
  float paragraph(const std::string &text, float x, float y, float width,
                  int size, Color color, bool center = false);
  void avatar(const IPCStruct::DiscordUser &user, const Rect &rect);
  bool iconButton(const Id &id, const Rect &rect, Icon icon, Color color,
                  Color background, float radius);
  bool button(const Id &id, const Rect &rect, const std::string &label,
              Color background);
  // Returns true when the value changed.
  bool slider(const Id &id, const Rect &rect, float &value, float min,
              float max, float step, float level = -1);
  void toast(const std::string &text);

  // Screens
  void drawMain();
  void drawServers();
  void drawChannels();
  void drawMember(const IPCStruct::DiscordMember &member, const Rect &row);
  void drawVoicePanel(float bottom);
  void drawAccount();
  void drawContent();
  void drawCall(const Rect &area);
  void drawTile(const IPCStruct::DiscordMember &member, const Rect &tile);
  void drawControls(float cx, float y);
  void drawPreview(const Rect &area);
  void drawPopup();
  void drawCard();
  void drawSendCard();
  void dots(float cx, float y);
  uint32_t calls(int64_t server, int64_t channel) const;  // 0 = any channel
  float badge(float right, float cy, uint32_t count, const Color &around);
  void drawDirect(const IPCStruct::DiscordChannel &entry, float &y);
  void drawText(const IPCStruct::DiscordChannel &entry, float &y);
  void drawChat(const Rect &area);
  void drawMessages(const Rect &view);
  void drawPicture(const ChatLine &line, int index, const Rect &place);
  void drawKind(IPCStruct::PictureKind kind, const Rect &place);
  void drawViewer();
  void drawAlbum();
  void drawScreenshot(const std::string &id, const Rect &place);
  void drawGifs();
  void drawSearch(bool typing);
  void drawWriting(const Rect &box);
  void drawKeyboard(const Rect &area);
  void drawSettings();
  void drawHints(float y);
  void placeFocus();
  void drawSignIn();
  void drawPhone(float cx, float y, float w);
  void drawMessage(const std::string &title, const std::string &text,
                   const std::string &action, const std::function<void()> &run,
                   bool spinner);
  void drawToast();

  // Data
  const IPCStruct::Snapshot &now() const { return _m->now; }
  bool inCall() const;
  bool inCall(int64_t channel) const {
    return inCall() && now().voice.channel.id == channel;
  }
  bool callIn(int64_t channel) const;  // somebody is in that private chat
  bool alone() const;  // in a private call, waiting for the others
  const IPCStruct::DiscordChannel *channel(int64_t id) const;
  void chooseCard();
  // It has just appeared: what is being pressed was meant for something else.
  bool cardTooNew() const {
    return _card.kind == Card::Kind::Incoming && _time - _card_at < 0.6;
  }
  void phone();  // of the chat that is open
  const char *minusName() const;  // what the − button does now, or nullptr
  void minus();
  void enterCall(int64_t channel, bool ring);
  void face(const IPCStruct::DiscordChannel &chat, const Rect &rect);
  bool isSelf(int64_t user) const { return user == now().self.id; }
  const IPCStruct::DiscordServer *server(int64_t id) const;
  std::vector<IPCStruct::DiscordMember> membersOf(int64_t channel) const;
  float volumeOf(const IPCStruct::DiscordMember &member) const;
  bool chats() const;  // the user did not hide them
  bool muted() const;
  bool deafened() const;
  void openServer(int64_t id);
  void openUser(const IPCStruct::DiscordMember &member, const Rect &near);
  void toggleMute();
  void toggleDeafen();
  void toggleLive();
  void openChat(const IPCStruct::DiscordChannel &channel);
  void closeChat();
  const Chat &chatData() const;
  std::vector<Rect> placePictures(const ChatLine &line, float width) const;
  void layMessages(float width);
  const Shot *picked() const;  // while it is on screen
  void view(const Shot &shot);
  void turnPicture(int step);
  void closeViewer();
  std::vector<std::string> wrap(const std::string &text, int size, float width);
  const std::vector<std::string> &draftLines(float width);
  void write();
  void sendDraft();
  void openAlbum();
  void closeAlbum();
  void sendScreenshot();
  void openGifs();
  void closeGifs();
  void writeSearch();
  void searchGifs();
  void sendGif(const std::string &link);
  // What the keyboard writes, and what happens at the end.
  std::string &words() { return _gifs ? _gif_words : _draft; }
  void enterWords();
  void type(const std::string &letter);
  void erase();
};

}  // namespace Discord
