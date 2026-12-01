/*
obs-mpv: mpv-backed media source for OBS Studio
Copyright (C) 2026 Jorgel Bimbli

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>
*/

/*
 * "mpv Media" OBS source: settings/properties, visibility behavior and media
 * controls, wired to mpv-player.c (video + events) and mpv-audio.c (audio).
 */
#include <obs-module.h>
#include <util/bmem.h>
#include <util/platform.h>

#include "mpv-audio.h"
#include "mpv-player.h"
#include "mpv-source.h"
#include "options.h"
#include "platform.h"
#include "stop-gate.h"

#define T(key) obs_module_text(key)

#define S_PLAYLIST "playlist"
#define S_LOOP "loop"
#define S_SHUFFLE "shuffle"
#define S_BEHAVIOR "playback_behavior"
#define S_HWDEC "hw_decode"
#define S_YT_QUALITY "yt_quality"
#define S_YTDLP_PATH "ytdlp_path"
#define S_SUBTITLES "subtitles"
#define S_EXTRA "extra_options"

enum behavior {
	BEHAVIOR_STOP_RESTART,
	BEHAVIOR_PAUSE_UNPAUSE,
	BEHAVIOR_ALWAYS_PLAY,
};

struct mpv_source {
	obs_source_t *source;

	/* Guards player/audio against concurrent create/destroy from the UI vs. show/hide. */
	plat_mutex_t *lock;
	struct stop_gate *gate; /* a stop releases the lock while joining; starts wait on this */
	struct mpv_player *player;
	struct mpv_audio *audio;

	/* Current settings. */
	char **playlist;
	size_t playlist_count;
	bool loop;
	bool shuffle;
	enum behavior behavior;
	struct mpv_opt_list options;
	char ytdlp_path[1024];

	bool shown;
};

/* ------------------------------------------------------------------ callbacks (player/audio threads) */

static void on_frame(void *ud, const uint8_t *bgr0, uint32_t width, uint32_t height, uint32_t linesize,
		     uint64_t timestamp_ns)
{
	struct mpv_source *s = ud;
	struct obs_source_frame frame = {0};
	frame.data[0] = (uint8_t *)bgr0;
	frame.linesize[0] = linesize;
	frame.width = width;
	frame.height = height;
	frame.format = VIDEO_FORMAT_BGRX;
	frame.full_range = true;
	frame.timestamp = timestamp_ns;
	obs_source_output_video(s->source, &frame);
}

static void on_audio(void *ud, const float *samples, size_t frames, uint64_t timestamp_ns)
{
	struct mpv_source *s = ud;
	struct obs_source_audio audio = {0};
	audio.data[0] = (const uint8_t *)samples;
	audio.frames = (uint32_t)frames;
	audio.speakers = SPEAKERS_STEREO;
	audio.format = AUDIO_FORMAT_FLOAT;
	audio.samples_per_sec = MPV_AUDIO_RATE;
	audio.timestamp = timestamp_ns;
	obs_source_output_audio(s->source, &audio);
}

static void on_media_started(void *ud)
{
	struct mpv_source *s = ud;
	obs_source_media_started(s->source);
}

static void on_media_ended(void *ud)
{
	struct mpv_source *s = ud;
	/* Clear the last frame so nothing lingers after the playlist ends. */
	obs_source_output_video(s->source, NULL);
	obs_source_media_ended(s->source);
}

static void on_has_video(void *ud, bool has_video)
{
	struct mpv_source *s = ud;
	blog(LOG_DEBUG, "[obs-mpv] '%s': %s", obs_source_get_name(s->source),
	     has_video ? "video track active" : "no video track (audio only)");
}

static void on_log(void *ud, int level, const char *text)
{
	struct mpv_source *s = ud;
	blog(level, "[obs-mpv] '%s': %s", obs_source_get_name(s->source), text);
}

/* ------------------------------------------------------------------ player lifecycle */

/*
 * Caller holds s->lock. Returns with the lock held and no player running.
 * The join inside mpv_player_destroy() must not hold s->lock: the player's
 * callbacks reach libobs signal handlers, which may call back into this source
 * (media_get_state and friends take s->lock). The lock is released through the
 * stop gate so a concurrent start waits instead of creating a second player.
 */
