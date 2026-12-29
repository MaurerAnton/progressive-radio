// SPDX-License-Identifier: AGPL-3.0-only
// pradio.translate -- Neural machine translation and speech-to-text helpers.
export module pradio.translate;

import std;
import knot;
import pradio.core;
import pradio.json;
import pradio.net;
import pradio.local_llm;

export namespace pradio::translate {

namespace detail {

[[nodiscard]] std::string stripped(std::string_view input) {
  return trim(input);
}

[[nodiscard]] std::string trim_trailing_slashes(std::string_view url) {
  std::string out(trim(url));
  while (!out.empty() && out.back() == '/') {
    out.pop_back();
  }
  return out;
}

[[nodiscard]] bool is_local_url(std::string_view base) {
  const std::string lower = to_lower_ascii(base);
  return lower.contains("127.0.0.1") || lower.contains("localhost") ||
         lower.contains("[::1]");
}

[[nodiscard]] std::string clean_model_output(std::string_view raw) {
  std::string text(trim(raw));
  if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
    text = text.substr(1, text.size() - 2);
    text = std::string(trim(text));
  }
  return text;
}

void append_u16_le(std::string& out, std::uint16_t v) {
  out.push_back(static_cast<char>(v & 0xFFu));
  out.push_back(static_cast<char>((v >> 8) & 0xFFu));
}

void append_u32_le(std::string& out, std::uint32_t v) {
  out.push_back(static_cast<char>(v & 0xFFu));
  out.push_back(static_cast<char>((v >> 8) & 0xFFu));
  out.push_back(static_cast<char>((v >> 16) & 0xFFu));
  out.push_back(static_cast<char>((v >> 24) & 0xFFu));
}

[[nodiscard]] std::string encode_wav_pcm16(std::span<const float> mono_samples,
                                           std::int32_t sample_rate) {
  if (sample_rate <= 0) {
    sample_rate = 16000;
  }
  const std::uint32_t data_bytes =
      static_cast<std::uint32_t>(mono_samples.size() * 2u);
  std::string wav;
  wav.reserve(44u + data_bytes);
  wav.append("RIFF");
  append_u32_le(wav, 36u + data_bytes);
  wav.append("WAVE");
  wav.append("fmt ");
  append_u32_le(wav, 16u);
  append_u16_le(wav, 1u);  // PCM
  append_u16_le(wav, 1u);  // mono
  append_u32_le(wav, static_cast<std::uint32_t>(sample_rate));
  append_u32_le(wav, static_cast<std::uint32_t>(sample_rate) * 2u);
  append_u16_le(wav, 2u);
  append_u16_le(wav, 16u);
  wav.append("data");
  append_u32_le(wav, data_bytes);
  for (const float sample : mono_samples) {
    const float clamped = std::clamp(sample, -1.0f, 1.0f);
    const auto pcm = static_cast<std::int16_t>(
        std::lrint(clamped * 32767.0f));
    append_u16_le(wav, static_cast<std::uint16_t>(pcm));
  }
  return wav;
}

[[nodiscard]] std::string extract_provider_error(const knot::value& envelope) {
  const knot::value& err = envelope["error"];
  if (err.is<knot::value::object>()) {
    const knot::value& msg = err["message"];
    if (msg.is<std::string>() && !msg.as<std::string>().empty()) {
      return msg.as<std::string>();
    }
    const knot::value& type = err["type"];
    if (type.is<std::string>() && !type.as<std::string>().empty()) {
      return type.as<std::string>();
    }
    return "provider error";
  }
  if (err.is<std::string>() && !err.as<std::string>().empty()) {
    return err.as<std::string>();
  }
  return {};
}

[[nodiscard]] std::expected<std::string, std::string> extract_llm_text(
    const knot::value& envelope,
    std::string_view provider_name) {
  if (const std::string err_msg = extract_provider_error(envelope); !err_msg.empty()) {
    return std::unexpected("translation provider error: " + err_msg);
  }
  if (provider_name == "anthropic") {
    const knot::value& blocks = envelope["content"];
    if (blocks.is<knot::value::array>()) {
      std::string joined;
      for (const knot::value& block : blocks.as<knot::value::array>()) {
        const knot::value& text = block["text"];
        if (text.is<std::string>()) {
          joined += text.as<std::string>();
        }
      }
      if (!joined.empty()) {
        return clean_model_output(joined);
      }
    }
    return std::unexpected("translation response contained no text");
  }
  const knot::value& choices = envelope["choices"];
  if (choices.is<knot::value::array>() && !choices.as<knot::value::array>().empty()) {
    const knot::value& content = choices.as<knot::value::array>()[0]["message"]["content"];
    if (content.is<std::string>() && !content.as<std::string>().empty()) {
      return clean_model_output(content.as<std::string>());
    }
    const knot::value& legacy = choices.as<knot::value::array>()[0]["text"];
    if (legacy.is<std::string>() && !legacy.as<std::string>().empty()) {
      return clean_model_output(legacy.as<std::string>());
    }
  }
  return std::unexpected("translation response contained no text");
}

}  // namespace detail

