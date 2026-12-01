/*
 * Thin OS layer: threads, mutexes, events, dynamic loading and a few file and
 * process helpers. The only files that include <windows.h>, <pthread.h> or
 * <dlfcn.h> are platform-win32.c, platform-posix.c and the audio-pipe
 * transports. No libobs dependency, so the unit tests can use it.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct os_thread os_thread_t;
typedef struct os_mutex os_mutex_t;
typedef struct os_event os_event_t;

/* Starts fn(arg) on a new thread. NULL on failure. */
os_thread_t *os_thread_create(void (*fn)(void *arg), void *arg);
/* Waits for the thread to finish and frees it. NULL is ignored. */
void os_thread_join(os_thread_t *t);

os_mutex_t *os_mutex_create(void);
void os_mutex_lock(os_mutex_t *m);
void os_mutex_unlock(os_mutex_t *m);
void os_mutex_destroy(os_mutex_t *m); /* NULL ok */

/* manual_reset=false: a successful wait clears the event (auto-reset). */
os_event_t *os_event_create(bool manual_reset);
void os_event_set(os_event_t *e);
void os_event_reset(os_event_t *e);
/* timeout_ms < 0 waits forever. Returns true when the event was signaled. */
bool os_event_wait(os_event_t *e, int timeout_ms);
void os_event_destroy(os_event_t *e); /* NULL ok */

/* Atomically adds delta and returns the new value. */
long os_atomic_add(volatile long *v, long delta);

uint64_t os_monotonic_ns(void);
void os_sleep_ms(unsigned ms);
uint32_t os_pid(void);

#define OS_PATH_MAX 1024

/*
 * UTF-8 directory of the module (DLL/dylib/so, or executable) that contains
 * this function, without a trailing separator.
 */
bool os_plugin_dir(char *out, size_t out_size);

/* path may be a bare library name (searched the platform's usual way). */
void *os_dlopen(const char *path);
void *os_dlsym(void *lib, const char *name);
void os_dlclose(void *lib);
/* Copies the last dlopen/dlsym error text into buf and returns buf. */
const char *os_dlerror(char *buf, size_t buf_size);

bool os_file_exists(const char *path);
/* NULL when the variable is unset or empty. */
const char *os_getenv(const char *name);

#ifdef _WIN32
#define OS_PATH_SEP '\\'
#define OS_PATH_SEP_STR "\\"
#define OS_PATH_LIST_SEP ';'
#define OS_YTDLP_EXE "yt-dlp.exe"
#else
#define OS_PATH_SEP '/'
#define OS_PATH_LIST_SEP ':'
#define OS_YTDLP_EXE "yt-dlp"
#endif

#ifdef __cplusplus
}
#endif
