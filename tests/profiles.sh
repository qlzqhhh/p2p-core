#!/bin/sh
set -eu
# Exercise the actual Makefile without putting probe sources in module trees.
fixture=$(mktemp -d "$TMPDIR/profiles.XXXXXX")
trap 'rm -rf "$fixture"' EXIT
cp -R Makefile core buffer data include internal pal net path tests "$fixture/"
cd "$fixture"
mkdir -p security servers/stun
printf '%s\n' 'int standard_probe;' > security/standard_probe.c
printf '%s\n' 'int full_probe;' > servers/stun/full_probe.c
archive=work/build/libp2p-core.a
run() {
    MAKEFLAGS= MFLAGS= make -s --no-print-directory "$@" PREFIX=/sdk DESTDIR="$fixture/stage" > build.log
}
check() {
    expected=$1
    shift
    rm -rf stage
    run install work/build/test_engine_poll "$@"
    work/build/test_engine_poll
    cmp include/p2p.h stage/sdk/include/p2p.h
    cmp "$archive" stage/sdk/lib/libp2p-core.a
    "$AR" t "$archive" > members
    test "$(tr '\n' ' ' < members)" = "$expected "
    printf 'PASS %s: %s\n' "$*" "$expected"
}
# Lock the default budgets independently of the values used in the tests.
for profile in tiny standard full; do
    run size-report BUILD_PROFILE="$profile"
    if test "$profile" = tiny; then
        grep -Fq 'tiny=1 ordinary=7 timers=4 peers=2 sessions=2 paths=4' build.log
        grep -Fq 'payload=1200 x 8 ' build.log
        grep -Fq 'watches=2 ' build.log
        grep -Fq 'DATA=1 CONTROL=1 ' build.log
    else
        grep -Fq 'tiny=0 ordinary=15 timers=16 peers=8 sessions=8 paths=16' build.log
        grep -Fq 'payload=2048 x 16 ' build.log
        grep -Fq 'watches=8 ' build.log
        grep -Fq 'DATA=2 CONTROL=1 ' build.log
    fi
done
# Derive only core members from source, independently of the built archive.
export LC_ALL=C
test -f core/metadata.c
core_objects=
for src in core/*.c; do
    name=${src##*/}
    core_objects="${core_objects:+$core_objects }${name%.c}.o"
done
base="$core_objects packet_ref.o packet_view.o"
pal='monotonic_posix.o reactor_poll.o udp_posix.o timer.o'
check "$core_objects" BUILD_PROFILE=tiny ENABLE_buffer=0 ENABLE_pal_socket=0 \
    ENABLE_pal_clock=0 ENABLE_pal_poller=0 ENABLE_net=0
run work/build/test_engine BUILD_PROFILE=tiny ENABLE_buffer=0 ENABLE_pal_socket=0 \
    ENABLE_pal_clock=0 ENABLE_pal_poller=0 ENABLE_net=0
work/build/test_engine
check "$base $pal" BUILD_PROFILE=tiny
test ! -d work/build/security
test ! -d work/build/servers
sessions='peer_table.o udp_endpoint.o session_engine.o session_model.o'
check "$base session_engine.o session_model.o standard_probe.o $pal" BUILD_PROFILE=standard ENABLE_data=0
check "$base $sessions standard_probe.o $pal" BUILD_PROFILE=standard ENABLE_codec=0
check "$base $sessions standard_probe.o $pal" BUILD_PROFILE=standard
run work/build/test_session_model work/build/test_session_engine BUILD_PROFILE=standard
work/build/test_session_model
work/build/test_session_engine
test ! -d work/build/servers
check "$base $sessions standard_probe.o $pal full_probe.o" BUILD_PROFILE=full
check "$base $sessions standard_probe.o $pal" BUILD_PROFILE=full ENABLE_servers_stun=0
check "$base standard_probe.o $pal" BUILD_PROFILE=standard ENABLE_path=0
check "$base $sessions $pal" BUILD_PROFILE=tiny ENABLE_path=1
run work/build/test_session_model BUILD_PROFILE=tiny ENABLE_core=0 ENABLE_path=1
work/build/test_session_model
"$AR" t "$archive" > members
test "$(tr '\n' ' ' < members)" = "packet_ref.o packet_view.o session_model.o $pal "
run work/build/test_session_model BUILD_PROFILE=standard ENABLE_core=0 ENABLE_security=0 ENABLE_buffer=0 \
    ENABLE_pal_socket=0 ENABLE_pal_clock=0 ENABLE_pal_poller=0 ENABLE_net=0
work/build/test_session_model
"$AR" t "$archive" > members
test "$(tr '\n' ' ' < members)" = 'session_model.o '
printf '%s\n' 'PASS path model without core or wait backend'
check "$base $pal full_probe.o" BUILD_PROFILE=tiny ENABLE_servers_stun=1
check "$base $pal" BUILD_PROFILE=tiny
check "$base monotonic_posix.o reactor_poll.o timer.o" BUILD_PROFILE=tiny ENABLE_pal_socket=0
check "$core_objects $pal" BUILD_PROFILE=tiny ENABLE_buffer=0
check "$base monotonic_posix.o reactor_poll.o udp_posix.o" BUILD_PROFILE=tiny ENABLE_timer=0
for missing in pal_poller pal_clock net pal_socket timer buffer; do
    run work/build/test_engine_poll BUILD_PROFILE=standard "ENABLE_$missing=0"
    work/build/test_engine_poll
    "$AR" t "$archive" > members
    if grep -Fxq udp_endpoint.o members; then exit 1; fi
done
check "$base $pal" BUILD_PROFILE=tiny
rm -rf stage
run install BUILD_PROFILE=tiny ENABLE_core=0 ENABLE_pal_socket=0 ENABLE_buffer=0 \
    ENABLE_pal_clock=0 ENABLE_pal_poller=0 ENABLE_net=0
test ! -e "$archive"
test ! -e stage/sdk/lib/libp2p-core.a
test ! -e stage/sdk/include/p2p.h
if run modules BUILD_PROFILE=invalid 2>/dev/null; then exit 1; fi
printf '%s\n' 'PASS empty selection and invalid profile rejection'
