#!/bin/sh
# Execute one CI cell from the project root. No benchmark targets here.
set -eu
: "${CC:=cc}"
run() {
    printf '\n== %s: %s ==\n' "$CC" "$*"
    make -j4 CC="$CC" "$@"
}
expect() {
    file=work/$1/test.txt
    if ! grep -q "^$2 " "$file" || grep -Ev "^$2 " "$file" | grep -Eq '^(PASS|FAIL|SKIP) '; then
        printf 'Expected %s in %s\n' "$2" "$file" >&2
        exit 1
    fi
    printf 'Confirmed %s: %s\n' "$2" "$file"
}
process_checks() {
    # Frame parsing needs codec alone; socket tests also need the plan stack.
    if [ "$1" = PASS ]; then
        test "$(cat work/process-frame/test.txt)" = 'process-frame: PASS'
        test -x work/build/test_process_frame
        printf 'Confirmed PASS: work/process-frame/test.txt\n'
    else
        expect process-frame SKIP
        test ! -e work/build/test_process_frame
    fi
    expect process-node "$2"
    expect process-loopback "$2"
    test ! -e work/process-frame/test
    if [ "$2" = SKIP ]; then
        test ! -e work/build/test_process_node
        test ! -e work/build/test_process_loopback
        return
    fi
    test -x work/build/test_process_node
    test -x work/build/test_process_loopback
    node=work/process-node/test.txt
    pair=work/process-loopback/test.txt
    grep -Fx 'PASS Process node: single-socket two-peer duplex and independent send budgets' "$node"
    grep -Fx 'PASS Process node: capacity, cross-peer rejection, pressured removal, slot reuse and recovery' "$node"
    grep -Fx 'PASS Process loopback: 16 requests + echoes per endpoint, distinct IDs, both exited 0 and reaped' "$pair"
    grep -Fx 'PASS Process migration: A -> B -> A, independent paths, stable sessions, bilateral echoes, early B / wrong association / stale A rejected' "$pair"
    grep -Fx 'PASS Process faults: no response, early EOF, supervisor timeout, exact statuses, ECHILD, stable fd count' "$pair"
}
loopbacks() {
    process_checks "$6" "$7"
    # Same dependencies as plan loopback plus data, independent of codec.
    endpoint=${8:-$3}
    grep -q "^$endpoint UDP endpoint:" work/results/phase12/udp_endpoint.txt
    if [ "$endpoint" = PASS ]; then
        test -x work/build/test_udp_endpoint
        ar t work/build/libp2p-core.a | grep -Fx udp_endpoint.o
    else
        test ! -e work/build/test_udp_endpoint
        if ar t work/build/libp2p-core.a | grep -Fx udp_endpoint.o; then exit 1; fi
    fi
    expect phase08-loopback "$1"
    expect phase13-session "$2"
    expect phase14-plan "$3"
    expect phase15-rdv "$4"
    # Dual endpoints share the plan dependencies; session tests need
    # core, path and the wait backend, but neither buffer nor UDP.
    expect dual-loopback "$3"
    expect session-engine "$5"
    if [ "$3" = SKIP ]; then
        test ! -e work/build/test_dual_loopback
    else
        grep -q '^PASS endpoint TX plans:' work/dual-loopback/test.txt
        grep -q '^PASS session RX:' work/dual-loopback/test.txt
        grep -q '^PASS two PAL UDP round trips' work/dual-loopback/test.txt
        grep -q '^PASS stable sid,' work/dual-loopback/test.txt
    fi
    if [ "$5" = SKIP ]; then test ! -e work/build/test_session_engine; fi
    if [ "$4" = SKIP ]; then test ! -e work/build/test_rdv_loopback; fi
}
case ${1-} in
    tiny|standard|full)
        run verify BUILD_PROFILE="$1"
        if [ "$1" = tiny ]; then
            loopbacks PASS SKIP SKIP SKIP SKIP SKIP SKIP
        else
            loopbacks PASS PASS PASS PASS PASS PASS PASS
        fi
        ;;
    trimmed)
        run check BUILD_PROFILE=full ENABLE_servers_stun=0
        loopbacks PASS PASS PASS PASS PASS PASS PASS
        run clean
        for dir in build process-frame process-node process-loopback process-bench lookup-bench; do
            test ! -e "work/$dir"
        done
        # Change selections without cleaning to detect stale results/binaries.
        run check BUILD_PROFILE=standard ENABLE_rdv=0
        loopbacks PASS PASS PASS SKIP PASS PASS PASS
        run check BUILD_PROFILE=standard ENABLE_data=0
        loopbacks PASS PASS PASS PASS PASS PASS SKIP SKIP
        run check BUILD_PROFILE=standard ENABLE_codec=0
        loopbacks PASS PASS PASS PASS PASS SKIP SKIP
        run check BUILD_PROFILE=standard ENABLE_path=0
        loopbacks PASS SKIP SKIP PASS SKIP PASS SKIP
        for module in buffer core pal_socket timer pal_clock pal_poller net; do
            run check BUILD_PROFILE=standard "ENABLE_$module=0"
            case $module in
                buffer|pal_socket) loopbacks SKIP PASS SKIP SKIP PASS PASS SKIP ;;
                *) loopbacks SKIP PASS SKIP SKIP SKIP PASS SKIP ;;
            esac
            case $module in
                timer|pal_clock|pal_poller|net)
                    expect phase42-timer SKIP
                    expect phase43-reactor-timer SKIP
                    grep -q '^PASS Engine poll: unsupported' work/phase07-poll/test.txt ;;
                buffer) expect phase32-pool SKIP ;;
                core) expect phase07-poll SKIP ;;
                pal_socket) grep -q '^SKIP UDP:' work/results/phase12/udp.txt ;;
            esac
        done
        run check BUILD_PROFILE=tiny ENABLE_path=1 ENABLE_rdv=1
        loopbacks PASS PASS PASS PASS PASS SKIP SKIP
        run check BUILD_PROFILE=tiny ENABLE_path=1 ENABLE_rdv=1 ENABLE_codec=1
        loopbacks PASS PASS PASS PASS PASS PASS PASS
        ;;
    *) printf 'usage: sh tests/acceptance.sh tiny|standard|full|trimmed\n' >&2; exit 2 ;;
esac
printf 'PASS acceptance: %s %s\n' "$CC" "$1"
