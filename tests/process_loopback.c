#define _POSIX_C_SOURCE 200809L
#include "process_checks.h"
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

enum scenario { NORMAL, MIGRATE, SILENT, EARLY, STALLED };
enum { ROUNDS = 16, FIRST_EPOCH = 77, FAULT_MS = 1500, WAIT_MS = 40,
       NO_RESPONSE = 41, PEER_EOF = 42, LEFT_EARLY = 43 };

static int fd_count(void)
{
    DIR *dir = opendir("/proc/self/fd");
    int count = 0;
    if (!dir) dir = opendir("/dev/fd");
    if (!dir) return -1;
    errno = 0;
    while (readdir(dir)) ++count;
    if (errno) count = -1;
    return closedir(dir) ? -1 : count;
}

/* Each child writes one small atomic record before reading its counterpart.
 * Only ports and test assertions cross these synchronization pipes. */
static void exchange(int out, int in, const void *mine, void *other, size_t size)
{
    LOOP_CHECK(write(out, mine, size) == (ssize_t)size);
    LOOP_CHECK(read(in, other, size) == (ssize_t)size);
}

/* Only acknowledge consumption over the control pipe. Keep the silent
 * socket bound until the requester has observed an empty event queue. */
static int no_reply(process_node *n, unsigned side, int out, int in)
{
    uint8_t byte = 7, ack = 1;
    uint64_t now, deadline;
    uint32_t bytes = 1;
    p2p_event_v1 e;
    process_meta meta;
    if (side) {
        LOOP_CHECK(p2p_poll(n->ctx, 1000) == P2P_OK);
        LOOP_CHECK(process_node_next(n, &e, &meta, &byte, &bytes) == P2P_OK);
        LOOP_CHECK(e.type == P2P_EV_DATA && meta.kind == PROCESS_REQUEST &&
                   meta.sequence == 91 && meta.association == association &&
                   bytes == 1 && byte == 7 && !n->table.peers[0].sent);
        exchange(out, in, &ack, &ack, 1);
        LOOP_CHECK(ack == 1);
        return EXIT_SUCCESS;
    }
    LOOP_CHECK(process_node_send(n, association, PROCESS_REQUEST, 91, &byte, 1) == P2P_OK);
    LOOP_CHECK(read(in, &ack, 1) == 1 && ack == 1);
    LOOP_CHECK(pal_monotonic_ms(&now) == P2P_OK);
    deadline = now + WAIT_MS;
    do {
        LOOP_CHECK(p2p_poll(n->ctx, (int32_t)(deadline - now)) == P2P_OK);
        LOOP_CHECK(process_node_next(n, &e, NULL, &byte, &bytes) == P2P_AGAIN);
        LOOP_CHECK(pal_monotonic_ms(&now) == P2P_OK);
    } while (now < deadline);
    LOOP_CHECK(!n->table.peers[0].received && !n->rejected);
    LOOP_CHECK(write(out, &ack, 1) == 1);
    return NO_RESPONSE;
}

static process_local local_handles(const process_peer *peer)
{
    return (process_local){peer->plan.sid, peer->plan.path.id, peer->plan.path.generation};
}

/* Assertion barrier only. Neither endpoint uses remote handles to route. */
static void selected(process_peer *peer, int out, int in)
{
    process_local mine = local_handles(peer), other;
    exchange(out, in, &mine, &other, sizeof other);
    LOOP_CHECK(other.sid != peer->plan.sid && other.path != peer->plan.path.id &&
               other.generation != peer->plan.path.generation);
}

static void rejected(process_node *n, unsigned expected)
{
    LOOP_CHECK(p2p_poll(n->ctx, 1000) == P2P_OK && !n->ctx->count && n->rejected == expected);
}

