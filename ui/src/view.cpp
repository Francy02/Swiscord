#include "view.hpp"

#include <algorithm>
#include <cmath>
#include <common/language.hpp>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>

namespace Discord {
namespace {
using VoiceState = IPCStruct::VoiceConnectionState;
using LiveState = IPCStruct::GoLiveState;
using ChannelType = IPCStruct::DiscordChannelType;
namespace Flag = IPCStruct::MemberFlag;

// Discord's dark theme.
constexpr Color rail{30, 31, 34};
constexpr Color sidebar{43, 45, 49};
constexpr Color panel{35, 36, 40};
constexpr Color chat{49, 51, 56};
constexpr Color call{0, 0, 0};
constexpr Color floating{17, 18, 20};
constexpr Color hover{53, 55, 60};
constexpr Color selected{64, 66, 73};
constexpr Color divider{31, 32, 35};
constexpr Color white{255, 255, 255};
constexpr Color header{242, 243, 245};
constexpr Color normal{219, 222, 225};
constexpr Color muted_text{148, 155, 164};
constexpr Color accent{255, 56, 54};  // the red of the logo
constexpr Color green{35, 165, 90};
constexpr Color green_text{45, 199, 112};
constexpr Color yellow{240, 178, 50};
constexpr Color red = accent;
constexpr Color dark_red{168, 36, 35};
constexpr Color focus_color{255, 140, 138};

constexpr float rail_width = 72;
constexpr float top_bar = 48, account_height = 60, hints_height = 24;
constexpr float writing_left = 84;  // the words, after pictures and GIFs
constexpr float keyboard_height = 238;

Color faded(Color color, float alpha) {
  color.a = static_cast<uint8_t>(color.a * alpha);
  return color;
}

size_t letter_bytes(unsigned char lead) {
  return lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
}

std::string upper(std::string text) {
  for (size_t i = 0; i < text.size(); ++i) {
    const auto a = static_cast<unsigned char>(text[i]);
    if (a >= 'a' && a <= 'z') text[i] -= 32;
    if (a < 0xC3 || a > 0xD1 || i + 1 >= text.size()) continue;
    auto b = static_cast<unsigned char>(text[++i]);
    if (a == 0xC3 && b >= 0xA0 && b != 0xB7 && b != 0xBF)  // accents
      text[i] = static_cast<char>(b - 0x20);
    if (a == 0xD0 && b >= 0xB0) text[i] = static_cast<char>(b - 0x20);
    if (a == 0xD1 && (b <= 0x8F || b == 0x91)) {  // Russian, second half
      text[i - 1] = '\xD0';
      text[i] = static_cast<char>(b == 0x91 ? 0x81 : b + 0x20);
    }
  }
  return text;
}
// Discord writes the first letter of each word when a server has no icon.
std::string initials(const std::string &name) {
  std::string result;
  bool start = true;
  int count = 0;
  for (size_t i = 0; i < name.size();) {
    const size_t bytes = letter_bytes(static_cast<unsigned char>(name[i]));
    if (name[i] == ' ') {
      start = true;
    } else if (start && count < 3) {
      result += name.substr(i, bytes);
      start = false;
      ++count;
    }
    i += bytes;
  }
  return result;
}

std::string percent(float value) {
  return std::to_string(static_cast<int>(std::lround(value * 100))) + "%";
}

// Colors of the default avatars.
Color user_color(int64_t id) {
  constexpr Color colors[] = {{52, 120, 196}, {116, 127, 141}, {59, 165, 93},
                              {250, 166, 26}, {237, 66, 69},   {235, 69, 159}};
  return colors[static_cast<uint64_t>(id >> 22) % 6];
}

// ---- times of the messages, where the console is

tm local(int64_t seconds) {
  const time_t value = static_cast<time_t>(seconds);
  tm result{};
  localtime_r(&value, &result);
  return result;
}

int64_t day_of(int64_t seconds) {
  const tm t = local(seconds);
  return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

std::string clock_text(int64_t seconds) {
  const tm t = local(seconds);
  return Language::clock(t.tm_hour, t.tm_min);
}

std::string day_name(int64_t day, int64_t now) {
  if (day == day_of(now)) return tr("Today");
  if (day == day_of(now - 86400)) return tr("Yesterday");
  return Language::date(day % 100, day / 100 % 100, day / 10000);
}

std::string day_text(int64_t seconds, int64_t now) {
  return day_name(day_of(seconds), now);
}

// ---- the name of a screenshot: the album it is in and when it was taken,
// where the console was

int64_t shot_part(const std::string &id, size_t from, size_t count) {
  return std::strtoll(id.substr(from, count).c_str(), nullptr, 10);
}
int64_t shot_number(const std::string &id) {
  return shot_part(id, 1, 16) * 2 + shot_part(id, 0, 1);
}
int64_t shot_day(const std::string &id) { return shot_part(id, 1, 8); }
std::string shot_time(const std::string &id) {
  return Language::clock(static_cast<int>(shot_part(id, 9, 2)),
                         static_cast<int>(shot_part(id, 11, 2)));
}

// A number for the canvas, which knows what changed by it.
int64_t gif_number(const std::string &address) {
  uint64_t number = 14695981039346656037u;
  for (const char letter : address)
    number = (number ^ static_cast<unsigned char>(letter)) * 1099511628211u;
  return static_cast<int64_t>(number >> 2 | 1);
}

std::string trimmed(const std::string &text) {
  const size_t first = text.find_first_not_of(" \n");
  if (first == std::string::npos) return "";
  return text.substr(first, text.find_last_not_of(" \n") - first + 1);
}

// ---- which button does what. Those without a name do nothing now.

std::string hints(
    std::initializer_list<std::pair<const char *, const char *>> keys) {
  std::string out;
  for (const auto &key : keys)
    if (key.second)
      out += (out.empty() ? "" : "    ") + std::string(key.first) + " " +
             key.second;
  return out;
}

// Background of a tile in the call.
Color tile_color(int64_t id) {
  constexpr Color colors[] = {{38, 72, 116}, {62, 70, 80},  {36, 92, 62},
                              {122, 88, 36}, {118, 48, 52}, {112, 46, 86}};
  return colors[static_cast<uint64_t>(id >> 22) % 6];
}
}  // namespace

// ---------------------------------------------------------------- focus

bool View::allowed(Group group) const {
  if (_card.channel) return group == Group::Card;
  if (_viewer.message) return group == Group::Viewer;
  if (_album) return group == Group::Album || group == Group::Leave;
  if (_gifs && !_typing) return group == Group::Gifs || group == Group::Leave;
  if (_popup_user) return group == Group::Popup;
  if (_settings) return group == Group::Settings;
  if (_typing) return group == Group::Keys;
  return true;
}

const View::Item *View::item(const Id &id) const {
  for (const auto &entry : _items)
    if (entry.id == id) return &entry;
  return nullptr;
}

bool View::widget(const Id &id, const Rect &rect, bool slider) {
  const auto list = _scroll.find(id.group);
  const bool visible = list == _scroll.end() ||
                       (rect.cy() > list->second.view.y &&
                        rect.cy() < list->second.view.bottom());
  _next_items.push_back({id, rect, visible, slider});
  return _activated == id;
}

void View::ring(const Id &id, const Rect &rect, float radius) {
  if (focused(id)) _c.fill(rect.grow(3), focus_color, radius + 3);
}

void View::focusOn(const Id &id, bool scroll) {
  _focus = id;
  _last_focus[id.group] = id;
  const auto list = _scroll.find(id.group);
  const Item *target = item(id);
  if (!scroll || !target || list == _scroll.end()) return;
  Scroll &s = list->second;
  const float margin = 10;
  if (target->rect.y - margin < s.view.y)
    roll(s, target->rect.y - margin - s.view.y);
  else if (target->rect.bottom() + margin > s.view.bottom())
    roll(s, target->rect.bottom() + margin - s.view.bottom());
}

// Never beyond the ends, not even for one frame: the list would jump there and
// back as long as somebody pushes.
void View::roll(Scroll &list, float by) {
  list.offset = std::clamp(list.offset + by, 0.f,
                           std::max(0.f, list.content - list.view.h));
}

// With the stick the focus follows what is on screen: A must never choose
// something that went out of sight.
void View::rollFocus(Group group, float by) {
  Scroll &s = _scroll[group];
  const float before = s.offset;
  roll(s, by);
  const Item *from = item(_focus);
  if (!from || _focus.group != group || group == Group::Chat) return;
  const Item *best = nullptr;
  const auto far = [from](const Item &entry) {  // in the same column, if it can
    return std::fabs(entry.rect.cy() - from->rect.cy()) +
           std::fabs(entry.rect.cx() - from->rect.cx()) / 100;
  };
  for (const auto &entry : _items) {
    const float y = entry.rect.cy() - (s.offset - before);
    if (entry.id.group != group || y <= s.view.y || y >= s.view.bottom())
      continue;
    if (!best || far(entry) < far(*best)) best = &entry;
  }
  if (best && !(best->id == _focus)) focusOn(best->id, false);
}

void View::navigate(int dx, int dy) {
  const Item *from = item(_focus);
  if (!from || !allowed(_focus.group)) {
    for (const auto &entry : _items)
      if (allowed(entry.id.group) && entry.visible) {
        focusOn(entry.id);
        return;
      }
    return;
  }
  if (_focus.group == Group::Settings) {
    // One after the other: left and right belong to the sliders.
    constexpr int64_t wide[] = {5, 1, 2, 3, 6, 7, 8, 4},
                      narrow[] = {4, 1, 2, 3, 6, 7, 8, 5};
    constexpr int count = std::size(wide);
    const int64_t *order = _panel ? narrow : wide;
    int index = 0;
    for (int i = 0; i < count; ++i)
      if (order[i] == _focus.key) index = i;
    index = std::clamp(index + (dx ? dx : dy), 0, count - 1);
    focusOn({Group::Settings, order[index]});
    return;
  }
  const Rect a = from->rect;
  const Item *best = nullptr;
  // Stay in the same block when it goes on in that direction.
  for (const bool same : {true, false}) {
    float best_score = 1e9f;
    for (const auto &entry : _items) {
      if (entry.id == _focus || !allowed(entry.id.group)) continue;
      if ((entry.id.group == _focus.group) != same) continue;
      if (!same && !entry.visible) continue;
      const Rect &b = entry.rect;
      const float ahead = dx ? (b.cx() - a.cx()) * dx : (b.cy() - a.cy()) * dy;
      if (ahead < 4) continue;
      // Distance between the edges, and how far aside it is.
      const float gap =
          dx > 0 ? b.x - a.right() : dx < 0 ? a.x - b.right()
                                   : dy > 0 ? b.y - a.bottom() : a.y - b.bottom();
      const float aside =
          dx ? std::max({0.f, b.y - a.bottom(), a.y - b.bottom()})
             : std::max({0.f, b.x - a.right(), a.x - b.right()});
      const float center =
          dx ? std::fabs(b.cy() - a.cy()) : std::fabs(b.cx() - a.cx());
      if (dx && same && aside > 0) continue;
      const float score = std::max(gap, 0.f) + aside * 3 + center * 0.1f;
      if (score < best_score) {
        best_score = score;
        best = &entry;
      }
    }
    if (best) break;
  }
  if (!best) return;
  Id target = best->id;
  // Going sideways into a list returns to where we were.
  if (dx && target.group != _focus.group &&
      (target.group == Group::Servers || target.group == Group::Channels)) {
    const auto last = _last_focus.find(target.group);
    const Item *old = last == _last_focus.end() ? nullptr : item(last->second);
    if (old && old->visible) target = last->second;
  }
  focusOn(target);
}

void View::handleInput() {
  _activated = {};
  _slider_left = _slider_right = false;

  const bool pressed = _in.up || _in.down || _in.left || _in.right || _in.a ||
                       _in.x || _in.l || _in.r;
  if (pressed) _show_focus = true;

  const Item *current = item(_focus);
  const bool on_slider = current && current->slider;
  if (_viewer.message && allowed(Group::Viewer)) {
    handleViewer();
    return;
  }
  bool up = _in.up, down = _in.down, left = _in.left, right = _in.right;
  const float elapsed =
      static_cast<float>(std::clamp(_time - _last_time, 0., 0.05));
  const Group over = _album ? Group::Album : _gifs ? Group::Gifs : Group::None;
  if (over != Group::None && allowed(over) && (_in.l || _in.r))
    rollFocus(over, _scroll[over].view.h * (_in.r ? 0.85f : -0.85f));
  const auto messages = _scroll.find(Group::Chat);
  if (_chat && allowed(Group::Chat) && messages != _scroll.end()) {
    Scroll &s = messages->second;
    const bool writing = _focus.group == Group::Write;
    if (writing && _focus.key != 4 && up && item({Group::Chat, 1})) {
      focusOn({Group::Chat, 1}, false);
      _picked = {};
    }
    // Nothing is under the box: the focus must not run to the buttons aside.
    // From the top of the screen it goes to the words.
    if (writing && down) {
      if (_focus.key == 3 || _focus.key == 4) focusOn({Group::Write, 1}, false);
      down = false;
    }
    // Pictures and GIFs are inside the box: one after the other.
    if (writing && ((left && _focus.key == 1) || (right && _focus.key == 5))) {
      focusOn({Group::Write, 6}, false);
      left = right = false;
    }
    if (_focus.group == Group::Chat) {
      if (up) walkChat(0, -1);
      if (down) walkChat(0, 1);
      if (left && walkChat(-1, 0)) left = false;
      if (right && walkChat(1, 0)) right = false;
      up = down = false;
    }
    // In the app L and R change server, unless we are reading.
    if (_panel || writing || _focus.group == Group::Chat) {
      if (_in.l) s.offset -= s.view.h * 0.8f;
      if (_in.r) s.offset += s.view.h * 0.8f;
      _in.l = _in.r = false;
    }
  }
  if (up) navigate(0, -1);
  // From the GIFs to the box, not to the arrow beside it.
  if (up && _gifs && _focus == Id{Group::Leave, 1})
    focusOn({Group::Leave, 2});
  if (down) navigate(0, 1);
  if (on_slider) {
    _slider_left = left;
    _slider_right = right;
  } else {
    if (left) navigate(-1, 0);
    if (right) navigate(1, 0);
  }
  // Slowly to read, all the way for a long conversation.
  if (_in.ry != 0) {
    const Group group = over != Group::None ? over
                        : _chat && (_panel || _focus.group == Group::Chat ||
                                  _focus.group == Group::Write)
                            ? Group::Chat
                            : _focus.group;
    const auto list = _scroll.find(group);
    if (list != _scroll.end() && allowed(group))
      rollFocus(group, _in.ry * (300 + 2700 * std::fabs(_in.ry)) * elapsed);
  }
  if (_in.a && item(_focus) && allowed(_focus.group)) _activated = _focus;

  // Touch: a tap activates, a drag moves the list under the finger.
  if (_in.touching) {
    _show_focus = false;
    if (!_touching) {
      _dragged = false;
      _touch_x = _in.tx;
      _touch_y = _last_y = _in.ty;
      _touch_id = {};
      _touch_scroll = Group::None;
      for (const auto &entry : _items)
        if (entry.visible && allowed(entry.id.group) && !cardTooNew() &&
            entry.rect.has(_in.tx, _in.ty))
          _touch_id = entry.id;
      for (const auto &list : _scroll)
        if (allowed(list.first) && list.second.view.has(_in.tx, _in.ty))
          _touch_scroll = list.first;
    }
    const Item *touched = item(_touch_id);
    if (std::fabs(_in.ty - _touch_y) > 12 && !(touched && touched->slider))
      _dragged = true;
    if (_dragged && _touch_scroll != Group::None)
      roll(_scroll[_touch_scroll], _last_y - _in.ty);
    _last_y = _in.ty;
    if (touched && touched->slider) focusOn(_touch_id, false);
  } else if (_touching && !_dragged) {
    if (_touch_id.group != Group::None) {
      const Item *touched = item(_touch_id);
      if (touched && !touched->slider && allowed(_touch_id.group)) {
        focusOn(_touch_id, false);
        _activated = _touch_id;
      }
    } else if (!_card.channel && _popup_user &&
               !_popup_rect.has(_touch_x, _touch_y)) {
      _popup_user = 0;
    }
  }
  _touching = _in.touching;
}

// The one that is chosen, if it did not go out of sight.
const View::Shot *View::picked() const {
  for (const Shot &shot : _shots)
    if (shot.same(_picked)) return &shot;
  return nullptr;
}

// In the messages up and down go from picture to picture, and scroll where
// there are none. After the last message comes the box to write.
// Returns false when it did nothing.
bool View::walkChat(int dx, int dy) {
  Scroll &s = _scroll[Group::Chat];
  const Shot *now = picked();
  const Shot *next = nullptr;
  float best = 0, best_side = 0;
  for (const Shot &shot : _shots) {
    const Rect &at = shot.place;
    const float seen =
        std::min(at.bottom(), s.view.bottom()) - std::max(at.y, s.view.y);
    if (seen < std::min(at.h, s.view.h) / 2) continue;
    float far = 0, side = 0;
    if (dx) {  // the others beside it
      if (!now || at.bottom() <= now->place.y || at.y >= now->place.bottom())
        continue;
      far = (at.cx() - now->place.cx()) * dx;
      if (far <= 1) continue;
    } else {
      if (now && (dy > 0 ? at.y < now->place.bottom()
                         : at.bottom() > now->place.y))
        continue;
      far = at.y * dy;
      side = std::fabs(at.x - (now ? now->place.x : 0));
    }
    if (next && (far > best + 1 || (far > best - 1 && side >= best_side)))
      continue;
    next = &shot;
    best = far;
    best_side = side;
  }
  if (next) {
    _picked = *next;
    constexpr float margin = 12;
    const Rect &at = next->place;
    if (at.y - margin < s.view.y)
      s.offset -= s.view.y - (at.y - margin);
    else if (at.bottom() + margin > s.view.bottom())
      s.offset += at.bottom() + margin - s.view.bottom();
    return true;
  }
  if (dx) return false;
  if (dy > 0 && s.offset >= s.content - s.view.h - 2) {
    _picked = {};
    focusOn({Group::Write, 1}, false);
  } else {
    s.offset += 90.f * dy;
  }
  return true;
}

void View::beginScroll(Group group, const Rect &view) {
  _scroll[group].view = view;
  _c.clip(&view);
}

void View::endScroll(Group group, float content) {
  Scroll &s = _scroll[group];
  s.content = content;
  s.offset = std::clamp(s.offset, 0.f, std::max(0.f, content - s.view.h));
  if (content > s.view.h) {
    const float bar = std::max(30.f, s.view.h * s.view.h / content);
    const float y =
        s.view.y + (s.view.h - bar) * s.offset / (content - s.view.h);
    if (s.view.w > 100)
      _c.fill({s.view.right() - 5, y, 4, bar}, {26, 27, 30}, 2);
  }
  _c.clip(nullptr);
}

// ---------------------------------------------------------------- pieces

std::string View::fit(std::string text, int size, float width, Font font) {
  if (_c.measure(text, size, font) <= width) return text;
  while (!text.empty()) {
    while (!text.empty()) {
      const auto last = static_cast<unsigned char>(text.back());
      text.pop_back();
      if ((last & 0xC0) != 0x80) break;
    }
    if (_c.measure(text + "...", size, font) <= width) break;
  }
  return text + "...";
}

void View::centered(const std::string &text, float cx, float y, int size,
                    Color color, Font font) {
  _c.text(cx - _c.measure(text, size, font) / 2, y, text, size, color, font);
}

float View::paragraph(const std::string &text, float x, float y, float width,
                      int size, Color color, bool center) {
  if (text.empty()) return y;
  for (const std::string &line : wrap(text, size, width)) {
    if (center)
      centered(line, x + width / 2, y, size, color);
    else
      _c.text(x, y, line, size, color);
    y += size * 1.4f;
  }
  return y;
}

void View::avatar(const IPCStruct::DiscordUser &user, const Rect &rect) {
  if (user.avatar[0] &&
      _c.picture({Picture::Kind::User, user.id, user.avatar}, rect, rect.w / 2))
    return;
  _c.fill(rect, user_color(user.id), rect.w / 2);
  const Rect mark = rect.grow(-rect.w * 0.2f);
  _c.icon(Icon::Logo, mark, white);
}

bool View::iconButton(const Id &id, const Rect &rect, Icon icon, Color color,
                      Color background, float radius) {
  ring(id, rect, radius);
  if (focused(id) && background.a == 0) background = selected;
  if (background.a) _c.fill(rect, background, radius);
  const float size = std::round(std::min(rect.w, rect.h) * 0.56f);
  _c.icon(icon, {rect.cx() - size / 2, rect.cy() - size / 2, size, size},
          color);
  return widget(id, rect);
}

bool View::button(const Id &id, const Rect &rect, const std::string &label,
                  Color background) {
  ring(id, rect, 4);
  _c.fill(rect, background, 4);
  centered(label, rect.cx(), rect.cy() - 10, 16, white, Font::Bold);
  return widget(id, rect);
}

bool View::slider(const Id &id, const Rect &rect, float &value, float min,
                  float max, float step, float level) {
  const float before = value;
  widget(id, rect.grow(10), true);
  if (_focus == id) {
    if (_slider_left) value -= step;
    if (_slider_right) value += step;
  }
  if (_touching && _touch_id == id)
    value = min + (_in.tx - rect.x) / rect.w * (max - min);
  value = std::clamp(min + std::round((value - min) / step) * step, min, max);

  const float x = rect.x + (value - min) / (max - min) * rect.w;
  const float y = rect.cy();
  _c.fill({rect.x, y - 4, rect.w, 8}, {78, 80, 88}, 4);
  if (level >= 0) {
    // Microphone: what goes over the threshold is transmitted.
    const float end = rect.x + std::clamp(level, 0.f, 1.f) * rect.w;
    if (end - rect.x > 8)
      _c.fill({rect.x, y - 4, end - rect.x, 8}, end > x ? green : yellow, 4);
  } else if (x - rect.x > 8) {
    _c.fill({rect.x, y - 4, x - rect.x, 8}, accent, 4);
  }
  const Rect knob{x - 5, y - 12, 10, 24};
  ring(id, knob, 3);
  _c.fill(knob, white, 3);
  return std::fabs(value - before) > step / 100;
}

void View::toast(const std::string &text) {
  _toast = text;
  _toast_until = _time + 3.5;
}

void View::drawToast() {
  if (_time >= _toast_until) return;
  const float left = _panel ? rail_width : rail_width + _side;
  // In the panel a long one takes more lines.
  const auto lines = wrap(_toast, 16, width - left - 56);
  float w = 0;
  for (const auto &line : lines) w = std::max(w, _c.measure(line, 16));
  w += 40;
  const Rect box{left + (width - left - w) / 2, 64, w, 24 + 20.f * lines.size()};
  _c.fill(box, floating, 8);
  for (size_t i = 0; i < lines.size(); ++i)
    _c.text(box.x + 20, box.y + 12 + 20 * i, lines[i], 16, normal);
}

// ---------------------------------------------------------------- data

bool View::inCall() const {
  const auto state = now().voice.state;
  return state == VoiceState::Connected || state == VoiceState::Connecting ||
         state == VoiceState::Reconnecting;
}

bool View::callIn(int64_t channel) const {
  const auto &calls = now().calls;
  const size_t size = std::min(calls.size, std::size(calls.items));
  return channel && std::count(calls.items, calls.items + size, channel) > 0;
}

bool View::alone() const {
  const auto &voice = now().voice;
  if (voice.state != VoiceState::Connected ||
      voice.channel.serverId != IPCStruct::direct_messages)
    return false;
  const auto &all = now().members;
  for (size_t i = 0; i < std::min(all.size, std::size(all.items)); ++i)
    if (all.items[i].channelId == voice.channel.id &&
        !isSelf(all.items[i].user.id) &&
        !(all.items[i].flags & Flag::Ringing))
      return false;
  return true;
}

const IPCStruct::DiscordChannel *View::channel(int64_t id) const {
  for (const auto &entry : _m->channels)
    if (entry.id == id) return &entry;
  return nullptr;
}

const IPCStruct::DiscordServer *View::server(int64_t id) const {
  for (const auto &entry : _m->servers)
    if (entry.id == id) return &entry;
  return nullptr;
}

std::vector<IPCStruct::DiscordMember> View::membersOf(int64_t channel) const {
  std::vector<IPCStruct::DiscordMember> list;
  const auto &all = now().members;
  for (size_t i = 0; i < std::min(all.size, std::size(all.items)); ++i)
    if (channel && all.items[i].channelId == channel)
      list.push_back(all.items[i]);
  std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
    if ((a.flags ^ b.flags) & Flag::Ringing) return !(a.flags & Flag::Ringing);
    const std::string x = upper(a.user.name), y = upper(b.user.name);
    return x != y ? x < y : a.user.id < b.user.id;
  });
  for (auto &member : list) {
    if (!isSelf(member.user.id)) continue;
    member.flags &= ~(Flag::Muted | Flag::Deafened | Flag::Streaming);
    if (muted()) member.flags = (member.flags | Flag::Muted) & ~Flag::Speaking;
    if (deafened()) member.flags |= Flag::Deafened;
    if (now().live.state == LiveState::Live) member.flags |= Flag::Streaming;
  }
  return list;
}