[[nodiscard]] std::expected<std::string, std::string> parse_translation_response(
    LlmProviderKind provider,
    std::string_view body) {
  auto parsed = knot::try_read<knot::value>(body);
  if (!parsed) {
    return std::unexpected("failed to parse translation JSON");
  }
  const char* pname = (provider == LlmProviderKind::anthropic) ? "anthropic" : "openai";
  return detail::extract_llm_text(*parsed, pname);
}

[[nodiscard]] std::expected<std::string, std::string> parse_transcription_response(
    std::string_view body) {
  auto parsed = knot::try_read<knot::value>(body);
  if (!parsed) {
    return std::unexpected("failed to parse STT JSON");
  }
  if (const std::string err_msg = detail::extract_provider_error(*parsed); !err_msg.empty()) {
    return std::unexpected("STT provider error: " + err_msg);
  }
  const knot::value& text = (*parsed)["text"];
  if (text.is<std::string>()) {
    return detail::clean_model_output(text.as<std::string>());
  }
  return std::unexpected("STT response missing text field");
}

[[nodiscard]] std::string language_name(std::string_view code) {
  const std::string key = to_lower_ascii(trim(code));
  if (key.empty() || key == "en" || key == "english") return "English";
  if (key == "ru" || key == "russian") return "Russian";
  if (key == "uk" || key == "ukrainian") return "Ukrainian";
  if (key == "de" || key == "german") return "German";
  if (key == "fr" || key == "french") return "French";
  if (key == "es" || key == "spanish") return "Spanish";
  if (key == "it" || key == "italian") return "Italian";
  if (key == "pt" || key == "portuguese") return "Portuguese";
  if (key == "pl" || key == "polish") return "Polish";
  if (key == "nl" || key == "dutch") return "Dutch";
  if (key == "tr" || key == "turkish") return "Turkish";
  if (key == "zh" || key == "chinese") return "Chinese";
  if (key == "ja" || key == "japanese") return "Japanese";
  if (key == "ko" || key == "korean") return "Korean";
  if (key == "ar" || key == "arabic") return "Arabic";
  if (key == "hi" || key == "hindi") return "Hindi";
  if (key == "he" || key == "hebrew") return "Hebrew";
  if (key == "sv" || key == "swedish") return "Swedish";
  if (key == "cs" || key == "czech") return "Czech";
  if (key == "ro" || key == "romanian") return "Romanian";
  if (key == "el" || key == "greek") return "Greek";
  if (key == "vi" || key == "vietnamese") return "Vietnamese";
  if (key == "th" || key == "thai") return "Thai";
  if (key == "id" || key == "indonesian") return "Indonesian";
  if (key == "fi" || key == "finnish") return "Finnish";
  if (key == "da" || key == "danish") return "Danish";
  if (key == "no" || key == "norwegian") return "Norwegian";
  if (key == "hu" || key == "hungarian") return "Hungarian";
  if (key == "bg" || key == "bulgarian") return "Bulgarian";
  if (key == "sr" || key == "serbian") return "Serbian";
  if (key == "hr" || key == "croatian") return "Croatian";
  if (key == "sk" || key == "slovak") return "Slovak";
  if (key == "ca" || key == "catalan") return "Catalan";
  if (key == "fa" || key == "persian") return "Persian";
  if (key == "bn" || key == "bengali") return "Bengali";
  return std::string(trim(code));
}

