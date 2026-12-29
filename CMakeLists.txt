# SPDX-License-Identifier: AGPL-3.0-only
cmake_minimum_required(VERSION 4.3.4 FATAL_ERROR)

# progressive-radio: a multi-platform internet radio player in C++26 modules.
#
#   pradio_core     the model, settings, theme, playlist, DSP and version
#   pradio_net      HTTP, TLS, streaming, directory and AI helpers
#   pradio_audio    audio decoding, playback engine, station probing, TTS
#   pradio_ui       the skiff Material 3 interface
#   pradio_app      the controller and program glue
#   progressive-radio  the executable, Android shared library, or web client
#
# Every dependency comes through cmake-everywhere: the machine's copy where
# it has one with what is needed, and a pinned source where it has not.
include(${CMAKE_CURRENT_LIST_DIR}/cmake/import-std.cmake)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT COMMAND cme_declare_port AND NOT CMAKE_PROJECT_TOP_LEVEL_INCLUDES)
  set(CMAKE_PROJECT_TOP_LEVEL_INCLUDES ${CMAKE_CURRENT_LIST_DIR}/cmake/get_cme.cmake)
endif()

project(progressive-radio VERSION 0.9.0 LANGUAGES C CXX)

# What version this is, said as its number and the commit it was made of:
# one number alone says nothing about which build a tester has, and every
# build of 0.1 is a different one. Asked of git here because a build is of a
# checkout; say it where it is known already, with -DPRADIO_REVISION.
if(NOT PRADIO_REVISION)
  # git asked for as a program, and not find_package(Git): cmake-everywhere
  # answers find_package, and answering one before the ports are declared
  # loads its own list of them first -- "the first place that names a port
  # is the place it comes from" -- which made sdl3 come from the registry
  # instead of from this project, and with it a released SDL with no
  # SDL3/SDL_nativeactivity.h in it at all.
  find_program(GIT_EXECUTABLE NAMES git)
  if(GIT_EXECUTABLE)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
      OUTPUT_VARIABLE pradio_revision OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET)
    if(pradio_revision)
      set(PRADIO_REVISION "${pradio_revision}" CACHE STRING
        "What version this is said to be of, after its number: the commit it was built from" FORCE)
    endif()
  endif()
endif()
if(PRADIO_REVISION)
  set(PRADIO_VERSION_SAID "${PROJECT_VERSION}-${PRADIO_REVISION}")
else()
  set(PRADIO_VERSION_SAID "${PROJECT_VERSION}")
endif()

# With libstdc++, clang 23.1.4 at least: before it, clang with libstdc++'s
# std module found no operator| for a range adaptor closure another imported
# module had made first, and every pipe had to be written in the call form.
# libc++ never had the trouble.
include(CheckCXXSymbolExists)
check_cxx_symbol_exists(__GLIBCXX__ "version" pradio_libstdcxx)
if(pradio_libstdcxx AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
   AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 23.1.4)
  message(FATAL_ERROR
    "progressive-radio with libstdc++ needs clang 23.1.4 or later; this is "
    "${CMAKE_CXX_COMPILER_VERSION}")
endif()

if(NOT COMMAND cme_provider)
  message(FATAL_ERROR
    "cmake-everywhere is not installed in this build, so nothing answers "
    "find_package. CMAKE_PROJECT_TOP_LEVEL_INCLUDES is only read by the "
    "top-level project() call: configure this directory, and not a "
    "subdirectory of it.")
endif()

# Keep direct requests distinct from requests made by the libraries themselves.
macro(pradio_find_package pradio_requested_package)
  set_property(GLOBAL APPEND PROPERTY PRADIO_ABOUT_PRIMARY_PACKAGES
    "${pradio_requested_package}")
  cme_find_package(${pradio_requested_package} ${ARGN})
endmacro()

# Native objects throughout the build: no link-time optimisation.
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