static void stop_player_locked(struct mpv_source *s)
{
	stop_gate_wait(s->gate, s->lock); /* another thread's stop, if any */
	struct mpv_player *player = s->player;
	struct mpv_audio *audio = s->audio;
	if (!player && !audio)
		return;
	s->player = NULL;
	s->audio = NULL;

	stop_gate_begin(s->gate, s->lock); /* releases s->lock */
	mpv_player_destroy(player);        /* first: mpv still writes to the audio pipe */
	mpv_audio_destroy(audio);
	stop_gate_end(s->gate, s->lock); /* re-takes s->lock */

	obs_source_output_video(s->source, NULL);
}

/* Caller holds s->lock. */
static void start_player_locked(struct mpv_source *s, bool start_paused)
{
	stop_gate_wait(s->gate, s->lock);
	if (s->player)
		stop_player_locked(s);
	if (!s->playlist_count)
		return;

	s->audio = mpv_audio_create(on_audio, s);
	if (!s->audio)
		blog(LOG_WARNING, "[obs-mpv] '%s': audio pipe creation failed; playing without audio",
		     obs_source_get_name(s->source));

	struct mpv_player_callbacks cb = {
		.userdata = s,
		.on_frame = on_frame,
		.on_media_started = on_media_started,
		.on_media_ended = on_media_ended,
		.on_has_video = on_has_video,
		.on_log = on_log,
	};
	struct mpv_player_config cfg = {
		.options = &s->options,
		.audio_pipe_path = s->audio ? mpv_audio_pipe_path(s->audio) : NULL,
		.ytdlp_path = s->ytdlp_path[0] ? s->ytdlp_path : NULL,
		.playlist = (const char *const *)s->playlist,
		.playlist_count = s->playlist_count,
		.loop = s->loop,
		.shuffle = s->shuffle,
		.start_paused = start_paused,
	};
	s->player = mpv_player_create(&cfg, &cb);
	if (!s->player) {
		blog(LOG_ERROR, "[obs-mpv] '%s': failed to start mpv", obs_source_get_name(s->source));
		if (s->audio) {
			mpv_audio_destroy(s->audio);
			s->audio = NULL;
		}
	}
}

static bool should_play_now(const struct mpv_source *s)
{
	return s->behavior == BEHAVIOR_ALWAYS_PLAY || s->shown;
}

/* ------------------------------------------------------------------ settings */

static void free_playlist(struct mpv_source *s)
{
	for (size_t i = 0; i < s->playlist_count; i++)
		bfree(s->playlist[i]);
	bfree(s->playlist);
	s->playlist = NULL;
	s->playlist_count = 0;
}

static enum behavior behavior_from_string(const char *v)
{
	if (strcmp(v, "pause_unpause") == 0)
		return BEHAVIOR_PAUSE_UNPAUSE;
	if (strcmp(v, "always_play") == 0)
		return BEHAVIOR_ALWAYS_PLAY;
	return BEHAVIOR_STOP_RESTART;
}

/* Caller holds s->lock. */
static void read_settings_locked(struct mpv_source *s, obs_data_t *settings)
{
	free_playlist(s);
	obs_data_array_t *array = obs_data_get_array(settings, S_PLAYLIST);
	size_t count = obs_data_array_count(array);
	s->playlist = bzalloc(sizeof(char *) * (count + 1));
	for (size_t i = 0; i < count; i++) {
		obs_data_t *item = obs_data_array_item(array, i);
		const char *value = obs_data_get_string(item, "value");
		if (value && *value && !obs_data_get_bool(item, "hidden"))
			s->playlist[s->playlist_count++] = bstrdup(value);
		obs_data_release(item);
	}
	obs_data_array_release(array);

	s->loop = obs_data_get_bool(settings, S_LOOP);
	s->shuffle = obs_data_get_bool(settings, S_SHUFFLE);
	s->behavior = behavior_from_string(obs_data_get_string(settings, S_BEHAVIOR));

	options_list_free(&s->options);
	options_list_add(&s->options, "hwdec", obs_data_get_bool(settings, S_HWDEC) ? "auto-copy" : "no");
	options_list_add(&s->options, "ytdl-format", options_ytdl_format(obs_data_get_string(settings, S_YT_QUALITY)));
	options_list_add(&s->options, "sid", obs_data_get_bool(settings, S_SUBTITLES) ? "auto" : "no");

	s->ytdlp_path[0] = 0;
	if (options_find_ytdlp(obs_data_get_string(settings, S_YTDLP_PATH), obs_mpv_plugin_dir(), s->ytdlp_path,
			       sizeof(s->ytdlp_path))) {
		blog(LOG_INFO, "[obs-mpv] '%s': using yt-dlp at %s", obs_source_get_name(s->source), s->ytdlp_path);
	} else {
		blog(LOG_WARNING,
		     "[obs-mpv] '%s': " PLAT_YTDLP_EXE
		     " not found (setting, plugin folder, Homebrew and ~/.local/bin, PATH); "
		     "YouTube URLs will not play until it is installed",
		     obs_source_get_name(s->source));
	}

	options_parse_extra(obs_data_get_string(settings, S_EXTRA), &s->options);
}