static void migrate(process_node *n, unsigned step, unsigned side, int out, int in,
                    process_local first, uint16_t remote_a)
{
    process_peer *peer = process_node_peer(n, association);
    model_path old = peer->plan.path;
    model_session current;
    uint16_t port, local = n->active.addr.port;
    /* Leave one genuine old-epoch request queued on each A. No poll until
     * both endpoints have sent it and announced their next bound ports. */
    if (step == 1)
        LOOP_CHECK(process_node_send(n, association, PROCESS_REQUEST, 99, NULL, 0) == P2P_OK);
    process_node_switch_socket(n);
    exchange(out, in, &n->active.addr.port, &port, sizeof port);
    LOOP_CHECK(n->active.addr.port != local && (port == remote_a) == (step == 2));
    /* B is listening, but the second endpoint still selects A. Consume the
     * early request before installing B, not after the selection barrier. */
    if (step == 1 && side) {
        rejected(n, 1);
        LOOP_CHECK(peer->allowed.port == remote_a && peer->generation == FIRST_EPOCH);
    }
    LOOP_CHECK(process_node_route(n, association, FIRST_EPOCH + step, port) == P2P_OK);
    control(n, P2P_EV_PATH_CHANGED);
    LOOP_CHECK(n->table.count == 1 && peer->plan.sid == first.sid &&
               peer->plan.path.id != old.id && peer->plan.path.generation > old.generation);
    LOOP_CHECK(model_snapshot(&n->table.session.model, first.sid, &current) == P2P_OK &&
               current.state == P2P_CONNECTED && current.active.id == peer->plan.path.id &&
               current.active.generation == peer->plan.path.generation &&
               peer->allowed.port == port && peer->generation == FIRST_EPOCH + step);
    if (step == 2) {
        LOOP_CHECK(peer->plan.path.id == first.path);
        rejected(n, 2);
    } else if (!side) {
        LOOP_CHECK(process_node_send(n, association, PROCESS_REQUEST, 2, NULL, 0) == P2P_OK);
        rejected(n, 1);
    } else {
        /* Right B source, epoch and next sequence; only the association is wrong. */
        uint8_t buf[PROCESS_HEADER];
        process_frame f = {association + 1, FIRST_EPOCH + step, 3, PROCESS_REQUEST, NULL, 0};
        LOOP_CHECK(process_encode(buf, sizeof buf, &f) == sizeof buf);
        LOOP_CHECK(pal_udp_send(NULL, n->active.socket, &peer->allowed, buf, sizeof buf) == P2P_OK);
    }
    selected(peer, out, in);
}

static int endpoint(enum scenario mode, unsigned side, int out, int in)
{
    process_node n = {0};
    process_local first;
    process_peer *peer;
    uint16_t port;
    uint8_t data[2][PROCESS_PAYLOAD];
    unsigned round, i;
    LOOP_CHECK(process_node_start(&n) == P2P_OK);
    if (mode == EARLY) {
        if (side) {
            LOOP_CHECK(read(in, &port, sizeof port) == sizeof port && port);
        } else {
            LOOP_CHECK(write(out, &n.active.addr.port, sizeof port) == sizeof port);
            LOOP_CHECK(read(in, &port, sizeof port) == 0);
        }
        process_node_finish(&n);
        return side ? LEFT_EARLY : PEER_EOF;
    }
    if (side) {
        /* Consume real local handles before announcing the final port. */
        LOOP_CHECK(read(in, &port, sizeof port) == sizeof port);
        LOOP_CHECK(process_node_route(&n, association, 1, port) == P2P_OK);
        process_node_finish(&n);
        LOOP_CHECK(process_node_start(&n) == P2P_OK);
        LOOP_CHECK(write(out, &n.active.addr.port, sizeof port) == sizeof port);
    } else {
        exchange(out, in, &n.active.addr.port, &port, sizeof port);
    }
    LOOP_CHECK(process_node_route(&n, association, FIRST_EPOCH, port) == P2P_OK);
    control(&n, P2P_EV_CONNECTED);
    peer = process_node_peer(&n, association);
    first = local_handles(peer);
    selected(peer, out, in);
    if (mode == STALLED) {
        /* WUNTRACED proves both endpoints reached this point before the
         * supervisor starts its short timeout. A resumed child must fail. */
        raise(SIGSTOP);
        return EXIT_FAILURE;
    }
    if (mode == SILENT) {
        int result = no_reply(&n, side, out, in);
        process_node_stop(&n);
        control(&n, P2P_EV_STOPPED);
        process_node_finish(&n);
        return result;
    }

    for (round = 0; round < (mode == MIGRATE ? 3 : ROUNDS); ++round) {
        uint32_t size = round == ROUNDS - 1 ? PROCESS_PAYLOAD : round * 31;
        uint32_t seq = 2 * round;
        bool moved = mode == MIGRATE && round != 0;
        if (mode == MIGRATE) ++size; /* Non-empty echoes on all three routes. */
        if (moved) migrate(&n, round, side, out, in, first, port);
        for (i = 0; i < size; ++i) {
            data[0][i] = (uint8_t)(i + round);
            data[1][i] = (uint8_t)~data[0][i];
        }
        LOOP_CHECK(process_node_send(&n, association, PROCESS_REQUEST, seq + side,
                                     data[side], size) == P2P_OK);
        receive(&n, PROCESS_REQUEST, seq + (1 - side), data[1 - side], size);
        receive(&n, PROCESS_RESPONSE, seq + side, data[side], size);
        LOOP_CHECK(peer->sent == seq + 2 + (moved ? 2 - side : 0) &&
                   peer->received == seq + 2 && n.rejected == (moved ? round : 0));
    }
    process_node_stop(&n);
    control(&n, P2P_EV_STOPPED);
    process_node_finish(&n);
    return EXIT_SUCCESS;
}

