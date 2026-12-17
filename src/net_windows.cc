// SPDX-License-Identifier: AGPL-3.0-only
// Windows WinHTTP + Winsock2 implementation of pradio.net with legacy ICY fallback.
module;

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>

export module pradio.net;

import std;
import pradio.core;
import pradio.playlist;

export namespace pradio::net {

inline constexpr const char* kDefaultUserAgent =
    "ProgressiveRadio/0.1 (+https://github.com/MaurerAnton/progressive-radio)";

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
  } else {
    res.path = "/" + std::string(tail);
  }
  res.valid = true;
  return res;
}

namespace detail {

std::string_view trim_ascii(std::string_view sv) {
  while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
    sv.remove_suffix(1);
  }
  return sv;
}

struct ParsedHead {
  int status = 0;
  std::string status_text;
  std::map<std::string, std::string> headers_lower;
};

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

std::wstring utf8_to_wide(std::string_view s) {
  if (s.empty()) {
    return {};
  }
  const int needed = MultiByteToWideChar(
      CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (needed <= 0) {
    return {};
  }
  std::wstring out(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                      out.data(), needed);
  return out;
}

std::string wide_to_utf8(std::wstring_view s) {
  if (s.empty()) {
    return {};
  }
  const int needed = WideCharToMultiByte(
      CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0,
      nullptr, nullptr);
  if (needed <= 0) {
    return {};
  }
  std::string out(static_cast<std::size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                      out.data(), needed, nullptr, nullptr);
  return out;
}

std::string winhttp_error_string(DWORD code) {
  switch (code) {
    case ERROR_WINHTTP_TIMEOUT:
      return "timed out";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
      return "DNS lookup failed";
    case ERROR_WINHTTP_CANNOT_CONNECT:
      return "connect failed";
    case ERROR_WINHTTP_CONNECTION_ERROR:
      return "connection error";
    case ERROR_WINHTTP_SECURE_FAILURE:
      return "TLS verification failed";
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:
      return "invalid server response";
    case ERROR_WINHTTP_REDIRECT_FAILED:
      return "too many HTTP redirects";
    case ERROR_WINHTTP_OPERATION_CANCELLED:
      return "cancelled";
    default:
      return std::format("WinHTTP error {}", code);
  }
}

struct WinHttpHandle {
  HINTERNET h = nullptr;

  WinHttpHandle() = default;
  explicit WinHttpHandle(HINTERNET handle) : h(handle) {}
  WinHttpHandle(const WinHttpHandle&) = delete;
  WinHttpHandle& operator=(const WinHttpHandle&) = delete;
  WinHttpHandle(WinHttpHandle&& other) noexcept : h(std::exchange(other.h, nullptr)) {}
  WinHttpHandle& operator=(WinHttpHandle&& other) noexcept {
    if (this != &other) {
      reset();
      h = std::exchange(other.h, nullptr);
    }
    return *this;
  }
  ~WinHttpHandle() { reset(); }

  void reset() {
    if (h) {
      WinHttpCloseHandle(h);
      h = nullptr;
    }
  }
  explicit operator bool() const noexcept { return h != nullptr; }
};

std::optional<ParsedHead> query_response_head(HINTERNET request) {
  DWORD status_code = 0;
  DWORD status_size = sizeof(status_code);
  if (!WinHttpQueryHeaders(request,
                           WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                           WINHTTP_HEADER_NAME_BY_INDEX, &status_code,
                           &status_size, WINHTTP_NO_HEADER_INDEX)) {
    return std::nullopt;
  }

  ParsedHead head;
  head.status = static_cast<int>(status_code);

  DWORD raw_size = 0;
  WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                      WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &raw_size,
                      WINHTTP_NO_HEADER_INDEX);
  if (raw_size > 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
    std::wstring wide(raw_size / sizeof(wchar_t), L'\0');
    DWORD fetched = raw_size;
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                            WINHTTP_HEADER_NAME_BY_INDEX, wide.data(),
                            &fetched, WINHTTP_NO_HEADER_INDEX)) {
      std::size_t len = fetched / sizeof(wchar_t);
      while (len > 0 && wide[len - 1] == L'\0') {
        --len;
      }
      const std::string raw = wide_to_utf8(std::wstring_view(wide.data(), len));
      if (auto parsed = parse_response_head(raw)) {
        head = std::move(*parsed);
        if (head.status == 0) {
          head.status = static_cast<int>(status_code);
        }
      }
    }
  }

  if (head.status_text.empty()) {
    DWORD text_size = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_TEXT,
                        WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &text_size,
                        WINHTTP_NO_HEADER_INDEX);
    if (text_size > 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
      std::wstring wide(text_size / sizeof(wchar_t), L'\0');
      DWORD fetched = text_size;
      if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_TEXT,
                              WINHTTP_HEADER_NAME_BY_INDEX, wide.data(),
                              &fetched, WINHTTP_NO_HEADER_INDEX)) {
        std::size_t len = fetched / sizeof(wchar_t);
        while (len > 0 && wide[len - 1] == L'\0') {
          --len;
        }
        head.status_text = wide_to_utf8(std::wstring_view(wide.data(), len));
      }
    }
  }
  return head;
}

