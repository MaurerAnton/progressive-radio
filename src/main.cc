// SPDX-License-Identifier: AGPL-3.0-only
// Progressive Radio entry point shared across desktop, Android, and browser
// hosts. The program tree lives in static storage because Android's
// NativeActivity runs on a smaller thread stack than the scene needs.
import std;
import skiff.platform.window;
import skiff.platform.events;
import pradio.platform.kept;
import pradio.platform.drawn;
import pradio.app.program;

// Defined by window_host.cc (SDL3 window) or browser_host.cc (DOM mirror).
int pradio_run(pradio::app::program& app, const skiff::platform::window::options& how,
               const skiff::platform::events::kinds& kinds);

int pradio_main() {
  const skiff::platform::events::kinds kinds;
  static std::optional<pradio::app::program> held;
  pradio::app::program& app = held.emplace();
  const skiff::platform::window::options how{
      .title = "Progressive Radio",
      .width = 430,
      .height = 860,
      .software = !pradio::platform::gpu_available(),
      .programs = pradio::platform::gpu_program_cache_dir()};
  return pradio_run(app, how, kinds);
}
