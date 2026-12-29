// SPDX-License-Identifier: AGPL-3.0-only
// Radio audio engine: HTTP/ICY/HLS streaming worker, unified decoding, and SDL3 playback with ducking.
module;

#if defined(PRADIO_HAVE_SDL_AUDIO)
#include <SDL3/SDL.h>
#endif

export module pradio.audio.engine;

import std;
import pradio.core;
import pradio.net;
import pradio.playlist;
import pradio.stream;
import pradio.audio.decoder;
import pradio.audio.fx;
import pradio.recordings;
import pradio.scheduler;

export namespace pradio::audio {

using PcmTapFn = void (*)(std::span<const float> interleaved, std::int32_t sample_rate,
                          std::int32_t channels, void* user);
using MetaCallbackFn = void (*)(const TrackMeta& meta, void* user);
using StateCallbackFn = void (*)(PlaybackState state, std::string_view detail, void* user);

namespace detail {

// 15 ms linear fade-in at 48 kHz to prevent clicks/pops at stream start, station
// switches, reconnects, and sample-rate/channel transitions.
inline constexpr std::size_t kFadeInFrames = 720;

inline constexpr std::size_t kOutputRingCapacity = 48000u * 2u * 4u;  // 4.0 s stereo f32

struct Point2D {
  float l = 0.0f;
  float r = 0.0f;
};

inline constexpr const char* kUserAgent =
    "ProgressiveRadio/0.1 (+https://github.com/MaurerAnton/progressive-radio)";

inline constexpr std::int32_t kTargetSampleRate = 48000;
inline constexpr std::int32_t kTargetChannels = 2;
inline constexpr std::uint64_t kMaxWavDataBytes = 3900ull * 1024ull * 1024ull;

struct StreamContext {
  std::stop_token stop;
  bool headers_received = false;
  int status = 0;
  std::string content_type;
  std::string final_url;
  std::size_t icy_metaint = 0;
  std::string icy_name;
  std::string icy_br;
  bool stop_stream = false;
  bool peek_mode = false;
  std::vector<std::uint8_t> peek_prefix;

  pradio::stream::IcyDemuxer demuxer;
  StreamDecoder decoder;
  AudioCodec sniffed_codec = AudioCodec::unknown;
  std::vector<std::uint8_t> pre_sniff_buf;
  bool decoder_ready = false;
  bool id3_meta_emitted = false;
  std::string last_emitted_title;

  // Callbacks to engine sink
  void* engine_user = nullptr;
  PcmTapFn tap_fn = nullptr;
  MetaCallbackFn meta_fn = nullptr;
  StateCallbackFn state_fn = nullptr;
  std::atomic<std::uint64_t>* generation = nullptr;
  std::uint64_t gen = 0;

  const Station* station = nullptr;
  bool decoded_any = false;
};

void fill_track_meta(const Station& station, std::string_view raw_title, TrackMeta& meta) {
  meta.raw_title = std::string(raw_title);
  auto [artist, title] = pradio::stream::split_artist_title(raw_title);
  meta.artist = std::move(artist);
  meta.title = std::move(title);
  meta.station_name = station.name;
  meta.genre = station.tags.empty() ? std::string{} : station.tags.front();
  meta.bitrate = station.bitrate;
  meta.updated_epoch_ms = now_epoch_ms();
}

struct ResolvedSource {
  enum class Kind { direct_audio, hls, error };
  Kind kind = Kind::error;
  std::string url;
  std::string content_type;
  std::string error;
  bool resolved_from_playlist = false;
};

// Peek URL up to 1024 bytes to detect playlists or direct audio streams.
ResolvedSource probe_source(const std::string& url, std::stop_token stop) {
  ResolvedSource res;
  res.url = url;

  struct PeekState {
    std::string content_type;
    std::string final_url;
    int status = 0;
    std::vector<std::uint8_t> prefix;
    std::string error;
  } peek;

  pradio::net::HttpRequest req;
  req.method = "GET";
  req.url = url;
  req.connect_timeout_ms = 10000;
  req.read_timeout_ms = 10000;
  req.headers.emplace_back("User-Agent", kUserAgent);
  req.headers.emplace_back("Icy-MetaData", "1");

  auto on_headers = +[](const pradio::net::StreamHeaders& sh, void* user) {
    auto* st = static_cast<PeekState*>(user);
    st->status = sh.status;
    st->final_url = sh.final_url;
    if (auto it = sh.headers_lower.find("content-type"); it != sh.headers_lower.end()) {
      st->content_type = it->second;
    }
  };

  auto on_chunk = +[](std::span<const std::uint8_t> chunk, void* user) -> bool {
    auto* st = static_cast<PeekState*>(user);
    const std::size_t need = 1024 - st->prefix.size();
    const std::size_t take = std::min(need, chunk.size());
    st->prefix.insert(st->prefix.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(take));
    // Stop as soon as we have enough prefix to identify the stream type.
    return st->prefix.size() < 512;
  };

  auto stream_res = pradio::net::stream_get(req, on_headers, on_chunk, &peek, stop);
  if (stop.stop_requested()) {
    res.error = "cancelled";
    return res;
  }
  if (!stream_res && peek.status == 0) {
    res.error = stream_res.error();
    return res;
  }
  if (peek.status >= 400) {
    res.error = std::format("HTTP {}", peek.status);
    return res;
  }

  res.url = peek.final_url.empty() ? url : peek.final_url;
  res.content_type = peek.content_type;

  if (pradio::stream::looks_like_playlist(peek.content_type, res.url, peek.prefix)) {
    const std::string lower_ct = to_lower_ascii(peek.content_type);
    const std::string lower_url = to_lower_ascii(res.url);
    const bool is_hls = (lower_ct.find("mpegurl") != std::string::npos) ||
                        (lower_url.find(".m3u8") != std::string::npos);
    const AudioCodec sniffed = pradio::stream::sniff_codec(
        peek.content_type, std::span<const std::uint8_t>(peek.prefix.data(), peek.prefix.size()));
    if (is_hls || sniffed == AudioCodec::hls) {
      res.kind = ResolvedSource::Kind::hls;
      return res;
    }
    // Fetch full M3U / PLS body and extract first stream URL.
    pradio::net::HttpRequest list_req;
    list_req.method = "GET";
    list_req.url = res.url;
    list_req.headers.emplace_back("User-Agent", kUserAgent);
    auto resp = pradio::net::request(list_req, stop);
    if (!resp.error.empty() || resp.status < 200 || resp.status >= 300) {
      res.error = resp.error.empty() ? std::format("playlist HTTP {}", resp.status) : resp.error;
      return res;
    }
    std::string playlist_ct;
    if (auto it = resp.headers_lower.find("content-type"); it != resp.headers_lower.end()) {
      playlist_ct = it->second;
    }
    std::vector<pradio::playlist::PlaylistEntry> entries;
    if (resp.body.find("[playlist]") != std::string::npos ||
        resp.body.find("[Playlist]") != std::string::npos ||
        to_lower_ascii(playlist_ct).find("scpls") != std::string::npos) {
      entries = pradio::playlist::parse_pls(resp.body);
    } else {
      entries = pradio::playlist::parse_m3u(resp.body);
    }
    if (entries.empty() || entries.front().url.empty()) {
      res.error = "playlist contained no stream URLs";
      return res;
    }
    res.kind = ResolvedSource::Kind::direct_audio;
    res.url = pradio::playlist::resolve_url(res.url, entries.front().url);
    res.content_type.clear();
    res.resolved_from_playlist = true;
    return res;
  }

  res.kind = ResolvedSource::Kind::direct_audio;
  return res;
}

}  // namespace detail
using namespace detail;

// Thread-safe PCM16 WAV stream recorder supporting fixed durations (1..86400s)
// as well as unlimited recording (duration_sec == 0) with a safe 3.9 GiB RIFF cap.
class WavRecorder {
 public:
  WavRecorder() = default;
  ~WavRecorder() { stop(); }

  WavRecorder(const WavRecorder&) = delete;
  WavRecorder& operator=(const WavRecorder&) = delete;

  bool start(std::string path, std::int32_t max_duration_sec,
             std::int32_t sample_rate = kTargetSampleRate,
             std::int32_t channels = kTargetChannels) {
    std::lock_guard<std::mutex> lock(mu_);
    if (file_.is_open()) {
      finalize_locked();
    }
    if (path.empty() || sample_rate <= 0 || channels <= 0) {
      return false;
    }
    std::error_code ec;
    const auto parent = std::filesystem::path(path).parent_path();
    if (!parent.empty()) {
      std::filesystem::create_directories(parent, ec);
    }
    path_ = std::move(path);
    max_duration_sec_ = (max_duration_sec <= 0)
                            ? 0
                            : std::clamp<std::int32_t>(max_duration_sec, 1, 86400);
    sample_rate_ = sample_rate;
    channels_ = channels;
    bytes_written_ = 0;
    file_.clear();
    file_.open(path_, std::ios::binary | std::ios::trunc);
    if (!file_.is_open()) {
      path_.clear();
      return false;
    }
    write_header_locked(0);
    if (!file_.good()) {
      file_.close();
      path_.clear();
      return false;
    }
    recording_ = true;
    return true;
  }

