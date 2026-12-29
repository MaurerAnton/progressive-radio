// SPDX-License-Identifier: AGPL-3.0-only
// pradio.tts.backend -- Freedesktop Speech Dispatcher client using a direct
// POSIX Unix-domain socket (SSIP protocol) with safe posix_spawn fallback
// to spd-say or espeak-ng (direct argv execution, zero shell invocation).
module;

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

export module pradio.tts.backend;

import std;

namespace {

constexpr std::string_view kClientName = "progressive-radio";

// Resolve the Speech Dispatcher Unix socket path.
std::string find_speechd_socket() {
  if (const char* env_sock = std::getenv("SPEECHD_SOCKET");
      env_sock && env_sock[0] != '\0') {
    return std::string(env_sock);
  }
  if (const char* xdg = std::getenv("XDG_RUNTIME_DIR");
      xdg && xdg[0] != '\0') {
    return std::string(xdg) + "/speech-dispatcher/speechd.sock";
  }
  const uid_t uid = getuid();
  return "/run/user/" + std::to_string(static_cast<unsigned long>(uid)) +
         "/speech-dispatcher/speechd.sock";
}

bool write_all(int fd, std::string_view data) {
  std::size_t sent = 0;
  while (sent < data.size()) {
    const ssize_t n = write(fd, data.data() + sent, data.size() - sent);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    sent += static_cast<std::size_t>(n);
  }
  return true;
}

// Read lines until an SSIP final status line (first digit 2xx/3xx/4xx/5xx)
// is received or the short timeout expires.
std::string ssip_exchange(int fd, std::string_view command, int timeout_ms) {
  if (!write_all(fd, command)) {
    return {};
  }
  std::string response;
  char buf[512];
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (true) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
      break;
    }
    const auto remain_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
            .count();
    struct pollfd pfd {};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int pr = poll(
        &pfd, 1,
        static_cast<int>(std::max<long long>(1, static_cast<long long>(remain_ms))));
    if (pr < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (pr == 0) {
      break;
    }
    const ssize_t n = read(fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (n == 0) {
      break;
    }
    response.append(buf, static_cast<std::size_t>(n));
    // Detect SSIP final line: line[0] in '2'..'5' and line[3] == ' '.
    std::size_t line_start = 0;
    while (true) {
      const std::size_t nl = response.find('\n', line_start);
      if (nl == std::string::npos) {
        break;
      }
      const std::size_t len = nl - line_start;
      if (len >= 4 && response[line_start] >= '2' &&
          response[line_start] <= '5' && response[line_start + 3] == ' ') {
        return response;
      }
      line_start = nl + 1;
    }
  }
  return response;
}

int connect_speechd() {
  const std::string sock_path = find_speechd_socket();
  if (sock_path.empty() || sock_path.size() >= sizeof(sockaddr_un::sun_path)) {
    return -1;
  }
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return -1;
  }
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::memcpy(addr.sun_path, sock_path.c_str(), sock_path.size() + 1);
  if (connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) !=
      0) {
    close(fd);
    return -1;
  }
  return fd;
}

int& speechd_socket() {
  static int fd = -1;
  return fd;
}

void close_speechd_locked() {
  if (speechd_socket() >= 0) {
    close(speechd_socket());
    speechd_socket() = -1;
  }
}

bool ensure_speechd_locked() {
  if (speechd_socket() >= 0) {
    return true;
  }
  const int fd = connect_speechd();
  if (fd < 0) {
    return false;
  }
  // Read initial 200 greeting.
  const std::string greeting = ssip_exchange(fd, "", 1000);
  if (greeting.find("200") == std::string::npos &&
      greeting.find("2") == std::string::npos) {
    close(fd);
    return false;
  }
  const std::string client_cmd =
      std::format("SET self CLIENT_NAME {}\r\n", kClientName);
  const std::string resp = ssip_exchange(fd, client_cmd, 1000);
  if (resp.empty() || resp[0] != '2') {
    close(fd);
    return false;
  }
  speechd_socket() = fd;
  return true;
}

std::string escape_ssip_payload(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (char c : text) {
    if (c == '\r') {
      continue;
    }
    if (c == '\n') {
      out += "\r\n";
    } else {
      out.push_back(c);
    }
  }
  return out;
}

bool try_speechd_speak(std::string_view text, double rate, double volume) {
  if (text.empty()) {
    return false;
  }
  const int rate_setting = std::clamp(
      static_cast<int>(std::lround((rate - 1.0) * 50.0)), -100, 100);
  const int vol_setting = std::clamp(
      static_cast<int>(std::lround(volume * 100.0)), 0, 100);

  const std::string set_rate =
      std::format("SET self RATE {}\r\n", rate_setting);
  const std::string set_vol =
      std::format("SET self VOLUME {}\r\n", vol_setting);
  const std::string payload =
      "SAY\r\n" + escape_ssip_payload(text) + "\r\n.\r\n";

  if (!ensure_speechd_locked()) {
    return false;
  }
  int fd = speechd_socket();
  if (ssip_exchange(fd, set_rate, 1000).empty() ||
      ssip_exchange(fd, set_vol, 1000).empty()) {
    // Reconnect once and retry settings + speak.
    close_speechd_locked();
    if (!ensure_speechd_locked()) {
      return false;
    }
    fd = speechd_socket();
    (void)ssip_exchange(fd, set_rate, 1000);
    (void)ssip_exchange(fd, set_vol, 1000);
  }
  const std::string resp = ssip_exchange(fd, payload, 1500);
  if (resp.empty() || (resp[0] != '2' && resp[0] != '7')) {
    close_speechd_locked();
    return false;
  }
  return true;
}

