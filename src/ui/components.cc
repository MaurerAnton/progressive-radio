// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:components;

import std;
import skia;
import skiff.scene;
import skiff.nodes.box;
import skiff.nodes.flow;
import skiff.nodes.icon;
import skiff.nodes.scroll;
import skiff.nodes.text;
import skiff.widgets.theme;
import pradio.core;
import pradio.theme;
import pradio.theme.palette;
import pradio.agent;
import pradio.app.requests;
import :metrics;
import :icons;

export namespace pradio::ui {

struct ViewState {
  AppSettings settings;
  LibraryState library;
  theme::Paints paints;
  theme::ColorScheme scheme;

  NavTab active_tab = NavTab::now_playing;
  std::string selected_folder_id = "default";
  std::int32_t settings_section = 0;

  PlaybackState playback_state = PlaybackState::stopped;
  std::string playback_detail = "Ready";
  AudioCodec active_codec = AudioCodec::unknown;
  std::optional<Station> current_station;
  TrackMeta current_track;
  bool track_pinned = false;
  std::int32_t sleep_remaining_sec = 0;

  AcousticFeatures acoustic;
  UniquenessDecision last_decision;
  std::vector<UniquenessDecision> recent_decisions;
  std::vector<ProbeResult> probe_results;
  std::size_t vault_blocks = 0;
  std::size_t vault_landmarks = 0;
  agent::BudgetStats llm_budget;
  bool llm_check_in_flight = false;

  bool tts_speaking = false;
  std::string last_announcement;

  std::string explore_query;
  std::string explore_tag;
  std::string explore_country;
  bool directory_loading = false;
  std::string directory_error;
  std::vector<Station> directory_results;

  std::string custom_name_draft;
  std::string custom_url_draft;
  std::string new_folder_draft;

  std::string toast_message;
  std::string app_version = "0.1.1";
  float viewport_width = 430.0f;
  float viewport_height = 860.0f;
};

[[nodiscard]] inline skiff::widgets::Theme make_widget_theme(const theme::Paints& p) {
  skiff::widgets::Theme t;
  t.fSurface = p.card_elevated;
  t.fSurfaceHover = p.button_hover;
  t.fSurfaceActive = p.accent_soft;
  t.fText = p.text_primary;
  t.fLabel = p.text_secondary;
  t.fTextDim = p.text_muted;
  t.fTextFaint = p.text_muted;
  t.fAccent = p.accent;
  t.fOnAccent = p.window_bg;
  t.fCorner = 12.0f;
  t.fFontSize = metrics::kFontBody;
  t.fRowHeight = 44.0f;
  t.fPaddingX = 14.0f;
  return t;
}

class TextLabel : public skiff::nodes::Text {
public:
  TextLabel(std::string text,
            float size,
            skia::SkColor colour,
            bool bold = false,
            bool elide = false)
      : skiff::nodes::Text(std::move(text), size, colour, bold, false) {
    if (elide) this->setElided(true);
  }
};

class ActionPill : public skiff::nodes::Stack {
public:
  ActionPill(app::RequestQueue* queue,
             app::Request action,
             std::string label,
             skia::SkColor bg,
             skia::SkColor hover_bg,
             skia::SkColor fg,
             std::optional<skiff::nodes::IconShape> icon_shape = std::nullopt,
             float height = 40.0f,
             float radius = metrics::kPillRadius)
      : queue_(queue),
        action_(std::move(action)),
        label_str_(label),
        text_(std::move(label), metrics::kFontLabel, fg, true, true) {
    this->setHorizontal();
    this->setGap(8.0f);
    fStack.crossAlign = skiff::scene::align::kMiddle;
    fStack.justify = skiff::scene::justify::middle{};
    skiff::scene::Spec spec;
    spec.height = height;
    spec.autoSize = skiff::scene::axes::kX;
    spec.padding = {6.0f, 14.0f, 6.0f, 14.0f};
    spec.background = bg;
    spec.hoverBackground = hover_bg;
    spec.cornerRadius = radius;
    this->apply(spec);
    fState.setCursor(skiff::scene::cursor::hand{});

    if (icon_shape) {
      icon_.emplace(std::move(*icon_shape), fg);
      skiff::scene::Spec ispec;
      ispec.width = 18.0f;
      ispec.height = 18.0f;
      icon_->apply(ispec);
    }
  }

  void forEachChild(auto&& f) {
    if (icon_) f(*icon_);
    f(text_);
  }

  [[nodiscard]] bool acceptsInput() const { return true; }
  [[nodiscard]] bool hoverChangesAppearance() const { return true; }

