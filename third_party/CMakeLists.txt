add_subdirectory(dave)

add_library(http-parser STATIC http-parser/http_parser.c)
target_include_directories(http-parser PUBLIC http-parser)

file(GLOB wslay_sources CONFIGURE_DEPENDS wslay/lib/*.c)
add_library(wslay STATIC ${wslay_sources})
target_compile_definitions(wslay PUBLIC HAVE_ARPA_INET_H WSLAY_VERSION="1.1.0")
target_include_directories(wslay PUBLIC wslay/lib/includes)
target_link_libraries(wslay PRIVATE switch::libnx)

file(GLOB sleepy_sources CONFIGURE_DEPENDS sleepy-discord/src/*.cpp)
add_library(sleepy-discord STATIC ${sleepy_sources})
target_include_directories(sleepy-discord PUBLIC sleepy-discord/include
        PRIVATE sleepy-discord/include/sleepy_discord)
target_compile_definitions(sleepy-discord PUBLIC
        SLEEPY_DISCORD_CMAKE SLEEPY_VOICE_ENABLED SLEEPY_ONE_THREAD
        SLEEPY_CUSTOM_SESSION SLEEPY_CUSTOM_UDP_CLIENT EXISTENT_OPUS
        EXISTENT_SODIUM SLEEPY_USE_HARD_CODED_GATEWAY)
target_link_libraries(sleepy-discord PUBLIC switch::opus switch::sodium swiscord_voice_crypto)
