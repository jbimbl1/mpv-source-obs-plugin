#pragma once

#include <stdbool.h>

/* Registers the "mpv Media" source type with libobs. */
void obs_mpv_register_source(void);

/* UTF-8 directory that holds the plugin binary (set in obs_module_load; "" if unknown). */
const char *obs_mpv_plugin_dir(void);
