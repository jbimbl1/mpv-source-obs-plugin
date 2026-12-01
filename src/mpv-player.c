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

#include "mpv-player.h"
#include "platform.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <util/bmem.h>
#include <util/platform.h>

#include "mpv-api.h"

#define FALLBACK_WIDTH 1280
#define FALLBACK_HEIGHT 720

enum observed_prop {
	PROP_DWIDTH = 1,
	PROP_DHEIGHT,
	PROP_PAUSE,
	PROP_IDLE_ACTIVE,
	PROP_DURATION,
	PROP_TIME_POS,
	PROP_PAUSED_FOR_CACHE,
};

struct mpv_player {
	mpv_handle *mpv;
	mpv_render_context *rctx;
	struct mpv_player_callbacks cb;

	/* Config copy (for restart). */
	char **playlist;
	size_t playlist_count;
	bool loop;
	bool shuffle;

	plat_thread_t *event_thread;
	plat_thread_t *render_thread;
	volatile bool stop;
	plat_event_t *render_event; /* auto-reset */

	/* Observed state, guarded by lock. */
	plat_mutex_t *lock;
	int64_t dwidth;
	int64_t dheight;
	bool pause;
	bool idle_active;
	bool paused_for_cache;
	bool has_video;
	bool started_once;
	/* mpv reported MPV_EVENT_FILE_LOADED for the current file, or a frame was
	 * rendered. Until then the source is "opening": for a URL this covers the
	 * seconds yt-dlp needs to resolve it and mpv needs to buffer. */
	bool file_loaded;
	bool ended;
	bool stopped_by_user;
	double duration;
	double time_pos;

	/* Render buffer, render thread only. */
	uint8_t *buf;
	size_t buf_size;
	uint32_t buf_w;
	uint32_t buf_h;
	uint32_t buf_stride;
};

static void logf_(struct mpv_player *p, int level, const char *fmt, ...)
{
	if (!p->cb.on_log)
		return;
	char text[1024];
	va_list args;
	va_start(args, fmt);
	vsnprintf(text, sizeof(text), fmt, args);
	va_end(args);
	p->cb.on_log(p->cb.userdata, level, text);
}

/* ------------------------------------------------------------------ render */

static void on_render_update(void *ud)
{
	struct mpv_player *p = ud;
	plat_event_set(p->render_event);
}

static bool ensure_buffer(struct mpv_player *p, uint32_t w, uint32_t h)
{
	if (p->buf && p->buf_w == w && p->buf_h == h)
		return true;

	uint32_t stride = (w * 4 + 63) & ~63u;
	size_t size = (size_t)stride * h;
	uint8_t *buf = brealloc(p->buf, size);
	if (!buf)
		return false;
	p->buf = buf;
	p->buf_size = size;
	p->buf_w = w;
	p->buf_h = h;
	p->buf_stride = stride;
	return true;
}

static void render_frame(struct mpv_player *p)
{
	plat_mutex_lock(p->lock);
	int64_t w = p->dwidth;
	int64_t h = p->dheight;
	plat_mutex_unlock(p->lock);

	if (w <= 0 || h <= 0 || w > 16384 || h > 16384) {
		w = FALLBACK_WIDTH;
		h = FALLBACK_HEIGHT;
	}
	if (!ensure_buffer(p, (uint32_t)w, (uint32_t)h))
		return;

	int size[2] = {(int)w, (int)h};
	size_t stride = p->buf_stride;
	mpv_render_param params[] = {
		{MPV_RENDER_PARAM_SW_SIZE, size},
		{MPV_RENDER_PARAM_SW_FORMAT, "bgr0"},
		{MPV_RENDER_PARAM_SW_STRIDE, &stride},
		{MPV_RENDER_PARAM_SW_POINTER, p->buf},
		{0, NULL},
	};

	int err = mpvapi.render_context_render(p->rctx, params);
	if (err < 0) {
		static bool warned;
		if (!warned) {
			warned = true;
			logf_(p, LOG_WARNING, "render failed: %s", mpvapi.error_string(err));
		}
		return;
	}

	plat_mutex_lock(p->lock);
	p->file_loaded = true; /* a frame exists, whatever the event order was */
	plat_mutex_unlock(p->lock);

	if (p->cb.on_frame)
		p->cb.on_frame(p->cb.userdata, p->buf, (uint32_t)w, (uint32_t)h, p->buf_stride, os_gettime_ns());
}