std::string query_final_url(HINTERNET request, std::string_view fallback) {
  DWORD size = 0;
  WinHttpQueryOption(request, WINHTTP_OPTION_URL, nullptr, &size);
  if (size > 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
    std::wstring wide(size / sizeof(wchar_t), L'\0');
    DWORD fetched = size;
    if (WinHttpQueryOption(request, WINHTTP_OPTION_URL, wide.data(), &fetched)) {
      std::size_t len = fetched / sizeof(wchar_t);
      while (len > 0 && wide[len - 1] == L'\0') {
        --len;
      }
      std::string url = wide_to_utf8(std::wstring_view(wide.data(), len));
      if (!url.empty()) {
        return url;
      }
    }
  }
  return std::string(fallback);
}

struct PreparedHeaders {
  std::string user_agent = kDefaultUserAgent;
  std::string extra_lines;
};

PreparedHeaders prepare_headers(const HttpRequest& req) {
  PreparedHeaders out;
  bool has_accept = false;
  for (const auto& [k, v] : req.headers) {
    const std::string lk = to_lower_ascii(k);
    if (lk == "user-agent") {
      out.user_agent = v;
      continue;
    }
    if (lk == "host" || lk == "connection" || lk == "content-length" ||
        lk == "transfer-encoding") {
      continue;
    }
    if (lk == "accept") {
      has_accept = true;
    }
    out.extra_lines += k;
    out.extra_lines += ": ";
    out.extra_lines += v;
    out.extra_lines += "\r\n";
  }
  if (!has_accept) {
    out.extra_lines += "Accept: */*\r\n";
  }
  return out;
}

struct OpenError {
  DWORD winhttp_code = 0;
  std::string message;
};

struct OpenedWinHttp {
  WinHttpHandle session;
  WinHttpHandle connect;
  WinHttpHandle request;
  ParsedHead head;
  std::string final_url;
  std::string method;
};

