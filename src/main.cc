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
  struct reset_program {
    std::optional<pradio::app::program>& storage;
    ~reset_program() { storage.reset(); }
  } program_lifetime{held};
  pradio::app::program& app = held.emplace();
  skiff::platform::window::options how{
      .title = "Progressive Radio",
      .width = 430,
      .height = 860,
      .software = !pradio::platform::gpu_available(),
      .programs = pradio::platform::gpu_program_cache_dir()};
#if defined(__ANDROID__)
  // Avoid scanning Android's /system/fonts synchronously on startup; the
  // embedded Open Sans faces in pradio::app::faces are loaded directly from
  // memory.
  if (const char* fonts_dir = std::getenv("PRADIO_FONTS_DIR");
      fonts_dir != nullptr && fonts_dir[0] != '\0') {
    how.fonts = fonts_dir;
  } else {
    how.fonts.clear();
  }
#endif
  return pradio_run(app, how, kinds);
}
