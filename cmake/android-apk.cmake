# SPDX-License-Identifier: AGPL-3.0-only
# An APK, out of the library: what a library loaded by a NativeActivity is
# not yet, and what a phone installs.
#
# The parts of it that no compiler here makes -- the platform's own resource
# package every application's resources are linked against, and the signer,
# which is an AOSP project rather than a package -- come from the toolchain
# the NDK was made with (tools/ of its root). The part that would otherwise
# be Java is not: the fork of SDL this build asks for carries a script that
# writes a dex out directly, which is built for this machine and run here.

function(pradio_add_android_apk target)
  # The icon the launcher shows, in every form a phone may ask for it in: an
  # adaptive one -- its plate and its figure apart -- since API 26, and a
  # plate of each size, square and round, for what is older than that. The
  # PNGs and the launcher background colour are made from
  # android/icon-source.png by tools/make_icons.py; the vector and adaptive
  # icon XML files live in android/res/.
  set(PRADIO_ANDROID_RESOURCES
    drawable/ic_launcher_background.xml
    drawable-mdpi/ic_launcher_foreground.png
    drawable-hdpi/ic_launcher_foreground.png
    drawable-xhdpi/ic_launcher_foreground.png
    drawable-xxhdpi/ic_launcher_foreground.png
    drawable-xxxhdpi/ic_launcher_foreground.png
    mipmap-anydpi-v26/ic_launcher.xml
    mipmap-anydpi-v26/ic_launcher_round.xml
    mipmap-mdpi/ic_launcher.png
    mipmap-mdpi/ic_launcher_round.png
    mipmap-hdpi/ic_launcher.png
    mipmap-hdpi/ic_launcher_round.png
    mipmap-xhdpi/ic_launcher.png
    mipmap-xhdpi/ic_launcher_round.png
    mipmap-xxhdpi/ic_launcher.png
    mipmap-xxhdpi/ic_launcher_round.png
    mipmap-xxxhdpi/ic_launcher.png
    mipmap-xxxhdpi/ic_launcher_round.png
    values/colors.xml
    CACHE STRING "The files of android/res compiled and linked into the APK")
  set(PRADIO_ANDROID_FRAMEWORK_RES_APK "${MANDK_ROOT}/tools/framework-res.apk" CACHE FILEPATH
      "AOSP framework resource APK")
  set(PRADIO_ANDROID_APKSIGNER_JAR "${MANDK_ROOT}/tools/apksigner.jar" CACHE FILEPATH
      "Source-built apksigner JAR")
  # minSdkVersion of the APK. It must not be lower than the API level the
  # native library is built for (ANDROID_PLATFORM, android-28 in
  # .github/workflows/android.yml). The library imports libc symbols that
  # first exist at that level, for example aligned_alloc (API 28),
  # and uses RELR relocations (API 28), so an older Android cannot load it.
  set(PRADIO_ANDROID_TARGET_API 35 CACHE STRING "APK target API")
  set(PRADIO_ANDROID_MIN_API 28 CACHE STRING "APK minimum API")
  set(PRADIO_ANDROID_VERSION_CODE 3 CACHE STRING "Monotonic APK version code")
  set(PRADIO_ANDROID_APK_FLAVOR "" CACHE STRING
      "Optional APK flavor suffix (for example llama)")
  set(PRADIO_ANDROID_SDL_DEX_DIR "" CACHE PATH
      "Directory of the SDL fork's native-activity/dex script")
  option(PRADIO_ANDROID_TEST_KEY "Sign the APK with the public test key" ON)
  set(PRADIO_ANDROID_LIBRARY_DIRS "" CACHE STRING
      "Additional Android runtime library search directories")
  if(PRADIO_ANDROID_MIN_API LESS 21 OR PRADIO_ANDROID_TARGET_API LESS PRADIO_ANDROID_MIN_API)
    message(FATAL_ERROR
      "Android packaging requires 21 <= PRADIO_ANDROID_MIN_API <= PRADIO_ANDROID_TARGET_API")
  endif()
  if(ANDROID_PLATFORM MATCHES "^android-([0-9]+)$")
    if(PRADIO_ANDROID_MIN_API LESS CMAKE_MATCH_1)
      message(FATAL_ERROR
        "PRADIO_ANDROID_MIN_API (${PRADIO_ANDROID_MIN_API}) is lower than the API level "
        "the library is built for (${ANDROID_PLATFORM})")
    endif()
  endif()
  # Android keeps the signature outside the archive from 7.0 (API 24): only
  # below that is the signature inside the archive the one that is read, and
  # so only there is it made.
  if(PRADIO_ANDROID_MIN_API LESS 24)
    set(v1_signing true)
  else()
    set(v1_signing false)
  endif()
  foreach(input PRADIO_ANDROID_FRAMEWORK_RES_APK PRADIO_ANDROID_APKSIGNER_JAR)
    if(NOT EXISTS "${${input}}")
      message(FATAL_ERROR "Set ${input} to an existing file (currently '${${input}}')")
    endif()
  endforeach()

  # These run on the machine that builds, not on the one the APK runs on.
  # readelf and strip are of the same llvm as the compiler, which is not on
  # PATH as a whole -- only what this build asks of clang is.
  get_filename_component(llvm_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
  foreach(program IN ITEMS "PRADIO_AAPT2;aapt2" "PRADIO_ZIPALIGN;zipalign"
                           "PRADIO_JAVA;java"
                           "PRADIO_READELF;llvm-readelf;llvm-readelf-23;readelf"
                           "PRADIO_STRIP;llvm-strip;llvm-strip-23;strip")
    list(POP_FRONT program variable names)
    find_program(${variable} NAMES ${names} HINTS "${llvm_bin}" REQUIRED
      NO_CMAKE_FIND_ROOT_PATH)
  endforeach()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)

  # The fork's own script that writes the activity's classes out. Set
  # PRADIO_ANDROID_SDL_DEX_DIR where its checkout is known already; where it
  # is not, ask the library SDL was built from where its sources are.
  if(PRADIO_ANDROID_SDL_DEX_DIR)
    set(dex_source "${PRADIO_ANDROID_SDL_DEX_DIR}")
  else()
    get_target_property(sdl_source SDL3::SDL3 SOURCE_DIR)
    if(sdl_source)
      set(dex_source "${sdl_source}/build-scripts/native-activity/dex")
    else()
      set(dex_source "")
    endif()
  endif()
  if(NOT EXISTS "${dex_source}/CMakeLists.txt")
    message(FATAL_ERROR
      "Android packaging needs the SDL fork's build-scripts/native-activity/dex "
      "(set PRADIO_ANDROID_SDL_DEX_DIR to its checkout; here: '${dex_source}')")
  endif()
  # Built for this machine -- it is what writes a dex, and neither dex nor
  # the script that makes one is anything the NDK's own toolchain builds.
  # What the dex is written by is a program of this machine's own, and of
  # modules too -- that asks for clang 23 and its libc++, and not for the
  # default compiler, which is a gcc with no `import std` to give.
  # cmake-everywhere asks for it by name, and keeps it in its own cache
  # entry -- which a find_program of the same name may not overwrite.
  if(CME_BUILD_MACHINE_CXX_COMPILER STREQUAL "")
    find_program(pradio_host_cxx NAMES clang++-23 clang++ HINTS "${llvm_bin}")
    if(pradio_host_cxx)
      get_filename_component(pradio_host_cxx "${pradio_host_cxx}" NAME)
    else()
      set(pradio_host_cxx "clang++-23")
    endif()
    set(CME_BUILD_MACHINE_CXX_COMPILER "${pradio_host_cxx}" CACHE STRING
      "C++ compiler for programs this build runs rather than ships" FORCE)
  endif()
  if(CME_BUILD_MACHINE_CXX_FLAGS STREQUAL "")
    set(CME_BUILD_MACHINE_CXX_FLAGS "-stdlib=libc++ -fno-experimental-new-constant-interpreter"
      CACHE STRING "Flags for programs this build runs rather than ships" FORCE)
  endif()
  cme_declare_port(NAME sdl-native-dex PROVIDES sdl-native-dex VERSION 1.0
    SOURCE_DIR "${dex_source}" MACHINE build
    PROGRAMS "sdl-native-dex=sdl::native-dex" TARGETS sdl::native-dex)
  find_package(sdl-native-dex REQUIRED)

  set(out "${CMAKE_BINARY_DIR}/apk")
  file(MAKE_DIRECTORY "${out}")
  set(manifest "${PROJECT_SOURCE_DIR}/android/AndroidManifest.xml")
  set(packager "${PROJECT_SOURCE_DIR}/tools/android_apk.py")
  set(icon_source "${PROJECT_SOURCE_DIR}/android/icon-source.png")
  set(icon_tool "${PROJECT_SOURCE_DIR}/tools/make_icons.py")
  set(static_res "${PROJECT_SOURCE_DIR}/android/res")
  if(NOT EXISTS "${icon_source}")
    message(FATAL_ERROR "Missing launcher icon source: ${icon_source}")
  endif()
  if(NOT EXISTS "${icon_tool}")
    message(FATAL_ERROR "Missing launcher icon generator: ${icon_tool}")
  endif()
  # Libraries built here can be anywhere below the build tree. SDL is linked
  # into the application statically, and so is not one of them.
  set(search --library-dir "${CMAKE_BINARY_DIR}")
  foreach(dir IN LISTS CMAKE_PREFIX_PATH PRADIO_ANDROID_LIBRARY_DIRS)
    list(APPEND search --library-dir "${dir}")
  endforeach()
  set(abi "${ANDROID_ABI}")
  if(NOT PRADIO_ANDROID_REVISION)
    find_program(pradio_git NAMES git NO_CMAKE_FIND_ROOT_PATH)
    if(pradio_git)
      execute_process(COMMAND "${pradio_git}" rev-parse --short=12 HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        OUTPUT_VARIABLE pradio_revision OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
      if(pradio_revision)
        set(PRADIO_ANDROID_REVISION "${pradio_revision}" CACHE STRING
          "What an APK made here is named after: its commit, where one is known" FORCE)
      endif()
    endif()
  endif()
  # Named for what it is before it is named for where it runs: the program's
  # version, then its commit, then the machine it was made for, then any
  # optional flavor suffix so separate builds do not overwrite each other.
  set(name "progressive-radio-${PRADIO_VERSION_SAID}-${abi}")
  if(PRADIO_ANDROID_APK_FLAVOR)
    set(name "${name}-${PRADIO_ANDROID_APK_FLAVOR}")
  endif()

  # The classes: NativeActivity itself, taken for what its callbacks are.
  add_custom_command(OUTPUT "${out}/classes.dex"
    COMMAND "${sdl-native-dex_PROGRAM}" --out "${out}/classes.dex"
      --library "$<TARGET_FILE_BASE_NAME:${target}>"
    DEPENDS "${sdl-native-dex_PROGRAM}" VERBATIM)

  # The resources tree: the static XMLs under android/res/ beside the PNGs
  # and the background colour generated from android/icon-source.png.
  set(res "${out}/res")
  file(MAKE_DIRECTORY "${res}")
  set(static_res_inputs)
  if(EXISTS "${static_res}")
    file(GLOB_RECURSE static_res_inputs CONFIGURE_DEPENDS
      "${static_res}/*.xml")
  endif()
  add_custom_command(OUTPUT "${out}/res.stamp"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${res}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${static_res}" "${res}"
    COMMAND "${Python3_EXECUTABLE}" "${icon_tool}"
      --source "${icon_source}" --res "${res}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${out}/res.stamp"
    DEPENDS "${icon_source}" "${icon_tool}" ${static_res_inputs} VERBATIM)

  # The resources and manifest of each variant: the debug one linked with
  # --debug-mode, which puts android:debuggable="true" in its manifest --
  # what Android's own debugging goes by. The stripped one is not debuggable.
  set(res_flat_args)
  foreach(one IN LISTS PRADIO_ANDROID_RESOURCES)
    # Named as aapt2 names what it compiles: one file per resource, its
    # directory and its file said apart by an underscore, and a values
    # directory's table not a drawing but an arsc.
    get_filename_component(res_dir "${one}" DIRECTORY)
    get_filename_component(res_file "${one}" NAME)
    if(res_dir STREQUAL "values")
      get_filename_component(res_stem "${res_file}" NAME_WE)
      list(APPEND res_flat_args -R "${out}/${res_dir}_${res_stem}.arsc.flat")
    else()
      list(APPEND res_flat_args -R "${out}/${res_dir}_${res_file}.flat")
    endif()
  endforeach()
  set(res_flats)
  foreach(one IN LISTS PRADIO_ANDROID_RESOURCES)
    get_filename_component(res_dir "${one}" DIRECTORY)
    get_filename_component(res_file "${one}" NAME)
    if(res_dir STREQUAL "values")
      get_filename_component(res_stem "${res_file}" NAME_WE)
      list(APPEND res_flats "${out}/${res_dir}_${res_stem}.arsc.flat")
    else()
      list(APPEND res_flats "${out}/${res_dir}_${res_file}.flat")
    endif()
  endforeach()
  add_custom_command(OUTPUT ${res_flats}
    COMMAND "${PRADIO_AAPT2}" compile --dir "${res}" -o "${out}"
    DEPENDS "${out}/res.stamp" "${PRADIO_AAPT2}" VERBATIM)
  foreach(variant stripped debug)
    set(debug_mode)
    if(variant STREQUAL "debug")
      set(debug_mode --debug-mode)
    endif()
    file(MAKE_DIRECTORY "${out}/${variant}")
    add_custom_command(OUTPUT "${out}/${variant}/progressive-radio-resources.apk"
      COMMAND "${PRADIO_AAPT2}" link -o "${out}/${variant}/progressive-radio-resources.apk"
        --manifest "${manifest}" -I "${PRADIO_ANDROID_FRAMEWORK_RES_APK}"
        ${res_flat_args} --auto-add-overlay
        --min-sdk-version "${PRADIO_ANDROID_MIN_API}"
        --target-sdk-version "${PRADIO_ANDROID_TARGET_API}"
        --version-code "${PRADIO_ANDROID_VERSION_CODE}"
        --version-name "${PRADIO_VERSION_SAID}"
        ${debug_mode}
      DEPENDS "${manifest}" "${PRADIO_ANDROID_FRAMEWORK_RES_APK}" ${res_flats}
      VERBATIM COMMAND_EXPAND_LISTS)
  endforeach()

  # The test key: public and fixed for both variants and every revision, so
  # either variant can update an existing installation without deleting its
  # data. It is not a release key.
  set(test_keystore "${PROJECT_SOURCE_DIR}/android/test-signing.p12")
  if(PRADIO_ANDROID_TEST_KEY AND NOT EXISTS "${test_keystore}")
    message(FATAL_ERROR "Missing Android test signing key: ${test_keystore}")
  endif()
  foreach(variant stripped debug)
    set(variant_out "${out}/${variant}")
    file(MAKE_DIRECTORY "${variant_out}")
    set(strip_args)
    if(variant STREQUAL "stripped")
      set(strip_args --strip-tool "${PRADIO_STRIP}")
    endif()
    add_custom_command(OUTPUT "${variant_out}/progressive-radio-unaligned.apk"
      "${variant_out}/progressive-radio-unsigned.apk"
      COMMAND "${Python3_EXECUTABLE}" "${packager}"
        --resources "${variant_out}/progressive-radio-resources.apk"
        --dex "${out}/classes.dex"
        --library "$<TARGET_FILE:${target}>" ${strip_args}
        ${search} --readelf "${PRADIO_READELF}" --abi "${PRADIO_ANDROID_ABI}"
        --out "${variant_out}/progressive-radio-unaligned.apk"
      COMMAND "${PRADIO_ZIPALIGN}" -f 4
        "${variant_out}/progressive-radio-unaligned.apk"
        "${variant_out}/progressive-radio-unsigned.apk"
      COMMAND "${PRADIO_ZIPALIGN}" -c 4 "${variant_out}/progressive-radio-unsigned.apk"
      DEPENDS ${target} "${out}/classes.dex"
        "${variant_out}/progressive-radio-resources.apk" "${packager}"
        "${PROJECT_SOURCE_DIR}/android/abis.json"
      VERBATIM COMMAND_EXPAND_LISTS)
    add_custom_target(progressive-radio-apk-${variant}-unsigned
      DEPENDS "${variant_out}/progressive-radio-unsigned.apk")
    if(PRADIO_ANDROID_TEST_KEY)
      add_custom_command(OUTPUT "${variant_out}/progressive-radio-test-signed.apk"
        COMMAND "${PRADIO_JAVA}" -jar "${PRADIO_ANDROID_APKSIGNER_JAR}" sign
          --ks "${test_keystore}" --ks-type PKCS12 --ks-key-alias androiddebugkey
          --ks-pass pass:android --key-pass pass:android
          --min-sdk-version "${PRADIO_ANDROID_MIN_API}"
          --v1-signing-enabled ${v1_signing}
          --v2-signing-enabled true --v3-signing-enabled true
          --out "${variant_out}/progressive-radio-test-signed.apk"
          "${variant_out}/progressive-radio-unsigned.apk"
        COMMAND "${PRADIO_JAVA}" -jar "${PRADIO_ANDROID_APKSIGNER_JAR}" verify
          --min-sdk-version "${PRADIO_ANDROID_MIN_API}"
          "${variant_out}/progressive-radio-test-signed.apk"
        DEPENDS "${variant_out}/progressive-radio-unaligned.apk" "${test_keystore}"
          "${PRADIO_ANDROID_APKSIGNER_JAR}" VERBATIM)
      add_custom_target(progressive-radio-apk-${variant}
        DEPENDS "${variant_out}/progressive-radio-test-signed.apk")
    else()
      add_custom_target(progressive-radio-apk-${variant}
        DEPENDS "${variant_out}/progressive-radio-unsigned.apk")
    endif()
  endforeach()

  # Whatever the key, the unsigned stripped APK is kept too: it is the APK
  # before the only step that is anybody's name on it.
  add_custom_target(progressive-radio-apk-unsigned
    DEPENDS "${out}/stripped/progressive-radio-unsigned.apk")
  if(PRADIO_ANDROID_TEST_KEY)
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/${name}.apk"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${out}/stripped/progressive-radio-test-signed.apk"
        "${CMAKE_BINARY_DIR}/${name}.apk"
      DEPENDS "${out}/stripped/progressive-radio-test-signed.apk" VERBATIM)
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/${name}-unsigned.apk"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${out}/stripped/progressive-radio-unsigned.apk"
        "${CMAKE_BINARY_DIR}/${name}-unsigned.apk"
      DEPENDS "${out}/stripped/progressive-radio-unsigned.apk" VERBATIM)
    add_custom_target(progressive-radio-apk
      DEPENDS "${CMAKE_BINARY_DIR}/${name}.apk" progressive-radio-apk-debug)
    add_custom_target(progressive-radio-apk-out
      DEPENDS "${CMAKE_BINARY_DIR}/${name}.apk"
              "${CMAKE_BINARY_DIR}/${name}-unsigned.apk"
              progressive-radio-apk-debug)
  else()
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/${name}-unsigned.apk"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${out}/stripped/progressive-radio-unsigned.apk"
        "${CMAKE_BINARY_DIR}/${name}-unsigned.apk"
      DEPENDS "${out}/stripped/progressive-radio-unsigned.apk" VERBATIM)
    add_custom_target(progressive-radio-apk
      DEPENDS progressive-radio-apk-unsigned progressive-radio-apk-debug)
    add_custom_target(progressive-radio-apk-out
      DEPENDS "${CMAKE_BINARY_DIR}/${name}-unsigned.apk"
              progressive-radio-apk-debug)
  endif()
endfunction()
