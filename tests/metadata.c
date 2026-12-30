#include "p2p.h"
#include "abi.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) {     fprintf(stderr, "FAIL: %s\n", #expr); return 1; } } while (0)
#define CODE(name, value) do {     CHECK(name == (value));     CHECK(strcmp(p2p_strerror(name), #name) == 0); } while (0)

int main(void)
{
    CHECK(sizeof(p2p_rc) == 4 && (p2p_rc)-1 < 0);
    CODE(P2P_OK, 0);
    CODE(P2P_AGAIN, -1);
    CODE(P2P_INVALID, -2);
    CODE(P2P_NOMEM, -3);
    CODE(P2P_UNSUPPORTED, -4);
    CODE(P2P_STATE, -5);
    CODE(P2P_TIMEOUT, -6);
    CODE(P2P_NOT_FOUND, -7);
    CODE(P2P_AUTH, -8);
    CODE(P2P_DENIED, -9);
    CODE(P2P_NO_PATH, -10);
    CODE(P2P_TOO_LARGE, -11);
    CODE(P2P_SHORT_BUFFER, -12);
    CODE(P2P_IO, -13);
    CODE(P2P_ABI_MISMATCH, -14);
    CODE(P2P_CLOSED, -15);
    CODE(P2P_LIMIT, -16);
    CODE(P2P_CANCELLED, -17);
    CODE(P2P_PROTOCOL, -18);
    CHECK(strcmp(p2p_strerror(1), "P2P_UNKNOWN") == 0);
    CHECK(strcmp(p2p_strerror(-19), "P2P_UNKNOWN") == 0);
    CHECK(strcmp(p2p_strerror(-101), "P2P_UNKNOWN") == 0);
    CHECK(strcmp(p2p_strerror(INT32_MIN), "P2P_UNKNOWN") == 0);
    CHECK(strcmp(p2p_strerror(INT32_MAX), "P2P_UNKNOWN") == 0);
    CHECK(P2P_ABI_V1 == 0x00010000u);
    CHECK(p2p_abi_version() == P2P_ABI_V1);
    CHECK(p2p_check_abi(P2P_ABI_V1, p2p_abi_version()) == P2P_OK);
    CHECK(p2p_check_abi(P2P_ABI_V1, 0x0001ffffu) == P2P_OK);
    CHECK(p2p_check_abi(0x00010001u, P2P_ABI_V1) == P2P_ABI_MISMATCH);
    CHECK(p2p_check_abi(P2P_ABI_V1, 0x00020000u) == P2P_ABI_MISMATCH);
    CHECK(p2p_check_abi(0, 0) == P2P_ABI_MISMATCH);
    puts("PASS 19 public codes, unknown codes and SDK ABI rules");
    return 0;
}
