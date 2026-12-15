// SPDX-License-Identifier: AGPL-3.0-only
// pradio.tts.backend -- Windows SAPI5 COM speech backend using ISpVoice::Speak
// with asynchronous flushing.
module;

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define INITGUID
#include <windows.h>
#include <objbase.h>
#include <sapi.h>

export module pradio.tts.backend;

import std;

namespace {

HRESULT g_com_init_result = RPC_E_CHANGED_MODE;
bool g_com_tried = false;
ISpVoice* g_voice = nullptr;
std::mutex g_tts_mutex;

bool ensure_voice() {
  if (!g_com_tried) {
    g_com_tried = true;
    g_com_init_result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  }
  if (g_voice != nullptr) {
    return true;
  }
  if (g_com_init_result != S_OK && g_com_init_result != S_FALSE &&
      g_com_init_result != RPC_E_CHANGED_MODE) {
    return false;
  }
  ISpVoice* voice = nullptr;
  const HRESULT hr = CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL,
                                      IID_ISpVoice,
                                      reinterpret_cast<void**>(&voice));
  if (FAILED(hr) || voice == nullptr) {
    return false;
  }
  g_voice = voice;
  return true;
}

std::wstring utf8_to_wide(std::string_view text) {
  if (text.empty()) {
    return {};
  }
  const int needed = MultiByteToWideChar(
      CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  if (needed <= 0) {
    return {};
  }
  std::wstring wide(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(),
                      static_cast<int>(text.size()), wide.data(), needed);
  return wide;
}

}  // namespace

export namespace pradio::tts::backend {

bool speak_native(std::string_view text, double rate, double volume) {
  if (text.empty()) {
    return false;
  }
  std::lock_guard lock(g_tts_mutex);
  if (!ensure_voice()) {
    return false;
  }

  // SAPI rate is -10..10 (0 is normal).
  const LONG sapi_rate = std::clamp<LONG>(
      static_cast<LONG>(std::lround((rate - 1.0) * 5.0)), -10, 10);
  const USHORT sapi_vol = std::clamp<USHORT>(
      static_cast<USHORT>(std::lround(std::clamp(volume, 0.0, 1.0) * 100.0)),
      0, 100);
  (void)g_voice->SetRate(sapi_rate);
  (void)g_voice->SetVolume(sapi_vol);

  const std::wstring wide = utf8_to_wide(text);
  if (wide.empty()) {
    return false;
  }
  const HRESULT hr =
      g_voice->Speak(wide.c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
  return SUCCEEDED(hr);
}

void stop_native() {
  std::lock_guard lock(g_tts_mutex);
  if (g_voice != nullptr) {
    (void)g_voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
  }
}

bool is_native_available() {
  std::lock_guard lock(g_tts_mutex);
  return ensure_voice();
}

}  // namespace pradio::tts::backend
