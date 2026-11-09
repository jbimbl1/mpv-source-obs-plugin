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
 * Finds yt-dlp.exe: `configured` if non-empty and present, then
 * `<plugin_dir>\yt-dlp.exe`, then each PATH entry. Writes the path to `out`
 * and returns true, or writes "" and returns false.
 */
bool options_find_ytdlp(const char *configured, const char *plugin_dir, char *out, size_t out_size);
