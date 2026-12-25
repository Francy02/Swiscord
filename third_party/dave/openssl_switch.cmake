# Minimal Horizon adaptations to the pinned OpenSSL source, not global libc
# stubs: Horizon has no POSIX uid/gid/setuid state or posix_memalign symbol.
# RSA keys are refused where OpenSSL has no generator of its own, even if it
# would not use it: here every random byte comes from the system, through
# RAND_METHOD (see core/src/dave_crypto.cpp).
function(replace_once filename before after)
    file(READ "${SOURCE_DIR}/${filename}" content)
    string(FIND "${content}" "${after}" patched)
    if(NOT patched EQUAL -1)
        return()
    endif()
    string(FIND "${content}" "${before}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "OpenSSL Switch patch does not match ${filename}")
    endif()
    string(REPLACE "${before}" "${after}" content "${content}")
    file(WRITE "${SOURCE_DIR}/${filename}" "${content}")
endfunction()
replace_once(crypto/uid.c
    "#if defined(OPENSSL_SYS_WIN32) || defined(OPENSSL_SYS_VXWORKS)"
    "#if defined(__SWITCH__) || defined(OPENSSL_SYS_WIN32) || defined(OPENSSL_SYS_VXWORKS)")
replace_once(crypto/mem.c
    "#if defined(_BSD_SOURCE) || (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200112L)"
    "#if !defined(__SWITCH__) && (defined(_BSD_SOURCE) || (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200112L))")
replace_once(crypto/rsa/rsa_sp800_56b_gen.c
    "{\n    if (rng == NULL)\n        return 0;\n#ifdef FIPS_MODULE"
    "{\n#ifndef __SWITCH__\n    if (rng == NULL)\n        return 0;\n#endif\n#ifdef FIPS_MODULE")
