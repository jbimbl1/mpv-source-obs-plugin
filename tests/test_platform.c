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

/* Unit tests for src/platform.h (no libobs, no libmpv). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

static int failures;
static const char *g_argv0;

#define CHECK(cond)                                                                 \
	do {                                                                        \
		if (!(cond)) {                                                      \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                                 \
		}                                                                   \
	} while (0)

static void set_env(const char *name, const char *value)
{
#ifdef _WIN32
	_putenv_s(name, value);
#else
	if (value[0])
		setenv(name, value, 1);
	else
		unsetenv(name);
#endif
}

static void set_flag(void *arg)
{
	*(volatile long *)arg = 1;
}

static void thread_runs_and_joins(void)
{
	volatile long flag = 0;
	plat_thread_t *t = plat_thread_create(set_flag, (void *)&flag);
	CHECK(t != NULL);
	plat_thread_join(t);
	CHECK(flag == 1);
	plat_thread_join(NULL); /* must be harmless */
}

static volatile long g_counter;

static void add_many(void *arg)
{
	(void)arg;
	for (int i = 0; i < 10000; i++)
		plat_atomic_add(&g_counter, 1);
}

static void atomic_add_from_two_threads(void)
{
	g_counter = 0;
	plat_thread_t *a = plat_thread_create(add_many, NULL);
	plat_thread_t *b = plat_thread_create(add_many, NULL);
	CHECK(a && b);
	plat_thread_join(a);
	plat_thread_join(b);
	CHECK(g_counter == 20000);
	CHECK(plat_atomic_add(&g_counter, -20000) == 0);
}

static void mutex_locks_and_unlocks(void)
{
	plat_mutex_t *m = plat_mutex_create();
	CHECK(m != NULL);
	plat_mutex_lock(m);
	plat_mutex_unlock(m);
	plat_mutex_lock(m);
	plat_mutex_unlock(m);
	plat_mutex_destroy(m);
	plat_mutex_destroy(NULL);
}

static void auto_reset_event_fires_once(void)
{
	plat_event_t *e = plat_event_create(false);
	CHECK(e != NULL);
	plat_event_set(e);
	CHECK(plat_event_wait(e, -1));
	CHECK(!plat_event_wait(e, 10));
	plat_event_destroy(e);
	plat_event_destroy(NULL);
}

static void manual_reset_event_stays_set(void)
{
	plat_event_t *e = plat_event_create(true);
	CHECK(e != NULL);
	plat_event_set(e);
	CHECK(plat_event_wait(e, 0));
	CHECK(plat_event_wait(e, 0));
	plat_event_reset(e);
	CHECK(!plat_event_wait(e, 10));
	plat_event_destroy(e);
}

static void event_wait_times_out(void)
{
	plat_event_t *e = plat_event_create(false);
	uint64_t t0 = plat_monotonic_ns();
	CHECK(!plat_event_wait(e, 30));
	uint64_t elapsed = plat_monotonic_ns() - t0;
	CHECK(elapsed >= 25000000ULL);
	plat_event_destroy(e);
}

static void set_event_later(void *arg)
{
	plat_sleep_ms(20);
	plat_event_set((plat_event_t *)arg);
}

static void event_wakes_blocked_waiter(void)
{
	plat_event_t *e = plat_event_create(false);
	plat_thread_t *t = plat_thread_create(set_event_later, e);
	CHECK(plat_event_wait(e, 2000));
	plat_thread_join(t);
	plat_event_destroy(e);
}

static void monotonic_clock_advances(void)
{
	uint64_t t0 = plat_monotonic_ns();
	plat_sleep_ms(20);
	uint64_t t1 = plat_monotonic_ns();
	CHECK(t1 > t0);
	CHECK(t1 - t0 >= 15000000ULL);
}

static void pid_is_nonzero(void)
{
	CHECK(plat_pid() != 0);
}

static void plugin_dir_contains_running_binary(void)
{
	char dir[PLAT_PATH_MAX];
	CHECK(plat_plugin_dir(dir, sizeof(dir)));
	CHECK(dir[0] != 0);
	size_t len = strlen(dir);
	CHECK(len > 0 && dir[len - 1] != PLAT_PATH_SEP);

	const char *base = g_argv0;
	for (const char *p = g_argv0; *p; p++) {
		if (*p == '\\' || *p == '/')
			base = p + 1;
	}
	char path[PLAT_PATH_MAX * 2];
	snprintf(path, sizeof(path), "%s%c%s", dir, PLAT_PATH_SEP, base);
#ifdef _WIN32
	if (!strstr(base, ".exe"))
		strncat(path, ".exe", sizeof(path) - strlen(path) - 1);
#endif
	CHECK(plat_file_exists(path));
	if (!plat_file_exists(path))
		fprintf(stderr, "  looked for %s\n", path);
}

static void dlopen_missing_library_fails(void)
{
	char err[512] = {0};
	void *h = plat_dlopen("no-such-lib-obsmpv");
	CHECK(h == NULL);
	CHECK(plat_dlerror(err, sizeof(err)) != NULL);
	CHECK(err[0] != 0);
}

static void file_exists_checks(void)
{
	CHECK(!plat_file_exists("definitely/not/here"));
	char dir[PLAT_PATH_MAX];
	CHECK(plat_plugin_dir(dir, sizeof(dir)));
	char path[PLAT_PATH_MAX * 2];
	snprintf(path, sizeof(path), "%s%cobs-mpv-test-exists.tmp", dir, PLAT_PATH_SEP);
	FILE *f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		fclose(f);
		CHECK(plat_file_exists(path));
		remove(path);
	}
}

static void executable_check(void)
{
	char dir[PLAT_PATH_MAX];
	CHECK(plat_plugin_dir(dir, sizeof(dir)));
	const char *base = g_argv0;
	for (const char *q = g_argv0; *q; q++) {
		if (*q == '\\' || *q == '/')
			base = q + 1;
	}
	char exe[PLAT_PATH_MAX * 2];
	snprintf(exe, sizeof(exe), "%s%c%s", dir, PLAT_PATH_SEP, base);
#ifdef _WIN32
	if (!strstr(base, ".exe"))
		strncat(exe, ".exe", sizeof(exe) - strlen(exe) - 1);
#endif
	CHECK(plat_file_is_executable(exe));
	CHECK(!plat_file_is_executable(dir)); /* a directory is not an executable file */
	CHECK(!plat_file_is_executable("definitely/not/here"));
}

static void getenv_empty_is_null(void)
{
	set_env("OBS_MPV_T", "");
	CHECK(plat_getenv("OBS_MPV_T") == NULL);
	set_env("OBS_MPV_T", "x");
	const char *v = plat_getenv("OBS_MPV_T");
	CHECK(v && strcmp(v, "x") == 0);
	set_env("OBS_MPV_T", "");
}

int main(int argc, char **argv)
{
	(void)argc;
	g_argv0 = argv[0];

	thread_runs_and_joins();
	atomic_add_from_two_threads();
	mutex_locks_and_unlocks();
	auto_reset_event_fires_once();
	manual_reset_event_stays_set();
	event_wait_times_out();
	event_wakes_blocked_waiter();
	monotonic_clock_advances();
	pid_is_nonzero();
	plugin_dir_contains_running_binary();
	dlopen_missing_library_fails();
	file_exists_checks();
	executable_check();
	getenv_empty_is_null();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_platform: all checks passed\n");
	return 0;
}
