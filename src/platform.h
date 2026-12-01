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

typedef struct plat_thread plat_thread_t;
typedef struct plat_mutex plat_mutex_t;
typedef struct plat_event plat_event_t;

/* Starts fn(arg) on a new thread. NULL on failure. */
plat_thread_t *plat_thread_create(void (*fn)(void *arg), void *arg);
/* Waits for the thread to finish and frees it. NULL is ignored. */
void plat_thread_join(plat_thread_t *t);

plat_mutex_t *plat_mutex_create(void);
void plat_mutex_lock(plat_mutex_t *m);
void plat_mutex_unlock(plat_mutex_t *m);
void plat_mutex_destroy(plat_mutex_t *m); /* NULL ok */

/* manual_reset=false: a successful wait clears the event (auto-reset). */
plat_event_t *plat_event_create(bool manual_reset);
void plat_event_set(plat_event_t *e);
void plat_event_reset(plat_event_t *e);
/* timeout_ms < 0 waits forever. Returns true when the event was signaled. */
bool plat_event_wait(plat_event_t *e, int timeout_ms);
void plat_event_destroy(plat_event_t *e); /* NULL ok */

/* Atomically adds delta and returns the new value. */
long plat_atomic_add(volatile long *v, long delta);

uint64_t plat_monotonic_ns(void);
void plat_sleep_ms(unsigned ms);
uint32_t plat_pid(void);

#define PLAT_PATH_MAX 1024

/*
 * UTF-8 directory of the module (DLL/dylib/so, or executable) that contains
 * this function, without a trailing separator.
 */
bool plat_plugin_dir(char *out, size_t out_size);

/* path may be a bare library name (searched the platform's usual way). */
void *plat_dlopen(const char *path);
void *plat_dlsym(void *lib, const char *name);
void plat_dlclose(void *lib);
/* Copies the last dlopen/dlsym error text into buf and returns buf. */
const char *plat_dlerror(char *buf, size_t buf_size);

bool plat_file_exists(const char *path);
/* A regular file that can be run: not a directory; on POSIX also executable. */
bool plat_file_is_executable(const char *path);
/* NULL when the variable is unset or empty. */
const char *plat_getenv(const char *name);

#ifdef _WIN32
#define PLAT_PATH_SEP '\\'
#define PLAT_PATH_SEP_STR "\\"
#define PLAT_PATH_LIST_SEP ';'
#define PLAT_YTDLP_EXE "yt-dlp.exe"
#else
#define PLAT_PATH_SEP '/'
#define PLAT_PATH_SEP_STR "/"
#define PLAT_PATH_LIST_SEP ':'
#define PLAT_YTDLP_EXE "yt-dlp"
#endif

#ifdef __cplusplus
}
#endif
