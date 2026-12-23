// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:ai_monitor;

import std;
import skia;
import skiff.scene;
import skiff.nodes.flow;
import pradio.core;
import pradio.theme;
import pradio.app.requests;
import :metrics;
import :icons;
import :components;

export namespace pradio::ui {

class ProbeCandidateCard : public skiff::nodes::Stack {
public:
  ProbeCandidateCard(app::RequestQueue* queue, const ProbeResult& pr, const theme::Paints& p)
      : top_row_(queue, pr, p),
        bar_(pr.reachable ? pr.novelty_score : 0.0,
             p.card_elevated,
             pr.novelty_score >= 0.68 ? p.unique_badge : p.repeat_badge,
             7.0f) {
    this->setGap(6.0f);
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    spec.padding = {10.0f, 14.0f, 10.0f, 14.0f};
    spec.cornerRadius = 14.0f;
    spec.background = p.card_bg;
    spec.border = skiff::scene::Border{p.divider, 1.0f};
    this->apply(spec);
  }

  void forEachChild(auto&& f) {
    f(top_row_);
    f(bar_);
  }

private:
  struct Info : public skiff::nodes::Stack {
    Info(const ProbeResult& pr, const theme::Paints& p)
        : n(pr.station_name.empty() ? pr.station_id : pr.station_name,
            metrics::kFontBody,
            p.text_primary,
            true,
            true),
          s(pr.reachable
                ? std::format("Novelty {}% | {} | {}",
                              static_cast<int>(std::lround(pr.novelty_score * 100.0)),
                              to_string(pr.heuristic_type),
                              pr.icy_title.empty() ? "No ICY title" : pr.icy_title)
                : ("Unreachable: " + (pr.error.empty() ? "probe pending" : pr.error)),
            metrics::kFontCaption,
            pr.reachable ? p.text_secondary : p.text_muted,
            false,
            true) {
      this->setGap(2.0f);
      skiff::scene::Spec spec;
      spec.autoSize = skiff::scene::axes::kY;
      spec.grow = skiff::scene::axes::kX;
      this->apply(spec);
    }
    TextLabel n;
    TextLabel s;
    void forEachChild(auto&& f) {
      f(n);
      f(s);
    }
  };
  struct TopRow : public skiff::nodes::Stack {
    TopRow(app::RequestQueue* queue, const ProbeResult& pr, const theme::Paints& p)
        : info(pr, p),
          btn(queue,
              app::req::PlayStation{.station_id = pr.station_id, .manual = true},
              "Tune",
              p.button_bg,
              p.button_hover,
              p.text_primary,
              icons::play(),
              34.0f,
              14.0f) {
      this->setHorizontal();
      this->setGap(10.0f);
      fStack.crossAlign = skiff::scene::align::kMiddle;
      skiff::scene::Spec spec;
      spec.fillX = true;
      spec.autoSize = skiff::scene::axes::kY;
      this->apply(spec);
    }
    Info info;
    ActionPill btn;
    void forEachChild(auto&& f) {
      f(info);
      f(btn);
    }
  };
  TopRow top_row_;
  MeterBar bar_;
};

class AiMonitorPage : public skiff::nodes::Stack {
public:
  AiMonitorPage(app::RequestQueue* queue, const ViewState& v)
      : heading_("Uniqueness & AI Agent", metrics::kFontTitle, v.paints.text_primary, true, true),
        subtitle_("Acoustic fingerprinting, local AI models, LLM verification & song identification",
                  metrics::kFontCaption,
                  v.paints.text_secondary,
                  false,
                  true),
        auto_switch_btn_(queue,
                         app::req::ToggleAutoSwitch{.enabled = !v.settings.uniqueness.auto_switch_enabled},
                         v.settings.uniqueness.auto_switch_enabled ? "Auto-Switch: ON" : "Auto-Switch: OFF",
                         v.settings.uniqueness.auto_switch_enabled ? v.paints.unique_badge : v.paints.button_bg,
                         v.settings.uniqueness.auto_switch_enabled ? v.paints.unique_badge : v.paints.button_hover,
                         v.settings.uniqueness.auto_switch_enabled ? v.paints.on_accent_soft : v.paints.text_primary,
                         icons::sparkles(),
                         40.0f,
                         18.0f),
        check_now_btn_(queue,
                       app::req::ForceUniquenessCheck{},
                       v.llm_check_in_flight ? "Checking..." : "Check Now",
                       v.paints.accent,
                       v.paints.accent_hover,
                       v.paints.on_accent,
                       icons::sparkles(),
                       40.0f,
                       18.0f),
        switch_now_btn_(queue,
                        app::req::SwitchToNextUnique{},
                        "Switch Unique",
                        v.paints.button_bg,
                        v.paints.button_hover,
                        v.paints.text_primary,
                        icons::next_unique(),
                        40.0f,
                        18.0f),
        local_ai_title_("Local AI Setup", metrics::kFontHeadline, v.paints.text_primary, true, true),
        local_ai_status_(build_local_ai_status(v),
                         metrics::kFontCaption,
                         v.paints.text_secondary,
                         false,
                         false),
        embedded_llama_btn_(queue,
                            app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::embedded_llama},
                            v.settings.llm.local_ai_profile == LocalAiProfile::embedded_llama
                                ? "Embedded llama.cpp (Active)"
                                : "Modern: Embedded llama.cpp",
                            v.settings.llm.local_ai_profile == LocalAiProfile::embedded_llama
                                ? v.paints.accent
                                : v.paints.button_bg,
                            v.settings.llm.local_ai_profile == LocalAiProfile::embedded_llama
                                ? v.paints.accent_hover
                                : v.paints.button_hover,
                            v.settings.llm.local_ai_profile == LocalAiProfile::embedded_llama
                                ? v.paints.on_accent
                                : v.paints.text_primary,
                            icons::sparkles(),
                            36.0f,
                            16.0f),
        local_model_btn_(queue,
                         app::req::PickLocalModelDialog{},
                         "Load .gguf Model",
                         v.paints.accent,
                         v.paints.accent_hover,
                         v.paints.on_accent,
                         icons::folder(),
                         36.0f,
                         16.0f),
        local_server_btn_(queue,
                          app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::local_server},
                          v.settings.llm.local_ai_profile == LocalAiProfile::local_server
                              ? "Local Server (Active)"
                              : "Local Server (Ollama)",
                          v.settings.llm.local_ai_profile == LocalAiProfile::local_server
                              ? v.paints.accent
                              : v.paints.button_bg,
                          v.settings.llm.local_ai_profile == LocalAiProfile::local_server
                              ? v.paints.accent_hover
                              : v.paints.button_hover,
                          v.settings.llm.local_ai_profile == LocalAiProfile::local_server
                              ? v.paints.on_accent
                              : v.paints.text_primary,
                          icons::settings(),
                          36.0f,
                          16.0f),
        low_ram_btn_(queue,
                     app::req::ApplyLocalAiProfile{.profile = LocalAiProfile::low_ram_compat},
                     v.settings.llm.local_ai_profile == LocalAiProfile::low_ram_compat
                         ? "Low-RAM DSP (Active)"
                         : "Older Device (Low-RAM DSP)",
                     v.settings.llm.local_ai_profile == LocalAiProfile::low_ram_compat
                         ? v.paints.accent
                         : v.paints.button_bg,
                     v.settings.llm.local_ai_profile == LocalAiProfile::low_ram_compat
                         ? v.paints.accent_hover
                         : v.paints.button_hover,
                     v.settings.llm.local_ai_profile == LocalAiProfile::low_ram_compat
                         ? v.paints.on_accent
                         : v.paints.text_primary,
                     icons::timer(),
                     36.0f,
                     16.0f),
        audio_id_title_("Audio Identification (Shazam / AudD / AcoustID)",
                        metrics::kFontHeadline,
                        v.paints.text_primary,
                        true,
                        true),
        audio_id_status_(build_audio_id_status(v),
                         metrics::kFontCaption,
                         v.paints.text_secondary,
                         false,
                         false),
        identify_btn_(queue,
                      app::req::IdentifyCurrentTrack{},
                      v.audio_id_in_flight ? "Identifying..." : "Identify Current Audio",
                      v.paints.accent,
                      v.paints.accent_hover,
                      v.paints.on_accent,
                      icons::explore(),
                      38.0f,
                      16.0f),
        telemetry_title_("Acoustic Telemetry", metrics::kFontHeadline, v.paints.text_primary, true, true),
        telemetry_body_(std::format(
                            "Novelty: {:.0f}%  |  Max Hamming Sim: {:.0f}%  |  Landmark Hit: {:.0f}%\n"
                            "Flatness: {:.2f}  |  Flux: {:.2f}  |  RMS: {:.1f} dBFS  |  Silence: {:.0f}%\n"
                            "Loop Periodicity: {:.0f}%  |  Heuristic Type: {}",
                            v.acoustic.novelty_score * 100.0,
                            v.acoustic.hamming_similarity_max * 100.0,
                            v.acoustic.landmark_hit_ratio * 100.0,
                            v.acoustic.spectral_flatness,
                            v.acoustic.spectral_flux,
                            v.acoustic.rms_db,
                            v.acoustic.silence_ratio * 100.0,
                            v.acoustic.loop_periodicity * 100.0,
                            to_string(v.acoustic.heuristic_type)),
                        metrics::kFontCaption,
                        v.paints.text_secondary,
                        false,
                        false),
        telemetry_bar_(v.acoustic.novelty_score, v.paints.card_elevated, uniqueness_badge_colour(v), 10.0f),
        vault_title_("Fingerprint Vault & LLM Budget", metrics::kFontHeadline, v.paints.text_primary, true, true),
        vault_body_(std::format(
                        "Stored Blocks: {} / {}  |  Landmarks: {}\n"
                        "LLM Provider: {} ({})  |  Requests: {}/h, {}/day  |  Tokens: {} in / {} out\n"
                        "Last Verdict: {} ({:.0f}% conf) - {}",
                        v.vault_blocks,
                        v.settings.uniqueness.max_fingerprint_blocks,
                        v.vault_landmarks,
                        to_string(v.settings.llm.provider),
                        v.settings.llm.model,
                        v.llm_budget.requests_this_hour,
                        v.llm_budget.requests_today,
                        v.llm_budget.total_input_tokens,
                        v.llm_budget.total_output_tokens,
                        v.last_decision.is_unique ? "UNIQUE" : "NON-UNIQUE",
                        v.last_decision.confidence * 100.0,
                        v.last_decision.reason.empty() ? "awaiting window" : v.last_decision.reason) +
                        (v.last_action_note.empty() ? std::string{}
                                                    : "\nAction: " + v.last_action_note),
                    metrics::kFontCaption,
                    v.paints.text_secondary,
                    false,
                    false),
        save_vault_btn_(queue,
                        app::req::SaveFingerprintVault{},
                        "Save Vault",
                        v.paints.button_bg,
                        v.paints.button_hover,
                        v.paints.text_primary,
                        icons::check(),
                        36.0f,
                        16.0f),
        clear_vault_btn_(queue,
                         app::req::ClearFingerprintVault{},
                         "Clear Vault",
                         v.paints.button_bg,
                         v.paints.button_hover,
                         v.paints.danger,
                         icons::trash(),
                         36.0f,
                         16.0f),
        candidates_title_(std::format("Folder Candidates ({} probed)", v.probe_results.size()),
                          metrics::kFontHeadline,
                          v.paints.text_primary,
                          true,
                          true),
        candidates_empty_("Background prober evaluates other stations in your active Favorites folder.",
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

    mode_row_.setHorizontal();
    mode_row_.setGap(8.0f);
    mode_row_.fStack.wrap = true;
    skiff::scene::Spec mode_spec;
    mode_spec.fillX = true;
    mode_spec.autoSize = skiff::scene::axes::kY;
    mode_row_.apply(mode_spec);

    constexpr std::array<std::pair<UniquenessMode, std::string_view>, 4> kModes = {{
        {UniquenessMode::off, "Off"},
        {UniquenessMode::algorithmic, "Algorithmic"},
        {UniquenessMode::llm, "LLM Agent"},
        {UniquenessMode::hybrid, "Hybrid"},
    }};
    for (const auto& [m, label] : kModes) {
      const bool sel = (v.settings.uniqueness.mode == m);
      mode_btns_.emplace_back(queue,
                              app::req::SetUniquenessMode{.mode = m},
                              std::string(label),
                              sel ? v.paints.accent : v.paints.card_elevated,
                              sel ? v.paints.accent_hover : v.paints.button_hover,
                              sel ? v.paints.on_accent : v.paints.text_primary,
                              std::nullopt,
                              38.0f,
                              16.0f);
    }
    mode_row_.items = &mode_btns_;

    ctrl_row_.setHorizontal();
    ctrl_row_.setGap(8.0f);
    ctrl_row_.fStack.wrap = true;
    skiff::scene::Spec ctrl_spec;
    ctrl_spec.fillX = true;
    ctrl_spec.autoSize = skiff::scene::axes::kY;
    ctrl_row_.apply(ctrl_spec);
    ctrl_row_.items = {&auto_switch_btn_, &check_now_btn_, &switch_now_btn_};

    local_ai_row_.setHorizontal();
    local_ai_row_.setGap(8.0f);
    local_ai_row_.fStack.wrap = true;
    skiff::scene::Spec local_row_spec;
    local_row_spec.fillX = true;
    local_row_spec.autoSize = skiff::scene::axes::kY;
    local_ai_row_.apply(local_row_spec);
    local_ai_row_.items = {&embedded_llama_btn_, &local_model_btn_,
                           &local_server_btn_, &low_ram_btn_};

    skiff::scene::Spec card_spec;
    card_spec.fillX = true;
    card_spec.autoSize = skiff::scene::axes::kY;
    card_spec.padding = {14.0f, 16.0f, 14.0f, 16.0f};
    card_spec.cornerRadius = metrics::kCardRadius;
    card_spec.background = v.paints.card_bg;
    card_spec.border = skiff::scene::Border{v.paints.divider, 1.0f};

    local_ai_card_.setGap(10.0f);
    local_ai_card_.apply(card_spec);
    local_ai_card_.t = &local_ai_title_;
    local_ai_card_.b = &local_ai_status_;
    local_ai_card_.btns = &local_ai_row_;

    audio_id_row_.setHorizontal();
    audio_id_row_.setGap(8.0f);
    audio_id_row_.fStack.wrap = true;
    skiff::scene::Spec audio_id_row_spec;
    audio_id_row_spec.fillX = true;
    audio_id_row_spec.autoSize = skiff::scene::axes::kY;
    audio_id_row_.apply(audio_id_row_spec);
    audio_id_row_.items = {&identify_btn_};

    audio_id_card_.setGap(10.0f);
    audio_id_card_.apply(card_spec);
    audio_id_card_.t = &audio_id_title_;
    audio_id_card_.b = &audio_id_status_;
    audio_id_card_.btns = &audio_id_row_;

    telemetry_card_.setGap(8.0f);
    telemetry_card_.apply(card_spec);
    telemetry_card_.t = &telemetry_title_;
    telemetry_card_.b = &telemetry_body_;
    telemetry_card_.bar = &telemetry_bar_;

    vault_btns_.setHorizontal();
    vault_btns_.setGap(8.0f);
    skiff::scene::Spec vault_btns_spec;
    vault_btns_spec.fillX = true;
    vault_btns_spec.autoSize = skiff::scene::axes::kY;
    vault_btns_.apply(vault_btns_spec);
    vault_btns_.items = {&save_vault_btn_, &clear_vault_btn_};

    vault_card_.setGap(8.0f);
    vault_card_.apply(card_spec);
    vault_card_.t = &vault_title_;
    vault_card_.b = &vault_body_;
    vault_card_.btns = &vault_btns_;

    probe_cards_.reserve(v.probe_results.size());
    for (const auto& pr : v.probe_results) {
      probe_cards_.emplace_back(queue, pr, v.paints);
    }
  }

  void forEachChild(auto&& f) {
    f(heading_);
    f(subtitle_);
    f(mode_row_);
    f(ctrl_row_);
    f(local_ai_card_);
    f(audio_id_card_);
    f(telemetry_card_);
    f(vault_card_);
    f(candidates_title_);
    if (probe_cards_.empty()) {
      f(candidates_empty_);
    } else {
      for (auto& c : probe_cards_) f(c);
    }
  }