float View::volumeOf(const IPCStruct::DiscordMember &member) const {
  const auto it = _pending_volumes.find(member.user.id);
  return it != _pending_volumes.end() && it->second.until > _time
             ? it->second.value
             : member.volume;
}

bool View::chats() const {
  return _pending_chats.until > _time ? _pending_chats.value > 0.5f
                                      : now().options.chats;
}

bool View::muted() const {
  return _pending_mode.until > _time ? _pending_mode.muted : now().mode.muted;
}

bool View::deafened() const {
  return _pending_mode.until > _time ? _pending_mode.deafened
                                     : now().mode.deafened;
}

void View::openServer(int64_t id) {
  if (id == _server) return;
  _server = id;
  _channel = 0;
  _scroll[Group::Channels].offset = 0;
  _last_focus.erase(Group::Channels);
  _backend.selectServer(id);
}

void View::openChat(const IPCStruct::DiscordChannel &channel) {
  if (_chat != channel.id) {
    closeChat();
    _chat = channel.id;
    _chat_server = channel.serverId;
    _chat_name = channel.name;
    _backend.openChat(channel.serverId, channel.id);
  }
  _enter_chat = true;
}

void View::closeChat() {
  if (!_chat) return;
  _backend.openChat(0, 0);
  _chat = 0;
  _typing = _enter_chat = _leave_chat = false;
  _draft.clear();
  _sending.clear();
  _failed_known = false;
  _at_bottom = true;
  _laid.reset();
  _rows.clear();
  _wrapped.clear();
  _shots.clear();
  _picked = {};
  _viewer = {};
  if (_album) closeAlbum();
  if (_gifs) closeGifs();
  // Its place belongs to something else now.
  _scroll.erase(Group::Chat);
}

void View::openUser(const IPCStruct::DiscordMember &member, const Rect &near) {
  if (isSelf(member.user.id)) {
    toast(tr("Those who listen to you set your volume"));
    return;
  }
  _popup_user = member.user.id;
  _popup_volume = volumeOf(member);
  if (_popup_volume > 0) _popup_restore = _popup_volume;
  const float w = 320, h = 226;
  float x = near.right() + 12;
  if (x + w > width - 12) x = std::max(12.f, near.cx() - w / 2);
  float y = near.y;
  if (_panel) {  // no room beside it: under the person, or above
    y = near.bottom() + 8;
    if (y + h > height - 12) y = near.y - h - 8;
  }
  _popup_rect = {x, std::clamp(y, 12.f, height - h - 12), w, h};
  _popup_return = _focus;
  _focus = {Group::Popup, 1};
}

void View::toggleMute() {
  // Like Discord: speaking again while deafened also gives the sound back.
  const bool on = !(muted() || deafened());
  _pending_mode = {_time + 1.5, on, false};
  _was_muted = on;
  _backend.setVoiceMode(on, false);
}

void View::toggleDeafen() {
  const bool on = !deafened();
  if (on) _was_muted = muted();
  const bool mute = on || _was_muted;
  _pending_mode = {_time + 1.5, mute, on};
  _backend.setVoiceMode(mute, on);
}

void View::toggleLive() {
  const auto state = now().live.state;
  if (state == LiveState::Off || state == LiveState::Failed) {
    if (now().voice.state != VoiceState::Connected) {
      toast(tr("Join a voice channel first"));
      return;
    }
    _backend.setLive(true);
    toast(_panel ? tr("Starting the stream of the game...")
                 : tr("Starting the stream: go back to the game to show it"));
  } else {
    _backend.setLive(false);
  }
}

// ---------------------------------------------------------------- servers

void View::drawServers() {
  _c.fill({0, 0, rail_width, height}, rail);
  beginScroll(Group::Servers, {0, 0, rail_width, height});
  const float offset = _scroll[Group::Servers].offset;
  float y = 12 - offset;
  {  // private chats, where Discord has them
    constexpr int64_t direct = IPCStruct::direct_messages;
    const Id id{Group::Servers, direct};
    const Rect box{12, y, 48, 48};
    const bool open = _server == direct, hot = focused(id);
    if (widget(id, box)) openServer(direct);
    const float radius = open || hot ? 16 : 24;
    const float pill = open ? 40 : hot ? 20 : 0;
    if (pill > 0) _c.fill({-4, y + 24 - pill / 2, 8, pill}, white, 4);
    ring(id, box, radius);
    _c.fill(box, open || hot ? accent : chat, radius);
    _c.icon(Icon::Logo, box.grow(-10), open || hot ? white : normal);
    if (inCall() && now().voice.channel.serverId == direct) {
      const Rect mark{box.right() - 17, box.y - 4, 22, 22};
      _c.fill(mark, rail, 11);
      _c.fill(mark.grow(-3), green, 8);
      _c.icon(Icon::Phone, mark.grow(-5), white);
    }
    badge(box.right() + 4, box.bottom() - 6, calls(direct, 0), rail);
    _c.fill({box.x + 8, y + 55, 32, 2}, selected, 1);
    y += 64;
  }
  for (const auto &entry : _m->servers) {
    const Id id{Group::Servers, entry.id};
    const Rect box{12, y, 48, 48};
    const bool open = entry.id == _server;
    const bool hot = focused(id);
    if (widget(id, box)) {
      openServer(entry.id);
    }
    if (box.bottom() > 0 && box.y < height) {
      const float radius = open || hot ? 16 : 24;
      const float pill = open ? 40 : hot ? 20 : 0;
      if (pill > 0) _c.fill({-4, y + 24 - pill / 2, 8, pill}, white, 4);
      ring(id, box, radius);
      if (!entry.icon[0] ||
          !_c.picture({Picture::Kind::Server, entry.id, entry.icon}, box,
                      radius)) {
        _c.fill(box, open || hot ? accent : chat, radius);
        const std::string text = initials(entry.name);
        centered(text, box.cx(), box.cy() - 11, 17,
                 open || hot ? white : normal);
      }
      if (inCall() && now().voice.channel.serverId == entry.id) {
        const Rect badge{box.right() - 17, box.y - 4, 22, 22};
        _c.fill(badge, rail, 11);
        _c.fill(badge.grow(-3), green, 8);
        _c.icon(Icon::Speaker, badge.grow(-5), white);
      }
      badge(box.right() + 4, box.bottom() - 6, calls(entry.id, 0), rail);
    }
    y += 56;
  }
  endScroll(Group::Servers, y + offset + 4);
}

// ---------------------------------------------------------------- channels

void View::drawMember(const IPCStruct::DiscordMember &member, const Rect &row) {
  const Id id{Group::Channels, -member.user.id};
  if (widget(id, row)) openUser(member, row);
  if (_in.x && _focus == id && !_popup_user) openUser(member, row);
  ring(id, row, 4);
  if (focused(id)) _c.fill(row, hover, 4);

  const bool speaking = member.flags & Flag::Speaking;
  const Rect face{row.x + 6, row.cy() - 13, 26, 26};
  if (speaking) {
    _c.fill(face.grow(3), green, 16);
    _c.fill(face.grow(1), focused(id) ? hover : sidebar, 14);
  }
  avatar(member.user, face);
  const bool ringing = member.flags & Flag::Ringing;
  if (ringing) _c.fill(face, faded(focused(id) ? hover : sidebar, 0.6f), 13);

  float right = row.right() - 6;
  const auto badge = [&](Icon icon, Color color) {
    right -= 20;
    _c.icon(icon, {right, row.cy() - 9, 18, 18}, color);
  };
  if (member.flags & Flag::Streaming) {
    right -= 46;
    _c.fill({right, row.cy() - 9, 44, 18}, red, 9);
    centered("LIVE", right + 22, row.cy() - 8, 12, white, Font::Bold);
  }
  if (ringing) badge(Icon::Phone, muted_text);
  if (member.flags & Flag::Deafened) badge(Icon::HeadsetOff, muted_text);
  if (member.flags & Flag::Muted) badge(Icon::MicOff, muted_text);
  if (!isSelf(member.user.id) && volumeOf(member) <= 0)
    badge(Icon::SpeakerOff, red);
  _c.text(face.right() + 8, row.cy() - 10,
          fit(member.user.name, 15, right - face.right() - 14), 15,
          speaking || focused(id) ? header : muted_text);
}

