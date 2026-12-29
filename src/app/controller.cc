// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.app.controller;

import std;
import skiff.platform.dialogs;
import pradio.core;
import pradio.json;
import pradio.config;
import pradio.scheduler;
import pradio.recordings;
import pradio.theme;
import pradio.theme.palette;
import pradio.playlist;
import pradio.directory;
import pradio.dsp;
import pradio.fingerprint;
import pradio.agent;
import pradio.audio_id;
import pradio.local_llm;
import pradio.translate;
import pradio.probe;
import pradio.autoswitch;
import pradio.audio.decoder;
import pradio.audio.engine;
import pradio.tts;
import pradio.version;
import pradio.platform.system_audio;
import pradio.app.requests;
import pradio.ui;

export namespace pradio::app {

class Controller {
public:
  Controller()
      : window_(&requests_) {
    state_.settings = config::load_settings();
    state_.library = config::load_library();
    state_.app_version = version_string();
    state_.embedded_llama_compiled = local_llm::is_compiled_in();
    state_.system_volume_supported = platform::has_system_volume_control();
    if (state_.system_volume_supported) {
      state_.system_volume = platform::get_system_media_volume();
      last_hw_volume_ = state_.system_volume;
    }
    refresh_theme();

    if (!state_.library.folders.empty()) {
      state_.selected_folder_id = state_.library.folders.front().id;
      bool found_active = false;
      for (const auto& f : state_.library.folders) {
        if (f.id == state_.settings.uniqueness.active_folder_id) {
          found_active = true;
          break;
        }
      }
      if (!found_active) {
        state_.settings.uniqueness.active_folder_id = state_.library.folders.front().id;
      }
    }

    vault_.set_max_blocks(static_cast<std::size_t>(
        std::max<std::int32_t>(100, state_.settings.uniqueness.max_fingerprint_blocks)));
    if (state_.settings.uniqueness.persist_fingerprints) {
      (void)vault_.load_binary(vault_path());
    }
    state_.vault_blocks = vault_.block_count();
    state_.vault_landmarks = vault_.landmark_count();
    state_.history = state_.library.history;
    state_.audio_id_status =
        state_.settings.audio_id.provider == AudioIdProviderKind::off
            ? "Audio ID is off (configure in Settings > Audio ID)"
            : std::format("Audio ID ready ({})", to_string(state_.settings.audio_id.provider));

    announcer_.configure(state_.settings.tts);
    announcer_.set_remote_audio_callback(
        [this](const std::vector<std::uint8_t>& mp3_bytes, double volume, double /*estimated_sec*/) {
          decode_and_play_remote_tts(mp3_bytes, volume);
        });

    engine_.set_callbacks(&Controller::on_pcm_tap,
                          &Controller::on_meta_update,
                          &Controller::on_state_update,
                          this);
    engine_.set_buffer_ms(state_.settings.audio.buffer_ms);
    engine_.set_auto_reconnect(state_.settings.audio.auto_reconnect);
    apply_engine_volume();
    engine_.set_muted(state_.settings.audio.muted);
    platform::set_keep_screen_on(state_.settings.audio.keep_screen_on);

    if (!state_.settings.last_station_id.empty()) {
      if (const auto* st = find_station(state_.settings.last_station_id)) {
        state_.current_station = *st;
      }
    } else if (!state_.library.saved_stations.empty()) {
      state_.current_station = state_.library.saved_stations.front();
    }
    apply_engine_fx();
    refresh_recordings_list();
  }

  ~Controller() { shutdown(); }

  void set_dialogs(skiff::platform::dialogs::dialogs* dialogs) { dialogs_ = dialogs; }

  [[nodiscard]] ui::WindowScene& window() noexcept { return window_.scene(); }
  [[nodiscard]] int interface_scale() const noexcept { return state_.settings.appearance.ui_scale_percent; }

  [[nodiscard]] double next_wake_ms() const noexcept {
    if (dirty_) {
      return 16.0;
    }
    const bool playing = (state_.playback_state == PlaybackState::playing);
    const bool active_viz = state_.settings.appearance.show_visualizer &&
                            playing &&
                            state_.active_tab == NavTab::now_playing;
    if (active_viz) {
      return 95.0;
    }
    if (state_.directory_loading || state_.llm_check_in_flight || state_.audio_id_in_flight ||
        catalog_boot_in_flight_ || state_.catalog_syncing || facets_in_flight_ ||
        state_.playback_state == PlaybackState::connecting ||
        state_.playback_state == PlaybackState::buffering ||
        state_.tts_speaking ||
        state_.recording_active ||
        state_.alarm_ringing ||
        alarm_snooze_until_ms_ > 0 ||
        state_.translation_in_flight ||
        state_.settings.translation.enabled ||
        metadata_worker_running_.load(std::memory_order_relaxed) ||
        stream_worker_running_.load(std::memory_order_relaxed) ||
        toast_expires_ms_ > 0 ||
        settings_save_due_ms_ > 0) {
      return 250.0;
    }
    if (state_.system_volume_supported &&
        state_.settings.audio.volume_mode == VolumeControlMode::system &&
        state_.active_tab == NavTab::now_playing) {
      return 80.0;
    }
    if (sleep_deadline_ms_ > 0 || playing) {
      return 1000.0;
    }
    if (has_enabled_schedules()) {
      return 5000.0;
    }
    return std::numeric_limits<double>::infinity();
  }

  void set_keyboard_open(bool open) {
    if (state_.keyboard_open != open) {
      state_.keyboard_open = open;
      dirty_ = true;
    }
  }

  [[nodiscard]] bool consume_clear_focus_request() noexcept {
    return std::exchange(clear_focus_requested_, false);
  }

  void resized(float width, float height) {
    if (std::fabs(state_.viewport_width - width) > 1.0f ||
        std::fabs(state_.viewport_height - height) > 1.0f) {
      state_.viewport_width = width;
      state_.viewport_height = height;
      dirty_ = true;
    }
  }

  void import_files(std::vector<std::string> paths) {
    const FileDialogPurpose purpose =
        std::exchange(file_dialog_purpose_, FileDialogPurpose::playlist);
    if (paths.empty()) return;

    if (purpose == FileDialogPurpose::backup_import) {
      const auto raw = config::read_file_text(std::filesystem::path(paths.front()));
      if (!raw) {
        show_toast("Backup import failed: could not read file", 4500);
        return;
      }
      auto parsed = json::parse_backup(*raw);
      if (!parsed) {
        show_toast("Backup import failed: " + parsed.error(), 5000);
        return;
      }
      apply_restored_backup(*parsed);
      return;
    }

    if (purpose == FileDialogPurpose::gguf_model) {
      state_.settings.llm.local_model_path = paths.front();
      state_.settings.llm.local_ai_profile = LocalAiProfile::embedded_llama;
      ++state_.settings_reset_epoch;
      (void)config::save_settings(state_.settings);
      show_toast("Selected GGUF model: " +
                 std::filesystem::path(paths.front()).filename().string());
      return;
    }

    for (const auto& p : paths) {
      const auto text = config::read_file_text(std::filesystem::path(p));
      if (!text) continue;
      std::vector<playlist::PlaylistEntry> entries;
      const std::string lower_path = to_lower_ascii(p);
      if (lower_path.ends_with(".pls")) {
        entries = playlist::parse_pls(*text);
      } else {
        entries = playlist::parse_m3u(*text);
      }
      int added = 0;
      for (const auto& e : entries) {
        if (e.url.empty()) continue;
        Station st;
        st.id = make_station_id(e.url);
        st.name = e.title.empty() ? e.url : e.title;
        st.stream_url = e.url;
        st.favicon_url = e.logo_url;
        st.is_custom = true;
        add_station_to_folder(st, state_.selected_folder_id);
        ++added;
      }
      if (added > 0) {
        (void)config::save_library(state_.library);
        show_toast(std::format("Imported {} station(s)", added));
      }
    }
  }

  void export_to_path(std::string path) {
    const SaveDialogPurpose purpose =
        std::exchange(save_dialog_purpose_, SaveDialogPurpose::playlist_m3u);
    if (purpose == SaveDialogPurpose::backup_json) {
      const std::string payload = json::serialize_backup(state_.settings, state_.library);
      if (const auto res = config::write_file_atomic(std::filesystem::path(path), payload); res) {
        show_toast("Exported full backup to " +
                   std::filesystem::path(path).filename().string(), 4500);
      } else {
        show_toast("Backup export failed: " + res.error(), 4500);
      }
      return;
    }
    std::vector<Station> list = stations_in_folder(state_.selected_folder_id);
    const std::string m3u = playlist::export_m3u(list, folder_name(state_.selected_folder_id));
    if (const auto res = config::write_file_atomic(std::filesystem::path(path), m3u); res) {
      show_toast(std::format("Exported {} station(s) to M3U", list.size()));
    } else {
      show_toast("Export failed: " + res.error());
    }
  }

  void on_backgrounded() {
    // Pause background station probing to conserve battery/data while keeping
    // the active radio stream alive when background_playback is enabled.
    prober_.stop();
    if (!state_.settings.audio.background_playback &&
        state_.playback_state != PlaybackState::stopped) {
      engine_.stop();
      state_.playback_state = PlaybackState::stopped;
      state_.playback_detail = "Paused in background";
      sync_background_service(false);
    } else if (state_.playback_state == PlaybackState::playing ||
               state_.playback_state == PlaybackState::buffering ||
               state_.playback_state == PlaybackState::connecting) {
      sync_background_service(true);
    }
    (void)config::save_settings(state_.settings);
    finalize_last_history(now_epoch_ms());
    (void)config::save_library(state_.library);
    if (state_.settings.uniqueness.persist_fingerprints) {
      (void)vault_.save_binary(vault_path());
    }
  }

  void shutdown() {
    finalize_last_history(now_epoch_ms());
    prober_.stop();
    directory_worker_.request_stop();
    llm_worker_.request_stop();
    audio_id_worker_.request_stop();
    catalog_boot_worker_.request_stop();
    catalog_worker_.request_stop();
    facets_worker_.request_stop();
    if (metadata_translation_worker_.joinable()) {
      metadata_translation_worker_.request_stop();
    }
    if (stream_translation_worker_.joinable()) {
      stream_translation_worker_.request_stop();
    }
    if (directory_worker_.joinable()) directory_worker_.join();
    if (llm_worker_.joinable()) llm_worker_.join();
    if (audio_id_worker_.joinable()) audio_id_worker_.join();
    if (catalog_boot_worker_.joinable()) catalog_boot_worker_.join();
    if (catalog_worker_.joinable()) catalog_worker_.join();
    if (facets_worker_.joinable()) facets_worker_.join();
    if (metadata_translation_worker_.joinable()) metadata_translation_worker_.join();
    if (stream_translation_worker_.joinable()) stream_translation_worker_.join();
    engine_.stop_recording();
    engine_.stop();
    engine_.shutdown();
    announcer_.stop();
    sync_background_service(false);
    platform::set_keep_screen_on(false);
    (void)config::save_settings(state_.settings);
    (void)config::save_library(state_.library);
    if (state_.settings.uniqueness.persist_fingerprints) {
      (void)vault_.save_binary(vault_path());
    }
  }

  void tick() {
    const std::int64_t now_ms = now_epoch_ms();
    if (!catalog_booted_) {
      start_catalog_boot();
    }
    poll_media_commands(now_ms);
    drain_requests(now_ms);
    poll_audio_and_dsp(now_ms);
    maybe_auto_identify(now_ms);
    tick_recording(now_ms);
    tick_translation(now_ms);
    poll_async_workers(now_ms);
    if (state_.catalog_syncing) {
      const std::int32_t current_progress =
          catalog_progress_atomic_.load(std::memory_order_relaxed);
      if (current_progress != state_.catalog_progress) {
        state_.catalog_progress = current_progress;
        dirty_ = true;
      }
    }
    tick_sleep_timer(now_ms);
    tick_alarms_and_schedules(now_ms);
    tick_tts_ducking(now_ms);
    tick_uniqueness_scheduler(now_ms);
    tick_toast_and_system_volume(now_ms);

    if (settings_save_due_ms_ > 0 && now_ms >= settings_save_due_ms_) {
      settings_save_due_ms_ = 0;
      (void)config::save_settings(state_.settings);
    }

    const auto [lvl_l, lvl_r] = engine_.audio_levels();
    state_.audio_level_l = lvl_l;
    state_.audio_level_r = lvl_r;
    state_.agc_gain_db = engine_.current_agc_gain_db();

    const bool active_viz = state_.settings.appearance.show_visualizer &&
                            state_.playback_state == PlaybackState::playing &&
                            state_.active_tab == NavTab::now_playing;
    if (dirty_) {
      state_.probe_results = prober_.latest_results();
      window_.sync(state_);
      last_ui_sync_ms_ = now_ms;
      dirty_ = false;
    } else if (active_viz && (now_ms - last_ui_sync_ms_) >= 90) {
      window_.update_visualizer(state_.acoustic.spectrum_bars,
                                state_.audio_level_l,
                                state_.audio_level_r,
                                state_.paints,
                                true);
      last_ui_sync_ms_ = now_ms;
    }
  }

private:
  enum class FileDialogPurpose { playlist, gguf_model, backup_import };
  enum class SaveDialogPurpose { playlist_m3u, backup_json };

  struct PcmTapChunk {
    std::vector<float> samples;
    std::int32_t sample_rate = 48000;
    std::int32_t channels = 2;
  };

  struct CatalogCacheResult {
    std::optional<std::vector<Station>> loaded;
    bool cache_stale = true;
  };

  struct DirectoryFacetsPayload {
    std::vector<DirectoryCountry> countries;
    std::vector<DirectoryFacet> languages;
    std::vector<DirectoryFacet> tags;
    std::string error;
  };

  [[nodiscard]] static std::filesystem::path vault_path() {
    return config::app_data_dir() / "fingerprints.bin";
  }

  void refresh_theme() {
    state_.scheme = theme::scheme_from_appearance(state_.settings.appearance);
    state_.paints = theme::make_paints(state_.settings.appearance);
  }

  [[nodiscard]] double effective_volume_value() const noexcept {
    if (state_.system_volume_supported &&
        state_.settings.audio.volume_mode == VolumeControlMode::system) {
      return std::clamp(state_.system_volume, 0.0, 1.0);
    }
    return std::clamp(state_.settings.audio.volume, 0.0, 1.0);
  }

  [[nodiscard]] double compute_engine_gain() const noexcept {
    const bool use_system =
        state_.system_volume_supported &&
        state_.settings.audio.volume_mode == VolumeControlMode::system;
    if (!use_system) {
      return std::clamp(state_.settings.audio.volume, 0.0, 1.0);
    }
    const double v = std::clamp(state_.system_volume, 0.0, 1.0);
    if (v <= 0.001) {
      return 0.0;
    }
    const double hw = platform::get_system_media_volume();
    if (hw > 0.001) {
      return std::clamp(v / hw, 0.0, 1.0);
    }
    return v;
  }

  [[nodiscard]] std::string build_volume_sleep_summary() const {
    const bool use_sys =
        (state_.system_volume_supported &&
         state_.settings.audio.volume_mode == VolumeControlMode::system);
    const int pct = static_cast<int>(std::lround(effective_volume_value() * 100.0));
    const std::string sleep_txt =
        state_.sleep_remaining_sec > 0
            ? std::format("{}m {}s", state_.sleep_remaining_sec / 60, state_.sleep_remaining_sec % 60)
            : std::string("Off");
    return std::format("Volume: {}% ({})  |  Sleep Timer: {}", pct, use_sys ? "System" : "App", sleep_txt);
  }

