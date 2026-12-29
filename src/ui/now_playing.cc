// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:now_playing;

import std;
import skia;
import skiff.scene;
import skiff.nodes.flow;
import skiff.nodes.scroll;
import pradio.core;
import pradio.theme;
import pradio.app.requests;
import :metrics;
import :icons;
import :components;

export namespace pradio::ui {


class HistoryRow : public skiff::nodes::Stack {
public:
  HistoryRow(app::RequestQueue* queue,
             const HistoryEntry& entry,
             const theme::Paints& p)
      : col_(entry, p),
        replay_btn_(queue,
                    app::req::ReplayHistoryEntry{.played_epoch_ms = entry.played_epoch_ms},
                    "Replay",
                    p.button_bg,
                    p.button_hover,
                    p.text_primary,
                    icons::play(),
                    32.0f,
                    14.0f) {
    this->setHorizontal();
    this->setGap(8.0f);
    fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    spec.padding = {8.0f, 10.0f, 8.0f, 10.0f};
    spec.cornerRadius = 12.0f;
    spec.background = p.card_bg;
    spec.border = skiff::scene::Border{p.divider, 1.0f};
    this->apply(spec);
  }

  void forEachChild(auto&& f) {
    f(col_);
    f(replay_btn_);
  }

private:
  struct Col : public skiff::nodes::Stack {
    Col(const HistoryEntry& e, const theme::Paints& p)
        : title_(e.track_title.empty() ? e.station_name : e.track_title,
                 metrics::kFontLabel,
                 p.text_primary,
                 true,
                 true),
          meta_(std::format("{} | {}s{}",
                            e.station_name.empty() ? "Radio" : e.station_name,
                            e.duration_sec,
                            e.was_auto_switched ? " | auto-switch" : ""),
                metrics::kFontCaption,
                p.text_secondary,
                false,
                true) {
      this->setGap(2.0f);
      skiff::scene::Spec spec;
      spec.autoSize = skiff::scene::axes::kY;
      spec.grow = skiff::scene::axes::kX;
      this->apply(spec);
    }
    TextLabel title_;
    TextLabel meta_;
    void forEachChild(auto&& f) {
      f(title_);
      f(meta_);
    }
  };
  Col col_;
  ActionPill replay_btn_;
};

class NowPlayingPage : public skiff::nodes::Stack {
public:
  NowPlayingPage(app::RequestQueue* queue, const ViewState& v)
      : header_title_("Progressive Radio", metrics::kFontTitle, v.paints.text_primary, true, true),
        status_chip_(std::string(to_string(v.playback_state)) + " - " + v.playback_detail,
                     v.paints.card_elevated,
                     v.paints.text_secondary),
        station_name_(v.current_station ? v.current_station->name : "Select a station to listen",
                      metrics::kFontTitle,
                      v.paints.text_primary,
                      true,
                      false),
        track_title_(!v.current_track.raw_title.empty()
                         ? v.current_track.raw_title
                         : (v.current_station ? v.current_station->stream_url : "Open Folders or Explore"),
                     metrics::kFontBody,
                     v.paints.text_secondary,
                     false,
                     false),
        codec_chip_(v.current_station
                        ? std::format("{} {} kbps{}",
                                      v.current_station->codec.empty() ? std::string(to_string(v.active_codec))
                                                                       : v.current_station->codec,
                                      v.current_station->bitrate,
                                      v.current_station->country.empty()
                                          ? std::string{}
                                          : " - " + v.current_station->country)
                        : "Idle",
                    v.paints.card_elevated,
                    v.paints.text_secondary),
        unique_chip_(uniqueness_badge_label(v),
                     uniqueness_badge_colour(v),
                     v.paints.on_accent_soft),
        fx_chip_(fx_badge_label(v),
                 v.paints.card_elevated,
                 v.paints.text_secondary),
        visualizer_(v.acoustic.spectrum_bars,
                    v.paints,
                    v.settings.appearance.show_visualizer && v.playback_state == PlaybackState::playing),
        vu_left_bar_(v.audio_level_l, v.paints.card_elevated, v.paints.accent, 5.0f),
        vu_right_bar_(v.audio_level_r, v.paints.card_elevated, v.paints.unique_badge, 5.0f),
        novelty_label_(std::format("Acoustic Novelty: {}% | Decision: {} ({})",
                                   static_cast<int>(std::lround(v.acoustic.novelty_score * 100.0)),
                                   v.last_decision.reason.empty() ? "Monitoring live audio" : v.last_decision.reason,
                                   v.last_decision.source.empty() ? to_string(v.settings.uniqueness.mode)
                                                                  : v.last_decision.source),
                       metrics::kFontCaption,
                       v.paints.text_secondary,
                       false,
                       false),
        novelty_bar_(v.acoustic.novelty_score, v.paints.card_elevated, uniqueness_badge_colour(v), 10.0f),
        prev_btn_(queue,
                  app::req::PrevStation{},
                  "Prev",
                  v.paints.button_bg,
                  v.paints.button_hover,
                  v.paints.text_primary,
                  icons::previous(),
                  48.0f,
                  24.0f),
        play_stop_btn_(queue,
                       playback_is_active(v.playback_state)
                           ? app::Request{app::req::StopPlayback{}}
                           : app::Request{app::req::PlayStation{
                                 .station_id = v.current_station
                                                   ? v.current_station->id
                                                   : (!v.library.saved_stations.empty()
                                                          ? v.library.saved_stations.front().id
                                                          : std::string{}),
                                 .manual = true}},
                       v.playback_state == PlaybackState::playing
                           ? "Stop"
                           : (playback_is_active(v.playback_state) ? "Cancel" : "Play"),
                       v.paints.accent,
                       v.paints.accent_hover,
                       v.paints.on_accent,
                       playback_is_active(v.playback_state) ? icons::stop() : icons::play(),
                       48.0f,
                       24.0f),
        next_btn_(queue,
                  app::req::NextStation{},
                  "Next",
                  v.paints.button_bg,
                  v.paints.button_hover,
                  v.paints.text_primary,
                  icons::next_unique(),
                  48.0f,
                  24.0f),
        shuffle_btn_(queue,
                     app::req::ShuffleStation{},
                     "Shuffle",
                     v.paints.button_bg,
                     v.paints.button_hover,
                     v.paints.text_primary,
                     icons::shuffle(),
                     48.0f,
                     24.0f),
        next_unique_btn_(queue,
                         app::req::SwitchToNextUnique{},
                         "Next Unique",
                         v.paints.button_bg,
                         v.paints.button_hover,
                         v.paints.text_primary,
                         icons::sparkles(),
                         48.0f,
                         24.0f),
        mute_btn_(queue,
                  app::req::ToggleMute{},
                  v.settings.audio.muted ? "Unmute" : "Mute",
                  v.settings.audio.muted ? v.paints.repeat_badge : v.paints.button_bg,
                  v.settings.audio.muted ? v.paints.repeat_badge : v.paints.button_hover,
                  v.settings.audio.muted ? v.paints.on_accent_soft : v.paints.text_primary,
                  icons::speaker(),
                  48.0f,
                  24.0f),
        mark_heard_btn_(queue,
                        app::req::MarkCurrentAsHeard{},
                        v.current_track_marked_heard ? "Marked" : "Mark Heard",
                        v.current_track_marked_heard ? v.paints.accent_soft : v.paints.button_bg,
                        v.current_track_marked_heard ? v.paints.accent_soft : v.paints.button_hover,
                        v.current_track_marked_heard ? v.paints.on_accent_soft : v.paints.text_primary,
                        icons::check(),
                        40.0f,
                        16.0f,
                        114.0f),
        pin_btn_(queue,
                 app::req::TogglePinCurrentTrack{},
                 v.track_pinned ? "Pinned" : "Pin Track",
                 v.track_pinned ? v.paints.accent_soft : v.paints.button_bg,
                 v.track_pinned ? v.paints.accent_soft : v.paints.button_hover,
                 v.track_pinned ? v.paints.on_accent_soft : v.paints.text_primary,
                 icons::pin(),
                 40.0f,
                 16.0f,
                 112.0f),
        announce_btn_(queue,
                      app::req::AnnounceNow{},
                      v.tts_speaking ? "Speaking..." : "Speak Track",
                      v.tts_speaking ? v.paints.accent_soft : v.paints.button_bg,
                      v.tts_speaking ? v.paints.accent_soft : v.paints.button_hover,
                      v.tts_speaking ? v.paints.on_accent_soft : v.paints.text_primary,
                      icons::speaker(),
                      40.0f,
                      16.0f,
                      120.0f),
        identify_btn_(queue,
                      app::req::IdentifyCurrentTrack{},
                      v.audio_id_in_flight ? "Identifying..." : "Identify Song",
                      v.paints.accent,
                      v.paints.accent_hover,
                      v.paints.on_accent,
                      icons::explore(),
                      40.0f,
                      16.0f),
        check_btn_(queue,
                   app::req::ForceUniquenessCheck{},
                   v.llm_check_in_flight ? "Checking..." : "Check AI",
                   v.paints.button_bg,
                   v.paints.button_hover,
                   v.paints.text_primary,
                   icons::sparkles(),
                   40.0f,
                   16.0f),
        record_btn_(queue,
                    app::req::ToggleRecording{},
                    v.recording_active
                        ? std::format("Stop Rec {}", format_clock(v.recording_elapsed_sec))
                        : "Record",
                    v.recording_active ? v.paints.danger : v.paints.button_bg,
                    v.recording_active ? v.paints.danger : v.paints.button_hover,
                    v.recording_active ? v.paints.on_accent : v.paints.text_primary,
                    icons::timer(),
                    40.0f,
                    16.0f),
        copy_info_btn_(queue,
                       app::req::CopyCurrentTrackInfo{},
                       "Copy Info",
                       v.paints.button_bg,
                       v.paints.button_hover,
                       v.paints.text_primary,
                       std::nullopt,
                       40.0f,
                       16.0f),
        alarm_title_(v.active_alarm_label.empty()
                         ? std::string("Radio Alarm Ringing")
                         : ("Alarm: " + v.active_alarm_label),
                     metrics::kFontHeadline,
                     v.paints.on_accent,
                     true,
                     true),
        alarm_snooze_btn_(queue,
                          app::req::SnoozeAlarm{},
                          "Snooze (5m)",
                          v.paints.card_bg,
                          v.paints.button_hover,
                          v.paints.text_primary,
                          icons::timer(),
                          36.0f,
                          14.0f),
        alarm_dismiss_btn_(queue,
                           app::req::DismissAlarm{},
                           "Dismiss Alarm",
                           v.paints.danger,
                           v.paints.danger,
                           v.paints.on_accent,
                           icons::stop(),
                           36.0f,
                           14.0f),
        recording_note_(v.recording_status,
                        metrics::kFontCaption,
                        v.recording_active ? v.paints.danger : v.paints.text_secondary,
                        v.recording_active,
                        false),
        translation_note_(build_translation_note(v),
                          metrics::kFontCaption,
                          v.translation_in_flight ? v.paints.accent : v.paints.text_secondary,
                          false,
                          false),
        audio_id_note_(build_audio_id_note(v),
                       metrics::kFontCaption,
                       v.last_audio_id && v.last_audio_id->matched ? v.paints.unique_badge
                                                                   : (v.last_audio_id && !v.last_audio_id->error.empty()
                                                                          ? v.paints.danger
                                                                          : v.paints.text_muted),
                       false,
                       true),
        action_note_(v.last_action_note.empty() ? std::string("Tap Check AI for an on-demand verdict")
                                                : v.last_action_note,
                     metrics::kFontCaption,
                     v.last_action_note.empty() ? v.paints.text_muted : v.paints.text_secondary,
                     false,
                     true),
        history_title_("Track Log & Replay", metrics::kFontCaption, v.paints.text_muted, true, true),
        history_clear_btn_(queue,
                           app::req::ClearTrackHistory{},
                           "Clear",
                           v.paints.button_bg,
                           v.paints.button_hover,
                           v.paints.danger,
                           std::nullopt,
                           30.0f,
                           14.0f),
        vol_label_(build_volume_sleep_summary(v),
                   metrics::kFontLabel,
                   v.paints.text_secondary,
                   false,
                   true),
        vol_slider_(queue, effective_volume(v), v.paints),
        vol_mode_btn_(queue,
                      app::req::SetVolumeMode{.mode = v.settings.audio.volume_mode == VolumeControlMode::system
                                                          ? VolumeControlMode::app
                                                          : VolumeControlMode::system},
                      v.settings.audio.volume_mode == VolumeControlMode::system
                          ? "Volume: System"
                          : "Volume: App",
                      v.settings.audio.volume_mode == VolumeControlMode::system && v.system_volume_supported
                          ? v.paints.accent_soft
                          : v.paints.button_bg,
                      v.settings.audio.volume_mode == VolumeControlMode::system && v.system_volume_supported
                          ? v.paints.accent_soft
                          : v.paints.button_hover,
                      v.settings.audio.volume_mode == VolumeControlMode::system && v.system_volume_supported
                          ? v.paints.on_accent_soft
                          : v.paints.text_primary,
                      icons::speaker(),
                      36.0f,
                      14.0f),
        vol_down_btn_(queue,
                      app::req::AdjustVolume{.delta = -0.05},
                      "-5%",
                      v.paints.button_bg,
                      v.paints.button_hover,
                      v.paints.text_primary,
                      std::nullopt,
                      36.0f,
                      14.0f),
        vol_up_btn_(queue,
                    app::req::AdjustVolume{.delta = 0.05},
                    "+5%",
                    v.paints.button_bg,
                    v.paints.button_hover,
                    v.paints.text_primary,
                    std::nullopt,
                    36.0f,
                    14.0f),
        sleep_off_btn_(queue,
                       app::req::SetSleepTimer{.minutes = 0},
                       "Sleep Off",
                       v.sleep_remaining_sec == 0 ? v.paints.accent_soft : v.paints.button_bg,
                       v.sleep_remaining_sec == 0 ? v.paints.accent_soft : v.paints.button_hover,
                       v.sleep_remaining_sec == 0 ? v.paints.on_accent_soft : v.paints.text_primary,
                       icons::timer(),
                       36.0f,
                       14.0f),
        sleep_15_btn_(queue,
                      app::req::SetSleepTimer{.minutes = 15},
                      "15m",
                      v.paints.button_bg,
                      v.paints.button_hover,
                      v.paints.text_primary,
                      std::nullopt,
                      36.0f,
                      14.0f),
        sleep_30_btn_(queue,
                      app::req::SetSleepTimer{.minutes = 30},
                      "30m",
                      v.paints.button_bg,
                      v.paints.button_hover,
                      v.paints.text_primary,
                      std::nullopt,
                      36.0f,
                      14.0f),
        sleep_60_btn_(queue,
                      app::req::SetSleepTimer{.minutes = 60},
                      "60m",
                      v.paints.button_bg,
                      v.paints.button_hover,
                      v.paints.text_primary,
                      std::nullopt,
                      36.0f,
                      14.0f),
        sleep_minus5_btn_(queue,
                          app::req::AdjustSleepTimer{.delta_minutes = -5},
                          "-5m",
                          v.paints.button_bg,
                          v.paints.button_hover,
                          v.paints.text_primary,
                          std::nullopt,
                          36.0f,
                          14.0f),
        sleep_plus5_btn_(queue,
                         app::req::AdjustSleepTimer{.delta_minutes = 5},
                         "+5m",
                         v.paints.button_bg,
                         v.paints.button_hover,
                         v.paints.text_primary,
                         std::nullopt,
                         36.0f,
                         14.0f),
        sleep_custom_btn_(queue,
                          app::req::ToggleCustomSleepForm{
                              .show = !(v.show_custom_sleep_dialog || v.show_custom_sleep_form)},
                          "Custom...",
                          (v.show_custom_sleep_dialog || v.show_custom_sleep_form) ? v.paints.accent
                                                                                    : v.paints.button_bg,
                          (v.show_custom_sleep_dialog || v.show_custom_sleep_form) ? v.paints.accent_hover
                                                                                    : v.paints.button_hover,
                          (v.show_custom_sleep_dialog || v.show_custom_sleep_form) ? v.paints.on_accent
                                                                                    : v.paints.text_primary,
                          std::nullopt,
                          36.0f,
                          14.0f) {
    this->setGap(metrics::kSpaceMd);
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    spec.padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd};
    this->apply(spec);

