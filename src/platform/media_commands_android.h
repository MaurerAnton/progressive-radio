// SPDX-License-Identifier: AGPL-3.0-only
// Process-wide queue for lock-screen and notification media controls on Android,
// plus shared MediaSession.Token storage so PlaybackService can attach
// Notification.MediaStyle on the initial foreground notification.
#ifndef PRADIO_MEDIA_COMMANDS_ANDROID_H
#define PRADIO_MEDIA_COMMANDS_ANDROID_H

#include <jni.h>

#include <atomic>
#include <deque>
#include <mutex>

enum class PradioAndroidMediaCommand : int {
  None = 0,
  TogglePlayPause = 1,
  NextStation = 2,
  PreviousStation = 3,
  Stop = 4,
};

inline std::mutex& pradio_android_media_mutex() {
  static std::mutex mu;
  return mu;
}

inline std::deque<PradioAndroidMediaCommand>& pradio_android_media_queue() {
  static std::deque<PradioAndroidMediaCommand> q;
  return q;
}

inline void pradio_android_push_media_command(PradioAndroidMediaCommand cmd) {
  if (cmd == PradioAndroidMediaCommand::None) {
    return;
  }
  std::lock_guard<std::mutex> lock(pradio_android_media_mutex());
  auto& q = pradio_android_media_queue();
  if (q.size() >= 32) {
    q.pop_front();
  }
  q.push_back(cmd);
}

inline PradioAndroidMediaCommand pradio_android_take_media_command() {
  std::lock_guard<std::mutex> lock(pradio_android_media_mutex());
  auto& q = pradio_android_media_queue();
  if (q.empty()) {
    return PradioAndroidMediaCommand::None;
  }
  const PradioAndroidMediaCommand cmd = q.front();
  q.pop_front();
  return cmd;
}

inline std::atomic<bool>& pradio_android_playing_flag() {
  static std::atomic<bool> playing{false};
  return playing;
}

inline void pradio_android_set_playing(bool playing) {
  pradio_android_playing_flag().store(playing, std::memory_order_release);
}

inline bool pradio_android_is_playing() {
  return pradio_android_playing_flag().load(std::memory_order_acquire);
}

inline jobject& pradio_android_session_token_ref() {
  static jobject token = nullptr;
  return token;
}

inline void pradio_android_set_media_session_token(JNIEnv* env, jobject local_token) {
  std::lock_guard<std::mutex> lock(pradio_android_media_mutex());
  jobject& stored = pradio_android_session_token_ref();
  if (stored != nullptr && env != nullptr) {
    env->DeleteGlobalRef(stored);
    stored = nullptr;
  }
  if (local_token != nullptr && env != nullptr) {
    stored = env->NewGlobalRef(local_token);
  }
}

inline jobject pradio_android_get_media_session_token(JNIEnv* env) {
  if (env == nullptr) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(pradio_android_media_mutex());
  jobject stored = pradio_android_session_token_ref();
  return stored != nullptr ? env->NewLocalRef(stored) : nullptr;
}

#endif  // PRADIO_MEDIA_COMMANDS_ANDROID_H
