// SPDX-License-Identifier: AGPL-3.0-only
// pradio.playlist: M3U/M3U8/PLS parsing & export, URL resolution, HLS parsing,
// and MPEG-TS audio elementary stream demuxing.
export module pradio.playlist;

import std;
import pradio.core;

export namespace pradio::playlist {

struct PlaylistEntry {
  std::string title;
  std::string url;
  std::int32_t duration_sec = -1;
  std::string group;
  std::string logo_url;

  friend bool operator==(const PlaylistEntry&, const PlaylistEntry&) = default;
};

struct HlsVariant {
  std::string uri;
  std::int64_t bandwidth = 0;
  std::string codecs;

  friend bool operator==(const HlsVariant&, const HlsVariant&) = default;
};

struct HlsSegment {
  std::string uri;
  double duration_sec = 0.0;
  std::uint64_t sequence = 0;

  friend bool operator==(const HlsSegment&, const HlsSegment&) = default;
};

struct HlsPlaylist {
  bool is_master = false;
  std::uint64_t media_sequence = 0;
  double target_duration = 6.0;
  bool end_list = false;
  std::vector<HlsVariant> variants;
  std::vector<HlsSegment> segments;

  friend bool operator==(const HlsPlaylist&, const HlsPlaylist&) = default;
};

std::vector<PlaylistEntry> parse_m3u(std::string_view text);
std::string export_m3u(const std::vector<Station>& stations, std::string_view folder_name = {});
std::vector<PlaylistEntry> parse_pls(std::string_view text);
std::string resolve_url(std::string_view base_url, std::string_view ref);
HlsPlaylist parse_hls(std::string_view text, std::string_view base_url = {});

class MpegTsAudioDemuxer {
 public:
  MpegTsAudioDemuxer();

  void reset();
  std::vector<std::uint8_t> push(std::span<const std::uint8_t> ts_bytes);
  [[nodiscard]] AudioCodec detected_codec() const noexcept;

 private:
  std::vector<std::uint8_t> carry_;
  std::optional<std::uint16_t> pmt_pid_;
  std::optional<std::uint16_t> audio_pid_;
  AudioCodec detected_codec_ = AudioCodec::unknown;
  std::vector<std::uint8_t> pes_assembly_;
  std::size_t pes_expected_len_ = 0;
  bool in_pes_ = false;
};

}  // namespace pradio::playlist

namespace pradio::playlist {

namespace {

[[nodiscard]] inline std::string_view trim_sv(std::string_view sv) noexcept {
  std::size_t start = 0;
  while (start < sv.size()) {
    const char c = sv[start];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') {
      ++start;
    } else {
      break;
    }
  }
  std::size_t end = sv.size();
  while (end > start) {
    const char c = sv[end - 1];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') {
      --end;
    } else {
      break;
    }
  }
  return sv.substr(start, end - start);
}

[[nodiscard]] inline std::string unquote(std::string_view sv) {
  const std::string t = trim(sv);
  if (t.size() >= 2 && ((t.front() == '"' && t.back() == '"') ||
                        (t.front() == '\'' && t.back() == '\''))) {
    return t.substr(1, t.size() - 2);
  }
  return t;
}

[[nodiscard]] inline std::string_view strip_utf8_bom(std::string_view text) noexcept {
  if (text.size() >= 3 &&
      static_cast<unsigned char>(text[0]) == 0xEF &&
      static_cast<unsigned char>(text[1]) == 0xBB &&
      static_cast<unsigned char>(text[2]) == 0xBF) {
    text.remove_prefix(3);
  }
  return text;
}

[[nodiscard]] inline std::vector<std::string_view> split_lines(std::string_view text) {
  text = strip_utf8_bom(text);
  std::vector<std::string_view> lines;
  std::size_t start = 0;
  while (start < text.size()) {
    const std::size_t nl = text.find('\n', start);
    std::string_view line = nl == std::string_view::npos ? text.substr(start)
                                                         : text.substr(start, nl - start);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    lines.push_back(line);
    if (nl == std::string_view::npos) break;
    start = nl + 1;
  }
  return lines;
}

