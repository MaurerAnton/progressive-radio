// SPDX-License-Identifier: AGPL-3.0-only
// Native JNI implementation of org.progressiveradio.app.PlaybackService:
// runs a background media foreground service with a silent ongoing
// notification so Android keeps playback alive and routes hardware volume
// keys to media.
#include <jni.h>

#include <string>
#include <string_view>

#include "media_commands_android.h"

namespace {

constexpr const char* kNotificationChannelId = "progressive_radio_playback";
constexpr const char* kNotificationChannelName = "Playback";
constexpr const char* kPackageName = "org.progressiveradio.app";
constexpr const char* kActivityClassName = "org.libsdl.nativeapp.NativeActivity";
constexpr jint kNotificationId = 1001;
constexpr jint kImportanceLow = 2;
constexpr jint kPriorityLow = -1;
constexpr jint kForegroundServiceTypeMediaPlayback = 2;
constexpr jint kStartNotSticky = 2;
constexpr jint kVisibilityPublic = 1;
constexpr jint kStopForegroundRemove = 1;

void clear_exception(JNIEnv* env) noexcept {
  if (env != nullptr && env->ExceptionCheck()) {
    env->ExceptionClear();
  }
}

class JniFrame {
 public:
  explicit JniFrame(JNIEnv* env) : env_(env) {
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

// Read Build.VERSION.SDK_INT directly through JNI rather than via SDL so this
// service remains safe even if Android starts it before SDL initializes.
[[nodiscard]] jint read_sdk_int(JNIEnv* env) noexcept {
  if (env == nullptr) {
    return 0;
  }
  jclass version_class = env->FindClass("android/os/Build$VERSION");
  if (version_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return 0;
  }
  jfieldID sdk_field = env->GetStaticFieldID(version_class, "SDK_INT", "I");
  if (sdk_field == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return 0;
  }
  const jint sdk = env->GetStaticIntField(version_class, sdk_field);
  if (env->ExceptionCheck()) {
    clear_exception(env);
    return 0;
  }
  return sdk;
}

[[nodiscard]] jobject get_system_service(JNIEnv* env, jobject context,
                                         const char* service_name) {
  if (env == nullptr || context == nullptr || service_name == nullptr) {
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
  jobject service = env->CallObjectMethod(context, method, name);
  if (env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  return service;
}

[[nodiscard]] jstring get_string_extra(JNIEnv* env, jobject intent,
                                       const char* key) {
  if (env == nullptr || intent == nullptr || key == nullptr) {
    return nullptr;
  }
  jclass intent_class = env->FindClass("android/content/Intent");
  if (intent_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jmethodID method = env->GetMethodID(
      intent_class, "getStringExtra",
      "(Ljava/lang/String;)Ljava/lang/String;");
  if (method == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jstring jkey = env->NewStringUTF(key);
  if (jkey == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  auto value =
      static_cast<jstring>(env->CallObjectMethod(intent, method, jkey));
  if (env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  return value;
}

[[nodiscard]] bool string_equals_ascii(JNIEnv* env, jstring value,
                                       const char* expected) {
  if (env == nullptr || value == nullptr || expected == nullptr) {
    return false;
  }
  const char* utf8 = env->GetStringUTFChars(value, nullptr);
  if (utf8 == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return false;
  }
  const bool matches = std::string_view(utf8) == expected;
  env->ReleaseStringUTFChars(value, utf8);
  return matches;
}

void ensure_notification_channel(JNIEnv* env, jobject context, jint sdk) {
  if (env == nullptr || context == nullptr || sdk < 26) {
    return;
  }
  jobject notif_mgr = get_system_service(env, context, "notification");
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
  if (channel == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (jmethodID set_sound = env->GetMethodID(
          channel_class, "setSound",
          "(Landroid/net/Uri;Landroid/media/AudioAttributes;)V")) {
    env->CallVoidMethod(channel, set_sound, static_cast<jobject>(nullptr),
                        static_cast<jobject>(nullptr));
    clear_exception(env);
  } else {
    clear_exception(env);
  }
  if (jmethodID enable_vibration =
          env->GetMethodID(channel_class, "enableVibration", "(Z)V")) {
    env->CallVoidMethod(channel, enable_vibration, JNI_FALSE);
    clear_exception(env);
  } else {
    clear_exception(env);
  }
  env->CallVoidMethod(notif_mgr, create_channel, channel);
  clear_exception(env);
}

[[nodiscard]] jobject make_service_action_pending_intent(JNIEnv* env,
                                                           jobject service,
                                                           jint sdk,
                                                           const char* action_name,
                                                           int request_code) {
  if (env == nullptr || service == nullptr || action_name == nullptr) {
    return nullptr;
  }
  jclass intent_class = env->FindClass("android/content/Intent");
  jclass pending_class = env->FindClass("android/app/PendingIntent");
  if (intent_class == nullptr || pending_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jobject intent = nullptr;
  if (jmethodID ctor = env->GetMethodID(intent_class, "<init>", "()V")) {
    intent = env->NewObject(intent_class, ctor);
  }
  clear_exception(env);
  if (intent != nullptr) {
    if (jmethodID set_class = env->GetMethodID(
            intent_class, "setClassName",
            "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;")) {
      jstring pkg = env->NewStringUTF(kPackageName);
      jstring cls = env->NewStringUTF("org.progressiveradio.app.PlaybackService");
      if (pkg != nullptr && cls != nullptr && !env->ExceptionCheck()) {
        (void)env->CallObjectMethod(intent, set_class, pkg, cls);
      }
      clear_exception(env);
    }
    if (jmethodID put_extra = env->GetMethodID(
            intent_class, "putExtra",
            "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;")) {
      jstring key = env->NewStringUTF("action");
      jstring val = env->NewStringUTF(action_name);
      if (key != nullptr && val != nullptr && !env->ExceptionCheck()) {
        (void)env->CallObjectMethod(intent, put_extra, key, val);
      }
      clear_exception(env);
    }
    if (jmethodID add_flags = env->GetMethodID(
            intent_class, "addFlags", "(I)Landroid/content/Intent;")) {
      (void)env->CallObjectMethod(intent, add_flags, 0x10000000);
    }
    clear_exception(env);
  }
  jobject pending = nullptr;
  if (intent != nullptr) {
    if (jmethodID get_service = env->GetStaticMethodID(
            pending_class, "getService",
            "(Landroid/content/Context;ILandroid/content/Intent;I)Landroid/app/PendingIntent;")) {
      const jint flags = (sdk >= 23) ? (0x08000000 | 0x04000000) : 0x08000000;
      pending = env->CallStaticObjectMethod(pending_class, get_service, service,
                                           request_code, intent, flags);
    }
    clear_exception(env);
  }
  return pending;
}

void add_media_action(JNIEnv* env, jobject builder, jclass builder_class,
                      jobject service, jint sdk, const char* icon_name,
                      const char* title, const char* action_name,
                      int request_code) {
  if (env == nullptr || builder == nullptr || builder_class == nullptr ||
      service == nullptr) {
    return;
  }
  jint icon_id = 0;
  if (jclass drawable_class = env->FindClass("android/R$drawable");
      drawable_class != nullptr && !env->ExceptionCheck()) {
    if (jfieldID f = env->GetStaticFieldID(drawable_class, icon_name, "I");
        f != nullptr && !env->ExceptionCheck()) {
      icon_id = env->GetStaticIntField(drawable_class, f);
    }
    clear_exception(env);
  } else {
    clear_exception(env);
  }
  jobject pending = make_service_action_pending_intent(env, service, sdk, action_name,
                                                        request_code);
  if (pending == nullptr) {
    return;
  }
  if (jmethodID add_action = env->GetMethodID(
          builder_class, "addAction",
          "(ILjava/lang/CharSequence;Landroid/app/PendingIntent;)Landroid/app/Notification$Builder;")) {
    jstring text = env->NewStringUTF(title);
    if (text != nullptr && !env->ExceptionCheck()) {
      (void)env->CallObjectMethod(builder, add_action, icon_id, text, pending);
    }
    clear_exception(env);
  } else {
    clear_exception(env);
  }
}

[[nodiscard]] jobject build_playback_notification(JNIEnv* env, jobject service,
                                                  jint sdk, jstring station,
                                                  jstring track) {
  if (env == nullptr || service == nullptr) {
    return nullptr;
  }
  jclass builder_class = env->FindClass("android/app/Notification$Builder");
  if (builder_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jobject builder = nullptr;
  if (sdk >= 26) {
    jmethodID ctor = env->GetMethodID(
        builder_class, "<init>",
        "(Landroid/content/Context;Ljava/lang/String;)V");
    jstring channel_id = env->NewStringUTF(kNotificationChannelId);
    if (ctor != nullptr && channel_id != nullptr && !env->ExceptionCheck()) {
      builder = env->NewObject(builder_class, ctor, service, channel_id);
    }
  } else {
    jmethodID ctor =
        env->GetMethodID(builder_class, "<init>", "(Landroid/content/Context;)V");
    if (ctor != nullptr && !env->ExceptionCheck()) {
      builder = env->NewObject(builder_class, ctor, service);
    }
  }
  if (builder == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }

  // Small icon: android.R.drawable.ic_media_play.
  jclass r_drawable = env->FindClass("android/R$drawable");
  if (r_drawable != nullptr && !env->ExceptionCheck()) {
    if (jfieldID icon_field =
            env->GetStaticFieldID(r_drawable, "ic_media_play", "I")) {
      if (!env->ExceptionCheck()) {
        const jint icon_id = env->GetStaticIntField(r_drawable, icon_field);
        if (!env->ExceptionCheck()) {
          if (jmethodID set_icon = env->GetMethodID(
                  builder_class, "setSmallIcon",
                  "(I)Landroid/app/Notification$Builder;")) {
            (void)env->CallObjectMethod(builder, set_icon, icon_id);
            clear_exception(env);
          }
        }
      }
    }
  }
  clear_exception(env);

  if (station != nullptr) {
    if (jmethodID set_title = env->GetMethodID(
            builder_class, "setContentTitle",
            "(Ljava/lang/CharSequence;)Landroid/app/Notification$Builder;")) {
      (void)env->CallObjectMethod(builder, set_title, station);
      clear_exception(env);
    }
  }
  if (track != nullptr) {
    if (jmethodID set_text = env->GetMethodID(
            builder_class, "setContentText",
            "(Ljava/lang/CharSequence;)Landroid/app/Notification$Builder;")) {
      (void)env->CallObjectMethod(builder, set_text, track);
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
  if (sdk >= 29) {
    if (jmethodID set_silent = env->GetMethodID(
            builder_class, "setSilent",
            "(Z)Landroid/app/Notification$Builder;")) {
      (void)env->CallObjectMethod(builder, set_silent, JNI_TRUE);
      clear_exception(env);
    }
  } else if (jmethodID set_priority = env->GetMethodID(
                 builder_class, "setPriority",
                 "(I)Landroid/app/Notification$Builder;")) {
    (void)env->CallObjectMethod(builder, set_priority, kPriorityLow);
    clear_exception(env);
  }
  if (jmethodID set_category = env->GetMethodID(
          builder_class, "setCategory",
          "(Ljava/lang/String;)Landroid/app/Notification$Builder;")) {
    jstring transport = env->NewStringUTF("transport");
    if (transport != nullptr && !env->ExceptionCheck()) {
      (void)env->CallObjectMethod(builder, set_category, transport);
    }
    clear_exception(env);
  } else {
    clear_exception(env);
  }
  if (jmethodID set_visibility = env->GetMethodID(
          builder_class, "setVisibility",
          "(I)Landroid/app/Notification$Builder;")) {
    (void)env->CallObjectMethod(builder, set_visibility, kVisibilityPublic);
    clear_exception(env);
  } else {
    clear_exception(env);
  }

  // Content intent launching NativeActivity.
  jclass intent_class = env->FindClass("android/content/Intent");
  jclass pending_class = env->FindClass("android/app/PendingIntent");
  if (intent_class != nullptr && pending_class != nullptr &&
      !env->ExceptionCheck()) {
    jobject intent = nullptr;
    if (jmethodID intent_ctor =
            env->GetMethodID(intent_class, "<init>", "()V")) {
      intent = env->NewObject(intent_class, intent_ctor);
      if (intent != nullptr && !env->ExceptionCheck()) {
        if (jmethodID set_class = env->GetMethodID(
                intent_class, "setClassName",
                "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;")) {
          jstring pkg = env->NewStringUTF(kPackageName);
          jstring cls = env->NewStringUTF(kActivityClassName);
          if (pkg != nullptr && cls != nullptr && !env->ExceptionCheck()) {
            (void)env->CallObjectMethod(intent, set_class, pkg, cls);
          }
        }
        clear_exception(env);
        if (jmethodID add_flags = env->GetMethodID(
                intent_class, "addFlags", "(I)Landroid/content/Intent;")) {
          // FLAG_ACTIVITY_NEW_TASK | FLAG_ACTIVITY_SINGLE_TOP
          (void)env->CallObjectMethod(intent, add_flags, 0x30000000);
        }
        clear_exception(env);
      }
    }
    clear_exception(env);
    if (intent != nullptr && !env->ExceptionCheck()) {
      if (jmethodID get_activity = env->GetStaticMethodID(
              pending_class, "getActivity",
              "(Landroid/content/Context;ILandroid/content/Intent;I)Landroid/app/PendingIntent;")) {
        // FLAG_UPDATE_CURRENT | FLAG_IMMUTABLE on API 23+.
        const jint flags =
            (sdk >= 23) ? (0x08000000 | 0x04000000) : 0x08000000;
        jobject pending =
            env->CallStaticObjectMethod(pending_class, get_activity,
                                        service, 0, intent, flags);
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

  add_media_action(env, builder, builder_class, service, sdk, "ic_media_previous",
                   "Previous", "PREV", 11);
  add_media_action(env, builder, builder_class, service, sdk,
                   pradio_android_is_playing() ? "ic_media_pause" : "ic_media_play",
                   pradio_android_is_playing() ? "Pause" : "Play",
                   "TOGGLE_PLAY_PAUSE", 12);
  add_media_action(env, builder, builder_class, service, sdk, "ic_media_next",
                   "Next", "NEXT", 13);

  // Attach Notification.MediaStyle + MediaSession.Token so Android 11-15+
  // renders the lock-screen and Quick Settings media transport panel.
  if (jclass style_class = env->FindClass("android/app/Notification$MediaStyle");
      style_class != nullptr && !env->ExceptionCheck()) {
    if (jmethodID style_ctor = env->GetMethodID(style_class, "<init>", "()V")) {
      jobject style = env->NewObject(style_class, style_ctor);
      if (style != nullptr && !env->ExceptionCheck()) {
        if (jobject token = pradio_android_get_media_session_token(env)) {
          if (jmethodID set_token = env->GetMethodID(
                  style_class, "setMediaSession",
                  "(Landroid/media/session/MediaSession$Token;)Landroid/app/Notification$MediaStyle;")) {
            (void)env->CallObjectMethod(style, set_token, token);
          }
          clear_exception(env);
        }
        if (sdk >= 21) {
          if (jmethodID set_show = env->GetMethodID(
                  style_class, "setShowActionsInCompactView",
                  "([I)Landroid/app/Notification$MediaStyle;")) {
            jintArray arr = env->NewIntArray(3);
            if (arr != nullptr && !env->ExceptionCheck()) {
              jint vals[3] = {0, 1, 2};
              env->SetIntArrayRegion(arr, 0, 3, vals);
              if (!env->ExceptionCheck()) {
                (void)env->CallObjectMethod(style, set_show, arr);
              }
            }
          }
          clear_exception(env);
        }
        if (jmethodID set_style = env->GetMethodID(
                builder_class, "setStyle",
                "(Landroid/app/Notification$Style;)Landroid/app/Notification$Builder;")) {
          (void)env->CallObjectMethod(builder, set_style, style);
        }
        clear_exception(env);
      }
    }
    clear_exception(env);
  } else {
    clear_exception(env);
  }

  if (jmethodID build = env->GetMethodID(
          builder_class, "build", "()Landroid/app/Notification;")) {
    jobject notification = env->CallObjectMethod(builder, build);
    if (!env->ExceptionCheck()) {
      return notification;
    }
    clear_exception(env);
  } else {
    clear_exception(env);
  }
  return nullptr;
}

void call_start_foreground(JNIEnv* env, jobject service, jint sdk,
                           jobject notification) {
  if (env == nullptr || service == nullptr || notification == nullptr) {
    return;
  }
  jclass service_class = env->FindClass("android/app/Service");
  if (service_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (sdk >= 29) {
    if (jmethodID method = env->GetMethodID(
            service_class, "startForeground",
            "(ILandroid/app/Notification;I)V");
        method != nullptr && !env->ExceptionCheck()) {
      env->CallVoidMethod(service, method, kNotificationId, notification,
                          kForegroundServiceTypeMediaPlayback);
      if (!env->ExceptionCheck()) {
        return;
      }
      clear_exception(env);
    } else {
      clear_exception(env);
    }
  }
  if (jmethodID fallback = env->GetMethodID(
          service_class, "startForeground",
          "(ILandroid/app/Notification;)V");
      fallback != nullptr && !env->ExceptionCheck()) {
    env->CallVoidMethod(service, fallback, kNotificationId, notification);
  }
  clear_exception(env);
}

void call_stop_foreground(JNIEnv* env, jobject service, jint sdk) {
  if (env == nullptr || service == nullptr) {
    return;
  }
  jclass service_class = env->FindClass("android/app/Service");
  if (service_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (sdk >= 33) {
    if (jmethodID method =
            env->GetMethodID(service_class, "stopForeground", "(I)V");
        method != nullptr && !env->ExceptionCheck()) {
      env->CallVoidMethod(service, method, kStopForegroundRemove);
      if (!env->ExceptionCheck()) {
        return;
      }
      clear_exception(env);
    } else {
      clear_exception(env);
    }
  }
  if (jmethodID legacy = env->GetMethodID(
          service_class, "stopForeground", "(Z)V");
      legacy != nullptr && !env->ExceptionCheck()) {
    env->CallVoidMethod(service, legacy, JNI_TRUE);
  }
  clear_exception(env);
}

void call_stop_self(JNIEnv* env, jobject service) {
  if (env == nullptr || service == nullptr) {
    return;
  }
  jclass service_class = env->FindClass("android/app/Service");
  if (service_class != nullptr && !env->ExceptionCheck()) {
    if (jmethodID stop_self =
            env->GetMethodID(service_class, "stopSelf", "()V")) {
      env->CallVoidMethod(service, stop_self);
    }
  }
  clear_exception(env);
}

}  // namespace

extern "C" __attribute__((visibility("default"))) jobject
Java_org_progressiveradio_app_PlaybackService_onBind(JNIEnv*, jobject,
                                                     jobject) {
  return nullptr;
}

extern "C" __attribute__((visibility("default"))) jint
Java_org_progressiveradio_app_PlaybackService_onStartCommand(
    JNIEnv* env, jobject service, jobject intent, jint flags, jint start_id) {
  (void)flags;
  (void)start_id;
  const JniFrame frame(env);
  env = frame.env();
  if (env == nullptr || service == nullptr) {
    return kStartNotSticky;
  }
  const jint sdk = read_sdk_int(env);
  jstring action = get_string_extra(env, intent, "action");
  if (action != nullptr) {
    if (string_equals_ascii(env, action, "STOP")) {
      pradio_android_push_media_command(PradioAndroidMediaCommand::Stop);
      call_stop_foreground(env, service, sdk);
      call_stop_self(env, service);
      return kStartNotSticky;
    }
    if (string_equals_ascii(env, action, "PREV")) {
      pradio_android_push_media_command(PradioAndroidMediaCommand::PreviousStation);
      return kStartNotSticky;
    }
    if (string_equals_ascii(env, action, "NEXT")) {
      pradio_android_push_media_command(PradioAndroidMediaCommand::NextStation);
      return kStartNotSticky;
    }
    if (string_equals_ascii(env, action, "TOGGLE_PLAY_PAUSE")) {
      pradio_android_push_media_command(PradioAndroidMediaCommand::TogglePlayPause);
      return kStartNotSticky;
    }
    if (string_equals_ascii(env, action, "PLAY") ||
        string_equals_ascii(env, action, "PAUSE")) {
      pradio_android_push_media_command(PradioAndroidMediaCommand::TogglePlayPause);
      return kStartNotSticky;
    }
  }

  jstring station = get_string_extra(env, intent, "station");
  jstring track = get_string_extra(env, intent, "track");
  ensure_notification_channel(env, service, sdk);
  jobject notification =
      build_playback_notification(env, service, sdk, station, track);
  if (notification != nullptr) {
    call_start_foreground(env, service, sdk, notification);
  }
  clear_exception(env);
  return kStartNotSticky;
}

extern "C" __attribute__((visibility("default"))) void
Java_org_progressiveradio_app_PlaybackService_onDestroy(JNIEnv* env,
                                                        jobject service) {
  (void)service;
  clear_exception(env);
}

extern "C" __attribute__((visibility("default"))) void
Java_org_progressiveradio_app_MediaSessionCallback_onPlay(JNIEnv* env,
                                                           jobject) {
  pradio_android_push_media_command(PradioAndroidMediaCommand::TogglePlayPause);
  clear_exception(env);
}

extern "C" __attribute__((visibility("default"))) void
Java_org_progressiveradio_app_MediaSessionCallback_onPause(JNIEnv* env,
                                                            jobject) {
  pradio_android_push_media_command(PradioAndroidMediaCommand::TogglePlayPause);
  clear_exception(env);
}

extern "C" __attribute__((visibility("default"))) void
Java_org_progressiveradio_app_MediaSessionCallback_onStop(JNIEnv* env,
                                                           jobject) {
  pradio_android_push_media_command(PradioAndroidMediaCommand::Stop);
  clear_exception(env);
}

extern "C" __attribute__((visibility("default"))) void
Java_org_progressiveradio_app_MediaSessionCallback_onSkipToNext(JNIEnv* env,
                                                                 jobject) {
  pradio_android_push_media_command(PradioAndroidMediaCommand::NextStation);
  clear_exception(env);
}

extern "C" __attribute__((visibility("default"))) void
Java_org_progressiveradio_app_MediaSessionCallback_onSkipToPrevious(
    JNIEnv* env, jobject) {
  pradio_android_push_media_command(PradioAndroidMediaCommand::PreviousStation);
  clear_exception(env);
}
