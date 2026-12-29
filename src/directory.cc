// SPDX-License-Identifier: AGPL-3.0-only
// radio-browser.info directory API client with mirror failover, faceted
// metadata (countries/languages/tags), and full-catalog pagination.
module;

export module pradio.directory;

import std;
import pradio.config;
import pradio.core;
import pradio.json;
import pradio.net;

export namespace pradio::directory {

std::vector<std::string> fallback_mirrors();

namespace detail {

inline constexpr const char* kUserAgent =
    "ProgressiveRadio/0.3 (+https://github.com/MaurerAnton/progressive-radio)";

}  // namespace detail

struct SearchFilter {
  std::string query;
  std::string country;
  std::string country_code;
  std::string language;
  std::string tag;
  std::string codec;
  std::int32_t bitrate_min = 0;
  std::int32_t votes_min = 0;
  bool https_only = false;
  std::string order = "votes";
  std::int32_t limit = 40;
  std::int32_t offset = 0;
  bool reverse = true;
};

using BatchProgressFn = void (*)(std::int32_t fetched_so_far, void* user);

namespace detail {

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
  req.connect_timeout_ms = 10000;
  req.read_timeout_ms = 25000;
  req.headers.emplace_back("User-Agent", kUserAgent);
  req.headers.emplace_back("Accept", "application/json");
  return req;
}

std::string summarize_failures(const std::vector<std::string>& attempt_errors) {
  std::string summary = std::format("directory failover failed across {} mirror(s)",
                                    attempt_errors.size());
  if (!attempt_errors.empty()) {
    summary += ": ";
    for (std::size_t i = 0; i < attempt_errors.size(); ++i) {
      if (i > 0) {
        summary += " | ";
      }
      summary += attempt_errors[i];
    }
  }
  return summary;
}

std::expected<std::string, std::string> fetch_json_body(std::string_view mirror,
                                                        const std::string& url,
                                                        std::stop_token stop) {
  if (stop.stop_requested()) {
    return std::unexpected("cancelled");
  }
  const net::HttpRequest req = make_json_request(url);
  net::HttpResponse resp = net::request(req, stop);
  if (stop.stop_requested() || resp.cancelled) {
    return std::unexpected("cancelled");
  }
  if (!resp.error.empty()) {
    return std::unexpected(std::format("{}: {}", mirror, resp.error));
  }
  if (resp.status < 200 || resp.status >= 300) {
    return std::unexpected(std::format("{}: HTTP {}", mirror, resp.status));
  }
  return resp.body;
}

template <typename UrlBuilder, typename Parser>
auto fetch_parsed_with_failover(std::string_view preferred_mirror,
                                UrlBuilder&& build_url,
                                Parser&& parse,
                                std::stop_token stop)
    -> std::expected<std::remove_cvref_t<decltype(parse(std::declval<std::string_view>()).value())>,
                     std::string> {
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
    auto body = fetch_json_body(mirror, url, stop);
    if (!body) {
      if (*body == "cancelled" || stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      attempt_errors.push_back(body.error());
      continue;
    }
    auto parsed = parse(*body);
    if (parsed) {
      return parsed;
    }
    attempt_errors.push_back(std::format("{}: {}", mirror, parsed.error()));
  }
  return std::unexpected(summarize_failures(attempt_errors));
}

[[nodiscard]] std::string ascii_lower(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  for (const unsigned char c : input) {
    out.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c));
  }
  return out;
}

[[nodiscard]] std::string trim_copy(std::string_view sv) {
  while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
    sv.remove_suffix(1);
  }
  return std::string(sv);
}

[[nodiscard]] std::vector<std::string> split_csv_lower(std::string_view text) {
  std::vector<std::string> parts;
  std::string cur;
  auto flush = [&]() {
    const std::string cleaned = ascii_lower(trim_copy(cur));
    if (!cleaned.empty()) {
      parts.push_back(cleaned);
    }
    cur.clear();
  };
  for (const char c : text) {
    if (c == ',') {
      flush();
    } else {
      cur.push_back(c);
    }
  }
  flush();
  return parts;
}

}  // namespace detail
using namespace detail;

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
    url += "&country=" + net::url_encode(filter.country) + "&countryExact=true";
  }
  if (!filter.country_code.empty()) {
    url += "&countrycode=" + net::url_encode(filter.country_code) + "&countrycodeExact=true";
  }
  if (!filter.language.empty()) {
    url += "&language=" + net::url_encode(filter.language) + "&languageExact=true";
  }
  if (!filter.tag.empty()) {
    url += "&tag=" + net::url_encode(filter.tag) + "&tagExact=true";
  }
  if (!filter.codec.empty()) {
    url += "&codec=" + net::url_encode(filter.codec);
  }
  if (filter.bitrate_min > 0) {
    url += std::format("&bitrateMin={}", filter.bitrate_min);
  }
  if (filter.votes_min > 0) {
    url += std::format("&votesMin={}", filter.votes_min);
  }
  if (filter.https_only) {
    url += "&is_https=true";
  }
  if (!filter.order.empty()) {
    url += "&order=" + net::url_encode(filter.order);
  }
  const std::int32_t limit = std::clamp<std::int32_t>(filter.limit, 1, 1000);
  const std::int32_t offset = std::max<std::int32_t>(0, filter.offset);
  url += std::format("&limit={}&offset={}&reverse={}", limit, offset,
                     filter.reverse ? "true" : "false");
  return url;
}

