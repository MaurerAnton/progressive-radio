// SPDX-License-Identifier: AGPL-3.0-only
export module pradio.app.requests;

import std;
import pradio.core;

export namespace pradio::app {

namespace req {

struct PlayStation {
  std::string station_id;
  bool manual = true;
};

struct PlayDirectStation {
  Station station;
  bool add_to_active_folder = false;
};

struct StopPlayback {};
struct PrevStation {};
struct NextStation {};
struct ShuffleStation {};
struct ToggleMute {};
struct SetVolume {
  double volume = 0.85;
};
struct AdjustVolume {
  double delta = 0.05;
};
struct SetVolumeMode {
  VolumeControlMode mode = VolumeControlMode::system;
};
struct ToggleFolderForm {
  bool show_new_folder = false;
  bool show_add_station = false;
  bool show_rename_folder = false;
  std::string edit_station_id;
};
struct RenameFolder {
  std::string folder_id;
  std::string new_name;
};
struct EditStation {
  std::string station_id;
  std::string name;
  std::string stream_url;
};
struct MoveStationInFolder {
  std::string folder_id;
  std::string station_id;
  std::int32_t delta = 0;  // -1 up, +1 down
};
struct CopyCurrentTrackInfo {};
struct AdjustAlarmDraft {
  std::int32_t delta_hour = 0;
  std::int32_t delta_minute = 0;
  std::uint32_t weekdays_mask = 0xFFFFFFFFu;  // 0xFFFFFFFF = keep unchanged
};
struct AddAlarm {
  AlarmItem alarm;
};
struct ToggleAlarm {
  std::string alarm_id;
  bool enabled = true;
};
struct DeleteAlarm {
  std::string alarm_id;
};
struct SnoozeAlarm {};
struct DismissAlarm {};
struct AdjustSchedRecDraft {
  std::int32_t delta_hour = 0;
  std::int32_t delta_minute = 0;
  std::int32_t duration_sec = -1;  // -1 = keep unchanged
  std::uint32_t weekdays_mask = 0xFFFFFFFFu;
};
struct AddScheduledRecording {
  ScheduledRecordingItem item;
};
struct ToggleScheduledRecording {
  std::string id;
  bool enabled = true;
};
struct DeleteScheduledRecording {
  std::string id;
};
struct RefreshRecordings {};
struct PlayRecording {
  std::string path;
  double speed = 1.0;
};
struct SetPlaybackSpeed {
  double speed = 1.0;
};
struct DeleteRecording {
  std::string path;
};
struct ExportBackupDialog {};
struct ImportBackupDialog {};
struct ToggleCustomSleepForm {
  bool show = false;
};
struct AdjustSleepDraft {
  std::int32_t delta_hours = 0;
  std::int32_t delta_minutes = 0;
};
struct ConfirmCustomSleepTimer {};
struct CancelCustomSleepTimer {};
struct SetCustomSleepTimer {
  std::string minutes_text;
};
struct AdjustSleepTimer {
  std::int32_t delta_minutes = 5;
};
struct IdentifyCurrentTrack {};
struct ReplayHistoryEntry {
  std::int64_t played_epoch_ms = 0;
};
struct ClearTrackHistory {};
struct UpdateAudioIdConfig {
  AudioIdConfig config;
};
struct ApplyLocalAiProfile {
  LocalAiProfile profile = LocalAiProfile::off;
};
struct PickLocalModelDialog {};
struct SaveSettingsNow {};
struct ResetSettingsSection {
  std::int32_t section = 0;
};

struct SelectTab {
  NavTab tab = NavTab::now_playing;
};

struct SelectFolder {
  std::string folder_id;
};

struct CreateFolder {
  std::string name;
};

struct DeleteFolder {
  std::string folder_id;
};

struct SetActiveSwitchFolder {
  std::string folder_id;
};

struct AddStationToFolder {
  Station station;
  std::string folder_id;
};

struct RemoveStationFromFolder {
  std::string station_id;
  std::string folder_id;
};

struct AddCustomStation {
  std::string name;
  std::string stream_url;
  std::string folder_id;
};

struct SearchDirectory {
  std::string query;
  std::string tag;
  std::string country;
  std::string country_code;
  std::string language;
  std::string codec;
  std::int32_t bitrate_min = 0;
  std::int32_t votes_min = 0;
  bool https_only = false;
  std::string order = "votes";
  std::int32_t offset = 0;
  std::int32_t limit = 40;
  bool append = false;
};

struct ToggleExploreFacet {
  std::string section;
  bool expanded = false;
};

struct RefreshCatalog {};
struct LoadDirectoryFacets {};

struct LoadTopVoted {};
struct LoadTopClicked {};

struct SetUniquenessMode {
  UniquenessMode mode = UniquenessMode::algorithmic;
};

struct ToggleAutoSwitch {
  bool enabled = false;
};

struct ForceUniquenessCheck {};
struct SwitchToNextUnique {};
struct MarkCurrentAsHeard {};
struct TogglePinCurrentTrack {};
struct ClearFingerprintVault {};
struct SaveFingerprintVault {};

struct ToggleTts {
  bool enabled = false;
};

struct AnnounceNow {};

struct SetSleepTimer {
  std::int32_t minutes = 0;
};

struct SetThemeMode {
  ThemeMode mode = ThemeMode::dark;
};

struct SetSeedPreset {
  std::int32_t preset_index = 0;
};

struct SetPaletteStyle {
  PaletteStyle style = PaletteStyle::tonal_spot;
};

struct SetUiScale {
  std::int32_t percent = 100;
};

struct ToggleVisualizer {
  bool enabled = true;
};

struct ToggleReducedMotion {
  bool enabled = false;
};

struct UpdateAudioConfig {
  AudioConfig config;
};

struct UpdateUniquenessConfig {
  UniquenessConfig config;
};

struct UpdateLlmConfig {
  LlmConfig config;
};

struct UpdateTtsConfig {
  TtsConfig config;
};

struct UpdateTranslationConfig {
  TranslationConfig config;
};

struct ToggleRecording {};

struct SelectSettingsSection {
  std::int32_t section = 0;
};

struct ImportPlaylistDialog {};
struct ExportPlaylistDialog {};
struct PlayRecentStation {
  std::string station_id;
};
struct ClearRecentStations {};
struct SetFavoritesQuery {
  std::string query;
};
struct ResetSettings {};
struct DismissToast {};

}  // namespace req

using Request = std::variant<
    req::PlayStation,
    req::PlayDirectStation,
    req::StopPlayback,
    req::PrevStation,
    req::NextStation,
    req::ShuffleStation,
    req::ToggleMute,
    req::SetVolume,
    req::AdjustVolume,
    req::SetVolumeMode,
    req::ToggleFolderForm,
    req::RenameFolder,
    req::EditStation,
    req::MoveStationInFolder,
    req::CopyCurrentTrackInfo,
    req::AdjustAlarmDraft,
    req::AddAlarm,
    req::ToggleAlarm,
    req::DeleteAlarm,
    req::SnoozeAlarm,
    req::DismissAlarm,
    req::AdjustSchedRecDraft,
    req::AddScheduledRecording,
    req::ToggleScheduledRecording,
    req::DeleteScheduledRecording,
    req::RefreshRecordings,
    req::PlayRecording,
    req::SetPlaybackSpeed,
    req::DeleteRecording,
    req::ExportBackupDialog,
    req::ImportBackupDialog,
    req::PlayRecentStation,
    req::ClearRecentStations,
    req::SetFavoritesQuery,
    req::ToggleCustomSleepForm,
    req::AdjustSleepDraft,
    req::ConfirmCustomSleepTimer,
    req::CancelCustomSleepTimer,
    req::SetCustomSleepTimer,
    req::AdjustSleepTimer,
    req::IdentifyCurrentTrack,
    req::ReplayHistoryEntry,
    req::ClearTrackHistory,
    req::UpdateAudioIdConfig,
    req::ApplyLocalAiProfile,
    req::PickLocalModelDialog,
    req::SaveSettingsNow,
    req::ResetSettingsSection,
    req::SelectTab,
    req::SelectFolder,
    req::CreateFolder,
    req::DeleteFolder,
    req::SetActiveSwitchFolder,
    req::AddStationToFolder,
    req::RemoveStationFromFolder,
    req::AddCustomStation,
    req::SearchDirectory,
    req::ToggleExploreFacet,
    req::RefreshCatalog,
    req::LoadDirectoryFacets,
    req::LoadTopVoted,
    req::LoadTopClicked,
    req::SetUniquenessMode,
    req::ToggleAutoSwitch,
    req::ForceUniquenessCheck,
    req::SwitchToNextUnique,
    req::MarkCurrentAsHeard,
    req::TogglePinCurrentTrack,
    req::ClearFingerprintVault,
    req::SaveFingerprintVault,
    req::ToggleTts,
    req::AnnounceNow,
    req::SetSleepTimer,
    req::SetThemeMode,
    req::SetSeedPreset,
    req::SetPaletteStyle,
    req::SetUiScale,
    req::ToggleVisualizer,
    req::ToggleReducedMotion,
    req::UpdateAudioConfig,
    req::UpdateUniquenessConfig,
    req::UpdateLlmConfig,
    req::UpdateTtsConfig,
    req::UpdateTranslationConfig,
    req::ToggleRecording,
    req::SelectSettingsSection,
    req::ImportPlaylistDialog,
    req::ExportPlaylistDialog,
    req::ResetSettings,
    req::DismissToast>;

class RequestQueue {
public:
  void push(Request r) {
    std::scoped_lock lock(mu_);
    items_.push_back(std::move(r));
  }

  [[nodiscard]] std::vector<Request> drain() {
    std::scoped_lock lock(mu_);
    std::vector<Request> out;
    out.swap(items_);
    return out;
  }

  [[nodiscard]] bool empty() const {
    std::scoped_lock lock(mu_);
    return items_.empty();
  }

private:
  mutable std::mutex mu_;
  std::vector<Request> items_;
};

}  // namespace pradio::app
