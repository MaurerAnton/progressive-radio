// SPDX-License-Identifier: AGPL-3.0-only
// pradio.probe -- Single-station stream probing and background round-robin
// candidate probing.
export module pradio.probe;

import std;
import pradio.core;
import pradio.net;
import pradio.stream;
import pradio.playlist;
import pradio.audio.decoder;
import pradio.dsp;
import pradio.fingerprint;

export namespace pradio::probe {

namespace detail {

constexpr std::size_t kMaxProbeBytes = 384u * 1024u;
constexpr std::size_t kDataSaverMaxBytes = 48u * 1024u;
constexpr std::int32_t kMaxProbeAudioSec = 12;

struct ProbeSessionState {
  std::stop_token stop_token;
  bool headers_ok = false;
  int status = 0;
  std::string final_url;
  std::string content_type;
  std::uint32_t icy_metaint = 0;
  std::string icy_title;
  std::size_t total_raw_bytes = 0;
  std::size_t total_audio_bytes = 0;
  bool data_saver = false;
  bool playlist_detected = false;
  std::vector<std::uint8_t> prefix;
  std::vector<std::uint8_t> pending_raw;
  std::string data_saver_tail;

  // Decoding pipeline state.
  bool codec_initialized = false;
  stream::IcyDemuxer demuxer;
  audio::StreamDecoder decoder;
  dsp::AcousticAnalyzer analyzer;
  double decoded_seconds = 0.0;
  std::int32_t target_sec = 6;