void View::drawChannels() {
  _c.fill({rail_width, 0, _side, height}, sidebar);
  const auto *current = server(_server);
  const float x = rail_width;
  _c.text(x + 16, 13,
          fit(current ? current->name
              : _server == IPCStruct::direct_messages ? tr("Direct messages")
                                                      : "Swiscord",
              17, _side - 32,
              Font::Bold),
          17, header, Font::Bold);
  _c.fill({x, top_bar - 1, _side, 1}, divider);

  const bool panel_open =
      inCall() || now().voice.state == VoiceState::Failed;
  const float bottom = height - account_height - (panel_open ? 104 : 0) -
                       (_panel ? hints_height : 0);

  beginScroll(Group::Channels, {x, top_bar, _side, bottom - top_bar});
  const float offset = _scroll[Group::Channels].offset;
  float y = top_bar + 8 - offset;
  const bool ready = _m->channels_loaded && _m->server == _server;
  const bool all = chats();
  const auto visible = [all](const IPCStruct::DiscordChannel &channel) {
    return all || channel.type == ChannelType::SERVER_VOICE ||
           channel.type == ChannelType::DM ||
           channel.type == ChannelType::GROUP_DM;
  };
  if (_server && !ready) {
    _animating = true;
    for (int i = 0; i < 5; ++i) {
      const float shine = 0.5f + 0.3f * std::sin(_time * 4 - i);
      _c.fill({x + 16, y + 10, 20, 20}, faded(selected, shine), 10);
      _c.fill({x + 46, y + 12, 170.f - i % 3 * 34, 16}, faded(selected, shine),
              8);
      y += 40;
    }
  } else if (_server) {
    bool hidden = false;
    size_t shown = 0;
    for (size_t i = 0; i < _m->channels.size(); ++i) {
      const auto &entry = _m->channels[i];
      const Id id{Group::Channels, entry.id};
      if (entry.type == ChannelType::SERVER_CATEGORY) {
        hidden = false;
        bool empty = true;
        for (size_t next = i + 1;
             empty && next < _m->channels.size() &&
             _m->channels[next].type != ChannelType::SERVER_CATEGORY;
             ++next)
          empty = !visible(_m->channels[next]);
        if (empty) continue;
        const Rect row{x + 4, y + 10, _side - 14, 24};
        if (widget(id, row) && !_collapsed.erase(entry.id))
          _collapsed.insert(entry.id);
        hidden = _collapsed.count(entry.id) != 0;
        ring(id, row, 4);
        if (focused(id)) _c.fill(row, sidebar, 4);
        const Color color = focused(id) ? normal : muted_text;
        _c.icon(hidden ? Icon::ChevronRight : Icon::ChevronDown,
                {row.x + 1, row.y + 6, 12, 12}, color);
        _c.text(row.x + 17, row.y + 4,
                fit(upper(entry.name), 13, row.w - 24, Font::Bold), 13, color,
                Font::Bold);
        y += 38;
        continue;
      }
      if (!visible(entry)) continue;
      ++shown;
      if (entry.type == ChannelType::DM || entry.type == ChannelType::GROUP_DM) {
        drawDirect(entry, y);
        continue;
      }
      if (entry.type != ChannelType::SERVER_VOICE) {
        if (!hidden || _chat == entry.id || calls(0, entry.id))
          drawText(entry, y);
        continue;
      }
      const bool ours = inCall() && now().voice.channel.id == entry.id;
      const auto members = membersOf(entry.id);
      if (hidden && !ours) continue;

      const Rect row{x + 8, y, _side - 20, 36};
      if (widget(id, row)) {
        _channel = entry.id;
        closeChat();  // the call goes in its place
        if (!ours) _backend.join(entry.serverId, entry.id);
      }
      if (_focus == id) _channel = entry.id;
      ring(id, row, 4);
      if (ours || focused(id)) _c.fill(row, ours ? selected : hover, 4);
      const Color color = ours || focused(id) ? header : muted_text;
      _c.icon(Icon::Speaker, {row.x + 8, row.cy() - 10, 20, 20}, muted_text);
      const std::string count =
          members.empty() ? "" : std::to_string(members.size());
      _c.text(row.x + 36, row.cy() - 11, fit(entry.name, 17, row.w - 76), 17,
              color);
      if (!count.empty())
        _c.text(row.right() - 10 - _c.measure(count, 13), row.cy() - 8, count,
                13, muted_text);
      y += 38;
      for (const auto &member : members) {
        drawMember(member, {x + 36, y, _side - 48, 34});
        y += 36;
      }
      if (!members.empty()) y += 6;
    }
    if (shown == 0)
      y = paragraph(_server == IPCStruct::direct_messages
                        ? tr("You have no direct messages yet.")
                    : all ? tr("There are no channels here.")
                          : tr("There are no voice channels here."), x + 16, y + 8,
                    _side - 32, 15, muted_text);
  }
  endScroll(Group::Channels, y + offset - top_bar + 8);

  if (_panel) drawHints(bottom);
  if (panel_open) drawVoicePanel(height - account_height);
  drawAccount();
}

uint32_t View::calls(int64_t server, int64_t channel) const {
  uint32_t count = 0;
  const auto &badges = now().badges;
  for (size_t i = 0; i < std::min<size_t>(badges.size, std::size(badges.items));
       ++i) {
    const auto &item = badges.items[i];
    // What is on screen is being read.
    if (item.channelId != _chat &&
        (channel ? item.channelId == channel : item.serverId == server))
      count += item.count;
  }
  return count;
}

// The red number. Returns the space it takes.
float View::badge(float right, float cy, uint32_t count, const Color &around) {
  if (!count) return 0;
  const std::string text = count > 99 ? "99+" : std::to_string(count);
  const float w = std::max(18.f, _c.measure(text, 12, Font::Bold) + 10);
  const Rect box{right - w, cy - 9, w, 18};
  _c.fill(box.grow(3), around, 12);
  _c.fill(box, red, 9);
  centered(text, box.cx(), cy - 8, 12, white, Font::Bold);
  return w + 8;
}

void View::drawText(const IPCStruct::DiscordChannel &entry, float &y) {
  const Id id{Group::Channels, entry.id};
  const Rect row{rail_width + 8, y, _side - 20, 36};
  if (widget(id, row)) openChat(entry);
  ring(id, row, 4);
  const bool open = _chat == entry.id;
  if (open || focused(id)) _c.fill(row, open ? selected : hover, 4);
  _c.icon(Icon::Hash, {row.x + 8, row.cy() - 10, 20, 20}, muted_text);
  const uint32_t count = calls(0, entry.id);
  const float space =
      badge(row.right() - 8, row.cy(), count,
            open ? selected : focused(id) ? hover : sidebar);
  _c.text(row.x + 36, row.cy() - 11, fit(entry.name, 17, row.w - 46 - space), 17,
          open || focused(id) || count ? header : muted_text);
  y += 38;
}

void View::drawDirect(const IPCStruct::DiscordChannel &entry, float &y) {
  const Id id{Group::Channels, entry.id};
  const Rect row{rail_width + 8, y, _side - 20, 44};
  if (widget(id, row)) openChat(entry);
  ring(id, row, 4);
  const bool open = _chat == entry.id;
  if (open || focused(id)) _c.fill(row, open ? selected : hover, 4);
  const Rect picture{row.x + 8, row.cy() - 16, 32, 32};
  face(entry, picture);
  const uint32_t count = calls(0, entry.id);
  float space =
      badge(row.right() - 8, row.cy(), count,
            open ? selected : focused(id) ? hover : sidebar);
  const bool calling = inCall(entry.id) || callIn(entry.id);
  if (calling) {
    _c.icon(Icon::Phone, {row.right() - 26 - space, row.cy() - 9, 18, 18},
            green_text);
    space += 24;
  }
  _c.text(picture.right() + 12, row.cy() - 11,
          fit(entry.name, 17, row.right() - picture.right() - 24 - space), 17,
          open || focused(id) || count || calling ? header : muted_text);
  y += 46;
  if (!calling) return;
  for (const auto &member : membersOf(entry.id)) {
    drawMember(member, {rail_width + 36, y, _side - 48, 34});
    y += 36;
  }
  y += 6;
}

// The picture of a private chat.
void View::face(const IPCStruct::DiscordChannel &chat, const Rect &rect) {
  if (chat.type == ChannelType::DM) {
    IPCStruct::DiscordUser user{};
    user.id = chat.userId;
    std::memcpy(user.avatar, chat.icon, sizeof(user.avatar));
    avatar(user, rect);
  } else if (!chat.icon[0] ||
             !_c.picture({Picture::Kind::Group, chat.id, chat.icon}, rect,
                         rect.w / 2)) {
    const int size = static_cast<int>(rect.w * 0.4f);
    _c.fill(rect, green, rect.w / 2);
    centered(initials(chat.name), rect.cx(), rect.cy() - size * 0.7f, size,
             white, Font::Bold);
  }
}

void View::drawHints(float y) {
  _c.fill({rail_width, y, _side, hints_height}, sidebar);
  const Id &id = _focus;
  const bool person = id.group == Group::Channels && id.key < 0;
  const char *action = person ? tr("Volume") : tr("Select");
  if (id.group == Group::Channels && !person)
    for (const auto &entry : _m->channels)
      if (entry.id == id.key)
        action = entry.type == ChannelType::SERVER_VOICE      ? tr("Join")
                 : entry.type == ChannelType::SERVER_CATEGORY ? tr("Open/close")
                                                              : tr("Read");
  // The most useful ones, as long as there is room.
  const char *minus = minusName();
  std::string text = hints({{"A", action}, {"B", tr("Close")}});
  for (const auto &more :
       {hints({{"A", action}, {"−", minus}, {"B", tr("Close")}}),
        hints({{"A", action}, {"−", minus}, {"L/R", tr("Servers")},
               {"B", tr("Close")}}),
        hints({{"A", action}, {"−", minus}, {"Y", tr("Microphone")},
               {"L/R", tr("Servers")}, {"B", tr("Close")}})})
    if (_c.measure(more, 13) <= _side - 12) text = more;
  centered(text, rail_width + _side / 2, y + 3, 13, muted_text);
}

// The panel is opened in the middle of a game, to do one thing quickly: start
// from the channel we are in, not from the server bar.
void View::placeFocus() {
  if (_placed || !_panel || !_m->channels_loaded || _m->server != _server)
    return;
  _placed = true;
  int64_t target = 0;
  for (const auto &entry : _m->channels) {
    if (entry.type != ChannelType::SERVER_VOICE && !inCall(entry.id)) continue;
    if (!target || inCall(entry.id))
      target = entry.id;
  }
  if (!target && (chats() || _server == IPCStruct::direct_messages) &&
      !_m->channels.empty())
    target = _m->channels.front().id;
  if (target) focusOn({Group::Channels, target});
}

void View::drawVoicePanel(float bottom) {
  const Rect area{rail_width, bottom - 104, _side, 104};
  _c.fill(area, panel);
  _c.fill({area.x, area.y, area.w, 1}, divider);
  const auto &voice = now().voice;
  Color color = green_text;
  std::string title = tr("Voice connected");
  if (voice.state == VoiceState::Connecting) {
    color = yellow;
    title = std::string(tr("Connecting")) + "...";
  } else if (voice.state == VoiceState::Reconnecting) {
    color = yellow;
    title = std::string(tr("Reconnecting")) + "...";
  } else if (voice.state == VoiceState::Failed) {
    color = red;
    title = voice.channel.serverId == IPCStruct::direct_messages
                ? tr("Private call")
                : tr("Voice disconnected");
  }
  _c.icon(Icon::Signal, {area.x + 12, area.y + 9, 18, 18}, color);
  _c.text(area.x + 36, area.y + 9, title, 16, color, Font::Bold);
  const auto *where = server(voice.channel.serverId);
  std::string place = voice.channel.name;
  if (where) place += std::string(" / ") + where->name;
  Color place_color = muted_text;
  if (_panel) {  // the messages that the app shows in the middle
    if (voice.state != VoiceState::Connected) {
      if (voice.detail[0]) place = voice.detail;
    } else if (now().live.state == LiveState::Failed) {
      place = now().live.detail;
      place_color = {255, 150, 152};
    } else if (now().live.state == LiveState::Live) {
      place = Language::fill(tr("Live - %1"), {place});
    } else if (now().live.state != LiveState::Off && now().live.detail[0]) {
      place = now().live.detail;
    } else if (alone() && voice.detail[0]) {
      place = voice.detail;
    }
  }
  const bool failed = voice.state == VoiceState::Failed;
  if (failed)  // the whole reason: there is nothing to stream
    paragraph(place, area.x + 12, area.y + 34, area.w - 60, 14, place_color);
  else
    _c.text(area.x + 12, area.y + 32, fit(place, 14, area.w - 60), 14,
            place_color);
  if (iconButton({Group::Voice, 1}, {area.right() - 42, area.y + 11, 34, 34},
                 failed ? Icon::Close : Icon::Hangup, normal, {0, 0, 0, 0}, 4))
    _backend.leave();
  if (failed) return;

  const auto live = now().live.state;
  const bool on = live != LiveState::Off && live != LiveState::Failed;
  const Id id{Group::Voice, 2};
  const Rect share{area.x + 10, area.y + 60, area.w - 20, 34};
  ring(id, share, 4);
  _c.fill(share, on ? dark_red : selected, 4);
  const std::string label = on ? tr("Stop the stream") : tr("Stream the game");
  const float w = _c.measure(label, 15, Font::Bold);
  const float left = share.cx() - (w + 28) / 2;
  _c.icon(Icon::Screen, {left, share.cy() - 10, 20, 20}, header);
  _c.text(left + 28, share.cy() - 10, label, 15, header, Font::Bold);
  if (widget(id, share)) toggleLive();
}

void View::drawAccount() {
  const Rect area{rail_width, height - account_height, _side,
                  account_height};
  _c.fill(area, panel);
  const Rect face{area.x + 10, area.cy() - 18, 36, 36};
  avatar(now().self, face);
  _c.fill({face.right() - 13, face.bottom() - 13, 16, 16}, panel, 8);
  _c.fill({face.right() - 10, face.bottom() - 10, 10, 10}, green, 5);

  const float buttons = area.right() - 3 * 36 - 6;
  const std::string name = now().self.name[0] ? now().self.name : tr("You");
  const float space = buttons - face.right() - 14;
  _c.text(face.right() + 8, area.cy() - 19, fit(name, 15, space, Font::Bold), 15,
          header, Font::Bold);
  _c.text(face.right() + 8, area.cy() + 1, tr("Online"), 13, muted_text);

  const auto place = [&](int i) {
    return Rect{buttons + i * 36, area.cy() - 17, 34, 34};
  };
  const Color clear{0, 0, 0, 0};
  if (iconButton({Group::Account, 1}, place(0),
                 muted() ? Icon::MicOff : Icon::Mic, muted() ? red : normal,
                 clear, 4))
    toggleMute();
  if (iconButton({Group::Account, 2}, place(1),
                 deafened() ? Icon::HeadsetOff : Icon::Headset,
                 deafened() ? red : normal, clear, 4))
    toggleDeafen();
  if (iconButton({Group::Account, 3}, place(2), Icon::Gear, normal, clear, 4)) {
    _settings = true;
    _focus = {Group::Settings, 1};
  }
}

// ---------------------------------------------------------------- content

