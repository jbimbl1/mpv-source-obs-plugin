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
 * Receives the raw PCM that mpv's "pcm" audio output writes to a named pipe
 * (Windows) or a FIFO (macOS, Linux) and hands it to a callback in whole
 * frames. Pure OS API through audio-pipe.h and platform.h, no libobs or
 * libmpv dependency so it can be unit tested.
 *
 * mpv is configured by the caller with:
 *   ao=pcm  ao-pcm-waveheader=no  ao-pcm-file=<mpv_audio_pipe_path()>
 *   audio-format=float  audio-samplerate=48000  audio-channels=stereo
 *
 * Timestamps follow a sample clock anchored at the arrival of the first chunk
 * of a connection, and delivery is throttled so audio is never handed over
 * more than MPV_AUDIO_MAX_LEAD_NS ahead of its play time. mpv keeps audio
 * within ~1.4 s of the video clock when there is video, so this only kicks in
 * for audio-only files, whose untimed pcm output would otherwise race ahead.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MPV_AUDIO_RATE 48000
#define MPV_AUDIO_CHANNELS 2
#define MPV_AUDIO_MAX_LEAD_NS 2000000000ULL

typedef void (*mpv_audio_cb)(void *userdata, const float *interleaved, size_t frames, uint64_t timestamp_ns);
typedef uint64_t (*mpv_audio_clock_fn)(void);

struct mpv_audio;

/* Creates the pipe server and its reader thread. NULL on failure. */
struct mpv_audio *mpv_audio_create(mpv_audio_cb cb, void *userdata);

/* "\\.\pipe\obs-mpv-<pid>-<n>": pass as mpv option ao-pcm-file. */
const char *mpv_audio_pipe_path(const struct mpv_audio *a);

/* Replaces the timestamp clock (tests); NULL restores the monotonic default. */
void mpv_audio_set_clock(struct mpv_audio *a, mpv_audio_clock_fn now);

/* Stops the reader thread (even while blocked) and frees everything. */
void mpv_audio_destroy(struct mpv_audio *a);