  // Appends interleaved float32 PCM frames matching the configured rate/channels.
  // Returns true while recording stays active, false when stopped/auto-finalized.
  bool append(std::span<const float> interleaved) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!file_.is_open() || !recording_ || interleaved.empty()) {
      return recording_;
    }
    const std::size_t ch = static_cast<std::size_t>(channels_);
    const std::size_t frame_bytes = ch * sizeof(std::int16_t);
    std::size_t frames_to_write = interleaved.size() / ch;
    if (frames_to_write == 0) {
      return true;
    }

    bool reached_limit = false;
    if (max_duration_sec_ > 0) {
      const std::uint64_t max_frames =
          static_cast<std::uint64_t>(max_duration_sec_) *
          static_cast<std::uint64_t>(sample_rate_);
      const std::uint64_t cur_frames = bytes_written_ / frame_bytes;
      if (cur_frames >= max_frames) {
        finalize_locked();
        return false;
      }
      const std::uint64_t rem_frames = max_frames - cur_frames;
      if (frames_to_write >= rem_frames) {
        frames_to_write = static_cast<std::size_t>(rem_frames);
        reached_limit = true;
      }
    }

    if (bytes_written_ >= kMaxWavDataBytes) {
      finalize_locked();
      return false;
    }
    const std::uint64_t rem_bytes = kMaxWavDataBytes - bytes_written_;
    const std::uint64_t max_riff_frames = rem_bytes / frame_bytes;
    if (frames_to_write >= max_riff_frames) {
      frames_to_write = static_cast<std::size_t>(max_riff_frames);
      reached_limit = true;
    }

    const std::size_t sample_count = frames_to_write * ch;
    if (sample_count > 0) {
      std::vector<std::uint8_t> pcm_le(sample_count * 2u);
      for (std::size_t i = 0; i < sample_count; ++i) {
        const float raw = interleaved[i];
        const float clamped = std::isfinite(raw) ? std::clamp(raw, -1.0f, 1.0f) : 0.0f;
        const auto v = static_cast<std::int16_t>(std::lrintf(clamped * 32767.0f));
        const auto u = static_cast<std::uint16_t>(v);
        pcm_le[i * 2u] = static_cast<std::uint8_t>(u & 0xFFu);
        pcm_le[i * 2u + 1u] = static_cast<std::uint8_t>((u >> 8) & 0xFFu);
      }
      file_.write(reinterpret_cast<const char*>(pcm_le.data()),
                  static_cast<std::streamsize>(pcm_le.size()));
      if (!file_.good()) {
        finalize_locked();
        return false;
      }
      bytes_written_ += pcm_le.size();
    }

    if (reached_limit) {
      finalize_locked();
      return false;
    }
    return true;
  }

  void stop() {
    std::lock_guard<std::mutex> lock(mu_);
    finalize_locked();
  }

  [[nodiscard]] bool is_recording() const {
    std::lock_guard<std::mutex> lock(mu_);
    return recording_ && file_.is_open();
  }

  [[nodiscard]] std::string path() const {
    std::lock_guard<std::mutex> lock(mu_);
    return (recording_ && file_.is_open()) ? path_ : std::string{};
  }

  [[nodiscard]] std::int32_t elapsed_sec() const {
    std::lock_guard<std::mutex> lock(mu_);
    if (!recording_ || !file_.is_open() || sample_rate_ <= 0 || channels_ <= 0) {
      return 0;
    }
    const std::uint64_t frame_bytes = static_cast<std::uint64_t>(channels_) * 2u;
    const std::uint64_t frames = bytes_written_ / frame_bytes;
    return static_cast<std::int32_t>(frames / static_cast<std::uint64_t>(sample_rate_));
  }

  [[nodiscard]] std::uint64_t bytes_written() const {
    std::lock_guard<std::mutex> lock(mu_);
    return bytes_written_;
  }

 private:
  void write_header_locked(std::uint32_t data_bytes) {
    const std::uint32_t riff_size = 36u + data_bytes;
    const std::uint16_t fmt = 1u;
    const std::uint16_t ch = static_cast<std::uint16_t>(channels_);
    const std::uint32_t sr = static_cast<std::uint32_t>(sample_rate_);
    const std::uint16_t bits = 16u;
    const std::uint16_t block_align = static_cast<std::uint16_t>(ch * (bits / 8u));
    const std::uint32_t byte_rate = sr * static_cast<std::uint32_t>(block_align);

    std::array<char, 44> header{};
    std::memcpy(header.data(), "RIFF", 4);
    auto put32 = [&](std::size_t off, std::uint32_t v) {
      header[off] = static_cast<char>(v & 0xFFu);
      header[off + 1] = static_cast<char>((v >> 8) & 0xFFu);
      header[off + 2] = static_cast<char>((v >> 16) & 0xFFu);
      header[off + 3] = static_cast<char>((v >> 24) & 0xFFu);
    };
    auto put16 = [&](std::size_t off, std::uint16_t v) {
      header[off] = static_cast<char>(v & 0xFFu);
      header[off + 1] = static_cast<char>((v >> 8) & 0xFFu);
    };
    put32(4, riff_size);
    std::memcpy(header.data() + 8, "WAVEfmt ", 8);
    put32(16, 16u);
    put16(20, fmt);
    put16(22, ch);
    put32(24, sr);
    put32(28, byte_rate);
    put16(32, block_align);
    put16(34, bits);
    std::memcpy(header.data() + 36, "data", 4);
    put32(40, data_bytes);

    file_.seekp(0, std::ios::beg);
    file_.write(header.data(), static_cast<std::streamsize>(header.size()));
    file_.flush();
  }

  void finalize_locked() {
    if (file_.is_open()) {
      file_.clear();
      file_.flush();
      const std::uint32_t clamped_bytes = static_cast<std::uint32_t>(
          std::min<std::uint64_t>(bytes_written_, kMaxWavDataBytes));
      write_header_locked(clamped_bytes);
      file_.close();
    }
    recording_ = false;
  }

  mutable std::mutex mu_;
  std::ofstream file_;
  std::string path_;
  bool recording_ = false;
  std::int32_t max_duration_sec_ = 300;
  std::int32_t sample_rate_ = kTargetSampleRate;
  std::int32_t channels_ = kTargetChannels;
  std::uint64_t bytes_written_ = 0;
};

class RadioEngine {
 public:
  RadioEngine() = default;

  ~RadioEngine() { shutdown(); }

  RadioEngine(const RadioEngine&) = delete;
  RadioEngine& operator=(const RadioEngine&) = delete;

  bool init_output() {
    if (output_initialized_) {
      return true;
    }
#if defined(PRADIO_HAVE_SDL_AUDIO)
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_STREAM_ROLE, "Media");
    if (!SDL_WasInit(SDL_INIT_AUDIO)) {
      if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        return false;
      }
    }
    SDL_AudioSpec device_spec{};
    device_spec.format = SDL_AUDIO_F32;
    device_spec.channels = static_cast<int>(kTargetChannels);
    device_spec.freq = static_cast<int>(kTargetSampleRate);

    device_id_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &device_spec);
    if (device_id_ == 0) {
      return false;
    }
    if (!SDL_GetAudioDeviceFormat(device_id_, &received_spec_, nullptr)) {
      received_spec_ = device_spec;
    }

    SDL_AudioSpec src_spec{};
    src_spec.format = SDL_AUDIO_F32;
    src_spec.channels = static_cast<int>(kTargetChannels);
    src_spec.freq = static_cast<int>(kTargetSampleRate);

    radio_stream_ = SDL_CreateAudioStream(&src_spec, &received_spec_);
    announcer_stream_ = SDL_CreateAudioStream(&src_spec, &received_spec_);
    if (!radio_stream_ || !announcer_stream_) {
      if (radio_stream_) {
        SDL_DestroyAudioStream(radio_stream_);
        radio_stream_ = nullptr;
      }
      if (announcer_stream_) {
        SDL_DestroyAudioStream(announcer_stream_);
        announcer_stream_ = nullptr;
      }
      SDL_CloseAudioDevice(device_id_);
      device_id_ = 0;
      return false;
    }
    if (!SDL_BindAudioStream(device_id_, radio_stream_) ||
        !SDL_BindAudioStream(device_id_, announcer_stream_)) {
      SDL_DestroyAudioStream(radio_stream_);
      radio_stream_ = nullptr;
      SDL_DestroyAudioStream(announcer_stream_);
      announcer_stream_ = nullptr;
      SDL_CloseAudioDevice(device_id_);
      device_id_ = 0;
      return false;
    }
    SDL_ResumeAudioDevice(device_id_);
    {
      std::lock_guard<std::mutex> lock(audio_mu_);
      apply_gains_locked();
    }
    output_initialized_ = true;
    return true;
