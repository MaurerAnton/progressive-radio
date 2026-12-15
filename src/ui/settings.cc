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
    this->apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd},
    });

    section_row_.setHorizontal();
    section_row_.setGap(8.0f);
    section_row_.fStack.wrap = true;
    section_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});

    constexpr std::array<std::string_view, 6> kSections = {
        "Audio", "Uniqueness", "LLM API", "Announcer", "Appearance", "Data & About",
    };
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(kSections.size()); ++i) {
      const bool sel = (v.settings_section == i);
      section_btns_.emplace_back(queue,
                                 app::req::SelectSettingsSection{.section = i},
                                 std::string(kSections[static_cast<std::size_t>(i)]),
                                 sel ? v.paints.accent : v.paints.card_elevated,
                                 v.paints.button_hover,
                                 sel ? v.paints.window_bg : v.paints.text_primary,
                                 std::nullopt,
                                 36.0f,
                                 16.0f);
    }
    section_row_.items = &section_btns_;

    controls_row_.setHorizontal();
    controls_row_.setGap(8.0f);
    controls_row_.fStack.wrap = true;
    controls_row_.apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {14.0f, 16.0f, 14.0f, 16.0f},
        .cornerRadius = metrics::kCardRadius,
        .background = v.paints.card_bg,
        .border = skiff::scene::Border{v.paints.divider, 1.0f},
    });

    populate_section_controls(queue, v);
    controls_row_.items = &control_btns_;
  }

  void forEachChild(auto&& f) {
    f(heading_);
    f(section_row_);
    f(summary_);
    f(controls_row_);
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
                                 p.button_hover,
                                 highlighted ? p.window_bg : p.text_primary,
                                 std::nullopt,
                                 38.0f,
                                 16.0f);
    };

    switch (v.settings_section) {
      case 0: {  // Audio
        AudioConfig a = v.settings.audio;
        {
          AudioConfig next = a;
          next.auto_reconnect = !a.auto_reconnect;
          add_btn(app::req::UpdateAudioConfig{next},
                  a.auto_reconnect ? "Auto-Reconnect: ON" : "Auto-Reconnect: OFF",
                  a.auto_reconnect);
        }
        {
          AudioConfig next = a;
          next.sleep_fade_out = !a.sleep_fade_out;
          add_btn(app::req::UpdateAudioConfig{next},
                  a.sleep_fade_out ? "Sleep Fade-Out: ON" : "Sleep Fade-Out: OFF",
                  a.sleep_fade_out);
        }
        for (std::int32_t ms : {300, 600, 1000, 1500}) {
          AudioConfig next = a;
          next.buffer_ms = ms;
          add_btn(app::req::UpdateAudioConfig{next},
                  std::format("Buffer {} ms", ms),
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
                  u.auto_switch_enabled ? "Auto-Switch: ON" : "Auto-Switch: OFF",
                  u.auto_switch_enabled);
        }
        {
          UniquenessConfig next = u;
          next.background_probe_enabled = !u.background_probe_enabled;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  u.background_probe_enabled ? "Background Prober: ON" : "Background Prober: OFF",
                  u.background_probe_enabled);
        }
        {
          UniquenessConfig next = u;
          next.data_saver_mode = !u.data_saver_mode;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  u.data_saver_mode ? "Data Saver (ICY-only): ON" : "Data Saver: OFF",
                  u.data_saver_mode);
        }
        {
          UniquenessConfig next = u;
          next.persist_fingerprints = !u.persist_fingerprints;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  u.persist_fingerprints ? "Persist Vault: ON" : "Persist Vault: OFF",
                  u.persist_fingerprints);
        }
        for (double th : {0.55, 0.68, 0.78, 0.85}) {
          UniquenessConfig next = u;
          next.novelty_threshold = th;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  std::format("Threshold {}%", static_cast<int>(std::lround(th * 100.0))),
                  std::fabs(u.novelty_threshold - th) < 0.02);
        }
        for (std::int32_t sec : {15, 30, 60, 120}) {
          UniquenessConfig next = u;
          next.check_interval_sec = sec;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  std::format("Check every {}s", sec),
                  u.check_interval_sec == sec);
        }
        for (std::int32_t sec : {3, 6, 10}) {
          UniquenessConfig next = u;
          next.probe_audio_sec = sec;
          add_btn(app::req::UpdateUniquenessConfig{next},
                  std::format("Probe Audio {}s", sec),
                  u.probe_audio_sec == sec);
        }
        break;
      }
      case 2: {  // LLM API
        LlmConfig l = v.settings.llm;
        {
          LlmConfig next = l;
          next.provider = LlmProviderKind::openai_compatible;
          if (next.base_url.find("anthropic") != std::string::npos) {
            next.base_url = "https://api.openai.com/v1";
            next.model = "gpt-4o-mini";
          }
          add_btn(app::req::UpdateLlmConfig{next},
                  "OpenAI-Compatible API",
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
                  "Anthropic-Compatible API",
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
        for (std::int32_t cap : {10, 30, 60, 120}) {
          LlmConfig next = l;
          next.max_requests_per_hour = cap;
          add_btn(app::req::UpdateLlmConfig{next},
                  std::format("Limit {}/hr", cap),
                  l.max_requests_per_hour == cap);
        }
        break;
      }
      case 3: {  // Announcer (TTS)
        TtsConfig t = v.settings.tts;
        add_btn(app::req::ToggleTts{.enabled = !t.enabled},
                t.enabled ? "Announcer: ON" : "Announcer: OFF",
                t.enabled);
        {
          TtsConfig next = t;
          next.backend = TtsBackendKind::system;
          add_btn(app::req::UpdateTtsConfig{next},
                  "System Native TTS",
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
                  t.announce_station ? "Speak Station: ON" : "Speak Station: OFF",
                  t.announce_station);
        }
        {
          TtsConfig next = t;
          next.announce_track = !t.announce_track;
          add_btn(app::req::UpdateTtsConfig{next},
                  t.announce_track ? "Speak Track: ON" : "Speak Track: OFF",
                  t.announce_track);
        }
        {
          TtsConfig next = t;
          next.quiet_hours_enabled = !t.quiet_hours_enabled;
          add_btn(app::req::UpdateTtsConfig{next},
                  t.quiet_hours_enabled ? "Quiet Hours (23-07): ON" : "Quiet Hours: OFF",
                  t.quiet_hours_enabled);
        }
        for (double duck : {0.0, 0.22, 0.45, 0.70}) {
          TtsConfig next = t;
          next.duck_ratio = duck;
          add_btn(app::req::UpdateTtsConfig{next},
                  std::format("Duck {}%", static_cast<int>(std::lround(duck * 100.0))),
                  std::fabs(t.duck_ratio - duck) < 0.03);
        }
        add_btn(app::req::AnnounceNow{}, "Test Announce Now", false);
        break;
      }
      case 4: {  // Appearance
        const auto& ap = v.settings.appearance;
        add_btn(app::req::SetThemeMode{.mode = ThemeMode::dark},
                "Dark Mode",
                ap.theme_mode == ThemeMode::dark);
        add_btn(app::req::SetThemeMode{.mode = ThemeMode::light},
                "Light Mode",
                ap.theme_mode == ThemeMode::light);
        add_btn(app::req::ToggleVisualizer{.enabled = !ap.show_visualizer},
                ap.show_visualizer ? "Visualizer: ON" : "Visualizer: OFF",
                ap.show_visualizer);
        add_btn(app::req::ToggleReducedMotion{.enabled = !ap.reduced_motion},
                ap.reduced_motion ? "Reduced Motion: ON" : "Reduced Motion: OFF",
                ap.reduced_motion);
        for (std::size_t i = 0; i < theme::kSeedPresets.size(); ++i) {
          add_btn(app::req::SetSeedPreset{.preset_index = static_cast<std::int32_t>(i)},
                  std::string(theme::kSeedPresets[i].name),
                  ap.seed_preset == static_cast<std::int32_t>(i));
        }
        constexpr std::array<std::pair<PaletteStyle, std::string_view>, 4> kStyles = {{
            {PaletteStyle::tonal_spot, "Tonal Spot"},
            {PaletteStyle::vibrant, "Vibrant"},
            {PaletteStyle::expressive, "Expressive"},
            {PaletteStyle::neutral, "Neutral"},
        }};
        for (const auto& [st, name] : kStyles) {
          add_btn(app::req::SetPaletteStyle{.style = st}, std::string(name), ap.palette_style == st);
        }
        for (std::int32_t sc : {90, 100, 115, 130}) {
          add_btn(app::req::SetUiScale{.percent = sc},
                  std::format("Scale {}%", sc),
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
        return std::format("Audio: Volume {}% | Buffer {} ms | Auto-reconnect: {} | Sleep fade: {}",
                           static_cast<int>(std::lround(v.settings.audio.volume * 100.0)),
                           v.settings.audio.buffer_ms,
                           v.settings.audio.auto_reconnect ? "On" : "Off",
                           v.settings.audio.sleep_fade_out ? "On" : "Off");
      case 1:
        return std::format("Uniqueness: Mode={} | Threshold={}% | Check={}s | Cooldown={}s | Probe={}s",
                           to_string(v.settings.uniqueness.mode),
                           static_cast<int>(std::lround(v.settings.uniqueness.novelty_threshold * 100.0)),
                           v.settings.uniqueness.check_interval_sec,
                           v.settings.uniqueness.switch_cooldown_sec,
                           v.settings.uniqueness.probe_audio_sec);
      case 2:
        return std::format("LLM API: {} | URL={} | Model={} | Key={} | Limit={}/hr, {}/day",
                           to_string(v.settings.llm.provider),
                           v.settings.llm.base_url,
                           v.settings.llm.model,
                           v.settings.llm.api_key.empty() ? "(not set)" : "(configured)",
                           v.settings.llm.max_requests_per_hour,
                           v.settings.llm.max_requests_per_day);
      case 3:
        return std::format("Announcer: {} | Backend={} | Station={} | Track={} | Duck={}% | Quiet={}-{}",
                           v.settings.tts.enabled ? "Enabled" : "Disabled",
                           to_string(v.settings.tts.backend),
                           v.settings.tts.announce_station ? "Yes" : "No",
                           v.settings.tts.announce_track ? "Yes" : "No",
                           static_cast<int>(std::lround(v.settings.tts.duck_ratio * 100.0)),
                           v.settings.tts.quiet_start,
                           v.settings.tts.quiet_end);
      case 4:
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

  TextLabel heading_;
  std::vector<ActionPill> section_btns_;
  BtnRow section_row_;
  TextLabel summary_;
  std::vector<ActionPill> control_btns_;
  BtnRow controls_row_;
  TextLabel about_text_;
};

}  // namespace pradio::ui
