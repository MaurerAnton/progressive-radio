// SPDX-License-Identifier: AGPL-3.0-only
// Portable HTTP/1.1 + HTTPS + legacy ICY streaming client.
module;

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <errno.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/tls1.h>
#include <openssl/x509.h>

export module pradio.net;

import std;
import pradio.core;
import pradio.playlist;
import pradio.platform.trust;

export namespace pradio::net {

inline constexpr const char* kDefaultUserAgent =
    "ProgressiveRadio/0.2 (+https://github.com/MaurerAnton/progressive-radio)";

struct ParsedUrl {
  std::string scheme;
  std::string host;
  std::uint16_t port = 0;
  std::string path;
  bool valid = false;
};

struct HttpRequest {
  std::string method = "GET";
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  std::int32_t connect_timeout_ms = 10000;
  std::int32_t read_timeout_ms = 15000;
  std::int32_t max_redirects = 5;
};

struct HttpResponse {
  int status = 0;
  std::string status_text;
  std::map<std::string, std::string> headers_lower;
  std::string body;
  std::string final_url;
  std::string error;
  bool cancelled = false;
};

struct StreamHeaders {
  int status = 0;
  std::string final_url;
  std::map<std::string, std::string> headers_lower;
};

using HeaderCallback = void (*)(const StreamHeaders&, void* user);
using ChunkCallback = bool (*)(std::span<const std::uint8_t>, void* user);

std::string url_encode(std::string_view s) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size() * 3);
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[(c >> 4) & 0x0F]);
      out.push_back(kHex[c & 0x0F]);
    }
  }
  return out;
}

ParsedUrl parse_url(std::string_view url) {
  ParsedUrl res;
  while (!url.empty() && (url.front() == ' ' || url.front() == '\t' ||
                          url.front() == '\r' || url.front() == '\n')) {
    url.remove_prefix(1);
  }
  while (!url.empty() && (url.back() == ' ' || url.back() == '\t' ||
                          url.back() == '\r' || url.back() == '\n')) {
    url.remove_suffix(1);
  }
  if (url.empty()) {
    return res;
  }

  const auto sep = url.find("://");
  if (sep == std::string_view::npos || sep == 0) {
    return res;
  }

  std::string scheme = to_lower_ascii(url.substr(0, sep));
  if (scheme != "http" && scheme != "https") {
    return res;
  }

  std::string_view rest = url.substr(sep + 3);
  const auto auth_end = rest.find_first_of("/?#");
  std::string_view authority = (auth_end == std::string_view::npos) ? rest : rest.substr(0, auth_end);
  std::string_view tail = (auth_end == std::string_view::npos) ? std::string_view{} : rest.substr(auth_end);

  // Strip optional userinfo.
  if (const auto at = authority.rfind('@'); at != std::string_view::npos) {
    authority = authority.substr(at + 1);
  }
  if (authority.empty()) {
    return res;
  }

  std::string host;
  std::uint16_t port = (scheme == "https") ? 443 : 80;

  if (authority.front() == '[') {
    const auto close = authority.find(']');
    if (close == std::string_view::npos) {
      return res;
    }
    host = std::string(authority.substr(1, close - 1));
    if (close + 1 < authority.size() && authority[close + 1] == ':') {
      std::string_view port_sv = authority.substr(close + 2);
      unsigned long parsed = 0;
      const auto [ptr, ec] = std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), parsed);
      if (ec != std::errc{} || ptr != port_sv.data() + port_sv.size() || parsed == 0 || parsed > 65535) {
        return res;
      }
      port = static_cast<std::uint16_t>(parsed);
    }
  } else {
    const auto colon = authority.rfind(':');
    if (colon != std::string_view::npos) {
      host = std::string(authority.substr(0, colon));
      std::string_view port_sv = authority.substr(colon + 1);
      if (!port_sv.empty()) {
        unsigned long parsed = 0;
        const auto [ptr, ec] = std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), parsed);
        if (ec != std::errc{} || ptr != port_sv.data() + port_sv.size() || parsed == 0 || parsed > 65535) {
          return res;
        }
        port = static_cast<std::uint16_t>(parsed);
      }
    } else {
      host = std::string(authority);
    }
  }

  if (host.empty()) {
    return res;
  }

  // Build path (including query, excluding fragment).
  if (const auto hash = tail.find('#'); hash != std::string_view::npos) {
    tail = tail.substr(0, hash);
  }

  res.scheme = std::move(scheme);
  res.host = std::move(host);
  res.port = port;
  if (tail.empty()) {
    res.path = "/";
  } else if (tail.front() == '/') {
    res.path = std::string(tail);
  } else if (tail.front() == '?') {
    res.path = "/" + std::string(tail);
  } else {
    res.path = "/" + std::string(tail);
  }
  res.valid = true;
  return res;
}

