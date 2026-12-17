// SPDX-License-Identifier: AGPL-3.0-only
// Android runtime initialization run once before the UI starts: configure XDG
// directories from SDL's internal/cache storage paths and ask for the Android
// 13+ POST_NOTIFICATIONS permission.
#include <SDL3/SDL.h>
#include <jni.h>

#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

struct jni_scope {
  JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  bool active = false;

  jni_scope() {
    if (env != nullptr) {
      active = env->PushLocalFrame(64) == JNI_OK;
    }
  }

  jni_scope(const jni_scope&) = delete;
  jni_scope& operator=(const jni_scope&) = delete;

  ~jni_scope() {
    if (env != nullptr) {
      if (env->ExceptionCheck()) {
        env->ExceptionClear();
      }
      if (active) {
        env->PopLocalFrame(nullptr);
      }
    }
  }
};

// On Android 13 (API 33) and later, notifications require runtime permission.
// Request it once at startup; the system records the answer.
void request_notification_permission(JNIEnv* env) {
  if (env == nullptr || SDL_GetAndroidSDKVersion() < 33) {
    return;
  }
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (activity == nullptr) {
    return;
  }
  jstring permission = env->NewStringUTF("android.permission.POST_NOTIFICATIONS");
  if (permission == nullptr) {
    return;
  }
  jclass context_class = env->FindClass("android/content/Context");
  if (context_class == nullptr || env->ExceptionCheck()) {
    return;
  }
  jmethodID check_id =
      env->GetMethodID(context_class, "checkSelfPermission", "(Ljava/lang/String;)I");
  if (check_id == nullptr || env->ExceptionCheck()) {
    return;
  }
  constexpr jint kPermissionGranted = 0;
  if (env->CallIntMethod(activity, check_id, permission) == kPermissionGranted ||
      env->ExceptionCheck()) {
    return;
  }
  jclass string_class = env->FindClass("java/lang/String");
  jclass activity_class = env->FindClass("android/app/Activity");
  if (string_class == nullptr || activity_class == nullptr || env->ExceptionCheck()) {
    return;
  }
  jobjectArray requested = env->NewObjectArray(1, string_class, permission);
  if (requested == nullptr || env->ExceptionCheck()) {
    return;
  }
  jmethodID request_id = env->GetMethodID(
      activity_class, "requestPermissions", "([Ljava/lang/String;I)V");
  if (request_id == nullptr || env->ExceptionCheck()) {
    return;
  }
  env->CallVoidMethod(activity, request_id, requested, 1);
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
  }
}

// Route hardware volume buttons to media stream (STREAM_MUSIC = 3) so physical
// side buttons always adjust radio playback volume.
void set_media_volume_control_stream(JNIEnv* env) {
  if (env == nullptr) {
    return;
  }
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (activity == nullptr) {
    return;
  }
  jclass activity_class = env->FindClass("android/app/Activity");
  if (activity_class == nullptr || env->ExceptionCheck()) {
    return;
  }
  jmethodID set_stream = env->GetMethodID(activity_class,
                                          "setVolumeControlStream", "(I)V");
  if (set_stream != nullptr && !env->ExceptionCheck()) {
    env->CallVoidMethod(activity, set_stream, 3);
  }
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
  }
}

}  // namespace

extern "C" bool pradio_android_initialize() {
  jni_scope jni;
  if (jni.env == nullptr || !jni.active) {
    return false;
  }

  const char* files = SDL_GetAndroidInternalStoragePath();
  const char* cache = SDL_GetAndroidCachePath();
  if (files == nullptr || cache == nullptr) {
    return false;
  }

  const std::filesystem::path root(files);
  const auto config = root / "config";
  const auto state = root / "state";
  const std::filesystem::path cache_root(cache);
  // Keep an empty directory for Skia's SkFontMgr_New_Custom_Directory so
  // startup does not synchronously scan hundreds of /system/fonts files
  // (including multi-megabyte CJK and variable fonts) on the app thread before
  // the first frame; Progressive Radio ships embedded Open Sans faces.
  const auto fonts_dir = cache_root / "pradio-fonts";
  std::error_code error;
  std::filesystem::create_directories(config, error);
  if (error) {
    return false;
  }
  std::filesystem::create_directories(state, error);
  if (error) {
    return false;
  }
  std::filesystem::create_directories(cache_root, error);
  if (error) {
    return false;
  }
  std::filesystem::create_directories(fonts_dir, error);
  if (error) {
    return false;
  }

  const std::string files_str = root.string();
  const std::string config_str = config.string();
  const std::string state_str = state.string();
  const std::string cache_str = cache_root.string();
  const std::string fonts_str = fonts_dir.string();
  if (::setenv("HOME", files_str.c_str(), 1) != 0 ||
      ::setenv("XDG_CONFIG_HOME", config_str.c_str(), 1) != 0 ||
      ::setenv("XDG_STATE_HOME", state_str.c_str(), 1) != 0 ||
      ::setenv("XDG_CACHE_HOME", cache_str.c_str(), 1) != 0 ||
      ::setenv("PRADIO_FONTS_DIR", fonts_str.c_str(), 1) != 0) {
    return false;
  }
  // Cap Skia's Ganesh GPU resource cache on mobile GPUs (default is 256 MiB).
  (void)::setenv("SKIFF_GPU_CACHE_MB", "48", 0);

  request_notification_permission(jni.env);
  set_media_volume_control_stream(jni.env);
  if (jni.env->ExceptionCheck()) {
    jni.env->ExceptionClear();
  }
  return true;
}
