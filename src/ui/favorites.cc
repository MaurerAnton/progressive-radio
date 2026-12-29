// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.ui:favorites;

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

class StationCard : public skiff::nodes::Stack {
public:
  StationCard(app::RequestQueue* queue,
              const Station& st,
              const std::string& folder_id,
              bool is_playing,
              const theme::Paints& p)
      : info_(st.name,
              std::format("{} {} kbps{}",
                          st.codec.empty() ? "Stream" : st.codec,
                          st.bitrate,
                          st.country.empty() ? std::string{} : " - " + st.country),
              is_playing,
              p),
        play_btn_(queue,
                  is_playing ? app::Request{app::req::StopPlayback{}}
                             : app::Request{app::req::PlayStation{.station_id = st.id, .manual = true}},
                  is_playing ? "Stop" : "Play",
                  is_playing ? p.accent : p.button_bg,
                  is_playing ? p.accent_hover : p.button_hover,
                  is_playing ? p.on_accent : p.text_primary,
                  is_playing ? icons::stop() : icons::play(),
                  36.0f,
                  16.0f,
                  86.0f),
        up_btn_(queue,
                app::req::MoveStationInFolder{.folder_id = folder_id, .station_id = st.id, .delta = -1},
                "Up",
                p.button_bg,
                p.button_hover,
                p.text_primary,
                std::nullopt,
                36.0f,
                14.0f),
        down_btn_(queue,
                  app::req::MoveStationInFolder{.folder_id = folder_id, .station_id = st.id, .delta = 1},
                  "Down",
                  p.button_bg,
                  p.button_hover,
                  p.text_primary,
                  std::nullopt,
                  36.0f,
                  14.0f),
        edit_btn_(queue,
                  app::req::ToggleFolderForm{.show_new_folder = false,
                                             .show_add_station = false,
                                             .show_rename_folder = false,
                                             .edit_station_id = st.id},
                  "Edit",
                  p.button_bg,
                  p.button_hover,
                  p.text_primary,
                  std::nullopt,
                  36.0f,
                  14.0f),
        remove_btn_(queue,
                    app::req::RemoveStationFromFolder{.station_id = st.id, .folder_id = folder_id},
                    "Remove",
                    p.button_bg,
                    p.button_hover,
                    p.danger,
                    icons::trash(),
                    36.0f,
                    16.0f) {
    this->setHorizontal();
    this->setGap(8.0f);
    this->fStack.wrap = true;
    fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec spec;
    spec.fillX = true;
    spec.autoSize = skiff::scene::axes::kY;
    spec.padding = {12.0f, 14.0f, 12.0f, 14.0f};
    spec.cornerRadius = 14.0f;
    spec.background = is_playing ? p.card_elevated : p.card_bg;
    spec.border = skiff::scene::Border{is_playing ? p.accent : p.divider, 1.0f};
    this->apply(spec);
  }

  void forEachChild(auto&& f) {
    f(info_);
    f(play_btn_);
    f(up_btn_);
    f(down_btn_);
    f(edit_btn_);
    f(remove_btn_);
  }

private:
  struct InfoCol : public skiff::nodes::Stack {
    InfoCol(std::string name, std::string meta, bool is_playing, const theme::Paints& p)
        : n(std::move(name), metrics::kFontBody, is_playing ? p.accent : p.text_primary, true, true),
          m(std::move(meta), metrics::kFontCaption, p.text_secondary, false, true) {
      this->setGap(3.0f);
      skiff::scene::Spec spec;
      spec.autoSize = skiff::scene::axes::kY;
      spec.grow = skiff::scene::axes::kX;
      this->apply(spec);
    }
    TextLabel n;
    TextLabel m;
    void forEachChild(auto&& f) {
      f(n);
      f(m);
    }
  };
  InfoCol info_;
  ActionPill play_btn_;
  ActionPill up_btn_;
  ActionPill down_btn_;
  ActionPill edit_btn_;
  ActionPill remove_btn_;
};

