// SPDX-License-Identifier: AGPL-3.0-only
// pradio.tts.backend -- Default fallback stub for platforms without a
// native speech backend overlay.
export module pradio.tts.backend;

import std;

export namespace pradio::tts::backend {

bool speak_native(std::string_view text, double rate, double volume) {
  (void)text;
  (void)rate;
  (void)volume;
  return false;
}

void stop_native() {}

bool is_native_available() {
  return false;
}

}  // namespace pradio::tts::backend
