#!/bin/sh
# Local bind-chain check for a guest system volume (no reboot):
#   ROOT="/Volumes/GoldenGate 2" tests/host/bind-chain.sh
# Copies every program of the boot chain out of ROOT, ad-hoc signs the copy
# (the volume's own signature is not trusted on the running system), and runs
# hao --bind-check on it: the loader maps the image, resolves every import and
# applies every fixup. No guest code runs.
#
# Each program is bound twice:
#   host  the normal path: plans, traps and varsniff from the native cache
#   sim   HAO_BIND_SIM: every host function binds to its own dlsym address, so
#         no plan, trap, resolver or varsniff of the native cache runs. This is
#         the closest local stand-in for a PID 1 whose host cache is not
#         initialized: binding must complete with no crash and no null address
#         without any of that code.
#
# A crash (a signal, "resolver returned null") fails the run. An import listed
# as unresolved is printed: on a host older than ROOT those are symbols the
# host's native libraries do not have, not binding bugs.
#   OUT=dir LIB=build [HAO=build/hao] ROOT=volume
set -u
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
LIB=$(cd "${LIB:-$repo/build}" && pwd)
HAO=${HAO:-$LIB/hao}
ROOT=${ROOT:-/Volumes/GoldenGate\ 2}
OUT=${OUT:-$(mktemp -d -t hao-bind-chain)}
mkdir -p "$OUT" || exit 1
fail=0

run_one() {  # name path-under-root mode
    name=$1
    src="$ROOT/$2"
    mode=$3
    if [ ! -f "$src" ]; then
        printf '%-15s %-4s SKIP  %s not on this volume\n' "$name" "$mode" "$2"
        return
    fi
    bin="$OUT/$name"
    [ -f "$bin" ] || cp "$src" "$bin" && codesign -s - -f "$bin" >/dev/null 2>&1 || {
        printf '%-15s %-4s FAIL  cannot prepare %s\n' "$name" "$mode" "$2"
        fail=1
        return
    }
    if [ "$mode" = sim ]; then simenv="HAO_BIND_SIM=1"; else simenv=""; fi
    tag="$OUT/$name.$mode"
    if command -v timeout >/dev/null 2>&1; then
        timeout -s KILL 300 env -i HOME=/tmp PATH=/usr/bin:/bin HAO_GUEST_ROOT="$ROOT" $simenv \
            "$HAO" -v --bind-check --allow-unsigned "$bin" >"$tag.out" 2>"$tag.err"
        rc=$?
    else   # no timeout(1) on this system: a watchdog kills a hung bind
        env -i HOME=/tmp PATH=/usr/bin:/bin HAO_GUEST_ROOT="$ROOT" $simenv \
            "$HAO" -v --bind-check --allow-unsigned "$bin" >"$tag.out" 2>"$tag.err" &
        p=$!
        ( sleep 300; kill -9 $p 2>/dev/null ) >/dev/null 2>&1 &
        w=$!
        wait $p
        rc=$?
        kill -TERM $w 2>/dev/null
        wait $w 2>/dev/null
    fi
    summary=$(grep -m1 '^hao-bind-check:' "$tag.out")
    nulls=$(grep -c 'resolver returned null' "$tag.err")
    unresolved=$(grep -c 'hao: unresolved import' "$tag.err")
    [ -n "$summary" ] || summary="(no summary; rc=$rc)"
    ok=PASS
    if [ $rc -gt 128 ] || [ "$nulls" -ne 0 ] || [ -z "$summary" ] || ! printf '%s' "$summary" | grep -q 'hao-bind-check:'; then
        ok=FAIL
        fail=1
    fi
    printf '%-15s %-4s %s  rc=%-3s null=%s unresolved=%s  %s\n' "$name" "$mode" "$ok" "$rc" "$nulls" "$unresolved" "$summary"
    [ "$unresolved" -ne 0 ] && grep 'hao: unresolved import' "$tag.err" | sed 's/^/    /'
}

run() {  # name path-under-root
    run_one "$1" "$2" host
    run_one "$1" "$2" sim
}

run launchd       sbin/launchd
run xpcproxy      usr/libexec/xpcproxy
run WindowServer  System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/WindowServer
run loginwindow   System/Library/CoreServices/loginwindow.app/Contents/MacOS/loginwindow
run opendirectoryd usr/libexec/opendirectoryd
run logd          usr/libexec/logd
printf 'OUT=%s\n' "$OUT"
exit $fail
