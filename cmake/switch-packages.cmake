# Libraries of devkitPro, and how a program becomes something the console runs.
set(NX_LIBRARIES ${DEVKITPRO}/libnx/lib/libnx.a)
set(NX_INCLUDES ${DEVKITPRO}/libnx/include ${PORTLIBS}/include)

function(nx_library name)  # nx_library(<name> <archive>... [INCLUDE <folder>])
    cmake_parse_arguments(arg "" "INCLUDE" "" ${ARGN})
    add_library(switch::${name} INTERFACE IMPORTED GLOBAL)
    foreach (archive ${arg_UNPARSED_ARGUMENTS})
        if (NOT EXISTS ${PORTLIBS}/lib/${archive})
            message(FATAL_ERROR "Missing ${archive}: see README.md for the packages to install.")
        endif ()
        target_link_libraries(switch::${name} INTERFACE ${PORTLIBS}/lib/${archive})
    endforeach ()
    target_include_directories(switch::${name} INTERFACE ${PORTLIBS}/include ${arg_INCLUDE})
endfunction()

add_library(switch::libnx INTERFACE IMPORTED GLOBAL)
target_link_libraries(switch::libnx INTERFACE ${NX_LIBRARIES})
target_include_directories(switch::libnx SYSTEM INTERFACE ${NX_INCLUDES})
nx_library(mbedtls libmbedtls.a libmbedx509.a libmbedcrypto.a)
nx_library(opus libopus.a INCLUDE ${PORTLIBS}/include/opus)
nx_library(sodium libsodium.a)
nx_library(png libpng16.a libz.a)
nx_library(zlib libz.a)

foreach (tool elf2nro elf2nso nacptool npdmtool build_pfs0)
    find_program(${tool}_program ${tool} HINTS ${DEVKITPRO}/tools/bin REQUIRED)
endforeach ()

# A panel over the game (.ovl), with its name.
function(nx_overlay target file)
    set(out ${CMAKE_BINARY_DIR}/${file})
    add_custom_command(OUTPUT ${out}
            COMMAND ${nacptool_program} --create "Swiscord" "${SWISCORD_AUTHOR}" "${SWISCORD_VERSION}" ${out}.nacp
            COMMAND ${elf2nro_program} $<TARGET_FILE:${target}> ${out} --nacp=${out}.nacp
            DEPENDS ${target} VERBATIM)
    add_custom_target(${target}_package ALL DEPENDS ${out})
endfunction()

# A program that the system starts by itself (.nsp), with its permissions.
function(nx_module target file permissions)
    set(out ${CMAKE_BINARY_DIR}/${file})
    set(folder ${out}.files)
    add_custom_command(OUTPUT ${out}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${folder}
            COMMAND ${elf2nso_program} $<TARGET_FILE:${target}> ${folder}/main
            COMMAND ${npdmtool_program} ${permissions} ${folder}/main.npdm
            COMMAND ${build_pfs0_program} ${folder} ${out}
            DEPENDS ${target} ${permissions} VERBATIM)
    add_custom_target(${target}_package ALL DEPENDS ${out})
endfunction()
