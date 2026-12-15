// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.drawn -- Probe whether OpenGL drawing is available before
// creating the main window, or return false when software drawing is forced
// via PRADIO_SOFTWARE=1.
module;

#include <SDL3/SDL.h>

export module pradio.platform.drawn;

import std;

export namespace pradio::platform {

bool gpu_available() {
#if defined(PRADIO_SOFTWARE_ONLY)
  return false;
#elif defined(__ANDROID__)
  return true;
#else
  if (const char* forced = std::getenv("PRADIO_SOFTWARE");
      forced != nullptr && std::string_view(forced) == "1") {
    return false;
  }
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    return false;
  }
  SDL_Window* probe =
      SDL_CreateWindow("", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  if (probe == nullptr) {
    return false;
  }
  const bool has_opengl = (SDL_GetWindowFlags(probe) & SDL_WINDOW_OPENGL) != 0u;
  SDL_GLContext context = has_opengl ? SDL_GL_CreateContext(probe) : nullptr;
  if (context != nullptr) {
    SDL_GL_DestroyContext(context);
  }
  SDL_DestroyWindow(probe);
  return context != nullptr;
#endif
}

}  // namespace pradio::platform
