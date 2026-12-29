# SPDX-License-Identifier: AGPL-3.0-only
# Offline C++26 module unit tests driven by CTest.

add_custom_target(pradio-tests)

function(pradio_test name)
  add_executable(pradio-${name}-test ${name}_test.cc)
  set_target_properties(pradio-${name}-test PROPERTIES
    CXX_SCAN_FOR_MODULES ON
    CXX_MODULE_STD ON)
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
pradio_test(dsp_fx pradio_core)
pradio_test(fingerprint pradio_core)
pradio_test(agent pradio_net)
pradio_test(autoswitch pradio_audio)
pradio_test(tts pradio_audio)
pradio_test(directory pradio_net)
pradio_test(translate pradio_net)
pradio_test(recorder pradio_audio)
pradio_test(scheduler pradio_core)
pradio_test(recordings pradio_audio)
pradio_test(backup pradio_core)
pradio_test(app_workflow pradio_audio)