  [[nodiscard]] skiff::scene::Semantics semantics() const {
    return skiff::scene::Semantics{
        .fRole = skiff::scene::semantic_role::button{},
        .fLabel = label_str_,
    };
  }

  [[nodiscard]] bool onClick(float x, float y) {
    if (!fState.fBounds.contains(x, y)) return false;
    if (queue_ != nullptr) queue_->push(action_);
    return true;
  }

private:
  app::RequestQueue* queue_ = nullptr;
  app::Request action_;
  std::string label_str_;
  std::optional<skiff::nodes::Icon> icon_;
  TextLabel text_;
};

class BadgeChip : public skiff::nodes::Stack {
public:
  BadgeChip(std::string label, skia::SkColor bg, skia::SkColor fg)
      : text_(std::move(label), metrics::kFontCaption, fg, true, true) {
    this->setHorizontal();
    fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec spec;
    spec.autoSize = skiff::scene::axes::kBoth;
    spec.padding = {4.0f, 10.0f, 4.0f, 10.0f};
    spec.background = bg;
    spec.cornerRadius = 10.0f;
    this->apply(spec);
  }

  void forEachChild(auto&& f) { f(text_); }

private:
  TextLabel text_;
};

class MeterBar : public skiff::nodes::Stack {
public:
  MeterBar(double fraction,
           skia::SkColor track_colour,
           skia::SkColor fill_colour,
           float height = 10.0f)
      : fill_(fill_colour) {
    this->setHorizontal();
    this->setGap(0.0f);
    skiff::scene::Spec outer;
    outer.fillX = true;
    outer.height = height;
    outer.cornerRadius = height * 0.5f;
    outer.background = track_colour;
    outer.masking = true;
    this->apply(outer);

    const float clamped = static_cast<float>(std::clamp(fraction, 0.0, 1.0));
    skiff::scene::Spec inner;
    inner.relativeSize = skiff::scene::axes::kX;
    inner.width = std::max(0.02f, clamped);
    inner.fillY = true;
    inner.cornerRadius = height * 0.5f;
    fill_.apply(inner);
  }

  void forEachChild(auto&& f) { f(fill_); }

private:
  skiff::nodes::Box<> fill_;
};

class SpectrumVisualizer : public skiff::nodes::Stack {
public:
  SpectrumVisualizer(const std::array<float, 24>& bars,
                     const theme::Paints& p,
                     bool active) {
    this->setHorizontal();
    this->setGap(4.0f);
    fStack.crossAlign = skiff::scene::align::kEnd;
    fStack.justify = skiff::scene::justify::space_between{};
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.height = 76.0f;
    spec.padding = {8.0f, 10.0f, 8.0f, 10.0f};
    spec.background = p.card_elevated;
    spec.cornerRadius = 14.0f;
    this->apply(spec);

    bars_.reserve(bars.size());
    for (std::size_t i = 0; i < bars.size(); ++i) {
      const float level = active ? std::clamp(bars[i], 0.06f, 1.0f) : 0.08f;
      const skia::SkColor col = (level > 0.72f) ? p.visualizer_peak : p.visualizer_bar;
      bars_.emplace_back(col);
      skiff::scene::Spec bspec;
      bspec.grow = skiff::scene::axes::kX;
      bspec.minWidth = 4.0f;
      bspec.height = std::max(5.0f, level * 58.0f);
      bspec.cornerRadius = 3.0f;
      bars_.back().apply(bspec);
    }
  }

  void set_bars(const std::array<float, 24>& bars,
                const theme::Paints& p,
                bool active) {
    if (bars_.size() != bars.size()) return;
    bool layout_changed = false;
    for (std::size_t i = 0; i < bars.size(); ++i) {
      const float level = active ? std::clamp(bars[i], 0.06f, 1.0f) : 0.08f;
      const skia::SkColor col = (level > 0.72f) ? p.visualizer_peak : p.visualizer_bar;
      const float new_h = std::max(5.0f, level * 58.0f);
      bars_[i].setColour(col);
      if (std::fabs(bars_[i].fState.fHeight - new_h) > 0.5f) {
        skiff::scene::Spec bspec;
        bspec.grow = skiff::scene::axes::kX;
        bspec.minWidth = 4.0f;
        bspec.height = new_h;
        bspec.cornerRadius = 3.0f;
        bars_[i].apply(bspec);
        layout_changed = true;
      }
    }
    if (layout_changed) {
      this->invalidateLayout();
    }
  }

