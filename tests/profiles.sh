#!/bin/sh
set -eu
# Exercise the actual Makefile without putting probe sources in module trees.
fixture=$(mktemp -d "$TMPDIR/profiles.XXXXXX")
trap 'rm -rf "$fixture"' EXIT
cp -R Makefile core include internal pal tests "$fixture/"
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
    run install "$@"
    cmp include/p2p.h stage/sdk/include/p2p.h
    cmp "$archive" stage/sdk/lib/libp2p-core.a
    "$AR" t "$archive" > members
    test "$(tr '\n' ' ' < members)" = "$expected "
    printf 'PASS %s: %s\n' "$*" "$expected"
}
check 'metadata.o udp_posix.o' BUILD_PROFILE=tiny
test ! -d work/build/security
test ! -d work/build/servers
check 'metadata.o standard_probe.o udp_posix.o' BUILD_PROFILE=standard
test ! -d work/build/servers
check 'metadata.o standard_probe.o udp_posix.o full_probe.o' BUILD_PROFILE=full
check 'metadata.o standard_probe.o udp_posix.o' BUILD_PROFILE=full ENABLE_servers_stun=0
check 'metadata.o udp_posix.o full_probe.o' BUILD_PROFILE=tiny ENABLE_servers_stun=1
check 'metadata.o udp_posix.o' BUILD_PROFILE=tiny
check 'metadata.o' BUILD_PROFILE=tiny ENABLE_pal_socket=0
rm -rf stage
run install BUILD_PROFILE=tiny ENABLE_core=0 ENABLE_pal_socket=0
test ! -e "$archive"
test ! -e stage/sdk/lib/libp2p-core.a
if run modules BUILD_PROFILE=invalid 2>/dev/null; then exit 1; fi
printf '%s\n' 'PASS empty selection and invalid profile rejection'