    history_card_.setGap(8.0f);
    skiff::scene::Spec hist_spec;
    hist_spec.fillX = true;
    hist_spec.autoSize = skiff::scene::axes::kY;
    hist_spec.padding = {14.0f, 16.0f, 14.0f, 16.0f};
    hist_spec.cornerRadius = metrics::kCardRadius;
    hist_spec.background = v.paints.card_bg;
    hist_spec.border = skiff::scene::Border{v.paints.divider, 1.0f};
    history_card_.apply(hist_spec);
    history_title_.setText(std::format("Track Log & Replay ({} entries)", v.history.size()));
    {
      const std::size_t max_rows = 8;
      const std::size_t start = v.history.size() > max_rows ? v.history.size() - max_rows : 0;
      for (std::size_t i = v.history.size(); i > start; --i) {
        history_rows_.emplace_back(queue, v.history[i - 1], v.paints);
      }
    }
    history_card_.title = &history_title_;
    history_card_.rows = &history_rows_;
    history_card_.clear_btn = &history_clear_btn_;

    chips_row_.setHorizontal();
    chips_row_.setGap(8.0f);
    chips_row_.fStack.wrap = true;
    skiff::scene::Spec row_spec;
    row_spec.fillX = true;
    row_spec.autoSize = skiff::scene::axes::kY;
    chips_row_.apply(row_spec);

