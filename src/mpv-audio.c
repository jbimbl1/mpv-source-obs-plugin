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

#include "mpv-audio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio-pipe.h"
#include "platform.h"

#define FRAME_BYTES (MPV_AUDIO_CHANNELS * sizeof(float))
#define READ_CHUNK (32 * 1024)

/* A gap longer than this (pause, seek) re-anchors the sample clock. */
#define STAMP_MAX_BEHIND_NS 300000000ULL

struct mpv_audio {
	char path[PLAT_PATH_MAX];
	struct audio_pipe *pipe;
	plat_thread_t *thread;
	mpv_audio_cb cb;
	void *userdata;
	mpv_audio_clock_fn now;
};

/*
 * Sample clock: chunk timestamps are anchor + delivered_frames / rate, where
 * the anchor is the arrival time of the first chunk after a connect or after
 * a gap. mpv's pcm output writes the first ~1.4 s of a file in one burst and
 * then follows the video clock, so arrival times would compress that burst;
 * the sample clock spreads it out correctly.
 */
struct stamper {
	bool active;
	uint64_t anchor_ns;
	uint64_t frames;
};

static void sleep_ns(struct mpv_audio *a, uint64_t ns)
{
	unsigned ms = (unsigned)(ns / 1000000ULL);
	while (ms && !audio_pipe_stopped(a->pipe)) {
		unsigned slice = ms > 20 ? 20 : ms;
		plat_sleep_ms(slice);
		ms -= slice;
	}
}

static uint64_t stamp(struct mpv_audio *a, struct stamper *st, size_t frames)
{
	uint64_t now = a->now();
	uint64_t predicted = st->active ? st->anchor_ns + st->frames * 1000000000ULL / MPV_AUDIO_RATE : now;

	if (!st->active || predicted + STAMP_MAX_BEHIND_NS < now) {
		st->active = true;
		st->anchor_ns = now;
		st->frames = 0;
		predicted = now;
	}

	/* Throttle: never hand audio over more than MAX_LEAD ahead of its play time. */
	if (predicted > now + MPV_AUDIO_MAX_LEAD_NS)
		sleep_ns(a, predicted - now - MPV_AUDIO_MAX_LEAD_NS);

	st->frames += frames;
	return predicted;
}

static void reader_thread(void *arg)
{
	struct mpv_audio *a = arg;
	uint8_t *buf = malloc(READ_CHUNK + FRAME_BYTES);
	if (!buf)
		return;

	while (!audio_pipe_stopped(a->pipe)) {
		if (!audio_pipe_connect(a->pipe))
			continue; /* stop, or a hard error the transport already backed off from */

		size_t carry = 0;
		struct stamper stamper = {0};
		while (!audio_pipe_stopped(a->pipe)) {
			size_t got = 0;
			if (!audio_pipe_read(a->pipe, buf + carry, READ_CHUNK, &got))
				break;

			size_t total = carry + got;
			size_t frames = total / FRAME_BYTES;
			if (frames) {
				uint64_t ts = stamp(a, &stamper, frames);
				a->cb(a->userdata, (const float *)buf, frames, ts);
			}
			carry = total - frames * FRAME_BYTES;
			if (carry)
				memmove(buf, buf + frames * FRAME_BYTES, carry);
		}

		audio_pipe_disconnect(a->pipe);
	}

	free(buf);
}

struct mpv_audio *mpv_audio_create(mpv_audio_cb cb, void *userdata)
{
	if (!cb)
		return NULL;

	struct mpv_audio *a = calloc(1, sizeof(*a));
	if (!a)
		return NULL;

	a->cb = cb;
	a->userdata = userdata;
	a->now = plat_monotonic_ns;

	a->pipe = audio_pipe_create(a->path, sizeof(a->path));
	if (!a->pipe)
		goto fail;

	a->thread = plat_thread_create(reader_thread, a);
	if (!a->thread)
		goto fail;

	return a;

fail:
	audio_pipe_destroy(a->pipe);
	free(a);
	return NULL;
}

const char *mpv_audio_pipe_path(const struct mpv_audio *a)
{
	return a->path;
}

void mpv_audio_set_clock(struct mpv_audio *a, mpv_audio_clock_fn now)
{
	if (a)
		a->now = now ? now : plat_monotonic_ns;
}

void mpv_audio_destroy(struct mpv_audio *a)
{
	if (!a)
		return;

	audio_pipe_stop(a->pipe);
	plat_thread_join(a->thread);
	audio_pipe_destroy(a->pipe);
	free(a);
}
