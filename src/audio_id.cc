// SPDX-License-Identifier: AGPL-3.0-only
// pradio.audio_id: audio fingerprinting and song identification providers
// (AudD, AcoustID, and Shazam-compatible endpoints).
module;

export module pradio.audio_id;

import std;
import knot;
import pradio.core;
import pradio.json;
import pradio.net;

export namespace pradio::audio_id {

namespace detail {

constexpr char kBase64Table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string_view provider_label(AudioIdProviderKind provider) noexcept {
  switch (provider) {
    case AudioIdProviderKind::audd: return "audd";
    case AudioIdProviderKind::acoustid: return "acoustid";
    case AudioIdProviderKind::shazam_compatible: return "shazam_compatible";
    case AudioIdProviderKind::off: return "off";
  }
  return "off";
}

std::string trimmed_url(std::string_view url) {
  std::string s = trim(url);
  while (!s.empty() && s.back() == '/') {
    s.pop_back();
  }
  return s;
}

std::string string_field(const knot::value& obj, std::string_view key) {
  if (!obj.is<knot::value::object>()) {
    return {};
  }
  const knot::value& val = obj[key];
  if (!val.is<std::string>()) {
    return {};
  }
  return trim(val.as<std::string>());
}

std::string first_non_empty_string(const knot::value& obj,
                                   std::initializer_list<std::string_view> keys) {
  for (const std::string_view key : keys) {
    std::string v = string_field(obj, key);
    if (!v.empty()) {
      return v;
    }
  }
  return {};
}

void write_u16_le(std::uint8_t* dst, std::uint16_t val) noexcept {
  dst[0] = static_cast<std::uint8_t>(val & 0xFFu);
  dst[1] = static_cast<std::uint8_t>((val >> 8) & 0xFFu);
}

void write_u32_le(std::uint8_t* dst, std::uint32_t val) noexcept {
  dst[0] = static_cast<std::uint8_t>(val & 0xFFu);
  dst[1] = static_cast<std::uint8_t>((val >> 8) & 0xFFu);
  dst[2] = static_cast<std::uint8_t>((val >> 16) & 0xFFu);
  dst[3] = static_cast<std::uint8_t>((val >> 24) & 0xFFu);
}

// Downsample mono PCM using simple linear interpolation to reduce upload size.
std::vector<float> downsample_mono(std::span<const float> input,
                                   std::int32_t in_rate,
                                   std::int32_t target_rate) {
  if (input.empty() || in_rate <= 0 || target_rate <= 0 || in_rate <= target_rate) {
    return std::vector<float>(input.begin(), input.end());
  }
  const double ratio = static_cast<double>(in_rate) / static_cast<double>(target_rate);
  const std::size_t out_count =
      static_cast<std::size_t>(static_cast<double>(input.size()) / ratio);
  if (out_count == 0) {
    return {input.front()};
  }
  std::vector<float> out;
  out.reserve(out_count);
  for (std::size_t i = 0; i < out_count; ++i) {
    const double pos = static_cast<double>(i) * ratio;
    const std::size_t idx = static_cast<std::size_t>(pos);
    const std::size_t next = std::min(idx + 1, input.size() - 1);
    const float frac = static_cast<float>(pos - static_cast<double>(idx));
    out.push_back(input[idx] * (1.0f - frac) + input[next] * frac);
  }
  return out;
}

std::string parse_audd_response(const knot::value& root, AudioIdResult& res) {
  const std::string status = string_field(root, "status");
  if (status == "error") {
    const knot::value& err = root["error"];
    if (err.is<knot::value::object>()) {
      std::string msg = first_non_empty_string(err, {"error_message", "message"});
      if (!msg.empty()) {
        return msg;
      }
    } else if (err.is<std::string>() && !err.as<std::string>().empty()) {
      return err.as<std::string>();
    }
    return "AudD returned an error";
  }
  if (!status.empty() && status != "success") {
    return "unexpected AudD status: " + status;
  }

  const knot::value& result = root["result"];
  if (!result.is<knot::value::object>()) {
    res.matched = false;
    res.error.clear();
    return {};
  }

  res.artist = first_non_empty_string(result, {"artist"});
  res.title = first_non_empty_string(result, {"title"});
  res.album = first_non_empty_string(result, {"album"});
  res.matched = !res.title.empty() || !res.artist.empty();
  if (!res.matched) {
    res.error.clear();
  }
  return {};
}

std::string parse_acoustid_response(const knot::value& root, AudioIdResult& res) {
  const std::string status = string_field(root, "status");
  if (!status.empty() && status != "ok") {
    std::string err = string_field(root, "error");
    if (err.empty()) {
      const knot::value& err_obj = root["error"];
      if (err_obj.is<knot::value::object>()) {
        err = first_non_empty_string(err_obj, {"message", "error"});
      }
    }
    return err.empty() ? ("AcoustID returned status: " + status) : err;
  }

  const knot::value& results = root["results"];
  if (!results.is<knot::value::array>()) {
    res.matched = false;
    res.error.clear();
    return {};
  }
  for (const knot::value& entry : results.as<knot::value::array>()) {
    if (!entry.is<knot::value::object>()) {
      continue;
    }
    const knot::value& recordings = entry["recordings"];
    if (!recordings.is<knot::value::array>()) {
      continue;
    }
    for (const knot::value& rec : recordings.as<knot::value::array>()) {
      if (!rec.is<knot::value::object>()) {
        continue;
      }
      const std::string title = string_field(rec, "title");
      std::string artist;
      const knot::value& artists = rec["artists"];
      if (artists.is<knot::value::array>()) {
        const auto& arr = artists.as<knot::value::array>();
        for (std::size_t i = 0; i < arr.size(); ++i) {
          const std::string name = string_field(arr[i], "name");
          if (name.empty()) {
            continue;
          }
          if (!artist.empty()) {
            artist += ", ";
          }
          artist += name;
        }
      }
      std::string album;
      const knot::value& releasegroups = rec["releasegroups"];
      if (releasegroups.is<knot::value::array>()) {
        const auto& arr = releasegroups.as<knot::value::array>();
        for (const knot::value& rg : arr) {
          album = string_field(rg, "title");
          if (!album.empty()) {
            break;
          }
        }
      }
      if (!title.empty() || !artist.empty()) {
        res.title = title;
        res.artist = artist;
        res.album = album;
        res.matched = true;
        res.error.clear();
        return {};
      }
    }
  }
  res.matched = false;
  res.error.clear();
  return {};
}

bool extract_shazam_section_album(const knot::value& track, std::string& album_out) {
  const knot::value& sections = track["sections"];
  if (!sections.is<knot::value::array>()) {
    return false;
  }
  for (const knot::value& sec : sections.as<knot::value::array>()) {
    if (!sec.is<knot::value::object>()) {
      continue;
    }
    const knot::value& meta = sec["metadata"];
    if (!meta.is<knot::value::array>()) {
      continue;
    }
    for (const knot::value& item : meta.as<knot::value::array>()) {
      if (!item.is<knot::value::object>()) {
        continue;
      }
      const std::string title = string_field(item, "title");
      if (title == "Album" || title == "Album Title") {
        const std::string text = string_field(item, "text");
        if (!text.empty()) {
          album_out = text;
          return true;
        }
      }
    }
  }
  return false;
}

std::string parse_shazam_response(const knot::value& root, AudioIdResult& res) {
  // Shape 1: {"track": {"title": "...", "subtitle": "...", "sections": [...]}}
  const knot::value& track = root["track"];
  if (track.is<knot::value::object>()) {
    res.title = first_non_empty_string(track, {"title"});
    res.artist = first_non_empty_string(track, {"subtitle", "artist"});
    res.album = first_non_empty_string(track, {"album"});
    if (res.album.empty()) {
      extract_shazam_section_album(track, res.album);
    }
    if (!res.title.empty() || !res.artist.empty()) {
      res.matched = true;
      res.error.clear();
      return {};
    }
    res.matched = false;
    res.error.clear();
    return {};
  }

  // Shape 2 / 3: {"result": {"artist": ..., "title": ..., "album": ...}} or flat
  const knot::value& nested = root["result"];
  const knot::value& obj = nested.is<knot::value::object>() ? nested : root;

  if (obj.is<knot::value::object>()) {
    if (const knot::value& err = obj["error"]; err.is<std::string>() && !err.as<std::string>().empty()) {
      return err.as<std::string>();
    }
    res.artist = first_non_empty_string(obj, {"artist", "subtitle"});
    res.title = first_non_empty_string(obj, {"title"});
    res.album = first_non_empty_string(obj, {"album"});
    res.matched = !res.title.empty() || !res.artist.empty();
    if (res.matched) {
      res.error.clear();
    }
  } else {
    res.matched = false;
    res.error.clear();
  }
  return {};
}

}  // namespace detail

[[nodiscard]] std::vector<std::uint8_t> encode_wav_pcm16(
    std::span<const float> mono_samples,
    std::int32_t sample_rate) {
  const std::int32_t rate = std::max<std::int32_t>(8000, sample_rate);
  const std::uint16_t channels = 1;
  const std::uint16_t bits_per_sample = 16;
  const std::uint32_t data_size =
      static_cast<std::uint32_t>(mono_samples.size() * sizeof(std::int16_t));
  const std::uint32_t riff_size = 36u + data_size;

  std::vector<std::uint8_t> wav(44u + data_size);
  // RIFF header
  wav[0] = 'R';
  wav[1] = 'I';
  wav[2] = 'F';
  wav[3] = 'F';
  detail::write_u32_le(wav.data() + 4, riff_size);
  wav[8] = 'W';
  wav[9] = 'A';
  wav[10] = 'V';
  wav[11] = 'E';

  // fmt chunk
  wav[12] = 'f';
  wav[13] = 'm';
  wav[14] = 't';
  wav[15] = ' ';
  detail::write_u32_le(wav.data() + 16, 16u);
  detail::write_u16_le(wav.data() + 20, 1u);  // PCM
  detail::write_u16_le(wav.data() + 22, channels);
  detail::write_u32_le(wav.data() + 24, static_cast<std::uint32_t>(rate));
  detail::write_u32_le(wav.data() + 28,
                       static_cast<std::uint32_t>(rate) * channels * (bits_per_sample / 8u));
  detail::write_u16_le(wav.data() + 32,
                       static_cast<std::uint16_t>(channels * (bits_per_sample / 8u)));
  detail::write_u16_le(wav.data() + 34, bits_per_sample);

  // data chunk
  wav[36] = 'd';
  wav[37] = 'a';
  wav[38] = 't';
  wav[39] = 'a';
  detail::write_u32_le(wav.data() + 40, data_size);

  std::uint8_t* dst = wav.data() + 44;
  for (const float sample : mono_samples) {
    const float clamped = std::clamp(std::isfinite(sample) ? sample : 0.0f, -1.0f, 1.0f);
    const auto pcm = static_cast<std::int16_t>(std::lrintf(clamped * 32767.0f));
    detail::write_u16_le(dst, static_cast<std::uint16_t>(pcm));
    dst += 2;
  }
  return wav;
}

[[nodiscard]] std::string base64_encode(std::span<const std::uint8_t> bytes) {
  std::string out;
  out.reserve(((bytes.size() + 2u) / 3u) * 4u);
  std::size_t i = 0;
  while (i + 3u <= bytes.size()) {
    const std::uint32_t triple =
        (static_cast<std::uint32_t>(bytes[i]) << 16u) |
        (static_cast<std::uint32_t>(bytes[i + 1]) << 8u) |
        static_cast<std::uint32_t>(bytes[i + 2]);
    out.push_back(detail::kBase64Table[(triple >> 18u) & 0x3Fu]);
    out.push_back(detail::kBase64Table[(triple >> 12u) & 0x3Fu]);
    out.push_back(detail::kBase64Table[(triple >> 6u) & 0x3Fu]);
    out.push_back(detail::kBase64Table[triple & 0x3Fu]);
    i += 3u;
  }
  const std::size_t rem = bytes.size() - i;
  if (rem == 1u) {
    const std::uint32_t triple = static_cast<std::uint32_t>(bytes[i]) << 16u;
    out.push_back(detail::kBase64Table[(triple >> 18u) & 0x3Fu]);
    out.push_back(detail::kBase64Table[(triple >> 12u) & 0x3Fu]);
    out.push_back('=');
    out.push_back('=');
  } else if (rem == 2u) {
    const std::uint32_t triple =
        (static_cast<std::uint32_t>(bytes[i]) << 16u) |
        (static_cast<std::uint32_t>(bytes[i + 1]) << 8u);
    out.push_back(detail::kBase64Table[(triple >> 18u) & 0x3Fu]);
    out.push_back(detail::kBase64Table[(triple >> 12u) & 0x3Fu]);
    out.push_back(detail::kBase64Table[(triple >> 6u) & 0x3Fu]);
    out.push_back('=');
  }
  return out;
}

[[nodiscard]] std::expected<AudioIdResult, std::string> parse_response(
    AudioIdProviderKind provider,
    std::string_view body) {
  if (body.empty()) {
    return std::unexpected("empty audio identification response body");
  }
  auto parsed = knot::try_read<knot::value>(body);
  if (!parsed) {
    return std::unexpected("failed to parse audio identification JSON: " +
                           std::string(parsed.error().message));
  }
  if (!parsed->is<knot::value::object>()) {
    return std::unexpected("audio identification response is not a JSON object");
  }

  AudioIdResult result;
  result.provider_name = std::string(detail::provider_label(provider));
  std::string err_msg;

  switch (provider) {
    case AudioIdProviderKind::audd:
      err_msg = detail::parse_audd_response(*parsed, result);
      break;
    case AudioIdProviderKind::acoustid:
      err_msg = detail::parse_acoustid_response(*parsed, result);
      break;
    case AudioIdProviderKind::shazam_compatible:
      err_msg = detail::parse_shazam_response(*parsed, result);
      break;
    case AudioIdProviderKind::off:
    default:
      return std::unexpected("audio identification provider is off");
  }

  if (!err_msg.empty()) {
    return std::unexpected(err_msg);
  }
  result.identified_epoch_ms = now_epoch_ms();
  return result;
}

[[nodiscard]] AudioIdResult identify_audio(const AudioIdConfig& cfg,
                                           std::span<const float> mono_pcm,
                                           std::int32_t sample_rate,
                                           std::string_view station_name,
                                           std::string_view icy_title,
                                           std::stop_token stop) {
  AudioIdResult result;
  result.provider_name = std::string(detail::provider_label(cfg.provider));
  result.identified_epoch_ms = now_epoch_ms();

  try {
    if (cfg.provider == AudioIdProviderKind::off) {
      result.error = "audio identification provider is off";
      return result;
    }
    if (stop.stop_requested()) {
      result.error = "cancelled";
      return result;
    }

    std::string endpoint = detail::trimmed_url(cfg.endpoint_url);
    const std::string ep_lower = to_lower_ascii(endpoint);
    const bool is_default_audd_url =
        (ep_lower == "https://api.audd.io" || ep_lower == "http://api.audd.io");
    if (cfg.provider == AudioIdProviderKind::audd && endpoint.empty()) {
      endpoint = "https://api.audd.io";
    } else if (cfg.provider == AudioIdProviderKind::acoustid &&
               (endpoint.empty() || is_default_audd_url)) {
      endpoint = "https://api.acoustid.org/v2/lookup";
    } else if (cfg.provider == AudioIdProviderKind::shazam_compatible &&
               (endpoint.empty() || is_default_audd_url)) {
      result.error = "Shazam-compatible provider requires a custom endpoint URL";
      return result;
    }
    if (endpoint.empty()) {
      result.error = "missing audio identification endpoint URL";
      return result;
    }

    const std::string final_ep_lower = to_lower_ascii(endpoint);
    const bool is_local_endpoint =
        final_ep_lower.contains("127.0.0.1") ||
        final_ep_lower.contains("localhost") ||
        final_ep_lower.contains("[::1]");
    const bool needs_key =
        cfg.provider == AudioIdProviderKind::audd ||
        cfg.provider == AudioIdProviderKind::acoustid ||
        !is_local_endpoint;
    if (needs_key && trim(cfg.api_key).empty()) {
      result.error = "missing API key for audio identification provider";
      return result;
    }

    if (mono_pcm.empty()) {
      result.error = "empty PCM audio buffer";
      return result;
    }

    const std::int32_t src_rate = std::max<std::int32_t>(8000, sample_rate);
    const std::int32_t target_rate = std::min<std::int32_t>(src_rate, 16000);
    const std::int32_t max_seconds = std::clamp<std::int32_t>(cfg.sample_seconds, 1, 15);
    const std::size_t max_frames =
        static_cast<std::size_t>(target_rate) * static_cast<std::size_t>(max_seconds);

    std::vector<float> trimmed =
        detail::downsample_mono(mono_pcm, src_rate, target_rate);
    if (trimmed.size() > max_frames) {
      trimmed.resize(max_frames);
    }
    const std::vector<std::uint8_t> wav = encode_wav_pcm16(trimmed, target_rate);

    net::HttpRequest req;
    req.method = "POST";
    req.url = endpoint;
    req.connect_timeout_ms = 8000;
    req.read_timeout_ms = 15000;
    req.max_redirects = 2;

    if (cfg.provider == AudioIdProviderKind::audd) {
      const std::string b64 = base64_encode(wav);
      req.headers.emplace_back("Content-Type", "application/x-www-form-urlencoded");
      req.headers.emplace_back("Accept", "application/json");
      req.body = "api_token=" + net::url_encode(trim(cfg.api_key)) +
                 "&audio=" + net::url_encode(b64) +
                 "&return=apple_music,spotify";
    } else if (cfg.provider == AudioIdProviderKind::shazam_compatible) {
      const std::string b64 = base64_encode(wav);
      knot::value::object body_obj;
      body_obj.emplace("audio_wav_base64", knot::value(b64));
      body_obj.emplace("sample_rate", knot::value(target_rate));
      body_obj.emplace("channels", knot::value(1));
      body_obj.emplace("station_name", knot::value(std::string(station_name)));
      body_obj.emplace("icy_title", knot::value(std::string(icy_title)));
      req.headers.emplace_back("Content-Type", "application/json");
      req.headers.emplace_back("Accept", "application/json");
      const std::string key = trim(cfg.api_key);
      if (!key.empty()) {
        req.headers.emplace_back("Authorization", "Bearer " + key);
        if (to_lower_ascii(endpoint).contains("rapidapi")) {
          req.headers.emplace_back("X-RapidAPI-Key", key);
        }
      }
      req.body = knot::to_json_string(knot::value(std::move(body_obj)));
    } else {
      // Official AcoustID requires a libchromaprint fingerprint, which is not
      // bundled. Fail honestly for api.acoustid.org rather than submitting a
      // dummy hash; custom AcoustID-compatible proxy endpoints receive WAV.
      if (final_ep_lower.contains("acoustid.org")) {
        result.error =
            "AcoustID requires Chromaprint fingerprinting (not bundled); use AudD or a Shazam-compatible WAV endpoint";
        return result;
      }
      const std::string b64 = base64_encode(wav);
      const std::string duration_sec = std::to_string(
          std::max<std::int32_t>(1, max_seconds));
      req.headers.emplace_back("Content-Type", "application/x-www-form-urlencoded");
      req.headers.emplace_back("Accept", "application/json");
      req.body = "client=" + net::url_encode(trim(cfg.api_key)) +
                 "&meta=" + net::url_encode("recordings releasegroups") +
                 "&duration=" + net::url_encode(duration_sec) +
                 "&audio_wav_base64=" + net::url_encode(b64);
    }

    const net::HttpResponse resp = net::request(req, stop);
    result.identified_epoch_ms = now_epoch_ms();
    if (stop.stop_requested() || resp.cancelled) {
      result.error = "cancelled";
      return result;
    }
    if (!resp.error.empty()) {
      result.error = resp.error;
      return result;
    }
    if (resp.status < 200 || resp.status >= 300) {
      result.error = "HTTP " + std::to_string(resp.status);
      return result;
    }

    auto parsed = parse_response(cfg.provider, resp.body);
    if (!parsed) {
      result.error = parsed.error();
      return result;
    }
    return *parsed;
  } catch (const std::exception& ex) {
    result.matched = false;
    result.error = ex.what();
    result.identified_epoch_ms = now_epoch_ms();
    return result;
  } catch (...) {
    result.matched = false;
    result.error = "unknown audio identification error";
    result.identified_epoch_ms = now_epoch_ms();
    return result;
  }
}

}  // namespace pradio::audio_id
