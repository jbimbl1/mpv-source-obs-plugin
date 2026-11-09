#pragma once

#include <stdbool.h>

/* Registers the "mpv Media" source type with libobs. */
void obs_mpv_register_source(void);

/* Loads libmpv-2.dll from the plugin directory; false if it is missing. */
bool obs_mpv_load_libmpv(void);

/* UTF-8 directory that holds obs-mpv.dll (valid after obs_mpv_load_libmpv). */
const char *obs_mpv_plugin_dir(void);
