// SPDX-License-Identifier: AGPL-3.0-only
// Process-wide queue for lock-screen and notification media controls on Android.
#ifndef PRADIO_MEDIA_COMMANDS_ANDROID_H
#define PRADIO_MEDIA_COMMANDS_ANDROID_H

#include <atomic>

enum class PradioAndroidMediaCommand : int {
  None = 0,
  TogglePlayPause = 1,
  NextStation = 2,
  PreviousStation = 3,
  Stop = 4,
};

inline std::atomic<int>& pradio_android_media_command_slot() {
  static std::atomic<int> slot{static_cast<int>(PradioAndroidMediaCommand::None)};
  return slot;
}

inline void pradio_android_push_media_command(PradioAndroidMediaCommand cmd) {
  pradio_android_media_command_slot().store(static_cast<int>(cmd),
                                            std::memory_order_release);
}

inline PradioAndroidMediaCommand pradio_android_take_media_command() {
  const int v = pradio_android_media_command_slot().exchange(
      static_cast<int>(PradioAndroidMediaCommand::None),
      std::memory_order_acq_rel);
  return static_cast<PradioAndroidMediaCommand>(v);
}

#endif  // PRADIO_MEDIA_COMMANDS_ANDROID_H
