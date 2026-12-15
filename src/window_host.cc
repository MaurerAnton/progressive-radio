// SPDX-License-Identifier: AGPL-3.0-only
// Progressive Radio native window host: delegates to skiff's SDL3/Skia window
// runner (skiff.platform.window).
import std;
import skiff.platform.window;
import skiff.platform.events;
import pradio.app.program;

int pradio_run(pradio::app::program& app, const skiff::platform::window::options& how,
               const skiff::platform::events::kinds& kinds) {
  return skiff::platform::window::run(app, how, kinds);
}
