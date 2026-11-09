/*
 * obs-mpv: mpv-backed media source for OBS Studio.
 * Module entry points and explicit loading of libmpv-2.dll.
 */
#include <obs-module.h>
#include <util/platform.h>

#include <windows.h>

#include "mpv-source.h"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-mpv", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Media source that plays files, streams and YouTube URLs through libmpv";
}

static char plugin_dir_utf8[MAX_PATH * 3];

const char *obs_mpv_plugin_dir(void)
{
	return plugin_dir_utf8;
}

static bool resolve_plugin_dir(wchar_t *dir, size_t dir_len)
{
	HMODULE self = NULL;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
					GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				(LPCWSTR)&resolve_plugin_dir, &self))
		return false;

	DWORD n = GetModuleFileNameW(self, dir, (DWORD)dir_len);
	if (n == 0 || n >= dir_len)
		return false;

	wchar_t *slash = wcsrchr(dir, L'\\');
	if (!slash)
		return false;
	*slash = 0;
	return true;
}

bool obs_mpv_load_libmpv(void)
{
	wchar_t dir[MAX_PATH];
	if (!resolve_plugin_dir(dir, MAX_PATH)) {
		blog(LOG_ERROR, "[obs-mpv] could not determine plugin directory");
		return false;
	}

	WideCharToMultiByte(CP_UTF8, 0, dir, -1, plugin_dir_utf8, sizeof(plugin_dir_utf8), NULL, NULL);

	wchar_t dll[MAX_PATH];
	swprintf(dll, MAX_PATH, L"%ls\\libmpv-2.dll", dir);

	HMODULE h = LoadLibraryExW(dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
	if (!h) {
		/* Fall back to the normal search path (OBS bin dir, PATH). */
		h = LoadLibraryW(L"libmpv-2.dll");
	}
	if (!h) {
		blog(LOG_ERROR,
		     "[obs-mpv] libmpv-2.dll not found next to the plugin (%s) or on PATH; "
		     "the mpv Media source will not be available",
		     plugin_dir_utf8);
		return false;
	}

	blog(LOG_INFO, "[obs-mpv] loaded libmpv from %s", plugin_dir_utf8);
	return true;
}

bool obs_module_load(void)
{
	blog(LOG_INFO, "[obs-mpv] plugin version %s loading (OBS %s)", OBS_MPV_VERSION,
	     obs_get_version_string());

	if (!obs_mpv_load_libmpv())
		return false;

	obs_mpv_register_source();
	return true;
}

void obs_module_unload(void)
{
	blog(LOG_INFO, "[obs-mpv] plugin unloaded");
}
