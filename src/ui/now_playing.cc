// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:now_playing;

import std;
import skia;
import skiff.scene;
import skiff.nodes.flow;
import skiff.nodes.scroll;
import pradio.core;
import pradio.app.requests;
import :metrics;
import :icons;
import :components;

export namespace pradio::ui {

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
                     v.paints.window_bg),
        visualizer_(v.acoustic.spectrum_bars,
                    v.paints,
                    v.settings.appearance.show_visualizer && v.playback_state == PlaybackState::playing),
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
        play_stop_btn_(queue,
                       (v.playback_state == PlaybackState::playing ||
                        v.playback_state == PlaybackState::connecting ||
                        v.playback_state == PlaybackState::buffering)
                           ? app::Request{app::req::StopPlayback{}}
                           : app::Request{app::req::PlayStation{
                                 .station_id = v.current_station
                                                   ? v.current_station->id
                                                   : (!v.library.saved_stations.empty()
                                                          ? v.library.saved_stations.front().id
                                                          : std::string{}),
                                 .manual = true}},
                       (v.playback_state == PlaybackState::playing ||
                        v.playback_state == PlaybackState::connecting ||
                        v.playback_state == PlaybackState::buffering)
                           ? "Stop"
                           : "Play",
                       v.paints.accent,
                       v.paints.accent_soft,
                       v.paints.window_bg,
                       v.playback_state == PlaybackState::playing ? icons::stop() : icons::play(),
                       48.0f,
                       24.0f),
        next_unique_btn_(queue,
                         app::req::SwitchToNextUnique{},
                         "Next Unique",
                         v.paints.button_bg,
                         v.paints.button_hover,
                         v.paints.text_primary,
                         icons::next_unique(),
                         48.0f,
                         24.0f),
        mute_btn_(queue,
                  app::req::ToggleMute{},
                  v.settings.audio.muted ? "Unmute" : "Mute",
                  v.settings.audio.muted ? v.paints.repeat_badge : v.paints.button_bg,
                  v.paints.button_hover,
                  v.settings.audio.muted ? v.paints.window_bg : v.paints.text_primary,
                  icons::speaker(),
                  48.0f,
                  24.0f),
        mark_heard_btn_(queue,
                        app::req::MarkCurrentAsHeard{},
                        "Mark Heard",
                        v.paints.button_bg,
                        v.paints.button_hover,
                        v.paints.text_primary,
                        icons::check(),
                        40.0f,
                        16.0f),
        pin_btn_(queue,
                 app::req::TogglePinCurrentTrack{},
                 v.track_pinned ? "Track Pinned" : "Pin Track",
                 v.track_pinned ? v.paints.accent_soft : v.paints.button_bg,
                 v.paints.button_hover,
                 v.paints.text_primary,
                 icons::pin(),
                 40.0f,
                 16.0f),
        announce_btn_(queue,
                      app::req::AnnounceNow{},
                      v.tts_speaking ? "Speaking..." : "Announce",
                      v.paints.button_bg,
                      v.paints.button_hover,
                      v.paints.text_primary,
                      icons::speaker(),
                      40.0f,
                      16.0f),
        check_btn_(queue,
                   app::req::ForceUniquenessCheck{},
                   "Check AI",
                   v.paints.button_bg,
                   v.paints.button_hover,
                   v.paints.text_primary,
                   icons::sparkles(),
                   40.0f,
                   16.0f),
        vol_label_(std::format("Volume: {}%  |  Sleep Timer: {}",
                               static_cast<int>(std::lround(v.settings.audio.volume * 100.0)),
                               v.sleep_remaining_sec > 0
                                   ? std::format("{}m {}s", v.sleep_remaining_sec / 60, v.sleep_remaining_sec % 60)
                                   : std::string("Off")),
                   metrics::kFontLabel,
                   v.paints.text_secondary,
                   false,
                   true),
        vol_down_btn_(queue,
                      app::req::SetVolume{.volume = std::clamp(v.settings.audio.volume - 0.10, 0.0, 1.0)},
                      "Vol -10%",
                      v.paints.button_bg,
                      v.paints.button_hover,
                      v.paints.text_primary,
                      std::nullopt,
                      36.0f,
                      14.0f),
        vol_up_btn_(queue,
                    app::req::SetVolume{.volume = std::clamp(v.settings.audio.volume + 0.10, 0.0, 1.0)},
                    "Vol +10%",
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
                       v.paints.button_hover,
                       v.paints.text_primary,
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
                      14.0f) {
    this->setGap(metrics::kSpaceMd);
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    spec.padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd};
    this->apply(spec);

    // Organize sub-rows cleanly using lightweight wrapper stacks.
    chips_row_.setHorizontal();
    chips_row_.setGap(8.0f);
    chips_row_.fStack.wrap = true;
    chips_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});

    transport_row_.setHorizontal();
    transport_row_.setGap(10.0f);
    transport_row_.fStack.wrap = true;
    transport_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});

    actions_row_.setHorizontal();
    actions_row_.setGap(8.0f);
    actions_row_.fStack.wrap = true;
    actions_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});

    util_row_.setHorizontal();
    util_row_.setGap(8.0f);
    util_row_.fStack.wrap = true;
    util_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});

    hero_card_.setGap(12.0f);
    hero_card_.apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {18.0f, 18.0f, 18.0f, 18.0f},
        .cornerRadius = metrics::kCardRadius,
        .background = v.paints.card_bg,
        .border = skiff::scene::Border{v.paints.divider, 1.0f},
    });

    util_card_.setGap(10.0f);
    util_card_.apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {14.0f, 16.0f, 14.0f, 16.0f},
        .cornerRadius = metrics::kCardRadius,
        .background = v.paints.card_bg,
        .border = skiff::scene::Border{v.paints.divider, 1.0f},
    });

    chips_row_.items = {&codec_chip_, &unique_chip_};
    transport_row_.items = {&play_stop_btn_, &next_unique_btn_, &mute_btn_};
    actions_row_.items = {&mark_heard_btn_, &pin_btn_, &announce_btn_, &check_btn_};
    util_row_.items = {&vol_down_btn_, &vol_up_btn_, &sleep_off_btn_, &sleep_15_btn_, &sleep_30_btn_, &sleep_60_btn_};

    hero_card_.station = &station_name_;
    hero_card_.track = &track_title_;
    hero_card_.chips = &chips_row_;
    hero_card_.viz = &visualizer_;
    hero_card_.nov_label = &novelty_label_;
    hero_card_.nov_bar = &novelty_bar_;
    hero_card_.transport = &transport_row_;
    hero_card_.actions = &actions_row_;

    util_card_.label = &vol_label_;
    util_card_.row = &util_row_;
  }

  void update_visualizer(const std::array<float, 24>& bars,
                         const theme::Paints& p,
                         bool active) {
    visualizer_.set_bars(bars, p, active);
  }

  void forEachChild(auto&& f) {
    f(header_title_);
    f(status_chip_);
    f(hero_card_);
    f(util_card_);
  }

