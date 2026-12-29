// SPDX-License-Identifier: AGPL-3.0-only
// Progressive Radio native iOS/iPadOS C ABI bridge implementation.
// Connects the pure C++26 modules (pradio_core, pradio_net, pradio_audio)
// to the Objective-C UIKit application shell (app_ios.m) through a clean
// C interface, ensuring complete ABI isolation.

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <time.h>
#include "ios_bridge.h"

import std;
import knot;
import pradio.core;
import pradio.config;
import pradio.json;
import pradio.scheduler;
import pradio.recordings;
import pradio.directory;
import pradio.dsp;
import pradio.fingerprint;
import pradio.agent;
import pradio.audio_id;
import pradio.audio.engine;
import pradio.probe;
import pradio.autoswitch;
import pradio.tts;
import pradio.translate;
import pradio.version;

namespace {

using namespace pradio;

[[nodiscard]] char* dup_c_string(const std::string& text) {
  const std::size_t len = text.size();
  auto* out = static_cast<char*>(std::malloc(len + 1));
  if (out == nullptr) {
    return nullptr;
  }
  if (len > 0) {
    std::memcpy(out, text.data(), len);
  }
  out[len] = '\0';
  return out;
}

[[nodiscard]] std::string safe_cstr(const char* s) {
  return s != nullptr ? std::string(s) : std::string{};
}

struct DirectoryFetchOutcome {
  std::uint64_t generation = 0;
  bool append = false;
  std::int32_t offset = 0;
  bool has_more = false;
  std::expected<std::vector<Station>, std::string> result =
      std::unexpected(std::string("cancelled"));
};

struct CatalogCacheLoad {
  std::vector<Station> stations;
  std::int64_t updated_ms = 0;
  bool needs_refresh = false;
};

struct CatalogWorkerResult {
  bool ok = false;
  std::vector<Station> stations;
  std::int64_t updated_ms = 0;
  std::string error;
};

struct FacetsResult {
  bool ok = false;
  bool countries_ok = false;
  bool languages_ok = false;
  bool tags_ok = false;
  std::vector<DirectoryCountry> countries;
  std::vector<DirectoryFacet> languages;
  std::vector<DirectoryFacet> tags;
};

template <typename FacetT>
void sort_facets_desc(std::vector<FacetT>& items) {
  std::ranges::sort(items, [](const FacetT& a, const FacetT& b) {
    if (a.station_count != b.station_count) {
      return a.station_count > b.station_count;
    }
    return a.name < b.name;
  });
}

void append_stations_unique(std::vector<Station>& dst, std::vector<Station>&& incoming) {
  if (incoming.empty()) {
    return;
  }
  if (dst.empty()) {
    dst = std::move(incoming);
    return;
  }
  std::unordered_set<std::string> seen;
  seen.reserve(dst.size() + incoming.size());
  for (const Station& st : dst) {
    seen.insert(st.id);
  }
  for (Station& st : incoming) {
    if (seen.insert(st.id).second) {
      dst.push_back(std::move(st));
    }
  }
}

void catalog_progress_callback(std::int32_t fetched_so_far, void* user) {
  auto* progress = static_cast<std::atomic<std::int32_t>*>(user);
  if (progress != nullptr) {
    progress->store(fetched_so_far);
  }
}

[[nodiscard]] std::int64_t file_mtime_epoch_ms(const std::filesystem::path& path) {
  std::error_code ec;
  const auto lwt = std::filesystem::last_write_time(path, ec);
  if (ec) {
    return 0;
  }
  const auto file_now = std::filesystem::file_time_type::clock::now();
  const auto sys_now = std::chrono::system_clock::now();
  const auto sys_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(sys_now.time_since_epoch()).count();
  if (lwt >= file_now) {
    return static_cast<std::int64_t>(sys_ms);
  }
  const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(file_now - lwt);
  return static_cast<std::int64_t>(sys_ms - age.count());
}

struct CatalogCachePending {
  std::uint64_t generation = 0;
  CatalogCacheLoad load;
};

struct CatalogPending {
  std::uint64_t generation = 0;
  CatalogWorkerResult res;
};

struct FacetsPending {
  std::uint64_t generation = 0;
  FacetsResult res;
};

struct IosMetadataTranslationResult {
  std::string key;
  std::string target_language;
  std::string orig_station_name;
  std::string orig_track_title;
  std::string station_name;
  std::string track_title;
  std::string error;
  std::uint64_t generation = 0;
};

struct IosStreamTranslationResult {
  std::string transcript;
  std::string translation;
  std::string error;
  std::uint64_t generation = 0;
};

struct IosPcmTapChunk {
  std::vector<float> samples;
  std::int32_t sample_rate = 48000;
  std::int32_t channels = 2;
};

class IosBridge {
 public:
  void init(const char* docs_dir, const char* cache_dir) {
    std::scoped_lock lock(mu_);
    if (initialized_) {
      return;
    }

    const std::string docs = safe_cstr(docs_dir);
    const std::string cache = safe_cstr(cache_dir);
    if (!docs.empty()) {
      ::setenv("HOME", docs.c_str(), 1);
      const std::string cfg_dir = (std::filesystem::path(docs) / "config").string();
      const std::string state_dir = (std::filesystem::path(docs) / "state").string();
      ::setenv("XDG_CONFIG_HOME", cfg_dir.c_str(), 1);
      ::setenv("XDG_STATE_HOME", state_dir.c_str(), 1);
    }
    if (!cache.empty()) {
      ::setenv("XDG_CACHE_HOME", cache.c_str(), 1);
    }

    settings_ = config::load_settings();
    library_ = config::load_library();
    app_version_ = version_string();

    if (!library_.folders.empty()) {
      selected_folder_id_ = library_.folders.front().id;
      bool found_active = false;
      for (const auto& f : library_.folders) {
        if (f.id == settings_.uniqueness.active_folder_id) {
          found_active = true;
          break;
        }
      }
      if (!found_active) {
        settings_.uniqueness.active_folder_id = library_.folders.front().id;
      }
    }

    vault_.set_max_blocks(static_cast<std::size_t>(
        std::max<std::int32_t>(100, settings_.uniqueness.max_fingerprint_blocks)));
    if (settings_.uniqueness.persist_fingerprints) {
      (void)vault_.load_binary(vault_path());
    }

    audio_id_status_ = settings_.audio_id.provider == AudioIdProviderKind::off
                           ? "Audio ID is off (configure in Settings > Audio ID)"
                           : std::format("Audio ID ready ({})",
                                         to_string(settings_.audio_id.provider));

    engine_.set_callbacks(&IosBridge::on_pcm_tap,
                          &IosBridge::on_meta_update,
                          &IosBridge::on_state_update,
                          this);
    engine_.set_buffer_ms(settings_.audio.buffer_ms);
    engine_.set_auto_reconnect(settings_.audio.auto_reconnect);
    apply_engine_volume();
    engine_.set_muted(settings_.audio.muted);

    if (!settings_.last_station_id.empty()) {
      if (const auto* st = find_station(settings_.last_station_id)) {
        current_station_ = *st;
      }
    } else if (!library_.saved_stations.empty()) {
      current_station_ = library_.saved_stations.front();
    }
    apply_engine_fx();
    recordings_ = recordings::list_recordings(recordings::recordings_dir());

    if (settings_.audio.sleep_timer_minutes > 0) {
      const std::int64_t now_ms = now_epoch_ms();
      sleep_deadline_ms_ =
          now_ms + static_cast<std::int64_t>(settings_.audio.sleep_timer_minutes) * 60000LL;
      sleep_remaining_sec_ = settings_.audio.sleep_timer_minutes * 60;
    }

    initialized_ = true;
    start_catalog_cache_load_locked();
  }

  void shutdown() {
    std::scoped_lock lock(mu_);
    if (!initialized_) {
      return;
    }
    prober_.stop();
    if (directory_worker_.joinable()) {
      directory_worker_.request_stop();
      directory_worker_.join();
    }
    if (catalog_worker_.joinable()) {
      catalog_worker_.request_stop();
      catalog_worker_.join();
    }
    if (facets_worker_.joinable()) {
      facets_worker_.request_stop();
      facets_worker_.join();
    }
    if (llm_worker_.joinable()) {
      llm_worker_.request_stop();
      llm_worker_.join();
    }
    if (audio_id_worker_.joinable()) {
      audio_id_worker_.request_stop();
      audio_id_worker_.join();
    }
    {
      std::scoped_lock alock(async_mu_);
      pending_directory_.reset();
      pending_catalog_cache_.reset();
      pending_catalog_.reset();
      pending_facets_.reset();
    }
    catalog_syncing_ = false;
    facets_loading_ = false;
    finalize_last_history(now_epoch_ms());
    if (metadata_translation_worker_.joinable()) {
      metadata_translation_worker_.request_stop();
      metadata_translation_worker_.join();
    }
    if (stream_translation_worker_.joinable()) {
      stream_translation_worker_.request_stop();
      stream_translation_worker_.join();
    }
    engine_.stop_recording();
    engine_.stop();
    engine_.shutdown();
    (void)config::save_settings(settings_);
    (void)config::save_library(library_);
    if (settings_.uniqueness.persist_fingerprints) {
      (void)vault_.save_binary(vault_path());
    }
    initialized_ = false;
  }

  void tick() {
    std::scoped_lock lock(mu_);
    if (!initialized_) {
      return;
    }
    const std::int64_t now_ms = now_epoch_ms();
    poll_audio_and_dsp(now_ms);
    maybe_auto_identify(now_ms);
    tick_recording();
    tick_ios_translation(now_ms);
    poll_ios_translation_results();
    poll_async_workers(now_ms);
    tick_sleep_timer(now_ms);
    tick_alarms_and_schedules(now_ms);
    tick_uniqueness_scheduler(now_ms);
    tick_toast(now_ms);
    if (settings_save_due_ms_ > 0 && now_ms >= settings_save_due_ms_) {
      settings_save_due_ms_ = 0;
      (void)config::save_settings(settings_);
    }
  }

  void on_backgrounded() {
    std::scoped_lock lock(mu_);
    if (!initialized_) {
      return;
    }
    prober_.stop();
    if (!settings_.audio.background_playback &&
        playback_state_ != PlaybackState::stopped) {
      engine_.stop();
      playback_state_ = PlaybackState::stopped;
      playback_detail_ = "Paused in background";
    }
    finalize_last_history(now_epoch_ms());
    (void)config::save_settings(settings_);
    (void)config::save_library(library_);
    if (settings_.uniqueness.persist_fingerprints) {
      (void)vault_.save_binary(vault_path());
    }
  }

  std::size_t pull_pcm(float* dst, std::size_t max_floats) {
    if (dst == nullptr || max_floats == 0) {
      return 0;
    }
    return engine_.pull_output_pcm(std::span<float>(dst, max_floats));
  }

