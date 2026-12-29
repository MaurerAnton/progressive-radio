// SPDX-License-Identifier: AGPL-3.0-only
// ICY metadata parsing, byte-stream demultiplexing, and codec/playlist sniffing.
module;

export module pradio.stream;

import std;
import pradio.core;

export namespace pradio::stream {

struct IcyMetadata {
  std::string stream_title;
  std::string stream_url;
};

struct Id3Metadata {
  std::string title;
  std::string artist;
  std::string album;
  std::string stream_title;
};

namespace detail {

std::string_view trim_sv(std::string_view sv) noexcept {
  while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' ||
                          sv.front() == '\r' || sv.front() == '\n')) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' ||
                          sv.back() == '\r' || sv.back() == '\n')) {
    sv.remove_suffix(1);
  }
  return sv;
}

bool is_valid_utf8(std::string_view s) noexcept {
  std::size_t i = 0;
  const std::size_t n = s.size();
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
      ++i;
    } else if ((c & 0xE0) == 0xC0) {
      if (i + 1 >= n || (static_cast<unsigned char>(s[i + 1]) & 0xC0) != 0x80) {
        return false;
      }
      const unsigned int cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
      if (cp < 0x80) {
        return false;
      }
      i += 2;
    } else if ((c & 0xF0) == 0xE0) {
      if (i + 2 >= n ||
          (static_cast<unsigned char>(s[i + 1]) & 0xC0) != 0x80 ||
          (static_cast<unsigned char>(s[i + 2]) & 0xC0) != 0x80) {
        return false;
      }
      const unsigned int cp = ((c & 0x0Fu) << 12) |
                              ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
                              (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
      if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) {
        return false;
      }
      i += 3;
    } else if ((c & 0xF8) == 0xF0) {
      if (i + 3 >= n ||
          (static_cast<unsigned char>(s[i + 1]) & 0xC0) != 0x80 ||
          (static_cast<unsigned char>(s[i + 2]) & 0xC0) != 0x80 ||
          (static_cast<unsigned char>(s[i + 3]) & 0xC0) != 0x80) {
        return false;
      }
      const unsigned int cp = ((c & 0x07u) << 18) |
                              ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 12) |
                              ((static_cast<unsigned char>(s[i + 2]) & 0x3Fu) << 6) |
                              (static_cast<unsigned char>(s[i + 3]) & 0x3Fu);
      if (cp < 0x10000 || cp > 0x10FFFF) {
        return false;
      }
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

