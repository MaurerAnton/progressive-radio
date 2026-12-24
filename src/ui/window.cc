// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:window;

import std;
import skia;
import skiff.scene;
import skiff.nodes.box;
import skiff.nodes.flow;
import skiff.nodes.scroll;
import skiff.widgets.textbox;
import skiff.widgets.theme;
import pradio.core;
import pradio.theme;
import pradio.app.requests;
import :metrics;
import :icons;
import :components;
import :now_playing;
import :favorites;
import :explore;
import :ai_monitor;
import :settings;

export namespace pradio::ui {

class InputBar : public skiff::nodes::Stack {
public:
  explicit InputBar(app::RequestQueue* queue)
      : queue_(queue),
        explore_box_("Search radio-browser.info (name, genre, city)..."),
        folder_box_("New folder name..."),
        custom_name_box_("Custom station name..."),
        custom_url_box_("https://stream.example.org/radio.mp3"),
        llm_url_box_("LLM Base URL (e.g. https://api.openai.com/v1)"),
        llm_key_box_("API Key (stored locally, masked)"),
        llm_model_box_("Model ID (e.g. gpt-4o-mini / claude-3-5-haiku-latest)"),
        llama_model_path_box_("Embedded llama.cpp .gguf model path"),
        audio_id_url_box_("Audio ID endpoint URL (e.g. https://api.audd.io/)"),
        audio_id_key_box_("Audio ID API Key (stored locally, masked)"),
        tts_station_box_("Station template (e.g. Now playing {station})"),
        tts_track_box_("Track template (e.g. {station}: {title})"),
        translation_stt_url_box_("STT Base URL (e.g. https://api.openai.com/v1)"),
        translation_stt_key_box_("STT API Key (optional, falls back to LLM key)"),
        translation_stt_model_box_("STT Model (e.g. whisper-1 / whisper-large-v3)"),
        translation_target_box_("Target language code (e.g. en, ru, de)") {
    llm_key_box_.setMasked(true);
    audio_id_key_box_.setMasked(true);
    translation_stt_key_box_.setMasked(true);
    explore_box_.setSearchIcon(true);
    this->setGap(8.0f);
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    spec.padding = {8.0f, 16.0f, 8.0f, 16.0f};
    this->apply(spec);
  }

