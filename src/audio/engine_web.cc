// SPDX-License-Identifier: AGPL-3.0-only
// Web (Emscripten) RadioEngine overlay using HTMLAudioElement + WebAudio.
module;

#include <emscripten.h>

export module pradio.audio.engine;

import std;
import pradio.core;
import pradio.audio.fx;

export namespace pradio::audio {

using PcmTapFn = void (*)(std::span<const float> interleaved, std::int32_t sample_rate,
                          std::int32_t channels, void* user);
using MetaCallbackFn = void (*)(const TrackMeta& meta, void* user);
using StateCallbackFn = void (*)(PlaybackState state, std::string_view detail, void* user);

EM_JS(void, pradio_web_play, (const char* url, const char* name), {
  if (!window.__pradioAudio) {
    const audio = new Audio();
    audio.crossOrigin = "anonymous";
    audio.preload = "none";
    window.__pradioAudio = audio;
    window.__pradioGain = 0.85;
    window.__pradioMuted = false;
    window.__pradioDuck = false;
    window.__pradioDuckRatio = 0.22;
    audio.addEventListener("playing", () => {
      if (Module.pradio_web_on_state) {
        Module.pradio_web_on_state(3, "Streaming");
      }
    });
    audio.addEventListener("waiting", () => {
      if (Module.pradio_web_on_state) {
        Module.pradio_web_on_state(2, "Buffering");
      }
    });
    audio.addEventListener("error", () => {
      if (Module.pradio_web_on_state) {
        Module.pradio_web_on_state(4, "Playback error");
      }
    });
  }
  const audio = window.__pradioAudio;
  const stationName = name ? UTF8ToString(name) : "";
  audio.pause();
  if (window.__pradioBlobUrl) {
    try { URL.revokeObjectURL(window.__pradioBlobUrl); } catch (e) {}
    window.__pradioBlobUrl = null;
  }
  audio.playbackRate = 1.0;
  audio.src = UTF8ToString(url);
  audio.volume = window.__pradioMuted ? 0 : Math.min(1, window.__pradioGain * (window.__pradioDuck ? window.__pradioDuckRatio : 1));
  if (Module.pradio_web_on_state) {
    Module.pradio_web_on_state(1, "Connecting to " + stationName);
  }
  audio.play().catch(() => {
    if (Module.pradio_web_on_state) {
      Module.pradio_web_on_state(4, "Autoplay or stream blocked");
    }
  });
});

EM_JS(void, pradio_web_stop, (), {
  if (window.__pradioChimeTimer) {
    clearInterval(window.__pradioChimeTimer);
    window.__pradioChimeTimer = null;
  }
  if (window.__pradioAudio) {
    window.__pradioAudio.pause();
    window.__pradioAudio.removeAttribute("src");
    window.__pradioAudio.load();
  }
  if (window.__pradioBlobUrl) {
    try { URL.revokeObjectURL(window.__pradioBlobUrl); } catch (e) {}
    window.__pradioBlobUrl = null;
  }
  if (Module.pradio_web_on_state) {
    Module.pradio_web_on_state(0, "Stopped");
  }
});

EM_JS(int, pradio_web_play_wav_bytes, (const unsigned char* ptr, int len, const char* fname, float speed), {
  try {
    if (!ptr || len <= 0) return 0;
    if (!window.__pradioAudio) {
      const audio = new Audio();
      audio.crossOrigin = "anonymous";
      audio.preload = "none";
      window.__pradioAudio = audio;
      window.__pradioGain = 0.85;
      window.__pradioMuted = false;
      window.__pradioDuck = false;
      window.__pradioDuckRatio = 0.22;
    }
    const audio = window.__pradioAudio;
    audio.pause();
    if (window.__pradioBlobUrl) {
      try { URL.revokeObjectURL(window.__pradioBlobUrl); } catch (e) {}
      window.__pradioBlobUrl = null;
    }
    const slice = HEAPU8.slice(ptr, ptr + len);
    const blob = new Blob([slice], { type: "audio/wav" });
    const blobUrl = URL.createObjectURL(blob);
    window.__pradioBlobUrl = blobUrl;
    audio.src = blobUrl;
    audio.playbackRate = Math.max(0.5, Math.min(2.0, speed));
    audio.volume = window.__pradioMuted ? 0 : Math.min(1, window.__pradioGain);
    const label = fname ? UTF8ToString(fname) : "recording.wav";
    audio.play().then(() => {
      if (Module.pradio_web_on_state) {
        Module.pradio_web_on_state(3, "Recording: " + label);
      }
    }).catch(() => {
      if (Module.pradio_web_on_state) {
        Module.pradio_web_on_state(4, "Cannot play recording: " + label);
      }
    });
    return 1;
  } catch (e) {
    return 0;
  }
});

EM_JS(float, pradio_web_audio_level, (), {
  try {
    const an = window.__pradioAnalyser;
    if (!an || !window.__pradioAudio || window.__pradioAudio.paused) return 0.0;
    if (!window.__pradioLevelBuf || window.__pradioLevelBuf.length !== an.fftSize) {
      window.__pradioLevelBuf = new Uint8Array(an.fftSize);
    }
    an.getByteTimeDomainData(window.__pradioLevelBuf);
    let pk = 0.0;
    for (let i = 0; i < window.__pradioLevelBuf.length; i++) {
      const v = Math.abs((window.__pradioLevelBuf[i] - 128) / 128.0);
      if (v > pk) pk = v;
    }
    return Math.min(1.0, pk);
  } catch (e) {
    return 0.0;
  }
});

EM_JS(void, pradio_web_set_speed, (float speed), {
  if (window.__pradioAudio) {
    try { window.__pradioAudio.playbackRate = Math.max(0.5, Math.min(2.0, speed)); } catch (e) {}
  }
});

EM_JS(void, pradio_web_play_alarm_chime, (), {
  try {
    const AC = window.AudioContext || window.webkitAudioContext;
    if (!AC) return;
    if (!window.__pradioChimeCtx) window.__pradioChimeCtx = new AC();
    const ctx = window.__pradioChimeCtx;
    if (ctx.state === "suspended") ctx.resume().catch(() => {});
    if (window.__pradioChimeTimer) clearInterval(window.__pradioChimeTimer);
    const pulse = () => {
      const now = ctx.currentTime;
      for (const freq of [523.25, 659.25]) {
        const osc = ctx.createOscillator();
        const gain = ctx.createGain();
        osc.frequency.value = freq;
        gain.gain.setValueAtTime(0.001, now);
        gain.gain.linearRampToValueAtTime(0.18, now + 0.03);
        gain.gain.exponentialRampToValueAtTime(0.001, now + 0.45);
        osc.connect(gain);
        gain.connect(ctx.destination);
        osc.start(now);
        osc.stop(now + 0.5);
      }
    };
    pulse();
    window.__pradioChimeTimer = setInterval(pulse, 1500);
  } catch (e) {}
});

EM_JS(void, pradio_web_set_volume, (float vol, int muted), {
  window.__pradioGain = vol;
  window.__pradioMuted = !!muted;
  if (window.__pradioAudio) {
    window.__pradioAudio.volume = window.__pradioMuted
        ? 0
        : Math.min(1, window.__pradioGain * (window.__pradioDuck ? window.__pradioDuckRatio : 1));
  }
});

EM_JS(void, pradio_web_set_ducking, (int active, float ratio), {
  window.__pradioDuck = !!active;
  window.__pradioDuckRatio = ratio;
  if (window.__pradioAudio) {
    window.__pradioAudio.volume = window.__pradioMuted
        ? 0
        : Math.min(1, window.__pradioGain * (window.__pradioDuck ? window.__pradioDuckRatio : 1));
  }
});

EM_JS(void, pradio_web_set_audio_fx,
      (int eq_on, float b0, float b1, float b2, float b3, float b4,
       int drc_mode, float station_gain_db), {
  if (!window.__pradioAudio) return;
  try {
    const AC = window.AudioContext || window.webkitAudioContext;
    if (!AC) return;
    if (!window.__pradioAudioCtx) {
      const ctx = new AC();
      const src = ctx.createMediaElementSource(window.__pradioAudio);
      const gain = ctx.createGain();
      const freqs = [60, 230, 910, 3600, 14000];
      const types = ["lowshelf", "peaking", "peaking", "peaking", "highshelf"];
      const filters = freqs.map((f, idx) => {
        const node = ctx.createBiquadFilter();
        node.type = types[idx];
        node.frequency.value = f;
        node.Q.value = 1.1;
        node.gain.value = 0;
        return node;
      });
      const comp = ctx.createDynamicsCompressor();
      const analyser = ctx.createAnalyser();
      analyser.fftSize = 256;
      src.connect(gain);
      let prev = gain;
      for (const flt of filters) {
        prev.connect(flt);
        prev = flt;
      }
      prev.connect(comp);
      comp.connect(analyser);
      analyser.connect(ctx.destination);
      window.__pradioAudioCtx = ctx;
      window.__pradioFxGain = gain;
      window.__pradioFxFilters = filters;
      window.__pradioFxComp = comp;
      window.__pradioAnalyser = analyser;
    }
    if (window.__pradioAudioCtx.state === "suspended") {
      window.__pradioAudioCtx.resume().catch(() => {});
    }
    const g = Math.pow(10, Math.max(-12, Math.min(12, station_gain_db)) / 20);
    window.__pradioFxGain.gain.value = g;
    const vals = eq_on ? [b0, b1, b2, b3, b4] : [0, 0, 0, 0, 0];
    for (let i = 0; i < 5; i++) {
      window.__pradioFxFilters[i].gain.value = vals[i];
    }
    const comp = window.__pradioFxComp;
    if (drc_mode === 2) {
      comp.threshold.value = -26;
      comp.ratio.value = 6;
      comp.knee.value = 6;
    } else if (drc_mode === 1) {
      comp.threshold.value = -18;
      comp.ratio.value = 2.5;
      comp.knee.value = 6;
    } else {
      comp.threshold.value = -1;
      comp.ratio.value = 1;
      comp.knee.value = 0;
    }
  } catch (e) {}
});


EM_JS(int, pradio_web_start_recording, (const char* path, int duration_sec), {
  if (!window.__pradioAudio || !window.__pradioAudio.captureStream) return 0;
  try {
    if (window.__pradioRecorder && window.__pradioRecorder.state !== "inactive") {
      window.__pradioRecorder.stop();
    }
    const stream = window.__pradioAudio.captureStream();
    let mime = "";
    if (window.MediaRecorder && MediaRecorder.isTypeSupported) {
      if (MediaRecorder.isTypeSupported("audio/webm;codecs=opus")) mime = "audio/webm;codecs=opus";
      else if (MediaRecorder.isTypeSupported("audio/webm")) mime = "audio/webm";
    }
    if (!window.MediaRecorder) return 0;
    const rec = mime ? new MediaRecorder(stream, {mimeType: mime}) : new MediaRecorder(stream);
    const chunks = [];
    rec.ondataavailable = (e) => { if (e.data && e.data.size > 0) chunks.push(e.data); };
    rec.onstop = () => {
      const blob = new Blob(chunks, {type: mime || "audio/webm"});
      const url = URL.createObjectURL(blob);
      const a = document.createElement("a");
      a.href = url;
      a.download = UTF8ToString(path) || "radio-recording.webm";
      document.body.appendChild(a);
      a.click();
      a.remove();
      setTimeout(() => URL.revokeObjectURL(url), 5000);
      window.__pradioRecorder = null;
    };
    window.__pradioRecorder = rec;
    rec.start();
    if (duration_sec > 0) {
      const d = duration_sec * 1000;
      setTimeout(() => {
        if (window.__pradioRecorder === rec && rec.state !== "inactive") rec.stop();
      }, d);
    }
    return 1;
  } catch (e) {
    return 0;
  }
});

EM_JS(void, pradio_web_stop_recording, (), {
  if (window.__pradioRecorder && window.__pradioRecorder.state !== "inactive") {
    try { window.__pradioRecorder.stop(); } catch (e) {}
  }
});

EM_JS(int, pradio_web_is_recording, (), {
  return (window.__pradioRecorder && window.__pradioRecorder.state !== "inactive") ? 1 : 0;
});

class RadioEngine {
 public:
  RadioEngine() = default;
  ~RadioEngine() { shutdown(); }

