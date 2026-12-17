// SPDX-License-Identifier: AGPL-3.0-only
module;
#if defined(__ANDROID__)
#include <android/log.h>
#endif
export module pradio.app.program;

import std;
import skia;
import skiff.scene;
import skiff.paint;
import skiff.bind;
import skiff.model;
import skiff.platform.events;
import skiff.platform.dialogs;
import pradio.app.faces;
import pradio.app.controller;
import pradio.ui;

export namespace pradio::app {

struct no_root {};
struct no_reactions {};

struct program {
  skiff::platform::dialogs::dialogs system_dialogs;
  Controller controller;
  skiff::model::Model<no_root, no_reactions> bound_;
  skiff::scene::detail::PlainPaint paint;
  unsigned frames_ = 0u;
  bool face_fallback_checked_ = false;
  std::chrono::steady_clock::time_point opened_ = std::chrono::steady_clock::now();

  using faces = pradio::app::faces;

  program() { controller.set_dialogs(&system_dialogs); }

  [[nodiscard]] ui::WindowScene& window() noexcept { return controller.window(); }
  [[nodiscard]] skiff::scene::detail::PlainPaint& painting() noexcept { return paint; }
  [[nodiscard]] int interface_scale() const noexcept { return controller.interface_scale(); }
  [[nodiscard]] double wake_in() const noexcept { return controller.next_wake_ms(); }

  void keep_a_face() {
    if (face_fallback_checked_) return;
    skia::SkFont* font = skiff::paint::defaultFont();
    if (font == nullptr) return;
    face_fallback_checked_ = true;
    if (font->getTypeface() != nullptr) return;
    const auto mgr = skia::SkFontMgr_New_Custom_Directory("");
    if (mgr == nullptr) return;
    if (skia::Sp<skia::SkTypeface> face = mgr->matchFamilyStyle(nullptr, skia::SkFontStyle())) {
      font->setTypeface(std::move(face));
    }
  }

  void files_given(std::vector<std::string> paths, bool) {
    controller.import_files(std::move(paths));
  }

  void save_path_chosen(std::string path) {
    controller.export_to_path(std::move(path));
  }

  void backgrounded() { controller.on_backgrounded(); }
  void closing() { controller.shutdown(); }

  void before_frame() {
#if defined(__ANDROID__)
    if (frames_ == 0u) {
      const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - opened_)
                          .count();
      __android_log_print(ANDROID_LOG_INFO, "progressive-radio", "first frame at %d ms",
                          static_cast<int>(ms));
    }
    ++frames_;
#endif
    keep_a_face();
    const auto& bounds = controller.window().root().fState.fBounds;
    if (bounds.width() > 1.0f && bounds.height() > 1.0f) {
      controller.resized(bounds.width(), bounds.height());
    }
    for (const skiff::scene::Path& way : std::exchange(skiff::scene::hostWork().pressed, {})) {
      skiff::bind::press(controller.window().root(), bound_, way);
    }
    const bool kb_open =
        skiff::scene::hostWork().typing || skiff::scene::hostWork().keyboardTaken > 1.0f;
    controller.set_keyboard_open(kb_open);
    controller.tick();
    if (controller.consume_clear_focus_request()) {
      controller.window().clearFocus();
      controller.set_keyboard_open(false);
    }
  }
};

}  // namespace pradio::app