#else
    output_initialized_ = true;
    return true;
#endif
  }

  bool start_recording(std::string path, std::int32_t duration_sec) {
    return recorder_.start(std::move(path), duration_sec, kTargetSampleRate, kTargetChannels);
  }

  void stop_recording() {
    recorder_.stop();
  }

  [[nodiscard]] bool is_recording() const {
    return recorder_.is_recording();
  }

  [[nodiscard]] std::string recording_path() const {
    return recorder_.path();
  }

  [[nodiscard]] std::int32_t recording_elapsed_sec() const {
    return recorder_.elapsed_sec();
  }

  void shutdown() {
    stop_recording();
    stop_worker();
    active_codec_.store(AudioCodec::unknown, std::memory_order_relaxed);
    state_.store(PlaybackState::stopped, std::memory_order_relaxed);
    {
      std::lock_guard<std::mutex> lock(audio_mu_);
#if defined(PRADIO_HAVE_SDL_AUDIO)
      if (radio_stream_) {
        SDL_DestroyAudioStream(radio_stream_);
        radio_stream_ = nullptr;
      }
      if (announcer_stream_) {
        SDL_DestroyAudioStream(announcer_stream_);
        announcer_stream_ = nullptr;
      }
      if (converter_stream_) {
        SDL_DestroyAudioStream(converter_stream_);
        converter_stream_ = nullptr;
      }
      if (device_id_ != 0) {
        SDL_CloseAudioDevice(device_id_);
        device_id_ = 0;
      }
#else
      clear_output_ring_locked();
      clear_announcer_ring_locked();
      reset_converter_locked();
#endif
      fade_in_frames_remaining_ = kFadeInFrames;
      last_src_rate_ = 0;
      last_src_channels_ = 0;
    }
    output_initialized_ = false;
  }

  void play(const Station& station) {
    stop_worker();
    {
      std::lock_guard<std::mutex> lock(audio_mu_);
#if defined(PRADIO_HAVE_SDL_AUDIO)
      if (radio_stream_) {
        SDL_ClearAudioStream(radio_stream_);
      }
#else
      clear_output_ring_locked();
      reset_converter_locked();
#endif
      fade_in_frames_remaining_ = kFadeInFrames;
      last_src_rate_ = 0;
      last_src_channels_ = 0;
    }
    clear_capture_pcm();
    fx_processor_.reset();
    {
      std::lock_guard<std::mutex> lock(station_mu_);
      current_station_ = station;
    }
    if (!output_initialized_) {
      init_output();
    }
    const std::uint64_t gen = generation_.fetch_add(1, std::memory_order_acq_rel) + 1;
    set_state(PlaybackState::connecting, "Connecting to " + station.name);
    worker_ = std::jthread([this, gen, station](std::stop_token stop) {
      worker_main(stop, gen, station);
    });
  }

  void set_playback_speed(double speed) {
    playback_speed_.store(std::clamp(speed, 0.5, 2.0), std::memory_order_release);
  }

  [[nodiscard]] double playback_speed() const noexcept {
    return playback_speed_.load(std::memory_order_acquire);
  }

  [[nodiscard]] std::pair<float, float> audio_levels() const noexcept {
    return {level_l_.load(std::memory_order_relaxed),
            level_r_.load(std::memory_order_relaxed)};
  }

  [[nodiscard]] double current_agc_gain_db() const noexcept {
    return fx_processor_.current_agc_gain_db();
  }

  void play_local_wav(std::string path, double speed = 1.0) {
    stop_recording();
    stop_worker();
    set_playback_speed(speed);
    {
      std::lock_guard<std::mutex> lock(audio_mu_);
#if defined(PRADIO_HAVE_SDL_AUDIO)
      if (radio_stream_) {
        SDL_ClearAudioStream(radio_stream_);
      }
#else
      clear_output_ring_locked();
      reset_converter_locked();
#endif
      fade_in_frames_remaining_ = kFadeInFrames;
      last_src_rate_ = 0;
      last_src_channels_ = 0;
    }
    clear_capture_pcm();
    fx_processor_.reset();
    if (!output_initialized_) {
      init_output();
    }
    const std::uint64_t gen = generation_.fetch_add(1, std::memory_order_acq_rel) + 1;
    const std::string fname = std::filesystem::path(path).filename().string();
    active_codec_.store(AudioCodec::unknown, std::memory_order_relaxed);
    set_state(PlaybackState::buffering, "Opening recording " + fname);
    worker_ = std::jthread([this, gen, p = std::move(path), fname](std::stop_token stop) {
      local_wav_worker(stop, gen, p, fname);
    });
  }

  void play_alarm_chime(std::string label) {
    stop_recording();
    stop_worker();
    {
      std::lock_guard<std::mutex> lock(audio_mu_);
#if defined(PRADIO_HAVE_SDL_AUDIO)
      if (radio_stream_) {
        SDL_ClearAudioStream(radio_stream_);
      }
#else
      clear_output_ring_locked();
      reset_converter_locked();
#endif
      fade_in_frames_remaining_ = kFadeInFrames;
      last_src_rate_ = 0;
      last_src_channels_ = 0;
    }
    if (!output_initialized_) {
      init_output();
    }
    const std::uint64_t gen = generation_.fetch_add(1, std::memory_order_acq_rel) + 1;
    active_codec_.store(AudioCodec::unknown, std::memory_order_relaxed);
    set_state(PlaybackState::playing,
              label.empty() ? "Alarm chime (offline fallback)" : ("Alarm: " + label));
    worker_ = std::jthread([this, gen](std::stop_token stop) {
      alarm_chime_worker(stop, gen);
    });
  }

  void stop() {
    stop_recording();
    generation_.fetch_add(1, std::memory_order_acq_rel);
    stop_worker();
    clear_announcer_audio();
    level_l_.store(0.0f, std::memory_order_relaxed);
    level_r_.store(0.0f, std::memory_order_relaxed);
    {
      std::lock_guard<std::mutex> lock(audio_mu_);
#if defined(PRADIO_HAVE_SDL_AUDIO)
      if (radio_stream_) {
        SDL_ClearAudioStream(radio_stream_);
      }
      if (announcer_stream_) {
        SDL_ClearAudioStream(announcer_stream_);
      }
#else
      clear_output_ring_locked();
      clear_announcer_ring_locked();
      reset_converter_locked();
#endif
      fade_in_frames_remaining_ = kFadeInFrames;
      last_src_rate_ = 0;
      last_src_channels_ = 0;
    }
    active_codec_.store(AudioCodec::unknown, std::memory_order_relaxed);
    set_state(PlaybackState::stopped, "Stopped");
  }

  void set_volume(float vol) {
    const float clamped = std::clamp(vol, 0.0f, 1.5f);
    std::lock_guard<std::mutex> lock(audio_mu_);
    {
      std::lock_guard<std::mutex> glock(gain_mu_);
      volume_ = clamped;
    }
    apply_gains_locked();
  }

  void set_muted(bool muted) {
    std::lock_guard<std::mutex> lock(audio_mu_);
    {
      std::lock_guard<std::mutex> glock(gain_mu_);
      muted_ = muted;
    }
    apply_gains_locked();
  }

  void set_audio_fx(const AudioFxConfig& cfg, double station_gain_db = 0.0) {
    fx_processor_.configure(cfg, station_gain_db, kTargetSampleRate);
  }

  void set_ducking(bool active, float duck_ratio) {
    std::lock_guard<std::mutex> lock(audio_mu_);
    {
      std::lock_guard<std::mutex> glock(gain_mu_);
      duck_active_ = active;
      duck_ratio_ = std::clamp(duck_ratio, 0.0f, 1.0f);
    }
    apply_gains_locked();
  }

  void set_buffer_ms(std::int32_t ms) {
    buffer_ms_.store(std::clamp(ms, 250, 3000), std::memory_order_relaxed);
  }

  void set_auto_reconnect(bool enabled) {
    auto_reconnect_.store(enabled, std::memory_order_relaxed);
  }

  std::size_t pull_output_pcm(std::span<float> dst) {
#if defined(PRADIO_HAVE_SDL_AUDIO)
    (void)dst;
    return 0;
#else
    if (dst.empty()) {
      return 0;
    }
    std::lock_guard<std::mutex> lock(audio_mu_);
    const std::size_t to_read = std::min(dst.size(), output_ring_count_);
    const std::size_t ring_cap = output_ring_.size();
    for (std::size_t i = 0; i < to_read; ++i) {
      dst[i] = output_ring_[output_ring_read_pos_];
      output_ring_read_pos_ = (output_ring_read_pos_ + 1) % ring_cap;
    }
    output_ring_count_ -= to_read;
    if (output_ring_count_ == 0) {
      output_ring_read_pos_ = 0;
    }

    if (to_read > 0 && announcer_ring_count_ > 0) {
      float ann_gain = 1.0f;
      {
        std::lock_guard<std::mutex> glock(gain_mu_);
        ann_gain = muted_ ? 0.0f : volume_;
      }
      const std::size_t ann_cap = announcer_ring_.size();
      const std::size_t ann_read = std::min(to_read, announcer_ring_count_);
      for (std::size_t i = 0; i < ann_read; ++i) {
        dst[i] += announcer_ring_[announcer_ring_read_pos_] * ann_gain;
        announcer_ring_read_pos_ = (announcer_ring_read_pos_ + 1) % ann_cap;
      }
      announcer_ring_count_ -= ann_read;
      if (announcer_ring_count_ == 0) {
        announcer_ring_read_pos_ = 0;
      }
    }

    if (to_read < dst.size()) {
      std::fill(dst.begin() + static_cast<std::ptrdiff_t>(to_read), dst.end(), 0.0f);
    }
    return to_read;
#endif
  }

  std::vector<float> capture_recent_mono_pcm(std::int32_t seconds,
                                             std::int32_t& out_sample_rate) const {
    out_sample_rate = kCaptureSampleRate;
    const std::int32_t clamped_seconds = std::clamp(seconds, 1, 10);
    std::lock_guard<std::mutex> lock(capture_mu_);
    if (capture_count_ == 0) {
      return {};
    }
    const std::size_t want = std::min<std::size_t>(
        capture_count_, static_cast<std::size_t>(clamped_seconds) *
                            static_cast<std::size_t>(kCaptureSampleRate));
    if (want == 0) {
      return {};
    }
    std::vector<float> out;
    out.reserve(want);
    const std::size_t start =
        (capture_write_pos_ + kCaptureMaxSamples - want) % kCaptureMaxSamples;
    const std::size_t first_part = std::min(want, kCaptureMaxSamples - start);
    out.insert(out.end(),
               capture_ring_.begin() + static_cast<std::ptrdiff_t>(start),
               capture_ring_.begin() + static_cast<std::ptrdiff_t>(start + first_part));
    if (first_part < want) {
      out.insert(out.end(), capture_ring_.begin(),
                 capture_ring_.begin() + static_cast<std::ptrdiff_t>(want - first_part));
    }
    return out;
  }

  void push_announcer_pcm(std::span<const float> samples, std::int32_t sample_rate, std::int32_t channels) {
    if (samples.empty() || sample_rate <= 0 || channels <= 0) {
      return;
    }
    if (!output_initialized_) {
      (void)init_output();
    }
#if defined(PRADIO_HAVE_SDL_AUDIO)
    std::vector<float> converted;
    convert_to_target(samples, sample_rate, channels, converted);
    if (converted.empty()) {
      return;
    }
    std::lock_guard<std::mutex> lock(audio_mu_);
    apply_gains_locked();
    if (announcer_stream_) {
      SDL_PutAudioStreamData(announcer_stream_, converted.data(),
                             static_cast<int>(converted.size() * sizeof(float)));
    } else if (radio_stream_) {
      SDL_PutAudioStreamData(radio_stream_, converted.data(),
                             static_cast<int>(converted.size() * sizeof(float)));
    }
#else
    std::lock_guard<std::mutex> lock(audio_mu_);
    apply_gains_locked();
    std::vector<float> converted;
    convert_to_target_locked(samples, sample_rate, channels, converted);
    if (converted.empty()) {
      return;
    }
    const std::size_t ring_cap = announcer_ring_.size();
    if (announcer_ring_count_ + converted.size() > ring_cap) {
      const std::size_t overflow =
          announcer_ring_count_ + converted.size() - ring_cap;
      const std::size_t drop = std::min(overflow, announcer_ring_count_);
      announcer_ring_read_pos_ = (announcer_ring_read_pos_ + drop) % ring_cap;
      announcer_ring_count_ -= drop;
    }
    for (const float sample : converted) {
      const std::size_t pos =
          (announcer_ring_read_pos_ + announcer_ring_count_) % ring_cap;
      announcer_ring_[pos] = sample;
      ++announcer_ring_count_;
    }
#endif
  }

  void clear_announcer_audio() {
    std::lock_guard<std::mutex> lock(audio_mu_);
#if defined(PRADIO_HAVE_SDL_AUDIO)
    if (announcer_stream_) {
      SDL_ClearAudioStream(announcer_stream_);
    }
#else
    clear_announcer_ring_locked();
#endif
  }

  void set_callbacks(PcmTapFn tap, MetaCallbackFn meta, StateCallbackFn state, void* user) {
    std::lock_guard<std::mutex> lock(cb_mu_);
    tap_fn_ = tap;
    meta_fn_ = meta;
    state_fn_ = state;
    cb_user_ = user;
  }

  PlaybackState state() const noexcept { return state_.load(std::memory_order_acquire); }

  std::string status_detail() const {
    std::lock_guard<std::mutex> lock(status_mu_);
    return status_detail_;
  }

  AudioCodec active_codec() const noexcept { return active_codec_.load(std::memory_order_acquire); }

 private:
  void stop_worker() {
    if (worker_.joinable()) {
      worker_.request_stop();
      worker_.join();
    }
  }

  void set_state(PlaybackState s, std::string_view detail) {
    {
      std::lock_guard<std::mutex> lock(status_mu_);
      if (state_.load(std::memory_order_acquire) == s && status_detail_ == detail) {
        return;
      }
      status_detail_.assign(detail);
      state_.store(s, std::memory_order_release);
    }
    std::string detail_copy(detail);
    StateCallbackFn fn = nullptr;
    void* user = nullptr;
    {
      std::lock_guard<std::mutex> lock(cb_mu_);
      fn = state_fn_;
      user = cb_user_;
    }
    if (fn) {
      fn(s, detail_copy, user);
    }
  }

  void emit_meta(const TrackMeta& meta) {
    MetaCallbackFn fn = nullptr;
    void* user = nullptr;
    {
      std::lock_guard<std::mutex> lock(cb_mu_);
      fn = meta_fn_;
      user = cb_user_;
    }
    if (fn) {
      fn(meta, user);
    }
  }

  void emit_tap(std::span<const float> interleaved, std::int32_t rate, std::int32_t channels) {
    PcmTapFn fn = nullptr;
    void* user = nullptr;
    {
      std::lock_guard<std::mutex> lock(cb_mu_);
      fn = tap_fn_;
      user = cb_user_;
    }
    if (fn) {
      fn(interleaved, rate, channels, user);
    }
  }

