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
  std::int32_t settings_reset_epoch = 0;

  PlaybackState playback_state = PlaybackState::stopped;
  std::string playback_detail = "Ready";
  AudioCodec active_codec = AudioCodec::unknown;
  std::optional<Station> current_station;
  TrackMeta current_track;
  bool track_pinned = false;
  bool current_track_marked_heard = false;
  std::int32_t sleep_remaining_sec = 0;

  bool system_volume_supported = false;
  double system_volume = 0.85;

  bool show_new_folder_form = false;
  bool show_add_station_form = false;
  bool show_rename_folder_form = false;
  std::string editing_station_id;
  bool show_custom_sleep_form = false;
  bool show_custom_sleep_dialog = false;
  std::int32_t sleep_draft_hours = 0;
  std::int32_t sleep_draft_minutes = 30;
  bool keyboard_open = false;

  bool audio_id_in_flight = false;
  std::optional<AudioIdResult> last_audio_id;

  bool embedded_llama_compiled = false;

  AcousticFeatures acoustic;
  UniquenessDecision last_decision;
  std::vector<UniquenessDecision> recent_decisions;
  std::vector<HistoryEntry> history;
  std::string audio_id_status;
  std::string last_action_note;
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
  std::string explore_language;
  std::string explore_country_code;
  std::string explore_codec;
  std::int32_t explore_bitrate_min = 0;
  std::int32_t explore_votes_min = 0;
  bool explore_https_only = false;
  std::string explore_order = "votes";
  bool explore_expand_countries = false;
  bool explore_expand_languages = false;
  bool explore_expand_tags = false;
  std::string active_explore_filter = "topvote";
  bool directory_loading = false;
  std::string directory_error;
  std::vector<Station> directory_results;
  bool directory_has_more = false;
  std::vector<Station> catalog_stations;
  bool catalog_syncing = false;
  std::int32_t catalog_progress = 0;
  std::string catalog_error;
  std::int64_t catalog_updated_ms = 0;
  std::vector<DirectoryCountry> directory_countries;
  std::vector<DirectoryFacet> directory_languages;
  std::vector<DirectoryFacet> directory_tags;

  std::string custom_name_draft;
  std::string custom_url_draft;
  std::string new_folder_draft;

  std::string toast_message;
  bool recording_active = false;
  std::int32_t recording_elapsed_sec = 0;
  std::string recording_status;
  std::string recording_path;
  std::string translated_station_name;
  std::string translated_track_title;
  std::string metadata_translation_status;
  std::string stream_transcript;
  std::string stream_translation;
  std::string translation_status;
  bool translation_in_flight = false;
  bool alarm_ringing = false;
  std::string active_alarm_label;
  std::int32_t alarm_draft_hour = 7;
  std::int32_t alarm_draft_minute = 0;
  std::uint32_t alarm_draft_weekdays = 0x3Eu;
  std::int32_t sched_draft_hour = 20;
  std::int32_t sched_draft_minute = 0;
  std::int32_t sched_draft_duration_sec = 1800;
  std::uint32_t sched_draft_weekdays = 0;
  std::vector<RecordingInfo> recordings;
  std::string playing_recording_path;
  double recording_playback_speed = 1.0;
  std::string favorites_query;
  float audio_level_l = 0.0f;
  float audio_level_r = 0.0f;
  double agc_gain_db = 0.0;
  std::string app_version = "1.0.0";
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
  t.fOnAccent = p.on_accent;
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
             float radius = metrics::kPillRadius,
             float min_width = 0.0f)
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
    if (min_width > 0.0f) {
      spec.minWidth = min_width;
    }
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

  // A pill whose request is built at press time from live input fields, so
  // editing a text box and immediately pressing Apply never sends stale text.
  ActionPill(app::RequestQueue* queue,
             std::function<app::Request()> action_provider,
             std::string label,
             skia::SkColor bg,
             skia::SkColor hover_bg,
             skia::SkColor fg,
             std::optional<skiff::nodes::IconShape> icon_shape = std::nullopt,
             float height = 40.0f,
             float radius = metrics::kPillRadius,
             float min_width = 0.0f)
      : ActionPill(queue,
                   app::Request{app::req::DismissToast{}},
                   std::move(label),
                   bg,
                   hover_bg,
                   fg,
                   std::move(icon_shape),
                   height,
                   radius,
                   min_width) {
    action_provider_ = std::move(action_provider);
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
    if (queue_ != nullptr) {
      queue_->push(action_provider_ ? action_provider_() : action_);
    }
    return true;
  }

