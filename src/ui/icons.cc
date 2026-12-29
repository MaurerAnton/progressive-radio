// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:icons;

import std;
import skiff.nodes.icon;

export namespace pradio::ui::icons {

namespace mark = skiff::nodes::mark;
namespace step = skiff::nodes::path_step;
using skiff::nodes::IconShape;
using skiff::nodes::Mark;

[[nodiscard]] inline IconShape radio() {
  IconShape s;
  s.marks.push_back(Mark{mark::rect{-9.0f, -3.0f, 9.0f, 7.0f, 3.0f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{-6.0f, -3.0f, 5.0f, -9.0f}, 1.8f, false});
  s.marks.push_back(Mark{mark::circle{-4.0f, 2.0f, 2.2f}, 1.6f, false});
  s.marks.push_back(Mark{mark::line{1.5f, 0.5f, 5.5f, 0.5f}, 1.6f, false});
  s.marks.push_back(Mark{mark::line{1.5f, 3.5f, 5.5f, 3.5f}, 1.6f, false});
  return s;
}

[[nodiscard]] inline IconShape play() {
  IconShape s;
  s.marks.push_back(Mark{
      mark::path{{
          step::move{-5.0f, -7.0f},
          step::line{7.0f, 0.0f},
          step::line{-5.0f, 7.0f},
          step::close{},
      }},
      1.8f,
      true,
  });
  return s;
}

[[nodiscard]] inline IconShape stop() {
  IconShape s;
  s.marks.push_back(Mark{mark::rect{-6.0f, -6.0f, 6.0f, 6.0f, 2.0f}, 1.8f, true});
  return s;
}

[[nodiscard]] inline IconShape next_unique() {
  IconShape s;
  s.marks.push_back(Mark{
      mark::path{{
          step::move{-7.0f, -6.0f},
          step::line{2.0f, 0.0f},
          step::line{-7.0f, 6.0f},
          step::close{},
      }},
      1.6f,
      true,
  });
  s.marks.push_back(Mark{mark::line{5.5f, -6.0f, 5.5f, 6.0f}, 2.2f, false});
  return s;
}

[[nodiscard]] inline IconShape previous() {
  IconShape s;
  s.marks.push_back(Mark{mark::line{-5.5f, -6.0f, -5.5f, 6.0f}, 2.2f, false});
  s.marks.push_back(Mark{
      mark::path{{
          step::move{7.0f, -6.0f},
          step::line{-2.0f, 0.0f},
          step::line{7.0f, 6.0f},
          step::close{},
      }},
      1.6f,
      true,
  });
  return s;
}

[[nodiscard]] inline IconShape shuffle() {
  IconShape s;
  s.marks.push_back(Mark{mark::line{-7.5f, -4.5f, 7.0f, 4.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{-7.5f, 4.5f, 7.0f, -4.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{4.0f, -6.5f, 7.5f, -4.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{4.0f, 6.5f, 7.5f, 4.5f}, 1.8f, false});
  return s;
}

[[nodiscard]] inline IconShape heart() {
  IconShape s;
  s.marks.push_back(Mark{
      mark::path{{
          step::move{0.0f, 7.0f},
          step::line{-7.5f, -0.5f},
          step::line{-4.5f, -6.0f},
          step::line{0.0f, -2.5f},
          step::line{4.5f, -6.0f},
          step::line{7.5f, -0.5f},
          step::close{},
      }},
      1.8f,
      false,
  });
  return s;
}

[[nodiscard]] inline IconShape folder() {
  IconShape s;
  s.marks.push_back(Mark{
      mark::path{{
          step::move{-9.0f, -6.5f},
          step::line{-2.0f, -6.5f},
          step::line{0.0f, -4.0f},
          step::line{9.0f, -4.0f},
          step::line{9.0f, 6.5f},
          step::line{-9.0f, 6.5f},
          step::close{},
      }},
      1.8f,
      false,
  });
  return s;
}

[[nodiscard]] inline IconShape explore() {
  IconShape s;
  s.marks.push_back(Mark{mark::circle{0.0f, 0.0f, 8.5f}, 1.8f, false});
  s.marks.push_back(Mark{
      mark::path{{
          step::move{4.0f, -4.0f},
          step::line{1.2f, 1.2f},
          step::line{-4.0f, 4.0f},
          step::line{-1.2f, -1.2f},
          step::close{},
      }},
      1.6f,
      true,
  });
  return s;
}

[[nodiscard]] inline IconShape sparkles() {
  IconShape s;
  s.marks.push_back(Mark{mark::line{0.0f, -8.5f, 0.0f, 8.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{-8.5f, 0.0f, 8.5f, 0.0f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{-4.5f, -4.5f, 4.5f, 4.5f}, 1.4f, false});
  s.marks.push_back(Mark{mark::line{4.5f, -4.5f, -4.5f, 4.5f}, 1.4f, false});
  return s;
}

[[nodiscard]] inline IconShape speaker() {
  IconShape s;
  s.marks.push_back(Mark{
      mark::path{{
          step::move{-8.0f, -3.0f},
          step::line{-4.0f, -3.0f},
          step::line{1.0f, -7.0f},
          step::line{1.0f, 7.0f},
          step::line{-4.0f, 3.0f},
          step::line{-8.0f, 3.0f},
          step::close{},
      }},
      1.7f,
      false,
  });
  s.marks.push_back(Mark{mark::arc{1.5f, -5.0f, 7.5f, 5.0f, -55.0f, 110.0f}, 1.7f, false});
  return s;
}

[[nodiscard]] inline IconShape settings() {
  IconShape s;
  s.marks.push_back(Mark{mark::circle{0.0f, 0.0f, 3.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::circle{0.0f, 0.0f, 7.5f}, 1.8f, false});
  return s;
}

[[nodiscard]] inline IconShape check() {
  IconShape s;
  s.marks.push_back(Mark{mark::line{-6.5f, 0.5f, -1.5f, 5.5f}, 2.0f, false});
  s.marks.push_back(Mark{mark::line{-1.5f, 5.5f, 7.0f, -5.0f}, 2.0f, false});
  return s;
}

[[nodiscard]] inline IconShape pin() {
  IconShape s;
  s.marks.push_back(Mark{mark::circle{0.0f, -3.0f, 4.0f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{0.0f, 1.0f, 0.0f, 8.0f}, 1.8f, false});
  return s;
}

[[nodiscard]] inline IconShape timer() {
  IconShape s;
  s.marks.push_back(Mark{mark::circle{0.0f, 1.0f, 7.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{0.0f, 1.0f, 0.0f, -3.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{0.0f, 1.0f, 3.5f, 2.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{-3.0f, -8.0f, 3.0f, -8.0f}, 1.8f, false});
  return s;
}

[[nodiscard]] inline IconShape plus() {
  IconShape s;
  s.marks.push_back(Mark{mark::line{-6.5f, 0.0f, 6.5f, 0.0f}, 2.0f, false});
  s.marks.push_back(Mark{mark::line{0.0f, -6.5f, 0.0f, 6.5f}, 2.0f, false});
  return s;
}

[[nodiscard]] inline IconShape trash() {
  IconShape s;
  s.marks.push_back(Mark{mark::line{-7.0f, -5.0f, 7.0f, -5.0f}, 1.8f, false});
  s.marks.push_back(Mark{mark::rect{-5.5f, -5.0f, 5.5f, 7.5f, 1.5f}, 1.8f, false});
  s.marks.push_back(Mark{mark::line{-2.5f, -8.0f, 2.5f, -8.0f}, 1.8f, false});
  return s;
}

}  // namespace pradio::ui::icons
