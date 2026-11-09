/*
 * Owns one libmpv instance: applies options, loads the playlist, renders
 * frames with the software render API on a render thread and reports mpv
 * events through callbacks. Knows nothing about obs_source_t; the source
 * glue in mpv-source.c turns the callbacks into OBS output.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <obs.h>

#include "options.h"

struct mpv_player_callbacks {
	void *userdata;
	/* One rendered frame, bgr0 (OBS VIDEO_FORMAT_BGRX), valid until the callback returns. */
	void (*on_frame)(void *ud, const uint8_t *bgr0, uint32_t width, uint32_t height, uint32_t linesize,
			 uint64_t timestamp_ns);
	void (*on_media_started)(void *ud);
	/* Playlist exhausted (or stopped): mpv went idle. */
	void (*on_media_ended)(void *ud);
	/* Current file has (or lost) a video track. */
	void (*on_has_video)(void *ud, bool has_video);
	/* obs_log_level is LOG_ERROR / LOG_WARNING / LOG_INFO. */
	void (*on_log)(void *ud, int obs_log_level, const char *text);
};

struct mpv_player_config {
	/* Extra "key=value" options applied before mpv_initialize, after the fixed ones. */
	const struct mpv_opt_list *options;
	/* From mpv_audio_pipe_path(); NULL disables audio (ao=null). */
	const char *audio_pipe_path;
	/* Full path to yt-dlp.exe, or NULL to let mpv search PATH. */
	const char *ytdlp_path;
	const char *const *playlist;
	size_t playlist_count;
	bool loop;
	bool shuffle;
	/* Start paused (used for "pause when not visible" while hidden). */
	bool start_paused;
};

struct mpv_player;

/* Creates, configures and starts playing. NULL (after logging) on failure. */
struct mpv_player *mpv_player_create(const struct mpv_player_config *cfg, const struct mpv_player_callbacks *cb);

/* Stops playback, joins all threads, destroys mpv. Safe with NULL. */
void mpv_player_destroy(struct mpv_player *p);

void mpv_player_set_pause(struct mpv_player *p, bool pause);
void mpv_player_toggle_pause(struct mpv_player *p);
/* "stop": clears the playlist; mpv goes idle and on_media_ended fires. */
void mpv_player_stop(struct mpv_player *p);
/* Reloads the configured playlist from the first entry. */
void mpv_player_restart(struct mpv_player *p);
void mpv_player_next(struct mpv_player *p);
void mpv_player_prev(struct mpv_player *p);
int64_t mpv_player_duration_ms(struct mpv_player *p);
int64_t mpv_player_time_ms(struct mpv_player *p);
void mpv_player_seek_ms(struct mpv_player *p, int64_t ms);
enum obs_media_state mpv_player_state(struct mpv_player *p);
