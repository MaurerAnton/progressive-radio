// SPDX-License-Identifier: AGPL-3.0-only
// Progressive Radio browser host: delegates to skiff's DOM mirror runner
// (skiff.platform.browser).
import std;
import skiff.platform.window;
import skiff.platform.events;
import skiff.platform.browser;
import pradio.app.program;

extern "C" __attribute__((used)) void skiff_web_event(unsigned, const char*, const char*) {}

int pradio_run(pradio::app::program& app, const skiff::platform::window::options& how,
               const skiff::platform::events::kinds& kinds) {
  return skiff::platform::browser::run(app, how, kinds);
}