set(PRADIO_BROWSER OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
  set(PRADIO_BROWSER ON)
endif()

if(ANDROID)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  include(cmake/android.cmake)
elseif(WIN32)
  if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
  endif()
endif()

include(CMakeDependentOption)
cmake_dependent_option(PRADIO_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL}
  "NOT ANDROID;NOT Emscripten" OFF)
# The window: SDL3 and skiff, with Skia on GL.
option(PRADIO_UI "Build the window, and the progressive-radio program" ON)
option(PRADIO_GL "Draw on the GPU through OpenGL, besides in software" ON)
# Native AAC decoder on Linux desktop builds where no platform AAC codec is
# available. Android uses MediaCodec, macOS AudioToolbox, Windows Media
# Foundation, and the browser decodes through the platform audio element.
set(pradio_faad2_default OFF)
if(UNIX AND NOT APPLE AND NOT ANDROID AND NOT PRADIO_BROWSER)
  set(pradio_faad2_default ON)
endif()
option(PRADIO_FAAD2 "Decode AAC through FAAD2 on Linux desktop builds"
  ${pradio_faad2_default})
option(PRADIO_AUDIO_DEVICE "Enable SDL audio output" ${PRADIO_UI})
option(PRADIO_ENABLE_LLAMA_CPP "Bundle llama.cpp for on-device GGUF inference" OFF)

# Full BMIs outside a release build. There a view is not inline, and a
# reduced BMI leaves out the definition of a function that is not inline --
# also one whose deduced type is a class local to it. Clang 23 then recursed
# without end looking up names over that class in a unit importing it
# through another module. A full BMI keeps the definitions.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options($<$<AND:$<COMPILE_LANGUAGE:CXX>,$<NOT:$<CONFIG:Release>>>:-fno-modules-reduced-bmi>)
endif()

set(PRADIO_CONSTEXPR_STEPS 300000000 CACHE STRING
  "clang's -fconstexpr-steps for progressive-radio and the libraries under it")
foreach(family IN ITEMS ALEF KNOT SPLICE)
  set(${family}_CONSTEXPR_STEPS ${PRADIO_CONSTEXPR_STEPS} CACHE STRING
    "clang's -fconstexpr-steps, as progressive-radio sets it for the whole family")
endforeach()

# The flags that decide which copy of std a target is compiled against are
# given to what imports a library of modules, not to the whole build: the std
# target itself is built without them, so everything that imports a module is
# compiled against a std synthesized for its flags, one for all of them.
set(pradio_std_flags
  $<$<COMPILE_LANG_AND_ID:CXX,Clang,AppleClang>:-fconstexpr-steps=${PRADIO_CONSTEXPR_STEPS}>
  $<$<AND:$<COMPILE_LANG_AND_ID:CXX,Clang>,$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,23>>:-fno-experimental-new-constant-interpreter>)

# macOS OpenSSL and cross-arch overrides must be declared before the first
# find_package(), which loads cmake-everywhere's built-in port registry.
# iOS also uses Apple frameworks and needs its own cross-compilation port
# setup rather than the macOS host OpenSSL target.
if(APPLE AND NOT PRADIO_BROWSER)
  if(IOS)
    include(cmake/ios.cmake)
  else()
    include(cmake/openssl-macos.cmake)
  endif()
endif()

# splice, said before alef, knot and skiff: they ask for splice too, and the
# first request for it is the one that is built -- said after them, this pin
# would be passed over for theirs. splice is what the family shares.
cme_declare_port(NAME splice PROVIDES splice
  GITHUB_REPOSITORY j4niwzis/splice
  GIT_TAG 477464d7aa200fec2aebce5daed40a6dbcbb07b1
  VERSION 0.4.3
  LICENSE GPL-3.0-only
  TARGETS splice)
cme_options(splice "SPLICE_TESTS OFF" "SPLICE_CONSTEXPR_STEPS ${PRADIO_CONSTEXPR_STEPS}")
pradio_find_package(splice 0.4.3 REQUIRED)