class FavoritesPage : public skiff::nodes::Stack {
public:
  FavoritesPage(app::RequestQueue* queue, const ViewState& v)
      : heading_("Favorites & Folders", metrics::kFontTitle, v.paints.text_primary, true, true),
        subtitle_(std::format("Smart Switch watches folder: {}", active_switch_folder_name(v)),
                  metrics::kFontCaption,
                  v.paints.text_secondary,
                  false,
                  true),
        set_switch_btn_(queue,
                        app::req::SetActiveSwitchFolder{.folder_id = v.selected_folder_id},
                        v.settings.uniqueness.active_folder_id == v.selected_folder_id
                            ? "Active Smart Switch Folder"
                            : "Use For Smart Switch",
                        v.settings.uniqueness.active_folder_id == v.selected_folder_id
                            ? v.paints.unique_badge
                            : v.paints.button_bg,
                        v.settings.uniqueness.active_folder_id == v.selected_folder_id
                            ? v.paints.unique_badge
                            : v.paints.button_hover,
                        v.settings.uniqueness.active_folder_id == v.selected_folder_id
                            ? v.paints.on_accent_soft
                            : v.paints.text_primary,
                        icons::sparkles(),
                        38.0f,
                        16.0f),
        new_folder_btn_(queue,
                        app::req::ToggleFolderForm{.show_new_folder = !v.show_new_folder_form,
                                                   .show_add_station = false},
                        v.show_new_folder_form ? "New Folder..." : "+ New Folder",
                        v.show_new_folder_form ? v.paints.accent_soft : v.paints.button_bg,
                        v.show_new_folder_form ? v.paints.accent_soft : v.paints.button_hover,
                        v.show_new_folder_form ? v.paints.on_accent_soft : v.paints.text_primary,
                        icons::folder(),
                        38.0f,
                        16.0f),
        add_stream_btn_(queue,
                        app::req::ToggleFolderForm{.show_new_folder = false,
                                                   .show_add_station = !v.show_add_station_form},
                        v.show_add_station_form ? "Add Stream..." : "+ Add Stream",
                        v.show_add_station_form ? v.paints.accent_soft : v.paints.button_bg,
                        v.show_add_station_form ? v.paints.accent_soft : v.paints.button_hover,
                        v.show_add_station_form ? v.paints.on_accent_soft : v.paints.text_primary,
                        icons::plus(),
                        38.0f,
                        16.0f),
        rename_folder_btn_(queue,
                           app::req::ToggleFolderForm{.show_new_folder = false,
                                                      .show_add_station = false,
                                                      .show_rename_folder = !v.show_rename_folder_form},
                           v.show_rename_folder_form ? "Rename..." : "Rename Folder",
                           v.show_rename_folder_form ? v.paints.accent_soft : v.paints.button_bg,
                           v.show_rename_folder_form ? v.paints.accent_soft : v.paints.button_hover,
                           v.show_rename_folder_form ? v.paints.on_accent_soft : v.paints.text_primary,
                           icons::folder(),
                           38.0f,
                           16.0f),
        delete_folder_btn_(queue,
                           app::req::DeleteFolder{.folder_id = v.selected_folder_id},
                           "Delete Folder",
                           v.paints.button_bg,
                           v.paints.button_hover,
                           v.paints.danger,
                           icons::trash(),
                           38.0f,
                           16.0f),
        import_btn_(queue,
                    app::req::ImportPlaylistDialog{},
                    "Import M3U/PLS",
                    v.paints.button_bg,
                    v.paints.button_hover,
                    v.paints.text_primary,
                    icons::plus(),
                    38.0f,
                    16.0f),
        export_btn_(queue,
                    app::req::ExportPlaylistDialog{},
                    "Export M3U",
                    v.paints.button_bg,
                    v.paints.button_hover,
                    v.paints.text_primary,
                    icons::folder(),
                    38.0f,
                    16.0f),
        recent_title_("Recently Played", metrics::kFontLabel, v.paints.text_secondary, true, true),
        clear_recent_btn_(queue,
                          app::req::ClearRecentStations{},
                          "Clear Recent",
                          v.paints.button_bg,
                          v.paints.button_hover,
                          v.paints.danger,
                          icons::trash(),
                          30.0f,
                          14.0f),
        filter_note_(v.favorites_query.empty()
                         ? std::string{}
                         : std::format("Library filter: \"{}\"", v.favorites_query),
                     metrics::kFontCaption,
                     v.paints.accent,
                     true,
                     true),
        empty_note_(v.favorites_query.empty()
                        ? "No stations in this folder yet. Tap + Add Stream, import an M3U playlist, or save stations from Explore."
                        : "No saved stations match your filter.",
                    metrics::kFontBody,
                    v.paints.text_muted,
                    false,
                    false) {
    this->setGap(metrics::kSpaceMd);
    skiff::scene::Spec page_spec;
    page_spec.fillX = true;
    page_spec.autoSize = skiff::scene::axes::kY;
    page_spec.padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd};
    this->apply(page_spec);