void View::drawContent() {
  const bool calling = inCall();
  const float left = rail_width + _side;
  const Rect area{left, 0, width - left, height};
  if (_chat) {
    drawChat(area);
    return;
  }
  _c.fill(area, calling ? call : chat);

  std::string title;
  if (calling) {
    title = now().voice.channel.name;
  } else {
    for (const auto &entry : _m->channels)
      if (entry.id == _channel) title = entry.name;
  }
  const std::string keys =
      hints({{"A", tr("Select")}, {"−", minusName()}, {"X", tr("Volume")},
             {"Y", tr("Microphone")}, {"L/R", tr("Servers")},
             {"+", tr("Close")}});
  const float keys_x = area.right() - 16 - _c.measure(keys, 13);
  if (!title.empty()) {
    const bool direct =
        calling && now().voice.channel.serverId == IPCStruct::direct_messages;
    _c.icon(direct ? Icon::Phone : Icon::Speaker, {area.x + 16, 13, 22, 22},
            muted_text);
    _c.text(area.x + 46, 13,
            fit(title, 17, keys_x - 20 - area.x - 46, Font::Bold), 17, header,
            Font::Bold);
  }
  if (!calling) _c.fill({area.x, top_bar - 1, area.w, 1}, divider);
  _c.text(keys_x, 16, keys, 13, muted_text);

  const Rect body{area.x, top_bar, area.w, height - top_bar};
  if (calling)
    drawCall(body);
  else
    drawPreview(body);
}

void View::drawPreview(const Rect &area) {
  const auto &voice = now().voice;
  if (voice.state == VoiceState::Failed && voice.detail[0]) {
    const Rect bar{area.x + 16, area.y + 16, area.w - 32, 44};
    _c.fill(bar, dark_red, 6);
    _c.text(bar.x + 16, bar.y + 12, fit(voice.detail, 16, bar.w - 32), 16,
            white);
  }
  const IPCStruct::DiscordChannel *channel = nullptr;
  for (const auto &entry : _m->channels)
    if (entry.id == _channel && entry.type == ChannelType::SERVER_VOICE)
      channel = &entry;
  if (!channel) {
    _c.icon(Icon::Logo, {area.cx() - 60, area.y + 170, 120, 120},
            {66, 69, 76});
    centered(_m->servers.empty() && _m->servers_loaded
                 ? tr("This account has no servers yet")
                 : tr("Choose a channel"),
             area.cx(), area.y + 316, 22, header, Font::Bold);
    centered(chats() ? tr("In the ones with # you read and write, in the others you talk.")
                     : tr("Join a voice channel to talk with the others."),
             area.cx(), area.y + 352, 16, muted_text);
    return;
  }

  const auto members = membersOf(channel->id);
  const float middle = area.y + 190;
  if (members.empty()) {
    _c.fill({area.cx() - 40, middle - 10, 80, 80}, {66, 69, 76}, 40);
    _c.icon(Icon::Speaker, {area.cx() - 22, middle + 8, 44, 44}, normal);
  } else {
    const size_t shown = std::min<size_t>(members.size(), 8);
    float x = area.cx() - (shown * 76 - 8) / 2.f;
    for (size_t i = 0; i < shown; ++i, x += 76)
      avatar(members[i].user, {x, middle, 68, 68});
  }
  centered(fit(channel->name, 28, area.w - 80, Font::Bold), area.cx(),
           middle + 94, 28, header, Font::Bold);
  std::string people = tr("Nobody is in voice right now");
  if (members.size() == 1) {
    people = Language::fill(tr("%1 is in voice"), {members[0].user.name});
  } else if (members.size() > 1) {
    people = Language::fill(
        members.size() == 2 ? tr("%1 and %2 are in voice")
                            : tr("%1, %2 and %3 more are in voice"),
        {members[0].user.name, members[1].user.name,
         std::to_string(members.size() - 2)});
  }
  centered(fit(people, 17, area.w - 80), area.cx(), middle + 134, 17,
           muted_text);
  if (button({Group::Call, 9}, {area.cx() - 110, middle + 178, 220, 46},
             tr("Join voice"), green))
    _backend.join(channel->serverId, channel->id);
}

void View::drawTile(const IPCStruct::DiscordMember &member, const Rect &tile) {
  const Id id{Group::Tiles, member.user.id};
  if (widget(id, tile)) openUser(member, tile);
  if (_in.x && _focus == id && !_popup_user) openUser(member, tile);
  ring(id, tile, 8);
  if (member.flags & Flag::Speaking) {
    _c.fill(tile, green, 8);
    _c.fill(tile.grow(-3), call, 6);
    _c.fill(tile.grow(-4), tile_color(member.user.id), 5);
  } else {
    _c.fill(tile, tile_color(member.user.id), 8);
  }

  const float size = std::clamp(std::round(tile.h * 0.42f), 40.f, 120.f);
  avatar(member.user,
         {tile.cx() - size / 2, tile.cy() - size / 2 - 4, size, size});
  const bool ringing = member.flags & Flag::Ringing;
  if (ringing) _c.fill(tile, {0, 0, 0, 130}, 8);

  // Name, with the closed microphone before it as in Discord.
  const bool deaf = member.flags & Flag::Deafened;
  const bool quiet = member.flags & Flag::Muted;
  const float icons = deaf || quiet ? 22 : 0;
  const std::string name =
      fit(member.user.name, 15, tile.w - 40 - icons, Font::Bold);
  const Rect tag{tile.x + 10, tile.bottom() - 38,
                 _c.measure(name, 15, Font::Bold) + 18 + icons, 28};
  _c.fill(tag, {0, 0, 0, 160}, 6);
  if (icons > 0)
    _c.icon(deaf ? Icon::HeadsetOff : Icon::MicOff,
            {tag.x + 7, tag.y + 5, 18, 18}, white);
  _c.text(tag.x + 9 + icons, tag.y + 4, name, 15, white, Font::Bold);

  if (member.flags & Flag::Streaming) {
    const Rect badge{tile.right() - 58, tile.y + 10, 48, 22};
    _c.fill(badge, red, 11);
    centered("LIVE", badge.cx(), badge.y + 3, 13, white, Font::Bold);
  }
  const float volume = volumeOf(member);
  if (ringing) {
    const std::string label = fit(tr("Calling..."), 13, tile.w - 60, Font::Bold);
    const Rect badge{tile.x + 10, tile.y + 10,
                     _c.measure(label, 13, Font::Bold) + 36, 24};
    _c.fill(badge, {0, 0, 0, 160}, 6);
    _c.icon(Icon::Phone, {badge.x + 6, badge.y + 4, 16, 16}, green_text);
    _c.text(badge.x + 27, badge.y + 4, label, 13, white, Font::Bold);
  } else if (!isSelf(member.user.id) && std::fabs(volume - 1) > 0.004f) {
    const std::string label = volume <= 0 ? tr("Muted") : percent(volume);
    const Rect badge{tile.x + 10, tile.y + 10,
                     _c.measure(label, 13, Font::Bold) + 36, 24};
    _c.fill(badge, {0, 0, 0, 160}, 6);
    _c.icon(volume <= 0 ? Icon::SpeakerOff : Icon::Speaker,
            {badge.x + 6, badge.y + 4, 16, 16}, volume <= 0 ? red : white);
    _c.text(badge.x + 27, badge.y + 4, label, 13, white, Font::Bold);
  }
}

void View::drawCall(const Rect &area) {
  const auto &voice = now().voice;
  const Rect grid{area.x + 12, area.y + 4, area.w - 24, area.h - 112};
  if (voice.state != VoiceState::Connected) {
    const int dots = static_cast<int>(_time * 2) % 4;
    centered(std::string(voice.state == VoiceState::Reconnecting                             ? tr("Reconnecting")
                             : tr("Connecting")) +
                 std::string(dots, '.'),
             area.cx(), area.y + 230, 24, header, Font::Bold);
    paragraph(voice.detail, area.cx() - 300, area.y + 272, 600, 16, muted_text,
              true);
  } else {
    const auto members = membersOf(voice.channel.id);
    const size_t count = std::max<size_t>(members.size(), 1);
    const float gap = 10;
    // The number of columns that gives the largest 16:9 tiles.
    size_t columns = 1;
    float w = 0, h = 0;
    for (size_t c = 1; c <= 4; ++c) {
      const size_t rows = (count + c - 1) / c;
      float tw = (grid.w - gap * (c - 1)) / c;
      const float th = (grid.h - gap * (rows - 1)) / rows;
      tw = std::min(tw, th * 16 / 9);
      if (tw > w) {
        w = tw;
        columns = c;
      }
    }
    if (count > 16) {  // smaller would be unreadable: scroll instead
      columns = 4;
      w = (grid.w - gap * 3) / 4;
    }
    w = std::min(w, 620.f);
    h = std::floor(w * 9 / 16);
    const size_t rows = (count + columns - 1) / columns;
    const float total = rows * h + (rows - 1) * gap;
    beginScroll(Group::Tiles, grid.grow(4));
    float y = grid.y + std::max(0.f, (grid.h - total) / 2) -
              _scroll[Group::Tiles].offset;
    for (size_t i = 0; i < members.size(); ++i) {
      const size_t row = i / columns, column = i % columns;
      const size_t in_row = std::min(columns, members.size() - row * columns);
      const float left = grid.cx() - (in_row * w + (in_row - 1) * gap) / 2;
      drawTile(members[i],
               {left + column * (w + gap), y + row * (h + gap), w, h});
    }
    endScroll(Group::Tiles, total);
  }

  const auto &live = now().live;
  if (live.state != LiveState::Off && live.detail[0]) {
    const bool on = live.state == LiveState::Live;
    const std::string text = fit(
        on ? tr("You are live: go back to the game, viewers see that.") : live.detail,
        14, area.w - 60);
    const float w = _c.measure(text, 14);
    _c.fill({area.cx() - w / 2 - 16, height - 98, 8, 8},
            live.state == LiveState::Failed ? red : on ? green : yellow, 4);
    _c.text(area.cx() - w / 2, height - 103, text, 14,
            live.state == LiveState::Failed ? Color{255, 150, 152} : normal);
  } else if (alone()) {
    centered(fit(voice.detail, 15, area.w - 60), area.cx(), height - 104, 15,
             normal);
  }
  drawControls(area.cx(), height - 72);
}

void View::drawControls(float cx, float y) {
  const float size = 54, gap = 14, wide = 76;
  float x = cx - (size * 3 + wide + gap * 3) / 2;
  const auto next = [&](float w) {
    const Rect rect{x, y, w, size};
    x += w + gap;
    return rect;
  };
  const Color dark{43, 45, 49};
  if (iconButton({Group::Call, 1}, next(size),
                 muted() ? Icon::MicOff : Icon::Mic, muted() ? dark : white,
                 muted() ? white : dark, size / 2))
    toggleMute();
  if (iconButton({Group::Call, 2}, next(size),
                 deafened() ? Icon::HeadsetOff : Icon::Headset,
                 deafened() ? dark : white, deafened() ? white : dark,
                 size / 2))
    toggleDeafen();
  const auto live = now().live.state;
  const bool on = live != LiveState::Off && live != LiveState::Failed;
  if (iconButton({Group::Call, 3}, next(size), Icon::Screen, white,
                 on ? green : dark, size / 2))
    toggleLive();
  if (iconButton({Group::Call, 4}, next(wide), Icon::Hangup, white, red,
                 size / 2))
    _backend.leave();
}

// ---------------------------------------------------------------- private calls

// A call that comes in goes over anything else, except our own question.
void View::chooseCard() {
  using Kind = Card::Kind;
  Card next;
  if (_m->loaded && _m->module_ready && now().connected &&
      now().token_available && !_m->needs_code) {
    const int64_t ringing = now().incoming.channel.id;
    if (ringing != _ring_hidden) _ring_hidden = 0;
    if (ringing && !_ring_hidden) {
      next = {Kind::Incoming, ringing};
      _ask_call = 0;
    } else if (_ask_call && _ask_call == _chat) {
      next = {Kind::Ask, _ask_call};
    } else if (_album && !_to_send.empty()) {
      next = {Kind::Send, _chat};
    }
  }
  if (next.channel != _card.channel || next.kind != _card.kind) {
    if (!_card.channel) _card_return = _focus;
    _card = next;
    _card_at = _time;
    _focus = next.channel ? Id{Group::Card, 1} : _card_return;
  }
  _answer = _card.kind == Kind::Incoming && _card.channel && _in.minus &&
            !_typing && !cardTooNew();
  if (!_card.channel) return;
  _in.x = _in.y = _in.l = _in.r = _in.minus = false;
  if (_typing) _in.plus = false;
  if (cardTooNew())
    _in.a = _in.b = _in.left = _in.right = _in.up = _in.down = false;
}

void View::drawSendCard() {
  _c.fill({0, 0, width, height}, {0, 0, 0, 150});
  const float w = std::min(440.f, width - 32), h = 388;
  const Rect box{std::round((width - w) / 2), std::round((height - h) / 2), w, h};
  _c.fill(box, floating, 12);
  drawScreenshot(_to_send, {std::round(box.cx() - 160), box.y + 24, 320, 180});
  const std::string place =
      (_chat_server == IPCStruct::direct_messages ? "@" : "#") + _chat_name;
  centered(fit(Language::fill(tr("Send to %1?"), {place}), 22, w - 40,
               Font::Bold),
           box.cx(), box.y + 218, 22, header, Font::Bold);
  // What was written in the box leaves with it.
  std::string words = trimmed(_draft);
  std::replace(words.begin(), words.end(), '\n', ' ');
  if (words.empty())
    words = day_name(shot_day(_to_send), std::time(nullptr)) + "  " +
            shot_time(_to_send);
  centered(fit(words, 16, w - 40), box.cx(), box.y + 250, 16, muted_text);
  const float half = (w - 48 - 12) / 2;
  const Rect yes{box.x + 24, box.y + 288, half, 48},
      no{yes.right() + 12, yes.y, half, 48};
  const bool send = button({Group::Card, 1}, yes, tr("Send"), accent);
  if (button({Group::Card, 2}, no, tr("Cancel"), selected)) _to_send.clear();
  centered(hints({{"A", tr("Select")}, {"B", tr("Cancel")}}), box.cx(),
           box.bottom() - 36, 13, muted_text);
  if (send) sendScreenshot();
}

void View::drawCard() {
  using Kind = Card::Kind;
  if (_card.kind == Kind::Send) {
    if (!_to_send.empty()) drawSendCard();
    return;
  }
  const bool incoming = _card.kind == Kind::Incoming;
  const auto &call = now().incoming;
  const auto *chat = incoming ? &call.channel : channel(_card.channel);
  const bool group = chat && chat->type == ChannelType::GROUP_DM;
  _c.fill({0, 0, width, height}, {0, 0, 0, 150});
  const float w = std::min(440.f, width - 32), h = 312;
  const Rect box{std::round((width - w) / 2), std::round((height - h) / 2), w, h};
  _c.fill(box, floating, 12);
  const Rect picture{box.cx() - 48, box.y + 26, 96, 96};
  if (incoming)
    avatar(call.caller, picture);
  else if (chat)
    face(*chat, picture);
  const std::string name =
      incoming ? call.caller.name : chat ? chat->name : _chat_name;
  centered(fit(incoming ? name : Language::fill(tr("Call %1?"), {name}), 22,
               w - 40, Font::Bold),
           box.cx(), box.y + 136, 22, header, Font::Bold);
  const std::string text =
      inCall() ? tr("You leave the call you are in now.")
      : !incoming ? tr("It rings on the other side.")
      : group     ? Language::fill(tr("Is calling in %1"), {chat->name})
                  : std::string(tr("Incoming call..."));
  centered(fit(text, 16, w - 40), box.cx(), box.y + 170, 16, muted_text);

  const float half = (w - 48 - 12) / 2;
  const Rect yes{box.x + 24, box.y + 212, half, 48},
      no{yes.right() + 12, yes.y, half, 48};
  const int64_t target = _card.channel;
  if (button({Group::Card, 1}, yes, incoming ? tr("Answer") : tr("Call"),
             green) ||
      _answer)
    enterCall(target, !incoming);
  if (button({Group::Card, 2}, no, incoming ? tr("Decline") : tr("Cancel"),
             incoming ? red : selected)) {
    if (incoming) {
      _backend.declineCall(target);
      _ring_hidden = target;
    }
    _ask_call = 0;
  }
  centered(hints({{"A", tr("Select")},
                  {"−", incoming ? tr("Answer") : nullptr},
                  {"B", incoming ? tr("Not now") : tr("Cancel")}}),
           box.cx(), box.bottom() - 36, 13, muted_text);
}

