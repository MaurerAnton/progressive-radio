// SPDX-License-Identifier: AGPL-3.0-only
// Apple (macOS / iOS / iPadOS) TLS trust configuration and certificate chain
// verification using the platform Security framework (SecTrust).
module;

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

export module pradio.platform.trust;

import std;

namespace {

struct CfRelease {
  template <typename T>
  void operator()(T ref) const noexcept {
    if (ref != nullptr) {
      CFRelease(ref);
    }
  }
};

template <typename T>
using CfPtr = std::unique_ptr<std::remove_pointer_t<T>, CfRelease>;

[[nodiscard]] std::string cf_error_to_string(CFErrorRef err) {
  if (err == nullptr) {
    return "certificate chain rejected by Apple trust store";
  }
  CFStringRef desc = CFErrorCopyDescription(err);
  if (desc == nullptr) {
    return "certificate chain rejected by Apple trust store";
  }
  CfPtr<CFStringRef> guard(desc);
  const CFIndex max_len =
      CFStringGetMaximumSizeForEncoding(CFStringGetLength(desc), kCFStringEncodingUTF8) + 1;
  if (max_len <= 1) {
    return "certificate chain rejected by Apple trust store";
  }
  std::string out(static_cast<std::size_t>(max_len), '\0');
  if (CFStringGetCString(desc, out.data(), max_len, kCFStringEncodingUTF8)) {
    out.resize(std::char_traits<char>::length(out.c_str()));
    return out;
  }
  return "certificate chain rejected by Apple trust store";
}

[[nodiscard]] CfPtr<CFStringRef> make_cf_string(std::string_view text) {
  return CfPtr<CFStringRef>(CFStringCreateWithBytes(
      kCFAllocatorDefault,
      reinterpret_cast<const UInt8*>(text.data()),
      static_cast<CFIndex>(text.size()),
      kCFStringEncodingUTF8,
      false));
}

[[nodiscard]] bool extract_peer_chain_ders(SSL* ssl,
                                           std::vector<std::vector<unsigned char>>& out) {
  out.clear();
  auto append_der = [&out](X509* cert) {
    if (cert == nullptr) {
      return;
    }
    const int len = i2d_X509(cert, nullptr);
    if (len <= 0) {
      return;
    }
    std::vector<unsigned char> der(static_cast<std::size_t>(len));
    unsigned char* p = der.data();
    if (i2d_X509(cert, &p) == len) {
      out.push_back(std::move(der));
    }
  };

  const STACK_OF(X509)* chain = SSL_get_peer_cert_chain(ssl);
  const int count = chain ? sk_X509_num(chain) : 0;
  if (count > 0) {
    for (int i = 0; i < count; ++i) {
      append_der(sk_X509_value(chain, i));
    }
  } else {
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    X509* peer = SSL_get1_peer_certificate(ssl);
#else
    X509* peer = SSL_get_peer_certificate(ssl);
#endif
    if (peer != nullptr) {
      append_der(peer);
      X509_free(peer);
    }
  }
  return !out.empty();
}

[[nodiscard]] bool verify_leaf_hostname(SSL* ssl, std::string_view host) {
  if (host.empty()) {
    return true;
  }
  const STACK_OF(X509)* chain = SSL_get_peer_cert_chain(ssl);
  bool owned = false;
  X509* leaf = nullptr;
  if (chain != nullptr && sk_X509_num(chain) > 0) {
    leaf = sk_X509_value(chain, 0);
  } else {
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    leaf = SSL_get1_peer_certificate(ssl);
#else
    leaf = SSL_get_peer_certificate(ssl);
#endif
    owned = (leaf != nullptr);
  }
  if (leaf == nullptr) {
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
  if (owned) {
    X509_free(leaf);
  }
  return matched;
}

}  // namespace

export namespace pradio::platform {

bool configure_ssl_ctx(void* ssl_ctx_ptr) {
  if (!ssl_ctx_ptr) {
    return false;
  }
  auto* ctx = static_cast<SSL_CTX*>(ssl_ctx_ptr);
  SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
  // OpenSSL does not use the Apple Keychain CA store; certificate chain trust
  // is verified through Security.framework's SecTrust in verify_peer_chain.
  SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, nullptr);
  return true;
}

bool verify_peer_chain(void* ssl_ptr, std::string_view host, std::string& error_out) {
  if (!ssl_ptr) {
    error_out = "null SSL handle";
    return false;
  }
  auto* ssl = static_cast<SSL*>(ssl_ptr);
  error_out.clear();

  if (!verify_leaf_hostname(ssl, host)) {
    error_out = std::format("certificate hostname mismatch for '{}'", host);
    return false;
  }

  std::vector<std::vector<unsigned char>> ders;
  if (!extract_peer_chain_ders(ssl, ders)) {
    error_out = "no peer certificate";
    return false;
  }

  CFMutableArrayRef certs_mut = CFArrayCreateMutable(
      kCFAllocatorDefault, static_cast<CFIndex>(ders.size()), &kCFTypeArrayCallBacks);
  if (certs_mut == nullptr) {
    error_out = "could not allocate certificate array";
    return false;
  }
  CfPtr<CFMutableArrayRef> certs_guard(certs_mut);

  for (const auto& der : ders) {
    CFDataRef cf_data =
        CFDataCreate(kCFAllocatorDefault, der.data(), static_cast<CFIndex>(der.size()));
    if (cf_data == nullptr) {
      error_out = "could not allocate certificate data";
      return false;
    }
    CfPtr<CFDataRef> data_guard(cf_data);
    SecCertificateRef cert = SecCertificateCreateWithData(kCFAllocatorDefault, cf_data);
    if (cert == nullptr) {
      error_out = "could not parse peer certificate";
      return false;
    }
    CFArrayAppendValue(certs_mut, cert);
    CFRelease(cert);
  }

  std::string policy_host(host);
  if (policy_host.size() >= 2 && policy_host.front() == '[' && policy_host.back() == ']') {
    policy_host = policy_host.substr(1, policy_host.size() - 2);
  }
  CfPtr<CFStringRef> cf_host;
  if (!policy_host.empty()) {
    cf_host = make_cf_string(policy_host);
    if (!cf_host) {
      error_out = "invalid host string";
      return false;
    }
  }

  SecPolicyRef policy = SecPolicyCreateSSL(true, cf_host.get());
  if (policy == nullptr) {
    error_out = "could not create SSL trust policy";
    return false;
  }
  CfPtr<SecPolicyRef> policy_guard(policy);

  SecTrustRef trust = nullptr;
  const OSStatus status = SecTrustCreateWithCertificates(certs_mut, policy, &trust);
  if (status != errSecSuccess || trust == nullptr) {
    error_out = std::format("SecTrustCreateWithCertificates failed ({})", static_cast<int>(status));
    return false;
  }
  CfPtr<SecTrustRef> trust_guard(trust);

  CFErrorRef cf_err = nullptr;
  const bool trusted = SecTrustEvaluateWithError(trust, &cf_err);
  if (!trusted) {
    CfPtr<CFErrorRef> err_guard(cf_err);
    error_out = cf_error_to_string(cf_err);
    return false;
  }
  if (cf_err != nullptr) {
    CFRelease(cf_err);
  }
  return true;
}

}  // namespace pradio::platform