    folders_row_.setHorizontal();
    folders_row_.setGap(8.0f);
    folders_row_.fStack.wrap = true;
    skiff::scene::Spec folders_spec;
    folders_spec.fillX = true;
    folders_spec.autoSize = skiff::scene::axes::kY;
    folders_row_.apply(folders_spec);

    for (const auto& folder : v.library.folders) {
      const bool sel = (folder.id == v.selected_folder_id);
      const bool is_sw = (folder.id == v.settings.uniqueness.active_folder_id);
      std::string label = folder.name + " (" + std::to_string(folder.station_ids.size()) + ")";
      if (is_sw) label += " *";
      folder_chips_.emplace_back(queue,
                                 app::req::SelectFolder{.folder_id = folder.id},
                                 std::move(label),
                                 sel ? v.paints.accent : v.paints.card_elevated,
                                 sel ? v.paints.accent_hover : v.paints.button_hover,
                                 sel ? v.paints.on_accent : v.paints.text_primary,
                                 icons::folder(),
                                 38.0f,
                                 16.0f);
    }
    folders_row_.items = &folder_chips_;

    actions_row_.setHorizontal();
    actions_row_.setGap(8.0f);
    actions_row_.fStack.wrap = true;
    actions_row_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec actions_spec;
    actions_spec.fillX = true;
    actions_spec.autoSize = skiff::scene::axes::kY;
    actions_row_.apply(actions_spec);
    actions_row_.items = {&set_switch_btn_, &new_folder_btn_, &rename_folder_btn_,
                          &add_stream_btn_, &import_btn_, &export_btn_};
    if (v.library.folders.size() > 1u) {
      actions_row_.items.push_back(&delete_folder_btn_);
    }

    recent_header_.setHorizontal();
    recent_header_.setGap(8.0f);
    recent_header_.fStack.crossAlign = skiff::scene::align::kMiddle;
    skiff::scene::Spec rh_spec;
    rh_spec.fillX = true;
    rh_spec.autoSize = skiff::scene::axes::kY;
    recent_header_.apply(rh_spec);
    recent_header_.title = &recent_title_;
    recent_header_.clear_btn = &clear_recent_btn_;

    recent_row_.setHorizontal();
    recent_row_.setGap(8.0f);
    recent_row_.fStack.wrap = true;
    skiff::scene::Spec rr_spec;
    rr_spec.fillX = true;
    rr_spec.autoSize = skiff::scene::axes::kY;
    recent_row_.apply(rr_spec);
    has_recent_ = !v.library.recent_stations.empty();
    has_filter_ = !v.favorites_query.empty();
    if (has_recent_) {
      recent_chips_.reserve(v.library.recent_stations.size());
      for (const auto& rs : v.library.recent_stations) {
        const bool active_st =
            v.current_station && v.current_station->id == rs.id &&
            (v.playback_state == PlaybackState::playing ||
             v.playback_state == PlaybackState::connecting ||
             v.playback_state == PlaybackState::buffering);
        recent_chips_.emplace_back(queue,
                                   app::req::PlayRecentStation{.station_id = rs.id},
                                   rs.name.empty() ? rs.stream_url : rs.name,
                                   active_st ? v.paints.accent : v.paints.card_elevated,
                                   active_st ? v.paints.accent_hover : v.paints.button_hover,
                                   active_st ? v.paints.on_accent : v.paints.text_primary,
                                   icons::play(),
                                   34.0f,
                                   16.0f);
      }
      recent_row_.items = &recent_chips_;
    }

