// SPDX-License-Identifier: AGPL-3.0-only
// Emscripten fetch-based implementation of pradio.net.
module;

#include <emscripten/fetch.h>
#include <emscripten/threading.h>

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
  while (!url.empty() && (url.front() == ' ' || url.front() == '\t')) {
    url.remove_prefix(1);
  }
  while (!url.empty() && (url.back() == ' ' || url.back() == '\t' || url.back() == '\r' || url.back() == '\n')) {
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

std::map<std::string, std::string> parse_emscripten_headers(const std::string& raw) {
  std::map<std::string, std::string> out;
  std::size_t pos = 0;
  while (pos < raw.size()) {
    const auto nl = raw.find('\n', pos);
    std::string_view line = (nl == std::string::npos)
                                ? std::string_view(raw).substr(pos)
                                : std::string_view(raw).substr(pos, nl - pos);
    pos = (nl == std::string::npos) ? raw.size() : nl + 1;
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
    std::string key = to_lower_ascii(line.substr(0, colon));
    std::string_view val = line.substr(colon + 1);
    while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) {
      val.remove_prefix(1);
    }
    while (!val.empty() && (val.back() == ' ' || val.back() == '\t')) {
      val.remove_suffix(1);
    }
    if (!key.empty()) {
      auto it = out.find(key);
      if (it == out.end()) {
        out.emplace(std::move(key), std::string(val));
      } else {
        it->second += ", ";
        it->second += val;
      }
    }
  }
  return out;
}

struct FetchTransfer {
  emscripten_fetch_t* fetch = nullptr;
  int status = 0;
  std::string final_url;
  std::map<std::string, std::string> headers_lower;
  std::string body;
  std::string error;
  HeaderCallback on_headers = nullptr;
  ChunkCallback on_chunk = nullptr;
  void* user = nullptr;
  bool headers_called = false;
  bool chunk_stopped = false;
  std::uint64_t delivered_bytes = 0;

  ~FetchTransfer() {
    if (fetch) {
      emscripten_fetch_close(fetch);
    }
  }

  void collect_headers(emscripten_fetch_t* f) {
    const auto len = emscripten_fetch_get_response_headers_length(f);
    std::string raw(len + 1, '\0');
    if (len > 0) {
      emscripten_fetch_get_response_headers(f, raw.data(), raw.size());
      raw.resize(len);
    } else {
      raw.clear();
    }
    headers_lower = parse_emscripten_headers(raw);
    if (f->url && f->url[0] != '\0') {
      final_url = f->url;
    }
  }

  void deliver_chunk(const std::uint8_t* data, std::size_t len) {
    if (!on_chunk || !data || len == 0 || chunk_stopped) {
      return;
    }
    auto span = std::span<const std::uint8_t>(data, len);
    if (!on_chunk(span, user)) {
      chunk_stopped = true;
    }
  }

  static void on_progress(emscripten_fetch_t* f) {
    auto* self = static_cast<FetchTransfer*>(f->userData);
    if (!self || self->chunk_stopped) {
      return;
    }
    if (!self->headers_called) {
      self->status = static_cast<int>(f->status);
      self->collect_headers(f);
      self->headers_called = true;
      if (self->on_headers) {
        StreamHeaders sh{.status = self->status,
                         .final_url = self->final_url,
                         .headers_lower = self->headers_lower};
        self->on_headers(sh, self->user);
      }
    }
    if (self->on_chunk && f->data && f->numBytes > 0) {
      const std::uint64_t began = f->dataOffset;
      const std::uint64_t ended = began + static_cast<std::uint64_t>(f->numBytes);
      if (ended > self->delivered_bytes) {
        const std::size_t skip = (self->delivered_bytes > began)
                                     ? static_cast<std::size_t>(self->delivered_bytes - began)
                                     : 0;
        self->delivered_bytes = ended;
        self->deliver_chunk(reinterpret_cast<const std::uint8_t*>(f->data) + skip,
                            static_cast<std::size_t>(f->numBytes) - skip);
      }
    }
  }

  static void on_success(emscripten_fetch_t* f) {
    auto* self = static_cast<FetchTransfer*>(f->userData);
    if (!self) {
      return;
    }
    self->status = static_cast<int>(f->status);
    self->collect_headers(f);
    if (self->on_headers && !self->headers_called) {
      self->headers_called = true;
      StreamHeaders sh{.status = self->status,
                       .final_url = self->final_url,
                       .headers_lower = self->headers_lower};
      self->on_headers(sh, self->user);
    }
    if (self->on_chunk) {
      if (f->data && f->numBytes > self->delivered_bytes) {
        const auto skip = static_cast<std::size_t>(self->delivered_bytes);
        self->delivered_bytes = f->numBytes;
        self->deliver_chunk(reinterpret_cast<const std::uint8_t*>(f->data) + skip,
                            static_cast<std::size_t>(f->numBytes) - skip);
      }
    } else if (f->data && f->numBytes > 0) {
      self->body.assign(f->data, static_cast<std::size_t>(f->numBytes));
    }
  }

