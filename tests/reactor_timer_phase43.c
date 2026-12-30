#define _POSIX_C_SOURCE 200809L
#include "../internal/pal.h"
#include "../internal/timer.h"
#include <assert.h>
#include <time.h>
#include <unistd.h>
int main(void) {
  pal_waitset *w=pal_wait_create(1); pal_event e; uint64_t a,b; struct timespec t0,t1; int p[2];
  assert(w); assert(pal_wait(w,&e,1,0)==0);
  assert(clock_gettime(CLOCK_MONOTONIC,&t0)==0);
  assert(pal_wait(w,&e,1,30)==0); /* must block, not spin */
  assert(clock_gettime(CLOCK_MONOTONIC,&t1)==0);
  assert((t1.tv_sec-t0.tv_sec)*1000000000LL+t1.tv_nsec-t0.tv_nsec >= 25000000);
  assert(pipe(p)==0); assert(pal_watch_add(w,(pal_socket)p[0],PAL_READ,1)==P2P_OK);
  assert(pal_watch_add(w,(pal_socket)p[0],PAL_READ,1)==P2P_STATE);
  assert(pal_watch_del(w,(pal_socket)p[0])==P2P_OK);
  assert(pal_watch_del(w,(pal_socket)p[0])==P2P_NOT_FOUND);
  assert(write(p[1],"x",1)==1); assert(pal_wait(w,&e,1,0)==0);
  pal_wait_destroy(w); pal_wait_destroy(NULL); close(p[0]); close(p[1]);
  { reactor_timer_event slots[1], due; reactor_timers q={slots,1,0,0};
    assert(reactor_timer_add(&q,UINT64_MAX,3,&a)==P2P_OK);
    assert(reactor_timer_cancel(&q,a)==P2P_OK); assert(reactor_timer_cancel(&q,a)==P2P_NOT_FOUND);
    assert(reactor_timer_add(&q,0,4,&b)==P2P_OK);
    assert(reactor_timer_wait(&q,NULL,NULL,0,0,&due)==P2P_INVALID);
  }
  (void)t0; return 0;
}
