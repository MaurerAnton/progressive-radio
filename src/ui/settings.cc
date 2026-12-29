// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:settings;

import std;
import skia;
import skiff.scene;
import skiff.nodes.flow;
import pradio.core;
import pradio.audio.fx;
import pradio.scheduler;
import pradio.recordings;
import pradio.theme;
import pradio.theme.palette;
import pradio.app.requests;
import :metrics;
import :icons;
import :components;

export namespace pradio::ui {

class SettingsPage : public skiff::nodes::Stack {
public:
  SettingsPage(app::RequestQueue* queue, const ViewState& v)
      : heading_("Settings", metrics::kFontTitle, v.paints.text_primary, true, true),
        summary_(build_section_summary(v), metrics::kFontCaption, v.paints.text_secondary, false, false),
        about_text_(std::format(
                        "Progressive Radio {}\n"
                        "License: GNU Affero General Public License v3.0 only (AGPL-3.0-only)\n"
                        "Pure C++26 modules + SDL3 + Skia/skiff. Zero ads, zero tracking.",
                        v.app_version),
                    metrics::kFontCaption,
                    v.paints.text_muted,
                    false,
                    false) {
    this->setGap(metrics::kSpaceMd);
    skiff::scene::Spec page_spec;
    page_spec.fillX = true;
    page_spec.autoSize = skiff::scene::axes::kY;
    page_spec.padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd};
    this->apply(page_spec);

    section_row_.setHorizontal();
    section_row_.setGap(8.0f);
    section_row_.fStack.wrap = true;
    skiff::scene::Spec row_spec;
    row_spec.fillX = true;
    row_spec.autoSize = skiff::scene::axes::kY;
    section_row_.apply(row_spec);

    constexpr std::array<std::string_view, 10> kSections = {
        "Audio",
        "Uniqueness",
        "LLM & Local AI",
        "Audio ID",
        "Announcer",
        "Appearance",
        "Translation",
        "Alarms & Schedules",
        "Recordings",
        "Data & About",
    };
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(kSections.size()); ++i) {
      const bool sel = (v.settings_section == i);
      section_btns_.emplace_back(queue,
                                 app::req::SelectSettingsSection{.section = i},
                                 std::string(kSections[static_cast<std::size_t>(i)]),
                                 sel ? v.paints.accent : v.paints.card_elevated,
                                 sel ? v.paints.accent_hover : v.paints.button_hover,
                                 sel ? v.paints.on_accent : v.paints.text_primary,
                                 std::nullopt,
                                 36.0f,
                                 16.0f);
    }
    section_row_.items = &section_btns_;

    skiff::scene::Spec card_spec;
    card_spec.fillX = true;
    card_spec.autoSize = skiff::scene::axes::kY;
    card_spec.padding = {14.0f, 16.0f, 14.0f, 16.0f};
    card_spec.cornerRadius = metrics::kCardRadius;
    card_spec.background = v.paints.card_bg;
    card_spec.border = skiff::scene::Border{v.paints.divider, 1.0f};

    controls_column_.setGap(10.0f);
    controls_column_.apply(card_spec);
    controls_column_.toggles = &toggles_;
    controls_column_.groups = &groups_;
    controls_column_.primaries = &single_rows_;

    populate_section_controls(queue, v);

    footer_row_.setHorizontal();
    footer_row_.setGap(8.0f);
    footer_row_.fStack.wrap = true;
    skiff::scene::Spec footer_spec;
    footer_spec.fillX = true;
    footer_spec.autoSize = skiff::scene::axes::kY;
    footer_row_.apply(footer_spec);

    save_btn_ = std::make_unique<ActionPill>(
        queue,
        app::req::SaveSettingsNow{},
        "Save Settings",
        v.paints.accent,
        v.paints.accent_hover,
        v.paints.on_accent,
        icons::check(),
        38.0f,
        16.0f);
    reset_section_btn_ = std::make_unique<ActionPill>(
        queue,
        app::req::ResetSettingsSection{.section = v.settings_section},
        "Reset Section",
        v.paints.button_bg,
        v.paints.button_hover,
        v.paints.text_primary,
        std::nullopt,
        38.0f,
        16.0f);
    reset_all_btn_ = std::make_unique<ActionPill>(
        queue,
        app::req::ResetSettings{},
        "Reset All",
        v.paints.button_bg,
        v.paints.button_hover,
        v.paints.danger,
        icons::trash(),
        38.0f,
        16.0f);
    footer_btns_.push_back(save_btn_.get());
    footer_btns_.push_back(reset_section_btn_.get());
    footer_btns_.push_back(reset_all_btn_.get());
    footer_row_.items = &footer_btns_;
  }

  void forEachChild(auto&& f) {
    f(heading_);
    f(summary_);
    f(section_row_);
    f(controls_column_);
    f(footer_row_);
    f(about_text_);
  }