namespace detail {

#if defined(_WIN32)
using SocketRaw = SOCKET;
inline constexpr SocketRaw kInvalidSocket = INVALID_SOCKET;

void ensure_winsock() {
  static std::once_flag once;
  std::call_once(once, []() {
    WSADATA data{};
    WSAStartup(MAKEWORD(2, 2), &data);
  });
}

void close_socket_raw(SocketRaw s) {
  if (s != kInvalidSocket) {
    closesocket(s);
  }
}

bool set_nonblocking(SocketRaw s) {
  u_long mode = 1;
  return ioctlsocket(s, FIONBIO, &mode) == 0;
}

int last_socket_error() {
  return WSAGetLastError();
}

bool is_would_block(int err) {
  return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS;
}

int poll_one(SocketRaw s, bool wait_write, int timeout_ms) {
  WSAPOLLFD pfd{};
  pfd.fd = s;
  pfd.events = wait_write ? POLLOUT : POLLIN;
  return WSAPoll(&pfd, 1, timeout_ms);
}

#else
using SocketRaw = int;
inline constexpr SocketRaw kInvalidSocket = -1;

void ensure_winsock() {}

void close_socket_raw(SocketRaw s) {
  if (s != kInvalidSocket) {
    ::close(s);
  }
}

bool set_nonblocking(SocketRaw s) {
  const int flags = ::fcntl(s, F_GETFL, 0);
  if (flags < 0) {
    return false;
  }
  return ::fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}

int last_socket_error() {
  return errno;
}

bool is_would_block(int err) {
  return err == EINPROGRESS || err == EWOULDBLOCK || err == EAGAIN;
}

int poll_one(SocketRaw s, bool wait_write, int timeout_ms) {
  pollfd pfd{};
  pfd.fd = s;
  pfd.events = wait_write ? POLLOUT : POLLIN;
  return ::poll(&pfd, 1, timeout_ms);
}

#endif

struct SslCtxHolder {
  SSL_CTX* ctx = nullptr;

  SslCtxHolder() = default;
  SslCtxHolder(const SslCtxHolder&) = delete;
  SslCtxHolder& operator=(const SslCtxHolder&) = delete;
  SslCtxHolder(SslCtxHolder&& other) noexcept : ctx(std::exchange(other.ctx, nullptr)) {}
  SslCtxHolder& operator=(SslCtxHolder&& other) noexcept {
    if (this != &other) {
      if (ctx) {
        SSL_CTX_free(ctx);
      }
      ctx = std::exchange(other.ctx, nullptr);
    }
    return *this;
  }
  ~SslCtxHolder() {
    if (ctx) {
      SSL_CTX_free(ctx);
    }
  }
};

struct SslHolder {
  SSL* ssl = nullptr;

  SslHolder() = default;
  SslHolder(const SslHolder&) = delete;
  SslHolder& operator=(const SslHolder&) = delete;
  SslHolder(SslHolder&& other) noexcept : ssl(std::exchange(other.ssl, nullptr)) {}
  SslHolder& operator=(SslHolder&& other) noexcept {
    if (this != &other) {
      if (ssl) {
        SSL_free(ssl);
      }
      ssl = std::exchange(other.ssl, nullptr);
    }
    return *this;
  }
  ~SslHolder() {
    if (ssl) {
      SSL_free(ssl);
    }
  }
};

bool wait_socket(SocketRaw fd, bool for_write, std::int32_t timeout_ms, std::stop_token stop) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(0, timeout_ms));
  for (;;) {
    if (stop.stop_requested()) {
      return false;
    }
    auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
        deadline - std::chrono::steady_clock::now()).count();
    if (remaining < 0) {
      remaining = 0;
    }
    const int slice = static_cast<int>(std::min<std::int64_t>(remaining, 50));
    const int rc = poll_one(fd, for_write, slice);
    if (rc > 0) {
      return true;
    }
    if (rc < 0) {
      const int err = last_socket_error();
      if (err == EINTR) {
        continue;
      }
      return false;
    }
    if (remaining == 0) {
      return false;
    }
  }
}

std::string ssl_error_string() {
  const unsigned long code = ERR_get_error();
  if (code == 0) {
    return "unknown TLS error";
  }
  char buf[256]{};
  ERR_error_string_n(code, buf, sizeof(buf));
  return std::string(buf);
}

struct Connection {
  SocketRaw fd = kInvalidSocket;
  SslCtxHolder ctx;
  SslHolder ssl;
  bool is_tls = false;
  std::string host;
  std::int32_t read_timeout_ms = 15000;

  Connection() = default;
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;
  Connection(Connection&& other) noexcept
      : fd(std::exchange(other.fd, kInvalidSocket)),
        ctx(std::move(other.ctx)),
        ssl(std::move(other.ssl)),
        is_tls(other.is_tls),
        host(std::move(other.host)),
        read_timeout_ms(other.read_timeout_ms) {}
  Connection& operator=(Connection&& other) noexcept {
    if (this != &other) {
      if (ssl.ssl) {
        SSL_shutdown(ssl.ssl);
      }
      if (fd != kInvalidSocket) {
        close_socket_raw(fd);
      }
      fd = std::exchange(other.fd, kInvalidSocket);
      ctx = std::move(other.ctx);
      ssl = std::move(other.ssl);
      is_tls = other.is_tls;
      host = std::move(other.host);
      read_timeout_ms = other.read_timeout_ms;
    }
    return *this;
  }

