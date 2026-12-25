#include <common/ipc_structures.hpp>

namespace IPCStruct {
void copy_text(char *out, size_t N, const std::string &name) {
  // A name that is too long must not be cut in the middle of a letter.
  size_t src = 0, dst = 0;
  while (src < name.size() && dst < N - 1) {
    const auto lead = static_cast<unsigned char>(name[src]);
    size_t bytes = lead < 0x80 ? 1 : lead >= 0xC2 && lead <= 0xDF ? 2 :
                   lead >= 0xE0 && lead <= 0xEF ? 3 :
                   lead >= 0xF0 && lead <= 0xF4 ? 4 : 0;
    bool valid = bytes != 0 && bytes <= name.size() - src;
    for (size_t i = 1; valid && i < bytes; ++i) {
      auto next = static_cast<unsigned char>(name[src + i]);
      valid = (next & 0xC0) == 0x80;
    }
    if (valid && bytes >= 3) {
      auto next = static_cast<unsigned char>(name[src + 1]);
      valid = !(lead == 0xE0 && next < 0xA0) && !(lead == 0xED && next >= 0xA0) &&
              !(lead == 0xF0 && next < 0x90) && !(lead == 0xF4 && next >= 0x90);
    }
    if (!valid) { out[dst++] = '?'; ++src; continue; }
    if (bytes > N - 1 - dst) break;
    std::memcpy(out + dst, name.data() + src, bytes);
    dst += bytes;
    src += bytes;
  }
  out[dst] = '\0';
}

namespace {
template <size_t N>
void copy_name(char (&out)[N], const std::string &name) {
  copy_text(out, N, name);
}

// Hashes end up in a URL and a file name: accept nothing else.
void copy_hash(char (&out)[image_hash_size], const std::string &hash) {
  out[0] = '\0';
  if (hash.size() >= image_hash_size) return;
  for (char c : hash)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '_')) return;
  std::memcpy(out, hash.c_str(), hash.size() + 1);
}
}  // namespace

Login create_login(const std::string &email, const std::string &password) {
  IPCStruct::Login login{};
  std::strncpy(login.email, email.c_str(), sizeof(login.email) - 1);
  std::strncpy(login.password, password.c_str(), sizeof(login.password) - 1);
  return login;
}

DiscordServer create_discord_server(const std::string &name, int64_t id,
                                    const std::string &icon) {
  IPCStruct::DiscordServer discord_server{};
  copy_name(discord_server.name, name);
  discord_server.id = id;
  copy_hash(discord_server.icon, icon);
  return discord_server;
}

DiscordChannel create_discord_channel(const std::string &name, int64_t serverId,
                                      int64_t id,
                                      IPCStruct::DiscordChannelType type,
                                      int32_t position, int64_t parentId) {
  IPCStruct::DiscordChannel discord_channel{};
  copy_name(discord_channel.name, name);
  discord_channel.serverId = serverId;
  discord_channel.id = id;
  discord_channel.type = type;
  discord_channel.position = position;
  discord_channel.parentId = parentId;
  return discord_channel;
}

DiscordUser create_discord_user(int64_t id, const std::string &name,
                                const std::string &avatar) {
  DiscordUser user{};
  user.id = id;
  copy_name(user.name, name);
  copy_hash(user.avatar, avatar);
  return user;
}

ChatMessage create_chat_message(int64_t id, const DiscordUser &author,
                                const std::string &text,
                                const std::string &reply, uint32_t flags) {
  ChatMessage message{};
  message.id = id;
  message.author = author;
  message.flags = flags;
  copy_text(message.reply, sizeof(message.reply), reply);
  if (text.size() < sizeof(message.text)) {
    copy_text(message.text, sizeof(message.text), text);
  } else {
    copy_text(message.text, sizeof(message.text) - 3, text);
    std::strcat(message.text, "...");
  }
  return message;
}
}  // namespace IPCStruct
