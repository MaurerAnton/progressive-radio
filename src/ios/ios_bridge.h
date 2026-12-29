// SPDX-License-Identifier: AGPL-3.0-only
// Progressive Radio native iOS/iPadOS C ABI bridge.
// Exposes the pure C++26 core, network, and audio modules to the native
// Objective-C UIKit application shell (app_ios.m) without any C++ ABI or STL
// dependency in Objective-C code.

#ifndef PRADIO_IOS_BRIDGE_H
#define PRADIO_IOS_BRIDGE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Initializes runtime directories, loads settings/library/fingerprint vault,
// and prepares the streaming engine, DSP analyzer, and background prober.
void pradio_ios_init(const char* docs_dir, const char* cache_dir);

// Stops workers, flushes settings, library, and fingerprint vault.
void pradio_ios_shutdown(void);

// Periodic tick (typically every 100 ms on the main thread): drains async
// workers, evaluates acoustic fingerprints, updates sleep timer and scheduler.
void pradio_ios_tick(void);

// Called when the app enters the background. Pauses background probing and
// stops playback if background playback is disabled.
void pradio_ios_on_backgrounded(void);

// Pulls 48 kHz interleaved stereo float32 PCM for AVAudioSourceNode.
// Returns the number of floats written into interleaved_48k_stereo.
size_t pradio_ios_pull_pcm(float* interleaved_48k_stereo, size_t max_floats);

// Returns a malloc-allocated UTF-8 JSON snapshot of the full application state.
// Free with pradio_ios_free_string().
char* pradio_ios_copy_state_json(void);

// Free strings returned by pradio_ios_copy_state_json() and
// pradio_ios_take_announcement().
void pradio_ios_free_string(char* s);

// Returns a malloc-allocated pending TTS announcement text, or NULL if none.
// Free with pradio_ios_free_string().
char* pradio_ios_take_announcement(void);

// Playback and station actions.
void pradio_ios_play_station_id(const char* station_id);
void pradio_ios_play_stream(const char* name, const char* url, const char* country);
void pradio_ios_play(void);
void pradio_ios_toggle_play_stop(void);
void pradio_ios_stop(void);
void pradio_ios_set_volume(double volume);
void pradio_ios_toggle_mute(void);
void pradio_ios_set_ducking(int active);
void pradio_ios_next_unique(void);
void pradio_ios_next_station(void);
void pradio_ios_previous_station(void);
void pradio_ios_shuffle_station(void);
void pradio_ios_toggle_recording(void);

// Uniqueness, fingerprint vault, and announcement actions.
void pradio_ios_mark_heard(void);
void pradio_ios_toggle_pin(void);
void pradio_ios_announce_now(void);
void pradio_ios_identify_track(void);
void pradio_ios_replay_history_entry(long long played_epoch_ms);
void pradio_ios_clear_track_history(void);
void pradio_ios_check_uniqueness_now(void);
void pradio_ios_set_sleep_timer_minutes(int minutes);

// Favorites and folder actions.
void pradio_ios_select_folder(const char* folder_id);
void pradio_ios_set_active_switch_folder(const char* folder_id);
void pradio_ios_create_folder(const char* name);
void pradio_ios_rename_folder(const char* folder_id, const char* new_name);
void pradio_ios_delete_folder(const char* folder_id);
void pradio_ios_add_custom_station(const char* name, const char* url, const char* folder_id);
void pradio_ios_edit_station(const char* station_id, const char* name, const char* stream_url);
void pradio_ios_move_station_in_folder(const char* folder_id, const char* station_id, int delta);
void pradio_ios_save_directory_station(int result_index, const char* folder_id);
void pradio_ios_remove_station_from_folder(const char* station_id, const char* folder_id);

// Alarms, scheduled recordings, and recordings library actions.
void pradio_ios_add_alarm(const char* label, const char* station_id, int hour, int minute,
                          unsigned int weekdays_mask, int fade_in_sec, int snooze_minutes);
void pradio_ios_toggle_alarm(const char* alarm_id, int enabled);
void pradio_ios_delete_alarm(const char* alarm_id);
void pradio_ios_snooze_alarm(void);
void pradio_ios_dismiss_alarm(void);
void pradio_ios_add_scheduled_recording(const char* label, const char* station_id, int hour,
                                        int minute, int duration_sec, unsigned int weekdays_mask);
void pradio_ios_toggle_scheduled_recording(const char* id, int enabled);
void pradio_ios_delete_scheduled_recording(const char* id);
void pradio_ios_refresh_recordings(void);
void pradio_ios_play_recording(const char* path, double speed);
void pradio_ios_set_playback_speed(double speed);
void pradio_ios_delete_recording(const char* path);

// Full backup/restore (free export string with pradio_ios_free_string).
char* pradio_ios_export_backup_json(void);
int pradio_ios_import_backup_json(const char* backup_json);

// Recently played stations quick-access.
void pradio_ios_play_recent_station(const char* station_id);
void pradio_ios_clear_recent_stations(void);

// Radio directory search actions.
void pradio_ios_search_directory(const char* query, const char* tag, const char* country);
void pradio_ios_fetch_top_directory(int by_votes);
void pradio_ios_search_directory_ex(const char* query, const char* tag, const char* country,
                                    const char* country_code, const char* language, int offset,
                                    int limit, int append);
// Extended directory search with codec, minimum bitrate, HTTPS-only, and
// sorting order ("votes", "clickcount", "name", "bitrate").
void pradio_ios_search_directory_v2(const char* query, const char* tag, const char* country,
                                    const char* country_code, const char* language,
                                    const char* codec, int bitrate_min, int votes_min, int https_only,
                                    const char* order, int offset, int limit, int append);
void pradio_ios_refresh_catalog(void);
void pradio_ios_load_directory_facets(void);

// Settings and data management actions.
void pradio_ios_update_settings_json(const char* settings_json);
void pradio_ios_reset_settings(void);
void pradio_ios_clear_vault(void);

#ifdef __cplusplus
}
#endif

#endif  // PRADIO_IOS_BRIDGE_H
