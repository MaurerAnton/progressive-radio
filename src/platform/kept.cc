// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.kept -- Directory where Skia keeps compiled GPU programs
// between runs so they need not be rebuilt at every launch.
module;

#include <SDL3/SDL.h>

export module pradio.platform.kept;

import std;

export namespace pradio::platform {

std::string gpu_program_cache_dir() {
  char* path = SDL_GetPrefPath("progressive-radio", "gpu-programs");
  if (path == nullptr) {
    return {};
  }
  std::string result{path};
  SDL_free(path);
  return result;
}

}  // namespace pradio::platform
