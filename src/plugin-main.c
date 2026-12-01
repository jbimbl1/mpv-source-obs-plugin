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

#include <obs-module.h>

#include "mpv-api.h"
#include "mpv-source.h"
#include "platform.h"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("obs-mpv", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Media source that plays files, streams and YouTube URLs through libmpv";
}

static char plugin_dir[PLAT_PATH_MAX];

const char *obs_mpv_plugin_dir(void)
{
	return plugin_dir;
}

bool obs_module_load(void)
{
	if (!plat_plugin_dir(plugin_dir, sizeof(plugin_dir))) {
		plugin_dir[0] = 0;
		blog(LOG_WARNING, "[obs-mpv] could not determine the plugin directory");
	}

	char err[4096];
	if (!mpv_api_load(plugin_dir[0] ? plugin_dir : NULL, err, sizeof(err))) {
		blog(LOG_ERROR, "[obs-mpv] libmpv not found; the mpv Media source will not be available. %s\n%s",
		     mpv_api_missing_hint(), err);
		return false;
	}

	unsigned long v = mpvapi.client_api_version();
	blog(LOG_INFO, "[obs-mpv] plugin version %s loading (OBS %s, libmpv client API %lu.%lu)", OBS_MPV_VERSION,
	     obs_get_version_string(), v >> 16, v & 0xffff);

	obs_mpv_register_source();
	return true;
}

void obs_module_unload(void)
{
	mpv_api_unload();
	blog(LOG_INFO, "[obs-mpv] plugin unloaded");
}
