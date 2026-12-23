// SPDX-License-Identifier: AGPL-3.0-only
// pradio.autoswitch -- Auto-switch policy with confirmation counting,
// cooldowns, track pinning, anti-flip-flop ban, and hysteresis.
export module pradio.autoswitch;

import std;
import pradio.core;
import pradio.fingerprint;

export namespace pradio::autoswitch {

struct SwitchEvaluation {
  bool should_switch = false;
  std::optional<std::string> target_station_id;
  std::string reason;
};

class AutoSwitchPolicy {
 public:
  AutoSwitchPolicy() = default;

  void on_station_started(std::string_view station_id,
                          bool manual,
                          std::int64_t now_ms) {
    if (current_station_id_ != station_id || manual) {
      consecutive_non_unique_ = 0;
    }
    current_station_id_ = std::string(station_id);
    has_station_start_ = true;
    station_started_ms_ = now_ms;
    if (manual) {
      // User selected a station manually: lift cooldown so normal evaluation
      // can begin once min_listen_sec has elapsed.
      has_switch_record_ = false;
      last_switch_ms_ = 0;
    }
  }

  void pin_current_track(std::string_view station_id,
                         std::string_view normalized_title,
                         std::int64_t now_ms,
                         std::int64_t ttl_ms = 3600000) {
    pinned_ = PinState{
        .active = true,
        .station_id = std::string(station_id),
        .normalized_title =
            fingerprint::normalize_track_title(normalized_title),
        .expires_at_ms = now_ms + std::max<std::int64_t>(1000, ttl_ms),
    };
  }

  void unpin_track() {
    pinned_ = PinState{};
  }

  bool is_track_pinned(std::string_view station_id,
                       std::string_view normalized_title,
                       std::int64_t now_ms) const {
    if (!pinned_.active) {
      return false;
    }
    if (now_ms >= pinned_.expires_at_ms) {
      return false;
    }
    if (pinned_.station_id != station_id) {
      return false;
    }
    if (pinned_.normalized_title.empty()) {
      return true;
    }
    const std::string norm_query =
        fingerprint::normalize_track_title(normalized_title);
    return norm_query == pinned_.normalized_title;
  }

