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
 * libmpv is loaded at runtime: on Windows from the DLL shipped next to the
 * plugin, on macOS and Linux from the system (Homebrew, distro package).
 * Every libmpv entry point the plugin uses is resolved into this table, so
 * no import library is needed and a missing or too-old library produces a
 * readable log message instead of a plugin that fails to load.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <mpv/client.h>
#include <mpv/render.h>

#include "platform.h"

#ifdef __cplusplus
extern "C" {
#endif

struct mpv_api {
	unsigned long (*client_api_version)(void);
	mpv_handle *(*create)(void);
	int (*initialize)(mpv_handle *ctx);
	int (*set_option_string)(mpv_handle *ctx, const char *name, const char *data);
	int (*set_property)(mpv_handle *ctx, const char *name, mpv_format format, void *data);
	int (*command)(mpv_handle *ctx, const char **args);
	int (*observe_property)(mpv_handle *ctx, uint64_t reply_userdata, const char *name, mpv_format format);
	mpv_event *(*wait_event)(mpv_handle *ctx, double timeout);
	void (*wakeup)(mpv_handle *ctx);
	void (*terminate_destroy)(mpv_handle *ctx);
	const char *(*error_string)(int error);
	int (*request_log_messages)(mpv_handle *ctx, const char *min_level);
	int (*render_context_create)(mpv_render_context **res, mpv_handle *mpv, mpv_render_param *params);
	void (*render_context_free)(mpv_render_context *ctx);
	int (*render_context_render)(mpv_render_context *ctx, mpv_render_param *params);
	uint64_t (*render_context_update)(mpv_render_context *ctx);
	void (*render_context_set_update_callback)(mpv_render_context *ctx, mpv_render_update_fn callback,
						   void *callback_ctx);
};

/* All NULL until mpv_api_load*() succeeds; all NULL again after mpv_api_unload(). */
extern struct mpv_api mpvapi;

/* Oldest client API the plugin works with (mpv 0.35). */
#define MPV_API_MIN_VERSION MPV_MAKE_VERSION(2, 0)

#define MPV_API_MAX_CANDIDATES 8

struct mpv_api_candidates {
	char path[MPV_API_MAX_CANDIDATES][PLAT_PATH_MAX];
	size_t count;
};

/*
 * Library locations to try, in order.
 *   Windows: "<plugin_dir>\libmpv-2.dll" (if plugin_dir), then "libmpv-2.dll" (normal search path).
 *   macOS:   env_override (if any), /opt/homebrew/lib/libmpv.2.dylib, /usr/local/lib/libmpv.2.dylib,
 *            /opt/local/lib/libmpv.2.dylib, then "libmpv.2.dylib".
 *   Linux:   env_override (if any), then "libmpv.so.2".
 */
void mpv_api_candidates(const char *plugin_dir, const char *env_override, struct mpv_api_candidates *out);

bool mpv_api_version_ok(unsigned long v);

/*
 * Loads one library file and resolves every table member. On failure err gets
 * "<path>: <reason>" and the table stays (or becomes) unloaded.
 */
bool mpv_api_load_path(const char *path, char *err, size_t err_size);

/*
 * Tries mpv_api_candidates(plugin_dir, $OBS_MPV_LIBMPV) in order. On failure
 * err holds one line per candidate tried.
 */
bool mpv_api_load(const char *plugin_dir, char *err, size_t err_size);

void mpv_api_unload(void);

/* One sentence for the log telling the user how to get libmpv on this platform. */
const char *mpv_api_missing_hint(void);

#ifdef __cplusplus
}
#endif