static void render_thread_fn(void *arg)
{
	struct mpv_player *p = arg;

	while (!p->stop) {
		if (!plat_event_wait(p->render_event, 100))
			continue;
		if (p->stop)
			break;

		uint64_t flags = mpvapi.render_context_update(p->rctx);
		if (flags & MPV_RENDER_UPDATE_FRAME)
			render_frame(p);
	}
}

/* ------------------------------------------------------------------ events */

/*
 * mpv's own A/V status is meaningless with the untimed pcm output, so it
 * periodically logs a multi-line "Audio/Video desynchronisation detected!"
 * block at warn level. Drop that block; everything else is forwarded.
 */
static bool is_cosmetic_desync_message(const mpv_event_log_message *m)
{
	if (strcmp(m->prefix, "cplayer") != 0 || strcmp(m->level, "warn") != 0)
		return false;
	const char *t = m->text;
	while (*t == ' ' || *t == '\n' || *t == '\r')
		t++;
	if (!*t)
		return true;
	static const char *const needles[] = {
		"desynchronisation detected",
		"temporary CPU spikes",
		"position will not match",
		"Consider trying `--profile=fast`",
	};
	for (size_t i = 0; i < sizeof(needles) / sizeof(needles[0]); i++) {
		if (strstr(m->text, needles[i]))
			return true;
	}
	return false;
}

static int log_level_from_mpv(const char *level)
{
	if (strcmp(level, "fatal") == 0 || strcmp(level, "error") == 0)
		return LOG_ERROR;
	if (strcmp(level, "warn") == 0)
		return LOG_WARNING;
	return LOG_INFO;
}

static void handle_property(struct mpv_player *p, mpv_event_property *prop, uint64_t id)
{
	bool has_video_changed = false;
	bool has_video = false;

	plat_mutex_lock(p->lock);
	switch ((enum observed_prop)id) {
	case PROP_DWIDTH:
	case PROP_DHEIGHT: {
		int64_t v = prop->format == MPV_FORMAT_INT64 ? *(int64_t *)prop->data : 0;
		if (id == PROP_DWIDTH)
			p->dwidth = v;
		else
			p->dheight = v;
		has_video = p->dwidth > 0 && p->dheight > 0;
		if (has_video != p->has_video) {
			p->has_video = has_video;
			has_video_changed = true;
		}
		break;
	}
	case PROP_PAUSE:
		p->pause = prop->format == MPV_FORMAT_FLAG && *(int *)prop->data;
		break;
	case PROP_IDLE_ACTIVE:
		p->idle_active = prop->format == MPV_FORMAT_FLAG && *(int *)prop->data;
		break;
	case PROP_PAUSED_FOR_CACHE:
		p->paused_for_cache = prop->format == MPV_FORMAT_FLAG && *(int *)prop->data;
		break;
	case PROP_DURATION:
		p->duration = prop->format == MPV_FORMAT_DOUBLE ? *(double *)prop->data : 0.0;
		break;
	case PROP_TIME_POS:
		p->time_pos = prop->format == MPV_FORMAT_DOUBLE ? *(double *)prop->data : 0.0;
		break;
	}
	plat_mutex_unlock(p->lock);

	if (has_video_changed && p->cb.on_has_video)
		p->cb.on_has_video(p->cb.userdata, has_video);
}

