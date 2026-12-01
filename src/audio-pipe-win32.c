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

#ifdef _WIN32

#include "audio-pipe.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>

#include <windows.h>

#define PIPE_BUFFER (1024 * 1024)

struct audio_pipe {
	HANDLE pipe;
	HANDLE io_event;   /* manual-reset, completion of the current overlapped op */
	HANDLE stop_event; /* manual-reset */
};

static volatile long g_pipe_counter;

struct audio_pipe *audio_pipe_create(char *path, size_t path_size)
{
	struct audio_pipe *p = calloc(1, sizeof(*p));
	if (!p)
		return NULL;

	long n = plat_atomic_add(&g_pipe_counter, 1);
	snprintf(path, path_size, "\\\\.\\pipe\\obs-mpv-%lu-%ld", (unsigned long)plat_pid(), n);

	p->pipe = CreateNamedPipeA(path, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED,
				   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 0,
				   PIPE_BUFFER, 0, NULL);
	if (p->pipe == INVALID_HANDLE_VALUE)
		goto fail;

	p->io_event = CreateEventW(NULL, TRUE, FALSE, NULL);
	p->stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!p->io_event || !p->stop_event)
		goto fail;
	return p;

fail:
	audio_pipe_destroy(p);
	return NULL;
}

bool audio_pipe_stopped(const struct audio_pipe *p)
{
	return WaitForSingleObject(p->stop_event, 0) == WAIT_OBJECT_0;
}

/*
 * Waits for an overlapped operation to finish or for the stop event.
 * Returns true with *transferred on success, false on stop or pipe error.
 */
static bool wait_overlapped(struct audio_pipe *p, OVERLAPPED *ov, DWORD *transferred)
{
	HANDLE handles[2] = {p->io_event, p->stop_event};
	DWORD r = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
	if (r != WAIT_OBJECT_0) {
		CancelIoEx(p->pipe, ov);
		DWORD dummy;
		GetOverlappedResult(p->pipe, ov, &dummy, TRUE);
		return false;
	}
	return GetOverlappedResult(p->pipe, ov, transferred, FALSE) ? true : false;
}

bool audio_pipe_connect(struct audio_pipe *p)
{
	if (audio_pipe_stopped(p))
		return false;

	OVERLAPPED ov = {0};
	ov.hEvent = p->io_event;
	ResetEvent(p->io_event);

	if (ConnectNamedPipe(p->pipe, &ov))
		return true;

	DWORD err = GetLastError();
	if (err == ERROR_PIPE_CONNECTED)
		return true;
	if (err != ERROR_IO_PENDING) {
		/* Hard error: back off so a caller that retries does not spin. */
		plat_sleep_ms(100);
		return false;
	}

	DWORD transferred;
	return wait_overlapped(p, &ov, &transferred);
}

bool audio_pipe_read(struct audio_pipe *p, void *buf, size_t len, size_t *got)
{
	*got = 0;
	if (audio_pipe_stopped(p))
		return false;

	OVERLAPPED ov = {0};
	ov.hEvent = p->io_event;
	ResetEvent(p->io_event);

	DWORD n = 0;
	if (ReadFile(p->pipe, buf, (DWORD)len, &n, &ov)) {
		*got = n;
		return n > 0;
	}

	DWORD err = GetLastError();
	if (err != ERROR_IO_PENDING)
		return false;

	if (!wait_overlapped(p, &ov, &n))
		return false;
	*got = n;
	return n > 0;
}

void audio_pipe_disconnect(struct audio_pipe *p)
{
	DisconnectNamedPipe(p->pipe);
}

void audio_pipe_stop(struct audio_pipe *p)
{
	SetEvent(p->stop_event);
	CancelIoEx(p->pipe, NULL);
}

void audio_pipe_destroy(struct audio_pipe *p)
{
	if (!p)
		return;
	if (p->pipe && p->pipe != INVALID_HANDLE_VALUE)
		CloseHandle(p->pipe);
	if (p->io_event)
		CloseHandle(p->io_event);
	if (p->stop_event)
		CloseHandle(p->stop_event);
	free(p);
}

#endif /* _WIN32 */
