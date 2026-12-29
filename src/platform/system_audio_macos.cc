// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.system_audio -- macOS desktop overlay hooking SDL screen
// saver and native Control Center / hardware media keys via media_macos.m.
module;

#include <SDL3/SDL.h>

extern "C" {
int pradio_macos_take_media_command(void);
void pradio_macos_update_now_playing(int playing, const char* station_utf8, const char* track_utf8);
}

export module pradio.platform.system_audio;

import std;

export namespace pradio::platform {

enum class MediaCommand { none, toggle_play_pause, next_station, previous_station, stop, play };

[[nodiscard]] MediaCommand take_media_command() noexcept {
  switch (pradio_macos_take_media_command()) {
    case 1: return MediaCommand::toggle_play_pause;
    case 2: return MediaCommand::next_station;
    case 3: return MediaCommand::previous_station;
    case 4: return MediaCommand::stop;
    case 5: return MediaCommand::play;
    default: return MediaCommand::none;
  }
}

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
  if (keep_on) {
    (void)SDL_DisableScreenSaver();
  } else {
    (void)SDL_EnableScreenSaver();
  }
}

void set_background_playback_active(bool playing, std::string_view station_name,
                                    std::string_view track_title) noexcept {
  const std::string station(station_name);
  const std::string track(track_title);
  pradio_macos_update_now_playing(playing ? 1 : 0, station.c_str(), track.c_str());
}

[[nodiscard]] bool set_clipboard_text(std::string_view text) noexcept {
  const std::string copy(text);
  return SDL_SetClipboardText(copy.c_str());
}

}  // namespace pradio::platform
