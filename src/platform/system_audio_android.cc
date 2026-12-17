// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.system_audio -- Android JNI implementation for system media
// volume, screen saver, partial wake lock, audio focus, and background
// playback notification.
module;

#include <SDL3/SDL.h>
#include <jni.h>

export module pradio.platform.system_audio;

import std;

namespace {

constexpr jint kStreamMusic = 3;
constexpr jint kAudioFocusGain = 1;
constexpr jint kAudioUsageMedia = 1;
constexpr jint kAudioContentTypeMusic = 2;
constexpr jint kPartialWakeLock = 1;
constexpr jint kNotificationId = 1001;
constexpr jint kImportanceLow = 2;
constexpr jint kPriorityLow = -1;
constexpr const char* kNotificationChannelId = "progressive_radio_playback";
constexpr const char* kNotificationChannelName = "Playback";
constexpr const char* kWakeLockTag = "ProgressiveRadio:Playback";
constexpr const char* kPackageName = "org.progressiveradio.app";
constexpr const char* kActivityClassName = "org.libsdl.nativeapp.NativeActivity";

void clear_exception(JNIEnv* env) noexcept {
  if (env != nullptr && env->ExceptionCheck()) {
    env->ExceptionClear();
  }
}

class JniFrame {
 public:
  JniFrame() : env_(static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv())) {
    ready_ = (env_ != nullptr) && (env_->PushLocalFrame(128) == JNI_OK);
  }
  JniFrame(const JniFrame&) = delete;
  JniFrame& operator=(const JniFrame&) = delete;
  ~JniFrame() {
    if (env_ != nullptr) {
      clear_exception(env_);
      if (ready_) {
        env_->PopLocalFrame(nullptr);
      }
    }
  }
  [[nodiscard]] JNIEnv* env() const noexcept { return ready_ ? env_ : nullptr; }

 private:
  JNIEnv* env_ = nullptr;
  bool ready_ = false;
};

