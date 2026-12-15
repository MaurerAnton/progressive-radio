// SPDX-License-Identifier: AGPL-3.0-only
// Platform TLS trust configuration and certificate chain verification.
module;

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>
#if defined(_MSC_VER)
#pragma comment(lib, "crypt32.lib")
#endif
#endif

export module pradio.platform.trust;

import std;

export namespace pradio::platform {

bool configure_ssl_ctx(void* ssl_ctx_ptr) {
  if (!ssl_ctx_ptr) {
    return false;
  }
  auto* ctx = static_cast<SSL_CTX*>(ssl_ctx_ptr);

  // Require TLS 1.2 or newer on every platform.
  SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
  SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);

  bool loaded = (SSL_CTX_set_default_verify_paths(ctx) == 1);

#if defined(_WIN32)
  HCERTSTORE store = CertOpenSystemStoreA(0, "ROOT");
  if (store) {
    X509_STORE* x509_store = SSL_CTX_get_cert_store(ctx);
    if (x509_store) {
      PCCERT_CONTEXT cert = nullptr;
      while ((cert = CertEnumCertificatesInStore(store, cert)) != nullptr) {
        if (cert->dwCertEncodingType & X509_ASN_ENCODING) {
          const unsigned char* ptr = cert->pbCertEncoded;
          X509* x = d2i_X509(nullptr, &ptr, static_cast<long>(cert->cbCertEncoded));
          if (x) {
            X509_STORE_add_cert(x509_store, x);
            X509_free(x);
          }
        }
      }
      loaded = true;
    }
    CertCloseStore(store, 0);
  }
#endif

  return loaded;
}

bool verify_peer_chain(void* ssl_ptr, std::string_view host, std::string& error_out) {
  if (!ssl_ptr) {
    error_out = "null SSL handle";
    return false;
  }
  auto* ssl = static_cast<SSL*>(ssl_ptr);
  error_out.clear();

  const long verify_result = SSL_get_verify_result(ssl);
  if (verify_result != X509_V_OK) {
    const char* reason = X509_verify_cert_error_string(verify_result);
    error_out = reason ? reason : "certificate verify failed";
    return false;
  }

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
  X509* peer = SSL_get1_peer_certificate(ssl);
#else
  X509* peer = SSL_get_peer_certificate(ssl);
#endif
  if (!peer) {
    error_out = "no peer certificate";
    return false;
  }

  std::string host_str(host);
  bool matched = false;
  if (!host_str.empty()) {
    matched = (X509_check_host(peer, host_str.c_str(), host_str.size(), 0, nullptr) == 1);
    if (!matched) {
      std::string ip = host_str;
      if (ip.size() >= 2 && ip.front() == '[' && ip.back() == ']') {
        ip = ip.substr(1, ip.size() - 2);
      }
      if (!ip.empty()) {
        matched = (X509_check_ip_asc(peer, ip.c_str(), 0) == 1);
      }
    }
  }
  X509_free(peer);

  if (!matched) {
    error_out = std::format("certificate hostname mismatch for '{}'", host);
    return false;
  }
  return true;
}

}  // namespace pradio::platform