  RadioEngine(const RadioEngine&) = delete;
  RadioEngine& operator=(const RadioEngine&) = delete;

  bool init_output() {
    output_initialized_ = true;
    return true;
  }

  void shutdown() {
    pradio_web_stop_recording();
    pradio_web_stop();
    state_ = PlaybackState::stopped;
    {
      std::lock_guard<std::mutex> lock(status_mu_);
      status_detail_ = "Stopped";
    }
  }

  void play(const Station& station) {
    if (!output_initialized_) {
      init_output();
    }
    active_codec_.store(AudioCodec::unknown, std::memory_order_release);
    set_state(PlaybackState::connecting, "Connecting to " + station.name);
    pradio_web_play(station.stream_url.c_str(), station.name.c_str());
    set_audio_fx(last_fx_cfg_, last_fx_station_gain_db_);
  }

  void stop() {
    pradio_web_stop_recording();
    pradio_web_stop();
    active_codec_.store(AudioCodec::unknown, std::memory_order_release);
    set_state(PlaybackState::stopped, "Stopped");
  }

  bool start_recording(std::string path, std::int32_t duration_sec) {
    record_path_ = std::move(path);
    record_duration_sec_ = (duration_sec <= 0) ? 0 : std::clamp<std::int32_t>(duration_sec, 1, 86400);
    const int ok = pradio_web_start_recording(record_path_.c_str(), record_duration_sec_);
    if (ok == 1) {
      recording_ = true;
      record_started_ = std::chrono::steady_clock::now();
      return true;
    }
    recording_ = false;
    return false;
  }

