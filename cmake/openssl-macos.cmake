# SPDX-License-Identifier: AGPL-3.0-only
# macOS OpenSSL port configuration.
#
# OpenSSL's Configure script infers the target from the build machine unless
# told explicitly. On an Apple Silicon host cross-compiling for x86_64 (and
# vice versa), that selects the wrong Darwin target. Declaring the target
# here guarantees the matching darwin64-* target is always passed, and
# disables assembly on x86_64 where nasm may be absent or mismatched.
#
# On x86_64, also disable SIMD in libjpeg-turbo so it does not require an
# x86_64 nasm assembler when built on an Apple Silicon host.

if(APPLE)
  set(pradio_openssl_arch "${CMAKE_OSX_ARCHITECTURES}")
  if(NOT pradio_openssl_arch)
    set(pradio_openssl_arch "${CMAKE_SYSTEM_PROCESSOR}")
  endif()
  string(TOLOWER "${pradio_openssl_arch}" pradio_openssl_arch_lower)
  if(pradio_openssl_arch_lower MATCHES "^(x86_64|amd64)$")
    set(pradio_openssl_target "darwin64-x86_64-cc")
    set(pradio_openssl_extra no-asm)
    cme_options(libjpeg-turbo "WITH_SIMD OFF")
  else()
    set(pradio_openssl_target "darwin64-arm64-cc")
    set(pradio_openssl_extra "")
  endif()

  cme_declare_port(
    NAME openssl
    PROVIDES OpenSSL openssl OPENSSL
    VERSION 3.5.8
    URL "https://github.com/openssl/openssl/releases/download/openssl-3.5.8/openssl-3.5.8.tar.gz"
    URL_HASH "SHA256=a8f84a39918ec6415ce765d9b429d313ba97b8143169c172e734b9514464f5b2"
    LICENSE Apache-2.0
    CONFIGURE Configure
    IMPORT make
    IMPORT_TARGETS
      "crypto=OpenSSL::Crypto"
      "ssl=OpenSSL::SSL"
    SYSTEM_PKGCONFIG
      "libcrypto:OpenSSL::Crypto"
      "libssl|openssl:OpenSSL::SSL"
    LINK_NAMES
      "crypto=OpenSSL::Crypto"
      "ssl=OpenSSL::SSL"
    TARGETS OpenSSL::SSL OpenSSL::Crypto
    CHECK_HEADER openssl/ssl.h
    CONFIGURE_ARGS
      ${pradio_openssl_target}
      ${pradio_openssl_extra}
      "--libdir=lib"
      "--openssldir=/etc/ssl"
      "no-shared"
      "no-apps"
      "no-tests"
      "no-docs"
      "-fPIC"
    CONFIGURE_CROSS
      "--cross-compile-prefix="
  )

  function(cme_adapt_openssl source binary)
    # Where its headers are, for whoever links it: the checkout's, and the
    # ones Configure made from templates beside the objects -- opensslv.h and
    # configuration.h among them, which every other header includes.
    set(built "${CMAKE_BINARY_DIR}/_cme/openssl-build")
    foreach(cme_openssl_target OpenSSL::SSL OpenSSL::Crypto)
      if(TARGET ${cme_openssl_target})
        get_target_property(cme_openssl_real ${cme_openssl_target} ALIASED_TARGET)
        if(NOT cme_openssl_real)
          set(cme_openssl_real ${cme_openssl_target})
        endif()
        target_include_directories(${cme_openssl_real} INTERFACE
          "$<BUILD_INTERFACE:${built}/include>" "$<BUILD_INTERFACE:${source}/include>")
      endif()
    endforeach()
    # What each archive calls that is not in it: libssl calls libcrypto, and
    # libcrypto calls the thread library and the dynamic loader (for its
    # providers and engines). A static archive says none of that itself.
    find_package(Threads REQUIRED)
    if(TARGET OpenSSL::SSL AND TARGET OpenSSL::Crypto)
      get_target_property(cme_openssl_ssl OpenSSL::SSL ALIASED_TARGET)
      if(NOT cme_openssl_ssl)
        set(cme_openssl_ssl OpenSSL::SSL)
      endif()
      target_link_libraries(${cme_openssl_ssl} INTERFACE OpenSSL::Crypto)
    endif()
    if(TARGET OpenSSL::Crypto)
      get_target_property(cme_openssl_crypto OpenSSL::Crypto ALIASED_TARGET)
      if(NOT cme_openssl_crypto)
        set(cme_openssl_crypto OpenSSL::Crypto)
      endif()
      target_link_libraries(${cme_openssl_crypto} INTERFACE Threads::Threads ${CMAKE_DL_LIBS})
    endif()
    # And what FindOpenSSL sets, for the projects that read variables.
    cme_export_variable(OpenSSL OPENSSL_FOUND TRUE)
    cme_export_variable(OpenSSL OPENSSL_VERSION 3.5.8)
    cme_export_variable(OpenSSL OPENSSL_SSL_LIBRARY OpenSSL::SSL)
    cme_export_variable(OpenSSL OPENSSL_SSL_LIBRARIES OpenSSL::SSL)
    cme_export_variable(OpenSSL OPENSSL_CRYPTO_LIBRARY OpenSSL::Crypto)
    cme_export_variable(OpenSSL OPENSSL_CRYPTO_LIBRARIES OpenSSL::Crypto)
    cme_export_variable(OpenSSL OPENSSL_LIBRARIES "OpenSSL::SSL;OpenSSL::Crypto")
    cme_export_variable(OpenSSL OPENSSL_INCLUDE_DIR "${source}/include")
  endfunction()
endif()