  bool is_stopping() const {
    return stop_token.stop_requested();
  }
  bool handle_chunk(std::span<const std::uint8_t> bytes);
  void finalize_pending();
  void feed_audio_pipeline(std::span<const std::uint8_t> audio_bytes);
  void drain_decoder();
};

bool on_probe_headers(const pradio::net::StreamHeaders& hdrs, void* user) {
  auto* st = static_cast<ProbeSessionState*>(user);
  st->status = hdrs.status;
  st->final_url = hdrs.final_url;
  st->headers_ok = (hdrs.status == 200 || hdrs.status == 206);

  if (auto it = hdrs.headers_lower.find("content-type");
      it != hdrs.headers_lower.end()) {
    st->content_type = it->second;
  }
  if (auto it = hdrs.headers_lower.find("icy-metaint");
      it != hdrs.headers_lower.end()) {
    try {
      const long val = std::stol(trim(it->second));
      if (val > 0) {
        st->icy_metaint = static_cast<std::uint32_t>(val);
      }
    } catch (...) {
      st->icy_metaint = 0;
    }
  }
  st->demuxer.reset(st->icy_metaint);
  return true;
}

bool on_probe_chunk(std::span<const std::uint8_t> bytes, void* user) {
  auto* st = static_cast<ProbeSessionState*>(user);
  return st->handle_chunk(bytes);
}

void ProbeSessionState::feed_audio_pipeline(
    std::span<const std::uint8_t> audio_bytes) {
  if (audio_bytes.empty()) {
    return;
  }
  auto feed = demuxer.feed(audio_bytes);
  for (const auto& ev : feed.metadata_events) {
    if (!ev.stream_title.empty()) {
      icy_title = ev.stream_title;
    }
  }
  if (!feed.audio_bytes.empty()) {
    total_audio_bytes += feed.audio_bytes.size();
    decoder.feed(feed.audio_bytes);
  }
}

void ProbeSessionState::drain_decoder() {
  auto chunks = decoder.decode_available();
  for (const auto& chunk : chunks) {
    if (chunk.samples.empty() || chunk.sample_rate <= 0 ||
        chunk.channels <= 0) {
      continue;
    }
    analyzer.push_pcm(chunk.samples, chunk.sample_rate, chunk.channels);
    const std::size_t frame_count =
        chunk.samples.size() / static_cast<std::size_t>(chunk.channels);
    decoded_seconds += static_cast<double>(frame_count) /
                       static_cast<double>(chunk.sample_rate);
  }
}

bool ProbeSessionState::handle_chunk(std::span<const std::uint8_t> bytes) {
  if (is_stopping() || bytes.empty()) {
    return false;
  }
  if (status != 200 && status != 206) {
    return false;
  }

  total_raw_bytes += bytes.size();

  // Accumulate initial bytes for codec / playlist sniffing.
  if (prefix.size() < 2048) {
    const std::size_t need =
        std::min<std::size_t>(bytes.size(), 2048 - prefix.size());
    prefix.insert(prefix.end(), bytes.begin(),
                  bytes.begin() + static_cast<std::ptrdiff_t>(need));
  }

  // Playlist detection before decoding audio. Accumulate playlist text until
  // a candidate target URL is present or the small playlist buffer is full.
  if (!playlist_detected && total_raw_bytes <= 8192 && prefix.size() >= 16) {
    const std::string_view ct(content_type);
    const std::string_view url(final_url);
    if (stream::looks_like_playlist(ct, url, prefix)) {
      playlist_detected = true;
      const std::string_view text(reinterpret_cast<const char*>(prefix.data()),
                                  prefix.size());
      const bool has_target_hint =
          text.find("#EXTM3U") != std::string_view::npos ||
          text.find("[playlist]") != std::string_view::npos ||
          text.find("File1=") != std::string_view::npos ||
          text.find("://") != std::string_view::npos ||
          text.find("#EXT-X-") != std::string_view::npos;
      if (has_target_hint || prefix.size() >= 2048) {
        return false;
      }
      return true;
    }
  }
  if (playlist_detected) {
    if (prefix.size() >= 2048 || total_raw_bytes >= 8192) {
      return false;
    }
    return true;
  }

  // Data saver mode: capture ICY metadata without decoding audio.
  if (data_saver) {
    if (icy_metaint > 0) {
      auto feed = demuxer.feed(bytes);
      for (const auto& ev : feed.metadata_events) {
        if (!ev.stream_title.empty()) {
          icy_title = ev.stream_title;
          return false;
        }
      }
    } else {
      data_saver_tail.append(reinterpret_cast<const char*>(bytes.data()),
                             bytes.size());
      if (auto found = data_saver_tail.find("StreamTitle='");
          found != std::string::npos) {
        const std::size_t start = found + 13;
        const std::size_t end = data_saver_tail.find('\'', start);
        if (end != std::string::npos && end > start) {
          icy_title = data_saver_tail.substr(start, end - start);
          return false;
        }
      }
      // Keep only a bounded sliding tail to avoid unbounded growth.
      constexpr std::size_t kTailLimit = 4096;
      if (data_saver_tail.size() > kTailLimit) {
        data_saver_tail.erase(
            0, data_saver_tail.size() - kTailLimit);
      }
    }
    if (total_raw_bytes >= kDataSaverMaxBytes) {
      return false;
    }
    return true;
  }

  // Normal audio probing pipeline.
  if (!codec_initialized) {
    pending_raw.insert(pending_raw.end(), bytes.begin(), bytes.end());

    bool ready_to_init = (pending_raw.size() >= 2048);
    AudioCodec sniffed =
        stream::sniff_codec(content_type, prefix);
    if (sniffed == AudioCodec::hls ||
        std::string_view(content_type).find("mpegurl") !=
            std::string_view::npos) {
      playlist_detected = true;
      return false;
    }
    if (sniffed != AudioCodec::unknown && pending_raw.size() >= 512) {
      ready_to_init = true;
    }
    if (!ready_to_init) {
      return true;
    }
    if (sniffed == AudioCodec::unknown) {
      sniffed = AudioCodec::mp3;
    }
    demuxer.reset(icy_metaint);
    decoder.reset(sniffed);
    codec_initialized = true;
    feed_audio_pipeline(std::span<const std::uint8_t>(pending_raw));
    pending_raw.clear();
    pending_raw.shrink_to_fit();
  } else {
    feed_audio_pipeline(bytes);
  }

  drain_decoder();

  if (is_stopping() || total_raw_bytes >= kMaxProbeBytes) {
    return false;
  }
  if (decoded_seconds >= static_cast<double>(target_sec) &&
      analyzer.has_window()) {
    return false;
  }
  return true;
}

void ProbeSessionState::finalize_pending() {
  if (data_saver || codec_initialized || pending_raw.empty() ||
      playlist_detected) {
    pending_raw.clear();
    return;
  }
  AudioCodec sniffed = stream::sniff_codec(content_type, prefix);
  if (sniffed == AudioCodec::unknown) {
    sniffed = AudioCodec::mp3;
  }
  if (sniffed == AudioCodec::hls) {
    playlist_detected = true;
    pending_raw.clear();
    return;
  }
  demuxer.reset(icy_metaint);
  decoder.reset(sniffed);
  codec_initialized = true;
  feed_audio_pipeline(std::span<const std::uint8_t>(pending_raw));
  pending_raw.clear();
  pending_raw.shrink_to_fit();
  drain_decoder();
}

std::optional<std::string> extract_playlist_target(
    const std::vector<std::uint8_t>& prefix,
    std::string_view base_url) {
  if (prefix.empty()) {
    return std::nullopt;
  }
  const std::string_view text(reinterpret_cast<const char*>(prefix.data()),
                              prefix.size());
  if (text.find("#EXTM3U") != std::string_view::npos ||
      text.find("#EXTINF") != std::string_view::npos) {
    if (text.find("#EXT-X-") != std::string_view::npos) {
      auto hls = playlist::parse_hls(text, base_url);
      if (!hls.variants.empty()) {
        return playlist::resolve_url(base_url, hls.variants.front().uri);
      }
      if (!hls.segments.empty()) {
        return playlist::resolve_url(base_url, hls.segments.front().uri);
      }
    }
    auto entries = playlist::parse_m3u(text);
    if (!entries.empty() && !entries.front().url.empty()) {
      return playlist::resolve_url(base_url, entries.front().url);
    }
  }
  if (text.find("[playlist]") != std::string_view::npos ||
      text.find("File1=") != std::string_view::npos) {
    auto entries = playlist::parse_pls(text);
    if (!entries.empty() && !entries.front().url.empty()) {
      return playlist::resolve_url(base_url, entries.front().url);
    }
  }
  return std::nullopt;
}

}  // namespace detail

ProbeResult probe_station_once(const Station& st,
                               const fingerprint::FingerprintVault& vault,
                               const UniquenessConfig& cfg,
                               std::stop_token stop = {}) {
  ProbeResult result;
  result.station_id = st.id;
  result.station_name = st.name;
  result.probed_epoch_ms = now_epoch_ms();
  result.novelty_score = 1.0;

  if (stop.stop_requested()) {
    result.error = "cancelled";
    return result;
  }
  if (st.stream_url.empty()) {
    result.error = "empty stream URL";
    return result;
  }

  const bool data_saver = cfg.data_saver_mode || cfg.probe_audio_sec <= 0;
  const std::int32_t target_sec =
      data_saver ? 0
                 : std::clamp<std::int32_t>(cfg.probe_audio_sec, 1,
                                            detail::kMaxProbeAudioSec);

  auto execute_attempt = [&](std::string_view url,
                             detail::ProbeSessionState& state) {
    state.data_saver = data_saver;
    state.target_sec = target_sec;
    state.stop_token = stop;

    pradio::net::HttpRequest req;
    req.method = "GET";
    req.url = std::string(url);
    req.headers.emplace_back("Icy-MetaData", "1");
    req.headers.emplace_back("User-Agent", "ProgressiveRadio/1.0");
    req.headers.emplace_back("Accept", "*/*");
    req.connect_timeout_ms = 5000;
    req.read_timeout_ms = data_saver ? 4000 : 8000;
    req.max_redirects = 4;

    auto res_exp = pradio::net::stream_get(
        req, &detail::on_probe_headers, &detail::on_probe_chunk, &state, stop);
    state.finalize_pending();
    if (!res_exp && state.total_raw_bytes == 0 && !state.playlist_detected) {
      state.status = 0;
    }
  };

  detail::ProbeSessionState state;
  execute_attempt(st.stream_url, state);

  // Follow at most one M3U/PLS/HLS playlist redirect.
  if (state.playlist_detected) {
    if (auto target =
            detail::extract_playlist_target(state.prefix, state.final_url)) {
      if (*target != st.stream_url && !stop.stop_requested()) {
        detail::ProbeSessionState second;
        execute_attempt(*target, second);
        state = std::move(second);
      }
    }
  }

  result.icy_title = state.icy_title;

  if (state.status != 200 && state.status != 206) {
    result.reachable = false;
    if (state.status == 0) {
      result.error = "connection failed";
    } else {
      result.error = "HTTP status " + std::to_string(state.status);
    }
    return result;
  }

  if (state.total_raw_bytes == 0 && state.icy_title.empty()) {
    result.reachable = true;
    result.error = "no audio or metadata received";
    return result;
  }

  result.reachable = true;

  if (data_saver) {
    result.probed_seconds = 0;
    dsp::AnalysisWindow empty_win;
    empty_win.features.silence_ratio = 0.0;
    empty_win.features.heuristic_type = ContentType::unknown;
    const auto match =
        vault.evaluate(empty_win, state.icy_title, cfg.ad_keywords);
    result.novelty_score = match.novelty_score;
    result.hamming_similarity_max = match.hamming_similarity_max;
    result.heuristic_type = match.heuristic_type;
    return result;
  }

  dsp::AnalysisWindow win = state.analyzer.take_window(false);
  result.probed_seconds =
      static_cast<std::int32_t>(std::floor(state.decoded_seconds));

  const auto match = vault.evaluate(win, state.icy_title, cfg.ad_keywords);
  result.novelty_score = match.novelty_score;
  result.hamming_similarity_max = match.hamming_similarity_max;
  result.heuristic_type = match.heuristic_type;
  return result;
}

class BackgroundProber {
 public:
  BackgroundProber() = default;

