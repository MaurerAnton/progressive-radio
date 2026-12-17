# SPDX-License-Identifier: AGPL-3.0-only
# The Android build: the program as a shared library loaded by its own
# NativeActivity activity. What differs from a desktop build is said here,
# and nowhere else in the tree.

# NativeActivity runs on a small pthread stack: catch large startup locals
# before packaging something that crashes at function entry.
set_property(SOURCE src/main.cc APPEND PROPERTY COMPILE_OPTIONS
  -Wframe-larger-than=65536 -Werror=frame-larger-than)

# The generated toolchain deliberately uses CMAKE_SYSTEM_NAME=Linux; which
# Android ABI it builds for is read from android/abis.json, by the processor
# the toolchain says: the first word of the ABI's sysroot triple.
file(READ "${CMAKE_CURRENT_LIST_DIR}/../android/abis.json" pradio_abis)
string(JSON pradio_abi_count LENGTH "${pradio_abis}")
math(EXPR pradio_abi_last "${pradio_abi_count} - 1")
unset(PRADIO_ANDROID_ABI)
foreach(index RANGE ${pradio_abi_last})
  string(JSON abi MEMBER "${pradio_abis}" ${index})
  string(JSON triple GET "${pradio_abis}" ${abi} target triple)
  string(JSON sysroot_triple ERROR_VARIABLE none GET "${pradio_abis}" ${abi} target sysroot-triple)
  if(none)
    set(sysroot_triple "${triple}")
  endif()
  string(REGEX REPLACE "-.*$" "" processor "${sysroot_triple}")
  if(CMAKE_SYSTEM_PROCESSOR STREQUAL processor)
    set(PRADIO_ANDROID_ABI "${abi}")
  endif()
endforeach()
if(NOT DEFINED PRADIO_ANDROID_ABI)
  message(FATAL_ERROR
    "No Android ABI in android/abis.json is built for ${CMAKE_SYSTEM_PROCESSOR}")
endif()
set(PRADIO_ANDROID_ABI "${PRADIO_ANDROID_ABI}" CACHE STRING
  "The Android ABI this build produces a library for")

# AOSP's headers declare getentropy even below its introduction in API 28.
# Keep OpenSSL's kernel getrandom path for those older Android targets.
cme_declare_port(NAME openssl PATCHES
  "${CMAKE_CURRENT_LIST_DIR}/patches/openssl-android-getentropy.patch")

# The entry a NativeActivity needs: Android starts the activity itself, and
# SDL3 bridges it to the program. Upstream has released no SDL3 that carries
# that bridge, so this build asks for the fork that does, and is given
# Android's own NDK sources for the glue the activity thread is made of.
set(PRADIO_ANDROID_NATIVE_APP_GLUE
  "${MANDK_ROOT}/src/ndk/sources/android/native_app_glue"
  CACHE PATH "AOSP native_app_glue source directory")
set(PRADIO_ANDROID_SDL_SOURCE_DIR "" CACHE PATH "Optional local checkout of the native SDL fork")
set(pradio_sdl_source)
if(PRADIO_ANDROID_SDL_SOURCE_DIR)
  list(APPEND pradio_sdl_source SOURCE_DIR "${PRADIO_ANDROID_SDL_SOURCE_DIR}")
endif()
cme_declare_port(NAME sdl3 PROVIDES SDL3 sdl3 VERSION 3.5.0
  GITHUB_REPOSITORY j4niwzis/SDL GIT_TAG 91c08de87b43fdecc824464fcce15499ccbc7101
  PATCHES "${CMAKE_CURRENT_LIST_DIR}/patches/sdl-android-volume-keys.patch"
  ${pradio_sdl_source} LICENSE Zlib TARGETS SDL3::SDL3)
# Static, in libprogressive-radio.so: the DEX loads libprogressive-radio.so
# (sdl-native-dex --library), whose JNI_OnLoad is SDL's
# (android/exports.map). No camera is opened here, and the NDK made from
# Android's sources carries no camera headers either.
#
# Disable system iconv on Android: Bionic's API 28+ iconv() calls mbrtoc32(),
# which returns 0 on a NUL byte, so Emit() never advances src_buf and loops
# emitting UTF-16LE NULs until E2BIG; SDL_iconv_string() then doubles its
# heap buffer forever in native_activity::string() until OOM/ANR. Using SDL's
# built-in iconv avoids Bionic's bug completely.
cme_options(sdl3
  "SDL_ANDROID_NATIVE_ACTIVITY ON"
  "SDL_ANDROID_JAR OFF"
  "SDL_SHARED OFF"
  "SDL_STATIC ON"
  "SDL_INSTALL OFF"
  "SDL_VULKAN OFF"
  "SDL_CAMERA OFF"
  "SDL_SYSTEM_ICONV OFF"
  "SDL_LIBICONV OFF"
  "SDL_ANDROID_NATIVE_APP_GLUE ${PRADIO_ANDROID_NATIVE_APP_GLUE}")
# A system SDL3 does not carry this fork's entry point or generated bridge.
set(CME_SYSTEM_SDL3 OFF)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_SYSTEM_ICONV OFF CACHE BOOL "" FORCE)
set(SDL_LIBICONV OFF CACHE BOOL "" FORCE)

# Symbols hidden unless exported; libprogressive-radio.so exports
# android/exports.map.
string(APPEND CMAKE_C_FLAGS " -fvisibility=hidden")
string(APPEND CMAKE_CXX_FLAGS " -fvisibility=hidden -fvisibility-inlines-hidden")

# The link options of an Android library: 16 KB pages, nothing undefined,
# only android/exports.map exported, and a build ID for symbolization.
set(PRADIO_ANDROID_LINK_OPTIONS
  "LINKER:-z,max-page-size=16384"
  "LINKER:--no-undefined"
  "LINKER:--version-script=${CMAKE_CURRENT_LIST_DIR}/../android/exports.map"
  "LINKER:--build-id=sha1")
