// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.system_audio -- Windows desktop overlay implementing real
// Core Audio (IAudioEndpointVolume) master volume control, global hardware
// media-key hotkeys (Play/Pause, Stop, Next, Previous), and SDL screen saver.
module;

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <SDL3/SDL.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

export module pradio.platform.system_audio;

import std;

export namespace pradio::platform {

enum class MediaCommand { none, toggle_play_pause, next_station, previous_station, stop, play };

}  // namespace pradio::platform

namespace {

using pradio::platform::MediaCommand;

// Explicit GUIDs so MinGW-w64 builds never depend on extra uuid link objects.
constexpr GUID kClsidMMDeviceEnumerator = {
    0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
constexpr GUID kIidIMMDeviceEnumerator = {
    0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
constexpr GUID kIidIAudioEndpointVolume = {
    0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};

class WindowsMediaKeys {
 public:
  WindowsMediaKeys() = default;
  ~WindowsMediaKeys() { stop(); }

  void ensure_started() {
    std::lock_guard<std::mutex> lock(life_mu_);
    if (started_) return;
    started_ = true;
    worker_ = std::jthread([this](std::stop_token st) { run(st); });
  }

  void stop() {
    std::lock_guard<std::mutex> lock(life_mu_);
    if (worker_.joinable()) {
      worker_.request_stop();
      if (HWND h = hwnd_.load(std::memory_order_acquire); h != nullptr) {
        PostMessageW(h, WM_APP + 1, 0, 0);
      }
      worker_.join();
    }
    started_ = false;
  }

  [[nodiscard]] MediaCommand take() {
    std::lock_guard<std::mutex> lock(cmd_mu_);
    if (cmds_.empty()) return MediaCommand::none;
    const MediaCommand cmd = cmds_.front();
    cmds_.pop_front();
    return cmd;
  }

 private:
  void push(MediaCommand cmd) {
    std::lock_guard<std::mutex> lock(cmd_mu_);
    if (cmds_.size() >= 32) cmds_.pop_front();
    cmds_.push_back(cmd);
  }

  void run(std::stop_token st) {
    HWND hwnd = CreateWindowExW(0, L"STATIC", L"ProgressiveRadioMediaKeys", 0,
                                0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!hwnd) return;
    hwnd_.store(hwnd, std::memory_order_release);

    constexpr int kIdPlayPause = 101;
    constexpr int kIdNext = 102;
    constexpr int kIdPrev = 103;
    constexpr int kIdStop = 104;
    (void)RegisterHotKey(hwnd, kIdPlayPause, 0, VK_MEDIA_PLAY_PAUSE);
    (void)RegisterHotKey(hwnd, kIdNext, 0, VK_MEDIA_NEXT_TRACK);
    (void)RegisterHotKey(hwnd, kIdPrev, 0, VK_MEDIA_PREV_TRACK);
    (void)RegisterHotKey(hwnd, kIdStop, 0, VK_MEDIA_STOP);

    MSG msg{};
    while (!st.stop_requested()) {
      const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
      if (got <= 0) break;
      if (msg.message == WM_APP + 1) break;
      if (msg.message == WM_HOTKEY) {
        switch (msg.wParam) {
          case kIdPlayPause: push(MediaCommand::toggle_play_pause); break;
          case kIdNext: push(MediaCommand::next_station); break;
          case kIdPrev: push(MediaCommand::previous_station); break;
          case kIdStop: push(MediaCommand::stop); break;
          default: break;
        }
      }
    }

    UnregisterHotKey(hwnd, kIdPlayPause);
    UnregisterHotKey(hwnd, kIdNext);
    UnregisterHotKey(hwnd, kIdPrev);
    UnregisterHotKey(hwnd, kIdStop);
    hwnd_.store(nullptr, std::memory_order_release);
    DestroyWindow(hwnd);
  }

  std::mutex life_mu_;
  bool started_ = false;
  std::atomic<HWND> hwnd_{nullptr};
  std::jthread worker_;

  std::mutex cmd_mu_;
  std::deque<MediaCommand> cmds_;
};

WindowsMediaKeys& media_keys() {
  static WindowsMediaKeys instance;
  return instance;
}

template <typename Fn>
bool with_endpoint_volume(Fn&& fn) {
  const HRESULT hr_init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const bool need_uninit = (hr_init == S_OK || hr_init == S_FALSE);
  if (FAILED(hr_init) && hr_init != RPC_E_CHANGED_MODE) {
    return false;
  }
  bool ok = false;
  IMMDeviceEnumerator* enumerator = nullptr;
  if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                 kIidIMMDeviceEnumerator,
                                 reinterpret_cast<void**>(&enumerator))) &&
      enumerator != nullptr) {
    IMMDevice* device = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) &&
        device != nullptr) {
      IAudioEndpointVolume* ep = nullptr;
      if (SUCCEEDED(device->Activate(kIidIAudioEndpointVolume, CLSCTX_ALL, nullptr,
                                     reinterpret_cast<void**>(&ep))) &&
          ep != nullptr) {
        ok = fn(ep);
        ep->Release();
      }
      device->Release();
    }
    enumerator->Release();
  }
  if (need_uninit) {
    CoUninitialize();
  }
  return ok;
}

}  // namespace

export namespace pradio::platform {

[[nodiscard]] MediaCommand take_media_command() noexcept {
  media_keys().ensure_started();
  return media_keys().take();
}

[[nodiscard]] bool has_system_volume_control() noexcept {
  static const bool supported = []() {
    float v = 0.0f;
    return with_endpoint_volume([&](IAudioEndpointVolume* ep) {
      return SUCCEEDED(ep->GetMasterVolumeLevelScalar(&v));
    });
  }();
  return supported;
}

[[nodiscard]] double get_system_media_volume() noexcept {
  float v = 0.85f;
  (void)with_endpoint_volume([&](IAudioEndpointVolume* ep) {
    return SUCCEEDED(ep->GetMasterVolumeLevelScalar(&v));
  });
  return std::clamp(static_cast<double>(v), 0.0, 1.0);
}

void set_system_media_volume(double fraction) noexcept {
  const float clamped = static_cast<float>(std::clamp(fraction, 0.0, 1.0));
  (void)with_endpoint_volume([&](IAudioEndpointVolume* ep) {
    return SUCCEEDED(ep->SetMasterVolumeLevelScalar(clamped, nullptr));
  });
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
  (void)playing;
  (void)station_name;
  (void)track_title;
  media_keys().ensure_started();
}

[[nodiscard]] bool set_clipboard_text(std::string_view text) noexcept {
  const std::string copy(text);
  return SDL_SetClipboardText(copy.c_str());
}

}  // namespace pradio::platform
