#ifdef _WIN32

#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

struct os_thread {
	HANDLE handle;
	void (*fn)(void *);
	void *arg;
};

struct os_mutex {
	CRITICAL_SECTION cs;
};

struct os_event {
	HANDLE handle;
};

static DWORD WINAPI thread_trampoline(LPVOID p)
{
	struct os_thread *t = p;
	t->fn(t->arg);
	return 0;
}

os_thread_t *os_thread_create(void (*fn)(void *arg), void *arg)
{
	struct os_thread *t = calloc(1, sizeof(*t));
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

void os_thread_join(os_thread_t *t)
{
	if (!t)
		return;
	WaitForSingleObject(t->handle, INFINITE);
	CloseHandle(t->handle);
	free(t);
}

os_mutex_t *os_mutex_create(void)
{
	struct os_mutex *m = calloc(1, sizeof(*m));
	if (!m)
		return NULL;
	InitializeCriticalSection(&m->cs);
	return m;
}

void os_mutex_lock(os_mutex_t *m)
{
	EnterCriticalSection(&m->cs);
}

void os_mutex_unlock(os_mutex_t *m)
{
	LeaveCriticalSection(&m->cs);
}

void os_mutex_destroy(os_mutex_t *m)
{
	if (!m)
		return;
	DeleteCriticalSection(&m->cs);
	free(m);
}

os_event_t *os_event_create(bool manual_reset)
{
	struct os_event *e = calloc(1, sizeof(*e));
	if (!e)
		return NULL;
	e->handle = CreateEventW(NULL, manual_reset ? TRUE : FALSE, FALSE, NULL);
	if (!e->handle) {
		free(e);
		return NULL;
	}
	return e;
}

void os_event_set(os_event_t *e)
{
	SetEvent(e->handle);
}

void os_event_reset(os_event_t *e)
{
	ResetEvent(e->handle);
}

bool os_event_wait(os_event_t *e, int timeout_ms)
{
	DWORD ms = timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms;
	return WaitForSingleObject(e->handle, ms) == WAIT_OBJECT_0;
}

void os_event_destroy(os_event_t *e)
{
	if (!e)
		return;
	CloseHandle(e->handle);
	free(e);
}

long os_atomic_add(volatile long *v, long delta)
{
	return InterlockedAdd(v, delta);
}

uint64_t os_monotonic_ns(void)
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

void os_sleep_ms(unsigned ms)
{
	Sleep(ms);
}

uint32_t os_pid(void)
{
	return (uint32_t)GetCurrentProcessId();
}

bool os_plugin_dir(char *out, size_t out_size)
{
	if (!out || out_size == 0)
		return false;
	out[0] = 0;

	HMODULE self = NULL;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				(LPCWSTR)&os_plugin_dir, &self))
		return false;

	wchar_t wpath[OS_PATH_MAX];
	DWORD n = GetModuleFileNameW(self, wpath, OS_PATH_MAX);
	if (n == 0 || n >= OS_PATH_MAX)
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

void *os_dlopen(const char *path)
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

void *os_dlsym(void *lib, const char *name)
{
	return (void *)GetProcAddress((HMODULE)lib, name);
}

void os_dlclose(void *lib)
{
	if (lib)
		FreeLibrary((HMODULE)lib);
}

const char *os_dlerror(char *buf, size_t buf_size)
{
	if (!buf || buf_size == 0)
		return buf;
	DWORD err = GetLastError();
	DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err,
				 MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), buf, (DWORD)buf_size, NULL);
	if (n == 0)
		snprintf(buf, buf_size, "error %lu", (unsigned long)err);
	/* Strip the trailing newline FormatMessage adds. */
	size_t len = strlen(buf);
	while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' '))
		buf[--len] = 0;
	return buf;
}

bool os_file_exists(const char *path)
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

const char *os_getenv(const char *name)
{
	const char *v = getenv(name);
	return (v && v[0]) ? v : NULL;
}

#endif /* _WIN32 */
