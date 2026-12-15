// SPDX-License-Identifier: AGPL-3.0-only
// pradio.tts.remote -- OpenAI-compatible /audio/speech MP3 synthesis client.
export module pradio.tts.remote;

import std;
import knot;
import pradio.core;
import pradio.net;

export namespace pradio::tts::remote {

std::expected<std::vector<std::uint8_t>, std::string> fetch_openai_speech_mp3(
    const TtsConfig& cfg,
    std::string_view text,
    std::stop_token stop = {}) {
  if (text.empty()) {
    return std::unexpected("cannot synthesize empty TTS text");
  }
  if (cfg.remote_base_url.empty()) {
    return std::unexpected("remote TTS base URL is empty");
  }

  std::string base(trim(cfg.remote_base_url));
  while (!base.empty() && base.back() == '/') {
    base.pop_back();
  }
  // Support both base URLs ending with /v1 and bare host URLs.
  std::string endpoint;
  if (base.ends_with("/v1")) {
    endpoint = base + "/audio/speech";
  } else {
    endpoint = base + "/v1/audio/speech";
  }

  knot::value::object body_obj;
  body_obj.emplace("model", knot::value(cfg.remote_model));
  body_obj.emplace("input", knot::value(std::string(text)));
  body_obj.emplace("voice", knot::value(cfg.remote_voice));
  body_obj.emplace("response_format", knot::value("mp3"));
  body_obj.emplace(
      "speed",
      knot::value(std::clamp(cfg.rate > 0.0 ? cfg.rate : 1.0, 0.25, 4.0)));

  pradio::net::HttpRequest req;
  req.method = "POST";
  req.url = endpoint;
  if (!cfg.remote_api_key.empty()) {
    req.headers.emplace_back("Authorization", "Bearer " + cfg.remote_api_key);
  }
  req.headers.emplace_back("Content-Type", "application/json");
  req.body = knot::to_json_string(knot::value(std::move(body_obj)));
  req.connect_timeout_ms = 8000;
  req.read_timeout_ms = 20000;
  req.max_redirects = 2;

  pradio::net::HttpResponse resp = pradio::net::request(req, stop);
  if (stop.stop_requested()) {
    return std::unexpected("remote TTS request cancelled");
  }
  if (!resp.error.empty()) {
    return std::unexpected("remote TTS network error: " + resp.error);
  }
  if (resp.status < 200 || resp.status >= 300) {
    return std::unexpected("remote TTS returned HTTP status " +
                           std::to_string(resp.status));
  }
  if (resp.body.empty()) {
    return std::unexpected("remote TTS returned empty audio response");
  }

  std::vector<std::uint8_t> bytes(resp.body.begin(), resp.body.end());
  return bytes;
}

}  // namespace pradio::tts::remote
