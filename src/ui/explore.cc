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
                         !st.country.empty()
                             ? st.country
                             : (!st.country_code.empty() ? st.country_code : std::string("Global")),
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
      : heading_("Explore Radio", metrics::kFontTitle, v.paints.text_primary, true, true),
        subtitle_("Community station directory via radio-browser.info mirrors "
                  "(69k+ stations, 235 countries, 633 languages)",
                  metrics::kFontCaption,
                  v.paints.text_secondary,
                  false,
                  false),
        status_note_(build_status_text(v),
                     metrics::kFontCaption,
                     build_status_colour(v),
                     false,
                     false),
        countries_section_("Countries", v.paints),
        languages_section_("Languages", v.paints),
        tags_section_("Tags", v.paints) {
    this->setGap(metrics::kSpaceMd);
    skiff::scene::Spec page_spec;
    page_spec.fillX = true;
    page_spec.autoSize = skiff::scene::axes::kY;
    page_spec.padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd};
    this->apply(page_spec);

    auto make_search_req = [&](std::string tag,
                               std::string country,
                               std::string country_code,
                               std::string language) -> app::req::SearchDirectory {
      app::req::SearchDirectory r;
      r.query = v.explore_query;
      r.tag = std::move(tag);
      r.country = std::move(country);
      r.country_code = std::move(country_code);
      r.language = std::move(language);
      r.order = "votes";
      r.offset = 0;
      r.limit = 40;
      r.append = false;
      return r;
    };

    configure_wrap_row(top_row_);
    action_btns_.reserve(5);

    const bool is_topvote =
        (v.active_explore_filter.empty() || v.active_explore_filter == "topvote");
    const bool is_trending = (v.active_explore_filter == "topclick");
    action_btns_.emplace_back(queue,
                              app::req::LoadTopVoted{},
                              "Top Voted",
                              is_topvote ? v.paints.accent : v.paints.button_bg,
                              is_topvote ? v.paints.accent_hover : v.paints.button_hover,
                              is_topvote ? v.paints.on_accent : v.paints.text_primary,
                              icons::heart(),
                              36.0f,
                              16.0f);
    action_btns_.emplace_back(queue,
                              app::req::LoadTopClicked{},
                              "Trending",
                              is_trending ? v.paints.accent : v.paints.button_bg,
                              is_trending ? v.paints.accent_hover : v.paints.button_hover,
                              is_trending ? v.paints.on_accent : v.paints.text_primary,
                              icons::explore(),
                              36.0f,
                              16.0f);

    const std::string sync_label =
        v.catalog_syncing
            ? (v.catalog_progress > 0
                   ? std::format("Syncing {}...", v.catalog_progress)
                   : std::string("Syncing catalog..."))
            : std::string("Sync Catalog");
    action_btns_.emplace_back(queue,
                              app::req::RefreshCatalog{},
                              sync_label,
                              v.catalog_syncing ? v.paints.accent : v.paints.button_bg,
                              v.catalog_syncing ? v.paints.accent_hover : v.paints.button_hover,
                              v.catalog_syncing ? v.paints.on_accent : v.paints.text_primary,
                              icons::radio(),
                              36.0f,
                              16.0f);

    const bool has_active_filter = !v.explore_query.empty() || !v.explore_tag.empty() ||
                                   !v.explore_country.empty() || !v.explore_country_code.empty() ||
                                   !v.explore_language.empty();
    if (has_active_filter) {
      app::req::SearchDirectory clear_req;
      clear_req.order = "votes";
      clear_req.offset = 0;
      clear_req.limit = 40;
      clear_req.append = false;
      action_btns_.emplace_back(queue,
                                std::move(clear_req),
                                "Clear Filters",
                                v.paints.button_bg,
                                v.paints.button_hover,
                                v.paints.text_primary,
                                std::nullopt,
                                36.0f,
                                16.0f);
    }
    top_row_.items = &action_btns_;

    country_btns_.reserve(8);
    std::size_t country_count = 0;
    for (const auto& c : v.directory_countries) {
      if (country_count >= 8) break;
      if (c.station_count <= 0 || c.name.empty()) continue;
      const bool active =
          (!c.iso_code.empty() && v.explore_country_code == c.iso_code) ||
          (!v.explore_country.empty() && v.explore_country == c.name);
      std::string next_country = active ? std::string{} : c.name;
      std::string next_code = active ? std::string{} : c.iso_code;
      country_btns_.emplace_back(queue,
                                 make_search_req(std::string(v.explore_tag),
                                                 std::move(next_country),
                                                 std::move(next_code),
                                                 std::string(v.explore_language)),
                                 std::format("{} ({})", c.name, c.station_count),
                                 active ? v.paints.accent_soft : v.paints.card_elevated,
                                 active ? v.paints.accent_soft : v.paints.button_hover,
                                 active ? v.paints.on_accent_soft : v.paints.text_primary,
                                 std::nullopt,
                                 34.0f,
                                 16.0f);
      ++country_count;
    }
    countries_section_.pills.items = &country_btns_;

    language_btns_.reserve(8);
    std::size_t language_count = 0;
    const std::string active_language_lower = to_lower_ascii(v.explore_language);
    for (const auto& lang : v.directory_languages) {
      if (language_count >= 8) break;
      if (lang.station_count <= 0 || lang.name.empty()) continue;
      const bool active = !active_language_lower.empty() &&
                          to_lower_ascii(lang.name) == active_language_lower;
      std::string next_language = active ? std::string{} : lang.name;
      language_btns_.emplace_back(queue,
                                  make_search_req(std::string(v.explore_tag),
                                                  std::string(v.explore_country),
                                                  std::string(v.explore_country_code),
                                                  std::move(next_language)),
                                  std::format("{} ({})", lang.name, lang.station_count),
                                  active ? v.paints.accent_soft : v.paints.card_elevated,
                                  active ? v.paints.accent_soft : v.paints.button_hover,
                                  active ? v.paints.on_accent_soft : v.paints.text_primary,
                                  std::nullopt,
                                  34.0f,
                                  16.0f);
      ++language_count;
    }
    languages_section_.pills.items = &language_btns_;

    tag_btns_.reserve(8);
    const std::string active_tag_lower = to_lower_ascii(v.explore_tag);
    if (!v.directory_tags.empty()) {
      std::size_t tag_count = 0;
      for (const auto& tag : v.directory_tags) {
        if (tag_count >= 8) break;
        if (tag.station_count <= 0 || tag.name.empty()) continue;
        if (tag.name.front() == '#' || tag.name.front() == '"') continue;
        const bool active = !active_tag_lower.empty() &&
                            to_lower_ascii(tag.name) == active_tag_lower;
        std::string next_tag = active ? std::string{} : tag.name;
        tag_btns_.emplace_back(queue,
                               make_search_req(std::move(next_tag),
                                               std::string(v.explore_country),
                                               std::string(v.explore_country_code),
                                               std::string(v.explore_language)),
                               std::format("{} ({})", tag.name, tag.station_count),
                               active ? v.paints.accent_soft : v.paints.card_elevated,
                               active ? v.paints.accent_soft : v.paints.button_hover,
                               active ? v.paints.on_accent_soft : v.paints.text_primary,
                               std::nullopt,
                               34.0f,
                               16.0f);
        ++tag_count;
      }
    } else {
      constexpr std::array<std::string_view, 8> kTags = {
          "jazz", "rock", "pop", "news", "classical", "electronic", "lofi", "ambient",
      };
      for (const auto tag : kTags) {
        const bool active = !active_tag_lower.empty() && active_tag_lower == tag;
        std::string next_tag = active ? std::string{} : std::string(tag);
        tag_btns_.emplace_back(queue,
                               make_search_req(std::move(next_tag),
                                               std::string(v.explore_country),
                                               std::string(v.explore_country_code),
                                               std::string(v.explore_language)),
                               std::string(tag),
                               active ? v.paints.accent_soft : v.paints.card_elevated,
                               active ? v.paints.accent_soft : v.paints.button_hover,
                               active ? v.paints.on_accent_soft : v.paints.text_primary,
                               std::nullopt,
                               34.0f,
                               16.0f);
      }
    }
    tags_section_.pills.items = &tag_btns_;

    rows_.reserve(v.directory_results.size());
    for (const auto& st : v.directory_results) {
      rows_.emplace_back(queue, st, v.selected_folder_id, v.paints);
    }

    if (v.directory_has_more) {
      app::req::SearchDirectory more;
      more.query = v.explore_query;
      more.tag = v.explore_tag;
      more.country = v.explore_country;
      more.country_code = v.explore_country_code;
      more.language = v.explore_language;
      more.order = "votes";
      more.offset = static_cast<std::int32_t>(v.directory_results.size());
      more.limit = 40;
      more.append = true;
      load_more_btn_ = std::make_unique<ActionPill>(queue,
                                                    std::move(more),
                                                    "Load More (+40)",
                                                    v.paints.card_elevated,
                                                    v.paints.button_hover,
                                                    v.paints.text_primary,
                                                    icons::plus(),
                                                    36.0f,
                                                    16.0f);
    }
  }

  void forEachChild(auto&& f) {
    f(heading_);
    f(subtitle_);
    f(top_row_);
    if (!country_btns_.empty()) {
      f(countries_section_);
    }
    if (!language_btns_.empty()) {
      f(languages_section_);
    }
    if (!tag_btns_.empty()) {
      f(tags_section_);
    }
    f(status_note_);
    for (auto& r : rows_) f(r);
    if (load_more_btn_) f(*load_more_btn_);
  }

