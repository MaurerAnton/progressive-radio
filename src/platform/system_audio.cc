// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.system_audio -- Volume, screen saver, background audio,
// and lock-screen/notification media command hooks for desktop and web hosts.
module;

#if !defined(__EMSCRIPTEN__)
#include <SDL3/SDL.h>
#else
#include <emscripten.h>
#endif

export module pradio.platform.system_audio;

import std;

export namespace pradio::platform {

enum class MediaCommand { none, toggle_play_pause, next_station, previous_station, stop };

}  // namespace pradio::platform

#if defined(__EMSCRIPTEN__)
namespace {

pradio::platform::MediaCommand g_media_cmd = pradio::platform::MediaCommand::none;
std::string g_station_name;
std::string g_track_title;
bool g_playing = false;

EM_JS(void, pradio_web_update_media_session, (int playing, const char* station, const char* track), {
  if (!navigator.mediaSession) return;
  if (!window.__pradioMediaHandlers) {
    window.__pradioMediaHandlers = true;
    try {
      navigator.mediaSession.setActionHandler("play", () => {
        if (window.__pradioAudio && window.__pradioAudio.src) {
          window.__pradioAudio.play().catch(() => {});
          if (Module.pradio_web_on_state) Module.pradio_web_on_state(3, "Streaming");
        } else if (Module._pradio_web_push_media_command) {
          Module._pradio_web_push_media_command(1);
        }
      });
    } catch (e) {}
    try {
      navigator.mediaSession.setActionHandler("pause", () => {
        if (Module._pradio_web_push_media_command) Module._pradio_web_push_media_command(1);
      });
    } catch (e) {}
    try {
      navigator.mediaSession.setActionHandler("stop", () => {
        if (Module._pradio_web_push_media_command) Module._pradio_web_push_media_command(4);
      });
    } catch (e) {}
    try {
      navigator.mediaSession.setActionHandler("nexttrack", () => {
        if (Module._pradio_web_push_media_command) Module._pradio_web_push_media_command(2);
      });
    } catch (e) {}
    try {
      navigator.mediaSession.setActionHandler("previoustrack", () => {
        if (Module._pradio_web_push_media_command) Module._pradio_web_push_media_command(3);
      });
    } catch (e) {}
  }
  if (!playing) {
    navigator.mediaSession.metadata = null;
    navigator.mediaSession.playbackState = "none";
    return;
  }
  const s = station ? UTF8ToString(station) : "";
  const t = track ? UTF8ToString(track) : "";
  navigator.mediaSession.metadata = new MediaMetadata({
    title: t || s || "Progressive Radio",
    artist: s || "Progressive Radio",
    album: "Progressive Radio",
  });
  navigator.mediaSession.playbackState = "playing";
});

}  // namespace

extern "C" EMSCRIPTEN_KEEPALIVE void pradio_web_push_media_command(int cmd) {
  switch (cmd) {
    case 1: g_media_cmd = pradio::platform::MediaCommand::toggle_play_pause; break;
    case 2: g_media_cmd = pradio::platform::MediaCommand::next_station; break;
    case 3: g_media_cmd = pradio::platform::MediaCommand::previous_station; break;
    case 4: g_media_cmd = pradio::platform::MediaCommand::stop; break;
    default: break;
  }
}
#endif

export namespace pradio::platform {

[[nodiscard]] MediaCommand take_media_command() noexcept {
#if defined(__EMSCRIPTEN__)
  const MediaCommand cmd = g_media_cmd;
  g_media_cmd = MediaCommand::none;
  return cmd;
#else
  return MediaCommand::none;
#endif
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
#if defined(__EMSCRIPTEN__)
  g_playing = playing;
  g_station_name.assign(station_name);
  g_track_title.assign(track_title);
  pradio_web_update_media_session(playing ? 1 : 0,
                                  g_station_name.c_str(),
                                  g_track_title.c_str());
#else
  (void)playing;
  (void)station_name;
  (void)track_title;
#endif
}

}  // namespace pradio::platform
