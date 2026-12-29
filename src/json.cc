// SPDX-License-Identifier: AGPL-3.0-only
// pradio.json: knot-backed JSON serialization/deserialization and helpers.
export module pradio.json;

import std;
import knot;
import pradio.core;

export namespace pradio::json {

std::string escape_json_string(std::string_view input);
std::optional<std::string> extract_json_object(std::string_view text);

std::string serialize_settings(const AppSettings& settings);
std::expected<AppSettings, std::string> parse_settings(std::string_view text);

std::string serialize_library(const LibraryState& library);
std::expected<LibraryState, std::string> parse_library(std::string_view text);

std::string serialize_backup(const AppSettings& settings, const LibraryState& library);
std::expected<FullBackup, std::string> parse_backup(std::string_view text);

std::expected<std::vector<Station>, std::string> parse_radio_browser_stations(
    std::string_view text, std::size_t* raw_count_out = nullptr);
std::expected<std::vector<std::string>, std::string> parse_radio_browser_servers(std::string_view text);
std::expected<std::vector<DirectoryCountry>, std::string> parse_radio_browser_countries(std::string_view text);
std::expected<std::vector<DirectoryFacet>, std::string> parse_radio_browser_facets(std::string_view text);

std::string serialize_catalog(const std::vector<Station>& stations, std::int64_t updated_epoch_ms = 0);
std::expected<std::vector<Station>, std::string> parse_catalog(std::string_view text);

}  // namespace pradio::json