    transport_row_.setHorizontal();
    transport_row_.setGap(10.0f);
    transport_row_.fStack.wrap = true;
    skiff::scene::Spec transport_spec;
    transport_spec.fillX = true;
    transport_spec.autoSize = skiff::scene::axes::kY;
    transport_row_.apply(transport_spec);

    actions_row_.setHorizontal();
    actions_row_.setGap(8.0f);
    actions_row_.fStack.wrap = true;
    skiff::scene::Spec actions_spec;
    actions_spec.fillX = true;
    actions_spec.autoSize = skiff::scene::axes::kY;
    actions_row_.apply(actions_spec);

    vol_row_.setHorizontal();
    vol_row_.setGap(8.0f);
    vol_row_.fStack.wrap = true;
    vol_row_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec vol_row_spec;
    vol_row_spec.fillX = true;
    vol_row_spec.autoSize = skiff::scene::axes::kY;
    vol_row_.apply(vol_row_spec);

    sleep_row_.setHorizontal();
    sleep_row_.setGap(8.0f);
    sleep_row_.fStack.wrap = true;
    sleep_row_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec sleep_row_spec;
    sleep_row_spec.fillX = true;
    sleep_row_spec.autoSize = skiff::scene::axes::kY;
    sleep_row_.apply(sleep_row_spec);