#if defined(PRADIO_HAVE_SDL_AUDIO)
  void convert_to_target(std::span<const float> samples, std::int32_t src_rate,
                         std::int32_t src_channels, std::vector<float>& out) {
    if (src_rate == kTargetSampleRate && src_channels == kTargetChannels) {
      out.assign(samples.begin(), samples.end());
      return;
    }
    std::lock_guard<std::mutex> lock(audio_mu_);
    if (!converter_stream_) {
      const SDL_AudioSpec dst_spec{SDL_AUDIO_F32, static_cast<int>(kTargetChannels),
                                   static_cast<int>(kTargetSampleRate)};
      converter_stream_ = SDL_CreateAudioStream(nullptr, &dst_spec);
    }
    if (converter_stream_) {
      const SDL_AudioSpec src_spec{SDL_AUDIO_F32, static_cast<int>(src_channels),
                                   static_cast<int>(src_rate)};
      SDL_SetAudioStreamFormat(converter_stream_, &src_spec, nullptr);
      SDL_PutAudioStreamData(converter_stream_, samples.data(),
                             static_cast<int>(samples.size() * sizeof(float)));
      const int avail = SDL_GetAudioStreamAvailable(converter_stream_);
      if (avail > 0) {
        out.resize(static_cast<std::size_t>(avail) / sizeof(float));
        SDL_GetAudioStreamData(converter_stream_, out.data(), avail);
      }
    }
    if (out.empty()) {
      out.assign(samples.begin(), samples.end());
    }
  }
