// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.agent;

import std;
import pradio.core;
import pradio.agent;

using namespace pradio;
using namespace pradio::agent;

PRADIO_TEST(agent, build_openai_and_anthropic_requests) {
  EvaluationContext ctx;
  ctx.active_folder_name = "Discovery";
  ctx.current_station = Station{.id = "st-1", .name = "Radio One", .codec = "MP3"};
  ctx.acoustic.novelty_score = 0.35;
  ctx.candidates.push_back(ProbeResult{
      .station_id = "st-2",
      .station_name = "Jazz24",
      .icy_title = "Miles Davis - So What",
      .novelty_score = 0.94,
      .reachable = true,
      .probed_seconds = 6,
  });

  LlmConfig oa;
  oa.provider = LlmProviderKind::openai_compatible;
  oa.base_url = "https://api.example.org/v1/";
  oa.api_key = "sk-test";
  oa.model = "gpt-4o-mini";
  oa.custom_headers["X-App"] = "ProgressiveRadio";
  const auto wire_oa = build_request(oa, ctx);
  EXPECT_EQ(wire_oa.url, "https://api.example.org/v1/chat/completions");
  EXPECT_NE(wire_oa.body.find("\"gpt-4o-mini\""), std::string::npos);
  bool saw_bearer = false;
  bool saw_custom = false;
  for (const auto& [k, v] : wire_oa.headers) {
    if (k == "Authorization" && v == "Bearer sk-test") saw_bearer = true;
    if (k == "X-App" && v == "ProgressiveRadio") saw_custom = true;
  }
  EXPECT_TRUE(saw_bearer);
  EXPECT_TRUE(saw_custom);

  LlmConfig anth;
  anth.provider = LlmProviderKind::anthropic;
  anth.base_url = "https://api.anthropic.com/v1";
  anth.api_key = "anth-key";
  anth.model = "claude-3-5-haiku-latest";
  const auto wire_anth = build_request(anth, ctx);
  EXPECT_EQ(wire_anth.url, "https://api.anthropic.com/v1/messages");
  bool saw_x_key = false;
  bool saw_ver = false;
  for (const auto& [k, v] : wire_anth.headers) {
    if (k == "x-api-key" && v == "anth-key") saw_x_key = true;
    if (k == "anthropic-version" && v == "2023-06-01") saw_ver = true;
  }
  EXPECT_TRUE(saw_x_key);
  EXPECT_TRUE(saw_ver);
}

PRADIO_TEST(agent, parse_openai_anthropic_and_reject_hallucinated_station) {
  std::vector<ProbeResult> cands = {
      ProbeResult{.station_id = "st-2", .station_name = "Jazz24", .novelty_score = 0.93, .reachable = true},
  };

  const std::string oa_fenced = R"({
    "choices": [{
      "message": {
        "content": "```json\n{\"is_unique\": false, \"confidence\": 0.91, \"content_type\": \"ad\", \"reason\": \"Sponsor read detected\", \"recommended_station_id\": \"st-2\"}\n```"
      }
    }],
    "usage": {"prompt_tokens": 120, "completion_tokens": 35}
  })";
  const auto d1 = parse_response(LlmProviderKind::openai_compatible, oa_fenced, cands);
  EXPECT_TRUE(d1.has_value());
  if (d1) {
    EXPECT_FALSE(d1->is_unique);
    EXPECT_NEAR(d1->confidence, 0.91, 1e-6);
    EXPECT_EQ(d1->content_type, ContentType::ad);
    EXPECT_TRUE(d1->recommended_station_id.has_value());
    if (d1->recommended_station_id) {
      EXPECT_EQ(*d1->recommended_station_id, "st-2");
    }
  }

  // Anthropic response with hallucinated station id must drop recommended_station_id.
  const std::string anth_hallucinated = R"({
    "content": [
      {"type": "text", "text": "{\"is_unique\": false, \"confidence\": 0.85, \"content_type\": \"repeat\", \"reason\": \"Repeat\", \"recommended_station_id\": \"nonexistent-999\"}"}
    ]
  })";
  const auto d2 = parse_response(LlmProviderKind::anthropic, anth_hallucinated, cands);
  EXPECT_TRUE(d2.has_value());
  if (d2) {
    EXPECT_FALSE(d2->is_unique);
    EXPECT_EQ(d2->content_type, ContentType::repeat);
    EXPECT_FALSE(d2->recommended_station_id.has_value());
  }

  // Error envelope returns unexpected.
  const std::string err_body = R"({"error": {"message": "invalid api key"}})";
  EXPECT_FALSE(parse_response(LlmProviderKind::openai_compatible, err_body, cands).has_value());
}

PRADIO_TEST(agent, budget_allows_initial_request) {
  LlmAnalyzer analyzer;
  LlmConfig cfg;
  cfg.min_interval_sec = 45;
  cfg.max_requests_per_hour = 30;
  cfg.max_requests_per_day = 200;
  EXPECT_TRUE(analyzer.can_request(cfg, 100000));
  analyzer.reset_budget();
  EXPECT_EQ(analyzer.stats().requests_today, 0);
}

int main() { return pradio::tests::run(); }