  void stop_recording() {
    pradio_web_stop_recording();
    recording_ = false;
  }

  [[nodiscard]] bool is_recording() const {
    return recording_ && pradio_web_is_recording() != 0;
  }

  [[nodiscard]] std::string recording_path() const {
    return is_recording() ? record_path_ : std::string{};
  }

  [[nodiscard]] std::int32_t recording_elapsed_sec() const {
    if (!is_recording()) return 0;
    const auto sec = std::chrono::duration_cast<std::chrono::seconds>(
                         std::chrono::steady_clock::now() - record_started_)
                         .count();
    return static_cast<std::int32_t>(std::max<long long>(0, sec));
  }

  void set_volume(float vol) {
    volume_ = std::clamp(vol, 0.0f, 1.5f);
    pradio_web_set_volume(volume_, muted_ ? 1 : 0);
  }

  void set_muted(bool muted) {
    muted_ = muted;
    pradio_web_set_volume(volume_, muted_ ? 1 : 0);
  }

  void set_ducking(bool active, float duck_ratio) {
    duck_active_ = active;
    duck_ratio_ = std::clamp(duck_ratio, 0.0f, 1.0f);
    pradio_web_set_ducking(duck_active_ ? 1 : 0, duck_ratio_);
  }

  void set_buffer_ms(std::int32_t ms) {
    buffer_ms_.store(std::clamp(ms, 250, 3000), std::memory_order_relaxed);
  }

