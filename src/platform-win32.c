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

#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

struct plat_thread {
	HANDLE handle;
	void (*fn)(void *);
	void *arg;
};

struct plat_mutex {
	CRITICAL_SECTION cs;
};

struct plat_event {
	HANDLE handle;
};

static DWORD WINAPI thread_trampoline(LPVOID p)
{
	struct plat_thread *t = p;
	t->fn(t->arg);
	return 0;
}

plat_thread_t *plat_thread_create(void (*fn)(void *arg), void *arg)
{
	struct plat_thread *t = calloc(1, sizeof(*t));
	if (!t)
		return NULL;
	t->fn = fn;
	t->arg = arg;
	t->handle = CreateThread(NULL, 0, thread_trampoline, t, 0, NULL);
	if (!t->handle) {
		free(t);
		return NULL;
	}
	return t;
}

void plat_thread_join(plat_thread_t *t)
{
	if (!t)
		return;
	WaitForSingleObject(t->handle, INFINITE);
	CloseHandle(t->handle);
	free(t);
}

plat_mutex_t *plat_mutex_create(void)
{
	struct plat_mutex *m = calloc(1, sizeof(*m));
	if (!m)
		return NULL;
	InitializeCriticalSection(&m->cs);
	return m;
}

void plat_mutex_lock(plat_mutex_t *m)
{
	EnterCriticalSection(&m->cs);
}

void plat_mutex_unlock(plat_mutex_t *m)
{
	LeaveCriticalSection(&m->cs);
}

void plat_mutex_destroy(plat_mutex_t *m)
{
	if (!m)
		return;
	DeleteCriticalSection(&m->cs);
	free(m);
}

plat_event_t *plat_event_create(bool manual_reset)
{
	struct plat_event *e = calloc(1, sizeof(*e));
	if (!e)
		return NULL;
	e->handle = CreateEventW(NULL, manual_reset ? TRUE : FALSE, FALSE, NULL);
	if (!e->handle) {
		free(e);
		return NULL;
	}
	return e;
}

void plat_event_set(plat_event_t *e)
{
	SetEvent(e->handle);
}

void plat_event_reset(plat_event_t *e)
{
	ResetEvent(e->handle);
}

bool plat_event_wait(plat_event_t *e, int timeout_ms)
{
	DWORD ms = timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms;
	return WaitForSingleObject(e->handle, ms) == WAIT_OBJECT_0;
}

void plat_event_destroy(plat_event_t *e)
{
	if (!e)
		return;
	CloseHandle(e->handle);
	free(e);
}

long plat_atomic_add(volatile long *v, long delta)
{
	return InterlockedAdd(v, delta);
}

uint64_t plat_monotonic_ns(void)
{
	static LARGE_INTEGER freq;
	LARGE_INTEGER t;
	if (!freq.QuadPart)
		QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&t);
	/* Split to avoid overflow: seconds * 1e9 + remainder scaled. */
	uint64_t sec = (uint64_t)t.QuadPart / (uint64_t)freq.QuadPart;
	uint64_t rem = (uint64_t)t.QuadPart % (uint64_t)freq.QuadPart;
	return sec * 1000000000ULL + rem * 1000000000ULL / (uint64_t)freq.QuadPart;
}

void plat_sleep_ms(unsigned ms)
{
	Sleep(ms);
}

uint32_t plat_pid(void)
{
	return (uint32_t)GetCurrentProcessId();
}

bool plat_plugin_dir(char *out, size_t out_size)
{
	if (!out || out_size == 0)
		return false;
	out[0] = 0;

	HMODULE self = NULL;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				(LPCWSTR)&plat_plugin_dir, &self))
		return false;

	wchar_t wpath[PLAT_PATH_MAX];
	DWORD n = GetModuleFileNameW(self, wpath, PLAT_PATH_MAX);
	if (n == 0 || n >= PLAT_PATH_MAX)
		return false;

	wchar_t *slash = wcsrchr(wpath, L'\\');
	if (!slash)
		return false;
	*slash = 0;

	int written = WideCharToMultiByte(CP_UTF8, 0, wpath, -1, out, (int)out_size, NULL, NULL);
	if (written <= 0) {
		out[0] = 0;
		return false;
	}
	return true;
}

static wchar_t *utf8_to_wide(const char *s)
{
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
	if (n <= 0)
		return NULL;
	wchar_t *w = malloc((size_t)n * sizeof(wchar_t));
	if (!w)
		return NULL;
	MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
	return w;
}

static bool is_absolute(const char *path)
{
	return (path[0] && path[1] == ':') || (path[0] == '\\' && path[1] == '\\');
}

void *plat_dlopen(const char *path)
{
	wchar_t *w = utf8_to_wide(path);
	if (!w)
		return NULL;
	HMODULE h;
	if (is_absolute(path))
		h = LoadLibraryExW(w, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
	else
		h = LoadLibraryW(w);
	free(w);
	return h;
}

void *plat_dlsym(void *lib, const char *name)
{
	return (void *)GetProcAddress((HMODULE)lib, name);
}

void plat_dlclose(void *lib)
{
	if (lib)
		FreeLibrary((HMODULE)lib);
}

const char *plat_dlerror(char *buf, size_t buf_size)
{
	if (!buf || buf_size == 0)
		return buf;
	DWORD err = GetLastError();
	DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err,
				 MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), buf, (DWORD)buf_size, NULL);
	if (n == 0)
		buf[0] = 0;
	/* Strip the trailing newline FormatMessage adds, then append the numeric code. */
	size_t len = strlen(buf);
	while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' '))
		buf[--len] = 0;
	snprintf(buf + len, buf_size - len, "%s(error %lu)", len ? " " : "", (unsigned long)err);
	return buf;
}

bool plat_file_exists(const char *path)
{
	if (!path || !path[0])
		return false;
	wchar_t *w = utf8_to_wide(path);
	if (!w)
		return false;
	DWORD attrs = GetFileAttributesW(w);
	free(w);
	return attrs != INVALID_FILE_ATTRIBUTES;
}

bool plat_file_is_executable(const char *path)
{
	if (!path || !path[0])
		return false;
	wchar_t *w = utf8_to_wide(path);
	if (!w)
		return false;
	DWORD attrs = GetFileAttributesW(w);
	free(w);
	return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

const char *plat_getenv(const char *name)
{
	const char *v = getenv(name);
	return (v && v[0]) ? v : NULL;
}

#endif /* _WIN32 */