    hero_card_.setGap(12.0f);
    skiff::scene::Spec hero_spec;
    hero_spec.fillX = true;
    hero_spec.autoSize = skiff::scene::axes::kY;
    hero_spec.padding = {18.0f, 18.0f, 18.0f, 18.0f};
    hero_spec.cornerRadius = metrics::kCardRadius;
    hero_spec.background = v.paints.card_bg;
    hero_spec.border = skiff::scene::Border{v.paints.divider, 1.0f};
    hero_card_.apply(hero_spec);

    util_card_.setGap(10.0f);
    skiff::scene::Spec util_spec;
    util_spec.fillX = true;
    util_spec.autoSize = skiff::scene::axes::kY;
    util_spec.padding = {14.0f, 16.0f, 14.0f, 16.0f};
    util_spec.cornerRadius = metrics::kCardRadius;
    util_spec.background = v.paints.card_bg;
    util_spec.border = skiff::scene::Border{v.paints.divider, 1.0f};
    util_card_.apply(util_spec);

    chips_row_.items = {&codec_chip_, &unique_chip_, &fx_chip_};
    transport_row_.items = {&prev_btn_, &play_stop_btn_, &next_btn_, &shuffle_btn_,
                            &next_unique_btn_, &mute_btn_};
    actions_row_.items = {&mark_heard_btn_, &pin_btn_, &announce_btn_, &identify_btn_,
                          &check_btn_, &record_btn_, &copy_info_btn_};
    alarm_banner_.setGap(8.0f);
    skiff::scene::Spec alarm_spec;
    alarm_spec.fillX = true;
    alarm_spec.autoSize = skiff::scene::axes::kY;
    alarm_spec.padding = {12.0f, 14.0f, 12.0f, 14.0f};
    alarm_spec.cornerRadius = metrics::kCardRadius;
    alarm_spec.background = v.paints.accent;
    alarm_banner_.apply(alarm_spec);
    alarm_btn_row_.setHorizontal();
    alarm_btn_row_.setGap(8.0f);
    alarm_btn_row_.fStack.wrap = true;
    skiff::scene::Spec ab_spec;
    ab_spec.fillX = true;
    ab_spec.autoSize = skiff::scene::axes::kY;
    alarm_btn_row_.apply(ab_spec);
    alarm_btn_row_.items = {&alarm_snooze_btn_, &alarm_dismiss_btn_};
    alarm_banner_.title = &alarm_title_;
    alarm_banner_.buttons = &alarm_btn_row_;
    alarm_ringing_ = v.alarm_ringing;
    vol_row_.mode = &vol_mode_btn_;
    vol_row_.down = &vol_down_btn_;
    vol_row_.up = &vol_up_btn_;
    sleep_row_.items = {&sleep_off_btn_, &sleep_15_btn_, &sleep_30_btn_, &sleep_60_btn_,
                        &sleep_minus5_btn_, &sleep_plus5_btn_, &sleep_custom_btn_};