  void forEachChild(auto&& f) {
    for (auto& b : bars_) f(b);
  }

private:
  std::vector<skiff::nodes::Box<>> bars_;
};

class NavButton : public skiff::nodes::Stack {
public:
  NavButton(app::RequestQueue* queue,
            NavTab tab,
            std::string label,
            skiff::nodes::IconShape icon_shape,
            bool selected,
            const theme::Paints& p,
            bool rail)
      : queue_(queue),
        tab_(tab),
        label_str_(label),
        icon_(std::move(icon_shape), selected ? p.accent : p.text_secondary),
        text_(std::move(label), metrics::kFontCaption, selected ? p.accent : p.text_secondary, selected, true) {
    this->setGap(4.0f);
    fStack.crossAlign = skiff::scene::align::kMiddle;
    fStack.justify = skiff::scene::justify::middle{};
    skiff::scene::Spec spec;
    if (rail) {
      spec.fillX = true;
      spec.height = 60.0f;
    } else {
      spec.grow = skiff::scene::axes::kX;
      spec.height = metrics::kBottomNavHeight - 10.0f;
    }
    spec.padding = {6.0f, 6.0f, 6.0f, 6.0f};
    spec.background = selected ? p.accent_soft : 0x00000000u;
    spec.hoverBackground = p.button_hover;
    spec.cornerRadius = 14.0f;
    this->apply(spec);
    fState.setCursor(skiff::scene::cursor::hand{});

    skiff::scene::Spec ispec;
    ispec.width = 20.0f;
    ispec.height = 20.0f;
    icon_.apply(ispec);
  }

  void forEachChild(auto&& f) {
    f(icon_);
    f(text_);
  }

  [[nodiscard]] bool acceptsInput() const { return true; }
  [[nodiscard]] bool hoverChangesAppearance() const { return true; }

  [[nodiscard]] skiff::scene::Semantics semantics() const {
    return skiff::scene::Semantics{
        .fRole = skiff::scene::semantic_role::button{},
        .fLabel = label_str_,
    };
  }

  [[nodiscard]] bool onClick(float x, float y) {
    if (!fState.fBounds.contains(x, y)) return false;
    if (queue_ != nullptr) queue_->push(app::req::SelectTab{.tab = tab_});
    return true;
  }

private:
  app::RequestQueue* queue_ = nullptr;
  NavTab tab_;
  std::string label_str_;
  skiff::nodes::Icon icon_;
  TextLabel text_;
};

class NavigationBar : public skiff::nodes::Stack {
public:
  NavigationBar(app::RequestQueue* queue,
                NavTab active,
                const theme::Paints& p,
                bool rail) {
    if (!rail) {
      this->setHorizontal();
      this->setGap(4.0f);
      fStack.crossAlign = skiff::scene::align::kMiddle;
    } else {
      this->setGap(8.0f);
      fStack.crossAlign = skiff::scene::align::kMiddle;
    }

    skiff::scene::Spec spec;
    if (rail) {
      spec.width = metrics::kNavRailWidth;
      spec.fillY = true;
      spec.padding = {12.0f, 8.0f, 12.0f, 8.0f};
    } else {
      spec.fillX = true;
      spec.height = metrics::kBottomNavHeight;
      spec.padding = {5.0f, 8.0f, 5.0f, 8.0f};
    }
    spec.background = p.nav_bg;
    spec.border = skiff::scene::Border{p.divider, 1.0f};
    this->apply(spec);

    buttons_.reserve(5);
    buttons_.emplace_back(queue, NavTab::now_playing, "Radio", icons::radio(),
                          active == NavTab::now_playing, p, rail);
    buttons_.emplace_back(queue, NavTab::favorites, "Folders", icons::folder(),
                          active == NavTab::favorites, p, rail);
    buttons_.emplace_back(queue, NavTab::explore, "Explore", icons::explore(),
                          active == NavTab::explore, p, rail);
    buttons_.emplace_back(queue, NavTab::ai_monitor, "AI", icons::sparkles(),
                          active == NavTab::ai_monitor, p, rail);
    buttons_.emplace_back(queue, NavTab::settings, "Settings", icons::settings(),
                          active == NavTab::settings, p, rail);
  }