std::string sanitize_to_utf8(std::string_view raw) {
  while (!raw.empty() && (raw.front() == '\0' || raw.front() == ' ' ||
                          raw.front() == '\t' || raw.front() == '\r' || raw.front() == '\n')) {
    raw.remove_prefix(1);
  }
  while (!raw.empty() && (raw.back() == '\0' || raw.back() == ' ' ||
                          raw.back() == '\t' || raw.back() == '\r' || raw.back() == '\n')) {
    raw.remove_suffix(1);
  }
  std::string trimmed(raw);
  if (trimmed.empty()) {
    return {};
  }
  if (is_valid_utf8(trimmed)) {
    return trimmed;
  }
  // Fallback: decode bytes as ISO-8859-1 / Latin-1 into valid UTF-8.
  std::string out;
  out.reserve(trimmed.size() * 2);
  for (unsigned char c : trimmed) {
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back(static_cast<char>(0xC0 | (c >> 6)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
  }
  return out;
}

std::string lower_ascii(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  for (char c : sv) {
    if (c >= 'A' && c <= 'Z') {
      out.push_back(static_cast<char>(c - 'A' + 'a'));
    } else {
      out.push_back(c);
    }
  }
  return out;
}

}  // namespace detail
using namespace detail;

IcyMetadata parse_icy_block(std::string_view raw) {
  IcyMetadata meta;
  // Remove trailing NUL bytes and whitespace.
  while (!raw.empty() && (raw.back() == '\0' || raw.back() == ' ' ||
                          raw.back() == '\t' || raw.back() == '\r' || raw.back() == '\n')) {
    raw.remove_suffix(1);
  }
  if (raw.empty()) {
    return meta;
  }

  std::size_t pos = 0;
  while (pos < raw.size()) {
    while (pos < raw.size() && (raw[pos] == ' ' || raw[pos] == '\t' ||
                                raw[pos] == '\r' || raw[pos] == '\n' || raw[pos] == '\0')) {
      ++pos;
    }
    if (pos >= raw.size()) {
      break;
    }
    const std::size_t eq = raw.find('=', pos);
    if (eq == std::string_view::npos) {
      break;
    }
    std::string key = lower_ascii(trim_sv(raw.substr(pos, eq - pos)));
    pos = eq + 1;
    if (pos >= raw.size()) {
      break;
    }

    std::string value;
    if (raw[pos] == '\'') {
      ++pos;
      while (pos < raw.size()) {
        const char c = raw[pos];
        if (c == '\\' && pos + 1 < raw.size() && raw[pos + 1] == '\'') {
          value.push_back('\'');
          pos += 2;
        } else if (c == '\'' && pos + 1 < raw.size() && raw[pos + 1] == '\'') {
          value.push_back('\'');
          pos += 2;
        } else if (c == '\'') {
          ++pos;
          break;
        } else {
          value.push_back(c);
          ++pos;
        }
      }
      // Skip until next ';' or end.
      while (pos < raw.size() && raw[pos] != ';') {
        ++pos;
      }
      if (pos < raw.size() && raw[pos] == ';') {
        ++pos;
      }
    } else {
      const std::size_t semi = raw.find(';', pos);
      const std::size_t end = (semi == std::string_view::npos) ? raw.size() : semi;
      value.assign(raw.substr(pos, end - pos));
      pos = (semi == std::string_view::npos) ? raw.size() : semi + 1;
    }

    if (key == "streamtitle") {
      meta.stream_title = sanitize_to_utf8(value);
    } else if (key == "streamurl") {
      meta.stream_url = sanitize_to_utf8(value);
    }
  }
  return meta;
}

std::pair<std::string, std::string> split_artist_title(std::string_view stream_title) {
  const std::string_view trimmed = trim_sv(stream_title);
  if (trimmed.empty()) {
    return {"", ""};
  }

  struct Sep {
    std::string_view token;
    std::size_t width;
  };
  static constexpr Sep kSeps[] = {
      {" - ", 3},
      {" \xE2\x80\x93 ", 5},  // en dash U+2013
      {" \xE2\x80\x94 ", 5},  // em dash U+2014
  };

  std::size_t best_pos = std::string_view::npos;
  std::size_t best_len = 0;
  for (const auto& sep : kSeps) {
    const std::size_t p = trimmed.find(sep.token);
    if (p != std::string_view::npos && (best_pos == std::string_view::npos || p < best_pos)) {
      best_pos = p;
      best_len = sep.width;
    }
  }

  if (best_pos == std::string_view::npos) {
    return {"", std::string(trimmed)};
  }

  const std::string_view artist_sv = trim_sv(trimmed.substr(0, best_pos));
  const std::string_view title_sv = trim_sv(trimmed.substr(best_pos + best_len));
  if (artist_sv.empty() || title_sv.empty()) {
    return {"", std::string(trimmed)};
  }
  return {std::string(artist_sv), std::string(title_sv)};
}

class IcyDemuxer {
 public:
  struct FeedResult {
    std::vector<std::uint8_t> audio_bytes;
    std::vector<IcyMetadata> metadata_events;
  };

  explicit IcyDemuxer(std::size_t meta_interval = 0)
      : meta_interval_(meta_interval), audio_remaining_(meta_interval) {}

  void reset(std::size_t meta_interval) {
    meta_interval_ = meta_interval;
    audio_remaining_ = meta_interval;
    in_metadata_ = false;
    need_len_byte_ = false;
    meta_len_remaining_ = 0;
    meta_buf_.clear();
  }

  FeedResult feed(std::span<const std::uint8_t> raw_bytes) {
    FeedResult result;
    if (raw_bytes.empty()) {
      return result;
    }
    if (meta_interval_ == 0) {
      result.audio_bytes.assign(raw_bytes.begin(), raw_bytes.end());
      return result;
    }

    std::size_t pos = 0;
    const std::size_t total = raw_bytes.size();
    while (pos < total) {
      if (!in_metadata_) {
        const std::size_t take = std::min(total - pos, audio_remaining_);
        result.audio_bytes.insert(result.audio_bytes.end(),
                                  raw_bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                                  raw_bytes.begin() + static_cast<std::ptrdiff_t>(pos + take));
        pos += take;
        audio_remaining_ -= take;
        if (audio_remaining_ == 0) {
          in_metadata_ = true;
          need_len_byte_ = true;
          meta_len_remaining_ = 0;
          meta_buf_.clear();
        }
      } else if (need_len_byte_) {
        const std::uint8_t len_byte = raw_bytes[pos++];
        need_len_byte_ = false;
        meta_len_remaining_ = static_cast<std::size_t>(len_byte) * 16;
        meta_buf_.clear();
        if (meta_len_remaining_ == 0) {
          in_metadata_ = false;
          audio_remaining_ = meta_interval_;
        } else {
          meta_buf_.reserve(meta_len_remaining_);
        }
      } else {
        const std::size_t take = std::min(total - pos, meta_len_remaining_);
        meta_buf_.insert(meta_buf_.end(),
                         raw_bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                         raw_bytes.begin() + static_cast<std::ptrdiff_t>(pos + take));
        pos += take;
        meta_len_remaining_ -= take;
        if (meta_len_remaining_ == 0) {
          const std::string_view raw_meta(reinterpret_cast<const char*>(meta_buf_.data()), meta_buf_.size());
          IcyMetadata parsed = parse_icy_block(raw_meta);
          if (!parsed.stream_title.empty() || !parsed.stream_url.empty()) {
            result.metadata_events.push_back(std::move(parsed));
          }
          meta_buf_.clear();
          in_metadata_ = false;
          audio_remaining_ = meta_interval_;
        }
      }
    }
    return result;
  }

 private:
  std::size_t meta_interval_ = 0;
  std::size_t audio_remaining_ = 0;
  bool in_metadata_ = false;
  bool need_len_byte_ = false;
  std::size_t meta_len_remaining_ = 0;
  std::vector<std::uint8_t> meta_buf_;
};

namespace detail_2 {

bool looks_like_id3(std::span<const std::uint8_t> prefix) {
  return prefix.size() >= 3 && prefix[0] == 'I' && prefix[1] == 'D' && prefix[2] == '3';
}

bool looks_like_adts(std::span<const std::uint8_t> data) {
  if (data.size() < 2) {
    return false;
  }
  if (data[0] != 0xFF || (data[1] & 0xF6) != 0xF0) {
    return false;
  }
  if (data.size() >= 3) {
    const std::uint8_t sampling_freq = (data[2] >> 2) & 0x0F;
    if (sampling_freq > 12) {
      return false;
    }
  }
  return true;
}

bool looks_like_mpeg_frame(std::span<const std::uint8_t> data) {
  if (data.size() < 2) {
    return false;
  }
  if (data[0] != 0xFF || (data[1] & 0xE0) != 0xE0) {
    return false;
  }
  const std::uint8_t layer = (data[1] >> 1) & 0x03;
  if (layer == 0) {
    return false;
  }
  if (data.size() >= 3) {
    const std::uint8_t bitrate_idx = (data[2] >> 4) & 0x0F;
    const std::uint8_t sr_idx = (data[2] >> 2) & 0x03;
    if (bitrate_idx == 15 || sr_idx == 3) {
      return false;
    }
  }
  return true;
}

}  // namespace detail_2
using namespace detail_2;

AudioCodec sniff_codec(std::string_view content_type, std::span<const std::uint8_t> prefix) {
  // 1. Binary container and frame signatures.
  if (prefix.size() >= 4) {
    // Ogg container: inspect beginning up to 256 bytes for OpusHead / Vorbis header.
    if (prefix[0] == 'O' && prefix[1] == 'g' && prefix[2] == 'g' && prefix[3] == 'S') {
      const std::string_view view(reinterpret_cast<const char*>(prefix.data()),
                                  std::min<std::size_t>(prefix.size(), 512));
      if (view.find("OpusHead") != std::string_view::npos) {
        return AudioCodec::opus;
      }
      if (view.find("\x01vorbis") != std::string_view::npos) {
        return AudioCodec::vorbis;
      }
      const std::string ct = lower_ascii(content_type);
      if (ct.find("opus") != std::string::npos) {
        return AudioCodec::opus;
      }
      return AudioCodec::vorbis;
    }
    if (prefix[0] == 'f' && prefix[1] == 'L' && prefix[2] == 'a' && prefix[3] == 'C') {
      return AudioCodec::flac;
    }
    if (prefix[0] == '#' && prefix[1] == 'E' && prefix[2] == 'X' && prefix[3] == 'T') {
      const std::string_view view(reinterpret_cast<const char*>(prefix.data()),
                                  std::min<std::size_t>(prefix.size(), 256));
      if (view.find("#EXTM3U") != std::string_view::npos ||
          view.find("#EXT-X-") != std::string_view::npos) {
        return AudioCodec::hls;
      }
    }
  }

  // 2. Check frame syncs (skip optional ID3v2 header if needed).
  std::size_t scan_start = 0;
  if (looks_like_id3(prefix)) {
    if (prefix.size() >= 10) {
      const std::size_t id3_size =
          ((static_cast<std::size_t>(prefix[6]) & 0x7F) << 21) |
          ((static_cast<std::size_t>(prefix[7]) & 0x7F) << 14) |
          ((static_cast<std::size_t>(prefix[8]) & 0x7F) << 7) |
          (static_cast<std::size_t>(prefix[9]) & 0x7F);
      const std::size_t total_id3 = 10 + id3_size;
      if (total_id3 < prefix.size()) {
        // Inspect bytes immediately after ID3v2.
        const auto after = prefix.subspan(total_id3);
        if (after.size() >= 4 && after[0] == 'O' && after[1] == 'g' && after[2] == 'g' && after[3] == 'S') {
          const std::string_view view(reinterpret_cast<const char*>(after.data()),
                                      std::min<std::size_t>(after.size(), 512));
          if (view.find("OpusHead") != std::string_view::npos) {
            return AudioCodec::opus;
          }
          if (view.find("\x01vorbis") != std::string_view::npos) {
            return AudioCodec::vorbis;
          }
        }
        if (after.size() >= 4 && after[0] == 'f' && after[1] == 'L' && after[2] == 'a' && after[3] == 'C') {
          return AudioCodec::flac;
        }
        if (looks_like_adts(after)) {
          return AudioCodec::aac;
        }
        if (looks_like_mpeg_frame(after)) {
          return AudioCodec::mp3;
        }
      }
    }
    const std::string ct = lower_ascii(content_type);
    if (ct.find("aac") != std::string::npos || ct.find("mp4a") != std::string::npos) {
      return AudioCodec::aac;
    }
    if (ct.find("mpeg") != std::string::npos || ct.find("mp3") != std::string::npos) {
      return AudioCodec::mp3;
    }
    // Wait until the full ID3v2 tag has been buffered so AAC-ADTS streams with
    // leading ID3v2 metadata are not misclassified as MP3.
    return AudioCodec::unknown;
  }

  if (looks_like_adts(prefix.subspan(scan_start))) {
    return AudioCodec::aac;
  }
  if (looks_like_mpeg_frame(prefix.subspan(scan_start))) {
    return AudioCodec::mp3;
  }

  // Check content-type hints.
  const std::string ct = lower_ascii(content_type);
  if (!ct.empty()) {
    if (ct.find("aac") != std::string::npos || ct.find("mp4a") != std::string::npos) {
      return AudioCodec::aac;
    }
    if (ct.find("mpeg") != std::string::npos || ct.find("mp3") != std::string::npos) {
      return AudioCodec::mp3;
    }
    if (ct.find("opus") != std::string::npos) {
      return AudioCodec::opus;
    }
    if (ct.find("vorbis") != std::string::npos) {
      return AudioCodec::vorbis;
    }
    if (ct.find("ogg") != std::string::npos) {
      return AudioCodec::vorbis;
    }
    if (ct.find("flac") != std::string::npos) {
      return AudioCodec::flac;
    }
    if (ct.find("mpegurl") != std::string::npos || ct.find("m3u") != std::string::npos ||
        ct.find("hls") != std::string::npos) {
      return AudioCodec::hls;
    }
  }

  return AudioCodec::unknown;
}

bool looks_like_playlist(std::string_view content_type, std::string_view url, std::span<const std::uint8_t> prefix) {
  const std::string ct = lower_ascii(content_type);
  if (ct.find("mpegurl") != std::string::npos ||
      ct.find("m3u") != std::string::npos ||
      ct.find("x-scpls") != std::string::npos ||
      ct.find("scpls") != std::string::npos) {
    return true;
  }

  // Check URL path extension (strip query/fragment).
  std::string_view path = url;
  if (const auto q = path.find_first_of("?#"); q != std::string_view::npos) {
    path = path.substr(0, q);
  }
  const std::string path_lower = lower_ascii(path);
  if (path_lower.ends_with(".m3u") || path_lower.ends_with(".m3u8") ||
      path_lower.ends_with(".pls") || path_lower.ends_with(".xspf")) {
    return true;
  }

  if (!prefix.empty()) {
    std::string_view text(reinterpret_cast<const char*>(prefix.data()),
                          std::min<std::size_t>(prefix.size(), 512));
    // Strip UTF-8 BOM if present.
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
      text.remove_prefix(3);
    }
    text = trim_sv(text);
    const std::string head_lower = lower_ascii(text.substr(0, std::min<std::size_t>(text.size(), 256)));
    if (head_lower.starts_with("#extm3u") || head_lower.starts_with("#ext-x-")) {
      return true;
    }
    if (head_lower.starts_with("[playlist]")) {
      return true;
    }
    if (head_lower.starts_with("file1=") || head_lower.find("\nfile1=") != std::string_view::npos) {
      return true;
    }
    if (head_lower.starts_with("<?xml") && head_lower.find("<playlist") != std::string_view::npos) {
      return true;
    }
  }

  return false;
}

