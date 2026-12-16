// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.app.controller;

import std;
import skiff.platform.dialogs;
import pradio.core;
import pradio.config;
import pradio.theme;
import pradio.theme.palette;
import pradio.playlist;
import pradio.directory;
import pradio.dsp;
import pradio.fingerprint;
import pradio.agent;
import pradio.probe;
import pradio.autoswitch;
import pradio.audio.decoder;
import pradio.audio.engine;
import pradio.tts;
import pradio.version;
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

    announcer_.configure(state_.settings.tts);
    announcer_.set_remote_audio_callback(
        [this](const std::vector<std::uint8_t>& mp3_bytes, double volume) {
          decode_and_play_remote_tts(mp3_bytes, volume);
        });

    engine_.set_callbacks(&Controller::on_pcm_tap,
                          &Controller::on_meta_update,
                          &Controller::on_state_update,
                          this);
    engine_.set_volume(static_cast<float>(state_.settings.audio.volume));
    engine_.set_muted(state_.settings.audio.muted);

    if (!state_.settings.last_station_id.empty()) {
      if (const auto* st = find_station(state_.settings.last_station_id)) {
        state_.current_station = *st;
      }
    } else if (!state_.library.saved_stations.empty()) {
      state_.current_station = state_.library.saved_stations.front();
    }
  }

  ~Controller() { shutdown(); }

  void set_dialogs(skiff::platform::dialogs::dialogs* dialogs) { dialogs_ = dialogs; }

  [[nodiscard]] ui::WindowScene& window() noexcept { return window_.scene(); }
  [[nodiscard]] int interface_scale() const noexcept { return state_.settings.appearance.ui_scale_percent; }

  void resized(float width, float height) {
    if (std::fabs(state_.viewport_width - width) > 1.0f ||
        std::fabs(state_.viewport_height - height) > 1.0f) {
      state_.viewport_width = width;
      state_.viewport_height = height;
      dirty_ = true;
    }
  }

  void import_files(std::vector<std::string> paths) {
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
    std::vector<Station> list = stations_in_folder(state_.selected_folder_id);
    const std::string m3u = playlist::export_m3u(list, folder_name(state_.selected_folder_id));
    if (const auto res = config::write_file_atomic(std::filesystem::path(path), m3u); res) {
      show_toast(std::format("Exported {} station(s) to M3U", list.size()));
    } else {
      show_toast("Export failed: " + res.error());
    }
  }

  void on_backgrounded() {
    prober_.stop();
    if (state_.settings.uniqueness.persist_fingerprints) {
      (void)vault_.save_binary(vault_path());
    }
  }

  void shutdown() {
    prober_.stop();
    directory_worker_.request_stop();
    llm_worker_.request_stop();
    engine_.stop();
    engine_.shutdown();
    announcer_.stop();
    (void)config::save_settings(state_.settings);
    (void)config::save_library(state_.library);
    if (state_.settings.uniqueness.persist_fingerprints) {
      (void)vault_.save_binary(vault_path());
    }
  }

  void tick() {
    const std::int64_t now_ms = now_epoch_ms();
    drain_requests(now_ms);
    poll_audio_and_dsp(now_ms);
    poll_async_workers(now_ms);
    tick_sleep_timer(now_ms);
    tick_tts_ducking(now_ms);
    tick_uniqueness_scheduler(now_ms);

    const bool active_viz = state_.settings.appearance.show_visualizer &&
                            state_.playback_state == PlaybackState::playing &&
                            state_.active_tab == NavTab::now_playing;
    if (dirty_) {
      state_.probe_results = prober_.latest_results();
      window_.sync(state_);
      last_ui_sync_ms_ = now_ms;
      dirty_ = false;
    } else if (active_viz && (now_ms - last_ui_sync_ms_) >= 90) {
      window_.update_visualizer(state_.acoustic.spectrum_bars, state_.paints, true);
      last_ui_sync_ms_ = now_ms;
    }
  }

