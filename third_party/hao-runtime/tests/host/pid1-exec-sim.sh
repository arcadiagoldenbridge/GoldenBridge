#!/bin/sh
# Local PID 1 execution check (no reboot, no disk mounted read-write):
#   ROOT="/Volumes/GoldenGate 2" LIB=build-ts HAO=build-ts/hao tests/host/pid1-exec-sim.sh
#
# tests/host/bind-chain.sh stops at binding. This check goes further: it takes
# the real /sbin/launchd of the guest volume, ad-hoc signs the copy, and runs
# it through the translator with the PID 1 guard on:
#
#   HAO_PID1_SIM=1   hao_pid1_native_blocked() is true in a HAO_TEST_SWITCHES
#                    build, so every shared-cache library is the guest arm64e
#                    image from the volume's dyld_shared_cache_arm64e and no
#                    host-cache code is bound, as in PID 1.
#
# It then requires, in this order:
#   guard      host shared-cache code was refused (the message says so)
#   guest      the dependencies came out of the guest arm64e shared cache
#   bind       the main image bound and loaded (bind-chain.sh covers this)
#   init       the guest initialisers ran under the JIT
#   entry      launchd's LC_MAIN entry point was called
#   nofault    nothing faulted in hao (no SIGSEGV/SIGBUS/SIGILL and no "hao:
#              fault" report)
#
# Native /sbin/launchd aborts when it is not PID 1 (checked on the host: rc=134,
# no output). So does the translated run: that abort comes from launchd's own
# code, not from hao, and is reported, not failed.
#
# LIB/HAO must be a HAO_TEST_SWITCHES build: make B=build-ts REPRO='-ffile-prefix-map=... -DHAO_TEST_SWITCHES'
#   OUT=dir LIB=build-ts [HAO=build-ts/hao] ROOT=volume [PID1_TIMEOUT=1800]
set -u
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
LIB=$(cd "${LIB:-$repo/build-ts}" && pwd)
HAO=${HAO:-$LIB/hao}
ROOT=${ROOT:-/Volumes/GoldenGate\ 2}
TIMEOUT=${PID1_TIMEOUT:-1800}
OUT=${OUT:-$(mktemp -d -t hao-pid1-exec)}
mkdir -p "$OUT" || exit 1
fail=0
check() {  # name ok detail
    if [ "$2" = 1 ]; then r=PASS; else r=FAIL; fail=1; fi
    printf '%-8s %s  %s\n' "$1" "$r" "$3"
}

if ! strings -a "$LIB/libhao.dylib" 2>/dev/null | grep -q 'HAO_PID1_SIM'; then
    echo "pid1-exec-sim: $LIB/libhao.dylib has no HAO_PID1_SIM: build a test build"
    echo "  make B=build-ts REPRO='-ffile-prefix-map=/hao=. -DHAO_TEST_SWITCHES'"
    exit 2
fi
if [ ! -f "$ROOT/sbin/launchd" ]; then
    echo "pid1-exec-sim: $ROOT/sbin/launchd not found; mount the guest volume"
    exit 2
fi
RUN="$OUT/pid1-run"
clang -arch x86_64 -O1 -Wall -o "$RUN" "$here/pid1-run.c" || { echo "pid1-exec-sim: cannot build pid1-run"; exit 2; }
codesign -s - -f "$RUN" >/dev/null 2>&1

GUEST="$OUT/launchd"
cp "$ROOT/sbin/launchd" "$GUEST" && codesign -s - -f "$GUEST" >/dev/null 2>&1 || {
    echo "pid1-exec-sim: cannot prepare the launchd copy"; exit 2; }

"$RUN" "$TIMEOUT" "$HAO" "$ROOT" "$GUEST" -v >"$OUT/run.out" 2>"$OUT/run.err"
rc=$?
end=$(tail -1 "$OUT/run.out")

guarded=$(grep -c 'PID 1 simulation (HAO_PID1_SIM): host shared-cache code is refused' "$OUT/run.err")
guest=$(grep -c ' from the arm64e shared cache at ' "$OUT/run.err")
loaded=$(grep -c '^hao: loaded .*launchd at ' "$OUT/run.err")
init=$(grep -c '^hao: pid1: initializers done: calling the guest entry point' "$OUT/run.err")
entry=$(grep -c '^hao: pid1: initializers done' "$OUT/run.err")
faults=$(grep -c -E '^hao: (fault|crash|SIGSEGV)|resolver returned null' "$OUT/run.err")
last=$(grep '^hao: pid1: ' "$OUT/run.err" | tail -1)

check guard "$([ "$guarded" -gt 0 ] && echo 1 || echo 0)" "host-cache code refused: $guarded"
check guest "$([ "$guest" -gt 0 ] && echo 1 || echo 0)" "guest arm64e cache images mapped: $guest"
check bind  "$([ "$loaded" -gt 0 ] && echo 1 || echo 0)" "main image loaded: $loaded"
check init  "$([ "$init" -gt 0 ] && echo 1 || echo 0)" "initialisers ran: $(grep -c '^hao: pid1: initializers' "$OUT/run.err")"
check entry "$([ "$entry" -gt 0 ] && echo 1 || echo 0)" "${last:-no pid1 trace}"
case $rc in
    139|138|137|135|132) crash=1 ;;
    *) crash=0 ;;
esac
check nofault "$([ "$crash" = 0 ] && [ "$faults" = 0 ] && echo 1 || echo 0)" "rc=$rc faults=$faults ($end)"
[ "$last" != "${last#*initializers done}" ] && [ "$rc" = 134 ] &&
    echo "note: launchd aborted after its entry point, as native launchd does when it is not PID 1"
printf 'OUT=%s\n' "$OUT"
exit $fail
