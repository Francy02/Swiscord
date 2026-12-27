cmake_minimum_required(VERSION 3.20)
project(swiscord VERSION 1.2.0 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(SWISCORD_AUTHOR "Francy02")
set(SWISCORD_VERSION ${PROJECT_VERSION})
add_compile_definitions(SWISCORD_VERSION="${SWISCORD_VERSION}")
# The programs must not say where they were built.
add_compile_options("-ffile-prefix-map=${CMAKE_BINARY_DIR}/="
        "-ffile-prefix-map=${CMAKE_SOURCE_DIR}/=")

include(cmake/switch-packages.cmake)
add_subdirectory(third_party)

# What talks to Discord, and what every program of ours shares.
file(GLOB core_sources CONFIGURE_DEPENDS core/src/*.cpp common/src/*.cpp)
list(FILTER core_sources EXCLUDE REGEX "/(dave_(session|crypto)|media_cryptor|phone_key)\\.cpp$")
add_library(core STATIC ${core_sources})
target_include_directories(core PUBLIC include)
target_link_libraries(core PUBLIC sleepy-discord wslay http-parser
        switch::mbedtls switch::zlib switch::libnx)

# A strange event of Discord is thrown away, and not the module with it. In app
# and panel a picture that finds no memory is given up, and nothing else.
target_compile_options(sleepy-discord PRIVATE -fexceptions)
target_compile_options(core PRIVATE -fexceptions)

# The interface: the same in the app and in the panel over the game.
file(GLOB ui_sources CONFIGURE_DEPENDS ui/src/*.cpp)
list(FILTER ui_sources EXCLUDE REGEX "/app\\.cpp$")
set_source_files_properties(ui/src/assets.s PROPERTIES
        COMPILE_OPTIONS "-I${CMAKE_SOURCE_DIR}/ui/assets"
        OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/ui/assets/Inter-500.ttf;${CMAKE_SOURCE_DIR}/ui/assets/Inter-700.ttf")
add_library(ui STATIC ${ui_sources} ui/src/assets.s)
target_include_directories(ui PUBLIC ui/src PRIVATE third_party/stb)
target_link_libraries(ui PUBLIC core switch::png)
target_compile_options(ui PUBLIC -fexceptions)

# What starts with the console: it starts the module, if there is memory for it.
add_executable(starter sysmodule/src/starter.cpp)
target_compile_options(starter PRIVATE -Os)
target_link_libraries(starter switch::libnx)
nx_module(starter starter.nsp ${CMAKE_SOURCE_DIR}/sysmodule/starter.json)

# The background module: connection, voice, notices and stream.
add_executable(sysmodule sysmodule/src/main.cpp sysmodule/src/ipc_server.cpp
        sysmodule/src/module_memory.cpp)
target_link_libraries(sysmodule ui)
nx_module(sysmodule sysmodule.nsp ${CMAKE_SOURCE_DIR}/sysmodule/sysmodule.json)

# The panel over the game.
add_executable(overlay overlay/src/main.cpp overlay/src/console.cpp)
target_link_libraries(overlay ui)
nx_overlay(overlay swiscord.ovl)

# The app: the applet behind the eShop button of the HOME menu (program
# 0100000000001042 since firmware 22.0.0).
add_executable(app app/src/main.cpp ui/src/app.cpp)
target_link_libraries(app ui)
nx_module(app swiscord_home.nsp ${CMAKE_SOURCE_DIR}/app/home.json)
