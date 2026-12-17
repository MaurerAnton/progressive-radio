// SPDX-License-Identifier: AGPL-3.0-only
// pradio.tts -- Announcement template formatting, quiet-hours handling,
// debouncing, speaking duration estimation, and remote MP3 playback callback.
export module pradio.tts;

import std;
import pradio.core;
import pradio.tts.backend;
import pradio.tts.remote;

export namespace pradio::tts {

using RemoteAudioCallback =
    std::function<void(const std::vector<std::uint8_t>& mp3_bytes,
                       double estimated_seconds)>;

namespace detail {

bool parse_hhmm(std::string_view hhmm, int& hour, int& minute) {
  const std::string s(trim(hhmm));
  const std::size_t colon = s.find(':');
  if (colon == std::string::npos || colon == 0 || colon + 1 >= s.size()) {
    return false;
  }
  try {
    const int h = std::stoi(s.substr(0, colon));
    const int m = std::stoi(s.substr(colon + 1));
    if (h < 0 || h > 23 || m < 0 || m > 59) {
      return false;
    }
    hour = h;
    minute = m;
    return true;
  } catch (...) {
    return false;
  }
}

std::string format_placeholder(std::string_view tmpl,
                               std::string_view placeholder,
                               std::string_view value) {
  std::string out(tmpl);
  std::size_t pos = 0;
  while ((pos = out.find(placeholder, pos)) != std::string::npos) {
    out.replace(pos, placeholder.size(), value);
    pos += value.size();
  }
  return out;
}

void replace_all_tokens(std::string& text,
                        const Station& station,
                        const TrackMeta& track,
                        std::string_view folder_name) {
  const std::string station_name =
      !station.name.empty() ? station.name : station.id;
  const std::string artist =
      !track.artist.empty() ? track.artist : std::string{};
  const std::string title =
      !track.title.empty() ? track.title : track.raw_title;

  text = format_placeholder(text, "{station}", station_name);
  text = format_placeholder(text, "{artist}", artist);
  text = format_placeholder(text, "{title}", title);
  text = format_placeholder(text, "{track}",
                            !track.raw_title.empty() ? track.raw_title : title);
  text = format_placeholder(text, "{folder}", folder_name);
}

std::string collapse_whitespace(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  bool prev_space = true;
  for (char c : sv) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!prev_space) {
        out.push_back(' ');
        prev_space = true;
      }
    } else {
      out.push_back(c);
      prev_space = false;
    }
  }
  while (!out.empty() && out.back() == ' ') {
    out.pop_back();
  }
  return out;
}

// Convert UTF-8 string length to approximate character (code point) count.
std::size_t utf8_codepoint_count(std::string_view s) {
  std::size_t count = 0;
  for (unsigned char c : s) {
    if ((c & 0xC0u) != 0x80u) {
      ++count;
    }
  }
  return count;
}

}  // namespace detail

std::string format_announcement(std::string_view tmpl,
                                const Station& station,
                                const TrackMeta& track,
                                std::string_view folder_name) {
  std::string out(tmpl);
  detail::replace_all_tokens(out, station, track, folder_name);
  return detail::collapse_whitespace(out);
}

bool is_in_quiet_hours(std::string_view start_hhmm,
                       std::string_view end_hhmm,
                       int current_hour,
                       int current_minute) {
  int sh = 0, sm = 0;
  int eh = 0, em = 0;
  if (!detail::parse_hhmm(start_hhmm, sh, sm) ||
      !detail::parse_hhmm(end_hhmm, eh, em)) {
    return false;
  }
  if (current_hour < 0 || current_hour > 23 || current_minute < 0 ||
      current_minute > 59) {
    return false;
  }
  const int start_min = sh * 60 + sm;
  const int end_min = eh * 60 + em;
  const int cur_min = current_hour * 60 + current_minute;

  if (start_min == end_min) {
    return false;
  }
  if (start_min < end_min) {
    // Same-day window, e.g. 09:00 to 17:00.
    return cur_min >= start_min && cur_min < end_min;
  }
  // Midnight wrap-around window, e.g. 23:00 to 07:00.
  return cur_min >= start_min || cur_min < end_min;
}

class Announcer {
 public:
  Announcer() = default;

  void configure(const TtsConfig& cfg) {
    cfg_ = cfg;
    if (!cfg_.enabled) {
      stop();
    }
  }

  void set_remote_audio_callback(RemoteAudioCallback cb) {
    remote_cb_ = std::move(cb);
  }