  static void on_error(emscripten_fetch_t* f) {
    auto* self = static_cast<FetchTransfer*>(f->userData);
    if (!self) {
      return;
    }
    self->status = (f->status > 0 && f->status <= 599) ? static_cast<int>(f->status) : 0;
    self->collect_headers(f);
    if (self->on_headers && !self->headers_called && self->status > 0) {
      self->headers_called = true;
      StreamHeaders sh{.status = self->status,
                       .final_url = self->final_url,
                       .headers_lower = self->headers_lower};
      self->on_headers(sh, self->user);
    }
    if (self->error.empty()) {
      self->error = self->status > 0
                        ? ("HTTP " + std::to_string(self->status))
                        : "browser fetch failed (network, TLS, or CORS policy)";
    }
  }
};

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

  const bool on_pthread = !emscripten_is_main_runtime_thread();
  if (!on_pthread) {
    res.error = "synchronous browser fetch requires a worker pthread";
    return res;
  }

  FetchTransfer transfer;
  transfer.final_url = req.url;

  // Omit browser-forbidden headers (User-Agent, Connection, Host) and
  // non-safelisted stream headers to avoid triggering unnecessary CORS blocks.
  std::vector<std::string> header_storage;
  header_storage.reserve(req.headers.size() * 2);
  for (const auto& [k, v] : req.headers) {
    const std::string lk = to_lower_ascii(k);
    if (lk == "user-agent" || lk == "connection" || lk == "host" ||
        lk == "content-length" || lk == "icy-metadata") {
      continue;
    }
    header_storage.push_back(k);
    header_storage.push_back(v);
  }
  std::vector<const char*> flat_headers;
  flat_headers.reserve(header_storage.size() + 1);
  for (const auto& s : header_storage) {
    flat_headers.push_back(s.c_str());
  }
  flat_headers.push_back(nullptr);

  std::string body_copy = req.body;

  emscripten_fetch_attr_t attr;
  emscripten_fetch_attr_init(&attr);
  const std::string method = req.method.empty() ? "GET" : req.method;
  std::ranges::copy(method, attr.requestMethod);
  attr.requestMethod[std::min<std::size_t>(method.size(), sizeof(attr.requestMethod) - 1)] = '\0';
  attr.attributes = EMSCRIPTEN_FETCH_LOAD_TO_MEMORY | EMSCRIPTEN_FETCH_SYNCHRONOUS;
  attr.requestHeaders = flat_headers.data();
  if (!body_copy.empty()) {
    attr.requestData = body_copy.data();
    attr.requestDataSize = body_copy.size();
  }
  const std::int32_t timeout = req.connect_timeout_ms + req.read_timeout_ms;
  attr.timeoutMSecs = static_cast<unsigned long>(std::clamp<std::int32_t>(timeout, 1000, 2147483647));
  attr.userData = &transfer;
  attr.onsuccess = &FetchTransfer::on_success;
  attr.onerror = &FetchTransfer::on_error;

  transfer.fetch = emscripten_fetch(&attr, req.url.c_str());
  if (!transfer.fetch) {
    res.error = "could not start browser fetch";
    return res;
  }

  res.status = transfer.status;
  res.headers_lower = std::move(transfer.headers_lower);
  res.body = std::move(transfer.body);
  if (!transfer.final_url.empty()) {
    res.final_url = transfer.final_url;
  }
  if (!transfer.error.empty()) {
    res.error = transfer.error;
    res.cancelled = (res.error == "cancelled");
  }
  return res;
}

std::expected<void, std::string> stream_get(const HttpRequest& req, HeaderCallback on_headers,
                                            ChunkCallback on_chunk, void* user, std::stop_token stop) {
  if (stop.stop_requested()) {
    return std::unexpected("cancelled");
  }

  const bool on_pthread = !emscripten_is_main_runtime_thread();
  if (!on_pthread) {
    return std::unexpected("synchronous browser stream_get requires a worker pthread");
  }

  FetchTransfer transfer;
  transfer.final_url = req.url;
  transfer.on_headers = on_headers;
  transfer.on_chunk = on_chunk;
  transfer.user = user;

  std::vector<std::string> header_storage;
  header_storage.reserve(req.headers.size() * 2);
  for (const auto& [k, v] : req.headers) {
    const std::string lk = to_lower_ascii(k);
    if (lk == "user-agent" || lk == "connection" || lk == "host" ||
        lk == "content-length" || lk == "icy-metadata") {
      continue;
    }
    header_storage.push_back(k);
    header_storage.push_back(v);
  }
  std::vector<const char*> flat_headers;
  flat_headers.reserve(header_storage.size() + 1);
  for (const auto& s : header_storage) {
    flat_headers.push_back(s.c_str());
  }
  flat_headers.push_back(nullptr);

  emscripten_fetch_attr_t attr;
  emscripten_fetch_attr_init(&attr);
  const std::string method = req.method.empty() ? "GET" : req.method;
  std::ranges::copy(method, attr.requestMethod);
  attr.requestMethod[std::min<std::size_t>(method.size(), sizeof(attr.requestMethod) - 1)] = '\0';
  attr.attributes = EMSCRIPTEN_FETCH_LOAD_TO_MEMORY | EMSCRIPTEN_FETCH_STREAM_DATA |
                    EMSCRIPTEN_FETCH_SYNCHRONOUS;
  attr.requestHeaders = flat_headers.data();
  attr.timeoutMSecs = static_cast<unsigned long>(
      std::clamp<std::int32_t>(std::max<std::int32_t>(req.read_timeout_ms, 15000), 1000, 2147483647));
  attr.userData = &transfer;
  attr.onprogress = &FetchTransfer::on_progress;
  attr.onsuccess = &FetchTransfer::on_success;
  attr.onerror = &FetchTransfer::on_error;

  transfer.fetch = emscripten_fetch(&attr, req.url.c_str());
  if (!transfer.fetch) {
    return std::unexpected("could not start browser fetch");
  }

  if (transfer.chunk_stopped) {
    return {};
  }
  if (!transfer.error.empty()) {
    return std::unexpected(transfer.error);
  }
  if (transfer.status > 0 && (transfer.status < 200 || transfer.status >= 300)) {
    return std::unexpected(std::format("HTTP status {}", transfer.status));
  }
  return {};
}

}  // namespace pradio::net