[[nodiscard]] std::expected<std::string, std::string> translate_text(
    const LlmConfig& cfg,
    std::string_view text,
    std::string_view target_language,
    std::stop_token stop = {},
    double temperature_override = -1.0) {
  if (stop.stop_requested()) {
    return std::unexpected("cancelled");
  }
  const std::string source(trim(text));
  if (source.empty()) {
    return std::string{};
  }
  const double effective_temp = std::clamp(
      temperature_override >= 0.0 ? temperature_override : cfg.temperature, 0.0, 2.0);
  const std::string target = language_name(target_language);
  const std::string sys_prompt =
      std::format(
          "You are a professional translator for live radio. Translate the user's "
          "text into {}. Preserve names, song titles and numbers when appropriate. "
          "Return only the translated plain text, without quotes, notes or markdown.",
          target);
  const std::string user_prompt =
      std::format("Target language: {}\nText to translate:\n{}", target, source);

  std::string body_text;
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;

  if (cfg.local_ai_profile == LocalAiProfile::local_server ||
      cfg.local_ai_profile == LocalAiProfile::embedded_llama) {
    LlmConfig local_cfg = cfg;
    local_cfg.temperature = effective_temp;
    auto res = local_llm::complete_json(local_cfg, sys_prompt, user_prompt, stop);
    if (!res) {
      return std::unexpected(res.error());
    }
    return detail::clean_model_output(*res);
  }

  const std::string base = detail::trim_trailing_slashes(cfg.base_url);
  if (base.empty()) {
    return std::unexpected("LLM base URL is empty");
  }

  if (cfg.provider == LlmProviderKind::openai_compatible) {
    url = base + "/chat/completions";
    if (!cfg.api_key.empty()) {
      headers.emplace_back("Authorization", "Bearer " + cfg.api_key);
    }
    headers.emplace_back("Content-Type", "application/json");
    headers.emplace_back("Accept", "application/json");

    knot::value::array messages;
    knot::value::object sys_msg;
    sys_msg.emplace("role", knot::value("system"));
    sys_msg.emplace("content", knot::value(sys_prompt));
    messages.push_back(knot::value(std::move(sys_msg)));
    knot::value::object user_msg;
    user_msg.emplace("role", knot::value("user"));
    user_msg.emplace("content", knot::value(user_prompt));
    messages.push_back(knot::value(std::move(user_msg)));

    knot::value::object body_obj;
    body_obj.emplace("model", knot::value(cfg.model.empty() ? std::string("gpt-4o-mini") : cfg.model));
    body_obj.emplace("temperature", knot::value(effective_temp));
    body_obj.emplace("max_tokens", knot::value(std::clamp<std::int32_t>(cfg.max_tokens, 64, 1024)));
    body_obj.emplace("messages", knot::value(std::move(messages)));
    body_text = knot::to_json_string(knot::value(std::move(body_obj)));
  } else {
    url = base + "/messages";
    if (!cfg.api_key.empty()) {
      headers.emplace_back("x-api-key", cfg.api_key);
    }
    headers.emplace_back("anthropic-version", "2023-06-01");
    headers.emplace_back("Content-Type", "application/json");
    headers.emplace_back("Accept", "application/json");

    knot::value::array messages;
    knot::value::object user_msg;
    user_msg.emplace("role", knot::value("user"));
    user_msg.emplace("content", knot::value(user_prompt));
    messages.push_back(knot::value(std::move(user_msg)));

    knot::value::object body_obj;
    body_obj.emplace("model", knot::value(cfg.model.empty() ? std::string("claude-3-5-haiku-latest") : cfg.model));
    body_obj.emplace("max_tokens", knot::value(std::clamp<std::int32_t>(cfg.max_tokens, 64, 1024)));
    body_obj.emplace("temperature", knot::value(effective_temp));
    body_obj.emplace("system", knot::value(sys_prompt));
    body_obj.emplace("messages", knot::value(std::move(messages)));
    body_text = knot::to_json_string(knot::value(std::move(body_obj)));
  }

  for (const auto& [header_name, header_value] : cfg.custom_headers) {
    bool replaced = false;
    const std::string target_name = to_lower_ascii(header_name);
    for (auto& [existing_name, existing_value] : headers) {
      if (to_lower_ascii(existing_name) == target_name) {
        existing_value = header_value;
        replaced = true;
        break;
      }
    }
    if (!replaced) {
      headers.emplace_back(header_name, header_value);
    }
  }

  net::HttpRequest req;
  req.method = "POST";
  req.url = url;
  req.headers = std::move(headers);
  req.body = std::move(body_text);
  req.connect_timeout_ms = std::min<std::int32_t>(cfg.timeout_ms > 0 ? cfg.timeout_ms : 12000, 10000);
  req.read_timeout_ms = cfg.timeout_ms > 0 ? cfg.timeout_ms : 12000;
  req.max_redirects = 2;

  const net::HttpResponse resp = net::request(req, stop);
  if (stop.stop_requested() || resp.cancelled) {
    return std::unexpected("cancelled");
  }
  if (!resp.error.empty()) {
    return std::unexpected("translation HTTP error: " + resp.error);
  }
  if (resp.status < 200 || resp.status >= 300) {
    if (auto err_json = knot::try_read<knot::value>(resp.body)) {
      if (const std::string detail_msg = detail::extract_provider_error(*err_json); !detail_msg.empty()) {
        return std::unexpected(std::format("translation HTTP {}: {}", resp.status, detail_msg));
      }
    }
    return std::unexpected("translation returned HTTP " + std::to_string(resp.status));
  }
  return parse_translation_response(cfg.provider, resp.body);
}

