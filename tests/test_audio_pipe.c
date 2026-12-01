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
 * Tests for src/mpv-audio.c: the PCM reader over a named pipe (Windows) or a
 * FIFO (POSIX). The writer side below stands in for mpv's ao=pcm.
 */
#include <stdio.h>
#include <string.h>

#include "audio-pipe.h"
#include "mpv-audio.h"
#include "platform.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static int failures;

#define CHECK(cond)                                                                 \
	do {                                                                        \
		if (!(cond)) {                                                      \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                                 \
		}                                                                   \
	} while (0)

/* ------------------------------------------------------------------ writer side */

#ifdef _WIN32
typedef HANDLE client_t;
#define CLIENT_INVALID INVALID_HANDLE_VALUE

static client_t open_client(const char *path)
{
	for (int i = 0; i < 200; i++) {
		HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
		if (h != INVALID_HANDLE_VALUE)
			return h;
		DWORD err = GetLastError();
		if (err == ERROR_PIPE_BUSY || err == ERROR_FILE_NOT_FOUND)
			plat_sleep_ms(10);
		else
			break;
	}
	return INVALID_HANDLE_VALUE;
}

static bool write_all(client_t h, const void *data, size_t len)
{
	const char *p = data;
	while (len) {
		DWORD w = 0;
		if (!WriteFile(h, p, (DWORD)len, &w, NULL))
			return false;
		p += w;
		len -= w;
	}
	return true;
}

static void close_client(client_t h)
{
	CloseHandle(h);
}
#else
typedef int client_t;
#define CLIENT_INVALID (-1)

/* Opening a FIFO for writing blocks until the reader has it open: that is the rendezvous. */
static client_t open_client(const char *path)
{
	for (int i = 0; i < 200; i++) {
		int fd = open(path, O_WRONLY);
		if (fd >= 0)
			return fd;
		if (errno == ENOENT || errno == EINTR)
			plat_sleep_ms(10);
		else
			break;
	}
	return -1;
}

static bool write_all(client_t fd, const void *data, size_t len)
{
	const char *p = data;
	while (len) {
		ssize_t w = write(fd, p, len);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			return false;
		}
		p += w;
		len -= (size_t)w;
	}
	return true;
}

static void close_client(client_t fd)
{
	close(fd);
}
#endif

/* ------------------------------------------------------------------ capture */

struct capture {
	volatile long frames;
	volatile long calls;
	volatile long bad_timestamp;
};

#define FAKE_NOW 1234567890ULL

static uint64_t fake_now(void)
{
	return FAKE_NOW;
}

/* With a frozen clock, chunk i must be stamped anchor + frames_before_i / 48000. */
static void on_audio(void *ud, const float *samples, size_t frames, uint64_t ts)
{
	struct capture *c = ud;
	(void)samples;
	uint64_t expected = FAKE_NOW + (uint64_t)c->frames * 1000000000ULL / MPV_AUDIO_RATE;
	if (ts != expected)
		plat_atomic_add(&c->bad_timestamp, 1);
	plat_atomic_add(&c->frames, (long)frames);
	plat_atomic_add(&c->calls, 1);
}

static bool wait_frames(struct capture *c, long expected)
{
	for (int i = 0; i < 300; i++) {
		if (c->frames >= expected)
			return true;
		plat_sleep_ms(10);
	}
	return false;
}

static uint64_t ms_since(uint64_t t0)
{
	return (plat_monotonic_ns() - t0) / 1000000ULL;
}

/* ------------------------------------------------------------------ tests */

static void delivers_frames_and_carries_remainder(void)
{
	struct capture cap = {0};
	struct mpv_audio *a = mpv_audio_create(on_audio, &cap);
	CHECK(a != NULL);
	if (!a)
		return;
	mpv_audio_set_clock(a, fake_now);

	client_t h = open_client(mpv_audio_pipe_path(a));
	CHECK(h != CLIENT_INVALID);

	char data[800];
	memset(data, 0, sizeof(data));
	CHECK(write_all(h, data, 401));
	plat_sleep_ms(50); /* make the second write land in a separate read */
	CHECK(write_all(h, data + 401, 399));

	CHECK(wait_frames(&cap, 100));
	CHECK(cap.frames == 100);
	CHECK(cap.bad_timestamp == 0);
	CHECK(cap.calls >= 1 && cap.calls <= 2);

	close_client(h);
	mpv_audio_destroy(a);
}

