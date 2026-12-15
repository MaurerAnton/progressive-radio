// SPDX-License-Identifier: AGPL-3.0-only
// pradio.tts.backend -- Android native TextToSpeech backend through JNI.
// Uses android.speech.tts.TextToSpeech(app_ctx, null) with UTF-8 safe
// new String(byte[], "UTF-8") construction and Locale.getDefault() readiness
// probe. Zero Java source files required.
module;

#include <SDL3/SDL.h>
#include <jni.h>

export module pradio.tts.backend;

import std;

namespace {

// Create a Java frame with local reference cleanup and pending exception clear.
class JniFrame {
 public:
  JniFrame() : env_(static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv())) {
    ready_ = (env_ != nullptr) && (env_->PushLocalFrame(64) == JNI_OK);
  }
  JniFrame(const JniFrame&) = delete;
  JniFrame& operator=(const JniFrame&) = delete;
  ~JniFrame() {
    if (env_ && env_->ExceptionCheck()) {
      env_->ExceptionClear();
    }
    if (ready_) {
      env_->PopLocalFrame(nullptr);
    }
  }
  [[nodiscard]] JNIEnv* env() const { return ready_ ? env_ : nullptr; }

 private:
  JNIEnv* env_ = nullptr;
  bool ready_ = false;
};

// Convert UTF-8 string_view to java.lang.String via new String(byte[], "UTF-8")
// to handle full Unicode including supplementary planes correctly.
[[nodiscard]] jstring string_of_utf8(JNIEnv* env, std::string_view text) {
  if (!env) {
    return nullptr;
  }
  const jsize len = static_cast<jsize>(text.size());
  jbyteArray bytes = env->NewByteArray(len);
  if (!bytes) {
    return nullptr;
  }
  if (len > 0) {
    env->SetByteArrayRegion(bytes, 0, len,
                            reinterpret_cast<const jbyte*>(text.data()));
  }
  jclass string_class = env->FindClass("java/lang/String");
  if (!string_class) {
    return nullptr;
  }
  jmethodID ctor_id =
      env->GetMethodID(string_class, "<init>", "([BLjava/lang/String;)V");
  if (!ctor_id) {
    return nullptr;
  }
  jstring utf8_name = env->NewStringUTF("UTF-8");
  if (!utf8_name) {
    return nullptr;
  }
  return static_cast<jstring>(
      env->NewObject(string_class, ctor_id, bytes, utf8_name));
}

struct AndroidTtsState {
  jobject tts_global = nullptr;
  bool language_ready = false;
  bool initialized = false;
};

AndroidTtsState& tts_state() {
  static AndroidTtsState state;
  return state;
}

bool init_tts_locked(JNIEnv* env) {
  auto& st = tts_state();
  if (st.tts_global != nullptr) {
    return st.language_ready;
  }
  jobject context = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!context) {
    return false;
  }
  jclass tts_class = env->FindClass("android/speech/tts/TextToSpeech");
  if (!tts_class) {
    return false;
  }
  jmethodID ctor_id =
      env->GetMethodID(tts_class, "<init>",
                       "(Landroid/content/Context;"
                       "Landroid/speech/tts/TextToSpeech$OnInitListener;)V");
  if (!ctor_id) {
    return false;
  }
  jobject tts_local =
      env->NewObject(tts_class, ctor_id, context, static_cast<jobject>(nullptr));
  if (!tts_local) {
    return false;
  }
  st.tts_global = env->NewGlobalRef(tts_local);
  st.initialized = (st.tts_global != nullptr);
  if (!st.initialized) {
    return false;
  }

  // Readiness probe: setLanguage(Locale.getDefault()) returns >= 0 when
  // supported (LANG_AVAILABLE=0, LANG_COUNTRY_AVAILABLE=1, etc.).
  st.language_ready = false;
  jclass locale_class = env->FindClass("java/util/Locale");
  if (locale_class) {
    jmethodID get_default = env->GetStaticMethodID(
        locale_class, "getDefault", "()Ljava/util/Locale;");
    jmethodID set_lang = env->GetMethodID(
        tts_class, "setLanguage", "(Ljava/util/Locale;)I");
    if (get_default && set_lang) {
      jobject locale = env->CallStaticObjectMethod(locale_class, get_default);
      if (locale) {
        const jint res = env->CallIntMethod(st.tts_global, set_lang, locale);
        st.language_ready = (res >= 0);
      }
    }
  }
  return st.language_ready;
}

}  // namespace