void View::enterCall(int64_t channel, bool ring) {
  if (ring)
    _backend.callChat(channel);
  else
    _backend.join(IPCStruct::direct_messages, channel);
  _ring_hidden = now().incoming.channel.id == channel ? channel : 0;
  _ask_call = 0;
  _popup_user = 0;
  _settings = false;
  closeChat();  // the call goes in its place
  openServer(IPCStruct::direct_messages);
  _focus = _card_return = {Group::Channels, channel};
}

void View::phone() {
  if (!_chat || _chat_server != IPCStruct::direct_messages) return;
  const int64_t target = _chat;
  if (inCall(target)) {  // already there: back to the people
    closeChat();
    _focus = {Group::Channels, target};
  } else if (callIn(target)) {
    enterCall(target, false);
  } else {
    _ask_call = target;
  }
}

const char *View::minusName() const {
  if (inCall()) return tr("Hang up");
  if (now().incoming.channel.id) return tr("Answer");  // also after "not now"
  if (!_chat || _chat_server != IPCStruct::direct_messages) return nullptr;
  return callIn(_chat) ? tr("Join") : tr("Call");
}

void View::minus() {
  if (inCall()) {
    // Somebody is watching: one press too many must not end it.
    const LiveState live = now().live.state;
    if (live != LiveState::Off && live != LiveState::Failed &&
        _time > _hang_up_until) {
      _hang_up_until = _time + 3;
      toast(tr("Press − again to hang up: the stream ends too"));
      return;
    }
    _hang_up_until = 0;
    _backend.leave();
  } else if (now().incoming.channel.id) {
    enterCall(now().incoming.channel.id, false);
  } else {
    phone();
  }
}

// ---------------------------------------------------------------- text chat

std::vector<std::string> View::wrap(const std::string &text, int size,
                                    float width) {
  std::vector<std::string> lines;
  std::string line;
  float used = 0;
  const float space = _c.measure(" ", size);
  const auto flush = [&]() {
    lines.push_back(line);
    line.clear();
    used = 0;
  };
  for (size_t start = 0; start <= text.size();) {
    size_t end = text.find_first_of(" \n", start);
    if (end == std::string::npos) end = text.size();
    std::string word = text.substr(start, end - start);
    float w = _c.measure(word, size);
    if (!line.empty() && used + space + w > width) flush();
    if (w > width) {  // an address: cut where it does not fit any more
      size_t from = 0;
      w = 0;
      for (size_t i = 0; i < word.size();) {
        const size_t bytes =
            std::min(letter_bytes(static_cast<unsigned char>(word[i])),
                     word.size() - i);
        const float letter = _c.measure(word.substr(i, bytes), size);
        if (i > from && w + letter > width) {
          line = word.substr(from, i - from);
          flush();
          from = i;
          w = 0;
        }
        w += letter;
        i += bytes;
      }
      word.erase(0, from);
    }
    if (!line.empty()) {
      line += " ";
      used += space;
    }
    line += word;
    used += w;
    if (end < text.size() && text[end] == '\n') flush();
    start = end + 1;
  }
  if (!line.empty() || lines.empty()) lines.push_back(line);
  return lines;
}

const std::vector<std::string> &View::draftLines(float width) {
  if (_draft_seen != _draft || _draft_width != width) {
    _draft_seen = _draft;
    _draft_width = width;
    _draft_lines = wrap(_draft, 16, width);
  }
  return _draft_lines;
}

const Chat &View::chatData() const {
  static const Chat nothing;  // the answer is still about another one
  return _m->chat.channel == _chat ? _m->chat : nothing;
}

// Where the pictures of a message go: one alone is large, the others go two by
// two, or three when they are many. In the shape they have, never larger than
// they are.
std::vector<Rect> View::placePictures(const ChatLine &line, float width) const {
  std::vector<Rect> places;
  const size_t count = line.pictures.size();
  const bool alone = count == 1;
  const size_t columns = alone ? 1 : count <= 4 ? 2 : 3;
  const float gap = 6;
  const float most_h = alone ? (_panel ? 180 : 300) : (_panel ? 120 : 180);
  const float most_w = std::floor(
      std::min<float>(alone ? (_panel ? 260 : 400) : (_panel ? 180 : 240),
                      (width - gap * (columns - 1)) / columns));
  float y = gap, tall = 0;
  for (size_t i = 0; i < line.pictures.size(); ++i) {
    const auto &picture = line.pictures[i];
    if (i && i % columns == 0) {
      y += tall + gap;
      tall = 0;
    }
    const float w = std::max<float>(picture.width, 1);
    const float h = std::max<float>(picture.height, 1);
    const float scale = std::min({1.f, most_w / w, most_h / h});
    const Rect place{i % columns ? places.back().right() + gap : 0, y,
                     std::max(1.f, std::round(w * scale)),
                     std::max(1.f, std::round(h * scale))};
    tall = std::max(tall, place.h);
    places.push_back(place);
  }
  return places;
}

// Where every message goes. Only when they change: it is a lot of measuring.
void View::layMessages(float width) {
  const int64_t today = day_of(std::time(nullptr));
  const auto &lines = chatData().lines;
  _words_width = width;
  if (_laid == lines && _laid_day == today) return;
  // What was on screen must stay where it is when older ones arrive above.
  int64_t anchor = 0;
  float before = 0;
  const auto scroll = _scroll.find(Group::Chat);
  const float offset = scroll == _scroll.end() ? 0 : scroll->second.offset;
  for (const auto &row : _rows)
    if (!anchor && row.y + row.h > offset) {
      anchor = row.line->id;
      before = row.y + row.h;
    }
  const auto keep = _laid;  // anchor points into it until here
  _laid = lines;
  _laid_day = today;
  _rows.clear();
  _rows_height = 0;
  if (!_laid) return;

  const int size = _panel ? 15 : 16;
  const float line_height = std::round(size * 1.4f);
  std::map<int64_t, Wrapped> wrapped;
  const ChatLine *previous = nullptr;
  float y = 44;  // the beginning of the channel, or the older ones
  for (const auto &line : *_laid) {
    Row row;
    row.line = &line;
    const bool system = line.flags & IPCStruct::ChatFlag::System;
    const int64_t when = IPCStruct::chat_time(line.id);
    if (!previous ||
        day_of(IPCStruct::chat_time(previous->id)) != day_of(when))
      row.day = day_text(when, std::time(nullptr));
    row.time = clock_text(when);
    // One after the other from the same person: only the text, like Discord.
    row.first = !system &&
                (!row.day.empty() || !previous || !line.reply.empty() ||
                 previous->author.id != line.author.id ||
                 (previous->flags & IPCStruct::ChatFlag::System) ||
                 when - IPCStruct::chat_time(previous->id) > 420);
    std::string text = line.text;
    if (system) text = std::string(line.author.name) + " " + text;
    if (line.flags & IPCStruct::ChatFlag::Edited && !text.empty())
      text += " (" + std::string(tr("edited")) + ")";
    const size_t check = std::hash<std::string>()(text);
    Wrapped &words = wrapped[line.id];
    const auto old = _wrapped.find(line.id);
    if (old != _wrapped.end() && old->second.check == check) {
      words = std::move(old->second);
    } else {
      words.check = check;
      words.lines.clear();  // a picture may have no words
      if (!text.empty()) words.lines = wrap(text, size, width);
    }
    row.words = &words.lines;  // a map does not move them
    row.y = y;
    row.h = words.lines.size() * line_height + 2;
    row.pictures = placePictures(line, width);
    float end = 0;
    for (const Rect &place : row.pictures) end = std::max(end, place.bottom());
    row.h += end;
    if (!row.day.empty()) row.h += 36;
    if (row.first) row.h += 14 + 22;
    if (system) row.h += 8;
    if (!line.reply.empty()) row.h += 22;
    y += row.h;
    _rows.push_back(row);
    previous = &line;
  }
  _wrapped = std::move(wrapped);
  _rows_height = y + 10;
  if (anchor && !_at_bottom && scroll != _scroll.end())
    for (const auto &row : _rows)
      if (row.line->id == anchor)
        scroll->second.offset += row.y + row.h - before;
}

void View::drawMessages(const Rect &view) {
  const Chat &data = chatData();
  const float left = _panel ? 56 : 72, face_size = _panel ? 34 : 40;
  const int size = _panel ? 15 : 16;
  const float line_height = std::round(size * 1.4f);
  layMessages(view.w - left - 20);

  const Id id{Group::Chat, 1};
  beginScroll(Group::Chat, view);
  if (widget(id, view)) {
    // With A the one that is chosen, with a finger the one under it.
    Shot chosen;
    for (const Shot &shot : _shots)
      if (_show_focus ? shot.same(_picked)
                      : shot.place.has(_touch_x, _touch_y))
        chosen = shot;
    if (chosen.message) this->view(chosen);
  }
  _shots.clear();
  Scroll &scroll = _scroll[Group::Chat];
  const float content = std::max(_rows_height, view.h);
  // The last message stays in sight when others arrive or the box grows.
  if (_at_bottom && (content != scroll.content || view.h != _chat_height))
    scroll.offset = content - view.h;
  _chat_height = view.h;
  scroll.offset = std::clamp(scroll.offset, 0.f, content - view.h);
  _at_bottom = scroll.offset >= content - view.h - 2;
  // A few messages stay at the bottom, near the box.
  const float base = view.y - scroll.offset + (content - _rows_height);

  if (!data.loaded) {
    if (data.error.empty()) {
      _animating = true;
      for (int i = 0; i < 5; ++i) {
        const float shine = 0.5f + 0.3f * std::sin(_time * 4 - i);
        const float y = view.bottom() - 76 * (i + 1);
        _c.fill({view.x + 14, y, face_size, face_size}, faded(selected, shine),
                face_size / 2);
        _c.fill({view.x + left, y + 2, 120, 14}, faded(selected, shine), 7);
        _c.fill({view.x + left, y + 26, view.w * (0.4f + i % 3 * 0.12f), 14},
                faded(selected, shine), 7);
      }
    }
  } else if (_rows.empty()) {
    centered(tr("No messages yet: write the first one!"), view.cx(),
             view.cy() - 10, size, muted_text);
  } else {
    std::string top;
    if (data.loading_older)
      top = tr("Loading older messages...");
    else if (data.at_start)
      top = _rows.size() >= 100 ? tr("For older messages use your phone")
                                : tr("The conversation starts here");
    if (!top.empty()) centered(top, view.cx(), base + 14, 13, muted_text);
  }

  for (const auto &row : _rows) {
    float y = base + row.y;
    if (y + row.h < view.y || y > view.bottom()) continue;
    const ChatLine &line = *row.line;
    const bool system = line.flags & IPCStruct::ChatFlag::System;
    if (!row.day.empty()) {
      const float w = _c.measure(row.day, 13, Font::Bold);
      _c.fill({view.x + 14, y + 20, view.w - 28, 1}, selected);
      _c.fill({view.cx() - w / 2 - 8, y + 12, w + 16, 18}, chat);
      centered(row.day, view.cx(), y + 12, 13, muted_text, Font::Bold);
      y += 36;
    }
    if (row.first) y += 14;
    if (line.flags & IPCStruct::ChatFlag::Mention) {
      const Rect mark{view.x, y - 2, view.w - 8, base + row.y + row.h - y + 2};
      _c.fill(mark, {73, 68, 59});
      _c.fill({mark.x, mark.y, 3, mark.h}, yellow);
    }
    if (!line.reply.empty()) {
      const float corner = view.x + 14 + face_size / 2;
      _c.fill({corner, y + 9, 2, 12}, {78, 80, 88});
      _c.fill({corner, y + 9, view.x + left - corner - 6, 2}, {78, 80, 88});
      _c.text(view.x + left, y, fit(line.reply, 13, view.w - left - 20), 13,
              muted_text);
      y += 22;
    }
    if (row.first) {
      avatar(line.author, {view.x + 14, y + 2, face_size, face_size});
      const std::string name =
          fit(line.author.name, size, view.w - left - 80, Font::Bold);
      _c.text(view.x + left, y, name, size, header, Font::Bold);
      _c.text(view.x + left + _c.measure(name, size, Font::Bold) + 8, y + 3,
              row.time, 12, muted_text);
      y += 22;
    }
    if (system) {
      y += 4;
      _c.icon(Icon::ChevronRight, {view.x + left - 24, y + 3, 14, 14},
              green_text);
    }
    for (const auto &words : *row.words) {
      if (y + line_height > view.y && y < view.bottom())
        _c.text(view.x + left, y, words, size, system ? muted_text : normal);
      y += line_height;
    }
    for (size_t i = 0; i < row.pictures.size(); ++i) {
      Rect place = row.pictures[i];
      place.x += view.x + left;
      place.y = std::round(place.y + y);
      // Out of sight it is not even asked.
      if (place.bottom() <= view.y || place.y >= view.bottom()) continue;
      _shots.push_back({line.id, static_cast<int>(i), place});
      if (focused(id) && _shots.back().same(_picked))
        _c.fill(place.grow(3), focus_color, 11);
      drawPicture(line, static_cast<int>(i), place);
    }
  }

  scroll.content = content;
  if (content > view.h) {
    const float bar = std::max(30.f, view.h * view.h / content);
    const float at =
        view.y + (view.h - bar) * scroll.offset / (content - view.h);
    _c.fill({view.right() - 6, at, 4, bar},
            focused(id) ? focus_color : Color{26, 27, 30}, 2);
  }
  _c.clip(nullptr);

  if (data.loaded && !data.at_start && !data.loading_older &&
      scroll.offset < 250 && _time > _older_asked) {
    _older_asked = _time + 1.5;
    _backend.olderChat();
  }
}

void View::drawPicture(const ChatLine &line, int index, const Rect &place) {
  using Kind = IPCStruct::PictureKind;
  const Kind kind = line.pictures[index].kind;
  const float small = std::min({place.w, place.h, 32.f});
  const Rect middle{place.cx() - small / 2, place.cy() - small / 2, small,
                    small};
  const bool here =
      _c.photo({line.id, index, static_cast<int>(place.w),
                static_cast<int>(place.h)},
               place.x, place.y, std::min(8.f, small / 4));
  if (!here) {
    _c.fill(place, sidebar, std::min(8.f, small / 4));
    if (kind != Kind::Video) _c.icon(Icon::Picture, middle, selected);
  }
  drawKind(kind, place);
}

void View::drawKind(IPCStruct::PictureKind kind, const Rect &place) {
  using Kind = IPCStruct::PictureKind;
  const float small = std::min({place.w, place.h, 32.f});
  const Rect middle{place.cx() - small / 2, place.cy() - small / 2, small,
                    small};
  if (kind == Kind::Video) {
    _c.fill(middle.grow(small / 4), {0, 0, 0, 150}, small * 0.75f);
    _c.icon(Icon::Play, middle.grow(-small / 8), white);
  } else if (kind == Kind::Moving && place.w > 60 && place.h > 40) {
    _c.fill({place.x + 6, place.y + 6, 30, 18}, {0, 0, 0, 170}, 4);
    centered("GIF", place.x + 21, place.y + 8, 11, white, Font::Bold);
  }
}

// ---- one picture on the whole screen

void View::view(const Shot &shot) {
  _picked = shot;
  _viewer = {};
  _viewer.message = shot.message;
  _viewer.index = shot.index;
  _focus = {Group::Viewer, 1};
}

void View::closeViewer() {
  // Back to the message of the last one, which may be far from the first.
  _picked = {_viewer.message, _viewer.index, {}};
  _viewer = {};
  _focus = {Group::Chat, 1};
  if (picked()) return;
  const auto scroll = _scroll.find(Group::Chat);
  for (const auto &row : _rows)
    if (row.line->id == _picked.message && scroll != _scroll.end())
      scroll->second.offset = row.y + row.h - scroll->second.view.h * 0.8f;
  _at_bottom = false;
}

// The one before or after, also of another message.
void View::turnPicture(int step) {
  const auto &lines = chatData().lines;
  if (!lines) return;
  std::vector<std::pair<int64_t, int>> all;
  int at = -1;
  for (const auto &line : *lines)
    for (size_t i = 0; i < line.pictures.size(); ++i) {
      if (line.id == _viewer.message && static_cast<int>(i) == _viewer.index)
        at = static_cast<int>(all.size());
      all.emplace_back(line.id, static_cast<int>(i));
    }
  const int next = at + step;
  if (at < 0 || next < 0 || next >= static_cast<int>(all.size())) return;
  _viewer = {};
  _viewer.message = all[next].first;
  _viewer.index = all[next].second;
}