bool can_exec_in_path(std::string_view name) {
  const char* path_env = std::getenv("PATH");
  if (!path_env || path_env[0] == '\0') {
    return false;
  }
  const std::string_view path_sv(path_env);
  std::size_t pos = 0;
  while (pos <= path_sv.size()) {
    const std::size_t sep = path_sv.find(':', pos);
    const std::string_view dir =
        (sep == std::string_view::npos)
            ? path_sv.substr(pos)
            : path_sv.substr(pos, sep - pos);
    if (!dir.empty()) {
      std::string candidate;
      candidate.reserve(dir.size() + 1 + name.size());
      candidate.append(dir);
      candidate.push_back('/');
      candidate.append(name);
      if (access(candidate.c_str(), X_OK) == 0) {
        return true;
      }
    }
    if (sep == std::string_view::npos) {
      break;
    }
    pos = sep + 1;
  }
  return false;
}

// Safe posix_spawn without shell.
bool spawn_process(const char* executable,
                   const std::vector<std::string>& args,
                   pid_t& out_pid) {
  std::vector<char*> argv;
  argv.reserve(args.size() + 1);
  for (const std::string& a : args) {
    argv.push_back(const_cast<char*>(a.c_str()));
  }
  argv.push_back(nullptr);

  posix_spawn_file_actions_t actions;
  if (posix_spawn_file_actions_init(&actions) != 0) {
    return false;
  }
  const int devnull = open("/dev/null", O_RDWR);
  if (devnull >= 0) {
    posix_spawn_file_actions_adddup2(&actions, devnull, STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, devnull, STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, devnull, STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, devnull);
  }

  pid_t pid = -1;
  const int rc = posix_spawnp(&pid, executable, &actions, nullptr, argv.data(),
                              environ);
  if (devnull >= 0) {
    close(devnull);
  }
  posix_spawn_file_actions_destroy(&actions);
  if (rc != 0) {
    return false;
  }
  out_pid = pid;
  return true;
}

std::atomic<pid_t> g_fallback_pid{0};
std::mutex g_tts_mutex;

void reap_pid_async(pid_t pid) {
  if (pid <= 0) {
    return;
  }
  std::thread([pid]() {
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    pid_t expected = pid;
    (void)g_fallback_pid.compare_exchange_strong(expected, 0);
  }).detach();
}

bool try_fallback_spawn(std::string_view text, double rate, double volume) {
  if (text.empty()) {
    return false;
  }
  const std::string text_str(text);

  // If a prior fallback process is still running, terminate it.
  if (const pid_t prev = g_fallback_pid.exchange(0); prev > 0) {
    kill(prev, SIGTERM);
  }

  const int spd_rate = std::clamp(
      static_cast<int>(std::lround((rate - 1.0) * 50.0)), -100, 100);
  const int spd_vol = std::clamp(
      static_cast<int>(std::lround((volume - 1.0) * 100.0)), -100, 0);
  const int espeak_speed = std::clamp(
      static_cast<int>(std::lround(175.0 * std::max(0.25, rate))), 80, 450);
  const int espeak_amp = std::clamp(
      static_cast<int>(std::lround(volume * 200.0)), 0, 200);

  pid_t pid = -1;
  if (spawn_process("spd-say",
                    {"spd-say", "-r", std::to_string(spd_rate), "-i",
                     std::to_string(spd_vol), "--", text_str},
                    pid)) {
    g_fallback_pid.store(pid);
    reap_pid_async(pid);
    return true;
  }
  if (spawn_process("espeak-ng",
                    {"espeak-ng", "-s", std::to_string(espeak_speed), "-a",
                     std::to_string(espeak_amp), "--", text_str},
                    pid)) {
    g_fallback_pid.store(pid);
    reap_pid_async(pid);
    return true;
  }
  if (spawn_process("espeak",
                    {"espeak", "-s", std::to_string(espeak_speed), "-a",
                     std::to_string(espeak_amp), "--", text_str},
                    pid)) {
    g_fallback_pid.store(pid);
    reap_pid_async(pid);
    return true;
  }
  return false;
}

}  // namespace

export namespace pradio::tts::backend {

bool speak_native(std::string_view text, double rate, double volume) {
  if (text.empty()) {
    return false;
  }
  std::lock_guard lock(g_tts_mutex);

  if (try_speechd_speak(text, rate, volume)) {
    return true;
  }
  return try_fallback_spawn(text, rate, volume);
}

void stop_native() {
  std::lock_guard lock(g_tts_mutex);

  if (speechd_socket() >= 0) {
    (void)ssip_exchange(speechd_socket(), "STOP\r\n", 1000);
  }
  if (const pid_t prev = g_fallback_pid.exchange(0); prev > 0) {
    kill(prev, SIGTERM);
  }
}

bool is_native_available() {
  std::lock_guard lock(g_tts_mutex);
  if (ensure_speechd_locked()) {
    return true;
  }
  return can_exec_in_path("spd-say") || can_exec_in_path("espeak-ng") ||
         can_exec_in_path("espeak");
}

}  // namespace pradio::tts::backend
