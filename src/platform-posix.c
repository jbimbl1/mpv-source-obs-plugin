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

#include "platform.h"

#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct plat_thread {
	pthread_t thread;
	void (*fn)(void *);
	void *arg;
};

struct plat_mutex {
	pthread_mutex_t mutex;
};

struct plat_event {
	pthread_mutex_t mutex;
	pthread_cond_t cond;
	bool signaled;
	bool manual_reset;
};

static void *thread_trampoline(void *p)
{
	struct plat_thread *t = p;
	t->fn(t->arg);
	return NULL;
}

plat_thread_t *plat_thread_create(void (*fn)(void *arg), void *arg)
{
	struct plat_thread *t = calloc(1, sizeof(*t));
	if (!t)
		return NULL;
	t->fn = fn;
	t->arg = arg;
	if (pthread_create(&t->thread, NULL, thread_trampoline, t) != 0) {
		free(t);
		return NULL;
	}
	return t;
}

void plat_thread_join(plat_thread_t *t)
{
	if (!t)
		return;
	pthread_join(t->thread, NULL);
	free(t);
}

plat_mutex_t *plat_mutex_create(void)
{
	struct plat_mutex *m = calloc(1, sizeof(*m));
	if (!m)
		return NULL;
	if (pthread_mutex_init(&m->mutex, NULL) != 0) {
		free(m);
		return NULL;
	}
	return m;
}

void plat_mutex_lock(plat_mutex_t *m)
{
	pthread_mutex_lock(&m->mutex);
}

void plat_mutex_unlock(plat_mutex_t *m)
{
	pthread_mutex_unlock(&m->mutex);
}

void plat_mutex_destroy(plat_mutex_t *m)
{
	if (!m)
		return;
	pthread_mutex_destroy(&m->mutex);
	free(m);
}

plat_event_t *plat_event_create(bool manual_reset)
{
	struct plat_event *e = calloc(1, sizeof(*e));
	if (!e)
		return NULL;
	e->manual_reset = manual_reset;
	if (pthread_mutex_init(&e->mutex, NULL) != 0) {
		free(e);
		return NULL;
	}
	if (pthread_cond_init(&e->cond, NULL) != 0) {
		pthread_mutex_destroy(&e->mutex);
		free(e);
		return NULL;
	}
	return e;
}

void plat_event_set(plat_event_t *e)
{
	pthread_mutex_lock(&e->mutex);
	e->signaled = true;
	pthread_cond_broadcast(&e->cond);
	pthread_mutex_unlock(&e->mutex);
}

void plat_event_reset(plat_event_t *e)
{
	pthread_mutex_lock(&e->mutex);
	e->signaled = false;
	pthread_mutex_unlock(&e->mutex);
}

bool plat_event_wait(plat_event_t *e, int timeout_ms)
{
	struct timespec deadline;
	if (timeout_ms >= 0) {
		clock_gettime(CLOCK_REALTIME, &deadline);
		deadline.tv_sec += timeout_ms / 1000;
		deadline.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
		if (deadline.tv_nsec >= 1000000000L) {
			deadline.tv_sec += 1;
			deadline.tv_nsec -= 1000000000L;
		}
	}

	pthread_mutex_lock(&e->mutex);
	while (!e->signaled) {
		int rc;
		if (timeout_ms < 0)
			rc = pthread_cond_wait(&e->cond, &e->mutex);
		else
			rc = pthread_cond_timedwait(&e->cond, &e->mutex, &deadline);
		if (rc == ETIMEDOUT)
			break;
	}
	bool got = e->signaled;
	if (got && !e->manual_reset)
		e->signaled = false;
	pthread_mutex_unlock(&e->mutex);
	return got;
}

void plat_event_destroy(plat_event_t *e)
{
	if (!e)
		return;
	pthread_cond_destroy(&e->cond);
	pthread_mutex_destroy(&e->mutex);
	free(e);
}

long plat_atomic_add(volatile long *v, long delta)
{
	return __atomic_add_fetch(v, delta, __ATOMIC_SEQ_CST);
}

uint64_t plat_monotonic_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

void plat_sleep_ms(unsigned ms)
{
	struct timespec ts;
	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;
	while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
		;
}

uint32_t plat_pid(void)
{
	return (uint32_t)getpid();
}

bool plat_plugin_dir(char *out, size_t out_size)
{
	if (!out || out_size == 0)
		return false;
	out[0] = 0;

	Dl_info info;
	if (!dladdr((void *)&plat_plugin_dir, &info) || !info.dli_fname || !info.dli_fname[0])
		return false;

	/*
	 * dli_fname may be relative (e.g. an executable started as ./test); resolve
	 * it. realpath() allocates: glibc's fortified variant aborts on a caller
	 * buffer smaller than PATH_MAX.
	 */
	char *resolved = realpath(info.dli_fname, NULL);
	const char *full = resolved ? resolved : info.dli_fname;

	bool ok = false;
	const char *slash = strrchr(full, '/');
	size_t len = slash ? (size_t)(slash - full) : 0;
	if (len == 0 && slash)
		len = 1; /* file directly in the root directory */
	if (len > 0 && len + 1 <= out_size) {
		memcpy(out, full, len);
		out[len] = 0;
		ok = true;
	}
	free(resolved);
	return ok;
}

void *plat_dlopen(const char *path)
{
	return dlopen(path, RTLD_NOW | RTLD_LOCAL);
}

void *plat_dlsym(void *lib, const char *name)
{
	return dlsym(lib, name);
}

void plat_dlclose(void *lib)
{
	if (lib)
		dlclose(lib);
}

const char *plat_dlerror(char *buf, size_t buf_size)
{
	if (!buf || buf_size == 0)
		return buf;
	const char *msg = dlerror();
	snprintf(buf, buf_size, "%s", msg ? msg : "unknown error");
	return buf;
}

bool plat_file_exists(const char *path)
{
	return path && path[0] && access(path, F_OK) == 0;
}

bool plat_file_is_executable(const char *path)
{
	struct stat st;
	if (!path || !path[0] || stat(path, &st) != 0)
		return false;
	return S_ISREG(st.st_mode) && access(path, X_OK) == 0;
}

const char *plat_getenv(const char *name)
{
	const char *v = getenv(name);
	return (v && v[0]) ? v : NULL;
}

#endif /* !_WIN32 */
