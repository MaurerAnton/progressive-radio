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
        tts_station_box_("Station template (e.g. Now playing {station})"),
        tts_track_box_("Track template (e.g. {station}: {title})") {
    llm_key_box_.setMasked(true);
    explore_box_.setSearchIcon(true);
    this->setGap(8.0f);
    this->apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {8.0f, 16.0f, 8.0f, 16.0f},
    });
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
      tts_station_box_.setTheme(wt);
      tts_track_box_.setTheme(wt);
      theme_applied_ = true;
    }

    if (!initialized_fields_) {
      initialized_fields_ = true;
      llm_url_box_.setText(v.settings.llm.base_url);
      llm_key_box_.setText(v.settings.llm.api_key);
      llm_model_box_.setText(v.settings.llm.model);
      tts_station_box_.setText(v.settings.tts.station_template);
      tts_track_box_.setText(v.settings.tts.track_template);
    }

    active_tab_ = v.active_tab;
    settings_section_ = v.settings_section;
    selected_folder_ = v.selected_folder_id;
    current_llm_ = v.settings.llm;
    current_tts_ = v.settings.tts;
    paints_ = v.paints;

    const bool show_explore = (active_tab_ == NavTab::explore);
    const bool show_fav = (active_tab_ == NavTab::favorites);
    const bool show_llm = (active_tab_ == NavTab::settings && settings_section_ == 2);
    const bool show_tts = (active_tab_ == NavTab::settings && settings_section_ == 3);
    const bool any_visible = show_explore || show_fav || show_llm || show_tts;
    this->setVisible(any_visible);

    explore_box_.setVisible(show_explore);
    folder_box_.setVisible(show_fav);
    custom_name_box_.setVisible(show_fav);
    custom_url_box_.setVisible(show_fav);
    llm_url_box_.setVisible(show_llm);
    llm_key_box_.setVisible(show_llm);
    llm_model_box_.setVisible(show_llm);
    tts_station_box_.setVisible(show_tts);
    tts_track_box_.setVisible(show_tts);

    action_btn_.reset();
    secondary_btn_.reset();
    if (show_explore) {
      action_btn_ = std::make_unique<ActionPill>(
          queue_,
          app::req::SearchDirectory{.query = explore_box_.text(), .tag = {}, .country = {}},
          "Search Directory",
          paints_.accent,
          paints_.accent_soft,
          paints_.window_bg,
          icons::explore(),
          38.0f,
          16.0f);
    } else if (show_fav) {
      action_btn_ = std::make_unique<ActionPill>(
          queue_,
          app::req::CreateFolder{.name = folder_box_.text()},
          "Create Folder",
          paints_.button_bg,
          paints_.button_hover,
          paints_.text_primary,
          icons::plus(),
          38.0f,
          16.0f);
      secondary_btn_ = std::make_unique<ActionPill>(
          queue_,
          app::req::AddCustomStation{
              .name = custom_name_box_.text(),
              .stream_url = custom_url_box_.text(),
              .folder_id = selected_folder_,
          },
          "Add Custom Stream",
          paints_.accent,
          paints_.accent_soft,
          paints_.window_bg,
          icons::radio(),
          38.0f,
          16.0f);
    } else if (show_llm) {
      LlmConfig updated = current_llm_;
      updated.base_url = llm_url_box_.text();
      updated.api_key = llm_key_box_.text();
      updated.model = llm_model_box_.text();
      action_btn_ = std::make_unique<ActionPill>(
          queue_,
          app::req::UpdateLlmConfig{std::move(updated)},
          "Apply LLM Settings",
          paints_.accent,
          paints_.accent_soft,
          paints_.window_bg,
          icons::check(),
          38.0f,
          16.0f);
    } else if (show_tts) {
      TtsConfig updated = current_tts_;
      updated.station_template = tts_station_box_.text();
      updated.track_template = tts_track_box_.text();
      action_btn_ = std::make_unique<ActionPill>(
          queue_,
          app::req::UpdateTtsConfig{std::move(updated)},
          "Apply TTS Templates",
          paints_.accent,
          paints_.accent_soft,
          paints_.window_bg,
          icons::check(),
          38.0f,
          16.0f);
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
    if (tts_station_box_.fState.fVisible) f(tts_station_box_);
    if (tts_track_box_.fState.fVisible) f(tts_track_box_);
    if (action_btn_) f(*action_btn_);
    if (secondary_btn_) f(*secondary_btn_);
  }