[[nodiscard]] std::string escape_m3u_attr(std::string_view value) {
  std::string out;
  out.reserve(value.size());
  for (const char c : value) {
    if (c == '\r' || c == '\n') continue;
    if (c == '"') {
      out += '\\';
    }
    out += c;
  }
  return out;
}

[[nodiscard]] std::optional<std::string> find_extinf_attr(std::string_view prefix, std::string_view attr_name) {
  std::size_t pos = 0;
  while (pos < prefix.size()) {
    const std::size_t eq = prefix.find('=', pos);
    if (eq == std::string_view::npos) break;

    // Extract key immediately preceding '='.
    std::size_t key_end = eq;
    while (key_end > pos && (prefix[key_end - 1] == ' ' || prefix[key_end - 1] == '\t')) {
      --key_end;
    }
    std::size_t key_start = key_end;
    while (key_start > pos && prefix[key_start - 1] != ' ' && prefix[key_start - 1] != '\t' &&
           prefix[key_start - 1] != ',') {
      --key_start;
    }
    const std::string_view key = prefix.substr(key_start, key_end - key_start);

    std::size_t val_start = eq + 1;
    while (val_start < prefix.size() && (prefix[val_start] == ' ' || prefix[val_start] == '\t')) {
      ++val_start;
    }
    if (val_start >= prefix.size()) break;

    std::string_view value;
    std::size_t next_pos = val_start;
    if (prefix[val_start] == '"') {
      ++val_start;
      next_pos = val_start;
      std::string collected;
      bool escaped = false;
      while (next_pos < prefix.size()) {
        const char c = prefix[next_pos];
        if (escaped) {
          collected.push_back(c);
          escaped = false;
        } else if (c == '\\') {
          escaped = true;
        } else if (c == '"') {
          ++next_pos;
          break;
        } else {
          collected.push_back(c);
        }
        ++next_pos;
      }
      if (key == attr_name) {
        return collected;
      }
    } else {
      const std::size_t comma = prefix.find(',', val_start);
      const std::size_t end = comma == std::string_view::npos ? prefix.size() : comma;
      value = prefix.substr(val_start, end - val_start);
      next_pos = end;
      if (key == attr_name) {
        return std::string(value);
      }
    }
    pos = next_pos > pos ? next_pos : pos + 1;
  }
  return std::nullopt;
}

[[nodiscard]] inline std::size_t find_unquoted_comma(std::string_view sv) noexcept {
  bool in_quotes = false;
  bool escaped = false;
  for (std::size_t i = 0; i < sv.size(); ++i) {
    const char c = sv[i];
    if (in_quotes) {
      if (escaped) {
        escaped = false;
      } else if (c == '\\') {
        escaped = true;
      } else if (c == '"') {
        in_quotes = false;
      }
    } else if (c == '"') {
      in_quotes = true;
    } else if (c == ',') {
      return i;
    }
  }
  return std::string_view::npos;
}

}  // namespace

std::vector<PlaylistEntry> parse_m3u(std::string_view text) {
  std::vector<PlaylistEntry> entries;
  std::optional<PlaylistEntry> pending;

  for (const std::string_view raw_line : split_lines(text)) {
    const std::string_view line = trim_sv(raw_line);
    if (line.empty()) continue;

    if (line.starts_with("#EXTINF:")) {
      PlaylistEntry meta;
      const std::string_view body = line.substr(8);
      const std::size_t comma = find_unquoted_comma(body);
      const std::string_view duration_and_attrs = comma == std::string_view::npos ? body : body.substr(0, comma);
      const std::string_view title = comma == std::string_view::npos ? std::string_view{} : body.substr(comma + 1);

      // Duration is the first token up to whitespace or comma.
      std::size_t dur_end = 0;
      while (dur_end < duration_and_attrs.size() &&
             duration_and_attrs[dur_end] != ' ' &&
             duration_and_attrs[dur_end] != '\t') {
        ++dur_end;
      }
      const std::string_view dur_text = trim_sv(duration_and_attrs.substr(0, dur_end));
      if (!dur_text.empty()) {
        try {
          const double parsed_dur = std::stod(std::string(dur_text));
          meta.duration_sec = static_cast<std::int32_t>(std::llround(parsed_dur));
        } catch (...) {
          meta.duration_sec = -1;
        }
      }

      const std::string_view attrs = duration_and_attrs.substr(dur_end);
      if (auto logo = find_extinf_attr(attrs, "tvg-logo")) {
        meta.logo_url = *logo;
      } else if (auto logo2 = find_extinf_attr(attrs, "logo")) {
        meta.logo_url = *logo2;
      }
      if (auto grp = find_extinf_attr(attrs, "group-title")) {
        meta.group = *grp;
      }
      meta.title = std::string(trim_sv(title));
      pending = std::move(meta);
      continue;
    }

    if (line.starts_with("#")) {
      continue;
    }

    PlaylistEntry entry;
    if (pending) {
      entry = std::move(*pending);
      pending.reset();
    } else {
      entry.title = std::string(line);
    }
    entry.url = std::string(line);
    entries.push_back(std::move(entry));
  }

  return entries;
}