  void set_auto_reconnect(bool enabled) {
    auto_reconnect_.store(enabled, std::memory_order_relaxed);
  }

  void set_audio_fx(const AudioFxConfig& cfg, double station_gain_db = 0.0) {
    last_fx_cfg_ = cfg;
    last_fx_station_gain_db_ = station_gain_db;
    const auto bands = (cfg.eq_preset == EqPreset::custom)
                           ? cfg.eq_bands_db
                           : fx::preset_bands_db(cfg.eq_preset);
    const int drc_int = (cfg.drc_mode == DrcMode::night_strong)
                            ? 2
                            : (cfg.drc_mode == DrcMode::gentle ? 1 : 0);
    pradio_web_set_audio_fx(cfg.eq_enabled ? 1 : 0,
                            static_cast<float>(bands[0]),
                            static_cast<float>(bands[1]),
                            static_cast<float>(bands[2]),
                            static_cast<float>(bands[3]),
                            static_cast<float>(bands[4]),
                            drc_int,
                            static_cast<float>(station_gain_db));
  }

  void set_playback_speed(double speed) {
    playback_speed_ = std::clamp(speed, 0.5, 2.0);
    pradio_web_set_speed(static_cast<float>(playback_speed_));
  }

  [[nodiscard]] double playback_speed() const noexcept { return playback_speed_; }

