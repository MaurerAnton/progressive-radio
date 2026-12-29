// SPDX-License-Identifier: AGPL-3.0-only
// pradio.tts.backend -- macOS speech backend using POSIX posix_spawn to call
// /usr/bin/say directly without shell interpolation.
module;

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

export module pradio.tts.backend;

import std;

namespace {

bool can_exec_say() {
  return access("/usr/bin/say", X_OK) == 0;
}

std::atomic<pid_t> g_say_pid{0};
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
    (void)g_say_pid.compare_exchange_strong(expected, 0);
  }).detach();
}

}  // namespace

export namespace pradio::tts::backend {

bool speak_native(std::string_view text, double rate, double volume) {
  (void)volume;
  if (text.empty() || !can_exec_say()) {
    return false;
  }
  std::lock_guard lock(g_tts_mutex);

  if (const pid_t prev = g_say_pid.exchange(0); prev > 0) {
    kill(prev, SIGTERM);
  }

  const int wpm = std::clamp(
      static_cast<int>(std::lround(180.0 * std::clamp(rate, 0.25, 3.0))), 90,
      420);
  const std::string text_str(text);

  std::vector<std::string> args = {"/usr/bin/say", "-r",
                                   std::to_string(wpm), "--", text_str};
  std::vector<char*> argv;
  argv.reserve(args.size() + 1);
  for (std::string& a : args) {
    argv.push_back(a.data());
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
  const int rc = posix_spawn(&pid, "/usr/bin/say", &actions, nullptr,
                             argv.data(), environ);
  if (devnull >= 0) {
    close(devnull);
  }
  posix_spawn_file_actions_destroy(&actions);
  if (rc != 0) {
    return false;
  }
  g_say_pid.store(pid);
  reap_pid_async(pid);
  return true;
}

void stop_native() {
  std::lock_guard lock(g_tts_mutex);
  if (const pid_t prev = g_say_pid.exchange(0); prev > 0) {
    kill(prev, SIGTERM);
  }
}

bool is_native_available() {
  return can_exec_say();
}

}  // namespace pradio::tts::backend