  void sync_from(const ViewState& v) {
    if (!theme_applied_ || paints_ != v.paints) {
      const auto wt = make_widget_theme(v.paints);
      explore_box_.setTheme(wt);
      folder_box_.setTheme(wt);
      custom_name_box_.setTheme(wt);
      custom_url_box_.setTheme(wt);
      llm_url_box_.setTheme(wt);
      llm_key_box_.setTheme(wt);
      llm_model_box_.setTheme(wt);
      llama_model_path_box_.setTheme(wt);
      audio_id_url_box_.setTheme(wt);
      audio_id_key_box_.setTheme(wt);
      tts_station_box_.setTheme(wt);
      tts_track_box_.setTheme(wt);
      translation_stt_url_box_.setTheme(wt);
      translation_stt_key_box_.setTheme(wt);
      translation_stt_model_box_.setTheme(wt);
      translation_target_box_.setTheme(wt);
      theme_applied_ = true;
    }

    if (!initialized_fields_ || v.settings_reset_epoch != last_reset_epoch_) {
      initialized_fields_ = true;
      last_reset_epoch_ = v.settings_reset_epoch;
      llm_url_box_.setText(v.settings.llm.base_url);
      llm_key_box_.setText(v.settings.llm.api_key);
      llm_model_box_.setText(v.settings.llm.model);
      llama_model_path_box_.setText(v.settings.llm.local_model_path);
      audio_id_url_box_.setText(v.settings.audio_id.endpoint_url);
      audio_id_key_box_.setText(v.settings.audio_id.api_key);
      tts_station_box_.setText(v.settings.tts.station_template);
      tts_track_box_.setText(v.settings.tts.track_template);
      translation_stt_url_box_.setText(v.settings.translation.stt_base_url);
      translation_stt_key_box_.setText(v.settings.translation.stt_api_key);
      translation_stt_model_box_.setText(v.settings.translation.stt_model);
      translation_target_box_.setText(v.settings.translation.target_language);
    } else {
      if (v.settings.llm.base_url != current_llm_.base_url) {
        llm_url_box_.setText(v.settings.llm.base_url);
      }
      if (v.settings.llm.model != current_llm_.model) {
        llm_model_box_.setText(v.settings.llm.model);
      }
      if (v.settings.llm.api_key != current_llm_.api_key && v.settings.llm.api_key.empty()) {
        llm_key_box_.setText(v.settings.llm.api_key);
      }
      if (v.settings.llm.local_model_path != current_llm_.local_model_path) {
        llama_model_path_box_.setText(v.settings.llm.local_model_path);
      }
      if (v.settings.audio_id.endpoint_url != current_audio_id_.endpoint_url) {
        audio_id_url_box_.setText(v.settings.audio_id.endpoint_url);
      }
      if (v.settings.audio_id.api_key != current_audio_id_.api_key && v.settings.audio_id.api_key.empty()) {
        audio_id_key_box_.setText(v.settings.audio_id.api_key);
      }
      if (v.settings.tts.station_template != current_tts_.station_template) {
        tts_station_box_.setText(v.settings.tts.station_template);
      }
      if (v.settings.tts.track_template != current_tts_.track_template) {
        tts_track_box_.setText(v.settings.tts.track_template);
      }
      if (v.settings.translation.stt_base_url != current_translation_.stt_base_url) {
        translation_stt_url_box_.setText(v.settings.translation.stt_base_url);
      }
      if (v.settings.translation.stt_api_key != current_translation_.stt_api_key &&
          v.settings.translation.stt_api_key.empty()) {
        translation_stt_key_box_.setText(v.settings.translation.stt_api_key);
      }
      if (v.settings.translation.stt_model != current_translation_.stt_model) {
        translation_stt_model_box_.setText(v.settings.translation.stt_model);
      }
      if (v.settings.translation.target_language != current_translation_.target_language) {
        translation_target_box_.setText(v.settings.translation.target_language);
      }
    }

    active_tab_ = v.active_tab;
    settings_section_ = v.settings_section;
    selected_folder_ = v.selected_folder_id;
    current_llm_ = v.settings.llm;
    current_audio_id_ = v.settings.audio_id;
    current_tts_ = v.settings.tts;
    current_translation_ = v.settings.translation;
    paints_ = v.paints;
    if (v.explore_query != last_explore_query_) {
      explore_box_.setText(v.explore_query);
      last_explore_query_ = v.explore_query;
    }
    explore_tag_ = v.explore_tag;
    explore_country_ = v.explore_country;
    explore_country_code_ = v.explore_country_code;
    explore_language_ = v.explore_language;
    explore_codec_ = v.explore_codec;
    explore_bitrate_min_ = v.explore_bitrate_min;
    explore_votes_min_ = v.explore_votes_min;
    explore_https_only_ = v.explore_https_only;
    explore_order_ = v.explore_order.empty() ? std::string("votes") : v.explore_order;

    const bool show_explore = (active_tab_ == NavTab::explore);
    const bool show_new_folder = (active_tab_ == NavTab::favorites && v.show_new_folder_form);
    const bool show_add_station = (active_tab_ == NavTab::favorites && v.show_add_station_form);
    const bool show_llm = (active_tab_ == NavTab::settings && settings_section_ == 2);
    const bool show_llama_path = show_llm;
    const bool show_audio_id = (active_tab_ == NavTab::settings && settings_section_ == 3);
    const bool show_tts = (active_tab_ == NavTab::settings && settings_section_ == 4);
    const bool show_translation = (active_tab_ == NavTab::settings && settings_section_ == 6);
    const bool any_visible =
        show_explore || show_new_folder || show_add_station ||
        show_llm || show_audio_id || show_tts || show_translation;
    this->setVisible(any_visible);

    explore_box_.setVisible(show_explore);
    folder_box_.setVisible(show_new_folder);
    custom_name_box_.setVisible(show_add_station);
    custom_url_box_.setVisible(show_add_station);
    llm_url_box_.setVisible(show_llm);
    llm_key_box_.setVisible(show_llm);
    llm_model_box_.setVisible(show_llm);
    llama_model_path_box_.setVisible(show_llama_path);
    audio_id_url_box_.setVisible(show_audio_id);
    audio_id_key_box_.setVisible(show_audio_id);
    tts_station_box_.setVisible(show_tts);
    tts_track_box_.setVisible(show_tts);
    translation_stt_url_box_.setVisible(show_translation);
    translation_stt_key_box_.setVisible(show_translation);
    translation_stt_model_box_.setVisible(show_translation);
    translation_target_box_.setVisible(show_translation);

    // Recreate the action button only when the visible form kind changes; its
    // request is built from the live TextBox contents at press time so typing
    // never races a stale snapshot captured by sync_from.
    const int form_kind = show_explore ? 1
                           : show_new_folder ? 2
                           : show_add_station ? 3
                           : show_llm ? 4
                           : show_audio_id ? 5
                           : show_tts ? 6
                           : show_translation ? 7
                           : 0;
    if (form_kind != last_form_kind_ || !action_btn_) {
      last_form_kind_ = form_kind;
      secondary_btn_.reset();
      if (show_explore) {
        action_btn_ = std::make_unique<ActionPill>(
            queue_,
            [this]() {
              app::req::SearchDirectory search_req;
              search_req.query = explore_box_.text();
              search_req.tag = explore_tag_;
              search_req.country = explore_country_;
              search_req.country_code = explore_country_code_;
              search_req.language = explore_language_;
              search_req.codec = explore_codec_;
              search_req.bitrate_min = explore_bitrate_min_;
              search_req.votes_min = explore_votes_min_;
              search_req.https_only = explore_https_only_;
              search_req.order = explore_order_;
              search_req.offset = 0;
              search_req.limit = 40;
              search_req.append = false;
              return app::Request{std::move(search_req)};
            },
            "Search Directory",
            paints_.accent,
            paints_.accent_hover,
            paints_.on_accent,
            icons::explore(),
            38.0f,
            16.0f);
      } else if (show_new_folder) {
        action_btn_ = std::make_unique<ActionPill>(
            queue_,
            [this]() {
              return app::Request{app::req::CreateFolder{.name = folder_box_.text()}};
            },
            "Create Folder",
            paints_.accent,
            paints_.accent_hover,
            paints_.on_accent,
            icons::plus(),
            38.0f,
            16.0f);
      } else if (show_add_station) {
        action_btn_ = std::make_unique<ActionPill>(
            queue_,
            [this]() {
              return app::Request{app::req::AddCustomStation{
                  .name = custom_name_box_.text(),
                  .stream_url = custom_url_box_.text(),
                  .folder_id = selected_folder_,
              }};
            },
            "Add Custom Stream",
            paints_.accent,
            paints_.accent_hover,
            paints_.on_accent,
            icons::radio(),
            38.0f,
            16.0f);
      } else if (show_llm) {
        action_btn_ = std::make_unique<ActionPill>(
            queue_,
            [this]() {
              LlmConfig updated = current_llm_;
              updated.base_url = llm_url_box_.text();
              updated.api_key = llm_key_box_.text();
              updated.model = llm_model_box_.text();
              updated.local_model_path = llama_model_path_box_.text();
              return app::Request{app::req::UpdateLlmConfig{std::move(updated)}};
            },
            "Apply LLM Settings",
            paints_.accent,
            paints_.accent_hover,
            paints_.on_accent,
            icons::check(),
            38.0f,
            16.0f);
      } else if (show_audio_id) {
        action_btn_ = std::make_unique<ActionPill>(
            queue_,
            [this]() {
              AudioIdConfig updated = current_audio_id_;
              updated.endpoint_url = audio_id_url_box_.text();
              updated.api_key = audio_id_key_box_.text();
              return app::Request{app::req::UpdateAudioIdConfig{std::move(updated)}};
            },
            "Apply Audio ID API",
            paints_.accent,
            paints_.accent_hover,
            paints_.on_accent,
            icons::check(),
            38.0f,
            16.0f);
      } else if (show_tts) {
        action_btn_ = std::make_unique<ActionPill>(
            queue_,
            [this]() {
              TtsConfig updated = current_tts_;
              updated.station_template = tts_station_box_.text();
              updated.track_template = tts_track_box_.text();
              return app::Request{app::req::UpdateTtsConfig{std::move(updated)}};
            },
            "Apply TTS Templates",
            paints_.accent,
            paints_.accent_hover,
            paints_.on_accent,
            icons::check(),
            38.0f,
            16.0f);
      } else if (show_translation) {
        action_btn_ = std::make_unique<ActionPill>(
            queue_,
            [this]() {
              TranslationConfig updated = current_translation_;
              updated.stt_base_url = translation_stt_url_box_.text();
              updated.stt_api_key = translation_stt_key_box_.text();
              updated.stt_model = translation_stt_model_box_.text();
              const std::string lang = translation_target_box_.text();
              if (!lang.empty()) {
                updated.target_language = lang;
              }
              return app::Request{app::req::UpdateTranslationConfig{std::move(updated)}};
            },
            "Apply Translation API",
            paints_.accent,
            paints_.accent_hover,
            paints_.on_accent,
            icons::check(),
            38.0f,
            16.0f);
      } else {
        action_btn_.reset();
      }
    }
  }