/* ------------------------------------------------------------------ obs_source_info */

static const char *mpv_source_get_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return T("MpvSource");
}

static void mpv_source_get_defaults(obs_data_t *settings)
{
	obs_data_set_default_bool(settings, S_LOOP, true);
	obs_data_set_default_bool(settings, S_SHUFFLE, false);
	obs_data_set_default_string(settings, S_BEHAVIOR, "stop_restart");
	obs_data_set_default_bool(settings, S_HWDEC, false);
	obs_data_set_default_string(settings, S_YT_QUALITY, "1080");
	obs_data_set_default_string(settings, S_YTDLP_PATH, "");
	obs_data_set_default_bool(settings, S_SUBTITLES, false);
	obs_data_set_default_string(settings, S_EXTRA, "");
}

static obs_properties_t *mpv_source_get_properties(void *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *props = obs_properties_create();
	obs_property_t *p;

	obs_properties_add_editable_list(props, S_PLAYLIST, T("Playlist"), OBS_EDITABLE_LIST_TYPE_FILES_AND_URLS,
					 "Media Files (*.mp4 *.mkv *.webm *.mov *.avi *.ts *.m3u8 *.mp3 *.flac *.m4a "
					 "*.ogg *.opus *.wav);;All Files (*.*)",
					 NULL);
	obs_properties_add_bool(props, S_LOOP, T("LoopPlaylist"));
	obs_properties_add_bool(props, S_SHUFFLE, T("Shuffle"));

	p = obs_properties_add_list(props, S_BEHAVIOR, T("PlaybackBehavior"), OBS_COMBO_TYPE_LIST,
				    OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, T("PlaybackBehavior.StopRestart"), "stop_restart");
	obs_property_list_add_string(p, T("PlaybackBehavior.PauseUnpause"), "pause_unpause");
	obs_property_list_add_string(p, T("PlaybackBehavior.AlwaysPlay"), "always_play");

	/* Labels stay short so the properties form keeps room for the inputs;
	 * the explanations live in tooltips (long descriptions). */
	p = obs_properties_add_bool(props, S_HWDEC, T("HardwareDecoding"));
	obs_property_set_long_description(p, T("HardwareDecoding.Tooltip"));

	p = obs_properties_add_list(props, S_YT_QUALITY, T("YouTubeQuality"), OBS_COMBO_TYPE_LIST,
				    OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, T("YouTubeQuality.Best"), "best");
	obs_property_list_add_string(p, T("YouTubeQuality.1080"), "1080");
	obs_property_list_add_string(p, T("YouTubeQuality.720"), "720");
	obs_property_list_add_string(p, T("YouTubeQuality.480"), "480");
	obs_property_set_long_description(p, T("YouTubeQuality.Tooltip"));

	p = obs_properties_add_path(props, S_YTDLP_PATH, T("YtDlpPath"), OBS_PATH_FILE,
				    "yt-dlp (yt-dlp.exe yt-dlp);;All Files (*.*)", NULL);
	obs_property_set_long_description(p, T("YtDlpPath.Tooltip"));

	p = obs_properties_add_bool(props, S_SUBTITLES, T("Subtitles"));
	obs_property_set_long_description(p, T("Subtitles.Tooltip"));

	p = obs_properties_add_text(props, S_EXTRA, T("ExtraOptions"), OBS_TEXT_MULTILINE);
	obs_property_set_long_description(p, T("ExtraOptions.Tooltip"));
	return props;
}

static void mpv_source_update(void *data, obs_data_t *settings)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	read_settings_locked(s, settings);
	if (should_play_now(s))
		start_player_locked(s, false);
	else if (s->player)
		stop_player_locked(s);
	plat_mutex_unlock(s->lock);
}

