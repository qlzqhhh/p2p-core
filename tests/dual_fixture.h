#ifndef TEST_DUAL_FIXTURE_H
#define TEST_DUAL_FIXTURE_H

#include "loopback_fixture.h"
#include "session_engine.h"

/* Zero initialize once; stationary, single owner. The Engine borrows both sockets.
 * Local nodes are address/socket records for the two ordinary loopback peers;
 * only the peers use loop_send. RELAYED is a label, not a relay protocol. */
typedef struct {
    loop_node local, peer;
    pal_addr allowed;
    model_path path;
    uint64_t token;
    unsigned rejected;
} dual_leg;

typedef struct {
    session_engine session;
    p2p_t *ctx;
    p2p_sid sid;
    dual_leg leg[2];
    uint64_t last_token;
    uint64_t now_ms, deadline_ms; /* Test clock; zero deadline means disarmed. */
} dual_fixture;

/* Consumes STARTED only. Select publishes through S1; the returned generation
 * in leg[i].path is required for TX. Unwatch permanently retires a leg's I/O.
 * Finish owns destruction (also after an externally requested stop). */
void dual_start(dual_fixture *f);
p2p_rc dual_select(dual_fixture *f, unsigned i);
/* Owner drives time explicitly. Retry AGAIN with the same input; an expired
 * deadline blocks selection until CLOSED can be published. */
enum { DUAL_RECOVERY_MS = 100 };
p2p_rc dual_fail(dual_fixture *f, model_path failed);
p2p_rc dual_advance(dual_fixture *f, uint64_t now_ms);
p2p_rc dual_send(dual_fixture *f, model_path path, const void *data, uint32_t bytes);
void dual_unwatch(dual_fixture *f, unsigned i);
void dual_finish(dual_fixture *f);
#endif
