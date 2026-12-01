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
 * Serialises "start" against an in-flight "stop" when the stop must release
 * the owner's mutex while it joins threads (the player's callbacks run on those
 * threads and could otherwise deadlock). While a stop is in progress, the lock
 * is free, so a concurrent start would create a second player; callers wait on
 * the gate first. Pure platform code, no libobs, so it can be unit tested.
 *
 * All functions are called with `lock` held by the caller.
 */
#pragma once

#include <stdbool.h>

#include "platform.h"

#ifdef __cplusplus
extern "C" {
#endif

struct stop_gate;

struct stop_gate *stop_gate_create(void);
void stop_gate_destroy(struct stop_gate *g); /* NULL ok */

/* True while a stop is in progress (its owner has released the lock). */
bool stop_gate_stopping(const struct stop_gate *g);

/* Returns, with the lock held, once no stop is in progress. */
void stop_gate_wait(struct stop_gate *g, plat_mutex_t *lock);

/* Marks a stop in progress and RELEASES the lock. Pair with stop_gate_end(). */
void stop_gate_begin(struct stop_gate *g, plat_mutex_t *lock);

/* RE-TAKES the lock and clears the in-progress mark, waking waiters. */
void stop_gate_end(struct stop_gate *g, plat_mutex_t *lock);

#ifdef __cplusplus
}
#endif