std::expected<OpenedWinHttp, OpenError> open_winhttp(const HttpRequest& req, std::stop_token stop) {
  if (stop.stop_requested()) {
    return std::unexpected(OpenError{.message = "cancelled"});
  }

  const ParsedUrl parsed = parse_url(req.url);
  if (!parsed.valid) {
    return std::unexpected(OpenError{
        .message = std::format("invalid URL: {}", req.url)});
  }

  const std::string method = req.method.empty() ? "GET" : req.method;
  const PreparedHeaders headers = prepare_headers(req);

  const std::wstring wide_ua = utf8_to_wide(headers.user_agent);
  const std::wstring wide_host = utf8_to_wide(parsed.host);
  const std::wstring wide_method = utf8_to_wide(method);
  const std::wstring wide_path = utf8_to_wide(parsed.path.empty() ? "/" : parsed.path);

  OpenedWinHttp out;
  out.method = method;

  out.session.h = WinHttpOpen(
      wide_ua.empty() ? L"ProgressiveRadio/0.1" : wide_ua.c_str(),
      WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
      WINHTTP_NO_PROXY_NAME,
      WINHTTP_NO_PROXY_BYPASS,
      0);
  if (!out.session) {
    const DWORD err = GetLastError();
    return std::unexpected(OpenError{
        .winhttp_code = err,
        .message = std::format("WinHttpOpen failed: {}", winhttp_error_string(err))});
  }

  const int resolve_ms = std::max(1, req.connect_timeout_ms);
  const int connect_ms = std::max(1, req.connect_timeout_ms);
  const int send_ms = std::max(1, req.read_timeout_ms);
  const int receive_ms = std::max(1, req.read_timeout_ms);
  WinHttpSetTimeouts(out.session.h, resolve_ms, connect_ms, send_ms, receive_ms);

  out.connect.h = WinHttpConnect(out.session.h, wide_host.c_str(), parsed.port, 0);
  if (!out.connect) {
    const DWORD err = GetLastError();
    return std::unexpected(OpenError{
        .winhttp_code = err,
        .message = std::format("WinHttpConnect failed for {}: {}",
                               parsed.host, winhttp_error_string(err))});
  }

  const DWORD flags = (parsed.scheme == "https") ? WINHTTP_FLAG_SECURE : 0;
  out.request.h = WinHttpOpenRequest(
      out.connect.h,
      wide_method.c_str(),
      wide_path.c_str(),
      nullptr,
      WINHTTP_NO_REFERER,
      WINHTTP_DEFAULT_ACCEPT_TYPES,
      flags);
  if (!out.request) {
    const DWORD err = GetLastError();
    return std::unexpected(OpenError{
        .winhttp_code = err,
        .message = std::format("WinHttpOpenRequest failed: {}", winhttp_error_string(err))});
  }

  // Follow redirects automatically up to req.max_redirects.
  DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
  WinHttpSetOption(out.request.h, WINHTTP_OPTION_REDIRECT_POLICY,
                   &redirect_policy, sizeof(redirect_policy));
  DWORD max_redirects = static_cast<DWORD>(std::max<std::int32_t>(0, req.max_redirects));
  WinHttpSetOption(out.request.h, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS,
                   &max_redirects, sizeof(max_redirects));

  DWORD disable_features = WINHTTP_DISABLE_KEEP_ALIVE;
  WinHttpSetOption(out.request.h, WINHTTP_OPTION_DISABLE_FEATURE,
                   &disable_features, sizeof(disable_features));

  if (!headers.extra_lines.empty()) {
    const std::wstring wide_hdrs = utf8_to_wide(headers.extra_lines);
    if (!WinHttpAddRequestHeaders(out.request.h, wide_hdrs.c_str(),
                                  static_cast<DWORD>(-1),
                                  WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
      const DWORD err = GetLastError();
      return std::unexpected(OpenError{
          .winhttp_code = err,
          .message = std::format("WinHttpAddRequestHeaders failed: {}", winhttp_error_string(err))});
    }
  }

  if (stop.stop_requested()) {
    return std::unexpected(OpenError{.message = "cancelled"});
  }

  const LPVOID body_ptr = req.body.empty() ? WINHTTP_NO_REQUEST_DATA
                                           : const_cast<char*>(req.body.data());
  const DWORD body_len = static_cast<DWORD>(req.body.size());
  const bool has_body = !req.body.empty() || method == "POST" ||
                        method == "PUT" || method == "PATCH";
  const DWORD total_len = has_body ? body_len : 0;

  if (!WinHttpSendRequest(out.request.h,
                          WINHTTP_NO_ADDITIONAL_HEADERS,
                          0,
                          body_ptr,
                          body_len,
                          total_len,
                          0)) {
    const DWORD err = GetLastError();
    if (stop.stop_requested()) {
      return std::unexpected(OpenError{.message = "cancelled"});
    }
    return std::unexpected(OpenError{
        .winhttp_code = err,
        .message = std::format("WinHttpSendRequest failed: {}", winhttp_error_string(err))});
  }

  if (stop.stop_requested()) {
    return std::unexpected(OpenError{.message = "cancelled"});
  }

  if (!WinHttpReceiveResponse(out.request.h, nullptr)) {
    const DWORD err = GetLastError();
    if (stop.stop_requested()) {
      return std::unexpected(OpenError{.message = "cancelled"});
    }
    return std::unexpected(OpenError{
        .winhttp_code = err,
        .message = std::format("WinHttpReceiveResponse failed: {}", winhttp_error_string(err))});
  }

  auto head_opt = query_response_head(out.request.h);
  if (!head_opt) {
    return std::unexpected(OpenError{
        .message = "failed to query response headers"});
  }
  out.head = std::move(*head_opt);
  out.final_url = query_final_url(out.request.h, req.url);
  return out;
}

// --- Winsock2 raw fallback for legacy Shoutcast `ICY 200 OK` streams ---

void ensure_winsock() {
  static std::once_flag once;
  std::call_once(once, []() {
    WSADATA data{};
    WSAStartup(MAKEWORD(2, 2), &data);
  });
}

bool set_socket_nonblocking(SOCKET s) {
  u_long mode = 1;
  return ioctlsocket(s, FIONBIO, &mode) == 0;
}

bool wait_socket(SOCKET s, bool for_write, std::int32_t timeout_ms, std::stop_token stop) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(std::max<std::int32_t>(0, timeout_ms));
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
    WSAPOLLFD pfd{};
    pfd.fd = s;
    pfd.events = for_write ? POLLOUT : POLLIN;
    const int rc = WSAPoll(&pfd, 1, slice);
    if (rc > 0) {
      if (pfd.revents & (POLLERR | POLLNVAL)) {
        return false;
      }
      return true;
    }
    if (rc < 0) {
      const int err = WSAGetLastError();
      if (err == WSAEINTR) {
        continue;
      }
      return false;
    }
    if (remaining == 0) {
      return false;
    }
  }
}