  ~Connection() {
    if (ssl.ssl) {
      // Best-effort close_notify without blocking.
      SSL_shutdown(ssl.ssl);
    }
    if (fd != kInvalidSocket) {
      close_socket_raw(fd);
    }
  }

  bool connect(const ParsedUrl& url, std::int32_t connect_timeout_ms, std::int32_t read_timeout,
               std::stop_token stop, std::string& err) {
    ensure_winsock();
    host = url.host;
    read_timeout_ms = read_timeout;
    is_tls = (url.scheme == "https");

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    const std::string port_str = std::to_string(url.port);
    addrinfo* results = nullptr;
    const int gai = getaddrinfo(url.host.c_str(), port_str.c_str(), &hints, &results);
    if (gai != 0) {
#if defined(_WIN32)
      err = std::format("DNS lookup failed for {}: {}", url.host, gai_strerrorA(gai));
#else
      err = std::format("DNS lookup failed for {}: {}", url.host, gai_strerror(gai));
#endif
      return false;
    }

    struct AddrGuard {
      addrinfo* p = nullptr;
      ~AddrGuard() {
        if (p) {
          freeaddrinfo(p);
        }
      }
    } guard{results};

    std::string last_err = "connection failed";
    for (addrinfo* ai = results; ai != nullptr; ai = ai->ai_next) {
      if (stop.stop_requested()) {
        err = "cancelled";
        return false;
      }
      SocketRaw s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
      if (s == kInvalidSocket) {
        last_err = "socket creation failed";
        continue;
      }
      set_nonblocking(s);

      const int rc = ::connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen));
      if (rc != 0) {
        const int serr = last_socket_error();
        if (!is_would_block(serr)) {
          last_err = std::format("connect failed ({})", serr);
          close_socket_raw(s);
          continue;
        }
        if (!wait_socket(s, true, connect_timeout_ms, stop)) {
          last_err = stop.stop_requested() ? "cancelled" : "connect timed out";
          close_socket_raw(s);
          if (stop.stop_requested()) {
            err = last_err;
            return false;
          }
          continue;
        }
        int so_error = 0;
#if defined(_WIN32)
        int len = sizeof(so_error);
#else
        socklen_t len = sizeof(so_error);
#endif
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_error), &len) != 0 || so_error != 0) {
          last_err = std::format("connect refused ({})", so_error);
          close_socket_raw(s);
          continue;
        }
      }

      // Disable Nagle for low-latency HTTP.
      int one = 1;
      setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));

      fd = s;
      break;
    }

    if (fd == kInvalidSocket) {
      err = last_err;
      return false;
    }

    if (!is_tls) {
      return true;
    }

    ctx.ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx.ctx) {
      err = std::format("SSL_CTX_new failed: {}", ssl_error_string());
      return false;
    }
    if (!platform::configure_ssl_ctx(ctx.ctx)) {
      err = "failed to configure TLS trust store";
      return false;
    }

    ssl.ssl = SSL_new(ctx.ctx);
    if (!ssl.ssl) {
      err = std::format("SSL_new failed: {}", ssl_error_string());
      return false;
    }
    SSL_set_fd(ssl.ssl, static_cast<int>(fd));

    // Send SNI when host is a hostname (not an IP literal).
    bool is_ip = false;
    in_addr v4{};
    in6_addr v6{};
    if (inet_pton(AF_INET, url.host.c_str(), &v4) == 1 ||
        inet_pton(AF_INET6, url.host.c_str(), &v6) == 1) {
      is_ip = true;
    }
    if (!is_ip) {
      SSL_set_tlsext_host_name(ssl.ssl, url.host.c_str());
    }

    // Complete TLS handshake with timeout and stop responsiveness.
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(1, connect_timeout_ms));
    for (;;) {
      if (stop.stop_requested()) {
        err = "cancelled";
        return false;
      }
      const int rc_hs = SSL_connect(ssl.ssl);
      if (rc_hs == 1) {
        break;
      }
      const int ssl_err = SSL_get_error(ssl.ssl, rc_hs);
      if (ssl_err == SSL_ERROR_WANT_READ || ssl_err == SSL_ERROR_WANT_WRITE) {
        auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (rem <= 0) {
          err = "TLS handshake timed out";
          return false;
        }
        const int slice = static_cast<int>(std::min<std::int64_t>(rem, 50));
        const int p = poll_one(fd, ssl_err == SSL_ERROR_WANT_WRITE, slice);
        if (p < 0) {
          err = std::format("TLS poll failed: {}", ssl_error_string());
          return false;
        }
        continue;
      }
      err = std::format("TLS handshake failed: {}", ssl_error_string());
      return false;
    }

    std::string verify_err;
    if (!platform::verify_peer_chain(ssl.ssl, url.host, verify_err)) {
      err = std::format("TLS verification failed: {}", verify_err);
      return false;
    }
    return true;
  }

  bool write_all(std::string_view data, std::int32_t timeout_ms, std::stop_token stop, std::string& err) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(0, timeout_ms));
    std::size_t sent = 0;
    while (sent < data.size()) {
      if (stop.stop_requested()) {
        err = "cancelled";
        return false;
      }
      if (!is_tls) {
        const auto n = ::send(fd, data.data() + sent, static_cast<int>(data.size() - sent), 0);
        if (n > 0) {
          sent += static_cast<std::size_t>(n);
          continue;
        }
        const int serr = last_socket_error();
        if (is_would_block(serr)) {
          auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
              deadline - std::chrono::steady_clock::now()).count();
          if (rem <= 0) {
            err = "write timed out";
            return false;
          }
          const int slice = static_cast<int>(std::min<std::int64_t>(rem, 50));
          poll_one(fd, true, slice);
          continue;
        }
        err = std::format("socket send failed ({})", serr);
        return false;
      } else {
        const int n = SSL_write(ssl.ssl, data.data() + sent, static_cast<int>(data.size() - sent));
        if (n > 0) {
          sent += static_cast<std::size_t>(n);
          continue;
        }
        const int ssl_err = SSL_get_error(ssl.ssl, n);
        if (ssl_err == SSL_ERROR_WANT_READ || ssl_err == SSL_ERROR_WANT_WRITE) {
          auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
              deadline - std::chrono::steady_clock::now()).count();
          if (rem <= 0) {
            err = "TLS write timed out";
            return false;
          }
          const int slice = static_cast<int>(std::min<std::int64_t>(rem, 50));
          poll_one(fd, ssl_err == SSL_ERROR_WANT_WRITE, slice);
          continue;
        }
        err = std::format("TLS write failed: {}", ssl_error_string());
        return false;
      }
    }
    return true;
  }

  // Returns >0 bytes read, 0 EOF, -1 error/timeout/stop (with err set when appropriate).
  std::ptrdiff_t read_some(std::uint8_t* dst, std::size_t max_len, std::int32_t timeout_ms,
                           std::stop_token stop, std::string& err, bool& timed_out) {
    timed_out = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(0, timeout_ms));
    for (;;) {
      if (stop.stop_requested()) {
        err = "cancelled";
        return -1;
      }
      if (!is_tls) {
        const auto n = ::recv(fd, reinterpret_cast<char*>(dst), static_cast<int>(max_len), 0);
        if (n > 0) {
          return static_cast<std::ptrdiff_t>(n);
        }
        if (n == 0) {
          return 0;
        }
        const int serr = last_socket_error();
        if (is_would_block(serr)) {
          auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
              deadline - std::chrono::steady_clock::now()).count();
          if (rem <= 0) {
            timed_out = true;
            err = "read timed out";
            return -1;
          }
          const int slice = static_cast<int>(std::min<std::int64_t>(rem, 50));
          const int p = poll_one(fd, false, slice);
          if (p < 0) {
            err = std::format("socket poll failed ({})", last_socket_error());
            return -1;
          }
          continue;
        }
        err = std::format("socket recv failed ({})", serr);
        return -1;
      } else {
        const int n = SSL_read(ssl.ssl, dst, static_cast<int>(max_len));
        if (n > 0) {
          return static_cast<std::ptrdiff_t>(n);
        }
        const int ssl_err = SSL_get_error(ssl.ssl, n);
        if (ssl_err == SSL_ERROR_ZERO_RETURN) {
          return 0;
        }
        if (ssl_err == SSL_ERROR_WANT_READ || ssl_err == SSL_ERROR_WANT_WRITE) {
          auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
              deadline - std::chrono::steady_clock::now()).count();
          if (rem <= 0) {
            timed_out = true;
            err = "TLS read timed out";
            return -1;
          }
          const int slice = static_cast<int>(std::min<std::int64_t>(rem, 50));
          const int p = poll_one(fd, ssl_err == SSL_ERROR_WANT_WRITE, slice);
          if (p < 0) {
            err = std::format("TLS poll failed: {}", ssl_error_string());
            return -1;
          }
          continue;
        }
        if (ssl_err == SSL_ERROR_SYSCALL && ERR_peek_error() == 0) {
          return 0;
        }
        err = std::format("TLS read failed: {}", ssl_error_string());
        return -1;
      }
    }
  }
};

