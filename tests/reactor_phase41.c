#include "../internal/pal.h"
#include <assert.h>
#include <unistd.h>
#include <string.h>
int main(void){int p[2];pal_waitset*w;pal_event e;char c='x';assert(pipe(p)==0);w=pal_wait_create(2);assert(w);assert(pal_wait(w,&e,1,0)==0);assert(pal_watch_add(w,(pal_socket)p[0],PAL_READ,77)==P2P_OK);assert(pal_wait(w,&e,1,0)==0);assert(write(p[1],&c,1)==1);assert(pal_wait(w,&e,1,1000)==1);assert(e.token==77&&(e.events&PAL_READ));assert(pal_watch_mod(w,(pal_socket)p[0],PAL_READ,78)==P2P_OK);assert(pal_wait(w,&e,1,0)==1&&e.token==78);assert(pal_watch_del(w,(pal_socket)p[0])==P2P_OK);assert(pal_watch_del(w,(pal_socket)p[0])==P2P_NOT_FOUND);assert(pal_wait(w,&e,1,0)==0);pal_wait_destroy(w);close(p[0]);close(p[1]);return 0;}