  std::string copy_state_json() {
    std::scoped_lock lock(mu_);
    knot::value::object root;

    root.emplace("app_version", knot::value(app_version_));

    const PlaybackState pstate =
        initialized_ ? engine_.state()
                     : (playback_state_ != PlaybackState::stopped ? playback_state_
                                                                  : PlaybackState::stopped);
    const AudioCodec active_codec = initialized_ ? engine_.active_codec() : active_codec_;
    root.emplace("playback_state", knot::value(std::string(to_string(pstate))));
    root.emplace("playback_detail",
                 knot::value(initialized_ ? engine_.status_detail() : playback_detail_));
    root.emplace("codec", knot::value(std::string(to_string(active_codec))));
    root.emplace("muted", knot::value(settings_.audio.muted));
    root.emplace("volume", knot::value(settings_.audio.volume));
    root.emplace("sleep_remaining_sec", knot::value(sleep_remaining_sec_));
    root.emplace("recording_active", knot::value(engine_.is_recording()));
    root.emplace("recording_elapsed_sec", knot::value(engine_.recording_elapsed_sec()));
    root.emplace("recording_status", knot::value(recording_status_));
    root.emplace("recording_path", knot::value(recording_path_));
    root.emplace("playing_recording_path", knot::value(playing_recording_path_));
    root.emplace("recording_playback_speed", knot::value(recording_playback_speed_));
    root.emplace("alarm_ringing", knot::value(alarm_ringing_));
    root.emplace("active_alarm_label", knot::value(active_alarm_label_));
    root.emplace("translated_station_name", knot::value(translated_station_name_));
    root.emplace("translated_track_title", knot::value(translated_track_title_));
    root.emplace("metadata_translation_status", knot::value(metadata_translation_status_));
    root.emplace("stream_transcript", knot::value(stream_transcript_));
    root.emplace("stream_translation", knot::value(stream_translation_));
    root.emplace("translation_status", knot::value(translation_status_));
    root.emplace("translation_in_flight", knot::value(translation_in_flight_));

    if (current_station_) {
      const Station& st = *current_station_;
      knot::value::object st_obj;
      st_obj.emplace("id", knot::value(st.id));
      st_obj.emplace("name", knot::value(st.name));
      st_obj.emplace("stream_url", knot::value(st.stream_url));
      st_obj.emplace("country", knot::value(st.country));
      st_obj.emplace("country_code", knot::value(st.country_code));
      st_obj.emplace("language", knot::value(st.language));
      knot::value::array tags_arr;
      for (const std::string& t : st.tags) {
        tags_arr.push_back(knot::value(t));
      }
      st_obj.emplace("tags", knot::value(std::move(tags_arr)));
      root.emplace("current_station", knot::value(std::move(st_obj)));
    } else {
      root.emplace("current_station", knot::value());
    }

    {
      knot::value::object trk_obj;
      trk_obj.emplace("raw_title", knot::value(current_track_.raw_title));
      trk_obj.emplace("artist", knot::value(current_track_.artist));
      trk_obj.emplace("title", knot::value(current_track_.title));
      root.emplace("current_track", knot::value(std::move(trk_obj)));
    }

    root.emplace("track_pinned", knot::value(track_pinned_));
    root.emplace("track_marked_heard", knot::value(current_track_marked_heard_));
    root.emplace("novelty_score", knot::value(acoustic_.novelty_score));
    root.emplace("heuristic_type",
                 knot::value(std::string(to_string(acoustic_.heuristic_type))));

    knot::value::array bars_arr;
    bars_arr.reserve(acoustic_.spectrum_bars.size());
    for (float bar : acoustic_.spectrum_bars) {
      bars_arr.push_back(knot::value(static_cast<double>(bar)));
    }
    root.emplace("spectrum_bars", knot::value(std::move(bars_arr)));

    root.emplace("last_decision", decision_to_knot(last_decision_));

    knot::value::array recent_arr;
    recent_arr.reserve(recent_decisions_.size());
    for (const UniquenessDecision& d : recent_decisions_) {
      recent_arr.push_back(decision_to_knot(d));
    }
    root.emplace("recent_decisions", knot::value(std::move(recent_arr)));

    knot::value::array probes_arr;
    const auto probes = initialized_ ? prober_.latest_results() : std::vector<ProbeResult>{};
    probes_arr.reserve(probes.size());
    for (const ProbeResult& pr : probes) {
      knot::value::object p_obj;
      p_obj.emplace("station_id", knot::value(pr.station_id));
      p_obj.emplace("station_name", knot::value(pr.station_name));
      p_obj.emplace("icy_title", knot::value(pr.icy_title));
      p_obj.emplace("novelty_score", knot::value(pr.novelty_score));
      p_obj.emplace("hamming_similarity_max", knot::value(pr.hamming_similarity_max));
      p_obj.emplace("heuristic_type",
                    knot::value(std::string(to_string(pr.heuristic_type))));
      p_obj.emplace("reachable", knot::value(pr.reachable));
      p_obj.emplace("probed_seconds", knot::value(pr.probed_seconds));
      p_obj.emplace("error", knot::value(pr.error));
      probes_arr.push_back(knot::value(std::move(p_obj)));
    }
    root.emplace("probe_results", knot::value(std::move(probes_arr)));

    root.emplace("vault_blocks",
                 knot::value(static_cast<std::int64_t>(vault_.block_count())));
    root.emplace("vault_landmarks",
                 knot::value(static_cast<std::int64_t>(vault_.landmark_count())));
    root.emplace("audio_id_in_flight", knot::value(audio_id_in_flight_));
    root.emplace("llm_check_in_flight", knot::value(llm_check_in_flight_));
    root.emplace("audio_id_status", knot::value(audio_id_status_));
    root.emplace("last_action_note", knot::value(last_action_note_));
    {
      knot::value::array hist_arr;
      hist_arr.reserve(library_.history.size());
      for (const HistoryEntry& h : library_.history) {
        knot::value::object h_obj;
        h_obj.emplace("station_id", knot::value(h.station_id));
        h_obj.emplace("station_name", knot::value(h.station_name));
        h_obj.emplace("track_title", knot::value(h.track_title));
        h_obj.emplace("played_epoch_ms", knot::value(h.played_epoch_ms));
        h_obj.emplace("duration_sec", knot::value(h.duration_sec));
        h_obj.emplace("novelty_score", knot::value(h.novelty_score));
        h_obj.emplace("was_auto_switched", knot::value(h.was_auto_switched));
        hist_arr.push_back(knot::value(std::move(h_obj)));
      }
      root.emplace("history", knot::value(std::move(hist_arr)));
    }

    if (last_audio_id_) {
      const AudioIdResult& r = *last_audio_id_;
      knot::value::object a_obj;
      a_obj.emplace("matched", knot::value(r.matched));
      a_obj.emplace("artist", knot::value(r.artist));
      a_obj.emplace("title", knot::value(r.title));
      a_obj.emplace("album", knot::value(r.album));
      a_obj.emplace("provider_name", knot::value(r.provider_name));
      a_obj.emplace("error", knot::value(r.error));
      a_obj.emplace("identified_epoch_ms", knot::value(r.identified_epoch_ms));
      root.emplace("last_audio_id", knot::value(std::move(a_obj)));
    } else {
      root.emplace("last_audio_id", knot::value());
    }

    root.emplace("directory_loading", knot::value(directory_loading_));
    root.emplace("directory_error", knot::value(directory_error_));
    root.emplace("directory_has_more", knot::value(directory_has_more_));
    root.emplace("catalog_syncing", knot::value(catalog_syncing_));
    root.emplace("catalog_progress",
                 knot::value(static_cast<std::int64_t>(catalog_progress_.load())));
    root.emplace("catalog_count",
                 knot::value(static_cast<std::int64_t>(catalog_stations_.size())));
    root.emplace("catalog_error", knot::value(catalog_error_));
    root.emplace("catalog_updated_ms", knot::value(catalog_updated_ms_));

    knot::value::array dir_arr;
    dir_arr.reserve(directory_results_.size());
    for (const Station& st : directory_results_) {
      dir_arr.push_back(station_to_knot(st));
    }
    root.emplace("directory_results", knot::value(std::move(dir_arr)));

    knot::value::array countries_arr;
    countries_arr.reserve(directory_countries_.size());
    for (const DirectoryCountry& c : directory_countries_) {
      if (c.name.empty() || c.station_count <= 0) continue;
      knot::value::object c_obj;
      c_obj.emplace("name", knot::value(c.name));
      c_obj.emplace("iso_code", knot::value(c.iso_code));
      c_obj.emplace("station_count", knot::value(c.station_count));
      countries_arr.push_back(knot::value(std::move(c_obj)));
    }
    root.emplace("directory_countries", knot::value(std::move(countries_arr)));

    knot::value::array languages_arr;
    languages_arr.reserve(directory_languages_.size());
    for (const DirectoryFacet& f : directory_languages_) {
      if (f.name.empty() || f.station_count <= 0) continue;
      knot::value::object l_obj;
      l_obj.emplace("name", knot::value(f.name));
      l_obj.emplace("station_count", knot::value(f.station_count));
      languages_arr.push_back(knot::value(std::move(l_obj)));
    }
    root.emplace("directory_languages", knot::value(std::move(languages_arr)));

    knot::value::array tags_arr;
    tags_arr.reserve(directory_tags_.size());
    for (const DirectoryFacet& f : directory_tags_) {
      if (f.name.empty() || f.station_count <= 0) continue;
      if (f.name.front() == '"') continue;
      knot::value::object t_obj;
      t_obj.emplace("name", knot::value(f.name));
      t_obj.emplace("station_count", knot::value(f.station_count));
      tags_arr.push_back(knot::value(std::move(t_obj)));
    }
    root.emplace("directory_tags", knot::value(std::move(tags_arr)));

    knot::value::array folders_arr;
    folders_arr.reserve(library_.folders.size());
    for (const FavoriteFolder& f : library_.folders) {
      knot::value::object f_obj;
      f_obj.emplace("id", knot::value(f.id));
      f_obj.emplace("name", knot::value(f.name));
      knot::value::array sids;
      sids.reserve(f.station_ids.size());
      for (const std::string& sid : f.station_ids) {
        sids.push_back(knot::value(sid));
      }
      f_obj.emplace("station_ids", knot::value(std::move(sids)));
      f_obj.emplace("station_count",
                    knot::value(static_cast<std::int64_t>(f.station_ids.size())));
      folders_arr.push_back(knot::value(std::move(f_obj)));
    }
    root.emplace("folders", knot::value(std::move(folders_arr)));

    knot::value::array saved_arr;
    saved_arr.reserve(library_.saved_stations.size());
    for (const Station& st : library_.saved_stations) {
      saved_arr.push_back(station_to_knot(st));
    }
    root.emplace("saved_stations", knot::value(std::move(saved_arr)));

    {
      knot::value::array recent_arr;
      recent_arr.reserve(library_.recent_stations.size());
      for (const Station& st : library_.recent_stations) {
        recent_arr.push_back(station_to_knot(st));
      }
      root.emplace("recent_stations", knot::value(std::move(recent_arr)));
    }
    {
      const auto [lvl_l, lvl_r] = engine_.audio_levels();
      root.emplace("audio_level_l", knot::value(static_cast<double>(lvl_l)));
      root.emplace("audio_level_r", knot::value(static_cast<double>(lvl_r)));
      root.emplace("agc_gain_db", knot::value(engine_.current_agc_gain_db()));
    }

    root.emplace("selected_folder_id", knot::value(selected_folder_id_));
    {
      knot::value::array alarms_arr;
      alarms_arr.reserve(library_.alarms.size());
      for (const AlarmItem& a : library_.alarms) {
        knot::value::object obj;
        obj.emplace("id", knot::value(a.id));
        obj.emplace("enabled", knot::value(a.enabled));
        obj.emplace("label", knot::value(a.label));
        obj.emplace("station_id", knot::value(a.station_id));
        obj.emplace("hour", knot::value(a.hour));
        obj.emplace("minute", knot::value(a.minute));
        obj.emplace("weekdays_mask", knot::value(static_cast<std::int64_t>(a.weekdays_mask)));
        obj.emplace("fade_in_sec", knot::value(a.fade_in_sec));
        obj.emplace("snooze_minutes", knot::value(a.snooze_minutes));
        alarms_arr.push_back(knot::value(std::move(obj)));
      }
      root.emplace("alarms", knot::value(std::move(alarms_arr)));
    }
    {
      knot::value::array sched_arr;
      sched_arr.reserve(library_.scheduled_recordings.size());
      for (const ScheduledRecordingItem& r : library_.scheduled_recordings) {
        knot::value::object obj;
        obj.emplace("id", knot::value(r.id));
        obj.emplace("enabled", knot::value(r.enabled));
        obj.emplace("label", knot::value(r.label));
        obj.emplace("station_id", knot::value(r.station_id));
        obj.emplace("hour", knot::value(r.hour));
        obj.emplace("minute", knot::value(r.minute));
        obj.emplace("duration_sec", knot::value(r.duration_sec));
        obj.emplace("weekdays_mask", knot::value(static_cast<std::int64_t>(r.weekdays_mask)));
        sched_arr.push_back(knot::value(std::move(obj)));
      }
      root.emplace("scheduled_recordings", knot::value(std::move(sched_arr)));
    }
    {
      knot::value::array recs_arr;
      recs_arr.reserve(recordings_.size());
      for (const RecordingInfo& rec : recordings_) {
        knot::value::object obj;
        obj.emplace("id", knot::value(rec.id));
        obj.emplace("filename", knot::value(rec.filename));
        obj.emplace("path", knot::value(rec.path));
        obj.emplace("size_bytes", knot::value(rec.size_bytes));
        obj.emplace("duration_sec", knot::value(rec.duration_sec));
        obj.emplace("sample_rate", knot::value(rec.sample_rate));
        obj.emplace("channels", knot::value(rec.channels));
        obj.emplace("modified_epoch_ms", knot::value(rec.modified_epoch_ms));
        recs_arr.push_back(knot::value(std::move(obj)));
      }
      root.emplace("recordings", knot::value(std::move(recs_arr)));
    }
    root.emplace("toast_message", knot::value(toast_message_));
    root.emplace("settings", settings_to_knot(settings_));

    return knot::to_json_string(knot::value(std::move(root)));
  }

  char* take_announcement() {
    std::scoped_lock lock(mu_);
    if (pending_announcements_.empty()) {
      return nullptr;
    }
    std::string msg = std::move(pending_announcements_.front());
    pending_announcements_.erase(pending_announcements_.begin());
    return dup_c_string(msg);
  }

  void play_station_id(const char* station_id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    if (const auto* st = find_station(safe_cstr(station_id))) {
      start_station(*st, true, now_epoch_ms());
    } else if (!library_.saved_stations.empty()) {
      start_station(library_.saved_stations.front(), true, now_epoch_ms());
    }
  }

  void play_stream(const char* name, const char* url, const char* country) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string stream_url = trim(safe_cstr(url));
    if (stream_url.empty()) {
      show_toast("Enter a stream URL first");
      return;
    }
    const std::string clean_name =
        trim(safe_cstr(name)).empty() ? stream_url : trim(safe_cstr(name));
    Station st;
    st.id = make_station_id(stream_url);
    st.name = clean_name;
    st.stream_url = stream_url;
    st.country = trim(safe_cstr(country));
    st.is_custom = true;
    start_station(st, true, now_epoch_ms());
  }