struct ParsedHead {
  int status = 0;
  std::string status_text;
  std::map<std::string, std::string> headers_lower;
};

std::string_view trim_ascii(std::string_view sv) {
  while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
    sv.remove_suffix(1);
  }
  return sv;
}

std::optional<ParsedHead> parse_response_head(std::string_view head) {
  ParsedHead out;
  const auto line_end = head.find('\n');
  std::string_view status_line = (line_end == std::string_view::npos) ? head : head.substr(0, line_end);
  if (!status_line.empty() && status_line.back() == '\r') {
    status_line.remove_suffix(1);
  }

  const auto sp1 = status_line.find(' ');
  if (sp1 == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string proto = std::string(status_line.substr(0, sp1));
  if (proto.rfind("HTTP/", 0) != 0 && proto != "ICY") {
    return std::nullopt;
  }

  std::string_view rest = trim_ascii(status_line.substr(sp1 + 1));
  const auto sp2 = rest.find(' ');
  std::string_view code_sv = (sp2 == std::string_view::npos) ? rest : rest.substr(0, sp2);
  int status = 0;
  const auto [ptr, ec] = std::from_chars(code_sv.data(), code_sv.data() + code_sv.size(), status);
  if (ec != std::errc{} || ptr != code_sv.data() + code_sv.size()) {
    return std::nullopt;
  }
  out.status = status;
  if (sp2 != std::string_view::npos) {
    out.status_text = std::string(trim_ascii(rest.substr(sp2 + 1)));
  }

  if (line_end != std::string_view::npos) {
    std::string_view hdrs = head.substr(line_end + 1);
    std::size_t pos = 0;
    while (pos < hdrs.size()) {
      const auto nl = hdrs.find('\n', pos);
      std::string_view line = (nl == std::string_view::npos) ? hdrs.substr(pos) : hdrs.substr(pos, nl - pos);
      pos = (nl == std::string_view::npos) ? hdrs.size() : nl + 1;
      if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
      }
      if (line.empty()) {
        continue;
      }
      const auto colon = line.find(':');
      if (colon == std::string_view::npos) {
        continue;
      }
      std::string key = to_lower_ascii(trim_ascii(line.substr(0, colon)));
      std::string val(trim_ascii(line.substr(colon + 1)));
      if (key.empty()) {
        continue;
      }
      auto it = out.headers_lower.find(key);
      if (it == out.headers_lower.end()) {
        out.headers_lower.emplace(std::move(key), std::move(val));
      } else {
        it->second += ", ";
        it->second += val;
      }
    }
  }
  return out;
}

