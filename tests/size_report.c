/* Standalone POSIX probe: include the private watch/waitset definitions
 * directly. Do not also link reactor_poll.o. Default profiles only. */
#include "../pal/poller/reactor_poll.c"
#include "loopback_fixture.h"
#include "process_node.h"

#define FIELD(T, f) sizeof(((T *)0)->f)
#define SHOW(T) printf("  " #T "=%zu\n", sizeof(T))
#define ARRAY(T, f) printf("  " #T "." #f "=%zu x %zu = %zu\n", \
    FIELD(T, f[0]), FIELD(T, f) / FIELD(T, f[0]), FIELD(T, f))

static size_t pool(size_t stride, size_t data, size_t count, size_t slab,
                   size_t gen, size_t used, size_t slots)
{
    size_t scan = sizeof(p2p_packet_pool_v1) + slab + gen + used;
    printf("  stride=%zu DATA=%zu CONTROL=%zu slab=%zu generation=%zu used=%zu "
           "free_slots=%zu scan=%zu indexed=%zu\n", stride, data, count - data,
           slab, gen, used, slots, scan, scan + slots);
    return scan + slots;
}

int main(void)
{
    const size_t items = sizeof(watch[ENGINE_WATCHES]);
    const size_t fds = sizeof(struct pollfd[ENGINE_WATCHES]);
    const size_t map = sizeof(uint32_t[ENGINE_WATCHES]);
    const size_t reactor = sizeof(pal_waitset) + items + fds + map;
    const size_t running = sizeof(p2p_t) + reactor;
    size_t indexed;

    printf("  tiny=%d ordinary=%d timers=%d peers=%d sessions=%d paths=%d\n",
           P2P_BUILD_TINY, ENGINE_EVENT_LIMIT, ENGINE_TIMERS, MODEL_PEERS,
           MODEL_SESSIONS, MODEL_PATHS);
    SHOW(p2p_t);
    SHOW(p2p_event_v1);
    SHOW(engine_event);
    ARRAY(p2p_t, events);
    printf("  headers=%zu payload=%zu x %d = %zu\n",
           sizeof(p2p_event_v1[ENGINE_EVENTS]), FIELD(engine_event, payload),
           ENGINE_EVENTS, FIELD(engine_event, payload) * ENGINE_EVENTS);
    SHOW(reactor_timers);
    ARRAY(p2p_t, deadlines);
    printf("  engine_other=%zu\n", sizeof(p2p_t) - FIELD(p2p_t, events)
           - FIELD(p2p_t, deadlines) - FIELD(p2p_t, timers));
    SHOW(pal_waitset);
    SHOW(watch);
    printf("  watches=%d items=%zu fds=%zu map=%zu reactor=%zu running_heap=%zu\n",
           ENGINE_WATCHES, items, fds, map, reactor, running);
    printf("  poll_auto: io=%zu due=%zu\n", sizeof(pal_event[ENGINE_WATCHES]),
           sizeof(reactor_timer_event));
    SHOW(p2p_packet_view_v1);
    SHOW(p2p_packet_ref_v1);
    SHOW(p2p_packet_lease_v1);
    SHOW(p2p_packet_pool_v1);
    ARRAY(p2p_packet_pool_v1, fifo);
    indexed = pool(LOOP_STRIDE, LOOP_DATA, LOOP_SLOTS, FIELD(loop_node, slab),
                   FIELD(loop_node, generation), FIELD(loop_node, used), FIELD(loop_node, slots));
    printf("  running+loop_pool=%zu loop_node=%zu running+loop_node=%zu\n",
           running + indexed, sizeof(loop_node), running + sizeof(loop_node));
#if REPORT_PEER
    SHOW(model_path);
    ARRAY(session_model, sessions);
    ARRAY(session_model, paths);
    ARRAY(session_model, plans);
    SHOW(session_model);
    SHOW(session_engine);
    SHOW(active_data_plan);
    SHOW(data_peer);
    ARRAY(peer_table, peers);
    SHOW(peer_table);
    SHOW(udp_endpoint);
    ARRAY(process_node, meta);
    indexed = pool(PROCESS_MAX_FRAME, PROCESS_DATA, PROCESS_SLOTS, FIELD(process_node, slab),
                   FIELD(process_node, generation), FIELD(process_node, used), FIELD(process_node, slots));
    printf("  running+process_pool+table+1endpoint=%zu process_node=%zu running+process_node=%zu\n",
           running + indexed + sizeof(peer_table) + sizeof(udp_endpoint),
           sizeof(process_node), running + sizeof(process_node));
#else
    puts("  session/path/peer/udp_endpoint: not built");
#endif
    return 0;
}
