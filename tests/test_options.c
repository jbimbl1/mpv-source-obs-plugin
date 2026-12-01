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

/* Unit tests for src/options.c (no libobs, no libmpv). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "options.h"

static int failures;

#define CHECK(cond)                                                                 \
	do {                                                                        \
		if (!(cond)) {                                                      \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                                 \
		}                                                                   \
	} while (0)

#define CHECK_STR(actual, expected)                                                          \
	do {                                                                                 \
		const char *a_ = (actual);                                                   \
		const char *e_ = (expected);                                                 \
		if (!a_ || strcmp(a_, e_) != 0) {                                            \
			fprintf(stderr, "FAIL %s:%d: expected \"%s\", got \"%s\"\n", __FILE__, \
				__LINE__, e_, a_ ? a_ : "(null)");                           \
			failures++;                                                          \
		}                                                                            \
	} while (0)

static void parse_basic(void)
{
	struct mpv_opt_list list;
	options_list_init(&list);
	int n = options_parse_extra("hwdec=auto\nvolume = 50\n", &list);
	CHECK(n == 2);
	CHECK(list.count == 2);
	CHECK_STR(list.items[0].key, "hwdec");
	CHECK_STR(list.items[0].value, "auto");
	CHECK_STR(list.items[1].key, "volume");
	CHECK_STR(list.items[1].value, "50");
	options_list_free(&list);
}

static void parse_skips_blank_and_comments(void)
{
	struct mpv_opt_list list;
	options_list_init(&list);
	int n = options_parse_extra("\r\n# a comment\n   \n  # indented comment\nspeed=1.5\r\n\n", &list);
	CHECK(n == 1);
	CHECK(list.count == 1);
	CHECK_STR(list.items[0].key, "speed");
	CHECK_STR(list.items[0].value, "1.5");
	options_list_free(&list);
}

static void parse_strips_double_dash_and_splits_at_first_equals(void)
{
	struct mpv_opt_list list;
	options_list_init(&list);
	int n = options_parse_extra("--ytdl-raw-options=cookies=a.txt", &list);
	CHECK(n == 1);
	CHECK_STR(list.items[0].key, "ytdl-raw-options");
	CHECK_STR(list.items[0].value, "cookies=a.txt");
	options_list_free(&list);
}

static void parse_flag_without_value(void)
{
	struct mpv_opt_list list;
	options_list_init(&list);
	int n = options_parse_extra("--fullscreen\nshuffle", &list);
	CHECK(n == 2);
	CHECK_STR(list.items[0].key, "fullscreen");
	CHECK_STR(list.items[0].value, "yes");
	CHECK_STR(list.items[1].key, "shuffle");
	CHECK_STR(list.items[1].value, "yes");
	options_list_free(&list);
}

static void parse_keeps_quotes_and_hash_in_value(void)
{
	struct mpv_opt_list list;
	options_list_init(&list);
	int n = options_parse_extra("sub-file=C:\\My Clips\\#1 \"take\".srt", &list);
	CHECK(n == 1);
	CHECK_STR(list.items[0].key, "sub-file");
	CHECK_STR(list.items[0].value, "C:\\My Clips\\#1 \"take\".srt");
	options_list_free(&list);
}

static void parse_rejects_empty_key(void)
{
	struct mpv_opt_list list;
	options_list_init(&list);
	int n = options_parse_extra("=value\n--\n", &list);
	CHECK(n == 0);
	CHECK(list.count == 0);
	options_list_free(&list);
}

static void parse_null_and_empty(void)
{
	struct mpv_opt_list list;
	options_list_init(&list);
	CHECK(options_parse_extra(NULL, &list) == 0);
	CHECK(options_parse_extra("", &list) == 0);
	CHECK(list.count == 0);
	options_list_free(&list);
}

static void ytdl_format_presets(void)
{
	CHECK_STR(options_ytdl_format("best"), "bestvideo+bestaudio/best");
	CHECK_STR(options_ytdl_format("1080"), "bestvideo[height<=?1080]+bestaudio/best[height<=?1080]");
	CHECK_STR(options_ytdl_format("720"), "bestvideo[height<=?720]+bestaudio/best[height<=?720]");
	CHECK_STR(options_ytdl_format("480"), "bestvideo[height<=?480]+bestaudio/best[height<=?480]");
	CHECK_STR(options_ytdl_format("garbage"), "bestvideo[height<=?1080]+bestaudio/best[height<=?1080]");
	CHECK_STR(options_ytdl_format(NULL), "bestvideo[height<=?1080]+bestaudio/best[height<=?1080]");
}

/* Fake file system for options_find_ytdlp. */
#ifdef _WIN32
#define FX_CONFIGURED "D:\\bin\\yt-dlp.exe"
#define FX_MISSING "D:\\missing\\yt-dlp.exe"
#define FX_PLUGIN_DIR "C:\\plugin"
#define FX_PLUGIN_HIT "C:\\plugin\\yt-dlp.exe"
#define FX_PATH "C:\\nowhere;\"C:\\tools\";C:\\also\\"
#define FX_TOOLS_HIT "C:\\tools\\yt-dlp.exe"
#define FX_ALSO_HIT "C:\\also\\yt-dlp.exe"
#define path_eq(a, b) (_stricmp((a), (b)) == 0)
#else
#define FX_CONFIGURED "/bin/yt-dlp"
#define FX_MISSING "/missing/yt-dlp"
#define FX_PLUGIN_DIR "/plugin"
#define FX_PLUGIN_HIT "/plugin/yt-dlp"
#define FX_PATH "/nowhere:/tools:/also/"
#define FX_TOOLS_HIT "/tools/yt-dlp"
#define FX_ALSO_HIT "/also/yt-dlp"
#define path_eq(a, b) (strcmp((a), (b)) == 0)
#endif

