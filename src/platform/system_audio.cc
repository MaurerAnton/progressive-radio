// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.system_audio -- Volume, screen saver, and background audio
// hooks for desktop and web hosts.
module;

#if !defined(__EMSCRIPTEN__)
#include <SDL3/SDL.h>
#endif

export module pradio.platform.system_audio;

import std;

export namespace pradio::platform {

[[nodiscard]] bool has_system_volume_control() noexcept {
  return false;
}

[[nodiscard]] double get_system_media_volume() noexcept {
  return 0.85;
}

void set_system_media_volume(double fraction) noexcept {
  (void)fraction;
}

void set_keep_screen_on(bool keep_on) noexcept {
#if !defined(__EMSCRIPTEN__)
  if (keep_on) {
    (void)SDL_DisableScreenSaver();
  } else {
    (void)SDL_EnableScreenSaver();
  }
#else
  (void)keep_on;
#endif
}

void set_background_playback_active(bool playing, std::string_view station_name,
                                    std::string_view track_title) noexcept {
  (void)playing;
  (void)station_name;
  (void)track_title;
}

}  // namespace pradio::platform