    const bool active_state =
        (v.playback_state == PlaybackState::playing ||
         v.playback_state == PlaybackState::connecting ||
         v.playback_state == PlaybackState::buffering);

    if (has_filter_) {
      // Search across the entire saved library so any station is found instantly.
      for (const auto& st : v.library.saved_stations) {
        if (!station_matches_query(st, v.favorites_query)) continue;
        std::string owner_folder = v.selected_folder_id;
        for (const auto& f : v.library.folders) {
          if (std::ranges::find(f.station_ids, st.id) != f.station_ids.end()) {
            owner_folder = f.id;
            break;
          }
        }
        const bool playing = v.current_station && v.current_station->id == st.id && active_state;
        cards_.emplace_back(queue, st, owner_folder, playing, v.paints);
      }
    } else {
      const FavoriteFolder* selected = nullptr;
      for (const auto& f : v.library.folders) {
        if (f.id == v.selected_folder_id) {
          selected = &f;
          break;
        }
      }
      if (selected != nullptr) {
        cards_.reserve(selected->station_ids.size());
        for (const auto& sid : selected->station_ids) {
          for (const auto& st : v.library.saved_stations) {
            if (st.id == sid) {
              const bool playing = v.current_station && v.current_station->id == st.id && active_state;
              cards_.emplace_back(queue, st, selected->id, playing, v.paints);
              break;
            }
          }
        }
      }
    }
    empty_note_.setVisible(cards_.empty());
  }

  void forEachChild(auto&& f) {
    f(heading_);
    f(subtitle_);
    if (has_recent_) {
      f(recent_header_);
      f(recent_row_);
    }
    f(folders_row_);
    f(actions_row_);
    if (has_filter_) {
      f(filter_note_);
    }
    if (cards_.empty()) {
      f(empty_note_);
    } else {
      for (auto& c : cards_) f(c);
    }
  }

private:
  [[nodiscard]] static std::string active_switch_folder_name(const ViewState& v) {
    for (const auto& f : v.library.folders) {
      if (f.id == v.settings.uniqueness.active_folder_id) return f.name;
    }
    return v.settings.uniqueness.active_folder_id;
  }

  struct FolderRow : public skiff::nodes::Stack {
    std::vector<ActionPill>* items = nullptr;
    void forEachChild(auto&& f) {
      if (items) {
        for (auto& it : *items) f(it);
      }
    }
  };
  struct ActionsRow : public skiff::nodes::Stack {
    std::vector<ActionPill*> items;
    void forEachChild(auto&& f) {
      for (auto* it : items) f(*it);
    }
  };

  struct RecentHeaderRow : public skiff::nodes::Stack {
    TextLabel* title = nullptr;
    ActionPill* clear_btn = nullptr;
    void forEachChild(auto&& f) {
      if (title) f(*title);
      if (clear_btn) f(*clear_btn);
    }
  };

  TextLabel heading_;
  TextLabel subtitle_;
  std::vector<ActionPill> folder_chips_;
  FolderRow folders_row_;
  ActionPill set_switch_btn_;
  ActionPill new_folder_btn_;
  ActionPill add_stream_btn_;
  ActionPill rename_folder_btn_;
  ActionPill delete_folder_btn_;
  ActionPill import_btn_;
  ActionPill export_btn_;
  ActionsRow actions_row_;
  TextLabel recent_title_;
  ActionPill clear_recent_btn_;
  RecentHeaderRow recent_header_;
  std::vector<ActionPill> recent_chips_;
  FolderRow recent_row_;
  bool has_recent_ = false;
  TextLabel filter_note_;
  bool has_filter_ = false;
  TextLabel empty_note_;
  std::vector<StationCard> cards_;
};

}  // namespace pradio::ui