  void forEachChild(auto&& f) {
    if (explore_box_.fState.fVisible) f(explore_box_);
    if (folder_box_.fState.fVisible) f(folder_box_);
    if (custom_name_box_.fState.fVisible) f(custom_name_box_);
    if (custom_url_box_.fState.fVisible) f(custom_url_box_);
    if (llm_url_box_.fState.fVisible) f(llm_url_box_);
    if (llm_key_box_.fState.fVisible) f(llm_key_box_);
    if (llm_model_box_.fState.fVisible) f(llm_model_box_);
    if (llama_model_path_box_.fState.fVisible) f(llama_model_path_box_);
    if (audio_id_url_box_.fState.fVisible) f(audio_id_url_box_);
    if (audio_id_key_box_.fState.fVisible) f(audio_id_key_box_);
    if (tts_station_box_.fState.fVisible) f(tts_station_box_);
    if (tts_track_box_.fState.fVisible) f(tts_track_box_);
    if (translation_stt_url_box_.fState.fVisible) f(translation_stt_url_box_);
    if (translation_stt_key_box_.fState.fVisible) f(translation_stt_key_box_);
    if (translation_stt_model_box_.fState.fVisible) f(translation_stt_model_box_);
    if (translation_target_box_.fState.fVisible) f(translation_target_box_);
    if (action_btn_) f(*action_btn_);
    if (secondary_btn_) f(*secondary_btn_);
  }

private:
  app::RequestQueue* queue_ = nullptr;
  bool initialized_fields_ = false;
  bool theme_applied_ = false;
  int last_form_kind_ = 0;
  std::int32_t last_reset_epoch_ = 0;
  NavTab active_tab_ = NavTab::now_playing;
  std::int32_t settings_section_ = 0;
  std::string selected_folder_ = "default";
  std::string explore_tag_;
  std::string explore_country_;
  std::string explore_country_code_;
  std::string explore_language_;
  std::string explore_codec_;
  std::int32_t explore_bitrate_min_ = 0;
  std::int32_t explore_votes_min_ = 0;
  bool explore_https_only_ = false;
  std::string last_explore_query_;
  std::string explore_order_ = "votes";
  LlmConfig current_llm_;
  AudioIdConfig current_audio_id_;
  TtsConfig current_tts_;
  TranslationConfig current_translation_;
  theme::Paints paints_;

