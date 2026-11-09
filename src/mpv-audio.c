#include "mpv-audio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

#define FRAME_BYTES (MPV_AUDIO_CHANNELS * sizeof(float))
#define READ_CHUNK (32 * 1024)
#define PIPE_BUFFER (1024 * 1024)

/* A gap longer than this (pause, seek) re-anchors the sample clock. */
#define STAMP_MAX_BEHIND_NS 300000000ULL

struct mpv_audio {
	char path[128];
	HANDLE pipe;
	HANDLE io_event;
	HANDLE stop_event;
	HANDLE thread;
	mpv_audio_cb cb;
	void *userdata;
	mpv_audio_clock_fn now;
};

static LONG g_pipe_counter;

static uint64_t default_now(void)
{
	static LARGE_INTEGER freq;
	LARGE_INTEGER t;
	if (!freq.QuadPart)
		QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&t);
	/* Split to avoid overflow: seconds * 1e9 + remainder scaled. */
	uint64_t sec = (uint64_t)t.QuadPart / (uint64_t)freq.QuadPart;
	uint64_t rem = (uint64_t)t.QuadPart % (uint64_t)freq.QuadPart;
	return sec * 1000000000ULL + rem * 1000000000ULL / (uint64_t)freq.QuadPart;
}

static bool stop_requested(struct mpv_audio *a)
{
	return WaitForSingleObject(a->stop_event, 0) == WAIT_OBJECT_0;
}

/*
 * Waits for an overlapped operation to finish or for the stop event.
 * Returns true with *transferred on success, false on stop or pipe error.
 */
static bool wait_overlapped(struct mpv_audio *a, OVERLAPPED *ov, DWORD *transferred)
{
	HANDLE handles[2] = {a->io_event, a->stop_event};
	DWORD r = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
	if (r != WAIT_OBJECT_0) {
		CancelIoEx(a->pipe, ov);
		DWORD dummy;
		GetOverlappedResult(a->pipe, ov, &dummy, TRUE);
		return false;
	}
	return GetOverlappedResult(a->pipe, ov, transferred, FALSE) ? true : false;
}

static bool pipe_connect(struct mpv_audio *a)
{
	OVERLAPPED ov = {0};
	ov.hEvent = a->io_event;
	ResetEvent(a->io_event);

	if (ConnectNamedPipe(a->pipe, &ov))
		return true;

	DWORD err = GetLastError();
	if (err == ERROR_PIPE_CONNECTED)
		return true;
	if (err != ERROR_IO_PENDING)
		return false;

	DWORD transferred;
	return wait_overlapped(a, &ov, &transferred);
}

/* Returns false when the client disconnected or we were asked to stop. */
static bool pipe_read(struct mpv_audio *a, void *buf, DWORD len, DWORD *got)
{
	OVERLAPPED ov = {0};
	ov.hEvent = a->io_event;
	ResetEvent(a->io_event);

	if (ReadFile(a->pipe, buf, len, got, &ov))
		return *got > 0;

	DWORD err = GetLastError();
	if (err != ERROR_IO_PENDING)
		return false;

	return wait_overlapped(a, &ov, got) && *got > 0;
}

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
	DWORD ms = (DWORD)(ns / 1000000ULL);
	while (ms && !stop_requested(a)) {
		DWORD slice = ms > 20 ? 20 : ms;
		Sleep(slice);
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

static DWORD WINAPI reader_thread(LPVOID arg)
{
	struct mpv_audio *a = arg;
	uint8_t *buf = malloc(READ_CHUNK + FRAME_BYTES);
	if (!buf)
		return 1;

	while (!stop_requested(a)) {
		if (!pipe_connect(a)) {
			if (stop_requested(a))
				break;
			/* Hard error on connect: back off and retry. */
			Sleep(100);
			continue;
		}

		size_t carry = 0;
		struct stamper stamper = {0};
		while (!stop_requested(a)) {
			DWORD got = 0;
			if (!pipe_read(a, buf + carry, READ_CHUNK, &got))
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

		DisconnectNamedPipe(a->pipe);
	}

	free(buf);
	return 0;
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
	a->now = default_now;

	LONG n = InterlockedIncrement(&g_pipe_counter);
	snprintf(a->path, sizeof(a->path), "\\\\.\\pipe\\obs-mpv-%lu-%ld", (unsigned long)GetCurrentProcessId(), (long)n);

	a->pipe = CreateNamedPipeA(a->path, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED,
				   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
				   0, PIPE_BUFFER, 0, NULL);
	if (a->pipe == INVALID_HANDLE_VALUE)
		goto fail;

	a->io_event = CreateEventW(NULL, TRUE, FALSE, NULL);
	a->stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!a->io_event || !a->stop_event)
		goto fail;

	a->thread = CreateThread(NULL, 0, reader_thread, a, 0, NULL);
	if (!a->thread)
		goto fail;

	return a;

fail:
	if (a->pipe && a->pipe != INVALID_HANDLE_VALUE)
		CloseHandle(a->pipe);
	if (a->io_event)
		CloseHandle(a->io_event);
	if (a->stop_event)
		CloseHandle(a->stop_event);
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
		a->now = now ? now : default_now;
}

void mpv_audio_destroy(struct mpv_audio *a)
{
	if (!a)
		return;

	SetEvent(a->stop_event);
	CancelIoEx(a->pipe, NULL);
	WaitForSingleObject(a->thread, INFINITE);
	CloseHandle(a->thread);
	CloseHandle(a->pipe);
	CloseHandle(a->io_event);
	CloseHandle(a->stop_event);
	free(a);
}
