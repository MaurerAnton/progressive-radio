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
                  app::req::PlayStation{.station_id = st.id, .manual = true},
                  is_playing ? "Playing" : "Play",
                  is_playing ? p.accent : p.button_bg,
                  p.button_hover,
                  is_playing ? p.window_bg : p.text_primary,
                  icons::play(),
                  36.0f,
                  16.0f),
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
    this->setGap(10.0f);
    fStack.crossAlign = skiff::scene::align::kMiddle;
    this->apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {12.0f, 14.0f, 12.0f, 14.0f},
        .cornerRadius = 14.0f,
        .background = is_playing ? p.card_elevated : p.card_bg,
        .border = skiff::scene::Border{is_playing ? p.accent : p.divider, 1.0f},
    });
  }

  void forEachChild(auto&& f) {
    f(info_);
    f(play_btn_);
    f(remove_btn_);
  }

private:
  struct InfoCol : public skiff::nodes::Stack {
    InfoCol(std::string name, std::string meta, bool is_playing, const theme::Paints& p)
        : n(std::move(name), metrics::kFontBody, is_playing ? p.accent : p.text_primary, true, true),
          m(std::move(meta), metrics::kFontCaption, p.text_secondary, false, true) {
      this->setGap(3.0f);
      this->apply({.autoSize = skiff::scene::axes::kY, .grow = skiff::scene::axes::kX});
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
                        v.paints.button_hover,
                        v.settings.uniqueness.active_folder_id == v.selected_folder_id
                            ? v.paints.window_bg
                            : v.paints.text_primary,
                        icons::sparkles(),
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
        empty_note_("No stations in this folder yet. Add from Explore or import an M3U playlist.",
                    metrics::kFontBody,
                    v.paints.text_muted,
                    false,
                    false) {
    this->setGap(metrics::kSpaceMd);
    this->apply({
        .fillX = true,
        .autoSize = skiff::scene::axes::kY,
        .padding = {metrics::kSpaceMd, metrics::kSpaceMd, metrics::kSpaceLg, metrics::kSpaceMd},
    });

    folders_row_.setHorizontal();
    folders_row_.setGap(8.0f);
    folders_row_.fStack.wrap = true;
    folders_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});

    for (const auto& folder : v.library.folders) {
      const bool sel = (folder.id == v.selected_folder_id);
      const bool is_sw = (folder.id == v.settings.uniqueness.active_folder_id);
      std::string label = folder.name + " (" + std::to_string(folder.station_ids.size()) + ")";
      if (is_sw) label += " *";
      folder_chips_.emplace_back(queue,
                                 app::req::SelectFolder{.folder_id = folder.id},
                                 std::move(label),
                                 sel ? v.paints.accent : v.paints.card_elevated,
                                 v.paints.button_hover,
                                 sel ? v.paints.window_bg : v.paints.text_primary,
                                 icons::folder(),
                                 38.0f,
                                 16.0f);
    }
    folders_row_.items = &folder_chips_;

    actions_row_.setHorizontal();
    actions_row_.setGap(8.0f);
    actions_row_.fStack.wrap = true;
    actions_row_.apply({.fillX = true, .autoSize = skiff::scene::axes::kY});
    actions_row_.a = &set_switch_btn_;
    actions_row_.b = &import_btn_;
    actions_row_.c = &export_btn_;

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
            const bool playing = v.current_station && v.current_station->id == st.id &&
                                 v.playback_state == PlaybackState::playing;
            cards_.emplace_back(queue, st, selected->id, playing, v.paints);
            break;
          }
        }
      }
    }
    empty_note_.setVisible(cards_.empty());
  }

  void forEachChild(auto&& f) {
    f(heading_);
    f(subtitle_);
    f(folders_row_);
    f(actions_row_);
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
    ActionPill* a = nullptr;
    ActionPill* b = nullptr;
    ActionPill* c = nullptr;
    void forEachChild(auto&& f) {
      f(*a);
      f(*b);
      f(*c);
    }
  };

  TextLabel heading_;
  TextLabel subtitle_;
  std::vector<ActionPill> folder_chips_;
  FolderRow folders_row_;
  ActionPill set_switch_btn_;
  ActionPill import_btn_;
  ActionPill export_btn_;
  ActionsRow actions_row_;
  TextLabel empty_note_;
  std::vector<StationCard> cards_;
};

}  // namespace pradio::ui