static void set_env(const char *name, const char *value)
{
#ifdef _WIN32
	_putenv_s(name, value);
#else
	setenv(name, value, 1);
#endif
}

static const char *existing_paths[4];

static bool fake_exists(const char *path)
{
	for (size_t i = 0; i < 4; i++) {
		if (existing_paths[i] && path_eq(existing_paths[i], path))
			return true;
	}
	return false;
}

static void find_ytdlp_order(void)
{
	char out[512];
	options_set_file_exists(fake_exists);
	set_env("PATH", FX_PATH);

	/* 1. configured path wins when it exists */
	existing_paths[0] = FX_CONFIGURED;
	existing_paths[1] = FX_PLUGIN_HIT;
	existing_paths[2] = FX_TOOLS_HIT;
	existing_paths[3] = NULL;
	CHECK(options_find_ytdlp(FX_CONFIGURED, FX_PLUGIN_DIR, out, sizeof(out)));
	CHECK_STR(out, FX_CONFIGURED);

	/* 2. configured but missing -> plugin dir */
	CHECK(options_find_ytdlp(FX_MISSING, FX_PLUGIN_DIR, out, sizeof(out)));
	CHECK_STR(out, FX_PLUGIN_HIT);

	/* 3. nothing configured, not in plugin dir -> PATH (quotes stripped on Windows) */
	existing_paths[1] = NULL;
	CHECK(options_find_ytdlp("", FX_PLUGIN_DIR, out, sizeof(out)));
	CHECK_STR(out, FX_TOOLS_HIT);

	/* 4. PATH entry with trailing separator is handled */
	existing_paths[2] = FX_ALSO_HIT;
	CHECK(options_find_ytdlp(NULL, FX_PLUGIN_DIR, out, sizeof(out)));
	CHECK_STR(out, FX_ALSO_HIT);

	/* 5. nowhere -> false, out is the empty string */
	existing_paths[2] = NULL;
	out[0] = 'x';
	CHECK(!options_find_ytdlp("", FX_PLUGIN_DIR, out, sizeof(out)));
	CHECK(out[0] == 0);

	options_set_file_exists(NULL);
}

static void extra_dirs_match_platform(void)
{
	const char *dirs[4];
#ifdef _WIN32
	CHECK(options_ytdlp_extra_dirs(dirs, 4) == 0);
#elif defined(__APPLE__)
	set_env("HOME", "/Users/t");
	size_t n = options_ytdlp_extra_dirs(dirs, 4);
	CHECK(n == 3);
	if (n == 3) {
		CHECK_STR(dirs[0], "/opt/homebrew/bin");
		CHECK_STR(dirs[1], "/usr/local/bin");
		CHECK_STR(dirs[2], "/Users/t/.local/bin");
	}
#else
	set_env("HOME", "/home/t");
	size_t n = options_ytdlp_extra_dirs(dirs, 4);
	CHECK(n == 2);
	if (n == 2) {
		CHECK_STR(dirs[0], "/home/t/.local/bin");
		CHECK_STR(dirs[1], "/usr/local/bin");
	}
#endif
}

static void find_ytdlp_checks_platform_dirs_before_path(void)
{
	char out[512];
	options_set_file_exists(fake_exists);
	const char *dirs[4];
	size_t n = options_ytdlp_extra_dirs(dirs, 4);
#ifdef _WIN32
	CHECK(n == 0);
	set_env("PATH", "C:\\tools");
	existing_paths[0] = FX_TOOLS_HIT;
	existing_paths[1] = NULL;
	CHECK(options_find_ytdlp(NULL, FX_PLUGIN_DIR, out, sizeof(out)));
	CHECK_STR(out, FX_TOOLS_HIT);
#else
	CHECK(n >= 1);
	char extra_hit[512];
	snprintf(extra_hit, sizeof(extra_hit), "%s/yt-dlp", dirs[0]);
	set_env("PATH", "/tools");
	existing_paths[0] = FX_TOOLS_HIT;
	existing_paths[1] = extra_hit;
	existing_paths[2] = NULL;
	CHECK(options_find_ytdlp(NULL, FX_PLUGIN_DIR, out, sizeof(out)));
	CHECK_STR(out, extra_hit);
#endif
	options_set_file_exists(NULL);
}

/* The default existence probe must reject directories (fopen() accepts them on POSIX). */
static void default_probe_rejects_directories(void)
{
	char out[512];
	options_set_file_exists(NULL);
	set_env("PATH", "");
#ifdef _WIN32
	const char *dir = getenv("SystemRoot") ? getenv("SystemRoot") : "C:\\Windows";
#else
	const char *dir = "/tmp";
#endif
	CHECK(!options_find_ytdlp(dir, NULL, out, sizeof(out)));
	CHECK(out[0] == 0);
}

int main(void)
{
	parse_basic();
	parse_skips_blank_and_comments();
	parse_strips_double_dash_and_splits_at_first_equals();
	parse_flag_without_value();
	parse_keeps_quotes_and_hash_in_value();
	parse_rejects_empty_key();
	parse_null_and_empty();
	ytdl_format_presets();
	find_ytdlp_order();
	extra_dirs_match_platform();
	find_ytdlp_checks_platform_dirs_before_path();
	default_probe_rejects_directories();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_options: all checks passed\n");
	return 0;
}
