/* Tests for src/mpv-audio.c: a Win32 named-pipe PCM reader. */
#include <stdio.h>
#include <string.h>

#include <windows.h>

#include "mpv-audio.h"

static int failures;

#define CHECK(cond)                                                                 \
	do {                                                                        \
		if (!(cond)) {                                                      \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                                 \
		}                                                                   \
	} while (0)

struct capture {
	volatile LONG frames;
	volatile LONG calls;
	volatile LONG bad_timestamp;
	uint64_t expected_ts;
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
		InterlockedIncrement(&c->bad_timestamp);
	InterlockedAdd(&c->frames, (LONG)frames);
	InterlockedIncrement(&c->calls);
}

static HANDLE open_client(const char *path)
{
	for (int i = 0; i < 200; i++) {
		HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
		if (h != INVALID_HANDLE_VALUE)
			return h;
		DWORD err = GetLastError();
		if (err == ERROR_PIPE_BUSY || err == ERROR_FILE_NOT_FOUND)
			Sleep(10);
		else
			break;
	}
	return INVALID_HANDLE_VALUE;
}

static bool write_all(HANDLE h, const void *data, DWORD len)
{
	const char *p = data;
	while (len) {
		DWORD w = 0;
		if (!WriteFile(h, p, len, &w, NULL))
			return false;
		p += w;
		len -= w;
	}
	return true;
}

static bool wait_frames(struct capture *c, LONG expected)
{
	for (int i = 0; i < 300; i++) {
		if (c->frames >= expected)
			return true;
		Sleep(10);
	}
	return false;
}

static void delivers_frames_and_carries_remainder(void)
{
	struct capture cap = {0};
	struct mpv_audio *a = mpv_audio_create(on_audio, &cap);
	CHECK(a != NULL);
	if (!a)
		return;
	mpv_audio_set_clock(a, fake_now);

	HANDLE h = open_client(mpv_audio_pipe_path(a));
	CHECK(h != INVALID_HANDLE_VALUE);

	char data[800];
	memset(data, 0, sizeof(data));
	CHECK(write_all(h, data, 401));
	Sleep(50); /* make the second write land in a separate read */
	CHECK(write_all(h, data + 401, 399));

	CHECK(wait_frames(&cap, 100));
	CHECK(cap.frames == 100);
	CHECK(cap.bad_timestamp == 0);
	CHECK(cap.calls >= 1 && cap.calls <= 2);

	CloseHandle(h);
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

	HANDLE h = open_client(mpv_audio_pipe_path(a));
	CHECK(h != INVALID_HANDLE_VALUE);
	CHECK(write_all(h, data, sizeof(data)));
	CHECK(wait_frames(&cap, 48));
	CloseHandle(h);

	h = open_client(mpv_audio_pipe_path(a));
	CHECK(h != INVALID_HANDLE_VALUE);
	cap.frames = 0; /* a new connection restarts the sample clock */
	CHECK(write_all(h, data, sizeof(data)));
	CHECK(wait_frames(&cap, 48));
	CHECK(cap.frames == 48);
	CHECK(cap.bad_timestamp == 0);
	CloseHandle(h);

	mpv_audio_destroy(a);
}

static void destroy_while_waiting_for_client(void)
{
	struct capture cap = {0};
	struct mpv_audio *a = mpv_audio_create(on_audio, &cap);
	CHECK(a != NULL);
	DWORD t0 = GetTickCount();
	mpv_audio_destroy(a);
	CHECK(GetTickCount() - t0 < 2000);
}

static void destroy_while_client_connected_and_silent(void)
{
	struct capture cap = {0};
	struct mpv_audio *a = mpv_audio_create(on_audio, &cap);
	CHECK(a != NULL);
	if (!a)
		return;
	HANDLE h = open_client(mpv_audio_pipe_path(a));
	CHECK(h != INVALID_HANDLE_VALUE);
	Sleep(50);
	DWORD t0 = GetTickCount();
	mpv_audio_destroy(a);
	CHECK(GetTickCount() - t0 < 2000);
	CloseHandle(h);
}

static void pipe_paths_are_unique(void)
{
	struct mpv_audio *a = mpv_audio_create(on_audio, NULL);
	struct mpv_audio *b = mpv_audio_create(on_audio, NULL);
	CHECK(a && b);
	if (a && b) {
		CHECK(strncmp(mpv_audio_pipe_path(a), "\\\\.\\pipe\\obs-mpv-", 17) == 0);
		CHECK(strcmp(mpv_audio_pipe_path(a), mpv_audio_pipe_path(b)) != 0);
	}
	mpv_audio_destroy(a);
	mpv_audio_destroy(b);
}

int main(void)
{
	delivers_frames_and_carries_remainder();
	survives_reconnect();
	destroy_while_waiting_for_client();
	destroy_while_client_connected_and_silent();
	pipe_paths_are_unique();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_audio_pipe: all checks passed\n");
	return 0;
}
