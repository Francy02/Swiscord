# Compiles for the Nintendo Switch with devkitPro: devkitA64, libnx, portlibs.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(SWITCH TRUE)
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES DEVKITPRO)

if (NOT DEVKITPRO)
    if (NOT DEFINED ENV{DEVKITPRO})
        message(FATAL_ERROR "Install devkitPro and set DEVKITPRO.")
    endif ()
    set(DEVKITPRO "$ENV{DEVKITPRO}")
    if (WIN32)  # /c/devkitPro -> c:/devkitPro
        string(REGEX REPLACE "^/([a-zA-Z])/" "\\1:/" DEVKITPRO "${DEVKITPRO}")
    endif ()
endif ()
set(PORTLIBS ${DEVKITPRO}/portlibs/switch)

set(prefix ${DEVKITPRO}/devkitA64/bin/aarch64-none-elf-)
if (CMAKE_HOST_WIN32)
    set(suffix .exe)
endif ()
set(CMAKE_C_COMPILER ${prefix}gcc${suffix})
set(CMAKE_CXX_COMPILER ${prefix}g++${suffix})
set(CMAKE_ASM_COMPILER ${prefix}gcc${suffix})
set(CMAKE_AR ${prefix}gcc-ar${suffix} CACHE FILEPATH "")
set(CMAKE_RANLIB ${prefix}gcc-ranlib${suffix} CACHE FILEPATH "")

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH ${DEVKITPRO}/devkitA64 ${DEVKITPRO}/libnx ${PORTLIBS})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(machine "-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE")
set(CMAKE_C_FLAGS_INIT "${machine} -D__SWITCH__ -g -Wall -O2 -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_C_FLAGS_INIT} -fno-exceptions")
set(CMAKE_ASM_FLAGS_INIT "${machine} -D__SWITCH__ -x assembler-with-cpp")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-specs=${DEVKITPRO}/libnx/switch.specs")

# On Windows the compiler lists the files it reads as C:/..., which the make of
# devkitPro does not understand: let CMake look for them.
if (CMAKE_HOST_SYSTEM_NAME MATCHES "CYGWIN|MSYS")
    set(CMAKE_DEPENDS_USE_COMPILER FALSE)
endif ()
