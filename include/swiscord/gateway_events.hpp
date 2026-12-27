#pragma once

#include <string>

inline bool swiscord_gateway_event(const std::string &event) {
  return event == "READY" || event == "RESUMED" ||
         event == "GUILD_CREATE" || event == "GUILD_UPDATE" ||
         event == "GUILD_DELETE" || event == "GUILD_MEMBERS_CHUNK" || event == "CHANNEL_CREATE" ||
         event == "CHANNEL_UPDATE" || event == "CHANNEL_DELETE" ||
         event == "VOICE_STATE_UPDATE" || event == "VOICE_SERVER_UPDATE" ||
         event == "STREAM_CREATE" || event == "STREAM_SERVER_UPDATE" ||
         event == "STREAM_DELETE" || event == "USER_SETTINGS_UPDATE" ||
         event == "CALL_CREATE" || event == "CALL_UPDATE" ||
         event == "CALL_DELETE";
}