[[nodiscard]] jstring string_of_utf8(JNIEnv* env, std::string_view text) {
  if (env == nullptr) {
    return nullptr;
  }
  const jsize len = static_cast<jsize>(text.size());
  jbyteArray bytes = env->NewByteArray(len);
  if (bytes == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  if (len > 0) {
    env->SetByteArrayRegion(bytes, 0, len,
                            reinterpret_cast<const jbyte*>(text.data()));
    if (env->ExceptionCheck()) {
      clear_exception(env);
      return nullptr;
    }
  }
  jclass string_class = env->FindClass("java/lang/String");
  if (string_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jmethodID ctor_id =
      env->GetMethodID(string_class, "<init>", "([BLjava/lang/String;)V");
  if (ctor_id == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jstring utf8_name = env->NewStringUTF("UTF-8");
  if (utf8_name == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  auto result = static_cast<jstring>(
      env->NewObject(string_class, ctor_id, bytes, utf8_name));
  if (env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  return result;
}

[[nodiscard]] jobject get_system_service(JNIEnv* env, jobject activity,
                                         const char* service_name) {
  if (env == nullptr || activity == nullptr || service_name == nullptr) {
    return nullptr;
  }
  jclass context_class = env->FindClass("android/content/Context");
  if (context_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jmethodID method = env->GetMethodID(
      context_class, "getSystemService",
      "(Ljava/lang/String;)Ljava/lang/Object;");
  if (method == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jstring name = env->NewStringUTF(service_name);
  if (name == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jobject service = env->CallObjectMethod(activity, method, name);
  if (env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  return service;
}

std::mutex& state_mu() {
  static std::mutex mu;
  return mu;
}

jobject& wake_lock_global() {
  static jobject lock = nullptr;
  return lock;
}

bool& channel_created() {
  static bool created = false;
  return created;
}

jobject& focus_request_global() {
  static jobject request = nullptr;
  return request;
}

void ensure_wake_lock(JNIEnv* env, jobject activity, bool acquire) {
  if (env == nullptr || activity == nullptr) {
    return;
  }
  jobject& global_lock = wake_lock_global();
  if (global_lock == nullptr && acquire) {
    jobject power_manager = get_system_service(env, activity, "power");
    if (power_manager == nullptr) {
      return;
    }
    jclass pm_class = env->FindClass("android/os/PowerManager");
    if (pm_class == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    jmethodID new_wl = env->GetMethodID(
        pm_class, "newWakeLock",
        "(ILjava/lang/String;)Landroid/os/PowerManager$WakeLock;");
    if (new_wl == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    jstring tag = env->NewStringUTF(kWakeLockTag);
    if (tag == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    jobject local_lock =
        env->CallObjectMethod(power_manager, new_wl, kPartialWakeLock, tag);
    if (env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    if (local_lock != nullptr) {
      global_lock = env->NewGlobalRef(local_lock);
    }
  }
  if (global_lock == nullptr) {
    return;
  }
  jclass wl_class = env->FindClass("android/os/PowerManager$WakeLock");
  if (wl_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (acquire) {
    if (jmethodID acq = env->GetMethodID(wl_class, "acquire", "()V")) {
      env->CallVoidMethod(global_lock, acq);
      clear_exception(env);
    }
  } else {
    if (jmethodID rel = env->GetMethodID(wl_class, "release", "()V")) {
      env->CallVoidMethod(global_lock, rel);
      clear_exception(env);
    }
  }
}

void request_audio_focus(JNIEnv* env, jobject audio_manager) {
  if (env == nullptr || audio_manager == nullptr) {
    return;
  }
  const jint sdk = SDL_GetAndroidSDKVersion();
  if (sdk >= 26) {
    jclass attrs_builder_class = env->FindClass("android/media/AudioAttributes$Builder");
    jclass focus_builder_class = env->FindClass("android/media/AudioFocusRequest$Builder");
    if (attrs_builder_class != nullptr && focus_builder_class != nullptr &&
        !env->ExceptionCheck()) {
      jmethodID attrs_ctor =
          env->GetMethodID(attrs_builder_class, "<init>", "()V");
      jmethodID set_usage = env->GetMethodID(
          attrs_builder_class, "setUsage",
          "(I)Landroid/media/AudioAttributes$Builder;");
      jmethodID set_content_type = env->GetMethodID(
          attrs_builder_class, "setContentType",
          "(I)Landroid/media/AudioAttributes$Builder;");
      jmethodID attrs_build = env->GetMethodID(
          attrs_builder_class, "build", "()Landroid/media/AudioAttributes;");
      jmethodID focus_ctor = env->GetMethodID(focus_builder_class, "<init>", "(I)V");
      jmethodID set_attrs = env->GetMethodID(
          focus_builder_class, "setAudioAttributes",
          "(Landroid/media/AudioAttributes;)Landroid/media/AudioFocusRequest$Builder;");
      jmethodID focus_build = env->GetMethodID(
          focus_builder_class, "build", "()Landroid/media/AudioFocusRequest;");
      if (attrs_ctor != nullptr && set_usage != nullptr &&
          set_content_type != nullptr && attrs_build != nullptr &&
          focus_ctor != nullptr && set_attrs != nullptr &&
          focus_build != nullptr && !env->ExceptionCheck()) {
        jobject attrs_builder =
            env->NewObject(attrs_builder_class, attrs_ctor);
        if (attrs_builder != nullptr && !env->ExceptionCheck()) {
          jobject b1 = env->CallObjectMethod(attrs_builder, set_usage,
                                             kAudioUsageMedia);
          jobject b2 = (b1 != nullptr)
                           ? env->CallObjectMethod(b1, set_content_type,
                                                   kAudioContentTypeMusic)
                           : nullptr;
          jobject attrs = env->CallObjectMethod(
              b2 != nullptr ? b2 : attrs_builder, attrs_build);
          if (attrs != nullptr && !env->ExceptionCheck()) {
            jobject focus_builder =
                env->NewObject(focus_builder_class, focus_ctor, kAudioFocusGain);
            if (focus_builder != nullptr && !env->ExceptionCheck()) {
              jobject fb = env->CallObjectMethod(focus_builder, set_attrs, attrs);
              jobject request = env->CallObjectMethod(
                  fb != nullptr ? fb : focus_builder, focus_build);
              if (request != nullptr && !env->ExceptionCheck()) {
                jclass am_class = env->FindClass("android/media/AudioManager");
                if (am_class != nullptr && !env->ExceptionCheck()) {
                  jmethodID req_id = env->GetMethodID(
                      am_class, "requestAudioFocus",
                      "(Landroid/media/AudioFocusRequest;)I");
                  if (req_id != nullptr && !env->ExceptionCheck()) {
                    jobject& stored = focus_request_global();
                    if (stored != nullptr) {
                      env->DeleteGlobalRef(stored);
                    }
                    stored = env->NewGlobalRef(request);
                    (void)env->CallIntMethod(audio_manager, req_id, request);
                    clear_exception(env);
                    return;
                  }
                }
              }
            }
          }
        }
      }
    }
    clear_exception(env);
  }

  // Legacy fallback (API < 26 or if builder failed).
  jclass am_class = env->FindClass("android/media/AudioManager");
  if (am_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  jmethodID legacy_req = env->GetMethodID(
      am_class, "requestAudioFocus",
      "(Landroid/media/AudioManager$OnAudioFocusChangeListener;II)I");
  if (legacy_req != nullptr && !env->ExceptionCheck()) {
    (void)env->CallIntMethod(audio_manager, legacy_req,
                             static_cast<jobject>(nullptr), kStreamMusic,
                             kAudioFocusGain);
    clear_exception(env);
  } else {
    clear_exception(env);
  }
}

void abandon_audio_focus(JNIEnv* env, jobject audio_manager) {
  if (env == nullptr || audio_manager == nullptr) {
    return;
  }
  jclass am_class = env->FindClass("android/media/AudioManager");
  if (am_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  jobject& stored = focus_request_global();
  if (stored != nullptr) {
    if (jmethodID abandon_req = env->GetMethodID(
            am_class, "abandonAudioFocusRequest",
            "(Landroid/media/AudioFocusRequest;)I")) {
      (void)env->CallIntMethod(audio_manager, abandon_req, stored);
      clear_exception(env);
    }
    env->DeleteGlobalRef(stored);
    stored = nullptr;
  }
  jmethodID abandon = env->GetMethodID(
      am_class, "abandonAudioFocus",
      "(Landroid/media/AudioManager$OnAudioFocusChangeListener;)I");
  if (abandon != nullptr && !env->ExceptionCheck()) {
    (void)env->CallIntMethod(audio_manager, abandon,
                             static_cast<jobject>(nullptr));
    clear_exception(env);
  } else {
    clear_exception(env);
  }
}

void ensure_notification_channel(JNIEnv* env, jobject activity) {
  if (env == nullptr || activity == nullptr || channel_created()) {
    return;
  }
  if (SDL_GetAndroidSDKVersion() < 26) {
    channel_created() = true;
    return;
  }
  jobject notif_mgr = get_system_service(env, activity, "notification");
  if (notif_mgr == nullptr) {
    return;
  }
  jclass channel_class = env->FindClass("android/app/NotificationChannel");
  jclass notif_mgr_class = env->FindClass("android/app/NotificationManager");
  if (channel_class == nullptr || notif_mgr_class == nullptr ||
      env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  jmethodID channel_ctor = env->GetMethodID(
      channel_class, "<init>",
      "(Ljava/lang/String;Ljava/lang/CharSequence;I)V");
  jmethodID create_channel = env->GetMethodID(
      notif_mgr_class, "createNotificationChannel",
      "(Landroid/app/NotificationChannel;)V");
  if (channel_ctor == nullptr || create_channel == nullptr ||
      env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  jstring id = env->NewStringUTF(kNotificationChannelId);
  jstring name = env->NewStringUTF(kNotificationChannelName);
  if (id == nullptr || name == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  jobject channel =
      env->NewObject(channel_class, channel_ctor, id, name, kImportanceLow);
  if (channel != nullptr && !env->ExceptionCheck()) {
    if (jmethodID silent = env->GetMethodID(channel_class, "setSound",
                                            "(Landroid/net/Uri;Landroid/media/AudioAttributes;)V")) {
      env->CallVoidMethod(channel, silent, static_cast<jobject>(nullptr),
                          static_cast<jobject>(nullptr));
      clear_exception(env);
    }
    env->CallVoidMethod(notif_mgr, create_channel, channel);
    clear_exception(env);
    channel_created() = true;
  } else {
    clear_exception(env);
  }
}

void post_playback_notification(JNIEnv* env, jobject activity,
                                std::string_view station_name,
                                std::string_view track_title) {
  if (env == nullptr || activity == nullptr) {
    return;
  }
  jobject notif_mgr = get_system_service(env, activity, "notification");
  if (notif_mgr == nullptr) {
    return;
  }
  jclass context_class = env->FindClass("android/content/Context");
  if (context_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  jobject app_context = activity;
  if (jmethodID get_app_ctx =
          env->GetMethodID(context_class, "getApplicationContext",
                           "()Landroid/content/Context;")) {
    if (jobject ctx = env->CallObjectMethod(activity, get_app_ctx);
        ctx != nullptr && !env->ExceptionCheck()) {
      app_context = ctx;
    } else {
      clear_exception(env);
    }
  }

  const jint sdk = SDL_GetAndroidSDKVersion();
  jclass builder_class = env->FindClass("android/app/Notification$Builder");
  if (builder_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  jobject builder = nullptr;
  if (sdk >= 26) {
    jmethodID ctor = env->GetMethodID(
        builder_class, "<init>",
        "(Landroid/content/Context;Ljava/lang/String;)V");
    jstring channel_id = env->NewStringUTF(kNotificationChannelId);
    if (ctor != nullptr && channel_id != nullptr && !env->ExceptionCheck()) {
      builder = env->NewObject(builder_class, ctor, app_context, channel_id);
    }
  } else {
    jmethodID ctor =
        env->GetMethodID(builder_class, "<init>", "(Landroid/content/Context;)V");
    if (ctor != nullptr && !env->ExceptionCheck()) {
      builder = env->NewObject(builder_class, ctor, app_context);
    }
  }
  if (builder == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }

  // Small icon: android.R.drawable.ic_media_play via reflection.
  jclass r_drawable = env->FindClass("android/R$drawable");
  if (r_drawable != nullptr && !env->ExceptionCheck()) {
    if (jfieldID icon_field = env->GetStaticFieldID(
            r_drawable, "ic_media_play", "I")) {
      const jint icon_id = env->GetStaticIntField(r_drawable, icon_field);
      if (!env->ExceptionCheck()) {
        if (jmethodID set_icon = env->GetMethodID(
                builder_class, "setSmallIcon", "(I)Landroid/app/Notification$Builder;")) {
          (void)env->CallObjectMethod(builder, set_icon, icon_id);
          clear_exception(env);
        }
      }
    }
  }
  clear_exception(env);

  if (jmethodID set_title = env->GetMethodID(
          builder_class, "setContentTitle",
          "(Ljava/lang/CharSequence;)Landroid/app/Notification$Builder;")) {
    if (jstring title = string_of_utf8(env, station_name)) {
      (void)env->CallObjectMethod(builder, set_title, title);
      clear_exception(env);
    }
  }
  if (jmethodID set_text = env->GetMethodID(
          builder_class, "setContentText",
          "(Ljava/lang/CharSequence;)Landroid/app/Notification$Builder;")) {
    if (jstring text = string_of_utf8(env, track_title)) {
      (void)env->CallObjectMethod(builder, set_text, text);
      clear_exception(env);
    }
  }
  if (jmethodID set_ongoing = env->GetMethodID(
          builder_class, "setOngoing",
          "(Z)Landroid/app/Notification$Builder;")) {
    (void)env->CallObjectMethod(builder, set_ongoing, JNI_TRUE);
    clear_exception(env);
  }
  if (jmethodID set_alert_once = env->GetMethodID(
          builder_class, "setOnlyAlertOnce",
          "(Z)Landroid/app/Notification$Builder;")) {
    (void)env->CallObjectMethod(builder, set_alert_once, JNI_TRUE);
    clear_exception(env);
  }
  if (sdk >= 26) {
    if (jmethodID set_silent = env->GetMethodID(
            builder_class, "setSilent",
            "(Z)Landroid/app/Notification$Builder;")) {
      (void)env->CallObjectMethod(builder, set_silent, JNI_TRUE);
      clear_exception(env);
    }
  } else {
    if (jmethodID set_priority = env->GetMethodID(
            builder_class, "setPriority",
            "(I)Landroid/app/Notification$Builder;")) {
      (void)env->CallObjectMethod(builder, set_priority, kPriorityLow);
      clear_exception(env);
    }
  }

  // Content intent launching back into Progressive Radio.
  jclass intent_class = env->FindClass("android/content/Intent");
  jclass pending_class = env->FindClass("android/app/PendingIntent");
  if (intent_class != nullptr && pending_class != nullptr &&
      !env->ExceptionCheck()) {
    jobject intent = nullptr;
    jmethodID intent_ctor = env->GetMethodID(intent_class, "<init>", "()V");
    if (intent_ctor != nullptr) {
      intent = env->NewObject(intent_class, intent_ctor);
      if (jmethodID set_class = env->GetMethodID(
              intent_class, "setClassName",
              "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;");
          set_class != nullptr && intent != nullptr) {
        jstring pkg = env->NewStringUTF(kPackageName);
        jstring cls = env->NewStringUTF(kActivityClassName);
        if (pkg != nullptr && cls != nullptr) {
          (void)env->CallObjectMethod(intent, set_class, pkg, cls);
        }
      }
      if (jmethodID add_flags = env->GetMethodID(
              intent_class, "addFlags", "(I)Landroid/content/Intent;")) {
        // FLAG_ACTIVITY_NEW_TASK (0x10000000) | FLAG_ACTIVITY_SINGLE_TOP (0x20000000)
        (void)env->CallObjectMethod(intent, add_flags, 0x30000000);
      }
      clear_exception(env);
    }
    if (intent != nullptr && !env->ExceptionCheck()) {
      jmethodID get_activity = env->GetStaticMethodID(
          pending_class, "getActivity",
          "(Landroid/content/Context;ILandroid/content/Intent;I)Landroid/app/PendingIntent;");
      if (get_activity != nullptr && !env->ExceptionCheck()) {
        const jint flags = (sdk >= 23) ? (0x08000000 | 0x04000000) : 0x08000000;
        jobject pending =
            env->CallStaticObjectMethod(pending_class, get_activity,
                                        app_context, 0, intent, flags);
        if (pending != nullptr && !env->ExceptionCheck()) {
          if (jmethodID set_content_intent = env->GetMethodID(
                  builder_class, "setContentIntent",
                  "(Landroid/app/PendingIntent;)Landroid/app/Notification$Builder;")) {
            (void)env->CallObjectMethod(builder, set_content_intent, pending);
          }
        }
        clear_exception(env);
      }
    }
  }
  clear_exception(env);

  if (jmethodID build = env->GetMethodID(
          builder_class, "build", "()Landroid/app/Notification;")) {
    jobject notification = env->CallObjectMethod(builder, build);
    if (notification != nullptr && !env->ExceptionCheck()) {
      jclass notif_mgr_class = env->FindClass("android/app/NotificationManager");
      if (notif_mgr_class != nullptr && !env->ExceptionCheck()) {
        if (jmethodID notify_method = env->GetMethodID(
                notif_mgr_class, "notify", "(ILandroid/app/Notification;)V")) {
          env->CallVoidMethod(notif_mgr, notify_method, kNotificationId,
                              notification);
        }
      }
    }
  }
  clear_exception(env);
}

void cancel_playback_notification(JNIEnv* env, jobject activity) {
  if (env == nullptr || activity == nullptr) {
    return;
  }
  jobject notif_mgr = get_system_service(env, activity, "notification");
  if (notif_mgr == nullptr) {
    return;
  }
  jclass notif_mgr_class = env->FindClass("android/app/NotificationManager");
  if (notif_mgr_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (jmethodID cancel = env->GetMethodID(notif_mgr_class, "cancel", "(I)V")) {
    env->CallVoidMethod(notif_mgr, cancel, kNotificationId);
  }
  clear_exception(env);
}

}  // namespace

export namespace pradio::platform {

[[nodiscard]] bool has_system_volume_control() noexcept {
  return true;
}

[[nodiscard]] double get_system_media_volume() noexcept {
  const JniFrame frame;
  JNIEnv* env = frame.env();
  if (env == nullptr) {
    return 0.85;
  }
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (activity == nullptr) {
    return 0.85;
  }
  jobject audio_manager = get_system_service(env, activity, "audio");
  if (audio_manager == nullptr) {
    return 0.85;
  }
  jclass am_class = env->FindClass("android/media/AudioManager");
  if (am_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return 0.85;
  }
  jmethodID get_volume =
      env->GetMethodID(am_class, "getStreamVolume", "(I)I");
  jmethodID get_max =
      env->GetMethodID(am_class, "getStreamMaxVolume", "(I)I");
  if (get_volume == nullptr || get_max == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return 0.85;
  }
  const jint current =
      env->CallIntMethod(audio_manager, get_volume, kStreamMusic);
  if (env->ExceptionCheck()) {
    clear_exception(env);
    return 0.85;
  }
  const jint max_volume =
      env->CallIntMethod(audio_manager, get_max, kStreamMusic);
  if (env->ExceptionCheck() || max_volume <= 0) {
    clear_exception(env);
    return 0.85;
  }
  return std::clamp(static_cast<double>(current) /
                        static_cast<double>(max_volume),
                    0.0, 1.0);
}

void set_system_media_volume(double fraction) noexcept {
  const double clamped = std::clamp(fraction, 0.0, 1.0);
  const JniFrame frame;
  JNIEnv* env = frame.env();
  if (env == nullptr) {
    return;
  }
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (activity == nullptr) {
    return;
  }
  jobject audio_manager = get_system_service(env, activity, "audio");
  if (audio_manager == nullptr) {
    return;
  }
  jclass am_class = env->FindClass("android/media/AudioManager");
  if (am_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  jmethodID get_max =
      env->GetMethodID(am_class, "getStreamMaxVolume", "(I)I");
  jmethodID set_vol =
      env->GetMethodID(am_class, "setStreamVolume", "(III)V");
  if (get_max == nullptr || set_vol == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  const jint max_volume =
      env->CallIntMethod(audio_manager, get_max, kStreamMusic);
  if (env->ExceptionCheck() || max_volume <= 0) {
    clear_exception(env);
    return;
  }
  const jint target = static_cast<jint>(std::clamp<long>(
      std::lround(clamped * static_cast<double>(max_volume)),
      0L, static_cast<long>(max_volume)));
  env->CallVoidMethod(audio_manager, set_vol, kStreamMusic, target, 0);
  clear_exception(env);
}

void set_keep_screen_on(bool keep_on) noexcept {
  if (keep_on) {
    (void)SDL_DisableScreenSaver();
  } else {
    (void)SDL_EnableScreenSaver();
  }
}

void set_background_playback_active(bool playing,
                                    std::string_view station_name,
                                    std::string_view track_title) noexcept {
  std::lock_guard<std::mutex> lock(state_mu());
  const JniFrame frame;
  JNIEnv* env = frame.env();
  if (env == nullptr) {
    return;
  }
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (activity == nullptr) {
    return;
  }
  if (playing) {
    ensure_wake_lock(env, activity, true);
    jobject audio_manager = get_system_service(env, activity, "audio");
    request_audio_focus(env, audio_manager);
    ensure_notification_channel(env, activity);
    post_playback_notification(env, activity, station_name, track_title);
  } else {
    ensure_wake_lock(env, activity, false);
    jobject audio_manager = get_system_service(env, activity, "audio");
    abandon_audio_focus(env, audio_manager);
    cancel_playback_notification(env, activity);
  }
}

}  // namespace pradio::platform