private:
  app::RequestQueue* queue_ = nullptr;
  app::Request action_;
  std::function<app::Request()> action_provider_;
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
      : fill_(fill_colour), height_(height) {
    this->setHorizontal();
    this->setGap(0.0f);
    skiff::scene::Spec outer;
    outer.fillX = true;
    outer.height = height;
    outer.cornerRadius = height * 0.5f;
    outer.background = track_colour;
    outer.masking = true;
    this->apply(outer);
    set_fraction(fraction);
  }

  void set_fraction(double fraction) {
    const float clamped = std::max(0.02f, static_cast<float>(std::clamp(fraction, 0.0, 1.0)));
    if (fraction_ >= 0.0f && std::fabs(clamped - fraction_) < 0.0005f) return;
    fraction_ = clamped;
    skiff::scene::Spec inner;
    inner.relativeSize = skiff::scene::axes::kX;
    inner.width = clamped;
    inner.fillY = true;
    inner.cornerRadius = height_ * 0.5f;
    fill_.apply(inner);
    this->invalidateLayout();
  }

  void forEachChild(auto&& f) { f(fill_); }

private:
  skiff::nodes::Box<> fill_;
  float height_ = 10.0f;
  float fraction_ = -1.0f;
};

class VolumeSlider : public skiff::scene::Node {
public:
  VolumeSlider(app::RequestQueue* queue, double value, const theme::Paints& p)
      : queue_(queue),
        value_(std::clamp(value, 0.0, 1.0)),
        paints_(p) {
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.height = 44.0f;
    spec.cornerRadius = 22.0f;
    this->apply(spec);
    fState.setCursor(skiff::scene::cursor::hand{});
  }

  [[nodiscard]] bool acceptsInput() const { return true; }
  [[nodiscard]] bool hoverChangesAppearance() const { return true; }

  [[nodiscard]] skiff::scene::Semantics semantics() const {
    skiff::scene::Semantics s;
    s.fRole = skiff::scene::semantic_role::slider{};
    s.fLabel = "Volume";
    s.fValue = std::format("{:.0f}%", value_ * 100.0);
    return s;
  }

  [[nodiscard]] bool is_dragging() const noexcept { return dragging_; }

  void set_value_external(double v, const theme::Paints& p) {
    if (dragging_) return;
    const double clamped = std::clamp(v, 0.0, 1.0);
    if (std::fabs(clamped - value_) <= 0.0001 && paints_ == p) return;
    value_ = clamped;
    paints_ = p;
    this->markDamaged();
  }

  void set_value(double value) { set_value_external(value, paints_); }