    hero_card_.station = &station_name_;
    hero_card_.track = &track_title_;
    hero_card_.chips = &chips_row_;
    hero_card_.viz = &visualizer_;
    hero_card_.vu_left = &vu_left_bar_;
    hero_card_.vu_right = &vu_right_bar_;
    hero_card_.nov_label = &novelty_label_;
    hero_card_.nov_bar = &novelty_bar_;
    hero_card_.transport = &transport_row_;
    hero_card_.actions = &actions_row_;
    hero_card_.recording_note = v.recording_status.empty() ? nullptr : &recording_note_;
    hero_card_.translation_note =
        build_translation_note(v).empty() ? nullptr : &translation_note_;
    hero_card_.audio_id_note = &audio_id_note_;
    hero_card_.action_note = &action_note_;

    util_card_.label = &vol_label_;
    util_card_.vol_slider = &vol_slider_;
    util_card_.vol_row = &vol_row_;
    util_card_.sleep_row = &sleep_row_;
  }

  void update_visualizer(const std::array<float, 24>& bars,
                         float level_l,
                         float level_r,
                         const theme::Paints& p,
                         bool active) {
    visualizer_.set_bars(bars, p, active);
    vu_left_bar_.set_fraction(active ? static_cast<double>(level_l) : 0.0);
    vu_right_bar_.set_fraction(active ? static_cast<double>(level_r) : 0.0);
  }

