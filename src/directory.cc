// SPDX-License-Identifier: AGPL-3.0-only
// radio-browser.info directory API client with mirror failover.
module;

export module pradio.directory;

import std;
import pradio.core;
import pradio.json;
import pradio.net;

export namespace pradio::directory {

std::vector<std::string> fallback_mirrors();

namespace detail {

inline constexpr const char* kUserAgent =
    "ProgressiveRadio/0.2 (+https://github.com/MaurerAnton/progressive-radio)";

std::string strip_trailing_slashes(std::string_view mirror) {
  while (!mirror.empty() && mirror.back() == '/') {
    mirror.remove_suffix(1);
  }
  return std::string(mirror);
}

std::vector<std::string> mirror_candidates(std::string_view preferred_mirror) {
  std::vector<std::string> out;
  auto add_unique = [&](std::string_view m) {
    const std::string clean = strip_trailing_slashes(m);
    if (clean.empty()) {
      return;
    }
    if (std::ranges::find(out, clean) == out.end()) {
      out.push_back(clean);
    }
  };
  add_unique(preferred_mirror);
  for (const auto& m : fallback_mirrors()) {
    add_unique(m);
  }
  return out;
}

net::HttpRequest make_json_request(std::string url) {
  net::HttpRequest req;
  req.method = "GET";
  req.url = std::move(url);
  req.connect_timeout_ms = 8000;
  req.read_timeout_ms = 12000;
  req.headers.emplace_back("User-Agent", kUserAgent);
  req.headers.emplace_back("Accept", "application/json");
  return req;
}

template <typename UrlBuilder>
std::expected<std::vector<Station>, std::string> fetch_json_with_failover(
    std::string_view preferred_mirror,
    UrlBuilder&& build_url,
    std::stop_token stop) {
  const auto mirrors = mirror_candidates(preferred_mirror);
  if (mirrors.empty()) {
    return std::unexpected("no directory mirrors configured");
  }
  std::vector<std::string> attempt_errors;
  attempt_errors.reserve(mirrors.size());

  for (const auto& mirror : mirrors) {
    if (stop.stop_requested()) {
      return std::unexpected("cancelled");
    }
    const std::string url = build_url(mirror);
    const net::HttpRequest req = make_json_request(url);
    net::HttpResponse resp = net::request(req, stop);
    if (stop.stop_requested() || resp.cancelled) {
      return std::unexpected("cancelled");
    }
    if (!resp.error.empty()) {
      attempt_errors.push_back(std::format("{}: {}", mirror, resp.error));
      continue;
    }
    if (resp.status < 200 || resp.status >= 300) {
      attempt_errors.push_back(std::format("{}: HTTP {}", mirror, resp.status));
      continue;
    }
    auto parsed = json::parse_radio_browser_stations(resp.body);
    if (parsed) {
      return parsed;
    }
    attempt_errors.push_back(std::format("{}: {}", mirror, parsed.error()));
  }
  std::string summary = std::format("directory failover failed across {} mirror(s)", mirrors.size());
  if (!attempt_errors.empty()) {
    summary += ": ";
    for (std::size_t i = 0; i < attempt_errors.size(); ++i) {
      if (i > 0) {
        summary += " | ";
      }
      summary += attempt_errors[i];
    }
  }
  return std::unexpected(std::move(summary));
}

}  // namespace detail
using namespace detail;

struct SearchFilter {
  std::string query;
  std::string country;
  std::string language;
  std::string tag;
  std::string order = "votes";
  std::int32_t limit = 40;
  std::int32_t offset = 0;
};

std::vector<std::string> fallback_mirrors() {
  return {
      "https://all.api.radio-browser.info",
      "https://de1.api.radio-browser.info",
      "https://de2.api.radio-browser.info",
      "https://fi1.api.radio-browser.info",
  };
}

std::string build_search_url(std::string_view base_mirror, const SearchFilter& filter) {
  const std::string base = strip_trailing_slashes(base_mirror);
  std::string url = base + "/json/stations/search?hidebroken=true";
  if (!filter.query.empty()) {
    url += "&name=" + net::url_encode(filter.query);
  }
  if (!filter.country.empty()) {
    url += "&country=" + net::url_encode(filter.country);
  }
  if (!filter.language.empty()) {
    url += "&language=" + net::url_encode(filter.language);
  }
  if (!filter.tag.empty()) {
    url += "&tag=" + net::url_encode(filter.tag);
  }
  if (!filter.order.empty()) {
    url += "&order=" + net::url_encode(filter.order);
  }
  const std::int32_t limit = std::clamp<std::int32_t>(filter.limit, 1, 500);
  const std::int32_t offset = std::max<std::int32_t>(0, filter.offset);
  url += std::format("&limit={}&offset={}&reverse=true", limit, offset);
  return url;
}

std::string build_top_voted_url(std::string_view base_mirror, std::int32_t limit) {
  const std::string base = strip_trailing_slashes(base_mirror);
  const std::int32_t clamped = std::clamp<std::int32_t>(limit, 1, 500);
  return std::format("{}/json/stations/topvote/{}?hidebroken=true", base, clamped);
}

std::string build_top_clicked_url(std::string_view base_mirror, std::int32_t limit) {
  const std::string base = strip_trailing_slashes(base_mirror);
  const std::int32_t clamped = std::clamp<std::int32_t>(limit, 1, 500);
  return std::format("{}/json/stations/topclick/{}?hidebroken=true", base, clamped);
}

std::expected<std::vector<Station>, std::string> search_stations(const SearchFilter& filter,
                                                                 std::string_view preferred_mirror,
                                                                 std::stop_token stop) {
  return fetch_json_with_failover(
      preferred_mirror,
      [&](const std::string& mirror) { return build_search_url(mirror, filter); },
      stop);
}

std::expected<std::vector<Station>, std::string> fetch_top_voted(std::int32_t limit,
                                                                  std::string_view preferred_mirror,
                                                                  std::stop_token stop) {
  return fetch_json_with_failover(
      preferred_mirror,
      [limit](const std::string& mirror) { return build_top_voted_url(mirror, limit); },
      stop);
}

std::expected<std::vector<Station>, std::string> fetch_top_clicked(std::int32_t limit,
                                                                    std::string_view preferred_mirror,
                                                                    std::stop_token stop) {
  return fetch_json_with_failover(
      preferred_mirror,
      [limit](const std::string& mirror) { return build_top_clicked_url(mirror, limit); },
      stop);
}

void report_click(std::string_view station_uuid, std::string_view preferred_mirror) {
  if (station_uuid.empty()) {
    return;
  }
  std::string uuid(station_uuid);
  std::string preferred(preferred_mirror);
  std::thread([uuid = std::move(uuid), preferred = std::move(preferred)]() {
    const auto mirrors = mirror_candidates(preferred);
    for (const auto& mirror : mirrors) {
      net::HttpRequest req;
      req.method = "GET";
      req.url = std::format("{}/json/url/{}", mirror, net::url_encode(uuid));
      req.connect_timeout_ms = 3000;
      req.read_timeout_ms = 3000;
      req.headers.emplace_back("User-Agent", kUserAgent);
      const net::HttpResponse resp = net::request(req, std::stop_token{});
      if (resp.error.empty() && resp.status >= 200 && resp.status < 300) {
        return;
      }
    }
  }).detach();
}

}  // namespace pradio::directory
