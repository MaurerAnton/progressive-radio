// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:settings;

import std;
import skia;
import skiff.scene;
import skiff.nodes.flow;
import pradio.core;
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

    constexpr std::array<std::string_view, 7> kSections = {
        "Audio",
        "Uniqueness",
        "LLM & Local AI",
        "Audio ID",
        "Announcer",
        "Appearance",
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

    controls_row_.setHorizontal();
    controls_row_.setGap(8.0f);
    controls_row_.fStack.wrap = true;
    controls_row_.apply(card_spec);

    populate_section_controls(queue, v);
    controls_row_.items = &control_btns_;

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
    f(section_row_);
    f(summary_);
    f(controls_row_);
    f(footer_row_);
    f(about_text_);
  }

private:
  void populate_section_controls(app::RequestQueue* queue, const ViewState& v) {
    const auto& p = v.paints;
    auto add_btn = [&](app::Request r, std::string label, bool highlighted = false) {
      control_btns_.emplace_back(queue,
                                 std::move(r),
                                 std::move(label),
                                 highlighted ? p.accent : p.button_bg,
                                 highlighted ? p.accent_hover : p.button_hover,
                                 highlighted ? p.on_accent : p.text_primary,
                                 std::nullopt,
                                 38.0f,
                                 16.0f);
    };

    switch (v.settings_section) {
      case 0: {  // Audio
        AudioConfig a = v.settings.audio;
        {
          AudioConfig next = a;
          next.volume_mode = VolumeControlMode::system;
          add_btn(app::req::UpdateAudioConfig{next},
                  "Volume Mode: System (default)",
                  a.volume_mode == VolumeControlMode::system);
        }
        {
          AudioConfig next = a;
          next.volume_mode = VolumeControlMode::app;
          add_btn(app::req::UpdateAudioConfig{next},
                  "Volume Mode: App",
                  a.volume_mode == VolumeControlMode::app);
        }
        {
          AudioConfig next = a;
          next.keep_screen_on = !a.keep_screen_on;
          add_btn(app::req::UpdateAudioConfig{next},
                  a.keep_screen_on ? "Keep Screen On: ON" : "Keep Screen On: OFF (default)",
                  a.keep_screen_on);
        }
        {
          AudioConfig next = a;
          next.background_playback = !a.background_playback;
          add_btn(app::req::UpdateAudioConfig{next},
                  a.background_playback ? "Background Playback: ON (default)"
                                        : "Background Playback: OFF",
                  a.background_playback);
        }
        {
          AudioConfig next = a;
          next.auto_reconnect = !a.auto_reconnect;
          add_btn(app::req::UpdateAudioConfig{next},
                  a.auto_reconnect ? "Auto-Reconnect: ON (default)" : "Auto-Reconnect: OFF",
                  a.auto_reconnect);
        }
        {
          AudioConfig next = a;
          next.sleep_fade_out = !a.sleep_fade_out;
          add_btn(app::req::UpdateAudioConfig{next},
                  a.sleep_fade_out ? "Sleep Fade-Out: ON (default)" : "Sleep Fade-Out: OFF",
                  a.sleep_fade_out);
        }
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kBuffers = {{
            {300, "Buffer 300 ms"},
            {600, "Buffer 600 ms (default)"},
            {900, "Buffer 900 ms"},
            {1500, "Buffer 1500 ms"},
        }};
        for (const auto& [ms, label] : kBuffers) {
          AudioConfig next = a;
          next.buffer_ms = ms;
          add_btn(app::req::UpdateAudioConfig{next},
                  std::string(label),
                  a.buffer_ms == ms);
        }
        break;
      }
      case 1: {  // Uniqueness
        UniquenessConfig u = v.settings.uniqueness;
        {
          UniquenessConfig next = u;
          next.auto_switch_enabled = !u.auto_switch_enabled;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  u.auto_switch_enabled ? "Auto-Switch: ON" : "Auto-Switch: OFF (default)",
                  u.auto_switch_enabled);
        }
        {
          UniquenessConfig next = u;
          next.background_probe_enabled = !u.background_probe_enabled;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  u.background_probe_enabled ? "Background Prober: ON (default)"
                                             : "Background Prober: OFF",
                  u.background_probe_enabled);
        }
        {
          UniquenessConfig next = u;
          next.silence_skip_enabled = !u.silence_skip_enabled;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  u.silence_skip_enabled ? "Silence Auto-Skip: ON"
                                         : "Silence Auto-Skip: OFF (default)",
                  u.silence_skip_enabled);
        }
        {
          UniquenessConfig next = u;
          next.data_saver_mode = !u.data_saver_mode;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  u.data_saver_mode ? "Data Saver (ICY-only): ON" : "Data Saver: OFF (default)",
                  u.data_saver_mode);
        }
        {
          UniquenessConfig next = u;
          next.persist_fingerprints = !u.persist_fingerprints;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  u.persist_fingerprints ? "Persist Vault: ON (default)" : "Persist Vault: OFF",
                  u.persist_fingerprints);
        }
        constexpr std::array<std::pair<double, std::string_view>, 4> kThresholds = {{
            {0.55, "Threshold 55%"},
            {0.68, "Threshold 68% (default)"},
            {0.78, "Threshold 78%"},
            {0.85, "Threshold 85%"},
        }};
        for (const auto& [th, label] : kThresholds) {
          UniquenessConfig next = u;
          next.novelty_threshold = th;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  std::string(label),
                  std::fabs(u.novelty_threshold - th) < 0.02);
        }
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kIntervals = {{
            {15, "Check every 15s"},
            {30, "Check every 30s (default)"},
            {60, "Check every 60s"},
            {120, "Check every 120s"},
        }};
        for (const auto& [sec, label] : kIntervals) {
          UniquenessConfig next = u;
          next.check_interval_sec = sec;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  std::string(label),
                  u.check_interval_sec == sec);
        }
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 3> kProbes = {{
            {3, "Probe Audio 3s"},
            {6, "Probe Audio 6s (default)"},
            {10, "Probe Audio 10s"},
        }};
        for (const auto& [sec, label] : kProbes) {
          UniquenessConfig next = u;
          next.probe_audio_sec = sec;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  std::string(label),
                  u.probe_audio_sec == sec);
        }
        break;
      }
      case 2: {  // LLM & Local AI
        LlmConfig l = v.settings.llm;
        {
          LlmConfig next = l;
          next.provider = LlmProviderKind::openai_compatible;
          if (next.base_url.find("anthropic") != std::string::npos) {
            next.base_url = "https://api.openai.com/v1";
            next.model = "gpt-4o-mini";
          }
          add_btn(app::req::UpdateLlmConfig{next},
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
          add_btn(app::req::UpdateLlmConfig{next},
                  "Anthropic-Compatible",
                  l.provider == LlmProviderKind::anthropic);
        }
        {
          LlmConfig next = l;
          next.provider = LlmProviderKind::openai_compatible;
          next.base_url = "http://127.0.0.1:11434/v1";
          next.model = "llama3.2";
          add_btn(app::req::UpdateLlmConfig{next}, "Preset: Local Ollama", false);
        }
        {
          LlmConfig next = l;
          next.provider = LlmProviderKind::openai_compatible;
          next.base_url = "https://openrouter.ai/api/v1";
          next.model = "google/gemini-2.5-flash";
          add_btn(app::req::UpdateLlmConfig{next}, "Preset: OpenRouter", false);
        }
        add_btn(app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::off},
                "Local AI: Off (default)",
                l.local_ai_profile == LocalAiProfile::off);
        add_btn(app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::embedded_llama},
                "Embedded llama.cpp",
                l.local_ai_profile == LocalAiProfile::embedded_llama);
        add_btn(app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::local_server},
                "Local Server (Ollama)",
                l.local_ai_profile == LocalAiProfile::local_server);
        add_btn(app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::low_ram_compat},
                "Low-RAM Compat",
                l.local_ai_profile == LocalAiProfile::low_ram_compat);
        add_btn(app::req::PickLocalModelDialog{}, "Load .gguf Model", false);
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kLimits = {{
            {10, "Limit 10/hr"},
            {30, "Limit 30/hr (default)"},
            {60, "Limit 60/hr"},
            {120, "Limit 120/hr"},
        }};
        for (const auto& [cap, label] : kLimits) {
          LlmConfig next = l;
          next.max_requests_per_hour = cap;
          add_btn(app::req::UpdateLlmConfig{next},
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
          add_btn(app::req::UpdateAudioIdConfig{next}, std::string(label), id.provider == kind);
        };
        set_provider(AudioIdProviderKind::off, "Audio ID: Off (default)", "https://api.audd.io/");
        set_provider(AudioIdProviderKind::audd, "AudD API", "https://api.audd.io/");
        set_provider(AudioIdProviderKind::acoustid, "AcoustID API", "https://api.acoustid.org/v2/lookup");
        set_provider(AudioIdProviderKind::shazam_compatible, "Shazam-Compatible API", "https://api.shazam.example/identify");
        {
          AudioIdConfig next = id;
          next.auto_identify_on_unknown = !id.auto_identify_on_unknown;
          add_btn(app::req::UpdateAudioIdConfig{next},
                  id.auto_identify_on_unknown ? "Auto-Identify Unknown Tracks: ON"
                                              : "Auto-Identify Unknown Tracks: OFF (default)",
                  id.auto_identify_on_unknown);
        }
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 3> kSamples = {{
            {4, "Sample 4s"},
            {6, "Sample 6s (default)"},
            {10, "Sample 10s"},
        }};
        for (const auto& [sec, label] : kSamples) {
          AudioIdConfig next = id;
          next.sample_seconds = sec;
          add_btn(app::req::UpdateAudioIdConfig{next},
                  std::string(label),
                  id.sample_seconds == sec);
        }
        add_btn(app::req::IdentifyCurrentTrack{},
                v.audio_id_in_flight ? "Identifying..." : "Test Identify Now",
                true);
        break;
      }
      case 4: {  // Announcer (TTS)
        TtsConfig t = v.settings.tts;
        add_btn(app::req::ToggleTts{.enabled = !t.enabled},
                t.enabled ? "Announcer: ON" : "Announcer: OFF (default)",
                t.enabled);
        {
          TtsConfig next = t;
          next.backend = TtsBackendKind::system;
          add_btn(app::req::UpdateTtsConfig{next},
                  "System Native TTS (default)",
                  t.backend == TtsBackendKind::system);
        }
        {
          TtsConfig next = t;
          next.backend = TtsBackendKind::remote_openai;
          add_btn(app::req::UpdateTtsConfig{next},
                  "Remote OpenAI TTS",
                  t.backend == TtsBackendKind::remote_openai);
        }
        {
          TtsConfig next = t;
          next.announce_station = !t.announce_station;
          add_btn(app::req::UpdateTtsConfig{next},
                  t.announce_station ? "Speak Station: ON (default)" : "Speak Station: OFF",
                  t.announce_station);
        }
        {
          TtsConfig next = t;
          next.announce_track = !t.announce_track;
          add_btn(app::req::UpdateTtsConfig{next},
                  t.announce_track ? "Speak Track: ON (default)" : "Speak Track: OFF",
                  t.announce_track);
        }
        {
          TtsConfig next = t;
          next.quiet_hours_enabled = !t.quiet_hours_enabled;
          add_btn(app::req::UpdateTtsConfig{next},
                  t.quiet_hours_enabled ? "Quiet Hours (23-07): ON" : "Quiet Hours: OFF (default)",
                  t.quiet_hours_enabled);
        }
        constexpr std::array<std::pair<double, std::string_view>, 4> kDucks = {{
            {0.0, "Duck 0%"},
            {0.22, "Duck 22% (default)"},
            {0.45, "Duck 45%"},
            {0.70, "Duck 70%"},
        }};
        for (const auto& [duck, label] : kDucks) {
          TtsConfig next = t;
          next.duck_ratio = duck;
          add_btn(app::req::UpdateTtsConfig{next},
                  std::string(label),
                  std::fabs(t.duck_ratio - duck) < 0.03);
        }
        add_btn(app::req::AnnounceNow{}, "Test Announce Now", false);
        break;
      }
      case 5: {  // Appearance
        const auto& ap = v.settings.appearance;
        add_btn(app::req::SetThemeMode{.mode = ThemeMode::dark},
                "Dark Mode (default)",
                ap.theme_mode == ThemeMode::dark);
        add_btn(app::req::SetThemeMode{.mode = ThemeMode::light},
                "Light Mode",
                ap.theme_mode == ThemeMode::light);
        add_btn(app::req::ToggleVisualizer{.enabled = !ap.show_visualizer},
                ap.show_visualizer ? "Visualizer: ON (default)" : "Visualizer: OFF",
                ap.show_visualizer);
        add_btn(app::req::ToggleReducedMotion{.enabled = !ap.reduced_motion},
                ap.reduced_motion ? "Reduced Motion: ON" : "Reduced Motion: OFF (default)",
                ap.reduced_motion);
        for (std::size_t i = 0; i < theme::kSeedPresets.size(); ++i) {
          std::string label(theme::kSeedPresets[i].name);
          if (i == 0) label += " (default)";
          add_btn(app::req::SetSeedPreset{.preset_index = static_cast<std::int32_t>(i)},
                  std::move(label),
                  ap.seed_preset == static_cast<std::int32_t>(i));
        }
        constexpr std::array<std::pair<PaletteStyle, std::string_view>, 4> kStyles = {{
            {PaletteStyle::tonal_spot, "Tonal Spot (default)"},
            {PaletteStyle::vibrant, "Vibrant"},
            {PaletteStyle::expressive, "Expressive"},
            {PaletteStyle::neutral, "Neutral"},
        }};
        for (const auto& [st, name] : kStyles) {
          add_btn(app::req::SetPaletteStyle{.style = st}, std::string(name), ap.palette_style == st);
        }
        constexpr std::array<std::pair<std::int32_t, std::string_view>, 4> kScales = {{
            {90, "Scale 90%"},
            {100, "Scale 100% (default)"},
            {115, "Scale 115%"},
            {130, "Scale 130%"},
        }};
        for (const auto& [sc, label] : kScales) {
          add_btn(app::req::SetUiScale{.percent = sc},
                  std::string(label),
                  ap.ui_scale_percent == sc);
        }
        break;
      }
      default: {  // Data & About
        add_btn(app::req::ImportPlaylistDialog{}, "Import M3U / PLS", false);
        add_btn(app::req::ExportPlaylistDialog{}, "Export Active Folder M3U", false);
        add_btn(app::req::SaveFingerprintVault{}, "Save Fingerprint Vault", false);
        add_btn(app::req::ClearFingerprintVault{}, "Clear Fingerprint Vault", false);
        add_btn(app::req::ResetSettings{}, "Reset All Settings", false);
        break;
      }
    }
  }

  [[nodiscard]] static std::string build_section_summary(const ViewState& v) {
    switch (v.settings_section) {
      case 0:
        return std::format(
            "Audio: Volume {}% ({}) | Buffer {} ms | Auto-reconnect: {} | Keep screen on: {} | BG audio: {}",
            static_cast<int>(std::lround(v.settings.audio.volume * 100.0)),
            to_string(v.settings.audio.volume_mode),
            v.settings.audio.buffer_ms,
            v.settings.audio.auto_reconnect ? "On" : "Off",
            v.settings.audio.keep_screen_on ? "On" : "Off",
            v.settings.audio.background_playback ? "On" : "Off");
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
        return std::format("Announcer: {} | Backend={} | Station={} | Track={} | Duck={}% | Quiet={}-{}",
                           v.settings.tts.enabled ? "Enabled" : "Disabled",
                           to_string(v.settings.tts.backend),
                           v.settings.tts.announce_station ? "Yes" : "No",
                           v.settings.tts.announce_track ? "Yes" : "No",
                           static_cast<int>(std::lround(v.settings.tts.duck_ratio * 100.0)),
                           v.settings.tts.quiet_start,
                           v.settings.tts.quiet_end);
      case 5:
        return std::format("Appearance: {} | Seed={} | Style={} | Scale={}%",
                           to_string(v.settings.appearance.theme_mode),
                           theme::seed_preset_at(v.settings.appearance.seed_preset).name,
                           to_string(v.settings.appearance.palette_style),
                           v.settings.appearance.ui_scale_percent);
      default:
        return "Playlists (M3U/M3U8/PLS), persistent fingerprint vault, and application license details.";
    }
  }

  struct BtnRow : public skiff::nodes::Stack {
    std::vector<ActionPill>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto& it : *items) f(it);
      }
    }
  };
  struct PtrVecRow : public skiff::nodes::Stack {
    std::vector<ActionPill*>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto* it : *items) f(*it);
      }
    }
  };

  TextLabel heading_;
  std::vector<ActionPill> section_btns_;
  BtnRow section_row_;
  TextLabel summary_;
  std::vector<ActionPill> control_btns_;
  BtnRow controls_row_;
  std::unique_ptr<ActionPill> save_btn_;
  std::unique_ptr<ActionPill> reset_section_btn_;
  std::unique_ptr<ActionPill> reset_all_btn_;
  std::vector<ActionPill*> footer_btns_;
  PtrVecRow footer_row_;
  TextLabel about_text_;
};

}  // namespace pradio::ui
