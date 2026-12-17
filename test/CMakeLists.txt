# SPDX-License-Identifier: AGPL-3.0-only
# Offline C++26 module unit tests driven by CTest.

add_custom_target(pradio-tests)

function(pradio_test name)
  add_executable(pradio-${name}-test)
  target_sources(pradio-${name}-test PRIVATE
    FILE_SET CXX_MODULES BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} FILES ${name}_test.cc)
  target_compile_features(pradio-${name}-test PRIVATE cxx_std_26)
  target_compile_options(pradio-${name}-test PRIVATE ${pradio_std_flags})
  target_link_libraries(pradio-${name}-test PRIVATE ${ARGN})
  add_test(NAME pradio-${name}-test COMMAND pradio-${name}-test)
  add_dependencies(pradio-tests pradio-${name}-test)
endfunction()

pradio_test(core_json pradio_core)
pradio_test(json pradio_core)
pradio_test(config pradio_core)
pradio_test(theme pradio_core)
pradio_test(playlist pradio_core)
pradio_test(icy_stream pradio_net)
pradio_test(net_http pradio_net)
pradio_test(audio_id pradio_net)
pradio_test(dsp pradio_core)
pradio_test(fingerprint pradio_core)
pradio_test(agent pradio_net)
pradio_test(autoswitch pradio_audio)
pradio_test(tts pradio_audio)
pradio_test(directory pradio_net)
