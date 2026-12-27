# Changelog

All notable technical changes to GoldenBridge are documented here.
Versioning follows Semantic Versioning (v0.x.y).

## v0.1.0
- Fork of BridgePatcher/OCLP + hybrid macOS 27.2.1 Golden Gate (26B131) kernel.
- `BootKernelExtensions.kc` (203 kexts, Tahoe).
- `HaoExec.kext`, `IntelCommpage.kext`.
- APFS bypass `is_arv_enabled -> 0` on MacBookPro15,1 (T2, j214kap).

## v0.2.0
- Patched `/usr/lib/dyld` x86_64 (`ignite()`, redirection to
  `dyld_shared_cache_x86_64h`, `validMagic()`).
- Mapping of dyld caches `x86_64h` + `arm64e`.

## v0.3.0
- Blocked native PID 1 fallback `dlsym` (`hao_pid1_native_blocked`).
- Fixed `verbose=2` (`hao=v2`).
- Created user-space simulators `pid1-exec-sim.sh` and `boot-chain-sim.sh`
  (9 system daemons) + persistent log `/private/var/log/hao-boot.log`.

## v0.4.0
- Fixed crashes in `image_index_publish` (`macho.c:387`), `atexit_register(NULL)`,
  `__pthread_init` (`TPIDRRO_EL0` 16 Ko), `SYS_bsdthread_register`,
  Mach syscall signs (`w16`), and `executable_boothash` (`libsystem_malloc`).

## v0.5.0
- Canonical PAC strip (`0x00007fffffffffff`) in interpreter (`a64_interp.c`)
  and JIT (`jit.c`).
- Resolved Swift hash tables (`lookup8`).
- Swift wrapper `ObjCClassWrapperMetadata` (`_swift_getObjCClassMetadata`).
- Validated `launchd`, `xpcproxy`, `syslogd` up to `main()` (3/9 PASS).

## v0.6.0-exp
- Experimental: class-list cleaning in `foreach_realized_class_and_subclass_2`
  (0x180436720): severed host pointers (`0x7ff8...`) and cycles on
  `NSObject` (0x1ed82cf70) and its metaclass (0x1ed82cf98).
- Inverted `cbnz -> cbz` at 0x180436998.
- Nopped PAC `autdb`/`brk` at 0x180410524/0x180410538.
- State: cfprefsd still SIGABRT/SIGSEGV; 0/9 PASS confirmed.
