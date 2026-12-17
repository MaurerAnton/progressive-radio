// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:explore;

import std;
import skia;
import skiff.scene;
import skiff.nodes.flow;
import pradio.core;
import pradio.theme;
import pradio.app.requests;
import :metrics;
import :icons;
import :components;

export namespace pradio::ui {

class DirectoryRow : public skiff::nodes::Stack {
public:
  DirectoryRow(app::RequestQueue* queue,
               const Station& st,
               const std::string& target_folder_id,
               const theme::Paints& p)
      : col_(st.name,
             std::format("{} | {} kbps | {} | {} votes",
                         st.codec.empty() ? "Stream" : st.codec,
                         st.bitrate,
                         st.country.empty() ? "Global" : st.country,
                         st.votes),
             p),
        play_btn_(queue,
                  app::req::PlayDirectStation{.station = st, .add_to_active_folder = false},
                  "Play",
                  p.accent,
                  p.accent_hover,
                  p.on_accent,
                  icons::play(),
                  36.0f,
                  16.0f),
        add_btn_(queue,
                 app::req::AddStationToFolder{.station = st, .folder_id = target_folder_id},
                 "Save",
                 p.button_bg,
                 p.button_hover,
                 p.text_primary,
                 icons::plus(),
                 36.0f,
                 16.0f) {
    this->setHorizontal();
    this->setGap(10.0f);
    fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    spec.padding = {12.0f, 14.0f, 12.0f, 14.0f};
    spec.cornerRadius = 14.0f;
    spec.background = p.card_bg;
    spec.border = skiff::scene::Border{p.divider, 1.0f};
    this->apply(spec);
  }

  void forEachChild(auto&& f) {
    f(col_);
    f(play_btn_);
    f(add_btn_);
  }

private:
  struct Col : public skiff::nodes::Stack {
    Col(std::string title, std::string detail, const theme::Paints& p)
        : t(std::move(title), metrics::kFontBody, p.text_primary, true, true),
          d(std::move(detail), metrics::kFontCaption, p.text_secondary, false, true) {
      this->setGap(3.0f);
      skiff::scene::Spec spec;
      spec.autoSize = skiff::scene::axes::kY;
      spec.grow = skiff::scene::axes::kX;
      this->apply(spec);
    }
    TextLabel t;
    TextLabel d;
    void forEachChild(auto&& f) {
      f(t);
      f(d);
    }
  };
  Col col_;
  ActionPill play_btn_;
  ActionPill add_btn_;
};

class ExplorePage : public skiff::nodes::Stack {
public:
  ExplorePage(app::RequestQueue* queue, const ViewState& v)
      : heading_("Explore Stations", metrics::kFontTitle, v.paints.text_primary, true, true),
        subtitle_("Community station directory via radio-browser.info mirrors",
                  metrics::kFontCaption,
                  v.paints.text_secondary,
                  false,
                  true),
        status_note_(v.directory_loading
                         ? "Loading stations from radio-browser.info..."
                         : (!v.directory_error.empty()
                                ? "Error: " + v.directory_error
                                : std::format("{} station(s) listed", v.directory_results.size())),
                     metrics::kFontCaption,
                     v.directory_error.empty() ? v.paints.text_secondary : v.paints.danger,
                     false,
                     false) {
    this->setGap(metrics::kSpaceMd);
    skiff::scene::Spec page_spec;
    page_spec.fillX = true;
    page_spec.autoSize = skiff::scene::axes::kY;
    page_spec.padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd};
    this->apply(page_spec);

    chips_row_.setHorizontal();
    chips_row_.setGap(8.0f);
    chips_row_.fStack.wrap = true;
    skiff::scene::Spec chips_spec;
    chips_spec.fillX = true;
    chips_spec.autoSize = skiff::scene::axes::kY;
    chips_row_.apply(chips_spec);

    const bool is_topvote =
        (v.active_explore_filter.empty() || v.active_explore_filter == "topvote");
    const bool is_trending = (v.active_explore_filter == "topclick");
    chips_.emplace_back(queue,
                        app::req::LoadTopVoted{},
                        "Top Voted",
                        is_topvote ? v.paints.accent : v.paints.button_bg,
                        is_topvote ? v.paints.accent_hover : v.paints.button_hover,
                        is_topvote ? v.paints.on_accent : v.paints.text_primary,
                        icons::heart(),
                        36.0f,
                        16.0f);
    chips_.emplace_back(queue,
                        app::req::LoadTopClicked{},
                        "Trending",
                        is_trending ? v.paints.accent : v.paints.button_bg,
                        is_trending ? v.paints.accent_hover : v.paints.button_hover,
                        is_trending ? v.paints.on_accent : v.paints.text_primary,
                        icons::explore(),
                        36.0f,
                        16.0f);

    constexpr std::array<std::string_view, 7> kTags = {
        "electronic", "jazz", "ambient", "classical", "rock", "lofi", "news",
    };
    for (const auto tag : kTags) {
      const bool active = (v.explore_tag == tag);
      chips_.emplace_back(queue,
                          app::req::SearchDirectory{.query = v.explore_query, .tag = std::string(tag), .country = {}},
                          std::string(tag),
                          active ? v.paints.accent_soft : v.paints.card_elevated,
                          active ? v.paints.accent_soft : v.paints.button_hover,
                          active ? v.paints.on_accent_soft : v.paints.text_primary,
                          std::nullopt,
                          36.0f,
                          16.0f);
    }
    chips_row_.items = &chips_;

    rows_.reserve(v.directory_results.size());
    for (const auto& st : v.directory_results) {
      rows_.emplace_back(queue, st, v.selected_folder_id, v.paints);
    }
  }

  void forEachChild(auto&& f) {
    f(heading_);
    f(subtitle_);
    f(chips_row_);
    f(status_note_);
    for (auto& r : rows_) f(r);
  }

private:
  struct ChipsRow : public skiff::nodes::Stack {
    std::vector<ActionPill>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto& it : *items) f(it);
      }
    }
  };
  TextLabel heading_;
  TextLabel subtitle_;
  std::vector<ActionPill> chips_;
  ChipsRow chips_row_;
  TextLabel status_note_;
  std::vector<DirectoryRow> rows_;
};

}  // namespace pradio::ui