  void update_volume(double effective_vol, const theme::Paints& p, std::string summary_text) {
    vol_slider_.set_value_external(effective_vol, p);
    vol_label_.setText(std::move(summary_text));
  }

  [[nodiscard]] bool is_volume_dragging() const noexcept {
    return vol_slider_.is_dragging();
  }

  void forEachChild(auto&& f) {
    f(header_title_);
    f(status_chip_);
    if (alarm_ringing_) f(alarm_banner_);
    f(hero_card_);
    if (util_card_.vol_slider) f(util_card_);
    f(history_card_);
  }

private:
  [[nodiscard]] static bool playback_is_active(PlaybackState state) noexcept {
    return state == PlaybackState::playing || state == PlaybackState::connecting ||
           state == PlaybackState::buffering;
  }

  [[nodiscard]] static double effective_volume(const ViewState& v) noexcept {
    if (v.settings.audio.volume_mode == VolumeControlMode::system && v.system_volume_supported) {
      return std::clamp(v.system_volume, 0.0, 1.0);
    }
    return std::clamp(v.settings.audio.volume, 0.0, 1.0);
  }

  [[nodiscard]] static std::string build_volume_sleep_summary(const ViewState& v) {
    const bool use_sys =
        (v.settings.audio.volume_mode == VolumeControlMode::system && v.system_volume_supported);
    const int pct = static_cast<int>(std::lround(effective_volume(v) * 100.0));
    const std::string sleep_txt =
        v.sleep_remaining_sec > 0
            ? std::format("{}m {}s", v.sleep_remaining_sec / 60, v.sleep_remaining_sec % 60)
            : std::string("Off");
    return std::format("Volume: {}% ({})  |  Sleep Timer: {}", pct, use_sys ? "System" : "App", sleep_txt);
  }

