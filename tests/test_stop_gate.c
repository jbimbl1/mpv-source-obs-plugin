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

/* Unit tests for src/stop-gate.c: serialising starts against an in-flight stop. */
#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "stop-gate.h"

static int failures;

#define CHECK(cond)                                                                 \
	do {                                                                        \
		if (!(cond)) {                                                      \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                                 \
		}                                                                   \
	} while (0)

static uint64_t ms_since(uint64_t t0)
{
	return (plat_monotonic_ns() - t0) / 1000000ULL;
}

static void wait_returns_immediately_when_idle(void)
{
	plat_mutex_t *lock = plat_mutex_create();
	struct stop_gate *g = stop_gate_create();
	CHECK(g != NULL);
	plat_mutex_lock(lock);
	CHECK(!stop_gate_stopping(g));
	uint64_t t0 = plat_monotonic_ns();
	stop_gate_wait(g, lock);
	CHECK(ms_since(t0) < 50);
	plat_mutex_unlock(lock);
	stop_gate_destroy(g);
	plat_mutex_destroy(lock);
}

struct slow_stop {
	plat_mutex_t *lock;
	struct stop_gate *gate;
	volatile long ended;
};

static void slow_stop_thread(void *arg)
{
	struct slow_stop *st = arg;
	plat_mutex_lock(st->lock);
	stop_gate_begin(st->gate, st->lock); /* releases the lock */
	plat_sleep_ms(150);                  /* the slow part: joining player threads */
	stop_gate_end(st->gate, st->lock);   /* re-takes the lock */
	plat_atomic_add(&st->ended, 1);
	plat_mutex_unlock(st->lock);
}

static void wait_blocks_until_stop_ends(void)
{
	struct slow_stop st = {plat_mutex_create(), stop_gate_create(), 0};
	plat_thread_t *t = plat_thread_create(slow_stop_thread, &st);

	/*
	 * Wait until the stop has begun and released the lock. Polling instead of a
	 * fixed sleep: on a loaded CI runner a sleep can overshoot by more than the
	 * whole stop, which would turn this into a test of the scheduler.
	 */
	bool stopping = false;
	for (int i = 0; i < 2000 && !stopping; i++) {
		plat_mutex_lock(st.lock);
		stopping = stop_gate_stopping(st.gate);
		if (!stopping) {
			plat_mutex_unlock(st.lock);
			plat_sleep_ms(1);
		}
	}
	CHECK(stopping); /* the lock is free while the stop runs; we hold it now */
	if (!stopping) {
		plat_thread_join(t);
		stop_gate_destroy(st.gate);
		plat_mutex_destroy(st.lock);
		return;
	}

	/* Ordering is the property: the stop was in flight when the wait began, and the wait returned after it ended. */
	CHECK(st.ended == 0);
	stop_gate_wait(st.gate, st.lock);
	CHECK(st.ended == 1);
	CHECK(!stop_gate_stopping(st.gate));
	plat_mutex_unlock(st.lock);

	plat_thread_join(t);
	stop_gate_destroy(st.gate);
	plat_mutex_destroy(st.lock);
}

/*
 * The shape of mpv-source.c: a resource that is created under the lock and
 * destroyed with the lock released. Without the gate, a start that lands in
 * the release window creates a second resource.
 */
struct slot {
	plat_mutex_t *lock;
	struct stop_gate *gate;
	int *resource; /* NULL when stopped */
	volatile long live;
	volatile long max_live;
	volatile long created;
	volatile long destroyed;
};

static void slot_stop_locked(struct slot *s)
{
	stop_gate_wait(s->gate, s->lock);
	int *res = s->resource;
	if (!res)
		return;
	s->resource = NULL;
	stop_gate_begin(s->gate, s->lock);
	plat_sleep_ms(2); /* slow destroy */
	plat_atomic_add(&s->live, -1);
	plat_atomic_add(&s->destroyed, 1);
	stop_gate_end(s->gate, s->lock);
}

static void slot_start_locked(struct slot *s)
{
	stop_gate_wait(s->gate, s->lock);
	if (s->resource)
		slot_stop_locked(s);
	static int the_resource;
	s->resource = &the_resource;
	long now = plat_atomic_add(&s->live, 1);
	if (now > s->max_live)
		s->max_live = now;
	plat_atomic_add(&s->created, 1);
}

static void slot_worker(void *arg)
{
	struct slot *s = arg;
	for (int i = 0; i < 40; i++) {
		plat_mutex_lock(s->lock);
		if (i % 2)
			slot_stop_locked(s);
		else
			slot_start_locked(s);
		plat_mutex_unlock(s->lock);
	}
}

static void concurrent_starts_and_stops_never_overlap(void)
{
	struct slot s = {plat_mutex_create(), stop_gate_create(), NULL, 0, 0, 0, 0};
	plat_thread_t *t[4];
	for (int i = 0; i < 4; i++)
		t[i] = plat_thread_create(slot_worker, &s);
	for (int i = 0; i < 4; i++)
		plat_thread_join(t[i]);

	plat_mutex_lock(s.lock);
	slot_stop_locked(&s);
	plat_mutex_unlock(s.lock);

	CHECK(s.max_live == 1);
	CHECK(s.live == 0);
	CHECK(s.created == s.destroyed);
	CHECK(s.created > 0);

	stop_gate_destroy(s.gate);
	plat_mutex_destroy(s.lock);
}

int main(void)
{
	wait_returns_immediately_when_idle();
	wait_blocks_until_stop_ends();
	concurrent_starts_and_stops_never_overlap();

	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("test_stop_gate: all checks passed\n");
	return 0;
}