std::string build_top_voted_url(std::string_view base_mirror, std::int32_t limit) {
  const std::string base = strip_trailing_slashes(base_mirror);
  const std::int32_t clamped = std::clamp<std::int32_t>(limit, 1, 1000);
  return std::format("{}/json/stations/topvote/{}?hidebroken=true", base, clamped);
}

std::string build_top_clicked_url(std::string_view base_mirror, std::int32_t limit) {
  const std::string base = strip_trailing_slashes(base_mirror);
  const std::int32_t clamped = std::clamp<std::int32_t>(limit, 1, 1000);
  return std::format("{}/json/stations/topclick/{}?hidebroken=true", base, clamped);
}

std::string build_countries_url(std::string_view base_mirror) {
  return strip_trailing_slashes(base_mirror) + "/json/countries?hidebroken=true";
}

std::string build_languages_url(std::string_view base_mirror) {
  return strip_trailing_slashes(base_mirror) + "/json/languages?hidebroken=true";
}

std::string build_tags_url(std::string_view base_mirror) {
  return strip_trailing_slashes(base_mirror) + "/json/tags?hidebroken=true";
}

std::expected<std::vector<Station>, std::string> search_stations(const SearchFilter& filter,
                                                                 std::string_view preferred_mirror,
                                                                 std::stop_token stop) {
  return fetch_parsed_with_failover(
      preferred_mirror,
      [&](const std::string& mirror) { return build_search_url(mirror, filter); },
      [](std::string_view body) {
        return json::parse_radio_browser_stations(body);
      },
      stop);
}

std::expected<std::vector<Station>, std::string> search_stations_batch(
    const SearchFilter& filter,
    std::string_view preferred_mirror,
    std::stop_token stop,
    BatchProgressFn on_progress,
    void* user) {
  const auto mirrors = mirror_candidates(preferred_mirror);
  if (mirrors.empty()) {
    return std::unexpected("no directory mirrors configured");
  }

  constexpr std::int32_t kPageSize = 1000;
  const std::int64_t want =
      filter.limit <= 0 ? (std::int64_t{1} << 30) : static_cast<std::int64_t>(filter.limit);
  std::int32_t offset = std::max<std::int32_t>(0, filter.offset);

  std::vector<Station> out;
  if (want > 0 && want <= kPageSize) {
    out.reserve(static_cast<std::size_t>(want));
  }
  std::unordered_set<std::string> seen;
  std::size_t mirror_idx = 0;

  while (static_cast<std::int64_t>(out.size()) < want) {
    if (stop.stop_requested()) {
      return std::unexpected("cancelled");
    }
    const std::int32_t remaining = static_cast<std::int32_t>(
        std::min<std::int64_t>(kPageSize, want - static_cast<std::int64_t>(out.size())));
    SearchFilter page = filter;
    page.limit = remaining;
    page.offset = offset;

    std::vector<std::string> page_errors;
    bool page_ok = false;
    std::size_t raw_entries = 0;

    for (std::size_t attempt = 0; attempt < mirrors.size(); ++attempt) {
      if (stop.stop_requested()) {
        return std::unexpected("cancelled");
      }
      const std::size_t candidate = (mirror_idx + attempt) % mirrors.size();
      const std::string& mirror = mirrors[candidate];
      auto body = fetch_json_body(mirror, build_search_url(mirror, page), stop);
      if (!body) {
        if (*body == "cancelled" || stop.stop_requested()) {
          return std::unexpected("cancelled");
        }
        page_errors.push_back(body.error());
        continue;
      }
      auto parsed = json::parse_radio_browser_stations(*body, &raw_entries);
      if (!parsed) {
        page_errors.push_back(std::format("{}: {}", mirror, parsed.error()));
        continue;
      }
      mirror_idx = candidate;
      page_ok = true;
      for (auto& st : *parsed) {
        if (seen.insert(st.id).second) {
          out.push_back(std::move(st));
        }
      }
      if (on_progress != nullptr) {
        on_progress(static_cast<std::int32_t>(out.size()), user);
      }
      break;
    }

    if (!page_ok) {
      return std::unexpected(summarize_failures(page_errors));
    }
    if (raw_entries == 0 || raw_entries < static_cast<std::size_t>(page.limit)) {
      break;
    }
    offset += static_cast<std::int32_t>(raw_entries);
  }
  return out;
}

