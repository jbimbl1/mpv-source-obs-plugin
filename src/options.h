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
 * Pure-C helpers that turn OBS settings into mpv options.
 * No libobs or libmpv dependency so they can be unit tested.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

struct mpv_opt {
	char *key;
	char *value;
};

struct mpv_opt_list {
	struct mpv_opt *items;
	size_t count;
	size_t capacity;
};

void options_list_init(struct mpv_opt_list *list);
void options_list_add(struct mpv_opt_list *list, const char *key, const char *value);
void options_list_free(struct mpv_opt_list *list);

/*
 * Parses "Additional mpv options" text: one option per line, "key=value" or
 * "--key=value"; whitespace around key, value and '=' is trimmed; blank lines
 * and lines starting with '#' are skipped; a line without '=' becomes
 * key="yes". Values are otherwise kept verbatim. Returns the number of
 * options appended to `out`.
 */
int options_parse_extra(const char *text, struct mpv_opt_list *out);

/* Maps the yt_quality setting ("best", "1080", "720", "480") to an mpv ytdl-format string. */
const char *options_ytdl_format(const char *quality);

typedef bool (*options_file_exists_fn)(const char *path);

/* Replaces the file-existence check (tests); NULL restores the default. */
void options_set_file_exists(options_file_exists_fn fn);

/*
 * Directories searched for yt-dlp before PATH, because OBS started from a
 * desktop launcher often has a minimal PATH: macOS /opt/homebrew/bin,
 * /usr/local/bin and $HOME/.local/bin; Linux $HOME/.local/bin and /usr/local/bin
 * (HOME entries only when HOME is set); Windows none. Writes up to `max` pointers (valid until the next call) and
 * returns how many.
 */
size_t options_ytdlp_extra_dirs(const char **out, size_t max);

/*
 * Finds the yt-dlp executable (PLAT_YTDLP_EXE): `configured` if non-empty and
 * present, then `<plugin_dir>/yt-dlp[.exe]`, then options_ytdlp_extra_dirs(),
 * then each PATH entry. Writes the path to `out` and returns true, or writes
 * "" and returns false.
 */
bool options_find_ytdlp(const char *configured, const char *plugin_dir, char *out, size_t out_size);