static void event_thread_fn(void *arg)
{
	struct mpv_player *p = arg;

	while (!p->stop) {
		mpv_event *ev = mpvapi.wait_event(p->mpv, 0.5);
		switch (ev->event_id) {
		case MPV_EVENT_NONE:
			break;
		case MPV_EVENT_SHUTDOWN:
			return;
		case MPV_EVENT_LOG_MESSAGE: {
			mpv_event_log_message *m = ev->data;
			if (is_cosmetic_desync_message(m))
				break;
			char text[1024];
			snprintf(text, sizeof(text), "[%s] %s", m->prefix, m->text);
			size_t len = strlen(text);
			while (len && (text[len - 1] == '\n' || text[len - 1] == '\r'))
				text[--len] = 0;
			if (p->cb.on_log)
				p->cb.on_log(p->cb.userdata, log_level_from_mpv(m->level), text);
			break;
		}
		case MPV_EVENT_FILE_LOADED:
			plat_mutex_lock(p->lock);
			p->file_loaded = true;
			plat_mutex_unlock(p->lock);
			break;
		case MPV_EVENT_START_FILE:
			plat_mutex_lock(p->lock);
			p->started_once = true;
			p->file_loaded = false;
			p->ended = false;
			p->stopped_by_user = false;
			plat_mutex_unlock(p->lock);
			if (p->cb.on_media_started)
				p->cb.on_media_started(p->cb.userdata);
			break;
		case MPV_EVENT_END_FILE: {
			mpv_event_end_file *ef = ev->data;
			if (ef->reason == MPV_END_FILE_REASON_ERROR)
				logf_(p, LOG_WARNING, "playback of entry failed: %s", mpvapi.error_string(ef->error));
			break;
		}
		case MPV_EVENT_IDLE: {
			bool notify = false;
			plat_mutex_lock(p->lock);
			if (p->started_once && !p->ended) {
				p->ended = true;
				notify = true;
			}
			plat_mutex_unlock(p->lock);
			if (notify && p->cb.on_media_ended)
				p->cb.on_media_ended(p->cb.userdata);
			break;
		}
		case MPV_EVENT_PROPERTY_CHANGE:
			handle_property(p, ev->data, ev->reply_userdata);
			break;
		default:
			break;
		}
	}
}

/* ------------------------------------------------------------------ setup */

static bool set_opt(struct mpv_player *p, const char *key, const char *value)
{
	int err = mpvapi.set_option_string(p->mpv, key, value);
	if (err < 0) {
		logf_(p, LOG_WARNING, "option '%s=%s' rejected: %s", key, value, mpvapi.error_string(err));
		return false;
	}
	return true;
}

static void command(struct mpv_player *p, const char **args)
{
	int err = mpvapi.command(p->mpv, args);
	if (err < 0)
		logf_(p, LOG_WARNING, "command '%s' failed: %s", args[0], mpvapi.error_string(err));
}

static void load_playlist(struct mpv_player *p)
{
	const char *stop_cmd[] = {"stop", NULL};
	command(p, stop_cmd);

	for (size_t i = 0; i < p->playlist_count; i++) {
		const char *cmd[] = {"loadfile", p->playlist[i], "append", NULL};
		command(p, cmd);
	}

	if (p->shuffle) {
		const char *cmd[] = {"playlist-shuffle", NULL};
		command(p, cmd);
	}

	if (p->playlist_count) {
		const char *cmd[] = {"playlist-play-index", "0", NULL};
		command(p, cmd);
	}
}

struct mpv_player *mpv_player_create(const struct mpv_player_config *cfg, const struct mpv_player_callbacks *cb)
{
	struct mpv_player *p = bzalloc(sizeof(*p));
	p->cb = *cb;
	p->loop = cfg->loop;
	p->shuffle = cfg->shuffle;
	p->playlist_count = cfg->playlist_count;
	p->playlist = bzalloc(sizeof(char *) * (cfg->playlist_count + 1));
	for (size_t i = 0; i < cfg->playlist_count; i++)
		p->playlist[i] = bstrdup(cfg->playlist[i]);
	p->lock = plat_mutex_create();
	p->render_event = plat_event_create(false);
	if (!p->lock || !p->render_event) {
		logf_(p, LOG_ERROR, "mutex/event creation failed");
		goto fail;
	}

	p->mpv = mpvapi.create();
	if (!p->mpv) {
		logf_(p, LOG_ERROR, "mpv_create failed");
		goto fail;
	}