  void drawSelf(skia::SkCanvas* canvas, float alpha) {
    if (canvas == nullptr || !fState.fVisible || fState.fAlpha <= 0.001f) return;
    const skia::SkRect& b = fState.fBounds;
    if (b.width() <= 1.0f || b.height() <= 1.0f) return;

    const float eff_alpha = alpha * fState.fAlpha;
    const float mid_y = b.centerY();
    constexpr float kThumbInset = 12.0f;
    const float track_left = b.fLeft + kThumbInset;
    const float track_right = std::max(track_left, b.fRight - kThumbInset);
    const float track_width = std::max(1.0f, track_right - track_left);
    const float cx = track_left + static_cast<float>(value_) * track_width;
    constexpr float kTrackHeight = 6.0f;
    constexpr float kTrackHalf = kTrackHeight * 0.5f;
    constexpr float kTrackRadius = kTrackHalf;

    auto colour_alpha = [](skia::SkColor colour, float a) -> float {
      return (static_cast<float>((colour >> 24) & 0xFFu) / 255.0f) * a;
    };
    auto fill_rounded = [&](const skia::SkRect& rect, float radius, skia::SkColor colour) {
      if (rect.width() <= 0.0f) return;
      skia::SkPaint paint;
      paint.setAntiAlias(true);
      paint.setColor(colour);
      paint.setAlphaf(colour_alpha(colour, eff_alpha));
      canvas->drawRRect(skia::SkRRect::MakeRectXY(rect, radius, radius), paint);
    };
    auto fill_circle = [&](float x, float y, float radius, skia::SkColor colour, float extra_alpha = 1.0f) {
      skia::SkPaint paint;
      paint.setAntiAlias(true);
      paint.setColor(colour);
      paint.setAlphaf(colour_alpha(colour, eff_alpha * extra_alpha));
      canvas->drawCircle(x, y, radius, paint);
    };

    const skia::SkColor inactive_colour =
        ((paints_.divider >> 24) & 0xFFu) >= 0x80u ? paints_.divider : paints_.window_bg;
    fill_rounded(
        skia::SkRect::MakeLTRB(track_left, mid_y - kTrackHalf, track_right, mid_y + kTrackHalf),
        kTrackRadius,
        inactive_colour);
    if (cx > track_left) {
      fill_rounded(
          skia::SkRect::MakeLTRB(track_left, mid_y - kTrackHalf, cx, mid_y + kTrackHalf),
          kTrackRadius,
          paints_.accent);
    }

    const bool active_thumb = dragging_ || fState.hovered();
    if (active_thumb) {
      constexpr float kHaloAlpha = static_cast<float>(0x33u) / 255.0f;
      fill_circle(cx, mid_y, 17.0f, paints_.accent, kHaloAlpha);
    }
    fill_circle(cx, mid_y, dragging_ ? 12.5f : 11.5f, paints_.card_bg);
    fill_circle(cx, mid_y, dragging_ ? 10.5f : 9.5f, paints_.accent);
  }

  using skiff::scene::Node::onPointer;

  void onPointer(skiff::scene::phase::target,
                 const skiff::scene::pointer::down& press,
                 skiff::scene::PointerReply& reply) {
    if (press.button > 1) return;
    dragging_ = true;
    last_sent_ = -1.0;
    apply_x(press.x, true);
    reply.capturePointer();
    reply.handle();
  }

  void onPointer(skiff::scene::phase::target,
                 const skiff::scene::pointer::move& move,
                 skiff::scene::PointerReply& reply) {
    if (!dragging_) return;
    apply_x(move.x, false);
    reply.handle();
  }

  void onPointer(skiff::scene::phase::target,
                 const skiff::scene::pointer::up& release,
                 skiff::scene::PointerReply& reply) {
    if (!dragging_) return;
    dragging_ = false;
    apply_x(release.x, false);
    this->markDamaged();
    reply.releasePointer();
    reply.handle();
  }

  void onPointer(skiff::scene::phase::target,
                 const skiff::scene::pointer::cancel&,
                 skiff::scene::PointerReply& reply) {
    if (!dragging_) return;
    dragging_ = false;
    this->markDamaged();
    reply.releasePointer();
    reply.handle();
  }

  [[nodiscard]] bool onClick(float x, float y) {
    if (!fState.fBounds.contains(x, y)) return false;
    last_sent_ = -1.0;
    apply_x(x, true);
    return true;
  }

private:
  [[nodiscard]] double fraction_at(float x) const noexcept {
    constexpr float kThumbInset = 12.0f;
    const float left = fState.fBounds.fLeft + kThumbInset;
    const float right = std::max(left, fState.fBounds.fRight - kThumbInset);
    const float w = std::max(1.0f, right - left);
    return std::clamp(static_cast<double>((x - left) / w), 0.0, 1.0);
  }

