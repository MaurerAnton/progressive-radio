// SPDX-License-Identifier: AGPL-3.0-only
// pradio.core: shared domain types, enums, conversions, and utility helpers.
export module pradio.core;

import std;

export namespace pradio {

// Variant visitor helper for idiomatic pattern matching.
template <class... Ts>
struct overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
overloaded(Ts...) -> overloaded<Ts...>;

enum class PlaybackState { stopped, connecting, buffering, playing, error };
enum class UniquenessMode { off, algorithmic, llm, hybrid };
enum class LlmProviderKind { openai_compatible, anthropic };
enum class LocalAiProfile { off, embedded_llama, local_server, low_ram_compat };
enum class AudioIdProviderKind { off, audd, acoustid, shazam_compatible };
enum class VolumeControlMode { system, app };
enum class ContentType { unknown, music, talk, ad, jingle, repeat, silence };
enum class AudioCodec { unknown, mp3, aac, opus, vorbis, flac, hls };
enum class TtsBackendKind { system, remote_openai, off };
enum class ThemeMode { dark, light };
enum class PaletteStyle { tonal_spot, vibrant, expressive, neutral };
enum class NavTab { now_playing, favorites, explore, ai_monitor, settings };
enum class EqPreset {
  flat,
  bass_boost,
  vocal_radio,
  rock,
  jazz,
  classical,
  electronic,
  late_night,
  custom
};
enum class DrcMode { off, gentle, night_strong };

[[nodiscard]] constexpr const char* to_string(PlaybackState value) noexcept {
  switch (value) {
    case PlaybackState::stopped: return "stopped";
    case PlaybackState::connecting: return "connecting";
    case PlaybackState::buffering: return "buffering";
    case PlaybackState::playing: return "playing";
    case PlaybackState::error: return "error";
  }
  return "stopped";
}

[[nodiscard]] constexpr const char* to_string(UniquenessMode value) noexcept {
  switch (value) {
    case UniquenessMode::off: return "off";
    case UniquenessMode::algorithmic: return "algorithmic";
    case UniquenessMode::llm: return "llm";
    case UniquenessMode::hybrid: return "hybrid";
  }
  return "algorithmic";
}

[[nodiscard]] constexpr const char* to_string(LlmProviderKind value) noexcept {
  switch (value) {
    case LlmProviderKind::openai_compatible: return "openai_compatible";
    case LlmProviderKind::anthropic: return "anthropic";
  }
  return "openai_compatible";
}

[[nodiscard]] constexpr const char* to_string(LocalAiProfile value) noexcept {
  switch (value) {
    case LocalAiProfile::off: return "off";
    case LocalAiProfile::embedded_llama: return "embedded_llama";
    case LocalAiProfile::local_server: return "local_server";
    case LocalAiProfile::low_ram_compat: return "low_ram_compat";
  }
  return "off";
}

[[nodiscard]] constexpr const char* to_string(AudioIdProviderKind value) noexcept {
  switch (value) {
    case AudioIdProviderKind::off: return "off";
    case AudioIdProviderKind::audd: return "audd";
    case AudioIdProviderKind::acoustid: return "acoustid";
    case AudioIdProviderKind::shazam_compatible: return "shazam_compatible";
  }
  return "off";
}

[[nodiscard]] constexpr const char* to_string(VolumeControlMode value) noexcept {
  switch (value) {
    case VolumeControlMode::system: return "system";
    case VolumeControlMode::app: return "app";
  }
  return "system";
}

[[nodiscard]] constexpr const char* to_string(ContentType value) noexcept {
  switch (value) {
    case ContentType::unknown: return "unknown";
    case ContentType::music: return "music";
    case ContentType::talk: return "talk";
    case ContentType::ad: return "ad";
    case ContentType::jingle: return "jingle";
    case ContentType::repeat: return "repeat";
    case ContentType::silence: return "silence";
  }
  return "unknown";
}

[[nodiscard]] constexpr const char* to_string(AudioCodec value) noexcept {
  switch (value) {
    case AudioCodec::unknown: return "unknown";
    case AudioCodec::mp3: return "mp3";
    case AudioCodec::aac: return "aac";
    case AudioCodec::opus: return "opus";
    case AudioCodec::vorbis: return "vorbis";
    case AudioCodec::flac: return "flac";
    case AudioCodec::hls: return "hls";
  }
  return "unknown";
}

[[nodiscard]] constexpr const char* to_string(TtsBackendKind value) noexcept {
  switch (value) {
    case TtsBackendKind::system: return "system";
    case TtsBackendKind::remote_openai: return "remote_openai";
    case TtsBackendKind::off: return "off";
  }
  return "system";
}

[[nodiscard]] constexpr const char* to_string(ThemeMode value) noexcept {
  switch (value) {
    case ThemeMode::dark: return "dark";
    case ThemeMode::light: return "light";
  }
  return "dark";
}

[[nodiscard]] constexpr const char* to_string(PaletteStyle value) noexcept {
  switch (value) {
    case PaletteStyle::tonal_spot: return "tonal_spot";
    case PaletteStyle::vibrant: return "vibrant";
    case PaletteStyle::expressive: return "expressive";
    case PaletteStyle::neutral: return "neutral";
  }
  return "tonal_spot";
}

[[nodiscard]] constexpr const char* to_string(NavTab value) noexcept {
  switch (value) {
    case NavTab::now_playing: return "now_playing";
    case NavTab::favorites: return "favorites";
    case NavTab::explore: return "explore";
    case NavTab::ai_monitor: return "ai_monitor";
    case NavTab::settings: return "settings";
  }
  return "now_playing";
}

[[nodiscard]] constexpr const char* to_string(EqPreset value) noexcept {
  switch (value) {
    case EqPreset::flat: return "flat";
    case EqPreset::bass_boost: return "bass_boost";
    case EqPreset::vocal_radio: return "vocal_radio";
    case EqPreset::rock: return "rock";
    case EqPreset::jazz: return "jazz";
    case EqPreset::classical: return "classical";
    case EqPreset::electronic: return "electronic";
    case EqPreset::late_night: return "late_night";
    case EqPreset::custom: return "custom";
  }
  return "flat";
}

[[nodiscard]] constexpr const char* to_string(DrcMode value) noexcept {
  switch (value) {
    case DrcMode::off: return "off";
    case DrcMode::gentle: return "gentle";
    case DrcMode::night_strong: return "night_strong";
  }
  return "off";
}

namespace detail {

[[nodiscard]] inline std::string normalize_enum_token(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  for (const char c : sv) {
    if (c == '-' || c == ' ') {
      out.push_back('_');
    } else if (c >= 'A' && c <= 'Z') {
      out.push_back(static_cast<char>(c - 'A' + 'a'));
    } else {
      out.push_back(c);
    }
  }
  return out;
}

}  // namespace detail

[[nodiscard]] inline PlaybackState playback_state_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "connecting") return PlaybackState::connecting;
  if (v == "buffering") return PlaybackState::buffering;
  if (v == "playing") return PlaybackState::playing;
  if (v == "error") return PlaybackState::error;
  return PlaybackState::stopped;
}