	/* Fixed options (see spec §2.3). */
	set_opt(p, "vo", "libmpv");
	set_opt(p, "ytdl", "yes");
	set_opt(p, "osc", "no");
	set_opt(p, "osd-level", "0");
	set_opt(p, "idle", "yes");
	set_opt(p, "keep-open", "no");
	set_opt(p, "input-default-bindings", "no");
	set_opt(p, "terminal", "no");
	set_opt(p, "audio-display", "no");
	/* ytdl_hook options: list options cannot be appended through the client
	 * API, so build the whole script-opts value here. */
	{
		char script_opts[1400];
		if (cfg->ytdlp_path && cfg->ytdlp_path[0])
			snprintf(script_opts, sizeof(script_opts),
				 "ytdl_hook-try_ytdl_first=yes,ytdl_hook-ytdl_path=%s", cfg->ytdlp_path);
		else
			snprintf(script_opts, sizeof(script_opts), "ytdl_hook-try_ytdl_first=yes");
		set_opt(p, "script-opts", script_opts);
	}
	set_opt(p, "loop-playlist", cfg->loop ? "inf" : "no");
	set_opt(p, "shuffle", cfg->shuffle ? "yes" : "no");
	set_opt(p, "pause", cfg->start_paused ? "yes" : "no");

	if (cfg->audio_pipe_path) {
		set_opt(p, "ao", "pcm");
		set_opt(p, "ao-pcm-waveheader", "no");
		set_opt(p, "ao-pcm-file", cfg->audio_pipe_path);
		set_opt(p, "audio-format", "float");
		set_opt(p, "audio-samplerate", "48000");
		set_opt(p, "audio-channels", "stereo");
	} else {
		set_opt(p, "ao", "null");
	}

	if (cfg->options) {
		for (size_t i = 0; i < cfg->options->count; i++)
			set_opt(p, cfg->options->items[i].key, cfg->options->items[i].value);
	}

	int err = mpvapi.initialize(p->mpv);
	if (err < 0) {
		logf_(p, LOG_ERROR, "mpv_initialize failed: %s", mpvapi.error_string(err));
		goto fail;
	}

	mpvapi.request_log_messages(p->mpv, "warn");
	mpvapi.observe_property(p->mpv, PROP_DWIDTH, "dwidth", MPV_FORMAT_INT64);
	mpvapi.observe_property(p->mpv, PROP_DHEIGHT, "dheight", MPV_FORMAT_INT64);
	mpvapi.observe_property(p->mpv, PROP_PAUSE, "pause", MPV_FORMAT_FLAG);
	mpvapi.observe_property(p->mpv, PROP_IDLE_ACTIVE, "idle-active", MPV_FORMAT_FLAG);
	mpvapi.observe_property(p->mpv, PROP_DURATION, "duration", MPV_FORMAT_DOUBLE);
	mpvapi.observe_property(p->mpv, PROP_TIME_POS, "time-pos", MPV_FORMAT_DOUBLE);
	mpvapi.observe_property(p->mpv, PROP_PAUSED_FOR_CACHE, "paused-for-cache", MPV_FORMAT_FLAG);

	int advanced = 1;
	mpv_render_param rparams[] = {
		{MPV_RENDER_PARAM_API_TYPE, MPV_RENDER_API_TYPE_SW},
		{MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced},
		{0, NULL},
	};
	err = mpvapi.render_context_create(&p->rctx, p->mpv, rparams);
	if (err < 0) {
		logf_(p, LOG_ERROR, "mpv_render_context_create (software) failed: %s", mpvapi.error_string(err));
		goto fail;
	}
	mpvapi.render_context_set_update_callback(p->rctx, on_render_update, p);

	p->render_thread = plat_thread_create(render_thread_fn, p);
	if (!p->render_thread) {
		logf_(p, LOG_ERROR, "failed to start render thread");
		goto fail;
	}

	p->event_thread = plat_thread_create(event_thread_fn, p);
	if (!p->event_thread) {
		logf_(p, LOG_ERROR, "failed to start event thread");
		goto fail;
	}

	load_playlist(p);
	return p;

fail:
	mpv_player_destroy(p);
	return NULL;
}

