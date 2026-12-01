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

#include "options.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

static char *dup_range(const char *begin, const char *end)
{
	size_t len = (size_t)(end - begin);
	char *s = malloc(len + 1);
	if (!s)
		return NULL;
	memcpy(s, begin, len);
	s[len] = 0;
	return s;
}

void options_list_init(struct mpv_opt_list *list)
{
	list->items = NULL;
	list->count = 0;
	list->capacity = 0;
}

void options_list_add(struct mpv_opt_list *list, const char *key, const char *value)
{
	if (list->count == list->capacity) {
		size_t cap = list->capacity ? list->capacity * 2 : 8;
		struct mpv_opt *items = realloc(list->items, cap * sizeof(*items));
		if (!items)
			return;
		list->items = items;
		list->capacity = cap;
	}
	list->items[list->count].key = dup_range(key, key + strlen(key));
	list->items[list->count].value = dup_range(value, value + strlen(value));
	list->count++;
}

void options_list_free(struct mpv_opt_list *list)
{
	for (size_t i = 0; i < list->count; i++) {
		free(list->items[i].key);
		free(list->items[i].value);
	}
	free(list->items);
	options_list_init(list);
}

static bool is_space(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

static void trim(const char **begin, const char **end)
{
	while (*begin < *end && is_space(**begin))
		(*begin)++;
	while (*end > *begin && is_space(*(*end - 1)))
		(*end)--;
}

static bool parse_line(const char *begin, const char *end, struct mpv_opt_list *out)
{
	trim(&begin, &end);
	if (begin == end || *begin == '#')
		return false;

	if (end - begin >= 2 && begin[0] == '-' && begin[1] == '-')
		begin += 2;

	const char *eq = memchr(begin, '=', (size_t)(end - begin));
	const char *key_begin = begin;
	const char *key_end = eq ? eq : end;
	const char *val_begin = eq ? eq + 1 : NULL;
	const char *val_end = eq ? end : NULL;

	trim(&key_begin, &key_end);
	if (key_begin == key_end)
		return false;

	char *key = dup_range(key_begin, key_end);
	char *value;
	if (eq) {
		trim(&val_begin, &val_end);
		value = dup_range(val_begin, val_end);
	} else {
		static const char yes[] = "yes";
		value = dup_range(yes, yes + sizeof(yes) - 1);
	}

	if (key && value)
		options_list_add(out, key, value);
	free(key);
	free(value);
	return true;
}

int options_parse_extra(const char *text, struct mpv_opt_list *out)
{
	if (!text)
		return 0;

	int added = 0;
	const char *line = text;
	for (;;) {
		const char *nl = strchr(line, '\n');
		const char *end = nl ? nl : line + strlen(line);
		if (parse_line(line, end, out))
			added++;
		if (!nl)
			break;
		line = nl + 1;
	}
	return added;
}

const char *options_ytdl_format(const char *quality)
{
	if (quality) {
		if (strcmp(quality, "best") == 0)
			return "bestvideo+bestaudio/best";
		if (strcmp(quality, "720") == 0)
			return "bestvideo[height<=?720]+bestaudio/best[height<=?720]";
		if (strcmp(quality, "480") == 0)
			return "bestvideo[height<=?480]+bestaudio/best[height<=?480]";
	}
	return "bestvideo[height<=?1080]+bestaudio/best[height<=?1080]";
}

/* Must be a runnable file: fopen() would accept a directory on POSIX and an ANSI-only path on Windows. */
static bool default_file_exists(const char *path)
{
	return plat_file_is_executable(path);
}

static options_file_exists_fn file_exists = default_file_exists;

void options_set_file_exists(options_file_exists_fn fn)
{
	file_exists = fn ? fn : default_file_exists;
}

static bool try_candidate(const char *dir, size_t dir_len, char *out, size_t out_size)
{
	if (dir_len == 0)
		return false;
	bool has_sep = dir[dir_len - 1] == '\\' || dir[dir_len - 1] == '/';
	int n = snprintf(out, out_size, "%.*s%s" PLAT_YTDLP_EXE, (int)dir_len, dir, has_sep ? "" : PLAT_PATH_SEP_STR);
	if (n < 0 || (size_t)n >= out_size)
		return false;
	return file_exists(out);
}

size_t options_ytdlp_extra_dirs(const char **out, size_t max)
{
	size_t n = 0;
#ifdef _WIN32
	(void)out;
	(void)max;
#elif defined(__APPLE__)
	static char local_bin[PLAT_PATH_MAX];
	const char *home = plat_getenv("HOME");
	if (n < max)
		out[n++] = "/opt/homebrew/bin";
	if (n < max)
		out[n++] = "/usr/local/bin";
	if (home && n < max) {
		snprintf(local_bin, sizeof(local_bin), "%s/.local/bin", home);
		out[n++] = local_bin; /* pipx */
	}
#else
	static char local_bin[PLAT_PATH_MAX];
	const char *home = plat_getenv("HOME");
	if (home && n < max) {
		snprintf(local_bin, sizeof(local_bin), "%s/.local/bin", home);
		out[n++] = local_bin;
	}
	if (n < max)
		out[n++] = "/usr/local/bin";
#endif
	return n;
}

bool options_find_ytdlp(const char *configured, const char *plugin_dir, char *out, size_t out_size)
{
	if (!out || out_size == 0)
		return false;
	out[0] = 0;

	if (configured && configured[0]) {
		if (file_exists(configured)) {
			snprintf(out, out_size, "%s", configured);
			return true;
		}
	}

	if (plugin_dir && plugin_dir[0]) {
		if (try_candidate(plugin_dir, strlen(plugin_dir), out, out_size))
			return true;
	}

	const char *extra[8];
	size_t n_extra = options_ytdlp_extra_dirs(extra, 8);
	for (size_t i = 0; i < n_extra; i++) {
		if (try_candidate(extra[i], strlen(extra[i]), out, out_size))
			return true;
	}

	const char *path = plat_getenv("PATH");
	if (path) {
		const char *p = path;
		while (*p) {
			const char *sep = strchr(p, PLAT_PATH_LIST_SEP);
			const char *end = sep ? sep : p + strlen(p);
			const char *b = p;
			const char *e = end;
			trim(&b, &e);
#ifdef _WIN32
			if (e - b >= 2 && *b == '"' && *(e - 1) == '"') {
				b++;
				e--;
			}
#endif
			if (try_candidate(b, (size_t)(e - b), out, out_size))
				return true;
			if (!sep)
				break;
			p = sep + 1;
		}
	}

	out[0] = 0;
	return false;
}