namespace detail_id3 {

void append_utf8_codepoint(std::string& out, std::uint32_t cp) {
  if (cp == 0 || cp > 0x10FFFFu) return;
  if (cp < 0x80u) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800u) {
    out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp < 0x10000u) {
    out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else {
    out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  }
}

std::string decode_utf16(std::span<const std::uint8_t> bytes, bool big_endian) {
  std::string out;
  std::size_t i = 0;
  while (i + 1 < bytes.size()) {
    const std::uint16_t u1 = big_endian
        ? static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[i]) << 8) | bytes[i + 1])
        : static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[i + 1]) << 8) | bytes[i]);
    i += 2;
    if (u1 == 0) break;
    if (u1 >= 0xD800u && u1 <= 0xDBFFu && i + 1 < bytes.size()) {
      const std::uint16_t u2 = big_endian
          ? static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[i]) << 8) | bytes[i + 1])
          : static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[i + 1]) << 8) | bytes[i]);
      if (u2 >= 0xDC00u && u2 <= 0xDFFFu) {
        i += 2;
        const std::uint32_t cp =
            0x10000u + ((static_cast<std::uint32_t>(u1 - 0xD800u) << 10) |
                        static_cast<std::uint32_t>(u2 - 0xDC00u));
        append_utf8_codepoint(out, cp);
        continue;
      }
    }
    append_utf8_codepoint(out, u1);
  }
  return sanitize_to_utf8(out);
}