# alef, which skiff lays text out with.
cme_declare_port(NAME alef PROVIDES alef
  GITHUB_REPOSITORY j4niwzis/alef
  GIT_TAG fffad9b65df34a79a38acea67555e6e6c5ce30a9
  VERSION 0.1.1
  LICENSE AGPL-3.0-only
  TARGETS alef)
cme_options(alef "ALEF_TESTS OFF" "ALEF_CONSTEXPR_STEPS ${PRADIO_CONSTEXPR_STEPS}")

# knot, with concrete writer frames and streaming raw JSON: what is not
# typed is kept as JSON text, no tree.
cme_declare_port(NAME knot PROVIDES knot
  GITHUB_REPOSITORY j4niwzis/knot
  GIT_TAG b40e838e9b39a1c49740f0bf49d0c942e27bf78f
  LICENSE AGPL-3.0-only)
pradio_find_package(knot REQUIRED)

# skiff: the UI toolkit; skiff-widgets: controls; skiff-framework: the
# window itself (SDL3 makes it, Skia draws into it).
cme_declare_port(NAME skiff PROVIDES skiff
  GITHUB_REPOSITORY j4niwzis/skiff
  GIT_TAG 8ca3e9ec27356592186070be9db17f0de4cc96c6
  VERSION 0.1.0
  LICENSE AGPL-3.0-only
  PATCHES "${CMAKE_CURRENT_LIST_DIR}/cmake/patches/skiff-scroll-at-end.patch")
cme_declare_port(NAME skiff-widgets PROVIDES skiff-widgets skiff_widgets
  GITHUB_REPOSITORY j4niwzis/skiff-widgets
  GIT_TAG eb795f57c2399c0b9ef8cb6075c4e3e75c8e7baa
  VERSION 0.1.0
  LICENSE AGPL-3.0-only)
cme_declare_port(NAME skiff-framework PROVIDES skiff-framework skiff_framework
  GITHUB_REPOSITORY j4niwzis/skiff-framework
  GIT_TAG 2d3dc66e8aa666971324661bd932b4a5d92f3700
  VERSION 0.1.0
  LICENSE AGPL-3.0-only
  PATCHES "${CMAKE_CURRENT_LIST_DIR}/cmake/patches/skiff-framework-script-fonts.patch"
          "${CMAKE_CURRENT_LIST_DIR}/cmake/patches/skiff-window-full-redraw.patch")

# skiff's components, as progressive-radio draws with them: the system's
# fonts read from their directory, text shaped by HarfBuzz and laid out by
# Unicode's rules, GL where asked for, and the codecs for station icons and
# pictures. WebP is left out: Skia's system-libwebp path links webpmux,
# which the libwebp port does not provide.
set(pradio_skiff_components fontmgr-directory text-shaping png jpeg gif)
if(PRADIO_GL)
  list(APPEND pradio_skiff_components gl)
endif()
set(pradio_skiff_options)
if(PRADIO_BROWSER)
  list(APPEND pradio_skiff_options "SKIFF_WEB ON" "SKIFF_EMSCRIPTEN_THREADS ON")
endif()
list(APPEND pradio_skiff_options "SKIFF_WEB_DOM memory")
if(NOT PRADIO_UI)
  set(pradio_skiff_components)
  list(APPEND pradio_skiff_options "SKIFF_UI OFF")
endif()
cme_options(skiff ${pradio_skiff_options})
cme_options(skiff-framework
  "SKIFF_FRAMEWORK_APP OFF"
  "SKIFF_FRAMEWORK_SITE OFF"
  "SKIFF_FRAMEWORK_WINDOW ON"
  "SKIFF_FRAMEWORK_PAGE OFF")

# FAAD2: AAC decoder on Linux desktop builds where no native codec exists.
if(PRADIO_FAAD2 AND NOT PRADIO_BROWSER)
  include(cmake/faad2.cmake)
  pradio_find_package(faad2 REQUIRED)
