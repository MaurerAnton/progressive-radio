// SPDX-License-Identifier: AGPL-3.0-only
// Progressive Radio on Android: NativeActivity is bridged by SDL3, stderr is
// forwarded to logcat under the "progressive-radio" tag, runtime directories
// are initialized before starting the UI, and C++ exceptions are caught and
// logged cleanly.
#include <SDL3/SDL.h>
#include <SDL3/SDL_nativeactivity.h>
#include <android/log.h>
#include <android/native_activity.h>

#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>
#include <thread>
#include <utility>

int pradio_main();
extern "C" bool pradio_android_initialize();

namespace {

constexpr const char* kLogTag = "progressive-radio";

std::atomic<unsigned> logged_events{0};

bool log_sdl_events(void*, SDL_Event* event) {
  const bool interesting =
      event->type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
      event->type == SDL_EVENT_MOUSE_BUTTON_UP ||
      event->type == SDL_EVENT_FINGER_DOWN ||
      event->type == SDL_EVENT_FINGER_UP ||
      event->type == SDL_EVENT_KEY_DOWN ||
      event->type == SDL_EVENT_WINDOW_SHOWN ||
      event->type == SDL_EVENT_WINDOW_RESIZED;
  if (interesting && logged_events.load() < 100) {
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "event: type %u",
                        static_cast<unsigned>(event->type));
    logged_events.fetch_add(1);
  }
  return false;
}

void log_stack_height() {
  pthread_attr_t attr;
  if (pthread_getattr_np(pthread_self(), &attr) != 0) {
    __android_log_print(ANDROID_LOG_INFO, kLogTag,
                        "unable to query thread stack size");
    return;
  }
  void* low = nullptr;
  std::size_t size = 0;
  pthread_attr_getstack(&attr, &low, &size);
  pthread_attr_destroy(&attr);
  __android_log_print(ANDROID_LOG_INFO, kLogTag, "thread stack size: %zu bytes",
                      size);
}

// Redirect stderr into a pipe drained by a detached thread into logcat so
// library diagnostics from skiff and SDL are visible in `adb logcat`.
void redirect_stderr_to_logcat() {
  static bool initialized = false;
  if (std::exchange(initialized, true)) {
    return;
  }
  int ends[2];
  if (pipe(ends) != 0) {
    return;
  }
  (void)fcntl(ends[1], F_SETPIPE_SZ, 1 << 20);
  if (dup2(ends[1], STDERR_FILENO) < 0) {
    close(ends[0]);
    close(ends[1]);
    return;
  }
  close(ends[1]);
  std::setvbuf(stderr, nullptr, _IONBF, 0);
  std::thread([from = ends[0]] {
    std::string pending;
    char chunk[1024];
    for (;;) {
      const ssize_t got = read(from, chunk, sizeof(chunk));
      if (got <= 0) {
        return;
      }
      pending.append(chunk, static_cast<std::size_t>(got));
      for (std::size_t end;
           (end = pending.find('\n')) != std::string::npos;
           pending.erase(0, end + 1)) {
        pending[end] = '\0';
        __android_log_write(ANDROID_LOG_INFO, kLogTag, pending.c_str());
      }
      if (pending.size() > 3000) {
        __android_log_write(ANDROID_LOG_INFO, kLogTag, pending.c_str());
        pending.clear();
      }
    }
  }).detach();
}

int run(int, char**) {
  redirect_stderr_to_logcat();
  __android_log_print(ANDROID_LOG_INFO, kLogTag, "starting (sdk=%d)",
                      SDL_GetAndroidSDKVersion());
  log_stack_height();
  try {
    if (!pradio_android_initialize()) {
      __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                          "Android storage initialization failed");
      return 1;
    }
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "android_init ok");
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE_PAUSEAUDIO, "0");
    SDL_EnableScreenSaver();
    SDL_AddEventWatch(&log_sdl_events, nullptr);
    const int result = pradio_main();
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "exited with %d", result);
    return result;
  } catch (const std::exception& error) {
    __android_log_print(ANDROID_LOG_ERROR, kLogTag, "uncaught exception: %s",
                        error.what());
    return 1;
  } catch (...) {
    __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                        "uncaught unknown exception");
    return 1;
  }
}

}  // namespace

extern "C" __attribute__((visibility("default"))) void
ANativeActivity_onCreate(ANativeActivity* activity, void* saved, size_t size) {
  SDL_AndroidNativeActivity(activity, saved, size, run);
}