struct LegacySocket {
  SOCKET fd = INVALID_SOCKET;

  LegacySocket() = default;
  explicit LegacySocket(SOCKET s) : fd(s) {}
  LegacySocket(const LegacySocket&) = delete;
  LegacySocket& operator=(const LegacySocket&) = delete;
  LegacySocket(LegacySocket&& other) noexcept : fd(std::exchange(other.fd, INVALID_SOCKET)) {}
  LegacySocket& operator=(LegacySocket&& other) noexcept {
    if (this != &other) {
      close();
      fd = std::exchange(other.fd, INVALID_SOCKET);
    }
    return *this;
  }
  ~LegacySocket() { close(); }

  void close() {
    if (fd != INVALID_SOCKET) {
      closesocket(fd);
      fd = INVALID_SOCKET;
    }
  }
};

std::expected<LegacySocket, std::string> connect_tcp(const ParsedUrl& url,
                                                     std::int32_t connect_timeout_ms,
                                                     std::stop_token stop) {
  if (stop.stop_requested()) {
    return std::unexpected("cancelled");
  }
  ensure_winsock();

  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_protocol = IPPROTO_TCP;

  const std::string port_str = std::to_string(url.port);
  addrinfo* results = nullptr;
  const int gai = getaddrinfo(url.host.c_str(), port_str.c_str(), &hints, &results);
  if (gai != 0) {
    return std::unexpected(std::format("DNS lookup failed for {}: {}",
                                       url.host, gai_strerrorA(gai)));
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
      return std::unexpected("cancelled");
    }
    SOCKET s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (s == INVALID_SOCKET) {
      last_err = "socket creation failed";
      continue;
    }
    LegacySocket sock(s);
    if (!set_socket_nonblocking(sock.fd)) {
      last_err = "failed to make socket non-blocking";
      continue;
    }

    const int rc = ::connect(sock.fd, ai->ai_addr, static_cast<int>(ai->ai_addrlen));
    if (rc != 0) {
      const int serr = WSAGetLastError();
      if (serr != WSAEWOULDBLOCK && serr != WSAEINPROGRESS && serr != WSAEINVAL) {
        last_err = std::format("connect failed ({})", serr);
        continue;
      }
      if (!wait_socket(sock.fd, true, connect_timeout_ms, stop)) {
        if (stop.stop_requested()) {
          return std::unexpected("cancelled");
        }
        last_err = "connect timed out";
        continue;
      }
      int so_error = 0;
      int len = sizeof(so_error);
      if (getsockopt(sock.fd, SOL_SOCKET, SO_ERROR,
                     reinterpret_cast<char*>(&so_error), &len) != 0 ||
          so_error != 0) {
        last_err = std::format("connect refused ({})", so_error);
        continue;
      }
    }

    int one = 1;
    setsockopt(sock.fd, IPPROTO_TCP, TCP_NODELAY,
               reinterpret_cast<const char*>(&one), sizeof(one));
    return sock;
  }
  return std::unexpected(last_err);
}