[[nodiscard]] std::expected<std::string, std::string> transcribe_wav(
    const TranslationConfig& tcfg,
    const LlmConfig& llm,
    std::span<const float> mono_samples,
    std::int32_t sample_rate,
    std::stop_token stop = {}) {
  if (stop.stop_requested()) {
    return std::unexpected("cancelled");
  }
  if (mono_samples.empty()) {
    return std::string{};
  }
  std::string base = detail::trim_trailing_slashes(tcfg.stt_base_url);
  if (base.empty()) {
    base = detail::trim_trailing_slashes(llm.base_url);
  }
  if (base.empty()) {
    return std::unexpected("STT base URL is empty (configure in Settings > Translation)");
  }
  std::string endpoint;
  if (base.ends_with("/audio/transcriptions")) {
    endpoint = base;
  } else if (base.ends_with("/v1")) {
    endpoint = base + "/audio/transcriptions";
  } else {
    endpoint = base + "/v1/audio/transcriptions";
  }
  std::string api_key = detail::stripped(tcfg.stt_api_key);
  if (api_key.empty()) {
    api_key = detail::stripped(llm.api_key);
  }
  if (api_key.empty() && !detail::is_local_url(base)) {
    return std::unexpected("STT API key is not configured");
  }
  const std::string model =
      tcfg.stt_model.empty() ? std::string("whisper-1") : std::string(trim(tcfg.stt_model));

  const std::string wav = detail::encode_wav_pcm16(mono_samples, sample_rate);
  const std::string boundary = "----progressiveRadioBoundary7MA4YWxkTrZu0gW";
  std::string body;
  body.reserve(wav.size() + 512u);
  auto add_field = [&](std::string_view name, std::string_view value) {
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"" + std::string(name) + "\"\r\n\r\n";
    body.append(value);
    body += "\r\n";
  };
  add_field("model", model);
  add_field("response_format", "json");
  body += "--" + boundary + "\r\n";
  body += "Content-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n";
  body += "Content-Type: audio/wav\r\n\r\n";
  body.append(wav);
  body += "\r\n";
  body += "--" + boundary + "--\r\n";

  net::HttpRequest req;
  req.method = "POST";
  req.url = endpoint;
  if (!api_key.empty()) {
    req.headers.emplace_back("Authorization", "Bearer " + api_key);
  }
  req.headers.emplace_back("Content-Type", "multipart/form-data; boundary=" + boundary);
  req.headers.emplace_back("Accept", "application/json");
  for (const auto& [header_name, header_value] : llm.custom_headers) {
    const std::string lower = to_lower_ascii(header_name);
    if (lower == "authorization" || lower.rfind("content-", 0) == 0 || lower == "accept") {
      continue;
    }
    req.headers.emplace_back(header_name, header_value);
  }
  req.body = std::move(body);
  req.connect_timeout_ms = 10000;
  req.read_timeout_ms = 45000;
  req.max_redirects = 1;

  const net::HttpResponse resp = net::request(req, stop);
  if (stop.stop_requested() || resp.cancelled) {
    return std::unexpected("cancelled");
  }
  if (!resp.error.empty()) {
    return std::unexpected("STT HTTP error: " + resp.error);
  }
  if (resp.status < 200 || resp.status >= 300) {
    if (auto err_json = knot::try_read<knot::value>(resp.body)) {
      if (const std::string detail_msg = detail::extract_provider_error(*err_json); !detail_msg.empty()) {
        return std::unexpected(std::format("STT HTTP {}: {}", resp.status, detail_msg));
      }
    }
    return std::unexpected("STT returned HTTP " + std::to_string(resp.status));
  }
  return parse_transcription_response(resp.body);
}

}  // namespace pradio::translate