std::string decode_id3_text(std::uint8_t encoding, std::span<const std::uint8_t> payload) {
  if (payload.empty()) return {};
  if (encoding == 0 || encoding == 3) {
    // ISO-8859-1 (0) or UTF-8 (3): stop at first NUL byte.
    std::size_t len = 0;
    while (len < payload.size() && payload[len] != 0) ++len;
    return sanitize_to_utf8(std::string_view(reinterpret_cast<const char*>(payload.data()), len));
  }
  if (encoding == 1) {
    // UTF-16 with BOM.
    bool be = true;
    std::size_t off = 0;
    if (payload.size() >= 2) {
      if (payload[0] == 0xFF && payload[1] == 0xFE) {
        be = false;
        off = 2;
      } else if (payload[0] == 0xFE && payload[1] == 0xFF) {
        be = true;
        off = 2;
      }
    }
    return decode_utf16(payload.subspan(off), be);
  }
  if (encoding == 2) {
    // UTF-16BE without BOM.
    return decode_utf16(payload, true);
  }
  return {};
}

// Extracts "artist" / "title" values from lightweight inline JSON payloads used
// in HLS ID3 TXXX frames (e.g., {"title":"...","artist":"..."}).
std::string extract_json_string_field(std::string_view text, std::string_view key) {
  const std::string needle = "\"" + std::string(key) + "\"";
  std::size_t pos = text.find(needle);
  if (pos == std::string_view::npos) return {};
  pos = text.find(':', pos + needle.size());
  if (pos == std::string_view::npos) return {};
  ++pos;
  while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t')) ++pos;
  if (pos >= text.size() || text[pos] != '"') return {};
  ++pos;
  std::string out;
  while (pos < text.size()) {
    const char c = text[pos++];
    if (c == '\\' && pos < text.size()) {
      out.push_back(text[pos++]);
    } else if (c == '"') {
      break;
    } else {
      out.push_back(c);
    }
  }
  return sanitize_to_utf8(out);
}

}  // namespace detail_id3