std::string build_raw_stream_request(const HttpRequest& req, const ParsedUrl& url) {
  const std::string method = req.method.empty() ? "GET" : req.method;
  std::string out;
  out.reserve(512 + req.body.size());
  out += method;
  out.push_back(' ');
  out += url.path.empty() ? "/" : url.path;
  out += " HTTP/1.1\r\n";

  bool has_host = false;
  bool has_ua = false;
  bool has_accept = false;
  bool has_conn = false;
  bool has_cl = false;

  for (const auto& [k, v] : req.headers) {
    const std::string lk = to_lower_ascii(k);
    if (lk == "host") {
      has_host = true;
    } else if (lk == "user-agent") {
      has_ua = true;
    } else if (lk == "accept") {
      has_accept = true;
    } else if (lk == "connection") {
      has_conn = true;
    } else if (lk == "content-length") {
      has_cl = true;
    }
    out += k;
    out += ": ";
    out += v;
    out += "\r\n";
  }

  if (!has_host) {
    out += "Host: ";
    const bool default_port = (url.scheme == "https" && url.port == 443) ||
                              (url.scheme == "http" && url.port == 80);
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
  if (!has_ua) {
    out += "User-Agent: ";
    out += kDefaultUserAgent;
    out += "\r\n";
  }
  if (!has_accept) {
    out += "Accept: */*\r\n";
  }
  if (!has_conn) {
    out += "Connection: close\r\n";
  }
  if (!has_cl && (!req.body.empty() || method == "POST" || method == "PUT" || method == "PATCH")) {
    out += "Content-Length: ";
    out += std::to_string(req.body.size());
    out += "\r\n";
  }
  out += "\r\n";
  if (!req.body.empty()) {
    out += req.body;
  }
  return out;
}

bool socket_write_all(SOCKET fd, std::string_view data, std::int32_t timeout_ms,
                      std::stop_token stop, std::string& err) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(std::max<std::int32_t>(0, timeout_ms));
  std::size_t sent = 0;
  while (sent < data.size()) {
    if (stop.stop_requested()) {
      err = "cancelled";
      return false;
    }
    const int n = ::send(fd, data.data() + sent, static_cast<int>(data.size() - sent), 0);
    if (n > 0) {
      sent += static_cast<std::size_t>(n);
      continue;
    }
    if (n == 0) {
      err = "socket send returned zero";
      return false;
    }
    const int serr = WSAGetLastError();
    if (serr == WSAEWOULDBLOCK || serr == WSAEINPROGRESS) {
      auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
          deadline - std::chrono::steady_clock::now()).count();
      if (rem <= 0) {
        err = "write timed out";
        return false;
      }
      const int slice = static_cast<int>(std::min<std::int64_t>(rem, 50));
      wait_socket(fd, true, slice, stop);
      continue;
    }
    err = std::format("socket send failed ({})", serr);
    return false;
  }
  return true;
}