private:
  [[nodiscard]] static std::filesystem::path vault_path() {
    return config::app_data_dir() / "fingerprints.bin";
  }

  void refresh_theme() {
    state_.scheme = theme::scheme_from_appearance(state_.settings.appearance);
    state_.paints = theme::make_paints(state_.settings.appearance);
  }

  void show_toast(std::string msg) {
    state_.toast_message = std::move(msg);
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
    state_.current_station = st;
    state_.current_track = TrackMeta{.station_name = st.name, .updated_epoch_ms = now_ms};
    state_.settings.last_station_id = st.id;
    state_.track_pinned = false;
    last_track_announced_.clear();

    {
      std::scoped_lock lock(dsp_mu_);
      analyzer_.reset();
      latest_window_.reset();
    }

    policy_.on_station_started(st.id, manual, now_ms);
    engine_.play(st);
    announcer_.on_station_changed(st, folder_name(state_.settings.uniqueness.active_folder_id), now_ms);
    restart_prober();
    (void)config::save_settings(state_.settings);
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
                engine_.stop();
                prober_.stop();
                state_.playback_state = PlaybackState::stopped;
                state_.playback_detail = "Stopped";
                dirty_ = true;
              },
              [&](const req::ToggleMute&) {
                state_.settings.audio.muted = !state_.settings.audio.muted;
                engine_.set_muted(state_.settings.audio.muted);
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::SetVolume& m) {
                state_.settings.audio.volume = std::clamp(m.volume, 0.0, 1.0);
                state_.settings.audio.muted = false;
                engine_.set_muted(false);
                engine_.set_volume(static_cast<float>(state_.settings.audio.volume));
                (void)config::save_settings(state_.settings);
                dirty_ = true;
              },
              [&](const req::SelectTab& m) {
                state_.active_tab = m.tab;
                if (m.tab == NavTab::explore && state_.directory_results.empty() && !state_.directory_loading) {
                  launch_directory_top(true);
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
                (void)config::save_library(state_.library);
                show_toast("Added custom station " + name);
              },
              [&](const req::SearchDirectory& m) {
                state_.explore_query = m.query;
                state_.explore_tag = m.tag;
                state_.explore_country = m.country;
                launch_directory_search(m.query, m.tag, m.country);
              },
              [&](const req::LoadTopVoted&) {
                state_.explore_tag.clear();
                launch_directory_top(true);
              },
              [&](const req::LoadTopClicked&) {
                state_.explore_tag.clear();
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
                std::scoped_lock lock(dsp_mu_);
                if (latest_window_) {
                  const std::string sid = state_.current_station ? state_.current_station->id : std::string{};
                  (void)vault_.record(*latest_window_, sid, state_.current_track.raw_title, true);
                  state_.vault_blocks = vault_.block_count();
                  state_.vault_landmarks = vault_.landmark_count();
                  show_toast("Marked current audio as heard");
                } else {
                  show_toast("Waiting for audio window to mark");
                }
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
                if (state_.current_station) {
                  const std::string txt = tts::format_announcement(
                      state_.current_track.raw_title.empty() ? state_.settings.tts.station_template
                                                             : state_.settings.tts.track_template,
                      *state_.current_station,
                      state_.current_track,
                      folder_name(state_.settings.uniqueness.active_folder_id));
                  announcer_.speak_now(txt, now_ms);
                  state_.last_announcement = txt;
                  dirty_ = true;
                }
              },
              [&](const req::SetSleepTimer& m) {
                state_.settings.audio.sleep_timer_minutes = m.minutes;
                if (m.minutes <= 0) {
                  sleep_deadline_ms_ = 0;
                  state_.sleep_remaining_sec = 0;
                  engine_.set_volume(static_cast<float>(state_.settings.audio.volume));
                } else {
                  sleep_deadline_ms_ = now_ms + static_cast<std::int64_t>(m.minutes) * 60000LL;
                  state_.sleep_remaining_sec = m.minutes * 60;
                }
                dirty_ = true;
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
                engine_.set_volume(static_cast<float>(m.config.volume));
                engine_.set_muted(m.config.muted);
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
                (void)config::save_settings(state_.settings);
                show_toast("Saved LLM API settings");
              },
              [&](const req::UpdateTtsConfig& m) {
                state_.settings.tts = m.config;
                announcer_.configure(m.config);
                (void)config::save_settings(state_.settings);
                show_toast("Saved Announcer settings");
              },
              [&](const req::SelectSettingsSection& m) {
                state_.settings_section = m.section;
                dirty_ = true;
              },
              [&](const req::ImportPlaylistDialog&) {
                if (dialogs_ != nullptr) {
                  dialogs_->choose_files();
                } else {
                  show_toast("File picker unavailable on this target");
                }
              },
              [&](const req::ExportPlaylistDialog&) {
                if (dialogs_ != nullptr) {
                  dialogs_->choose_save_path("progressive-radio.m3u8");
                } else {
                  export_to_path((config::app_data_dir() / "progressive-radio.m3u8").string());
                }
              },
              [&](const req::ResetSettings&) {
                state_.settings = AppSettings{};
                refresh_theme();
                announcer_.configure(state_.settings.tts);
                (void)config::save_settings(state_.settings);
                show_toast("Reset settings to defaults");
              },
              [&](const req::DismissToast&) {
                state_.toast_message.clear();
                dirty_ = true;
              },
          },
          r);
    }
  }

  static void on_pcm_tap(std::span<const float> interleaved,
                         std::int32_t sample_rate,
                         std::int32_t channels,
                         void* user) {
    auto* self = static_cast<Controller*>(user);
    std::scoped_lock lock(self->dsp_mu_);
    self->analyzer_.push_pcm(interleaved, sample_rate, channels);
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
        state_.playback_state = *pending_state_;
        state_.playback_detail = pending_detail_;
        state_.active_codec = engine_.active_codec();
        pending_state_.reset();
        dirty_ = true;
      }
      if (pending_meta_) {
        const TrackMeta m = *pending_meta_;
        pending_meta_.reset();
        const bool title_changed = !m.raw_title.empty() && m.raw_title != state_.current_track.raw_title;
        state_.current_track = m;
        if (title_changed && state_.current_station) {
          recent_tracks_.push_back(m);
          if (recent_tracks_.size() > 16) recent_tracks_.erase(recent_tracks_.begin());
          if (m.raw_title != last_track_announced_) {
            last_track_announced_ = m.raw_title;
            announcer_.on_track_changed(*state_.current_station,
                                        m,
                                        folder_name(state_.settings.uniqueness.active_folder_id),
                                        now_ms);
          }
        }
        dirty_ = true;
      }
    }

    std::optional<dsp::AnalysisWindow> ready;
    {
      std::scoped_lock lock(dsp_mu_);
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

      // Record novel windows into the vault so future repeats are caught!
      if (match.novelty_score >= state_.settings.uniqueness.novelty_threshold &&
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

  void trigger_uniqueness_check(std::int64_t now_ms, bool forced) {
    if (!state_.current_station) return;
    last_check_ms_ = now_ms;

    const auto& ucfg = state_.settings.uniqueness;
    const double nov = state_.acoustic.novelty_score;
    const bool algo_unique = (nov >= ucfg.novelty_threshold) &&
                             state_.acoustic.heuristic_type != ContentType::ad &&
                             state_.acoustic.heuristic_type != ContentType::jingle &&
                             state_.acoustic.heuristic_type != ContentType::repeat;

    UniquenessDecision algo_dec;
    algo_dec.is_unique = algo_unique;
    algo_dec.confidence = algo_unique ? nov : (1.0 - nov);
    algo_dec.content_type = state_.acoustic.heuristic_type;
    algo_dec.reason = algo_unique ? "Acoustic novelty above threshold"
                                  : std::format("Low novelty ({:.0f}%) or {}", nov * 100.0,
                                                to_string(state_.acoustic.heuristic_type));
    algo_dec.source = "algorithmic";
    algo_dec.decided_epoch_ms = now_ms;

    const bool want_llm =
        (ucfg.mode == UniquenessMode::llm) ||
        (ucfg.mode == UniquenessMode::hybrid && (forced || !algo_unique || nov < 0.80));

    if (want_llm && !state_.llm_check_in_flight &&
        !state_.settings.llm.base_url.empty() &&
        llm_analyzer_.can_request(state_.settings.llm, now_ms)) {
      agent::EvaluationContext ctx;
      ctx.current_station = *state_.current_station;
      ctx.recent_tracks = recent_tracks_;
      ctx.acoustic = state_.acoustic;
      ctx.candidates = prober_.latest_results();
      ctx.active_folder_name = folder_name(ucfg.active_folder_id);
      launch_llm_check(state_.settings.llm, std::move(ctx));
      return;
    }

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
    // Fallback: rotate to next station in active folder.
    const auto folder_list = stations_in_folder(state_.settings.uniqueness.active_folder_id);
    if (folder_list.size() > 1) {
      for (std::size_t i = 0; i < folder_list.size(); ++i) {
        if (folder_list[i].id == cur_id) {
          start_station(folder_list[(i + 1) % folder_list.size()], true, now_ms);
          return;
        }
      }
      start_station(folder_list.front(), true, now_ms);
    } else {
      show_toast("Add more stations to your active folder to switch");
    }
  }

  void launch_directory_search(std::string query, std::string tag, std::string country) {
    state_.directory_loading = true;
    state_.directory_error.clear();
    dirty_ = true;
    const std::string mirror = state_.settings.directory_mirror;
    directory_worker_ = std::jthread([this, query = std::move(query), tag = std::move(tag),
                                      country = std::move(country), mirror](std::stop_token stop) {
      directory::SearchFilter f;
      f.query = query;
      f.tag = tag;
      f.country = country;
      f.limit = 40;
      auto res = directory::search_stations(f, mirror, stop);
      std::scoped_lock lock(async_mu_);
      pending_directory_ = std::move(res);
    });
  }

  void launch_directory_top(bool by_votes) {
    state_.directory_loading = true;
    state_.directory_error.clear();
    dirty_ = true;
    const std::string mirror = state_.settings.directory_mirror;
    directory_worker_ = std::jthread([this, by_votes, mirror](std::stop_token stop) {
      auto res = by_votes ? directory::fetch_top_voted(40, mirror, stop)
                          : directory::fetch_top_clicked(40, mirror, stop);
      std::scoped_lock lock(async_mu_);
      pending_directory_ = std::move(res);
    });
  }

  void launch_llm_check(LlmConfig cfg, agent::EvaluationContext ctx) {
    state_.llm_check_in_flight = true;
    dirty_ = true;
    llm_worker_ = std::jthread([this, cfg = std::move(cfg), ctx = std::move(ctx)](std::stop_token stop) {
      auto res = llm_analyzer_.evaluate(cfg, ctx, stop);
      std::scoped_lock lock(async_mu_);
      pending_llm_ = std::move(res);
    });
  }

  void poll_async_workers(std::int64_t now_ms) {
    std::optional<std::expected<std::vector<Station>, std::string>> dir_done;
    std::optional<std::expected<UniquenessDecision, std::string>> llm_done;
    {
      std::scoped_lock lock(async_mu_);
      if (pending_directory_) {
        dir_done = std::move(*pending_directory_);
        pending_directory_.reset();
      }
      if (pending_llm_) {
        llm_done = std::move(*pending_llm_);
        pending_llm_.reset();
      }
    }
    if (dir_done) {
      state_.directory_loading = false;
      if (*dir_done) {
        state_.directory_results = std::move(**dir_done);
        state_.directory_error.clear();
      } else {
        state_.directory_error = dir_done->error();
      }
      dirty_ = true;
    }
    if (llm_done) {
      state_.llm_check_in_flight = false;
      if (*llm_done) {
        apply_decision(**llm_done, now_ms);
      } else {
        show_toast("LLM check failed (using algorithmic fallback): " + llm_done->error());
      }
      dirty_ = true;
    }
  }

  void tick_sleep_timer(std::int64_t now_ms) {
    if (sleep_deadline_ms_ <= 0) return;
    const std::int64_t rem_ms = sleep_deadline_ms_ - now_ms;
    if (rem_ms <= 0) {
      sleep_deadline_ms_ = 0;
      state_.sleep_remaining_sec = 0;
      engine_.stop();
      engine_.set_volume(static_cast<float>(state_.settings.audio.volume));
      show_toast("Sleep timer stopped playback");
      return;
    }
    const std::int32_t rem_sec = static_cast<std::int32_t>((rem_ms + 999) / 1000);
    if (rem_sec != state_.sleep_remaining_sec) {
      state_.sleep_remaining_sec = rem_sec;
      if (state_.settings.audio.sleep_fade_out && rem_sec <= 30) {
        const double factor = static_cast<double>(rem_sec) / 30.0;
        engine_.set_volume(static_cast<float>(state_.settings.audio.volume * factor));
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

  void decode_and_play_remote_tts(const std::vector<std::uint8_t>& mp3_bytes, double volume) {
    audio::StreamDecoder dec;
    dec.reset(AudioCodec::mp3);
    dec.feed(mp3_bytes);
    const auto chunks = dec.decode_available();
    for (const auto& c : chunks) {
      if (c.samples.empty()) continue;
      std::vector<float> scaled = c.samples;
      const float g = static_cast<float>(std::clamp(volume, 0.0, 1.0));
      for (float& s : scaled) s *= g;
      engine_.push_announcer_pcm(scaled, c.sample_rate, c.channels);
    }
  }

  RequestQueue requests_;
  ui::ViewState state_;
  ui::AppWindow window_;
  skiff::platform::dialogs::dialogs* dialogs_ = nullptr;

  audio::RadioEngine engine_;
  std::mutex dsp_mu_;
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
  std::optional<std::expected<std::vector<Station>, std::string>> pending_directory_;
  std::optional<std::expected<UniquenessDecision, std::string>> pending_llm_;

  std::vector<TrackMeta> recent_tracks_;
  std::string last_track_announced_;
  std::int64_t last_check_ms_ = 0;
  std::int64_t last_ui_sync_ms_ = 0;
  std::int64_t sleep_deadline_ms_ = 0;
  bool dirty_ = true;
};

}  // namespace pradio::app
