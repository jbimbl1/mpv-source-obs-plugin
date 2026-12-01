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

#include "mpv-api.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

struct mpv_api mpvapi;
static void *g_lib;

/* Symbol name and where its pointer lives in the table. */
struct sym {
	const char *name;
	size_t offset;
};

#define SYM(member) {"mpv_" #member, offsetof(struct mpv_api, member)}

static const struct sym syms[] = {
	SYM(client_api_version),
	SYM(create),
	SYM(initialize),
	SYM(set_option_string),
	SYM(set_property),
	SYM(command),
	SYM(observe_property),
	SYM(wait_event),
	SYM(wakeup),
	SYM(terminate_destroy),
	SYM(error_string),
	SYM(request_log_messages),
	SYM(render_context_create),
	SYM(render_context_free),
	SYM(render_context_render),
	SYM(render_context_update),
	SYM(render_context_set_update_callback),
};

static void add_candidate(struct mpv_api_candidates *out, const char *path)
{
	if (!path || !path[0] || out->count >= MPV_API_MAX_CANDIDATES)
		return;
	snprintf(out->path[out->count], PLAT_PATH_MAX, "%s", path);
	out->count++;
}

void mpv_api_candidates(const char *plugin_dir, const char *env_override, struct mpv_api_candidates *out)
{
	out->count = 0;
#ifdef _WIN32
	(void)env_override;
	if (plugin_dir && plugin_dir[0]) {
		char p[PLAT_PATH_MAX];
		snprintf(p, sizeof(p), "%s\\libmpv-2.dll", plugin_dir);
		add_candidate(out, p);
	}
	add_candidate(out, "libmpv-2.dll");
#elif defined(__APPLE__)
	(void)plugin_dir;
	add_candidate(out, env_override);
	add_candidate(out, "/opt/homebrew/lib/libmpv.2.dylib");
	add_candidate(out, "/usr/local/lib/libmpv.2.dylib");
	add_candidate(out, "/opt/local/lib/libmpv.2.dylib");
	add_candidate(out, "libmpv.2.dylib");
#else
	(void)plugin_dir;
	add_candidate(out, env_override);
	add_candidate(out, "libmpv.so.2");
#endif
}

bool mpv_api_version_ok(unsigned long v)
{
	return v >= MPV_API_MIN_VERSION;
}

void mpv_api_unload(void)
{
	memset(&mpvapi, 0, sizeof(mpvapi));
	if (g_lib) {
		plat_dlclose(g_lib);
		g_lib = NULL;
	}
}

bool mpv_api_load_path(const char *path, char *err, size_t err_size)
{
	char reason[512];
	mpv_api_unload();

	void *lib = plat_dlopen(path);
	if (!lib) {
		plat_dlerror(reason, sizeof(reason));
#ifdef _WIN32
		bool missing_dependency = plat_file_exists(path) && strstr(reason, "(error 126)") != NULL;
#else
		bool missing_dependency = false;
#endif
		if (missing_dependency) {
			snprintf(err, err_size,
				 "%s: %s (the file exists, so a library it depends on is missing; on Windows that is "
				 "usually vulkan-1.dll from the graphics driver)",
				 path, reason);
		} else {
			snprintf(err, err_size, "%s: %s", path, reason);
		}
		return false;
	}

	struct mpv_api table;
	memset(&table, 0, sizeof(table));
	for (size_t i = 0; i < sizeof(syms) / sizeof(syms[0]); i++) {
		void *fn = plat_dlsym(lib, syms[i].name);
		if (!fn) {
			snprintf(err, err_size, "%s: missing symbol %s", path, syms[i].name);
			plat_dlclose(lib);
			return false;
		}
		memcpy((char *)&table + syms[i].offset, &fn, sizeof(fn));
	}

	unsigned long version = table.client_api_version();
	if (!mpv_api_version_ok(version)) {
		snprintf(err, err_size, "%s: client API %lu.%lu is older than the required %lu.%lu", path,
			 version >> 16, version & 0xffff, (unsigned long)(MPV_API_MIN_VERSION >> 16),
			 (unsigned long)(MPV_API_MIN_VERSION & 0xffff));
		plat_dlclose(lib);
		return false;
	}

	mpvapi = table;
	g_lib = lib;
	if (err_size)
		err[0] = 0;
	return true;
}

bool mpv_api_load(const char *plugin_dir, char *err, size_t err_size)
{
	struct mpv_api_candidates c;
	mpv_api_candidates(plugin_dir, plat_getenv("OBS_MPV_LIBMPV"), &c);

	size_t used = 0;
	if (err_size)
		err[0] = 0;
	for (size_t i = 0; i < c.count; i++) {
		char line[PLAT_PATH_MAX + 512];
		if (mpv_api_load_path(c.path[i], line, sizeof(line)))
			return true;
		if (used < err_size) {
			int n = snprintf(err + used, err_size - used, "%s%s", used ? "\n" : "", line);
			if (n > 0)
				used += (size_t)n;
		}
	}
	return false;
}

const char *mpv_api_missing_hint(void)
{
#ifdef _WIN32
	return "libmpv-2.dll belongs next to obs-mpv.dll (it is part of the obs-mpv download).";
#elif defined(__APPLE__)
	return "Install mpv with Homebrew: brew install mpv (or set OBS_MPV_LIBMPV to the path of libmpv.2.dylib).";
#else
	return "Install libmpv with your package manager (Debian/Ubuntu: sudo apt install libmpv2), "
	       "or set OBS_MPV_LIBMPV to the path of libmpv.so.2.";
#endif
}