static void survives_reconnect(void)
{
	struct capture cap = {0};
	struct mpv_audio *a = mpv_audio_create(on_audio, &cap);
	CHECK(a != NULL);
	if (!a)
		return;
	mpv_audio_set_clock(a, fake_now);

	char data[48 * 8];
	memset(data, 0, sizeof(data));

	client_t h = open_client(mpv_audio_pipe_path(a));
	CHECK(h != CLIENT_INVALID);
	CHECK(write_all(h, data, sizeof(data)));
	CHECK(wait_frames(&cap, 48));
	close_client(h);
	/*
	 * A FIFO has no distinct connections: a writer that reopens before the
	 * reader has consumed the previous EOF joins the old connection. Give the
	 * reader thread a moment (longer than the POSIX probe interval), as mpv's
	 * gap between files does.
	 */
	plat_sleep_ms(200);

	h = open_client(mpv_audio_pipe_path(a));
	CHECK(h != CLIENT_INVALID);
	cap.frames = 0; /* a new connection restarts the sample clock */
	CHECK(write_all(h, data, sizeof(data)));
	CHECK(wait_frames(&cap, 48));
	CHECK(cap.frames == 48);
	CHECK(cap.bad_timestamp == 0);
	close_client(h);

	mpv_audio_destroy(a);
}

static void destroy_while_waiting_for_client(void)
{
	struct capture cap = {0};
	struct mpv_audio *a = mpv_audio_create(on_audio, &cap);
	CHECK(a != NULL);
	uint64_t t0 = plat_monotonic_ns();
	mpv_audio_destroy(a);
	CHECK(ms_since(t0) < 2000);
}

static void destroy_while_client_connected_and_silent(void)
{
	struct capture cap = {0};
	struct mpv_audio *a = mpv_audio_create(on_audio, &cap);
	CHECK(a != NULL);
	if (!a)
		return;
	client_t h = open_client(mpv_audio_pipe_path(a));
	CHECK(h != CLIENT_INVALID);
	plat_sleep_ms(50);
	uint64_t t0 = plat_monotonic_ns();
	mpv_audio_destroy(a);
	CHECK(ms_since(t0) < 2000);
	close_client(h);
}

static void pipe_paths_are_unique(void)
{
	struct mpv_audio *a = mpv_audio_create(on_audio, NULL);
	struct mpv_audio *b = mpv_audio_create(on_audio, NULL);
	CHECK(a && b);
	if (a && b) {
		const char *pa = mpv_audio_pipe_path(a);
#ifdef _WIN32
		CHECK(strncmp(pa, "\\\\.\\pipe\\obs-mpv-", 17) == 0);
#else
		const char *base = strrchr(pa, '/');
		base = base ? base + 1 : pa;
		CHECK(strncmp(base, "obs-mpv-", 8) == 0);
		size_t len = strlen(pa);
		CHECK(len > 5 && strcmp(pa + len - 5, ".fifo") == 0);
		struct stat st;
		CHECK(stat(pa, &st) == 0 && S_ISFIFO(st.st_mode));
#endif
		CHECK(strcmp(pa, mpv_audio_pipe_path(b)) != 0);
	}
	mpv_audio_destroy(a);
	mpv_audio_destroy(b);
}

static void create_replaces_stale_fifo(void)
{
#ifndef _WIN32
	const char *tmp = plat_getenv("TMPDIR");
	char path[PLAT_PATH_MAX];
	snprintf(path, sizeof(path), "%s/obs-mpv-stale-test.fifo", tmp ? tmp : "/tmp");

	FILE *f = fopen(path, "w"); /* a stale regular file where the FIFO must go */
	CHECK(f != NULL);
	if (f)
		fclose(f);

	CHECK(audio_pipe_make_fifo(path));
	struct stat st;
	CHECK(stat(path, &st) == 0 && S_ISFIFO(st.st_mode));
	unlink(path);
#endif
}

static void fifo_removed_after_destroy(void)
{
#ifndef _WIN32
	struct mpv_audio *a = mpv_audio_create(on_audio, NULL);
	CHECK(a != NULL);
	if (!a)
		return;
	char path[PLAT_PATH_MAX];
	snprintf(path, sizeof(path), "%s", mpv_audio_pipe_path(a));
	struct stat st;
	CHECK(stat(path, &st) == 0 && S_ISFIFO(st.st_mode));
	mpv_audio_destroy(a);
	CHECK(stat(path, &st) != 0);
#endif
}

/* Regression guard for a stop/open race that once hung destroy(): many quick create/destroy cycles. */
static void create_destroy_loop_never_hangs(void)
{
	for (int i = 0; i < 200; i++) {
		struct mpv_audio *a = mpv_audio_create(on_audio, NULL);
		CHECK(a != NULL);
		if (!a)
			return;
		if (i % 3 == 1)
			plat_sleep_ms(1);
		uint64_t t0 = plat_monotonic_ns();
		mpv_audio_destroy(a);
		if (ms_since(t0) >= 2000) {
			CHECK(!"destroy took longer than 2 s");
			return;
		}
	}
}

int main(void)
{
	delivers_frames_and_carries_remainder();
	survives_reconnect();
	destroy_while_waiting_for_client();
	destroy_while_client_connected_and_silent();
	pipe_paths_are_unique();
	create_replaces_stale_fifo();
	fifo_removed_after_destroy();
	create_destroy_loop_never_hangs();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_audio_pipe: all checks passed\n");
	return 0;
}
