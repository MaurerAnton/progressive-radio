// SPDX-License-Identifier: AGPL-3.0-only
// Android JNI-backed certificate chain verification using the platform trust store.
module;

#include <jni.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <SDL3/SDL.h>

export module pradio.platform.trust;

import std;

namespace {

struct JniLocalFrame {
  JNIEnv* env = nullptr;
  bool active = false;

  JniLocalFrame() : env(static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv())) {
    if (env) {
      active = (env->PushLocalFrame(128) == JNI_OK);
    }
  }

  ~JniLocalFrame() {
    if (env) {
      if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
      }
      if (active) {
        env->PopLocalFrame(nullptr);
      }
    }
  }

  JniLocalFrame(const JniLocalFrame&) = delete;
  JniLocalFrame& operator=(const JniLocalFrame&) = delete;
};

jobject get_trust_manager_extensions(JNIEnv* env, std::string& error_out) {
  static jobject extensions = nullptr;
  static std::mutex init_mutex;

  const std::lock_guard<std::mutex> lock(init_mutex);
  if (extensions) {
    return extensions;
  }

  jclass factory_class = env->FindClass("javax/net/ssl/TrustManagerFactory");
  if (!factory_class || env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "TrustManagerFactory unavailable";
    return nullptr;
  }

  jmethodID get_default_alg = env->GetStaticMethodID(
      factory_class, "getDefaultAlgorithm", "()Ljava/lang/String;");
  jstring algorithm = static_cast<jstring>(env->CallStaticObjectMethod(factory_class, get_default_alg));
  if (!algorithm || env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "trust manager default algorithm unavailable";
    return nullptr;
  }

  jmethodID get_instance = env->GetStaticMethodID(
      factory_class, "getInstance", "(Ljava/lang/String;)Ljavax/net/ssl/TrustManagerFactory;");
  jobject factory = env->CallStaticObjectMethod(factory_class, get_instance, algorithm);
  env->DeleteLocalRef(algorithm);
  if (!factory || env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "TrustManagerFactory initialization failed";
    return nullptr;
  }

  jmethodID init_method = env->GetMethodID(factory_class, "init", "(Ljava/security/KeyStore;)V");
  env->CallVoidMethod(factory, init_method, nullptr);
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "TrustManagerFactory init failed";
    return nullptr;
  }

  jmethodID get_managers = env->GetMethodID(
      factory_class, "getTrustManagers", "()[Ljavax/net/ssl/TrustManager;");
  auto managers = static_cast<jobjectArray>(env->CallObjectMethod(factory, get_managers));
  if (!managers || env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "platform trust managers unavailable";
    return nullptr;
  }

  jclass x509_trust_class = env->FindClass("javax/net/ssl/X509TrustManager");
  jobject trust_manager = nullptr;
  const jsize count = env->GetArrayLength(managers);
  for (jsize i = 0; i < count && !trust_manager; ++i) {
    jobject item = env->GetObjectArrayElement(managers, i);
    if (item && env->IsInstanceOf(item, x509_trust_class)) {
      trust_manager = item;
    } else if (item) {
      env->DeleteLocalRef(item);
    }
  }
  if (!trust_manager) {
    error_out = "no X509TrustManager found";
    return nullptr;
  }

  jclass extensions_class = env->FindClass("android/net/http/X509TrustManagerExtensions");
  if (!extensions_class || env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "X509TrustManagerExtensions unavailable";
    return nullptr;
  }

  jmethodID ctor = env->GetMethodID(
      extensions_class, "<init>", "(Ljavax/net/ssl/X509TrustManager;)V");
  jobject made = env->NewObject(extensions_class, ctor, trust_manager);
  if (!made || env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "could not create X509TrustManagerExtensions";
    return nullptr;
  }

  extensions = env->NewGlobalRef(made);
  return extensions;
}

