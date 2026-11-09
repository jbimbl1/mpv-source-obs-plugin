/*
 * Receives the raw PCM that mpv's "pcm" audio output writes to a named pipe
 * and hands it to a callback in whole frames. Pure Win32, no libobs or libmpv
 * dependency so it can be unit tested.
 *
 * mpv is configured by the caller with:
 *   ao=pcm  ao-pcm-waveheader=no  ao-pcm-file=<mpv_audio_pipe_path()>
 *   audio-format=float  audio-samplerate=48000  audio-channels=stereo
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MPV_AUDIO_RATE 48000
#define MPV_AUDIO_CHANNELS 2

typedef void (*mpv_audio_cb)(void *userdata, const float *interleaved, size_t frames, uint64_t timestamp_ns);
typedef uint64_t (*mpv_audio_clock_fn)(void);

struct mpv_audio;

/* Creates the pipe server and its reader thread. NULL on failure. */
struct mpv_audio *mpv_audio_create(mpv_audio_cb cb, void *userdata);

/* "\\.\pipe\obs-mpv-<pid>-<n>": pass as mpv option ao-pcm-file. */
const char *mpv_audio_pipe_path(const struct mpv_audio *a);

/*
 * When paced, the reader never delivers audio faster than real time. Used for
 * audio-only files, where mpv's untimed pcm output would otherwise run ahead.
 */
void mpv_audio_set_paced(struct mpv_audio *a, bool paced);

/* Replaces the timestamp clock (tests); NULL restores the monotonic default. */
void mpv_audio_set_clock(struct mpv_audio *a, mpv_audio_clock_fn now);

/* Stops the reader thread (even while blocked) and frees everything. */
void mpv_audio_destroy(struct mpv_audio *a);