void View::handleViewer() {
  Viewer &v = _viewer;
  const float elapsed =
      static_cast<float>(std::clamp(_time - _last_time, 0., 0.05));
  v.x -= _in.rx * 900 * elapsed;
  v.y -= _in.ry * 900 * elapsed;
  if (v.close_up) {
    v.x += (_in.left - _in.right) * 90.f;
    v.y += (_in.up - _in.down) * 90.f;
  }
  int step = (_in.r || (_in.right && !v.close_up)) -
             (_in.l || (_in.left && !v.close_up));
  bool swap = _in.a;
  if (_in.touching) {
    if (!_touching) {
      v.moved = false;
      _touch_x = v.from_x = _in.tx;
      _touch_y = _in.ty;
    } else if (v.moved || std::hypot(_in.tx - _touch_x, _in.ty - _touch_y) > 12) {
      v.x += _in.tx - _touch_x;
      v.y += _in.ty - _touch_y;
      _touch_x = _in.tx;
      _touch_y = _in.ty;
      v.moved = true;
    }
  } else if (_touching && !v.moved) {
    // Above it there is the arrow to go back.
    if (_touch_y < top_bar)
      _in.b = true;
    else
      swap = true;
  } else if (_touching && !v.close_up) {  // like turning a page
    const float moved = _touch_x - v.from_x;
    if (std::fabs(moved) > 60) step = moved < 0 ? 1 : -1;
  }
  _touching = _in.touching;
  if (swap) {
    v.close_up = !v.close_up;
    v.x = v.y = 0;
  }
  if (step) turnPicture(step);
}

void View::drawViewer() {
  const ChatLine *line = nullptr;
  if (const auto &lines = chatData().lines)
    for (const auto &entry : *lines)
      if (entry.id == _viewer.message) line = &entry;
  if (!line || _viewer.index >= static_cast<int>(line->pictures.size())) {
    closeViewer();  // it was deleted
    return;
  }
  const auto &picture = line->pictures[_viewer.index];
  constexpr Color dark{18, 19, 21};
  const Rect area{0, top_bar, width, height - top_bar - hints_height - 4};
  widget({Group::Viewer, 1}, {0, 0, width, height});
  _c.fill({0, 0, width, height}, dark);

  // Whole, as large as the screen allows. Closer: every pixel it has, if there
  // is memory for them.
  const float w = std::max<float>(picture.width, 1);
  const float h = std::max<float>(picture.height, 1);
  const float room =
      std::sqrt(static_cast<float>(_largest_photo) / (w * h));
  const float whole = std::min({1.f, area.w / w, area.h / h, room});
  const float close = std::min({1.f, room, whole * 4});
  const bool can_grow = close > whole * 1.2f;
  if (!can_grow) _viewer.close_up = false;
  const float scale = _viewer.close_up ? close : whole;
  const Photo photo{line->id, _viewer.index,
                    std::max(1, static_cast<int>(w * scale + 0.01f)),
                    std::max(1, static_cast<int>(h * scale + 0.01f))};
  const float most_x = std::max(0.f, (photo.width - area.w) / 2);
  const float most_y = std::max(0.f, (photo.height - area.h) / 2);
  _viewer.x = std::clamp(_viewer.x, -most_x, most_x);
  _viewer.y = std::clamp(_viewer.y, -most_y, most_y);

  const Rect place{std::round(area.cx() - photo.width / 2.f + _viewer.x),
                   std::round(area.cy() - photo.height / 2.f + _viewer.y),
                   static_cast<float>(photo.width),
                   static_cast<float>(photo.height)};
  _c.clip(&area);
  Rect shown = place;
  if (!_c.photo(photo, place.x, place.y, 0)) {
    // Until it arrives, the small one of the message.
    const auto small = placePictures(*line, _words_width);
    shown = small[_viewer.index];
    shown.x = std::round(area.cx() - shown.w / 2);
    shown.y = std::round(area.cy() - shown.h / 2);
    drawPicture(*line, _viewer.index, shown);
    dots(area.cx(), area.bottom() - 24);
  } else {
    drawKind(picture.kind, shown);
  }
  _c.clip(nullptr);

  _c.icon(Icon::Back, {14, 13, 22, 22}, normal);
  const std::string when = clock_text(IPCStruct::chat_time(line->id));
  const std::string name =
      fit(line->author.name, 16, width - 70 - _c.measure(when, 13), Font::Bold);
  _c.text(50, 13, name, 16, header, Font::Bold);
  _c.text(58 + _c.measure(name, 16, Font::Bold), 16, when, 13, muted_text);
  const char *grow = can_grow ? _viewer.close_up ? tr("Whole picture")
                                                 : tr("Enlarge")
                              : nullptr;
  centered(hints({{"A", grow}, {"L/R", tr("Other pictures")}, {"B", tr("Back")}}),
           width / 2, height - hints_height, 13, muted_text);
}

void View::dots(float cx, float y) {
  _animating = true;
  for (int i = 0; i < 3; ++i)
    _c.fill({cx - 19 + i * 14, y, 10, 10},
            faded(white, 0.45f + 0.35f * std::sin(_time * 5 - i)), 5);
}

// ---- the screenshots of the console

void View::openAlbum() {
  _album = true;
  _album_placed = _typing = false;
  _album_asked = _time;
  _to_send.clear();
  _scroll.erase(Group::Album);
  _focus = {Group::Album, 0};
  _backend.openAlbum(true);
}

void View::closeAlbum() {
  _album = false;
  _to_send.clear();
  _scroll.erase(Group::Album);
  _focus = {Group::Write, 5};
  _backend.openAlbum(false);
}

void View::sendScreenshot() {
  _sending = trimmed(_draft);
  _backend.sendChat(_chat, _sending, _to_send);
  _draft.clear();
  closeAlbum();
  _focus = _card_return = {Group::Write, 1};
  _scroll[Group::Chat].offset = 1e9f;  // to the end
}

void View::drawScreenshot(const std::string &id, const Rect &place) {
  if (_c.photo({shot_number(id), 0, static_cast<int>(place.w),
                static_cast<int>(place.h), id},
               place.x, place.y, 8))
    return;
  _c.fill(place, sidebar, 8);
  _c.icon(Icon::Picture, {place.cx() - 16, place.cy() - 16, 32, 32}, selected);
}

void View::drawAlbum() {
  const Album &album = _m->album;
  _c.fill({0, 0, width, height}, chat);
  const Rect view{0, top_bar, width, height - top_bar - hints_height - 4};
  const size_t count = album.shots ? album.shots->size() : 0;
  const int columns = _panel ? 2 : 4;
  const float gap = 12, side = _panel ? 14 : 24;
  const float w =
      std::floor((width - side * 2 - gap * (columns - 1)) / columns);
  const float h = std::floor(w * 9 / 16);
  beginScroll(Group::Album, view);
  const Scroll list = _scroll[Group::Album];
  const float top = view.y + 4 - std::round(list.offset);
  const int64_t today = std::time(nullptr);
  float y = top;
  int64_t day = 0;
  int column = 0;
  for (size_t i = 0; i < count; ++i) {
    const std::string id = (*album.shots)[i].id;
    if (shot_day(id) != day) {
      if (column) y += h + gap;
      column = 0;
      day = shot_day(id);
      if (y + 30 > view.y && y < view.bottom())
        _c.text(side, y + 7, day_name(day, today), 14, muted_text, Font::Bold);
      y += 32;
    }
    const Rect place{side + column * (w + gap), y, w, h};
    const bool shown = place.bottom() > view.y && place.y < view.bottom();
    const Id item{Group::Album, shot_number(id)};
    if (shown) {
      ring(item, place, 8);
      drawScreenshot(id, place);
      const std::string time = shot_time(id);
      const Rect label{place.x + 6, place.bottom() - 24,
                       _c.measure(time, 12) + 12, 18};
      _c.fill(label, {0, 0, 0, 170}, 4);
      _c.text(label.x + 6, label.y + 1, time, 12, white);
    }
    // Those just out of sight are there to be reached.
    if (place.bottom() > view.y - view.h && place.y < view.bottom() + view.h &&
        widget(item, place))
      _to_send = id;
    if (!i && !_album_placed) {
      _album_placed = true;
      _focus = item;
    }
    if (++column == columns) {
      column = 0;
      y += h + gap;
    }
  }
  if (column) y += h + gap;
  endScroll(Group::Album, y - top + 4);
  if (album.more && _time > _album_asked + 0.5 &&
      list.offset + view.h * 3 > y - top) {
    _album_asked = _time;
    _backend.olderScreenshots();
  }

  if (!album.loaded) {
    dots(width / 2, view.cy() - 5);
  } else if (!count) {
    _c.icon(Icon::Picture, {view.cx() - 28, view.cy() - 80, 56, 56},
            muted_text);
    paragraph(album.readable ? tr("No screenshots yet: press the Capture "
                                  "button while you play.")
                             : tr("The album cannot be read."),
              width / 2 - std::min(230.f, width / 2 - 24), view.cy() - 8,
              std::min(460.f, width - 48), 16, muted_text, true);
  }

  _c.fill({0, top_bar - 1, width, 1}, divider);
  _c.text(50, 13, fit(tr("Send a screenshot"), 17, width - 66, Font::Bold), 17,
          header, Font::Bold);
  centered(hints({{"A", count ? tr("Select") : nullptr},
                  {"L/R", count ? tr("Scroll") : nullptr},
                  {"B", tr("Back")}}),
           width / 2, height - hints_height, 13, muted_text);
  if (iconButton({Group::Leave, 1}, {8, 7, 34, 34}, Icon::Back, normal,
                 {0, 0, 0, 0}, 4))
    closeAlbum();
}

// ---- the GIFs

void View::openGifs() {
  _gifs = true;
  _typing = false;
  _gif_words.clear();
  searchGifs();
}

void View::closeGifs() {
  _gifs = _typing = false;
  _gif_words.clear();
  _scroll.erase(Group::Gifs);
  _focus = {Group::Write, 6};
  _backend.closeGifs();
}

void View::writeSearch() {
  if (_panel) {
    _typing = true;
    _page = 0;
    _shift = false;
    _focus = {Group::Keys, 14};
    return;
  }
  const std::string words =
      trimmed(_backend.keyboard(tr("Search GIFs"), _gif_words, false));
  if (words == _gif_words && _m->gifs.error.empty()) return;
  _gif_words = words;
  searchGifs();
}

void View::searchGifs() {
  _typing = _gifs_placed = false;
  _gif_words = trimmed(_gif_words);
  _scroll.erase(Group::Gifs);
  _focus = {Group::Leave, 2};
  _backend.searchGifs(_gif_words);
}

// At once and by itself, as in Discord's own app: what is in the box stays.
void View::sendGif(const std::string &link) {
  _sending.clear();
  _backend.sendChat(_chat, link, "");
  closeGifs();
  _focus = {Group::Write, 1};
  _scroll[Group::Chat].offset = 1e9f;  // to the end
}

void View::enterWords() {
  if (_gifs)
    searchGifs();
  else
    sendDraft();
}

void View::drawGifs() {
  const Gifs &gifs = _m->gifs;
  const bool keys = _typing;
  _c.fill({0, 0, width, height}, chat);
  const float bottom = height - hints_height - (keys ? keyboard_height : 4);
  const Rect view{0, top_bar, width, bottom - top_bar};
  const size_t count = gifs.found ? gifs.found->size() : 0;
  const int columns = _panel ? 2 : 5;
  const float gap = _panel ? 8 : 12, side = _panel ? 14 : 24;
  const float w =
      std::floor((width - side * 2 - gap * (columns - 1)) / columns);
  beginScroll(Group::Gifs, view);
  const float top = view.y + 8 - std::round(_scroll[Group::Gifs].offset);
  // Each one under the shortest column.
  std::vector<float> ends(static_cast<size_t>(columns), top);
  std::string chosen;
  for (size_t i = 0; i < count; ++i) {
    const IPCStruct::Gif &gif = (*gifs.found)[i];
    const auto end = std::min_element(ends.begin(), ends.end());
    const float scale =
        std::min({1.f, w / gif.width, (_panel ? 260.f : 300.f) / gif.height});
    const float gif_w = std::max(1.f, std::floor(gif.width * scale));
    const float gif_h = std::max(1.f, std::floor(gif.height * scale));
    const Rect place{side + (end - ends.begin()) * (w + gap) +
                         std::floor((w - gif_w) / 2),
                     *end, gif_w, gif_h};
    *end += gif_h + gap;
    const Id item{Group::Gifs, static_cast<int64_t>(i) + 1};
    if (place.bottom() > view.y && place.y < view.bottom()) {
      ring(item, place, 8);
      if (!_c.photo({gif_number(gif.picture), 0, static_cast<int>(gif_w),
                     static_cast<int>(gif_h), "", gif.picture},
                    place.x, place.y, 8)) {
        _c.fill(place, sidebar, 8);
        const float size = std::min(32.f, gif_h - 4);
        _c.icon(Icon::Gif,
                {place.cx() - size / 2, place.cy() - size / 2, size, size},
                selected);
      }
    }
    // Those just out of sight are there to be reached.
    if (place.bottom() > view.y - view.h && place.y < view.bottom() + view.h &&
        widget(item, place))
      chosen = gif.link;
    if (!_gifs_placed && !keys) {
      _gifs_placed = true;
      _focus = item;
    }
  }
  endScroll(Group::Gifs, *std::max_element(ends.begin(), ends.end()) - top + 8);

  if (!gifs.loaded) {
    dots(width / 2, view.cy() - 5);
  } else if (!count) {
    _c.icon(Icon::Search, {view.cx() - 24, view.cy() - 72, 48, 48}, muted_text);
    paragraph(gifs.error.empty() ? tr("No GIF found.") : gifs.error,
              width / 2 - std::min(230.f, width / 2 - 24), view.cy() - 8,
              std::min(460.f, width - 48), 16, muted_text, true);
  }
  centered(keys ? hints({{"+", tr("Search")},
                         {"Y", tr("Delete")},
                         {"X", tr("Space")},
                         {"L", "Aa"},
                         {"B", tr("Close")}})
                : hints({{"A", count ? tr("Send") : nullptr},
                         {"X", tr("Search")},
                         {"L/R", count ? tr("Scroll") : nullptr},
                         {"B", tr("Back")}}),
           width / 2, bottom + 3, 13, muted_text);
  if (keys) drawKeyboard({0, height - keyboard_height, width, keyboard_height});
  drawSearch(keys);
  if (!_gifs) return;  // the arrow
  if (!keys && _in.x) writeSearch();
  if (!chosen.empty()) sendGif(chosen);
}

// The bar at the top.
void View::drawSearch(bool typing) {
  _c.fill({0, top_bar - 1, width, 1}, divider);
  const Id id{Group::Leave, 2};
  const Rect box{50, 7, width - (_panel ? 64 : 74), 34};
  ring(id, box, 6);
  _c.fill(box, {56, 58, 64}, 6);
  _c.icon(Icon::Search, {box.x + 10, box.y + 8, 18, 18}, muted_text);
  const float left = box.x + 38, room = box.w - 50;
  if (typing) {
    std::string end = _gif_words;  // the last ones, near the line
    while (!end.empty() && _c.measure(end, 16) > room)
      end.erase(0, letter_bytes(static_cast<unsigned char>(end[0])));
    _c.text(left, box.y + 7, end, 16, normal);
    _c.fill({left + 1 + _c.measure(end, 16), box.y + 7, 2, 20}, white);
  } else {
    const bool empty = _gif_words.empty();
    _c.text(left, box.y + 7,
            fit(empty ? tr("Search GIFs") : _gif_words, 16, room), 16,
            empty ? muted_text : normal);
  }
  if (widget(id, box)) writeSearch();
  if (iconButton({Group::Leave, 1}, {8, 7, 34, 34}, Icon::Back, normal,
                 {0, 0, 0, 0}, 4))
    closeGifs();
}