  skiff::widgets::TextBox<> explore_box_;
  skiff::widgets::TextBox<> folder_box_;
  skiff::widgets::TextBox<> custom_name_box_;
  skiff::widgets::TextBox<> custom_url_box_;
  skiff::widgets::TextBox<> llm_url_box_;
  skiff::widgets::TextBox<> llm_key_box_;
  skiff::widgets::TextBox<> llm_model_box_;
  skiff::widgets::TextBox<> llama_model_path_box_;
  skiff::widgets::TextBox<> audio_id_url_box_;
  skiff::widgets::TextBox<> audio_id_key_box_;
  skiff::widgets::TextBox<> tts_station_box_;
  skiff::widgets::TextBox<> tts_track_box_;
  skiff::widgets::TextBox<> translation_stt_url_box_;
  skiff::widgets::TextBox<> translation_stt_key_box_;
  skiff::widgets::TextBox<> translation_stt_model_box_;
  skiff::widgets::TextBox<> translation_target_box_;
  std::unique_ptr<ActionPill> action_btn_;
  std::unique_ptr<ActionPill> secondary_btn_;
};

class PageHost : public skiff::nodes::Stack {
public:
  PageHost() {
    this->setGap(0.0f);
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    this->apply(spec);
  }

  void rebuild(app::RequestQueue* queue, const ViewState& v) {
    // Only reset non-active pages; the active page is rebuilt only when its
    // own snapshot changed below, so audio DSP ticks do not tear down the
    // NowPlaying/AI controls on every frame.
    if (v.active_tab != NavTab::now_playing) now_playing_.reset();
    if (v.active_tab != NavTab::favorites) favorites_.reset();
    if (v.active_tab != NavTab::explore) explore_.reset();
    if (v.active_tab != NavTab::ai_monitor) ai_monitor_.reset();
    if (v.active_tab != NavTab::settings) settings_.reset();

    switch (v.active_tab) {
      case NavTab::explore:
        if (!explore_ ||
            explore_scene_.active_explore_filter != v.active_explore_filter ||
            explore_scene_.explore_query != v.explore_query ||
            explore_scene_.explore_tag != v.explore_tag ||
            explore_scene_.explore_country != v.explore_country ||
            explore_scene_.explore_country_code != v.explore_country_code ||
            explore_scene_.explore_language != v.explore_language ||
            explore_scene_.explore_codec != v.explore_codec ||
            explore_scene_.explore_bitrate_min != v.explore_bitrate_min ||
            explore_scene_.explore_votes_min != v.explore_votes_min ||
            explore_scene_.explore_https_only != v.explore_https_only ||
            explore_scene_.explore_order != v.explore_order ||
            explore_scene_.explore_expand_countries != v.explore_expand_countries ||
            explore_scene_.explore_expand_languages != v.explore_expand_languages ||
            explore_scene_.explore_expand_tags != v.explore_expand_tags ||
            explore_scene_.directory_loading != v.directory_loading ||
            explore_scene_.directory_error != v.directory_error ||
            explore_scene_.directory_has_more != v.directory_has_more ||
            explore_scene_.directory_results != v.directory_results ||
            explore_scene_.countries_size != v.directory_countries.size() ||
            explore_scene_.languages_size != v.directory_languages.size() ||
            explore_scene_.tags_size != v.directory_tags.size() ||
            explore_scene_.selected_folder_id != v.selected_folder_id ||
            explore_scene_.catalog_syncing != v.catalog_syncing ||
            explore_scene_.catalog_progress != v.catalog_progress ||
            explore_scene_.catalog_error != v.catalog_error ||
            explore_scene_.catalog_size != v.catalog_stations.size() ||
            explore_scene_.paints != v.paints) {
          explore_ = std::make_unique<ExplorePage>(queue, v);
          explore_scene_.active_explore_filter = v.active_explore_filter;
          explore_scene_.explore_query = v.explore_query;
          explore_scene_.explore_tag = v.explore_tag;
          explore_scene_.explore_country = v.explore_country;
          explore_scene_.explore_country_code = v.explore_country_code;
          explore_scene_.explore_language = v.explore_language;
          explore_scene_.explore_codec = v.explore_codec;
          explore_scene_.explore_bitrate_min = v.explore_bitrate_min;
          explore_scene_.explore_votes_min = v.explore_votes_min;
          explore_scene_.explore_https_only = v.explore_https_only;
          explore_scene_.explore_order = v.explore_order;
          explore_scene_.explore_expand_countries = v.explore_expand_countries;
          explore_scene_.explore_expand_languages = v.explore_expand_languages;
          explore_scene_.explore_expand_tags = v.explore_expand_tags;
          explore_scene_.directory_loading = v.directory_loading;
          explore_scene_.directory_error = v.directory_error;
          explore_scene_.directory_has_more = v.directory_has_more;
          explore_scene_.directory_results = v.directory_results;
          explore_scene_.countries_size = v.directory_countries.size();
          explore_scene_.languages_size = v.directory_languages.size();
          explore_scene_.tags_size = v.directory_tags.size();
          explore_scene_.selected_folder_id = v.selected_folder_id;
          explore_scene_.catalog_syncing = v.catalog_syncing;
          explore_scene_.catalog_progress = v.catalog_progress;
          explore_scene_.catalog_error = v.catalog_error;
          explore_scene_.catalog_size = v.catalog_stations.size();
          explore_scene_.paints = v.paints;
        }
        break;
      case NavTab::now_playing:
        now_playing_ = std::make_unique<NowPlayingPage>(queue, v);
        break;
      case NavTab::favorites:
        favorites_ = std::make_unique<FavoritesPage>(queue, v);
        break;
      case NavTab::ai_monitor:
        ai_monitor_ = std::make_unique<AiMonitorPage>(queue, v);
        break;
      case NavTab::settings:
        settings_ = std::make_unique<SettingsPage>(queue, v);
        break;
    }
    this->invalidateLayout();
  }

