#!/bin/sh
# User-space boot chain check (no reboot, guest volume mounted read-only):
#   ROOT="/Volumes/GoldenGate 2" LIB=build-ts HAO=build-ts/hao tests/host/boot-chain-sim.sh
#
# pid1-exec-sim.sh covers launchd alone. This check runs the whole chain of
# critical boot programs of the volume through the translator with the PID 1
# guard on (HAO_PID1_SIM=1, HAO_TEST_SWITCHES build): every shared-cache
# library is the guest arm64e image and no host-cache code is bound. Each
# program must:
#   guard    have refused host shared-cache code
#   guest    have mapped the guest arm64e cache images
#   load     have bound and loaded its own image
#   init     have run its guest initialisers under the JIT
#   entry    have reached its entry point (init done, hao calls the guest)
#   nofault  not fault in hao (no SIGSEGV/SIGBUS/SIGILL, no "hao: fault")
# A program exits when its entry point returns, loops, or aborts as the native
# one does when it is not PID 1 (rc=134 for launchd). Any exit status counts
# as PASS when the six checks above pass: the harness has no Mach ports, so a
# daemon that reaches its main loop blocks and is stopped by the timeout.
#
#   PROGS="launchd syslogd"  run only these entries
#   BOOT_TIMEOUT=900         per program, seconds
#   OUT=dir                  output directory (default: mktemp)
set -u
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
LIB=$(cd "${LIB:-$repo/build-ts}" && pwd)
HAO=${HAO:-$LIB/hao}
ROOT=${ROOT:-/Volumes/GoldenGate\ 2}
TIMEOUT=${BOOT_TIMEOUT:-900}
OUT=${OUT:-$(mktemp -d -t hao-boot-chain)}
mkdir -p "$OUT/bin" || exit 1
fail=0

PROGS=${PROGS:-"launchd xpcproxy syslogd opendirectoryd securityd cfprefsd distnoted WindowServer loginwindow"}
path_of() {
    case $1 in
        launchd) echo /sbin/launchd ;;
        xpcproxy) echo /usr/libexec/xpcproxy ;;
        syslogd) echo /usr/sbin/syslogd ;;
        opendirectoryd) echo /usr/libexec/opendirectoryd ;;
        securityd) echo /usr/sbin/securityd ;;
        cfprefsd) echo /usr/sbin/cfprefsd ;;
        distnoted) echo /usr/sbin/distnoted ;;
        WindowServer) echo /System/Library/PrivateFrameworks/SkyLight.framework/Resources/WindowServer ;;
        loginwindow) echo /System/Library/CoreServices/loginwindow.app/Contents/MacOS/loginwindow ;;
    esac
}

if ! strings -a "$LIB/libhao.dylib" 2>/dev/null | grep -q 'HAO_PID1_SIM'; then
    echo "boot-chain-sim: $LIB/libhao.dylib has no HAO_PID1_SIM: build a test build"
    echo "  make B=build-ts REPRO='-ffile-prefix-map=/hao=. -DHAO_TEST_SWITCHES'"
    exit 2
fi
if [ ! -f "$ROOT/sbin/launchd" ]; then
    echo "boot-chain-sim: $ROOT/sbin/launchd not found; mount the guest volume"
    exit 2
fi
RUN="$OUT/pid1-run"
clang -arch x86_64 -O1 -Wall -o "$RUN" "$here/pid1-run.c" || { echo "boot-chain-sim: cannot build pid1-run"; exit 2; }
codesign -s - -f "$RUN" >/dev/null 2>&1

printf '%-16s %-5s %-5s %-5s %-5s %-6s %-7s %s\n' program guard guest load init entry nofault "rc / last pid1 line"
for name in $PROGS; do
    rel=$(path_of "$name")
    [ -n "$rel" ] || { echo "$name: unknown program"; fail=1; continue; }
    if [ ! -f "$ROOT$rel" ]; then
        printf '%-16s %s\n' "$name" "MISSING $ROOT$rel"
        fail=1
        continue
    fi
    guest="$OUT/bin/$name"
    cp "$ROOT$rel" "$guest" && codesign -s - -f "$guest" >/dev/null 2>&1 || {
        printf '%-16s %s\n' "$name" "cannot prepare the copy"
        fail=1
        continue
    }
    d="$OUT/$name"
    mkdir -p "$d"
    "$RUN" "$TIMEOUT" "$HAO" "$ROOT" "$guest" -v >"$d/run.out" 2>"$d/run.err"
    rc=$?
    ok() { [ "$1" = 1 ] && printf '1    ' || printf '0    '; }
    guarded=$(grep -c 'PID 1 simulation (HAO_PID1_SIM): host shared-cache code is refused' "$d/run.err")
    guestn=$(grep -c ' from the arm64e shared cache at ' "$d/run.err")
    loaded=$(grep -c "^hao: loaded .*$name at " "$d/run.err")
    init=$(grep -c '^hao: pid1: initializers done: calling the guest entry point' "$d/run.err")
    entry=$(grep -c '^hao: pid1: initializers done' "$d/run.err")
    faults=$(grep -c -E '^hao: (fault|crash|SIGSEGV)|resolver returned null' "$d/run.err")
    last=$(grep '^hao: pid1: ' "$d/run.err" | tail -1)
    case $rc in 139|138|137|135|132) crash=1 ;; *) crash=0 ;; esac
    bad=$([ "$guarded" -gt 0 ] && [ "$guestn" -gt 0 ] && [ "$loaded" -gt 0 ] &&
          [ "$init" -gt 0 ] && [ "$entry" -gt 0 ] && [ "$faults" = 0 ] && [ "$crash" = 0 ] && echo 0 || echo 1)
    [ "$bad" = 1 ] && fail=1
    printf '%-16s %s%s%s%s%s%s rc=%s (%s) %s\n' "$name" \
        "$(ok $([ "$guarded" -gt 0 ] && echo 1 || echo 0))" \
        "$(ok $([ "$guestn" -gt 0 ] && echo 1 || echo 0))" \
        "$(ok $([ "$loaded" -gt 0 ] && echo 1 || echo 0))" \
        "$(ok $([ "$init" -gt 0 ] && echo 1 || echo 0))" \
        "$(ok $([ "$entry" -gt 0 ] && echo 1 || echo 0))" \
        "$(ok $([ "$faults" = 0 ] && [ "$crash" = 0 ] && echo 1 || echo 0))" \
        "$rc" "$last" "$([ "$bad" = 1 ] && echo FAIL || echo PASS)"
done
printf 'OUT=%s\n' "$OUT"
exit $fail