  [[nodiscard]] static std::string build_translation_note(const ViewState& v) {
    std::string out;
    if (!v.translated_station_name.empty()) {
      out += "Station: " + v.translated_station_name;
    }
    if (!v.translated_track_title.empty()) {
      if (!out.empty()) out += "\n";
      out += "Track: " + v.translated_track_title;
    }
    if (!v.stream_transcript.empty() && v.settings.translation.show_original) {
      if (!out.empty()) out += "\n";
      out += "Speech: " + v.stream_transcript;
    }
    if (!v.stream_translation.empty()) {
      if (!out.empty()) out += "\n";
      out += "Translated: " + v.stream_translation;
    }
    if (!v.translation_status.empty()) {
      if (!out.empty()) out += "\n";
      out += v.translation_status;
    }
    if (!v.metadata_translation_status.empty() && out.find("Station:") == std::string::npos &&
        out.find("Track:") == std::string::npos) {
      if (!out.empty()) out += "\n";
      out += v.metadata_translation_status;
    }
    if (out.empty() && v.settings.translation.enabled) {
      return "Neural translation enabled";
    }
    return out;
  }

  [[nodiscard]] static std::string format_clock(std::int32_t sec) {
    if (sec < 0) sec = 0;
    return std::format("{:02d}:{:02d}", sec / 60, sec % 60);
  }

  [[nodiscard]] static std::string build_audio_id_note(const ViewState& v) {
    if (v.audio_id_in_flight) return "Audio identification in progress...";
    if (!v.audio_id_status.empty()) return v.audio_id_status;
    if (v.last_audio_id) {
      if (v.last_audio_id->matched) {
        std::string text = "Identified: ";
        if (!v.last_audio_id->artist.empty()) text += v.last_audio_id->artist + " - ";
        text += v.last_audio_id->title.empty() ? "Unknown title" : v.last_audio_id->title;
        if (!v.last_audio_id->provider_name.empty()) {
          text += " (" + v.last_audio_id->provider_name + ")";
        }
        return text;
      }
      if (!v.last_audio_id->error.empty()) {
        return "Audio ID error: " + v.last_audio_id->error;
      }
      return "No matching track found";
    }
    if (v.settings.audio_id.provider == AudioIdProviderKind::off) {
      return "Audio identification is off (enable in Settings > Audio ID).";
    }
    return std::format("Audio ID ready ({})", to_string(v.settings.audio_id.provider));
  }

  struct ChipsRow : public skiff::nodes::Stack {
    std::vector<BadgeChip*> items;
    void forEachChild(auto&& f) {
      for (auto* it : items) f(*it);
    }
  };
  struct ButtonsRow : public skiff::nodes::Stack {
    std::vector<ActionPill*> items;
    void forEachChild(auto&& f) {
      for (auto* it : items) f(*it);
    }
  };
  struct VolRow : public skiff::nodes::Stack {
    ActionPill* mode = nullptr;
    ActionPill* down = nullptr;
    ActionPill* up = nullptr;
    void forEachChild(auto&& f) {
      if (mode) f(*mode);
      if (down) f(*down);
      if (up) f(*up);
    }
  };
  struct HeroCard : public skiff::nodes::Stack {
    TextLabel* station = nullptr;
    TextLabel* track = nullptr;
    ChipsRow* chips = nullptr;
    SpectrumVisualizer* viz = nullptr;
    MeterBar* vu_left = nullptr;
    MeterBar* vu_right = nullptr;
    TextLabel* nov_label = nullptr;
    MeterBar* nov_bar = nullptr;
    ButtonsRow* transport = nullptr;
    ButtonsRow* actions = nullptr;
    TextLabel* recording_note = nullptr;
    TextLabel* translation_note = nullptr;
    TextLabel* audio_id_note = nullptr;
    TextLabel* action_note = nullptr;
    void forEachChild(auto&& f) {
      f(*station);
      f(*track);
      f(*chips);
      f(*viz);
      if (vu_left) f(*vu_left);
      if (vu_right) f(*vu_right);
      f(*nov_label);
      f(*nov_bar);
      f(*transport);
      f(*actions);
      if (recording_note) f(*recording_note);
      if (translation_note) f(*translation_note);
      if (audio_id_note) f(*audio_id_note);
      if (action_note) f(*action_note);
    }
  };
  struct HistoryCard : public skiff::nodes::Stack {
    TextLabel* title = nullptr;
    std::vector<HistoryRow>* rows = nullptr;
    ActionPill* clear_btn = nullptr;
    void forEachChild(auto&& f) {
      if (title) f(*title);
      if (clear_btn) f(*clear_btn);
      if (rows) {
        for (auto& row : *rows) f(row);
      }
    }
  };
  struct UtilCard : public skiff::nodes::Stack {
    TextLabel* label = nullptr;
    VolumeSlider* vol_slider = nullptr;
    VolRow* vol_row = nullptr;
    ButtonsRow* sleep_row = nullptr;
    void forEachChild(auto&& f) {
      if (label) f(*label);
      if (vol_slider) f(*vol_slider);
      if (vol_row) f(*vol_row);
      if (sleep_row) f(*sleep_row);
    }
  };