  void update_visualizer(const std::array<float, 24>& bars,
                         const theme::Paints& p,
                         bool active) {
    if (now_playing_) {
      now_playing_->update_visualizer(bars, p, active);
    }
  }

  void update_volume(double effective_vol, const theme::Paints& p, std::string summary_text) {
    if (now_playing_) {
      now_playing_->update_volume(effective_vol, p, std::move(summary_text));
    }
  }

  [[nodiscard]] bool is_volume_dragging() const noexcept {
    return now_playing_ && now_playing_->is_volume_dragging();
  }

  void forEachChild(auto&& f) {
    if (now_playing_) f(*now_playing_);
    if (favorites_) f(*favorites_);
    if (explore_) f(*explore_);
    if (ai_monitor_) f(*ai_monitor_);
    if (settings_) f(*settings_);
  }

private:
  struct ExploreSnapshot {
    std::string active_explore_filter;
    std::string explore_query;
    std::string explore_tag;
    std::string explore_country;
    std::string explore_country_code;
    std::string explore_language;
    std::string explore_codec;
    std::int32_t explore_bitrate_min = 0;
    bool explore_https_only = false;
    std::int32_t explore_votes_min = 0;
    std::string explore_order = "votes";
    bool explore_expand_countries = false;
    bool explore_expand_languages = false;
    bool explore_expand_tags = false;
    bool directory_loading = false;
    std::string directory_error;
    bool directory_has_more = false;
    std::vector<Station> directory_results;
    std::size_t countries_size = 0;
    std::size_t languages_size = 0;
    std::size_t tags_size = 0;
    std::string selected_folder_id;
    bool catalog_syncing = false;
    std::int32_t catalog_progress = 0;
    std::string catalog_error;
    std::size_t catalog_size = 0;
    theme::Paints paints;
  };
  std::unique_ptr<NowPlayingPage> now_playing_;
  std::unique_ptr<FavoritesPage> favorites_;
  std::unique_ptr<ExplorePage> explore_;
  ExploreSnapshot explore_scene_;
  std::unique_ptr<AiMonitorPage> ai_monitor_;
  std::unique_ptr<SettingsPage> settings_;
};

class SleepTimerModal : public skiff::nodes::Stack {
public:
  SleepTimerModal(app::RequestQueue* queue, const ViewState& v)
      : SleepTimerModal(queue, v, v.paints) {}