std::expected<std::vector<Station>, std::string> fetch_all_stations(
    std::string_view preferred_mirror,
    std::stop_token stop,
    BatchProgressFn on_progress,
    void* user) {
  SearchFilter f;
  f.order = "name";
  f.reverse = false;
  f.limit = 0;
  f.offset = 0;
  return search_stations_batch(f, preferred_mirror, stop, on_progress, user);
}

std::expected<std::vector<Station>, std::string> fetch_top_voted(std::int32_t limit,
                                                                  std::string_view preferred_mirror,
                                                                  std::stop_token stop) {
  return fetch_parsed_with_failover(
      preferred_mirror,
      [limit](const std::string& mirror) { return build_top_voted_url(mirror, limit); },
      [](std::string_view body) {
        return json::parse_radio_browser_stations(body);
      },
      stop);
}

std::expected<std::vector<Station>, std::string> fetch_top_clicked(std::int32_t limit,
                                                                    std::string_view preferred_mirror,
                                                                    std::stop_token stop) {
  return fetch_parsed_with_failover(
      preferred_mirror,
      [limit](const std::string& mirror) { return build_top_clicked_url(mirror, limit); },
      [](std::string_view body) {
        return json::parse_radio_browser_stations(body);
      },
      stop);
}

std::expected<std::vector<DirectoryCountry>, std::string> fetch_countries(
    std::string_view preferred_mirror, std::stop_token stop) {
  return fetch_parsed_with_failover(
      preferred_mirror,
      [](const std::string& mirror) { return build_countries_url(mirror); },
      [](std::string_view body) {
        return json::parse_radio_browser_countries(body);
      },
      stop);
}

std::expected<std::vector<DirectoryFacet>, std::string> fetch_languages(
    std::string_view preferred_mirror, std::stop_token stop) {
  return fetch_parsed_with_failover(
      preferred_mirror,
      [](const std::string& mirror) { return build_languages_url(mirror); },
      [](std::string_view body) {
        return json::parse_radio_browser_facets(body);
      },
      stop);
}