private:
  void populate_section_controls(app::RequestQueue* queue, const ViewState& v) {
    const auto& p = v.paints;
    auto add_toggle = [&](app::Request action, std::string label, bool on) {
      toggles_.emplace_back(queue, std::move(label), std::move(action), on, p);
      controls_column_.entries.push_back({ControlColumn::Kind::toggle, toggles_.size() - 1});
    };
    auto add_option = [&](app::Request action, std::string label, bool selected) {
      if (active_group_ == nullptr) return;
      active_group_->add_option(queue, std::move(action), std::move(label), selected, p);
    };
    auto begin_group = [&](const std::string& title) -> OptionGroup* {
      groups_.emplace_back(title, p, 2.0f);
      active_group_ = &groups_.back();
      controls_column_.entries.push_back({ControlColumn::Kind::group, groups_.size() - 1});
      return active_group_;
    };
    auto add_primary = [&](app::Request action, std::string label, bool highlighted = false) {
      primary_.emplace_back(queue,
                            std::move(action),
                            std::move(label),
                            highlighted ? p.accent : p.button_bg,
                            highlighted ? p.accent_hover : p.button_hover,
                            highlighted ? p.on_accent : p.text_primary,
                            std::nullopt,
                            38.0f,
                            14.0f);
      single_rows_.emplace_back();
      auto& row = single_rows_.back();
      row.setHorizontal();
      row.setGap(8.0f);
      row.fStack.wrap = true;
      skiff::scene::Spec rs;
      rs.fillX = true;
      rs.autoSize = skiff::scene::axes::kY;
      row.apply(rs);
      row.items = {&primary_.back()};
      controls_column_.entries.push_back({ControlColumn::Kind::primary, single_rows_.size() - 1});
    };

    switch (v.settings_section) {
      case 0: {  // Audio
        AudioConfig a = v.settings.audio;
        begin_group("Volume Mode");
        {
          AudioConfig next = a;
          next.volume_mode = VolumeControlMode::system;
          add_option(app::req::UpdateAudioConfig{next},
                     "System (default)",
                     a.volume_mode == VolumeControlMode::system);
        }
        {
          AudioConfig next = a;
          next.volume_mode = VolumeControlMode::app;
          add_option(app::req::UpdateAudioConfig{next},
                     "App",
                     a.volume_mode == VolumeControlMode::app);
        }
        {
          AudioConfig next = a;
          next.keep_screen_on = !a.keep_screen_on;
          add_toggle(app::req::UpdateAudioConfig{next}, "Keep Screen On", a.keep_screen_on);
        }
        {
          AudioConfig next = a;
          next.background_playback = !a.background_playback;
          add_toggle(app::req::UpdateAudioConfig{next}, "Background Playback", a.background_playback);
        }
        {
          AudioConfig next = a;
          next.auto_reconnect = !a.auto_reconnect;
          add_toggle(app::req::UpdateAudioConfig{next}, "Auto-Reconnect", a.auto_reconnect);
        }
        {
          AudioConfig next = a;
          next.sleep_fade_out = !a.sleep_fade_out;
          add_toggle(app::req::UpdateAudioConfig{next}, "Sleep Fade-Out", a.sleep_fade_out);
        }
        begin_group("Audio Buffer");
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kBuffers = {{
            {300, "300 ms"},
            {600, "600 ms (default)"},
            {900, "900 ms"},
            {1500, "1500 ms"},
        }};
        for (const auto& [ms, label] : kBuffers) {
          AudioConfig next = a;
          next.buffer_ms = ms;
          add_option(app::req::UpdateAudioConfig{next},
                     std::string(label),
                     a.buffer_ms == ms);
        }
        begin_group("Recording Max Duration");
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 9> kRecDurations = {{
            {0, "Unlimited"},
            {30, "30 sec"},
            {60, "1 min"},
            {180, "3 min"},
            {300, "5 min (default)"},
            {600, "10 min"},
            {900, "15 min"},
            {1800, "30 min"},
            {3600, "60 min"},
        }};
        for (const auto& [sec, label] : kRecDurations) {
          AudioConfig next = a;
          next.record_duration_sec = sec;
          add_option(app::req::UpdateAudioConfig{next},
                     std::string(label),
                     a.record_duration_sec == sec);
        }

        // Pro Audio DSP: 5-band graphic EQ, AGC loudness norm, DRC, limiter, station gain.
        {
          AudioConfig next = a;
          next.fx.eq_enabled = !a.fx.eq_enabled;
          add_toggle(app::req::UpdateAudioConfig{next}, "5-Band Equalizer", a.fx.eq_enabled);
        }
        begin_group(std::format("EQ Preset ({})", audio::fx::preset_display_name(a.fx.eq_preset)));
        constexpr std::array<EqPreset, 8> kEqPresets = {
            EqPreset::flat,
            EqPreset::bass_boost,
            EqPreset::vocal_radio,
            EqPreset::rock,
            EqPreset::jazz,
            EqPreset::classical,
            EqPreset::electronic,
            EqPreset::late_night,
        };
        for (const EqPreset preset : kEqPresets) {
          AudioConfig next = a;
          next.fx.eq_preset = preset;
          next.fx.eq_bands_db = audio::fx::preset_bands_db(preset);
          next.fx.eq_enabled = (preset != EqPreset::flat);
          add_option(app::req::UpdateAudioConfig{next},
                     std::string(audio::fx::preset_display_name(preset)),
                     a.fx.eq_preset == preset);
        }
        const std::array<double, 5> active_bands =
            (a.fx.eq_preset == EqPreset::custom) ? a.fx.eq_bands_db
                                                 : audio::fx::preset_bands_db(a.fx.eq_preset);
        for (std::size_t bi = 0; bi < 5u; ++bi) {
          const double cur_db = active_bands[bi];
          begin_group(std::format("EQ {} ({:+.1f} dB)", audio::fx::kEqBandLabels[bi], cur_db));
          constexpr std::array<std::pair<double, std::string_view>, 5> kBandSteps = {{
              {-3.0, "-3 dB"},
              {-1.5, "-1.5 dB"},
              {0.0, "0 dB"},
              {1.5, "+1.5 dB"},
              {3.0, "+3 dB"},
          }};
          for (const auto& [delta, label] : kBandSteps) {
            AudioConfig next = a;
            next.fx.eq_bands_db = active_bands;
            next.fx.eq_bands_db[bi] =
                (delta == 0.0) ? 0.0 : std::clamp(cur_db + delta, -12.0, 12.0);
            next.fx.eq_preset = EqPreset::custom;
            next.fx.eq_enabled = true;
            add_option(app::req::UpdateAudioConfig{next},
                       std::string(label),
                       delta == 0.0 && std::fabs(cur_db) < 0.05);
          }
        }
        {
          AudioConfig next = a;
          next.fx.loudness_normalization = !a.fx.loudness_normalization;
          add_toggle(app::req::UpdateAudioConfig{next},
                     "Loudness Normalization (AGC)",
                     a.fx.loudness_normalization);
        }
        begin_group("Dynamic Range (DRC)");
        constexpr std::array<DrcMode, 3> kDrcModes = {
            DrcMode::off,
            DrcMode::gentle,
            DrcMode::night_strong,
        };
        for (const DrcMode mode : kDrcModes) {
          AudioConfig next = a;
          next.fx.drc_mode = mode;
          add_option(app::req::UpdateAudioConfig{next},
                     std::string(audio::fx::drc_display_name(mode)),
                     a.fx.drc_mode == mode);
        }
        {
          AudioConfig next = a;
          next.fx.limiter_enabled = !a.fx.limiter_enabled;
          add_toggle(app::req::UpdateAudioConfig{next},
                     "Soft-Knee Peak Limiter",
                     a.fx.limiter_enabled);
        }
        if (v.current_station) {
          const std::string& sid = v.current_station->id;
          const auto git = a.fx.station_gain_db.find(sid);
          const double cur_gain = (git != a.fx.station_gain_db.end()) ? git->second : 0.0;
          begin_group(std::format("Station Gain Trim: {} ({:+.1f} dB)",
                                  v.current_station->name, cur_gain));
          constexpr std::array<std::pair<double, std::string_view>, 5> kGainSteps = {{
              {-3.0, "-3 dB"},
              {-1.5, "-1.5 dB"},
              {0.0, "0 dB"},
              {1.5, "+1.5 dB"},
              {3.0, "+3 dB"},
          }};
          for (const auto& [delta, label] : kGainSteps) {
            AudioConfig next = a;
            const double val =
                (delta == 0.0) ? 0.0 : std::clamp(cur_gain + delta, -12.0, 12.0);
            if (std::fabs(val) < 0.05) {
              next.fx.station_gain_db.erase(sid);
            } else {
              next.fx.station_gain_db[sid] = val;
            }
            add_option(app::req::UpdateAudioConfig{next},
                       std::string(label),
                       delta == 0.0 && std::fabs(cur_gain) < 0.05);
          }
        }
        break;
      }
      case 1: {  // Uniqueness
        UniquenessConfig u = v.settings.uniqueness;
        begin_group("Uniqueness Mode");
        constexpr std::array<std::pair<UniquenessMode, std::string_view>, 4> kModes = {{
            {UniquenessMode::off, "Off"},
            {UniquenessMode::algorithmic, "Algorithmic"},
            {UniquenessMode::llm, "LLM Agent"},
            {UniquenessMode::hybrid, "Hybrid"},
        }};
        for (const auto& [mode, name] : kModes) {
          add_option(app::req::SetUniquenessMode{.mode = mode},
                     std::string(name),
                     u.mode == mode);
        }
        {
          UniquenessConfig next = u;
          next.auto_switch_enabled = !u.auto_switch_enabled;
          add_toggle(app::req::UpdateUniquenessConfig{next}, "Auto-Switch", u.auto_switch_enabled);
        }
        {
          UniquenessConfig next = u;
          next.background_probe_enabled = !u.background_probe_enabled;
          add_toggle(app::req::UpdateUniquenessConfig{next},
                     "Background Prober",
                     u.background_probe_enabled);
        }
        {
          UniquenessConfig next = u;
          next.silence_skip_enabled = !u.silence_skip_enabled;
          add_toggle(app::req::UpdateUniquenessConfig{next},
                     "Silence Auto-Skip",
                     u.silence_skip_enabled);
        }
        {
          UniquenessConfig next = u;
          next.data_saver_mode = !u.data_saver_mode;
          add_toggle(app::req::UpdateUniquenessConfig{next},
                     "Data Saver (ICY-only)",
                     u.data_saver_mode);
        }
        {
          UniquenessConfig next = u;
          next.persist_fingerprints = !u.persist_fingerprints;
          add_toggle(app::req::UpdateUniquenessConfig{next},
                     "Persist Fingerprint Vault",
                     u.persist_fingerprints);
        }
        begin_group("Novelty Threshold");
        constexpr std::array<std::pair<double, std::string_view>, 4> kThresholds = {{
            {0.55, "55%"},
            {0.68, "68% (default)"},
            {0.78, "78%"},
            {0.85, "85%"},
        }};
        for (const auto& [th, label] : kThresholds) {
          UniquenessConfig next = u;
          next.novelty_threshold = th;
          add_option(app::req::UpdateUniquenessConfig{next},
                     std::string(label),
                     std::fabs(u.novelty_threshold - th) < 0.02);
        }
        begin_group("Check Interval");
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kIntervals = {{
            {15, "15s"},
            {30, "30s (default)"},
            {60, "60s"},
            {120, "120s"},
        }};
        for (const auto& [sec, label] : kIntervals) {
          UniquenessConfig next = u;
          next.check_interval_sec = sec;
          add_option(app::req::UpdateUniquenessConfig{next},
                     std::string(label),
                     u.check_interval_sec == sec);
        }
        begin_group("Probe Audio");
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 3> kProbes = {{
            {3, "3s"},
            {6, "6s (default)"},
            {10, "10s"},
        }};
        for (const auto& [sec, label] : kProbes) {
          UniquenessConfig next = u;
          next.probe_audio_sec = sec;
          add_option(app::req::UpdateUniquenessConfig{next},
                     std::string(label),
                     u.probe_audio_sec == sec);
        }
        break;
      }
      case 2: {  // LLM & Local AI
        LlmConfig l = v.settings.llm;
        begin_group("LLM Provider");
        {
          LlmConfig next = l;
          next.provider = LlmProviderKind::openai_compatible;
          if (next.base_url.find("anthropic") != std::string::npos) {
            next.base_url = "https://api.openai.com/v1";
            next.model = "gpt-4o-mini";
          }
          add_option(app::req::UpdateLlmConfig{next},
                     "OpenAI-Compatible (default)",
                     l.provider == LlmProviderKind::openai_compatible);
        }
        {
          LlmConfig next = l;
          next.provider = LlmProviderKind::anthropic;
          if (next.base_url.find("openai") != std::string::npos) {
            next.base_url = "https://api.anthropic.com/v1";
            next.model = "claude-3-5-haiku-latest";
          }
          add_option(app::req::UpdateLlmConfig{next},
                     "Anthropic-Compatible",
                     l.provider == LlmProviderKind::anthropic);
        }
        begin_group("LLM Presets");
        {
          LlmConfig next = l;
          next.provider = LlmProviderKind::openai_compatible;
          next.base_url = "http://127.0.0.1:11434/v1";
          next.model = "llama3.2";
          add_option(app::req::UpdateLlmConfig{next}, "Local Ollama", false);
        }
        {
          LlmConfig next = l;
          next.provider = LlmProviderKind::openai_compatible;
          next.base_url = "https://openrouter.ai/api/v1";
          next.model = "google/gemini-2.5-flash";
          add_option(app::req::UpdateLlmConfig{next}, "OpenRouter", false);
        }
        begin_group("Local AI Profile");
        add_option(app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::off},
                   "Off (default)",
                   l.local_ai_profile == LocalAiProfile::off);
        add_option(app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::embedded_llama},
                   "Embedded llama.cpp",
                   l.local_ai_profile == LocalAiProfile::embedded_llama);
        add_option(app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::local_server},
                   "Local Server (Ollama)",
                   l.local_ai_profile == LocalAiProfile::local_server);
        add_option(app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::low_ram_compat},
                   "Low-RAM Compat",
                   l.local_ai_profile == LocalAiProfile::low_ram_compat);
        add_primary(app::req::PickLocalModelDialog{}, "Load .gguf Model", false);
        begin_group("LLM Request Limit");
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kLimits = {{
            {10, "10/hr"},
            {30, "30/hr (default)"},
            {60, "60/hr"},
            {120, "120/hr"},
        }};
        for (const auto& [cap, label] : kLimits) {
          LlmConfig next = l;
          next.max_requests_per_hour = cap;
          add_option(app::req::UpdateLlmConfig{next},
                     std::string(label),
                     l.max_requests_per_hour == cap);
        }
        break;
      }
      case 3: {  // Audio ID
        AudioIdConfig id = v.settings.audio_id;
        auto set_provider = [&](AudioIdProviderKind kind,
                                std::string_view label,
                                std::string_view fallback_url) {
          AudioIdConfig next = id;
          next.provider = kind;
          if (id.endpoint_url.empty() ||
              id.endpoint_url.find("audd") != std::string::npos ||
              id.endpoint_url.find("acoustid") != std::string::npos ||
              id.endpoint_url.find("shazam") != std::string::npos) {
            next.endpoint_url = std::string(fallback_url);
          }
          add_option(app::req::UpdateAudioIdConfig{next}, std::string(label), id.provider == kind);
        };
        begin_group("Audio ID Provider");
        set_provider(AudioIdProviderKind::off, "Off (default)", "https://api.audd.io/");
        set_provider(AudioIdProviderKind::audd, "AudD API", "https://api.audd.io/");
        set_provider(AudioIdProviderKind::acoustid, "AcoustID API", "https://api.acoustid.org/v2/lookup");
        set_provider(AudioIdProviderKind::shazam_compatible, "Shazam-Compatible API", "https://api.shazam.example/identify");
        {
          AudioIdConfig next = id;
          next.auto_identify_on_unknown = !id.auto_identify_on_unknown;
          add_toggle(app::req::UpdateAudioIdConfig{next},
                     "Auto-Identify Unknown Tracks",
                     id.auto_identify_on_unknown);
        }
        begin_group("Audio ID Sample Length");
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 3> kSamples = {{
            {4, "4s"},
            {6, "6s (default)"},
            {10, "10s"},
        }};
        for (const auto& [sec, label] : kSamples) {
          AudioIdConfig next = id;
          next.sample_seconds = sec;
          add_option(app::req::UpdateAudioIdConfig{next},
                     std::string(label),
                     id.sample_seconds == sec);
        }
        add_primary(app::req::IdentifyCurrentTrack{},
                    v.audio_id_in_flight ? "Identifying..." : "Test Identify Now",
                    true);
        break;
      }
      case 4: {  // Announcer (TTS)
        TtsConfig t = v.settings.tts;
        add_toggle(app::req::ToggleTts{.enabled = !t.enabled}, "Announcer", t.enabled);
        begin_group("TTS Backend");
        {
          TtsConfig next = t;
          next.backend = TtsBackendKind::system;
          add_option(app::req::UpdateTtsConfig{next},
                     "System Native TTS (default)",
                     t.backend == TtsBackendKind::system);
        }
        {
          TtsConfig next = t;
          next.backend = TtsBackendKind::remote_openai;
          add_option(app::req::UpdateTtsConfig{next},
                     "Remote OpenAI TTS",
                     t.backend == TtsBackendKind::remote_openai);
        }
        {
          TtsConfig next = t;
          next.announce_station = !t.announce_station;
          add_toggle(app::req::UpdateTtsConfig{next}, "Speak Station", t.announce_station);
        }
        {
          TtsConfig next = t;
          next.announce_track = !t.announce_track;
          add_toggle(app::req::UpdateTtsConfig{next}, "Speak Track", t.announce_track);
        }
        {
          TtsConfig next = t;
          next.quiet_hours_enabled = !t.quiet_hours_enabled;
          add_toggle(app::req::UpdateTtsConfig{next}, "Quiet Hours (23-07)", t.quiet_hours_enabled);
        }
        begin_group("TTS Ducking");
        constexpr std::array<std::pair<double, std::string_view>, 4> kDucks = {{
            {0.0, "Duck 0%"},
            {0.22, "Duck 22% (default)"},
            {0.45, "Duck 45%"},
            {0.70, "Duck 70%"},
        }};
        for (const auto& [duck, label] : kDucks) {
          TtsConfig next = t;
          next.duck_ratio = duck;
          add_option(app::req::UpdateTtsConfig{next},
                     std::string(label),
                     std::fabs(t.duck_ratio - duck) < 0.03);
        }
        add_primary(app::req::AnnounceNow{}, "Test Announce Now", false);
        break;
      }
      case 5: {  // Appearance
        const auto& ap = v.settings.appearance;
        begin_group("Theme");
        add_option(app::req::SetThemeMode{.mode = ThemeMode::dark},
                   "Dark Mode (default)",
                   ap.theme_mode == ThemeMode::dark);
        add_option(app::req::SetThemeMode{.mode = ThemeMode::light},
                   "Light Mode",
                   ap.theme_mode == ThemeMode::light);
        add_toggle(app::req::ToggleVisualizer{.enabled = !ap.show_visualizer},
                   "Visualizer",
                   ap.show_visualizer);
        add_toggle(app::req::ToggleReducedMotion{.enabled = !ap.reduced_motion},
                   "Reduced Motion",
                   ap.reduced_motion);
        begin_group("Seed Preset");
        for (std::size_t i = 0; i < theme::kSeedPresets.size(); ++i) {
          std::string label(theme::kSeedPresets[i].name);
          if (i == 0) label += " (default)";
          add_option(app::req::SetSeedPreset{.preset_index = static_cast<std::int32_t>(i)},
                     std::move(label),
                     ap.seed_preset == static_cast<std::int32_t>(i));
        }
        begin_group("Palette Style");
        constexpr std::array<std::pair<PaletteStyle, std::string_view>, 4> kStyles = {{
            {PaletteStyle::tonal_spot, "Tonal Spot (default)"},
            {PaletteStyle::vibrant, "Vibrant"},
            {PaletteStyle::expressive, "Expressive"},
            {PaletteStyle::neutral, "Neutral"},
        }};
        for (const auto& [st, name] : kStyles) {
          add_option(app::req::SetPaletteStyle{.style = st},
                     std::string(name),
                     ap.palette_style == st);
        }
        begin_group("UI Scale");
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kScales = {{
            {90, "90%"},
            {100, "100% (default)"},
            {115, "115%"},
            {130, "130%"},
        }};
        for (const auto& [sc, label] : kScales) {
          add_option(app::req::SetUiScale{.percent = sc},
                     std::string(label),
                     ap.ui_scale_percent == sc);
        }
        break;
      }
      case 6: {  // Translation
        TranslationConfig t = v.settings.translation;
        {
          TranslationConfig next = t;
          next.enabled = !t.enabled;
          add_toggle(app::req::UpdateTranslationConfig{next},
                     "Neural Translation",
                     t.enabled);
        }
        {
          TranslationConfig next = t;
          next.translate_metadata = !t.translate_metadata;
          add_toggle(app::req::UpdateTranslationConfig{next},
                     "Translate Station & Track Metadata",
                     t.translate_metadata);
        }
        {
          TranslationConfig next = t;
          next.translate_stream = !t.translate_stream;
          add_toggle(app::req::UpdateTranslationConfig{next},
                     "Translate Stream Speech (STT + LLM)",
                     t.translate_stream);
        }
        {
          TranslationConfig next = t;
          next.show_original = !t.show_original;
          add_toggle(app::req::UpdateTranslationConfig{next},
                     "Show Original Text",
                     t.show_original);
        }
        begin_group("Target Language");
        constexpr std::array<std::pair<std::string_view, std::string_view>, 12> kLangs = {{
            {"en", "English"},
            {"ru", "Russian"},
            {"uk", "Ukrainian"},
            {"de", "German"},
            {"fr", "French"},
            {"es", "Spanish"},
            {"it", "Italian"},
            {"pt", "Portuguese"},
            {"pl", "Polish"},
            {"tr", "Turkish"},
            {"zh", "Chinese"},
            {"ja", "Japanese"},
        }};
        for (const auto& [code, label] : kLangs) {
          TranslationConfig next = t;
          next.target_language = std::string(code);
          add_option(app::req::UpdateTranslationConfig{next},
                     std::string(label),
                     t.target_language == code);
        }
        begin_group("Stream Audio Chunk");
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kChunks = {{
            {4, "4 sec"},
            {6, "6 sec"},
            {8, "8 sec (default)"},
            {10, "10 sec"},
        }};
        for (const auto& [sec, label] : kChunks) {
          TranslationConfig next = t;
          next.chunk_seconds = sec;
          add_option(app::req::UpdateTranslationConfig{next},
                     std::string(label),
                     t.chunk_seconds == sec);
        }
        add_primary(app::req::UpdateTranslationConfig{t},
                    "Apply Translation Settings",
                    v.translation_in_flight);
        break;
      }
      case 7: {  // Alarms & Schedules
        const std::string cur_sid =
            v.current_station
                ? v.current_station->id
                : (!v.library.saved_stations.empty() ? v.library.saved_stations.front().id
                                                     : std::string{});
        const std::string cur_sname =
            v.current_station
                ? v.current_station->name
                : (!v.library.saved_stations.empty() ? v.library.saved_stations.front().name
                                                     : std::string("Default Station"));
        begin_group(std::format("New Alarm: {} ({}) -> {}",
                                scheduler::format_time_hm(v.alarm_draft_hour, v.alarm_draft_minute),
                                scheduler::format_weekdays(v.alarm_draft_weekdays),
                                cur_sname));
        add_option(app::req::AdjustAlarmDraft{.delta_hour = -1}, "-1h", false);
        add_option(app::req::AdjustAlarmDraft{.delta_hour = 1}, "+1h", false);
        add_option(app::req::AdjustAlarmDraft{.delta_minute = -5}, "-5m", false);
        add_option(app::req::AdjustAlarmDraft{.delta_minute = 5}, "+5m", false);
        add_option(app::req::AdjustAlarmDraft{.weekdays_mask = 0u}, "Once",
                   v.alarm_draft_weekdays == 0u);
        add_option(app::req::AdjustAlarmDraft{.weekdays_mask = scheduler::kWeekdaysWork}, "Weekdays",
                   v.alarm_draft_weekdays == scheduler::kWeekdaysWork);
        add_option(app::req::AdjustAlarmDraft{.weekdays_mask = scheduler::kWeekdaysWeekend}, "Weekends",
                   v.alarm_draft_weekdays == scheduler::kWeekdaysWeekend);
        add_option(app::req::AdjustAlarmDraft{.weekdays_mask = scheduler::kWeekdaysDaily}, "Daily",
                   v.alarm_draft_weekdays == scheduler::kWeekdaysDaily);
        {
          AlarmItem item;
          item.enabled = true;
          item.label = cur_sname;
          item.station_id = cur_sid;
          item.hour = v.alarm_draft_hour;
          item.minute = v.alarm_draft_minute;
          item.weekdays_mask = v.alarm_draft_weekdays;
          item.fade_in_sec = 20;
          item.snooze_minutes = 5;
          add_primary(app::req::AddAlarm{std::move(item)}, "+ Add Alarm", true);
        }
        for (const AlarmItem& a : v.library.alarms) {
          begin_group(std::format("Alarm {} ({}) — {} [{}]",
                                  scheduler::format_time_hm(a.hour, a.minute),
                                  scheduler::format_weekdays(a.weekdays_mask),
                                  a.label.empty() ? std::string("Radio Alarm") : a.label,
                                  a.enabled ? "On" : "Off"));
          add_option(app::req::ToggleAlarm{.alarm_id = a.id, .enabled = !a.enabled},
                     a.enabled ? "Disable" : "Enable",
                     a.enabled);
          add_option(app::req::DeleteAlarm{.alarm_id = a.id}, "Delete", false);
        }

        begin_group(std::format("Schedule Recording: {} ({}, {}) -> {}",
                                scheduler::format_time_hm(v.sched_draft_hour, v.sched_draft_minute),
                                recordings::format_duration(v.sched_draft_duration_sec),
                                scheduler::format_weekdays(v.sched_draft_weekdays),
                                cur_sname));
        add_option(app::req::AdjustSchedRecDraft{.delta_hour = -1}, "-1h", false);
        add_option(app::req::AdjustSchedRecDraft{.delta_hour = 1}, "+1h", false);
        add_option(app::req::AdjustSchedRecDraft{.delta_minute = -5}, "-5m", false);
        add_option(app::req::AdjustSchedRecDraft{.delta_minute = 5}, "+5m", false);
        add_option(app::req::AdjustSchedRecDraft{.duration_sec = 300}, "5m",
                   v.sched_draft_duration_sec == 300);
        add_option(app::req::AdjustSchedRecDraft{.duration_sec = 900}, "15m",
                   v.sched_draft_duration_sec == 900);
        add_option(app::req::AdjustSchedRecDraft{.duration_sec = 1800}, "30m",
                   v.sched_draft_duration_sec == 1800);
        add_option(app::req::AdjustSchedRecDraft{.duration_sec = 3600}, "60m",
                   v.sched_draft_duration_sec == 3600);
        add_option(app::req::AdjustSchedRecDraft{.weekdays_mask = 0u}, "Once",
                   v.sched_draft_weekdays == 0u);
        add_option(app::req::AdjustSchedRecDraft{.weekdays_mask = scheduler::kWeekdaysDaily}, "Daily",
                   v.sched_draft_weekdays == scheduler::kWeekdaysDaily);
        {
          ScheduledRecordingItem rec;
          rec.enabled = true;
          rec.label = cur_sname;
          rec.station_id = cur_sid;
          rec.hour = v.sched_draft_hour;
          rec.minute = v.sched_draft_minute;
          rec.duration_sec = v.sched_draft_duration_sec;
          rec.weekdays_mask = v.sched_draft_weekdays;
          add_primary(app::req::AddScheduledRecording{std::move(rec)}, "+ Schedule Recording", false);
        }
        for (const ScheduledRecordingItem& r : v.library.scheduled_recordings) {
          begin_group(std::format("Rec {} ({}, {}) — {} [{}]",
                                  scheduler::format_time_hm(r.hour, r.minute),
                                  recordings::format_duration(r.duration_sec),
                                  scheduler::format_weekdays(r.weekdays_mask),
                                  r.label.empty() ? std::string("Scheduled Rec") : r.label,
                                  r.enabled ? "On" : "Off"));
          add_option(app::req::ToggleScheduledRecording{.id = r.id, .enabled = !r.enabled},
                     r.enabled ? "Disable" : "Enable",
                     r.enabled);
          add_option(app::req::DeleteScheduledRecording{.id = r.id}, "Delete", false);
        }
        break;
      }
      case 8: {  // Recordings Manager
        begin_group(std::format("Playback Speed ({:.2g}x)", v.recording_playback_speed));
        constexpr std::array<double, 6> kSpeeds = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
        for (const double sp : kSpeeds) {
          add_option(app::req::SetPlaybackSpeed{.speed = sp},
                     std::format("{:.2g}x", sp),
                     std::fabs(v.recording_playback_speed - sp) < 0.05);
        }
        add_primary(app::req::RefreshRecordings{}, "Refresh Recordings List", false);
        for (const RecordingInfo& rec : v.recordings) {
          const bool playing_this = (v.playing_recording_path == rec.path &&
                                     v.playback_state == PlaybackState::playing);
          begin_group(std::format("{}  |  {}  |  {}",
                                  rec.filename,
                                  recordings::format_duration(rec.duration_sec),
                                  recordings::format_file_size(rec.size_bytes)));
          add_option(playing_this
                         ? app::Request{app::req::StopPlayback{}}
                         : app::Request{app::req::PlayRecording{
                               .path = rec.path, .speed = v.recording_playback_speed}},
                     playing_this ? "Stop" : "Play",
                     playing_this);
          add_option(app::req::DeleteRecording{.path = rec.path}, "Delete", false);
        }
        break;
      }
      default: {  // Data & About
        add_primary(app::req::ExportBackupDialog{}, "Export Full Backup (.json)", true);
        add_primary(app::req::ImportBackupDialog{}, "Import Full Backup (.json)", false);
        add_primary(app::req::ImportPlaylistDialog{}, "Import M3U / PLS", false);
        add_primary(app::req::ExportPlaylistDialog{}, "Export Active Folder M3U", false);
        add_primary(app::req::SaveFingerprintVault{}, "Save Fingerprint Vault", false);
        add_primary(app::req::ClearFingerprintVault{}, "Clear Fingerprint Vault", false);
        add_primary(app::req::ResetSettings{}, "Reset All Settings", false);
        break;
      }
    }
  }

  [[nodiscard]] static std::string build_section_summary(const ViewState& v) {
    switch (v.settings_section) {
      case 0:
        return std::format(
            "Audio: Vol {}% ({}) | Buf {}ms | EQ: {} | AGC: {} | DRC: {} | Limiter: {}",
            static_cast<int>(std::lround(v.settings.audio.volume * 100.0)),
            to_string(v.settings.audio.volume_mode),
            v.settings.audio.buffer_ms,
            v.settings.audio.fx.eq_enabled
                ? std::string(audio::fx::preset_display_name(v.settings.audio.fx.eq_preset))
                : std::string("Off"),
            v.settings.audio.fx.loudness_normalization ? "On" : "Off",
            audio::fx::drc_display_name(v.settings.audio.fx.drc_mode),
            v.settings.audio.fx.limiter_enabled ? "On" : "Off");
      case 1:
        return std::format("Uniqueness: Mode={} | Threshold={}% | Check={}s | Cooldown={}s | Probe={}s",
                           to_string(v.settings.uniqueness.mode),
                           static_cast<int>(std::lround(v.settings.uniqueness.novelty_threshold * 100.0)),
                           v.settings.uniqueness.check_interval_sec,
                           v.settings.uniqueness.switch_cooldown_sec,
                           v.settings.uniqueness.probe_audio_sec);
      case 2:
        return std::format("LLM & Local AI: {} | Local={} | URL={} | Model={} | Key={} | Limit={}/hr",
                           to_string(v.settings.llm.provider),
                           to_string(v.settings.llm.local_ai_profile),
                           v.settings.llm.base_url,
                           v.settings.llm.model,
                           v.settings.llm.api_key.empty() ? "(not set)" : "(configured)",
                           v.settings.llm.max_requests_per_hour);
      case 3:
        return std::format("Audio ID: Provider={} | Endpoint={} | Auto-ID={} | Sample={}s | Key={}",
                           to_string(v.settings.audio_id.provider),
                           v.settings.audio_id.endpoint_url,
                           v.settings.audio_id.auto_identify_on_unknown ? "On" : "Off",
                           v.settings.audio_id.sample_seconds,
                           v.settings.audio_id.api_key.empty() ? "(not set)" : "(configured)");
      case 4:
        return std::format(
            "Announcer: {} | Backend={} | Station={} | Track={} | Duck={}% | Quiet={}-{} | Remote={}/{} ({})",
            v.settings.tts.enabled ? "Enabled" : "Disabled",
            to_string(v.settings.tts.backend),
            v.settings.tts.announce_station ? "Yes" : "No",
            v.settings.tts.announce_track ? "Yes" : "No",
            static_cast<int>(std::lround(v.settings.tts.duck_ratio * 100.0)),
            v.settings.tts.quiet_start,
            v.settings.tts.quiet_end,
            v.settings.tts.remote_model,
            v.settings.tts.remote_voice,
            v.settings.tts.remote_api_key.empty() ? "no key" : "key set");
      case 5:
        return std::format("Appearance: {} | Seed={} | Style={} | Scale={}%",
                           to_string(v.settings.appearance.theme_mode),
                           theme::seed_preset_at(v.settings.appearance.seed_preset).name,
                           to_string(v.settings.appearance.palette_style),
                           v.settings.appearance.ui_scale_percent);
      case 6:
        return std::format("Translation: {} | Target={} | Metadata={} | Stream={} | Chunk={}s | STT={}",
                           v.settings.translation.enabled ? "Enabled" : "Disabled",
                           v.settings.translation.target_language,
                           v.settings.translation.translate_metadata ? "Yes" : "No",
                           v.settings.translation.translate_stream ? "Yes" : "No",
                           v.settings.translation.chunk_seconds,
                           v.settings.translation.stt_base_url.empty()
                               ? std::string("(uses LLM URL)")
                               : v.settings.translation.stt_base_url);
      case 7:
        return std::format("Alarms: {} configured | Scheduled Recordings: {} configured",
                           v.library.alarms.size(),
                           v.library.scheduled_recordings.size());
      case 8:
        return std::format("Recordings: {} saved WAV file(s) | Replay speed: {:.2g}x",
                           v.recordings.size(),
                           v.recording_playback_speed);
      default:
        return "Full JSON backup/restore, playlists (M3U/PLS), fingerprint vault, and license details.";
    }
  }

  struct ValueRow : public skiff::nodes::Stack {
    std::vector<ActionPill>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto& it : *items) f(it);
      }
    }
  };
  struct BtnRow : public skiff::nodes::Stack {
    std::vector<ActionPill*> items;
    void forEachChild(auto&& f) {
      for (auto* it : items) {
        if (it) f(*it);
      }
    }
  };
  struct PtrVecRow : public skiff::nodes::Stack {
    std::vector<ActionPill*>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto* it : *items) {
          if (it) f(*it);
        }
      }
    }
  };
  struct ControlColumn : public skiff::nodes::Stack {
    enum class Kind { toggle, group, primary };
    struct Entry {
      Kind kind;
      std::size_t index;
    };
    std::deque<ToggleRow>* toggles = nullptr;
    std::deque<OptionGroup>* groups = nullptr;
    std::deque<BtnRow>* primaries = nullptr;
    std::vector<Entry> entries;
    void forEachChild(auto&& f) {
      for (const auto& e : entries) {
        if (e.kind == Kind::toggle && toggles) f((*toggles)[e.index]);
        else if (e.kind == Kind::group && groups) f((*groups)[e.index]);
        else if (e.kind == Kind::primary && primaries) f((*primaries)[e.index]);
      }
    }
  };

  TextLabel heading_;
  TextLabel summary_;
  std::vector<ActionPill> section_btns_;
  ValueRow section_row_;
  ControlColumn controls_column_;
  std::deque<ToggleRow> toggles_;
  std::deque<OptionGroup> groups_;
  OptionGroup* active_group_ = nullptr;
  std::deque<ActionPill> primary_;
  std::deque<BtnRow> single_rows_;
  std::unique_ptr<ActionPill> save_btn_;
  std::unique_ptr<ActionPill> reset_section_btn_;
  std::unique_ptr<ActionPill> reset_all_btn_;
  std::vector<ActionPill*> footer_btns_;
  PtrVecRow footer_row_;
  TextLabel about_text_;
};

}  // namespace pradio::ui