  void play() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const PlaybackState state = engine_.state();
    const bool active = (state == PlaybackState::playing ||
                         state == PlaybackState::connecting ||
                         state == PlaybackState::buffering);
    if (active) {
      return;
    }
    const Station* target = nullptr;
    if (current_station_) {
      target = find_station(current_station_->id);
    }
    if (target == nullptr && !library_.saved_stations.empty()) {
      target = &library_.saved_stations.front();
    }
    if (target != nullptr) {
      start_station(*target, true, now_epoch_ms());
    } else if (current_station_) {
      start_station(*current_station_, true, now_epoch_ms());
    }
  }

  void toggle_play_stop() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const PlaybackState state = engine_.state();
    const bool active = (state == PlaybackState::playing ||
                         state == PlaybackState::connecting ||
                         state == PlaybackState::buffering);
    if (active) {
      stop_locked();
    } else {
      const Station* target = nullptr;
      if (current_station_) {
        target = find_station(current_station_->id);
      }
      if (target == nullptr && !library_.saved_stations.empty()) {
        target = &library_.saved_stations.front();
      }
      if (target != nullptr) {
        start_station(*target, true, now_epoch_ms());
      } else if (current_station_) {
        start_station(*current_station_, true, now_epoch_ms());
      }
    }
  }

  void stop() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    stop_locked();
  }

  void set_volume(double volume) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const double vol = std::clamp(volume, 0.0, 1.0);
    settings_.audio.muted = false;
    engine_.set_muted(false);
    settings_.audio.volume = vol;
    apply_engine_volume();
    settings_save_due_ms_ = now_epoch_ms() + 300;
  }

  void toggle_mute() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    settings_.audio.muted = !settings_.audio.muted;
    engine_.set_muted(settings_.audio.muted);
    (void)config::save_settings(settings_);
  }

  void set_ducking(bool active) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    engine_.set_ducking(active, static_cast<float>(settings_.tts.duck_ratio));
  }

  void next_unique() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    switch_to_best_unique(now_epoch_ms());
  }

  void switch_station_relative(int delta) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::int64_t now = now_epoch_ms();
    std::vector<Station> list = stations_in_folder(settings_.uniqueness.active_folder_id);
    if (list.size() <= 1) list = library_.saved_stations;
    if (list.empty()) {
      show_toast("No stations available to switch");
      return;
    }
    const std::string cur_id = current_station_ ? current_station_->id : std::string{};
    std::size_t index = 0;
    bool found = false;
    for (std::size_t i = 0; i < list.size(); ++i) {
      if (list[i].id == cur_id) {
        index = i;
        found = true;
        break;
      }
    }
    if (found) {
      const int n = static_cast<int>(list.size());
      int next = (static_cast<int>(index) + delta) % n;
      if (next < 0) next += n;
      index = static_cast<std::size_t>(next);
    }
    const Station target = list[index];
    start_station(target, true, now);
    show_toast("Switched to " + target.name);
  }

  void shuffle_station() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::int64_t now = now_epoch_ms();
    std::vector<Station> list = stations_in_folder(settings_.uniqueness.active_folder_id);
    if (list.size() <= 1) list = library_.saved_stations;
    if (list.empty()) {
      show_toast("No stations available to shuffle");
      return;
    }
    if (list.size() == 1) {
      start_station(list.front(), true, now);
      show_toast("Playing " + list.front().name);
      return;
    }
    const std::string cur_id = current_station_ ? current_station_->id : std::string{};
    std::vector<std::size_t> candidates;
    candidates.reserve(list.size());
    for (std::size_t i = 0; i < list.size(); ++i) {
      if (list[i].id != cur_id) candidates.push_back(i);
    }
    if (candidates.empty()) candidates.push_back(0);
    std::mt19937_64 rng(static_cast<std::uint64_t>(now) ^
                        static_cast<std::uint64_t>(shuffle_counter_++ * 0x9e3779b97f4a7c15ULL));
    std::uniform_int_distribution<std::size_t> dist(0, candidates.size() - 1);
    const Station target = list[candidates[dist(rng)]];
    start_station(target, true, now);
    show_toast("Shuffled to " + target.name);
  }

  [[nodiscard]] static std::string format_clock(std::int32_t sec) {
    if (sec < 0) sec = 0;
    return std::format("{:02d}:{:02d}", sec / 60, sec % 60);
  }

  void finish_recording_locked(bool notify) {
    const bool was_active = recording_active_ || engine_.is_recording();
    const std::string path = engine_.recording_path();
    const std::string final_path = path.empty() ? recording_path_ : path;
    if (was_active) {
      engine_.stop_recording();
    }
    recording_active_ = false;
    recording_last_elapsed_sec_ = -1;
    if (was_active && !final_path.empty()) {
      recording_path_ = final_path;
      recording_status_ = "Saved recording: " + std::filesystem::path(final_path).filename().string();
      recordings_ = recordings::list_recordings(recordings::recordings_dir());
      if (notify) {
        show_toast(recording_status_, 4500);
      }
    }
  }

  void tick_recording() {
    if (!recording_active_) return;
    if (!engine_.is_recording()) {
      finish_recording_locked(true);
      return;
    }
    const std::int32_t elapsed = engine_.recording_elapsed_sec();
    if (elapsed != recording_last_elapsed_sec_) {
      recording_last_elapsed_sec_ = elapsed;
      const std::string name = std::filesystem::path(recording_path_).filename().string();
      if (recording_limit_sec_ <= 0) {
        recording_status_ =
            std::format("Recording {} ({} / Unlimited)", name, format_clock(elapsed));
      } else {
        recording_status_ =
            std::format("Recording {} ({}/{})", name, format_clock(elapsed),
                        format_clock(recording_limit_sec_));
      }
    }
  }

  void toggle_recording() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::int64_t now = now_epoch_ms();
    if (recording_active_ || engine_.is_recording()) {
      finish_recording_locked(true);
      return;
    }
    const auto dir = config::app_data_dir() / "recordings";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string filename = std::format("radio-{}.wav", now);
    const std::string path = (dir / filename).string();
    const std::int32_t raw_dur = settings_.audio.record_duration_sec;
    const std::int32_t duration = (raw_dur <= 0) ? 0 : std::clamp<std::int32_t>(raw_dur, 1, 86400);
    if (!engine_.start_recording(path, duration)) {
      recording_active_ = false;
      recording_status_ = "Recording failed to start";
      show_toast(recording_status_, 4000);
      return;
    }
    recording_active_ = true;
    recording_limit_sec_ = duration;
    recording_last_elapsed_sec_ = 0;
    recording_path_ = path;
    if (duration == 0) {
      recording_status_ = std::format("Recording {} (Unlimited)", filename);
      show_toast("Recording started (Unlimited)", 4000);
    } else {
      recording_status_ = std::format("Recording {} (limit {})", filename, format_clock(duration));
      show_toast(std::format("Recording started (up to {})", format_clock(duration)), 4000);
    }
  }

  void mark_heard() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string sid = current_station_ ? current_station_->id : std::string{};
    const std::string title =
        !current_track_.raw_title.empty()
            ? current_track_.raw_title
            : (current_station_ ? current_station_->name : std::string{});
    bool recorded_audio = false;
    {
      std::scoped_lock dlock(dsp_mu_);
      if (latest_window_) {
        (void)vault_.record(*latest_window_, sid, title, true);
        recorded_audio = true;
      }
    }
    if (!recorded_audio && !title.empty()) {
      vault_.record_title(sid, title);
    }
    if (!recorded_audio && title.empty()) {
      show_toast("Play a station before marking as heard");
      return;
    }
    current_track_marked_heard_ = true;
    if (settings_.uniqueness.persist_fingerprints) {
      (void)vault_.save_binary(vault_path());
    }
    show_toast(recorded_audio
                   ? "Marked track and acoustic fingerprint as heard"
                   : "Marked current track title as heard");
  }

  void toggle_pin() {
    std::scoped_lock lock(mu_);
    if (!initialized_ || !current_station_) return;
    const std::int64_t now_ms = now_epoch_ms();
    if (track_pinned_) {
      policy_.unpin_track();
      track_pinned_ = false;
      show_toast("Unpinned current track");
    } else {
      const std::string norm = fingerprint::normalize_track_title(current_track_.raw_title);
      policy_.pin_current_track(current_station_->id, norm, now_ms);
      track_pinned_ = true;
      show_toast("Pinned current track against auto-switch");
    }
  }

  void announce_now() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    if (!current_station_) {
      show_toast("Select a station first to announce");
      return;
    }
    const std::string txt = tts::format_announcement(
        current_track_.raw_title.empty() ? settings_.tts.station_template
                                         : settings_.tts.track_template,
        *current_station_, current_track_,
        folder_name(settings_.uniqueness.active_folder_id));
    if (!txt.empty()) {
      pending_announcements_.push_back(txt);
      show_toast("Speaking: " + txt);
    }
  }

  void finalize_last_history(std::int64_t now_ms) {
    if (library_.history.empty()) return;
    HistoryEntry& last = library_.history.back();
    if (last.played_epoch_ms > 0 && now_ms >= last.played_epoch_ms) {
      last.duration_sec = static_cast<std::int32_t>(
          std::min<std::int64_t>((now_ms - last.played_epoch_ms) / 1000LL,
                                 std::numeric_limits<std::int32_t>::max()));
    }
  }

  void remember_history_entry(std::string station_id,
                              std::string station_name,
                              std::string track_title,
                              double novelty,
                              bool auto_switched,
                              std::int64_t now_ms) {
    if (!library_.history.empty()) {
      HistoryEntry& last = library_.history.back();
      if (last.station_id == station_id && last.track_title == track_title &&
          now_ms - last.played_epoch_ms < 30000) {
        last.played_epoch_ms = now_ms;
        last.was_auto_switched = last.was_auto_switched || auto_switched;
        return;
      }
    }
    HistoryEntry entry;
    entry.station_id = std::move(station_id);
    entry.station_name = std::move(station_name);
    entry.track_title = std::move(track_title);
    entry.played_epoch_ms = now_ms;
    entry.novelty_score = novelty;
    entry.was_auto_switched = auto_switched;
    library_.history.push_back(std::move(entry));
    constexpr std::size_t kMaxHistory = 200;
    if (library_.history.size() > kMaxHistory) {
      library_.history.erase(library_.history.begin(),
                             library_.history.begin() +
                                 static_cast<std::ptrdiff_t>(library_.history.size() - kMaxHistory));
    }
  }

  void maybe_auto_identify(std::int64_t now_ms) {
    if (!settings_.audio_id.auto_identify_on_unknown) return;
    if (settings_.audio_id.provider == AudioIdProviderKind::off) return;
    if (audio_id_in_flight_ || !current_station_) return;
    if (playback_state_ != PlaybackState::playing) return;
    if (acoustic_.heuristic_type == ContentType::silence ||
        acoustic_.heuristic_type == ContentType::ad ||
        acoustic_.rms_db < -50.0 || acoustic_.silence_ratio > 0.90) {
      return;
    }
    if (current_track_.raw_title.find_first_not_of(" \t\r\n") != std::string::npos) {
      return;
    }
    const std::string key = current_station_->id + "|unknown";
    if (key == last_auto_id_key_) return;
    if (now_ms - last_auto_id_attempt_ms_ < 15000) return;
    last_auto_id_key_ = key;
    last_auto_id_attempt_ms_ = now_ms;
    launch_identify_locked(true);
  }

  void replay_history_entry(std::int64_t played_epoch_ms) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const HistoryEntry* found = nullptr;
    for (const auto& entry : library_.history) {
      if (entry.played_epoch_ms == played_epoch_ms) {
        found = &entry;
        break;
      }
    }
    if (found == nullptr) {
      show_toast("History entry is no longer available");
      return;
    }
    const Station* st = find_station(found->station_id);
    if (st == nullptr) {
      show_toast("Station is no longer in your folders: " + found->station_name);
      return;
    }
    const Station target = *st;
    start_station(target, true, now_epoch_ms());
    show_toast("Replaying " + target.name, 4000);
  }

  void clear_track_history() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    library_.history.clear();
    (void)config::save_library(library_);
    show_toast("Cleared track history");
  }

  void identify_track(bool automatic = false) {
    std::scoped_lock lock(mu_);
    launch_identify_locked(automatic);
  }

  void launch_identify_locked(bool automatic) {
    if (!initialized_) return;
    if (audio_id_in_flight_) {
      if (!automatic) show_toast("Audio identification already running...");
      return;
    }
    if (settings_.audio_id.provider == AudioIdProviderKind::off) {
      audio_id_status_ = "Audio ID off — configure in Settings > Audio ID";
      if (!automatic) show_toast("Configure AudD / AcoustID / Shazam API in Settings -> Audio ID", 4500);
      return;
    }
    std::int32_t sr = 16000;
    std::vector<float> pcm =
        engine_.capture_recent_mono_pcm(settings_.audio_id.sample_seconds, sr);
    if (pcm.empty()) {
      audio_id_status_ = "Need a few seconds of audio before recognizing";
      if (!automatic) show_toast("Play audio for a few seconds before identifying");
      return;
    }
    audio_id_in_flight_ = true;
    audio_id_was_automatic_ = automatic;
    audio_id_status_ = automatic
                           ? std::format("Auto-identifying unknown track ({})...",
                                         to_string(settings_.audio_id.provider))
                           : std::format("Identifying ({})...",
                                         to_string(settings_.audio_id.provider));
    const AudioIdConfig cfg = settings_.audio_id;
    const std::string station_name =
        current_station_ ? current_station_->name : std::string{};
    const std::string icy_title = current_track_.raw_title;
    if (audio_id_worker_.joinable()) {
      audio_id_worker_.request_stop();
      audio_id_worker_.join();
    }
    audio_id_worker_ = std::jthread(
        [this, cfg, pcm = std::move(pcm), sr, station_name, icy_title](
            std::stop_token stop) {
          AudioIdResult res =
              audio_id::identify_audio(cfg, pcm, sr, station_name, icy_title, stop);
          std::scoped_lock alock(async_mu_);
          pending_audio_id_ = std::move(res);
        });
  }

  void check_uniqueness_now() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    trigger_uniqueness_check(now_epoch_ms(), true);
  }

  void set_sleep_timer_minutes(int minutes) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    apply_sleep_minutes(minutes, now_epoch_ms());
  }

  void select_folder(const char* folder_id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string fid = safe_cstr(folder_id);
    if (!fid.empty()) {
      selected_folder_id_ = fid;
    }
  }

  void set_active_switch_folder(const char* folder_id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string fid = safe_cstr(folder_id);
    if (fid.empty()) return;
    settings_.uniqueness.active_folder_id = fid;
    (void)config::save_settings(settings_);
    restart_prober();
    show_toast("Smart Switch folder: " + folder_name(fid));
  }

  void create_folder(const char* name) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string clean = trim(safe_cstr(name));
    if (clean.empty()) {
      show_toast("Enter a folder name first");
      return;
    }
    const std::string id = make_station_id("folder:" + clean);
    library_.folders.push_back(FavoriteFolder{.id = id, .name = clean});
    selected_folder_id_ = id;
    (void)config::save_library(library_);
    show_toast("Created folder " + clean);
  }

  void add_custom_station(const char* name, const char* url, const char* folder_id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string stream_url = trim(safe_cstr(url));
    if (stream_url.empty()) {
      show_toast("Enter a stream URL first");
      return;
    }
    const std::string clean_name =
        trim(safe_cstr(name)).empty() ? stream_url : trim(safe_cstr(name));
    const std::string fid =
        safe_cstr(folder_id).empty() ? selected_folder_id_ : safe_cstr(folder_id);
    Station st;
    st.id = make_station_id(stream_url);
    st.name = clean_name;
    st.stream_url = stream_url;
    st.is_custom = true;
    add_station_to_folder(st, fid);
    (void)config::save_library(library_);
    show_toast("Added custom station " + clean_name);
  }

  void save_directory_station(int result_index, const char* folder_id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    if (result_index < 0 ||
        static_cast<std::size_t>(result_index) >= directory_results_.size()) {
      return;
    }
    const Station& st = directory_results_[static_cast<std::size_t>(result_index)];
    const std::string fid =
        safe_cstr(folder_id).empty() ? selected_folder_id_ : safe_cstr(folder_id);
    add_station_to_folder(st, fid);
    (void)config::save_library(library_);
    show_toast("Saved " + st.name + " to " + folder_name(fid));
  }

  void remove_station_from_folder(const char* station_id, const char* folder_id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string sid = safe_cstr(station_id);
    const std::string fid =
        safe_cstr(folder_id).empty() ? selected_folder_id_ : safe_cstr(folder_id);
    for (auto& f : library_.folders) {
      if (f.id == fid) {
        std::erase(f.station_ids, sid);
        break;
      }
    }
    (void)config::save_library(library_);
  }

  void search_directory(const char* query, const char* tag, const char* country) {
    search_directory_ex(query, tag, country, nullptr, nullptr, 0, 60, 0);
  }

  void search_directory_ex(const char* query, const char* tag, const char* country,
                           const char* country_code, const char* language, int offset,
                           int limit, int append) {
    search_directory_v2(query, tag, country, country_code, language, "", 0, 0, 0, "votes",
                        offset, limit, append);
  }

  void search_directory_v2(const char* query, const char* tag, const char* country,
                           const char* country_code, const char* language,
                           const char* codec, int bitrate_min, int votes_min, int https_only,
                           const char* order, int offset, int limit, int append) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string q = safe_cstr(query);
    const std::string t = safe_cstr(tag);
    const std::string c = safe_cstr(country);
    const std::string cc = safe_cstr(country_code);
    const std::string lang = safe_cstr(language);
    const std::string codec_str = trim(safe_cstr(codec));
    const std::int32_t bitrate_min_val = std::max<std::int32_t>(0, bitrate_min);
    const std::int32_t votes_min_val = std::max<std::int32_t>(0, votes_min);
    const bool https_flag = https_only != 0;
    const std::string order_raw = trim(safe_cstr(order));
    const std::string order_str = order_raw.empty() ? std::string("votes") : order_raw;
    const bool reverse_flag = order_str != "name";
    const std::int32_t page_size = static_cast<std::int32_t>(
        limit <= 0 ? 60 : std::clamp(limit, 1, 1000));
    const std::int32_t clamped_offset = std::max(0, offset);
    const bool want_append = append != 0 && clamped_offset > 0;

    explore_query_ = q;
    explore_tag_ = t;
    explore_country_ = c;
    explore_country_code_ = cc;
    explore_language_ = lang;
    explore_codec_ = codec_str;
    explore_bitrate_min_ = bitrate_min_val;
    explore_votes_min_ = votes_min_val;
    explore_https_only_ = https_flag;
    explore_order_ = order_str;
    directory_offset_ = clamped_offset;
    start_load_facets_locked();

    if (catalog_loaded_ && !catalog_stations_.empty()) {
      // Invalidate any in-flight remote search result.
      ++directory_generation_;

      directory::SearchFilter f;
      f.query = q;
      f.tag = t;
      f.country = c;
      f.country_code = cc;
      f.language = lang;
      f.codec = codec_str;
      f.bitrate_min = bitrate_min_val;
      f.votes_min = votes_min_val;
      f.https_only = https_flag;
      f.order = order_str;
      f.reverse = reverse_flag;
      f.offset = clamped_offset;
      // Request one extra entry to detect whether another page exists.
      f.limit = std::min<std::int32_t>(1000, page_size + 1);

      std::vector<Station> slice = directory::filter_catalog_local(catalog_stations_, f);
      bool has_more = false;
      if (slice.size() > static_cast<std::size_t>(page_size)) {
        has_more = true;
        slice.resize(static_cast<std::size_t>(page_size));
      } else if (page_size >= 1000 && slice.size() == 1000) {
        directory::SearchFilter probe = f;
        probe.offset = clamped_offset + 1000;
        probe.limit = 1;
        has_more = !directory::filter_catalog_local(catalog_stations_, probe).empty();
      }

      if (want_append) {
        append_stations_unique(directory_results_, std::move(slice));
      } else {
        directory_results_ = std::move(slice);
      }
      directory_has_more_ = has_more;
      directory_loading_ = false;
      directory_error_.clear();
      return;
    }

    const std::uint64_t gen = ++directory_generation_;
    directory_loading_ = true;
    directory_error_.clear();
    if (!want_append) {
      directory_has_more_ = false;
    }
    const std::string mirror = settings_.directory_mirror;
    if (directory_worker_.joinable()) {
      directory_worker_.request_stop();
      directory_worker_.join();
    }
    directory_worker_ = std::jthread(
        [this, q, t, c, cc, lang, codec_str, bitrate_min_val, votes_min_val, https_flag, order_str,
         reverse_flag, page_size, clamped_offset, want_append, mirror, gen](
            std::stop_token stop) {
          directory::SearchFilter f;
          f.query = q;
          f.tag = t;
          f.country = c;
          f.country_code = cc;
          f.language = lang;
          f.codec = codec_str;
          f.bitrate_min = bitrate_min_val;
          f.votes_min = votes_min_val;
          f.https_only = https_flag;
          f.order = order_str;
          f.reverse = reverse_flag;
          f.limit = page_size;
          f.offset = clamped_offset;
          auto res = directory::search_stations(f, mirror, stop);
          DirectoryFetchOutcome out;
          out.generation = gen;
          out.append = want_append;
          out.offset = clamped_offset;
          out.has_more = res && res->size() >= static_cast<std::size_t>(page_size);
          out.result = std::move(res);
          std::scoped_lock dlock(async_mu_);
          pending_directory_ = std::move(out);
        });
  }

  void fetch_top_directory(int by_votes) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    explore_query_.clear();
    explore_tag_.clear();
    explore_country_.clear();
    explore_country_code_.clear();
    explore_language_.clear();
    explore_codec_.clear();
    explore_bitrate_min_ = 0;
    explore_votes_min_ = 0;
    explore_https_only_ = false;
    explore_order_ = by_votes ? "votes" : "clickcount";
    directory_offset_ = 0;
    directory_has_more_ = false;
    directory_loading_ = true;
    directory_error_.clear();
    const std::uint64_t gen = ++directory_generation_;
    const std::string mirror = settings_.directory_mirror;
    if (directory_worker_.joinable()) {
      directory_worker_.request_stop();
      directory_worker_.join();
    }
    directory_worker_ = std::jthread(
        [this, by_votes, mirror, gen](std::stop_token stop) {
          auto res = by_votes ? directory::fetch_top_voted(40, mirror, stop)
                              : directory::fetch_top_clicked(40, mirror, stop);
          DirectoryFetchOutcome out;
          out.generation = gen;
          out.append = false;
          out.offset = 0;
          out.has_more = false;
          out.result = std::move(res);
          std::scoped_lock dlock(async_mu_);
          pending_directory_ = std::move(out);
        });
  }

  void refresh_catalog() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    start_refresh_catalog_locked();
  }

  void load_directory_facets() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    start_load_facets_locked();
  }

  void update_settings_json(const char* settings_json) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    if (settings_json == nullptr) return;
    const std::string raw = settings_json;
    if (raw.empty()) return;
    auto parsed = json::parse_settings(raw);
    if (!parsed) {
      show_toast("Settings update failed: " + parsed.error(), 4500);
      return;
    }
    const AppSettings next = std::move(*parsed);
    const bool bg_changed =
        next.audio.background_playback != settings_.audio.background_playback;
    settings_ = next;
    engine_.set_buffer_ms(settings_.audio.buffer_ms);
    engine_.set_auto_reconnect(settings_.audio.auto_reconnect);
    apply_engine_volume();
    apply_engine_fx();
    recordings_ = recordings::list_recordings(recordings::recordings_dir());
    engine_.set_muted(settings_.audio.muted);
    last_auto_id_key_.clear();
    last_auto_id_attempt_ms_ = 0;
    cancel_ios_translations_locked();
    if (settings_.translation.enabled && settings_.translation.translate_metadata) {
      schedule_ios_metadata_translation(true);
    }
    audio_id_status_ = settings_.audio_id.provider == AudioIdProviderKind::off
                           ? "Audio ID is off (configure in Settings > Audio ID)"
                           : std::format("Audio ID ready ({})",
                                         to_string(settings_.audio_id.provider));
    vault_.set_max_blocks(static_cast<std::size_t>(
        std::max<std::int32_t>(100, settings_.uniqueness.max_fingerprint_blocks)));
    restart_prober();
    (void)config::save_settings(settings_);
    if (bg_changed) {
      show_toast(settings_.audio.background_playback
                     ? "Background playback enabled"
                     : "Background playback disabled");
    }
  }

  void reset_settings() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    settings_ = config::default_settings();
    finish_recording_locked(true);
    sleep_deadline_ms_ = 0;
    sleep_remaining_sec_ = 0;
    cancel_ios_translations_locked();
    engine_.set_buffer_ms(settings_.audio.buffer_ms);
    engine_.set_auto_reconnect(settings_.audio.auto_reconnect);
    apply_engine_volume();
    apply_engine_fx();
    recordings_ = recordings::list_recordings(recordings::recordings_dir());
    engine_.set_muted(settings_.audio.muted);
    vault_.set_max_blocks(static_cast<std::size_t>(
        std::max<std::int32_t>(100, settings_.uniqueness.max_fingerprint_blocks)));
    restart_prober();
    (void)config::save_settings(settings_);
    show_toast("Reset all settings to defaults");
  }

  void clear_vault() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    vault_.clear();
    current_track_marked_heard_ = false;
    if (settings_.uniqueness.persist_fingerprints) {
      (void)vault_.save_binary(vault_path());
    }
    show_toast("Cleared fingerprint vault");
  }

  void rename_folder(const char* folder_id, const char* new_name) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string fid = safe_cstr(folder_id);
    const std::string clean = trim(safe_cstr(new_name));
    if (clean.empty()) {
      show_toast("Enter a folder name first");
      return;
    }
    for (auto& f : library_.folders) {
      if (f.id == fid) {
        f.name = clean;
        break;
      }
    }
    (void)config::save_library(library_);
    show_toast("Renamed folder to " + clean);
  }

  void delete_folder(const char* folder_id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    if (library_.folders.size() <= 1u) {
      show_toast("Keep at least one folder");
      return;
    }
    const std::string fid = safe_cstr(folder_id);
    std::erase_if(library_.folders, [&](const FavoriteFolder& f) { return f.id == fid; });
    selected_folder_id_ = library_.folders.front().id;
    if (settings_.uniqueness.active_folder_id == fid) {
      settings_.uniqueness.active_folder_id = selected_folder_id_;
      (void)config::save_settings(settings_);
    }
    (void)config::save_library(library_);
    show_toast("Deleted folder");
  }

  void edit_station(const char* station_id, const char* name, const char* stream_url) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string sid = safe_cstr(station_id);
    const std::string clean_name = trim(safe_cstr(name));
    const std::string clean_url = trim(safe_cstr(stream_url));
    if (clean_url.empty()) {
      show_toast("Stream URL cannot be empty");
      return;
    }
    for (auto& st : library_.saved_stations) {
      if (st.id == sid) {
        st.name = clean_name.empty() ? clean_url : clean_name;
        st.stream_url = clean_url;
        if (current_station_ && current_station_->id == st.id) {
          current_station_ = st;
        }
        break;
      }
    }
    (void)config::save_library(library_);
    show_toast("Updated station");
  }

  void move_station_in_folder(const char* folder_id, const char* station_id, int delta) {
    std::scoped_lock lock(mu_);
    if (!initialized_ || delta == 0) return;
    const std::string fid = safe_cstr(folder_id);
    const std::string sid = safe_cstr(station_id);
    for (auto& f : library_.folders) {
      if (f.id != fid) continue;
      auto it = std::ranges::find(f.station_ids, sid);
      if (it == f.station_ids.end()) break;
      const std::ptrdiff_t idx = std::distance(f.station_ids.begin(), it);
      const std::ptrdiff_t next = idx + delta;
      if (next >= 0 && next < static_cast<std::ptrdiff_t>(f.station_ids.size())) {
        std::swap(f.station_ids[static_cast<std::size_t>(idx)],
                  f.station_ids[static_cast<std::size_t>(next)]);
        (void)config::save_library(library_);
      }
      break;
    }
  }

  void add_alarm(const char* label, const char* station_id, int hour, int minute,
                 unsigned int weekdays_mask, int fade_in_sec, int snooze_minutes) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    AlarmItem a;
    a.enabled = true;
    a.label = trim(safe_cstr(label));
    a.station_id = trim(safe_cstr(station_id));
    if (a.station_id.empty()) {
      if (current_station_) a.station_id = current_station_->id;
      else if (!library_.saved_stations.empty()) a.station_id = library_.saved_stations.front().id;
    }
    if (a.label.empty()) {
      if (const auto* st = find_station(a.station_id)) a.label = st->name;
      else a.label = "Radio Alarm";
    }
    a.hour = std::clamp(hour, 0, 23);
    a.minute = std::clamp(minute, 0, 59);
    a.weekdays_mask = static_cast<std::uint32_t>(weekdays_mask) & 0x7Fu;
    a.fade_in_sec = std::clamp(fade_in_sec, 0, 300);
    a.snooze_minutes = std::clamp(snooze_minutes, 1, 60);
    a.id = make_station_id(std::format("alarm:{}:{}:{}:{}",
                                       now_epoch_ms(), a.hour, a.minute, library_.alarms.size()));
    library_.alarms.push_back(a);
    (void)config::save_library(library_);
    show_toast(std::format("Alarm set for {} ({})",
                           scheduler::format_time_hm(a.hour, a.minute),
                           scheduler::format_weekdays(a.weekdays_mask)));
  }

  void toggle_alarm(const char* alarm_id, bool enabled) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string aid = safe_cstr(alarm_id);
    for (auto& a : library_.alarms) {
      if (a.id == aid) {
        a.enabled = enabled;
        if (enabled) a.last_fired_date.clear();
        break;
      }
    }
    (void)config::save_library(library_);
  }

  void delete_alarm(const char* alarm_id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string aid = safe_cstr(alarm_id);
    std::erase_if(library_.alarms, [&](const AlarmItem& a) { return a.id == aid; });
    (void)config::save_library(library_);
    show_toast("Deleted alarm");
  }

  void snooze_alarm() {
    std::scoped_lock lock(mu_);
    if (!initialized_ || !alarm_ringing_) return;
    const std::int32_t mins = std::clamp<std::int32_t>(active_alarm_snooze_min_, 1, 30);
    alarm_snooze_until_ms_ = now_epoch_ms() + static_cast<std::int64_t>(mins) * 60000LL;
    alarm_ringing_ = false;
    active_alarm_chime_started_ = false;
    engine_.stop();
    playback_state_ = PlaybackState::stopped;
    playback_detail_ = std::format("Alarm snoozed ({}m)", mins);
    apply_engine_volume();
    show_toast(std::format("Alarm snoozed for {} min", mins));
  }

  void dismiss_alarm() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    dismiss_active_alarm_locked(true);
    show_toast("Alarm dismissed");
  }

  void add_scheduled_recording(const char* label, const char* station_id, int hour, int minute,
                               int duration_sec, unsigned int weekdays_mask) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    ScheduledRecordingItem r;
    r.enabled = true;
    r.label = trim(safe_cstr(label));
    r.station_id = trim(safe_cstr(station_id));
    if (r.station_id.empty()) {
      if (current_station_) r.station_id = current_station_->id;
      else if (!library_.saved_stations.empty()) r.station_id = library_.saved_stations.front().id;
    }
    if (r.label.empty()) {
      if (const auto* st = find_station(r.station_id)) r.label = st->name;
      else r.label = "Scheduled Recording";
    }
    r.hour = std::clamp(hour, 0, 23);
    r.minute = std::clamp(minute, 0, 59);
    r.duration_sec = std::clamp(duration_sec, 60, 86400);
    r.weekdays_mask = static_cast<std::uint32_t>(weekdays_mask) & 0x7Fu;
    r.id = make_station_id(std::format("schedrec:{}:{}:{}:{}",
                                       now_epoch_ms(), r.hour, r.minute,
                                       library_.scheduled_recordings.size()));
    library_.scheduled_recordings.push_back(r);
    (void)config::save_library(library_);
    show_toast(std::format("Scheduled recording at {} ({})",
                           scheduler::format_time_hm(r.hour, r.minute),
                           recordings::format_duration(r.duration_sec)));
  }

  void toggle_scheduled_recording(const char* id, bool enabled) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string rid = safe_cstr(id);
    for (auto& r : library_.scheduled_recordings) {
      if (r.id == rid) {
        r.enabled = enabled;
        if (enabled) r.last_fired_date.clear();
        break;
      }
    }
    (void)config::save_library(library_);
  }

  void delete_scheduled_recording(const char* id) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string rid = safe_cstr(id);
    std::erase_if(library_.scheduled_recordings,
                  [&](const ScheduledRecordingItem& r) { return r.id == rid; });
    (void)config::save_library(library_);
    show_toast("Deleted scheduled recording");
  }

  void refresh_recordings() {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    recordings_ = recordings::list_recordings(recordings::recordings_dir());
  }

  void play_recording(const char* path, double speed) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string p = safe_cstr(path);
    if (p.empty()) return;
    recording_playback_speed_ = std::clamp(speed, 0.5, 2.0);
    playing_recording_path_ = p;
    apply_engine_volume();
    apply_engine_fx();
    engine_.play_local_wav(p, recording_playback_speed_);
    playback_state_ = PlaybackState::playing;
    playback_detail_ = "Recording: " + std::filesystem::path(p).filename().string();
    show_toast("Playing " + std::filesystem::path(p).filename().string());
  }

  void set_playback_speed(double speed) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    recording_playback_speed_ = std::clamp(speed, 0.5, 2.0);
    engine_.set_playback_speed(recording_playback_speed_);
  }

  void delete_recording(const char* path) {
    std::scoped_lock lock(mu_);
    if (!initialized_) return;
    const std::string p = safe_cstr(path);
    if (playing_recording_path_ == p) {
      stop_locked();
    }
    if (const auto res = recordings::delete_recording(std::filesystem::path(p)); res) {
      recordings_ = recordings::list_recordings(recordings::recordings_dir());
      show_toast("Deleted recording");
    } else {
      show_toast("Delete failed: " + res.error());
    }
  }

  std::string export_backup_json() {
    std::scoped_lock lock(mu_);
    return json::serialize_backup(settings_, library_);
  }

  int import_backup_json(const char* backup_json) {
    std::scoped_lock lock(mu_);
    if (!initialized_ || backup_json == nullptr) return 0;
    auto parsed = json::parse_backup(backup_json);
    if (!parsed) {
      show_toast("Backup import failed: " + parsed.error(), 5000);
      return 0;
    }
    settings_ = std::move(parsed->settings);
    library_ = std::move(parsed->library);
    if (library_.folders.empty()) {
      library_.folders.push_back(FavoriteFolder{.id = "default", .name = "Favorites"});
    }
    selected_folder_id_ = library_.folders.front().id;
    if (!settings_.last_station_id.empty()) {
      if (const auto* st = find_station(settings_.last_station_id)) {
        current_station_ = *st;
      }
    } else if (!library_.saved_stations.empty()) {
      current_station_ = library_.saved_stations.front();
    }
    engine_.set_buffer_ms(settings_.audio.buffer_ms);
    engine_.set_auto_reconnect(settings_.audio.auto_reconnect);
    apply_engine_volume();
    apply_engine_fx();
    engine_.set_muted(settings_.audio.muted);
    vault_.set_max_blocks(static_cast<std::size_t>(
        std::max<std::int32_t>(100, settings_.uniqueness.max_fingerprint_blocks)));
    restart_prober();
    (void)config::save_settings(settings_);
    (void)config::save_library(library_);
    show_toast(std::format("Restored backup ({} stations, {} folders, {} alarms)",
                           library_.saved_stations.size(),
                           library_.folders.size(),
                           library_.alarms.size()),
               4500);
    return 1;
  }

 private:
  static knot::value decision_to_knot(const UniquenessDecision& d) {
    knot::value::object obj;
    obj.emplace("is_unique", knot::value(d.is_unique));
    obj.emplace("confidence", knot::value(d.confidence));
    obj.emplace("content_type", knot::value(std::string(to_string(d.content_type))));
    obj.emplace("reason", knot::value(d.reason));
    if (d.recommended_station_id) {
      obj.emplace("recommended_station_id", knot::value(*d.recommended_station_id));
    } else {
      obj.emplace("recommended_station_id", knot::value());
    }
    obj.emplace("source", knot::value(d.source));
    obj.emplace("decided_epoch_ms", knot::value(d.decided_epoch_ms));
    return knot::value(std::move(obj));
  }

  static knot::value station_to_knot(const Station& st) {
    knot::value::object obj;
    obj.emplace("id", knot::value(st.id));
    obj.emplace("name", knot::value(st.name));
    obj.emplace("stream_url", knot::value(st.stream_url));
    obj.emplace("homepage", knot::value(st.homepage));
    obj.emplace("favicon_url", knot::value(st.favicon_url));
    obj.emplace("country", knot::value(st.country));
    obj.emplace("country_code", knot::value(st.country_code));
    obj.emplace("language", knot::value(st.language));
    knot::value::array tags_arr;
    tags_arr.reserve(st.tags.size());
    for (const std::string& t : st.tags) {
      tags_arr.push_back(knot::value(t));
    }
    obj.emplace("tags", knot::value(std::move(tags_arr)));
    obj.emplace("codec", knot::value(st.codec));
    obj.emplace("bitrate", knot::value(st.bitrate));
    obj.emplace("votes", knot::value(st.votes));
    obj.emplace("click_count", knot::value(st.click_count));
    obj.emplace("is_custom", knot::value(st.is_custom));
    return knot::value(std::move(obj));
  }

  static knot::value settings_to_knot(const AppSettings& s) {
    knot::value::object root;

    {
      knot::value::object audio;
      audio.emplace("volume", knot::value(s.audio.volume));
      audio.emplace("muted", knot::value(s.audio.muted));
      audio.emplace("volume_mode", knot::value(std::string(to_string(s.audio.volume_mode))));
      audio.emplace("buffer_ms", knot::value(s.audio.buffer_ms));
      audio.emplace("sleep_timer_minutes", knot::value(s.audio.sleep_timer_minutes));
      audio.emplace("sleep_fade_out", knot::value(s.audio.sleep_fade_out));
      audio.emplace("auto_reconnect", knot::value(s.audio.auto_reconnect));
      audio.emplace("keep_screen_on", knot::value(s.audio.keep_screen_on));
      audio.emplace("background_playback", knot::value(s.audio.background_playback));
      audio.emplace("record_duration_sec", knot::value(s.audio.record_duration_sec));
      {
        knot::value::object fx;
        fx.emplace("eq_enabled", knot::value(s.audio.fx.eq_enabled));
        fx.emplace("eq_preset", knot::value(std::string(to_string(s.audio.fx.eq_preset))));
        knot::value::array bands;
        bands.reserve(s.audio.fx.eq_bands_db.size());
        for (double b : s.audio.fx.eq_bands_db) {
          bands.push_back(knot::value(b));
        }
        fx.emplace("eq_bands_db", knot::value(std::move(bands)));
        fx.emplace("loudness_normalization", knot::value(s.audio.fx.loudness_normalization));
        fx.emplace("drc_mode", knot::value(std::string(to_string(s.audio.fx.drc_mode))));
        fx.emplace("limiter_enabled", knot::value(s.audio.fx.limiter_enabled));
        knot::value::object sg;
        for (const auto& [sid, db] : s.audio.fx.station_gain_db) {
          sg.emplace(sid, knot::value(db));
        }
        fx.emplace("station_gain_db", knot::value(std::move(sg)));
        audio.emplace("fx", knot::value(std::move(fx)));
      }
      root.emplace("audio", knot::value(std::move(audio)));
    }

    {
      knot::value::object u;
      u.emplace("mode", knot::value(std::string(to_string(s.uniqueness.mode))));
      u.emplace("auto_switch_enabled", knot::value(s.uniqueness.auto_switch_enabled));
      u.emplace("active_folder_id", knot::value(s.uniqueness.active_folder_id));
      u.emplace("check_interval_sec", knot::value(s.uniqueness.check_interval_sec));
      u.emplace("novelty_threshold", knot::value(s.uniqueness.novelty_threshold));
      u.emplace("hysteresis_margin", knot::value(s.uniqueness.hysteresis_margin));
      u.emplace("min_listen_sec", knot::value(s.uniqueness.min_listen_sec));
      u.emplace("switch_cooldown_sec", knot::value(s.uniqueness.switch_cooldown_sec));
      u.emplace("recent_ban_sec", knot::value(s.uniqueness.recent_ban_sec));
      u.emplace("confirm_checks", knot::value(s.uniqueness.confirm_checks));
      u.emplace("background_probe_enabled",
                knot::value(s.uniqueness.background_probe_enabled));
      u.emplace("probe_audio_sec", knot::value(s.uniqueness.probe_audio_sec));
      u.emplace("probe_interval_sec", knot::value(s.uniqueness.probe_interval_sec));
      u.emplace("data_saver_mode", knot::value(s.uniqueness.data_saver_mode));
      u.emplace("max_fingerprint_blocks",
                knot::value(s.uniqueness.max_fingerprint_blocks));
      u.emplace("persist_fingerprints",
                knot::value(s.uniqueness.persist_fingerprints));
      u.emplace("silence_skip_enabled",
                knot::value(s.uniqueness.silence_skip_enabled));
      knot::value::array kws;
      kws.reserve(s.uniqueness.ad_keywords.size());
      for (const std::string& kw : s.uniqueness.ad_keywords) {
        kws.push_back(knot::value(kw));
      }
      u.emplace("ad_keywords", knot::value(std::move(kws)));
      root.emplace("uniqueness", knot::value(std::move(u)));
    }

    {
      knot::value::object l;
      l.emplace("provider", knot::value(std::string(to_string(s.llm.provider))));
      l.emplace("base_url", knot::value(s.llm.base_url));
      l.emplace("api_key", knot::value(s.llm.api_key));
      l.emplace("model", knot::value(s.llm.model));
      l.emplace("system_prompt_override", knot::value(s.llm.system_prompt_override));
      {
        knot::value::object headers;
        for (const auto& [k, v] : s.llm.custom_headers) {
          headers.emplace(k, knot::value(v));
        }
        l.emplace("custom_headers", knot::value(std::move(headers)));
      }
      l.emplace("temperature", knot::value(s.llm.temperature));
      l.emplace("max_tokens", knot::value(s.llm.max_tokens));
      l.emplace("timeout_ms", knot::value(s.llm.timeout_ms));
      l.emplace("min_interval_sec", knot::value(s.llm.min_interval_sec));
      l.emplace("max_requests_per_hour", knot::value(s.llm.max_requests_per_hour));
      l.emplace("max_requests_per_day", knot::value(s.llm.max_requests_per_day));
      l.emplace("local_ai_profile",
                knot::value(std::string(to_string(s.llm.local_ai_profile))));
      l.emplace("local_model_path", knot::value(s.llm.local_model_path));
      l.emplace("local_threads", knot::value(s.llm.local_threads));
      l.emplace("local_context_tokens", knot::value(s.llm.local_context_tokens));
      root.emplace("llm", knot::value(std::move(l)));
    }

    {
      knot::value::object aid;
      aid.emplace("provider", knot::value(std::string(to_string(s.audio_id.provider))));
      aid.emplace("endpoint_url", knot::value(s.audio_id.endpoint_url));
      aid.emplace("api_key", knot::value(s.audio_id.api_key));
      aid.emplace("auto_identify_on_unknown",
                  knot::value(s.audio_id.auto_identify_on_unknown));
      aid.emplace("sample_seconds", knot::value(s.audio_id.sample_seconds));
      root.emplace("audio_id", knot::value(std::move(aid)));
    }

    {
      knot::value::object tts;
      tts.emplace("enabled", knot::value(s.tts.enabled));
      tts.emplace("backend", knot::value(std::string(to_string(s.tts.backend))));
      tts.emplace("announce_station", knot::value(s.tts.announce_station));
      tts.emplace("announce_track", knot::value(s.tts.announce_track));
      tts.emplace("station_template", knot::value(s.tts.station_template));
      tts.emplace("track_template", knot::value(s.tts.track_template));
      tts.emplace("volume", knot::value(s.tts.volume));
      tts.emplace("rate", knot::value(s.tts.rate));
      tts.emplace("duck_ratio", knot::value(s.tts.duck_ratio));
      tts.emplace("debounce_ms", knot::value(s.tts.debounce_ms));
      tts.emplace("min_gap_ms", knot::value(s.tts.min_gap_ms));
      tts.emplace("quiet_hours_enabled", knot::value(s.tts.quiet_hours_enabled));
      tts.emplace("quiet_start", knot::value(s.tts.quiet_start));
      tts.emplace("quiet_end", knot::value(s.tts.quiet_end));
      tts.emplace("remote_base_url", knot::value(s.tts.remote_base_url));
      tts.emplace("remote_api_key", knot::value(s.tts.remote_api_key));
      tts.emplace("remote_model", knot::value(s.tts.remote_model));
      tts.emplace("remote_voice", knot::value(s.tts.remote_voice));
      root.emplace("tts", knot::value(std::move(tts)));
    }

    {
      knot::value::object tr;
      tr.emplace("enabled", knot::value(s.translation.enabled));
      tr.emplace("target_language", knot::value(s.translation.target_language));
      tr.emplace("translate_metadata", knot::value(s.translation.translate_metadata));
      tr.emplace("translate_stream", knot::value(s.translation.translate_stream));
      tr.emplace("stt_base_url", knot::value(s.translation.stt_base_url));
      tr.emplace("stt_api_key", knot::value(s.translation.stt_api_key));
      tr.emplace("stt_model", knot::value(s.translation.stt_model));
      tr.emplace("chunk_seconds", knot::value(s.translation.chunk_seconds));
      tr.emplace("temperature", knot::value(s.translation.temperature));
      tr.emplace("show_original", knot::value(s.translation.show_original));
      root.emplace("translation", knot::value(std::move(tr)));
    }

    {
      knot::value::object ap;
      ap.emplace("theme_mode", knot::value(std::string(to_string(s.appearance.theme_mode))));
      ap.emplace("palette_style",
                 knot::value(std::string(to_string(s.appearance.palette_style))));
      ap.emplace("seed_preset", knot::value(s.appearance.seed_preset));
      ap.emplace("ui_scale_percent", knot::value(s.appearance.ui_scale_percent));
      ap.emplace("reduced_motion", knot::value(s.appearance.reduced_motion));
      ap.emplace("show_visualizer", knot::value(s.appearance.show_visualizer));
      root.emplace("appearance", knot::value(std::move(ap)));
    }

    root.emplace("last_station_id", knot::value(s.last_station_id));
    root.emplace("directory_mirror", knot::value(s.directory_mirror));
    return knot::value(std::move(root));
  }

  [[nodiscard]] static std::filesystem::path vault_path() {
    return config::app_data_dir() / "fingerprints.bin";
  }

  void apply_engine_volume() {
    // On iOS hardware buttons adjust system volume directly, while the app
    // mixer applies settings_.audio.volume continuously with zero stepping.
    engine_.set_volume(static_cast<float>(settings_.audio.volume));
  }

  [[nodiscard]] double current_station_gain_db() const noexcept {
    if (!current_station_) return 0.0;
    const auto it = settings_.audio.fx.station_gain_db.find(current_station_->id);
    return it != settings_.audio.fx.station_gain_db.end() ? it->second : 0.0;
  }

  void apply_engine_fx() {
    engine_.set_audio_fx(settings_.audio.fx, current_station_gain_db());
  }

  void show_toast(std::string msg, std::int64_t duration_ms = 3500) {
    toast_message_ = std::move(msg);
    toast_expires_ms_ = now_epoch_ms() + duration_ms;
  }

  [[nodiscard]] const Station* find_station(std::string_view id) const {
    for (const auto& s : library_.saved_stations) {
      if (s.id == id) return &s;
    }
    return nullptr;
  }

  [[nodiscard]] std::string folder_name(std::string_view folder_id) const {
    for (const auto& f : library_.folders) {
      if (f.id == folder_id) return f.name;
    }
    return "Favorites";
  }

  [[nodiscard]] std::vector<Station> stations_in_folder(std::string_view folder_id) const {
    std::vector<Station> out;
    for (const auto& f : library_.folders) {
      if (f.id == folder_id) {
        for (const auto& sid : f.station_ids) {
          if (const auto* st = find_station(sid)) out.push_back(*st);
        }
        break;
      }
    }
    return out;
  }

  void add_station_to_folder(const Station& st, std::string_view folder_id) {
    bool exists = false;
    for (auto& s : library_.saved_stations) {
      if (s.id == st.id) {
        s = st;
        exists = true;
        break;
      }
    }
    if (!exists) library_.saved_stations.push_back(st);

    for (auto& f : library_.folders) {
      if (f.id == folder_id) {
        if (std::ranges::find(f.station_ids, st.id) == f.station_ids.end()) {
          f.station_ids.push_back(st.id);
        }
        break;
      }
    }
  }

  [[nodiscard]] bool ios_llm_configured() const noexcept {
    const LlmConfig& l = settings_.llm;
    if (l.local_ai_profile == LocalAiProfile::embedded_llama ||
        l.local_ai_profile == LocalAiProfile::low_ram_compat ||
        l.local_ai_profile == LocalAiProfile::local_server) {
      return l.local_ai_profile != LocalAiProfile::embedded_llama ||
             !trim(l.local_model_path).empty();
    }
    const std::string base = to_lower_ascii(trim(l.base_url));
    if (base.empty()) return false;
    if (base.contains("127.0.0.1") || base.contains("localhost")) return true;
    return !trim(l.api_key).empty();
  }

  [[nodiscard]] bool can_auto_announce_locked(std::int64_t now_ms, bool is_station_change) {
    if (!settings_.tts.enabled || settings_.tts.backend == TtsBackendKind::off) {
      return false;
    }
    if (settings_.tts.quiet_hours_enabled) {
      const std::time_t now_t = std::time(nullptr);
      struct tm local_tm{};
      if (::localtime_r(&now_t, &local_tm) != nullptr) {
        if (tts::is_in_quiet_hours(settings_.tts.quiet_start, settings_.tts.quiet_end,
                                   local_tm.tm_hour, local_tm.tm_min)) {
          return false;
        }
      }
    }
    if (is_station_change) {
      if (last_tts_station_ms_ > 0 &&
          (now_ms - last_tts_station_ms_) < settings_.tts.debounce_ms) {
        return false;
      }
      last_tts_station_ms_ = now_ms;
      return true;
    }
    if (last_tts_track_ms_ > 0 &&
        (now_ms - last_tts_track_ms_) < settings_.tts.min_gap_ms) {
      return false;
    }
    last_tts_track_ms_ = now_ms;
    return true;
  }

  [[nodiscard]] std::string lookup_metadata_cache(std::string_view text,
                                                  std::string_view lang) const {
    if (text.empty()) return {};
    const std::string key = std::string(lang) + "|" + std::string(text);
    auto it = metadata_translation_cache_.find(key);
    return it == metadata_translation_cache_.end() ? std::string{} : it->second;
  }

  void store_metadata_cache(std::string_view text, std::string_view lang,
                            std::string_view translated) {
    if (text.empty() || translated.empty()) return;
    const std::string key = std::string(lang) + "|" + std::string(text);
    metadata_translation_cache_[key] = std::string(translated);
    if (metadata_translation_cache_.size() > 512) {
      metadata_translation_cache_.erase(metadata_translation_cache_.begin());
    }
  }

  void cancel_ios_translations_locked() {
    ++metadata_translation_generation_;
    ++stream_translation_generation_;
    if (metadata_translation_worker_.joinable()) {
      metadata_translation_worker_.request_stop();
    }
    if (stream_translation_worker_.joinable()) {
      stream_translation_worker_.request_stop();
    }
    {
      std::scoped_lock tlock(translation_mu_);
      pending_metadata_translation_.reset();
      pending_stream_translation_.reset();
    }
    translated_station_name_.clear();
    translated_track_title_.clear();
    metadata_translation_status_.clear();
    stream_transcript_.clear();
    stream_translation_.clear();
    translation_status_.clear();
    translation_in_flight_ = false;
    last_metadata_translation_key_.clear();
    pending_metadata_key_.clear();
    last_stream_capture_ms_ = 0;
  }

  void schedule_ios_metadata_translation(bool force) {
    const auto& tcfg = settings_.translation;
    if (!tcfg.enabled || !tcfg.translate_metadata) {
      translated_station_name_.clear();
      translated_track_title_.clear();
      metadata_translation_status_.clear();
      last_metadata_translation_key_.clear();
      pending_metadata_key_.clear();
      return;
    }
    if (!current_station_) {
      translated_station_name_.clear();
      translated_track_title_.clear();
      return;
    }
    if (!ios_llm_configured()) {
      metadata_translation_status_ = "Translation: configure LLM API or local server";
      return;
    }
    const std::string station_name = current_station_->name;
    const std::string track_title = current_track_.raw_title;
    if (station_name.empty() && track_title.empty()) return;
    const std::string key = tcfg.target_language + "|" + current_station_->id + "|" +
                            station_name + "|" + track_title;
    if (!force && key == last_metadata_translation_key_) return;
    last_metadata_translation_key_ = key;
    if (metadata_worker_running_.load(std::memory_order_acquire)) {
      pending_metadata_key_ = key;
      return;
    }
    if (metadata_translation_worker_.joinable()) metadata_translation_worker_.join();

    const std::string cached_station = lookup_metadata_cache(station_name, tcfg.target_language);
    const std::string cached_track = lookup_metadata_cache(track_title, tcfg.target_language);
    if ((station_name.empty() || !cached_station.empty()) &&
        (track_title.empty() || !cached_track.empty())) {
      translated_station_name_ = station_name.empty() ? std::string{} : cached_station;
      translated_track_title_ = track_title.empty() ? std::string{} : cached_track;
      metadata_translation_status_ = "Metadata translated";
      return;
    }

    const LlmConfig cfg = settings_.llm;
    const std::string lang = tcfg.target_language;
    const double temp = tcfg.temperature;
    const std::uint64_t gen = ++metadata_translation_generation_;
    metadata_worker_running_.store(true, std::memory_order_release);
    metadata_translation_status_ = "Translating metadata...";
    metadata_translation_worker_ = std::jthread(
        [this, cfg, lang, temp, station_name, track_title, cached_station, cached_track, key, gen](
            std::stop_token stop) {
          IosMetadataTranslationResult res;
          res.key = key;
          res.target_language = lang;
          res.orig_station_name = station_name;
          res.orig_track_title = track_title;
          res.generation = gen;
          if (!station_name.empty() && !stop.stop_requested()) {
            if (!cached_station.empty()) {
              res.station_name = cached_station;
            } else {
              auto tr = translate::translate_text(cfg, station_name, lang, stop, temp);
              if (tr) res.station_name = *tr;
              else if (!stop.stop_requested()) res.error = tr.error();
            }
          }
          if (!track_title.empty() && !stop.stop_requested()) {
            if (!cached_track.empty()) {
              res.track_title = cached_track;
            } else {
              auto tr = translate::translate_text(cfg, track_title, lang, stop, temp);
              if (tr) res.track_title = *tr;
              else if (!stop.stop_requested() && res.error.empty()) res.error = tr.error();
            }
          }
          {
            std::scoped_lock lock(translation_mu_);
            pending_metadata_translation_ = std::move(res);
          }
          metadata_worker_running_.store(false, std::memory_order_release);
        });
  }

  void tick_ios_translation(std::int64_t now_ms) {
    const auto& tcfg = settings_.translation;
    if (!tcfg.enabled) {
      translation_in_flight_ = false;
      return;
    }
    if (!tcfg.translate_stream) {
      if (!stream_transcript_.empty() || !stream_translation_.empty() || !translation_status_.empty()) {
        ++stream_translation_generation_;
        if (stream_translation_worker_.joinable()) stream_translation_worker_.request_stop();
        stream_transcript_.clear();
        stream_translation_.clear();
        translation_status_.clear();
        translation_in_flight_ = false;
        last_stream_capture_ms_ = 0;
      }
      return;
    }
    if (playback_state_ != PlaybackState::playing || !current_station_) {
      if (!translation_status_.empty() && translation_status_ != "Stopped") {
        ++stream_translation_generation_;
        if (stream_translation_worker_.joinable()) stream_translation_worker_.request_stop();
        stream_transcript_.clear();
        stream_translation_.clear();
        translation_status_ = "Play a station to translate speech";
        translation_in_flight_ = false;
      }
      return;
    }
    if (stream_worker_running_.load(std::memory_order_acquire) || translation_in_flight_) return;
    if (translation_status_.empty()) translation_status_ = "Listening for speech...";
    const std::int32_t chunk = std::clamp<std::int32_t>(tcfg.chunk_seconds, 4, 10);
    const std::int64_t interval_ms = static_cast<std::int64_t>(chunk) * 1000LL;
    if (last_stream_capture_ms_ > 0 && now_ms - last_stream_capture_ms_ < interval_ms) return;
    last_stream_capture_ms_ = now_ms;
    std::int32_t sample_rate = 16000;
    std::vector<float> pcm = engine_.capture_recent_mono_pcm(chunk, sample_rate);
    if (pcm.empty()) return;
    double sum_sq = 0.0;
    for (const float v : pcm) sum_sq += static_cast<double>(v) * v;
    if (std::sqrt(sum_sq / static_cast<double>(pcm.size())) < 0.0008) return;
    if (!ios_llm_configured() && tcfg.stt_base_url.empty()) {
      translation_status_ = "Stream translation: configure STT and LLM settings";
      return;
    }
    const TranslationConfig tcopy = tcfg;
    const LlmConfig lcopy = settings_.llm;
    const std::uint64_t gen = ++stream_translation_generation_;
    stream_worker_running_.store(true, std::memory_order_release);
    translation_in_flight_ = true;
    translation_status_ = "Transcribing & translating speech...";
    if (stream_translation_worker_.joinable()) stream_translation_worker_.join();
    stream_translation_worker_ = std::jthread(
        [this, tcopy, lcopy, pcm = std::move(pcm), sample_rate, gen](std::stop_token stop) {
          IosStreamTranslationResult res;
          res.generation = gen;
          auto tr = translate::transcribe_wav(tcopy, lcopy, pcm, sample_rate, stop);
          if (!tr) {
            if (!stop.stop_requested()) res.error = tr.error();
          } else {
            res.transcript = *tr;
            if (!res.transcript.empty() && !stop.stop_requested()) {
              auto translated = translate::translate_text(
                  lcopy, res.transcript, tcopy.target_language, stop, tcopy.temperature);
              if (!translated) {
                if (!stop.stop_requested()) res.error = translated.error();
              } else {
                res.translation = *translated;
              }
            }
          }
          {
            std::scoped_lock lock(translation_mu_);
            pending_stream_translation_ = std::move(res);
          }
          stream_worker_running_.store(false, std::memory_order_release);
        });
  }

  void poll_ios_translation_results() {
    std::optional<IosMetadataTranslationResult> meta_done;
    std::optional<IosStreamTranslationResult> stream_done;
    {
      std::scoped_lock lock(translation_mu_);
      if (pending_metadata_translation_) {
        meta_done = std::move(*pending_metadata_translation_);
        pending_metadata_translation_.reset();
      }
      if (pending_stream_translation_) {
        stream_done = std::move(*pending_stream_translation_);
        pending_stream_translation_.reset();
      }
    }
    const auto& tcfg = settings_.translation;
    if (meta_done) {
      if (meta_done->error.empty()) {
        if (!meta_done->orig_station_name.empty() && !meta_done->station_name.empty()) {
          store_metadata_cache(meta_done->orig_station_name, meta_done->target_language,
                               meta_done->station_name);
        }
        if (!meta_done->orig_track_title.empty() && !meta_done->track_title.empty()) {
          store_metadata_cache(meta_done->orig_track_title, meta_done->target_language,
                               meta_done->track_title);
        }
      }
      const std::string current_key =
          tcfg.target_language + "|" +
          (current_station_ ? current_station_->id : std::string{}) + "|" +
          (current_station_ ? current_station_->name : std::string{}) + "|" +
          current_track_.raw_title;
      if (meta_done->generation == metadata_translation_generation_ &&
          meta_done->key == current_key && tcfg.enabled && tcfg.translate_metadata &&
          current_station_) {
        if (!meta_done->error.empty()) {
          metadata_translation_status_ = "Metadata translation error: " + meta_done->error;
        } else {
          translated_station_name_ = meta_done->station_name;
          translated_track_title_ = meta_done->track_title;
          metadata_translation_status_ = "Metadata translated";
        }
      }
      if (!pending_metadata_key_.empty()) {
        pending_metadata_key_.clear();
        if (meta_done->key != current_key && tcfg.enabled && tcfg.translate_metadata) {
          last_metadata_translation_key_.clear();
          schedule_ios_metadata_translation(true);
        }
      }
    }
    if (metadata_translation_worker_.joinable() &&
        !metadata_worker_running_.load(std::memory_order_acquire)) {
      metadata_translation_worker_.join();
    }
    if (stream_done) {
      translation_in_flight_ = false;
      if (stream_done->generation == stream_translation_generation_ && tcfg.enabled &&
          tcfg.translate_stream) {
        if (!stream_done->error.empty()) {
          translation_status_ = "Stream translation error: " + stream_done->error;
        } else if (stream_done->transcript.empty()) {
          translation_status_ = "No speech detected in recent audio";
        } else {
          stream_transcript_ = stream_done->transcript;
          stream_translation_ = stream_done->translation;
          translation_status_ = "Stream translated";
        }
      }
    }
    if (stream_translation_worker_.joinable() &&
        !stream_worker_running_.load(std::memory_order_acquire)) {
      stream_translation_worker_.join();
    }
  }

  void play_recent_station(const char* station_id) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!initialized_ || station_id == nullptr) return;
    const std::string sid(station_id);
    for (const Station& st : library_.recent_stations) {
      if (st.id == sid) {
        start_station(st, true, now_epoch_ms());
        return;
      }
    }
    if (const Station* st = find_station_by_id(sid)) {
      start_station(*st, true, now_epoch_ms());
    }
  }

  void clear_recent_stations() {
    std::lock_guard<std::mutex> lock(mu_);
    if (!initialized_) return;
    library_.recent_stations.clear();
    (void)config::save_library(library_);
    show_toast("Cleared recently played stations");
  }

  void start_station(const Station& st, bool manual, std::int64_t now_ms) {
    finalize_last_history(now_ms);
    playing_recording_path_.clear();
    record_recent_station(library_.recent_stations, st);
    remember_history_entry(st.id, st.name, st.name, acoustic_.novelty_score, !manual, now_ms);
    (void)config::save_library(library_);
    current_station_ = st;
    current_track_ = TrackMeta{.station_name = st.name, .updated_epoch_ms = now_ms};
    settings_.last_station_id = st.id;
    track_pinned_ = false;
    current_track_marked_heard_ = false;
    last_audio_id_.reset();
    audio_id_status_ = settings_.audio_id.provider == AudioIdProviderKind::off
                           ? "Audio ID is off (configure in Settings > Audio ID)"
                           : std::format("Audio ID ready ({})",
                                         to_string(settings_.audio_id.provider));
    last_auto_id_key_.clear();
    last_auto_id_attempt_ms_ = 0;
    last_track_announced_.clear();

    {
      std::scoped_lock dlock(dsp_mu_);
      analyzer_.reset();
      pcm_queue_.clear();
      latest_window_.reset();
    }

    policy_.on_station_started(st.id, manual, now_ms);
    engine_.set_buffer_ms(settings_.audio.buffer_ms);
    engine_.set_auto_reconnect(settings_.audio.auto_reconnect);
    apply_engine_volume();
    apply_engine_fx();
    recordings_ = recordings::list_recordings(recordings::recordings_dir());
    engine_.play(st);
    playback_state_ = PlaybackState::connecting;
    playback_detail_ = "Connecting to " + st.name;

    if (settings_.tts.announce_station && can_auto_announce_locked(now_ms, true)) {
      const std::string txt = tts::format_announcement(
          settings_.tts.station_template, st, TrackMeta{},
          folder_name(settings_.uniqueness.active_folder_id));
      if (!txt.empty()) {
        pending_announcements_.push_back(txt);
      }
    }

    cancel_ios_translations_locked();
    schedule_ios_metadata_translation(true);
    restart_prober();
    (void)config::save_settings(settings_);
    (void)config::save_library(library_);
  }

  void stop_locked() {
    finish_recording_locked(true);
    playing_recording_path_.clear();
    dismiss_active_alarm_locked(false);
    cancel_ios_translations_locked();
    translation_status_ = "Stopped";
    engine_.stop();
    prober_.stop();
    playback_state_ = PlaybackState::stopped;
    playback_detail_ = "Stopped";
  }

  void restart_prober() {
    if (!settings_.uniqueness.background_probe_enabled ||
        settings_.uniqueness.mode == UniquenessMode::off) {
      prober_.stop();
      return;
    }
    const auto candidates = stations_in_folder(settings_.uniqueness.active_folder_id);
    const std::string cur_id = current_station_ ? current_station_->id : std::string{};
    if (candidates.size() <= 1) {
      prober_.stop();
      return;
    }
    prober_.start(candidates, cur_id, &vault_, settings_.uniqueness);
  }

  void apply_sleep_minutes(std::int32_t minutes, std::int64_t now_ms) {
    const std::int32_t clamped = std::clamp<std::int32_t>(minutes, 0, 720);
    settings_.audio.sleep_timer_minutes = clamped;
    if (clamped <= 0) {
      sleep_deadline_ms_ = 0;
      sleep_remaining_sec_ = 0;
      apply_engine_volume();
      show_toast("Sleep timer off");
    } else {
      sleep_deadline_ms_ = now_ms + static_cast<std::int64_t>(clamped) * 60000LL;
      sleep_remaining_sec_ = clamped * 60;
      show_toast(std::format("Sleep timer set to {} min", clamped));
    }
  }

  static void on_pcm_tap(std::span<const float> interleaved,
                         std::int32_t sample_rate,
                         std::int32_t channels,
                         void* user) {
    auto* self = static_cast<IosBridge*>(user);
    if (interleaved.empty() || sample_rate <= 0 || channels <= 0) return;
    IosPcmTapChunk chunk;
    chunk.sample_rate = sample_rate;
    chunk.channels = channels;
    chunk.samples.assign(interleaved.begin(), interleaved.end());
    std::scoped_lock lock(self->dsp_mu_);
    self->pcm_queue_.push_back(std::move(chunk));
    const std::size_t max_samples =
        static_cast<std::size_t>(std::max<std::int32_t>(8000, sample_rate)) *
        static_cast<std::size_t>(std::max<std::int32_t>(1, channels)) * 8u;
    std::size_t total = 0;
    for (const auto& c : self->pcm_queue_) total += c.samples.size();
    while (total > max_samples && self->pcm_queue_.size() > 1) {
      total -= self->pcm_queue_.front().samples.size();
      self->pcm_queue_.erase(self->pcm_queue_.begin());
    }
  }

  static void on_meta_update(const TrackMeta& meta, void* user) {
    auto* self = static_cast<IosBridge*>(user);
    std::scoped_lock lock(self->event_mu_);
    self->pending_meta_ = meta;
  }

  static void on_state_update(PlaybackState st, std::string_view detail, void* user) {
    auto* self = static_cast<IosBridge*>(user);
    std::scoped_lock lock(self->event_mu_);
    self->pending_state_ = st;
    self->pending_detail_ = std::string(detail);
  }

  void poll_audio_and_dsp(std::int64_t now_ms) {
    {
      std::scoped_lock lock(event_mu_);
      if (pending_state_) {
        const PlaybackState next_state = *pending_state_;
        const std::string next_detail = pending_detail_;
        pending_state_.reset();
        const AudioCodec next_codec = engine_.active_codec();
        if (playback_state_ != next_state ||
            playback_detail_ != next_detail ||
            active_codec_ != next_codec) {
          playback_state_ = next_state;
          playback_detail_ = next_detail;
          active_codec_ = next_codec;
        }
      }
      if (pending_meta_) {
        const TrackMeta m = *pending_meta_;
        pending_meta_.reset();
        const bool title_changed =
            !m.raw_title.empty() && m.raw_title != current_track_.raw_title;
        current_track_ = m;
        if (title_changed && current_station_) {
          finalize_last_history(now_ms);
          current_track_marked_heard_ = false;
          remember_history_entry(current_station_->id, current_station_->name,
                                 m.raw_title, acoustic_.novelty_score, false, now_ms);
          last_auto_id_key_.clear();
          last_auto_id_attempt_ms_ = 0;
          schedule_ios_metadata_translation(true);
          audio_id_status_ =
              settings_.audio_id.provider == AudioIdProviderKind::off
                  ? "Audio ID is off (configure in Settings > Audio ID)"
                  : std::string("Track changed — recognized track will appear here");
          recent_tracks_.push_back(m);
          if (recent_tracks_.size() > 16) {
            recent_tracks_.erase(recent_tracks_.begin());
          }
          if (m.raw_title != last_track_announced_) {
            last_track_announced_ = m.raw_title;
            if (settings_.tts.announce_track && can_auto_announce_locked(now_ms, false)) {
              const std::string tmpl = settings_.tts.track_template.empty()
                                           ? "{title}"
                                           : settings_.tts.track_template;
              const std::string txt = tts::format_announcement(
                  tmpl, *current_station_, m,
                  folder_name(settings_.uniqueness.active_folder_id));
              if (!txt.empty()) {
                pending_announcements_.push_back(txt);
              }
            }
          }
        }
      }
    }

    // Poll prober results asynchronously.
    probe_results_ = prober_.latest_results();

    std::optional<dsp::AnalysisWindow> ready;
    {
      std::vector<IosPcmTapChunk> incoming;
      {
        std::scoped_lock lock(dsp_mu_);
        incoming.swap(pcm_queue_);
      }
      for (const IosPcmTapChunk& chunk : incoming) {
        analyzer_.push_pcm(chunk.samples, chunk.sample_rate, chunk.channels);
      }
      acoustic_.spectrum_bars = analyzer_.latest_spectrum();
      acoustic_.rms_db = analyzer_.latest_rms_db();
      if (analyzer_.has_window()) {
        ready = analyzer_.take_window(true);
        latest_window_ = ready;
      }
    }

    if (ready) {
      const auto match = vault_.evaluate(*ready,
                                         current_track_.raw_title,
                                         settings_.uniqueness.ad_keywords);
      acoustic_ = ready->features;
      acoustic_.novelty_score = match.novelty_score;
      acoustic_.hamming_similarity_max = match.hamming_similarity_max;
      acoustic_.landmark_hit_ratio = match.landmark_hit_ratio;
      acoustic_.heuristic_type = match.heuristic_type;
      acoustic_.matched_station_id = match.matched_station_id;
      acoustic_.matched_title = match.matched_title;

      if (settings_.uniqueness.mode != UniquenessMode::off &&
          match.novelty_score >= settings_.uniqueness.novelty_threshold &&
          match.heuristic_type != ContentType::silence &&
          match.heuristic_type != ContentType::ad) {
        const std::string sid = current_station_ ? current_station_->id : std::string{};
        (void)vault_.record(*ready, sid, current_track_.raw_title, false);
      }
    }
  }

  void poll_async_workers(std::int64_t now_ms) {
    std::optional<DirectoryFetchOutcome> dir_done;
    std::optional<CatalogCachePending> cache_done;
    std::optional<CatalogPending> catalog_done;
    std::optional<FacetsPending> facets_done;
    std::optional<std::expected<UniquenessDecision, std::string>> llm_done;
    std::optional<AudioIdResult> aid_done;
    {
      std::scoped_lock lock(async_mu_);
      if (pending_directory_) {
        dir_done = std::move(*pending_directory_);
        pending_directory_.reset();
      }
      if (pending_catalog_cache_) {
        cache_done = std::move(*pending_catalog_cache_);
        pending_catalog_cache_.reset();
      }
      if (pending_catalog_) {
        catalog_done = std::move(*pending_catalog_);
        pending_catalog_.reset();
      }
      if (pending_facets_) {
        facets_done = std::move(*pending_facets_);
        pending_facets_.reset();
      }
      if (pending_llm_) {
        llm_done = std::move(*pending_llm_);
        pending_llm_.reset();
      }
      if (pending_audio_id_) {
        aid_done = std::move(*pending_audio_id_);
        pending_audio_id_.reset();
      }
    }
    if (cache_done && cache_done->generation == catalog_cache_generation_) {
      if (!cache_done->load.stations.empty()) {
        catalog_stations_ = std::move(cache_done->load.stations);
        catalog_loaded_ = true;
        catalog_updated_ms_ = cache_done->load.updated_ms;
        catalog_progress_.store(static_cast<std::int32_t>(
            std::min<std::size_t>(catalog_stations_.size(),
                                  static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()))));
      }
      if (cache_done->load.needs_refresh && !catalog_syncing_) {
        start_refresh_catalog_locked();
      }
    }
    if (catalog_done && catalog_done->generation == catalog_generation_) {
      catalog_syncing_ = false;
      if (catalog_done->res.ok) {
        catalog_stations_ = std::move(catalog_done->res.stations);
        catalog_loaded_ = true;
        catalog_updated_ms_ = catalog_done->res.updated_ms;
        catalog_progress_.store(static_cast<std::int32_t>(
            std::min<std::size_t>(catalog_stations_.size(),
                                  static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()))));
        catalog_error_.clear();
      } else {
        if (catalog_done->res.error != "cancelled") {
          catalog_error_ = std::move(catalog_done->res.error);
        }
        if (!catalog_loaded_) {
          catalog_progress_.store(0);
        }
      }
    }
    if (facets_done && facets_done->generation == facets_generation_) {
      facets_loading_ = false;
      bool any_loaded = false;
      if (facets_done->res.countries_ok) {
        directory_countries_ = std::move(facets_done->res.countries);
        any_loaded = true;
      }
      if (facets_done->res.languages_ok) {
        directory_languages_ = std::move(facets_done->res.languages);
        any_loaded = true;
      }
      if (facets_done->res.tags_ok) {
        directory_tags_ = std::move(facets_done->res.tags);
        any_loaded = true;
      }
      facets_loaded_ = any_loaded;
    }
    if (dir_done && dir_done->generation == directory_generation_) {
      directory_loading_ = false;
      if (dir_done->result) {
        if (dir_done->append) {
          append_stations_unique(directory_results_, std::move(*dir_done->result));
        } else {
          directory_results_ = std::move(*dir_done->result);
        }
        directory_has_more_ = dir_done->has_more;
        directory_error_.clear();
      } else {
        directory_error_ = dir_done->result.error();
        if (!dir_done->append) {
          directory_has_more_ = false;
        }
      }
    }
    if (llm_done) {
      llm_check_in_flight_ = false;
      if (*llm_done) {
        const UniquenessDecision& d = **llm_done;
        last_action_note_ = std::format("AI verdict: {} ({:.0f}%, {}) — {}",
                                        d.is_unique ? "Unique" : "Non-unique",
                                        d.confidence * 100.0,
                                        d.source.empty() ? std::string("llm") : d.source,
                                        d.reason);
        show_toast(last_action_note_, 4500);
        apply_decision(d, now_ms);
      } else {
        last_action_note_ = "AI fallback: " + llm_done->error();
        show_toast("AI check fallback: " + llm_done->error(), 4500);
      }
    }
    if (aid_done) {
      const bool automatic = audio_id_was_automatic_;
      audio_id_was_automatic_ = false;
      audio_id_in_flight_ = false;
      last_audio_id_ = *aid_done;
      if (aid_done->matched) {
        const std::string label =
            aid_done->artist.empty() ? aid_done->title
                                     : (aid_done->artist + " - " + aid_done->title);
        audio_id_status_ = std::format("Recognized: {}", label);
        if (current_track_.raw_title.empty()) {
          current_track_.raw_title = label;
          current_track_.artist = aid_done->artist;
          current_track_.title = aid_done->title;
          current_track_.updated_epoch_ms = now_ms;
          if (current_station_) {
            if (!library_.history.empty() &&
                library_.history.back().station_id == current_station_->id &&
                (library_.history.back().track_title == current_station_->name ||
                 library_.history.back().track_title.empty())) {
              library_.history.back().track_title = label;
              library_.history.back().played_epoch_ms = now_ms;
            } else {
              remember_history_entry(current_station_->id, current_station_->name,
                                     label, acoustic_.novelty_score, false, now_ms);
            }
            (void)config::save_library(library_);
          }
        }
        show_toast("Identified: " + label, 4500);
      } else if (!aid_done->error.empty()) {
        audio_id_status_ = "Recognition error: " + aid_done->error;
        if (!automatic) show_toast("Audio ID error: " + aid_done->error, 4500);
      } else {
        audio_id_status_ = "No matching song found — waiting for next track";
        if (!automatic) show_toast("No matching song found");
      }
    }
  }

  void trigger_alarm_now_locked(const AlarmItem& alarm, std::int64_t now_ms) {
    alarm_snooze_until_ms_ = 0;
    alarm_ringing_ = true;
    active_alarm_label_ = alarm.label.empty() ? std::string("Radio Alarm") : alarm.label;
    active_alarm_station_id_ = alarm.station_id;
    active_alarm_triggered_ms_ = now_ms;
    active_alarm_fade_sec_ = std::clamp<std::int32_t>(alarm.fade_in_sec, 0, 300);
    active_alarm_snooze_min_ = std::clamp<std::int32_t>(alarm.snooze_minutes, 1, 60);
    active_alarm_chime_started_ = false;
    settings_.audio.muted = false;
    engine_.set_muted(false);
    const Station* st = find_station(alarm.station_id);
    if (st == nullptr && current_station_) st = &(*current_station_);
    if (st == nullptr && !library_.saved_stations.empty()) st = &library_.saved_stations.front();
    if (st != nullptr) {
      const Station copy = *st;
      start_station(copy, true, now_ms);
    } else {
      active_alarm_chime_started_ = true;
      engine_.play_alarm_chime(active_alarm_label_);
      playback_state_ = PlaybackState::playing;
      playback_detail_ = "Alarm: " + active_alarm_label_;
    }
    if (active_alarm_fade_sec_ > 0) {
      engine_.set_volume(static_cast<float>(settings_.audio.volume * 0.05));
    }
    show_toast("Alarm ringing: " + active_alarm_label_, 5000);
  }

  void dismiss_active_alarm_locked(bool stop_audio) {
    const bool was = alarm_ringing_ || alarm_snooze_until_ms_ > 0;
    alarm_ringing_ = false;
    active_alarm_label_.clear();
    alarm_snooze_until_ms_ = 0;
    active_alarm_chime_started_ = false;
    if (was) {
      apply_engine_volume();
      if (stop_audio) {
        engine_.stop();
        playback_state_ = PlaybackState::stopped;
        playback_detail_ = "Stopped";
      }
    }
  }

  void tick_alarms_and_schedules(std::int64_t now_ms) {
    if (alarm_snooze_until_ms_ > 0 && now_ms >= alarm_snooze_until_ms_) {
      AlarmItem snoozed;
      snoozed.label = active_alarm_label_.empty() ? "Snoozed Alarm" : active_alarm_label_;
      snoozed.station_id = active_alarm_station_id_;
      snoozed.fade_in_sec = active_alarm_fade_sec_;
      snoozed.snooze_minutes = active_alarm_snooze_min_;
      trigger_alarm_now_locked(snoozed, now_ms);
    }
    if (alarm_ringing_) {
      const std::int64_t elapsed = std::max<std::int64_t>(0, now_ms - active_alarm_triggered_ms_);
      if (active_alarm_fade_sec_ > 0) {
        const double factor = scheduler::alarm_fade_factor(elapsed, active_alarm_fade_sec_);
        engine_.set_volume(static_cast<float>(settings_.audio.volume * factor));
      }
      if (!active_alarm_chime_started_ && elapsed >= 10000 &&
          engine_.state() != PlaybackState::playing) {
        active_alarm_chime_started_ = true;
        engine_.play_alarm_chime(active_alarm_label_);
        playback_state_ = PlaybackState::playing;
        playback_detail_ = "Alarm chime (offline fallback)";
        show_toast("Stream offline — playing fallback alarm chime", 5000);
      }
    }
    if (now_ms - last_schedule_poll_ms_ < 2000) return;
    last_schedule_poll_ms_ = now_ms;
    if (library_.alarms.empty() && library_.scheduled_recordings.empty()) return;
    const auto clock = scheduler::current_local_clock();
    const auto ev = scheduler::evaluate_schedules(
        library_.alarms, library_.scheduled_recordings, clock);
    if (ev.state_modified) {
      (void)config::save_library(library_);
    }
    if (!ev.fired_alarms.empty()) {
      trigger_alarm_now_locked(ev.fired_alarms.front(), now_ms);
    }
    if (!ev.fired_recordings.empty()) {
      const auto& rec = ev.fired_recordings.front();
      const Station* st = find_station(rec.station_id);
      if (st == nullptr && current_station_) st = &(*current_station_);
      if (st == nullptr && !library_.saved_stations.empty()) st = &library_.saved_stations.front();
      if (st != nullptr) {
        const Station copy = *st;
        if (!current_station_ || current_station_->id != copy.id ||
            engine_.state() != PlaybackState::playing) {
          start_station(copy, true, now_ms);
        }
        const auto dir = recordings::recordings_dir();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::string fname = std::format("radio-{}.wav", now_ms);
        const std::string path = (dir / fname).string();
        if (engine_.start_recording(path, rec.duration_sec)) {
          recording_active_ = true;
          recording_limit_sec_ = rec.duration_sec;
          recording_last_elapsed_sec_ = 0;
          recording_path_ = path;
          recording_status_ = std::format("Recording {} (limit {})",
                                          fname, format_clock(rec.duration_sec));
          show_toast("Scheduled recording started: " + copy.name, 4500);
        }
      }
    }
  }

  void tick_sleep_timer(std::int64_t now_ms) {
    if (sleep_deadline_ms_ <= 0) return;
    const std::int64_t rem_ms = sleep_deadline_ms_ - now_ms;
    if (rem_ms <= 0) {
      sleep_deadline_ms_ = 0;
      sleep_remaining_sec_ = 0;
      engine_.stop();
      playback_state_ = PlaybackState::stopped;
      playback_detail_ = "Stopped by sleep timer";
      apply_engine_volume();
      show_toast("Sleep timer stopped playback");
      return;
    }
    const std::int32_t rem_sec = static_cast<std::int32_t>((rem_ms + 999) / 1000);
    if (rem_sec != sleep_remaining_sec_) {
      sleep_remaining_sec_ = rem_sec;
      if (settings_.audio.sleep_fade_out && rem_sec <= 30) {
        const double factor = static_cast<double>(rem_sec) / 30.0;
        const double base = settings_.audio.volume;
        engine_.set_volume(static_cast<float>(base * factor));
      }
    }
  }

  void tick_uniqueness_scheduler(std::int64_t now_ms) {
    if (settings_.uniqueness.mode == UniquenessMode::off) return;
    if (engine_.state() != PlaybackState::playing || !current_station_) return;
    const std::int64_t interval_ms =
        static_cast<std::int64_t>(
            std::max<std::int32_t>(5, settings_.uniqueness.check_interval_sec)) *
        1000LL;
    if (now_ms - last_check_ms_ < interval_ms) return;
    trigger_uniqueness_check(now_ms, false);
  }

  void trigger_uniqueness_check(std::int64_t now_ms, bool forced) {
    if (!current_station_) return;
    last_check_ms_ = now_ms;

    const auto& ucfg = settings_.uniqueness;
    const double nov = acoustic_.novelty_score;
    const bool is_silence = (acoustic_.heuristic_type == ContentType::silence);
    const bool silence_preserved = is_silence && !ucfg.silence_skip_enabled;
    const bool algo_unique =
        silence_preserved ||
        (nov >= ucfg.novelty_threshold &&
         !is_silence &&
         acoustic_.heuristic_type != ContentType::ad &&
         acoustic_.heuristic_type != ContentType::jingle &&
         acoustic_.heuristic_type != ContentType::repeat);

    UniquenessDecision algo_dec;
    algo_dec.is_unique = algo_unique;
    algo_dec.confidence = algo_unique ? (silence_preserved ? 0.9 : nov) : (1.0 - nov);
    algo_dec.content_type = acoustic_.heuristic_type;
    algo_dec.reason =
        algo_unique
            ? (silence_preserved
                   ? "Quiet pause preserved (silence auto-skip off)"
                   : "Acoustic novelty above threshold")
            : std::format("Low novelty ({:.0f}%) or {}", nov * 100.0,
                          to_string(acoustic_.heuristic_type));
    algo_dec.source = "algorithmic";
    algo_dec.decided_epoch_ms = now_ms;

    if (forced && llm_check_in_flight_) {
      show_toast("AI check already in progress...");
      return;
    }
    const bool want_llm =
        (ucfg.mode == UniquenessMode::llm) ||
        (ucfg.mode == UniquenessMode::hybrid && (forced || !algo_unique || nov < 0.80)) ||
        (forced && ucfg.mode != UniquenessMode::off);
    const bool llm_ready =
        ios_llm_configured() && llm_analyzer_.can_request(settings_.llm, now_ms);

    if (want_llm && !llm_check_in_flight_ && llm_ready) {
      last_action_note_ = "AI check in progress...";
      agent::EvaluationContext ctx;
      ctx.current_station = *current_station_;
      ctx.recent_tracks = recent_tracks_;
      ctx.acoustic = acoustic_;
      ctx.candidates = probe_results_;
      ctx.active_folder_name = folder_name(ucfg.active_folder_id);
      const LlmConfig cfg = settings_.llm;
      llm_check_in_flight_ = true;
      if (llm_worker_.joinable()) {
        llm_worker_.request_stop();
        llm_worker_.join();
      }
      llm_worker_ = std::jthread([this, cfg, ctx = std::move(ctx)](std::stop_token stop) {
        auto res = llm_analyzer_.evaluate(cfg, ctx, stop);
        std::scoped_lock lock(async_mu_);
        pending_llm_ = std::move(res);
      });
      return;
    }

    if (forced) {
      last_action_note_ = std::format("Check AI: {} ({:.0f}%) — {}{}",
                                      algo_unique ? "Unique" : "Non-unique",
                                      algo_dec.confidence * 100.0,
                                      algo_dec.reason,
                                      (!llm_ready && want_llm)
                                          ? " (LLM not configured or rate-limited)"
                                          : "");
      show_toast(last_action_note_, 4500);
    }
    apply_decision(algo_dec, now_ms);
  }

  void apply_decision(const UniquenessDecision& dec, std::int64_t now_ms) {
    last_decision_ = dec;
    recent_decisions_.push_back(dec);
    if (recent_decisions_.size() > 12) {
      recent_decisions_.erase(recent_decisions_.begin());
    }
    if (current_station_) {
      const auto sw = policy_.evaluate(settings_.uniqueness,
                                       current_station_->id,
                                       current_track_.raw_title,
                                       dec,
                                       probe_results_,
                                       now_ms);
      if (sw.should_switch && sw.target_station_id) {
        if (const auto* next = find_station(*sw.target_station_id)) {
          const std::string from_id = current_station_->id;
          policy_.record_switch(from_id, next->id, now_ms);
          show_toast("Auto-switched to " + next->name + " (" + sw.reason + ")");
          start_station(*next, false, now_ms);
        }
      }
    }
  }

  void switch_to_best_unique(std::int64_t now_ms) {
    const auto candidates = probe_results_;
    const std::string cur_id = current_station_ ? current_station_->id : std::string{};
    const ProbeResult* best = nullptr;
    for (const auto& c : candidates) {
      if (!c.reachable || c.station_id == cur_id) continue;
      if (best == nullptr || c.novelty_score > best->novelty_score) best = &c;
    }
    if (best != nullptr) {
      if (const auto* st = find_station(best->station_id)) {
        if (!cur_id.empty()) policy_.record_switch(cur_id, st->id, now_ms);
        start_station(*st, true, now_ms);
        show_toast("Switched to " + st->name);
        return;
      }
    }
    const auto folder_list = stations_in_folder(settings_.uniqueness.active_folder_id);
    if (folder_list.size() > 1) {
      for (std::size_t i = 0; i < folder_list.size(); ++i) {
        if (folder_list[i].id == cur_id) {
          const Station& next = folder_list[(i + 1) % folder_list.size()];
          start_station(next, true, now_ms);
          show_toast("Switched to " + next.name);
          return;
        }
      }
      start_station(folder_list.front(), true, now_ms);
      show_toast("Switched to " + folder_list.front().name);
    } else {
      show_toast("Add more stations to your active folder to switch");
    }
  }

  void tick_toast(std::int64_t now_ms) {
    if (toast_expires_ms_ > 0 && now_ms >= toast_expires_ms_) {
      toast_expires_ms_ = 0;
      toast_message_.clear();
    }
  }

  void start_catalog_cache_load_locked() {
    const std::uint64_t gen = ++catalog_cache_generation_;
    if (catalog_worker_.joinable()) {
      catalog_worker_.request_stop();
      catalog_worker_.join();
    }
    catalog_worker_ = std::jthread([this, gen](std::stop_token stop) {
      (void)stop;
      const std::filesystem::path path = directory::default_catalog_cache_path();
      CatalogCacheLoad load;
      const bool stale = directory::catalog_cache_is_stale(path, 24);
      if (auto cached = directory::load_cached_catalog(path)) {
        load.stations = std::move(*cached);
        load.updated_ms = file_mtime_epoch_ms(path);
      }
      load.needs_refresh = stale || load.stations.empty();
      CatalogCachePending pending;
      pending.generation = gen;
      pending.load = std::move(load);
      std::scoped_lock dlock(async_mu_);
      pending_catalog_cache_ = std::move(pending);
    });
  }

  void start_refresh_catalog_locked() {
    if (!initialized_ || catalog_syncing_) {
      return;
    }
    catalog_syncing_ = true;
    catalog_progress_.store(0);
    catalog_error_.clear();
    const std::uint64_t gen = ++catalog_generation_;
    const std::string mirror = settings_.directory_mirror;
    if (catalog_worker_.joinable()) {
      catalog_worker_.request_stop();
      catalog_worker_.join();
    }
    catalog_worker_ = std::jthread([this, gen, mirror](std::stop_token stop) {
      auto all = directory::fetch_all_stations(
          mirror, stop, &catalog_progress_callback, &catalog_progress_);
      CatalogWorkerResult res;
      if (all && !all->empty()) {
        const auto saved = directory::save_cached_catalog(
            *all, directory::default_catalog_cache_path());
        res.ok = true;
        res.stations = std::move(*all);
        res.updated_ms = saved ? *saved : now_epoch_ms();
      } else if (all) {
        res.ok = false;
        res.error = "catalog refresh returned no stations";
      } else {
        res.ok = false;
        res.error = all.error();
      }
      CatalogPending pending;
      pending.generation = gen;
      pending.res = std::move(res);
      std::scoped_lock dlock(async_mu_);
      pending_catalog_ = std::move(pending);
    });
  }

  void start_load_facets_locked() {
    if (!initialized_ || facets_loaded_ || facets_loading_) {
      return;
    }
    facets_loading_ = true;
    const std::uint64_t gen = ++facets_generation_;
    const std::string mirror = settings_.directory_mirror;
    if (facets_worker_.joinable()) {
      facets_worker_.request_stop();
      facets_worker_.join();
    }
    facets_worker_ = std::jthread([this, gen, mirror](std::stop_token stop) {
      FacetsResult res;
      auto countries = directory::fetch_countries(mirror, stop);
      if (countries && !stop.stop_requested()) {
        res.countries = std::move(*countries);
        sort_facets_desc(res.countries);
        res.countries_ok = true;
      }
      auto languages = directory::fetch_languages(mirror, stop);
      if (languages && !stop.stop_requested()) {
        res.languages = std::move(*languages);
        sort_facets_desc(res.languages);
        res.languages_ok = true;
      }
      auto tags = directory::fetch_tags(mirror, stop);
      if (tags && !stop.stop_requested()) {
        res.tags = std::move(*tags);
        sort_facets_desc(res.tags);
        res.tags_ok = true;
      }
      res.ok = res.countries_ok || res.languages_ok || res.tags_ok;
      FacetsPending pending;
      pending.generation = gen;
      pending.res = std::move(res);
      std::scoped_lock dlock(async_mu_);
      pending_facets_ = std::move(pending);
    });
  }

  std::mutex mu_;
  bool initialized_ = false;
  std::string app_version_;

  AppSettings settings_{};
  LibraryState library_{};
  std::string selected_folder_id_;

  audio::RadioEngine engine_;
  std::vector<IosPcmTapChunk> pcm_queue_;
  dsp::AcousticAnalyzer analyzer_;
  std::optional<dsp::AnalysisWindow> latest_window_;
  fingerprint::FingerprintVault vault_;
  agent::LlmAnalyzer llm_analyzer_;
  probe::BackgroundProber prober_;
  autoswitch::AutoSwitchPolicy policy_;

  std::mutex dsp_mu_;
  std::mutex event_mu_;
  std::optional<PlaybackState> pending_state_;
  std::string pending_detail_;
  std::optional<TrackMeta> pending_meta_;

  std::mutex async_mu_;
  std::jthread directory_worker_;
  std::jthread catalog_worker_;
  std::jthread facets_worker_;
  std::jthread llm_worker_;
  std::jthread audio_id_worker_;
  std::optional<DirectoryFetchOutcome> pending_directory_;
  std::optional<CatalogCachePending> pending_catalog_cache_;
  std::optional<CatalogPending> pending_catalog_;
  std::optional<FacetsPending> pending_facets_;
  std::optional<std::expected<UniquenessDecision, std::string>> pending_llm_;
  std::optional<AudioIdResult> pending_audio_id_;

  std::optional<Station> current_station_;
  TrackMeta current_track_{};
  PlaybackState playback_state_ = PlaybackState::stopped;
  std::string playback_detail_ = "Idle";
  AudioCodec active_codec_ = AudioCodec::unknown;
  AcousticFeatures acoustic_{};
  bool track_pinned_ = false;
  bool current_track_marked_heard_ = false;

  UniquenessDecision last_decision_{};
  std::vector<UniquenessDecision> recent_decisions_;
  std::vector<TrackMeta> recent_tracks_;
  std::vector<ProbeResult> probe_results_;
  std::string last_track_announced_;
  std::vector<std::string> pending_announcements_;

  bool directory_loading_ = false;
  std::string directory_error_;
  std::vector<Station> directory_results_;
  std::uint64_t directory_generation_ = 0;

  std::string explore_query_;
  std::string explore_tag_;
  std::string explore_country_;
  std::string explore_country_code_;
  std::string explore_language_;
  std::string explore_codec_;
  std::int32_t explore_bitrate_min_ = 0;
  std::int32_t explore_votes_min_ = 0;
  bool explore_https_only_ = false;
  std::string explore_order_ = "votes";
  bool directory_has_more_ = false;
  std::int32_t directory_offset_ = 0;

  std::vector<Station> catalog_stations_;
  bool catalog_loaded_ = false;
  bool catalog_syncing_ = false;
  std::atomic<std::int32_t> catalog_progress_{0};
  std::string catalog_error_;
  std::int64_t catalog_updated_ms_ = 0;
  std::uint64_t catalog_cache_generation_ = 0;
  std::uint64_t catalog_generation_ = 0;

  std::vector<DirectoryCountry> directory_countries_;
  std::vector<DirectoryFacet> directory_languages_;
  std::vector<DirectoryFacet> directory_tags_;
  bool facets_loaded_ = false;
  bool facets_loading_ = false;
  std::uint64_t facets_generation_ = 0;

  bool audio_id_in_flight_ = false;
  bool audio_id_was_automatic_ = false;
  std::string audio_id_status_;
  std::string last_action_note_;
  std::string last_auto_id_key_;
  std::int64_t last_auto_id_attempt_ms_ = 0;
  std::optional<AudioIdResult> last_audio_id_;

  bool llm_check_in_flight_ = false;
  std::mutex translation_mu_;
  std::jthread metadata_translation_worker_;
  std::jthread stream_translation_worker_;
  std::atomic<bool> metadata_worker_running_{false};
  std::atomic<bool> stream_worker_running_{false};
  std::optional<IosMetadataTranslationResult> pending_metadata_translation_;
  std::optional<IosStreamTranslationResult> pending_stream_translation_;
  std::map<std::string, std::string> metadata_translation_cache_;
  std::string translated_station_name_;
  std::string translated_track_title_;
  std::string metadata_translation_status_;
  std::string stream_transcript_;
  std::string stream_translation_;
  std::string translation_status_;
  bool translation_in_flight_ = false;
  bool recording_active_ = false;
  std::int32_t recording_limit_sec_ = 300;
  std::int32_t recording_last_elapsed_sec_ = -1;
  std::string recording_status_;
  std::string recording_path_;
  std::string playing_recording_path_;
  double recording_playback_speed_ = 1.0;
  std::vector<RecordingInfo> recordings_;
  bool alarm_ringing_ = false;
  std::string active_alarm_label_;
  std::string active_alarm_station_id_;
  std::int64_t active_alarm_triggered_ms_ = 0;
  std::int32_t active_alarm_fade_sec_ = 20;
  std::int32_t active_alarm_snooze_min_ = 5;
  std::int64_t alarm_snooze_until_ms_ = 0;
  bool active_alarm_chime_started_ = false;
  std::int64_t last_schedule_poll_ms_ = 0;
  std::string last_metadata_translation_key_;
  std::int64_t last_stream_capture_ms_ = 0;
  std::uint64_t metadata_translation_generation_ = 0;
  std::uint64_t stream_translation_generation_ = 0;
  std::string pending_metadata_key_;
  std::int64_t last_tts_station_ms_ = 0;
  std::int64_t last_tts_track_ms_ = 0;
  std::uint64_t shuffle_counter_ = 1;
  std::int64_t last_check_ms_ = 0;
  std::int64_t sleep_deadline_ms_ = 0;
  std::int32_t sleep_remaining_sec_ = 0;
  std::int64_t toast_expires_ms_ = 0;
  std::int64_t settings_save_due_ms_ = 0;
  std::string toast_message_;
};

