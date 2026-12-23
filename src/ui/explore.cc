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
        codec_section_("Codec", v.paints),
        bitrate_section_("Bitrate", v.paints),
        votes_section_("Min Votes", v.paints),
        countries_section_("Countries", v.paints),
        languages_section_("Languages", v.paints),
        tags_section_("Tags", v.paints) {
    this->setGap(metrics::kSpaceMd);
    skiff::scene::Spec page_spec;
    page_spec.fillX = true;
    page_spec.autoSize = skiff::scene::axes::kY;
    page_spec.padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd};
    this->apply(page_spec);

    const std::string current_order =
        v.explore_order.empty() ? std::string("votes") : v.explore_order;

    auto make_search_req = [&](std::string tag,
                               std::string country,
                               std::string country_code,
                               std::string language,
                               std::string codec,
                               std::int32_t bitrate_min,
                               bool https_only,
                               std::string order,
                               std::int32_t offset = 0,
                               bool append = false) -> app::req::SearchDirectory {
      app::req::SearchDirectory r;
      r.query = v.explore_query;
      r.tag = std::move(tag);
      r.country = std::move(country);
      r.country_code = std::move(country_code);
      r.language = std::move(language);
      r.codec = std::move(codec);
      r.bitrate_min = bitrate_min;
      r.votes_min = v.explore_votes_min;
      r.https_only = https_only;
      r.order = order.empty() ? std::string("votes") : std::move(order);
      r.offset = offset;
      r.limit = 40;
      r.append = append;
      return r;
    };

    configure_wrap_row(top_row_);
    action_btns_.reserve(10);

    const bool is_topvote =
        (v.active_explore_filter.empty() || v.active_explore_filter == "topvote");
    const bool is_trending = (v.active_explore_filter == "topclick");
    const bool is_name_order = (current_order == "name");
    const bool is_bitrate_order = (current_order == "bitrate");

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
    action_btns_.emplace_back(
        queue,
        make_search_req(v.explore_tag,
                        v.explore_country,
                        v.explore_country_code,
                        v.explore_language,
                        v.explore_codec,
                        v.explore_bitrate_min,
                        v.explore_https_only,
                        "name"),
        "Name A-Z",
        is_name_order ? v.paints.accent : v.paints.button_bg,
        is_name_order ? v.paints.accent_hover : v.paints.button_hover,
        is_name_order ? v.paints.on_accent : v.paints.text_primary,
        std::nullopt,
        36.0f,
        16.0f);
    action_btns_.emplace_back(
        queue,
        make_search_req(v.explore_tag,
                        v.explore_country,
                        v.explore_country_code,
                        v.explore_language,
                        v.explore_codec,
                        v.explore_bitrate_min,
                        v.explore_https_only,
                        "bitrate"),
        "Bitrate High",
        is_bitrate_order ? v.paints.accent : v.paints.button_bg,
        is_bitrate_order ? v.paints.accent_hover : v.paints.button_hover,
        is_bitrate_order ? v.paints.on_accent : v.paints.text_primary,
        std::nullopt,
        36.0f,
        16.0f);
    {
      constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kMoreOrders = {{
          {"clickcount", "Most Clicked"},
          {"country", "Country A-Z"},
          {"language", "Language A-Z"},
          {"codec", "Codec A-Z"},
          {"random", "Surprise"},
      }};
      for (const auto& [order_key, label] : kMoreOrders) {
        const bool active = (current_order == order_key);
        action_btns_.emplace_back(
            queue,
            make_search_req(v.explore_tag,
                            v.explore_country,
                            v.explore_country_code,
                            v.explore_language,
                            v.explore_codec,
                            v.explore_bitrate_min,
                            v.explore_https_only,
                            std::string(order_key)),
            std::string(label),
            active ? v.paints.accent : v.paints.button_bg,
            active ? v.paints.accent_hover : v.paints.button_hover,
            active ? v.paints.on_accent : v.paints.text_primary,
            std::nullopt,
            36.0f,
            16.0f);
      }
    }
    action_btns_.emplace_back(
        queue,
        make_search_req(v.explore_tag,
                        v.explore_country,
                        v.explore_country_code,
                        v.explore_language,
                        v.explore_codec,
                        v.explore_bitrate_min,
                        !v.explore_https_only,
                        current_order),
        "HTTPS Only",
        v.explore_https_only ? v.paints.accent : v.paints.button_bg,
        v.explore_https_only ? v.paints.accent_hover : v.paints.button_hover,
        v.explore_https_only ? v.paints.on_accent : v.paints.text_primary,
        std::nullopt,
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

    const bool has_active_filter =
        !v.explore_query.empty() || !v.explore_tag.empty() ||
        !v.explore_country.empty() || !v.explore_country_code.empty() ||
        !v.explore_language.empty() || !v.explore_codec.empty() ||
        v.explore_bitrate_min > 0 || v.explore_votes_min > 0 || v.explore_https_only ||
        (!current_order.empty() && current_order != "votes");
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

    constexpr std::array<std::string_view, 7> kCodecs = {
        "", "MP3", "AAC", "AAC+", "OGG", "FLAC", "HLS",
    };
    codec_btns_.reserve(kCodecs.size());
    const std::string active_codec_lower = to_lower_ascii(v.explore_codec);
    for (const auto codec : kCodecs) {
      const bool is_all = codec.empty();
      const bool active = is_all ? active_codec_lower.empty()
                                 : (active_codec_lower == to_lower_ascii(codec));
      std::string next_codec = active ? std::string{} : std::string(codec);
      codec_btns_.emplace_back(
          queue,
          make_search_req(v.explore_tag,
                          v.explore_country,
                          v.explore_country_code,
                          v.explore_language,
                          std::move(next_codec),
                          v.explore_bitrate_min,
                          v.explore_https_only,
                          current_order),
          is_all ? std::string("All") : std::string(codec),
          active ? v.paints.accent_soft : v.paints.card_elevated,
          active ? v.paints.accent_soft : v.paints.button_hover,
          active ? v.paints.on_accent_soft : v.paints.text_primary,
          std::nullopt,
          34.0f,
          16.0f);
    }
    codec_section_.pills.items = &codec_btns_;

    constexpr std::array<std::pair<std::int32_t, std::string_view>, 5> kBitrates = {{
        {0, "Any"},
        {64, "64+"},
        {128, "128+"},
        {192, "192+"},
        {256, "256+ kbps"},
    }};
    bitrate_btns_.reserve(kBitrates.size());
    for (const auto& [threshold, label] : kBitrates) {
      const bool active = (threshold == 0) ? (v.explore_bitrate_min <= 0)
                                           : (v.explore_bitrate_min == threshold);
      const std::int32_t next_min = active ? 0 : threshold;
      bitrate_btns_.emplace_back(
          queue,
          make_search_req(v.explore_tag,
                          v.explore_country,
                          v.explore_country_code,
                          v.explore_language,
                          v.explore_codec,
                          next_min,
                          v.explore_https_only,
                          current_order),
          std::string(label),
          active ? v.paints.accent_soft : v.paints.card_elevated,
          active ? v.paints.accent_soft : v.paints.button_hover,
          active ? v.paints.on_accent_soft : v.paints.text_primary,
          std::nullopt,
          34.0f,
          16.0f);
    }
    bitrate_section_.pills.items = &bitrate_btns_;

    constexpr std::array<std::pair<std::int32_t, std::string_view>, 5> kVotes = {{
        {0, "Any"},
        {50, "50+"},
        {200, "200+"},
        {500, "500+"},
        {1000, "1000+"},
    }};
    votes_btns_.reserve(kVotes.size());
    for (const auto& [threshold, label] : kVotes) {
      const bool active = (threshold == 0) ? (v.explore_votes_min <= 0)
                                           : (v.explore_votes_min == threshold);
      auto r = make_search_req(v.explore_tag,
                               v.explore_country,
                               v.explore_country_code,
                               v.explore_language,
                               v.explore_codec,
                               v.explore_bitrate_min,
                               v.explore_https_only,
                               current_order);
      r.votes_min = active ? 0 : threshold;
      votes_btns_.emplace_back(
          queue,
          std::move(r),
          std::string(label),
          active ? v.paints.accent_soft : v.paints.card_elevated,
          active ? v.paints.accent_soft : v.paints.button_hover,
          active ? v.paints.on_accent_soft : v.paints.text_primary,
          std::nullopt,
          34.0f,
          16.0f);
    }
    votes_section_.pills.items = &votes_btns_;

    constexpr std::size_t kCollapsedFacetLimit = 12;

    struct CountryEntry {
      const DirectoryCountry* country = nullptr;
      bool active = false;
    };
    std::vector<CountryEntry> country_entries;
    country_entries.reserve(v.directory_countries.size());
    const std::string active_country_lower = to_lower_ascii(v.explore_country);
    const std::string active_cc_lower = to_lower_ascii(v.explore_country_code);
    for (const auto& c : v.directory_countries) {
      if (c.station_count <= 0 || c.name.empty()) continue;
      const bool active =
          (!c.iso_code.empty() && !active_cc_lower.empty() &&
           to_lower_ascii(c.iso_code) == active_cc_lower) ||
          (!active_country_lower.empty() &&
           to_lower_ascii(c.name) == active_country_lower);
      country_entries.push_back(CountryEntry{&c, active});
    }

    std::vector<const CountryEntry*> visible_countries;
    if (v.explore_expand_countries) {
      visible_countries.reserve(country_entries.size());
      for (const auto& e : country_entries) visible_countries.push_back(&e);
    }

    country_btns_.reserve(visible_countries.size());
    for (const CountryEntry* e : visible_countries) {
      const DirectoryCountry& c = *e->country;
      const bool active = e->active;
      std::string next_country = active ? std::string{} : c.name;
      std::string next_code = active ? std::string{} : c.iso_code;
      country_btns_.emplace_back(
          queue,
          make_search_req(std::string(v.explore_tag),
                          std::move(next_country),
                          std::move(next_code),
                          std::string(v.explore_language),
                          std::string(v.explore_codec),
                          v.explore_bitrate_min,
                          v.explore_https_only,
                          current_order),
          std::format("{} ({})", c.name, c.station_count),
          active ? v.paints.accent_soft : v.paints.card_elevated,
          active ? v.paints.accent_soft : v.paints.button_hover,
          active ? v.paints.on_accent_soft : v.paints.text_primary,
          std::nullopt,
          34.0f,
          16.0f);
    }
    countries_section_.pills.items = &country_btns_;
    {
      const std::string active_label =
          !v.explore_country.empty() ? v.explore_country
          : (!v.explore_country_code.empty() ? v.explore_country_code : std::string{});
      const std::string toggle_label =
          v.explore_expand_countries
              ? (active_label.empty() ? std::string("Hide countries")
                                      : "Country: " + active_label + " (hide)")
              : (active_label.empty()
                     ? std::format("Select country ({})", country_entries.size())
                     : "Country: " + active_label);
      countries_section_.header.toggle = std::make_unique<ActionPill>(
          queue,
          app::req::ToggleExploreFacet{.section = "countries",
                                       .expanded = !v.explore_expand_countries},
          toggle_label,
          v.paints.button_bg,
          v.paints.button_hover,
          v.paints.text_primary,
          std::nullopt,
          30.0f,
          14.0f);
    }

    struct FacetEntry {
      const DirectoryFacet* facet = nullptr;
      bool active = false;
    };
    std::vector<FacetEntry> language_entries;
    language_entries.reserve(v.directory_languages.size());
    const std::string active_language_lower = to_lower_ascii(v.explore_language);
    for (const auto& lang : v.directory_languages) {
      if (lang.station_count <= 0 || lang.name.empty()) continue;
      const bool active = !active_language_lower.empty() &&
                          to_lower_ascii(lang.name) == active_language_lower;
      language_entries.push_back(FacetEntry{&lang, active});
    }

    std::vector<const FacetEntry*> visible_languages;
    if (v.explore_expand_languages) {
      visible_languages.reserve(language_entries.size());
      for (const auto& e : language_entries) visible_languages.push_back(&e);
    }

    language_btns_.reserve(visible_languages.size());
    for (const FacetEntry* e : visible_languages) {
      const DirectoryFacet& lang = *e->facet;
      const bool active = e->active;
      std::string next_language = active ? std::string{} : lang.name;
      language_btns_.emplace_back(
          queue,
          make_search_req(std::string(v.explore_tag),
                          std::string(v.explore_country),
                          std::string(v.explore_country_code),
                          std::move(next_language),
                          std::string(v.explore_codec),
                          v.explore_bitrate_min,
                          v.explore_https_only,
                          current_order),
          std::format("{} ({})", lang.name, lang.station_count),
          active ? v.paints.accent_soft : v.paints.card_elevated,
          active ? v.paints.accent_soft : v.paints.button_hover,
          active ? v.paints.on_accent_soft : v.paints.text_primary,
          std::nullopt,
          34.0f,
          16.0f);
    }
    languages_section_.pills.items = &language_btns_;
    {
      const std::string toggle_label =
          v.explore_expand_languages
              ? (v.explore_language.empty() ? std::string("Hide languages")
                                            : "Language: " + v.explore_language + " (hide)")
              : (v.explore_language.empty()
                     ? std::format("Select language ({})", language_entries.size())
                     : "Language: " + v.explore_language);
      languages_section_.header.toggle = std::make_unique<ActionPill>(
          queue,
          app::req::ToggleExploreFacet{.section = "languages",
                                       .expanded = !v.explore_expand_languages},
          toggle_label,
          v.paints.button_bg,
          v.paints.button_hover,
          v.paints.text_primary,
          std::nullopt,
          30.0f,
          14.0f);
    }

    std::vector<FacetEntry> tag_entries;
    tag_entries.reserve(v.directory_tags.size());
    const std::string active_tag_lower = to_lower_ascii(v.explore_tag);
    for (const auto& tag : v.directory_tags) {
      if (tag.station_count <= 0 || tag.name.empty()) continue;
      const bool active = !active_tag_lower.empty() &&
                          to_lower_ascii(tag.name) == active_tag_lower;
      tag_entries.push_back(FacetEntry{&tag, active});
    }

    if (!tag_entries.empty()) {
      std::vector<const FacetEntry*> visible_tags;
      if (v.explore_expand_tags) {
        visible_tags.reserve(tag_entries.size());
        for (const auto& e : tag_entries) visible_tags.push_back(&e);
      }
      tag_btns_.reserve(visible_tags.size());
      for (const FacetEntry* e : visible_tags) {
        const DirectoryFacet& tag = *e->facet;
        const bool active = e->active;
        std::string next_tag = active ? std::string{} : tag.name;
        tag_btns_.emplace_back(
            queue,
            make_search_req(std::move(next_tag),
                            std::string(v.explore_country),
                            std::string(v.explore_country_code),
                            std::string(v.explore_language),
                            std::string(v.explore_codec),
                            v.explore_bitrate_min,
                            v.explore_https_only,
                            current_order),
            std::format("{} ({})", tag.name, tag.station_count),
            active ? v.paints.accent_soft : v.paints.card_elevated,
            active ? v.paints.accent_soft : v.paints.button_hover,
            active ? v.paints.on_accent_soft : v.paints.text_primary,
            std::nullopt,
            34.0f,
            16.0f);
      }
      tags_section_.pills.items = &tag_btns_;
      const std::string toggle_label =
          v.explore_expand_tags
              ? (v.explore_tag.empty() ? std::string("Hide tags")
                                       : "Tag: " + v.explore_tag + " (hide)")
              : (v.explore_tag.empty()
                     ? std::format("Select tag ({})", tag_entries.size())
                     : "Tag: " + v.explore_tag);
      tags_section_.header.toggle = std::make_unique<ActionPill>(
          queue,
          app::req::ToggleExploreFacet{.section = "tags",
                                       .expanded = !v.explore_expand_tags},
          toggle_label,
          v.paints.button_bg,
          v.paints.button_hover,
          v.paints.text_primary,
          std::nullopt,
          30.0f,
          14.0f);
    } else {
      constexpr std::array<std::string_view, 8> kTags = {
          "jazz", "rock", "pop", "news", "classical", "electronic", "lofi", "ambient",
      };
      if (v.explore_expand_tags) {
      tag_btns_.reserve(kTags.size());
      for (const auto tag : kTags) {
        const bool active = !active_tag_lower.empty() && active_tag_lower == tag;
        std::string next_tag = active ? std::string{} : std::string(tag);
        tag_btns_.emplace_back(
            queue,
            make_search_req(std::move(next_tag),
                            std::string(v.explore_country),
                            std::string(v.explore_country_code),
                            std::string(v.explore_language),
                            std::string(v.explore_codec),
                            v.explore_bitrate_min,
                            v.explore_https_only,
                            current_order),
            std::string(tag),
            active ? v.paints.accent_soft : v.paints.card_elevated,
            active ? v.paints.accent_soft : v.paints.button_hover,
            active ? v.paints.on_accent_soft : v.paints.text_primary,
            std::nullopt,
            34.0f,
            16.0f);
      }
      tags_section_.pills.items = &tag_btns_;
      }
      const std::string toggle_label =
          v.explore_expand_tags
              ? (v.explore_tag.empty() ? std::string("Hide tags")
                                       : "Tag: " + v.explore_tag + " (hide)")
              : (v.explore_tag.empty()
                     ? std::format("Select tag ({})", kTags.size())
                     : "Tag: " + v.explore_tag);
      tags_section_.header.toggle = std::make_unique<ActionPill>(
          queue,
          app::req::ToggleExploreFacet{.section = "tags",
                                       .expanded = !v.explore_expand_tags},
          toggle_label,
          v.paints.button_bg,
          v.paints.button_hover,
          v.paints.text_primary,
          std::nullopt,
          30.0f,
          14.0f);
    }

    rows_.reserve(v.directory_results.size());
    for (const auto& st : v.directory_results) {
      rows_.emplace_back(queue, st, v.selected_folder_id, v.paints);
    }

    if (v.directory_has_more) {
      load_more_btn_ = std::make_unique<ActionPill>(
          queue,
          make_search_req(v.explore_tag,
                          v.explore_country,
                          v.explore_country_code,
                          v.explore_language,
                          v.explore_codec,
                          v.explore_bitrate_min,
                          v.explore_https_only,
                          current_order,
                          static_cast<std::int32_t>(v.directory_results.size()),
                          true),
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
    f(codec_section_);
    f(bitrate_section_);
    f(votes_section_);
    f(countries_section_);
    f(languages_section_);
    f(tags_section_);
    f(status_note_);
    for (auto& r : rows_) f(r);
    if (load_more_btn_) f(*load_more_btn_);
  }

private:
  [[nodiscard]] static int active_filter_count(const ViewState& v) {
    int count = 0;
    if (!v.explore_query.empty()) ++count;
    if (!v.explore_tag.empty()) ++count;
    if (!v.explore_country.empty() || !v.explore_country_code.empty()) ++count;
    if (!v.explore_language.empty()) ++count;
    if (!v.explore_codec.empty()) ++count;
    if (v.explore_bitrate_min > 0) ++count;
    if (v.explore_votes_min > 0) ++count;
    if (v.explore_https_only) ++count;
    return count;
  }

  [[nodiscard]] static std::string build_status_text(const ViewState& v) {
    const int active_filters = active_filter_count(v);
    if (v.directory_loading) {
      return active_filters > 0
                 ? std::format("Loading stations from radio-browser.info ({} active filter(s))...",
                               active_filters)
                 : std::string("Loading stations from radio-browser.info...");
    }
    if (!v.directory_error.empty()) {
      return "Error: " + v.directory_error;
    }
    if (v.catalog_syncing) {
      return std::format(
          "Syncing full catalog ({} stations)... Showing {} station(s) | {} filter(s) active",
          v.catalog_progress,
          v.directory_results.size(),
          active_filters);
    }
    if (!v.catalog_error.empty() && v.catalog_stations.empty()) {
      return std::format(
          "Catalog sync failed: {} | {} station(s) listed | {} filter(s) active",
          v.catalog_error,
          v.directory_results.size(),
          active_filters);
    }
    if (!v.catalog_stations.empty()) {
      return std::format(
          "Showing {} station(s) | {} filter(s) active | local catalog: {} stations",
          v.directory_results.size(),
          active_filters,
          v.catalog_stations.size());
    }
    return std::format("{} station(s) listed | {} filter(s) active",
                       v.directory_results.size(),
                       active_filters);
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

  struct FacetHeader : public skiff::nodes::Stack {
    explicit FacetHeader(std::string title, const theme::Paints& p)
        : label(std::move(title), metrics::kFontCaption, p.text_muted, true, true) {
      this->setHorizontal();
      this->setGap(8.0f);
      fStack.wrap = true;
      fStack.crossAlign = skiff::scene::align::kMiddle;
      skiff::scene::Spec spec;
      spec.fillX = true;
      spec.autoSize = skiff::scene::axes::kY;
      this->apply(spec);
    }

    void forEachChild(auto&& f) {
      f(label);
      if (toggle) f(*toggle);
    }

    TextLabel label;
    std::unique_ptr<ActionPill> toggle;
  };

  struct FacetSection : public skiff::nodes::Stack {
    FacetSection(std::string title, const theme::Paints& p)
        : header(std::move(title), p) {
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
      f(header);
      f(pills);
    }

    FacetHeader header;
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
  FacetSection codec_section_;
  FacetSection bitrate_section_;
  FacetSection votes_section_;
  FacetSection countries_section_;
  FacetSection languages_section_;
  FacetSection tags_section_;
  std::vector<ActionPill> action_btns_;
  PillWrap top_row_;
  std::vector<ActionPill> codec_btns_;
  std::vector<ActionPill> bitrate_btns_;
  std::vector<ActionPill> votes_btns_;
  std::vector<ActionPill> country_btns_;
  std::vector<ActionPill> language_btns_;
  std::vector<ActionPill> tag_btns_;
  std::vector<DirectoryRow> rows_;
  std::unique_ptr<ActionPill> load_more_btn_;
};

}  // namespace pradio::ui