namespace pradio::json::detail {

struct audio_fx_doc {
  bool eq_enabled = false;
  std::string eq_preset = "flat";
  std::vector<double> eq_bands_db = {0.0, 0.0, 0.0, 0.0, 0.0};
  bool loudness_normalization = false;
  std::string drc_mode = "off";
  bool limiter_enabled = true;
  std::map<std::string, double> station_gain_db;
};
consteval auto json_schema(knot::type<audio_fx_doc>) { return knot::schema<audio_fx_doc>(); }

struct audio_doc {
  double volume = 0.85;
  bool muted = false;
  std::string volume_mode = "system";
  std::int32_t buffer_ms = 600;
  std::int32_t sleep_timer_minutes = 0;
  bool sleep_fade_out = true;
  bool auto_reconnect = true;
  bool keep_screen_on = false;
  bool background_playback = true;
  std::int32_t record_duration_sec = 300;
  audio_fx_doc fx;
};
consteval auto json_schema(knot::type<audio_doc>) { return knot::schema<audio_doc>(); }

struct uniqueness_doc {
  std::string mode = "algorithmic";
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
  std::vector<std::string> ad_keywords;
};
consteval auto json_schema(knot::type<uniqueness_doc>) { return knot::schema<uniqueness_doc>(); }

struct llm_doc {
  std::string provider = "openai_compatible";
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
  std::string local_ai_profile = "off";
  std::string local_model_path;
  std::int32_t local_threads = 4;
  std::int32_t local_context_tokens = 1024;
};
consteval auto json_schema(knot::type<llm_doc>) { return knot::schema<llm_doc>(); }

struct audio_id_doc {
  std::string provider = "off";
  std::string endpoint_url = "https://api.audd.io/";
  std::string api_key;
  bool auto_identify_on_unknown = false;
  std::int32_t sample_seconds = 6;
};
consteval auto json_schema(knot::type<audio_id_doc>) { return knot::schema<audio_id_doc>(); }

struct tts_doc {
  bool enabled = false;
  std::string backend = "system";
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
};
consteval auto json_schema(knot::type<tts_doc>) { return knot::schema<tts_doc>(); }

struct appearance_doc {
  std::string theme_mode = "dark";
  std::string palette_style = "tonal_spot";
  std::int32_t seed_preset = 0;
  std::int32_t ui_scale_percent = 100;
  bool reduced_motion = false;
  bool show_visualizer = true;
};
consteval auto json_schema(knot::type<appearance_doc>) { return knot::schema<appearance_doc>(); }

struct translation_doc {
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
};
consteval auto json_schema(knot::type<translation_doc>) { return knot::schema<translation_doc>(); }

struct settings_doc {
  audio_doc audio;
  uniqueness_doc uniqueness;
  llm_doc llm;
  audio_id_doc audio_id;
  tts_doc tts;
  translation_doc translation;
  appearance_doc appearance;
  std::string last_station_id;
  std::string directory_mirror;
};
consteval auto json_schema(knot::type<settings_doc>) { return knot::schema<settings_doc>(); }

struct audio_fx_read_doc {
  std::optional<bool> eq_enabled;
  std::optional<std::string> eq_preset;
  std::optional<std::vector<double>> eq_bands_db;
  std::optional<bool> loudness_normalization;
  std::optional<std::string> drc_mode;
  std::optional<bool> limiter_enabled;
  std::optional<std::map<std::string, double>> station_gain_db;
};
consteval auto json_schema(knot::type<audio_fx_read_doc>) { return knot::schema<audio_fx_read_doc>(); }

struct audio_read_doc {
  std::optional<double> volume;
  std::optional<bool> muted;
  std::optional<std::string> volume_mode;
  std::optional<std::int32_t> buffer_ms;
  std::optional<std::int32_t> sleep_timer_minutes;
  std::optional<bool> sleep_fade_out;
  std::optional<bool> auto_reconnect;
  std::optional<bool> keep_screen_on;
  std::optional<bool> background_playback;
  std::optional<std::int32_t> record_duration_sec;
  std::optional<audio_fx_read_doc> fx;
};
consteval auto json_schema(knot::type<audio_read_doc>) { return knot::schema<audio_read_doc>(); }

struct uniqueness_read_doc {
  std::optional<std::string> mode;
  std::optional<bool> auto_switch_enabled;
  std::optional<std::string> active_folder_id;
  std::optional<std::int32_t> check_interval_sec;
  std::optional<double> novelty_threshold;
  std::optional<double> hysteresis_margin;
  std::optional<std::int32_t> min_listen_sec;
  std::optional<std::int32_t> switch_cooldown_sec;
  std::optional<std::int32_t> recent_ban_sec;
  std::optional<std::int32_t> confirm_checks;
  std::optional<bool> background_probe_enabled;
  std::optional<std::int32_t> probe_audio_sec;
  std::optional<std::int32_t> probe_interval_sec;
  std::optional<bool> data_saver_mode;
  std::optional<std::int32_t> max_fingerprint_blocks;
  std::optional<bool> persist_fingerprints;
  std::optional<bool> silence_skip_enabled;
  std::optional<std::vector<std::string>> ad_keywords;
};
consteval auto json_schema(knot::type<uniqueness_read_doc>) { return knot::schema<uniqueness_read_doc>(); }

struct llm_read_doc {
  std::optional<std::string> provider;
  std::optional<std::string> base_url;
  std::optional<std::string> api_key;
  std::optional<std::string> model;
  std::optional<std::string> system_prompt_override;
  std::optional<std::map<std::string, std::string>> custom_headers;
  std::optional<double> temperature;
  std::optional<std::int32_t> max_tokens;
  std::optional<std::int32_t> timeout_ms;
  std::optional<std::int32_t> min_interval_sec;
  std::optional<std::int32_t> max_requests_per_hour;
  std::optional<std::int32_t> max_requests_per_day;
  std::optional<std::string> local_ai_profile;
  std::optional<std::string> local_model_path;
  std::optional<std::int32_t> local_threads;
  std::optional<std::int32_t> local_context_tokens;
};
consteval auto json_schema(knot::type<llm_read_doc>) { return knot::schema<llm_read_doc>(); }

struct audio_id_read_doc {
  std::optional<std::string> provider;
  std::optional<std::string> endpoint_url;
  std::optional<std::string> api_key;
  std::optional<bool> auto_identify_on_unknown;
  std::optional<std::int32_t> sample_seconds;
};
consteval auto json_schema(knot::type<audio_id_read_doc>) { return knot::schema<audio_id_read_doc>(); }

struct tts_read_doc {
  std::optional<bool> enabled;
  std::optional<std::string> backend;
  std::optional<bool> announce_station;
  std::optional<bool> announce_track;
  std::optional<std::string> station_template;
  std::optional<std::string> track_template;
  std::optional<double> volume;
  std::optional<double> rate;
  std::optional<double> duck_ratio;
  std::optional<std::int32_t> debounce_ms;
  std::optional<std::int32_t> min_gap_ms;
  std::optional<bool> quiet_hours_enabled;
  std::optional<std::string> quiet_start;
  std::optional<std::string> quiet_end;
  std::optional<std::string> remote_base_url;
  std::optional<std::string> remote_api_key;
  std::optional<std::string> remote_model;
  std::optional<std::string> remote_voice;
};
consteval auto json_schema(knot::type<tts_read_doc>) { return knot::schema<tts_read_doc>(); }

struct appearance_read_doc {
  std::optional<std::string> theme_mode;
  std::optional<std::string> palette_style;
  std::optional<std::int32_t> seed_preset;
  std::optional<std::int32_t> ui_scale_percent;
  std::optional<bool> reduced_motion;
  std::optional<bool> show_visualizer;
};
consteval auto json_schema(knot::type<appearance_read_doc>) { return knot::schema<appearance_read_doc>(); }

struct translation_read_doc {
  std::optional<bool> enabled;
  std::optional<std::string> target_language;
  std::optional<bool> translate_metadata;
  std::optional<bool> translate_stream;
  std::optional<std::string> stt_base_url;
  std::optional<std::string> stt_api_key;
  std::optional<std::string> stt_model;
  std::optional<std::int32_t> chunk_seconds;
  std::optional<double> temperature;
  std::optional<bool> show_original;
};
consteval auto json_schema(knot::type<translation_read_doc>) { return knot::schema<translation_read_doc>(); }

struct settings_read_doc {
  std::optional<audio_read_doc> audio;
  std::optional<uniqueness_read_doc> uniqueness;
  std::optional<llm_read_doc> llm;
  std::optional<audio_id_read_doc> audio_id;
  std::optional<tts_read_doc> tts;
  std::optional<translation_read_doc> translation;
  std::optional<appearance_read_doc> appearance;
  std::optional<std::string> last_station_id;
  std::optional<std::string> directory_mirror;
};
consteval auto json_schema(knot::type<settings_read_doc>) { return knot::schema<settings_read_doc>(); }

struct station_doc {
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
};
consteval auto json_schema(knot::type<station_doc>) { return knot::schema<station_doc>(); }

struct folder_doc {
  std::string id;
  std::string name;
  std::vector<std::string> station_ids;
};
consteval auto json_schema(knot::type<folder_doc>) { return knot::schema<folder_doc>(); }

struct history_entry_doc {
  std::string station_id;
  std::string station_name;
  std::string track_title;
  std::int64_t played_epoch_ms = 0;
  std::int32_t duration_sec = 0;
  double novelty_score = 1.0;
  bool was_auto_switched = false;
};
consteval auto json_schema(knot::type<history_entry_doc>) { return knot::schema<history_entry_doc>(); }

struct alarm_doc {
  std::string id;
  bool enabled = true;
  std::string label;
  std::string station_id;
  std::int32_t hour = 7;
  std::int32_t minute = 0;
  std::uint32_t weekdays_mask = 0;
  std::int32_t fade_in_sec = 20;
  std::int32_t snooze_minutes = 5;
  std::string last_fired_date;
};
consteval auto json_schema(knot::type<alarm_doc>) { return knot::schema<alarm_doc>(); }

struct scheduled_recording_doc {
  std::string id;
  bool enabled = true;
  std::string label;
  std::string station_id;
  std::int32_t hour = 20;
  std::int32_t minute = 0;
  std::int32_t duration_sec = 1800;
  std::uint32_t weekdays_mask = 0;
  std::string last_fired_date;
};
consteval auto json_schema(knot::type<scheduled_recording_doc>) { return knot::schema<scheduled_recording_doc>(); }

struct library_doc {
  std::vector<station_doc> saved_stations;
  std::vector<folder_doc> folders;
  std::vector<history_entry_doc> history;
  std::vector<alarm_doc> alarms;
  std::vector<scheduled_recording_doc> scheduled_recordings;
  std::vector<station_doc> recent_stations;
};
consteval auto json_schema(knot::type<library_doc>) { return knot::schema<library_doc>(); }

struct backup_doc {
  std::string app = "progressive-radio";
  std::int32_t schema_version = 1;
  settings_doc settings;
  library_doc library;
};
consteval auto json_schema(knot::type<backup_doc>) { return knot::schema<backup_doc>(); }

struct station_read_doc {
  std::optional<std::string> id;
  std::optional<std::string> name;
  std::optional<std::string> stream_url;
  std::optional<std::string> homepage;
  std::optional<std::string> favicon_url;
  std::optional<std::string> country;
  std::optional<std::string> country_code;
  std::optional<std::string> language;
  std::optional<std::vector<std::string>> tags;
  std::optional<std::string> codec;
  std::optional<std::int32_t> bitrate;
  std::optional<std::int32_t> votes;
  std::optional<std::int32_t> click_count;
  std::optional<bool> is_custom;
};
consteval auto json_schema(knot::type<station_read_doc>) { return knot::schema<station_read_doc>(); }

struct folder_read_doc {
  std::optional<std::string> id;
  std::optional<std::string> name;
  std::optional<std::vector<std::string>> station_ids;
};
consteval auto json_schema(knot::type<folder_read_doc>) { return knot::schema<folder_read_doc>(); }

struct history_entry_read_doc {
  std::optional<std::string> station_id;
  std::optional<std::string> station_name;
  std::optional<std::string> track_title;
  std::optional<std::int64_t> played_epoch_ms;
  std::optional<std::int32_t> duration_sec;
  std::optional<double> novelty_score;
  std::optional<bool> was_auto_switched;
};
consteval auto json_schema(knot::type<history_entry_read_doc>) { return knot::schema<history_entry_read_doc>(); }

struct alarm_read_doc {
  std::optional<std::string> id;
  std::optional<bool> enabled;
  std::optional<std::string> label;
  std::optional<std::string> station_id;
  std::optional<std::int32_t> hour;
  std::optional<std::int32_t> minute;
  std::optional<std::uint32_t> weekdays_mask;
  std::optional<std::int32_t> fade_in_sec;
  std::optional<std::int32_t> snooze_minutes;
  std::optional<std::string> last_fired_date;
};
consteval auto json_schema(knot::type<alarm_read_doc>) { return knot::schema<alarm_read_doc>(); }

struct scheduled_recording_read_doc {
  std::optional<std::string> id;
  std::optional<bool> enabled;
  std::optional<std::string> label;
  std::optional<std::string> station_id;
  std::optional<std::int32_t> hour;
  std::optional<std::int32_t> minute;
  std::optional<std::int32_t> duration_sec;
  std::optional<std::uint32_t> weekdays_mask;
  std::optional<std::string> last_fired_date;
};
consteval auto json_schema(knot::type<scheduled_recording_read_doc>) { return knot::schema<scheduled_recording_read_doc>(); }

struct library_read_doc {
  std::optional<std::vector<station_read_doc>> saved_stations;
  std::optional<std::vector<folder_read_doc>> folders;
  std::optional<std::vector<history_entry_read_doc>> history;
  std::optional<std::vector<alarm_read_doc>> alarms;
  std::optional<std::vector<scheduled_recording_read_doc>> scheduled_recordings;
  std::optional<std::vector<station_read_doc>> recent_stations;
};
consteval auto json_schema(knot::type<library_read_doc>) { return knot::schema<library_read_doc>(); }

struct backup_read_doc {
  std::optional<std::string> app;
  std::optional<std::int32_t> schema_version;
  std::optional<settings_read_doc> settings;
  std::optional<library_read_doc> library;
};
consteval auto json_schema(knot::type<backup_read_doc>) { return knot::schema<backup_read_doc>(); }

struct rb_station_dto {
  std::optional<std::string> stationuuid;
  std::optional<std::string> name;
  std::optional<std::string> url_resolved;
  std::optional<std::string> url;
  std::optional<std::string> homepage;
  std::optional<std::string> favicon;
  std::optional<std::string> country;
  std::optional<std::string> countrycode;
  std::optional<std::string> language;
  std::optional<std::string> tags;
  std::optional<std::string> codec;
  std::optional<std::int32_t> bitrate;
  std::optional<std::int32_t> votes;
  std::optional<std::int32_t> clickcount;
};
consteval auto json_schema(knot::type<rb_station_dto>) { return knot::schema<rb_station_dto>(); }

struct rb_country_dto {
  std::optional<std::string> name;
  std::optional<std::string> iso_3166_1;
  std::optional<std::int32_t> stationcount;
};
consteval auto json_schema(knot::type<rb_country_dto>) { return knot::schema<rb_country_dto>(); }

struct rb_facet_dto {
  std::optional<std::string> name;
  std::optional<std::int32_t> stationcount;
};
consteval auto json_schema(knot::type<rb_facet_dto>) { return knot::schema<rb_facet_dto>(); }

struct catalog_doc {
  std::int32_t version = 1;
  std::int64_t updated_epoch_ms = 0;
  std::vector<station_doc> stations;
};
consteval auto json_schema(knot::type<catalog_doc>) { return knot::schema<catalog_doc>(); }

struct catalog_read_doc {
  std::optional<std::int32_t> version;
  std::optional<std::int64_t> updated_epoch_ms;
  std::optional<std::vector<station_read_doc>> stations;
};
consteval auto json_schema(knot::type<catalog_read_doc>) { return knot::schema<catalog_read_doc>(); }

[[nodiscard]] inline std::string format_knot_error(const knot::error& err) {
  return std::format("JSON error: {} at offset {}", err.message, err.offset);
}

[[nodiscard]] inline std::string_view trim_view(std::string_view sv) noexcept {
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

[[nodiscard]] inline std::vector<std::string> split_tags(std::string_view raw) {
  std::vector<std::string> tags;
  std::size_t start = 0;
  while (start <= raw.size()) {
    const std::size_t comma = raw.find(',', start);
    const std::string_view piece = comma == std::string_view::npos
                                       ? raw.substr(start)
                                       : raw.substr(start, comma - start);
    const std::string cleaned = trim(piece);
    if (!cleaned.empty()) {
      tags.push_back(cleaned);
    }
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return tags;
}

[[nodiscard]] inline station_doc to_station_doc(const Station& s) {
  return station_doc{
      .id = s.id,
      .name = s.name,
      .stream_url = s.stream_url,
      .homepage = s.homepage,
      .favicon_url = s.favicon_url,
      .country = s.country,
      .country_code = s.country_code,
      .language = s.language,
      .tags = s.tags,
      .codec = s.codec,
      .bitrate = s.bitrate,
      .votes = s.votes,
      .click_count = s.click_count,
      .is_custom = s.is_custom,
  };
}

[[nodiscard]] inline Station from_station_read_doc(const station_read_doc& d) {
  Station s;
  s.id = trim(d.id.value_or(""));
  s.name = trim(d.name.value_or(""));
  s.stream_url = trim(d.stream_url.value_or(""));
  s.homepage = trim(d.homepage.value_or(""));
  s.favicon_url = trim(d.favicon_url.value_or(""));
  s.country = trim(d.country.value_or(""));
  s.country_code = trim(d.country_code.value_or(""));
  s.language = trim(d.language.value_or(""));
  s.tags = d.tags.value_or(std::vector<std::string>{});
  s.codec = trim(d.codec.value_or(""));
  s.bitrate = std::max<std::int32_t>(0, d.bitrate.value_or(0));
  s.votes = d.votes.value_or(0);
  s.click_count = std::max<std::int32_t>(0, d.click_count.value_or(0));
  s.is_custom = d.is_custom.value_or(false);
  if (s.id.empty() && !s.stream_url.empty()) {
    s.id = make_station_id(s.stream_url);
  }
  return s;
}

}  // namespace pradio::json::detail

export namespace pradio::json {

std::string escape_json_string(std::string_view input) {
  constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(input.size() + 16);
  for (const char ch : input) {
    const auto byte = static_cast<unsigned char>(ch);
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (byte < 0x20) {
          out += "\\u00";
          out += kHex[(byte >> 4) & 0x0F];
          out += kHex[byte & 0x0F];
        } else {
          out += ch;
        }
        break;
    }
  }
  return out;
}

std::optional<std::string> extract_json_object(std::string_view text) {
  if (text.empty()) return std::nullopt;

  auto find_balanced = [](std::string_view s, std::size_t open_pos) -> std::optional<std::size_t> {
    int depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (std::size_t i = open_pos; i < s.size(); ++i) {
      const char c = s[i];
      if (in_string) {
        if (escaped) {
          escaped = false;
        } else if (c == '\\') {
          escaped = true;
        } else if (c == '"') {
          in_string = false;
        }
        continue;
      }
      if (c == '"') {
        in_string = true;
      } else if (c == '{') {
        ++depth;
      } else if (c == '}') {
        --depth;
        if (depth == 0) return i;
      }
    }
    return std::nullopt;
  };

  auto is_json_object = [](std::string_view candidate) -> bool {
    auto parsed = knot::try_read<knot::value>(candidate);
    return parsed && parsed->is<knot::value::object>();
  };

  std::optional<std::string> first_balanced;

  auto find_in_region = [&](std::string_view region) -> std::optional<std::string> {
    std::size_t pos = 0;
    while ((pos = region.find('{', pos)) != std::string_view::npos) {
      if (const auto close = find_balanced(region, pos)) {
        std::string candidate(region.substr(pos, *close - pos + 1));
        if (!first_balanced) {
          first_balanced = candidate;
        }
        if (is_json_object(candidate)) {
          return candidate;
        }
      }
      ++pos;
    }
    return std::nullopt;
  };

  // Prefer candidates inside markdown fenced code blocks.
  std::size_t fence = 0;
  while ((fence = text.find("```", fence)) != std::string_view::npos) {
    const std::size_t block_start = fence + 3;
    const std::size_t block_end = text.find("```", block_start);
    if (block_end == std::string_view::npos) break;
    std::string_view block = text.substr(block_start, block_end - block_start);
    if (const std::size_t nl = block.find('\n'); nl != std::string_view::npos) {
      const std::string_view header = detail::trim_view(block.substr(0, nl));
      // Strip optional language tag (e.g., "json" or "JSON") when present.
      if (header.find('{') == std::string_view::npos && header.find(':') == std::string_view::npos) {
        block = block.substr(nl + 1);
      }
    }
    if (auto found = find_in_region(block)) {
      return found;
    }
    fence = block_end + 3;
  }

  if (auto found = find_in_region(text)) {
    return found;
  }
  return first_balanced;
}

std::string serialize_settings(const AppSettings& settings) {
  using namespace detail;
  settings_doc doc;
  doc.audio = audio_doc{
      .volume = settings.audio.volume,
      .muted = settings.audio.muted,
      .volume_mode = std::string(to_string(settings.audio.volume_mode)),
      .buffer_ms = settings.audio.buffer_ms,
      .sleep_timer_minutes = settings.audio.sleep_timer_minutes,
      .sleep_fade_out = settings.audio.sleep_fade_out,
      .auto_reconnect = settings.audio.auto_reconnect,
      .keep_screen_on = settings.audio.keep_screen_on,
      .background_playback = settings.audio.background_playback,
      .record_duration_sec = settings.audio.record_duration_sec,
      .fx = audio_fx_doc{
          .eq_enabled = settings.audio.fx.eq_enabled,
          .eq_preset = std::string(to_string(settings.audio.fx.eq_preset)),
          .eq_bands_db = std::vector<double>(settings.audio.fx.eq_bands_db.begin(),
                                             settings.audio.fx.eq_bands_db.end()),
          .loudness_normalization = settings.audio.fx.loudness_normalization,
          .drc_mode = std::string(to_string(settings.audio.fx.drc_mode)),
          .limiter_enabled = settings.audio.fx.limiter_enabled,
          .station_gain_db = settings.audio.fx.station_gain_db,
      },
  };
  doc.uniqueness = uniqueness_doc{
      .mode = std::string(to_string(settings.uniqueness.mode)),
      .auto_switch_enabled = settings.uniqueness.auto_switch_enabled,
      .active_folder_id = settings.uniqueness.active_folder_id,
      .check_interval_sec = settings.uniqueness.check_interval_sec,
      .novelty_threshold = settings.uniqueness.novelty_threshold,
      .hysteresis_margin = settings.uniqueness.hysteresis_margin,
      .min_listen_sec = settings.uniqueness.min_listen_sec,
      .switch_cooldown_sec = settings.uniqueness.switch_cooldown_sec,
      .recent_ban_sec = settings.uniqueness.recent_ban_sec,
      .confirm_checks = settings.uniqueness.confirm_checks,
      .background_probe_enabled = settings.uniqueness.background_probe_enabled,
      .probe_audio_sec = settings.uniqueness.probe_audio_sec,
      .probe_interval_sec = settings.uniqueness.probe_interval_sec,
      .data_saver_mode = settings.uniqueness.data_saver_mode,
      .max_fingerprint_blocks = settings.uniqueness.max_fingerprint_blocks,
      .persist_fingerprints = settings.uniqueness.persist_fingerprints,
      .silence_skip_enabled = settings.uniqueness.silence_skip_enabled,
      .ad_keywords = settings.uniqueness.ad_keywords,
  };
  doc.llm = llm_doc{
      .provider = std::string(to_string(settings.llm.provider)),
      .base_url = settings.llm.base_url,
      .api_key = settings.llm.api_key,
      .model = settings.llm.model,
      .system_prompt_override = settings.llm.system_prompt_override,
      .custom_headers = settings.llm.custom_headers,
      .temperature = settings.llm.temperature,
      .max_tokens = settings.llm.max_tokens,
      .timeout_ms = settings.llm.timeout_ms,
      .min_interval_sec = settings.llm.min_interval_sec,
      .max_requests_per_hour = settings.llm.max_requests_per_hour,
      .max_requests_per_day = settings.llm.max_requests_per_day,
      .local_ai_profile = std::string(to_string(settings.llm.local_ai_profile)),
      .local_model_path = settings.llm.local_model_path,
      .local_threads = settings.llm.local_threads,
      .local_context_tokens = settings.llm.local_context_tokens,
  };
  doc.audio_id = audio_id_doc{
      .provider = std::string(to_string(settings.audio_id.provider)),
      .endpoint_url = settings.audio_id.endpoint_url,
      .api_key = settings.audio_id.api_key,
      .auto_identify_on_unknown = settings.audio_id.auto_identify_on_unknown,
      .sample_seconds = settings.audio_id.sample_seconds,
  };
  doc.tts = tts_doc{
      .enabled = settings.tts.enabled,
      .backend = std::string(to_string(settings.tts.backend)),
      .announce_station = settings.tts.announce_station,
      .announce_track = settings.tts.announce_track,
      .station_template = settings.tts.station_template,
      .track_template = settings.tts.track_template,
      .volume = settings.tts.volume,
      .rate = settings.tts.rate,
      .duck_ratio = settings.tts.duck_ratio,
      .debounce_ms = settings.tts.debounce_ms,
      .min_gap_ms = settings.tts.min_gap_ms,
      .quiet_hours_enabled = settings.tts.quiet_hours_enabled,
      .quiet_start = settings.tts.quiet_start,
      .quiet_end = settings.tts.quiet_end,
      .remote_base_url = settings.tts.remote_base_url,
      .remote_api_key = settings.tts.remote_api_key,
      .remote_model = settings.tts.remote_model,
      .remote_voice = settings.tts.remote_voice,
  };
  doc.translation = translation_doc{
      .enabled = settings.translation.enabled,
      .target_language = settings.translation.target_language,
      .translate_metadata = settings.translation.translate_metadata,
      .translate_stream = settings.translation.translate_stream,
      .stt_base_url = settings.translation.stt_base_url,
      .stt_api_key = settings.translation.stt_api_key,
      .stt_model = settings.translation.stt_model,
      .chunk_seconds = settings.translation.chunk_seconds,
      .temperature = settings.translation.temperature,
      .show_original = settings.translation.show_original,
  };
  doc.appearance = appearance_doc{
      .theme_mode = std::string(to_string(settings.appearance.theme_mode)),
      .palette_style = std::string(to_string(settings.appearance.palette_style)),
      .seed_preset = settings.appearance.seed_preset,
      .ui_scale_percent = settings.appearance.ui_scale_percent,
      .reduced_motion = settings.appearance.reduced_motion,
      .show_visualizer = settings.appearance.show_visualizer,
  };
  doc.last_station_id = settings.last_station_id;
  doc.directory_mirror = settings.directory_mirror;
  return knot::to_json_string(doc);
}

std::expected<AppSettings, std::string> parse_settings(std::string_view text) {
  using namespace detail;
  const auto parsed = knot::try_read<settings_read_doc>(text);
  if (!parsed) {
    return std::unexpected(format_knot_error(parsed.error()));
  }

  AppSettings out;
  const auto& doc = *parsed;
  if (doc.audio) {
    const auto& a = *doc.audio;
    if (a.volume) out.audio.volume = std::clamp(*a.volume, 0.0, 1.0);
    if (a.muted) out.audio.muted = *a.muted;
    if (a.volume_mode) out.audio.volume_mode = volume_control_mode_from_string(*a.volume_mode);
    if (a.buffer_ms) out.audio.buffer_ms = std::clamp<std::int32_t>(*a.buffer_ms, 150, 3000);
    if (a.sleep_timer_minutes) out.audio.sleep_timer_minutes = std::max<std::int32_t>(0, *a.sleep_timer_minutes);
    if (a.sleep_fade_out) out.audio.sleep_fade_out = *a.sleep_fade_out;
    if (a.auto_reconnect) out.audio.auto_reconnect = *a.auto_reconnect;
    if (a.keep_screen_on) out.audio.keep_screen_on = *a.keep_screen_on;
    if (a.background_playback) out.audio.background_playback = *a.background_playback;
    if (a.record_duration_sec) out.audio.record_duration_sec = std::clamp<std::int32_t>(*a.record_duration_sec, 0, 86400);
    if (a.fx) {
      const auto& fx = *a.fx;
      if (fx.eq_enabled) out.audio.fx.eq_enabled = *fx.eq_enabled;
      if (fx.eq_preset) out.audio.fx.eq_preset = eq_preset_from_string(*fx.eq_preset);
      if (fx.eq_bands_db) {
        for (std::size_t i = 0; i < 5u && i < fx.eq_bands_db->size(); ++i) {
          const double v = (*fx.eq_bands_db)[i];
          out.audio.fx.eq_bands_db[i] = std::isfinite(v) ? std::clamp(v, -12.0, 12.0) : 0.0;
        }
      }
      if (fx.loudness_normalization) out.audio.fx.loudness_normalization = *fx.loudness_normalization;
      if (fx.drc_mode) out.audio.fx.drc_mode = drc_mode_from_string(*fx.drc_mode);
      if (fx.limiter_enabled) out.audio.fx.limiter_enabled = *fx.limiter_enabled;
      if (fx.station_gain_db) {
        out.audio.fx.station_gain_db.clear();
        for (const auto& [sid, db] : *fx.station_gain_db) {
          if (!sid.empty() && std::isfinite(db)) {
            out.audio.fx.station_gain_db[sid] = std::clamp(db, -12.0, 12.0);
          }
        }
      }
    }
  }
  if (doc.uniqueness) {
    const auto& u = *doc.uniqueness;
    if (u.mode) out.uniqueness.mode = uniqueness_mode_from_string(*u.mode);
    if (u.auto_switch_enabled) out.uniqueness.auto_switch_enabled = *u.auto_switch_enabled;
    if (u.active_folder_id) out.uniqueness.active_folder_id = *u.active_folder_id;
    if (u.check_interval_sec) out.uniqueness.check_interval_sec = std::max<std::int32_t>(5, *u.check_interval_sec);
    if (u.novelty_threshold) out.uniqueness.novelty_threshold = std::clamp(*u.novelty_threshold, 0.0, 1.0);
    if (u.hysteresis_margin) out.uniqueness.hysteresis_margin = std::clamp(*u.hysteresis_margin, 0.0, 1.0);
    if (u.min_listen_sec) out.uniqueness.min_listen_sec = std::max<std::int32_t>(0, *u.min_listen_sec);
    if (u.switch_cooldown_sec) out.uniqueness.switch_cooldown_sec = std::max<std::int32_t>(0, *u.switch_cooldown_sec);
    if (u.recent_ban_sec) out.uniqueness.recent_ban_sec = std::max<std::int32_t>(0, *u.recent_ban_sec);
    if (u.confirm_checks) out.uniqueness.confirm_checks = std::max<std::int32_t>(1, *u.confirm_checks);
    if (u.background_probe_enabled) out.uniqueness.background_probe_enabled = *u.background_probe_enabled;
    if (u.probe_audio_sec) out.uniqueness.probe_audio_sec = std::clamp<std::int32_t>(*u.probe_audio_sec, 2, 30);
    if (u.probe_interval_sec) out.uniqueness.probe_interval_sec = std::max<std::int32_t>(10, *u.probe_interval_sec);
    if (u.data_saver_mode) out.uniqueness.data_saver_mode = *u.data_saver_mode;
    if (u.max_fingerprint_blocks) {
      out.uniqueness.max_fingerprint_blocks = std::max<std::int32_t>(100, *u.max_fingerprint_blocks);
    }
    if (u.persist_fingerprints) out.uniqueness.persist_fingerprints = *u.persist_fingerprints;
    if (u.silence_skip_enabled) out.uniqueness.silence_skip_enabled = *u.silence_skip_enabled;
    if (u.ad_keywords) out.uniqueness.ad_keywords = *u.ad_keywords;
  }
  if (doc.llm) {
    const auto& l = *doc.llm;
    if (l.provider) out.llm.provider = llm_provider_kind_from_string(*l.provider);
    if (l.base_url) out.llm.base_url = *l.base_url;
    if (l.api_key) out.llm.api_key = *l.api_key;
    if (l.model) out.llm.model = *l.model;
    if (l.system_prompt_override) out.llm.system_prompt_override = *l.system_prompt_override;
    if (l.custom_headers) out.llm.custom_headers = *l.custom_headers;
    if (l.temperature) out.llm.temperature = std::clamp(*l.temperature, 0.0, 2.0);
    if (l.max_tokens) out.llm.max_tokens = std::clamp<std::int32_t>(*l.max_tokens, 16, 4096);
    if (l.timeout_ms) out.llm.timeout_ms = std::max<std::int32_t>(1000, *l.timeout_ms);
    if (l.min_interval_sec) out.llm.min_interval_sec = std::max<std::int32_t>(0, *l.min_interval_sec);
    if (l.max_requests_per_hour) out.llm.max_requests_per_hour = std::max<std::int32_t>(1, *l.max_requests_per_hour);
    if (l.max_requests_per_day) out.llm.max_requests_per_day = std::max<std::int32_t>(1, *l.max_requests_per_day);
    if (l.local_ai_profile) out.llm.local_ai_profile = local_ai_profile_from_string(*l.local_ai_profile);
    if (l.local_model_path) out.llm.local_model_path = *l.local_model_path;
    if (l.local_threads) out.llm.local_threads = std::clamp<std::int32_t>(*l.local_threads, 1, 16);
    if (l.local_context_tokens) out.llm.local_context_tokens = std::clamp<std::int32_t>(*l.local_context_tokens, 256, 8192);
  }
  if (doc.audio_id) {
    const auto& aid = *doc.audio_id;
    if (aid.provider) out.audio_id.provider = audio_id_provider_kind_from_string(*aid.provider);
    if (aid.endpoint_url) out.audio_id.endpoint_url = *aid.endpoint_url;
    if (aid.api_key) out.audio_id.api_key = *aid.api_key;
    if (aid.auto_identify_on_unknown) out.audio_id.auto_identify_on_unknown = *aid.auto_identify_on_unknown;
    if (aid.sample_seconds) out.audio_id.sample_seconds = std::clamp<std::int32_t>(*aid.sample_seconds, 3, 15);
  }
  if (doc.tts) {
    const auto& t = *doc.tts;
    if (t.enabled) out.tts.enabled = *t.enabled;
    if (t.backend) out.tts.backend = tts_backend_kind_from_string(*t.backend);
    if (t.announce_station) out.tts.announce_station = *t.announce_station;
    if (t.announce_track) out.tts.announce_track = *t.announce_track;
    if (t.station_template) out.tts.station_template = *t.station_template;
    if (t.track_template) out.tts.track_template = *t.track_template;
    if (t.volume) out.tts.volume = std::clamp(*t.volume, 0.0, 1.0);
    if (t.rate) out.tts.rate = std::clamp(*t.rate, 0.25, 3.0);
    if (t.duck_ratio) out.tts.duck_ratio = std::clamp(*t.duck_ratio, 0.0, 1.0);
    if (t.debounce_ms) out.tts.debounce_ms = std::max<std::int32_t>(0, *t.debounce_ms);
    if (t.min_gap_ms) out.tts.min_gap_ms = std::max<std::int32_t>(0, *t.min_gap_ms);
    if (t.quiet_hours_enabled) out.tts.quiet_hours_enabled = *t.quiet_hours_enabled;
    if (t.quiet_start) out.tts.quiet_start = *t.quiet_start;
    if (t.quiet_end) out.tts.quiet_end = *t.quiet_end;
    if (t.remote_base_url) out.tts.remote_base_url = *t.remote_base_url;
    if (t.remote_api_key) out.tts.remote_api_key = *t.remote_api_key;
    if (t.remote_model) out.tts.remote_model = *t.remote_model;
    if (t.remote_voice) out.tts.remote_voice = *t.remote_voice;
  }
  if (doc.translation) {
    const auto& tr = *doc.translation;
    if (tr.enabled) out.translation.enabled = *tr.enabled;
    if (tr.target_language) {
      std::string lang = trim(*tr.target_language);
      if (!lang.empty()) out.translation.target_language = lang;
    }
    if (tr.translate_metadata) out.translation.translate_metadata = *tr.translate_metadata;
    if (tr.translate_stream) out.translation.translate_stream = *tr.translate_stream;
    if (tr.stt_base_url) out.translation.stt_base_url = *tr.stt_base_url;
    if (tr.stt_api_key) out.translation.stt_api_key = *tr.stt_api_key;
    if (tr.stt_model) out.translation.stt_model = *tr.stt_model;
    if (tr.chunk_seconds) out.translation.chunk_seconds = std::clamp<std::int32_t>(*tr.chunk_seconds, 4, 10);
    if (tr.temperature) out.translation.temperature = std::clamp(*tr.temperature, 0.0, 2.0);
    if (tr.show_original) out.translation.show_original = *tr.show_original;
  }
  if (doc.appearance) {
    const auto& a = *doc.appearance;
    if (a.theme_mode) out.appearance.theme_mode = theme_mode_from_string(*a.theme_mode);
    if (a.palette_style) out.appearance.palette_style = palette_style_from_string(*a.palette_style);
    if (a.seed_preset) out.appearance.seed_preset = std::clamp<std::int32_t>(*a.seed_preset, 0, 7);
    if (a.ui_scale_percent) out.appearance.ui_scale_percent = std::clamp<std::int32_t>(*a.ui_scale_percent, 75, 200);
    if (a.reduced_motion) out.appearance.reduced_motion = *a.reduced_motion;
    if (a.show_visualizer) out.appearance.show_visualizer = *a.show_visualizer;
  }
  if (doc.last_station_id) out.last_station_id = *doc.last_station_id;
  if (doc.directory_mirror) out.directory_mirror = *doc.directory_mirror;
  return out;
}

std::string serialize_library(const LibraryState& library) {
  using namespace detail;
  library_doc doc;
  doc.saved_stations.reserve(library.saved_stations.size());
  for (const auto& s : library.saved_stations) {
    doc.saved_stations.push_back(to_station_doc(s));
  }
  doc.folders.reserve(library.folders.size());
  for (const auto& f : library.folders) {
    doc.folders.push_back(folder_doc{
        .id = f.id,
        .name = f.name,
        .station_ids = f.station_ids,
    });
  }
  doc.history.reserve(library.history.size());
  for (const auto& h : library.history) {
    doc.history.push_back(history_entry_doc{
        .station_id = h.station_id,
        .station_name = h.station_name,
        .track_title = h.track_title,
        .played_epoch_ms = h.played_epoch_ms,
        .duration_sec = h.duration_sec,
        .novelty_score = h.novelty_score,
        .was_auto_switched = h.was_auto_switched,
    });
  }
  doc.alarms.reserve(library.alarms.size());
  for (const auto& a : library.alarms) {
    doc.alarms.push_back(alarm_doc{
        .id = a.id,
        .enabled = a.enabled,
        .label = a.label,
        .station_id = a.station_id,
        .hour = std::clamp<std::int32_t>(a.hour, 0, 23),
        .minute = std::clamp<std::int32_t>(a.minute, 0, 59),
        .weekdays_mask = a.weekdays_mask & 0x7Fu,
        .fade_in_sec = std::clamp<std::int32_t>(a.fade_in_sec, 0, 300),
        .snooze_minutes = std::clamp<std::int32_t>(a.snooze_minutes, 1, 60),
        .last_fired_date = a.last_fired_date,
    });
  }
  doc.scheduled_recordings.reserve(library.scheduled_recordings.size());
  for (const auto& r : library.scheduled_recordings) {
    doc.scheduled_recordings.push_back(scheduled_recording_doc{
        .id = r.id,
        .enabled = r.enabled,
        .label = r.label,
        .station_id = r.station_id,
        .hour = std::clamp<std::int32_t>(r.hour, 0, 23),
        .minute = std::clamp<std::int32_t>(r.minute, 0, 59),
        .duration_sec = std::clamp<std::int32_t>(r.duration_sec, 60, 86400),
        .weekdays_mask = r.weekdays_mask & 0x7Fu,
        .last_fired_date = r.last_fired_date,
    });
  }
  doc.recent_stations.reserve(library.recent_stations.size());
  for (const auto& s : library.recent_stations) {
    doc.recent_stations.push_back(to_station_doc(s));
  }
  return knot::to_json_string(doc);
}

std::expected<LibraryState, std::string> parse_library(std::string_view text) {
  using namespace detail;
  const auto parsed = knot::try_read<library_read_doc>(text);
  if (!parsed) {
    return std::unexpected(format_knot_error(parsed.error()));
  }

  LibraryState out;
  if (parsed->saved_stations) {
    out.saved_stations.reserve(parsed->saved_stations->size());
    for (const auto& item : *parsed->saved_stations) {
      Station st = from_station_read_doc(item);
      if (!st.stream_url.empty() || !st.name.empty()) {
        out.saved_stations.push_back(std::move(st));
      }
    }
  }
  if (parsed->folders) {
    out.folders.reserve(parsed->folders->size());
    for (const auto& item : *parsed->folders) {
      FavoriteFolder f;
      f.id = trim(item.id.value_or(""));
      f.name = trim(item.name.value_or(""));
      f.station_ids = item.station_ids.value_or(std::vector<std::string>{});
      if (!f.id.empty() || !f.name.empty()) {
        out.folders.push_back(std::move(f));
      }
    }
  }
  if (parsed->history) {
    out.history.reserve(parsed->history->size());
    for (const auto& item : *parsed->history) {
      HistoryEntry h;
      h.station_id = item.station_id.value_or("");
      h.station_name = item.station_name.value_or("");
      h.track_title = item.track_title.value_or("");
      h.played_epoch_ms = item.played_epoch_ms.value_or(0);
      h.duration_sec = item.duration_sec.value_or(0);
      h.novelty_score = item.novelty_score.value_or(1.0);
      h.was_auto_switched = item.was_auto_switched.value_or(false);
      out.history.push_back(std::move(h));
    }
  }
  if (parsed->alarms) {
    out.alarms.reserve(parsed->alarms->size());
    for (const auto& item : *parsed->alarms) {
      AlarmItem a;
      a.id = trim(item.id.value_or(""));
      a.enabled = item.enabled.value_or(true);
      a.label = trim(item.label.value_or(""));
      a.station_id = trim(item.station_id.value_or(""));
      a.hour = std::clamp<std::int32_t>(item.hour.value_or(7), 0, 23);
      a.minute = std::clamp<std::int32_t>(item.minute.value_or(0), 0, 59);
      a.weekdays_mask = item.weekdays_mask.value_or(0u) & 0x7Fu;
      a.fade_in_sec = std::clamp<std::int32_t>(item.fade_in_sec.value_or(20), 0, 300);
      a.snooze_minutes = std::clamp<std::int32_t>(item.snooze_minutes.value_or(5), 1, 60);
      a.last_fired_date = trim(item.last_fired_date.value_or(""));
      if (a.id.empty()) {
        a.id = make_station_id(std::format("alarm:{}:{}:{}", a.hour, a.minute, a.station_id));
      }
      out.alarms.push_back(std::move(a));
    }
  }
  if (parsed->scheduled_recordings) {
    out.scheduled_recordings.reserve(parsed->scheduled_recordings->size());
    for (const auto& item : *parsed->scheduled_recordings) {
      ScheduledRecordingItem r;
      r.id = trim(item.id.value_or(""));
      r.enabled = item.enabled.value_or(true);
      r.label = trim(item.label.value_or(""));
      r.station_id = trim(item.station_id.value_or(""));
      r.hour = std::clamp<std::int32_t>(item.hour.value_or(20), 0, 23);
      r.minute = std::clamp<std::int32_t>(item.minute.value_or(0), 0, 59);
      r.duration_sec = std::clamp<std::int32_t>(item.duration_sec.value_or(1800), 60, 86400);
      r.weekdays_mask = item.weekdays_mask.value_or(0u) & 0x7Fu;
      r.last_fired_date = trim(item.last_fired_date.value_or(""));
      if (r.id.empty()) {
        r.id = make_station_id(std::format("sched:{}:{}:{}", r.hour, r.minute, r.station_id));
      }
      out.scheduled_recordings.push_back(std::move(r));
    }
  }
  if (parsed->recent_stations) {
    out.recent_stations.reserve(std::min<std::size_t>(parsed->recent_stations->size(), kMaxRecentStations));
    for (const auto& item : *parsed->recent_stations) {
      Station st = from_station_read_doc(item);
      if (!st.stream_url.empty() || !st.name.empty()) {
        out.recent_stations.push_back(std::move(st));
        if (out.recent_stations.size() >= kMaxRecentStations) break;
      }
    }
  }
  return out;
}

std::string serialize_backup(const AppSettings& settings, const LibraryState& library) {
  const std::string settings_json = serialize_settings(settings);
  const std::string library_json = serialize_library(library);
  return std::format(
      "{{\"app\":\"progressive-radio\",\"schema_version\":1,\"settings\":{},\"library\":{}}}",
      settings_json,
      library_json);
}

std::expected<FullBackup, std::string> parse_backup(std::string_view text) {
  using namespace detail;
  const auto root = knot::try_read<knot::value>(text);
  if (!root) {
    return std::unexpected(format_knot_error(root.error()));
  }
  if (!root->is<knot::value::object>()) {
    return std::unexpected(std::string("Backup JSON must be an object"));
  }
  const auto& app_v = (*root)["app"];
  if (!app_v.is<std::string>() || app_v.as<std::string>() != "progressive-radio") {
    return std::unexpected(std::string("Invalid backup archive: unrecognized app header"));
  }
  const auto& ver_v = (*root)["schema_version"];
  if (!ver_v.is<std::int64_t>() && !ver_v.is<double>()) {
    return std::unexpected(std::string("Invalid backup archive: missing schema_version"));
  }
  const std::int64_t ver =
      ver_v.is<std::int64_t>() ? ver_v.as<std::int64_t>() : static_cast<std::int64_t>(ver_v.as<double>());
  if (ver < 1 || ver > 1) {
    return std::unexpected(std::format("Unsupported backup schema_version: {}", ver));
  }
  const auto& settings_v = (*root)["settings"];
  const auto& library_v = (*root)["library"];
  if (!settings_v.is<knot::value::object>() || !library_v.is<knot::value::object>()) {
    return std::unexpected(std::string("Invalid backup archive: missing settings or library section"));
  }
  auto s_res = parse_settings(knot::to_json_string(settings_v));
  if (!s_res) {
    return std::unexpected("Backup settings error: " + s_res.error());
  }
  auto l_res = parse_library(knot::to_json_string(library_v));
  if (!l_res) {
    return std::unexpected("Backup library error: " + l_res.error());
  }
  FullBackup out;
  out.schema_version = static_cast<std::int32_t>(ver);
  out.settings = std::move(*s_res);
  out.library = std::move(*l_res);
  return out;
}

std::expected<std::vector<Station>, std::string> parse_radio_browser_stations(
    std::string_view text, std::size_t* raw_count_out) {
  using namespace detail;
  const auto parsed = knot::try_read<std::vector<rb_station_dto>>(text);
  if (!parsed) {
    return std::unexpected(format_knot_error(parsed.error()));
  }
  if (raw_count_out != nullptr) {
    *raw_count_out = parsed->size();
  }

  std::vector<Station> stations;
  stations.reserve(parsed->size());
  for (const auto& d : *parsed) {
    std::string url = trim(d.url_resolved.value_or(""));
    if (url.empty()) {
      url = trim(d.url.value_or(""));
    }
    if (url.empty()) continue;

    Station st;
    const std::string uuid = trim(d.stationuuid.value_or(""));
    st.id = uuid.empty() ? make_station_id(url) : uuid;
    st.name = trim(d.name.value_or(""));
    if (st.name.empty()) {
      st.name = url;
    }
    st.stream_url = std::move(url);
    st.homepage = trim(d.homepage.value_or(""));
    st.favicon_url = trim(d.favicon.value_or(""));
    st.country = trim(d.country.value_or(""));
    st.country_code = trim(d.countrycode.value_or(""));
    st.language = trim(d.language.value_or(""));
    st.tags = split_tags(d.tags.value_or(""));
    st.codec = trim(d.codec.value_or(""));
    const std::int32_t raw_bitrate = std::max<std::int32_t>(0, d.bitrate.value_or(0));
    st.bitrate = raw_bitrate > 5000 ? raw_bitrate / 1000 : raw_bitrate;
    st.votes = d.votes.value_or(0);
    st.click_count = std::max<std::int32_t>(0, d.clickcount.value_or(0));
    st.is_custom = false;
    stations.push_back(std::move(st));
  }
  return stations;
}

std::expected<std::vector<std::string>, std::string> parse_radio_browser_servers(std::string_view text) {
  using namespace detail;
  const auto parsed = knot::try_read<knot::value>(text);
  if (!parsed) {
    return std::unexpected(format_knot_error(parsed.error()));
  }
  if (!parsed->is<knot::value::array>()) {
    return std::unexpected(std::string("JSON error: expected array of servers"));
  }

  std::vector<std::string> servers;
  const auto& arr = parsed->as<knot::value::array>();
  servers.reserve(arr.size());
  constexpr std::array<std::string_view, 4> kObjectKeys{"ip", "name", "url", "host"};
  for (const auto& item : arr) {
    if (item.is<std::string>()) {
      std::string s = trim(item.as<std::string>());
      if (!s.empty()) servers.push_back(std::move(s));
    } else if (item.is<knot::value::object>()) {
      for (const std::string_view key : kObjectKeys) {
        const auto& field = item[key];
        if (field.is<std::string>()) {
          std::string s = trim(field.as<std::string>());
          if (!s.empty()) {
            servers.push_back(std::move(s));
            break;
          }
        }
      }
    }
  }
  return servers;
}

std::expected<std::vector<DirectoryCountry>, std::string> parse_radio_browser_countries(std::string_view text) {
  using namespace detail;
  const auto parsed = knot::try_read<std::vector<rb_country_dto>>(text);
  if (!parsed) {
    return std::unexpected(format_knot_error(parsed.error()));
  }

  std::vector<DirectoryCountry> out;
  out.reserve(parsed->size());
  for (const auto& d : *parsed) {
    DirectoryCountry c;
    c.name = trim(d.name.value_or(""));
    c.iso_code = trim(d.iso_3166_1.value_or(""));
    c.station_count = std::max<std::int32_t>(0, d.stationcount.value_or(0));
    if (!c.name.empty() || !c.iso_code.empty()) {
      out.push_back(std::move(c));
    }
  }
  return out;
}

std::expected<std::vector<DirectoryFacet>, std::string> parse_radio_browser_facets(std::string_view text) {
  using namespace detail;
  const auto parsed = knot::try_read<std::vector<rb_facet_dto>>(text);
  if (!parsed) {
    return std::unexpected(format_knot_error(parsed.error()));
  }

  std::vector<DirectoryFacet> out;
  out.reserve(parsed->size());
  for (const auto& d : *parsed) {
    DirectoryFacet f;
    f.name = trim(d.name.value_or(""));
    f.station_count = std::max<std::int32_t>(0, d.stationcount.value_or(0));
    if (!f.name.empty()) {
      out.push_back(std::move(f));
    }
  }
  return out;
}

std::string serialize_catalog(const std::vector<Station>& stations, std::int64_t updated_epoch_ms) {
  using namespace detail;
  catalog_doc doc;
  doc.version = 1;
  doc.updated_epoch_ms = updated_epoch_ms;
  doc.stations.reserve(stations.size());
  for (const auto& s : stations) {
    doc.stations.push_back(to_station_doc(s));
  }
  return knot::to_json_string(doc);
}

std::expected<std::vector<Station>, std::string> parse_catalog(std::string_view text) {
  using namespace detail;
  const auto parsed = knot::try_read<catalog_read_doc>(text);
  if (!parsed) {
    return std::unexpected(format_knot_error(parsed.error()));
  }
  std::vector<Station> out;
  if (parsed->stations) {
    out.reserve(parsed->stations->size());
    for (const auto& item : *parsed->stations) {
      Station st = from_station_read_doc(item);
      if (!st.stream_url.empty()) {
        out.push_back(std::move(st));
      }
    }
  }
  return out;
}

}  // namespace pradio::json