  void forEachChild(auto&& f) {
    for (auto& b : buttons_) f(b);
  }

private:
  std::vector<NavButton> buttons_;
};

class MiniPlayerBar : public skiff::nodes::Stack {
public:
  MiniPlayerBar(app::RequestQueue* queue, const ViewState& v)
      : title_col_(v.current_station ? v.current_station->name : "No station selected",
                   !v.current_track.raw_title.empty() ? v.current_track.raw_title : v.playback_detail,
                   v.paints),
        open_btn_(queue,
                  app::req::SelectTab{.tab = NavTab::now_playing},
                  "Open",
                  v.paints.button_bg,
                  v.paints.button_hover,
                  v.paints.text_primary,
                  std::nullopt,
                  36.0f,
                  14.0f),
        toggle_btn_(queue,
                    v.playback_state == PlaybackState::playing ||
                            v.playback_state == PlaybackState::connecting ||
                            v.playback_state == PlaybackState::buffering
                        ? app::Request{app::req::StopPlayback{}}
                        : app::Request{app::req::PlayStation{
                              .station_id = v.current_station ? v.current_station->id : std::string{},
                              .manual = true}},
                    v.playback_state == PlaybackState::playing ? "Stop" : "Play",
                    v.paints.accent,
                    v.paints.accent_soft,
                    v.paints.window_bg,
                    v.playback_state == PlaybackState::playing ? icons::stop() : icons::play(),
                    36.0f,
                    18.0f),
        next_btn_(queue,
                  app::req::SwitchToNextUnique{},
                  "Unique",
                  v.paints.button_bg,
                  v.paints.button_hover,
                  v.paints.text_primary,
                  icons::next_unique(),
                  36.0f,
                  18.0f) {
    this->setHorizontal();
    this->setGap(10.0f);
    fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.height = metrics::kMiniPlayerHeight;
    spec.padding = {8.0f, 14.0f, 8.0f, 14.0f};
    spec.background = v.paints.mini_player_bg;
    spec.border = skiff::scene::Border{v.paints.divider, 1.0f};
    this->apply(spec);
  }

  void forEachChild(auto&& f) {
    f(title_col_);
    f(open_btn_);
    f(toggle_btn_);
    f(next_btn_);
  }

private:
  struct TitleCol : public skiff::nodes::Stack {
    TitleCol(std::string station, std::string track, const theme::Paints& p)
        : station_text(std::move(station), metrics::kFontBody, p.text_primary, true, true),
          track_text(std::move(track), metrics::kFontCaption, p.text_secondary, false, true) {
      this->setGap(2.0f);
      skiff::scene::Spec tc;
      tc.grow = skiff::scene::axes::kX;
      tc.autoSize = skiff::scene::axes::kY;
      this->apply(tc);
    }
    TextLabel station_text;
    TextLabel track_text;
    void forEachChild(auto&& f) {
      f(station_text);
      f(track_text);
    }
  };
  TitleCol title_col_;
  ActionPill open_btn_;
  ActionPill toggle_btn_;
  ActionPill next_btn_;
};

template <class... Children>
class PanelStack : public skiff::nodes::Stack {
public:
  explicit PanelStack(bool horizontal, float gap, skiff::scene::Spec spec, Children... children)
      : children_(std::move(children)...) {
    if (horizontal) this->setHorizontal();
    this->setGap(gap);
    this->apply(spec);
  }

  void forEachChild(auto&& f) {
    std::apply([&](auto&... each) { (f(each), ...); }, children_);
  }

private:
  std::tuple<Children...> children_;
};

[[nodiscard]] inline skia::SkColor uniqueness_badge_colour(const ViewState& v) {
  if (v.llm_check_in_flight) return v.paints.probing_badge;
  switch (v.last_decision.content_type) {
    case ContentType::ad: return v.paints.ad_badge;
    case ContentType::jingle:
    case ContentType::repeat: return v.paints.repeat_badge;
    case ContentType::silence: return v.paints.text_muted;
    case ContentType::music:
    case ContentType::talk:
    case ContentType::unknown:
      return v.last_decision.is_unique ? v.paints.unique_badge : v.paints.repeat_badge;
  }
  return v.paints.unique_badge;
}

[[nodiscard]] inline std::string uniqueness_badge_label(const ViewState& v) {
  if (v.settings.uniqueness.mode == UniquenessMode::off) return "Uniqueness: Off";
  if (v.llm_check_in_flight) return "Analyzing...";
  const int pct = static_cast<int>(std::lround(std::clamp(v.acoustic.novelty_score, 0.0, 1.0) * 100.0));
  if (v.last_decision.is_unique) {
    return std::format("Unique {}% ({})", pct, to_string(v.last_decision.content_type));
  }
  return std::format("Non-unique {}% ({})", pct, to_string(v.last_decision.content_type));
}

}  // namespace pradio::ui