// Returns >0 bytes read, 0 EOF, -1 error/timeout/stop (with err set when appropriate).
std::ptrdiff_t socket_read_some(SOCKET fd, std::uint8_t* dst, std::size_t max_len,
                                std::int32_t timeout_ms, std::stop_token stop,
                                std::string& err, bool& timed_out) {
  timed_out = false;
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(std::max<std::int32_t>(0, timeout_ms));
  for (;;) {
    if (stop.stop_requested()) {
      err = "cancelled";
      return -1;
    }
    const int n = ::recv(fd, reinterpret_cast<char*>(dst), static_cast<int>(max_len), 0);
    if (n > 0) {
      return static_cast<std::ptrdiff_t>(n);
    }
    if (n == 0) {
      return 0;
    }
    const int serr = WSAGetLastError();
    if (serr == WSAEWOULDBLOCK || serr == WSAEINPROGRESS) {
      auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
          deadline - std::chrono::steady_clock::now()).count();
      if (rem <= 0) {
        timed_out = true;
        err = "read timed out";
        return -1;
      }
      const int slice = static_cast<int>(std::min<std::int64_t>(rem, 50));
      wait_socket(fd, false, slice, stop);
      continue;
    }
    err = std::format("socket recv failed ({})", serr);
    return -1;
  }
}