private:
  [[nodiscard]] static std::string build_local_ai_status(const ViewState& v) {
    const std::string llama_line =
        v.embedded_llama_compiled
            ? "Embedded llama.cpp: Available"
            : "Standard build (install arm64-llama APK for embedded GGUF)";
    const std::string model_line =
        v.settings.llm.local_model_path.empty() ? "(no .gguf model loaded)" : v.settings.llm.local_model_path;
    return std::format("{}  |  Profile: {}  |  Model: {}",
                       llama_line,
                       to_string(v.settings.llm.local_ai_profile),
                       model_line);
  }

  [[nodiscard]] static std::string build_audio_id_status(const ViewState& v) {
    const std::string provider = to_string(v.settings.audio_id.provider);
    const std::string sample = std::format("{}s sample", v.settings.audio_id.sample_seconds);
    const std::string auto_id =
        v.settings.audio_id.auto_identify_on_unknown ? "auto-ID on" : "manual ID";
    std::string result = "Provider: " + provider + " | " + sample + " | " + auto_id;
    if (v.audio_id_in_flight) {
      result += "\nStatus: Listening and identifying...";
    } else if (!v.audio_id_status.empty()) {
      result += "\nStatus: " + v.audio_id_status;
    } else if (v.last_audio_id) {
      if (v.last_audio_id->matched) {
        result += "\nLatest match: ";
        if (!v.last_audio_id->artist.empty()) result += v.last_audio_id->artist + " - ";
        result += v.last_audio_id->title.empty() ? "Unknown title" : v.last_audio_id->title;
        if (!v.last_audio_id->album.empty()) result += " [" + v.last_audio_id->album + "]";
        if (!v.last_audio_id->provider_name.empty()) result += " (" + v.last_audio_id->provider_name + ")";
      } else if (!v.last_audio_id->error.empty()) {
        result += "\nLatest error: " + v.last_audio_id->error;
      } else {
        result += "\nLatest result: No match";
      }
    }
    return result;
  }

  struct BtnVecRow : public skiff::nodes::Stack {
    std::vector<ActionPill>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto& it : *items) f(it);
      }
    }
  };
  struct PtrVecRow : public skiff::nodes::Stack {
    std::vector<ActionPill*> items;
    void forEachChild(auto&& f) {
      for (auto* it : items) f(*it);
    }
  };
  struct CardWithRow : public skiff::nodes::Stack {
    TextLabel* t = nullptr;
    TextLabel* b = nullptr;
    PtrVecRow* btns = nullptr;
    void forEachChild(auto&& f) {
      if (t) f(*t);
      if (b) f(*b);
      if (btns) f(*btns);
    }
  };
  struct TelemetryCard : public skiff::nodes::Stack {
    TextLabel* t = nullptr;
    TextLabel* b = nullptr;
    MeterBar* bar = nullptr;
    void forEachChild(auto&& f) {
      f(*t);
      f(*b);
      f(*bar);
    }
  };
  struct VaultCard : public skiff::nodes::Stack {
    TextLabel* t = nullptr;
    TextLabel* b = nullptr;
    PtrVecRow* btns = nullptr;
    void forEachChild(auto&& f) {
      f(*t);
      f(*b);
      f(*btns);
    }
  };

  TextLabel heading_;
  TextLabel subtitle_;
  std::vector<ActionPill> mode_btns_;
  BtnVecRow mode_row_;
  ActionPill auto_switch_btn_;
  ActionPill check_now_btn_;
  ActionPill switch_now_btn_;
  PtrVecRow ctrl_row_;
  TextLabel local_ai_title_;
  TextLabel local_ai_status_;
  ActionPill embedded_llama_btn_;
  ActionPill local_model_btn_;
  ActionPill local_server_btn_;
  ActionPill low_ram_btn_;
  PtrVecRow local_ai_row_;
  CardWithRow local_ai_card_;
  TextLabel audio_id_title_;
  TextLabel audio_id_status_;
  ActionPill identify_btn_;
  PtrVecRow audio_id_row_;
  CardWithRow audio_id_card_;
  TextLabel telemetry_title_;
  TextLabel telemetry_body_;
  MeterBar telemetry_bar_;
  TelemetryCard telemetry_card_;
  TextLabel vault_title_;
  TextLabel vault_body_;
  ActionPill save_vault_btn_;
  ActionPill clear_vault_btn_;
  PtrVecRow vault_btns_;
  VaultCard vault_card_;
  TextLabel candidates_title_;
  TextLabel candidates_empty_;
  std::vector<ProbeCandidateCard> probe_cards_;
};

}  // namespace pradio::ui
