// SPDX-License-Identifier: AGPL-3.0-only
// pradio.agent -- LLM request builder, response parser, and budgeted analyzer
// for OpenAI-compatible and Anthropic APIs.
export module pradio.agent;

import std;
import knot;
import pradio.core;
import pradio.json;
import pradio.net;
import pradio.local_llm;

export namespace pradio::agent {

struct EvaluationContext {
  Station current_station;
  std::vector<TrackMeta> recent_tracks;
  AcousticFeatures acoustic;
  std::vector<ProbeResult> candidates;
  std::string active_folder_name;
};

struct LlmRequestWire {
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};

struct BudgetStats {
  std::int32_t requests_this_hour = 0;
  std::int32_t requests_today = 0;
  std::int64_t total_input_tokens = 0;
  std::int64_t total_output_tokens = 0;
  std::int64_t last_request_epoch_ms = 0;

  friend bool operator==(const BudgetStats&, const BudgetStats&) = default;
};

namespace detail {

constexpr std::string_view kDefaultSystemPrompt =
    "You are a radio stream uniqueness analyst. Analyze the current station's "
    "acoustic features, recent tracks, metadata, and candidate stations to "
    "determine whether the current playback is unique or a repeat/ad/jingle/"
    "silence/talk. Return ONLY strict JSON with keys: "
    "\"is_unique\" (boolean), \"confidence\" (number 0.0 to 1.0), "
    "\"content_type\" (\"music\"|\"talk\"|\"ad\"|\"jingle\"|\"repeat\"|"
    "\"silence\"), \"reason\" (short string), and "
    "\"recommended_station_id\" (string matching one of the candidate station "
    "IDs, or null).";

std::string trimmed_base_url(std::string_view base) {
  std::string s(trim(base));
  while (!s.empty() && s.back() == '/') {
    s.pop_back();
  }
  return s;
}

knot::value to_knot_double(double v) {
  return knot::value(v);
}

std::string build_user_prompt_json(const EvaluationContext& ctx) {
  knot::value::object root;

  knot::value::object station_obj;
  station_obj.emplace("id", knot::value(ctx.current_station.id));
  station_obj.emplace("name", knot::value(ctx.current_station.name));
  station_obj.emplace("country", knot::value(ctx.current_station.country));
  station_obj.emplace("language", knot::value(ctx.current_station.language));
  station_obj.emplace("codec", knot::value(ctx.current_station.codec));
  station_obj.emplace("bitrate", knot::value(ctx.current_station.bitrate));
  root.emplace("current_station", knot::value(std::move(station_obj)));

  root.emplace("active_folder", knot::value(ctx.active_folder_name));

  knot::value::array tracks_arr;
  tracks_arr.reserve(ctx.recent_tracks.size());
  for (const TrackMeta& tm : ctx.recent_tracks) {
    knot::value::object t_obj;
    t_obj.emplace("raw_title", knot::value(tm.raw_title));
    t_obj.emplace("artist", knot::value(tm.artist));
    t_obj.emplace("title", knot::value(tm.title));
    t_obj.emplace("station_name", knot::value(tm.station_name));
    t_obj.emplace("genre", knot::value(tm.genre));
    tracks_arr.push_back(knot::value(std::move(t_obj)));
  }
  root.emplace("recent_tracks", knot::value(std::move(tracks_arr)));

  knot::value::object acoustic_obj;
  acoustic_obj.emplace("novelty_score",
                       to_knot_double(ctx.acoustic.novelty_score));
  acoustic_obj.emplace("hamming_similarity_max",
                       to_knot_double(ctx.acoustic.hamming_similarity_max));
  acoustic_obj.emplace("landmark_hit_ratio",
                       to_knot_double(ctx.acoustic.landmark_hit_ratio));
  acoustic_obj.emplace("spectral_flatness",
                       to_knot_double(ctx.acoustic.spectral_flatness));
  acoustic_obj.emplace("spectral_flux",
                       to_knot_double(ctx.acoustic.spectral_flux));
  acoustic_obj.emplace("zero_crossing_rate",
                       to_knot_double(ctx.acoustic.zero_crossing_rate));
  acoustic_obj.emplace("rms_db", to_knot_double(ctx.acoustic.rms_db));
  acoustic_obj.emplace("silence_ratio",
                       to_knot_double(ctx.acoustic.silence_ratio));
  acoustic_obj.emplace("loop_periodicity",
                       to_knot_double(ctx.acoustic.loop_periodicity));
  acoustic_obj.emplace(
      "heuristic_type",
      knot::value(std::string(pradio::to_string(ctx.acoustic.heuristic_type))));
  acoustic_obj.emplace("matched_station_id",
                       knot::value(ctx.acoustic.matched_station_id));
  acoustic_obj.emplace("matched_title",
                       knot::value(ctx.acoustic.matched_title));
  root.emplace("acoustic", knot::value(std::move(acoustic_obj)));

  knot::value::array cands_arr;
  cands_arr.reserve(ctx.candidates.size());
  for (const ProbeResult& pr : ctx.candidates) {
    knot::value::object c_obj;
    c_obj.emplace("station_id", knot::value(pr.station_id));
    c_obj.emplace("station_name", knot::value(pr.station_name));
    c_obj.emplace("icy_title", knot::value(pr.icy_title));
    c_obj.emplace("novelty_score", to_knot_double(pr.novelty_score));
    c_obj.emplace("hamming_similarity_max",
                  to_knot_double(pr.hamming_similarity_max));
    c_obj.emplace(
        "heuristic_type",
        knot::value(std::string(pradio::to_string(pr.heuristic_type))));
    c_obj.emplace("reachable", knot::value(pr.reachable));
    c_obj.emplace("probed_seconds", knot::value(pr.probed_seconds));
    cands_arr.push_back(knot::value(std::move(c_obj)));
  }
  root.emplace("candidates", knot::value(std::move(cands_arr)));

  return knot::to_json_string(knot::value(std::move(root)));
}

double value_as_double(const knot::value& v, double fallback = 0.0) {
  if (v.is<double>()) {
    return v.as<double>();
  }
  if (v.is<std::int64_t>()) {
    return static_cast<double>(v.as<std::int64_t>());
  }
  if (v.is<std::string>()) {
    try {
      return std::stod(v.as<std::string>());
    } catch (...) {
      return fallback;
    }
  }
  return fallback;
}

std::int64_t value_as_int64(const knot::value& v, std::int64_t fallback = 0) {
  if (v.is<std::int64_t>()) {
    return v.as<std::int64_t>();
  }
  if (v.is<double>()) {
    return static_cast<std::int64_t>(v.as<double>());
  }
  if (v.is<std::string>()) {
    try {
      return std::stoll(v.as<std::string>());
    } catch (...) {
      return fallback;
    }
  }
  return fallback;
}

bool value_as_bool(const knot::value& v, bool fallback = false) {
  if (v.is<bool>()) {
    return v.as<bool>();
  }
  if (v.is<std::string>()) {
    const std::string s = to_lower_ascii(trim(v.as<std::string>()));
    if (s == "true" || s == "1" || s == "yes") {
      return true;
    }
    if (s == "false" || s == "0" || s == "no") {
      return false;
    }
  }
  if (v.is<std::int64_t>()) {
    return v.as<std::int64_t>() != 0;
  }
  return fallback;
}

bool extract_envelope_text(LlmProviderKind kind,
                           const knot::value& envelope,
                           std::string& content,
                           std::string& error_msg) {
  // Check for error object at top level.
  if (envelope["error"].is<knot::value::object>()) {
    const knot::value& msg = envelope["error"]["message"];
    if (msg.is<std::string>() && !msg.as<std::string>().empty()) {
      error_msg = msg.as<std::string>();
      return false;
    }
    error_msg = "provider returned an error object";
    return false;
  }
  if (envelope["error"].is<std::string>() &&
      !envelope["error"].as<std::string>().empty()) {
    error_msg = envelope["error"].as<std::string>();
    return false;
  }

  if (kind == LlmProviderKind::openai_compatible) {
    const knot::value& choices = envelope["choices"];
    if (!choices.is<knot::value::array>() ||
        choices.as<knot::value::array>().empty()) {
      error_msg = "missing choices array in OpenAI-compatible response";
      return false;
    }
    const knot::value& first = choices.as<knot::value::array>()[0];
    const knot::value& msg_content = first["message"]["content"];
    if (msg_content.is<std::string>()) {
      content = msg_content.as<std::string>();
      return true;
    }
    const knot::value& legacy_text = first["text"];
    if (legacy_text.is<std::string>()) {
      content = legacy_text.as<std::string>();
      return true;
    }
    error_msg = "missing message content in OpenAI-compatible response";
    return false;
  }

  // Anthropic Messages API envelope.
  const knot::value& blocks = envelope["content"];
  if (!blocks.is<knot::value::array>()) {
    error_msg = "missing content array in Anthropic response";
    return false;
  }
  std::string joined;
  for (const knot::value& block : blocks.as<knot::value::array>()) {
    const knot::value& btype = block["type"];
    const knot::value& btext = block["text"];
    if (btext.is<std::string>() &&
        (!btype.is<std::string>() || btype.as<std::string>() == "text")) {
      joined += btext.as<std::string>();
    }
  }
  if (joined.empty()) {
    error_msg = "no text blocks in Anthropic response";
    return false;
  }
  content = std::move(joined);
  return true;
}

void extract_usage_tokens(const knot::value& envelope,
                          BudgetStats& stats) {
  const knot::value& usage = envelope["usage"];
  if (!usage.is<knot::value::object>()) {
    return;
  }
  const knot::value& in_tok = usage["prompt_tokens"];
  const knot::value& in_alt = usage["input_tokens"];
  if (in_tok.is<std::int64_t>()) {
    stats.total_input_tokens += in_tok.as<std::int64_t>();
  } else if (in_alt.is<std::int64_t>()) {
    stats.total_input_tokens += in_alt.as<std::int64_t>();
  }

  const knot::value& out_tok = usage["completion_tokens"];
  const knot::value& out_alt = usage["output_tokens"];
  if (out_tok.is<std::int64_t>()) {
    stats.total_output_tokens += out_tok.as<std::int64_t>();
  } else if (out_alt.is<std::int64_t>()) {
    stats.total_output_tokens += out_alt.as<std::int64_t>();
  }
}

}  // namespace detail

LlmRequestWire build_request(const LlmConfig& cfg,
                             const EvaluationContext& ctx) {
  LlmRequestWire wire;
  const std::string base = detail::trimmed_base_url(cfg.base_url);
  const std::string sys_prompt =
      cfg.system_prompt_override.empty()
          ? std::string(detail::kDefaultSystemPrompt)
          : cfg.system_prompt_override;
  const std::string user_payload = detail::build_user_prompt_json(ctx);

  if (cfg.provider == LlmProviderKind::openai_compatible) {
    wire.url = base + "/chat/completions";
    if (!cfg.api_key.empty()) {
      wire.headers.emplace_back("Authorization", "Bearer " + cfg.api_key);
    }
    wire.headers.emplace_back("Content-Type", "application/json");

    knot::value::array messages;
    knot::value::object sys_msg;
    sys_msg.emplace("role", knot::value("system"));
    sys_msg.emplace("content", knot::value(sys_prompt));
    messages.push_back(knot::value(std::move(sys_msg)));

    knot::value::object user_msg;
    user_msg.emplace("role", knot::value("user"));
    user_msg.emplace("content", knot::value(user_payload));
    messages.push_back(knot::value(std::move(user_msg)));

    knot::value::object body_obj;
    body_obj.emplace("model", knot::value(cfg.model));
    body_obj.emplace("temperature", knot::value(cfg.temperature));
    body_obj.emplace("max_tokens", knot::value(cfg.max_tokens));
    body_obj.emplace("messages", knot::value(std::move(messages)));
    wire.body = knot::to_json_string(knot::value(std::move(body_obj)));
  } else {
    wire.url = base + "/messages";
    wire.headers.emplace_back("x-api-key", cfg.api_key);
    wire.headers.emplace_back("anthropic-version", "2023-06-01");
    wire.headers.emplace_back("Content-Type", "application/json");

    knot::value::array messages;
    knot::value::object user_msg;
    user_msg.emplace("role", knot::value("user"));
    user_msg.emplace("content", knot::value(user_payload));
    messages.push_back(knot::value(std::move(user_msg)));

    knot::value::object body_obj;
    body_obj.emplace("model", knot::value(cfg.model));
    body_obj.emplace("max_tokens", knot::value(cfg.max_tokens));
    body_obj.emplace("temperature", knot::value(cfg.temperature));
    body_obj.emplace("system", knot::value(sys_prompt));
    body_obj.emplace("messages", knot::value(std::move(messages)));
    wire.body = knot::to_json_string(knot::value(std::move(body_obj)));
  }

  for (const auto& [header_name, header_value] : cfg.custom_headers) {
    bool replaced = false;
    const std::string target_name = to_lower_ascii(header_name);
    for (auto& [existing_name, existing_value] : wire.headers) {
      if (to_lower_ascii(existing_name) == target_name) {
        existing_value = header_value;
        replaced = true;
        break;
      }
    }
    if (!replaced) {
      wire.headers.emplace_back(header_name, header_value);
    }
  }

  return wire;
}

std::expected<UniquenessDecision, std::string> parse_response(
    LlmProviderKind kind,
    std::string_view http_body,
    const std::vector<ProbeResult>& candidates) {
  if (http_body.empty()) {
    return std::unexpected("empty LLM HTTP response body");
  }

  auto envelope_res = knot::try_read<knot::value>(http_body);
  if (!envelope_res) {
    return std::unexpected("failed to parse LLM JSON envelope: " +
                           std::string(envelope_res.error().message));
  }

  std::string content_text;
  std::string envelope_err;
  if (!detail::extract_envelope_text(kind, *envelope_res, content_text,
                                     envelope_err)) {
    return std::unexpected(envelope_err);
  }

  std::optional<std::string> json_obj =
      pradio::json::extract_json_object(content_text);
  if (!json_obj) {
    // Fall back to parsing the entire inner text if it is already JSON.
    json_obj = content_text;
  }

  auto inner_res = knot::try_read<knot::value>(*json_obj);
  if (!inner_res) {
    return std::unexpected("failed to parse LLM decision JSON: " +
                           std::string(inner_res.error().message));
  }
  const knot::value& inner = *inner_res;
  if (!inner.is<knot::value::object>()) {
    return std::unexpected("LLM decision is not a JSON object");
  }

  const knot::value& is_unique_val = inner["is_unique"];
  if (!is_unique_val.is<bool>() && !is_unique_val.is<std::string>() &&
      !is_unique_val.is<std::int64_t>()) {
    return std::unexpected("LLM decision missing boolean is_unique");
  }

  UniquenessDecision decision;
  decision.is_unique = detail::value_as_bool(is_unique_val, true);
  decision.confidence =
      std::clamp(detail::value_as_double(inner["confidence"], 0.0), 0.0, 1.0);

  const knot::value& ct_val = inner["content_type"];
  if (ct_val.is<std::string>()) {
    decision.content_type =
        content_type_from_string(ct_val.as<std::string>());
  } else {
    decision.content_type = ContentType::unknown;
  }

  const knot::value& reason_val = inner["reason"];
  if (reason_val.is<std::string>()) {
    decision.reason = reason_val.as<std::string>();
  }

  const knot::value& rec_val = inner["recommended_station_id"];
  if (rec_val.is<std::string>()) {
    const std::string& rec_id = rec_val.as<std::string>();
    for (const ProbeResult& cand : candidates) {
      if (cand.station_id == rec_id) {
        decision.recommended_station_id = rec_id;
        break;
      }
    }
  }

  decision.source = "llm";
  decision.decided_epoch_ms = now_epoch_ms();
  return decision;
}

namespace detail {

std::expected<UniquenessDecision, std::string> parse_decision_text(
    std::string_view content_text,
    const std::vector<ProbeResult>& candidates,
    std::string_view source_name) {
  std::optional<std::string> json_obj =
      pradio::json::extract_json_object(content_text);
  if (!json_obj) {
    json_obj = std::string(content_text);
  }

  auto inner_res = knot::try_read<knot::value>(*json_obj);
  if (!inner_res) {
    return std::unexpected("failed to parse LLM decision JSON: " +
                           std::string(inner_res.error().message));
  }
  const knot::value& inner = *inner_res;
  if (!inner.is<knot::value::object>()) {
    return std::unexpected("LLM decision is not a JSON object");
  }

  const knot::value& is_unique_val = inner["is_unique"];
  if (!is_unique_val.is<bool>() && !is_unique_val.is<std::string>() &&
      !is_unique_val.is<std::int64_t>()) {
    return std::unexpected("LLM decision missing boolean is_unique");
  }

  UniquenessDecision decision;
  decision.is_unique = value_as_bool(is_unique_val, true);
  decision.confidence =
      std::clamp(value_as_double(inner["confidence"], 0.0), 0.0, 1.0);

  const knot::value& ct_val = inner["content_type"];
  if (ct_val.is<std::string>()) {
    decision.content_type = content_type_from_string(ct_val.as<std::string>());
  } else {
    decision.content_type = ContentType::unknown;
  }

  const knot::value& reason_val = inner["reason"];
  if (reason_val.is<std::string>()) {
    decision.reason = reason_val.as<std::string>();
  }

  const knot::value& rec_val = inner["recommended_station_id"];
  if (rec_val.is<std::string>()) {
    const std::string& rec_id = rec_val.as<std::string>();
    for (const ProbeResult& cand : candidates) {
      if (cand.station_id == rec_id) {
        decision.recommended_station_id = rec_id;
        break;
      }
    }
  }

  decision.source = std::string(source_name);
  decision.decided_epoch_ms = now_epoch_ms();
  return decision;
}

UniquenessDecision compute_low_ram_heuristic_decision(
    const EvaluationContext& ctx) {
  UniquenessDecision decision;
  const AcousticFeatures& a = ctx.acoustic;

  const double novelty = std::clamp(a.novelty_score, 0.0, 1.0);
  decision.content_type = a.heuristic_type;
  decision.is_unique = novelty >= 0.65;
  decision.confidence = std::clamp(1.0 - novelty, 0.05, 0.95);
  decision.reason = "deterministic low-RAM acoustic heuristic";

  if (a.silence_ratio > 0.95 && a.rms_db < -52.0) {
    decision.is_unique = false;
    decision.content_type = ContentType::silence;
    decision.confidence = std::clamp(a.silence_ratio, 0.5, 0.98);
    decision.reason = "silence detected in acoustic window";
  } else if (a.loop_periodicity >= 0.82) {
    decision.is_unique = false;
    decision.content_type = ContentType::repeat;
    decision.confidence = std::clamp(a.loop_periodicity, 0.6, 0.95);
    decision.reason = "high loop periodicity indicates repeat";
  } else if (a.heuristic_type == ContentType::ad ||
             a.heuristic_type == ContentType::jingle ||
             a.heuristic_type == ContentType::repeat ||
             a.heuristic_type == ContentType::talk ||
             a.heuristic_type == ContentType::music) {
    decision.content_type = a.heuristic_type;
    if (a.heuristic_type != ContentType::music) {
      decision.is_unique = false;
      decision.confidence = std::clamp(0.55 + (1.0 - novelty) * 0.4, 0.55, 0.95);
      decision.reason = "acoustic heuristic classified non-music content";
    } else {
      decision.is_unique = novelty >= 0.65;
      decision.confidence = std::clamp(novelty, 0.1, 0.95);
      decision.reason = "acoustic heuristic classified music with novelty score";
    }
  }

  // Evaluate reachable candidates for a deterministic recommendation.
  double best_novelty = novelty;
  const ProbeResult* best = nullptr;
  for (const ProbeResult& cand : ctx.candidates) {
    if (!cand.reachable) {
      continue;
    }
    if (cand.station_id.empty() || cand.station_id == ctx.current_station.id) {
      continue;
    }
    if (cand.novelty_score > best_novelty) {
      best_novelty = cand.novelty_score;
      best = &cand;
    }
  }
  if (best != nullptr && best_novelty >= novelty + 0.12 && best_novelty >= 0.5) {
    decision.recommended_station_id = best->station_id;
    if (!decision.is_unique) {
      decision.reason += "; higher-novelty candidate available";
    }
  }

  decision.source = "compat-local";
  decision.decided_epoch_ms = now_epoch_ms();
  return decision;
}

}  // namespace detail

class LlmAnalyzer {
 public:
  bool can_request(const LlmConfig& cfg, std::int64_t now_ms) const {
    BudgetStats projected = stats_;
    refresh_projected(projected, now_ms);
    if (cfg.min_interval_sec > 0 && has_request_ &&
        now_ms >= projected.last_request_epoch_ms) {
      const std::int64_t elapsed = now_ms - projected.last_request_epoch_ms;
      if (elapsed < static_cast<std::int64_t>(cfg.min_interval_sec) * 1000) {
        return false;
      }
    }
    if (cfg.max_requests_per_hour > 0 &&
        projected.requests_this_hour >= cfg.max_requests_per_hour) {
      return false;
    }
    if (cfg.max_requests_per_day > 0 &&
        projected.requests_today >= cfg.max_requests_per_day) {
      return false;
    }
    return true;
  }