  void apply_x(float x, bool force_push) {
    const double frac = fraction_at(x);
    value_ = frac;
    this->markDamaged();
    if (force_push || last_sent_ < 0.0 || std::fabs(frac - last_sent_) >= 0.005) {
      last_sent_ = frac;
      if (queue_ != nullptr) {
        queue_->push(app::req::SetVolume{.volume = frac});
      }
    }
  }

  app::RequestQueue* queue_ = nullptr;
  double value_ = 0.85;
  double last_sent_ = -1.0;
  bool dragging_ = false;
  theme::Paints paints_;
};

class ToggleSwitch : public skiff::scene::Node {
public:
  ToggleSwitch(app::RequestQueue* queue,
               app::Request action,
               bool on,
               const theme::Paints& p,
               bool interactive = true)
      : queue_(queue), action_(std::move(action)), on_(on), interactive_(interactive), paints_(p) {
    skiff::scene::Spec spec;
    spec.width = 46.0f;
    spec.height = 26.0f;
    this->apply(spec);
    if (interactive_) {
      fState.setCursor(skiff::scene::cursor::hand{});
    }
  }

  [[nodiscard]] bool acceptsInput() const { return interactive_; }

  void drawSelf(skia::SkCanvas* canvas, float alpha) {
    if (canvas == nullptr) return;
    const skia::SkRect& b = fState.fBounds;
    if (b.width() <= 1.0f || b.height() <= 1.0f) return;
    const float eff_alpha = alpha * fState.fAlpha;
    const float radius = b.height() * 0.5f;
    skia::SkPaint track;
    track.setAntiAlias(true);
    const skia::SkColor track_colour = on_ ? paints_.accent : paints_.divider;
    track.setColor(track_colour);
    track.setAlphaf(((static_cast<float>((track_colour >> 24) & 0xFFu)) / 255.0f) * eff_alpha);
    canvas->drawRRect(skia::SkRRect::MakeRectXY(b, radius, radius), track);
    const float thumb_radius = radius - 3.0f;
    const float thumb_x = on_ ? (b.fRight - radius) : (b.fLeft + radius);
    const float thumb_y = b.centerY();
    skia::SkPaint thumb;
    thumb.setAntiAlias(true);
    const skia::SkColor thumb_colour = on_ ? paints_.on_accent : paints_.card_bg;
    thumb.setColor(thumb_colour);
    thumb.setAlphaf(((static_cast<float>((thumb_colour >> 24) & 0xFFu)) / 255.0f) * eff_alpha);
    canvas->drawCircle(thumb_x, thumb_y, thumb_radius, thumb);
  }

  [[nodiscard]] bool onClick(float x, float y) {
    if (!interactive_ || !fState.fBounds.contains(x, y)) return false;
    if (queue_ != nullptr) queue_->push(action_);
    return true;
  }

private:
  app::RequestQueue* queue_ = nullptr;
  app::Request action_;
  bool on_ = false;
  bool interactive_ = true;
  theme::Paints paints_;
};

class ToggleRow : public skiff::nodes::Stack {
public:
  ToggleRow(app::RequestQueue* queue,
            const std::string& label,
            app::Request action,
            bool on,
            const theme::Paints& p)
      : queue_(queue),
        action_(action),
        label_str_(label),
        on_(on),
        label_(label, metrics::kFontLabel, p.text_primary, true, false),
        toggle_(queue, std::move(action), on, p, false) {
    this->setHorizontal();
    this->setGap(12.0f);
    this->fStack.wrap = false;
    fStack.crossAlign = skiff::scene::align::kMiddle;
    label_col_.setHorizontal();
    label_col_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec col_spec;
    col_spec.grow = skiff::scene::axes::kX;
    col_spec.fillY = true;
    label_col_.apply(col_spec);
    skiff::scene::Spec label_spec;
    label_spec.fillX = true;
    label_spec.autoSize = skiff::scene::axes::kY;
    label_.apply(label_spec);
    label_col_.item = &label_;
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.height = 44.0f;
    spec.autoSize = skiff::scene::axes::kNone;
    spec.padding = {0.0f, 6.0f, 0.0f, 6.0f};
    spec.cornerRadius = 10.0f;
    spec.hoverBackground = p.button_hover;
    this->apply(spec);
    fState.setCursor(skiff::scene::cursor::hand{});
  }

