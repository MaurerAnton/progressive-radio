// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.system_audio -- Android JNI implementation for system media
// volume, screen saver, partial wake lock, audio focus, MediaSession, and
// foreground playback service.
module;

#include <SDL3/SDL.h>
#include <jni.h>

#include "media_commands_android.h"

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
constexpr jint kPlaybackStatePlaying = 3;
constexpr jint kPlaybackStateStopped = 1;
constexpr jint kMediaSessionFlags = 3;  // FLAG_HANDLES_MEDIA_BUTTONS | FLAG_HANDLES_TRANSPORT_CONTROLS
// ACTION_STOP (1) | ACTION_PAUSE (2) | ACTION_PLAY (4) |
// ACTION_SKIP_TO_PREVIOUS (16) | ACTION_SKIP_TO_NEXT (32) | ACTION_PLAY_PAUSE (512)
constexpr jlong kSupportedPlaybackActions = 1LL | 2LL | 4LL | 16LL | 32LL | 512LL;
constexpr const char* kNotificationChannelId = "progressive_radio_playback";
constexpr const char* kNotificationChannelName = "Playback";
constexpr const char* kWakeLockTag = "ProgressiveRadio:Playback";
constexpr const char* kMediaSessionTag = "ProgressiveRadio";
constexpr const char* kPackageName = "org.progressiveradio.app";
constexpr const char* kActivityClassName = "org.libsdl.nativeapp.NativeActivity";
constexpr const char* kServiceClassName =
    "org.progressiveradio.app.PlaybackService";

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

[[nodiscard]] jobject application_context(JNIEnv* env, jobject activity) {
  if (env == nullptr || activity == nullptr) {
    return nullptr;
  }
  jclass context_class = env->FindClass("android/content/Context");
  if (context_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return activity;
  }
  jmethodID get_app_ctx = env->GetMethodID(
      context_class, "getApplicationContext", "()Landroid/content/Context;");
  if (get_app_ctx == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return activity;
  }
  jobject ctx = env->CallObjectMethod(activity, get_app_ctx);
  if (env->ExceptionCheck()) {
    clear_exception(env);
    return activity;
  }
  return ctx != nullptr ? ctx : activity;
}

