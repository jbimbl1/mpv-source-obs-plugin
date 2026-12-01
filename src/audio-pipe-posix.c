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
 * How often the read loop probes the FIFO when poll() reports nothing. macOS
 * does not report POLLHUP when the last writer of a FIFO closes, so the writer
 * going away is detected by a non-blocking read() returning 0 instead.
 */
#define PROBE_INTERVAL_MS 50

struct audio_pipe {
	char path[PLAT_PATH_MAX];
	int fd;           /* read end of the current connection, -1 when not connected */
	int stop_pipe[2]; /* self-pipe: a byte here wakes poll() and marks stop */
	volatile long stopped;
};

static volatile long g_pipe_counter;

bool audio_pipe_make_fifo(const char *path)
{
	unlink(path); /* a leftover from a crashed process, or anything else in the way */
	return mkfifo(path, 0600) == 0;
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

	/* Blocks until a writer opens the FIFO. stop() opens the write end once to release us. */
	int fd;
	do {
		fd = open(p->path, O_RDONLY);
	} while (fd < 0 && errno == EINTR && !audio_pipe_stopped(p));
	if (fd < 0) {
		plat_sleep_ms(100); /* hard error (FIFO removed?): do not spin */
		return false;
	}
	if (audio_pipe_stopped(p)) {
		close(fd);
		return false;
	}
	/* Non-blocking so the probe read in audio_pipe_read() never hangs. */
	int flags = fcntl(fd, F_GETFL, 0);
	if (flags >= 0)
		fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	p->fd = fd;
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

		/* Data, hangup, or the periodic probe: a non-blocking read tells them apart. */
		ssize_t n = read(p->fd, buf, len);
		if (n > 0) {
			*got = (size_t)n;
			return true;
		}
		if (n == 0)
			return false; /* all writers closed */
		if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
			continue; /* writer still connected, nothing to read yet */
		return false;
	}
}

void audio_pipe_disconnect(struct audio_pipe *p)
{
	if (p->fd >= 0) {
		close(p->fd);
		p->fd = -1;
	}
}

void audio_pipe_stop(struct audio_pipe *p)
{
	plat_atomic_add(&p->stopped, 1);

	/* Wake a poll() in read(). */
	if (p->stop_pipe[1] >= 0) {
		char b = 1;
		ssize_t w;
		do {
			w = write(p->stop_pipe[1], &b, 1);
		} while (w < 0 && errno == EINTR);
	}

	/* Release a blocking open(O_RDONLY) in connect(): become the writer for an instant. */
	if (p->path[0]) {
		int fd = open(p->path, O_WRONLY | O_NONBLOCK);
		if (fd >= 0)
			close(fd);
		/* ENXIO: no reader is blocked in open(); nothing to release. */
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
