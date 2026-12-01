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

#ifndef _WIN32

#define _GNU_SOURCE 1
#define _DARWIN_C_SOURCE 1

#include "audio-pipe.h"
#include "platform.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The reader never blocks anywhere except in poll() together with the
 * self-pipe, so stop() is always prompt. The FIFO is opened non-blocking (that
 * never waits for a writer), and "no writer yet" is told apart from "the
 * writer went away" by whether data has flowed on this connection: read()
 * returns 0 in both cases. poll() wakes at most every PROBE_INTERVAL_MS while
 * idle, which also covers macOS, where poll() does not report the last writer
 * of a FIFO closing.
 */
#define PROBE_INTERVAL_MS 50

struct audio_pipe {
	char path[PLAT_PATH_MAX];
	int fd;           /* read end, -1 when not connected */
	int stop_pipe[2]; /* self-pipe: a byte here wakes poll() and marks stop */
	volatile long stopped;
	bool got_data; /* data has arrived on the current connection */
};

static volatile long g_pipe_counter;

bool audio_pipe_make_fifo(const char *path)
{
	unlink(path); /* a leftover from a crashed process, or anything else in the way */
	return mkfifo(path, 0600) == 0;
}

static int open_read_end(const char *path)
{
	int fd;
	do {
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	} while (fd < 0 && errno == EINTR);
	return fd;
}

struct audio_pipe *audio_pipe_create(char *path, size_t path_size)
{
	struct audio_pipe *p = calloc(1, sizeof(*p));
	if (!p)
		return NULL;
	p->fd = -1;
	p->stop_pipe[0] = p->stop_pipe[1] = -1;

	const char *tmp = plat_getenv("TMPDIR");
	long n = plat_atomic_add(&g_pipe_counter, 1);
	int len = snprintf(p->path, sizeof(p->path), "%s%sobs-mpv-%lu-%ld.fifo", tmp ? tmp : "/tmp",
			   (tmp && tmp[strlen(tmp) - 1] == '/') ? "" : "/", (unsigned long)plat_pid(), n);
	if (len < 0 || (size_t)len >= sizeof(p->path) || (size_t)len >= path_size)
		goto fail;
	memcpy(path, p->path, (size_t)len + 1);

	if (pipe(p->stop_pipe) != 0)
		goto fail;
	if (!audio_pipe_make_fifo(p->path))
		goto fail;
	return p;

fail:
	p->path[0] = 0; /* nothing to unlink */
	audio_pipe_destroy(p);
	return NULL;
}

bool audio_pipe_stopped(const struct audio_pipe *p)
{
	return p->stopped != 0;
}

bool audio_pipe_connect(struct audio_pipe *p)
{
	if (audio_pipe_stopped(p))
		return false;

	int fd = open_read_end(p->path);
	if (fd < 0) {
		plat_sleep_ms(100); /* hard error (FIFO removed?): do not spin */
		return false;
	}
	p->fd = fd;
	p->got_data = false;
	return true;
}

bool audio_pipe_read(struct audio_pipe *p, void *buf, size_t len, size_t *got)
{
	*got = 0;
	if (p->fd < 0 || audio_pipe_stopped(p))
		return false;

	for (;;) {
		struct pollfd fds[2] = {
			{p->fd, POLLIN, 0},
			{p->stop_pipe[0], POLLIN, 0},
		};
		int r = poll(fds, 2, PROBE_INTERVAL_MS);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			return false;
		}
		if (fds[1].revents || audio_pipe_stopped(p))
			return false;

		ssize_t n = read(p->fd, buf, len);
		if (n > 0) {
			p->got_data = true;
			*got = (size_t)n;
			return true;
		}
		if (n < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
				continue; /* writer connected, nothing to read yet */
			return false;
		}

		/* n == 0: no writer on the FIFO. */
		if (p->got_data)
			return false; /* the writer finished: end of this connection */

		/*
		 * Nothing has arrived yet. If poll() woke us for this (a writer that
		 * opened and closed without data, or a platform that reports an
		 * empty FIFO as readable), reopen to clear the hangup state and pause
		 * so this cannot spin.
		 */
		if (r > 0) {
			close(p->fd);
			p->fd = open_read_end(p->path);
			if (p->fd < 0)
				return false;
			plat_sleep_ms(PROBE_INTERVAL_MS);
		}
	}
}

void audio_pipe_disconnect(struct audio_pipe *p)
{
	if (p->fd >= 0) {
		close(p->fd);
		p->fd = -1;
	}
	p->got_data = false;
}

void audio_pipe_stop(struct audio_pipe *p)
{
	plat_atomic_add(&p->stopped, 1);

	/* Wake a poll() in read(). Nothing else in the reader blocks. */
	if (p->stop_pipe[1] >= 0) {
		char b = 1;
		ssize_t w;
		do {
			w = write(p->stop_pipe[1], &b, 1);
		} while (w < 0 && errno == EINTR);
	}
}

void audio_pipe_destroy(struct audio_pipe *p)
{
	if (!p)
		return;
	audio_pipe_disconnect(p);
	if (p->stop_pipe[0] >= 0)
		close(p->stop_pipe[0]);
	if (p->stop_pipe[1] >= 0)
		close(p->stop_pipe[1]);
	if (p->path[0])
		unlink(p->path);
	free(p);
}

#endif /* !_WIN32 */