std::optional<std::size_t> id3v2_total_size(std::span<const std::uint8_t> data) {
  if (data.size() < 10 || data[0] != 'I' || data[1] != 'D' || data[2] != '3') {
    return std::nullopt;
  }
  const std::size_t tag_size =
      ((static_cast<std::size_t>(data[6]) & 0x7Fu) << 21) |
      ((static_cast<std::size_t>(data[7]) & 0x7Fu) << 14) |
      ((static_cast<std::size_t>(data[8]) & 0x7Fu) << 7) |
      (static_cast<std::size_t>(data[9]) & 0x7Fu);
  const std::size_t footer = ((data[5] & 0x10u) != 0) ? 10u : 0u;
  return 10u + tag_size + footer;
}

std::optional<Id3Metadata> parse_id3v2_metadata(std::span<const std::uint8_t> data) {
  const auto total_opt = id3v2_total_size(data);
  if (!total_opt || data.size() < *total_opt) {
    return std::nullopt;
  }
  const std::uint8_t major = data[3];
  if (major != 3 && major != 4) {
    return std::nullopt;
  }
  const std::uint8_t flags = data[5];
  const std::size_t body_end = 10u +
      (((static_cast<std::size_t>(data[6]) & 0x7Fu) << 21) |
       ((static_cast<std::size_t>(data[7]) & 0x7Fu) << 14) |
       ((static_cast<std::size_t>(data[8]) & 0x7Fu) << 7) |
       (static_cast<std::size_t>(data[9]) & 0x7Fu));
  std::size_t pos = 10u;

  // Skip optional extended header.
  if ((flags & 0x40u) != 0 && pos + 4 <= body_end) {
    std::size_t ext_size = 0;
    if (major == 4) {
      ext_size = ((static_cast<std::size_t>(data[pos]) & 0x7Fu) << 21) |
                 ((static_cast<std::size_t>(data[pos + 1]) & 0x7Fu) << 14) |
                 ((static_cast<std::size_t>(data[pos + 2]) & 0x7Fu) << 7) |
                 (static_cast<std::size_t>(data[pos + 3]) & 0x7Fu);
      pos += ext_size;
    } else {
      ext_size = (static_cast<std::size_t>(data[pos]) << 24) |
                 (static_cast<std::size_t>(data[pos + 1]) << 16) |
                 (static_cast<std::size_t>(data[pos + 2]) << 8) |
                 static_cast<std::size_t>(data[pos + 3]);
      pos += 4u + ext_size;
    }
  }

  Id3Metadata meta;
  std::string content_group;
  while (pos + 10 <= body_end) {
    if (data[pos] == 0) {
      break;  // Padding reached.
    }
    const std::string_view fid(reinterpret_cast<const char*>(data.data() + pos), 4);
    std::size_t frame_size = 0;
    if (major == 4) {
      frame_size = ((static_cast<std::size_t>(data[pos + 4]) & 0x7Fu) << 21) |
                   ((static_cast<std::size_t>(data[pos + 5]) & 0x7Fu) << 14) |
                   ((static_cast<std::size_t>(data[pos + 6]) & 0x7Fu) << 7) |
                   (static_cast<std::size_t>(data[pos + 7]) & 0x7Fu);
    } else {
      frame_size = (static_cast<std::size_t>(data[pos + 4]) << 24) |
                   (static_cast<std::size_t>(data[pos + 5]) << 16) |
                   (static_cast<std::size_t>(data[pos + 6]) << 8) |
                   static_cast<std::size_t>(data[pos + 7]);
    }
    pos += 10u;
    if (frame_size == 0 || pos + frame_size > body_end) {
      break;
    }
    const auto payload = data.subspan(pos, frame_size);
    pos += frame_size;

    if (payload.size() < 2) continue;
    const std::uint8_t enc = payload[0];
    const auto text_bytes = payload.subspan(1);
    if (fid == "TIT2") {
      meta.title = detail_id3::decode_id3_text(enc, text_bytes);
    } else if (fid == "TPE1") {
      meta.artist = detail_id3::decode_id3_text(enc, text_bytes);
    } else if (fid == "TALB") {
      meta.album = detail_id3::decode_id3_text(enc, text_bytes);
    } else if (fid == "TIT1") {
      content_group = detail_id3::decode_id3_text(enc, text_bytes);
    } else if (fid == "TXXX") {
      // TXXX = encoding byte + description + NUL(s) + value.
      std::size_t sep = 0;
      if (enc == 1 || enc == 2) {
        while (sep + 1 < text_bytes.size() && !(text_bytes[sep] == 0 && text_bytes[sep + 1] == 0)) {
          sep += 2;
        }
        sep = (sep + 2 <= text_bytes.size()) ? (sep + 2) : text_bytes.size();
      } else {
        while (sep < text_bytes.size() && text_bytes[sep] != 0) ++sep;
        sep = (sep + 1 <= text_bytes.size()) ? (sep + 1) : text_bytes.size();
      }
      if (sep < text_bytes.size()) {
        const std::string val = detail_id3::decode_id3_text(enc, text_bytes.subspan(sep));
        if (!val.empty()) {
          if (val.front() == '{') {
            const std::string jt = detail_id3::extract_json_string_field(val, "title");
            const std::string ja = detail_id3::extract_json_string_field(val, "artist");
            if (meta.title.empty() && !jt.empty()) meta.title = jt;
            if (meta.artist.empty() && !ja.empty()) meta.artist = ja;
          } else if (meta.title.empty()) {
            meta.title = val;
          }
        }
      }
    }
  }

  if (meta.title.empty() && !content_group.empty()) {
    meta.title = content_group;
  }
  if (!meta.artist.empty() && !meta.title.empty()) {
    meta.stream_title = meta.artist + " - " + meta.title;
  } else if (!meta.title.empty()) {
    meta.stream_title = meta.title;
  } else if (!meta.artist.empty()) {
    meta.stream_title = meta.artist;
  }
  if (meta.stream_title.empty()) {
    return std::nullopt;
  }
  return meta;
}

}  // namespace pradio::stream