export namespace pradio::tts::backend {

bool speak_native(std::string_view text, double rate, double volume) {
  if (text.empty()) {
    return false;
  }
  const JniFrame frame;
  JNIEnv* env = frame.env();
  if (!env) {
    return false;
  }
  auto& st = tts_state();
  if (!init_tts_locked(env)) {
    return false;
  }
  jclass tts_class = env->FindClass("android/speech/tts/TextToSpeech");
  if (!tts_class) {
    return false;
  }

  // Apply speech rate.
  if (jmethodID set_rate = env->GetMethodID(tts_class, "setSpeechRate", "(F)I")) {
    const float clamped_rate =
        static_cast<float>(std::clamp(rate, 0.25, 3.0));
    (void)env->CallIntMethod(st.tts_global, set_rate, clamped_rate);
  }

  const jint sdk = SDL_GetAndroidSDKVersion();
  constexpr jint kQueueFlush = 0;
  jstring text_java = string_of_utf8(env, text);
  if (!text_java) {
    return false;
  }
  jstring utt_id = env->NewStringUTF("progressive-radio");

  if (sdk >= 21) {
    // API 21+: speak(CharSequence, int, Bundle, String)
    jclass bundle_class = env->FindClass("android/os/Bundle");
    if (!bundle_class) {
      return false;
    }
    jmethodID bundle_ctor = env->GetMethodID(bundle_class, "<init>", "()V");
    jmethodID put_float = env->GetMethodID(
        bundle_class, "putFloat", "(Ljava/lang/String;F)V");
    if (!bundle_ctor || !put_float) {
      return false;
    }
    jobject bundle = env->NewObject(bundle_class, bundle_ctor);
    if (!bundle) {
      return false;
    }
    const float clamped_vol =
        static_cast<float>(std::clamp(volume, 0.0, 1.0));
    jstring vol_key = env->NewStringUTF("volume");
    env->CallVoidMethod(bundle, put_float, vol_key, clamped_vol);

    jmethodID speak_id = env->GetMethodID(
        tts_class, "speak",
        "(Ljava/lang/CharSequence;ILandroid/os/Bundle;Ljava/lang/String;)I");
    if (!speak_id) {
      return false;
    }
    const jint res =
        env->CallIntMethod(st.tts_global, speak_id, text_java, kQueueFlush,
                           bundle, utt_id);
    return res >= 0;
  }

  // Fallback pre-API 21: speak(CharSequence, int, HashMap)
  jmethodID speak_id = env->GetMethodID(
      tts_class, "speak", "(Ljava/lang/CharSequence;ILjava/util/HashMap;)I");
  if (!speak_id) {
    return false;
  }
  const jint res = env->CallIntMethod(st.tts_global, speak_id, text_java,
                                      kQueueFlush, static_cast<jobject>(nullptr));
  return res >= 0;
}

void stop_native() {
  const JniFrame frame;
  JNIEnv* env = frame.env();
  if (!env) {
    return;
  }
  auto& st = tts_state();
  if (!st.tts_global) {
    return;
  }
  jclass tts_class = env->FindClass("android/speech/tts/TextToSpeech");
  if (!tts_class) {
    return;
  }
  if (jmethodID stop_id = env->GetMethodID(tts_class, "stop", "()I")) {
    (void)env->CallIntMethod(st.tts_global, stop_id);
  }
}

bool is_native_available() {
  const JniFrame frame;
  JNIEnv* env = frame.env();
  if (!env) {
    return false;
  }
  return init_tts_locked(env);
}

}  // namespace pradio::tts::backend