std::string build_http_request(const HttpRequest& req, const ParsedUrl& url, bool is_redirect,
                               std::string_view method, bool cross_origin_redirect = false) {
  std::string out;
  out.reserve(512 + req.body.size());
  out += method;
  out.push_back(' ');
  out += url.path.empty() ? "/" : url.path;
  out += " HTTP/1.1\r\n";

  bool has_host = false;
  bool has_user_agent = false;
  bool has_connection = false;
  bool has_icy_meta = false;
  bool has_content_length = false;
  bool has_accept = false;

  for (const auto& [k, v] : req.headers) {
    const std::string lk = to_lower_ascii(k);
    if (is_redirect && (lk == "host" || lk == "content-length" || lk == "transfer-encoding")) {
      continue;
    }
    if (cross_origin_redirect &&
        (lk == "authorization" || lk == "cookie" ||
         lk == "proxy-authorization" || lk == "x-api-key")) {
      continue;
    }
    if (lk == "host") {
      has_host = true;
    } else if (lk == "user-agent") {
      has_user_agent = true;
    } else if (lk == "connection") {
      has_connection = true;
    } else if (lk == "icy-metadata") {
      has_icy_meta = true;
    } else if (lk == "content-length") {
      has_content_length = true;
    } else if (lk == "accept") {
      has_accept = true;
    }
    out += k;
    out += ": ";
    out += v;
    out += "\r\n";
  }

  if (!has_host) {
    const bool default_port = (url.scheme == "https" && url.port == 443) ||
                              (url.scheme == "http" && url.port == 80);
    out += "Host: ";
    if (url.host.find(':') != std::string::npos) {
      out += "[";
      out += url.host;
      out += "]";
    } else {
      out += url.host;
    }
    if (!default_port) {
      out += ":";
      out += std::to_string(url.port);
    }
    out += "\r\n";
  }
  if (!has_user_agent) {
    out += "User-Agent: ";
    out += kDefaultUserAgent;
    out += "\r\n";
  }
  if (!has_accept) {
    out += "Accept: */*\r\n";
  }
  if (!has_connection) {
    out += "Connection: close\r\n";
  }
  (void)has_icy_meta;
  if (!has_content_length && (!req.body.empty() || method == "POST" || method == "PUT" || method == "PATCH")) {
    out += "Content-Length: ";
    out += std::to_string(req.body.size());
    out += "\r\n";
  }
  out += "\r\n";
  if (!is_redirect || !req.body.empty()) {
    out += req.body;
  }
  return out;
}

std::string header_value_lower(const std::map<std::string, std::string>& headers, std::string_view key) {
  auto it = headers.find(std::string(key));
  return (it == headers.end()) ? std::string{} : to_lower_ascii(it->second);
}

