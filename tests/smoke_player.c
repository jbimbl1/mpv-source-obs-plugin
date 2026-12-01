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
 * Headless smoke test for the libmpv pipeline (no OBS running):
 * plays a file or URL through mpv-player.c + mpv-audio.c for a few seconds
 * and reports how many video frames and audio samples arrived, plus the
 * audio/video timestamp relationship.
 *
 * Usage: smoke_player <file-or-url> [seconds]
 * Needs obs.dll on PATH (for bmem/os_gettime_ns), libmpv next to the
 * executable (Windows) or installed, and yt-dlp findable.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mpv-api.h"
#include "mpv-audio.h"
#include "mpv-player.h"
#include "options.h"
#include "platform.h"

static volatile long g_frames;
static volatile long g_audio_frames;
static volatile long g_started;
static volatile long g_ended;
static volatile long g_has_video = -1;
static uint64_t g_first_frame_ts, g_last_frame_ts, g_first_audio_ts, g_last_audio_ts;
static uint32_t g_w, g_h;
static struct mpv_audio *g_audio;

static void on_frame(void *ud, const uint8_t *bgr0, uint32_t w, uint32_t h, uint32_t linesize, uint64_t ts)
{
	(void)ud;
	(void)bgr0;
	(void)linesize;
	if (!g_first_frame_ts)
		g_first_frame_ts = ts;
	g_last_frame_ts = ts;
	g_w = w;
	g_h = h;
	plat_atomic_add(&g_frames, 1);
}

static void on_audio(void *ud, const float *samples, size_t frames, uint64_t ts)
{
	(void)ud;
	(void)samples;
	if (!g_first_audio_ts)
		g_first_audio_ts = ts;
	g_last_audio_ts = ts;
	plat_atomic_add(&g_audio_frames, (long)frames);
}

static void on_started(void *ud)
{
	(void)ud;
	plat_atomic_add(&g_started, 1);
	printf("[event] media started\n");
}

static void on_ended(void *ud)
{
	(void)ud;
	plat_atomic_add(&g_ended, 1);
	printf("[event] media ended\n");
}

static void on_has_video(void *ud, bool has_video)
{
	(void)ud;
	g_has_video = has_video ? 1 : 0;
	printf("[event] has_video=%d\n", has_video);
}

static void on_log(void *ud, int level, const char *text)
{
	(void)ud;
	printf("[mpv %d] %s\n", level, text);
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: smoke_player <file-or-url> [seconds]\n");
		return 2;
	}
	const char *url = argv[1];
	int seconds = argc > 2 ? atoi(argv[2]) : 12;

	char exe[PLAT_PATH_MAX];
	if (!plat_plugin_dir(exe, sizeof(exe)))
		exe[0] = 0;

	char err[4096];
	if (!mpv_api_load(exe[0] ? exe : NULL, err, sizeof(err))) {
		fprintf(stderr, "libmpv not found. %s\n%s\n", mpv_api_missing_hint(), err);
		return 1;
	}

	struct mpv_opt_list opts;
	options_list_init(&opts);
	options_list_add(&opts, "hwdec", "no");
	options_list_add(&opts, "ytdl-format", options_ytdl_format("720"));
	options_list_add(&opts, "sid", "no");
	char ytdlp[1024];
	bool have_ytdlp = options_find_ytdlp(NULL, exe, ytdlp, sizeof(ytdlp));
	printf("yt-dlp: %s\n", have_ytdlp ? ytdlp : "not found");

	g_audio = mpv_audio_create(on_audio, NULL);
	if (!g_audio) {
		fprintf(stderr, "audio pipe creation failed\n");
		return 1;
	}

	struct mpv_player_callbacks cb = {
		.on_frame = on_frame,
		.on_media_started = on_started,
		.on_media_ended = on_ended,
		.on_has_video = on_has_video,
		.on_log = on_log,
	};
	const char *playlist[] = {url};
	struct mpv_player_config cfg = {
		.options = &opts,
		.audio_pipe_path = mpv_audio_pipe_path(g_audio),
		.ytdlp_path = have_ytdlp ? ytdlp : NULL,
		.playlist = playlist,
		.playlist_count = 1,
		.loop = false,
		.shuffle = false,
	};

	uint64_t t0 = plat_monotonic_ns();
	struct mpv_player *p = mpv_player_create(&cfg, &cb);
	if (!p) {
		fprintf(stderr, "player creation failed\n");
		return 1;
	}

	for (int i = 1; i <= seconds; i++) {
		plat_sleep_ms(1000);
		double el = (double)(plat_monotonic_ns() - t0) / 1e9;
		printf("t=%5.1fs frames=%ld (%ux%u) audio_frames=%ld (%.2fs) state=%d time=%lld/%lld ms\n", el,
		       g_frames, g_w, g_h, g_audio_frames, g_audio_frames / 48000.0, (int)mpv_player_state(p),
		       (long long)mpv_player_time_ms(p), (long long)mpv_player_duration_ms(p));
		fflush(stdout);
	}

	/* Exercise the controls once. */
	mpv_player_set_pause(p, true);
	plat_sleep_ms(500);
	long frames_paused = g_frames;
	plat_sleep_ms(700);
	long frames_paused2 = g_frames;
	mpv_player_set_pause(p, false);
	mpv_player_seek_ms(p, 5000);
	plat_sleep_ms(1500);

	uint64_t now = plat_monotonic_ns();
	printf("destroying player...\n");
	fflush(stdout);
	mpv_player_destroy(p);
	uint64_t t1 = plat_monotonic_ns();
	mpv_audio_destroy(g_audio);
	options_list_free(&opts);
	mpv_api_unload();

	double destroy_s = (double)(t1 - now) / 1e9;
	printf("\nsummary: frames=%ld audio_frames=%ld (%.2fs) started=%ld ended=%ld paused_frame_delta=%ld destroy=%.2fs\n",
	       g_frames, g_audio_frames, g_audio_frames / 48000.0, g_started, g_ended, frames_paused2 - frames_paused,
	       destroy_s);
	if (g_first_frame_ts && g_first_audio_ts)
		printf("first audio - first video = %.1f ms; last audio - last video = %.1f ms\n",
		       ((double)g_first_audio_ts - (double)g_first_frame_ts) / 1e6,
		       ((double)g_last_audio_ts - (double)g_last_frame_ts) / 1e6);

	/* Audio-only input: no frames expected, but audio must not run far ahead of real time. */
	bool audio_only = g_has_video != 1;
	double wall_s = (double)(t1 - t0) / 1e9;
	bool audio_rate_ok = !audio_only || g_audio_frames / 48000.0 <= wall_s + MPV_AUDIO_MAX_LEAD_NS / 1e9 + 0.5;
	bool ok = (g_frames > 0 || audio_only) && g_audio_frames > 0 && audio_rate_ok && destroy_s < 5.0;
	printf("%s\n", ok ? "SMOKE OK" : "SMOKE FAILED");
	return ok ? 0 : 1;
}