[[nodiscard]] inline UniquenessMode uniqueness_mode_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "off") return UniquenessMode::off;
  if (v == "llm") return UniquenessMode::llm;
  if (v == "hybrid") return UniquenessMode::hybrid;
  return UniquenessMode::algorithmic;
}

[[nodiscard]] inline LlmProviderKind llm_provider_kind_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "anthropic") return LlmProviderKind::anthropic;
  return LlmProviderKind::openai_compatible;
}

[[nodiscard]] inline LocalAiProfile local_ai_profile_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "embedded_llama" || v == "llama" || v == "llama_cpp") return LocalAiProfile::embedded_llama;
  if (v == "local_server" || v == "ollama") return LocalAiProfile::local_server;
  if (v == "low_ram_compat" || v == "compat" || v == "low_ram") return LocalAiProfile::low_ram_compat;
  return LocalAiProfile::off;
}

[[nodiscard]] inline AudioIdProviderKind audio_id_provider_kind_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "audd") return AudioIdProviderKind::audd;
  if (v == "acoustid") return AudioIdProviderKind::acoustid;
  if (v == "shazam_compatible" || v == "shazam" || v == "custom") return AudioIdProviderKind::shazam_compatible;
  return AudioIdProviderKind::off;
}

[[nodiscard]] inline VolumeControlMode volume_control_mode_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "app" || v == "software") return VolumeControlMode::app;
  return VolumeControlMode::system;
}