bool is_redirect_status(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

struct ReaderBuffer {
  Connection* conn = nullptr;
  std::vector<std::uint8_t> buf;
  std::size_t pos = 0;
  std::string error;

  void compact() {
    if (pos == 0) {
      return;
    }
    if (pos >= buf.size()) {
      buf.clear();
      pos = 0;
    } else if (pos > 4096) {
      buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(pos));
      pos = 0;
    }
  }

  bool fill(std::int32_t timeout_ms, std::stop_token stop) {
    compact();
    std::array<std::uint8_t, 8192> tmp{};
    bool timed_out = false;
    const auto n = conn->read_some(tmp.data(), tmp.size(), timeout_ms, stop, error, timed_out);
    if (n > 0) {
      buf.insert(buf.end(), tmp.begin(), tmp.begin() + n);
      return true;
    }
    return false;
  }

  std::size_t available() const noexcept { return buf.size() - pos; }

  std::optional<ParsedHead> read_headers(std::int32_t timeout_ms, std::stop_token stop) {
    for (;;) {
      const std::string_view view(reinterpret_cast<const char*>(buf.data()), buf.size());
      const auto sep = view.find("\r\n\r\n", pos);
      std::size_t head_len = 0;
      std::size_t delim_len = 4;
      if (sep != std::string_view::npos) {
        head_len = sep - pos;
      } else {
        const auto sep_lf = view.find("\n\n", pos);
        if (sep_lf == std::string_view::npos) {
          if (buf.size() > 64 * 1024) {
            error = "response headers too large";
            return std::nullopt;
          }
          if (!fill(timeout_ms, stop)) {
            if (error.empty()) {
              error = "connection closed before response headers";
            }
            return std::nullopt;
          }
          continue;
        }
        head_len = sep_lf - pos;
        delim_len = 2;
      }
      const std::string_view head_str(view.substr(pos, head_len));
      auto parsed = parse_response_head(head_str);
      pos += head_len + delim_len;
      return parsed;
    }
  }

  // Read one line (terminated by '\n') for chunked transfer decoding.
  std::optional<std::string> read_line(std::int32_t timeout_ms, std::stop_token stop) {
    for (;;) {
      const std::string_view view(reinterpret_cast<const char*>(buf.data()), buf.size());
      const auto nl = view.find('\n', pos);
      if (nl != std::string_view::npos) {
        std::string line(view.substr(pos, nl - pos));
        pos = nl + 1;
        if (!line.empty() && line.back() == '\r') {
          line.pop_back();
        }
        return line;
      }
      if (!fill(timeout_ms, stop)) {
        if (error.empty()) {
          error = "unexpected EOF in chunked stream";
        }
        return std::nullopt;
      }
    }
  }
};

// Send request and receive response head, handling redirects.
struct OpenedResponse {
  Connection conn;
  ParsedHead head;
  std::string final_url;
  std::string method;
  std::vector<std::uint8_t> leftover;
};

std::expected<OpenedResponse, std::string> open_with_redirects(const HttpRequest& req, bool streaming,
                                                               std::stop_token stop) {
  (void)streaming;
  std::string current_url = req.url;
  std::string current_method = req.method.empty() ? "GET" : req.method;
  HttpRequest current_req = req;
  bool is_redirect = false;
  bool cross_origin = false;
  const ParsedUrl initial_parsed = parse_url(req.url);

  for (std::int32_t redirects = 0;; ++redirects) {
    if (stop.stop_requested()) {
      return std::unexpected("cancelled");
    }
    ParsedUrl parsed = parse_url(current_url);
    if (!parsed.valid) {
      return std::unexpected(std::format("invalid URL: {}", current_url));
    }

    HttpRequest attempt = current_req;
    attempt.url = current_url;
    attempt.method = current_method;

    OpenedResponse out;
    std::string err;
    if (!out.conn.connect(parsed, attempt.connect_timeout_ms, attempt.read_timeout_ms, stop, err)) {
      return std::unexpected(std::move(err));
    }
    out.final_url = current_url;
    out.method = current_method;

    const std::string wire =
        build_http_request(attempt, parsed, is_redirect, current_method, cross_origin);
    if (!out.conn.write_all(wire, attempt.connect_timeout_ms, stop, err)) {
      return std::unexpected(std::move(err));
    }

    ReaderBuffer reader;
    reader.conn = &out.conn;
    auto head_opt = reader.read_headers(attempt.read_timeout_ms, stop);
    if (!head_opt) {
      return std::unexpected(reader.error.empty() ? std::string("failed to read response") : reader.error);
    }
    out.head = std::move(*head_opt);

    if (is_redirect_status(out.head.status)) {
      auto loc_it = out.head.headers_lower.find("location");
      if (loc_it == out.head.headers_lower.end() || loc_it->second.empty()) {
        // No Location header; return as-is.
        out.leftover.assign(reader.buf.begin() + static_cast<std::ptrdiff_t>(reader.pos), reader.buf.end());
        return out;
      }
      if (redirects >= std::max(0, req.max_redirects)) {
        return std::unexpected("too many HTTP redirects");
      }
      const std::string next_url = playlist::resolve_url(current_url, loc_it->second);
      const ParsedUrl next_parsed = parse_url(next_url);
      if (!next_parsed.valid ||
          to_lower_ascii(next_parsed.scheme) != to_lower_ascii(initial_parsed.scheme) ||
          to_lower_ascii(next_parsed.host) != to_lower_ascii(initial_parsed.host) ||
          next_parsed.port != initial_parsed.port) {
        cross_origin = true;
      }
      current_url = next_url;
      if (out.head.status == 303 ||
          ((out.head.status == 301 || out.head.status == 302) && current_method != "GET" && current_method != "HEAD")) {
        current_method = "GET";
        current_req.body.clear();
      }
      is_redirect = true;
      continue;
    }

    out.leftover.assign(reader.buf.begin() + static_cast<std::ptrdiff_t>(reader.pos), reader.buf.end());
    return out;
  }
}