  [[nodiscard]] std::pair<float, float> audio_levels() const noexcept {
    if (state_.load(std::memory_order_acquire) != PlaybackState::playing) {
      return {0.0f, 0.0f};
    }
    const float lv = std::clamp(pradio_web_audio_level(), 0.0f, 1.0f);
    return {lv, lv};
  }

  [[nodiscard]] double current_agc_gain_db() const noexcept { return 0.0; }

  void play_local_wav(std::string path, double speed = 1.0) {
    set_playback_speed(speed);
    const std::string fname = std::filesystem::path(path).filename().string();
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
      set_state(PlaybackState::error, "Cannot open WAV recording: " + fname);
      return;
    }
    const std::streamsize sz = in.tellg();
    if (sz <= 44 || sz > 128 * 1024 * 1024) {
      set_state(PlaybackState::error, "Invalid or oversized WAV recording: " + fname);
      return;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), sz)) {
      set_state(PlaybackState::error, "Failed to read WAV recording: " + fname);
      return;
    }
    if (pradio_web_play_wav_bytes(bytes.data(), static_cast<int>(bytes.size()),
                                  fname.c_str(), static_cast<float>(playback_speed_)) != 0) {
      set_audio_fx(last_fx_cfg_, last_fx_station_gain_db_);
      set_state(PlaybackState::playing, "Recording: " + fname);
    } else {
      set_state(PlaybackState::error, "Browser could not play WAV: " + fname);
    }
  }

  void play_alarm_chime(std::string label) {
    pradio_web_play_alarm_chime();
    set_state(PlaybackState::playing,
              label.empty() ? "Alarm chime" : ("Alarm: " + label));
  }

  std::size_t pull_output_pcm(std::span<float>) { return 0; }

  std::vector<float> capture_recent_mono_pcm(std::int32_t,
                                             std::int32_t& out_sample_rate) const {
    out_sample_rate = 16000;
    return {};
  }

  void push_announcer_pcm(std::span<const float>, std::int32_t, std::int32_t) {
    // Browser HTMLAudioElement handles radio playback; announcer audio uses browser TTS.
  }

  void clear_announcer_audio() {}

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
  void set_state(PlaybackState s, std::string_view detail) {
    {
      std::lock_guard<std::mutex> lock(status_mu_);
      if (state_.load(std::memory_order_acquire) == s && status_detail_ == detail) {
        return;
      }
      status_detail_.assign(detail);
      state_.store(s, std::memory_order_release);
    }
    std::string copy(detail);
    StateCallbackFn fn = nullptr;
    void* user = nullptr;
    {
      std::lock_guard<std::mutex> lock(cb_mu_);
      fn = state_fn_;
      user = cb_user_;
    }
    if (fn) {
      fn(s, copy, user);
    }
  }

  std::atomic<PlaybackState> state_{PlaybackState::stopped};
  std::atomic<AudioCodec> active_codec_{AudioCodec::unknown};
  std::atomic<std::int32_t> buffer_ms_{600};
  std::atomic<bool> auto_reconnect_{true};
  bool output_initialized_ = false;
  float volume_ = 0.85f;
  bool muted_ = false;
  bool duck_active_ = false;
  float duck_ratio_ = 0.22f;
  AudioFxConfig last_fx_cfg_{};
  double last_fx_station_gain_db_ = 0.0;
  double playback_speed_ = 1.0;

  mutable std::mutex status_mu_;
  std::string status_detail_ = "Idle";

  bool recording_ = false;
  std::string record_path_;
  std::int32_t record_duration_sec_ = 300;
  std::chrono::steady_clock::time_point record_started_{};

  std::mutex cb_mu_;
  PcmTapFn tap_fn_ = nullptr;
  MetaCallbackFn meta_fn_ = nullptr;
  StateCallbackFn state_fn_ = nullptr;
  void* cb_user_ = nullptr;
};

}  // namespace pradio::audio
