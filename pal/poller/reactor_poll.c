#define _POSIX_C_SOURCE 200809L
#include "../../internal/pal.h"
#include <poll.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <time.h>
#ifndef POLLRDHUP
#define POLLRDHUP 0
#endif

typedef struct { pal_socket socket; short events; uint64_t token; int used; } watch;
struct pal_waitset { uint32_t capacity; watch *items; struct pollfd *fds; uint32_t *map; };
static short to_poll(uint32_t e) { short p=0; if(e&PAL_READ)p|=POLLIN; if(e&PAL_WRITE)p|=POLLOUT; return p; }
static uint32_t from_poll(short p) { uint32_t e=0; if(p&(POLLIN|POLLPRI))e|=PAL_READ; if(p&POLLOUT)e|=PAL_WRITE; if(p&(POLLERR|POLLNVAL))e|=PAL_ERROR; if(p&(POLLHUP|POLLRDHUP))e|=PAL_HUP; return e; }
pal_waitset *pal_wait_create(uint32_t cap) {
    pal_waitset *w; if(!cap||cap>(uint32_t)INT_MAX)return NULL;
    w=(pal_waitset *)calloc(1,sizeof(*w)); if(!w)return NULL;
    w->items=(watch *)calloc(cap,sizeof(*w->items)); w->fds=(struct pollfd *)calloc(cap,sizeof(*w->fds)); w->map=(uint32_t *)calloc(cap,sizeof(*w->map));
    if(!w->items||!w->fds||!w->map){pal_wait_destroy(w);return NULL;} w->capacity=cap;return w;
}
static pal_rc set_watch(pal_waitset *w,pal_socket s,uint32_t ev,uint64_t token,int add) {
    uint32_t i,free_i; if(!w||s==PAL_INVALID_SOCKET||(ev&~(PAL_READ|PAL_WRITE))||!ev)return P2P_INVALID;
    free_i=w->capacity; for(i=0;i<w->capacity;i++){if(w->items[i].used&&w->items[i].socket==s)break;if(!w->items[i].used&&free_i==w->capacity)free_i=i;}
    if(add){if(i<w->capacity)return P2P_STATE;if(free_i==w->capacity)return P2P_LIMIT;i=free_i;}else if(i==w->capacity)return P2P_NOT_FOUND;
    w->items[i].socket=s;w->items[i].events=to_poll(ev);w->items[i].token=token;w->items[i].used=1;return P2P_OK;
}
pal_rc pal_watch_add(pal_waitset*w,pal_socket s,uint32_t e,uint64_t t){return set_watch(w,s,e,t,1);}
pal_rc pal_watch_mod(pal_waitset*w,pal_socket s,uint32_t e,uint64_t t){return set_watch(w,s,e,t,0);}
pal_rc pal_watch_del(pal_waitset*w,pal_socket s){uint32_t i;if(!w||s==PAL_INVALID_SOCKET)return P2P_INVALID;for(i=0;i<w->capacity;i++)if(w->items[i].used&&w->items[i].socket==s){w->items[i].used=0;return P2P_OK;}return P2P_NOT_FOUND;}
pal_rc pal_wait_once(pal_waitset*w,pal_event*out,uint32_t cap,int32_t ms){uint32_t i,n=0,j;int rc;if(!w||(!out&&cap)||ms<P2P_WAIT_FOREVER)return P2P_INVALID;
    for(i=0;i<w->capacity;i++)if(w->items[i].used){w->fds[n].fd=(int)w->items[i].socket;w->fds[n].events=w->items[i].events;w->fds[n].revents=0;w->map[n++]=i;}
    rc=poll(w->fds,(nfds_t)n,ms);
    if(rc<0)return errno==EINTR ? PAL_INTR : P2P_IO;
    if(!rc)return 0;
    j=0;for(i=0;i<n&&j<cap;i++)if(w->fds[i].revents){out[j].token=w->items[w->map[i]].token;out[j].events=from_poll(w->fds[i].revents);out[j].reserved=0;j++;}return (pal_rc)j;
}
pal_rc pal_wait(pal_waitset *w, pal_event *out, uint32_t cap, int32_t ms)
{
    struct timespec start, now;
    int32_t remaining = ms;
    pal_rc rc;
    /* Keep the poll backend usable without the optional pal/clock module. */
    if (ms > 0 && clock_gettime(CLOCK_MONOTONIC, &start)) return P2P_IO;
    for (;;) {
        int64_t elapsed_ns;
        rc = pal_wait_once(w, out, cap, remaining);
        if (rc != PAL_INTR) return rc;
        if (ms <= 0) continue;
        if (clock_gettime(CLOCK_MONOTONIC, &now)) return P2P_IO;
        /* Round the remaining duration up to poll's millisecond precision. */
        elapsed_ns = (now.tv_sec - start.tv_sec) * 1000000000LL
                     + now.tv_nsec - start.tv_nsec;
        if (elapsed_ns >= (int64_t)ms * 1000000) return 0;
        remaining = ms - (int32_t)(elapsed_ns / 1000000);
    }
}
void pal_wait_destroy(pal_waitset*w){if(w){free(w->map);free(w->fds);free(w->items);free(w);}}
