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
loopbacks() {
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
            loopbacks PASS SKIP SKIP SKIP SKIP
        else
            loopbacks PASS PASS PASS PASS PASS
        fi
        ;;
    trimmed)
        # Change selections without cleaning to detect stale results/binaries.
        run check BUILD_PROFILE=full ENABLE_servers_stun=0
        loopbacks PASS PASS PASS PASS PASS
        run check BUILD_PROFILE=standard ENABLE_rdv=0
        loopbacks PASS PASS PASS SKIP PASS
        run check BUILD_PROFILE=standard ENABLE_path=0
        loopbacks PASS SKIP SKIP PASS SKIP
        for module in buffer core pal_socket timer pal_clock pal_poller net; do
            run check BUILD_PROFILE=standard "ENABLE_$module=0"
            case $module in
                buffer|pal_socket) loopbacks SKIP PASS SKIP SKIP PASS ;;
                *) loopbacks SKIP PASS SKIP SKIP SKIP ;;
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
        loopbacks PASS PASS PASS PASS PASS
        ;;
    *) printf 'usage: sh tests/acceptance.sh tiny|standard|full|trimmed\n' >&2; exit 2 ;;
esac
printf 'PASS acceptance: %s %s\n' "$CC" "$1"
