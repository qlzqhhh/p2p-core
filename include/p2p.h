#ifndef P2P_SDK_H
#define P2P_SDK_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef P2P_API
# if defined(_WIN32) && defined(P2P_BUILD_DLL)
#  define P2P_API __declspec(dllexport)
# elif defined(_WIN32) && defined(P2P_USE_DLL)
#  define P2P_API __declspec(dllimport)
# else
#  define P2P_API
# endif
#endif
#if defined(_WIN32)
# define P2P_CALL __cdecl
#else
# define P2P_CALL
#endif
#define P2P_ABI_V1 0x00010000u
#define P2P_WAIT_FOREVER (-1)

typedef struct p2p_engine p2p_t;
typedef uint64_t p2p_sid;      /* local handle; zero is invalid */
typedef uint64_t p2p_path_id;
typedef int32_t p2p_rc;

enum {
 P2P_OK=0, P2P_AGAIN=-1, P2P_INVALID=-2, P2P_NOMEM=-3,
 P2P_UNSUPPORTED=-4, P2P_STATE=-5, P2P_TIMEOUT=-6, P2P_NOT_FOUND=-7,
 P2P_AUTH=-8, P2P_DENIED=-9, P2P_NO_PATH=-10, P2P_TOO_LARGE=-11,
 P2P_SHORT_BUFFER=-12, P2P_IO=-13, P2P_ABI_MISMATCH=-14,
 P2P_CLOSED=-15, P2P_LIMIT=-16, P2P_CANCELLED=-17, P2P_PROTOCOL=-18
};

enum {
 P2P_IP4=4, P2P_IP6=6
};
typedef struct {
 uint8_t family, reserved;
 uint16_t port;                /* host order */
 uint32_t scope_id;
 uint8_t ip[16];               /* network bytes; IPv4 uses the first 4 */
} p2p_endpoint_v1;
typedef struct { uint8_t bytes[32]; } p2p_node_v1;

enum { P2P_UDP=1, P2P_TCP=2 };
enum { P2P_RDV=1, P2P_RELAY=2, P2P_STUN=3 };
enum { P2P_DIRECT_ONLY=0, P2P_AUTO=1, P2P_RELAY_ONLY=2 };
enum { P2P_DIRECT=1, P2P_RELAYED=2 };
enum { P2P_NEW=1, P2P_STARTING=2, P2P_RUNNING=3,
       P2P_STOPPING=4, P2P_STOPPED=5 };
enum { P2P_PENDING=1, P2P_CONNECTING=2, P2P_CONNECTED=3,
       P2P_RECOVERING=4, P2P_ENDED=5 };

enum {
 P2P_OPT_MAX_SESSIONS=0x01, P2P_OPT_QUEUE_BYTES=0x02,
 P2P_OPT_IDENTITY_REF=0x03, P2P_OPT_TRUST_REF=0x04,
 P2P_OPT_IPV4=0x101, P2P_OPT_IPV6=0x102, P2P_OPT_UDP=0x103, P2P_OPT_TCP=0x104,
 P2P_OPT_CONNECT_MS=0x201, P2P_OPT_RELAY_MODE=0x301,
 P2P_OPT_STRATEGY=0x401, P2P_OPT_SECURITY_PROFILE=0x501,
 P2P_OPT_CODEC=0x601, P2P_OPT_LOG_LEVEL=0x801
};
enum { P2P_FEATURE_UDP4=1, P2P_FEATURE_UDP6=2, P2P_FEATURE_TCP4=3,
       P2P_FEATURE_TCP6=4, P2P_FEATURE_RELAY=5, P2P_FEATURE_DNS=6,
       P2P_FEATURE_WAKE=7, P2P_FEATURE_ARENA=8 };
enum {
 P2P_EV_STARTED=1, P2P_EV_STOPPED=2, P2P_EV_ERROR=3,
 P2P_EV_RDV_UP=0x101, P2P_EV_RDV_DOWN=0x102,
 P2P_EV_INCOMING=0x201, P2P_EV_CONNECTED=0x202,
 P2P_EV_RECOVERING=0x203, P2P_EV_CLOSED=0x204,
 P2P_EV_PATH_CHANGED=0x301, P2P_EV_DATA=0x401, P2P_EV_WRITABLE=0x402
};

typedef struct {
 p2p_sid session; p2p_path_id path;
 uint32_t type, channel; int32_t status; uint32_t payload_bytes;
 p2p_node_v1 peer;
} p2p_event_v1;
typedef struct {
 p2p_path_id id; uint32_t kind, transport, state_flags, max_payload;
 uint32_t rtt_us, loss_ppm; p2p_endpoint_v1 local, remote;
} p2p_path_v1;
enum { P2P_PATH_ACTIVE=1, P2P_PATH_AVAILABLE=2 };
typedef struct {
 uint64_t tx_bytes, rx_bytes, tx_packets, rx_packets, dropped_packets;
 uint32_t queued_bytes, reserved;
} p2p_stats_v1;

/* Pass P2P_ABI_V1 as the caller's requirement, not the runtime value. */
P2P_API uint32_t P2P_CALL p2p_abi_version(void);
/* Static diagnostic string; never NULL. Branch on the code, not the text. */
P2P_API const char * P2P_CALL p2p_strerror(p2p_rc code);

/* Single owner thread. Create returns NEW or clears *out on failure.
 * Start requests startup once. Stop cancels startup or stops a running
 * instance; repeated stop is OK. State only observes, never drives progress.
 * Destroy accepts NULL or a live instance in any state, invalidating it. */
P2P_API p2p_rc P2P_CALL p2p_create(uint32_t abi, p2p_t **out);
P2P_API p2p_rc P2P_CALL p2p_state(p2p_t *ctx, uint32_t *state);
P2P_API p2p_rc P2P_CALL p2p_start(p2p_t *ctx);
P2P_API p2p_rc P2P_CALL p2p_stop(p2p_t *ctx);
/* Poll from STARTING until STOPPED. Zero never waits; -1 waits indefinitely
 * subject to internal deadlines. A normal timeout returns OK. */
P2P_API p2p_rc P2P_CALL p2p_poll(p2p_t *ctx, int32_t timeout_ms);
/* FIFO copy. *bytes is capacity on entry (zero for NULL payload). AGAIN
 * means empty. SHORT_BUFFER returns header and size without consuming. */
P2P_API p2p_rc P2P_CALL p2p_next_event_v1(p2p_t *ctx, p2p_event_v1 *out, void *payload, uint32_t *bytes);
P2P_API void P2P_CALL p2p_destroy(p2p_t *ctx);

#ifdef __cplusplus
}
#endif
#endif