  ~BackgroundProber() {
    stop();
  }

  BackgroundProber(const BackgroundProber&) = delete;
  BackgroundProber& operator=(const BackgroundProber&) = delete;

  void start(std::vector<Station> folder_stations,
             std::string current_station_id,
             const fingerprint::FingerprintVault* vault_snapshot_owner,
             UniquenessConfig cfg) {
    stop();
    {
      std::lock_guard lock(mu_);
      stations_ = std::move(folder_stations);
      current_station_id_ = std::move(current_station_id);
      vault_ = vault_snapshot_owner;
      cfg_ = std::move(cfg);
      next_index_ = 0;
      results_.clear();
      kick_ = true;
    }
    worker_ = std::jthread(
        [this](std::stop_token st) { run_loop(std::move(st)); });
  }

  void update_candidates(std::vector<Station> folder_stations,
                         std::string current_station_id) {
    std::lock_guard lock(mu_);
    stations_ = std::move(folder_stations);
    current_station_id_ = std::move(current_station_id);
    if (!stations_.empty()) {
      next_index_ %= stations_.size();
    } else {
      next_index_ = 0;
    }
    kick_ = true;
    cv_.notify_all();
  }

  void stop() {
    if (worker_.joinable()) {
      worker_.request_stop();
      cv_.notify_all();
      worker_.join();
    }
  }