[[nodiscard]] jobject make_activity_pending_intent(JNIEnv* env, jobject context,
                                                   jint sdk) {
  if (env == nullptr || context == nullptr) {
    return nullptr;
  }
  jclass intent_class = env->FindClass("android/content/Intent");
  jclass pending_class = env->FindClass("android/app/PendingIntent");
  if (intent_class == nullptr || pending_class == nullptr ||
      env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jobject intent = nullptr;
  if (jmethodID intent_ctor = env->GetMethodID(intent_class, "<init>", "()V")) {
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
  if (intent == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  if (jmethodID get_activity = env->GetStaticMethodID(
          pending_class, "getActivity",
          "(Landroid/content/Context;ILandroid/content/Intent;I)Landroid/app/PendingIntent;")) {
    // FLAG_UPDATE_CURRENT | FLAG_IMMUTABLE on API 23+.
    const jint flags = (sdk >= 23) ? (0x08000000 | 0x04000000) : 0x08000000;
    jobject pending = env->CallStaticObjectMethod(
        pending_class, get_activity, context, 0, intent, flags);
    if (!env->ExceptionCheck()) {
      return pending;
    }
  }
  clear_exception(env);
  return nullptr;
}

std::mutex& state_mu() {
  static std::mutex mu;
  return mu;
}

jobject& wake_lock_global() {
  static jobject lock = nullptr;
  return lock;
}

bool& wake_lock_held() {
  static bool held = false;
  return held;
}

bool& channel_created() {
  static bool created = false;
  return created;
}

jobject& focus_request_global() {
  static jobject request = nullptr;
  return request;
}

bool& audio_focus_held() {
  static bool held = false;
  return held;
}

jobject& media_session_callback_global() {
  static jobject stored = nullptr;
  return stored;
}

// Loads an app DEX class from any native thread using the Activity's
// ClassLoader (FindClass on an attached native thread only sees the
// bootstrap ClassLoader and fails for app classes).
[[nodiscard]] jclass load_app_class(JNIEnv* env, jobject activity,
                                    const char* dot_name,
                                    const char* slash_name) {
  if (env == nullptr) {
    return nullptr;
  }
  if (activity != nullptr && dot_name != nullptr) {
    jclass ctx_class = env->FindClass("android/content/Context");
    jclass cl_class = env->FindClass("java/lang/ClassLoader");
    if (ctx_class != nullptr && cl_class != nullptr && !env->ExceptionCheck()) {
      jmethodID get_cl = env->GetMethodID(
          ctx_class, "getClassLoader", "()Ljava/lang/ClassLoader;");
      jmethodID load_cls = env->GetMethodID(
          cl_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
      if (get_cl != nullptr && load_cls != nullptr && !env->ExceptionCheck()) {
        jobject loader = env->CallObjectMethod(activity, get_cl);
        if (loader != nullptr && !env->ExceptionCheck()) {
          jstring jname = env->NewStringUTF(dot_name);
          if (jname != nullptr && !env->ExceptionCheck()) {
            auto cls = static_cast<jclass>(
                env->CallObjectMethod(loader, load_cls, jname));
            if (cls != nullptr && !env->ExceptionCheck()) {
              return cls;
            }
          }
        }
      }
    }
    clear_exception(env);
  }
  if (slash_name != nullptr) {
    jclass cls = env->FindClass(slash_name);
    if (cls != nullptr && !env->ExceptionCheck()) {
      return cls;
    }
    clear_exception(env);
  }
  return nullptr;
}

void attach_media_session_callback(JNIEnv* env, jobject activity, jobject session) {
  if (env == nullptr || session == nullptr) {
    return;
  }
  jobject& cb = media_session_callback_global();
  if (cb == nullptr) {
    jclass cb_class = load_app_class(
        env, activity,
        "org.progressiveradio.app.MediaSessionCallback",
        "org/progressiveradio/app/MediaSessionCallback");
    if (cb_class == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    if (jmethodID ctor = env->GetMethodID(cb_class, "<init>", "()V")) {
      jobject local = env->NewObject(cb_class, ctor);
      if (local != nullptr && !env->ExceptionCheck()) {
        cb = env->NewGlobalRef(local);
      }
      clear_exception(env);
    } else {
      clear_exception(env);
    }
  }
  if (cb == nullptr) {
    return;
  }
  jclass ms_class = env->FindClass("android/media/session/MediaSession");
  if (ms_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (jmethodID set_cb = env->GetMethodID(
          ms_class, "setCallback",
          "(Landroid/media/session/MediaSession$Callback;)V")) {
    env->CallVoidMethod(session, set_cb, cb);
    clear_exception(env);
  } else {
    clear_exception(env);
  }
}

jobject& media_session_global() {
  static jobject session = nullptr;
  return session;
}

bool& service_running() {
  static bool running = false;
  return running;
}

void ensure_wake_lock(JNIEnv* env, jobject activity, bool acquire) {
  if (env == nullptr || activity == nullptr) {
    return;
  }
  jobject& global_lock = wake_lock_global();
  bool& held = wake_lock_held();
  if (acquire) {
    if (global_lock == nullptr) {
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
    if (global_lock == nullptr || held) {
      return;
    }
    jclass wl_class = env->FindClass("android/os/PowerManager$WakeLock");
    if (wl_class == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    if (jmethodID acq = env->GetMethodID(wl_class, "acquire", "()V");
        acq != nullptr && !env->ExceptionCheck()) {
      env->CallVoidMethod(global_lock, acq);
      if (!env->ExceptionCheck()) {
        held = true;
      } else {
        clear_exception(env);
      }
    } else {
      clear_exception(env);
    }
    return;
  }

  // Release only when this code actually holds the wake lock so repeated
  // stop notifications cannot underflow Android's ref-counted wake lock.
  if (global_lock == nullptr || !held) {
    return;
  }
  jclass wl_class = env->FindClass("android/os/PowerManager$WakeLock");
  if (wl_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (jmethodID rel = env->GetMethodID(wl_class, "release", "()V");
      rel != nullptr && !env->ExceptionCheck()) {
    env->CallVoidMethod(global_lock, rel);
    clear_exception(env);
  } else {
    clear_exception(env);
  }
  held = false;
}

void request_audio_focus(JNIEnv* env, jobject audio_manager) {
  if (env == nullptr || audio_manager == nullptr || audio_focus_held()) {
    return;
  }
  const jint sdk = SDL_GetAndroidSDKVersion();
  if (sdk >= 26) {
    jclass attrs_builder_class =
        env->FindClass("android/media/AudioAttributes$Builder");
    jclass focus_builder_class =
        env->FindClass("android/media/AudioFocusRequest$Builder");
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
      jmethodID focus_ctor =
          env->GetMethodID(focus_builder_class, "<init>", "(I)V");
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
                      if (jmethodID abandon_req = env->GetMethodID(
                              am_class, "abandonAudioFocusRequest",
                              "(Landroid/media/AudioFocusRequest;)I")) {
                        (void)env->CallIntMethod(audio_manager, abandon_req, stored);
                        clear_exception(env);
                      }
                      env->DeleteGlobalRef(stored);
                      stored = nullptr;
                    }
                    stored = env->NewGlobalRef(request);
                    (void)env->CallIntMethod(audio_manager, req_id, request);
                    clear_exception(env);
                    audio_focus_held() = true;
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
    audio_focus_held() = true;
  } else {
    clear_exception(env);
  }
}

void abandon_audio_focus(JNIEnv* env, jobject audio_manager) {
  audio_focus_held() = false;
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

void update_media_session(JNIEnv* env, jobject activity, bool playing,
                          std::string_view station_name,
                          std::string_view track_title) {
  if (env == nullptr || activity == nullptr) {
    return;
  }
  jobject& session = media_session_global();
  if (session == nullptr) {
    if (!playing) {
      return;
    }
    jclass ms_class = env->FindClass("android/media/session/MediaSession");
    if (ms_class == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    jmethodID ctor = env->GetMethodID(
        ms_class, "<init>", "(Landroid/content/Context;Ljava/lang/String;)V");
    if (ctor == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    jstring tag = env->NewStringUTF(kMediaSessionTag);
    if (tag == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    jobject local_session =
        env->NewObject(ms_class, ctor, application_context(env, activity), tag);
    if (local_session == nullptr || env->ExceptionCheck()) {
      clear_exception(env);
      return;
    }
    session = env->NewGlobalRef(local_session);
    if (session == nullptr) {
      clear_exception(env);
      return;
    }
    const jint sdk = SDL_GetAndroidSDKVersion();
    if (jobject pending =
            make_activity_pending_intent(env, application_context(env, activity),
                                         sdk);
        pending != nullptr && !env->ExceptionCheck()) {
      if (jmethodID set_activity = env->GetMethodID(
              ms_class, "setSessionActivity",
              "(Landroid/app/PendingIntent;)V")) {
        env->CallVoidMethod(session, set_activity, pending);
        clear_exception(env);
      }
    }
    clear_exception(env);
    if (jmethodID set_flags = env->GetMethodID(ms_class, "setFlags", "(I)V")) {
      env->CallVoidMethod(session, set_flags, kMediaSessionFlags);
      clear_exception(env);
    } else {
      clear_exception(env);
    }
    if (jmethodID get_token = env->GetMethodID(
            ms_class, "getSessionToken",
            "()Landroid/media/session/MediaSession$Token;")) {
      jobject token = env->CallObjectMethod(session, get_token);
      if (token != nullptr && !env->ExceptionCheck()) {
        pradio_android_set_media_session_token(env, token);
      }
      clear_exception(env);
    } else {
      clear_exception(env);
    }
    attach_media_session_callback(env, activity, session);
  }

  jclass ms_class = env->FindClass("android/media/session/MediaSession");
  if (ms_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }

  pradio_android_set_playing(playing);
  if (playing) {
    jclass meta_builder_class =
        env->FindClass("android/media/session/MediaMetadata$Builder");
    if (meta_builder_class != nullptr && !env->ExceptionCheck()) {
      if (jmethodID meta_ctor =
              env->GetMethodID(meta_builder_class, "<init>", "()V");
          meta_ctor != nullptr && !env->ExceptionCheck()) {
        jobject meta_builder = env->NewObject(meta_builder_class, meta_ctor);
        if (meta_builder != nullptr && !env->ExceptionCheck()) {
          if (jmethodID put_string = env->GetMethodID(
                  meta_builder_class, "putString",
                  "(Ljava/lang/String;Ljava/lang/CharSequence;)Landroid/media/session/MediaMetadata$Builder;")) {
            const auto put = [&](const char* key_utf8, std::string_view value) {
              if (value.empty()) {
                return;
              }
              jstring key = env->NewStringUTF(key_utf8);
              jstring text = string_of_utf8(env, value);
              if (key != nullptr && text != nullptr && !env->ExceptionCheck()) {
                (void)env->CallObjectMethod(meta_builder, put_string, key, text);
              }
              clear_exception(env);
            };
            put("android.media.metadata.TITLE", track_title);
            put("android.media.metadata.ARTIST", station_name);
            put("android.media.metadata.ALBUM", station_name);
          } else {
            clear_exception(env);
          }
          if (jmethodID meta_build = env->GetMethodID(
                  meta_builder_class, "build",
                  "()Landroid/media/session/MediaMetadata;")) {
            jobject metadata = env->CallObjectMethod(meta_builder, meta_build);
            if (metadata != nullptr && !env->ExceptionCheck()) {
              if (jmethodID set_metadata = env->GetMethodID(
                      ms_class, "setMetadata",
                      "(Landroid/media/session/MediaMetadata;)V")) {
                env->CallVoidMethod(session, set_metadata, metadata);
              }
            }
          }
          clear_exception(env);
        }
      } else {
        clear_exception(env);
      }
    }
    clear_exception(env);
  }

  jclass state_builder_class =
      env->FindClass("android/media/session/PlaybackState$Builder");
  if (state_builder_class != nullptr && !env->ExceptionCheck()) {
    if (jmethodID state_ctor =
            env->GetMethodID(state_builder_class, "<init>", "()V");
        state_ctor != nullptr && !env->ExceptionCheck()) {
      jobject state_builder = env->NewObject(state_builder_class, state_ctor);
      if (state_builder != nullptr && !env->ExceptionCheck()) {
        if (jmethodID set_actions = env->GetMethodID(
                state_builder_class, "setActions",
                "(J)Landroid/media/session/PlaybackState$Builder;")) {
          (void)env->CallObjectMethod(state_builder, set_actions,
                                      kSupportedPlaybackActions);
        }
        clear_exception(env);
        if (jmethodID set_state = env->GetMethodID(
                state_builder_class, "setState",
                "(IJF)Landroid/media/session/PlaybackState$Builder;")) {
          (void)env->CallObjectMethod(
              state_builder, set_state,
              playing ? kPlaybackStatePlaying : kPlaybackStateStopped,
              static_cast<jlong>(0),
              playing ? 1.0f : 0.0f);
        }
        clear_exception(env);
        if (jmethodID state_build = env->GetMethodID(
                state_builder_class, "build",
                "()Landroid/media/session/PlaybackState;")) {
          jobject state = env->CallObjectMethod(state_builder, state_build);
          if (state != nullptr && !env->ExceptionCheck()) {
            if (jmethodID set_state_method = env->GetMethodID(
                    ms_class, "setPlaybackState",
                    "(Landroid/media/session/PlaybackState;)V")) {
              env->CallVoidMethod(session, set_state_method, state);
            }
          }
        }
        clear_exception(env);
      }
    } else {
      clear_exception(env);
    }
  }
  clear_exception(env);

  if (jmethodID set_active =
          env->GetMethodID(ms_class, "setActive", "(Z)V")) {
    env->CallVoidMethod(session, set_active, playing ? JNI_TRUE : JNI_FALSE);
  }
  clear_exception(env);
}

[[nodiscard]] jobject build_service_intent(JNIEnv* env,
                                           std::string_view station_name,
                                           std::string_view track_title,
                                           bool include_metadata) {
  if (env == nullptr) {
    return nullptr;
  }
  jclass intent_class = env->FindClass("android/content/Intent");
  if (intent_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jmethodID intent_ctor = env->GetMethodID(intent_class, "<init>", "()V");
  jmethodID set_class = env->GetMethodID(
      intent_class, "setClassName",
      "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;");
  if (intent_ctor == nullptr || set_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jobject intent = env->NewObject(intent_class, intent_ctor);
  if (intent == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  jstring pkg = env->NewStringUTF(kPackageName);
  jstring cls = env->NewStringUTF(kServiceClassName);
  if (pkg == nullptr || cls == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return nullptr;
  }
  (void)env->CallObjectMethod(intent, set_class, pkg, cls);
  clear_exception(env);

  if (include_metadata) {
    if (jmethodID put_extra = env->GetMethodID(
            intent_class, "putExtra",
            "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;")) {
      const auto put = [&](const char* key_utf8, std::string_view value) {
        jstring key = env->NewStringUTF(key_utf8);
        jstring text = string_of_utf8(env, value);
        if (key != nullptr && text != nullptr && !env->ExceptionCheck()) {
          (void)env->CallObjectMethod(intent, put_extra, key, text);
        }
        clear_exception(env);
      };
      put("station", station_name);
      put("track", track_title);
    } else {
      clear_exception(env);
    }
  }
  return intent;
}

[[nodiscard]] bool start_playback_service(JNIEnv* env, jobject activity,
                                          std::string_view station_name,
                                          std::string_view track_title) {
  if (env == nullptr || activity == nullptr) {
    return false;
  }
  jobject intent = build_service_intent(env, station_name, track_title, true);
  if (intent == nullptr) {
    return false;
  }
  jclass context_class = env->FindClass("android/content/Context");
  if (context_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return false;
  }
  const jint sdk = SDL_GetAndroidSDKVersion();
  const char* method_name =
      (sdk >= 26) ? "startForegroundService" : "startService";
  jmethodID start_method = env->GetMethodID(
      context_class, method_name,
      "(Landroid/content/Intent;)Landroid/content/ComponentName;");
  if (start_method == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return false;
  }
  (void)env->CallObjectMethod(activity, start_method, intent);
  if (env->ExceptionCheck()) {
    clear_exception(env);
    return false;
  }
  return true;
}

void stop_playback_service(JNIEnv* env, jobject activity) {
  if (env == nullptr || activity == nullptr) {
    return;
  }
  jobject intent = build_service_intent(env, {}, {}, false);
  if (intent == nullptr) {
    return;
  }
  jclass context_class = env->FindClass("android/content/Context");
  if (context_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (jmethodID stop_service = env->GetMethodID(
          context_class, "stopService",
          "(Landroid/content/Intent;)Z")) {
    (void)env->CallBooleanMethod(activity, stop_service, intent);
  }
  clear_exception(env);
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
    if (jmethodID silent = env->GetMethodID(
            channel_class, "setSound",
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

[[nodiscard]] jobject make_service_action_pending_intent_sa(JNIEnv* env,
                                                              jobject app_context,
                                                              jint sdk,
                                                              const char* action_name,
                                                              int request_code) {
  if (env == nullptr || app_context == nullptr || action_name == nullptr) {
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
      jstring cls = env->NewStringUTF(kServiceClassName);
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
      pending = env->CallStaticObjectMethod(pending_class, get_service, app_context,
                                           request_code, intent, flags);
    }
    clear_exception(env);
  }
  return pending;
}

void add_notification_action_sa(JNIEnv* env, jobject builder, jclass builder_class,
                                jobject app_context, jint sdk, const char* icon_name,
                                const char* title, const char* action_name,
                                int request_code) {
  if (env == nullptr || builder == nullptr || builder_class == nullptr ||
      app_context == nullptr) {
    return;
  }
  jint icon_id = 0;
  if (jclass r_drawable = env->FindClass("android/R$drawable");
      r_drawable != nullptr && !env->ExceptionCheck()) {
    if (jfieldID icon_field = env->GetStaticFieldID(r_drawable, icon_name, "I");
        icon_field != nullptr && !env->ExceptionCheck()) {
      icon_id = env->GetStaticIntField(r_drawable, icon_field);
    }
    clear_exception(env);
  } else {
    clear_exception(env);
  }
  jobject pending = make_service_action_pending_intent_sa(env, app_context, sdk,
                                                           action_name, request_code);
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

void apply_media_style(JNIEnv* env, jobject builder, jclass builder_class,
                       jint sdk) {
  if (env == nullptr || builder == nullptr || builder_class == nullptr) {
    return;
  }
  jclass style_class = env->FindClass("android/app/Notification$MediaStyle");
  if (style_class == nullptr || env->ExceptionCheck()) {
    clear_exception(env);
    return;
  }
  if (jmethodID ctor = env->GetMethodID(style_class, "<init>", "()V")) {
    jobject style = env->NewObject(style_class, ctor);
    if (style != nullptr && !env->ExceptionCheck()) {
      jobject session = media_session_global();
      if (session != nullptr) {
        jclass ms_class = env->FindClass("android/media/session/MediaSession");
        if (ms_class != nullptr && !env->ExceptionCheck()) {
          if (jmethodID get_token = env->GetMethodID(
                  ms_class, "getSessionToken",
                  "()Landroid/media/session/MediaSession$Token;")) {
            jobject token = env->CallObjectMethod(session, get_token);
            if (token != nullptr && !env->ExceptionCheck()) {
              if (jmethodID set_token = env->GetMethodID(
                      style_class, "setMediaSession",
                      "(Landroid/media/session/MediaSession$Token;)Landroid/app/Notification$MediaStyle;")) {
                (void)env->CallObjectMethod(style, set_token, token);
              }
            }
          }
          clear_exception(env);
        }
        clear_exception(env);
      }
      if (sdk >= 21) {
        if (jmethodID set_show = env->GetMethodID(
                style_class, "setShowActionsInCompactView", "([I)Landroid/app/Notification$MediaStyle;")) {
          jintArray arr = env->NewIntArray(3);
          if (arr != nullptr && !env->ExceptionCheck()) {
            jint vals[3] = {0, 1, 2};
            env->SetIntArrayRegion(arr, 0, 3, vals);
            if (!env->ExceptionCheck()) {
              (void)env->CallObjectMethod(style, set_show, arr);
            }
          }
          clear_exception(env);
        }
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
  jobject app_context = application_context(env, activity);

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
  if (sdk >= 29) {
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

  if (jmethodID set_content_intent = env->GetMethodID(
          builder_class, "setContentIntent",
          "(Landroid/app/PendingIntent;)Landroid/app/Notification$Builder;")) {
    if (jobject pending = make_activity_pending_intent(env, app_context, sdk)) {
      (void)env->CallObjectMethod(builder, set_content_intent, pending);
    }
  }
  clear_exception(env);

  add_notification_action_sa(env, builder, builder_class, app_context, sdk,
                             "ic_media_previous", "Previous", "PREV", 11);
  add_notification_action_sa(env, builder, builder_class, app_context, sdk,
                             pradio_android_is_playing() ? "ic_media_pause" : "ic_media_play",
                             pradio_android_is_playing() ? "Pause" : "Play",
                             "TOGGLE_PLAY_PAUSE", 12);
  add_notification_action_sa(env, builder, builder_class, app_context, sdk,
                             "ic_media_next", "Next", "NEXT", 13);
  apply_media_style(env, builder, builder_class, sdk);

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

enum class MediaCommand { none, toggle_play_pause, next_station, previous_station, stop, play };

[[nodiscard]] MediaCommand take_media_command() noexcept {
  switch (pradio_android_take_media_command()) {
    case PradioAndroidMediaCommand::TogglePlayPause:
      return MediaCommand::toggle_play_pause;
    case PradioAndroidMediaCommand::NextStation:
      return MediaCommand::next_station;
    case PradioAndroidMediaCommand::PreviousStation:
      return MediaCommand::previous_station;
    case PradioAndroidMediaCommand::Stop:
      return MediaCommand::stop;
    default:
      return MediaCommand::none;
  }
}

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
  // Keep flags 0 (never FLAG_SHOW_UI) so adjusting the in-app slider does not
  // pop up Android's system volume HUD over the slider. Coarse hardware stream
  // steps are compensated smoothly by the engine's software trim gain.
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
  pradio_android_set_playing(playing);
  if (playing) {
    ensure_wake_lock(env, activity, true);
    jobject audio_manager = get_system_service(env, activity, "audio");
    request_audio_focus(env, audio_manager);
    update_media_session(env, activity, true, station_name, track_title);
    if (!service_running()) {
      if (start_playback_service(env, activity, station_name, track_title)) {
        service_running() = true;
      } else {
        ensure_notification_channel(env, activity);
        post_playback_notification(env, activity, station_name, track_title);
      }
    } else {
      // Update the ongoing foreground service notification in-place without
      // re-calling startForegroundService from background on track changes.
      ensure_notification_channel(env, activity);
      post_playback_notification(env, activity, station_name, track_title);
    }
  } else {
    stop_playback_service(env, activity);
    service_running() = false;
    cancel_playback_notification(env, activity);
    update_media_session(env, activity, false, station_name, track_title);
    jobject audio_manager = get_system_service(env, activity, "audio");
    abandon_audio_focus(env, audio_manager);
    ensure_wake_lock(env, activity, false);
  }
}

[[nodiscard]] bool set_clipboard_text(std::string_view text) noexcept {
  const std::string copy(text);
  return SDL_SetClipboardText(copy.c_str());
}

}  // namespace pradio::platform
