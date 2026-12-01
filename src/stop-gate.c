#include "stop-gate.h"

#include <stdlib.h>

struct stop_gate {
	bool stopping;      /* guarded by the owner's lock */
	plat_event_t *idle; /* manual-reset; set whenever no stop is in progress */
};

struct stop_gate *stop_gate_create(void)
{
	struct stop_gate *g = calloc(1, sizeof(*g));
	if (!g)
		return NULL;
	g->idle = plat_event_create(true);
	if (!g->idle) {
		free(g);
		return NULL;
	}
	plat_event_set(g->idle);
	return g;
}

void stop_gate_destroy(struct stop_gate *g)
{
	if (!g)
		return;
	plat_event_destroy(g->idle);
	free(g);
}

bool stop_gate_stopping(const struct stop_gate *g)
{
	return g->stopping;
}

void stop_gate_wait(struct stop_gate *g, plat_mutex_t *lock)
{
	while (g->stopping) {
		plat_mutex_unlock(lock);
		plat_event_wait(g->idle, -1);
		plat_mutex_lock(lock);
	}
}

void stop_gate_begin(struct stop_gate *g, plat_mutex_t *lock)
{
	g->stopping = true;
	plat_event_reset(g->idle);
	plat_mutex_unlock(lock);
}

void stop_gate_end(struct stop_gate *g, plat_mutex_t *lock)
{
	plat_mutex_lock(lock);
	g->stopping = false;
	plat_event_set(g->idle);
}