std::optional<std::string> read_chunked_body(ReaderBuffer& reader, std::string& out_body,
                                             std::int32_t timeout_ms, std::stop_token stop,
                                             std::size_t max_body) {
  for (;;) {
    auto line_opt = reader.read_line(timeout_ms, stop);
    if (!line_opt) {
      return reader.error;
    }
    std::string_view line = trim_ascii(*line_opt);
    const auto semi = line.find(';');
    if (semi != std::string_view::npos) {
      line = trim_ascii(line.substr(0, semi));
    }
    std::size_t chunk_size = 0;
    const auto [ptr, ec] = std::from_chars(line.data(), line.data() + line.size(), chunk_size, 16);
    if (ec != std::errc{} || ptr != line.data() + line.size()) {
      return "malformed chunk size";
    }
    if (chunk_size == 0) {
      // Consume trailing headers until empty line.
      for (;;) {
        auto trailer = reader.read_line(timeout_ms, stop);
        if (!trailer || trailer->empty()) {
          break;
        }
      }
      return std::nullopt;
    }
    if (out_body.size() + chunk_size > max_body) {
      return "response body exceeds size limit";
    }
    std::size_t remaining = chunk_size;
    while (remaining > 0) {
      if (reader.available() == 0) {
        if (!reader.fill(timeout_ms, stop)) {
          return reader.error.empty() ? std::string("unexpected EOF in chunk body") : reader.error;
        }
      }
      const std::size_t take = std::min(remaining, reader.available());
      out_body.append(reinterpret_cast<const char*>(reader.buf.data() + reader.pos), take);
      reader.pos += take;
      remaining -= take;
    }
    auto crlf = reader.read_line(timeout_ms, stop);
    if (!crlf) {
      return reader.error;
    }
  }
}

}  // namespace detail
using namespace detail;

HttpResponse request(const HttpRequest& req, std::stop_token stop) {
  HttpResponse res;
  res.final_url = req.url;

  auto opened = open_with_redirects(req, false, stop);
  if (!opened) {
    res.error = opened.error();
    res.cancelled = stop.stop_requested() || (res.error == "cancelled");
    return res;
  }

  res.status = opened->head.status;
  res.status_text = opened->head.status_text;
  res.headers_lower = opened->head.headers_lower;
  res.final_url = opened->final_url;

  if (opened->method == "HEAD" || res.status == 204 || res.status == 304) {
    return res;
  }

  ReaderBuffer reader;
  reader.conn = &opened->conn;
  reader.buf = std::move(opened->leftover);
  reader.pos = 0;

  const std::string te = header_value_lower(res.headers_lower, "transfer-encoding");
  if (te.find("chunked") != std::string::npos) {
    constexpr std::size_t kMaxBody = 64 * 1024 * 1024;
    if (auto err = read_chunked_body(reader, res.body, req.read_timeout_ms, stop, kMaxBody)) {
      res.error = *err;
      res.cancelled = stop.stop_requested() || (res.error == "cancelled");
    }
    return res;
  }

  std::optional<std::size_t> content_length;
  if (auto it = res.headers_lower.find("content-length"); it != res.headers_lower.end()) {
    std::size_t val = 0;
    const auto [ptr, ec] = std::from_chars(it->second.data(), it->second.data() + it->second.size(), val);
    if (ec == std::errc{} && ptr == it->second.data() + it->second.size()) {
      content_length = val;
    }
  }

  if (content_length) {
    res.body.reserve(std::min<std::size_t>(*content_length, 1024 * 1024));
  }

  for (;;) {
    if (reader.available() > 0) {
      const std::size_t take = content_length
                                   ? std::min(reader.available(), *content_length - res.body.size())
                                   : reader.available();
      res.body.append(reinterpret_cast<const char*>(reader.buf.data() + reader.pos), take);
      reader.pos += take;
    }
    if (content_length && res.body.size() >= *content_length) {
      break;
    }
    if (!reader.fill(req.read_timeout_ms, stop)) {
      if (!reader.error.empty()) {
        res.error = reader.error;
        res.cancelled = stop.stop_requested() || (res.error == "cancelled");
      } else if (content_length && res.body.size() < *content_length) {
        res.error = "unexpected EOF (truncated response body)";
      }
      break;
    }
  }
  return res;
}