  void on_station_changed(const Station& station,
                          std::string_view folder_name,
                          std::int64_t now_ms) {
    if (!cfg_.enabled || !cfg_.announce_station) {
      return;
    }
    const std::string text = format_announcement(
        cfg_.station_template, station, TrackMeta{}, folder_name);
    if (text.empty()) {
      return;
    }
    // Reset debounce state so the subsequent first track event does not get
    // collapsed into the station announcement.
    last_was_station_ = true;
    if (should_emit(text, now_ms)) {
      (void)dispatch_speech(text, now_ms);
    }
  }

  void on_track_changed(const Station& station,
                        const TrackMeta& track,
                        std::string_view folder_name,
                        std::int64_t now_ms) {
    if (!cfg_.enabled || !cfg_.announce_track) {
      return;
    }
    const std::string template_to_use =
        cfg_.track_template.empty() ? "{title}" : cfg_.track_template;
    const std::string text = format_announcement(
        template_to_use, station, track, folder_name);
    if (text.empty()) {
      return;
    }
    if (text == last_non_station_text_) {
      return;
    }
    last_non_station_text_ = text;
    if (should_emit(text, now_ms)) {
      (void)dispatch_speech(text, now_ms);
    }
  }

  bool speak_now(std::string_view text, std::int64_t now_ms) {
    const std::string cleaned = detail::collapse_whitespace(text);
    if (cleaned.empty()) {
      return false;
    }
    return dispatch_speech(cleaned, now_ms);
  }

  void stop() {
    backend::stop_native();
    speaking_ = false;
    speaking_until_ms_ = 0;
  }

  bool is_speaking(std::int64_t now_ms) const noexcept {
    if (!speaking_) {
      return false;
    }
    return now_ms < speaking_until_ms_;
  }

  std::string last_spoken() const {
    return last_spoken_;
  }

 private:
  bool quiet_hours_active(std::int64_t now_ms) const {
    if (!cfg_.quiet_hours_enabled) {
      return false;
    }
    const std::time_t secs =
        static_cast<std::time_t>(now_ms / 1000LL);
    const std::tm* local_tm = std::localtime(&secs);
    if (!local_tm) {
      return false;
    }
    return is_in_quiet_hours(cfg_.quiet_start, cfg_.quiet_end,
                             local_tm->tm_hour, local_tm->tm_min);
  }

  double estimate_duration_sec(std::string_view text) const {
    const double chars = static_cast<double>(detail::utf8_codepoint_count(text));
    const double rate = cfg_.rate > 0.05 ? cfg_.rate : 1.0;
    // Average TTS speech pace ~ 14 characters per second at normal rate.
    const double secs = (chars / 14.0) / rate + 0.35;
    return std::clamp(secs, 0.5, 30.0);
  }

  bool should_emit(std::string_view text, std::int64_t now_ms) const {
    if (text.empty() || quiet_hours_active(now_ms)) {
      return false;
    }
    if (now_ms < debounce_until_ms_) {
      return false;
    }
    if (last_speak_ms_ > 0 &&
        now_ms - last_speak_ms_ <
            static_cast<std::int64_t>(std::max(0, cfg_.min_gap_ms))) {
      return false;
    }
    return true;
  }

  bool dispatch_speech(const std::string& text, std::int64_t now_ms) {
    const double est_sec = estimate_duration_sec(text);
    const std::int64_t est_ms = static_cast<std::int64_t>(est_sec * 1000.0);

    bool spoke = false;
    if (cfg_.backend == TtsBackendKind::remote_openai) {
      auto mp3_res = remote::fetch_openai_speech_mp3(cfg_, text);
      if (mp3_res && !mp3_res->empty()) {
        if (remote_cb_) {
          remote_cb_(*mp3_res, est_sec);
          spoke = true;
        } else {
          // Fall back to native if no remote audio playback callback is set.
          spoke = backend::speak_native(text, cfg_.rate, cfg_.volume);
        }
      } else {
        // Graceful fallback to system TTS on remote errors.
        spoke = backend::speak_native(text, cfg_.rate, cfg_.volume);
      }
    } else if (cfg_.backend == TtsBackendKind::system) {
      spoke = backend::speak_native(text, cfg_.rate, cfg_.volume);
    }

    if (spoke) {
      last_spoken_ = text;
      last_speak_ms_ = now_ms;
      debounce_until_ms_ = now_ms + std::max(0, cfg_.debounce_ms);
      speaking_ = true;
      speaking_until_ms_ = now_ms + est_ms;
    }
    return spoke;
  }

  TtsConfig cfg_{};
  RemoteAudioCallback remote_cb_{};
  std::string last_spoken_;
  std::string last_non_station_text_;
  bool last_was_station_ = false;
  bool speaking_ = false;
  std::int64_t speaking_until_ms_ = 0;
  std::int64_t last_speak_ms_ = 0;
  std::int64_t debounce_until_ms_ = 0;
};

}  // namespace pradio::tts