std::expected<std::vector<DirectoryFacet>, std::string> fetch_tags(
    std::string_view preferred_mirror, std::stop_token stop) {
  return fetch_parsed_with_failover(
      preferred_mirror,
      [](const std::string& mirror) { return build_tags_url(mirror); },
      [](std::string_view body) {
        return json::parse_radio_browser_facets(body);
      },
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

std::filesystem::path default_catalog_cache_path() {
  return config::app_cache_dir() / "radio_browser_catalog.json";
}

std::optional<std::vector<Station>> load_cached_catalog(const std::filesystem::path& path) {
  auto text = config::read_file_text(path);
  if (!text || text->empty()) {
    return std::nullopt;
  }
  auto parsed = json::parse_catalog(*text);
  if (!parsed || parsed->empty()) {
    return std::nullopt;
  }
  return std::move(*parsed);
}

std::expected<std::int64_t, std::string> save_cached_catalog(
    const std::vector<Station>& stations, const std::filesystem::path& path) {
  const std::int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::system_clock::now().time_since_epoch())
                                  .count();
  const std::string payload = json::serialize_catalog(stations, now_ms);
  auto wrote = config::write_file_atomic(path, payload);
  if (!wrote) {
    return std::unexpected(wrote.error());
  }
  return now_ms;
}

bool catalog_cache_is_stale(const std::filesystem::path& path, std::int32_t max_age_hours) {
  std::error_code ec;
  const auto lwt = std::filesystem::last_write_time(path, ec);
  if (ec) {
    return true;
  }
  const auto now = std::filesystem::file_time_type::clock::now();
  if (lwt >= now) {
    return false;
  }
  const auto age_hours = std::chrono::duration_cast<std::chrono::hours>(now - lwt).count();
  return age_hours >= static_cast<std::int64_t>(std::max<std::int32_t>(1, max_age_hours));
}

std::vector<Station> filter_catalog_local(const std::vector<Station>& catalog,
                                          const SearchFilter& filter) {
  const std::string query_lower = ascii_lower(trim_copy(filter.query));
  std::vector<std::string> query_tokens;
  if (!query_lower.empty()) {
    std::string token;
    for (const char c : query_lower) {
      if (c == ' ' || c == '\t') {
        if (!token.empty()) {
          query_tokens.push_back(std::move(token));
          token.clear();
        }
      } else {
        token.push_back(c);
      }
    }
    if (!token.empty()) {
      query_tokens.push_back(std::move(token));
    }
  }
  const std::string country_lower = ascii_lower(trim_copy(filter.country));
  const std::string cc_lower = ascii_lower(trim_copy(filter.country_code));
  const std::string lang_lower = ascii_lower(trim_copy(filter.language));
  const std::vector<std::string> required_tags = split_csv_lower(filter.tag);
  const std::string codec_lower = ascii_lower(trim_copy(filter.codec));

  auto ascii_icompare = [](std::string_view a, std::string_view b) noexcept -> int {
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
      unsigned char ca = static_cast<unsigned char>(a[i]);
      unsigned char cb = static_cast<unsigned char>(b[i]);
      if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
      if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
      if (ca != cb) return (ca < cb) ? -1 : 1;
    }
    if (a.size() != b.size()) return (a.size() < b.size()) ? -1 : 1;
    return 0;
  };
  auto ascii_iequals = [&](std::string_view a, std::string_view b_lower) noexcept -> bool {
    if (a.size() != b_lower.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
      unsigned char ca = static_cast<unsigned char>(a[i]);
      if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
      if (ca != static_cast<unsigned char>(b_lower[i])) return false;
    }
    return true;
  };
  auto ascii_icontains = [](std::string_view haystack, std::string_view needle_lower) noexcept -> bool {
    if (needle_lower.empty()) return true;
    if (haystack.size() < needle_lower.size()) return false;
    const std::size_t last = haystack.size() - needle_lower.size();
    for (std::size_t i = 0; i <= last; ++i) {
      bool ok = true;
      for (std::size_t j = 0; j < needle_lower.size(); ++j) {
        unsigned char c = static_cast<unsigned char>(haystack[i + j]);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if (c != static_cast<unsigned char>(needle_lower[j])) {
          ok = false;
          break;
        }
      }
      if (ok) return true;
    }
    return false;
  };

  std::vector<std::size_t> matched_idx;
  matched_idx.reserve(std::min<std::size_t>(catalog.size(), 4096u));
  for (std::size_t idx = 0; idx < catalog.size(); ++idx) {
    const Station& st = catalog[idx];
    if (!cc_lower.empty()) {
      if (!ascii_iequals(st.country_code, cc_lower)) {
        continue;
      }
    } else if (!country_lower.empty()) {
      if (!ascii_iequals(st.country, country_lower)) {
        continue;
      }
    }
    if (!lang_lower.empty()) {
      const auto langs = split_csv_lower(st.language);
      if (std::ranges::find(langs, lang_lower) == langs.end()) {
        continue;
      }
    }
    if (!required_tags.empty()) {
      bool all_tags = true;
      for (const auto& req_tag : required_tags) {
        bool has_tag = false;
        for (const auto& t : st.tags) {
          if (ascii_iequals(t, req_tag)) {
            has_tag = true;
            break;
          }
        }
        if (!has_tag) {
          all_tags = false;
          break;
        }
      }
      if (!all_tags) {
        continue;
      }
    }
    if (!codec_lower.empty()) {
      if (!ascii_iequals(st.codec, codec_lower)) {
        continue;
      }
    }
    if (filter.bitrate_min > 0 && st.bitrate < filter.bitrate_min) {
      continue;
    }
    if (filter.votes_min > 0 && st.votes < filter.votes_min) {
      continue;
    }
    if (filter.https_only) {
      if (st.stream_url.size() < 8 || !ascii_iequals(std::string_view(st.stream_url).substr(0, 8), "https://")) {
        continue;
      }
    }
    if (!query_tokens.empty()) {
      bool all_found = true;
      for (const auto& tok : query_tokens) {
        bool tag_match = false;
        for (const auto& tag : st.tags) {
          if (ascii_icontains(tag, tok)) {
            tag_match = true;
            break;
          }
        }
        if (!ascii_icontains(st.name, tok) &&
            !ascii_icontains(st.country, tok) &&
            !ascii_icontains(st.language, tok) &&
            !ascii_icontains(st.codec, tok) && !tag_match) {
          all_found = false;
          break;
        }
      }
      if (!all_found) {
        continue;
      }
    }
    matched_idx.push_back(idx);
  }

  const std::size_t off = static_cast<std::size_t>(std::max<std::int32_t>(0, filter.offset));
  const std::size_t lim = static_cast<std::size_t>(std::clamp<std::int32_t>(filter.limit, 1, 1000));
  if (off >= matched_idx.size()) {
    return {};
  }
  const std::size_t end = std::min(matched_idx.size(), off + lim);

  auto sort_top = [&](auto&& cmp_station) {
    auto cmp_idx = [&](std::size_t ia, std::size_t ib) {
      return cmp_station(catalog[ia], catalog[ib]);
    };
    if (end < matched_idx.size()) {
      std::partial_sort(matched_idx.begin(),
                        matched_idx.begin() + static_cast<std::ptrdiff_t>(end),
                        matched_idx.end(),
                        cmp_idx);
    } else {
      std::sort(matched_idx.begin(), matched_idx.end(), cmp_idx);
    }
  };

  const std::string order_lower = ascii_lower(trim_copy(filter.order));
  if (order_lower == "name") {
    sort_top([&, reverse = filter.reverse](const Station& a, const Station& b) {
      const int cmp = ascii_icompare(a.name, b.name);
      return reverse ? cmp > 0 : cmp < 0;
    });
  } else if (order_lower == "bitrate") {
    sort_top([&, reverse = filter.reverse](const Station& a, const Station& b) {
      if (a.bitrate != b.bitrate) {
        return reverse ? a.bitrate > b.bitrate : a.bitrate < b.bitrate;
      }
      if (a.votes != b.votes) {
        return a.votes > b.votes;
      }
      return ascii_icompare(a.name, b.name) < 0;
    });
  } else if (order_lower == "clickcount") {
    sort_top([&, reverse = filter.reverse](const Station& a, const Station& b) {
      if (a.click_count != b.click_count) {
        return reverse ? a.click_count > b.click_count : a.click_count < b.click_count;
      }
      if (a.votes != b.votes) {
        return a.votes > b.votes;
      }
      return ascii_icompare(a.name, b.name) < 0;
    });
  } else if (order_lower == "country") {
    sort_top([&, reverse = filter.reverse](const Station& a, const Station& b) {
      const int cmp = ascii_icompare(a.country, b.country);
      if (cmp != 0) return reverse ? cmp > 0 : cmp < 0;
      if (a.votes != b.votes) return a.votes > b.votes;
      return ascii_icompare(a.name, b.name) < 0;
    });
  } else if (order_lower == "language") {
    sort_top([&, reverse = filter.reverse](const Station& a, const Station& b) {
      const int cmp = ascii_icompare(a.language, b.language);
      if (cmp != 0) return reverse ? cmp > 0 : cmp < 0;
      if (a.votes != b.votes) return a.votes > b.votes;
      return ascii_icompare(a.name, b.name) < 0;
    });
  } else if (order_lower == "codec") {
    sort_top([&, reverse = filter.reverse](const Station& a, const Station& b) {
      const int cmp = ascii_icompare(a.codec, b.codec);
      if (cmp != 0) return reverse ? cmp > 0 : cmp < 0;
      if (a.bitrate != b.bitrate) return a.bitrate > b.bitrate;
      return ascii_icompare(a.name, b.name) < 0;
    });
  } else if (order_lower == "random") {
    // Deterministic pseudo-random order so paging over the local catalog is
    // stable while still giving a varied discovery feed.
    sort_top([&](const Station& a, const Station& b) {
      auto hash_of = [](std::string_view id, std::string_view name) noexcept {
        std::uint64_t h = 14695981039346656037ULL;
        for (const unsigned char c : id) {
          h ^= c;
          h *= 1099511628211ULL;
        }
        for (const unsigned char c : name) {
          h ^= c;
          h *= 1099511628211ULL;
        }
        return h;
      };
      const std::uint64_t ha = hash_of(a.id, a.name);
      const std::uint64_t hb = hash_of(b.id, b.name);
      if (ha != hb) return ha < hb;
      return ascii_icompare(a.name, b.name) < 0;
    });
  } else {
    sort_top([&, reverse = filter.reverse](const Station& a, const Station& b) {
      if (a.votes != b.votes) {
        return reverse ? a.votes > b.votes : a.votes < b.votes;
      }
      return ascii_icompare(a.name, b.name) < 0;
    });
  }

  std::vector<Station> slice;
  slice.reserve(end - off);
  for (std::size_t i = off; i < end; ++i) {
    slice.push_back(catalog[matched_idx[i]]);
  }
  return slice;
}

}  // namespace pradio::directory
