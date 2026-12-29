// SPDX-License-Identifier: AGPL-3.0-only
// Native macOS Control Center / Now Playing & hardware media key bridge
// (MPNowPlayingInfoCenter + MPRemoteCommandCenter) with a pure C ABI.

#import <Foundation/Foundation.h>
#import <MediaPlayer/MediaPlayer.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

// Command codes matching pradio::platform::MediaCommand:
// 0 = none, 1 = toggle_play_pause, 2 = next_station, 3 = previous_station, 4 = stop, 5 = play
static pthread_mutex_t g_cmd_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_cmd_queue[32];
static int g_cmd_head = 0;
static int g_cmd_tail = 0;
static int g_cmd_count = 0;
static BOOL g_handlers_installed = NO;

static void pradio_macos_push_cmd(int cmd) {
  pthread_mutex_lock(&g_cmd_mu);
  if (g_cmd_count >= 32) {
    g_cmd_head = (g_cmd_head + 1) % 32;
    --g_cmd_count;
  }
  g_cmd_queue[g_cmd_tail] = cmd;
  g_cmd_tail = (g_cmd_tail + 1) % 32;
  ++g_cmd_count;
  pthread_mutex_unlock(&g_cmd_mu);
}

static void pradio_macos_install_remote_commands_on_main(void) {
  if (g_handlers_installed) {
    return;
  }
  g_handlers_installed = YES;

  MPRemoteCommandCenter *cc = [MPRemoteCommandCenter sharedCommandCenter];
  cc.playCommand.enabled = YES;
  cc.pauseCommand.enabled = YES;
  cc.stopCommand.enabled = YES;
  cc.togglePlayPauseCommand.enabled = YES;
  cc.nextTrackCommand.enabled = YES;
  cc.previousTrackCommand.enabled = YES;
  cc.changePlaybackPositionCommand.enabled = NO;

  [cc.playCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    (void)event;
    pradio_macos_push_cmd(5);
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  [cc.pauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    (void)event;
    pradio_macos_push_cmd(4);
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  [cc.stopCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    (void)event;
    pradio_macos_push_cmd(4);
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  [cc.togglePlayPauseCommand
      addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
        (void)event;
        pradio_macos_push_cmd(1);
        return MPRemoteCommandHandlerStatusSuccess;
      }];
  [cc.nextTrackCommand
      addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
        (void)event;
        pradio_macos_push_cmd(2);
        return MPRemoteCommandHandlerStatusSuccess;
      }];
  [cc.previousTrackCommand
      addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
        (void)event;
        pradio_macos_push_cmd(3);
        return MPRemoteCommandHandlerStatusSuccess;
      }];
}

int pradio_macos_take_media_command(void) {
  pthread_mutex_lock(&g_cmd_mu);
  int cmd = 0;
  if (g_cmd_count > 0) {
    cmd = g_cmd_queue[g_cmd_head];
    g_cmd_head = (g_cmd_head + 1) % 32;
    --g_cmd_count;
  }
  pthread_mutex_unlock(&g_cmd_mu);
  return cmd;
}

void pradio_macos_update_now_playing(int playing, const char *station_utf8, const char *track_utf8) {
  NSString *station = (station_utf8 != NULL && station_utf8[0] != '\0')
                          ? [NSString stringWithUTF8String:station_utf8]
                          : @"Progressive Radio";
  NSString *track = (track_utf8 != NULL && track_utf8[0] != '\0')
                        ? [NSString stringWithUTF8String:track_utf8]
                        : @"";
  if (station == nil) station = @"Progressive Radio";
  if (track == nil) track = @"";
  BOOL isPlaying = (playing != 0);

  void (^apply)(void) = ^{
    pradio_macos_install_remote_commands_on_main();
    MPNowPlayingInfoCenter *center = [MPNowPlayingInfoCenter defaultCenter];
    if (!isPlaying) {
      center.nowPlayingInfo = nil;
      center.playbackState = MPNowPlayingPlaybackStateStopped;
      return;
    }
    NSMutableDictionary *info = [NSMutableDictionary dictionary];
    info[MPMediaItemPropertyTitle] = (track.length > 0) ? track : station;
    info[MPMediaItemPropertyArtist] = station;
    info[MPMediaItemPropertyAlbumTitle] = @"Progressive Radio";
    info[MPNowPlayingInfoPropertyIsLiveStream] = @YES;
    info[MPNowPlayingInfoPropertyPlaybackRate] = @1.0;
    center.nowPlayingInfo = info;
    center.playbackState = MPNowPlayingPlaybackStatePlaying;
  };

  if ([NSThread isMainThread]) {
    apply();
  } else {
    dispatch_async(dispatch_get_main_queue(), apply);
  }
}