void View::drawWriting(const Rect &box) {
  const Id id{Group::Write, 1};
  // In the frame that opens the keyboard its letters are not there yet.
  const bool keys = _typing;
  const std::string sign = _chat_server == IPCStruct::direct_messages ? "@" : "#";
  ring(id, box, 8);
  _c.fill(box, {56, 58, 64}, 8);
  const Rect send{box.right() - 46, box.bottom() - 43, 42, 42};
  const Rect picture{box.x + 5, box.bottom() - 39, 34, 34};
  const Rect gif{picture.right() + 2, picture.y, 34, 34};
  const float left = box.x + writing_left;
  const float room = send.x - left - 8;
  const float line_height = 22;
  if (_draft.empty() && !_typing) {
    _c.text(left, box.y + 11,
            fit("A  " + Language::fill(_panel ? tr("Write in %1")
                                              : tr("Write a message in %1"),
                                       {sign + _chat_name}),
                16, room),
            16, muted_text);
  } else {
    const auto &lines = draftLines(room);
    const size_t fits = static_cast<size_t>((box.h - 22) / line_height + 0.5f);
    size_t i = lines.size() > fits ? lines.size() - fits : 0;
    float y = box.y + 11;
    for (; i < lines.size(); ++i, y += line_height) {
      _c.text(left, y, lines[i], 16, normal);
      if (_typing && i + 1 == lines.size())
        _c.fill({left + 1 + _c.measure(lines[i], 16), y, 2, 20}, white);
    }
  }
  if (widget(id, box)) write();
  if (!_draft.empty() &&
      iconButton({keys ? Group::Keys : Group::Write, keys ? 900 : 2},
                 send, Icon::Send, accent, {0, 0, 0, 0}, 6))
    sendDraft();
  if (iconButton({keys ? Group::Keys : Group::Write, keys ? 901 : 5},
                 picture, Icon::Picture, normal, {0, 0, 0, 0}, 6))
    openAlbum();
  if (iconButton({keys ? Group::Keys : Group::Write, keys ? 902 : 6},
                 gif, Icon::Gif, normal, {0, 0, 0, 0}, 6))
    openGifs();
}

void View::drawChat(const Rect &area) {
  _c.fill(area, chat);
  const Chat &data = chatData();

  // A message that did not leave goes back in the box.
  if (data.channel == _chat && data.answered) {
    if (!_failed_known) {
      _failed_known = true;
      _seen_failed = data.failed;
    } else if (data.failed != _seen_failed) {
      _seen_failed = data.failed;
      if (_draft.empty()) _draft = _sending;
      toast(data.error.empty() ? tr("Message not sent") : data.error);
    }
  }

  float x = area.x + 16;
  if (_panel) {
    if (iconButton({Group::Write, 3}, {area.x + 8, 7, 34, 34}, Icon::Back,
                   normal, {0, 0, 0, 0}, 4))
      _leave_chat = true;
    x = area.x + 50;
  }
  const bool direct = _chat_server == IPCStruct::direct_messages;
  if (!direct) {
    _c.icon(Icon::Hash, {x, 13, 22, 22}, muted_text);
    x += 28;
  }
  std::string keys;
  const bool picture = _focus.group == Group::Chat && picked();
  if (_panel && !_typing) {
    const char *grow = picture ? tr("Enlarge") : nullptr;
    keys = hints({{"X", tr("Write")}, {"B", tr("Back")}});
    for (const auto &more :
         {hints({{"A", grow}, {"X", tr("Write")}, {"B", tr("Back")}}),
          hints({{"A", grow}, {"X", tr("Write")}, {"−", minusName()},
                 {"B", tr("Back")}}),
          hints({{"A", grow}, {"X", tr("Write")}, {"−", minusName()},
                 {"L/R", tr("Scroll")}, {"B", tr("Back")}})})
      if (_c.measure(more, 13) <= area.w / 2) keys = more;
  } else if (!_typing) {
    const bool reading = _focus.group == Group::Chat;
    keys = hints({{"A", picture ? tr("Enlarge") : reading ? nullptr : tr("Write")},
                  {"X", reading ? tr("Write") : nullptr},
                  {"−", minusName()}, {"L/R", tr("Scroll")},
                  {"B", tr("Channels")}, {"+", tr("Close")}});
  }
  float right = area.right() - 14;
  if (direct && !_typing) {
    // To call, or green: to go where the others already are.
    const bool there = inCall(_chat) || callIn(_chat);
    right -= 32;
    if (iconButton({Group::Write, 4}, {right, 7, 34, 34}, Icon::Phone,
                   there ? green_text : normal, {0, 0, 0, 0}, 4))
      phone();
    if (!_chat) return;  // the call takes its place
    right -= 12;
  }
  const float hints_width = _c.measure(keys, 13);
  _c.text(right - hints_width, 16, keys, 13, muted_text);
  _c.text(x, 13,
          fit(_chat_name, 17, right - hints_width - 20 - x, Font::Bold), 17,
          header, Font::Bold);
  _c.fill({area.x, top_bar - 1, area.w, 1}, divider);

  float bottom = area.bottom();
  if (_typing) {
    const Rect keys{area.x, bottom - keyboard_height, area.w, keyboard_height};
    drawKeyboard(keys);
    bottom = keys.y;
  }
  float tall = 44;
  if (!_draft.empty()) {
    const auto lines =
        draftLines(area.w - (_panel ? 24 : 32) - 46 - writing_left - 8).size();
    tall = 22 + 22.f * std::min<size_t>(lines, 4);
  }
  const Rect box{area.x + (_panel ? 12 : 16), bottom - tall - 24,
                 area.w - (_panel ? 24 : 32), tall};
  drawMessages({area.x, top_bar, area.w, box.y - 8 - top_bar});
  drawWriting(box);
  // Under the box: what is happening.
  const bool problem = !data.error.empty();
  const std::string state = problem        ? data.error
                            : data.sending ? tr("Sending...")
                            : focused({Group::Write, 5})
                                ? hints({{"A", tr("Send a screenshot")}})
                            : focused({Group::Write, 6})
                                ? hints({{"A", tr("Send a GIF")}})
                            : _typing      ? hints({{"+", tr("Send")},
                                                    {"Y", tr("Delete")},
                                                    {"X", tr("Space")},
                                                    {"L", "Aa"},
                                                    {"B", tr("Close")}})
                                           : "";
  _c.text(box.x + 4, box.bottom() + 4, fit(state, 13, box.w - 8), 13,
          problem ? Color{255, 150, 152} : muted_text);
  if (state.empty() && focused({Group::Write, 1})) {  // what is beside it
    _c.icon(Icon::Back, {box.x + 4, box.bottom() + 5, 14, 14}, muted_text);
    _c.text(box.x + 24, box.bottom() + 4,
            fit(tr("Send a picture or a GIF"), 13, box.w - 28), 13, muted_text);
  }

  if (_enter_chat) {
    _enter_chat = false;
    _focus = {Group::Write, 1};
  }
}

void View::write() {
  if (_panel) {
    _typing = true;
    _page = 0;
    _shift = _draft.empty();
    _focus = {Group::Keys, 14};  // in the middle
    return;
  }
  std::string text = _draft;
  if (!_backend.write(Language::fill(tr("Message in %1"), {_chat_name}), text)) return;
  _draft = text;
  sendDraft();
}

void View::sendDraft() {
  const std::string text = trimmed(_draft);
  if (text.empty()) return;
  _sending = text;
  _backend.sendChat(_chat, _sending, "");
  _draft.clear();
  _shift = true;
  _scroll[Group::Chat].offset = 1e9f;  // to the end
}

void View::type(const std::string &letter) {
  const size_t most = _gifs ? sizeof(IPCStruct::GifQuery::words) - 1
                            : IPCStruct::max_chat_bytes;
  if (words().size() + letter.size() > most) return;
  words() += letter;
  _shift = false;
}

void View::erase() {
  std::string &text = words();
  while (!text.empty()) {
    const auto last = static_cast<unsigned char>(text.back());
    text.pop_back();
    if ((last & 0xC0) != 0x80) break;
  }
  if (text.empty()) _shift = !_gifs;
}

void View::drawKeyboard(const Rect &area) {
  // Four rows of ten. Where our letters are not these, there is a page more.
  static constexpr const char *latin =
      "qwertyuiop asdfghjkl' zxcvbnm,.? @_:;!()-/&";
  const std::string local =
      tr("qwertyuiop asdfghjkl' zxcvbnm,.? @_:;!()-/&");
  const bool other = static_cast<unsigned char>(local[0]) >= 0x80;
  const std::string pages[] = {
      local, "1234567890 @#€&_-+()= *\"':;!?/\\% <>[]{}|~^$", latin};
  const int next_page = (_page + 1) % (other ? 3 : 2);
  _c.fill(area, sidebar);
  _c.fill({area.x, area.y, area.w, 1}, divider);
  const float gap = 4, side = 6;
  const float w = (area.w - side * 2 - gap * 9) / 10, h = 41;
  const auto key = [&](int index, const Rect &rect, const std::string &label,
                       Color background) {
    const Id id{Group::Keys, index};
    ring(id, rect, 5);
    _c.fill(rect, focused(id) ? Color{98, 101, 111} : background, 5);
    if (!label.empty())
      centered(label, rect.cx(), rect.cy() - 12,
               letter_bytes(static_cast<unsigned char>(label[0])) == label.size()
                   ? 19 : 15,
               header);
    return widget(id, rect);
  };
  constexpr Color light{70, 73, 81}, dark{53, 55, 61};
  float y = area.y + 8;
  std::string typed;
  int index = 0;
  size_t from = 0;
  for (int r = 0; r < 4; ++r, y += h + gap) {
    const size_t end = std::min(pages[_page].find(' ', from), pages[_page].size());
    const std::string row = pages[_page].substr(from, end - from);
    from = end + 1;
    float x = area.x + side;
    for (size_t i = 0; i < row.size(); x += w + gap, ++index) {
      const size_t bytes = letter_bytes(static_cast<unsigned char>(row[i]));
      std::string letter = row.substr(i, bytes);
      i += bytes;
      if (_shift) letter = upper(letter);
      if (key(index, {x, y, w, h}, letter, light)) typed = letter;
    }
  }
  const auto wide = [&](float from, float count) {
    return Rect{area.x + side + from * (w + gap), y, count * (w + gap) - gap, h};
  };
  const Rect shift = wide(0, 1.5f), space = wide(3, 4), back = wide(7, 1.5f),
             enter = wide(8.5f, 1.5f);
  if (key(100, shift, "", _shift ? accent : dark)) _shift = !_shift;
  _c.icon(Icon::Shift, {shift.cx() - 10, shift.cy() - 10, 20, 20}, header);
  if (key(101, wide(1.5f, 1.5f),
          next_page == 1 ? "123" : next_page == 2 || !other ? "abc" : "\u0430\u0431\u0432",
          dark))
    _page = next_page;
  if (key(102, space, tr("Space"), light)) typed = " ";
  if (key(103, back, "", dark)) erase();
  _c.icon(Icon::Backspace, {back.cx() - 11, back.cy() - 11, 22, 22}, header);
  if (key(104, enter, "", accent)) enterWords();
  _c.icon(_gifs ? Icon::Search : Icon::Send, {enter.cx() - 10, enter.cy() - 10, 20, 20}, white);

  if (_in.x) typed = " ";
  if (_in.y) erase();
  if (_in.l) _shift = !_shift;
  if (_in.r) _page = next_page;
  if (!typed.empty()) type(typed);
}

// ---------------------------------------------------------------- popup

void View::drawPopup() {
  const auto &all = now().members;
  const IPCStruct::DiscordMember *member = nullptr;
  for (size_t i = 0; i < std::min(all.size, std::size(all.items)); ++i)
    if (all.items[i].user.id == _popup_user) member = &all.items[i];
  if (!member) {  // gone in the meantime
    _popup_user = 0;
    return;
  }
  const Rect box = _popup_rect;
  _c.fill(box.grow(1), {62, 64, 70}, 9);
  _c.fill(box, floating, 8);
  avatar(member->user, {box.x + 16, box.y + 16, 52, 52});
  _c.text(box.x + 82, box.y + 20,
          fit(member->user.name, 18, box.w - 98, Font::Bold), 18, header,
          Font::Bold);
  _c.text(box.x + 82, box.y + 46,
          member->flags & Flag::Deafened ? tr("Sound off")
          : member->flags & Flag::Muted  ? tr("Microphone off")
                                         : tr("In voice"),
          14, muted_text);
  _c.fill({box.x + 12, box.y + 82, box.w - 24, 1}, {46, 48, 53});

  _c.text(box.x + 16, box.y + 94, tr("User volume"), 15, normal);
  const std::string value = percent(_popup_volume);
  _c.text(box.right() - 16 - _c.measure(value, 15, Font::Bold), box.y + 94,
          value, 15, header, Font::Bold);
  bool changed = slider({Group::Popup, 1},
                        {box.x + 22, box.y + 124, box.w - 44, 26},
                        _popup_volume, 0, 2, 0.05f);

  const Id id{Group::Popup, 2};
  const Rect row{box.x + 10, box.y + 168, box.w - 20, 44};
  ring(id, row, 4);
  _c.fill(row, focused(id) ? Color{40, 42, 47} : floating, 4);
  _c.text(row.x + 8, row.cy() - 10, tr("Silence for me"), 15, normal);
  const bool off = _popup_volume <= 0;
  const Rect check{row.right() - 32, row.cy() - 11, 22, 22};
  _c.fill(check, off ? accent : muted_text, 4);
  if (off)
    _c.icon(Icon::Check, check.grow(-2), white);
  else
    _c.fill(check.grow(-2), floating, 3);
  if (widget(id, row)) {
    if (!off) _popup_restore = _popup_volume;
    _popup_volume = off ? _popup_restore : 0;
    changed = true;
  }
  if (changed) {
    _pending_volumes[_popup_user] = {_time + 1.5, _popup_volume};
    _backend.setUserVolume(_popup_user, _popup_volume);
  }
}

// ---------------------------------------------------------------- settings