[[nodiscard]] inline ContentType content_type_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "music") return ContentType::music;
  if (v == "talk") return ContentType::talk;
  if (v == "ad" || v == "advertisement" || v == "commercial") return ContentType::ad;
  if (v == "jingle") return ContentType::jingle;
  if (v == "repeat") return ContentType::repeat;
  if (v == "silence") return ContentType::silence;
  return ContentType::unknown;
}

[[nodiscard]] inline AudioCodec audio_codec_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "mp3") return AudioCodec::mp3;
  if (v == "aac" || v == "m4a" || v == "aacp") return AudioCodec::aac;
  if (v == "opus") return AudioCodec::opus;
  if (v == "vorbis" || v == "ogg") return AudioCodec::vorbis;
  if (v == "flac") return AudioCodec::flac;
  if (v == "hls" || v == "m3u8") return AudioCodec::hls;
  return AudioCodec::unknown;
}

[[nodiscard]] inline TtsBackendKind tts_backend_kind_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "off") return TtsBackendKind::off;
  if (v == "remote_openai" || v == "openai" || v == "remote") return TtsBackendKind::remote_openai;
  return TtsBackendKind::system;
}

[[nodiscard]] inline ThemeMode theme_mode_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "light") return ThemeMode::light;
  return ThemeMode::dark;
}

[[nodiscard]] inline PaletteStyle palette_style_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "vibrant") return PaletteStyle::vibrant;
  if (v == "expressive") return PaletteStyle::expressive;
  if (v == "neutral") return PaletteStyle::neutral;
  return PaletteStyle::tonal_spot;
}

[[nodiscard]] inline NavTab nav_tab_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "favorites") return NavTab::favorites;
  if (v == "explore") return NavTab::explore;
  if (v == "ai_monitor") return NavTab::ai_monitor;
  if (v == "settings") return NavTab::settings;
  return NavTab::now_playing;
}

[[nodiscard]] inline EqPreset eq_preset_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "bass_boost" || v == "bass") return EqPreset::bass_boost;
  if (v == "vocal_radio" || v == "vocal" || v == "voice") return EqPreset::vocal_radio;
  if (v == "rock") return EqPreset::rock;
  if (v == "jazz") return EqPreset::jazz;
  if (v == "classical") return EqPreset::classical;
  if (v == "electronic" || v == "edm") return EqPreset::electronic;
  if (v == "late_night" || v == "night") return EqPreset::late_night;
  if (v == "custom") return EqPreset::custom;
  return EqPreset::flat;
}

[[nodiscard]] inline DrcMode drc_mode_from_string(std::string_view s) noexcept {
  const std::string v = detail::normalize_enum_token(s);
  if (v == "gentle" || v == "light" || v == "soft") return DrcMode::gentle;
  if (v == "night_strong" || v == "night" || v == "strong") return DrcMode::night_strong;
  return DrcMode::off;
}

struct Station {
  std::string id;
  std::string name;
  std::string stream_url;
  std::string homepage;
  std::string favicon_url;
  std::string country;
  std::string country_code;
  std::string language;
  std::vector<std::string> tags;
  std::string codec;
  std::int32_t bitrate = 0;
  std::int32_t votes = 0;
  std::int32_t click_count = 0;
  bool is_custom = false;

  friend bool operator==(const Station&, const Station&) = default;
};

struct DirectoryCountry {
  std::string name;
  std::string iso_code;
  std::int32_t station_count = 0;

  friend bool operator==(const DirectoryCountry&, const DirectoryCountry&) = default;
};

struct DirectoryFacet {
  std::string name;
  std::int32_t station_count = 0;

  friend bool operator==(const DirectoryFacet&, const DirectoryFacet&) = default;
};

struct FavoriteFolder {
  std::string id;
  std::string name;
  std::vector<std::string> station_ids;

  friend bool operator==(const FavoriteFolder&, const FavoriteFolder&) = default;
};

struct TrackMeta {
  std::string raw_title;
  std::string artist;
  std::string title;
  std::string station_name;
  std::string genre;
  std::int32_t bitrate = 0;
  std::int64_t updated_epoch_ms = 0;

