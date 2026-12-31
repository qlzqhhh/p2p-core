#ifndef P2P_SESSION_MODEL_H
#define P2P_SESSION_MODEL_H

#include "p2p.h"
#include <stdbool.h>

/* Single-owner, zero-initialized once per independent validation fixture.
 * No I/O, wire representation or Engine callbacks. */
enum { MODEL_SESSIONS = 8, MODEL_PATHS = 16 };

typedef struct {
    p2p_path_id id; /* stable for the lifetime of this path */
    uint64_t generation; /* changes when selected, including re-selection */
} model_path;

typedef struct {
    p2p_sid sid;
    uint32_t mode, state;
    model_path active;
} model_session;

typedef struct {
    model_session sessions[MODEL_SESSIONS];
    struct {
        p2p_sid owner;
        uint32_t kind;
        model_path handle;
    } paths[MODEL_PATHS];
    /* Published limits and shared attempt credits, one per session slot. */
    struct { uint16_t payload, budget, remaining; } plans[MODEL_SESSIONS];
    uint64_t last_sid, last_path, last_generation;
} session_model;

/* Local simulated decisions, NOT authentication. Pending sessions have no paths. */
p2p_rc model_open(session_model *, uint32_t mode, p2p_sid *out);
p2p_rc model_authorize(session_model *, p2p_sid, bool allowed, bool verified);
p2p_rc model_snapshot(const session_model *, p2p_sid, model_session *out);
/* Add only already-checked paths. Selection returns the refreshed handle.
 * Remove is explicit control; late failures must use model_fail_active.
 * Successful transitions return one synchronous event type or zero. */
p2p_rc model_add(session_model *, p2p_sid, uint32_t kind, model_path *out);
p2p_rc model_select(session_model *, p2p_sid, model_path *path, uint32_t *event);
p2p_rc model_remove(session_model *, p2p_sid, model_path path, uint32_t *event);
p2p_rc model_fail_active(session_model *, p2p_sid, model_path path, uint32_t *event);
p2p_rc model_close(session_model *, p2p_sid, uint32_t *event);

/* Borrowed snapshot. Keep the owning model stationary and alive. Copies
 * share credits. One immutable configuration per active generation. */
typedef struct {
    const session_model *owner;
    unsigned slot;
    p2p_sid sid;
    model_path path;
    uint16_t max_payload, budget;
} active_data_plan;

p2p_rc model_plan_bind(session_model *, p2p_sid, uint32_t max_payload,
                       uint32_t budget, active_data_plan *out);
/* Read-only validation of the published plan, independent of TX credits. */
p2p_rc model_plan_check(const session_model *, const active_data_plan *);
/* One credit per admitted TX attempt, even on later transport failure. */
p2p_rc model_plan_take(session_model *, const active_data_plan *, uint32_t bytes);
p2p_rc model_plan_refill(session_model *, const active_data_plan *);

#endif
