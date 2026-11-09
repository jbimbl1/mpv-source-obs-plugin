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
static const char *existing_paths[4];

static bool fake_exists(const char *path)
{
	for (size_t i = 0; i < 4; i++) {
		if (existing_paths[i] && _stricmp(existing_paths[i], path) == 0)
			return true;
	}
	return false;
}

static void find_ytdlp_order(void)
{
	char out[512];
	options_set_file_exists(fake_exists);
	_putenv_s("PATH", "C:\\nowhere;\"C:\\tools\";C:\\also\\");

	/* 1. configured path wins when it exists */
	existing_paths[0] = "D:\\bin\\yt-dlp.exe";
	existing_paths[1] = "C:\\plugin\\yt-dlp.exe";
	existing_paths[2] = "C:\\tools\\yt-dlp.exe";
	existing_paths[3] = NULL;
	CHECK(options_find_ytdlp("D:\\bin\\yt-dlp.exe", "C:\\plugin", out, sizeof(out)));
	CHECK_STR(out, "D:\\bin\\yt-dlp.exe");

	/* 2. configured but missing -> plugin dir */
	CHECK(options_find_ytdlp("D:\\missing\\yt-dlp.exe", "C:\\plugin", out, sizeof(out)));
	CHECK_STR(out, "C:\\plugin\\yt-dlp.exe");

	/* 3. nothing configured, not in plugin dir -> PATH (quotes stripped) */
	existing_paths[1] = NULL;
	CHECK(options_find_ytdlp("", "C:\\plugin", out, sizeof(out)));
	CHECK_STR(out, "C:\\tools\\yt-dlp.exe");

	/* 4. PATH entry with trailing backslash is handled */
	existing_paths[2] = "C:\\also\\yt-dlp.exe";
	CHECK(options_find_ytdlp(NULL, "C:\\plugin", out, sizeof(out)));
	CHECK_STR(out, "C:\\also\\yt-dlp.exe");

	/* 5. nowhere -> false, out untouched as empty string */
	existing_paths[2] = NULL;
	out[0] = 'x';
	CHECK(!options_find_ytdlp("", "C:\\plugin", out, sizeof(out)));
	CHECK(out[0] == 0);

	options_set_file_exists(NULL);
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

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_options: all checks passed\n");
	return 0;
}