std::expected<void, std::string> stream_get(const HttpRequest& req, HeaderCallback on_headers,
                                            ChunkCallback on_chunk, void* user, std::stop_token stop) {
  auto opened = open_with_redirects(req, true, stop);
  if (!opened) {
    return std::unexpected(opened.error());
  }

  StreamHeaders sh;
  sh.status = opened->head.status;
  sh.final_url = opened->final_url;
  sh.headers_lower = std::move(opened->head.headers_lower);

  if (on_headers) {
    on_headers(sh, user);
  }

  if (sh.status >= 400) {
    return std::unexpected("HTTP " + std::to_string(sh.status));
  }

  ReaderBuffer reader;
  reader.conn = &opened->conn;
  reader.buf = std::move(opened->leftover);
  reader.pos = 0;

  const std::string te = header_value_lower(sh.headers_lower, "transfer-encoding");
  const bool chunked = (te.find("chunked") != std::string::npos);

  std::optional<std::size_t> content_length;
  if (auto it = sh.headers_lower.find("content-length"); it != sh.headers_lower.end()) {
    std::size_t val = 0;
    const auto [ptr, ec] = std::from_chars(it->second.data(), it->second.data() + it->second.size(), val);
    if (ec == std::errc{} && ptr == it->second.data() + it->second.size()) {
      content_length = val;
    }
  }

  auto deliver = [&](std::span<const std::uint8_t> data) -> bool {
    if (data.empty() || !on_chunk) {
      return true;
    }
    return on_chunk(data, user);
  };

  if (chunked) {
    for (;;) {
      if (stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      auto line_opt = reader.read_line(req.read_timeout_ms, stop);
      if (!line_opt) {
        return std::unexpected(reader.error.empty() ? std::string("chunked read error") : reader.error);
      }
      std::string_view line = trim_ascii(*line_opt);
      if (const auto semi = line.find(';'); semi != std::string_view::npos) {
        line = trim_ascii(line.substr(0, semi));
      }
      std::size_t chunk_size = 0;
      const auto [ptr, ec] = std::from_chars(line.data(), line.data() + line.size(), chunk_size, 16);
      if (ec != std::errc{} || ptr != line.data() + line.size()) {
        return std::unexpected("malformed chunk size");
      }
      if (chunk_size == 0) {
        for (;;) {
          auto trailer = reader.read_line(req.read_timeout_ms, stop);
          if (!trailer || trailer->empty()) {
            break;
          }
        }
        return {};
      }
      std::size_t remaining = chunk_size;
      while (remaining > 0) {
        if (reader.available() == 0) {
          if (!reader.fill(req.read_timeout_ms, stop)) {
            return std::unexpected(reader.error.empty() ? std::string("unexpected EOF") : reader.error);
          }
        }
        const std::size_t take = std::min(remaining, reader.available());
        if (!deliver(std::span<const std::uint8_t>(reader.buf.data() + reader.pos, take))) {
          return {};
        }
        reader.pos += take;
        remaining -= take;
      }
      auto crlf = reader.read_line(req.read_timeout_ms, stop);
      if (!crlf) {
        return std::unexpected(reader.error.empty() ? std::string("chunk terminator missing") : reader.error);
      }
    }
  }

  std::size_t total_sent = 0;
  for (;;) {
    if (stop.stop_requested()) {
      return std::unexpected("cancelled");
    }
    if (reader.available() > 0) {
      std::size_t take = reader.available();
      if (content_length) {
        if (total_sent >= *content_length) {
          return {};
        }
        take = std::min(take, *content_length - total_sent);
      }
      if (!deliver(std::span<const std::uint8_t>(reader.buf.data() + reader.pos, take))) {
        return {};
      }
      reader.pos += take;
      total_sent += take;
      if (content_length && total_sent >= *content_length) {
        return {};
      }
      continue;
    }
    if (!reader.fill(req.read_timeout_ms, stop)) {
      if (reader.error == "cancelled" || stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      if (reader.error.empty()) {
        // Clean EOF.
        return {};
      }
      return std::unexpected(reader.error);
    }
  }
}

std::string format_http_request_for_test(const HttpRequest& req, const ParsedUrl& url,
                                         bool is_redirect = false,
                                         bool cross_origin_redirect = false) {
  const std::string_view method = req.method.empty() ? std::string_view{"GET"} : std::string_view{req.method};
  return detail::build_http_request(req, url, is_redirect, method, cross_origin_redirect);
}

}  // namespace pradio::net
