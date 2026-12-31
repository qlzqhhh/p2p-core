#ifndef P2P_SESSION_ENGINE_H
#define P2P_SESSION_ENGINE_H

#include "session_model.h"

/* Zero initialize once. Keep stationary until stop completes or destroy returns.
 * Only the Engine owner may operate on this storage. Use model_snapshot for
 * inspection; never submit session transitions directly to the embedded model. */
typedef struct {
    p2p_t *engine;
    session_model model;
} session_engine;

p2p_rc session_engine_bind(session_engine *, p2p_t *);
/* Atomically open (zero plan) or alternate a configured direct route and
 * publish the new selection. Both handles are unchanged on failure. A nonzero
 * attempt budget is bound to the new plan and route generation. */
p2p_rc session_engine_direct(session_engine *, active_data_plan *, model_path *alternate,
                             uint16_t max_payload, uint16_t max_attempts);
p2p_rc session_engine_open(session_engine *, uint32_t mode, p2p_sid *out);
p2p_rc session_engine_authorize(session_engine *, p2p_sid, bool allowed, bool verified);
p2p_rc session_engine_add(session_engine *, p2p_sid, uint32_t kind, model_path *out);
p2p_rc session_engine_select(session_engine *, p2p_sid, model_path *inout);
p2p_rc session_engine_remove(session_engine *, p2p_sid, model_path);
p2p_rc session_engine_fail_active(session_engine *, p2p_sid, model_path);
/* Includes cancellation of pending sessions. */
p2p_rc session_engine_close(session_engine *, p2p_sid);

#endif