endif()

# OpenSSL is used on non-Windows native targets (Android uses the platform
# trust store but still links OpenSSL for TLS). Windows uses native WinHTTP
# and Winsock2 (net_windows.cc). The browser build uses Emscripten fetch.
if(NOT PRADIO_BROWSER AND NOT WIN32)
  pradio_find_package(OpenSSL REQUIRED)
  if(APPLE)
    pradio_sanitize_macos_openssl()
  endif()
endif()

# Audio codecs: minimp3, Opus, Vorbis, FLAC. On a page, no x86 intrinsics:
# Emscripten says its processor is x86, and opus built its SIMD paths into
# progressive-radio.wasm where they never run.
if(PRADIO_BROWSER)
  cme_options(opus "OPUS_DISABLE_INTRINSICS ON")
endif()
pradio_find_package(minimp3 REQUIRED)
pradio_find_package(Opus REQUIRED)
pradio_find_package(Vorbis REQUIRED)
pradio_find_package(FLAC REQUIRED)

# The platform overlay suffix for source selection. For foo.cc, a matching
# foo_<platform>.cc replaces the common file on that platform; a suffixed
# file with no common one stands alone. No source says #if about a platform
# where an overlay exists.
if(ANDROID)
  set(PRADIO_PLATFORM_SUFFIX android)
elseif(PRADIO_BROWSER)
  set(PRADIO_PLATFORM_SUFFIX web)
elseif(UNIX AND NOT APPLE)
  set(PRADIO_PLATFORM_SUFFIX freedesktop)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  set(PRADIO_PLATFORM_SUFFIX windows)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin" OR IOS)
  set(PRADIO_PLATFORM_SUFFIX macos)
else()
  set(PRADIO_PLATFORM_SUFFIX "")
endif()