  SleepTimerModal(app::RequestQueue* queue,
                  const ViewState& v,
                  const theme::Paints& p)
      : title_("Custom Sleep Timer", metrics::kFontHeadline, p.text_primary, true, false),
        readout_(std::format("{:02d}:{:02d}", v.sleep_draft_hours, v.sleep_draft_minutes),
                 metrics::kFontTitle,
                 p.text_primary,
                 true,
                 false),
        hours_label_(std::format("Hours: {}", v.sleep_draft_hours),
                     metrics::kFontLabel,
                     p.text_secondary,
                     true,
                     false),
        minutes_label_(std::format("Minutes: {:02d}", v.sleep_draft_minutes),
                       metrics::kFontLabel,
                       p.text_secondary,
                       true,
                       false) {
    fStack.crossAlign = skiff::scene::align::kMiddle;
    fStack.justify = skiff::scene::justify::middle{};
    skiff::scene::Spec overlay_spec;
    overlay_spec.place = skiff::scene::anchor::kTopLeft;
    overlay_spec.depth = 60.0f;
    overlay_spec.width = v.viewport_width;
    overlay_spec.height = v.viewport_height;
    overlay_spec.background = skia::colorSetARGB(0x99, 0, 0, 0);
    this->apply(overlay_spec);

    card_.setGap(10.0f);
    card_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec card_spec;
    card_spec.width = 320.0f;
    card_spec.autoSize = skiff::scene::axes::kY;
    card_spec.padding = {18.0f, 18.0f, 18.0f, 18.0f};
    card_spec.cornerRadius = 20.0f;
    card_spec.background = p.card_bg;
    card_spec.border = skiff::scene::Border{p.divider, 1.0f};
    card_.apply(card_spec);

    hours_row_.setHorizontal();
    hours_row_.setGap(8.0f);
    hours_row_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec hrs;
    hrs.fillX = true;
    hrs.autoSize = skiff::scene::axes::kY;
    hours_row_.apply(hrs);

    minutes_row_.setHorizontal();
    minutes_row_.setGap(8.0f);
    minutes_row_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec mns;
    mns.fillX = true;
    mns.autoSize = skiff::scene::axes::kY;
    minutes_row_.apply(mns);

    presets_row_.setHorizontal();
    presets_row_.setGap(6.0f);
    presets_row_.fStack.wrap = true;
    presets_row_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec prs;
    prs.fillX = true;
    prs.autoSize = skiff::scene::axes::kY;
    presets_row_.apply(prs);

    actions_row_.setHorizontal();
    actions_row_.setGap(8.0f);
    actions_row_.fStack.crossAlign = skiff::scene::align::kMiddle;
    actions_row_.fStack.justify = skiff::scene::justify::middle{};
    skiff::scene::Spec ars;
    ars.fillX = true;
    ars.autoSize = skiff::scene::axes::kY;
    actions_row_.apply(ars);

    auto mk_btn = [&](app::Request action, const char* label, bool accent) -> ActionPill* {
      storage_.emplace_back(queue,
                            std::move(action),
                            label,
                            accent ? p.accent : p.button_bg,
                            accent ? p.accent_hover : p.button_hover,
                            accent ? p.on_accent : p.text_primary,
                            std::nullopt,
                            38.0f,
                            14.0f);
      return &storage_.back();
    };

    hours_row_.left = mk_btn(app::req::AdjustSleepDraft{.delta_hours = -1}, "-1h", false);
    hours_row_.label = &hours_label_;
    hours_row_.right = mk_btn(app::req::AdjustSleepDraft{.delta_hours = 1}, "+1h", false);

    minutes_row_.left = mk_btn(app::req::AdjustSleepDraft{.delta_minutes = -5}, "-5m", false);
    minutes_row_.label = &minutes_label_;
    minutes_row_.right = mk_btn(app::req::AdjustSleepDraft{.delta_minutes = 5}, "+5m", false);

    make_preset(queue, p, 15, "15m");
    make_preset(queue, p, 30, "30m");
    make_preset(queue, p, 45, "45m");
    make_preset(queue, p, 60, "1h");
    make_preset(queue, p, 120, "2h");
    make_preset(queue, p, 0, "Off");

    actions_row_.items = {
        mk_btn(app::req::CancelCustomSleepTimer{}, "Cancel", false),
        mk_btn(app::req::ConfirmCustomSleepTimer{}, "Set Timer", true),
    };

    card_.title = &title_;
    card_.readout = &readout_;
    card_.hours = &hours_row_;
    card_.minutes = &minutes_row_;
    card_.presets = &presets_row_;
    card_.actions = &actions_row_;
  }

  [[nodiscard]] bool acceptsInput() const { return true; }
  [[nodiscard]] bool onClick(float, float) { return true; }

  void forEachChild(auto&& f) { f(card_); }

private:
  struct LabeledRow : public skiff::nodes::Stack {
    ActionPill* left = nullptr;
    TextLabel* label = nullptr;
    ActionPill* right = nullptr;
    void forEachChild(auto&& f) {
      if (left) f(*left);
      if (label) f(*label);
      if (right) f(*right);
    }
  };
  struct ButtonsRow : public skiff::nodes::Stack {
    std::deque<ActionPill*> items;
    void forEachChild(auto&& f) {
      for (auto* it : items) {
        if (it) f(*it);
      }
    }
  };