  friend bool operator==(const TrackMeta&, const TrackMeta&) = default;
};

struct AcousticFeatures {
  double novelty_score = 1.0;
  double hamming_similarity_max = 0.0;
  double landmark_hit_ratio = 0.0;
  double spectral_flatness = 0.0;
  double spectral_flux = 0.0;
  double zero_crossing_rate = 0.0;
  double rms_db = -60.0;
  double silence_ratio = 0.0;
  double loop_periodicity = 0.0;
  std::string matched_station_id;
  std::string matched_title;
  ContentType heuristic_type = ContentType::unknown;
  std::array<float, 24> spectrum_bars{};

  friend bool operator==(const AcousticFeatures&, const AcousticFeatures&) = default;
};

struct UniquenessDecision {
  bool is_unique = true;
  double confidence = 0.0;
  ContentType content_type = ContentType::unknown;
  std::string reason;
  std::optional<std::string> recommended_station_id;
  std::string source;  // "algorithmic" | "llm" | "hybrid" | "manual"
  std::int64_t decided_epoch_ms = 0;

  friend bool operator==(const UniquenessDecision&, const UniquenessDecision&) = default;
};

struct ProbeResult {
  std::string station_id;
  std::string station_name;
  std::string icy_title;
  double novelty_score = 1.0;
  double hamming_similarity_max = 0.0;
  ContentType heuristic_type = ContentType::unknown;
  bool reachable = false;
  std::int32_t probed_seconds = 0;
  std::int64_t probed_epoch_ms = 0;
  std::string error;

  friend bool operator==(const ProbeResult&, const ProbeResult&) = default;
};

struct HistoryEntry {
  std::string station_id;
  std::string station_name;
  std::string track_title;
  std::int64_t played_epoch_ms = 0;
  std::int32_t duration_sec = 0;
  double novelty_score = 1.0;
  bool was_auto_switched = false;

  friend bool operator==(const HistoryEntry&, const HistoryEntry&) = default;
};

struct LlmConfig {
  LlmProviderKind provider = LlmProviderKind::openai_compatible;
  std::string base_url = "https://api.openai.com/v1";
  std::string api_key;
  std::string model = "gpt-4o-mini";
  std::string system_prompt_override;
  std::map<std::string, std::string> custom_headers;
  double temperature = 0.2;
  std::int32_t max_tokens = 256;
  std::int32_t timeout_ms = 12000;
  std::int32_t min_interval_sec = 45;
  std::int32_t max_requests_per_hour = 30;
  std::int32_t max_requests_per_day = 200;
  LocalAiProfile local_ai_profile = LocalAiProfile::off;
  std::string local_model_path;
  std::int32_t local_threads = 4;
  std::int32_t local_context_tokens = 1024;

  friend bool operator==(const LlmConfig&, const LlmConfig&) = default;
};

struct AudioIdConfig {
  AudioIdProviderKind provider = AudioIdProviderKind::off;
  std::string endpoint_url = "https://api.audd.io/";
  std::string api_key;
  bool auto_identify_on_unknown = false;
  std::int32_t sample_seconds = 6;

  friend bool operator==(const AudioIdConfig&, const AudioIdConfig&) = default;
};

struct AudioIdResult {
  bool matched = false;
  std::string artist;
  std::string title;
  std::string album;
  std::string provider_name;
  std::string error;
  std::int64_t identified_epoch_ms = 0;

  friend bool operator==(const AudioIdResult&, const AudioIdResult&) = default;
};

struct UniquenessConfig {
  UniquenessMode mode = UniquenessMode::algorithmic;
  bool auto_switch_enabled = false;
  std::string active_folder_id = "default";
  std::int32_t check_interval_sec = 30;
  double novelty_threshold = 0.68;
  double hysteresis_margin = 0.12;
  std::int32_t min_listen_sec = 25;
  std::int32_t switch_cooldown_sec = 120;
  std::int32_t recent_ban_sec = 600;
  std::int32_t confirm_checks = 2;
  bool background_probe_enabled = true;
  std::int32_t probe_audio_sec = 6;
  std::int32_t probe_interval_sec = 60;
  bool data_saver_mode = false;
  std::int32_t max_fingerprint_blocks = 8000;
  bool persist_fingerprints = true;
  bool silence_skip_enabled = false;
  std::vector<std::string> ad_keywords = {
      "advertisement", "commercial", "sponsor", "promo",
      "jingle", "traffic", "weather"};