std::string export_m3u(const std::vector<Station>& stations, std::string_view folder_name) {
  std::string out = "#EXTM3U\n";
  const std::string folder = trim(folder_name);
  if (!folder.empty()) {
    out += "#PLAYLIST:";
    out += folder;
    out += '\n';
  }

  for (const auto& st : stations) {
    if (st.stream_url.empty()) continue;
    out += "#EXTINF:-1";
    if (!folder.empty()) {
      out += " group-title=\"";
      out += escape_m3u_attr(folder);
      out += '"';
    }
    if (!st.favicon_url.empty()) {
      out += " tvg-logo=\"";
      out += escape_m3u_attr(st.favicon_url);
      out += '"';
    }
    out += ',';
    const std::string name = st.name.empty() ? st.stream_url : st.name;
    for (const char c : name) {
      out += (c == '\r' || c == '\n') ? ' ' : c;
    }
    out += '\n';
    out += st.stream_url;
    out += '\n';
  }

  return out;
}

std::vector<PlaylistEntry> parse_pls(std::string_view text) {
  struct Row {
    std::int32_t index = 0;
    std::string file;
    std::string title;
    std::int32_t length = -1;
  };

  std::map<std::int32_t, Row> rows;

  for (const std::string_view raw_line : split_lines(text)) {
    const std::string_view line = trim_sv(raw_line);
    if (line.empty() || line.starts_with(';') || line.starts_with('#') || line.starts_with('[')) {
      continue;
    }
    const std::size_t eq = line.find('=');
    if (eq == std::string_view::npos) continue;

    const std::string key = to_lower_ascii(trim_sv(line.substr(0, eq)));
    const std::string value = std::string(trim_sv(line.substr(eq + 1)));

    auto extract_index = [&](std::string_view prefix) -> std::optional<std::int32_t> {
      if (!key.starts_with(prefix) || key.size() <= prefix.size()) return std::nullopt;
      const std::string_view digits = std::string_view(key).substr(prefix.size());
      for (const char c : digits) {
        if (c < '0' || c > '9') return std::nullopt;
      }
      try {
        return static_cast<std::int32_t>(std::stoi(std::string(digits)));
      } catch (...) {
        return std::nullopt;
      }
    };

    if (const auto idx = extract_index("file")) {
      rows[*idx].index = *idx;
      rows[*idx].file = value;
    } else if (const auto idx = extract_index("title")) {
      rows[*idx].index = *idx;
      rows[*idx].title = value;
    } else if (const auto idx = extract_index("length")) {
      rows[*idx].index = *idx;
      try {
        rows[*idx].length = static_cast<std::int32_t>(std::stoi(value));
      } catch (...) {
        rows[*idx].length = -1;
      }
    }
  }

  std::vector<PlaylistEntry> entries;
  for (const auto& [idx, row] : rows) {
    if (row.file.empty()) continue;
    entries.push_back(PlaylistEntry{
        .title = row.title.empty() ? row.file : row.title,
        .url = row.file,
        .duration_sec = row.length,
        .group = {},
        .logo_url = {},
    });
  }
  return entries;
}