  void make_preset(app::RequestQueue* queue,
                   const theme::Paints& p,
                   std::int32_t mins,
                   const char* label) {
    storage_.emplace_back(queue,
                          app::req::SetSleepTimer{.minutes = mins},
                          label,
                          p.button_bg,
                          p.button_hover,
                          p.text_primary,
                          std::nullopt,
                          34.0f,
                          12.0f);
    presets_row_.items.push_back(&storage_.back());
  }

  TextLabel title_;
  TextLabel readout_;
  TextLabel hours_label_;
  TextLabel minutes_label_;
  struct Card : public skiff::nodes::Stack {
    TextLabel* title = nullptr;
    TextLabel* readout = nullptr;
    LabeledRow* hours = nullptr;
    LabeledRow* minutes = nullptr;
    ButtonsRow* presets = nullptr;
    ButtonsRow* actions = nullptr;
    void forEachChild(auto&& f) {
      if (title) f(*title);
      if (readout) f(*readout);
      if (hours) f(*hours);
      if (minutes) f(*minutes);
      if (presets) f(*presets);
      if (actions) f(*actions);
    }
  };
  Card card_;
  LabeledRow hours_row_;
  LabeledRow minutes_row_;
  ButtonsRow presets_row_;
  ButtonsRow actions_row_;
  std::deque<ActionPill> storage_;
};

class RootView : public skiff::nodes::Stack {
public:
  explicit RootView(app::RequestQueue* queue)
      : queue_(queue),
        inputs_(queue),
        scroll_(PageHost{}) {
    this->setGap(0.0f);
    this->apply({.fill = true});

    main_column_.setGap(0.0f);
    skiff::scene::Spec col_spec;
    col_spec.fillX = true;
    col_spec.grow = skiff::scene::axes::kY;
    main_column_.apply(col_spec);

    skiff::scene::Spec scroll_spec;
    scroll_spec.fillX = true;
    scroll_spec.grow = skiff::scene::axes::kY;
    scroll_.apply(scroll_spec);
    main_column_.inputs = &inputs_;
    main_column_.scroll = &scroll_;
  }

  void update_view(const ViewState& v) {
    const bool wide = (v.viewport_width >= metrics::kPhoneMaxWidth);
    const bool layout_changed = (!nav_bar_ || wide_layout_ != wide);
    if (wide) {
      fStack.direction = skiff::nodes::direction::horizontal{};
      skiff::scene::Spec col_spec;
      col_spec.fillY = true;
      col_spec.relativeSize = skiff::scene::axes::kNone;
      col_spec.grow = skiff::scene::axes::kX;
      main_column_.apply(col_spec);
    } else {
      fStack.direction = skiff::nodes::direction::vertical{};
      skiff::scene::Spec col_spec;
      col_spec.fillX = true;
      col_spec.relativeSize = skiff::scene::axes::kNone;
      col_spec.grow = skiff::scene::axes::kY;
      main_column_.apply(col_spec);
    }
    skiff::scene::Spec root_spec;
    root_spec.fill = true;
    root_spec.background = v.paints.window_bg;
    this->apply(root_spec);

    keyboard_open_ = v.keyboard_open;

    inputs_.sync_from(v);
    const bool page_changed =
        !last_tab_ || *last_tab_ != v.active_tab ||
        last_settings_section_ != v.settings_section ||
        last_selected_folder_ != v.selected_folder_id ||
        last_explore_query_ != v.explore_query ||
        last_explore_country_ != v.explore_country ||
        last_explore_country_code_ != v.explore_country_code ||
        last_explore_language_ != v.explore_language ||
        last_explore_tag_ != v.explore_tag ||
        last_explore_codec_ != v.explore_codec ||
        last_explore_bitrate_ != v.explore_bitrate_min ||
        last_explore_votes_ != v.explore_votes_min ||
        last_explore_https_ != v.explore_https_only ||
        last_explore_order_ != v.explore_order ||
        last_explore_expand_countries_ != v.explore_expand_countries ||
        last_explore_expand_languages_ != v.explore_expand_languages ||
        last_explore_expand_tags_ != v.explore_expand_tags;
    last_tab_ = v.active_tab;
    last_settings_section_ = v.settings_section;
    last_selected_folder_ = v.selected_folder_id;
    last_explore_query_ = v.explore_query;
    last_explore_country_ = v.explore_country;
    last_explore_country_code_ = v.explore_country_code;
    last_explore_language_ = v.explore_language;
    last_explore_tag_ = v.explore_tag;
    last_explore_codec_ = v.explore_codec;
    last_explore_bitrate_ = v.explore_bitrate_min;
    last_explore_votes_ = v.explore_votes_min;
    last_explore_https_ = v.explore_https_only;
    last_explore_order_ = v.explore_order;
    last_explore_expand_countries_ = v.explore_expand_countries;
    last_explore_expand_languages_ = v.explore_expand_languages;
    last_explore_expand_tags_ = v.explore_expand_tags;
    std::get<0>(scroll_.fChildren).rebuild(queue_, v);
    if (page_changed) {
      scroll_.scrollToStart();
    }

    toast_.reset();
    if (!v.toast_message.empty()) {
      toast_ = std::make_unique<SnackbarBanner>(queue_, v.toast_message, v.paints);
    }

    sleep_modal_.reset();
    if (v.show_custom_sleep_dialog || v.show_custom_sleep_form) {
      sleep_modal_ = std::make_unique<SleepTimerModal>(queue_, v);
    }

    mini_player_.reset();
    if (v.active_tab != NavTab::now_playing && (wide || !v.keyboard_open)) {
      mini_player_ = std::make_unique<MiniPlayerBar>(queue_, v);
    }

    if (layout_changed || nav_tab_ != v.active_tab || nav_paints_ != v.paints) {
      nav_bar_ = std::make_unique<NavigationBar>(queue_, v.active_tab, v.paints, wide);
      nav_tab_ = v.active_tab;
      nav_paints_ = v.paints;
    }
    wide_layout_ = wide;
    main_column_.toast = toast_.get();
    main_column_.mini = mini_player_.get();
    this->invalidateLayout();
  }