bool check_chain_on_android(const std::vector<std::vector<unsigned char>>& chain_ders,
                            std::string_view host,
                            std::string& error_out) {
  if (chain_ders.empty()) {
    error_out = "empty peer certificate chain";
    return false;
  }

  JniLocalFrame frame;
  if (!frame.env || !frame.active) {
    error_out = "failed to acquire Android JNI environment";
    return false;
  }
  JNIEnv* env = frame.env;

  jobject extensions = get_trust_manager_extensions(env, error_out);
  if (!extensions) {
    return false;
  }

  jclass cert_factory_class = env->FindClass("java/security/cert/CertificateFactory");
  jmethodID get_instance = env->GetStaticMethodID(
      cert_factory_class, "getInstance",
      "(Ljava/lang/String;)Ljava/security/cert/CertificateFactory;");
  jstring x509_name = env->NewStringUTF("X.509");
  jobject cert_factory = env->CallStaticObjectMethod(cert_factory_class, get_instance, x509_name);
  env->DeleteLocalRef(x509_name);
  if (!cert_factory || env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "X.509 CertificateFactory unavailable";
    return false;
  }

  jclass byte_stream_class = env->FindClass("java/io/ByteArrayInputStream");
  jmethodID byte_stream_ctor = env->GetMethodID(byte_stream_class, "<init>", "([B)V");
  jclass x509_cert_class = env->FindClass("java/security/cert/X509Certificate");
  jmethodID generate_cert = env->GetMethodID(
      cert_factory_class, "generateCertificate",
      "(Ljava/io/InputStream;)Ljava/security/cert/Certificate;");

  auto java_chain = env->NewObjectArray(
      static_cast<jsize>(chain_ders.size()), x509_cert_class, nullptr);
  if (!java_chain || env->ExceptionCheck()) {
    env->ExceptionClear();
    error_out = "could not allocate certificate chain array";
    return false;
  }

  for (std::size_t i = 0; i < chain_ders.size(); ++i) {
    const auto& der = chain_ders[i];
    jbyteArray byte_array = env->NewByteArray(static_cast<jsize>(der.size()));
    if (!byte_array || env->ExceptionCheck()) {
      env->ExceptionClear();
      error_out = "could not allocate certificate byte array";
      return false;
    }
    env->SetByteArrayRegion(
        byte_array, 0, static_cast<jsize>(der.size()),
        reinterpret_cast<const jbyte*>(der.data()));
    jobject stream = env->NewObject(byte_stream_class, byte_stream_ctor, byte_array);
    env->DeleteLocalRef(byte_array);
    if (!stream || env->ExceptionCheck()) {
      env->ExceptionClear();
      error_out = "could not create certificate stream";
      return false;
    }
    jobject cert = env->CallObjectMethod(cert_factory, generate_cert, stream);
    env->DeleteLocalRef(stream);
    if (!cert || env->ExceptionCheck()) {
      env->ExceptionClear();
      error_out = "could not parse peer certificate";
      return false;
    }
    env->SetObjectArrayElement(java_chain, static_cast<jsize>(i), cert);
    env->DeleteLocalRef(cert);
  }

  jclass extensions_class = env->GetObjectClass(extensions);
  jmethodID check_trusted = env->GetMethodID(
      extensions_class, "checkServerTrusted",
      "([Ljava/security/cert/X509Certificate;Ljava/lang/String;Ljava/lang/String;)Ljava/util/List;");
  jstring auth_type = env->NewStringUTF("GENERIC");
  jstring java_host = env->NewStringUTF(std::string(host).c_str());
  jobject verified_chain = env->CallObjectMethod(
      extensions, check_trusted, java_chain, auth_type, java_host);
  env->DeleteLocalRef(auth_type);
  env->DeleteLocalRef(java_host);

  if (env->ExceptionCheck()) {
    jthrowable thrown = env->ExceptionOccurred();
    env->ExceptionClear();
    std::string message = "certificate chain rejected by Android trust store";
    if (thrown) {
      jclass throwable_class = env->FindClass("java/lang/Throwable");
      jmethodID get_message = env->GetMethodID(
          throwable_class, "getMessage", "()Ljava/lang/String;");
      auto msg_obj = static_cast<jstring>(env->CallObjectMethod(thrown, get_message));
      if (env->ExceptionCheck()) {
        env->ExceptionClear();
      }
      if (msg_obj) {
        const char* chars = env->GetStringUTFChars(msg_obj, nullptr);
        if (chars) {
          message = chars;
          env->ReleaseStringUTFChars(msg_obj, chars);
        }
      }
      env->DeleteLocalRef(thrown);
    }
    error_out = std::move(message);
    return false;
  }

  if (verified_chain) {
    env->DeleteLocalRef(verified_chain);
  }
  return true;
}

}  // namespace

