#define _POSIX_C_SOURCE 200809L
#include "../internal/pal.h"
#include <signal.h>
#include <sys/time.h>
#include <time.h>
#include <assert.h>
#include <unistd.h>
static volatile sig_atomic_t interrupts;

static void interrupted(int signo)
{
    (void)signo;
    /* Bound the test even if every signal restarts the full timeout. */
    if (++interrupts > 12) _exit(1);
}

static void check_budget(pal_waitset *w, int repeated)
{
    struct itimerval timer = {{0, repeated ? 40000 : 0},
                              {0, repeated ? 40000 : 120000}};
    struct itimerval stop = {{0, 0}, {0, 0}};
    struct timespec start, end;
    int64_t elapsed_ns;
    pal_event e;
    interrupts = 0;
    assert(clock_gettime(CLOCK_MONOTONIC, &start) == 0);
    assert(setitimer(ITIMER_REAL, &timer, NULL) == 0);
    assert(pal_wait(w, &e, 1, 220) == 0);
    assert(setitimer(ITIMER_REAL, &stop, NULL) == 0);
    assert(clock_gettime(CLOCK_MONOTONIC, &end) == 0);
    elapsed_ns = (end.tv_sec - start.tv_sec) * 1000000000LL
                 + end.tv_nsec - start.tv_nsec;
    assert(repeated ? interrupts >= 2 : interrupts == 1);
    assert(elapsed_ns >= 215000000 && elapsed_ns < 310000000);
}

int main(void)
{
    struct sigaction sa = {0};
    int p[2];
    pal_waitset *w;
    pal_event e;
    char c = 'x';
    assert(pipe(p) == 0);
    w = pal_wait_create(2);
    assert(w);
    sa.sa_handler = interrupted;
    assert(sigemptyset(&sa.sa_mask) == 0);
    assert(sigaction(SIGALRM, &sa, NULL) == 0);
    check_budget(w, 0);
    check_budget(w, 1);
    assert(pal_wait(w, &e, 1, 0) == 0);
    assert(pal_watch_add(w, (pal_socket)p[0], PAL_READ, 77) == P2P_OK);
    assert(pal_wait(w, &e, 1, 0) == 0);
    assert(write(p[1], &c, 1) == 1);
    assert(pal_wait(w, &e, 1, 1000) == 1);
    assert(e.token == 77 && (e.events & PAL_READ));
    assert(pal_watch_mod(w, (pal_socket)p[0], PAL_READ, 78) == P2P_OK);
    assert(pal_wait(w, &e, 1, 0) == 1 && e.token == 78);
    assert(pal_wait(w, &e, 1, P2P_WAIT_FOREVER) == 1 && e.token == 78);
    assert(pal_watch_del(w, (pal_socket)p[0]) == P2P_OK);
    assert(pal_watch_del(w, (pal_socket)p[0]) == P2P_NOT_FOUND);
    assert(pal_wait(w, &e, 1, 0) == 0);
    pal_wait_destroy(w);
    close(p[0]);
    close(p[1]);
    return 0;
}