void View::drawSettings() {
  _c.fill({0, 0, width, height}, chat);
  if (!_panel) {
    _c.fill({0, 0, 360, height}, sidebar);
    _c.text(130, 60, upper(tr("User settings")), 13, muted_text, Font::Bold);
    _c.fill({120, 86, 220, 36}, selected, 4);
    _c.text(130, 93, tr("Voice and sound"), 17, header);
  }
  const Id out{Group::Settings, 5};
  const Rect exit = _panel ? Rect{14, height - 52, 220, 36} : Rect{120, 142, 220, 36};
  ring(out, exit, 4);
  _c.fill(exit, focused(out) ? hover : _panel ? chat : sidebar, 4);
  _c.text(exit.x + 10, exit.y + 7, tr("Sign out"), 17, red);
  if (widget(out, exit)) {
    _settings = false;
    _backend.signOut();
    return;
  }

  const float x = _panel ? 24 : 420, w = _panel ? width - 48 : 660;
  _c.text(x, 56, tr("Voice and sound"), 22, header, Font::Bold);
  const auto value = [&](PendingValue &pending, float current) {
    return pending.until > _time ? pending.value : current;
  };
  const auto row = [&](float y, int64_t key, const std::string &title,
                       const std::string &help, PendingValue &pending,
                       float current, float min, float max, float step,
                       float level) {
    float v = value(pending, current);
    _c.text(x, y, title, 13, muted_text, Font::Bold);
    const std::string shown = percent(v);
    _c.text(x + w - _c.measure(shown, 15, Font::Bold), y - 2, shown, 15, header,
            Font::Bold);
    const bool changed = slider({Group::Settings, key}, {x + 6, y + 26, w - 12, 28},
                                v, min, max, step, level);
    paragraph(help, x, y + 66, w, 14, muted_text);
    if (changed) pending = {_time + 1.5, v};
    return changed;
  };
  const float top = _panel ? 100 : 116, step = _panel ? 108 : 120;
  if (row(top, 1, upper(tr("Output volume")), tr("How loud you hear all the others."),
          _pending_output, now().output_volume, 0.1f, 2, 0.1f, -1))
    _backend.setOutputVolume(_pending_output.value);
  if (row(top + step, 2, upper(tr("Input volume")), tr("Makes your microphone louder."),
          _pending_gain, now().microphone_gain, 0.2f, 9.8f, 0.2f, -1))
    _backend.setMicrophoneGain(_pending_gain.value);
  // Voices are quiet numbers: the square root spreads them over the bar.
  const bool live = now().voice.state == VoiceState::Connected;
  if (row(top + 2 * step, 3, upper(tr("Microphone sensitivity")),
          live ? tr("The bar is your voice: it turns green when the others hear you.")
               : tr("Join a voice channel to see how loud your voice is."),
          _pending_threshold, std::sqrt(std::max(0.f, now().microphone_threshold)),
          0, 1, 0.01f,
          live ? std::sqrt(std::max(0.f, now().microphone_volume)) : 0))
    _backend.setMicrophoneThreshold(_pending_threshold.value *
                                    _pending_threshold.value);

  IPCStruct::Options options;
  options.notices = value(_pending_notices, now().options.notices) > 0.5f;
  options.sounds = value(_pending_sounds, now().options.sounds) > 0.5f;
  options.chats = chats();
  const auto toggle = [&](float y, int64_t key, const std::string &title,
                          const std::string &help, bool on) {
    const Id id{Group::Settings, key};
    const Rect line{x, y, w, 46};
    const bool pressed = widget(id, line);
    if (focused(id)) {
      ring(id, line, 6);
      _c.fill(line, hover, 6);
    }
    _c.text(x + 8, y + 3, title, 16, header);
    _c.text(x + 8, y + 24, fit(help, 13, w - 76), 13, muted_text);
    const Rect pill{x + w - 52, y + 11, 44, 24};
    _c.fill(pill, on ? green : Color{128, 132, 142}, 12);
    _c.fill({on ? pill.right() - 21 : pill.x + 3, pill.y + 3, 18, 18}, white, 9);
    return pressed;
  };
  const auto change = [&](bool &option, PendingValue &pending) {
    option = !option;
    pending = {_time + 1.5, option ? 1.f : 0.f};
    _backend.setOptions(options);
  };
  const float line = _panel ? 426 : 462, next = _panel ? 50 : 52;
  if (toggle(line, 6, tr("Notices over the game"),
             options.chats ? tr("Who joins your call, mentions you or writes to you")
                           : tr("Who joins your call or writes to you"),
             options.notices))
    change(options.notices, _pending_notices);
  if (toggle(line + next, 7, tr("Sounds"),
             tr("Calls, mentions, microphone and streams"), options.sounds))
    change(options.sounds, _pending_sounds);
  if (toggle(line + 2 * next, 8, tr("Text channels of servers"),
             tr("Direct messages are always there"), options.chats))
    change(options.chats, _pending_chats);

  if (!_panel) _c.text(x, 634, upper(tr("Volume of each person")), 13, muted_text, Font::Bold);
  if (!_panel)
    paragraph(
        tr("Choose a person below the channel, or their square in the call, "
           "and press A: from 0% to 200%. This console remembers it."),
        x, 656, w, 15, normal);

  const Id close{Group::Settings, 4};
  const Rect round = _panel ? Rect{width - 60, 40, 40, 40} : Rect{1160, 52, 42, 42};
  ring(close, round, 21);
  _c.fill(round, muted_text, 21);
  _c.fill(round.grow(-2), chat, 19);
  _c.icon(Icon::Close, round.grow(-11), muted_text);
  centered("B", round.cx(), round.bottom() + 5, 14, muted_text, Font::Bold);
  if (widget(close, round)) {
    _settings = false;
    _focus = {Group::Account, 3};
  }
}

// ---------------------------------------------------------------- sign in

// The code to read with the phone, or how far it went.
void View::drawPhone(float cx, float y, float w) {
  constexpr int square = 7, margin = 4;
  constexpr float side = (QrCode::size + 2 * margin) * square;
  const IPCStruct::PhoneSignIn &phone = _m->phone;
  const Rect box{std::round(cx - side / 2), y, side, side};
  if (phone.step == IPCStruct::PhoneStep::Ready) {
    if (_qr_text != phone.link) {
      _qr_text = phone.link;
      _qr.make(_qr_text);
    }
    _c.fill(box, white, 8);
    const float left = box.x + margin * square, top = box.y + margin * square;
    for (int row = 0; row < QrCode::size; ++row)
      for (int x = 0, end; x < QrCode::size; x = end) {
        for (end = x + 1; end < QrCode::size &&
                          _qr.dark(end, row) == _qr.dark(x, row);)
          ++end;
        if (_qr.dark(x, row))
          _c.fill({left + x * square, top + row * square,
                   static_cast<float>((end - x) * square), square},
                  floating);
      }
  } else {
    const bool scanned = phone.step == IPCStruct::PhoneStep::Scanned;
    const float bounce = scanned ? 0 : std::sin(_time * 4) * 6;
    _animating = _animating || !scanned;
    _c.fill(box, rail, 8);
    _c.icon(Icon::Logo, {box.cx() - 45, box.y + 70 + bounce, 90, 90}, accent);
    if (scanned)
      centered(fit(phone.name, 22, side - 32, Font::Bold), box.cx(),
               box.y + 186, 22, header, Font::Bold);
    centered(scanned ? tr("Confirm on the phone") : tr("Wait..."), box.cx(),
             box.y + (scanned ? 222 : 196), 17, muted_text);
  }
  const int size = _panel ? 15 : 14;
  y = box.bottom() + 16;
  centered(fit(tr("Sign in with your phone"), 20, w, Font::Bold), cx, y, 20,
           header, Font::Bold);
  y = paragraph(tr("In the settings of the Discord app choose to scan a QR "
                   "code, and point the phone here."),
                cx - w / 2, y + 32, w, size, normal, true);
  if (phone.error[0])
    paragraph(phone.error, cx - w / 2, y + 6, w, size, {250, 119, 124}, true);
  else
    paragraph(tr("It uses the account that is open on the phone."), cx - w / 2,
              y + 6, w, size, muted_text, true);
}

void View::drawSignIn() {
  _c.fill({0, 0, width, height}, accent);
  _c.fill({-160, 470, 760, 760}, {226, 38, 38}, 380);
  _c.fill({820, -340, 720, 720}, {255, 84, 80}, 360);
  const bool code = _m->needs_code;
  const float extra = _m->sign_in_error.empty() ? 0 : 70;
  const float card_height = (code ? 306.f : 386.f) + extra;
  // The code for the phone is on the right.
  const float wide = code ? 500 : 880, tall = code ? card_height : 520;
  const Rect whole{(width - wide) / 2, (height - tall) / 2 - 20, wide, tall};
  const Rect card{whole.x, whole.y + (tall - card_height) / 2, 500, card_height};
  _c.fill(whole, chat, 8);
  if (!code) drawPhone(whole.x + 674, whole.y + 32, 340);
  centered(code ? tr("Two-factor authentication") : tr("Welcome back!"), card.cx(),
           card.y + 30, 25, header, Font::Bold);
  centered(code ? tr("Write the code of your app or a backup code.")
                : tr("We are glad to see you again!"),
           card.cx(), card.y + 68, 16, muted_text);

  const auto field = [&](float y, int64_t key, const std::string &label,
                         std::string &value, bool secret,
                         const std::string &title) {
    const Id id{Group::Form, key};
    const Rect box{card.x + 32, y + 24, card.w - 64, 46};
    _c.text(box.x, y, label, 13, muted_text, Font::Bold);
    ring(id, box, 4);
    _c.fill(box, rail, 4);
    std::string shown = value;
    if (secret)
      shown = std::string(std::min<size_t>(value.size(), 40), '*');
    _c.text(box.x + 12, box.cy() - 11, fit(shown, 17, box.w - 24), 17, normal);
    if (widget(id, box)) value = _backend.keyboard(title, value, secret);
  };

  float y = card.y + 116;
  if (code) {
    field(y, 1, upper(tr("Code")), _code, false,
          tr("6 digits, or a backup code"));
    y += 92;
  } else {
    // A token is as good as a password: never show it.
    const bool token = _email.find('@') == std::string::npos;
    field(y, 1, upper(tr("E-mail or token")), _email, token && _email.size() > 20,
          tr("E-mail or token"));
    field(y + 88, 2, upper(tr("Password (empty with a token)")), _password, true,
          tr("Password"));
    y += 180;
  }
  const Rect submit{card.x + 32, y + 6, card.w - 64, 46};
  if (button({Group::Form, 3}, submit,
             _m->signing_in ? tr("Wait...") : code ? tr("Confirm") : tr("Sign in"),
             accent) &&
      !_m->signing_in) {
    if (code) {
      _backend.sendCode(_code);
      _code.clear();
    } else {
      _backend.signIn(_email, _password);
      _password.clear();
    }
  }
  if (!_m->sign_in_error.empty())
    paragraph(_m->sign_in_error, card.x + 32, y + 66, card.w - 64, 14,
              {250, 119, 124});
  centered(code ? hints({{"A", tr("Select")}, {"B", tr("Back")},
                         {"+", tr("Close")}})
                : hints({{"A", tr("Select")}, {"+", tr("Close")}}),
           width / 2, height - 40, 15, white);
}

void View::drawMessage(const std::string &title, const std::string &text,
                       const std::string &action,
                       const std::function<void()> &run, bool spinner) {
  _c.fill({0, 0, width, height}, chat);
  const float bounce = spinner ? std::sin(_time * 4) * 8 : 0;
  _animating = _animating || spinner;
  const float w = std::min(640.f, width - 48);
  const int size = _panel ? 19 : 24;
  _c.icon(Icon::Logo, {width / 2 - 60, 190 + bounce, 120, 120}, accent);
  centered(fit(title, size, w, Font::Bold), width / 2, 340, size, header,
           Font::Bold);
  const float y =
      paragraph(text, (width - w) / 2, 384, w, 17, muted_text, true);
  if (!action.empty() &&
      button({Group::Form, 9}, {width / 2 - 120, y + 24, 240, 46}, action,
             accent))
    run();
  centered(hints({{_panel ? "B" : "+", tr("Close")}}), width / 2, height - 40, 15,
           muted_text);
}

// ---------------------------------------------------------------- frame

void View::drawMain() {
  // Open the server of the call, or the first one.
  if (!chats() && _chat_server != IPCStruct::direct_messages) closeChat();
  if (!_server || (_server != IPCStruct::direct_messages &&
                   _m->servers_loaded && !server(_server))) {
    const int64_t current = inCall() ? now().voice.channel.serverId : 0;
    if (server(current) || current == IPCStruct::direct_messages)
      openServer(current);
    else if (!_m->servers.empty())
      openServer(_m->servers.front().id);
    if (_server && _focus.group == Group::Servers)
      _focus = {Group::Servers, _server};
  }
  if (_viewer.message) {
    if (_in.y) toggleMute();
    drawViewer();
    if (_viewer.message) return;
  }
  if (_album) {
    if (_in.y) toggleMute();
    drawAlbum();
    if (_album) return;
  }
  if (_gifs) {
    if (_in.y && !_typing) toggleMute();
    drawGifs();
    if (_gifs) return;
  }
  if (_chat && _panel) {
    if (!_typing) {
      if (_in.y) toggleMute();
      if (_in.x) write();
      if (_in.minus) minus();
    }
    drawChat({0, 0, width, height});
    return;
  }
  if (inCall() && _seen_call != now().voice.channel.id) {
    _seen_call = now().voice.channel.id;
    const int64_t where = now().voice.channel.serverId;
    if (server(where) || where == IPCStruct::direct_messages) openServer(where);
  } else if (!inCall()) {
    _seen_call = 0;
  }

  if (!_popup_user && !_settings) {
    const int step = _in.r ? 1 : _in.l ? -1 : 0;
    if (step && !_m->servers.empty()) {
      std::vector<int64_t> all;
      all.push_back(IPCStruct::direct_messages);
      for (const auto &entry : _m->servers) all.push_back(entry.id);
      const int count = static_cast<int>(all.size());
      int index = 0;
      for (int i = 0; i < count; ++i)
        if (all[i] == _server) index = i;
      const int64_t next = all[(index + step + count) % count];
      openServer(next);
      focusOn({Group::Servers, next});
    }
    if (_in.y) toggleMute();
    if (_in.x && _chat &&
        (_focus.group == Group::Chat || _focus.group == Group::Write))
      write();
    if (_in.minus) minus();
  }

  if (_settings) {
    drawSettings();
    return;
  }
  if (!_panel) drawContent();
  drawChannels();
  drawServers();
  if (_popup_user) drawPopup();
}

bool View::frame(const Input &input, const Model &model, double time) {
  _m = &model;
  _in = input;
  _last_time = _time;
  _time = time;
  _animating = false;

  // The account changed or the connection is new: that chat is not ours now.
  if (_chat && (!model.loaded || !model.module_ready ||
                !model.now.token_available))
    closeChat();
  chooseCard();
  if (_in.plus) {
    if (!_typing) return false;
    _in.plus = false;
    enterWords();
  }
  if (_typing) _in.minus = false;

  handleInput();
  if (_viewer.message && _in.b && !_card.channel) {
    closeViewer();
    _in.b = false;
  }
  if (_album && _in.b && !_card.channel) {
    closeAlbum();
    _in.b = false;
  }
  if (_gifs && _in.b && !_card.channel && !_typing) {
    closeGifs();
    _in.b = false;
  }
  if (_leave_chat || (_in.b && !_card.channel && _chat && !_typing &&
                      !_popup_user && !_settings &&
                      (_panel || _focus.group == Group::Chat ||
                       _focus.group == Group::Write))) {
    const int64_t channel = _chat;
    _leave_chat = false;
    _in.b = false;
    if (_panel) closeChat();
    _focus = {Group::Channels, channel};
  }
  if (_in.b) {
    if (_card.channel) {
      if (_card.kind == Card::Kind::Incoming) _ring_hidden = _card.channel;
      if (_card.kind == Card::Kind::Send) _to_send.clear();
      _ask_call = 0;
    } else if (_typing) {
      _typing = false;
      _focus = _gifs ? Id{Group::Leave, 2} : Id{Group::Write, 1};
    } else if (_popup_user) {
      _popup_user = 0;
    } else if (_settings) {
      _settings = false;
      _focus = {Group::Account, 3};
    } else if (_panel) {
      return false;
    } else if (model.needs_code) {
      _backend.cancelCode();
    } else if (_focus.group == Group::Tiles || _focus.group == Group::Call ||
               _focus.group == Group::Voice || _focus.group == Group::Account) {
      const auto last = _last_focus.find(Group::Channels);
      if (last != _last_focus.end()) focusOn(last->second);
    } else if (_focus.group == Group::Channels) {
      focusOn({Group::Servers, _server});
    }
  }
  if (!_popup_user && _focus.group == Group::Popup) _focus = _popup_return;

  _next_items.clear();
  _c.clip(nullptr);
  if (!model.loaded) {
    drawMessage(tr("Starting..."), "", "", {}, true);
  } else if (!model.module_ready) {
    drawMessage(tr("The background service does not answer"),
                tr("Restart the console. If it is not enough, install all "
                   "the files of Swiscord again."),
                "", {}, false);
  } else if (_panel && !model.now.token_available) {
    // The system keyboard does not open over a game: only with the phone.
    _c.fill({0, 0, width, height}, chat);
    drawPhone(width / 2, 40, width - 48);
    centered(hints({{"B", tr("Close")}}), width / 2, height - 40, 15,
             muted_text);
  } else if (!model.now.token_available || model.needs_code) {
    drawSignIn();
  } else if (!model.now.connected) {
    if (model.now.connecting)
      drawMessage(tr("Connecting to Discord"),
                  tr("With many servers it can take a few more seconds."), "",
                  {}, true);
    else
      drawMessage(tr("You are not connected"),
                  tr("Check that the console is connected to the Internet."),
                  tr("Connect"), [this]() { _backend.connect(); }, false);
  } else {
    drawMain();
    if (_card.channel) drawCard();
  }
  drawToast();

  // Keep the focus on something that exists.
  _items = _next_items;
  if (!item(_focus) || !allowed(_focus.group)) {
    const Group group = _focus.group;
    Id fallback;
    // The same block first, then the server bar, then anything.
    for (const Group wanted : {group, Group::Servers, Group::None})
      for (const auto &entry : _items)
        if (allowed(entry.id.group) && entry.visible &&
            fallback.group == Group::None &&
            (wanted == Group::None || entry.id.group == wanted) &&
            // The server that is open, not the private chats above it.
            (wanted != Group::Servers || !server(_server) ||
             entry.id.key == _server))
          fallback = entry.id;
    // The first channels appear a moment after the server is opened.
    if (fallback.group != Group::None) focusOn(fallback);
  }
  if (model.now.connected) placeFocus();
  return true;
}

}  // namespace Discord
