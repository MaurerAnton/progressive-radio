# SPDX-License-Identifier: AGPL-3.0-only
# iOS cross-compilation configuration, OpenSSL port setup, and bundle
# metadata for the Apple iOS arm64 foundation build.

if(NOT IOS)
  return()
endif()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(PRADIO_IOS_BUNDLE_ID "org.progressivesoftware.radio" CACHE STRING
  "iOS application bundle identifier")
set(PRADIO_IOS_EXECUTABLE "progressive-radio" CACHE STRING
  "iOS application bundle executable name")
set(PRADIO_IOS_DEPLOYMENT_TARGET "15.0" CACHE STRING
  "iOS deployment target")
if(CMAKE_OSX_DEPLOYMENT_TARGET)
  set(PRADIO_IOS_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}")
else()
  set(CMAKE_OSX_DEPLOYMENT_TARGET "${PRADIO_IOS_DEPLOYMENT_TARGET}")
endif()

# Locate the iPhoneOS SDK when the cache only carries the short name.
set(pradio_ios_sdk "${CMAKE_OSX_SYSROOT}")
if(NOT pradio_ios_sdk OR pradio_ios_sdk STREQUAL "iphoneos")
  execute_process(
    COMMAND xcrun --sdk iphoneos --show-sdk-path
    OUTPUT_VARIABLE pradio_ios_sdk
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
endif()

# iOS builds of OpenSSL use the ios64-xcrun target with the iPhoneOS SDK.
# Assembly is disabled so the port builds deterministically with any clang
# version and does not depend on perlasm output for iOS.
set(pradio_ios_cflags
  "-arch arm64 -miphoneos-version-min=${PRADIO_IOS_DEPLOYMENT_TARGET}")
if(pradio_ios_sdk)
  string(APPEND pradio_ios_cflags " -isysroot ${pradio_ios_sdk}")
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
    "no-asm"
    "--libdir=lib"
    "--openssldir=/etc/ssl"
    "no-shared"
    "no-apps"
    "no-tests"
    "no-docs"
    "-fPIC"
  CONFIGURE_CROSS
    "ios64-xcrun"
    "--cross-compile-prefix="
)