void mpv_player_destroy(struct mpv_player *p)
{
	if (!p)
		return;

	if (p->mpv && p->event_thread) {
		/* Stop playback first so the VO goes away while the render thread still serves it. */
		const char *cmd[] = {"stop", NULL};
		mpvapi.command(p->mpv, cmd);
	}

	p->stop = true;

	if (p->rctx)
		mpvapi.render_context_set_update_callback(p->rctx, NULL, NULL);
	if (p->render_thread) {
		plat_event_set(p->render_event);
		plat_thread_join(p->render_thread);
	}
	if (p->rctx)
		mpvapi.render_context_free(p->rctx);

	if (p->event_thread) {
		mpvapi.wakeup(p->mpv);
		plat_thread_join(p->event_thread);
	}
	if (p->mpv)
		mpvapi.terminate_destroy(p->mpv);

	plat_event_destroy(p->render_event);
	plat_mutex_destroy(p->lock);

	for (size_t i = 0; i < p->playlist_count; i++)
		bfree(p->playlist[i]);
	bfree(p->playlist);
	bfree(p->buf);
	bfree(p);
}

/* ------------------------------------------------------------------ controls */

void mpv_player_set_pause(struct mpv_player *p, bool pause)
{
	if (!p)
		return;
	int flag = pause ? 1 : 0;
	mpvapi.set_property(p->mpv, "pause", MPV_FORMAT_FLAG, &flag);
}

void mpv_player_toggle_pause(struct mpv_player *p)
{
	if (!p)
		return;
	const char *cmd[] = {"cycle", "pause", NULL};
	command(p, cmd);
}

void mpv_player_stop(struct mpv_player *p)
{
	if (!p)
		return;
	plat_mutex_lock(p->lock);
	p->stopped_by_user = true;
	plat_mutex_unlock(p->lock);
	const char *cmd[] = {"stop", NULL};
	command(p, cmd);
}

void mpv_player_restart(struct mpv_player *p)
{
	if (!p)
		return;
	mpv_player_set_pause(p, false);
	load_playlist(p);
}

void mpv_player_next(struct mpv_player *p)
{
	if (!p)
		return;
	const char *cmd[] = {"playlist-next", "weak", NULL};
	command(p, cmd);
}

void mpv_player_prev(struct mpv_player *p)
{
	if (!p)
		return;
	const char *cmd[] = {"playlist-prev", "weak", NULL};
	command(p, cmd);
}

int64_t mpv_player_duration_ms(struct mpv_player *p)
{
	if (!p)
		return 0;
	plat_mutex_lock(p->lock);
	double d = p->file_loaded ? p->duration : 0.0;
	plat_mutex_unlock(p->lock);
	return d > 0 ? (int64_t)(d * 1000.0) : 0;
}

int64_t mpv_player_time_ms(struct mpv_player *p)
{
	if (!p)
		return 0;
	plat_mutex_lock(p->lock);
	double t = p->file_loaded ? p->time_pos : 0.0;
	plat_mutex_unlock(p->lock);
	return t > 0 ? (int64_t)(t * 1000.0) : 0;
}

void mpv_player_seek_ms(struct mpv_player *p, int64_t ms)
{
	if (!p)
		return;
	double sec = (double)ms / 1000.0;
	mpvapi.set_property(p->mpv, "time-pos", MPV_FORMAT_DOUBLE, &sec);
}

enum obs_media_state mpv_player_state(struct mpv_player *p)
{
	if (!p)
		return OBS_MEDIA_STATE_NONE;

	plat_mutex_lock(p->lock);
	enum obs_media_state s;
	if (!p->started_once)
		s = OBS_MEDIA_STATE_OPENING;
	else if (p->idle_active)
		s = p->stopped_by_user ? OBS_MEDIA_STATE_STOPPED : OBS_MEDIA_STATE_ENDED;
	else if (!p->file_loaded)
		s = OBS_MEDIA_STATE_OPENING; /* resolving / opening the current entry */
	else if (p->pause)
		s = OBS_MEDIA_STATE_PAUSED;
	else if (p->paused_for_cache)
		s = OBS_MEDIA_STATE_BUFFERING;
	else
		s = OBS_MEDIA_STATE_PLAYING;
	plat_mutex_unlock(p->lock);
	return s;
}