std::string resolve_url(std::string_view base_url, std::string_view ref) {
  const std::string ref_str(trim_sv(ref));
  if (ref_str.empty()) {
    return std::string(trim_sv(base_url));
  }

  // Absolute URL with scheme (http://, https://, etc.).
  if (const std::size_t scheme_sep = ref_str.find("://"); scheme_sep != std::string::npos) {
    const bool valid_scheme = scheme_sep > 0 && std::all_of(ref_str.begin(), ref_str.begin() + scheme_sep, [](char c) {
      return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
             (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
    });
    if (valid_scheme) {
      return ref_str;
    }
  }

  // Parse base URL into scheme://authority + path.
  const std::string base_str(trim_sv(base_url));
  const std::size_t scheme_sep = base_str.find("://");
  if (scheme_sep == std::string::npos) {
    return ref_str;
  }

  const std::size_t auth_start = scheme_sep + 3;
  std::size_t auth_end = base_str.find_first_of("/?#", auth_start);
  const std::string scheme = base_str.substr(0, scheme_sep);
  const std::string authority = auth_end == std::string::npos
                                    ? base_str.substr(auth_start)
                                    : base_str.substr(auth_start, auth_end - auth_start);

  // Scheme-relative URL: //host/path
  if (ref_str.starts_with("//")) {
    return scheme + ":" + ref_str;
  }

  // Strip query/fragment from base path for resolution.
  std::string base_path;
  if (auth_end != std::string::npos && base_str[auth_end] == '/') {
    const std::size_t path_end = base_str.find_first_of("?#", auth_end);
    base_path = path_end == std::string::npos
                    ? base_str.substr(auth_end)
                    : base_str.substr(auth_end, path_end - auth_end);
  } else {
    base_path = "/";
  }

  auto normalize_path = [](std::string path) -> std::string {
    std::vector<std::string> segments;
    std::size_t start = 0;
    while (start <= path.size()) {
      const std::size_t slash = path.find('/', start);
      const std::string seg = slash == std::string::npos
                                  ? path.substr(start)
                                  : path.substr(start, slash - start);
      if (seg == "..") {
        if (!segments.empty()) segments.pop_back();
      } else if (!seg.empty() && seg != ".") {
        segments.push_back(seg);
      }
      if (slash == std::string::npos) break;
      start = slash + 1;
    }
    std::string out = "/";
    for (std::size_t i = 0; i < segments.size(); ++i) {
      if (i > 0) out += '/';
      out += segments[i];
    }
    if (!path.empty() && path.back() == '/' && out.size() > 1) {
      out += '/';
    }
    return out;
  };

  // Split ref into path + suffix (query/fragment).
  std::string ref_suffix;
  std::string ref_path = ref_str;
  if (const std::size_t q = ref_str.find_first_of("?#"); q != std::string::npos) {
    ref_path = ref_str.substr(0, q);
    ref_suffix = ref_str.substr(q);
  }

  std::string resolved_path;
  if (ref_path.empty()) {
    resolved_path = base_path;
  } else if (ref_path.starts_with("/")) {
    resolved_path = normalize_path(ref_path);
  } else {
    const std::size_t last_slash = base_path.rfind('/');
    const std::string dir = last_slash == std::string::npos
                                ? "/"
                                : base_path.substr(0, last_slash + 1);
    resolved_path = normalize_path(dir + ref_path);
  }

  return scheme + "://" + authority + resolved_path + ref_suffix;
}

HlsPlaylist parse_hls(std::string_view text, std::string_view base_url) {
  HlsPlaylist out;
  double pending_duration = -1.0;
  std::optional<HlsVariant> pending_variant;
  std::optional<std::string> pending_uri;

  for (const std::string_view raw_line : split_lines(text)) {
    const std::string_view line = trim_sv(raw_line);
    if (line.empty()) continue;

    if (line.starts_with("#EXT-X-STREAM-INF:")) {
      out.is_master = true;
      const std::string_view attrs = line.substr(18);
      HlsVariant variant;
      std::size_t pos = 0;
      while (pos < attrs.size()) {
        const std::size_t eq = attrs.find('=', pos);
        if (eq == std::string_view::npos) break;
        std::string_view key = trim_sv(attrs.substr(pos, eq - pos));
        if (const std::size_t comma = key.rfind(','); comma != std::string_view::npos) {
          key = trim_sv(key.substr(comma + 1));
        }
        std::size_t val_start = eq + 1;
        while (val_start < attrs.size() && (attrs[val_start] == ' ' || attrs[val_start] == '\t')) ++val_start;
        std::string value;
        std::size_t next_pos = val_start;
        if (val_start < attrs.size() && attrs[val_start] == '"') {
          ++val_start;
          const std::size_t close = attrs.find('"', val_start);
          if (close != std::string_view::npos) {
            value = std::string(attrs.substr(val_start, close - val_start));
            next_pos = close + 1;
          } else {
            value = std::string(attrs.substr(val_start));
            next_pos = attrs.size();
          }
          const std::size_t comma = attrs.find(',', next_pos);
          next_pos = comma == std::string_view::npos ? attrs.size() : comma + 1;
        } else {
          const std::size_t comma = attrs.find(',', val_start);
          const std::size_t end = comma == std::string_view::npos ? attrs.size() : comma;
          value = std::string(trim_sv(attrs.substr(val_start, end - val_start)));
          next_pos = comma == std::string_view::npos ? attrs.size() : comma + 1;
        }

        if (key == "BANDWIDTH" || key == "AVERAGE-BANDWIDTH") {
          try {
            const std::int64_t bw = std::stoll(value);
            if (key == "BANDWIDTH" || variant.bandwidth == 0) {
              variant.bandwidth = bw;
            }
          } catch (...) {
          }
        } else if (key == "CODECS") {
          variant.codecs = std::move(value);
        }
        pos = next_pos;
      }
      pending_variant = std::move(variant);
      continue;
    }

    if (line.starts_with("#EXTINF:")) {
      const std::string_view body = line.substr(8);
      const std::size_t comma = body.find(',');
      const std::string_view dur_sv = trim_sv(comma == std::string_view::npos ? body : body.substr(0, comma));
      try {
        pending_duration = std::stod(std::string(dur_sv));
      } catch (...) {
        pending_duration = 0.0;
      }
      continue;
    }

    if (line.starts_with("#EXT-X-MEDIA-SEQUENCE:")) {
      const std::string_view val = trim_sv(line.substr(22));
      try {
        out.media_sequence = std::stoull(std::string(val));
      } catch (...) {
      }
      continue;
    }

    if (line.starts_with("#EXT-X-TARGETDURATION:")) {
      const std::string_view val = trim_sv(line.substr(22));
      try {
        out.target_duration = std::stod(std::string(val));
      } catch (...) {
      }
      continue;
    }

    if (line == "#EXT-X-ENDLIST") {
      out.end_list = true;
      continue;
    }

    if (line.starts_with("#EXT-X-MEDIA:")) {
      out.is_master = true;
      continue;
    }

    if (line.starts_with("#")) {
      continue;
    }

    // URI line.
    const std::string resolved = base_url.empty() ? std::string(line) : resolve_url(base_url, line);
    if (pending_variant) {
      pending_variant->uri = resolved;
      out.variants.push_back(std::move(*pending_variant));
      pending_variant.reset();
    } else if (pending_duration >= 0.0 || out.is_master) {
      HlsSegment seg;
      seg.uri = resolved;
      seg.duration_sec = pending_duration >= 0.0 ? pending_duration : 0.0;
      seg.sequence = out.media_sequence + out.segments.size();
      out.segments.push_back(std::move(seg));
      pending_duration = -1.0;
    } else {
      HlsSegment seg;
      seg.uri = resolved;
      seg.duration_sec = 0.0;
      seg.sequence = out.media_sequence + out.segments.size();
      out.segments.push_back(std::move(seg));
    }
  }

  // Prefer master if variants exist without media segments.
  if (!out.variants.empty()) {
    out.is_master = true;
  }
  return out;
}

MpegTsAudioDemuxer::MpegTsAudioDemuxer() = default;

void MpegTsAudioDemuxer::reset() {
  carry_.clear();
  pmt_pid_.reset();
  audio_pid_.reset();
  detected_codec_ = AudioCodec::unknown;
  pes_assembly_.clear();
  pes_expected_len_ = 0;
  in_pes_ = false;
}

AudioCodec MpegTsAudioDemuxer::detected_codec() const noexcept {
  return detected_codec_;
}

std::vector<std::uint8_t> MpegTsAudioDemuxer::push(std::span<const std::uint8_t> ts_bytes) {
  constexpr std::size_t kPacketSize = 188;
  constexpr std::uint8_t kSyncByte = 0x47;

  std::vector<std::uint8_t> out;
  if (ts_bytes.empty()) return out;

  std::vector<std::uint8_t> data;
  if (!carry_.empty()) {
    data.reserve(carry_.size() + ts_bytes.size());
    data.insert(data.end(), carry_.begin(), carry_.end());
    data.insert(data.end(), ts_bytes.begin(), ts_bytes.end());
    carry_.clear();
  } else {
    data.assign(ts_bytes.begin(), ts_bytes.end());
  }

  std::size_t pos = 0;
  const std::size_t total = data.size();

  auto find_sync = [&](std::size_t from) -> std::size_t {
    for (std::size_t i = from; i + 1 < total; ++i) {
      if (data[i] == kSyncByte) {
        if (i + kPacketSize >= total || data[i + kPacketSize] == kSyncByte) {
          return i;
        }
      }
    }
    return total;
  };

  pos = find_sync(0);

  while (pos + kPacketSize <= total) {
    if (data[pos] != kSyncByte) {
      pos = find_sync(pos + 1);
      if (pos == total || pos + kPacketSize > total) break;
    }

    const std::uint8_t* pkt = data.data() + pos;
    const bool transport_error = (pkt[1] & 0x80u) != 0;
    const bool pusi = (pkt[1] & 0x40u) != 0;
    const std::uint16_t pid = static_cast<std::uint16_t>(((pkt[1] & 0x1Fu) << 8) | pkt[2]);
    const std::uint8_t adapt_ctrl = static_cast<std::uint8_t>((pkt[3] >> 4) & 0x03u);
    const bool has_adaptation = (adapt_ctrl & 0x02u) != 0;
    const bool has_payload = (adapt_ctrl & 0x01u) != 0;

    if (transport_error || adapt_ctrl == 0) {
      pos += kPacketSize;
      continue;
    }

    std::size_t payload_offset = 4;
    if (has_adaptation) {
      const std::uint8_t adapt_len = pkt[4];
      payload_offset = 5 + static_cast<std::size_t>(adapt_len);
    }

    if (!has_payload || payload_offset >= kPacketSize) {
      pos += kPacketSize;
      continue;
    }

    const std::uint8_t* payload = pkt + payload_offset;
    const std::size_t payload_len = kPacketSize - payload_offset;

    if (pid == 0) {
      // PAT parsing.
      if (pusi && payload_len >= 9) {
        const std::size_t off = 1 + static_cast<std::size_t>(payload[0]);  // pointer_field
        if (off + 8 <= payload_len) {
          const std::uint8_t* section = payload + off;
          const std::size_t section_avail = payload_len - off;
          if (section[0] == 0x00 && (section[1] & 0xB0u) == 0xB0u) {
            const std::size_t section_len =
                static_cast<std::size_t>(((section[1] & 0x0Fu) << 8) | section[2]);
            if (section_len >= 9) {
              const std::size_t end = std::min(section_avail, 3u + section_len - 4u);
              std::size_t entry = 8u;
              while (entry + 4u <= end) {
                const std::uint16_t program_num =
                    static_cast<std::uint16_t>((section[entry] << 8) | section[entry + 1]);
                const std::uint16_t program_pid =
                    static_cast<std::uint16_t>(((section[entry + 2] & 0x1Fu) << 8) | section[entry + 3]);
                if (program_num != 0) {
                  pmt_pid_ = program_pid;
                  break;
                }
                entry += 4u;
              }
            }
          }
        }
      }
    } else if (pmt_pid_ && pid == *pmt_pid_) {
      // PMT parsing.
      if (pusi && payload_len >= 12) {
        const std::size_t off = 1 + static_cast<std::size_t>(payload[0]);  // pointer_field
        if (off + 12 <= payload_len) {
          const std::uint8_t* section = payload + off;
          const std::size_t section_avail = payload_len - off;
          if (section[0] == 0x02 && (section[1] & 0xB0u) == 0xB0u) {
            const std::size_t section_len =
                static_cast<std::size_t>(((section[1] & 0x0Fu) << 8) | section[2]);
            if (section_len >= 13) {
              const std::size_t end = std::min(section_avail, 3u + section_len - 4u);
              if (12u <= end) {
                const std::size_t program_info_len =
                    static_cast<std::size_t>(((section[10] & 0x0Fu) << 8) | section[11]);
                std::size_t entry = 12u + program_info_len;
                while (entry + 5u <= end) {
                  const std::uint8_t stream_type = section[entry];
                  const std::uint16_t elem_pid =
                      static_cast<std::uint16_t>(((section[entry + 1] & 0x1Fu) << 8) | section[entry + 2]);
                  const std::size_t es_info_len =
                      static_cast<std::size_t>(((section[entry + 3] & 0x0Fu) << 8) | section[entry + 4]);

                  AudioCodec mapped = AudioCodec::unknown;
                  switch (stream_type) {
                    case 0x0F:  // ISO/IEC 13818-7 ADTS AAC
                    case 0x11:  // ISO/IEC 14496-3 LATM/LOAS AAC
                      mapped = AudioCodec::aac;
                      break;
                    case 0x03:  // ISO/IEC 11172-3 MPEG-1 Audio
                    case 0x04:  // ISO/IEC 13818-3 MPEG-2 Audio
                      mapped = AudioCodec::mp3;
                      break;
                    default:
                      break;
                  }

                  if (mapped != AudioCodec::unknown) {
                    audio_pid_ = elem_pid;
                    detected_codec_ = mapped;
                    break;
                  }
                  entry += 5u + es_info_len;
                }
              }
            }
          }
        }
      }
    } else if (audio_pid_ && pid == *audio_pid_) {
      // PES packet extraction for the active audio elementary stream.
      if (pusi) {
        if (in_pes_ && !pes_assembly_.empty()) {
          out.insert(out.end(), pes_assembly_.begin(), pes_assembly_.end());
          pes_assembly_.clear();
        }
        pes_expected_len_ = 0;
        in_pes_ = true;

        if (payload_len >= 9 && payload[0] == 0x00 && payload[1] == 0x00 && payload[2] == 0x01) {
          const std::size_t pes_packet_len =
              static_cast<std::size_t>((payload[4] << 8) | payload[5]);
          const std::size_t pes_header_data_len = payload[8];
          const std::size_t es_offset = 9 + pes_header_data_len;
          if (es_offset < payload_len) {
            const std::size_t es_len = payload_len - es_offset;
            if (pes_packet_len > 0 && pes_packet_len >= 3 + pes_header_data_len) {
              const std::size_t expected = pes_packet_len - 3 - pes_header_data_len;
              const std::size_t bounded = std::min<std::size_t>(es_len, expected);
              pes_assembly_.assign(payload + es_offset, payload + es_offset + bounded);
              pes_expected_len_ = expected;
              if (pes_assembly_.size() >= pes_expected_len_) {
                out.insert(out.end(), pes_assembly_.begin(), pes_assembly_.end());
                pes_assembly_.clear();
                in_pes_ = false;
              }
            } else {
              // Unbounded PES packet (pes_packet_len == 0): stream ES bytes immediately
              // so the final PES packet of an HLS segment is never stranded.
              out.insert(out.end(), payload + es_offset, payload + payload_len);
            }
          }
        } else {
          pes_assembly_.clear();
          in_pes_ = false;
        }
      } else if (in_pes_) {
        if (pes_expected_len_ > 0) {
          const std::size_t need = pes_expected_len_ - pes_assembly_.size();
          const std::size_t take = std::min<std::size_t>(need, payload_len);
          pes_assembly_.insert(pes_assembly_.end(), payload, payload + take);
          if (pes_assembly_.size() >= pes_expected_len_) {
            out.insert(out.end(), pes_assembly_.begin(), pes_assembly_.end());
            pes_assembly_.clear();
            pes_expected_len_ = 0;
            in_pes_ = false;
          }
        } else {
          out.insert(out.end(), payload, payload + payload_len);
        }
      }
    }

    pos += kPacketSize;
  }

  if (pos < total) {
    carry_.assign(data.begin() + static_cast<std::ptrdiff_t>(pos), data.end());
  }
  return out;
}

}  // namespace pradio::playlist