  [[nodiscard]] bool acceptsInput() const { return true; }
  [[nodiscard]] bool hoverChangesAppearance() const { return true; }

  [[nodiscard]] skiff::scene::Semantics semantics() const {
    return skiff::scene::Semantics{
        .fRole = skiff::scene::semantic_role::button{},
        .fLabel = label_str_,
        .fValue = on_ ? "On" : "Off",
    };
  }

  [[nodiscard]] bool onClick(float x, float y) {
    if (!fState.fBounds.contains(x, y)) return false;
    if (queue_ != nullptr) queue_->push(action_);
    return true;
  }

  void forEachChild(auto&& f) {
    f(label_col_);
    f(toggle_);
  }

private:
  struct LabelCol : public skiff::nodes::Stack {
    TextLabel* item = nullptr;
    void forEachChild(auto&& f) {
      if (item) f(*item);
    }
  };
  app::RequestQueue* queue_ = nullptr;
  app::Request action_;
  std::string label_str_;
  bool on_ = false;
  TextLabel label_;
  LabelCol label_col_;
  ToggleSwitch toggle_;
};


class SegmentButton : public skiff::nodes::Stack {
public:
  SegmentButton(app::RequestQueue* queue,
                app::Request action,
                const std::string& label,
                bool selected,
                const theme::Paints& p)
      : queue_(queue),
        action_(std::move(action)),
        label_(std::move(label), metrics::kFontCaption, selected ? p.on_accent : p.text_primary, true, true) {
    this->setHorizontal();
    this->setGap(4.0f);
    fStack.crossAlign = skiff::scene::align::kMiddle;
    fStack.justify = skiff::scene::justify::middle{};
    skiff::scene::Spec spec;
    spec.grow = skiff::scene::axes::kX;
    spec.height = 38.0f;
    spec.background = selected ? p.accent : p.button_bg;
    spec.border = skiff::scene::Border{selected ? p.accent_hover : p.divider, 1.0f};
    spec.cornerRadius = metrics::kChipRadius;
    this->apply(spec);
    fState.setCursor(skiff::scene::cursor::hand{});
  }

  void forEachChild(auto&& f) { f(label_); }

  [[nodiscard]] bool acceptsInput() const { return true; }
  [[nodiscard]] bool hoverChangesAppearance() const { return true; }

  [[nodiscard]] bool onClick(float x, float y) {
    if (!fState.fBounds.contains(x, y)) return false;
    if (queue_ != nullptr) queue_->push(action_);
    return true;
  }

private:
  app::RequestQueue* queue_ = nullptr;
  app::Request action_;
  TextLabel label_;
};

class OptionGroup : public skiff::nodes::Stack {
public:
  OptionGroup(const std::string& title,
              const theme::Paints& p,
              float columns = 2.0f)
      : title_(title, metrics::kFontCaption, p.text_secondary, true, false),
        columns_(columns) {
    this->setGap(6.0f);
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    this->apply(spec);
  }

  void add_option(app::RequestQueue* queue,
                  app::Request action,
                  const std::string& label,
                  bool selected,
                  const theme::Paints& p) {
    const std::size_t per_row = static_cast<std::size_t>(std::max(1.0f, columns_));
    if (row_map_.empty() || row_map_.back().size() >= per_row) {
      rows_.emplace_back();
      rows_.back().setHorizontal();
      rows_.back().setGap(6.0f);
      skiff::scene::Spec rs;
      rs.fillX = true;
      rs.autoSize = skiff::scene::axes::kY;
      rows_.back().apply(rs);
      row_map_.emplace_back();
    }
    options_.emplace_back(queue, std::move(action), label, selected, p);
    row_map_.back().push_back(&options_.back());
    rows_.back().items = row_map_.back();
  }

