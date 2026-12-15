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
      : name_(pr.station_name.empty() ? pr.station_id : pr.station_name,
              metrics::kFontBody,
              p.text_primary,
              true,
              true),
        subtitle_(pr.reachable
                      ? std::format("Novelty {}% | {} | {}",
                                    static_cast<int>(std::lround(pr.novelty_score * 100.0)),
                                    to_string(pr.heuristic_type),
                                    pr.icy_title.empty() ? "No ICY title" : pr.icy_title)
                      : ("Unreachable: " + (pr.error.empty() ? "probe pending" : pr.error)),
                  metrics::kFontCaption,
                  pr.reachable ? p.text_secondary : p.text_muted,
                  false,
                  true),
        bar_(pr.reachable ? pr.novelty_score : 0.0,
             p.card_elevated,
             pr.novelty_score >= 0.68 ? p.unique_badge : p.repeat_badge,
             7.0f),
        tune_btn_(queue,
                  app::req::PlayStation{.station_id = pr.station_id, .manual = true},
                  "Tune",
                  p.button_bg,
                  p.button_hover,
                  p.text_primary,
                  icons::play(),
                  34.0f,
                  14.0f) {
    this->setGap(6.0f);
    this->apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {10.0f, 14.0f, 10.0f, 14.0f},
        .cornerRadius = 14.0f,
        .background = p.card_bg,
        .border = skiff::scene::Border{p.divider, 1.0f},
    });
    top_row_.setHorizontal();
    top_row_.setGap(10.0f);
    top_row_.fStack.crossAlign = skiff::scene::align::kMiddle;
    top_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});
    info_.setGap(2.0f);
    info_.apply({.autoSize = skiff::scene::axes::kY, .grow = skiff::scene::axes::kX});
    info_.n = &name_;
    info_.s = &subtitle_;
    top_row_.info = &info_;
    top_row_.btn = &tune_btn_;
  }

  void forEachChild(auto&& f) {
    f(top_row_);
    f(bar_);
  }

private:
  struct Info : public skiff::nodes::Stack {
    TextLabel* n = nullptr;
    TextLabel* s = nullptr;
    void forEachChild(auto&& f) {
      f(*n);
      f(*s);
    }
  };
  struct TopRow : public skiff::nodes::Stack {
    Info* info = nullptr;
    ActionPill* btn = nullptr;
    void forEachChild(auto&& f) {
      f(*info);
      f(*btn);
    }
  };
  TextLabel name_;
  TextLabel subtitle_;
  Info info_;
  ActionPill tune_btn_;
  TopRow top_row_;
  MeterBar bar_;
};

class AiMonitorPage : public skiff::nodes::Stack {
public:
  AiMonitorPage(app::RequestQueue* queue, const ViewState& v)
      : heading_("Uniqueness & AI Agent", metrics::kFontTitle, v.paints.text_primary, true, true),
        subtitle_("Acoustic fingerprinting + optional OpenAI / Anthropic verification",
                  metrics::kFontCaption,
                  v.paints.text_secondary,
                  false,
                  true),
        auto_switch_btn_(queue,
                         app::req::ToggleAutoSwitch{.enabled = !v.settings.uniqueness.auto_switch_enabled},
                         v.settings.uniqueness.auto_switch_enabled ? "Auto-Switch: ON" : "Auto-Switch: OFF",
                         v.settings.uniqueness.auto_switch_enabled ? v.paints.unique_badge : v.paints.button_bg,
                         v.paints.button_hover,
                         v.settings.uniqueness.auto_switch_enabled ? v.paints.window_bg : v.paints.text_primary,
                         icons::sparkles(),
                         40.0f,
                         18.0f),
        check_now_btn_(queue,
                       app::req::ForceUniquenessCheck{},
                       v.llm_check_in_flight ? "Checking..." : "Check Now",
                       v.paints.accent,
                       v.paints.accent_soft,
                       v.paints.window_bg,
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
                        v.last_decision.reason.empty() ? "awaiting window" : v.last_decision.reason),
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
    this->apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd},
    });

    mode_row_.setHorizontal();
    mode_row_.setGap(8.0f);
    mode_row_.fStack.wrap = true;
    mode_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});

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
                              v.paints.button_hover,
                              sel ? v.paints.window_bg : v.paints.text_primary,
                              std::nullopt,
                              38.0f,
                              16.0f);
    }
    mode_row_.items = &mode_btns_;

    ctrl_row_.setHorizontal();
    ctrl_row_.setGap(8.0f);
    ctrl_row_.fStack.wrap = true;
    ctrl_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});
    ctrl_row_.a = &auto_switch_btn_;
    ctrl_row_.b = &check_now_btn_;
    ctrl_row_.c = &switch_now_btn_;

    telemetry_card_.setGap(8.0f);
    telemetry_card_.apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {14.0f, 16.0f, 14.0f, 16.0f},
        .cornerRadius = metrics::kCardRadius,
        .background = v.paints.card_bg,
        .border = skiff::scene::Border{v.paints.divider, 1.0f},
    });
    telemetry_card_.t = &telemetry_title_;
    telemetry_card_.b = &telemetry_body_;
    telemetry_card_.bar = &telemetry_bar_;

    vault_btns_.setHorizontal();
    vault_btns_.setGap(8.0f);
    vault_btns_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});
    vault_btns_.a = &save_vault_btn_;
    vault_btns_.b = &clear_vault_btn_;

    vault_card_.setGap(8.0f);
    vault_card_.apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {14.0f, 16.0f, 14.0f, 16.0f},
        .cornerRadius = metrics::kCardRadius,
        .background = v.paints.card_bg,
        .border = skiff::scene::Border{v.paints.divider, 1.0f},
    });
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
  struct BtnVecRow : public skiff::nodes::Stack {
    std::vector<ActionPill>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto& it : *items) f(it);
      }
    }
  };
  struct ThreeBtnRow : public skiff::nodes::Stack {
    ActionPill* a = nullptr;
    ActionPill* b = nullptr;
    ActionPill* c = nullptr;
    void forEachChild(auto&& f) {
      f(*a);
      f(*b);
      f(*c);
    }
  };
  struct TwoBtnRow : public skiff::nodes::Stack {
    ActionPill* a = nullptr;
    ActionPill* b = nullptr;
    void forEachChild(auto&& f) {
      f(*a);
      f(*b);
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
    TwoBtnRow* btns = nullptr;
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
  ThreeBtnRow ctrl_row_;
  TextLabel telemetry_title_;
  TextLabel telemetry_body_;
  MeterBar telemetry_bar_;
  TelemetryCard telemetry_card_;
  TextLabel vault_title_;
  TextLabel vault_body_;
  ActionPill save_vault_btn_;
  ActionPill clear_vault_btn_;
  TwoBtnRow vault_btns_;
  VaultCard vault_card_;
  TextLabel candidates_title_;
  TextLabel candidates_empty_;
  std::vector<ProbeCandidateCard> probe_cards_;
};

}  // namespace pradio::ui
