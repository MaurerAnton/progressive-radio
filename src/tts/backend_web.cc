// SPDX-License-Identifier: AGPL-3.0-only
// pradio.tts.backend -- Web/Emscripten speech backend using browser
// window.speechSynthesis.
module;

#include <emscripten/emscripten.h>

export module pradio.tts.backend;

import std;

EM_JS(int, pradio_web_tts_available, (), {
  return (typeof window !== 'undefined' && 'speechSynthesis' in window &&
          typeof SpeechSynthesisUtterance !== 'undefined')
             ? 1
             : 0;
});

EM_JS(int, pradio_web_tts_speak, (const char* text, double rate, double volume), {
  if (typeof window === 'undefined' || !('speechSynthesis' in window)) {
    return 0;
  }
  try {
    const decoded = UTF8ToString(text);
    if (!decoded) return 0;
    window.speechSynthesis.cancel();
    const utterance = new SpeechSynthesisUtterance(decoded);
    utterance.rate = Math.min(3.0, Math.max(0.25, rate));
    utterance.volume = Math.min(1.0, Math.max(0.0, volume));
    window.speechSynthesis.speak(utterance);
    return 1;
  } catch (e) {
    return 0;
  }
});

EM_JS(void, pradio_web_tts_stop, (), {
  if (typeof window !== 'undefined' && 'speechSynthesis' in window) {
    try {
      window.speechSynthesis.cancel();
    } catch (e) {}
  }
});

export namespace pradio::tts::backend {

bool speak_native(std::string_view text, double rate, double volume) {
  if (text.empty()) {
    return false;
  }
  std::string owned(text);
  return pradio_web_tts_speak(owned.c_str(), rate, volume) != 0;
}

void stop_native() {
  pradio_web_tts_stop();
}

bool is_native_available() {
  return pradio_web_tts_available() != 0;
}

}  // namespace pradio::tts::backend
