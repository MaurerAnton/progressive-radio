# SPDX-License-Identifier: AGPL-3.0-only
# Windows MinGW Clang adjustments for Skia targets created by cmake-everywhere.
#
# Skia's GN build assumes that every Windows build uses MSVC or clang-cl.
# When cmake-everywhere imports Skia's GN description into CMake on a MinGW
# Clang toolchain, the resulting skia_* targets carry MSVC-only compiler
# flags, Visual Studio and Windows SDK include/library directories, and
# *.lib library names. This file configures Skia's GN build appropriately
# and sanitizes the imported targets so MinGW Clang builds Skia cleanly and
# Skia's internal flags never leak into skiff or C++26 module units.

# Recursively collect all build-system targets under a directory tree.
function(_pradio_win_collect_targets dir out)
  get_property(found DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
  get_property(subdirectories DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach(subdirectory IN LISTS subdirectories)
    _pradio_win_collect_targets("${subdirectory}" more)
    list(APPEND found ${more})
  endforeach()
  if(found)
    list(REMOVE_DUPLICATES found)
  endif()
  set(${out} "${found}" PARENT_SCOPE)
endfunction()

# Ask Skia's GN build not to generate Windows DirectWrite/GDI font managers:
# skiff uses Skia's fontmgr-directory backend over FreeType on all platforms.
function(pradio_configure_windows_skia)
  set(existing "${CME_GN_ARGS_skia}")
  list(APPEND existing
    "skia_enable_fontmgr_win=false"
    "skia_enable_fontmgr_win_gdi=false")
  list(REMOVE_DUPLICATES existing)
  set(CME_GN_ARGS_skia "${existing}" PARENT_SCOPE)
  if(DEFINED CACHE{CME_GN_ARGS_skia})
    set(CME_GN_ARGS_skia "${existing}" CACHE STRING
      "GN arguments for the skia port" FORCE)
  endif()
endfunction()

# Return TRUE in out when a path points into Visual Studio or a Windows SDK.
function(_pradio_win_is_msvc_path path out)
  string(TOLOWER "${path}" low)
  set(pattern "microsoft visual studio|windows kits|/msvc(/|>|$)|\\\\msvc(\\\\|>|$)|/ucrt(/|>|$)|/um(/|>|$)|/winrt(/|>|$)|\\\\ucrt(\\\\|>|$)|\\\\um(\\\\|>|$)|\\\\winrt(\\\\|>|$)")
  if(low MATCHES "${pattern}")
    set(${out} TRUE PARENT_SCOPE)
  else()
    set(${out} FALSE PARENT_SCOPE)
  endif()
endfunction()

# Remove Visual Studio and Windows SDK paths from a path list.
function(_pradio_win_filter_paths out)
  set(result "")
  foreach(entry IN LISTS ARGN)
    if(NOT entry)
      continue()
    endif()
    _pradio_win_is_msvc_path("${entry}" is_msvc)
    if(is_msvc)
      continue()
    endif()
    list(APPEND result "${entry}")
  endforeach()
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# Translate one compiler flag token from MSVC to MinGW Clang.
# out_tokens receives the replacement token list; out_state is "imsvc" when
# the token is a standalone -imsvc whose following path item must be skipped.
function(_pradio_win_translate_compile_token tok out_tokens out_state)
  set(out "")
  set(state "")
  if(tok STREQUAL "")
    set(${out_tokens} "" PARENT_SCOPE)
    set(${out_state} "" PARENT_SCOPE)
    return()
  endif()

  if(tok STREQUAL "-imsvc")
    set(${out_tokens} "" PARENT_SCOPE)
    set(${out_state} "imsvc" PARENT_SCOPE)
    return()
  endif()
  if(tok MATCHES "^-imsvc.+$")
    set(${out_tokens} "" PARENT_SCOPE)
    set(${out_state} "" PARENT_SCOPE)
    return()
  endif()

  string(TOLOWER "${tok}" low)

  # Drop MSVC-only compiler flags.
  if(low MATCHES "^(/wd[0-9]+|/we[0-9]+|/wl[0-9]+|/w[0-4]|/wx-?|/utf-8|/fp:.*|/o[12dxs]|/oy-?|/ob[0-3]|/oi|/ot|/os|/zc:.*|/eh.*|/gs-?|/gy-?|/fs|/z[7i]|/m[td]d?|/gf-?|/gm-?|/mp[0-9]*|/nologo|/showincludes|/tp|/tc|/permissive-?|/gw|/brepro|/diagnostics:.*|/clang:.*)$")
    set(${out_tokens} "" PARENT_SCOPE)
    set(${out_state} "" PARENT_SCOPE)
    return()
  endif()

  # --target=arm64-windows (and similar MSVC-style triples) must not
  # override llvm-mingw's GNU ABI triple.
  if(low MATCHES "^--target=.*-windows$")
    set(${out_tokens} "" PARENT_SCOPE)
    set(${out_state} "" PARENT_SCOPE)
    return()
  endif()

  # Translate MSVC flags that have direct GNU/Clang equivalents.
  if(low STREQUAL "/arch:avx512")
    set(out "-march=x86-64-v4")
  elseif(low STREQUAL "/arch:avx2")
    set(out "-march=x86-64-v3")
  elseif(low STREQUAL "/arch:avx")
    set(out "-mavx")
  elseif(low STREQUAL "/arch:sse2")
    set(out "-msse2")
  elseif(low STREQUAL "/w")
    set(out "-w")
  elseif(low STREQUAL "/bigobj")
    set(out "-Wa,-mbig-obj")
  elseif(low STREQUAL "/std:c++23" OR low STREQUAL "/std:c++latest")
    set(out "-std=c++23")
  elseif(low STREQUAL "/std:c++20")
    set(out "-std=c++20")
  elseif(low STREQUAL "/std:c++17")
    set(out "-std=c++17")
  elseif(low STREQUAL "/std:c11")
    set(out "-std=c11")
  elseif(low STREQUAL "/std:c17")
    set(out "-std=c17")
  elseif(low STREQUAL "/gr-")
    set(out "-fno-rtti")
  elseif(low STREQUAL "/gr")
    set(out "-frtti")
  elseif(tok MATCHES "^/FI(.+)$")
    set(hdr "${CMAKE_MATCH_1}")
    set(out "-include;${hdr}")
  elseif(low STREQUAL "/fi")
    set(out "-include")
  elseif(tok MATCHES "^/I(.+)$")
    set(inc "${CMAKE_MATCH_1}")
    set(out "-I${inc}")
  elseif(tok MATCHES "^/D(.+)$")
    set(def "${CMAKE_MATCH_1}")
    set(out "-D${def}")
  else()
    set(out "${tok}")
  endif()
  set(${out_tokens} "${out}" PARENT_SCOPE)
  set(${out_state} "${state}" PARENT_SCOPE)
endfunction()

# Rewrite a COMPILE_OPTIONS list, preserving SHELL: and generator-expression
# wrappers while translating or dropping MSVC flags.
function(_pradio_win_rewrite_compile_options out)
  set(result "")
  set(expect_imsvc_path FALSE)
  foreach(opt IN LISTS ARGN)
    if(NOT opt)
      continue()
    endif()
    if(expect_imsvc_path)
      set(expect_imsvc_path FALSE)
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

    foreach(tok IN LISTS tokens)
      if(tok STREQUAL "")
        continue()
      endif()
      if(expect_imsvc_path)
        set(expect_imsvc_path FALSE)
        continue()
      endif()
      _pradio_win_translate_compile_token("${tok}" mapped state)
      if(state STREQUAL "imsvc")
        set(expect_imsvc_path TRUE)
      endif()
      foreach(new_tok IN LISTS mapped)
        if(wrap)
          list(APPEND result "${prefix}${new_tok}>")
        else()
          list(APPEND result "${new_tok}")
        endif()
      endforeach()
    endforeach()
  endforeach()
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# Return TRUE in out when a linker flag is an MSVC-style /... flag.
function(_pradio_win_is_msvc_link_flag tok out)
  string(TOLOWER "${tok}" low)
  set(pattern "^(/debug(:[a-z0-9]+)?|/opt:[a-z0-9_,-]+|/incremental(:[a-z0-9_-]+)?|/nologo|/subsystem:[a-z0-9_,-]+|/machine:[a-z0-9_,-]+|/manifest.*|/wholearchive(:.*)?|/defaultlib:.*|/nodefaultlib.*|/dll|/dynamicbase|/nxcompat|/highentropyva|/largeaddressaware|/entry:.*|/export:.*|/implib:.*|/pdb:.*|/map:.*|/stack:.*|/version:.*|/out:.*|/force.*|/fixed|/safeseh.*|/guard:.*|/cetcompat|/profile|/ltcg.*|/cgthreads:.*|/ref:.*|/libpath:.*|/align:.*|/integritycheck|/dependentloadflag:.*|/emitpogophaseinfo)$")
  if(low MATCHES "${pattern}")
    set(${out} TRUE PARENT_SCOPE)
  else()
    set(${out} FALSE PARENT_SCOPE)
  endif()
endfunction()

# Remove MSVC-style linker flags from a LINK_OPTIONS/INTERFACE_LINK_OPTIONS list.
function(_pradio_win_filter_link_options out)
  set(result "")
  foreach(opt IN LISTS ARGN)
    if(NOT opt)
      continue()
    endif()
    if(opt MATCHES "^SHELL:(.*)$")
      separate_arguments(tokens UNIX_COMMAND "${CMAKE_MATCH_1}")
      foreach(tok IN LISTS tokens)
        _pradio_win_is_msvc_link_flag("${tok}" drop)
        if(NOT drop)
          list(APPEND result "${tok}")
        endif()
      endforeach()
    else()
      _pradio_win_is_msvc_link_flag("${opt}" drop)
      if(NOT drop)
        list(APPEND result "${opt}")
      endif()
    endif()
  endforeach()
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# Convert bare <Name>.lib library items to MinGW -l<name> spellings.
function(_pradio_win_rewrite_link_libs out)
  set(result "")
  foreach(item IN LISTS ARGN)
    if(NOT item)
      continue()
    endif()
    if(item MATCHES "^\\$<LINK_ONLY:(.+)>$")
      set(inner "${CMAKE_MATCH_1}")
      if(inner MATCHES "^([A-Za-z0-9_]+)\\.[Ll][Ii][Bb]$")
        string(TOLOWER "${CMAKE_MATCH_1}" stem)
        list(APPEND result "$<LINK_ONLY:${stem}>")
      else()
        list(APPEND result "${item}")
      endif()
    elseif(item MATCHES "^([A-Za-z0-9_]+)\\.[Ll][Ii][Bb]$")
      string(TOLOWER "${CMAKE_MATCH_1}" stem)
      list(APPEND result "${stem}")
    else()
      list(APPEND result "${item}")
    endif()
  endforeach()
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# Sanitize imported GN Skia targets right after find_package(skiff) on
# Win32 MinGW Clang builds.
function(pradio_sanitize_windows_skia)
  _pradio_win_collect_targets("${CMAKE_CURRENT_SOURCE_DIR}" all_targets)
  set(count 0)
  foreach(target IN LISTS all_targets)
    if(NOT target MATCHES "^skia_")
      continue()
    endif()
    get_target_property(imported "${target}" IMPORTED)
    if(imported)
      continue()
    endif()
    get_target_property(kind "${target}" TYPE)
    if(NOT kind OR kind STREQUAL "UTILITY")
      continue()
    endif()

    # Strip Visual Studio and Windows SDK include/library directories.
    if(kind STREQUAL "INTERFACE_LIBRARY")
      set(dir_props INTERFACE_INCLUDE_DIRECTORIES INTERFACE_LINK_DIRECTORIES)
    else()
      set(dir_props
        INCLUDE_DIRECTORIES INTERFACE_INCLUDE_DIRECTORIES
        LINK_DIRECTORIES INTERFACE_LINK_DIRECTORIES)
    endif()
    foreach(prop IN LISTS dir_props)
      get_target_property(current "${target}" ${prop})
      if(current)
        _pradio_win_filter_paths(filtered ${current})
        set_target_properties("${target}" PROPERTIES ${prop} "${filtered}")
      endif()
    endforeach()

    # Prevent Skia's internal compile options (and, on pure interface
    # targets, internal compile definitions such as _HAS_EXCEPTIONS=0) from
    # leaking into skiff and splitting CMake's module BMI synthesis.
    set_target_properties("${target}" PROPERTIES
      INTERFACE_COMPILE_OPTIONS "")
    if(kind STREQUAL "INTERFACE_LIBRARY")
      set_target_properties("${target}" PROPERTIES
        INTERFACE_COMPILE_DEFINITIONS "")
    endif()

    # Filter interface link options and rewrite interface link libraries.
    get_target_property(iface_link_opts "${target}" INTERFACE_LINK_OPTIONS)
    if(iface_link_opts)
      _pradio_win_filter_link_options(filtered_iface_link_opts ${iface_link_opts})
      set_target_properties("${target}" PROPERTIES
        INTERFACE_LINK_OPTIONS "${filtered_iface_link_opts}")
    endif()
    get_target_property(iface_libs "${target}" INTERFACE_LINK_LIBRARIES)
    if(iface_libs)
      _pradio_win_rewrite_link_libs(filtered_iface_libs ${iface_libs})
      set_target_properties("${target}" PROPERTIES
        INTERFACE_LINK_LIBRARIES "${filtered_iface_libs}")
    endif()

    if(NOT kind STREQUAL "INTERFACE_LIBRARY")
      set_target_properties("${target}" PROPERTIES
        CXX_SCAN_FOR_MODULES OFF
        CXX_MODULE_STD OFF)
      # Static FreeType has no dlfcn.h on Windows; tell Skia to use the
      # compile-time FreeType version instead of probing symbols with dlopen.
      target_compile_definitions("${target}" PRIVATE
        SK_FREETYPE_MINIMUM_RUNTIME_VERSION_IS_BUILD_VERSION)

      get_target_property(compile_opts "${target}" COMPILE_OPTIONS)
      if(compile_opts)
        _pradio_win_rewrite_compile_options(filtered_compile_opts ${compile_opts})
        set_target_properties("${target}" PROPERTIES
          COMPILE_OPTIONS "${filtered_compile_opts}")
      endif()

      if(NOT kind STREQUAL "OBJECT_LIBRARY")
        get_target_property(link_opts "${target}" LINK_OPTIONS)
        if(link_opts)
          _pradio_win_filter_link_options(filtered_link_opts ${link_opts})
          set_target_properties("${target}" PROPERTIES
            LINK_OPTIONS "${filtered_link_opts}")
        endif()
      endif()

      get_target_property(link_libs "${target}" LINK_LIBRARIES)
      if(link_libs)
        _pradio_win_rewrite_link_libs(filtered_link_libs ${link_libs})
        set_target_properties("${target}" PROPERTIES
          LINK_LIBRARIES "${filtered_link_libs}")
      endif()
    endif()

    math(EXPR count "${count} + 1")
  endforeach()

  message(STATUS "progressive-radio: sanitized ${count} Skia target(s) for MinGW Clang")
  foreach(check_target IN ITEMS Skia::skia skiff::skiff)
    if(TARGET ${check_target})
      get_target_property(check_opts "${check_target}" INTERFACE_COMPILE_OPTIONS)
      if(check_opts)
        message(STATUS "progressive-radio: ${check_target} INTERFACE_COMPILE_OPTIONS = ${check_opts}")
      endif()
    endif()
  endforeach()
endfunction()