  void update_visualizer(const std::array<float, 24>& bars,
                         const theme::Paints& p,
                         bool active) {
    std::get<0>(scroll_.fChildren).update_visualizer(bars, p, active);
  }

  void update_volume(double effective_vol, const theme::Paints& p, std::string summary_text) {
    std::get<0>(scroll_.fChildren).update_volume(effective_vol, p, std::move(summary_text));
  }

  [[nodiscard]] bool is_volume_dragging() const noexcept {
    return std::get<0>(scroll_.fChildren).is_volume_dragging();
  }

  void forEachChild(auto&& f) {
    if (wide_layout_) {
      if (nav_bar_) f(*nav_bar_);
      f(main_column_);
    } else {
      f(main_column_);
      if (nav_bar_ && !keyboard_open_) f(*nav_bar_);
    }
    if (sleep_modal_) f(*sleep_modal_);
  }

private:
  struct MainColumn : public skiff::nodes::Stack {
    InputBar* inputs = nullptr;
    skiff::nodes::ScrollContainer<PageHost>* scroll = nullptr;
    SnackbarBanner* toast = nullptr;
    MiniPlayerBar* mini = nullptr;
    void forEachChild(auto&& f) {
      if (inputs && inputs->fState.fVisible) f(*inputs);
      if (scroll) f(*scroll);
      if (toast) f(*toast);
      if (mini) f(*mini);
    }
  };

  app::RequestQueue* queue_ = nullptr;
  bool wide_layout_ = false;
  bool keyboard_open_ = false;
  std::optional<NavTab> last_tab_;
  std::int32_t last_settings_section_ = 0;
  std::string last_selected_folder_ = "default";
  std::string last_explore_query_;
  std::string last_explore_country_;
  std::string last_explore_country_code_;
  std::string last_explore_language_;
  std::string last_explore_tag_;
  std::string last_explore_codec_;
  std::int32_t last_explore_bitrate_ = 0;
  std::int32_t last_explore_votes_ = 0;
  bool last_explore_https_ = false;
  std::string last_explore_order_;
  bool last_explore_expand_countries_ = false;
  bool last_explore_expand_languages_ = false;
  bool last_explore_expand_tags_ = false;
  NavTab nav_tab_ = NavTab::now_playing;
  theme::Paints nav_paints_;
  std::unique_ptr<SnackbarBanner> toast_;
  std::unique_ptr<SleepTimerModal> sleep_modal_;
  InputBar inputs_;
  skiff::nodes::ScrollContainer<PageHost> scroll_;
  std::unique_ptr<MiniPlayerBar> mini_player_;
  MainColumn main_column_;
  std::unique_ptr<NavigationBar> nav_bar_;
};

using WindowScene = skiff::scene::Scene<RootView>;

class AppWindow {
public:
  explicit AppWindow(app::RequestQueue* queue)
      : scene_(std::in_place, queue) {}

  [[nodiscard]] WindowScene& scene() noexcept { return scene_; }
  void sync(const ViewState& state) { scene_.root().update_view(state); }
  void update_visualizer(const std::array<float, 24>& bars,
                         const theme::Paints& p,
                         bool active) {
    scene_.root().update_visualizer(bars, p, active);
  }

  void update_volume(double effective_vol, const theme::Paints& p, std::string summary_text) {
    scene_.root().update_volume(effective_vol, p, std::move(summary_text));
  }

  [[nodiscard]] bool is_volume_dragging() const noexcept {
    return scene_.root().is_volume_dragging();
  }

private:
  WindowScene scene_;
};

}  // namespace pradio::ui