#endif

  void apply_gains_locked() {
    float radio_gain = 1.0f;
    float ann_gain = 1.0f;
    {
      std::lock_guard<std::mutex> glock(gain_mu_);
      const float base = muted_ ? 0.0f : volume_;
      radio_gain = base * (duck_active_ ? duck_ratio_ : 1.0f);
      ann_gain = base;
    }
#if defined(PRADIO_HAVE_SDL_AUDIO)
    if (radio_stream_) {
      SDL_SetAudioStreamGain(radio_stream_, radio_gain);
    }
    if (announcer_stream_) {
      SDL_SetAudioStreamGain(announcer_stream_, ann_gain);
    }
#else
    (void)radio_gain;
    (void)ann_gain;
#endif
  }

  void push_radio_pcm(std::span<const float> samples, std::int32_t rate, std::int32_t channels) {
    emit_tap(samples, rate, channels);
    if (rate > 0 && channels > 0 && !samples.empty()) {
      append_capture_pcm(samples, rate, channels);
    }
#if defined(PRADIO_HAVE_SDL_AUDIO)
    std::vector<float> stereo;
    convert_to_target(samples, rate, channels, stereo);
    if (stereo.empty()) {
      return;
    }
    // Record normalized 48 kHz stereo PCM before user EQ/DRC coloring so
    // recordings stay clean and mid-stream rate/channel transitions never drop audio.
    if (recorder_.is_recording()) {
      (void)recorder_.append(stereo);
    }
    fx_processor_.process_interleaved_stereo(stereo);
    update_audio_levels(stereo);
    std::lock_guard<std::mutex> lock(audio_mu_);
    pump_mixed_locked(&stereo, rate, channels);
#else
    std::vector<float> stereo;
    {
      std::lock_guard<std::mutex> lock(audio_mu_);
      convert_to_target_locked(samples, rate, channels, stereo);
    }
    if (stereo.empty()) {
      return;
    }
    if (recorder_.is_recording()) {
      (void)recorder_.append(stereo);
    }
    fx_processor_.process_interleaved_stereo(stereo);
    update_audio_levels(stereo);
    {
      std::lock_guard<std::mutex> lock(audio_mu_);
      pump_mixed_locked(&stereo, rate, channels);
    }
#endif
  }

  static void apply_linear_fade_in(std::vector<float>& stereo,
                                   std::size_t& fade_frames_remaining) {
    if (fade_frames_remaining == 0 || stereo.empty()) {
      return;
    }
    const std::size_t ch = static_cast<std::size_t>(kTargetChannels);
    const std::size_t frames = stereo.size() / ch;
    const std::size_t run = std::min(frames, fade_frames_remaining);
    const float total_frames = static_cast<float>(kFadeInFrames);
    const std::size_t start_done =
        static_cast<std::size_t>(kFadeInFrames) - fade_frames_remaining;
    for (std::size_t f = 0; f < run; ++f) {
      const float gain =
          static_cast<float>(start_done + f + 1) / total_frames;
      const std::size_t base = f * ch;
      for (std::size_t c = 0; c < ch; ++c) {
        stereo[base + c] *= gain;
      }
    }
    fade_frames_remaining -= run;
  }

#if !defined(PRADIO_HAVE_SDL_AUDIO)
  void clear_output_ring_locked() {
    output_ring_read_pos_ = 0;
    output_ring_count_ = 0;
  }

  void clear_announcer_ring_locked() {
    announcer_ring_read_pos_ = 0;
    announcer_ring_count_ = 0;
  }

  void reset_converter_locked() {
    conv_have_prev_ = false;
    conv_prev_ = Point2D{};
    conv_phase_ = 0.0;
  }

  void convert_to_target_locked(std::span<const float> samples,
                                std::int32_t src_rate,
                                std::int32_t src_channels,
                                std::vector<float>& out) {
    if (src_rate == kTargetSampleRate && src_channels == kTargetChannels) {
      out.assign(samples.begin(), samples.end());
      return;
    }
    if (samples.empty() || src_rate <= 0 || src_channels <= 0) {
      out.clear();
      return;
    }
    const std::size_t src_ch = static_cast<std::size_t>(src_channels);
    const std::size_t frames = samples.size() / src_ch;
    if (frames == 0) {
      out.clear();
      return;
    }
    auto stereo_at = [&](std::size_t frame, float& l, float& r) {
      const float* p = samples.data() + frame * src_ch;
      if (src_channels == 1) {
        l = p[0];
        r = p[0];
      } else {
        l = p[0];
        r = p[1];
      }
    };
    out.clear();
    out.reserve(
        frames * static_cast<std::size_t>(kTargetSampleRate) /
            static_cast<std::size_t>(src_rate) * 2 + 4);
    if (src_rate == kTargetSampleRate) {
      for (std::size_t i = 0; i < frames; ++i) {
        float l = 0.0f;
        float r = 0.0f;
        stereo_at(i, l, r);
        out.push_back(l);
        out.push_back(r);
      }
      return;
    }
    const double step =
        static_cast<double>(src_rate) / static_cast<double>(kTargetSampleRate);
    for (std::size_t i = 0; i < frames; ++i) {
      float cur_l = 0.0f;
      float cur_r = 0.0f;
      stereo_at(i, cur_l, cur_r);
      if (!conv_have_prev_) {
        conv_prev_ = Point2D{cur_l, cur_r};
        conv_have_prev_ = true;
        conv_phase_ = step;
        continue;
      }
      while (conv_phase_ <= 1.0) {
        const float frac = static_cast<float>(conv_phase_);
        out.push_back(conv_prev_.l + (cur_l - conv_prev_.l) * frac);
        out.push_back(conv_prev_.r + (cur_r - conv_prev_.r) * frac);
        conv_phase_ += step;
      }
      conv_phase_ -= 1.0;
      conv_prev_ = Point2D{cur_l, cur_r};
    }
  }