static void *mpv_source_create(obs_data_t *settings, obs_source_t *source)
{
	struct mpv_source *s = bzalloc(sizeof(*s));
	s->source = source;
	s->lock = plat_mutex_create();
	s->gate = stop_gate_create();
	options_list_init(&s->options);
	s->shown = obs_source_showing(source);
	mpv_source_update(s, settings);
	return s;
}

static void mpv_source_destroy(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	if (s->player)
		stop_player_locked(s);
	plat_mutex_unlock(s->lock);

	free_playlist(s);
	options_list_free(&s->options);
	stop_gate_destroy(s->gate);
	plat_mutex_destroy(s->lock);
	bfree(s);
}

static void mpv_source_show(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	s->shown = true;
	switch (s->behavior) {
	case BEHAVIOR_STOP_RESTART:
		if (s->player)
			mpv_player_restart(s->player);
		else
			start_player_locked(s, false);
		break;
	case BEHAVIOR_PAUSE_UNPAUSE:
		if (s->player)
			mpv_player_set_pause(s->player, false);
		else
			start_player_locked(s, false);
		break;
	case BEHAVIOR_ALWAYS_PLAY:
		if (!s->player)
			start_player_locked(s, false);
		break;
	}
	plat_mutex_unlock(s->lock);
}

static void mpv_source_hide(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	s->shown = false;
	switch (s->behavior) {
	case BEHAVIOR_STOP_RESTART:
		if (s->player) {
			mpv_player_stop(s->player);
			obs_source_output_video(s->source, NULL);
		}
		break;
	case BEHAVIOR_PAUSE_UNPAUSE:
		mpv_player_set_pause(s->player, true);
		break;
	case BEHAVIOR_ALWAYS_PLAY:
		break;
	}
	plat_mutex_unlock(s->lock);
}

/* Media controls. The player pointer is only replaced under s->lock. */

static void mpv_source_play_pause(void *data, bool pause)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	if (!s->player && !pause)
		start_player_locked(s, false);
	else
		mpv_player_set_pause(s->player, pause);
	plat_mutex_unlock(s->lock);
}

static void mpv_source_restart(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	if (s->player)
		mpv_player_restart(s->player);
	else
		start_player_locked(s, false);
	plat_mutex_unlock(s->lock);
}

static void mpv_source_stop(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	mpv_player_stop(s->player);
	obs_source_output_video(s->source, NULL);
	plat_mutex_unlock(s->lock);
}

static void mpv_source_next(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	mpv_player_next(s->player);
	plat_mutex_unlock(s->lock);
}

static void mpv_source_previous(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	mpv_player_prev(s->player);
	plat_mutex_unlock(s->lock);
}

static int64_t mpv_source_get_duration(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	int64_t v = mpv_player_duration_ms(s->player);
	plat_mutex_unlock(s->lock);
	return v;
}

static int64_t mpv_source_get_time(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	int64_t v = mpv_player_time_ms(s->player);
	plat_mutex_unlock(s->lock);
	return v;
}

static void mpv_source_set_time(void *data, int64_t ms)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	mpv_player_seek_ms(s->player, ms);
	plat_mutex_unlock(s->lock);
}

static enum obs_media_state mpv_source_get_state(void *data)
{
	struct mpv_source *s = data;
	plat_mutex_lock(s->lock);
	enum obs_media_state st = s->player ? mpv_player_state(s->player) : OBS_MEDIA_STATE_STOPPED;
	plat_mutex_unlock(s->lock);
	return st;
}

static struct obs_source_info mpv_source_info = {
	.id = "obs_mpv_source",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE |
			OBS_SOURCE_CONTROLLABLE_MEDIA,
	.get_name = mpv_source_get_name,
	.create = mpv_source_create,
	.destroy = mpv_source_destroy,
	.update = mpv_source_update,
	.get_defaults = mpv_source_get_defaults,
	.get_properties = mpv_source_get_properties,
	.show = mpv_source_show,
	.hide = mpv_source_hide,
	.media_play_pause = mpv_source_play_pause,
	.media_restart = mpv_source_restart,
	.media_stop = mpv_source_stop,
	.media_next = mpv_source_next,
	.media_previous = mpv_source_previous,
	.media_get_duration = mpv_source_get_duration,
	.media_get_time = mpv_source_get_time,
	.media_set_time = mpv_source_set_time,
	.media_get_state = mpv_source_get_state,
	.icon_type = OBS_ICON_TYPE_MEDIA,
};

void obs_mpv_register_source(void)
{
	obs_register_source(&mpv_source_info);
}
