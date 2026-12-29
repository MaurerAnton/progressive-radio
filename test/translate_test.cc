// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.translate;

#include "tests.h"

using namespace pradio;
using namespace pradio::translate;

PRADIO_TEST(translate, language_names) {
  EXPECT_EQ(language_name("en"), "English");
  EXPECT_EQ(language_name("RU"), "Russian");
  EXPECT_EQ(language_name("uk"), "Ukrainian");
  EXPECT_EQ(language_name("de"), "German");
  EXPECT_EQ(language_name("ja"), "Japanese");
  EXPECT_EQ(language_name(""), "English");
  EXPECT_EQ(language_name("Esperanto"), "Esperanto");
}

PRADIO_TEST(translate, parse_openai_and_anthropic_responses) {
  const std::string openai_ok = R"({
    "choices": [
      {"message": {"role": "assistant", "content": "  \"Hello world\"  "}}
    ]
  })";
  const auto r1 = parse_translation_response(LlmProviderKind::openai_compatible, openai_ok);
  EXPECT_TRUE(r1.has_value());
  if (r1) {
    EXPECT_EQ(*r1, "Hello world");
  }

  const std::string anthropic_ok = R"({
    "content": [
      {"type": "text", "text": "Good morning, "},
      {"type": "text", "text": "listeners!"}
    ]
  })";
  const auto r2 = parse_translation_response(LlmProviderKind::anthropic, anthropic_ok);
  EXPECT_TRUE(r2.has_value());
  if (r2) {
    EXPECT_EQ(*r2, "Good morning, listeners!");
  }
}

PRADIO_TEST(translate, provider_errors_are_never_returned_as_translations) {
  const std::string err_obj = R"({
    "error": {"message": "Incorrect API key provided", "type": "invalid_request_error"}
  })";
  const auto r1 = parse_translation_response(LlmProviderKind::openai_compatible, err_obj);
  EXPECT_FALSE(r1.has_value());
  if (!r1) {
    EXPECT_TRUE(r1.error().find("Incorrect API key provided") != std::string::npos);
  }

  const std::string err_str = R"({"error": "rate limit exceeded"})";
  const auto r2 = parse_translation_response(LlmProviderKind::anthropic, err_str);
  EXPECT_FALSE(r2.has_value());
  if (!r2) {
    EXPECT_TRUE(r2.error().find("rate limit exceeded") != std::string::npos);
  }

  const auto r3 = parse_translation_response(LlmProviderKind::openai_compatible, "{}");
  EXPECT_FALSE(r3.has_value());

  const auto r4 = parse_translation_response(LlmProviderKind::openai_compatible, "not json");
  EXPECT_FALSE(r4.has_value());
}

PRADIO_TEST(translate, parse_transcription_responses) {
  const auto ok = parse_transcription_response(R"({"text": "  \"Breaking news at noon\" "})");
  EXPECT_TRUE(ok.has_value());
  if (ok) {
    EXPECT_EQ(*ok, "Breaking news at noon");
  }

  const auto empty_ok = parse_transcription_response(R"({"text": ""})");
  EXPECT_TRUE(empty_ok.has_value());
  if (empty_ok) {
    EXPECT_TRUE(empty_ok->empty());
  }

  const auto err = parse_transcription_response(R"({"error": {"message": "audio too short"}})");
  EXPECT_FALSE(err.has_value());
  if (!err) {
    EXPECT_TRUE(err.error().find("audio too short") != std::string::npos);
  }

  const auto missing = parse_transcription_response(R"({"language": "en"})");
  EXPECT_FALSE(missing.has_value());
}

int main() { return pradio::tests::run(); }
