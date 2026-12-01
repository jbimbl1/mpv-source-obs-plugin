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

/* Unit tests for src/mpv-api.c: runtime loading of libmpv through a function table. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mpv-api.h"
#include "platform.h"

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

static void candidates_follow_platform_order(void)
{
	struct mpv_api_candidates c;
#ifdef _WIN32
	mpv_api_candidates("C:\\p", "D:\\ignored\\libmpv-2.dll", &c);
	CHECK(c.count == 2);
	CHECK_STR(c.path[0], "C:\\p\\libmpv-2.dll");
	CHECK_STR(c.path[1], "libmpv-2.dll");
	mpv_api_candidates(NULL, NULL, &c);
	CHECK(c.count == 1);
	CHECK_STR(c.path[0], "libmpv-2.dll");
#elif defined(__APPLE__)
	mpv_api_candidates("/p", "/x/libmpv.dylib", &c);
	CHECK(c.count == 5);
	CHECK_STR(c.path[0], "/x/libmpv.dylib");
	CHECK_STR(c.path[1], "/opt/homebrew/lib/libmpv.2.dylib");
	CHECK_STR(c.path[2], "/usr/local/lib/libmpv.2.dylib");
	CHECK_STR(c.path[3], "/opt/local/lib/libmpv.2.dylib");
	CHECK_STR(c.path[4], "libmpv.2.dylib");
	mpv_api_candidates("/p", NULL, &c);
	CHECK(c.count == 4);
	CHECK_STR(c.path[0], "/opt/homebrew/lib/libmpv.2.dylib");
#else
	mpv_api_candidates("/p", NULL, &c);
	CHECK(c.count == 1);
	CHECK_STR(c.path[0], "libmpv.so.2");
	mpv_api_candidates("/p", "/x.so", &c);
	CHECK(c.count == 2);
	CHECK_STR(c.path[0], "/x.so");
	CHECK_STR(c.path[1], "libmpv.so.2");
#endif
}

static void version_gate(void)
{
	CHECK(!mpv_api_version_ok(MPV_MAKE_VERSION(1, 109)));
	CHECK(mpv_api_version_ok(MPV_MAKE_VERSION(2, 0)));
	CHECK(mpv_api_version_ok(MPV_MAKE_VERSION(2, 5)));
}

static void load_missing_path_reports_error(void)
{
	const char *path = "./no-such-dir/libmpv-nope";
	char err[1024] = {0};
	CHECK(!mpv_api_load_path(path, err, sizeof(err)));
	CHECK(strstr(err, "no-such-dir/libmpv-nope") != NULL);
	CHECK(strlen(err) > strlen(path) + 2);
	CHECK(mpvapi.create == NULL);
}

static void missing_hint_names_install_command(void)
{
	const char *hint = mpv_api_missing_hint();
	CHECK(hint && hint[0]);
#ifdef _WIN32
	CHECK(strstr(hint, "libmpv-2.dll") != NULL);
#elif defined(__APPLE__)
	CHECK(strstr(hint, "brew install mpv") != NULL);
#else
	CHECK(strstr(hint, "libmpv2") != NULL);
#endif
}

static void load_real_library_when_present(void)
{
	char dir[PLAT_PATH_MAX];
	CHECK(plat_plugin_dir(dir, sizeof(dir)));
	char path[PLAT_PATH_MAX * 2];
#ifdef _WIN32
	snprintf(path, sizeof(path), "%s%clibmpv-2.dll", dir, PLAT_PATH_SEP);
#elif defined(__APPLE__)
	snprintf(path, sizeof(path), "%s%clibmpv.2.dylib", dir, PLAT_PATH_SEP);
#else
	snprintf(path, sizeof(path), "%s%clibmpv.so.2", dir, PLAT_PATH_SEP);
#endif
	if (!plat_file_exists(path)) {
		printf("SKIP load_real_library_when_present: %s not present\n", path);
		return;
	}

	char err[1024] = {0};
	/* On Windows the Vulkan loader libmpv imports is copied next to the test too, so
	 * this must load even on machines without a Vulkan-capable graphics driver. */
	bool ok = mpv_api_load_path(path, err, sizeof(err));
	CHECK(ok);
	if (!ok) {
		fprintf(stderr, "  %s\n", err);
		return;
	}
	CHECK(mpvapi.client_api_version != NULL);
	CHECK(mpvapi.client_api_version() >= MPV_API_MIN_VERSION);
	CHECK(mpvapi.error_string(0) != NULL);
	CHECK(mpvapi.render_context_create != NULL);
	mpv_api_unload();
	CHECK(mpvapi.create == NULL);
}

int main(void)
{
	candidates_follow_platform_order();
	version_gate();
	load_missing_path_reports_error();
	missing_hint_names_install_command();
	load_real_library_when_present();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_mpv_api: all checks passed\n");
	return 0;
}