# Sanitize imported cmake-everywhere targets (such as openssl_*) that inherit
# dangling -arch or -isysroot flags after CMake deduplicates repeated tokens
# (CMAKE_C_FLAGS already passes -arch arm64 -isysroot <sdk>).
function(_pradio_ios_collect_targets dir out)
  get_property(found DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
  get_property(subdirectories DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach(subdirectory IN LISTS subdirectories)
    _pradio_ios_collect_targets("${subdirectory}" more)
    list(APPEND found ${more})
  endforeach()
  if(found)
    list(REMOVE_DUPLICATES found)
  endif()
  set(${out} "${found}" PARENT_SCOPE)
endfunction()

function(_pradio_ios_strip_stray_flags out)
  set(result "")
  set(skip_arch_value FALSE)
  set(skip_sysroot_value FALSE)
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
      if(skip_sysroot_value)
        set(skip_sysroot_value FALSE)
        if(tok MATCHES "iPhoneOS.*\\.sdk$" OR tok STREQUAL "iphoneos" OR tok STREQUAL "${pradio_ios_sdk}")
          continue()
        endif()
      endif()
      if(tok STREQUAL "-arch")
        set(skip_arch_value TRUE)
        continue()
      endif()
      if(tok STREQUAL "-isysroot")
        set(skip_sysroot_value TRUE)
        continue()
      endif()
      if(tok MATCHES "^(arm64|aarch64|x86_64)$")
        continue()
      endif()
      if(tok MATCHES "iPhoneOS.*\\.sdk$" OR tok STREQUAL "iphoneos" OR
         (pradio_ios_sdk AND tok STREQUAL "${pradio_ios_sdk}"))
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

function(pradio_sanitize_ios_targets pattern label)
  _pradio_ios_collect_targets("${CMAKE_SOURCE_DIR}" pradio_ios_targets)
  set(count 0)
  foreach(ios_target IN LISTS pradio_ios_targets)
    if(NOT ios_target MATCHES "${pattern}")
      continue()
    endif()
    get_target_property(ios_imported "${ios_target}" IMPORTED)
    get_target_property(ios_kind "${ios_target}" TYPE)
    if(ios_imported OR NOT ios_kind OR ios_kind STREQUAL "UTILITY")
      continue()
    endif()
    set(changed FALSE)
    if(NOT ios_kind STREQUAL "INTERFACE_LIBRARY")
      get_target_property(ios_opts "${ios_target}" COMPILE_OPTIONS)
      if(ios_opts)
        _pradio_ios_strip_stray_flags(ios_clean ${ios_opts})
        set_target_properties("${ios_target}" PROPERTIES COMPILE_OPTIONS "${ios_clean}")
        set(changed TRUE)
      endif()
    endif()
    get_target_property(ios_iface_opts "${ios_target}" INTERFACE_COMPILE_OPTIONS)
    if(ios_iface_opts)
      _pradio_ios_strip_stray_flags(ios_iface_clean ${ios_iface_opts})
      set_target_properties("${ios_target}" PROPERTIES INTERFACE_COMPILE_OPTIONS "${ios_iface_clean}")
      set(changed TRUE)
    endif()
    if(changed)
      math(EXPR count "${count} + 1")
    endif()
  endforeach()
  message(STATUS "progressive-radio: sanitized ${count} ${label} target(s) for iOS")
endfunction()

# The CMakeLists.txt APPLE blocks call these sanitizers right after OpenSSL
# and skiff port resolution.
function(pradio_sanitize_macos_openssl)
  pradio_sanitize_ios_targets("^openssl_" "OpenSSL")
endfunction()

function(pradio_sanitize_macos_skiff_deps)
  pradio_sanitize_ios_targets("^libjpeg-turbo_" "libjpeg-turbo")
endfunction()

function(cme_adapt_openssl source binary)
  pradio_sanitize_macos_openssl()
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
  cme_export_variable(OpenSSL OPENSSL_FOUND TRUE)
  cme_export_variable(OpenSSL OPENSSL_VERSION 3.5.8)
  cme_export_variable(OpenSSL OPENSSL_SSL_LIBRARY OpenSSL::SSL)
  cme_export_variable(OpenSSL OPENSSL_SSL_LIBRARIES OpenSSL::SSL)
  cme_export_variable(OpenSSL OPENSSL_CRYPTO_LIBRARY OpenSSL::Crypto)
  cme_export_variable(OpenSSL OPENSSL_CRYPTO_LIBRARIES OpenSSL::Crypto)
  cme_export_variable(OpenSSL OPENSSL_LIBRARIES "OpenSSL::SSL;OpenSSL::Crypto")
  cme_export_variable(OpenSSL OPENSSL_INCLUDE_DIR "${source}/include")
endfunction()

# Apple iOS frameworks linked into the audio/net foundation libraries.
set(PRADIO_IOS_FRAMEWORKS
  UIKit
  AudioToolbox
  CoreAudio
  AVFoundation
  Foundation
  MediaPlayer
  QuartzCore
  CoreGraphics
  Metal
  Security
  CACHE STRING "iOS frameworks linked into progressive-radio libraries")

add_library(pradio_ios_frameworks INTERFACE)
foreach(framework IN LISTS PRADIO_IOS_FRAMEWORKS)
  target_link_libraries(pradio_ios_frameworks INTERFACE
    "-framework ${framework}")
endforeach()

# Static SDL3 for iOS when the UI is enabled; software rendering only when
# PRADIO_GL is OFF.
if(PRADIO_UI)
  set(pradio_ios_sdl_options
    "SDL_SHARED OFF"
    "SDL_STATIC ON"
    "SDL_INSTALL OFF"
    "SDL_VULKAN OFF"
    "SDL_CAMERA OFF")
  if(NOT PRADIO_GL)
    list(APPEND pradio_ios_sdl_options "SDL_METAL OFF" "SDL_OPENGL OFF")
  endif()
  cme_options(sdl3 ${pradio_ios_sdl_options})
  set(CME_SYSTEM_SDL3 OFF)
  if(NOT PRADIO_GL)
    set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
    set(SDL_METAL OFF CACHE BOOL "" FORCE)
    set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
  endif()
endif()

# Generate the iOS Info.plist in the build tree for packaging into
# Payload/ProgressiveRadio.app inside the unsigned IPA.
set(PRADIO_IOS_INFO_PLIST "${CMAKE_BINARY_DIR}/ios/Info.plist" CACHE INTERNAL
  "Generated iOS Info.plist path")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/ios")
file(WRITE "${PRADIO_IOS_INFO_PLIST}" "<?xml version=\"1.0\" encoding=\"UTF-8\"?>
<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">
<plist version=\"1.0\">
<dict>
  <key>CFBundleName</key><string>Progressive Radio</string>
  <key>CFBundleDisplayName</key><string>Progressive Radio</string>
  <key>CFBundleIdentifier</key><string>${PRADIO_IOS_BUNDLE_ID}</string>
  <key>CFBundleIcons</key>
  <dict>
    <key>CFBundlePrimaryIcon</key>
    <dict>
      <key>CFBundleIconFiles</key>
      <array>
        <string>AppIcon180.png</string>
        <string>AppIcon120.png</string>
      </array>
    </dict>
  </dict>
  <key>CFBundleIcons~ipad</key>
  <dict>
    <key>CFBundlePrimaryIcon</key>
    <dict>
      <key>CFBundleIconFiles</key>
      <array>
        <string>AppIcon167.png</string>
        <string>AppIcon152.png</string>
      </array>
    </dict>
  </dict>
  <key>CFBundleVersion</key><string>${PROJECT_VERSION}</string>
  <key>CFBundleShortVersionString</key><string>${PROJECT_VERSION}</string>
  <key>CFBundleExecutable</key><string>${PRADIO_IOS_EXECUTABLE}</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleDevelopmentRegion</key><string>en</string>
  <key>LSRequiresIPhoneOS</key><true/>
  <key>UILaunchScreen</key><dict/>
  <key>UIRequiredDeviceCapabilities</key><array><string>arm64</string></array>
  <key>UIDeviceFamily</key>
  <array>
    <integer>1</integer>
    <integer>2</integer>
  </array>
  <key>UIRequiresFullScreen</key><false/>
  <key>UIBackgroundModes</key>
  <array>
    <string>audio</string>
  </array>
  <key>UISupportedInterfaceOrientations</key>
  <array>
    <string>UIInterfaceOrientationPortrait</string>
    <string>UIInterfaceOrientationLandscapeLeft</string>
    <string>UIInterfaceOrientationLandscapeRight</string>
  </array>
  <key>UISupportedInterfaceOrientations~ipad</key>
  <array>
    <string>UIInterfaceOrientationPortrait</string>
    <string>UIInterfaceOrientationPortraitUpsideDown</string>
    <string>UIInterfaceOrientationLandscapeLeft</string>
    <string>UIInterfaceOrientationLandscapeRight</string>
  </array>
  <key>MinimumOSVersion</key><string>${PRADIO_IOS_DEPLOYMENT_TARGET}</string>
  <key>NSAppTransportSecurity</key><dict><key>NSAllowsArbitraryLoads</key><true/></dict>
</dict>
</plist>
")
