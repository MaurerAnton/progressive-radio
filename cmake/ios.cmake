# SPDX-License-Identifier: AGPL-3.0-only
# iOS cross-compilation configuration, OpenSSL port setup, and bundle
# metadata for the Apple iOS arm64 foundation build.

if(NOT IOS)
  return()
endif()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(PRADIO_IOS_BUNDLE_ID "org.progressiveradio.app" CACHE STRING
  "iOS application bundle identifier")
set(PRADIO_IOS_EXECUTABLE "progressive-radio" CACHE STRING
  "iOS application bundle executable name")
set(PRADIO_IOS_DEPLOYMENT_TARGET "16.0" CACHE STRING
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

# The CMakeLists.txt APPLE blocks call these macOS sanitizers; on iOS there
# are no macOS-specific arch flags to strip, so they are harmless no-ops.
function(pradio_sanitize_macos_openssl)
endfunction()

function(pradio_sanitize_macos_skiff_deps)
endfunction()

# Apple iOS frameworks linked into the audio/net foundation libraries.
set(PRADIO_IOS_FRAMEWORKS
  UIKit
  AudioToolbox
  CoreAudio
  AVFoundation
  Foundation
  QuartzCore
  CoreGraphics
  Metal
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
  <key>CFBundleVersion</key><string>${PRADIO_VERSION_SAID}</string>
  <key>CFBundleShortVersionString</key><string>${PROJECT_VERSION}</string>
  <key>CFBundleExecutable</key><string>${PRADIO_IOS_EXECUTABLE}</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleDevelopmentRegion</key><string>en</string>
  <key>LSRequiresIPhoneOS</key><true/>
  <key>UILaunchScreen</key><dict/>
  <key>UIRequiredDeviceCapabilities</key><array><string>arm64</string></array>
  <key>UISupportedInterfaceOrientations</key>
  <array>
    <string>UIInterfaceOrientationPortrait</string>
    <string>UIInterfaceOrientationLandscapeLeft</string>
    <string>UIInterfaceOrientationLandscapeRight</string>
  </array>
  <key>MinimumOSVersion</key><string>${PRADIO_IOS_DEPLOYMENT_TARGET}</string>
  <key>NSAppTransportSecurity</key><dict><key>NSAllowsArbitraryLoads</key><true/></dict>
</dict>
</plist>
")