std::expected<void, std::string> legacy_icy_stream_get(const HttpRequest& req,
                                                       const ParsedUrl& initial_url,
                                                       HeaderCallback on_headers,
                                                       ChunkCallback on_chunk,
                                                       void* user,
                                                       std::stop_token stop) {
  std::string current_url = req.url;
  std::string current_method = req.method.empty() ? "GET" : req.method;
  HttpRequest current_req = req;
  ParsedUrl url = initial_url;

  for (std::int32_t redirects = 0;; ++redirects) {
    if (stop.stop_requested()) {
      return std::unexpected("cancelled");
    }

    auto sock_exp = connect_tcp(url, current_req.connect_timeout_ms, stop);
    if (!sock_exp) {
      return std::unexpected(sock_exp.error());
    }
    LegacySocket& sock = *sock_exp;

    current_req.url = current_url;
    current_req.method = current_method;
    const std::string wire = build_raw_stream_request(current_req, url);
    std::string send_err;
    if (!socket_write_all(sock.fd, wire, current_req.connect_timeout_ms, stop, send_err)) {
      return std::unexpected(send_err);
    }

    std::vector<std::uint8_t> buf;
    std::size_t header_end = std::string::npos;
    std::size_t header_delim_len = 4;
    for (;;) {
      if (stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      const std::string_view view(reinterpret_cast<const char*>(buf.data()), buf.size());
      if (const auto pos = view.find("\r\n\r\n"); pos != std::string_view::npos) {
        header_end = pos;
        header_delim_len = 4;
        break;
      }
      if (const auto pos = view.find("\n\n"); pos != std::string_view::npos) {
        header_end = pos;
        header_delim_len = 2;
        break;
      }
      if (buf.size() > 64 * 1024) {
        return std::unexpected("response headers too large");
      }
      std::array<std::uint8_t, 8192> tmp{};
      bool timed_out = false;
      std::string read_err;
      const auto n = socket_read_some(sock.fd, tmp.data(), tmp.size(),
                                      current_req.read_timeout_ms, stop, read_err, timed_out);
      if (n > 0) {
        buf.insert(buf.end(), tmp.begin(), tmp.begin() + n);
        continue;
      }
      if (n == 0) {
        return std::unexpected("connection closed before response headers");
      }
      if (read_err == "cancelled" || stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      return std::unexpected(read_err.empty() ? std::string("failed to read response headers")
                                              : read_err);
    }

    const std::string_view head_view(reinterpret_cast<const char*>(buf.data()), header_end);
    auto parsed = parse_response_head(head_view);
    if (!parsed) {
      return std::unexpected("invalid Shoutcast/ICY response headers");
    }

    const bool is_redirect = parsed->status == 301 || parsed->status == 302 ||
                             parsed->status == 303 || parsed->status == 307 ||
                             parsed->status == 308;
    if (is_redirect) {
      auto loc_it = parsed->headers_lower.find("location");
      if (loc_it != parsed->headers_lower.end() && !loc_it->second.empty()) {
        if (redirects >= std::max<std::int32_t>(0, req.max_redirects)) {
          return std::unexpected("too many HTTP redirects");
        }
        current_url = playlist::resolve_url(current_url, loc_it->second);
        url = parse_url(current_url);
        if (!url.valid || url.scheme != "http") {
          return std::unexpected("legacy ICY fallback redirect requires http URL");
        }
        if (parsed->status == 303 ||
            ((parsed->status == 301 || parsed->status == 302) &&
             current_method != "GET" && current_method != "HEAD")) {
          current_method = "GET";
          current_req.body.clear();
        }
        continue;
      }
    }

    StreamHeaders sh;
    sh.status = parsed->status;
    sh.final_url = current_url;
    sh.headers_lower = std::move(parsed->headers_lower);
    if (on_headers) {
      on_headers(sh, user);
    }

    std::optional<std::size_t> content_length;
    if (auto it = sh.headers_lower.find("content-length"); it != sh.headers_lower.end()) {
      std::size_t val = 0;
      const auto [ptr, ec] = std::from_chars(it->second.data(),
                                             it->second.data() + it->second.size(), val);
      if (ec == std::errc{} && ptr == it->second.data() + it->second.size()) {
        content_length = val;
      }
    }

    std::size_t total_sent = 0;
    const std::size_t payload_offset = header_end + header_delim_len;
    if (payload_offset < buf.size()) {
      std::size_t take = buf.size() - payload_offset;
      if (content_length) {
        take = std::min(take, *content_length);
      }
      if (take > 0 && on_chunk) {
        if (!on_chunk(std::span<const std::uint8_t>(buf.data() + payload_offset, take), user)) {
          return {};
        }
      }
      total_sent += take;
      if (content_length && total_sent >= *content_length) {
        return {};
      }
    }

    std::array<std::uint8_t, 16384> read_buf{};
    for (;;) {
      if (stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      if (content_length && total_sent >= *content_length) {
        return {};
      }
      bool timed_out = false;
      std::string read_err;
      const auto n = socket_read_some(sock.fd, read_buf.data(), read_buf.size(),
                                      current_req.read_timeout_ms, stop, read_err, timed_out);
      if (n > 0) {
        std::size_t take = static_cast<std::size_t>(n);
        if (content_length) {
          take = std::min(take, *content_length - total_sent);
        }
        if (take > 0 && on_chunk) {
          if (!on_chunk(std::span<const std::uint8_t>(read_buf.data(), take), user)) {
            return {};
          }
        }
        total_sent += take;
        if (content_length && total_sent >= *content_length) {
          return {};
        }
        continue;
      }
      if (n == 0) {
        return {};
      }
      if (read_err == "cancelled" || stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      return std::unexpected(read_err.empty() ? std::string("read failed") : read_err);
    }
  }
}

}  // namespace detail
using namespace detail;

HttpResponse request(const HttpRequest& req, std::stop_token stop) {
  HttpResponse res;
  res.final_url = req.url;
  if (stop.stop_requested()) {
    res.error = "cancelled";
    res.cancelled = true;
    return res;
  }

  auto opened = open_winhttp(req, stop);
  if (!opened) {
    res.error = opened.error().message;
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

  std::optional<std::size_t> content_length;
  if (auto it = res.headers_lower.find("content-length"); it != res.headers_lower.end()) {
    std::size_t val = 0;
    const auto [ptr, ec] = std::from_chars(it->second.data(),
                                           it->second.data() + it->second.size(), val);
    if (ec == std::errc{} && ptr == it->second.data() + it->second.size()) {
      content_length = val;
      res.body.reserve(std::min<std::size_t>(val, 1024 * 1024));
    }
  }

  std::array<std::uint8_t, 16384> buf{};
  for (;;) {
    if (stop.stop_requested()) {
      res.error = "cancelled";
      res.cancelled = true;
      return res;
    }
    if (content_length && res.body.size() >= *content_length) {
      break;
    }
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(opened->request.h, &avail)) {
      const DWORD err = GetLastError();
      if (stop.stop_requested()) {
        res.error = "cancelled";
        res.cancelled = true;
      } else {
        res.error = std::format("WinHttpQueryDataAvailable failed: {}",
                                winhttp_error_string(err));
      }
      break;
    }
    if (avail == 0) {
      break;
    }
    const DWORD to_read = static_cast<DWORD>(std::min<std::size_t>(avail, buf.size()));
    DWORD read = 0;
    if (!WinHttpReadData(opened->request.h, buf.data(), to_read, &read)) {
      const DWORD err = GetLastError();
      if (stop.stop_requested()) {
        res.error = "cancelled";
        res.cancelled = true;
      } else {
        res.error = std::format("WinHttpReadData failed: {}", winhttp_error_string(err));
      }
      break;
    }
    if (read == 0) {
      break;
    }
    std::size_t take = static_cast<std::size_t>(read);
    if (content_length) {
      take = std::min(take, *content_length - res.body.size());
    }
    res.body.append(reinterpret_cast<const char*>(buf.data()), take);
    if (content_length && res.body.size() >= *content_length) {
      break;
    }
  }
  return res;
}

std::expected<void, std::string> stream_get(const HttpRequest& req, HeaderCallback on_headers,
                                            ChunkCallback on_chunk, void* user, std::stop_token stop) {
  if (stop.stop_requested()) {
    return std::unexpected("cancelled");
  }

  auto opened = open_winhttp(req, stop);
  if (!opened) {
    const ParsedUrl parsed = parse_url(req.url);
    if (parsed.valid && parsed.scheme == "http" &&
        opened.error().winhttp_code == ERROR_WINHTTP_INVALID_SERVER_RESPONSE) {
      return legacy_icy_stream_get(req, parsed, on_headers, on_chunk, user, stop);
    }
    return std::unexpected(opened.error().message);
  }

  StreamHeaders sh;
  sh.status = opened->head.status;
  sh.final_url = opened->final_url;
  sh.headers_lower = std::move(opened->head.headers_lower);

  if (on_headers) {
    on_headers(sh, user);
  }

  std::optional<std::size_t> content_length;
  if (auto it = sh.headers_lower.find("content-length"); it != sh.headers_lower.end()) {
    std::size_t val = 0;
    const auto [ptr, ec] = std::from_chars(it->second.data(),
                                           it->second.data() + it->second.size(), val);
    if (ec == std::errc{} && ptr == it->second.data() + it->second.size()) {
      content_length = val;
    }
  }

  std::size_t total_sent = 0;
  std::array<std::uint8_t, 16384> buf{};
  for (;;) {
    if (stop.stop_requested()) {
      return std::unexpected("cancelled");
    }
    if (content_length && total_sent >= *content_length) {
      return {};
    }
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(opened->request.h, &avail)) {
      const DWORD err = GetLastError();
      if (stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      return std::unexpected(std::format("WinHttpQueryDataAvailable failed: {}",
                                         winhttp_error_string(err)));
    }
    if (avail == 0) {
      return {};
    }
    const DWORD to_read = static_cast<DWORD>(std::min<std::size_t>(avail, buf.size()));
    DWORD read = 0;
    if (!WinHttpReadData(opened->request.h, buf.data(), to_read, &read)) {
      const DWORD err = GetLastError();
      if (stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      return std::unexpected(std::format("WinHttpReadData failed: {}",
                                         winhttp_error_string(err)));
    }
    if (read == 0) {
      return {};
    }
    std::size_t take = static_cast<std::size_t>(read);
    if (content_length) {
      take = std::min(take, *content_length - total_sent);
    }
    if (take > 0 && on_chunk) {
      if (!on_chunk(std::span<const std::uint8_t>(buf.data(), take), user)) {
        return {};
      }
    }
    total_sent += take;
    if (content_length && total_sent >= *content_length) {
      return {};
    }
  }
}

std::string format_http_request_for_test(const HttpRequest& req, const ParsedUrl& url, bool is_redirect = false) {
  if (!is_redirect) {
    return build_raw_stream_request(req, url);
  }
  HttpRequest stripped = req;
  stripped.method = "GET";
  stripped.body.clear();
  stripped.headers.clear();
  return build_raw_stream_request(stripped, url);
}

}  // namespace pradio::net