  friend bool operator==(const UniquenessConfig&, const UniquenessConfig&) = default;
};

struct TtsConfig {
  bool enabled = false;
  TtsBackendKind backend = TtsBackendKind::system;
  bool announce_station = true;
  bool announce_track = true;
  std::string station_template = "Now playing {station}";
  std::string track_template = "{station}: {title}";
  double volume = 0.9;
  double rate = 1.0;
  double duck_ratio = 0.22;
  std::int32_t debounce_ms = 2500;
  std::int32_t min_gap_ms = 3000;
  bool quiet_hours_enabled = false;
  std::string quiet_start = "23:00";
  std::string quiet_end = "07:00";
  std::string remote_base_url = "https://api.openai.com/v1";
  std::string remote_api_key;
  std::string remote_model = "tts-1";
  std::string remote_voice = "alloy";

  friend bool operator==(const TtsConfig&, const TtsConfig&) = default;
};

struct AudioFxConfig {
  bool eq_enabled = false;
  EqPreset eq_preset = EqPreset::flat;
  std::array<double, 5> eq_bands_db = {0.0, 0.0, 0.0, 0.0, 0.0};
  bool loudness_normalization = false;
  DrcMode drc_mode = DrcMode::off;
  bool limiter_enabled = true;
  std::map<std::string, double> station_gain_db;

  friend bool operator==(const AudioFxConfig&, const AudioFxConfig&) = default;
};

struct AudioConfig {
  double volume = 0.85;
  bool muted = false;
  VolumeControlMode volume_mode = VolumeControlMode::system;
  std::int32_t buffer_ms = 600;
  std::int32_t sleep_timer_minutes = 0;
  bool sleep_fade_out = true;
  bool auto_reconnect = true;
  bool keep_screen_on = false;
  bool background_playback = true;
  std::int32_t record_duration_sec = 300;
  AudioFxConfig fx;

  friend bool operator==(const AudioConfig&, const AudioConfig&) = default;
};

struct TranslationConfig {
  bool enabled = false;
  std::string target_language = "en";
  bool translate_metadata = true;
  bool translate_stream = false;
  std::string stt_base_url;
  std::string stt_api_key;
  std::string stt_model = "whisper-1";
  std::int32_t chunk_seconds = 8;
  double temperature = 0.2;
  bool show_original = true;

  friend bool operator==(const TranslationConfig&, const TranslationConfig&) = default;
};

struct AppearanceConfig {
  ThemeMode theme_mode = ThemeMode::dark;
  PaletteStyle palette_style = PaletteStyle::tonal_spot;
  std::int32_t seed_preset = 0;
  std::int32_t ui_scale_percent = 100;
  bool reduced_motion = false;
  bool show_visualizer = true;

  friend bool operator==(const AppearanceConfig&, const AppearanceConfig&) = default;
};

struct AppSettings {
  AudioConfig audio;
  UniquenessConfig uniqueness;
  LlmConfig llm;
  AudioIdConfig audio_id;
  TtsConfig tts;
  TranslationConfig translation;
  AppearanceConfig appearance;
  std::string last_station_id;
  std::string directory_mirror;

  friend bool operator==(const AppSettings&, const AppSettings&) = default;
};

struct AlarmItem {
  std::string id;
  bool enabled = true;
  std::string label;
  std::string station_id;
  std::int32_t hour = 7;
  std::int32_t minute = 0;
  std::uint32_t weekdays_mask = 0;  // bit 0 = Sun .. bit 6 = Sat; 0 = one-shot
  std::int32_t fade_in_sec = 20;
  std::int32_t snooze_minutes = 5;
  std::string last_fired_date;      // YYYY-MM-DD

  friend bool operator==(const AlarmItem&, const AlarmItem&) = default;
};

struct ScheduledRecordingItem {
  std::string id;
  bool enabled = true;
  std::string label;
  std::string station_id;
  std::int32_t hour = 20;
  std::int32_t minute = 0;
  std::int32_t duration_sec = 1800;
  std::uint32_t weekdays_mask = 0;  // bit 0 = Sun .. bit 6 = Sat; 0 = one-shot
  std::string last_fired_date;      // YYYY-MM-DD

