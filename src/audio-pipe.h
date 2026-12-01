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
 * Transport under mpv-audio.c: the server end of the pipe that mpv's "pcm"
 * audio output writes to. Windows uses a named pipe, POSIX a FIFO. Pure OS
 * API, no libobs, so the unit test can drive it.
 *
 * Lifecycle, as seen from the reader thread:
 *   create -> [connect -> read... -> disconnect]* -> destroy
 * stop() may be called from any thread at any time; it makes a blocked or
 * future connect/read return false promptly.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct audio_pipe;

/*
 * Creates the server endpoint and writes its path into `path`:
 *   Windows "\\.\pipe\obs-mpv-<pid>-<n>", POSIX "<TMPDIR or /tmp>/obs-mpv-<pid>-<n>.fifo"
 * with <n> from a process-wide counter. NULL on failure.
 */
struct audio_pipe *audio_pipe_create(char *path, size_t path_size);

/* Blocks until a writer is connected. False on stop or error. */
bool audio_pipe_connect(struct audio_pipe *p);

/* Reads up to len bytes. False when the writer disconnected, on stop or on error. */
bool audio_pipe_read(struct audio_pipe *p, void *buf, size_t len, size_t *got);

/* Ends the current connection; the next connect() waits for a new writer. */
void audio_pipe_disconnect(struct audio_pipe *p);

void audio_pipe_stop(struct audio_pipe *p);
bool audio_pipe_stopped(const struct audio_pipe *p);

/* Closes everything; POSIX also unlinks the FIFO. NULL ok. */
void audio_pipe_destroy(struct audio_pipe *p);

#ifndef _WIN32
/* Replaces whatever is at path with a fresh FIFO (mode 0600). Used by create; exposed for tests. */
bool audio_pipe_make_fifo(const char *path);
#endif

#ifdef __cplusplus
}
#endif
