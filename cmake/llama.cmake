# SPDX-License-Identifier: AGPL-3.0-only
# Optional embedded llama.cpp build: CPU-only static libraries for
# on-device GGUF inference, fetched through CMake FetchContent and pinned to
# a verified release tag.

include(FetchContent)

# Keep llama.cpp strictly CPU-only and static: no shared libraries, no
# tests/tools/examples/server/common, and no GPU or accelerator backends.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static libraries" FORCE)
set(LLAMA_BUILD_IS_DEV OFF CACHE BOOL "llama: dev build" FORCE)
set(LLAMA_BUILD_TESTS OFF CACHE BOOL "llama: build tests" FORCE)
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "llama: build examples" FORCE)
set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "llama: build tools" FORCE)
set(LLAMA_BUILD_SERVER OFF CACHE BOOL "llama: build server example" FORCE)
set(LLAMA_BUILD_APP OFF CACHE BOOL "llama: build the unified binary" FORCE)
set(LLAMA_BUILD_COMMON OFF CACHE BOOL "llama: build common utils library" FORCE)
set(LLAMA_CURL OFF CACHE BOOL "llama: use libcurl" FORCE)
set(LLAMA_OPENSSL OFF CACHE BOOL "llama: use openssl to support HTTPS" FORCE)
set(LLAMA_SUBPROCESS OFF CACHE BOOL "llama-common: use subprocess" FORCE)
set(LLAMA_ALL_WARNINGS OFF CACHE BOOL "llama: enable all compiler warnings" FORCE)
set(LLAMA_FATAL_WARNINGS OFF CACHE BOOL "llama: enable -Werror flag" FORCE)
set(LLAMA_USE_SYSTEM_GGML OFF CACHE BOOL "Use system libggml" FORCE)

set(GGML_NATIVE OFF CACHE BOOL "ggml: optimize for current system" FORCE)
set(GGML_CPU ON CACHE BOOL "ggml: enable CPU backend" FORCE)
set(GGML_OPENMP OFF CACHE BOOL "ggml: use OpenMP" FORCE)
set(GGML_LLAMAFILE OFF CACHE BOOL "ggml: use LLAMAFILE" FORCE)
set(GGML_CUDA OFF CACHE BOOL "ggml: use CUDA" FORCE)
set(GGML_VULKAN OFF CACHE BOOL "ggml: use Vulkan" FORCE)
set(GGML_METAL OFF CACHE BOOL "ggml: use Metal" FORCE)
set(GGML_RPC OFF CACHE BOOL "ggml: use RPC" FORCE)
set(GGML_CCACHE OFF CACHE BOOL "ggml: use ccache if available" FORCE)
set(GGML_ACCELERATE OFF CACHE BOOL "ggml: enable Accelerate framework" FORCE)
set(GGML_BLAS OFF CACHE BOOL "ggml: use BLAS" FORCE)
set(GGML_OPENCL OFF CACHE BOOL "ggml: use OpenCL" FORCE)
set(GGML_WEBGPU OFF CACHE BOOL "ggml: use WebGPU" FORCE)
set(GGML_SYCL OFF CACHE BOOL "ggml: use SYCL" FORCE)
set(GGML_HIP OFF CACHE BOOL "ggml: use HIP" FORCE)
set(GGML_MUSA OFF CACHE BOOL "ggml: use MUSA" FORCE)
set(GGML_OPENVINO OFF CACHE BOOL "ggml: use OPENVINO" FORCE)
set(GGML_HEXAGON OFF CACHE BOOL "ggml: enable Hexagon backend" FORCE)
set(GGML_ZENDNN OFF CACHE BOOL "ggml: use ZenDNN" FORCE)
set(GGML_VIRTGPU OFF CACHE BOOL "ggml: use the VirtGPU/Virglrenderer API Remoting frontend" FORCE)
set(GGML_CPU_HBM OFF CACHE BOOL "ggml: use memkind for CPU HBM" FORCE)
set(GGML_CPU_KLEIDIAI OFF CACHE BOOL "ggml: use KleidiAI optimized kernels if applicable" FORCE)
set(GGML_CPU_ALL_VARIANTS OFF CACHE BOOL "ggml: build all variants of the CPU backend" FORCE)
set(GGML_BACKEND_DL OFF CACHE BOOL "ggml: build backends as dynamic libraries" FORCE)
set(GGML_STATIC OFF CACHE BOOL "ggml: static link libraries" FORCE)
set(GGML_BUILD_TESTS OFF CACHE BOOL "ggml: build tests" FORCE)
set(GGML_BUILD_EXAMPLES OFF CACHE BOOL "ggml: build examples" FORCE)
set(GGML_LTO OFF CACHE BOOL "ggml: enable link time optimization" FORCE)
set(GGML_ALL_WARNINGS OFF CACHE BOOL "ggml: enable all compiler warnings" FORCE)
set(GGML_ALL_WARNINGS_3RD_PARTY OFF CACHE BOOL "ggml: enable all compiler warnings in 3rd party libs" FORCE)
set(GGML_FATAL_WARNINGS OFF CACHE BOOL "ggml: enable -Werror flag" FORCE)
set(GGML_CPU_REPACK ON CACHE BOOL "ggml: use runtime weight conversion" FORCE)

# Baseline ARMv8-A NEON for Android arm64-v8a and iOS arm64: never emit
# host-specific -march=native flags in a cross build.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$" OR
   CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
  set(GGML_CPU_ARM_ARCH "armv8-a" CACHE STRING "ggml: CPU architecture for ARM" FORCE)
endif()

FetchContent_Declare(llama_cpp
  URL "https://github.com/ggml-org/llama.cpp/archive/refs/tags/v1.2.0.tar.gz"
  URL_HASH "SHA256=37b7738ab4410424bc0534720c39b9cfd0157f2ee99f971b2428f512c386f895"
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  PATCH_COMMAND "${CMAKE_COMMAND}" -P
    "${CMAKE_CURRENT_LIST_DIR}/patches/llama-kpool-layout.cmake")

# llama.cpp is a plain C++17 codebase: temporarily switch CMAKE_CXX_STANDARD
# to 17 while configuring its subproject so Clang 23 does not apply C++26
# constexpr unique_ptr rules to upstream sources, then restore C++26.
set(_pradio_saved_cxx_standard "${CMAKE_CXX_STANDARD}")
set(CMAKE_CXX_STANDARD 17)
FetchContent_MakeAvailable(llama_cpp)
set(CMAKE_CXX_STANDARD "${_pradio_saved_cxx_standard}")

# llama.cpp and ggml targets are plain C/C++17 targets: never scan them for
# C++26 modules or force the std module on them.
foreach(target llama ggml ggml-base ggml-cpu)
  if(TARGET ${target})
    set_target_properties(${target} PROPERTIES
      CXX_STANDARD 17 CXX_SCAN_FOR_MODULES OFF CXX_MODULE_STD OFF)
  endif()
endforeach()
