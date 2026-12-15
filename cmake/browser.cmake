# SPDX-License-Identifier: AGPL-3.0-only
# The browser build: a .js and a .wasm that the page loads, and the page
# itself beside them.
#
# Threads, and with them shared memory: skiff-framework's browser libraries
# are linked with -pthread, so a client linked without it is one the linker
# cannot put together. Shared memory is a browser's to give only where the
# page is cross-origin isolated, and a static host says no headers -- so the
# page brings a service worker (web/worker.js) that answers with them.

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set_target_properties(progressive-radio PROPERTIES
  OUTPUT_NAME progressive-radio
  SUFFIX ".js")

# Exported functions matching skiff::browser (src/browser/browser.cc):
# pointer, text input, key, selection, and uploaded files. The entry point
# and malloc/free are what the page's bootstrap and runtime methods need.
set(pradio_browser_exports
  _main
  _malloc
  _free
  _skiff_browser_pointer
  _skiff_browser_input
  _skiff_browser_key
  _skiff_browser_selection
  _skiff_browser_file
  _skiff_browser_file_error)
# Older skiff-framework revisions route DOM events through a C entry point
# that the host may define; export it only when the host carries it.
if(EXISTS "${PROJECT_SOURCE_DIR}/src/browser_host.cc")
  file(READ "${PROJECT_SOURCE_DIR}/src/browser_host.cc" pradio_browser_host_source)
  if(pradio_browser_host_source MATCHES "skiff_web_event")
    list(APPEND pradio_browser_exports _skiff_web_event)
  endif()
endif()
list(JOIN pradio_browser_exports "," pradio_browser_exports)

target_link_options(progressive-radio PRIVATE
  -fexceptions
  -pthread
  -sASYNCIFY
  -sASYNCIFY_STACK_SIZE=2097152
  -sALLOW_MEMORY_GROWTH=1
  -sINITIAL_MEMORY=134217728
  -sSTACK_SIZE=4194304
  -sPTHREAD_POOL_SIZE=6
  -sEXIT_RUNTIME=0
  -sFORCE_FILESYSTEM=1
  -sFETCH
  -lidbfs.js
  -sENVIRONMENT=web,worker
  # A factory the page dynamically imports as an ES module (web/bootstrap.js),
  # rather than a classic script that reads a global as it loads.
  -sMODULARIZE=1
  -sEXPORT_ES6=1
  -sEXPORT_NAME=createProgressiveRadio
  "-sEXPORTED_RUNTIME_METHODS=ccall,UTF8ToString"
  "-sEXPORTED_FUNCTIONS=${pradio_browser_exports}")

# The page: the bootstrap, the worker, fonts and the element skiff writes
# into, beside the client, in build/web -- what the workflow uploads.
set(pradio_web_dir "${CMAKE_CURRENT_BINARY_DIR}/web")
add_custom_command(TARGET progressive-radio POST_BUILD
  COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/package_web.py"
    --build "${CMAKE_CURRENT_BINARY_DIR}" --output "${pradio_web_dir}"
    --said "${PRADIO_VERSION_SAID}"
  VERBATIM)