  std::vector<ProbeResult> latest_results() const {
    std::lock_guard lock(mu_);
    return results_;
  }

 private:
  void run_loop(std::stop_token st) {
    while (!st.stop_requested()) {
      Station target;
      std::string target_id;
      UniquenessConfig local_cfg;
      const fingerprint::FingerprintVault* local_vault = nullptr;
      bool has_target = false;
      std::int64_t interval_sec = 60;

      {
        std::lock_guard lock(mu_);
        local_vault = vault_;
        local_cfg = cfg_;
        interval_sec =
            local_cfg.probe_interval_sec > 0
                ? local_cfg.probe_interval_sec
                : 0;

        const std::size_t n = stations_.size();
        if (n > 0) {
          for (std::size_t tries = 0; tries < n; ++tries) {
            const std::size_t idx = next_index_ % n;
            next_index_ = (idx + 1) % n;
            if (stations_[idx].id != current_station_id_) {
              target = stations_[idx];
              target_id = target.id;
              has_target = true;
              break;
            }
          }
        }
      }

      if (has_target && !st.stop_requested()) {
        fingerprint::FingerprintVault fallback_vault;
        const auto& vault_ref = local_vault ? *local_vault : fallback_vault;

        ProbeResult pr = probe_station_once(target, vault_ref, local_cfg, st);
        if (st.stop_requested()) {
          break;
        }

        {
          std::lock_guard lock(mu_);
          bool updated = false;
          for (ProbeResult& existing : results_) {
            if (existing.station_id == target_id) {
              existing = pr;
              updated = true;
              break;
            }
          }
          if (!updated) {
            results_.push_back(std::move(pr));
          }
        }
      }

      std::unique_lock lock(mu_);
      if (interval_sec > 0) {
        kick_ = false;
        cv_.wait_for(lock, st, std::chrono::seconds(interval_sec),
                     [this, &st]() { return st.stop_requested() || kick_; });
      } else {
        kick_ = false;
        cv_.wait_for(lock, st, std::chrono::milliseconds(250),
                     [this, &st]() { return st.stop_requested() || kick_; });
      }
    }
  }

  mutable std::mutex mu_;
  std::condition_variable_any cv_;
  std::vector<Station> stations_;
  std::string current_station_id_;
  const fingerprint::FingerprintVault* vault_ = nullptr;
  UniquenessConfig cfg_;
  std::size_t next_index_ = 0;
  bool kick_ = false;
  std::vector<ProbeResult> results_;
  std::jthread worker_;
};

}  // namespace pradio::probe