private:
  app::RequestQueue* queue_ = nullptr;
  bool initialized_fields_ = false;
  bool theme_applied_ = false;
  NavTab active_tab_ = NavTab::now_playing;
  std::int32_t settings_section_ = 0;
  std::string selected_folder_ = "default";
  LlmConfig current_llm_;
  TtsConfig current_tts_;
  theme::Paints paints_;

  skiff::widgets::TextBox<> explore_box_;
  skiff::widgets::TextBox<> folder_box_;
  skiff::widgets::TextBox<> custom_name_box_;
  skiff::widgets::TextBox<> custom_url_box_;
  skiff::widgets::TextBox<> llm_url_box_;
  skiff::widgets::TextBox<> llm_key_box_;
  skiff::widgets::TextBox<> llm_model_box_;
  skiff::widgets::TextBox<> tts_station_box_;
  skiff::widgets::TextBox<> tts_track_box_;
  std::unique_ptr<ActionPill> action_btn_;
  std::unique_ptr<ActionPill> secondary_btn_;
};

class PageHost : public skiff::nodes::Stack {
public:
  PageHost() {
    this->setGap(0.0f);
    this->apply({.fillX = true, .autoSize = skiff::scene::axes::kY});
  }

  void rebuild(app::RequestQueue* queue, const ViewState& v) {
    now_playing_.reset();
    favorites_.reset();
    explore_.reset();
    ai_monitor_.reset();
    settings_.reset();

    switch (v.active_tab) {
      case NavTab::now_playing:
        now_playing_ = std::make_unique<NowPlayingPage>(queue, v);
        break;
      case NavTab::favorites:
        favorites_ = std::make_unique<FavoritesPage>(queue, v);
        break;
      case NavTab::explore:
        explore_ = std::make_unique<ExplorePage>(queue, v);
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

  void forEachChild(auto&& f) {
    if (now_playing_) f(*now_playing_);
    if (favorites_) f(*favorites_);
    if (explore_) f(*explore_);
    if (ai_monitor_) f(*ai_monitor_);
    if (settings_) f(*settings_);
  }

private:
  std::unique_ptr<NowPlayingPage> now_playing_;
  std::unique_ptr<FavoritesPage> favorites_;
  std::unique_ptr<ExplorePage> explore_;
  std::unique_ptr<AiMonitorPage> ai_monitor_;
  std::unique_ptr<SettingsPage> settings_;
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
    main_column_.apply({.fillX = true, .grow = skiff::scene::axes::kY});

    scroll_.apply({.fillX = true, .grow = skiff::scene::axes::kY});
    main_column_.inputs = &inputs_;
    main_column_.scroll = &scroll_;
  }

  void update_view(const ViewState& v) {
    const bool wide = (v.viewport_width >= metrics::kPhoneMaxWidth);
    const bool layout_changed = (!nav_bar_ || wide_layout_ != wide);
    if (wide) {
      fStack.direction = skiff::nodes::direction::horizontal{};
      main_column_.apply({.fillY = true,
                          .relativeSize = skiff::scene::axes::kNone,
                          .grow = skiff::scene::axes::kX});
    } else {
      fStack.direction = skiff::nodes::direction::vertical{};
      main_column_.apply({.fillX = true,
                          .relativeSize = skiff::scene::axes::kNone,
                          .grow = skiff::scene::axes::kY});
    }
    this->apply({.fill = true, .background = v.paints.window_bg});

    inputs_.sync_from(v);
    std::get<0>(scroll_.fChildren).rebuild(queue_, v);

    toast_.reset();
    if (!v.toast_message.empty()) {
      toast_ = std::make_unique<ActionPill>(
          queue_,
          app::req::DismissToast{},
          v.toast_message + "  (dismiss)",
          v.paints.card_elevated,
          v.paints.button_hover,
          v.paints.text_primary,
          std::nullopt,
          36.0f,
          12.0f);
    }

    mini_player_.reset();
    if (v.active_tab != NavTab::now_playing) {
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

  void forEachChild(auto&& f) {
    if (wide_layout_) {
      if (nav_bar_) f(*nav_bar_);
      f(main_column_);
    } else {
      f(main_column_);
      if (nav_bar_) f(*nav_bar_);
    }
  }

private:
  struct MainColumn : public skiff::nodes::Stack {
    ActionPill* toast = nullptr;
    InputBar* inputs = nullptr;
    skiff::nodes::ScrollContainer<PageHost>* scroll = nullptr;
    MiniPlayerBar* mini = nullptr;
    void forEachChild(auto&& f) {
      if (toast) f(*toast);
      if (inputs && inputs->fState.fVisible) f(*inputs);
      if (scroll) f(*scroll);
      if (mini) f(*mini);
    }
  };

  app::RequestQueue* queue_ = nullptr;
  bool wide_layout_ = false;
  NavTab nav_tab_ = NavTab::now_playing;
  theme::Paints nav_paints_;
  std::unique_ptr<ActionPill> toast_;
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

private:
  WindowScene scene_;
};

}  // namespace pradio::ui