  SwitchEvaluation evaluate(
      const UniquenessConfig& cfg,
      std::string_view current_station_id,
      std::string_view current_title,
      const UniquenessDecision& decision,
      const std::vector<ProbeResult>& candidates,
      std::int64_t now_ms) {
    configured_recent_ban_sec_ = cfg.recent_ban_sec;

    SwitchEvaluation out;
    if (cfg.mode == UniquenessMode::off) {
      out.reason = "uniqueness mode is off";
      return out;
    }
    if (!cfg.auto_switch_enabled) {
      out.reason = "auto-switch is disabled";
      return out;
    }
    if (is_track_pinned(current_station_id, current_title, now_ms)) {
      consecutive_non_unique_ = 0;
      out.reason = "current track is pinned";
      return out;
    }
    if (has_station_start_ && now_ms >= station_started_ms_ &&
        now_ms - station_started_ms_ <
            static_cast<std::int64_t>(std::max(0, cfg.min_listen_sec)) *
                1000LL) {
      out.reason = "minimum listen time not reached";
      return out;
    }
    if (has_switch_record_ && now_ms >= last_switch_ms_ &&
        now_ms - last_switch_ms_ <
            static_cast<std::int64_t>(std::max(0, cfg.switch_cooldown_sec)) *
                1000LL) {
      out.reason = "switch cooldown active";
      return out;
    }
    if (decision.content_type == ContentType::silence) {
      if (!cfg.silence_skip_enabled) {
        consecutive_non_unique_ = 0;
        out.reason = "silence skipping is disabled";
        return out;
      }
      // When enabled, only sustained dead-air (high confidence) silence may
      // trigger a switch, and it always requires multiple confirmation checks
      // so brief intentional pauses or station IDs never flip stations.
      if (decision.confidence < 0.90) {
        consecutive_non_unique_ = 0;
        out.reason = "brief quiet passage ignored";
        return out;
      }
    }

    const bool explicit_ad_or_repeat =
        (decision.content_type == ContentType::ad ||
         decision.content_type == ContentType::repeat);
    const bool high_confidence_explicit =
        (explicit_ad_or_repeat && decision.confidence >= 0.85);
    const bool non_unique = (!decision.is_unique) || high_confidence_explicit;

    if (!non_unique) {
      consecutive_non_unique_ = 0;
      out.reason = "stream is unique";
      return out;
    }

    consecutive_non_unique_ += 1;
    const std::int32_t needed_confirmations =
        std::max<std::int32_t>(1, cfg.confirm_checks);
    if (!high_confidence_explicit &&
        consecutive_non_unique_ < needed_confirmations) {
      out.reason = std::format(
          "awaiting confirmation ({}/{})", consecutive_non_unique_,
          needed_confirmations);
      return out;
    }

    // Build list of eligible candidates.
    auto is_banned = [&](std::string_view station_id) -> bool {
      const auto it = banned_until_ms_.find(std::string(station_id));
      return it != banned_until_ms_.end() && now_ms < it->second;
    };

    auto is_eligible = [&](const ProbeResult& cand) -> bool {
      if (cand.station_id.empty() || cand.station_id == current_station_id) {
        return false;
      }
      if (!cand.reachable || is_banned(cand.station_id)) {
        return false;
      }
      if (cand.heuristic_type == ContentType::ad) {
        return false;
      }
      if (cfg.silence_skip_enabled &&
          cand.heuristic_type == ContentType::silence) {
        return false;
      }
      return true;
    };

    const double base_threshold = std::clamp(cfg.novelty_threshold, 0.0, 1.0);
    const double hysteresis_threshold = std::clamp(
        cfg.novelty_threshold + std::max(0.0, cfg.hysteresis_margin), 0.0,
        1.0);

    // 1. Prefer a valid LLM recommended station if eligible and sufficiently
    // novel.
    if (decision.recommended_station_id.has_value()) {
      const std::string& rec_id = *decision.recommended_station_id;
      for (const ProbeResult& cand : candidates) {
        if (cand.station_id == rec_id && is_eligible(cand) &&
            cand.novelty_score >= base_threshold) {
          out.should_switch = true;
          out.target_station_id = cand.station_id;
          out.reason = std::format(
              "recommended novel station '{}' (novelty {:.2f})",
              cand.station_name.empty() ? cand.station_id : cand.station_name,
              cand.novelty_score);
          return out;
        }
      }
    }

    // 2. Otherwise select the highest-novelty reachable candidate above the
    // hysteresis-adjusted threshold.
    const ProbeResult* best = nullptr;
    for (const ProbeResult& cand : candidates) {
      if (!is_eligible(cand)) {
        continue;
      }
      if (cand.novelty_score < hysteresis_threshold) {
        continue;
      }
      if (best == nullptr || cand.novelty_score > best->novelty_score) {
        best = &cand;
      }
    }

    if (best == nullptr) {
      out.reason = "no novel eligible candidate station";
      return out;
    }

    out.should_switch = true;
    out.target_station_id = best->station_id;
    out.reason = std::format(
        "best novel station '{}' (novelty {:.2f})",
        best->station_name.empty() ? best->station_id : best->station_name,
        best->novelty_score);
    return out;
  }

  void record_switch(std::string_view from_id,
                     std::string_view to_id,
                     std::int64_t now_ms) {
    has_switch_record_ = true;
    last_switch_ms_ = now_ms;
    last_switched_to_ = std::string(to_id);
    consecutive_non_unique_ = 0;
    if (!from_id.empty()) {
      const std::int64_t ban_until =
          now_ms +
          static_cast<std::int64_t>(
              std::max<std::int32_t>(0, configured_recent_ban_sec_)) *
              1000LL;
      banned_until_ms_[std::string(from_id)] = ban_until;
    }
    if (!to_id.empty()) {
      banned_until_ms_.erase(std::string(to_id));
    }
  }

 private:
  struct PinState {
    bool active = false;
    std::string station_id;
    std::string normalized_title;
    std::int64_t expires_at_ms = 0;
  };

  PinState pinned_{};
  std::string current_station_id_;
  std::string last_switched_to_;
  std::int64_t station_started_ms_ = 0;
  std::int64_t last_switch_ms_ = 0;
  bool has_station_start_ = false;
  bool has_switch_record_ = false;
  std::int32_t consecutive_non_unique_ = 0;
  std::int32_t configured_recent_ban_sec_ = 600;
  std::unordered_map<std::string, std::int64_t> banned_until_ms_;
};

}  // namespace pradio::autoswitch