# Resolve one source path against the platform overlay in the same directory.
function(pradio_overlay_source source out_var)
  set(${out_var} "" PARENT_SCOPE)
  if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
    return()
  endif()
  get_filename_component(dir "${source}" DIRECTORY)
  get_filename_component(stem "${source}" NAME_WE)
  get_filename_component(ext "${source}" EXT)
  set(chosen "${source}")
  if(PRADIO_PLATFORM_SUFFIX)
    if(dir)
      set(overlay "${dir}/${stem}_${PRADIO_PLATFORM_SUFFIX}${ext}")
    else()
      set(overlay "${stem}_${PRADIO_PLATFORM_SUFFIX}${ext}")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${overlay}")
      set(chosen "${overlay}")
    endif()
  endif()
  set(${out_var} "${chosen}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# pradio_core: the model, settings, palette, playlist, DSP and version.
# ---------------------------------------------------------------------------
add_library(pradio_core STATIC)
target_sources(pradio_core PUBLIC FILE_SET CXX_MODULES BASE_DIRS src
  FILES src/core.cc src/json.cc src/config.cc src/theme_palette.cc
        src/theme.cc src/playlist.cc src/dsp.cc src/audio/dsp_fx.cc
        src/scheduler.cc src/recordings.cc src/fingerprint.cc
        src/version.cc)
# The version string is compiled into this one file. A definition for every
# target would put the commit id on every compiler command line, and then
# each commit recompiles everything, the fetched libraries included.
target_sources(pradio_core PRIVATE src/version_impl.cc)
set_source_files_properties(src/version_impl.cc PROPERTIES
  COMPILE_DEFINITIONS "PRADIO_VERSION_STR=\"${PRADIO_VERSION_SAID}\"")
target_compile_features(pradio_core PUBLIC cxx_std_26)
target_compile_options(pradio_core PUBLIC ${pradio_std_flags})
target_link_libraries(pradio_core PUBLIC knot splice)

# ---------------------------------------------------------------------------
# pradio_net: HTTP, TLS, streaming, directory and AI helpers.
# ---------------------------------------------------------------------------
set(pradio_net_trust)
if(NOT PRADIO_BROWSER AND NOT WIN32)
  pradio_overlay_source(src/platform/trust.cc pradio_net_trust)
endif()
pradio_overlay_source(src/net.cc pradio_net_source)

add_library(pradio_net STATIC)
target_sources(pradio_net PUBLIC FILE_SET CXX_MODULES BASE_DIRS src
  FILES ${pradio_net_trust} ${pradio_net_source}
        src/stream.cc src/directory.cc src/audio_id.cc
        src/local_llm.cc src/agent.cc src/translate.cc)
# The optional embedded llama.cpp bridge is plain C++ (not a module unit),
# so it is compiled without module scanning even though it belongs to the
# module-bearing pradio_net target.
target_sources(pradio_net PRIVATE src/local_llm_impl.cc)
set_source_files_properties(src/local_llm_impl.cc PROPERTIES
  CXX_SCAN_FOR_MODULES OFF)
target_compile_features(pradio_net PUBLIC cxx_std_26)
target_compile_options(pradio_net PUBLIC ${pradio_std_flags})
target_link_libraries(pradio_net PUBLIC pradio_core)
if(PRADIO_ENABLE_LLAMA_CPP)
  include(cmake/llama.cmake)
  target_link_libraries(pradio_net PRIVATE llama)
  target_compile_definitions(pradio_net PRIVATE PRADIO_HAVE_LLAMA_CPP=1)
  set_source_files_properties(src/local_llm_impl.cc PROPERTIES
    COMPILE_DEFINITIONS "PRADIO_HAVE_LLAMA_CPP=1")
endif()
if(NOT PRADIO_BROWSER AND NOT WIN32)
  target_link_libraries(pradio_net PUBLIC OpenSSL::SSL OpenSSL::Crypto)
endif()
if(APPLE)
  target_link_libraries(pradio_net PUBLIC "-framework Security" "-framework CoreFoundation")
endif()
if(WIN32)
  target_link_libraries(pradio_net PUBLIC winhttp ws2_32)
endif()
# ---------------------------------------------------------------------------
# pradio_audio: decoding, playback engine, probing, autoswitch and TTS.
# ---------------------------------------------------------------------------
pradio_overlay_source(src/audio/decoder_aac.cc pradio_audio_aac)
pradio_overlay_source(src/audio/engine.cc pradio_audio_engine)
pradio_overlay_source(src/tts/backend.cc pradio_audio_tts)
if(IOS)
  # iOS sandboxes executables and has no /usr/bin/say; use the portable
  # fallback TTS backend instead of the macOS posix_spawn overlay.
  set(pradio_audio_tts "src/tts/backend.cc")
endif()

add_library(pradio_audio STATIC)
target_sources(pradio_audio PUBLIC FILE_SET CXX_MODULES BASE_DIRS src
  FILES ${pradio_audio_aac} src/audio/decoder.cc ${pradio_audio_engine}
        src/probe.cc src/autoswitch.cc ${pradio_audio_tts}
        src/tts/remote.cc src/tts/announcer.cc)
target_compile_features(pradio_audio PUBLIC cxx_std_26)
target_compile_options(pradio_audio PUBLIC ${pradio_std_flags})
target_link_libraries(pradio_audio PUBLIC pradio_net
  minimp3::minimp3 Opus::opus Vorbis::vorbisfile Vorbis::vorbis FLAC::FLAC)

if(PRADIO_FAAD2 AND NOT PRADIO_BROWSER)
  target_compile_definitions(pradio_audio PUBLIC PRADIO_HAVE_FAAD2)
  target_link_libraries(pradio_audio PUBLIC faad)
endif()
if(PRADIO_AUDIO_DEVICE AND NOT PRADIO_BROWSER)
  target_compile_definitions(pradio_audio PUBLIC PRADIO_HAVE_SDL_AUDIO)
endif()
if(ANDROID)
  target_link_libraries(pradio_audio PUBLIC mediandk)
elseif(APPLE)
  target_link_libraries(pradio_audio PUBLIC
    "-framework AudioToolbox" "-framework CoreFoundation")
  if(IOS AND TARGET pradio_ios_frameworks)
    target_link_libraries(pradio_audio PUBLIC pradio_ios_frameworks)
  endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  target_link_libraries(pradio_audio PUBLIC
    ws2_32 crypt32 ole32 mfplat mfuuid sapi wmcodecdspuuid advapi32 user32 bcrypt)
endif()

if(IOS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ios/ios_bridge.cc")
  # Pure C++26 module consumer exposing a C ABI bridge for the native iPadOS/iOS
  # UIKit application shell (src/ios/app_ios.m), avoiding any cross-compiler
  # libc++ ABI boundary between Homebrew LLVM 23 and Apple Clang.
  add_library(pradio_ios_bridge STATIC)
  target_sources(pradio_ios_bridge PRIVATE src/ios/ios_bridge.cc)
  target_compile_features(pradio_ios_bridge PUBLIC cxx_std_26)
  target_compile_options(pradio_ios_bridge PUBLIC ${pradio_std_flags})
  target_link_libraries(pradio_ios_bridge PUBLIC pradio_audio pradio_net pradio_core)
endif()

# ---------------------------------------------------------------------------
# SDL3, skiff, the UI and the program.
# ---------------------------------------------------------------------------
if(PRADIO_UI)
  # SDL's windowing systems on Linux, asked for before skiff-framework asks:
  # built without them, skiff-framework's ask for more would stop the
  # configure to run it again.
  set(pradio_sdl_features)
  if(NOT ANDROID AND NOT PRADIO_BROWSER)
    cme_platform_features(pradio_sdl_platform)
    if(pradio_sdl_platform STREQUAL "linux")
      set(pradio_sdl_features COMPONENTS x11 wayland)
    endif()
  endif()
  pradio_find_package(SDL3 REQUIRED ${pradio_sdl_features})
  if(ANDROID)
    # trust_android.cc and the Android TTS backend read SDL3's JNI and app
    # state entry points; pradio_net and pradio_audio need the include paths.
    if(TARGET pradio_net)
      target_link_libraries(pradio_net PUBLIC SDL3::SDL3)
    endif()
    if(TARGET pradio_audio)
      target_link_libraries(pradio_audio PUBLIC SDL3::SDL3)
    endif()
  endif()
  if(WIN32 AND NOT MSVC)
    include(cmake/windows-skia.cmake)
    pradio_configure_windows_skia()
  endif()
  pradio_find_package(skiff 0.1.0 COMPONENTS ${pradio_skiff_components} REQUIRED)
  if(WIN32 AND NOT MSVC)
    pradio_sanitize_windows_skia()
  elseif(APPLE AND NOT PRADIO_BROWSER)
    pradio_sanitize_macos_skiff_deps()
  endif()
  pradio_find_package(skiff-widgets 0.1.0 REQUIRED)
  pradio_find_package(skiff-framework 0.1.0 REQUIRED)

  if(ANDROID OR NOT PRADIO_BROWSER)
    target_link_libraries(pradio_audio PUBLIC SDL3::SDL3)
  endif()

  # Platform sources for the UI: source overlays in src/platform/, plus
  # standalone suffixed files (jni_android.cc on Android).
  file(GLOB pradio_platform_all CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/*.cc")
  set(pradio_ui_platform_sources)
  set(pradio_platform_overlay_regex
    "_(android|web|wasi|freedesktop|windows|macos)(_(android|web|wasi|freedesktop|windows|macos))*\\.cc$")
  foreach(source IN LISTS pradio_platform_all)
    get_filename_component(source_name "${source}" NAME)
    # trust belongs to pradio_net; runtime_android and playback_service_android
    # are plain JNI translation units linked directly into the Android program
    # target, not C++26 module units in pradio_ui.
    if(source_name MATCHES "^trust(_|\\.cc$)" OR
       source_name STREQUAL "runtime_android.cc" OR
       source_name STREQUAL "playback_service_android.cc")
      continue()
    endif()
    if(source_name MATCHES "${pradio_platform_overlay_regex}")
      if(PRADIO_PLATFORM_SUFFIX AND
         source_name MATCHES "_${PRADIO_PLATFORM_SUFFIX}(_|\\.cc$)")
        list(APPEND pradio_ui_platform_sources "${source}")
      endif()
    else()
      # Common file: include it unless a matching overlay replaces it.
      pradio_overlay_source("src/platform/${source_name}" chosen)
      if(chosen)
        list(APPEND pradio_ui_platform_sources
          "${CMAKE_CURRENT_SOURCE_DIR}/${chosen}")
      endif()
    endif()
  endforeach()
  list(REMOVE_DUPLICATES pradio_ui_platform_sources)

  set(pradio_ui_module_candidates
    src/app/requests.cc
    src/app/faces.cc
    src/ui/metrics.cc
    src/ui/icons.cc
    src/ui/components.cc
    src/ui/now_playing.cc
    src/ui/favorites.cc
    src/ui/explore.cc
    src/ui/ai_monitor.cc
    src/ui/settings.cc
    src/ui/window.cc
    src/ui.cc)
  set(pradio_ui_modules)
  foreach(candidate IN LISTS pradio_ui_module_candidates)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${candidate}")
      pradio_overlay_source("${candidate}" chosen)
      if(chosen)
        list(APPEND pradio_ui_modules "${chosen}")
      endif()
    endif()
  endforeach()
  set(pradio_ui_sources ${pradio_ui_modules} ${pradio_ui_platform_sources})
  list(REMOVE_DUPLICATES pradio_ui_sources)

  add_library(pradio_ui STATIC)
  target_sources(pradio_ui PUBLIC FILE_SET CXX_MODULES BASE_DIRS src
    FILES ${pradio_ui_sources})
  target_compile_features(pradio_ui PUBLIC cxx_std_26)
  target_compile_options(pradio_ui PUBLIC ${pradio_std_flags})
  if(NOT PRADIO_GL)
    target_compile_definitions(pradio_ui PUBLIC PRADIO_SOFTWARE_ONLY)
  endif()
  if(PRADIO_BROWSER)
    target_link_libraries(pradio_ui PUBLIC pradio_audio pradio_core
      skiff::skiff skiff::widgets skiff::browser)
  else()
    target_link_libraries(pradio_ui PUBLIC pradio_audio pradio_core
      skiff::skiff skiff::widgets skiff::window SDL3::SDL3)
  endif()
  if(APPLE AND NOT IOS AND NOT PRADIO_BROWSER)
    set(CMAKE_OBJC_COMPILER "${CMAKE_C_COMPILER}")
    enable_language(OBJC)
    target_sources(pradio_ui PRIVATE src/platform/media_macos.m)
    set_source_files_properties(src/platform/media_macos.m PROPERTIES
      COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(pradio_ui PUBLIC "-framework MediaPlayer" "-framework Foundation")
  elseif(UNIX AND NOT APPLE AND NOT ANDROID AND NOT PRADIO_BROWSER)
    target_link_libraries(pradio_ui PUBLIC ${CMAKE_DL_LIBS})
  elseif(WIN32)
    target_link_libraries(pradio_ui PUBLIC ole32 user32)
  endif()

  # The program's own part: what fills the screens from the model, and what
  # a control asks for.
  set(pradio_app_modules)
  foreach(candidate IN ITEMS src/app/controller.cc src/app/program.cc)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${candidate}")
      list(APPEND pradio_app_modules "${candidate}")
    endif()
  endforeach()
  add_library(pradio_app OBJECT)
  if(pradio_app_modules)
    target_sources(pradio_app PUBLIC FILE_SET CXX_MODULES BASE_DIRS src
      FILES ${pradio_app_modules})
  endif()
  target_compile_features(pradio_app PUBLIC cxx_std_26)
  target_compile_options(pradio_app PUBLIC ${pradio_std_flags})
  target_link_libraries(pradio_app PUBLIC pradio_ui pradio_core)

  # The program itself.
  if(PRADIO_BROWSER)
    add_executable(progressive-radio src/main.cc src/main_web.cc src/browser_host.cc)
    target_link_libraries(progressive-radio PRIVATE pradio_app pradio_ui pradio_core skiff::browser)
    include(cmake/browser.cmake)
  elseif(ANDROID)
    add_library(progressive-radio SHARED
      src/main.cc src/main_android.cc src/window_host.cc)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/runtime_android.cc")
      target_sources(progressive-radio PRIVATE src/platform/runtime_android.cc)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/playback_service_android.cc")
      target_sources(progressive-radio PRIVATE src/platform/playback_service_android.cc)
    endif()
    target_link_options(progressive-radio PRIVATE ${PRADIO_ANDROID_LINK_OPTIONS})
    target_link_libraries(progressive-radio PRIVATE pradio_app pradio_ui pradio_core log mediandk)
    # The same library, packaged as what a phone installs.
    include(cmake/android-apk.cmake)
    pradio_add_android_apk(progressive-radio)
  else()
    add_executable(progressive-radio
      src/main.cc src/main_desktop.cc src/window_host.cc)
    target_link_libraries(progressive-radio PRIVATE pradio_app pradio_ui pradio_core)
  endif()
  set_target_properties(progressive-radio PROPERTIES
    CXX_STANDARD 26 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  target_compile_options(progressive-radio PRIVATE ${pradio_std_flags})
endif()

if(PRADIO_TESTS)
  enable_testing()
  add_subdirectory(test)
endif()

# One std module in the whole build. Where two copies of it -- or of any
# module of the family -- meet in one unit, clang 23 mixes their declarations
# up and crashes. So every library of modules in the build gets the same
# standard and flags as progressive-radio's own: one set of flags, one std,
# each module built once.
function(pradio_targets_under dir out)
  get_property(found DIRECTORY ${dir} PROPERTY BUILDSYSTEM_TARGETS)
  get_property(subdirectories DIRECTORY ${dir} PROPERTY SUBDIRECTORIES)
  foreach(subdirectory IN LISTS subdirectories)
    pradio_targets_under(${subdirectory} more)
    list(APPEND found ${more})
  endforeach()
  set(${out} ${found} PARENT_SCOPE)
endfunction()
pradio_targets_under(${CMAKE_CURRENT_SOURCE_DIR} pradio_all_targets)
foreach(target IN LISTS pradio_all_targets)
  get_target_property(module_sets ${target} CXX_MODULE_SETS)
  get_target_property(imported ${target} IMPORTED)
  get_target_property(kind ${target} TYPE)
  if(NOT imported AND kind MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
    set_target_properties(${target} PROPERTIES
      INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  endif()
  if(NOT imported AND (module_sets OR
      (target MATCHES "^(pradio|progressive-radio)" AND kind MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")))
    set_target_properties(${target} PROPERTIES
      CXX_STANDARD 26 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  elseif(NOT imported AND NOT module_sets AND
      kind MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
    set_target_properties(${target} PROPERTIES
      CXX_SCAN_FOR_MODULES OFF CXX_MODULE_STD OFF)
  endif()
  if(module_sets AND NOT imported AND NOT target MATCHES "^(pradio|progressive-radio)")
    target_compile_options(${target} PUBLIC ${pradio_std_flags})
  endif()
endforeach()