  std::expected<UniquenessDecision, std::string> evaluate(
      const LlmConfig& cfg,
      const EvaluationContext& ctx,
      std::stop_token stop = {}) {
    if (stop.stop_requested()) {
      return std::unexpected("LLM evaluation cancelled");
    }

    if (cfg.local_ai_profile == LocalAiProfile::low_ram_compat) {
      return detail::compute_low_ram_heuristic_decision(ctx);
    }

    const std::string sys_prompt =
        cfg.system_prompt_override.empty()
            ? std::string(detail::kDefaultSystemPrompt)
            : cfg.system_prompt_override;
    const std::string user_payload = detail::build_user_prompt_json(ctx);

    if (cfg.local_ai_profile == LocalAiProfile::embedded_llama) {
      auto llm_res =
          local_llm::complete_json(cfg, sys_prompt, user_payload, stop);
      if (!llm_res) {
        return std::unexpected(llm_res.error());
      }
      return detail::parse_decision_text(*llm_res, ctx.candidates, "local-llm");
    }

    const std::int64_t now_ms = now_epoch_ms();
    if (!can_request(cfg, now_ms)) {
      return std::unexpected("LLM rate limit or budget exceeded");
    }

    refresh_projected(stats_, now_ms);

    const LlmRequestWire wire = build_request(cfg, ctx);

    auto perform_once = [&]() -> pradio::net::HttpResponse {
      pradio::net::HttpRequest req;
      req.method = "POST";
      req.url = wire.url;
      req.headers = wire.headers;
      req.body = wire.body;
      req.connect_timeout_ms = std::min<std::int32_t>(cfg.timeout_ms, 10000);
      req.read_timeout_ms = cfg.timeout_ms > 0 ? cfg.timeout_ms : 12000;
      req.max_redirects = 2;
      return pradio::net::request(req, stop);
    };

    // Record budget consumption for the attempt.
    has_request_ = true;
    stats_.requests_this_hour += 1;
    stats_.requests_today += 1;
    stats_.last_request_epoch_ms = now_ms;

    pradio::net::HttpResponse resp = perform_once();
    if (stop.stop_requested()) {
      return std::unexpected("LLM evaluation cancelled");
    }

    // Retry once on 429 or 5xx.
    if (resp.error.empty() &&
        (resp.status == 429 || resp.status >= 500)) {
      stats_.requests_this_hour += 1;
      stats_.requests_today += 1;
      stats_.last_request_epoch_ms = now_epoch_ms();
      resp = perform_once();
      if (stop.stop_requested()) {
        return std::unexpected("LLM evaluation cancelled");
      }
    }

    // Track token usage whenever response body is JSON, even on error status.
    if (!resp.body.empty()) {
      if (auto parsed = knot::try_read<knot::value>(resp.body)) {
        detail::extract_usage_tokens(*parsed, stats_);
      }
    }

    if (!resp.error.empty()) {
      return std::unexpected("LLM HTTP error: " + resp.error);
    }
    if (resp.status < 200 || resp.status >= 300) {
      return std::unexpected("LLM returned HTTP status " +
                             std::to_string(resp.status));
    }

    return parse_response(cfg.provider, resp.body, ctx.candidates);
  }

  BudgetStats stats() const noexcept {
    return stats_;
  }

  void reset_budget() {
    stats_ = BudgetStats{};
    has_request_ = false;
  }

 private:
  static void refresh_projected(BudgetStats& st, std::int64_t now_ms) {
    constexpr std::int64_t kHourMs = 3600LL * 1000LL;
    constexpr std::int64_t kDayMs = 86400LL * 1000LL;
    if (st.last_request_epoch_ms == 0) {
      return;
    }
    const std::int64_t elapsed = now_ms - st.last_request_epoch_ms;
    if (elapsed < 0) {
      // Clock moved backwards; reset counters conservatively.
      st.requests_this_hour = 0;
      st.requests_today = 0;
      return;
    }
    if (elapsed >= kDayMs) {
      st.requests_this_hour = 0;
      st.requests_today = 0;
    } else if (elapsed >= kHourMs) {
      st.requests_this_hour = 0;
    }
  }

  BudgetStats stats_{};
  bool has_request_ = false;
};

}  // namespace pradio::agent
