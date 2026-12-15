// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.jni -- Android JNI helpers for callers that need to talk to
// Java from native code: a local-reference frame per call and UTF-8 string
// conversion in both directions.
module;

#include <SDL3/SDL.h>
#include <jni.h>

export module pradio.platform.jni;

import std;

export namespace pradio::platform::jni {

// A JNI local-reference frame bound to this thread's environment. Pending Java
// exceptions are cleared on exit so they cannot leak into the next call.
struct jni_frame {
  JNIEnv* env_ = nullptr;
  bool ready_ = false;

  jni_frame() : env_(static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv())) {
    ready_ = env_ != nullptr && env_->PushLocalFrame(64) == JNI_OK;
  }

  jni_frame(const jni_frame&) = delete;
  jni_frame& operator=(const jni_frame&) = delete;

  ~jni_frame() {
    if (env_ != nullptr) {
      if (env_->ExceptionCheck()) {
        env_->ExceptionClear();
      }
      if (ready_) {
        env_->PopLocalFrame(nullptr);
      }
    }
  }

  [[nodiscard]] JNIEnv* env() const noexcept { return ready_ ? env_ : nullptr; }
  [[nodiscard]] bool ready() const noexcept { return ready_; }
};

// Build a java.lang.String from UTF-8 bytes through new String(byte[], "UTF-8"),
// because NewStringUTF expects modified UTF-8 and mangles supplementary planes.
[[nodiscard]] inline jstring string_of(JNIEnv* env, std::string_view text) {
  if (env == nullptr) {
    return nullptr;
  }
  const jsize length = static_cast<jsize>(text.size());
  jbyteArray bytes = env->NewByteArray(length);
  if (bytes == nullptr) {
    return nullptr;
  }
  if (length > 0) {
    env->SetByteArrayRegion(bytes, 0, length,
                            reinterpret_cast<const jbyte*>(text.data()));
  }
  jclass string_class = env->FindClass("java/lang/String");
  if (string_class == nullptr) {
    env->DeleteLocalRef(bytes);
    return nullptr;
  }
  jmethodID ctor = env->GetMethodID(string_class, "<init>", "([BLjava/lang/String;)V");
  if (ctor == nullptr) {
    env->DeleteLocalRef(bytes);
    return nullptr;
  }
  jstring encoding = env->NewStringUTF("UTF-8");
  if (encoding == nullptr) {
    env->DeleteLocalRef(bytes);
    return nullptr;
  }
  auto result = static_cast<jstring>(env->NewObject(string_class, ctor, bytes, encoding));
  env->DeleteLocalRef(encoding);
  env->DeleteLocalRef(bytes);
  return result;
}

// Decode a java.lang.String holding UTF-16 code units into standard UTF-8,
// combining surrogate pairs and replacing lone surrogates with U+FFFD.
[[nodiscard]] inline std::string text_of(JNIEnv* env, jstring text) {
  if (env == nullptr || text == nullptr) {
    return {};
  }
  const jsize length = env->GetStringLength(text);
  const jchar* chars = env->GetStringChars(text, nullptr);
  if (chars == nullptr) {
    return {};
  }
  std::string out;
  out.reserve(static_cast<std::size_t>(length));
  const auto append_codepoint = [&out](std::uint32_t cp) {
    if (cp <= 0x7Fu) {
      out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
      out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
      out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
      out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
      out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
      out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
      out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
      out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
      out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
      out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
  };
  for (jsize i = 0; i < length; ++i) {
    std::uint32_t cp = static_cast<std::uint32_t>(chars[i]);
    if (cp >= 0xD800u && cp <= 0xDBFFu && (i + 1) < length) {
      const std::uint32_t low = static_cast<std::uint32_t>(chars[i + 1]);
      if (low >= 0xDC00u && low <= 0xDFFFu) {
        cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
        ++i;
      } else {
        cp = 0xFFFDu;
      }
    } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
      cp = 0xFFFDu;
    }
    append_codepoint(cp);
  }
  env->ReleaseStringChars(text, chars);
  return out;
}

}  // namespace pradio::platform::jni