  void forEachChild(auto&& f) {
    f(title_);
    for (auto& r : rows_) f(r);
  }

private:
  struct SegmentRow : public skiff::nodes::Stack {
    std::vector<SegmentButton*> items;
    void forEachChild(auto&& f) {
      for (auto* it : items) f(*it);
    }
  };
  TextLabel title_;
  float columns_ = 2.0f;
  std::vector<SegmentRow> rows_;
  std::vector<std::vector<SegmentButton*>> row_map_;
  std::deque<SegmentButton> options_;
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
  [[nodiscard]] static bool is_active_state(PlaybackState s) noexcept {
    return s == PlaybackState::playing || s == PlaybackState::connecting ||
           s == PlaybackState::buffering;
  }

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
        prev_btn_(queue,
                  app::req::PrevStation{},
                  "Prev",
                  v.paints.button_bg,
                  v.paints.button_hover,
                  v.paints.text_primary,
                  icons::previous(),
                  36.0f,
                  18.0f),
        toggle_btn_(queue,
                    is_active_state(v.playback_state)
                        ? app::Request{app::req::StopPlayback{}}
                        : app::Request{app::req::PlayStation{
                              .station_id = v.current_station ? v.current_station->id : std::string{},
                              .manual = true}},
                    v.playback_state == PlaybackState::playing
                        ? "Stop"
                        : (is_active_state(v.playback_state) ? "Cancel" : "Play"),
                    v.paints.accent,
                    v.paints.accent_hover,
                    v.paints.on_accent,
                    is_active_state(v.playback_state) ? icons::stop() : icons::play(),
                    36.0f,
                    18.0f),
        next_station_btn_(queue,
                          app::req::NextStation{},
                          "Next",
                          v.paints.button_bg,
                          v.paints.button_hover,
                          v.paints.text_primary,
                          icons::next_unique(),
                          36.0f,
                          18.0f),
        next_btn_(queue,
                  app::req::SwitchToNextUnique{},
                  "Unique",
                  v.paints.button_bg,
                  v.paints.button_hover,
                  v.paints.text_primary,
                  icons::sparkles(),
                  36.0f,
                  18.0f) {
    this->setHorizontal();
    this->setGap(8.0f);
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
    f(prev_btn_);
    f(toggle_btn_);
    f(next_station_btn_);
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
  ActionPill prev_btn_;
  ActionPill toggle_btn_;
  ActionPill next_station_btn_;
  ActionPill next_btn_;
};

class SnackbarBanner : public skiff::nodes::Stack {
public:
  SnackbarBanner(app::RequestQueue* queue,
                 std::string message,
                 const theme::Paints& p)
      : msg_col_(std::move(message), p),
        dismiss_btn_(queue,
                     app::req::DismissToast{},
                     "Dismiss",
                     p.button_bg,
                     p.button_hover,
                     p.text_primary,
                     std::nullopt,
                     32.0f,
                     14.0f) {
    this->setHorizontal();
    this->setGap(10.0f);
    fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    spec.padding = {8.0f, 14.0f, 8.0f, 10.0f};
    spec.background = p.card_elevated;
    spec.border = skiff::scene::Border{p.accent, 1.0f};
    spec.cornerRadius = 12.0f;
    this->apply(spec);
  }

  void forEachChild(auto&& f) {
    f(msg_col_);
    f(dismiss_btn_);
  }

private:
  struct MsgCol : public skiff::nodes::Stack {
    MsgCol(std::string message, const theme::Paints& p)
        : text(std::move(message), metrics::kFontLabel, p.text_primary, false, true) {
      this->setGap(0.0f);
      skiff::scene::Spec spec;
      spec.grow = skiff::scene::axes::kX;
      spec.autoSize = skiff::scene::axes::kY;
      this->apply(spec);
    }
    TextLabel text;
    void forEachChild(auto&& f) { f(text); }
  };
  MsgCol msg_col_;
  ActionPill dismiss_btn_;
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