#endif

  void pump_mixed_locked(const std::vector<float>* radio_stereo,
                         std::int32_t src_rate,
                         std::int32_t src_channels) {
    // SDL applies stream gain at mix time, so volume, mute, and ducking take
    // effect in 0 ms even when PCM is already buffered in the stream queue.
    apply_gains_locked();

    if (!radio_stereo || radio_stereo->empty()) {
      return;
    }

    if (last_src_rate_ != 0 &&
        (src_rate != last_src_rate_ || src_channels != last_src_channels_)) {
      fade_in_frames_remaining_ = kFadeInFrames;
    }
    last_src_rate_ = src_rate;
    last_src_channels_ = src_channels;

#if defined(PRADIO_HAVE_SDL_AUDIO)
    if (radio_stream_) {
      // Non-destructive backpressure: never clear/cut queued PCM on overflow.
      // Only guard against catastrophic runaway memory in the SDL queue.
      constexpr int kBytesPerMs =
          kTargetSampleRate * kTargetChannels * static_cast<int>(sizeof(float)) / 1000;
      const int emergency_max_bytes = 12000 * kBytesPerMs;
      if (SDL_GetAudioStreamQueued(radio_stream_) > emergency_max_bytes) {
        SDL_ClearAudioStream(radio_stream_);
        fade_in_frames_remaining_ = kFadeInFrames;
      }
      if (fade_in_frames_remaining_ > 0) {
        std::vector<float> faded = *radio_stereo;
        apply_linear_fade_in(faded, fade_in_frames_remaining_);
        SDL_PutAudioStreamData(radio_stream_, faded.data(),
                               static_cast<int>(faded.size() * sizeof(float)));
      } else {
        SDL_PutAudioStreamData(radio_stream_, radio_stereo->data(),
                               static_cast<int>(radio_stereo->size() * sizeof(float)));
      }
    }
#else
    std::vector<float> processed = *radio_stereo;
    float radio_gain = 1.0f;
    {
      std::lock_guard<std::mutex> glock(gain_mu_);
      radio_gain = muted_ ? 0.0f : volume_ * (duck_active_ ? duck_ratio_ : 1.0f);
    }
    apply_linear_fade_in(processed, fade_in_frames_remaining_);
    const std::size_t ring_cap = output_ring_.size();
    if (processed.size() >= ring_cap) {
      // Preserve only the newest full ring capacity to avoid unbounded growth.
      const std::size_t skip = processed.size() - ring_cap;
      output_ring_read_pos_ = 0;
      output_ring_count_ = 0;
      for (std::size_t i = skip; i < processed.size(); ++i) {
        output_ring_[output_ring_count_++] = processed[i] * radio_gain;
      }
      return;
    }
    if (output_ring_count_ + processed.size() > ring_cap) {
      const std::size_t drop =
          output_ring_count_ + processed.size() - ring_cap;
      output_ring_read_pos_ = (output_ring_read_pos_ + drop) % ring_cap;
      output_ring_count_ -= drop;
    }
    for (const float sample : processed) {
      const std::size_t pos =
          (output_ring_read_pos_ + output_ring_count_) % ring_cap;
      output_ring_[pos] = sample * radio_gain;
      ++output_ring_count_;
    }
#endif
  }

  void throttle_if_queue_high(std::stop_token stop, std::uint64_t gen) {
    const std::int32_t clamped_buf_ms =
        std::clamp(buffer_ms_.load(std::memory_order_relaxed), 250, 3000);
    constexpr std::size_t kBytesPerMs =
        static_cast<std::size_t>(kTargetSampleRate * kTargetChannels) *
        sizeof(float) / 1000u;
    const std::size_t target_bytes =
        static_cast<std::size_t>(clamped_buf_ms) * kBytesPerMs;

    for (;;) {
      if (stop.stop_requested() ||
          generation_.load(std::memory_order_acquire) != gen) {
        return;
      }
      bool over_target = false;
      {
        std::lock_guard<std::mutex> lock(audio_mu_);
#if defined(PRADIO_HAVE_SDL_AUDIO)
        if (radio_stream_) {
          const auto queued = SDL_GetAudioStreamQueued(radio_stream_);
          over_target =
              queued > 0 && static_cast<std::size_t>(queued) > target_bytes;
        }
#else
        over_target = output_ring_count_ * sizeof(float) > target_bytes;
#endif
      }
      if (!over_target) {
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }

  void append_capture_pcm(std::span<const float> samples, std::int32_t rate, std::int32_t channels) {
    const std::size_t frames = samples.size() / static_cast<std::size_t>(channels);
    if (frames == 0) {
      return;
    }
    auto mono_at = [&](std::size_t frame) -> float {
      const float* p = samples.data() + frame * static_cast<std::size_t>(channels);
      if (channels == 1) {
        return p[0];
      }
      float sum = 0.0f;
      for (std::int32_t c = 0; c < channels; ++c) {
        sum += p[c];
      }
      return sum / static_cast<float>(channels);
    };

    std::vector<float> resampled;
    resampled.reserve(
        frames * static_cast<std::size_t>(kCaptureSampleRate) /
            static_cast<std::size_t>(rate) + 2);

    std::lock_guard<std::mutex> lock(capture_mu_);
    if (rate == kCaptureSampleRate) {
      capture_phase_ = 0.0;
      for (std::size_t i = 0; i < frames; ++i) {
        resampled.push_back(mono_at(i));
      }
    } else {
      const double step =
          static_cast<double>(rate) / static_cast<double>(kCaptureSampleRate);
      double pos = capture_phase_;
      while (pos < static_cast<double>(frames)) {
        const auto idx = static_cast<std::size_t>(pos);
        const double frac = pos - static_cast<double>(idx);
        const float s0 = mono_at(idx);
        const float s1 = (idx + 1 < frames) ? mono_at(idx + 1) : s0;
        resampled.push_back(
            static_cast<float>(s0 + (s1 - s0) * static_cast<float>(frac)));
        pos += step;
      }
      capture_phase_ = pos - static_cast<double>(frames);
      if (capture_phase_ < 0.0) {
        capture_phase_ = 0.0;
      }
    }
    for (const float sample : resampled) {
      capture_ring_[capture_write_pos_] = sample;
      capture_write_pos_ = (capture_write_pos_ + 1) % kCaptureMaxSamples;
    }
    capture_count_ = std::min(kCaptureMaxSamples, capture_count_ + resampled.size());
  }

  void clear_capture_pcm() {
    std::lock_guard<std::mutex> lock(capture_mu_);
    capture_write_pos_ = 0;
    capture_count_ = 0;
    capture_phase_ = 0.0;
  }

  void maybe_emit_id3_metadata(const Station& station,
                               std::span<const std::uint8_t> bytes,
                               std::string& last_title) {
    const auto id3 = pradio::stream::parse_id3v2_metadata(bytes);
    if (!id3 || id3->stream_title.empty() || id3->stream_title == last_title) {
      return;
    }
    last_title = id3->stream_title;
    TrackMeta meta;
    fill_track_meta(station, id3->stream_title, meta);
    if (!id3->artist.empty()) meta.artist = id3->artist;
    if (!id3->title.empty()) meta.title = id3->title;
    emit_meta(meta);
  }

  void process_audio_bytes(const Station& station, StreamContext& ctx,
                           std::span<const std::uint8_t> audio_bytes) {
    if (audio_bytes.empty()) {
      return;
    }
    if (!ctx.decoder_ready) {
      ctx.pre_sniff_buf.insert(ctx.pre_sniff_buf.end(), audio_bytes.begin(), audio_bytes.end());
      std::size_t fallback_cap = 4096u;
      if (const auto id3_sz = pradio::stream::id3v2_total_size(ctx.pre_sniff_buf)) {
        fallback_cap = std::clamp<std::size_t>(*id3_sz + 64u, 4096u, 65536u);
        if (!ctx.id3_meta_emitted && ctx.pre_sniff_buf.size() >= *id3_sz) {
          ctx.id3_meta_emitted = true;
          maybe_emit_id3_metadata(station, ctx.pre_sniff_buf, ctx.last_emitted_title);
        }
      }
      if (ctx.pre_sniff_buf.size() >= 64) {
        ctx.sniffed_codec = pradio::stream::sniff_codec(
            ctx.content_type,
            std::span<const std::uint8_t>(ctx.pre_sniff_buf.data(), ctx.pre_sniff_buf.size()));
        if (ctx.sniffed_codec != AudioCodec::unknown &&
            ctx.sniffed_codec != AudioCodec::hls) {
          ctx.decoder.reset(ctx.sniffed_codec);
          ctx.decoder_ready = true;
          active_codec_.store(ctx.sniffed_codec, std::memory_order_release);
          ctx.decoder.feed(ctx.pre_sniff_buf);
          ctx.pre_sniff_buf.clear();
        } else if (ctx.pre_sniff_buf.size() >= fallback_cap) {
          // Fallback default to MP3 if signature never matched.
          ctx.sniffed_codec = AudioCodec::mp3;
          ctx.decoder.reset(AudioCodec::mp3);
          ctx.decoder_ready = true;
          active_codec_.store(AudioCodec::mp3, std::memory_order_release);
          ctx.decoder.feed(ctx.pre_sniff_buf);
          ctx.pre_sniff_buf.clear();
        }
      }
      return;
    }

    if (audio_bytes.size() >= 10 && audio_bytes[0] == 'I' &&
        audio_bytes[1] == 'D' && audio_bytes[2] == '3') {
      maybe_emit_id3_metadata(station, audio_bytes, ctx.last_emitted_title);
    }

    ctx.decoder.feed(audio_bytes);
    auto chunks = ctx.decoder.decode_available();
    for (const auto& chunk : chunks) {
      if (chunk.samples.empty() || chunk.channels <= 0 || chunk.sample_rate <= 0) {
        continue;
      }
      ctx.decoded_any = true;
      if (state_.load(std::memory_order_relaxed) != PlaybackState::playing) {
        set_state(PlaybackState::playing, "Streaming " + station.name);
      }
      push_radio_pcm(chunk.samples, chunk.sample_rate, chunk.channels);
      throttle_if_queue_high(ctx.stop, ctx.gen);
    }
  }

  void handle_icy_metadata(const Station& station, StreamContext& ctx,
                           const pradio::stream::IcyMetadata& icy) {
    if (icy.stream_title.empty()) {
      return;
    }
    TrackMeta meta;
    fill_track_meta(station, icy.stream_title, meta);
    emit_meta(meta);
  }

  void run_direct_stream(const Station& station, const std::string& url,
                         const std::string& known_ct, std::stop_token stop,
                         std::uint64_t gen) {
    std::int32_t backoff_ms = 1000;
    bool ever_decoded = false;
    int consecutive_failures = 0;
    std::string last_error = "Stream unavailable";

    while (!stop.stop_requested() && generation_.load(std::memory_order_acquire) == gen) {
      StreamContext ctx;
      ctx.stop = stop;
      ctx.content_type = known_ct;
      ctx.station = &station;
      ctx.engine_user = this;
      ctx.generation = &generation_;
      ctx.gen = gen;

      if (backoff_ms > 1000) {
        set_state(PlaybackState::buffering, std::format("Reconnecting to {} ({} ms)", station.name, backoff_ms));
      }

      pradio::net::HttpRequest req;
      req.method = "GET";
      req.url = url;
      req.connect_timeout_ms = 10000;
      req.read_timeout_ms = 15000;
      req.headers.emplace_back("User-Agent", kUserAgent);
      req.headers.emplace_back("Icy-MetaData", "1");

      auto on_headers = +[](const pradio::net::StreamHeaders& sh, void* user) {
        auto* c = static_cast<StreamContext*>(user);
        c->headers_received = true;
        c->status = sh.status;
        c->final_url = sh.final_url;
        if (auto it = sh.headers_lower.find("content-type"); it != sh.headers_lower.end()) {
          c->content_type = it->second;
        } else if (c->content_type.empty()) {
          auto l1 = sh.headers_lower.find("icy-description");
          if (l1 != sh.headers_lower.end()) {
            c->content_type = l1->second;
          }
        }
        if (auto it = sh.headers_lower.find("icy-metaint"); it != sh.headers_lower.end()) {
          std::size_t v = 0;
          const auto [ptr, ec] = std::from_chars(it->second.data(),
                                                 it->second.data() + it->second.size(), v);
          if (ec == std::errc{} && ptr == it->second.data() + it->second.size() && v > 0) {
            c->icy_metaint = v;
          }
        }
        if (auto it = sh.headers_lower.find("icy-name"); it != sh.headers_lower.end()) {
          c->icy_name = it->second;
        }
        if (auto it = sh.headers_lower.find("icy-br"); it != sh.headers_lower.end()) {
          c->icy_br = it->second;
        }
        c->demuxer.reset(c->icy_metaint);
      };

      auto on_chunk = +[](std::span<const std::uint8_t> bytes, void* user) -> bool {
        auto* c = static_cast<StreamContext*>(user);
        if (c->stop.stop_requested() || c->stop_stream) {
          return false;
        }
        auto fed = c->demuxer.feed(bytes);
        for (const auto& meta_ev : fed.metadata_events) {
          if (auto* engine = static_cast<RadioEngine*>(c->engine_user)) {
            engine->handle_icy_metadata(*c->station, *c, meta_ev);
          }
        }
        if (!fed.audio_bytes.empty()) {
          if (auto* engine = static_cast<RadioEngine*>(c->engine_user)) {
            engine->process_audio_bytes(*c->station,
                                        *c,
                                        std::span<const std::uint8_t>(fed.audio_bytes.data(),
                                                                      fed.audio_bytes.size()));
          }
        }
        return !(c->stop.stop_requested() ||
                 (c->generation && c->generation->load(std::memory_order_acquire) != c->gen));
      };

      auto result = pradio::net::stream_get(req, on_headers, on_chunk, &ctx, stop);
      if (stop.stop_requested() || generation_.load(std::memory_order_acquire) != gen) {
        break;
      }

      if (ctx.decoded_any) {
        ever_decoded = true;
        consecutive_failures = 0;
      }

      if (ctx.headers_received && ctx.status >= 400 && ctx.status != 429) {
        last_error = std::format("HTTP {}", ctx.status);
        set_state(PlaybackState::error, last_error);
        break;
      }

      if (!result && !result.error().empty()) {
        last_error = result.error();
      } else if (ctx.status >= 400) {
        last_error = std::format("HTTP {}", ctx.status);
      } else if (!ctx.decoded_any) {
        last_error = "Stream produced no audio";
      } else if (!result) {
        last_error = "Stream ended";
      }

      if (!ever_decoded) {
        ++consecutive_failures;
      }

      if (!auto_reconnect_.load(std::memory_order_relaxed)) {
        set_state(PlaybackState::error, last_error);
        break;
      }

      if (!ever_decoded && consecutive_failures >= 3) {
        set_state(PlaybackState::error, last_error);
        break;
      }

      if (!result) {
        set_state(PlaybackState::buffering,
                  std::format("Stream error: {}", result.error()));
      } else {
        set_state(PlaybackState::buffering, "Stream ended; reconnecting");
      }
      {
        // Arm a smooth de-click fade-in for the reconnected stream.
        std::lock_guard<std::mutex> lock(audio_mu_);
        fade_in_frames_remaining_ = kFadeInFrames;
        last_src_rate_ = 0;
        last_src_channels_ = 0;
      }

      // Exponential backoff capped at 15s, sleeping interruptively via stop_token.
      const auto sleep_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(backoff_ms);
      while (std::chrono::steady_clock::now() < sleep_until) {
        if (stop.stop_requested() || generation_.load(std::memory_order_acquire) != gen) {
          return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
      }
      backoff_ms = std::min<std::int32_t>(backoff_ms * 2, 15000);
    }
  }

  void run_hls_stream(const Station& station, std::string playlist_url,
                      std::stop_token stop, std::uint64_t gen) {
    std::uint64_t last_seq = 0;
    std::uint64_t first_seq = 0;
    bool have_seq = false;
    bool codec_detected = false;
    AudioCodec elem_codec = AudioCodec::unknown;
    StreamDecoder decoder;
    pradio::playlist::MpegTsAudioDemuxer ts_demuxer;
    std::string last_hls_id3_title;
    std::int32_t backoff_ms = 1000;

    auto fetch_text = [&](const std::string& u) -> std::string {
      pradio::net::HttpRequest req;
      req.method = "GET";
      req.url = u;
      req.connect_timeout_ms = 10000;
      req.read_timeout_ms = 12000;
      req.headers.emplace_back("User-Agent", kUserAgent);
      auto resp = pradio::net::request(req, stop);
      if (!resp.error.empty() || resp.status < 200 || resp.status >= 300) {
        return {};
      }
      return resp.body;
    };

    while (!stop.stop_requested() && generation_.load(std::memory_order_acquire) == gen) {
      std::string text = fetch_text(playlist_url);
      if (text.empty()) {
        set_state(PlaybackState::buffering, "Retrying HLS playlist");
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(backoff_ms);
        while (std::chrono::steady_clock::now() < until) {
          if (stop.stop_requested() || generation_.load(std::memory_order_acquire) != gen) {
            return;
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        backoff_ms = std::min<std::int32_t>(backoff_ms * 2, 15000);
        continue;
      }
      backoff_ms = 1000;

      auto hls = pradio::playlist::parse_hls(text, playlist_url);

      if (hls.is_master && !hls.variants.empty()) {
        // Choose highest bandwidth variant.
        const auto best = std::ranges::max_element(
            hls.variants, [](const auto& a, const auto& b) { return a.bandwidth < b.bandwidth; });
        if (best != hls.variants.end() && !best->uri.empty()) {
          playlist_url = pradio::playlist::resolve_url(playlist_url, best->uri);
          continue;
        }
      }

      // Determine media sequences.
      if (!hls.segments.empty()) {
        if (!hls.segments.front().sequence && hls.media_sequence > 0) {
          for (std::size_t i = 0; i < hls.segments.size(); ++i) {
            hls.segments[i].sequence = hls.media_sequence + i;
          }
        } else if (first_seq == 0 && hls.segments.front().sequence == 0) {
          for (std::size_t i = 0; i < hls.segments.size(); ++i) {
            hls.segments[i].sequence = i + 1;
          }
        }

        for (const auto& seg : hls.segments) {
          if (have_seq && seg.sequence <= last_seq) {
            continue;
          }
          if (stop.stop_requested() || generation_.load(std::memory_order_acquire) != gen) {
            return;
          }
          const std::string seg_url = pradio::playlist::resolve_url(playlist_url, seg.uri);

          std::vector<std::uint8_t> seg_bytes;
          pradio::net::HttpRequest sreq;
          sreq.method = "GET";
          sreq.url = seg_url;
          sreq.headers.emplace_back("User-Agent", kUserAgent);
          auto resp = pradio::net::request(sreq, stop);
          if (resp.error.empty() && resp.status >= 200 && resp.status < 300) {
            seg_bytes.assign(resp.body.begin(), resp.body.end());
          }
          if (seg_bytes.empty()) {
            continue;
          }

          last_seq = seg.sequence;
          have_seq = true;

          // Check if MPEG-TS (0x47 sync byte) or direct audio segment.
          const bool is_ts = seg_bytes.size() >= 188 && seg_bytes[0] == 0x47 &&
                             (seg_bytes.size() < 376 || seg_bytes[188] == 0x47);
          std::span<const std::uint8_t> elem_span;
          std::vector<std::uint8_t> extracted;
          if (is_ts) {
            extracted = ts_demuxer.push(std::span<const std::uint8_t>(seg_bytes.data(), seg_bytes.size()));
            elem_span = std::span<const std::uint8_t>(extracted.data(), extracted.size());
            if (elem_codec == AudioCodec::unknown && ts_demuxer.detected_codec() != AudioCodec::unknown) {
              elem_codec = ts_demuxer.detected_codec();
            }
          } else {
            elem_span = std::span<const std::uint8_t>(seg_bytes.data(), seg_bytes.size());
          }
          if (elem_span.empty()) {
            continue;
          }

          if (elem_span.size() >= 10 && elem_span[0] == 'I' &&
              elem_span[1] == 'D' && elem_span[2] == '3') {
            maybe_emit_id3_metadata(station, elem_span, last_hls_id3_title);
          }

          if (!codec_detected) {
            if (elem_codec == AudioCodec::unknown) {
              elem_codec = pradio::stream::sniff_codec("", elem_span.subspan(0, std::min<std::size_t>(elem_span.size(), 4096)));
            }
            if (elem_codec == AudioCodec::unknown) {
              elem_codec = AudioCodec::aac;
            }
            decoder.reset(elem_codec);
            codec_detected = true;
            active_codec_.store(elem_codec, std::memory_order_release);
          }

          decoder.feed(elem_span);
          auto pcm_chunks = decoder.decode_available();
          for (const auto& chunk : pcm_chunks) {
            if (!chunk.samples.empty()) {
              if (state_.load(std::memory_order_relaxed) != PlaybackState::playing) {
                set_state(PlaybackState::playing, "Streaming " + station.name);
              }
              push_radio_pcm(chunk.samples, chunk.sample_rate, chunk.channels);
              throttle_if_queue_high(stop, gen);
            }
          }
        }
      }

      // Wait roughly target duration before polling playlist again.
      const std::int32_t wait_ms = hls.end_list
                                       ? 500
                                       : std::clamp<std::int32_t>(
                                             static_cast<std::int32_t>(hls.target_duration * 1000.0), 1000, 10000);
      const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
      while (std::chrono::steady_clock::now() < until) {
        if (stop.stop_requested() || generation_.load(std::memory_order_acquire) != gen) {
          return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
      if (hls.end_list && have_seq) {
        break;
      }
    }
  }

  void worker_main(std::stop_token stop, std::uint64_t gen, Station station) {
    // Resolve playlist nesting up to depth 3.
    std::string current_url = station.stream_url;
    std::string content_type;
    bool target_is_hls = false;

    for (int depth = 0; depth < 3; ++depth) {
      if (stop.stop_requested() || generation_.load(std::memory_order_acquire) != gen) {
        return;
      }
      set_state(PlaybackState::connecting,
                depth == 0 ? "Connecting to " + station.name
                           : std::format("Resolving stream ({})", depth));
      ResolvedSource res = probe_source(current_url, stop);
      if (res.kind == ResolvedSource::Kind::error) {
        if (stop.stop_requested() || generation_.load(std::memory_order_acquire) != gen) {
          return;
        }
        set_state(PlaybackState::error, res.error);
        return;
      }
      current_url = res.url;
      content_type = res.content_type;
      if (res.kind == ResolvedSource::Kind::hls) {
        target_is_hls = true;
        break;
      }
      if (!res.resolved_from_playlist) {
        break;
      }
    }

    if (stop.stop_requested() || generation_.load(std::memory_order_acquire) != gen) {
      return;
    }

    if (target_is_hls) {
      run_hls_stream(station, current_url, stop, gen);
    } else {
      run_direct_stream(station, current_url, content_type, stop, gen);
    }
  }

  std::atomic<PlaybackState> state_{PlaybackState::stopped};
  std::atomic<AudioCodec> active_codec_{AudioCodec::unknown};
  std::atomic<std::uint64_t> generation_{0};
  std::atomic<bool> output_initialized_{false};

  mutable std::mutex status_mu_;
  std::string status_detail_ = "Idle";

  std::mutex station_mu_;
  Station current_station_;

  std::mutex gain_mu_;
  float volume_ = 0.85f;
  bool muted_ = false;
  bool duck_active_ = false;
  float duck_ratio_ = 0.22f;

  std::atomic<std::int32_t> buffer_ms_{600};
  std::atomic<bool> auto_reconnect_{true};

  static constexpr std::int32_t kCaptureSampleRate = 16000;
  static constexpr std::size_t kCaptureMaxSamples = 160000;  // 10 s at 16 kHz mono
  mutable std::mutex capture_mu_;
  std::vector<float> capture_ring_ = std::vector<float>(kCaptureMaxSamples, 0.0f);
  std::size_t capture_write_pos_ = 0;
  std::size_t capture_count_ = 0;
  double capture_phase_ = 0.0;

  std::mutex cb_mu_;
  PcmTapFn tap_fn_ = nullptr;
  MetaCallbackFn meta_fn_ = nullptr;
  StateCallbackFn state_fn_ = nullptr;
  void* cb_user_ = nullptr;

  std::mutex audio_mu_;
#if defined(PRADIO_HAVE_SDL_AUDIO)
  SDL_AudioDeviceID device_id_ = 0;
  SDL_AudioSpec received_spec_{};
  SDL_AudioStream* radio_stream_ = nullptr;
  SDL_AudioStream* announcer_stream_ = nullptr;
  SDL_AudioStream* converter_stream_ = nullptr;
#else
  std::vector<float> output_ring_ = std::vector<float>(kOutputRingCapacity, 0.0f);
  std::size_t output_ring_read_pos_ = 0;
  std::size_t output_ring_count_ = 0;
  std::vector<float> announcer_ring_ = std::vector<float>(kOutputRingCapacity, 0.0f);
  std::size_t announcer_ring_read_pos_ = 0;
  std::size_t announcer_ring_count_ = 0;
  bool conv_have_prev_ = false;
  Point2D conv_prev_{};
  double conv_phase_ = 0.0;
#endif
  std::size_t fade_in_frames_remaining_ = kFadeInFrames;
  std::int32_t last_src_rate_ = 0;
  std::int32_t last_src_channels_ = 0;

  void throttle_output_queue(std::stop_token stop, std::uint64_t gen) {
    while (!stop.stop_requested() && generation_.load(std::memory_order_acquire) == gen) {
      bool busy = false;
      bool no_device = false;
      {
        std::lock_guard<std::mutex> lock(audio_mu_);
#if defined(PRADIO_HAVE_SDL_AUDIO)
        if (radio_stream_) {
          const int queued = SDL_GetAudioStreamQueued(radio_stream_);
          busy = queued > static_cast<int>(kTargetSampleRate * kTargetChannels * sizeof(float) / 2);
        } else {
          no_device = true;
        }
#else
        busy = output_ring_count_ > static_cast<std::size_t>(kTargetSampleRate);
#endif
      }
      if (no_device) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return;
      }
      if (!busy) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(12));
    }
  }

  void local_wav_worker(std::stop_token stop, std::uint64_t gen,
                        const std::string& path, const std::string& fname) {
    recordings::WavReader reader;
    if (!reader.open(std::filesystem::path(path), kTargetSampleRate)) {
      if (generation_.load(std::memory_order_acquire) == gen) {
        set_state(PlaybackState::error, "Cannot open WAV recording: " + fname);
      }
      return;
    }
    set_state(PlaybackState::playing, "Recording: " + fname);
    std::vector<float> chunk;
    while (!stop.stop_requested() && generation_.load(std::memory_order_acquire) == gen &&
           !reader.eof()) {
      const double spd = playback_speed_.load(std::memory_order_acquire);
      const std::size_t frames = reader.read_resampled_stereo(chunk, 1024u, spd);
      if (frames == 0u || chunk.empty()) break;
      push_radio_pcm(chunk, kTargetSampleRate, kTargetChannels);
      throttle_output_queue(stop, gen);
    }
    if (!stop.stop_requested() && generation_.load(std::memory_order_acquire) == gen) {
      // Allow remaining buffered audio to drain cleanly before reporting finished.
      for (int i = 0; i < 40 && !stop.stop_requested() &&
                      generation_.load(std::memory_order_acquire) == gen; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
      }
      if (!stop.stop_requested() && generation_.load(std::memory_order_acquire) == gen) {
        set_state(PlaybackState::stopped, "Finished recording: " + fname);
      }
    }
  }

  void alarm_chime_worker(std::stop_token stop, std::uint64_t gen) {
    double phase_sec = 0.0;
    while (!stop.stop_requested() && generation_.load(std::memory_order_acquire) == gen) {
      std::vector<float> stereo =
          scheduler::synthesize_alarm_chime_chunk(1024u, phase_sec, kTargetSampleRate);
      emit_tap(stereo, kTargetSampleRate, kTargetChannels);
      update_audio_levels(stereo);
      {
        std::lock_guard<std::mutex> lock(audio_mu_);
        pump_mixed_locked(&stereo, kTargetSampleRate, kTargetChannels);
      }
      throttle_output_queue(stop, gen);
    }
  }

  void update_audio_levels(std::span<const float> stereo) noexcept {
    const std::size_t frames = stereo.size() / 2u;
    if (frames == 0u) return;
    float pk_l = 0.0f;
    float pk_r = 0.0f;
    for (std::size_t i = 0u; i < frames; ++i) {
      const float al = std::fabs(stereo[i * 2u]);
      const float ar = std::fabs(stereo[i * 2u + 1u]);
      if (std::isfinite(al) && al > pk_l) pk_l = al;
      if (std::isfinite(ar) && ar > pk_r) pk_r = ar;
    }
    pk_l = std::clamp(pk_l, 0.0f, 1.0f);
    pk_r = std::clamp(pk_r, 0.0f, 1.0f);
    const float prev_l = level_l_.load(std::memory_order_relaxed);
    const float prev_r = level_r_.load(std::memory_order_relaxed);
    const float next_l = (pk_l > prev_l) ? (prev_l * 0.35f + pk_l * 0.65f) : (prev_l * 0.82f + pk_l * 0.18f);
    const float next_r = (pk_r > prev_r) ? (prev_r * 0.35f + pk_r * 0.65f) : (prev_r * 0.82f + pk_r * 0.18f);
    level_l_.store(next_l, std::memory_order_relaxed);
    level_r_.store(next_r, std::memory_order_relaxed);
  }

  fx::AudioFxProcessor fx_processor_;
  std::atomic<double> playback_speed_{1.0};
  std::atomic<float> level_l_{0.0f};
  std::atomic<float> level_r_{0.0f};
  WavRecorder recorder_;

  std::jthread worker_;
};

}  // namespace pradio::audio