enum outcome { FAILED, COMPLETE, TIMED_OUT };

static enum outcome supervise(enum scenario mode, pid_t children[2], uint64_t deadline)
{
    static const int expected[][2] = {
        {0, 0}, {0, 0}, {NO_RESPONSE, 0}, {PEER_EOF, LEFT_EARLY}
    };
    unsigned stopped = 0;
    while (children[0] || children[1]) {
        uint64_t now;
        unsigned i;
        if (pal_monotonic_ms(&now) != P2P_OK) return FAILED;
        if (now >= deadline) return stopped == 3 ? TIMED_OUT : FAILED;
        for (i = 0; i < 2; ++i) {
            int status;
            pid_t rc;
            if (!children[i]) continue;
            rc = waitpid(children[i], &status, WNOHANG | WUNTRACED);
            if (rc < 0) {
                if (errno == EINTR) continue;
                if (errno == ECHILD) children[i] = 0;
                return FAILED;
            }
            if (!rc) continue;
            if (WIFSTOPPED(status)) {
                if (mode != STALLED || WSTOPSIG(status) != SIGSTOP ||
                    (stopped & (1u << i))) return FAILED;
                stopped |= 1u << i;
                if (stopped == 3 && now + WAIT_MS < deadline) deadline = now + WAIT_MS;
                continue;
            }
            children[i] = 0;
            if (mode == STALLED || !WIFEXITED(status) ||
                WEXITSTATUS(status) != expected[mode][i]) {
                fprintf(stderr, "case %d endpoint %u: unexpected wait status %d\n",
                        mode, i, status);
                return FAILED;
            }
        }
        if ((children[0] || children[1]) && poll(NULL, 0, 1) < 0 && errno != EINTR)
            return FAILED;
    }
    return COMPLETE;
}

/* All parent paths, including partial setup and unexpected child failures,
 * close every pipe end and reap every PID before reporting assertions. */
static bool run(enum scenario mode)
{
    int channel[2][2] = {{-1, -1}, {-1, -1}};
    pid_t children[2] = {0};
    uint64_t start;
    unsigned i, j;
    enum outcome result = FAILED;
    bool clean = true;
    int baseline = fd_count();
    if (baseline < 0 || pal_monotonic_ms(&start) != P2P_OK) return false;
    if (pipe(channel[0]) || pipe(channel[1])) goto cleanup;
    for (i = 0; i < 2; ++i) {
        pid_t pid = fork();
        if (pid < 0) { perror("fork"); goto cleanup; }
        if (!pid) {
            int code;
            LOOP_CHECK(!close(channel[i][0]) && !close(channel[1 - i][1]));
            code = endpoint(mode, i, channel[i][1], channel[1 - i][0]);
            LOOP_CHECK(!close(channel[i][1]) && !close(channel[1 - i][0]));
            LOOP_CHECK(fd_count() == baseline);
            exit(code);
        }
        children[i] = pid;
    }
cleanup:
    for (i = 0; i < 2; ++i)
        for (j = 0; j < 2; ++j)
            if (channel[i][j] >= 0 && close(channel[i][j])) clean = false;
    if (clean && children[0] && children[1])
        result = supervise(mode, children, start + (mode == NORMAL ? 5000 : FAULT_MS));
    for (i = 0; i < 2; ++i)
        if (children[i] && kill(children[i], SIGKILL)) clean = false;
    for (i = 0; i < 2; ++i) {
        int status;
        pid_t rc;
        if (!children[i]) continue;
        do rc = waitpid(children[i], &status, 0); while (rc < 0 && errno == EINTR);
        if (rc != children[i] || !WIFSIGNALED(status) || WTERMSIG(status) != SIGKILL)
            clean = false;
    }
    if (waitpid(-1, NULL, WNOHANG) != -1 || errno != ECHILD) clean = false;
    return clean && fd_count() == baseline && result == (mode == STALLED ? TIMED_OUT : COMPLETE);
}

int main(void)
{
    LOOP_CHECK(run(NORMAL));
    LOOP_CHECK(run(MIGRATE));
    LOOP_CHECK(run(SILENT));
    LOOP_CHECK(run(EARLY));
    LOOP_CHECK(run(STALLED));
    printf("PASS Process loopback: %u requests + echoes per endpoint, distinct IDs, both exited 0 and reaped\n", ROUNDS);
    puts("PASS Process migration: A -> B -> A, independent paths, stable sessions, bilateral echoes, early B / wrong association / stale A rejected");
    puts("PASS Process faults: no response, early EOF, supervisor timeout, exact statuses, ECHILD, stable fd count");
    return EXIT_SUCCESS;
}