IosBridge& bridge() {
  static IosBridge instance;
  return instance;
}

}  // namespace

extern "C" {

void pradio_ios_init(const char* docs_dir, const char* cache_dir) {
  bridge().init(docs_dir, cache_dir);
}

void pradio_ios_shutdown(void) {
  bridge().shutdown();
}

void pradio_ios_tick(void) {
  bridge().tick();
}

void pradio_ios_on_backgrounded(void) {
  bridge().on_backgrounded();
}

size_t pradio_ios_pull_pcm(float* interleaved_48k_stereo, size_t max_floats) {
  return bridge().pull_pcm(interleaved_48k_stereo, max_floats);
}

char* pradio_ios_copy_state_json(void) {
  return dup_c_string(bridge().copy_state_json());
}

void pradio_ios_free_string(char* s) {
  std::free(s);
}

char* pradio_ios_take_announcement(void) {
  return bridge().take_announcement();
}

void pradio_ios_play_station_id(const char* station_id) {
  bridge().play_station_id(station_id);
}

void pradio_ios_play_stream(const char* name, const char* url, const char* country) {
  bridge().play_stream(name, url, country);
}

void pradio_ios_play(void) {
  bridge().play();
}

void pradio_ios_toggle_play_stop(void) {
  bridge().toggle_play_stop();
}

void pradio_ios_stop(void) {
  bridge().stop();
}

void pradio_ios_set_volume(double volume) {
  bridge().set_volume(volume);
}

void pradio_ios_toggle_mute(void) {
  bridge().toggle_mute();
}

void pradio_ios_set_ducking(int active) {
  bridge().set_ducking(active != 0);
}

void pradio_ios_next_station(void) {
  bridge().switch_station_relative(1);
}

void pradio_ios_previous_station(void) {
  bridge().switch_station_relative(-1);
}

void pradio_ios_shuffle_station(void) {
  bridge().shuffle_station();
}

void pradio_ios_toggle_recording(void) {
  bridge().toggle_recording();
}

void pradio_ios_next_unique(void) {
  bridge().next_unique();
}

void pradio_ios_mark_heard(void) {
  bridge().mark_heard();
}

void pradio_ios_toggle_pin(void) {
  bridge().toggle_pin();
}

void pradio_ios_announce_now(void) {
  bridge().announce_now();
}

void pradio_ios_identify_track(void) {
  bridge().identify_track();
}

void pradio_ios_replay_history_entry(long long played_epoch_ms) {
  bridge().replay_history_entry(static_cast<std::int64_t>(played_epoch_ms));
}

void pradio_ios_clear_track_history(void) {
  bridge().clear_track_history();
}

void pradio_ios_check_uniqueness_now(void) {
  bridge().check_uniqueness_now();
}

void pradio_ios_set_sleep_timer_minutes(int minutes) {
  bridge().set_sleep_timer_minutes(minutes);
}

void pradio_ios_select_folder(const char* folder_id) {
  bridge().select_folder(folder_id);
}

void pradio_ios_set_active_switch_folder(const char* folder_id) {
  bridge().set_active_switch_folder(folder_id);
}

void pradio_ios_create_folder(const char* name) {
  bridge().create_folder(name);
}

void pradio_ios_add_custom_station(const char* name, const char* url, const char* folder_id) {
  bridge().add_custom_station(name, url, folder_id);
}

void pradio_ios_save_directory_station(int result_index, const char* folder_id) {
  bridge().save_directory_station(result_index, folder_id);
}

void pradio_ios_remove_station_from_folder(const char* station_id, const char* folder_id) {
  bridge().remove_station_from_folder(station_id, folder_id);
}

void pradio_ios_search_directory(const char* query, const char* tag, const char* country) {
  bridge().search_directory(query, tag, country);
}

void pradio_ios_fetch_top_directory(int by_votes) {
  bridge().fetch_top_directory(by_votes);
}

void pradio_ios_search_directory_ex(const char* query, const char* tag, const char* country,
                                    const char* country_code, const char* language, int offset,
                                    int limit, int append) {
  bridge().search_directory_ex(query, tag, country, country_code, language, offset, limit,
                               append);
}

void pradio_ios_search_directory_v2(const char* query, const char* tag, const char* country,
                                    const char* country_code, const char* language,
                                    const char* codec, int bitrate_min, int votes_min, int https_only,
                                    const char* order, int offset, int limit, int append) {
  bridge().search_directory_v2(query, tag, country, country_code, language, codec,
                               bitrate_min, votes_min, https_only, order, offset, limit, append);
}

void pradio_ios_refresh_catalog(void) {
  bridge().refresh_catalog();
}

void pradio_ios_load_directory_facets(void) {
  bridge().load_directory_facets();
}

void pradio_ios_update_settings_json(const char* settings_json) {
  bridge().update_settings_json(settings_json);
}

void pradio_ios_reset_settings(void) {
  bridge().reset_settings();
}

void pradio_ios_clear_vault(void) {
  bridge().clear_vault();
}

void pradio_ios_rename_folder(const char* folder_id, const char* new_name) {
  bridge().rename_folder(folder_id, new_name);
}

void pradio_ios_delete_folder(const char* folder_id) {
  bridge().delete_folder(folder_id);
}

void pradio_ios_edit_station(const char* station_id, const char* name, const char* stream_url) {
  bridge().edit_station(station_id, name, stream_url);
}

void pradio_ios_move_station_in_folder(const char* folder_id, const char* station_id, int delta) {
  bridge().move_station_in_folder(folder_id, station_id, delta);
}

void pradio_ios_add_alarm(const char* label, const char* station_id, int hour, int minute,
                          unsigned int weekdays_mask, int fade_in_sec, int snooze_minutes) {
  bridge().add_alarm(label, station_id, hour, minute, weekdays_mask, fade_in_sec, snooze_minutes);
}

void pradio_ios_toggle_alarm(const char* alarm_id, int enabled) {
  bridge().toggle_alarm(alarm_id, enabled != 0);
}

void pradio_ios_delete_alarm(const char* alarm_id) {
  bridge().delete_alarm(alarm_id);
}

void pradio_ios_snooze_alarm(void) {
  bridge().snooze_alarm();
}

void pradio_ios_dismiss_alarm(void) {
  bridge().dismiss_alarm();
}

void pradio_ios_add_scheduled_recording(const char* label, const char* station_id, int hour,
                                        int minute, int duration_sec, unsigned int weekdays_mask) {
  bridge().add_scheduled_recording(label, station_id, hour, minute, duration_sec, weekdays_mask);
}

void pradio_ios_toggle_scheduled_recording(const char* id, int enabled) {
  bridge().toggle_scheduled_recording(id, enabled != 0);
}

void pradio_ios_delete_scheduled_recording(const char* id) {
  bridge().delete_scheduled_recording(id);
}

void pradio_ios_refresh_recordings(void) {
  bridge().refresh_recordings();
}

void pradio_ios_play_recording(const char* path, double speed) {
  bridge().play_recording(path, speed);
}

void pradio_ios_set_playback_speed(double speed) {
  bridge().set_playback_speed(speed);
}

void pradio_ios_delete_recording(const char* path) {
  bridge().delete_recording(path);
}

char* pradio_ios_export_backup_json(void) {
  return dup_c_string(bridge().export_backup_json());
}

int pradio_ios_import_backup_json(const char* backup_json) {
  return bridge().import_backup_json(backup_json);
}

void pradio_ios_play_recent_station(const char* station_id) {
  bridge().play_recent_station(station_id);
}

void pradio_ios_clear_recent_stations(void) {
  bridge().clear_recent_stations();
}

}  // extern "C"
