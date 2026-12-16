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
    # CMake resets CMAKE_SYSTEM_PROCESSOR to the host processor during
    # project() on non-cross macOS builds; override it here so Skia's GN
    # generator, libpng, and audio codecs all target x86_64.
    set(CMAKE_SYSTEM_PROCESSOR "x86_64")
    set(pradio_openssl_target "darwin64-x86_64-cc")
    set(pradio_openssl_extra no-asm)
    set(pradio_libjpeg_options
      "WITH_SIMD OFF"
      "CMAKE_OSX_ARCHITECTURES x86_64"
      "CMAKE_SYSTEM_PROCESSOR x86_64")
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
      list(APPEND pradio_libjpeg_options
        "CMAKE_OSX_DEPLOYMENT_TARGET ${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif()
    cme_options(libjpeg-turbo ${pradio_libjpeg_options})
  else()
    set(pradio_openssl_target "darwin64-arm64-cc")
    set(pradio_openssl_extra "")
    set(pradio_libjpeg_options "CMAKE_OSX_ARCHITECTURES arm64")
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
      list(APPEND pradio_libjpeg_options
        "CMAKE_OSX_DEPLOYMENT_TARGET ${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif()
    cme_options(libjpeg-turbo ${pradio_libjpeg_options})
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

  function(_pradio_macos_collect_targets dir out)
    get_property(found DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    get_property(subdirectories DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory IN LISTS subdirectories)
      _pradio_macos_collect_targets("${subdirectory}" more)
      list(APPEND found ${more})
    endforeach()
    if(found)
      list(REMOVE_DUPLICATES found)
    endif()
    set(${out} "${found}" PARENT_SCOPE)
  endfunction()

  function(_pradio_macos_strip_stray_arch out)
    set(result "")
    set(skip_arch_value FALSE)
    foreach(opt IN LISTS ARGN)
      if(NOT opt)
        continue()
      endif()
      set(prefix "")
      set(wrap FALSE)
      set(body "${opt}")
      if(body MATCHES "^\\$<\\$<COMPILE_LANGUAGE:([^>]+)>:(.*)>$")
        set(lang "${CMAKE_MATCH_1}")
        set(body "${CMAKE_MATCH_2}")
        set(prefix "$<$<COMPILE_LANGUAGE:${lang}>:")
        set(wrap TRUE)
      endif()
      set(is_shell FALSE)
      if(body MATCHES "^SHELL:(.*)$")
        set(is_shell TRUE)
        set(body "${CMAKE_MATCH_1}")
      endif()
      if(is_shell)
        separate_arguments(tokens UNIX_COMMAND "${body}")
      else()
        set(tokens "${body}")
      endif()
      set(kept "")
      foreach(tok IN LISTS tokens)
        if(tok STREQUAL "")
          continue()
        endif()
        if(skip_arch_value)
          set(skip_arch_value FALSE)
          if(tok MATCHES "^(arm64|aarch64|x86_64)$")
            continue()
          endif()
        endif()
        if(tok STREQUAL "-arch")
          set(skip_arch_value TRUE)
          continue()
        endif()
        if(tok MATCHES "^(arm64|aarch64|x86_64)$")
          continue()
        endif()
        list(APPEND kept "${tok}")
      endforeach()
      foreach(k IN LISTS kept)
        if(wrap)
          list(APPEND result "${prefix}SHELL:${k}>")
        elseif(is_shell)
          list(APPEND result "SHELL:${k}")
        else()
          list(APPEND result "${k}")
        endif()
      endforeach()
    endforeach()
    set(${out} "${result}" PARENT_SCOPE)
  endfunction()

  # Sanitize imported cmake-everywhere targets (such as openssl_* and
  # libjpeg-turbo_*) that may inherit dangling -arch flags or orphaned arch
  # tokens when probed under cross-architecture macOS builds.
  function(pradio_sanitize_macos_targets pattern label)
    _pradio_macos_collect_targets("${CMAKE_SOURCE_DIR}" pradio_mac_targets)
    set(count 0)
    foreach(mac_target IN LISTS pradio_mac_targets)
      if(NOT mac_target MATCHES "${pattern}")
        continue()
      endif()
      get_target_property(mac_imported "${mac_target}" IMPORTED)
      get_target_property(mac_kind "${mac_target}" TYPE)
      if(mac_imported OR NOT mac_kind OR mac_kind STREQUAL "UTILITY")
        continue()
      endif()
      set(changed FALSE)
      if(NOT mac_kind STREQUAL "INTERFACE_LIBRARY")
        get_target_property(mac_opts "${mac_target}" COMPILE_OPTIONS)
        if(mac_opts)
          _pradio_macos_strip_stray_arch(mac_clean ${mac_opts})
          set_target_properties("${mac_target}" PROPERTIES COMPILE_OPTIONS "${mac_clean}")
          set(changed TRUE)
        endif()
      endif()
      get_target_property(mac_iface_opts "${mac_target}" INTERFACE_COMPILE_OPTIONS)
      if(mac_iface_opts)
        _pradio_macos_strip_stray_arch(mac_iface_clean ${mac_iface_opts})
        set_target_properties("${mac_target}" PROPERTIES INTERFACE_COMPILE_OPTIONS "${mac_iface_clean}")
        set(changed TRUE)
      endif()
      if(changed)
        math(EXPR count "${count} + 1")
      endif()
    endforeach()
    message(STATUS "progressive-radio: sanitized ${count} ${label} target(s) for macOS")
  endfunction()

  # Standalone sanitizer called right after find_package(OpenSSL) so it is
  # never shadowed when cmake-everywhere loads its built-in openssl port file.
  function(pradio_sanitize_macos_openssl)
    pradio_sanitize_macos_targets("^openssl_" "OpenSSL")
  endfunction()

  # Called after find_package(skiff) to sanitize cmake_import targets such as
  # libjpeg-turbo_*.
  function(pradio_sanitize_macos_skiff_deps)
    pradio_sanitize_macos_targets("^libjpeg-turbo_" "libjpeg-turbo")
  endfunction()

  function(cme_adapt_openssl source binary)
    pradio_sanitize_macos_openssl()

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