export namespace pradio::platform {

bool configure_ssl_ctx(void* ssl_ctx_ptr) {
  if (!ssl_ctx_ptr) {
    return false;
  }
  auto* ctx = static_cast<SSL_CTX*>(ssl_ctx_ptr);
  SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
  // OpenSSL does not have Android's system CA bundle; chain verification is
  // performed through Android's X509TrustManagerExtensions in verify_peer_chain.
  SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, nullptr);
  return true;
}

bool verify_peer_chain(void* ssl_ptr, std::string_view host, std::string& error_out) {
  if (!ssl_ptr) {
    error_out = "null SSL handle";
    return false;
  }
  error_out.clear();

  auto* ssl = static_cast<SSL*>(ssl_ptr);

  std::vector<std::vector<unsigned char>> chain_ders;
  const STACK_OF(X509)* peer_chain = SSL_get_peer_cert_chain(ssl);
  const int count = peer_chain ? sk_X509_num(peer_chain) : 0;
  if (count > 0) {
    for (int i = 0; i < count; ++i) {
      X509* cert = sk_X509_value(peer_chain, i);
      if (!cert) {
        continue;
      }
      const int der_size = i2d_X509(cert, nullptr);
      if (der_size <= 0) {
        continue;
      }
      std::vector<unsigned char> der(static_cast<std::size_t>(der_size));
      unsigned char* out = der.data();
      if (i2d_X509(cert, &out) > 0) {
        chain_ders.push_back(std::move(der));
      }
    }
  }
  if (chain_ders.empty()) {
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    X509* leaf = SSL_get1_peer_certificate(ssl);
#else
    X509* leaf = SSL_get_peer_certificate(ssl);
#endif
    if (leaf) {
      const int der_size = i2d_X509(leaf, nullptr);
      if (der_size > 0) {
        std::vector<unsigned char> der(static_cast<std::size_t>(der_size));
        unsigned char* out = der.data();
        if (i2d_X509(leaf, &out) > 0) {
          chain_ders.push_back(std::move(der));
        }
      }
      X509_free(leaf);
    }
  }

  if (chain_ders.empty()) {
    error_out = "no peer certificate chain presented";
    return false;
  }

  // Verify hostname against the leaf certificate DER as well.
  if (!host.empty()) {
    const unsigned char* ptr = chain_ders[0].data();
    X509* leaf = d2i_X509(nullptr, &ptr, static_cast<long>(chain_ders[0].size()));
    if (!leaf) {
      error_out = "could not parse leaf certificate for hostname verification";
      return false;
    }
    std::string host_str(host);
    bool matched = (X509_check_host(leaf, host_str.c_str(), host_str.size(), 0, nullptr) == 1);
    if (!matched) {
      std::string ip = host_str;
      if (ip.size() >= 2 && ip.front() == '[' && ip.back() == ']') {
        ip = ip.substr(1, ip.size() - 2);
      }
      if (!ip.empty()) {
        matched = (X509_check_ip_asc(leaf, ip.c_str(), 0) == 1);
      }
    }
    X509_free(leaf);
    if (!matched) {
      error_out = std::format("certificate hostname mismatch for '{}'", host);
      return false;
    }
  }

  return check_chain_on_android(chain_ders, host, error_out);
}

}  // namespace pradio::platform
