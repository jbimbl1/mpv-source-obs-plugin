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
	os_thread_t *t = os_thread_create(set_flag, (void *)&flag);
	CHECK(t != NULL);
	os_thread_join(t);
	CHECK(flag == 1);
	os_thread_join(NULL); /* must be harmless */
}

static volatile long g_counter;

static void add_many(void *arg)
{
	(void)arg;
	for (int i = 0; i < 10000; i++)
		os_atomic_add(&g_counter, 1);
}

static void atomic_add_from_two_threads(void)
{
	g_counter = 0;
	os_thread_t *a = os_thread_create(add_many, NULL);
	os_thread_t *b = os_thread_create(add_many, NULL);
	CHECK(a && b);
	os_thread_join(a);
	os_thread_join(b);
	CHECK(g_counter == 20000);
	CHECK(os_atomic_add(&g_counter, -20000) == 0);
}

static void mutex_locks_and_unlocks(void)
{
	os_mutex_t *m = os_mutex_create();
	CHECK(m != NULL);
	os_mutex_lock(m);
	os_mutex_unlock(m);
	os_mutex_lock(m);
	os_mutex_unlock(m);
	os_mutex_destroy(m);
	os_mutex_destroy(NULL);
}

static void auto_reset_event_fires_once(void)
{
	os_event_t *e = os_event_create(false);
	CHECK(e != NULL);
	os_event_set(e);
	CHECK(os_event_wait(e, -1));
	CHECK(!os_event_wait(e, 10));
	os_event_destroy(e);
	os_event_destroy(NULL);
}

static void manual_reset_event_stays_set(void)
{
	os_event_t *e = os_event_create(true);
	CHECK(e != NULL);
	os_event_set(e);
	CHECK(os_event_wait(e, 0));
	CHECK(os_event_wait(e, 0));
	os_event_reset(e);
	CHECK(!os_event_wait(e, 10));
	os_event_destroy(e);
}

static void event_wait_times_out(void)
{
	os_event_t *e = os_event_create(false);
	uint64_t t0 = os_monotonic_ns();
	CHECK(!os_event_wait(e, 30));
	uint64_t elapsed = os_monotonic_ns() - t0;
	CHECK(elapsed >= 25000000ULL);
	os_event_destroy(e);
}

static void set_event_later(void *arg)
{
	os_sleep_ms(20);
	os_event_set((os_event_t *)arg);
}

static void event_wakes_blocked_waiter(void)
{
	os_event_t *e = os_event_create(false);
	os_thread_t *t = os_thread_create(set_event_later, e);
	CHECK(os_event_wait(e, 2000));
	os_thread_join(t);
	os_event_destroy(e);
}

static void monotonic_clock_advances(void)
{
	uint64_t t0 = os_monotonic_ns();
	os_sleep_ms(20);
	uint64_t t1 = os_monotonic_ns();
	CHECK(t1 > t0);
	CHECK(t1 - t0 >= 15000000ULL);
}

static void pid_is_nonzero(void)
{
	CHECK(os_pid() != 0);
}

static void plugin_dir_contains_running_binary(void)
{
	char dir[OS_PATH_MAX];
	CHECK(os_plugin_dir(dir, sizeof(dir)));
	CHECK(dir[0] != 0);
	size_t len = strlen(dir);
	CHECK(len > 0 && dir[len - 1] != OS_PATH_SEP);

	const char *base = g_argv0;
	for (const char *p = g_argv0; *p; p++) {
		if (*p == '\\' || *p == '/')
			base = p + 1;
	}
	char path[OS_PATH_MAX * 2];
	snprintf(path, sizeof(path), "%s%c%s", dir, OS_PATH_SEP, base);
#ifdef _WIN32
	if (!strstr(base, ".exe"))
		strncat(path, ".exe", sizeof(path) - strlen(path) - 1);
#endif
	CHECK(os_file_exists(path));
	if (!os_file_exists(path))
		fprintf(stderr, "  looked for %s\n", path);
}

static void dlopen_missing_library_fails(void)
{
	char err[512] = {0};
	void *h = os_dlopen("no-such-lib-obsmpv");
	CHECK(h == NULL);
	CHECK(os_dlerror(err, sizeof(err)) != NULL);
	CHECK(err[0] != 0);
}

static void file_exists_checks(void)
{
	CHECK(!os_file_exists("definitely/not/here"));
	char dir[OS_PATH_MAX];
	CHECK(os_plugin_dir(dir, sizeof(dir)));
	char path[OS_PATH_MAX * 2];
	snprintf(path, sizeof(path), "%s%cobs-mpv-test-exists.tmp", dir, OS_PATH_SEP);
	FILE *f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		fclose(f);
		CHECK(os_file_exists(path));
		remove(path);
	}
}

static void getenv_empty_is_null(void)
{
	set_env("OBS_MPV_T", "");
	CHECK(os_getenv("OBS_MPV_T") == NULL);
	set_env("OBS_MPV_T", "x");
	const char *v = os_getenv("OBS_MPV_T");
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
	getenv_empty_is_null();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_platform: all checks passed\n");
	return 0;
}
