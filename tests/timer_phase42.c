#include "timer.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "timer check failed at %d: %s\n", __LINE__, #x); \
    exit(EXIT_FAILURE); } } while (0)

int main(void)
{
    reactor_timer_event slots[3], due;
    reactor_timers q = {slots, 3, 0, 0};
    pal_waitset *w = pal_wait_create(1);
    pal_event io;
    uint64_t a, b, c, d = 0, now, end;
    int p[2];
    alarm(5);
    CHECK(w && reactor_timer_add(&q, 0, 0, NULL) == P2P_INVALID);
    CHECK(reactor_timer_wait(&q,w,&io,1,-2,&due) == P2P_INVALID);
    CHECK(!reactor_timer_add(&q, UINT64_MAX, 7, &a));
    CHECK(!reactor_timer_add(&q, 0, 8, &b));
    CHECK(!reactor_timer_add(&q, 0, 9, &c));
    CHECK(reactor_timer_add(&q, 0, 10, &d) == P2P_LIMIT && !d);
    CHECK(!reactor_timer_cancel(&q,b));
    CHECK(!reactor_timer_add(&q, 0, 8, &d) && d != b);
    CHECK(reactor_timer_cancel(&q,b) == P2P_NOT_FOUND);
    CHECK(pipe(p) == 0 && write(p[1],"x",1) == 1);
    CHECK(!pal_watch_add(w,p[0],PAL_READ,99));
    CHECK(reactor_timer_wait(&q,w,&io,1,-1,&due) == 1);
    CHECK(io.token == 99 && due.id == c && due.token == 9);
    CHECK(reactor_timer_cancel(&q,c) == P2P_NOT_FOUND);
    CHECK(reactor_timer_wait(&q,w,&io,1,0,&due) == 1 && due.id == d);
    CHECK(reactor_timer_wait(&q,w,&io,1,-1,&due) == 1 && !due.id);
    CHECK(!pal_watch_del(w,p[0]));
    close(p[0]);
    close(p[1]);
    puts("PASS bounded queue, stale cancellation, FIFO and concurrent readiness");
    CHECK(!pal_monotonic_ms(&now));
    CHECK(!reactor_timer_wait(&q,w,&io,1,3,&due) && !due.id);
    CHECK(!pal_monotonic_ms(&end) && end >= now+3);
    CHECK(!reactor_timer_add(&q,end+10,UINT64_MAX,&b));
    CHECK(!reactor_timer_wait(&q,w,&io,1,-1,&due));
    CHECK(due.id == b && due.token == UINT64_MAX && due.deadline_ms == end+10);
    CHECK(!pal_monotonic_ms(&now) && now >= end+10);
    CHECK(!reactor_timer_cancel(&q,a));
    CHECK(!reactor_timer_wait(&q,w,&io,1,0,&due) && !due.id && !q.count);
    pal_wait_destroy(w);
    puts("PASS finite budget, nearest monotonic deadline, one-shot delivery");
    return 0;
}