private:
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
  struct HeroCard : public skiff::nodes::Stack {
    TextLabel* station = nullptr;
    TextLabel* track = nullptr;
    ChipsRow* chips = nullptr;
    SpectrumVisualizer* viz = nullptr;
    TextLabel* nov_label = nullptr;
    MeterBar* nov_bar = nullptr;
    ButtonsRow* transport = nullptr;
    ButtonsRow* actions = nullptr;
    void forEachChild(auto&& f) {
      f(*station);
      f(*track);
      f(*chips);
      f(*viz);
      f(*nov_label);
      f(*nov_bar);
      f(*transport);
      f(*actions);
    }
  };
  struct UtilCard : public skiff::nodes::Stack {
    TextLabel* label = nullptr;
    ButtonsRow* row = nullptr;
    void forEachChild(auto&& f) {
      f(*label);
      f(*row);
    }
  };

  TextLabel header_title_;
  BadgeChip status_chip_;
  TextLabel station_name_;
  TextLabel track_title_;
  BadgeChip codec_chip_;
  BadgeChip unique_chip_;
  SpectrumVisualizer visualizer_;
  TextLabel novelty_label_;
  MeterBar novelty_bar_;
  ActionPill play_stop_btn_;
  ActionPill next_unique_btn_;
  ActionPill mute_btn_;
  ActionPill mark_heard_btn_;
  ActionPill pin_btn_;
  ActionPill announce_btn_;
  ActionPill check_btn_;
  TextLabel vol_label_;
  ActionPill vol_down_btn_;
  ActionPill vol_up_btn_;
  ActionPill sleep_off_btn_;
  ActionPill sleep_15_btn_;
  ActionPill sleep_30_btn_;
  ActionPill sleep_60_btn_;

  ChipsRow chips_row_;
  ButtonsRow transport_row_;
  ButtonsRow actions_row_;
  ButtonsRow util_row_;
  HeroCard hero_card_;
  UtilCard util_card_;
};

}  // namespace pradio::ui