  void apply_engine_volume() {
    engine_.set_volume(static_cast<float>(compute_engine_gain()));
  }

  [[nodiscard]] double current_station_gain_db() const noexcept {
    if (!state_.current_station) return 0.0;
    const auto it = state_.settings.audio.fx.station_gain_db.find(state_.current_station->id);
    return it != state_.settings.audio.fx.station_gain_db.end() ? it->second : 0.0;
  }

  void apply_engine_fx() {
    engine_.set_audio_fx(state_.settings.audio.fx, current_station_gain_db());
  }

  void apply_volume_set(double vol, std::int64_t now_ms) {
    const double clamped = std::clamp(vol, 0.0, 1.0);
    state_.settings.audio.volume = clamped;
    state_.settings.audio.muted = false;
    engine_.set_muted(false);
    last_volume_request_ms_ = now_ms;
    if (state_.system_volume_supported &&
        state_.settings.audio.volume_mode == VolumeControlMode::system) {
      // Keep clamped as the smooth software target; coarse Android hardware
      // steps are bridged by the engine trim gain (clamped / hw).
      state_.system_volume = clamped;
      platform::set_system_media_volume(clamped);
      last_hw_volume_ = platform::get_system_media_volume();
      apply_engine_volume();
    } else {
      engine_.set_volume(static_cast<float>(clamped));
    }
    settings_save_due_ms_ = now_ms + 400;
    if (state_.active_tab == NavTab::now_playing && !window_.is_volume_dragging()) {
      window_.update_volume(effective_volume_value(),
                            state_.paints,
                            build_volume_sleep_summary());
    } else {
      dirty_ = true;
    }
  }

  void sync_background_service(bool active) {
    const bool enable = active && state_.settings.audio.background_playback;
    const std::string station =
        state_.current_station ? state_.current_station->name : std::string("Progressive Radio");
    const std::string track =
        !state_.current_track.raw_title.empty() ? state_.current_track.raw_title
                                                : state_.playback_detail;
    if (enable == bg_service_active_ &&
        (!enable || (station == bg_last_station_ && track == bg_last_track_))) {
      return;
    }
    bg_service_active_ = enable;
    bg_last_station_ = enable ? station : std::string{};
    bg_last_track_ = enable ? track : std::string{};
    platform::set_background_playback_active(enable, station, track);
  }

  void show_toast(std::string msg, std::int64_t duration_ms = 3500) {
    state_.toast_message = std::move(msg);
    toast_expires_ms_ = now_epoch_ms() + duration_ms;
    dirty_ = true;
  }

  [[nodiscard]] const Station* find_station(std::string_view id) const {
    for (const auto& s : state_.library.saved_stations) {
      if (s.id == id) return &s;
    }
    return nullptr;
  }

  [[nodiscard]] std::string folder_name(std::string_view folder_id) const {
    for (const auto& f : state_.library.folders) {
      if (f.id == folder_id) return f.name;
    }
    return "Favorites";
  }

