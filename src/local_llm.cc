// SPDX-License-Identifier: AGPL-3.0-only
// pradio.local_llm: embedded llama.cpp GGUF inference and local HTTP server support.
module;

#include <cstddef>

extern "C" {
bool pradio_llama_is_compiled_in();
int pradio_llama_complete_json(const char* model_path,
                               const char* system_prompt,
                               const char* user_prompt,
                               int n_threads,
                               int n_ctx,
                               int max_tokens,
                               float temperature,
                               char* out_buf,
                               std::size_t out_cap,
                               char* err_buf,
                               std::size_t err_cap);
}

export module pradio.local_llm;

import std;
import knot;
import pradio.core;
import pradio.json;
import pradio.net;

export namespace pradio::local_llm {

[[nodiscard]] bool is_compiled_in() noexcept {
  return pradio_llama_is_compiled_in();
}

[[nodiscard]] std::string backend_summary() {
  if (is_compiled_in()) {
    return "Embedded llama.cpp (GGUF CPU)";
  }
  return "Remote / Local HTTP Server (install llama APK for embedded GGUF)";
}

[[nodiscard]] std::expected<std::string, std::string> complete_json(
    const LlmConfig& cfg,
    std::string_view system_prompt,
    std::string_view user_prompt,
    std::stop_token stop = {}) {
  if (stop.stop_requested()) {
    return std::unexpected("cancelled");
  }

  if (cfg.local_ai_profile == LocalAiProfile::local_server) {
    std::string base = std::string(trim(cfg.base_url));
    while (!base.empty() && base.back() == '/') {
      base.pop_back();
    }
    if (base.empty()) {
      return std::unexpected("local_server profile requires base_url");
    }

    knot::value::array messages;
    knot::value::object sys_msg;
    sys_msg.emplace("role", knot::value("system"));
    sys_msg.emplace("content", knot::value(std::string(system_prompt)));
    messages.push_back(knot::value(std::move(sys_msg)));

    knot::value::object user_msg;
    user_msg.emplace("role", knot::value("user"));
    user_msg.emplace("content", knot::value(std::string(user_prompt)));
    messages.push_back(knot::value(std::move(user_msg)));

    knot::value::object root;
    root.emplace("model", knot::value(cfg.model.empty() ? std::string("qwen2.5:1.5b-instruct") : cfg.model));
    root.emplace("temperature", knot::value(cfg.temperature));
    root.emplace("max_tokens", knot::value(cfg.max_tokens));
    root.emplace("messages", knot::value(std::move(messages)));

    net::HttpRequest req;
    req.method = "POST";
    req.url = base + "/chat/completions";
    if (!cfg.api_key.empty()) {
      req.headers.emplace_back("Authorization", "Bearer " + cfg.api_key);
    }
    req.headers.emplace_back("Content-Type", "application/json");
    req.headers.emplace_back("Accept", "application/json");
    req.body = knot::to_json_string(knot::value(std::move(root)));
    req.connect_timeout_ms = std::min<std::int32_t>(cfg.timeout_ms, 5000);
    req.read_timeout_ms = cfg.timeout_ms > 0 ? cfg.timeout_ms : 15000;
    req.max_redirects = 1;

    const net::HttpResponse resp = net::request(req, stop);
    if (stop.stop_requested() || resp.cancelled) {
      return std::unexpected("cancelled");
    }
    if (!resp.error.empty()) {
      return std::unexpected("local server HTTP error: " + resp.error);
    }
    if (resp.status < 200 || resp.status >= 300) {
      return std::unexpected("local server returned HTTP " + std::to_string(resp.status));
    }
    auto parsed = knot::try_read<knot::value>(resp.body);
    if (!parsed) {
      return std::unexpected("failed to parse local server JSON: " +
                             std::string(parsed.error().message));
    }
    const knot::value& choices = (*parsed)["choices"];
    if (!choices.is<knot::value::array>() || choices.as<knot::value::array>().empty()) {
      return std::unexpected("local server response missing choices");
    }
    const knot::value& content = choices.as<knot::value::array>()[0]["message"]["content"];
    if (!content.is<std::string>()) {
      return std::unexpected("local server response missing message content");
    }
    return content.as<std::string>();
  }

  // Embedded llama.cpp profile.
  if (cfg.local_model_path.empty()) {
    return std::unexpected("embedded_llama profile requires local_model_path");
  }
  if (!is_compiled_in()) {
    return std::unexpected(
        "Embedded llama.cpp is not enabled in this build (install llama APK or use local_server/HTTP)");
  }

  constexpr std::size_t kOutCap = 4096;
  constexpr std::size_t kErrCap = 512;
  std::array<char, kOutCap> out_buf{};
  std::array<char, kErrCap> err_buf{};

  const int rc = pradio_llama_complete_json(
      cfg.local_model_path.c_str(),
      std::string(system_prompt).c_str(),
      std::string(user_prompt).c_str(),
      std::clamp<std::int32_t>(cfg.local_threads, 1, 32),
      std::clamp<std::int32_t>(cfg.local_context_tokens, 256, 8192),
      std::clamp<std::int32_t>(cfg.max_tokens, 16, 2048),
      static_cast<float>(std::clamp(cfg.temperature, 0.0, 2.0)),
      out_buf.data(),
      out_buf.size(),
      err_buf.data(),
      err_buf.size());

  if (rc != 0) {
    std::size_t len = 0;
    while (len < kErrCap && err_buf[len] != '\0') {
      ++len;
    }
    if (len > 0) {
      return std::unexpected(std::string(err_buf.data(), len));
    }
    return std::unexpected("embedded llama.cpp inference failed");
  }
  std::size_t out_len = 0;
  while (out_len < kOutCap && out_buf[out_len] != '\0') {
    ++out_len;
  }
  return std::string(out_buf.data(), out_len);
}

}  // namespace pradio::local_llm