private:
  [[nodiscard]] static std::string build_status_text(const ViewState& v) {
    if (v.directory_loading) {
      return "Loading stations from radio-browser.info...";
    }
    if (!v.directory_error.empty()) {
      return "Error: " + v.directory_error;
    }
    if (v.catalog_syncing) {
      return std::format("Syncing full catalog ({} stations)... Showing {} station(s)",
                         v.catalog_progress,
                         v.directory_results.size());
    }
    if (!v.catalog_error.empty() && v.catalog_stations.empty()) {
      return std::format("Catalog sync failed: {} | {} station(s) listed",
                         v.catalog_error,
                         v.directory_results.size());
    }
    if (!v.catalog_stations.empty()) {
      return std::format("Showing {} station(s) (local catalog: {} stations)",
                         v.directory_results.size(),
                         v.catalog_stations.size());
    }
    return std::format("{} station(s) listed", v.directory_results.size());
  }

  [[nodiscard]] static skia::SkColor build_status_colour(const ViewState& v) {
    if (!v.directory_error.empty()) {
      return v.paints.danger;
    }
    if (v.catalog_syncing) {
      return v.paints.accent;
    }
    if (!v.catalog_error.empty() && v.catalog_stations.empty()) {
      return v.paints.danger;
    }
    return v.paints.text_secondary;
  }

  struct PillWrap : public skiff::nodes::Stack {
    std::vector<ActionPill>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto& it : *items) f(it);
      }
    }
  };

  struct FacetSection : public skiff::nodes::Stack {
    FacetSection(std::string title, const theme::Paints& p)
        : label(std::move(title), metrics::kFontCaption, p.text_muted, true, true) {
      this->setGap(6.0f);
      skiff::scene::Spec section_spec;
      section_spec.fillX = true;
      section_spec.autoSize = skiff::scene::axes::kY;
      this->apply(section_spec);

      pills.setHorizontal();
      pills.setGap(8.0f);
      pills.fStack.wrap = true;
      pills.fStack.crossAlign = skiff::scene::align::kMiddle;
      skiff::scene::Spec pills_spec;
      pills_spec.fillX = true;
      pills_spec.autoSize = skiff::scene::axes::kY;
      pills.apply(pills_spec);
    }

    void forEachChild(auto&& f) {
      f(label);
      f(pills);
    }

    TextLabel label;
    PillWrap pills;
  };

  static void configure_wrap_row(PillWrap& row) {
    row.setHorizontal();
    row.setGap(8.0f);
    row.fStack.wrap = true;
    row.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    row.apply(spec);
  }

  TextLabel heading_;
  TextLabel subtitle_;
  TextLabel status_note_;
  FacetSection countries_section_;
  FacetSection languages_section_;
  FacetSection tags_section_;
  std::vector<ActionPill> action_btns_;
  PillWrap top_row_;
  std::vector<ActionPill> country_btns_;
  std::vector<ActionPill> language_btns_;
  std::vector<ActionPill> tag_btns_;
  std::vector<DirectoryRow> rows_;
  std::unique_ptr<ActionPill> load_more_btn_;
};

}  // namespace pradio::ui