  [[nodiscard]] std::vector<Station> stations_in_folder(std::string_view folder_id) const {
    std::vector<Station> out;
    for (const auto& f : state_.library.folders) {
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
    for (auto& s : state_.library.saved_stations) {
      if (s.id == st.id) {
        s = st;
        exists = true;
        break;
      }
    }
    if (!exists) state_.library.saved_stations.push_back(st);

    for (auto& f : state_.library.folders) {
      if (f.id == folder_id) {
        if (std::ranges::find(f.station_ids, st.id) == f.station_ids.end()) {
          f.station_ids.push_back(st.id);
        }
        break;
      }
    }
  }

  void start_station(const Station& st, bool manual, std::int64_t now_ms) {
    finalize_last_history(now_ms);
    state_.playing_recording_path.clear();
    record_recent_station(state_.library.recent_stations, st);
    remember_history_entry(st.id, st.name, st.name, state_.acoustic.novelty_score, !manual, now_ms);
    (void)config::save_library(state_.library);
    state_.current_station = st;
    state_.current_track = TrackMeta{.station_name = st.name, .updated_epoch_ms = now_ms};
    state_.settings.last_station_id = st.id;
    state_.track_pinned = false;
    state_.current_track_marked_heard = false;
    state_.last_audio_id.reset();
    state_.audio_id_status =
        state_.settings.audio_id.provider == AudioIdProviderKind::off
            ? "Audio ID is off (configure in Settings > Audio ID)"
            : std::format("Audio ID ready ({})", to_string(state_.settings.audio_id.provider));
    last_auto_id_key_.clear();
    last_auto_id_attempt_ms_ = 0;
    last_track_announced_.clear();

    {
      std::scoped_lock lock(dsp_mu_);
      analyzer_.reset();
      pcm_queue_.clear();
      latest_window_.reset();
    }

    policy_.on_station_started(st.id, manual, now_ms);
    engine_.set_buffer_ms(state_.settings.audio.buffer_ms);
    engine_.set_auto_reconnect(state_.settings.audio.auto_reconnect);
    apply_engine_volume();
    apply_engine_fx();
    engine_.play(st);
    sync_background_service(true);
    reset_translation_for_station_change(now_ms);
    announcer_.on_station_changed(st, folder_name(state_.settings.uniqueness.active_folder_id), now_ms);
    restart_prober();
    (void)config::save_settings(state_.settings);
    (void)config::save_library(state_.library);
    dirty_ = true;
  }

  void restart_prober() {
    if (!state_.settings.uniqueness.background_probe_enabled ||
        state_.settings.uniqueness.mode == UniquenessMode::off) {
      prober_.stop();
      return;
    }
    const auto candidates = stations_in_folder(state_.settings.uniqueness.active_folder_id);
    const std::string cur_id = state_.current_station ? state_.current_station->id : std::string{};
    if (candidates.size() <= 1) {
      prober_.stop();
      return;
    }
    prober_.start(candidates, cur_id, &vault_, state_.settings.uniqueness);
  }

  void apply_sleep_minutes(std::int32_t minutes, std::int64_t now_ms) {
    const std::int32_t clamped = std::clamp<std::int32_t>(minutes, 0, 720);
    state_.settings.audio.sleep_timer_minutes = clamped;
    state_.show_custom_sleep_dialog = false;
    state_.show_custom_sleep_form = false;
    clear_focus_requested_ = true;
    if (clamped <= 0) {
      sleep_deadline_ms_ = 0;
      state_.sleep_remaining_sec = 0;
      apply_engine_volume();
      show_toast("Sleep timer off");
    } else {
      sleep_deadline_ms_ = now_ms + static_cast<std::int64_t>(clamped) * 60000LL;
      state_.sleep_remaining_sec = clamped * 60;
      show_toast(std::format("Sleep timer set to {} min", clamped));
    }
    dirty_ = true;
  }

  void drain_requests(std::int64_t now_ms) {
    for (auto& r : requests_.drain()) {
      std::visit(
          overloaded{
              [&](const req::PlayStation& m) {
                if (const auto* st = find_station(m.station_id)) {
                  start_station(*st, m.manual, now_ms);
                } else if (!state_.library.saved_stations.empty()) {
                  start_station(state_.library.saved_stations.front(), m.manual, now_ms);
                }
              },
              [&](const req::PlayDirectStation& m) {
                if (m.add_to_active_folder) {
                  add_station_to_folder(m.station, state_.selected_folder_id);
                  (void)config::save_library(state_.library);
                }
                start_station(m.station, true, now_ms);
              },
              [&](const req::StopPlayback&) {
                stop_playback(now_ms);
              },
              [&](const req::PrevStation&) {
                switch_station_relative(-1, now_ms);
              },
              [&](const req::NextStation&) {
                switch_station_relative(1, now_ms);
              },
              [&](const req::ShuffleStation&) {
                shuffle_station(now_ms);
              },
              [&](const req::ToggleMute&) {
                state_.settings.audio.muted = !state_.settings.audio.muted;
                engine_.set_muted(state_.settings.audio.muted);
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::SetVolume& m) {
                apply_volume_set(m.volume, now_ms);
              },
              [&](const req::AdjustVolume& m) {
                const double cur = effective_volume_value();
                const double next = std::clamp(cur + m.delta, 0.0, 1.0);
                apply_volume_set(next, now_ms);
              },
              [&](const req::SetVolumeMode& m) {
                state_.settings.audio.volume_mode = m.mode;
                if (state_.system_volume_supported) {
                  state_.system_volume = platform::get_system_media_volume();
                  last_hw_volume_ = state_.system_volume;
                }
                apply_engine_volume();
                (void)config::save_settings(state_.settings);
                show_toast(m.mode == VolumeControlMode::system
                               ? "Volume mode: System Media Volume"
                               : "Volume mode: In-App Volume");
              },
              [&](const req::ToggleFolderForm& m) {
                state_.show_new_folder_form = m.show_new_folder;
                state_.show_add_station_form = m.show_add_station;
                state_.show_rename_folder_form = m.show_rename_folder;
                state_.editing_station_id = m.edit_station_id;
                if (!m.show_new_folder && !m.show_add_station &&
                    !m.show_rename_folder && m.edit_station_id.empty()) {
                  clear_focus_requested_ = true;
                }
                dirty_ = true;
              },
              [&](const req::RenameFolder& m) {
                const std::string clean = trim(m.new_name);
                if (clean.empty()) {
                  show_toast("Enter a folder name first");
                  return;
                }
                for (auto& f : state_.library.folders) {
                  if (f.id == m.folder_id) {
                    f.name = clean;
                    break;
                  }
                }
                state_.show_rename_folder_form = false;
                clear_focus_requested_ = true;
                (void)config::save_library(state_.library);
                show_toast("Renamed folder to " + clean);
              },
              [&](const req::EditStation& m) {
                const std::string clean_name = trim(m.name);
                const std::string clean_url = trim(m.stream_url);
                if (clean_url.empty()) {
                  show_toast("Stream URL cannot be empty");
                  return;
                }
                for (auto& st : state_.library.saved_stations) {
                  if (st.id == m.station_id) {
                    st.name = clean_name.empty() ? clean_url : clean_name;
                    st.stream_url = clean_url;
                    if (state_.current_station && state_.current_station->id == st.id) {
                      state_.current_station = st;
                    }
                    break;
                  }
                }
                state_.editing_station_id.clear();
                clear_focus_requested_ = true;
                (void)config::save_library(state_.library);
                show_toast("Updated station");
              },
              [&](const req::MoveStationInFolder& m) {
                if (m.delta == 0) return;
                for (auto& f : state_.library.folders) {
                  if (f.id != m.folder_id) continue;
                  auto it = std::ranges::find(f.station_ids, m.station_id);
                  if (it == f.station_ids.end()) break;
                  const std::ptrdiff_t idx = std::distance(f.station_ids.begin(), it);
                  const std::ptrdiff_t next = idx + m.delta;
                  if (next >= 0 && next < static_cast<std::ptrdiff_t>(f.station_ids.size())) {
                    std::swap(f.station_ids[static_cast<std::size_t>(idx)],
                              f.station_ids[static_cast<std::size_t>(next)]);
                    (void)config::save_library(state_.library);
                    dirty_ = true;
                  }
                  break;
                }
              },
              [&](const req::CopyCurrentTrackInfo&) {
                if (!state_.current_station) {
                  show_toast("No active station to copy");
                  return;
                }
                std::string info = state_.current_station->name;
                if (!state_.current_track.raw_title.empty()) {
                  info += " — " + state_.current_track.raw_title;
                }
                if (!state_.current_station->stream_url.empty()) {
                  info += " (" + state_.current_station->stream_url + ")";
                }
                if (platform::set_clipboard_text(info)) {
                  show_toast("Copied: " + info, 3500);
                } else {
                  show_toast("Clipboard unavailable on this target");
                }
              },
              [&](const req::AdjustAlarmDraft& m) {
                state_.alarm_draft_hour = (state_.alarm_draft_hour + m.delta_hour + 24) % 24;
                state_.alarm_draft_minute = (state_.alarm_draft_minute + m.delta_minute + 60) % 60;
                if (m.weekdays_mask != 0xFFFFFFFFu) {
                  state_.alarm_draft_weekdays = m.weekdays_mask & 0x7Fu;
                }
                dirty_ = true;
              },
              [&](const req::AddAlarm& m) {
                AlarmItem item = m.alarm;
                if (item.station_id.empty()) {
                  if (state_.current_station) item.station_id = state_.current_station->id;
                  else if (!state_.library.saved_stations.empty()) {
                    item.station_id = state_.library.saved_stations.front().id;
                  }
                }
                item.hour = std::clamp<std::int32_t>(item.hour, 0, 23);
                item.minute = std::clamp<std::int32_t>(item.minute, 0, 59);
                item.weekdays_mask &= 0x7Fu;
                if (item.id.empty()) {
                  item.id = make_station_id(std::format("alarm:{}:{}:{}:{}",
                                                        now_ms, item.hour, item.minute,
                                                        state_.library.alarms.size()));
                }
                state_.library.alarms.push_back(item);
                (void)config::save_library(state_.library);
                show_toast(std::format("Alarm set for {} ({})",
                                       scheduler::format_time_hm(item.hour, item.minute),
                                       scheduler::format_weekdays(item.weekdays_mask)));
              },
              [&](const req::ToggleAlarm& m) {
                for (auto& a : state_.library.alarms) {
                  if (a.id == m.alarm_id) {
                    a.enabled = m.enabled;
                    if (m.enabled) a.last_fired_date.clear();
                    break;
                  }
                }
                (void)config::save_library(state_.library);
                dirty_ = true;
              },
              [&](const req::DeleteAlarm& m) {
                std::erase_if(state_.library.alarms,
                              [&](const AlarmItem& a) { return a.id == m.alarm_id; });
                (void)config::save_library(state_.library);
                show_toast("Deleted alarm");
              },
              [&](const req::SnoozeAlarm&) {
                if (!state_.alarm_ringing) return;
                const std::int32_t mins = std::clamp<std::int32_t>(active_alarm_snooze_min_, 1, 30);
                alarm_snooze_until_ms_ = now_ms + static_cast<std::int64_t>(mins) * 60000LL;
                state_.alarm_ringing = false;
                active_alarm_chime_started_ = false;
                engine_.stop();
                state_.playback_state = PlaybackState::stopped;
                state_.playback_detail = std::format("Alarm snoozed ({}m)", mins);
                apply_engine_volume();
                sync_background_service(false);
                show_toast(std::format("Alarm snoozed for {} min", mins));
              },
              [&](const req::DismissAlarm&) {
                dismiss_active_alarm(true);
                show_toast("Alarm dismissed");
              },
              [&](const req::AdjustSchedRecDraft& m) {
                state_.sched_draft_hour = (state_.sched_draft_hour + m.delta_hour + 24) % 24;
                state_.sched_draft_minute = (state_.sched_draft_minute + m.delta_minute + 60) % 60;
                if (m.duration_sec > 0) {
                  state_.sched_draft_duration_sec = std::clamp<std::int32_t>(m.duration_sec, 60, 86400);
                }
                if (m.weekdays_mask != 0xFFFFFFFFu) {
                  state_.sched_draft_weekdays = m.weekdays_mask & 0x7Fu;
                }
                dirty_ = true;
              },
              [&](const req::AddScheduledRecording& m) {
                ScheduledRecordingItem item = m.item;
                if (item.station_id.empty()) {
                  if (state_.current_station) item.station_id = state_.current_station->id;
                  else if (!state_.library.saved_stations.empty()) {
                    item.station_id = state_.library.saved_stations.front().id;
                  }
                }
                item.hour = std::clamp<std::int32_t>(item.hour, 0, 23);
                item.minute = std::clamp<std::int32_t>(item.minute, 0, 59);
                item.duration_sec = std::clamp<std::int32_t>(item.duration_sec, 60, 86400);
                item.weekdays_mask &= 0x7Fu;
                if (item.id.empty()) {
                  item.id = make_station_id(std::format("schedrec:{}:{}:{}:{}",
                                                        now_ms, item.hour, item.minute,
                                                        state_.library.scheduled_recordings.size()));
                }
                state_.library.scheduled_recordings.push_back(item);
                (void)config::save_library(state_.library);
                show_toast(std::format("Scheduled recording at {} ({})",
                                       scheduler::format_time_hm(item.hour, item.minute),
                                       recordings::format_duration(item.duration_sec)));
              },
              [&](const req::ToggleScheduledRecording& m) {
                for (auto& r : state_.library.scheduled_recordings) {
                  if (r.id == m.id) {
                    r.enabled = m.enabled;
                    if (m.enabled) r.last_fired_date.clear();
                    break;
                  }
                }
                (void)config::save_library(state_.library);
                dirty_ = true;
              },
              [&](const req::DeleteScheduledRecording& m) {
                std::erase_if(state_.library.scheduled_recordings,
                              [&](const ScheduledRecordingItem& r) { return r.id == m.id; });
                (void)config::save_library(state_.library);
                show_toast("Deleted scheduled recording");
              },
              [&](const req::RefreshRecordings&) {
                refresh_recordings_list();
                show_toast(std::format("Found {} recording(s)", state_.recordings.size()));
              },
              [&](const req::PlayRecording& m) {
                if (m.path.empty()) return;
                state_.recording_playback_speed = std::clamp(m.speed, 0.5, 2.0);
                state_.playing_recording_path = m.path;
                apply_engine_volume();
                apply_engine_fx();
                engine_.play_local_wav(m.path, state_.recording_playback_speed);
                show_toast("Playing " + std::filesystem::path(m.path).filename().string());
              },
              [&](const req::SetPlaybackSpeed& m) {
                state_.recording_playback_speed = std::clamp(m.speed, 0.5, 2.0);
                engine_.set_playback_speed(state_.recording_playback_speed);
                show_toast(std::format("Playback speed: {:.2g}x", state_.recording_playback_speed));
              },
              [&](const req::DeleteRecording& m) {
                if (state_.playing_recording_path == m.path) {
                  stop_playback(now_ms);
                }
                if (const auto res = recordings::delete_recording(std::filesystem::path(m.path)); res) {
                  refresh_recordings_list();
                  show_toast("Deleted recording");
                } else {
                  show_toast("Delete failed: " + res.error());
                }
              },
              [&](const req::ExportBackupDialog&) {
                if (dialogs_ != nullptr) {
                  save_dialog_purpose_ = SaveDialogPurpose::backup_json;
                  dialogs_->choose_save_path("progressive-radio-backup.json");
                } else {
                  save_dialog_purpose_ = SaveDialogPurpose::backup_json;
                  export_to_path((config::app_data_dir() / "progressive-radio-backup.json").string());
                }
              },
              [&](const req::ImportBackupDialog&) {
                if (dialogs_ != nullptr) {
                  file_dialog_purpose_ = FileDialogPurpose::backup_import;
                  dialogs_->choose_files();
                } else {
                  const auto def_path = config::app_data_dir() / "progressive-radio-backup.json";
                  if (const auto raw = config::read_file_text(def_path)) {
                    if (auto parsed = json::parse_backup(*raw)) {
                      apply_restored_backup(*parsed);
                    } else {
                      show_toast("Backup import failed: " + parsed.error(), 4500);
                    }
                  } else {
                    show_toast("Place progressive-radio-backup.json in app data dir to restore", 4500);
                  }
                }
              },
              [&](const req::PlayRecentStation& m) {
                for (const auto& st : state_.library.recent_stations) {
                  if (st.id == m.station_id) {
                    start_station(st, true, now_ms);
                    return;
                  }
                }
                if (const auto* st = find_station_by_id(m.station_id)) {
                  start_station(*st, true, now_ms);
                }
              },
              [&](const req::ClearRecentStations&) {
                state_.library.recent_stations.clear();
                (void)config::save_library(state_.library);
                show_toast("Cleared recently played stations");
              },
              [&](const req::SetFavoritesQuery& m) {
                state_.favorites_query = trim(m.query);
                dirty_ = true;
              },
              [&](const req::ToggleCustomSleepForm& m) {
                state_.show_custom_sleep_form = false;
                if (m.show) {
                  state_.show_custom_sleep_dialog = true;
                  if (state_.sleep_remaining_sec > 0) {
                    const std::int32_t total_mins =
                        (state_.sleep_remaining_sec + 59) / 60;
                    const std::int32_t rounded_mins =
                        ((total_mins + 2) / 5) * 5;
                    state_.sleep_draft_hours =
                        std::clamp<std::int32_t>(rounded_mins / 60, 0, 12);
                    state_.sleep_draft_minutes =
                        std::clamp<std::int32_t>((rounded_mins % 60) / 5 * 5, 0, 55);
                  } else {
                    state_.sleep_draft_hours = 0;
                    state_.sleep_draft_minutes = 30;
                  }
                } else {
                  state_.show_custom_sleep_dialog = false;
                  clear_focus_requested_ = true;
                }
                dirty_ = true;
              },
              [&](const req::AdjustSleepDraft& m) {
                state_.sleep_draft_hours =
                    std::clamp<std::int32_t>(state_.sleep_draft_hours + m.delta_hours, 0, 12);
                std::int32_t mins = state_.sleep_draft_minutes + m.delta_minutes;
                mins %= 60;
                if (mins < 0) mins += 60;
                state_.sleep_draft_minutes = (mins / 5) * 5;
                dirty_ = true;
              },
              [&](const req::ConfirmCustomSleepTimer&) {
                const std::int32_t mins =
                    std::clamp<std::int32_t>(state_.sleep_draft_hours, 0, 12) * 60 +
                    std::clamp<std::int32_t>(state_.sleep_draft_minutes, 0, 55);
                state_.show_custom_sleep_dialog = false;
                state_.show_custom_sleep_form = false;
                clear_focus_requested_ = true;
                apply_sleep_minutes(mins, now_ms);
              },
              [&](const req::CancelCustomSleepTimer&) {
                state_.show_custom_sleep_dialog = false;
                state_.show_custom_sleep_form = false;
                clear_focus_requested_ = true;
                dirty_ = true;
              },
              [&](const req::SetCustomSleepTimer& m) {
                const std::string clean = trim(m.minutes_text);
                int mins = 0;
                const auto [ptr, ec] =
                    std::from_chars(clean.data(), clean.data() + clean.size(), mins);
                if (clean.empty() || ec != std::errc{} || ptr != clean.data() + clean.size() ||
                    mins < 0 || mins > 720) {
                  show_toast("Enter sleep timer minutes between 0 and 720");
                  return;
                }
                state_.show_custom_sleep_dialog = false;
                state_.show_custom_sleep_form = false;
                clear_focus_requested_ = true;
                apply_sleep_minutes(mins, now_ms);
              },
              [&](const req::AdjustSleepTimer& m) {
                const std::int32_t cur_min =
                    (state_.sleep_remaining_sec > 0)
                        ? static_cast<std::int32_t>((state_.sleep_remaining_sec + 59) / 60)
                        : 0;
                apply_sleep_minutes(std::max<std::int32_t>(0, cur_min + m.delta_minutes), now_ms);
              },
              [&](const req::IdentifyCurrentTrack&) {
                (void)launch_audio_identification(false);
              },
              [&](const req::ReplayHistoryEntry& m) {
                replay_history_entry(m.played_epoch_ms, now_ms);
              },
              [&](const req::ClearTrackHistory&) {
                state_.library.history.clear();
                state_.history.clear();
                finalize_open_history_ = false;
                (void)config::save_library(state_.library);
                show_toast("Cleared track history");
              },
              [&](const req::UpdateAudioIdConfig& m) {
                state_.settings.audio_id = m.config;
                ++state_.settings_reset_epoch;
                last_auto_id_key_.clear();
                last_auto_id_attempt_ms_ = 0;
                state_.audio_id_status =
                    m.config.provider == AudioIdProviderKind::off
                        ? "Audio ID is off (configure in Settings > Audio ID)"
                        : std::format("Audio ID ready ({})", to_string(m.config.provider));
                (void)config::save_settings(state_.settings);
                show_toast("Saved Audio ID API settings");
              },
              [&](const req::ApplyLocalAiProfile& m) {
                apply_local_ai_profile(m.profile);
              },
              [&](const req::PickLocalModelDialog&) {
                if (dialogs_ != nullptr) {
                  file_dialog_purpose_ = FileDialogPurpose::gguf_model;
                  dialogs_->choose_files();
                } else {
                  show_toast("Enter the .gguf path in Settings -> LLM & Local AI");
                }
              },
              [&](const req::SaveSettingsNow&) {
                settings_save_due_ms_ = 0;
                const auto s_res = config::save_settings(state_.settings);
                (void)config::save_library(state_.library);
                if (state_.settings.uniqueness.persist_fingerprints) {
                  (void)vault_.save_binary(vault_path());
                }
                if (s_res) {
                  show_toast("Settings saved");
                } else {
                  show_toast("Save failed: " + s_res.error());
                }
              },
              [&](const req::ResetSettingsSection& m) {
                reset_settings_section(m.section);
              },
              [&](const req::SelectTab& m) {
                if (state_.active_tab != m.tab) {
                  clear_focus_requested_ = true;
                  state_.show_new_folder_form = false;
                  state_.show_add_station_form = false;
                  state_.show_rename_folder_form = false;
                  state_.editing_station_id.clear();
                  state_.show_custom_sleep_form = false;
                  state_.show_custom_sleep_dialog = false;
                }
                state_.active_tab = m.tab;
                if (m.tab == NavTab::settings && state_.settings_section == 8) {
                  refresh_recordings_list();
                }
                if (m.tab == NavTab::explore) {
                  start_catalog_boot();
                  launch_directory_facets();
                  if (state_.directory_results.empty() && !state_.directory_loading) {
                    state_.explore_query.clear();
                    state_.explore_tag.clear();
                    state_.explore_country.clear();
                    state_.explore_country_code.clear();
                    state_.explore_language.clear();
                    state_.explore_codec.clear();
                    state_.explore_bitrate_min = 0;
                    state_.explore_votes_min = 0;
                    state_.explore_https_only = false;
                    state_.explore_order = "votes";
                    state_.active_explore_filter = "topvote";
                    launch_directory_top(true);
                  }
                }
                dirty_ = true;
              },
              [&](const req::SelectFolder& m) {
                state_.selected_folder_id = m.folder_id;
                dirty_ = true;
              },
              [&](const req::CreateFolder& m) {
                const std::string clean = trim(m.name);
                if (clean.empty()) {
                  show_toast("Enter a folder name first");
                  return;
                }
                const std::string id = make_station_id("folder:" + clean);
                state_.library.folders.push_back(FavoriteFolder{.id = id, .name = clean});
                state_.selected_folder_id = id;
                state_.show_new_folder_form = false;
                clear_focus_requested_ = true;
                (void)config::save_library(state_.library);
                show_toast("Created folder " + clean);
              },
              [&](const req::DeleteFolder& m) {
                if (state_.library.folders.size() <= 1) {
                  show_toast("Keep at least one folder");
                  return;
                }
                std::erase_if(state_.library.folders, [&](const FavoriteFolder& f) { return f.id == m.folder_id; });
                state_.selected_folder_id = state_.library.folders.front().id;
                if (state_.settings.uniqueness.active_folder_id == m.folder_id) {
                  state_.settings.uniqueness.active_folder_id = state_.selected_folder_id;
                }
                (void)config::save_library(state_.library);
                dirty_ = true;
              },
              [&](const req::SetActiveSwitchFolder& m) {
                state_.settings.uniqueness.active_folder_id = m.folder_id;
                (void)config::save_settings(state_.settings);
                restart_prober();
                show_toast("Smart Switch folder: " + folder_name(m.folder_id));
              },
              [&](const req::AddStationToFolder& m) {
                add_station_to_folder(m.station, m.folder_id);
                (void)config::save_library(state_.library);
                show_toast("Saved " + m.station.name + " to " + folder_name(m.folder_id));
              },
              [&](const req::RemoveStationFromFolder& m) {
                for (auto& f : state_.library.folders) {
                  if (f.id == m.folder_id) {
                    std::erase(f.station_ids, m.station_id);
                    break;
                  }
                }
                (void)config::save_library(state_.library);
                dirty_ = true;
              },
              [&](const req::AddCustomStation& m) {
                const std::string url = trim(m.stream_url);
                if (url.empty()) {
                  show_toast("Enter a stream URL first");
                  return;
                }
                const std::string name = trim(m.name).empty() ? url : trim(m.name);
                Station st;
                st.id = make_station_id(url);
                st.name = name;
                st.stream_url = url;
                st.is_custom = true;
                add_station_to_folder(st, m.folder_id);
                state_.show_add_station_form = false;
                clear_focus_requested_ = true;
                (void)config::save_library(state_.library);
                show_toast("Added custom station " + name);
              },
              [&](const req::SearchDirectory& m) {
                state_.explore_query = m.query;
                state_.explore_tag = m.tag;
                state_.explore_country = m.country;
                state_.explore_country_code = m.country_code;
                state_.explore_language = m.language;
                state_.explore_codec = m.codec;
                state_.explore_bitrate_min = m.bitrate_min;
                state_.explore_votes_min = m.votes_min;
                state_.explore_https_only = m.https_only;
                const std::string order = m.order.empty() ? std::string("votes") : m.order;
                state_.explore_order = order;
                const bool has_extra_filter = !m.codec.empty() || m.bitrate_min > 0 || m.votes_min > 0 || m.https_only;
                const bool has_any_filter = !m.query.empty() || !m.tag.empty() ||
                                            !m.country.empty() || !m.country_code.empty() ||
                                            !m.language.empty() || has_extra_filter;
                if (!m.query.empty()) {
                  state_.active_explore_filter = "search";
                } else if (!m.tag.empty()) {
                  state_.active_explore_filter = "tag";
                } else if (!m.country_code.empty() || !m.country.empty()) {
                  state_.active_explore_filter = "country";
                } else if (!m.language.empty()) {
                  state_.active_explore_filter = "language";
                } else if (has_any_filter) {
                  state_.active_explore_filter = "filtered";
                } else if (order == "clickcount" || order == "topclick") {
                  state_.active_explore_filter = "topclick";
                } else if (order == "votes" || order == "topvote") {
                  state_.active_explore_filter = "topvote";
                } else {
                  state_.active_explore_filter = order;
                }
                clear_focus_requested_ = true;
                handle_directory_search(m);
              },
              [&](const req::ToggleExploreFacet& m) {
                if (m.section == "countries") {
                  state_.explore_expand_countries = m.expanded;
                } else if (m.section == "languages") {
                  state_.explore_expand_languages = m.expanded;
                } else if (m.section == "tags") {
                  state_.explore_expand_tags = m.expanded;
                }
                dirty_ = true;
              },
              [&](const req::RefreshCatalog&) {
                if (state_.catalog_syncing) {
                  show_toast("Catalog sync already in progress");
                  return;
                }
                launch_catalog_refresh();
              },
              [&](const req::LoadDirectoryFacets&) {
                launch_directory_facets();
              },
              [&](const req::LoadTopVoted&) {
                state_.explore_query.clear();
                state_.explore_tag.clear();
                state_.explore_country.clear();
                state_.explore_country_code.clear();
                state_.explore_language.clear();
                state_.explore_codec.clear();
                state_.explore_bitrate_min = 0;
                state_.explore_votes_min = 0;
                state_.explore_https_only = false;
                state_.explore_order = "votes";
                state_.directory_has_more = false;
                state_.active_explore_filter = "topvote";
                clear_focus_requested_ = true;
                launch_directory_top(true);
              },
              [&](const req::LoadTopClicked&) {
                state_.explore_query.clear();
                state_.explore_tag.clear();
                state_.explore_country.clear();
                state_.explore_country_code.clear();
                state_.explore_language.clear();
                state_.explore_codec.clear();
                state_.explore_bitrate_min = 0;
                state_.explore_votes_min = 0;
                state_.explore_https_only = false;
                state_.explore_order = "clickcount";
                state_.directory_has_more = false;
                state_.active_explore_filter = "topclick";
                clear_focus_requested_ = true;
                launch_directory_top(false);
              },
              [&](const req::SetUniquenessMode& m) {
                state_.settings.uniqueness.mode = m.mode;
                (void)config::save_settings(state_.settings);
                restart_prober();
                dirty_ = true;
              },
              [&](const req::ToggleAutoSwitch& m) {
                state_.settings.uniqueness.auto_switch_enabled = m.enabled;
                (void)config::save_settings(state_.settings);
                restart_prober();
                dirty_ = true;
              },
              [&](const req::ForceUniquenessCheck&) {
                trigger_uniqueness_check(now_ms, true);
              },
              [&](const req::SwitchToNextUnique&) {
                switch_to_best_unique(now_ms);
              },
              [&](const req::MarkCurrentAsHeard&) {
                const std::string sid = state_.current_station ? state_.current_station->id : std::string{};
                const std::string title =
                    !state_.current_track.raw_title.empty()
                        ? state_.current_track.raw_title
                        : (state_.current_station ? state_.current_station->name : std::string{});
                bool recorded_audio = false;
                {
                  std::scoped_lock lock(dsp_mu_);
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
                state_.current_track_marked_heard = true;
                state_.vault_blocks = vault_.block_count();
                state_.vault_landmarks = vault_.landmark_count();
                if (state_.settings.uniqueness.persist_fingerprints) {
                  (void)vault_.save_binary(vault_path());
                }
                show_toast(recorded_audio
                               ? "Marked track and acoustic fingerprint as heard"
                               : "Marked current track title as heard");
              },
              [&](const req::TogglePinCurrentTrack&) {
                if (!state_.current_station) return;
                if (state_.track_pinned) {
                  policy_.unpin_track();
                  state_.track_pinned = false;
                  show_toast("Unpinned current track");
                } else {
                  const std::string norm = fingerprint::normalize_track_title(state_.current_track.raw_title);
                  policy_.pin_current_track(state_.current_station->id, norm, now_ms);
                  state_.track_pinned = true;
                  show_toast("Pinned current track against auto-switch");
                }
              },
              [&](const req::ClearFingerprintVault&) {
                vault_.clear();
                state_.vault_blocks = 0;
                state_.vault_landmarks = 0;
                state_.current_track_marked_heard = false;
                if (state_.settings.uniqueness.persist_fingerprints) {
                  (void)vault_.save_binary(vault_path());
                }
                show_toast("Cleared fingerprint vault");
              },
              [&](const req::SaveFingerprintVault&) {
                if (const auto res = vault_.save_binary(vault_path()); res) {
                  show_toast("Saved fingerprint vault");
                } else {
                  show_toast("Vault save failed: " + res.error());
                }
              },
              [&](const req::ToggleTts& m) {
                state_.settings.tts.enabled = m.enabled;
                announcer_.configure(state_.settings.tts);
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::AnnounceNow&) {
                if (!state_.current_station) {
                  show_toast("Select a station first to announce");
                  return;
                }
                const std::string txt = tts::format_announcement(
                    state_.current_track.raw_title.empty() ? state_.settings.tts.station_template
                                                           : state_.settings.tts.track_template,
                    *state_.current_station,
                    state_.current_track,
                    folder_name(state_.settings.uniqueness.active_folder_id));
                const bool spoke = announcer_.speak_now(txt, now_ms);
                state_.last_announcement = txt;
                if (spoke) {
                  show_toast("Speaking: " + txt);
                } else {
                  show_toast("Speech engine unavailable or initializing — check system TTS");
                }
              },
              [&](const req::SetSleepTimer& m) {
                apply_sleep_minutes(m.minutes, now_ms);
              },
              [&](const req::SetThemeMode& m) {
                state_.settings.appearance.theme_mode = m.mode;
                refresh_theme();
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::SetSeedPreset& m) {
                state_.settings.appearance.seed_preset = m.preset_index;
                refresh_theme();
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::SetPaletteStyle& m) {
                state_.settings.appearance.palette_style = m.style;
                refresh_theme();
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::SetUiScale& m) {
                state_.settings.appearance.ui_scale_percent = std::clamp(m.percent, 75, 160);
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::ToggleVisualizer& m) {
                state_.settings.appearance.show_visualizer = m.enabled;
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::ToggleReducedMotion& m) {
                state_.settings.appearance.reduced_motion = m.enabled;
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::UpdateAudioConfig& m) {
                state_.settings.audio = m.config;
                engine_.set_buffer_ms(m.config.buffer_ms);
                engine_.set_auto_reconnect(m.config.auto_reconnect);
                apply_engine_volume();
                apply_engine_fx();
                engine_.set_muted(m.config.muted);
                platform::set_keep_screen_on(m.config.keep_screen_on);
                sync_background_service(
                    state_.playback_state == PlaybackState::playing ||
                    state_.playback_state == PlaybackState::buffering);
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::UpdateUniquenessConfig& m) {
                state_.settings.uniqueness = m.config;
                vault_.set_max_blocks(static_cast<std::size_t>(std::max<std::int32_t>(100, m.config.max_fingerprint_blocks)));
                restart_prober();
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::UpdateLlmConfig& m) {
                state_.settings.llm = m.config;
                ++state_.settings_reset_epoch;
                (void)config::save_settings(state_.settings);
                show_toast("Saved LLM & Local AI settings");
              },
              [&](const req::UpdateTtsConfig& m) {
                state_.settings.tts = m.config;
                ++state_.settings_reset_epoch;
                announcer_.configure(m.config);
                (void)config::save_settings(state_.settings);
                show_toast("Saved Announcer settings");
              },
              [&](const req::UpdateTranslationConfig& m) {
                state_.settings.translation = m.config;
                if (state_.settings.translation.target_language.empty()) {
                  state_.settings.translation.target_language = "en";
                }
                state_.settings.translation.chunk_seconds =
                    std::clamp<std::int32_t>(state_.settings.translation.chunk_seconds, 4, 10);
                state_.settings.translation.temperature =
                    std::clamp(state_.settings.translation.temperature, 0.0, 2.0);
                ++state_.settings_reset_epoch;
                ++translation_generation_;
                cancel_translation_workers();
                clear_translation_state();
                (void)config::save_settings(state_.settings);
                if (state_.settings.translation.enabled) {
                  schedule_metadata_translation(now_ms, true);
                }
                show_toast("Saved Translation settings");
                dirty_ = true;
              },
              [&](const req::ToggleRecording&) {
                if (state_.recording_active || engine_.is_recording()) {
                  finish_recording(now_ms, true);
                } else {
                  begin_recording(now_ms);
                }
              },
              [&](const req::SelectSettingsSection& m) {
                if (state_.settings_section != m.section) {
                  clear_focus_requested_ = true;
                }
                state_.settings_section = m.section;
                if (m.section == 8) {
                  refresh_recordings_list();
                }
                dirty_ = true;
              },
              [&](const req::ImportPlaylistDialog&) {
                if (dialogs_ != nullptr) {
                  file_dialog_purpose_ = FileDialogPurpose::playlist;
                  dialogs_->choose_files();
                } else {
                  show_toast("File picker unavailable on this target");
                }
              },
              [&](const req::ExportPlaylistDialog&) {
                save_dialog_purpose_ = SaveDialogPurpose::playlist_m3u;
                if (dialogs_ != nullptr) {
                  dialogs_->choose_save_path("progressive-radio.m3u8");
                } else {
                  export_to_path((config::app_data_dir() / "progressive-radio.m3u8").string());
                }
              },
              [&](const req::ResetSettings&) {
                finish_recording(now_ms, true);
                sleep_deadline_ms_ = 0;
                state_.sleep_remaining_sec = 0;
                state_.show_custom_sleep_dialog = false;
                state_.show_custom_sleep_form = false;
                ++translation_generation_;
                cancel_translation_workers();
                clear_translation_state();
                state_.settings = config::default_settings();
                state_.audio_id_status = "Audio ID is off (configure in Settings > Audio ID)";
                last_auto_id_key_.clear();
                last_auto_id_attempt_ms_ = 0;
                ++state_.settings_reset_epoch;
                refresh_theme();
                engine_.set_buffer_ms(state_.settings.audio.buffer_ms);
                engine_.set_auto_reconnect(state_.settings.audio.auto_reconnect);
                apply_engine_volume();
                apply_engine_fx();
                engine_.set_muted(state_.settings.audio.muted);
                platform::set_keep_screen_on(state_.settings.audio.keep_screen_on);
                announcer_.configure(state_.settings.tts);
                restart_prober();
                (void)config::save_settings(state_.settings);
                show_toast("Reset all settings to defaults");
              },
              [&](const req::DismissToast&) {
                state_.toast_message.clear();
                toast_expires_ms_ = 0;
                dirty_ = true;
              },
          },
          r);
    }
  }

  void apply_local_ai_profile(LocalAiProfile profile) {
    state_.settings.llm.local_ai_profile = profile;
    switch (profile) {
      case LocalAiProfile::embedded_llama:
        state_.settings.uniqueness.mode = UniquenessMode::hybrid;
        ++state_.settings_reset_epoch;
        (void)config::save_settings(state_.settings);
        if (!state_.embedded_llama_compiled) {
          show_toast("Embedded llama.cpp profile set (install arm64-llama APK for GGUF)", 4500);
        } else if (state_.settings.llm.local_model_path.empty()) {
          show_toast("Embedded llama.cpp ready — choose a .gguf model file", 4500);
        } else {
          show_toast("Switched to Embedded llama.cpp GGUF inference");
        }
        break;
      case LocalAiProfile::local_server:
        state_.settings.llm.provider = LlmProviderKind::openai_compatible;
        state_.settings.llm.base_url = "http://127.0.0.1:11434/v1";
        if (state_.settings.llm.model.empty() || state_.settings.llm.model == "gpt-4o-mini") {
          state_.settings.llm.model = "qwen2.5:1.5b-instruct";
        }
        state_.settings.uniqueness.mode = UniquenessMode::hybrid;
        ++state_.settings_reset_epoch;
        (void)config::save_settings(state_.settings);
        show_toast("Configured Local Server preset (Ollama / llama-server)");
        break;
      case LocalAiProfile::low_ram_compat:
        state_.settings.uniqueness.mode = UniquenessMode::algorithmic;
        state_.settings.uniqueness.data_saver_mode = true;
        state_.settings.uniqueness.background_probe_enabled = false;
        ++state_.settings_reset_epoch;
        restart_prober();
        (void)config::save_settings(state_.settings);
        show_toast("Enabled Low-RAM compatibility mode for older devices");
        break;
      case LocalAiProfile::off:
        ++state_.settings_reset_epoch;
        (void)config::save_settings(state_.settings);
        show_toast("Disabled Local AI profile (using API / Algorithmic settings)");
        break;
    }
    dirty_ = true;
  }

  void reset_settings_section(std::int32_t section) {
    const AppSettings defaults = config::default_settings();
    switch (section) {
      case 0:
        state_.settings.audio = defaults.audio;
        sleep_deadline_ms_ = 0;
        state_.sleep_remaining_sec = 0;
        state_.show_custom_sleep_dialog = false;
        state_.show_custom_sleep_form = false;
        engine_.set_buffer_ms(state_.settings.audio.buffer_ms);
        engine_.set_auto_reconnect(state_.settings.audio.auto_reconnect);
        apply_engine_volume();
        apply_engine_fx();
        engine_.set_muted(state_.settings.audio.muted);
        platform::set_keep_screen_on(state_.settings.audio.keep_screen_on);
        break;
      case 1:
        state_.settings.uniqueness = defaults.uniqueness;
        vault_.set_max_blocks(static_cast<std::size_t>(
            std::max<std::int32_t>(100, state_.settings.uniqueness.max_fingerprint_blocks)));
        restart_prober();
        break;
      case 2:
        state_.settings.llm = defaults.llm;
        break;
      case 3:
        state_.settings.audio_id = defaults.audio_id;
        state_.audio_id_status = "Audio ID is off (configure in Settings > Audio ID)";
        last_auto_id_key_.clear();
        last_auto_id_attempt_ms_ = 0;
        break;
      case 4:
        state_.settings.tts = defaults.tts;
        announcer_.configure(state_.settings.tts);
        break;
      case 5:
        state_.settings.appearance = defaults.appearance;
        refresh_theme();
        break;
      case 6:
        state_.settings.translation = defaults.translation;
        ++translation_generation_;
        cancel_translation_workers();
        clear_translation_state();
        break;
      default:
        finish_recording(now_epoch_ms(), true);
        sleep_deadline_ms_ = 0;
        state_.sleep_remaining_sec = 0;
        state_.show_custom_sleep_dialog = false;
        state_.show_custom_sleep_form = false;
        ++translation_generation_;
        cancel_translation_workers();
        clear_translation_state();
        state_.settings = defaults;
        refresh_theme();
        engine_.set_buffer_ms(state_.settings.audio.buffer_ms);
        engine_.set_auto_reconnect(state_.settings.audio.auto_reconnect);
        apply_engine_volume();
        apply_engine_fx();
        engine_.set_muted(state_.settings.audio.muted);
        platform::set_keep_screen_on(state_.settings.audio.keep_screen_on);
        announcer_.configure(state_.settings.tts);
        state_.audio_id_status = "Audio ID is off (configure in Settings > Audio ID)";
        last_auto_id_key_.clear();
        last_auto_id_attempt_ms_ = 0;
        restart_prober();
        break;
    }
    ++state_.settings_reset_epoch;
    (void)config::save_settings(state_.settings);
    show_toast("Reset section to defaults");
  }

  void finalize_last_history(std::int64_t now_ms) {
    if (state_.library.history.empty()) return;
    HistoryEntry& last = state_.library.history.back();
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
    if (!state_.library.history.empty()) {
      HistoryEntry& last = state_.library.history.back();
      if (last.station_id == station_id && last.track_title == track_title &&
          now_ms - last.played_epoch_ms < 30000) {
        last.played_epoch_ms = now_ms;
        last.was_auto_switched = last.was_auto_switched || auto_switched;
        state_.history = state_.library.history;
        return;
      }
    }
    HistoryEntry entry;
    entry.station_id = std::move(station_id);
    entry.station_name = std::move(station_name);
    entry.track_title = std::move(track_title);
    entry.played_epoch_ms = now_ms;
    entry.duration_sec = 0;
    entry.novelty_score = novelty;
    entry.was_auto_switched = auto_switched;
    state_.library.history.push_back(std::move(entry));
    constexpr std::size_t kMaxHistory = 200;
    if (state_.library.history.size() > kMaxHistory) {
      state_.library.history.erase(
          state_.library.history.begin(),
          state_.library.history.begin() +
              static_cast<std::ptrdiff_t>(state_.library.history.size() - kMaxHistory));
    }
    state_.history = state_.library.history;
  }

  void replay_history_entry(std::int64_t played_epoch_ms, std::int64_t now_ms) {
    const HistoryEntry* found = nullptr;
    for (const auto& entry : state_.library.history) {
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
    const std::string label = found->track_title.empty() ? st->name : found->track_title;
    const Station target = *st;
    start_station(target, true, now_ms);
    show_toast("Replaying " + target.name + " — " + label, 4000);
  }

  [[nodiscard]] bool launch_audio_identification(bool automatic) {
    if (state_.audio_id_in_flight) {
      if (!automatic) show_toast("Audio identification already running...");
      return false;
    }
    if (state_.settings.audio_id.provider == AudioIdProviderKind::off) {
      state_.audio_id_status = "Audio ID off — configure a provider in Settings > Audio ID";
      if (!automatic) {
        show_toast("Configure AudD / AcoustID / Shazam API in Settings -> Audio ID", 4500);
      }
      dirty_ = true;
      return false;
    }
    std::int32_t sr = 16000;
    std::vector<float> pcm =
        engine_.capture_recent_mono_pcm(state_.settings.audio_id.sample_seconds, sr);
    if (pcm.empty()) {
      state_.audio_id_status = "Need a few seconds of audio before recognizing";
      if (!automatic) show_toast("Play audio for a few seconds before identifying");
      dirty_ = true;
      return false;
    }

    state_.audio_id_in_flight = true;
    audio_id_was_automatic_ = automatic;
    state_.audio_id_status = automatic
                                 ? std::format("Auto-identifying unknown track ({})...",
                                               to_string(state_.settings.audio_id.provider))
                                 : std::format("Identifying ({})...", to_string(state_.settings.audio_id.provider));
    dirty_ = true;
    AudioIdConfig cfg = state_.settings.audio_id;
    std::string station_name =
        state_.current_station ? state_.current_station->name : std::string{};
    std::string icy_title = state_.current_track.raw_title;
    audio_id_worker_ = std::jthread([this,
                                     cfg = std::move(cfg),
                                     pcm = std::move(pcm),
                                     sr,
                                     station_name = std::move(station_name),
                                     icy_title = std::move(icy_title)](std::stop_token stop) {
      AudioIdResult res =
          audio_id::identify_audio(cfg, pcm, sr, station_name, icy_title, stop);
      std::scoped_lock lock(async_mu_);
      pending_audio_id_ = std::move(res);
    });
    return true;
  }

  void maybe_auto_identify(std::int64_t now_ms) {
    if (!state_.settings.audio_id.auto_identify_on_unknown) return;
    if (state_.settings.audio_id.provider == AudioIdProviderKind::off) return;
    if (state_.audio_id_in_flight || !state_.current_station) return;
    if (state_.playback_state != PlaybackState::playing) return;
    // Never spam identification during silence/ad breaks or skips.
    if (state_.acoustic.heuristic_type == ContentType::silence ||
        state_.acoustic.heuristic_type == ContentType::ad ||
        state_.acoustic.rms_db < -50.0 || state_.acoustic.silence_ratio > 0.90) {
      return;
    }
    if (state_.current_track.raw_title.find_first_not_of(" \t\r\n") != std::string::npos) {
      return; // ICY metadata already names the track
    }
    const std::string key = state_.current_station->id + "|unknown";
    if (key == last_auto_id_key_) return; // already attempted once for this track
    if (now_ms - last_auto_id_attempt_ms_ < 15000) return;
    last_auto_id_key_ = key;
    last_auto_id_attempt_ms_ = now_ms;
    (void)launch_audio_identification(true);
  }

  static void on_pcm_tap(std::span<const float> interleaved,
                         std::int32_t sample_rate,
                         std::int32_t channels,
                         void* user) {
    auto* self = static_cast<Controller*>(user);
    if (interleaved.empty() || sample_rate <= 0 || channels <= 0) return;
    // Hand the PCM to the main thread instead of running FFTs on the network
    // stream worker: heavy DSP there delayed decoded audio and caused stutter.
    PcmTapChunk chunk;
    chunk.sample_rate = sample_rate;
    chunk.channels = channels;
    chunk.samples.assign(interleaved.begin(), interleaved.end());
    std::scoped_lock lock(self->dsp_mu_);
    self->pcm_queue_.push_back(std::move(chunk));
    // Keep at most ~8 seconds queued (bounded for slow UI refreshes).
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
    auto* self = static_cast<Controller*>(user);
    std::scoped_lock lock(self->event_mu_);
    self->pending_meta_ = meta;
  }

  static void on_state_update(PlaybackState st, std::string_view detail, void* user) {
    auto* self = static_cast<Controller*>(user);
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
        if (state_.playback_state != next_state ||
            state_.playback_detail != next_detail ||
            state_.active_codec != next_codec) {
          state_.playback_state = next_state;
          state_.playback_detail = next_detail;
          state_.active_codec = next_codec;
          sync_background_service(
              next_state == PlaybackState::playing ||
              next_state == PlaybackState::buffering ||
              next_state == PlaybackState::connecting);
          dirty_ = true;
        }
      }
      if (pending_meta_) {
        const TrackMeta m = *pending_meta_;
        pending_meta_.reset();
        const bool title_changed = !m.raw_title.empty() && m.raw_title != state_.current_track.raw_title;
        state_.current_track = m;
        if (title_changed && state_.current_station) {
          finalize_last_history(now_ms);
          state_.current_track_marked_heard = false;
          recent_tracks_.push_back(m);
          if (recent_tracks_.size() > 16) recent_tracks_.erase(recent_tracks_.begin());
          remember_history_entry(state_.current_station->id,
                                 state_.current_station->name,
                                 m.raw_title,
                                 state_.acoustic.novelty_score,
                                 false,
                                 now_ms);
          last_auto_id_key_.clear();
          last_auto_id_attempt_ms_ = 0;
          state_.audio_id_status =
              state_.settings.audio_id.provider == AudioIdProviderKind::off
                  ? "Audio ID is off (configure in Settings > Audio ID)"
                  : std::string("Track changed — recognized track will appear here");
          if (m.raw_title != last_track_announced_) {
            last_track_announced_ = m.raw_title;
            announcer_.on_track_changed(*state_.current_station,
                                        m,
                                        folder_name(state_.settings.uniqueness.active_folder_id),
                                        now_ms);
          }
          sync_background_service(
              state_.playback_state == PlaybackState::playing ||
              state_.playback_state == PlaybackState::buffering ||
              state_.playback_state == PlaybackState::connecting);
          schedule_metadata_translation(now_ms, false);
        }
        dirty_ = true;
      }
    }

    std::optional<dsp::AnalysisWindow> ready;
    {
      std::vector<PcmTapChunk> incoming;
      {
        std::scoped_lock lock(dsp_mu_);
        incoming.swap(pcm_queue_);
      }
      for (const PcmTapChunk& chunk : incoming) {
        analyzer_.push_pcm(chunk.samples, chunk.sample_rate, chunk.channels);
      }
      state_.acoustic.spectrum_bars = analyzer_.latest_spectrum();
      state_.acoustic.rms_db = analyzer_.latest_rms_db();
      if (analyzer_.has_window()) {
        ready = analyzer_.take_window(true);
        latest_window_ = ready;
      }
    }

    if (ready) {
      const auto match = vault_.evaluate(*ready,
                                         state_.current_track.raw_title,
                                         state_.settings.uniqueness.ad_keywords);
      state_.acoustic = ready->features;
      state_.acoustic.novelty_score = match.novelty_score;
      state_.acoustic.hamming_similarity_max = match.hamming_similarity_max;
      state_.acoustic.landmark_hit_ratio = match.landmark_hit_ratio;
      state_.acoustic.heuristic_type = match.heuristic_type;
      state_.acoustic.matched_station_id = match.matched_station_id;
      state_.acoustic.matched_title = match.matched_title;

      if (state_.settings.uniqueness.mode != UniquenessMode::off &&
          match.novelty_score >= state_.settings.uniqueness.novelty_threshold &&
          match.heuristic_type != ContentType::silence &&
          match.heuristic_type != ContentType::ad) {
        const std::string sid = state_.current_station ? state_.current_station->id : std::string{};
        (void)vault_.record(*ready, sid, state_.current_track.raw_title, false);
        state_.vault_blocks = vault_.block_count();
        state_.vault_landmarks = vault_.landmark_count();
      }
      dirty_ = true;
    }
  }

  void tick_uniqueness_scheduler(std::int64_t now_ms) {
    if (state_.settings.uniqueness.mode == UniquenessMode::off) return;
    if (state_.playback_state != PlaybackState::playing || !state_.current_station) return;
    const std::int64_t interval_ms =
        static_cast<std::int64_t>(std::max<std::int32_t>(5, state_.settings.uniqueness.check_interval_sec)) * 1000LL;
    if (now_ms - last_check_ms_ < interval_ms) return;
    trigger_uniqueness_check(now_ms, false);
  }

  [[nodiscard]] bool llm_configured() const noexcept {
    const LlmConfig& l = state_.settings.llm;
    if (l.local_ai_profile == LocalAiProfile::embedded_llama ||
        l.local_ai_profile == LocalAiProfile::low_ram_compat ||
        l.local_ai_profile == LocalAiProfile::local_server) {
      return l.local_ai_profile != LocalAiProfile::embedded_llama ||
             !trim(l.local_model_path).empty() || state_.embedded_llama_compiled;
    }
    const std::string base = to_lower_ascii(trim(l.base_url));
    if (base.empty()) return false;
    if (base.contains("127.0.0.1") || base.contains("localhost")) return true;
    return !trim(l.api_key).empty();
  }

  void trigger_uniqueness_check(std::int64_t now_ms, bool forced) {
    if (!state_.current_station) {
      if (forced) show_toast("Tune a station first before checking AI");
      return;
    }
    last_check_ms_ = now_ms;

    const auto& ucfg = state_.settings.uniqueness;
    const double nov = state_.acoustic.novelty_score;
    const bool is_silence = (state_.acoustic.heuristic_type == ContentType::silence);
    const bool silence_preserved = is_silence && !ucfg.silence_skip_enabled;
    const bool algo_unique =
        silence_preserved ||
        (nov >= ucfg.novelty_threshold &&
         !is_silence &&
         state_.acoustic.heuristic_type != ContentType::ad &&
         state_.acoustic.heuristic_type != ContentType::jingle &&
         state_.acoustic.heuristic_type != ContentType::repeat);

    UniquenessDecision algo_dec;
    algo_dec.is_unique = algo_unique;
    algo_dec.confidence = algo_unique ? (silence_preserved ? 0.9 : nov) : (1.0 - nov);
    algo_dec.content_type = state_.acoustic.heuristic_type;
    algo_dec.reason = algo_unique
                          ? (silence_preserved
                                 ? "Quiet pause preserved (silence auto-skip off)"
                                 : "Acoustic novelty above threshold")
                          : std::format("Low novelty ({:.0f}%) or {}", nov * 100.0,
                                        to_string(state_.acoustic.heuristic_type));
    algo_dec.source = "algorithmic";
    algo_dec.decided_epoch_ms = now_ms;

    if (forced && state_.llm_check_in_flight) {
      show_toast("AI check already in progress...");
      return;
    }

    const bool want_llm =
        (ucfg.mode == UniquenessMode::llm) ||
        (ucfg.mode == UniquenessMode::hybrid && (forced || !algo_unique || nov < 0.80)) ||
        (forced && ucfg.mode != UniquenessMode::off);
    const bool llm_ready =
        llm_configured() && llm_analyzer_.can_request(state_.settings.llm, now_ms);

    if (want_llm && !state_.llm_check_in_flight && llm_ready) {
      agent::EvaluationContext ctx;
      ctx.current_station = *state_.current_station;
      ctx.recent_tracks = recent_tracks_;
      ctx.acoustic = state_.acoustic;
      ctx.candidates = prober_.latest_results();
      ctx.active_folder_name = folder_name(ucfg.active_folder_id);
      pending_algo_fallback_ = algo_dec;
      state_.last_action_note = "AI check in progress...";
      launch_llm_check(state_.settings.llm, std::move(ctx));
      return;
    }

    if (forced) {
      const std::string verdict = algo_unique ? "Unique" : "Non-unique";
      const std::string why = !llm_ready && want_llm
                                  ? " (LLM not configured or rate-limited)"
                                  : std::string{};
      state_.last_action_note =
          std::format("Check AI: {} ({:.0f}%) — {}{}",
                      verdict,
                      algo_dec.confidence * 100.0,
                      algo_dec.reason,
                      why);
      show_toast(state_.last_action_note, 4500);
    }
    pending_algo_fallback_.reset();
    apply_decision(algo_dec, now_ms);
  }

  void apply_decision(const UniquenessDecision& dec, std::int64_t now_ms) {
    state_.last_decision = dec;
    state_.recent_decisions.push_back(dec);
    if (state_.recent_decisions.size() > 12) {
      state_.recent_decisions.erase(state_.recent_decisions.begin());
    }
    state_.llm_budget = llm_analyzer_.stats();

    if (state_.current_station) {
      const auto sw = policy_.evaluate(state_.settings.uniqueness,
                                       state_.current_station->id,
                                       state_.current_track.raw_title,
                                       dec,
                                       prober_.latest_results(),
                                       now_ms);
      if (sw.should_switch && sw.target_station_id) {
        if (const auto* next = find_station(*sw.target_station_id)) {
          const std::string from_id = state_.current_station->id;
          policy_.record_switch(from_id, next->id, now_ms);
          show_toast("Auto-switched to " + next->name + " (" + sw.reason + ")");
          start_station(*next, false, now_ms);
        }
      }
    }
    dirty_ = true;
  }

  void switch_to_best_unique(std::int64_t now_ms) {
    const auto candidates = prober_.latest_results();
    const std::string cur_id = state_.current_station ? state_.current_station->id : std::string{};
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
    const auto folder_list = stations_in_folder(state_.settings.uniqueness.active_folder_id);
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

  void handle_directory_search(const req::SearchDirectory& req_msg) {
    const std::string order = req_msg.order.empty() ? std::string("votes") : req_msg.order;
    const std::int32_t page_size = req_msg.limit > 0 ? req_msg.limit : 40;
    const std::int32_t offset = req_msg.append
                                    ? static_cast<std::int32_t>(state_.directory_results.size())
                                    : 0;

    directory::SearchFilter f;
    f.query = req_msg.query;
    f.country = req_msg.country;
    f.country_code = req_msg.country_code;
    f.language = req_msg.language;
    f.tag = req_msg.tag;
    f.codec = req_msg.codec;
    f.bitrate_min = req_msg.bitrate_min;
    f.votes_min = req_msg.votes_min;
    f.https_only = req_msg.https_only;
    f.order = order;
    f.limit = page_size;
    f.offset = offset;
    f.reverse = (f.order != "name");

    if (!state_.catalog_stations.empty()) {
      // Cancel any in-flight remote search so stale network responses cannot
      // overwrite the local catalog slice.
      if (directory_worker_.joinable()) {
        directory_worker_.request_stop();
        directory_worker_.join();
      }
      {
        std::scoped_lock lock(async_mu_);
        pending_directory_.reset();
      }
      // Local filtering clamps limit to [1, 1000], so request one extra row
      // beyond the page size to detect whether another page exists.
      directory::SearchFilter page_filter = f;
      page_filter.offset = offset;
      page_filter.limit = std::min<std::int32_t>(1000, page_size + 1);
      auto page = directory::filter_catalog_local(state_.catalog_stations, page_filter);
      const bool has_more = static_cast<std::int32_t>(page.size()) > page_size;
      if (has_more) {
        page.resize(static_cast<std::size_t>(page_size));
      }
      if (req_msg.append) {
        std::unordered_set<std::string> seen;
        seen.reserve(state_.directory_results.size() + page.size());
        for (const auto& s : state_.directory_results) seen.insert(s.id);
        for (auto& s : page) {
          if (seen.insert(s.id).second) {
            state_.directory_results.push_back(std::move(s));
          }
        }
      } else {
        state_.directory_results = std::move(page);
      }
      state_.directory_has_more = has_more;
      state_.directory_loading = false;
      state_.directory_error.clear();
      dirty_ = true;
      return;
    }

    state_.directory_loading = true;
    state_.directory_error.clear();
    dirty_ = true;
    const std::string mirror = state_.settings.directory_mirror;
    const bool append = req_msg.append;
    if (directory_worker_.joinable()) {
      directory_worker_.request_stop();
      directory_worker_.join();
    }
    {
      std::scoped_lock lock(async_mu_);
      pending_directory_.reset();
      pending_directory_append_ = append;
      pending_directory_limit_ = page_size;
    }
    directory_worker_ = std::jthread([this, f, mirror, append](std::stop_token stop) {
      auto res = directory::search_stations(f, mirror, stop);
      std::scoped_lock lock(async_mu_);
      pending_directory_ = std::move(res);
      pending_directory_append_ = append;
    });
  }

  void launch_directory_facets() {
    if (facets_in_flight_ || facets_loaded_) {
      return;
    }
    if (!state_.directory_countries.empty() || !state_.directory_languages.empty() ||
        !state_.directory_tags.empty()) {
      facets_loaded_ = true;
      return;
    }
    facets_in_flight_ = true;
    const std::string mirror = state_.settings.directory_mirror;
    if (facets_worker_.joinable()) {
      facets_worker_.request_stop();
      facets_worker_.join();
    }
    facets_worker_ = std::jthread([this, mirror](std::stop_token stop) {
      DirectoryFacetsPayload payload;
      auto countries = directory::fetch_countries(mirror, stop);
      if (!stop.stop_requested()) {
        if (countries) {
          payload.countries = std::move(*countries);
        } else {
          payload.error = countries.error();
        }
      }
      if (!stop.stop_requested()) {
        auto languages = directory::fetch_languages(mirror, stop);
        if (languages) {
          payload.languages = std::move(*languages);
        } else if (payload.error.empty()) {
          payload.error = languages.error();
        }
      }
      if (!stop.stop_requested()) {
        auto tags = directory::fetch_tags(mirror, stop);
        if (tags) {
          payload.tags = std::move(*tags);
        } else if (payload.error.empty()) {
          payload.error = tags.error();
        }
      }
      std::scoped_lock lock(async_mu_);
      pending_facets_ = std::move(payload);
    });
  }

  static void catalog_progress_callback(std::int32_t fetched_so_far, void* user) {
    auto* counter = static_cast<std::atomic<std::int32_t>*>(user);
    if (counter != nullptr) {
      counter->store(fetched_so_far, std::memory_order_relaxed);
    }
  }

  void start_catalog_boot() {
    if (catalog_booted_) {
      return;
    }
    catalog_booted_ = true;
    if (catalog_boot_in_flight_) {
      return;
    }
    catalog_boot_in_flight_ = true;
    const auto cache_path = directory::default_catalog_cache_path();
    if (catalog_boot_worker_.joinable()) {
      catalog_boot_worker_.request_stop();
      catalog_boot_worker_.join();
    }
    catalog_boot_worker_ = std::jthread([this, cache_path](std::stop_token stop) {
      CatalogCacheResult res;
      if (stop.stop_requested()) {
        res.cache_stale = false;
        std::scoped_lock lock(async_mu_);
        pending_catalog_cache_ = std::move(res);
        return;
      }
      res.loaded = directory::load_cached_catalog(cache_path);
      res.cache_stale = directory::catalog_cache_is_stale(cache_path, 24);
      std::scoped_lock lock(async_mu_);
      pending_catalog_cache_ = std::move(res);
    });
  }

  void launch_catalog_refresh() {
    if (state_.catalog_syncing) {
      show_toast("Catalog sync already in progress");
      return;
    }
    state_.catalog_syncing = true;
    state_.catalog_progress = 0;
    state_.catalog_error.clear();
    catalog_progress_atomic_.store(0, std::memory_order_relaxed);
    state_.catalog_updated_ms = now_epoch_ms();
    dirty_ = true;

    const std::string mirror = state_.settings.directory_mirror;
    if (catalog_worker_.joinable()) {
      catalog_worker_.request_stop();
      catalog_worker_.join();
    }
    catalog_worker_ = std::jthread([this, mirror](std::stop_token stop) {
      auto res = directory::fetch_all_stations(mirror, stop,
                                               &Controller::catalog_progress_callback,
                                               &catalog_progress_atomic_);
      if (res && !stop.stop_requested() && !res->empty()) {
        (void)directory::save_cached_catalog(*res, directory::default_catalog_cache_path());
      }
      std::scoped_lock lock(async_mu_);
      pending_catalog_ = std::move(res);
    });
  }

  void launch_directory_top(bool by_votes) {
    state_.directory_loading = true;
    state_.directory_error.clear();
    state_.directory_has_more = false;
    dirty_ = true;
    const std::string mirror = state_.settings.directory_mirror;
    if (directory_worker_.joinable()) {
      directory_worker_.request_stop();
      directory_worker_.join();
    }
    {
      std::scoped_lock lock(async_mu_);
      pending_directory_.reset();
      pending_directory_append_ = false;
      pending_directory_limit_ = 40;
    }
    directory_worker_ = std::jthread([this, by_votes, mirror](std::stop_token stop) {
      auto res = by_votes ? directory::fetch_top_voted(40, mirror, stop)
                          : directory::fetch_top_clicked(40, mirror, stop);
      std::scoped_lock lock(async_mu_);
      pending_directory_ = std::move(res);
      pending_directory_append_ = false;
    });
  }

  void launch_llm_check(LlmConfig cfg, agent::EvaluationContext ctx) {
    state_.llm_check_in_flight = true;
    state_.last_action_note = "AI check in progress...";
    dirty_ = true;
    llm_worker_ = std::jthread([this, cfg = std::move(cfg), ctx = std::move(ctx)](std::stop_token stop) {
      auto res = llm_analyzer_.evaluate(cfg, ctx, stop);
      std::scoped_lock lock(async_mu_);
      pending_llm_ = std::move(res);
    });
  }

  void poll_async_workers(std::int64_t now_ms) {
    std::optional<std::expected<std::vector<Station>, std::string>> dir_done;
    bool dir_append = false;
    std::int32_t dir_limit = 40;
    std::optional<std::expected<UniquenessDecision, std::string>> llm_done;
    std::optional<AudioIdResult> aid_done;
    std::optional<CatalogCacheResult> cache_done;
    std::optional<std::expected<std::vector<Station>, std::string>> catalog_done;
    std::optional<DirectoryFacetsPayload> facets_done;
    {
      std::scoped_lock lock(async_mu_);
      if (pending_directory_) {
        dir_done = std::move(*pending_directory_);
        pending_directory_.reset();
        dir_append = pending_directory_append_;
        dir_limit = pending_directory_limit_;
      }
      if (pending_llm_) {
        llm_done = std::move(*pending_llm_);
        pending_llm_.reset();
      }
      if (pending_audio_id_) {
        aid_done = std::move(*pending_audio_id_);
        pending_audio_id_.reset();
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
    }
    if (cache_done) {
      catalog_boot_in_flight_ = false;
      if (cache_done->loaded && !cache_done->loaded->empty()) {
        state_.catalog_stations = std::move(*cache_done->loaded);
        state_.catalog_progress = static_cast<std::int32_t>(state_.catalog_stations.size());
        state_.catalog_updated_ms = now_ms;
        state_.catalog_error.clear();
        dirty_ = true;
      }
      if (cache_done->cache_stale && !state_.catalog_syncing) {
        launch_catalog_refresh();
      }
    }
    if (catalog_done) {
      state_.catalog_syncing = false;
      if (*catalog_done) {
        state_.catalog_stations = std::move(**catalog_done);
        state_.catalog_progress = static_cast<std::int32_t>(state_.catalog_stations.size());
        state_.catalog_error.clear();
        state_.catalog_updated_ms = now_ms;
      } else {
        state_.catalog_error = catalog_done->error();
      }
      dirty_ = true;
    }
    if (facets_done) {
      facets_in_flight_ = false;
      const bool any_loaded = !facets_done->countries.empty() ||
                              !facets_done->languages.empty() ||
                              !facets_done->tags.empty();
      facets_loaded_ = any_loaded || facets_done->error.empty();
      auto by_count_desc_country = [](const DirectoryCountry& a, const DirectoryCountry& b) {
        if (a.station_count != b.station_count) return a.station_count > b.station_count;
        return a.name < b.name;
      };
      auto by_count_desc_facet = [](const DirectoryFacet& a, const DirectoryFacet& b) {
        if (a.station_count != b.station_count) return a.station_count > b.station_count;
        return a.name < b.name;
      };
      std::ranges::sort(facets_done->countries, by_count_desc_country);
      std::ranges::sort(facets_done->languages, by_count_desc_facet);
      std::ranges::sort(facets_done->tags, by_count_desc_facet);
      if (!facets_done->countries.empty()) {
        state_.directory_countries = std::move(facets_done->countries);
      }
      if (!facets_done->languages.empty()) {
        state_.directory_languages = std::move(facets_done->languages);
      }
      if (!facets_done->tags.empty()) {
        state_.directory_tags = std::move(facets_done->tags);
      }
      if (!state_.directory_countries.empty() || !state_.directory_languages.empty() ||
          !state_.directory_tags.empty()) {
        facets_loaded_ = true;
        dirty_ = true;
      }
    }
    if (dir_done) {
      state_.directory_loading = false;
      if (*dir_done) {
        const std::size_t got = (*dir_done)->size();
        if (dir_append) {
          std::unordered_set<std::string> seen;
          seen.reserve(state_.directory_results.size() + (*dir_done)->size());
          for (const auto& s : state_.directory_results) seen.insert(s.id);
          for (auto& s : **dir_done) {
            if (seen.insert(s.id).second) {
              state_.directory_results.push_back(std::move(s));
            }
          }
        } else {
          state_.directory_results = std::move(**dir_done);
        }
        state_.directory_has_more =
            (static_cast<std::int32_t>(got) >= std::max<std::int32_t>(1, dir_limit));
        state_.directory_error.clear();
      } else {
        state_.directory_error = dir_done->error();
      }
      dirty_ = true;
    }
    if (llm_done) {
      state_.llm_check_in_flight = false;
      if (*llm_done) {
        const UniquenessDecision& d = **llm_done;
        state_.last_action_note =
            std::format("AI verdict: {} ({:.0f}%, {}) — {}",
                        d.is_unique ? "Unique" : "Non-unique",
                        d.confidence * 100.0,
                        d.source.empty() ? std::string("llm") : d.source,
                        d.reason);
        show_toast(state_.last_action_note, 4500);
        pending_algo_fallback_.reset();
        apply_decision(d, now_ms);
      } else {
        state_.last_action_note = "AI fallback: " + llm_done->error();
        show_toast("AI check fallback: " + llm_done->error(), 4500);
        if (pending_algo_fallback_) {
          apply_decision(*pending_algo_fallback_, now_ms);
          pending_algo_fallback_.reset();
        }
      }
      dirty_ = true;
    }
    if (aid_done) {
      const bool automatic = audio_id_was_automatic_;
      audio_id_was_automatic_ = false;
      state_.audio_id_in_flight = false;
      state_.last_audio_id = *aid_done;
      if (aid_done->matched) {
        const std::string label =
            aid_done->artist.empty() ? aid_done->title
                                     : (aid_done->artist + " - " + aid_done->title);
        const std::string provider =
            aid_done->provider_name.empty() ? std::string(to_string(state_.settings.audio_id.provider))
                                            : aid_done->provider_name;
        state_.audio_id_status =
            std::format("Recognized: {} ({})", label, provider);
        if (state_.current_track.raw_title.empty()) {
          state_.current_track.raw_title = label;
          state_.current_track.artist = aid_done->artist;
          state_.current_track.title = aid_done->title;
          state_.current_track.updated_epoch_ms = now_ms;
          sync_background_service(
              state_.playback_state == PlaybackState::playing ||
              state_.playback_state == PlaybackState::buffering ||
              state_.playback_state == PlaybackState::connecting);
          last_track_announced_.clear();
          // Replace the placeholder history entry created on station start,
          // or append the recognized song to the track log.
          if (state_.current_station) {
            if (!state_.library.history.empty() &&
                state_.library.history.back().station_id == state_.current_station->id &&
                (state_.library.history.back().track_title == state_.current_station->name ||
                 state_.library.history.back().track_title.empty())) {
              state_.library.history.back().track_title = label;
              state_.library.history.back().played_epoch_ms = now_ms;
            } else {
              remember_history_entry(state_.current_station->id,
                                     state_.current_station->name,
                                     label,
                                     state_.acoustic.novelty_score,
                                     false,
                                     now_ms);
            }
            state_.history = state_.library.history;
            (void)config::save_library(state_.library);
          }
        }
        show_toast("Identified: " + label, 4500);
      } else if (!aid_done->error.empty()) {
        state_.audio_id_status = "Recognition error: " + aid_done->error;
        if (!automatic) show_toast("Audio ID error: " + aid_done->error, 4500);
      } else {
        state_.audio_id_status = "No matching song found — waiting for next track";
        if (!automatic) show_toast("No matching song found");
      }
      dirty_ = true;
    }
    poll_translation_results(now_ms);
  }

  struct MetadataTranslationResult {
    std::string key;
    std::string target_language;
    std::string orig_station_name;
    std::string orig_track_title;
    std::string station_name;
    std::string track_title;
    std::string error;
    std::uint64_t generation = 0;
  };

  struct StreamTranslationResult {
    std::string transcript;
    std::string translation;
    std::string error;
    std::uint64_t generation = 0;
  };

  [[nodiscard]] static std::string format_clock(std::int32_t sec) {
    if (sec < 0) sec = 0;
    return std::format("{:02d}:{:02d}", sec / 60, sec % 60);
  }

  void clear_translation_state() {
    state_.translated_station_name.clear();
    state_.translated_track_title.clear();
    state_.metadata_translation_status.clear();
    state_.stream_transcript.clear();
    state_.stream_translation.clear();
    state_.translation_status.clear();
    state_.translation_in_flight = false;
    last_metadata_translation_key_.clear();
    last_stream_capture_ms_ = 0;
    dirty_ = true;
  }

  void clear_stream_translation(std::string status) {
    ++stream_translation_generation_;
    state_.stream_transcript.clear();
    state_.stream_translation.clear();
    state_.translation_status = std::move(status);
    state_.translation_in_flight = false;
    last_stream_capture_ms_ = 0;
    if (stream_translation_worker_.joinable()) {
      stream_translation_worker_.request_stop();
    }
    dirty_ = true;
  }

  void cancel_translation_workers() {
    if (metadata_translation_worker_.joinable()) {
      metadata_translation_worker_.request_stop();
    }
    if (stream_translation_worker_.joinable()) {
      stream_translation_worker_.request_stop();
    }
    std::scoped_lock lock(translation_mu_);
    pending_metadata_translation_.reset();
    pending_stream_translation_.reset();
    metadata_worker_running_.store(false, std::memory_order_release);
    stream_worker_running_.store(false, std::memory_order_release);
  }

  void reset_translation_for_station_change(std::int64_t now_ms) {
    ++translation_generation_;
    ++stream_translation_generation_;
    state_.translated_station_name.clear();
    state_.translated_track_title.clear();
    state_.metadata_translation_status.clear();
    state_.stream_transcript.clear();
    state_.stream_translation.clear();
    state_.translation_in_flight = false;
    state_.translation_status.clear();
    last_metadata_translation_key_.clear();
    last_stream_capture_ms_ = 0;
    if (stream_translation_worker_.joinable()) {
      stream_translation_worker_.request_stop();
    }
    if (state_.settings.translation.enabled && state_.settings.translation.translate_metadata) {
      schedule_metadata_translation(now_ms, true);
    } else if (!state_.settings.translation.enabled) {
      state_.metadata_translation_status = "Translation is off (configure in Settings > Translation)";
    }
  }

  void schedule_metadata_translation(std::int64_t now_ms, bool force) {
    (void)now_ms;
    const auto& tcfg = state_.settings.translation;
    if (!tcfg.enabled || !tcfg.translate_metadata) {
      state_.translated_station_name.clear();
      state_.translated_track_title.clear();
      state_.metadata_translation_status.clear();
      last_metadata_translation_key_.clear();
      return;
    }
    if (!state_.current_station) {
      state_.translated_station_name.clear();
      state_.translated_track_title.clear();
      return;
    }
    if (!llm_configured()) {
      state_.metadata_translation_status = "Translation: configure LLM API or local server";
      return;
    }
    const std::string station_name = state_.current_station->name;
    const std::string track_title = state_.current_track.raw_title;
    if (station_name.empty() && track_title.empty()) {
      return;
    }
    const std::string key = tcfg.target_language + "|" + state_.current_station->id + "|" +
                            station_name + "|" + track_title;
    if (!force && key == last_metadata_translation_key_) {
      return;
    }
    last_metadata_translation_key_ = key;
    if (metadata_worker_running_.load(std::memory_order_acquire)) {
      pending_metadata_translation_key_ = key;
      return;
    }
    if (metadata_translation_worker_.joinable()) {
      metadata_translation_worker_.join();
    }
    const std::string cached_station = lookup_metadata_cache(station_name, tcfg.target_language);
    const std::string cached_track = lookup_metadata_cache(track_title, tcfg.target_language);
    if (!station_name.empty() && cached_station.empty() &&
        !track_title.empty() && cached_track.empty()) {
      // Both need translation.
    } else if (station_name.empty() || !cached_station.empty()) {
      if (!track_title.empty() && cached_track.empty()) {
        // only title needed
      }
    }
    if ((station_name.empty() || !cached_station.empty()) &&
        (track_title.empty() || !cached_track.empty())) {
      state_.translated_station_name = station_name.empty() ? std::string{} : cached_station;
      state_.translated_track_title = track_title.empty() ? std::string{} : cached_track;
      state_.metadata_translation_status = "Metadata translated";
      dirty_ = true;
      return;
    }
    const LlmConfig cfg = state_.settings.llm;
    const std::string lang = tcfg.target_language;
    const double temp = tcfg.temperature;
    const std::uint64_t gen = ++translation_generation_;
    metadata_worker_running_.store(true, std::memory_order_release);
    state_.metadata_translation_status = "Translating metadata...";
    dirty_ = true;
    metadata_translation_worker_ = std::jthread(
        [this, cfg, lang, temp, station_name, track_title, cached_station, cached_track, key, gen](
            std::stop_token stop) {
          MetadataTranslationResult res;
          res.key = key;
          res.target_language = lang;
          res.orig_station_name = station_name;
          res.orig_track_title = track_title;
          res.generation = gen;
          if (!station_name.empty()) {
            if (!cached_station.empty()) {
              res.station_name = cached_station;
            } else {
              auto tr = translate::translate_text(cfg, station_name, lang, stop, temp);
              if (!tr) {
                if (!stop.stop_requested()) res.error = tr.error();
              } else {
                res.station_name = *tr;
              }
            }
          }
          if (!stop.stop_requested() && !track_title.empty()) {
            if (!cached_track.empty()) {
              res.track_title = cached_track;
            } else {
              auto tr = translate::translate_text(cfg, track_title, lang, stop, temp);
              if (!tr) {
                if (!stop.stop_requested() && res.error.empty()) res.error = tr.error();
              } else {
                res.track_title = *tr;
              }
            }
          }
          {
            std::scoped_lock lock(translation_mu_);
            pending_metadata_translation_ = std::move(res);
          }
          metadata_worker_running_.store(false, std::memory_order_release);
        });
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

  void poll_translation_results(std::int64_t now_ms) {
    std::optional<MetadataTranslationResult> meta_done;
    std::optional<StreamTranslationResult> stream_done;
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
    const auto& tcfg = state_.settings.translation;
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
          (state_.current_station ? state_.current_station->id : std::string{}) + "|" +
          (state_.current_station ? state_.current_station->name : std::string{}) + "|" +
          state_.current_track.raw_title;
      if (meta_done->generation == translation_generation_ && meta_done->key == current_key &&
          tcfg.enabled && tcfg.translate_metadata && state_.current_station) {
        if (!meta_done->error.empty()) {
          state_.metadata_translation_status =
              "Metadata translation error: " + meta_done->error;
        } else {
          state_.translated_station_name = meta_done->station_name;
          state_.translated_track_title = meta_done->track_title;
          state_.metadata_translation_status = "Metadata translated";
        }
        dirty_ = true;
      }
      if (!pending_metadata_translation_key_.empty()) {
        pending_metadata_translation_key_.clear();
        if (meta_done->key != current_key && tcfg.enabled && tcfg.translate_metadata) {
          last_metadata_translation_key_.clear();
          schedule_metadata_translation(now_ms, true);
        }
      }
    }
    if (metadata_translation_worker_.joinable() &&
        !metadata_worker_running_.load(std::memory_order_acquire)) {
      metadata_translation_worker_.join();
    }
    if (meta_done && state_.translation_status.empty() && tcfg.enabled && tcfg.translate_stream &&
        state_.playback_state == PlaybackState::playing) {
      state_.translation_status = "Listening for speech...";
    }
    if (stream_done) {
      if (state_.translation_in_flight) {
        state_.translation_in_flight = false;
      }
      if (stream_done->generation == stream_translation_generation_ && tcfg.enabled &&
          tcfg.translate_stream) {
        if (!stream_done->error.empty()) {
          state_.translation_status = "Stream translation error: " + stream_done->error;
        } else if (stream_done->transcript.empty()) {
          state_.translation_status = "No speech detected in recent audio";
        } else {
          state_.stream_transcript = stream_done->transcript;
          state_.stream_translation = stream_done->translation;
          state_.translation_status = "Stream translated";
        }
        dirty_ = true;
      }
    }
    if (stream_translation_worker_.joinable() &&
        !stream_worker_running_.load(std::memory_order_acquire)) {
      stream_translation_worker_.join();
    }
  }

  void tick_translation(std::int64_t now_ms) {
    const auto& tcfg = state_.settings.translation;
    if (!tcfg.enabled) {
      if (state_.translation_in_flight) {
        state_.translation_in_flight = false;
      }
      return;
    }
    if (!tcfg.translate_stream) {
      if (!state_.stream_transcript.empty() || !state_.stream_translation.empty() ||
          !state_.translation_status.empty()) {
        clear_stream_translation("");
      }
      return;
    }
    if (state_.playback_state != PlaybackState::playing || !state_.current_station) {
      if (!state_.stream_transcript.empty() || !state_.stream_translation.empty() ||
          !state_.translation_status.empty()) {
        clear_stream_translation("Play a station to translate speech");
      }
      return;
    }
    if (stream_worker_running_.load(std::memory_order_acquire) || state_.translation_in_flight) {
      return;
    }
    if (state_.translation_status.empty()) {
      state_.translation_status = "Listening for speech...";
    }
    const std::int32_t chunk = std::clamp<std::int32_t>(tcfg.chunk_seconds, 4, 10);
    const std::int64_t interval_ms = static_cast<std::int64_t>(chunk) * 1000LL;
    if (last_stream_capture_ms_ > 0 && now_ms - last_stream_capture_ms_ < interval_ms) {
      return;
    }
    last_stream_capture_ms_ = now_ms;
    std::int32_t sample_rate = 16000;
    std::vector<float> pcm = engine_.capture_recent_mono_pcm(chunk, sample_rate);
    if (pcm.empty()) {
      return;
    }
    double sum_sq = 0.0;
    for (const float v : pcm) sum_sq += static_cast<double>(v) * v;
    const double rms = std::sqrt(sum_sq / static_cast<double>(pcm.size()));
    if (rms < 0.0008) {
      if (state_.acoustic.heuristic_type == ContentType::silence && !state_.translation_in_flight) {
        state_.translation_status = "Listening for speech...";
      }
      return;
    }
    if (llm_configured() == false && tcfg.stt_base_url.empty()) {
      state_.translation_status = "Stream translation: configure STT and LLM settings";
      return;
    }
    const TranslationConfig tcopy = tcfg;
    const LlmConfig lcopy = state_.settings.llm;
    const std::uint64_t gen = ++stream_translation_generation_;
    stream_worker_running_.store(true, std::memory_order_release);
    state_.translation_in_flight = true;
    state_.translation_status = "Transcribing & translating speech...";
    dirty_ = true;
    if (stream_translation_worker_.joinable()) {
      stream_translation_worker_.join();
    }
    stream_translation_worker_ = std::jthread(
        [this, tcopy, lcopy, pcm = std::move(pcm), sample_rate, gen](std::stop_token stop) {
          StreamTranslationResult res;
          res.generation = gen;
          auto tr = translate::transcribe_wav(tcopy, lcopy, pcm, sample_rate, stop);
          if (!tr) {
            if (!stop.stop_requested()) res.error = tr.error();
          } else {
            res.transcript = *tr;
            if (!res.transcript.empty() && !stop.stop_requested()) {
              auto translated =
                  translate::translate_text(lcopy, res.transcript, tcopy.target_language,
                                            stop, tcopy.temperature);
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

  void begin_recording(std::int64_t now_ms, std::int32_t override_duration_sec = -1) {
    const auto dir = recordings::recordings_dir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::string filename = std::format("radio-{}.wav", now_ms);
    const std::string path = (dir / filename).string();
    const std::int32_t raw_dur =
        (override_duration_sec >= 0) ? override_duration_sec
                                     : state_.settings.audio.record_duration_sec;
    const std::int32_t duration = (raw_dur <= 0) ? 0 : std::clamp<std::int32_t>(raw_dur, 1, 86400);
    if (!engine_.start_recording(path, duration)) {
      state_.recording_active = false;
      state_.recording_status = "Recording failed to start";
      show_toast("Recording failed: could not open file", 4000);
      dirty_ = true;
      return;
    }
    recording_limit_sec_ = duration;
    state_.recording_active = true;
    state_.recording_elapsed_sec = 0;
    state_.recording_path = path;
    if (duration == 0) {
      state_.recording_status = std::format("Recording {} (Unlimited)", filename);
      show_toast("Recording started (Unlimited)", 4000);
    } else {
      state_.recording_status = std::format("Recording {} (limit {})",
                                            filename, format_clock(duration));
      show_toast(std::format("Recording started (up to {})", format_clock(duration)), 4000);
    }
    dirty_ = true;
  }

  void finish_recording(std::int64_t now_ms, bool notify) {
    (void)now_ms;
    const bool was_active = state_.recording_active || engine_.is_recording();
    const std::string path = engine_.recording_path();
    const std::string final_path = path.empty() ? state_.recording_path : path;
    if (was_active) {
      engine_.stop_recording();
    }
    state_.recording_active = false;
    state_.recording_elapsed_sec = 0;
    if (was_active && !final_path.empty()) {
      const std::string name = std::filesystem::path(final_path).filename().string();
      state_.recording_path = final_path;
      state_.recording_status = "Saved recording: " + name;
      refresh_recordings_list();
      if (notify) {
        show_toast("Recording saved: " + name, 4500);
      }
    }
    dirty_ = true;
  }

  void tick_recording(std::int64_t now_ms) {
    if (!state_.recording_active) {
      return;
    }
    if (!engine_.is_recording()) {
      finish_recording(now_ms, true);
      return;
    }
    const std::int32_t elapsed = engine_.recording_elapsed_sec();
    if (elapsed != state_.recording_elapsed_sec) {
      state_.recording_elapsed_sec = elapsed;
      const std::string name = std::filesystem::path(state_.recording_path).filename().string();
      if (recording_limit_sec_ <= 0) {
        state_.recording_status =
            std::format("Recording {} ({} / Unlimited)", name, format_clock(elapsed));
      } else {
        state_.recording_status =
            std::format("Recording {} ({}/{})", name, format_clock(elapsed),
                        format_clock(recording_limit_sec_));
      }
      dirty_ = true;
    }
  }

  void stop_playback(std::int64_t now_ms) {
    finish_recording(now_ms, true);
    state_.playing_recording_path.clear();
    dismiss_active_alarm(false);
    engine_.stop();
    prober_.stop();
    state_.playback_state = PlaybackState::stopped;
    state_.playback_detail = "Stopped";
    ++translation_generation_;
    if (metadata_translation_worker_.joinable()) {
      metadata_translation_worker_.request_stop();
    }
    state_.translated_station_name.clear();
    state_.translated_track_title.clear();
    state_.metadata_translation_status.clear();
    last_metadata_translation_key_.clear();
    pending_metadata_translation_key_.clear();
    clear_stream_translation("Stopped");
    sync_background_service(false);
    dirty_ = true;
  }

  void poll_media_commands(std::int64_t now_ms) {
    for (;;) {
      const platform::MediaCommand cmd = platform::take_media_command();
      if (cmd == platform::MediaCommand::none) break;
      if (cmd == platform::MediaCommand::toggle_play_pause) {
        const bool active = state_.playback_state == PlaybackState::playing ||
                            state_.playback_state == PlaybackState::connecting ||
                            state_.playback_state == PlaybackState::buffering;
        if (active) {
          stop_playback(now_ms);
        } else if (state_.current_station) {
          start_station(*state_.current_station, true, now_ms);
        } else if (!state_.library.saved_stations.empty()) {
          start_station(state_.library.saved_stations.front(), true, now_ms);
        }
      } else if (cmd == platform::MediaCommand::next_station) {
        switch_station_relative(1, now_ms);
      } else if (cmd == platform::MediaCommand::previous_station) {
        switch_station_relative(-1, now_ms);
      } else if (cmd == platform::MediaCommand::stop) {
        stop_playback(now_ms);
      } else if (cmd == platform::MediaCommand::play) {
        const bool active = state_.playback_state == PlaybackState::playing ||
                            state_.playback_state == PlaybackState::connecting ||
                            state_.playback_state == PlaybackState::buffering;
        if (!active) {
          if (state_.current_station) {
            start_station(*state_.current_station, true, now_ms);
          } else if (!state_.library.saved_stations.empty()) {
            start_station(state_.library.saved_stations.front(), true, now_ms);
          }
        }
      }
    }
  }

  void shuffle_station(std::int64_t now_ms) {
    std::vector<Station> list = stations_in_folder(state_.settings.uniqueness.active_folder_id);
    if (list.size() <= 1) {
      list = state_.library.saved_stations;
    }
    if (list.empty()) {
      show_toast("No stations available to shuffle");
      return;
    }
    if (list.size() == 1) {
      start_station(list.front(), true, now_ms);
      show_toast("Playing " + list.front().name);
      return;
    }
    const std::string cur_id = state_.current_station ? state_.current_station->id : std::string{};
    std::vector<std::size_t> candidates;
    candidates.reserve(list.size());
    for (std::size_t i = 0; i < list.size(); ++i) {
      if (list[i].id != cur_id) candidates.push_back(i);
    }
    if (candidates.empty()) candidates.push_back(0);
    std::mt19937_64 rng(static_cast<std::uint64_t>(now_ms) ^
                        static_cast<std::uint64_t>(shuffle_counter_++ * 0x9e3779b97f4a7c15ULL));
    std::uniform_int_distribution<std::size_t> dist(0, candidates.size() - 1);
    const Station target = list[candidates[dist(rng)]];
    start_station(target, true, now_ms);
    show_toast("Shuffled to " + target.name);
  }

  void switch_station_relative(int delta, std::int64_t now_ms) {
    std::vector<Station> list = stations_in_folder(state_.settings.uniqueness.active_folder_id);
    if (list.size() <= 1) {
      list = state_.library.saved_stations;
    }
    if (list.empty()) {
      show_toast("No stations available to switch");
      return;
    }
    const std::string cur_id = state_.current_station ? state_.current_station->id : std::string{};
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
    start_station(target, true, now_ms);
    show_toast("Switched to " + target.name);
  }

  void refresh_recordings_list() {
    state_.recordings = recordings::list_recordings(recordings::recordings_dir());
    dirty_ = true;
  }

  void apply_restored_backup(const FullBackup& backup) {
    state_.settings = backup.settings;
    state_.library = backup.library;
    if (state_.library.folders.empty()) {
      state_.library.folders.push_back(FavoriteFolder{.id = "default", .name = "Favorites"});
    }
    state_.selected_folder_id = state_.library.folders.front().id;
    state_.history = state_.library.history;
    if (!state_.settings.last_station_id.empty()) {
      if (const auto* st = find_station(state_.settings.last_station_id)) {
        state_.current_station = *st;
      }
    } else if (!state_.library.saved_stations.empty()) {
      state_.current_station = state_.library.saved_stations.front();
    }
    ++state_.settings_reset_epoch;
    refresh_theme();
    engine_.set_buffer_ms(state_.settings.audio.buffer_ms);
    engine_.set_auto_reconnect(state_.settings.audio.auto_reconnect);
    apply_engine_volume();
    apply_engine_fx();
    engine_.set_muted(state_.settings.audio.muted);
    platform::set_keep_screen_on(state_.settings.audio.keep_screen_on);
    announcer_.configure(state_.settings.tts);
    vault_.set_max_blocks(static_cast<std::size_t>(
        std::max<std::int32_t>(100, state_.settings.uniqueness.max_fingerprint_blocks)));
    restart_prober();
    (void)config::save_settings(state_.settings);
    (void)config::save_library(state_.library);
    show_toast(std::format("Restored backup ({} stations, {} folders, {} alarms)",
                           state_.library.saved_stations.size(),
                           state_.library.folders.size(),
                           state_.library.alarms.size()),
               4500);
  }

  [[nodiscard]] bool has_enabled_schedules() const noexcept {
    for (const auto& a : state_.library.alarms) {
      if (a.enabled) return true;
    }
    for (const auto& r : state_.library.scheduled_recordings) {
      if (r.enabled) return true;
    }
    return false;
  }

  void trigger_alarm_now(const AlarmItem& alarm, std::int64_t now_ms) {
    alarm_snooze_until_ms_ = 0;
    state_.alarm_ringing = true;
    state_.active_alarm_label =
        alarm.label.empty() ? std::string("Radio Alarm") : alarm.label;
    active_alarm_station_id_ = alarm.station_id;
    active_alarm_triggered_ms_ = now_ms;
    active_alarm_fade_sec_ = std::clamp<std::int32_t>(alarm.fade_in_sec, 0, 300);
    active_alarm_snooze_min_ = std::clamp<std::int32_t>(alarm.snooze_minutes, 1, 60);
    active_alarm_chime_started_ = false;

    state_.settings.audio.muted = false;
    engine_.set_muted(false);
    const Station* st = find_station(alarm.station_id);
    if (st == nullptr && state_.current_station) st = &(*state_.current_station);
    if (st == nullptr && !state_.library.saved_stations.empty()) {
      st = &state_.library.saved_stations.front();
    }
    if (st != nullptr) {
      const Station copy = *st;
      start_station(copy, true, now_ms);
    } else {
      active_alarm_chime_started_ = true;
      engine_.play_alarm_chime(state_.active_alarm_label);
    }
    if (active_alarm_fade_sec_ > 0) {
      engine_.set_volume(static_cast<float>(compute_engine_gain() * 0.05));
    }
    show_toast("Alarm ringing: " + state_.active_alarm_label, 5000);
    dirty_ = true;
  }

  void dismiss_active_alarm(bool stop_audio) {
    const bool was_ringing = state_.alarm_ringing || alarm_snooze_until_ms_ > 0;
    state_.alarm_ringing = false;
    state_.active_alarm_label.clear();
    alarm_snooze_until_ms_ = 0;
    active_alarm_chime_started_ = false;
    if (was_ringing) {
      apply_engine_volume();
      if (stop_audio) {
        engine_.stop();
        state_.playback_state = PlaybackState::stopped;
        state_.playback_detail = "Stopped";
        sync_background_service(false);
      }
      dirty_ = true;
    }
  }

  void tick_alarms_and_schedules(std::int64_t now_ms) {
    if (alarm_snooze_until_ms_ > 0 && now_ms >= alarm_snooze_until_ms_) {
      AlarmItem snoozed;
      snoozed.label = state_.active_alarm_label.empty() ? "Snoozed Alarm" : state_.active_alarm_label;
      snoozed.station_id = active_alarm_station_id_;
      snoozed.fade_in_sec = active_alarm_fade_sec_;
      snoozed.snooze_minutes = active_alarm_snooze_min_;
      trigger_alarm_now(snoozed, now_ms);
    }

    if (state_.alarm_ringing) {
      const std::int64_t elapsed = std::max<std::int64_t>(0, now_ms - active_alarm_triggered_ms_);
      if (active_alarm_fade_sec_ > 0) {
        const double factor = scheduler::alarm_fade_factor(elapsed, active_alarm_fade_sec_);
        engine_.set_volume(static_cast<float>(compute_engine_gain() * factor));
      }
      // If the online radio stream failed to reach playing state within 10s,
      // seamlessly fall back to the built-in synthesized alarm chime so the
      // user never misses an alarm due to an offline network.
      if (!active_alarm_chime_started_ && elapsed >= 10000 &&
          state_.playback_state != PlaybackState::playing) {
        active_alarm_chime_started_ = true;
        engine_.play_alarm_chime(state_.active_alarm_label);
        show_toast("Stream offline — playing fallback alarm chime", 5000);
      }
    }

    if (now_ms - last_schedule_poll_ms_ < 2000) return;
    last_schedule_poll_ms_ = now_ms;
    if (!has_enabled_schedules()) return;

    const auto clock = scheduler::current_local_clock();
    const auto ev = scheduler::evaluate_schedules(
        state_.library.alarms, state_.library.scheduled_recordings, clock);
    if (ev.state_modified) {
      (void)config::save_library(state_.library);
      dirty_ = true;
    }
    if (!ev.fired_alarms.empty()) {
      trigger_alarm_now(ev.fired_alarms.front(), now_ms);
    }
    if (!ev.fired_recordings.empty()) {
      const auto& rec = ev.fired_recordings.front();
      const Station* st = find_station(rec.station_id);
      if (st == nullptr && state_.current_station) st = &(*state_.current_station);
      if (st == nullptr && !state_.library.saved_stations.empty()) {
        st = &state_.library.saved_stations.front();
      }
      if (st != nullptr) {
        const Station copy = *st;
        if (!state_.current_station || state_.current_station->id != copy.id ||
            state_.playback_state != PlaybackState::playing) {
          start_station(copy, true, now_ms);
        }
        begin_recording(now_ms, rec.duration_sec);
        show_toast(std::format("Scheduled recording started: {} ({})",
                               copy.name, recordings::format_duration(rec.duration_sec)),
                   5000);
      }
    }
  }

  void tick_sleep_timer(std::int64_t now_ms) {
    if (sleep_deadline_ms_ <= 0) return;
    const std::int64_t rem_ms = sleep_deadline_ms_ - now_ms;
    if (rem_ms <= 0) {
      sleep_deadline_ms_ = 0;
      state_.sleep_remaining_sec = 0;
      engine_.stop();
      sync_background_service(false);
      apply_engine_volume();
      show_toast("Sleep timer stopped playback");
      return;
    }
    const std::int32_t rem_sec = static_cast<std::int32_t>((rem_ms + 999) / 1000);
    if (rem_sec != state_.sleep_remaining_sec) {
      state_.sleep_remaining_sec = rem_sec;
      if (state_.settings.audio.sleep_fade_out && rem_sec <= 30) {
        const double factor = static_cast<double>(rem_sec) / 30.0;
        engine_.set_volume(static_cast<float>(compute_engine_gain() * factor));
      }
      dirty_ = true;
    }
  }

  void tick_tts_ducking(std::int64_t now_ms) {
    const bool speaking = announcer_.is_speaking(now_ms);
    if (speaking != state_.tts_speaking) {
      state_.tts_speaking = speaking;
      engine_.set_ducking(speaking, static_cast<float>(state_.settings.tts.duck_ratio));
      dirty_ = true;
    }
  }

  void tick_toast_and_system_volume(std::int64_t now_ms) {
    if (toast_expires_ms_ > 0 && now_ms >= toast_expires_ms_) {
      toast_expires_ms_ = 0;
      if (!state_.toast_message.empty()) {
        state_.toast_message.clear();
        dirty_ = true;
      }
    }
    if (state_.system_volume_supported &&
        state_.settings.audio.volume_mode == VolumeControlMode::system &&
        !window_.is_volume_dragging() &&
        (now_ms - last_volume_request_ms_) >= 90 &&
        (now_ms - last_sys_vol_poll_ms_) >= 80) {
      last_sys_vol_poll_ms_ = now_ms;
      const double cur = platform::get_system_media_volume();
      if (std::fabs(cur - last_hw_volume_) > 0.015) {
        last_hw_volume_ = cur;
        state_.system_volume = cur;
        engine_.set_volume(1.0f);
        if (state_.active_tab == NavTab::now_playing) {
          window_.update_volume(cur, state_.paints, build_volume_sleep_summary());
        } else {
          dirty_ = true;
        }
      }
    }
  }

  void decode_and_play_remote_tts(const std::vector<std::uint8_t>& mp3_bytes, double volume) {
    audio::StreamDecoder dec;
    dec.reset(AudioCodec::mp3);
    dec.feed(mp3_bytes);
    const float g = static_cast<float>(std::clamp(volume, 0.0, 1.0));
    auto emit = [&](const std::vector<audio::PcmChunk>& chunks) {
      for (const auto& c : chunks) {
        if (c.samples.empty()) continue;
        std::vector<float> scaled = c.samples;
        for (float& s : scaled) s *= g;
        engine_.push_announcer_pcm(scaled, c.sample_rate, c.channels);
      }
    };
    emit(dec.decode_available());
    emit(dec.flush());
  }

  std::mutex translation_mu_;
  std::jthread metadata_translation_worker_;
  std::jthread stream_translation_worker_;
  std::atomic<bool> metadata_worker_running_{false};
  std::atomic<bool> stream_worker_running_{false};
  std::optional<MetadataTranslationResult> pending_metadata_translation_;
  std::optional<StreamTranslationResult> pending_stream_translation_;
  std::string last_metadata_translation_key_;
  std::string pending_metadata_translation_key_;
  std::uint64_t translation_generation_ = 0;
  std::uint64_t stream_translation_generation_ = 0;
  std::int64_t last_stream_capture_ms_ = 0;
  std::map<std::string, std::string> metadata_translation_cache_;

  RequestQueue requests_;
  ui::ViewState state_;
  ui::AppWindow window_;
  skiff::platform::dialogs::dialogs* dialogs_ = nullptr;
  FileDialogPurpose file_dialog_purpose_ = FileDialogPurpose::playlist;
  SaveDialogPurpose save_dialog_purpose_ = SaveDialogPurpose::playlist_m3u;
  std::int64_t last_schedule_poll_ms_ = 0;
  std::string active_alarm_station_id_;
  std::int64_t active_alarm_triggered_ms_ = 0;
  std::int32_t active_alarm_fade_sec_ = 20;
  std::int32_t active_alarm_snooze_min_ = 5;
  std::int64_t alarm_snooze_until_ms_ = 0;
  bool active_alarm_chime_started_ = false;

  audio::RadioEngine engine_;
  std::mutex dsp_mu_;
  std::vector<PcmTapChunk> pcm_queue_;
  dsp::AcousticAnalyzer analyzer_;
  std::optional<dsp::AnalysisWindow> latest_window_;
  fingerprint::FingerprintVault vault_;
  agent::LlmAnalyzer llm_analyzer_;
  probe::BackgroundProber prober_;
  autoswitch::AutoSwitchPolicy policy_;
  tts::Announcer announcer_;

  std::mutex event_mu_;
  std::optional<PlaybackState> pending_state_;
  std::string pending_detail_;
  std::optional<TrackMeta> pending_meta_;

  std::mutex async_mu_;
  std::jthread directory_worker_;
  std::jthread llm_worker_;
  std::jthread audio_id_worker_;
  std::jthread catalog_boot_worker_;
  std::jthread catalog_worker_;
  std::jthread facets_worker_;
  std::optional<std::expected<std::vector<Station>, std::string>> pending_directory_;
  bool pending_directory_append_ = false;
  std::int32_t pending_directory_limit_ = 40;
  std::optional<std::expected<UniquenessDecision, std::string>> pending_llm_;
  std::optional<AudioIdResult> pending_audio_id_;
  std::optional<CatalogCacheResult> pending_catalog_cache_;
  std::optional<std::expected<std::vector<Station>, std::string>> pending_catalog_;
  std::optional<DirectoryFacetsPayload> pending_facets_;
  std::atomic<std::int32_t> catalog_progress_atomic_{0};
  bool catalog_booted_ = false;
  bool catalog_boot_in_flight_ = false;
  bool facets_in_flight_ = false;
  bool facets_loaded_ = false;

  std::vector<TrackMeta> recent_tracks_;
  std::string last_track_announced_;
  std::string last_auto_id_key_;
  std::int64_t last_auto_id_attempt_ms_ = 0;
  bool audio_id_was_automatic_ = false;
  bool finalize_open_history_ = false;
  std::optional<UniquenessDecision> pending_algo_fallback_;
  std::int64_t last_check_ms_ = 0;
  std::int64_t last_ui_sync_ms_ = 0;
  std::int64_t last_sys_vol_poll_ms_ = 0;
  std::int64_t last_volume_request_ms_ = -1000000;
  double last_hw_volume_ = 0.85;
  std::int64_t sleep_deadline_ms_ = 0;
  std::int32_t recording_limit_sec_ = 300;
  std::uint64_t shuffle_counter_ = 1;
  std::int64_t toast_expires_ms_ = 0;
  std::int64_t settings_save_due_ms_ = 0;
  bool bg_service_active_ = false;
  std::string bg_last_station_;
  std::string bg_last_track_;
  bool clear_focus_requested_ = false;
  bool dirty_ = true;
};

}  // namespace pradio::app
