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
#include <time.h>
#include <unistd.h>

struct os_thread {
	pthread_t thread;
	void (*fn)(void *);
	void *arg;
};

struct os_mutex {
	pthread_mutex_t mutex;
};

struct os_event {
	pthread_mutex_t mutex;
	pthread_cond_t cond;
	bool signaled;
	bool manual_reset;
};

static void *thread_trampoline(void *p)
{
	struct os_thread *t = p;
	t->fn(t->arg);
	return NULL;
}

os_thread_t *os_thread_create(void (*fn)(void *arg), void *arg)
{
	struct os_thread *t = calloc(1, sizeof(*t));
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

void os_thread_join(os_thread_t *t)
{
	if (!t)
		return;
	pthread_join(t->thread, NULL);
	free(t);
}

os_mutex_t *os_mutex_create(void)
{
	struct os_mutex *m = calloc(1, sizeof(*m));
	if (!m)
		return NULL;
	if (pthread_mutex_init(&m->mutex, NULL) != 0) {
		free(m);
		return NULL;
	}
	return m;
}

void os_mutex_lock(os_mutex_t *m)
{
	pthread_mutex_lock(&m->mutex);
}

void os_mutex_unlock(os_mutex_t *m)
{
	pthread_mutex_unlock(&m->mutex);
}

void os_mutex_destroy(os_mutex_t *m)
{
	if (!m)
		return;
	pthread_mutex_destroy(&m->mutex);
	free(m);
}

os_event_t *os_event_create(bool manual_reset)
{
	struct os_event *e = calloc(1, sizeof(*e));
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

void os_event_set(os_event_t *e)
{
	pthread_mutex_lock(&e->mutex);
	e->signaled = true;
	pthread_cond_broadcast(&e->cond);
	pthread_mutex_unlock(&e->mutex);
}

void os_event_reset(os_event_t *e)
{
	pthread_mutex_lock(&e->mutex);
	e->signaled = false;
	pthread_mutex_unlock(&e->mutex);
}

bool os_event_wait(os_event_t *e, int timeout_ms)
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

void os_event_destroy(os_event_t *e)
{
	if (!e)
		return;
	pthread_cond_destroy(&e->cond);
	pthread_mutex_destroy(&e->mutex);
	free(e);
}

long os_atomic_add(volatile long *v, long delta)
{
	return __atomic_add_fetch(v, delta, __ATOMIC_SEQ_CST);
}

uint64_t os_monotonic_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

void os_sleep_ms(unsigned ms)
{
	struct timespec ts;
	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;
	while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
		;
}

uint32_t os_pid(void)
{
	return (uint32_t)getpid();
}

bool os_plugin_dir(char *out, size_t out_size)
{
	if (!out || out_size == 0)
		return false;
	out[0] = 0;

	Dl_info info;
	if (!dladdr((void *)&os_plugin_dir, &info) || !info.dli_fname || !info.dli_fname[0])
		return false;

	/* dli_fname may be relative (e.g. an executable started as ./test); resolve it. */
	char resolved[OS_PATH_MAX];
	const char *full = realpath(info.dli_fname, resolved) ? resolved : info.dli_fname;

	const char *slash = strrchr(full, '/');
	size_t len = slash ? (size_t)(slash - full) : 0;
	if (len == 0) {
		/* File in the root directory or no directory component at all. */
		if (slash)
			len = 1;
		else
			return false;
	}
	if (len + 1 > out_size)
		return false;
	memcpy(out, full, len);
	out[len] = 0;
	return true;
}

void *os_dlopen(const char *path)
{
	return dlopen(path, RTLD_NOW | RTLD_LOCAL);
}

void *os_dlsym(void *lib, const char *name)
{
	return dlsym(lib, name);
}

void os_dlclose(void *lib)
{
	if (lib)
		dlclose(lib);
}

const char *os_dlerror(char *buf, size_t buf_size)
{
	if (!buf || buf_size == 0)
		return buf;
	const char *msg = dlerror();
	snprintf(buf, buf_size, "%s", msg ? msg : "unknown error");
	return buf;
}

bool os_file_exists(const char *path)
{
	return path && path[0] && access(path, F_OK) == 0;
}

const char *os_getenv(const char *name)
{
	const char *v = getenv(name);
	return (v && v[0]) ? v : NULL;
}

#endif /* !_WIN32 */