  friend bool operator==(const ScheduledRecordingItem&, const ScheduledRecordingItem&) = default;
};

struct RecordingInfo {
  std::string id;
  std::string filename;
  std::string path;
  std::int64_t size_bytes = 0;
  std::int32_t duration_sec = 0;
  std::int32_t sample_rate = 48000;
  std::int32_t channels = 2;
  std::int64_t modified_epoch_ms = 0;

  friend bool operator==(const RecordingInfo&, const RecordingInfo&) = default;
};

struct LibraryState {
  std::vector<Station> saved_stations;
  std::vector<FavoriteFolder> folders;
  std::vector<HistoryEntry> history;
  std::vector<AlarmItem> alarms;
  std::vector<ScheduledRecordingItem> scheduled_recordings;
  std::vector<Station> recent_stations;

  friend bool operator==(const LibraryState&, const LibraryState&) = default;
};

struct FullBackup {
  std::int32_t schema_version = 1;
  AppSettings settings;
  LibraryState library;

  friend bool operator==(const FullBackup&, const FullBackup&) = default;
};

[[nodiscard]] inline std::string trim(std::string_view sv) {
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
  return std::string(sv.substr(start, end - start));
}

[[nodiscard]] inline std::string to_lower_ascii(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  for (const char c : sv) {
    if (c >= 'A' && c <= 'Z') {
      out.push_back(static_cast<char>(c - 'A' + 'a'));
    } else {
      out.push_back(c);
    }
  }
  return out;
}

[[nodiscard]] inline std::int64_t now_epoch_ms() noexcept {
  const auto now = std::chrono::system_clock::now();
  return std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
}

[[nodiscard]] inline std::string make_station_id(std::string_view url) {
  const std::string normalized = to_lower_ascii(trim(url));
  std::uint64_t hash = 14695981039346656037ULL;
  for (const unsigned char byte : normalized) {
    hash ^= static_cast<std::uint64_t>(byte);
    hash *= 1099511628211ULL;
  }
  return std::format("st-{:016x}", hash);
}

inline constexpr std::size_t kMaxRecentStations = 12u;

inline void record_recent_station(std::vector<Station>& recent, const Station& station) {
  if (station.name.empty() && station.stream_url.empty()) return;
  const std::string norm_url = to_lower_ascii(trim(station.stream_url));
  std::erase_if(recent, [&](const Station& s) {
    if (!station.id.empty() && s.id == station.id) return true;
    if (!norm_url.empty() && to_lower_ascii(trim(s.stream_url)) == norm_url) return true;
    return false;
  });
  recent.insert(recent.begin(), station);
  if (recent.size() > kMaxRecentStations) {
    recent.resize(kMaxRecentStations);
  }
}

[[nodiscard]] inline bool station_matches_query(const Station& st, std::string_view query) {
  const std::string q = to_lower_ascii(trim(query));
  if (q.empty()) return true;

  std::string hay;
  hay.reserve(st.name.size() + st.country.size() + st.language.size() +
              st.codec.size() + st.stream_url.size() + 64u);
  auto append_field = [&](std::string_view field) {
    if (!field.empty()) {
      hay += to_lower_ascii(field);
      hay.push_back(' ');
    }
  };
  append_field(st.name);
  append_field(st.country);
  append_field(st.country_code);
  append_field(st.language);
  append_field(st.codec);
  append_field(st.stream_url);
  for (const auto& tag : st.tags) {
    append_field(tag);
  }

  std::size_t pos = 0u;
  while (pos < q.size()) {
    while (pos < q.size() && (q[pos] == ' ' || q[pos] == '\t' || q[pos] == '\r' || q[pos] == '\n')) {
      ++pos;
    }
    if (pos >= q.size()) break;
    std::size_t end = pos;
    while (end < q.size() && q[end] != ' ' && q[end] != '\t' && q[end] != '\r' && q[end] != '\n') {
      ++end;
    }
    const std::string_view tok(q.data() + pos, end - pos);
    if (hay.find(tok) == std::string::npos) {
      return false;
    }
    pos = end;
  }
  return true;
}

}  // namespace pradio