  struct AlarmBanner : public skiff::nodes::Stack {
    TextLabel* title = nullptr;
    ButtonsRow* buttons = nullptr;
    void forEachChild(auto&& f) {
      if (title) f(*title);
      if (buttons) f(*buttons);
    }
  };

  [[nodiscard]] static std::string fx_badge_label(const ViewState& v) {
    const auto& fx = v.settings.audio.fx;
    std::string parts;
    auto add = [&](std::string_view part) {
      if (!parts.empty()) parts += " | ";
      parts += part;
    };
    if (fx.eq_enabled) add(std::format("EQ: {}", to_string(fx.eq_preset)));
    if (fx.loudness_normalization) add("AGC");
    if (fx.drc_mode != DrcMode::off) add(std::format("DRC: {}", to_string(fx.drc_mode)));
    if (parts.empty()) return "DSP: Direct";
    return parts;
  }

  TextLabel header_title_;
  BadgeChip status_chip_;
  TextLabel station_name_;
  TextLabel track_title_;
  BadgeChip codec_chip_;
  BadgeChip unique_chip_;
  BadgeChip fx_chip_;
  SpectrumVisualizer visualizer_;
  MeterBar vu_left_bar_;
  MeterBar vu_right_bar_;
  TextLabel novelty_label_;
  MeterBar novelty_bar_;
  ActionPill prev_btn_;
  ActionPill play_stop_btn_;
  ActionPill next_btn_;
  ActionPill shuffle_btn_;
  ActionPill next_unique_btn_;
  ActionPill mute_btn_;
  ActionPill mark_heard_btn_;
  ActionPill pin_btn_;
  ActionPill announce_btn_;
  ActionPill identify_btn_;
  ActionPill check_btn_;
  ActionPill record_btn_;
  ActionPill copy_info_btn_;
  TextLabel alarm_title_;
  ActionPill alarm_snooze_btn_;
  ActionPill alarm_dismiss_btn_;
  ButtonsRow alarm_btn_row_;
  AlarmBanner alarm_banner_;
  bool alarm_ringing_ = false;
  TextLabel recording_note_;
  TextLabel translation_note_;
  TextLabel audio_id_note_;
  TextLabel action_note_;
  TextLabel history_title_;
  ActionPill history_clear_btn_;
  HistoryCard history_card_;
  std::vector<HistoryRow> history_rows_;
  TextLabel vol_label_;
  VolumeSlider vol_slider_;
  ActionPill vol_mode_btn_;
  ActionPill vol_down_btn_;
  ActionPill vol_up_btn_;
  ActionPill sleep_off_btn_;
  ActionPill sleep_15_btn_;
  ActionPill sleep_30_btn_;
  ActionPill sleep_60_btn_;
  ActionPill sleep_minus5_btn_;
  ActionPill sleep_plus5_btn_;
  ActionPill sleep_custom_btn_;

  ChipsRow chips_row_;
  ButtonsRow transport_row_;
  ButtonsRow actions_row_;
  VolRow vol_row_;
  ButtonsRow sleep_row_;
  HeroCard hero_card_;
  UtilCard util_card_;
};

}  // namespace pradio::ui
