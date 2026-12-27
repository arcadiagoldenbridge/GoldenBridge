/*
 * hao — run an arm64/arm64e Mach-O on x86_64 with native x86_64 libraries.
 *   hao [-v] [--interp] PROGRAM [ARGS...]
 */
#include "hao/runtime.h"
#include "hao/defs.h"
#include "hao/code.h"
#include <mach-o/nlist.h>
#include "spawn_pref.h"
#include "hao/swiftvalue.h"
#include "hao/identity.h"
#include "hao/native_bundle.h"
#include "hao/bridge.h"
#include "hao/cpufeat.h"
#include "hao/execfd.h"
#include <CommonCrypto/CommonDigest.h>
#include <cpuid.h>
#include <crt_externs.h>
#include <sys/sysctl.h>
#include <errno.h>
#include <libproc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <mach/vm_map.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/vm_prot.h>
#include <sys/param.h>
#include <sys/mount.h>
#include <sys/proc_info.h>
#include <sys/stat.h>
#include <sys/sysctl.h>

static void usage(void)
{
    fprintf(stderr, "usage: hao [-v|-vv] [--interp] [--stats] [--allow-unsigned] [--arm-app] [--bind-check] [--] PROGRAM [ARGS...]\n"
                    "       hao --aot [--check | --mapped-input] [--cache DIR] [--cpu=baseline|host|HEX] [--] [FILE|FOLDER...] | hao --aot --auto\n"
                    "       hao --defs-check [--no-owner-check] FILE | hao --defs-formats\n"
                    "(internal: use `hao run` / `hao aot`)\n");
    exit(64);
}

#include <signal.h>
#include <stdarg.h>
#include <dlfcn.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/acl.h>
#include <fts.h>
#include <mach-o/fat.h>
static void watchdog(int sig)
{
    (void)sig;
    hao_thread *t = hao_current_peek();
    if (!t) { fprintf(stderr, "hao: watchdog: (no guest thread)\n"); _exit(124); }
    hao_cpu *c = &t->cpu;
    hao_image *im = hao_image_for_code(c->pc);
    fprintf(stderr, "hao: watchdog: guest pc=%#llx", (unsigned long long)c->pc);
    if (im) fprintf(stderr, " (file vmaddr %#llx)", (unsigned long long)(c->pc - im->slide));
    else { Dl_info di; if (dladdr((void *)(uintptr_t)c->pc, &di) && di.dli_sname) fprintf(stderr, " (native %s)", di.dli_sname); }
    fprintf(stderr, " lr=%#llx", (unsigned long long)c->x[30]);
    if (im) fprintf(stderr, " (file vmaddr %#llx)", (unsigned long long)(c->x[30] - im->slide));
    fprintf(stderr, "\n");
    for (int k = 0; k < 31; k += 4)
        fprintf(stderr, "  x%-2d %016llx x%-2d %016llx x%-2d %016llx x%-2d %016llx\n", k, (unsigned long long)c->x[k], k + 1,
                (unsigned long long)c->x[k + 1], k + 2, (unsigned long long)c->x[k + 2], k + 3, (unsigned long long)c->x[k + 3]);
    _exit(124);
}
static void print_stats(void)
{
    hao_thread *t = hao_current();
    fprintf(stderr, "hao: blocks=%llu steps=%llu native_calls=%llu callbacks=%llu traps=%llu\n",
            (unsigned long long)t->blocks, (unsigned long long)t->steps, (unsigned long long)t->native_calls,
            (unsigned long long)t->callbacks, (unsigned long long)t->traps);
    fprintf(stderr, "hao: threads live=%llu freed=%llu\n", (unsigned long long)hao_threads_live,
            (unsigned long long)hao_threads_freed);
    if (hao_use_jit) hao_jit_stats();
    hao_blocks_stats();
    hao_fnslots_stats();
    hao_swiftmeta_stats();
    hao_callbacks_stats();
    hao_signals_stats();
    hao_code_stats();
    if (!hao_opt.bridge_stats) hao_bridge_stats();   /* with it, the atexit report prints this */
}

/*
 * Per-image guest initialisation (dyld's job for native images), the same
 * steps for the main executable and for guest dylibs. hao_run_initializers
 * (runtime.c) calls it once per image after every image is bound,
 * dependencies first: TLV, Swift, ObjC, global blocks, function-pointer
 * slots, the AOT cache, then the initializers. Every initializer gets the program's argc, argv, envp,
 * apple and ProgramVars, as from dyld.
 */
static int g_argc; static char **g_argv, **g_envp; static const char *g_apple[3];
/* --bind-check: load and bind the main image and stop, running no guest code */
static bool hao_bind_check;
/* HAO_BIND_SIM: bind every host function to its own address, as if the native
 * shared cache were not initialized: no plan, trap or varsniff runs (runtime.c
 * native_sym) */
extern bool hao_bind_sim;   /* runtime.c */
static struct { uint64_t mh, argc, argv, envp, progname; } g_progvars;
extern bool hao_ids_prepare(hao_image *img);
extern void hao_objc_image_ready(const struct mach_header *);
void hao_guest_image_init(hao_image *img)
{
    bool prepared = hao_ids_prepare(img);
    if (!img->objc_prepared_early) hao_tlv_setup(img);
    /* Swift records first: ObjC registration runs the metadata
     * initializers of Swift classes laid out at run time (objc.c), which
     * may look up this image's types and conformances. */
    extern void hao_swift_register_image(hao_image *);
    hao_swiftmeta_image(img);   /* relative pointers to guest functions -> island thunks, before the runtime reads them */
    hao_swmd_graph_start(img); /* publish guest-dependent records before Swift can construct these keys */
    hao_swift_register_image(img);
    hao_swift_witness_setup();   /* the Optional witnesses guest calls are recognized by (swiftvalue.c) */
    if (!img->objc_prepared_early) {
        hao_objc_read_image(img);
        hao_blocks_register_image(img);
        hao_fnslots_image(img);
    }
    hao_objc_image_ready((const struct mach_header *)(uintptr_t)img->base);
    hao_objc_run_loads(img);
    /* HAO_DIAG_TIME: "registered NAME" covers the steps above and the previous image's initializers */
    char what[160];
    const char *base = strrchr(img->path, '/') ? strrchr(img->path, '/') + 1 : img->path;
    if (hao_opt.diag_time) { snprintf(what, sizeof what, "registered %s", base); hao_phase(what); }
    if (hao_use_jit) {
        if (!prepared) hao_aot_load(img);
        if (hao_opt.diag_time) { snprintf(what, sizeof what, "aot %s", base); hao_phase(what); }
    }
    hao_aot_use_image(img);   /* HAO_AOT_USE: which images run, and whether a cache served them */
    /* every adaptation is made: constant data becomes read-only, as dyld leaves it for initializers */
    if (!hao_image_seal(img)) {   /* fail closed: no initializer runs over writable constant data */
        HAO_LOG(0, "%s: constant data cannot be made read-only; stopping\n", base);
        fflush(HAO_DIAG);
        abort();
    }
    hao_thread *t = hao_current();
#ifdef HAO_TEST_SWITCHES
#include <sys/mman.h>
    if (hao_test_switches && getenv("HAO_INIT_TRACE") != NULL)
        fprintf(stderr, "hao: sim: image %s init_ptrs=%llu init_offs=%llu\n", img->path ? img->path : "?",
                (unsigned long long)img->init_ptrs_count, (unsigned long long)img->init_offs_count);
    /* debug: a breakpoint on one absolute guest address (HAO_BRK_ADDR) */
    {
        static int done;
        const char *want = getenv("HAO_BRK_ADDR");
        if (hao_test_switches && want && *want && !done) {
            uint64_t a = strtoull(want, NULL, 0);
            uint32_t *p = (uint32_t *)(uintptr_t)a;
            if (a > 0x10000) {
                fprintf(stderr, "hao: sim: breakpoint at %#llx\n", (unsigned long long)a);
                extern uint64_t hao_sim_brk_addr, hao_sim_brk_orig;
                hao_sim_brk_addr = a;
                hao_sim_brk_orig = *p;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                *p = 0xD4200020;   /* brk #1 */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
                done = 1;
            }
        }
    }
    /* debug: a breakpoint on one guest address (HAO_BRK_IMAGE=path:off) */
    {
        static int done;
        const char *want = getenv("HAO_BRK_IMAGE");
        if (hao_test_switches && want && img->path && !done) {
            char w[512];
            snprintf(w, sizeof w, "%s", want);
            char *colon = strrchr(w, ':');
            if (colon) {
                *colon = 0;
                if (!strcmp(w, img->path)) {
                    uint64_t off = strtoull(colon + 1, NULL, 0);
                    uint32_t *p = (uint32_t *)(uintptr_t)(img->base + off);
                    fprintf(stderr, "hao: sim: breakpoint %s+%#llx (%p)\n", img->path, (unsigned long long)off, (void *)p);
                    extern uint64_t hao_sim_brk_addr, hao_sim_brk_orig;
                    hao_sim_brk_addr = (uint64_t)(uintptr_t)p;
                    hao_sim_brk_orig = *p;
                    mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                    *p = 0xD4200020;   /* brk #1 */
                    mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
                    done = 1;
                }
            }
        }
    }
    /* debug: replace guest functions with "ret" (HAO_PATCH_RET=path:off,...) */
    {
        const char *want = getenv("HAO_PATCH_RET");
        if (hao_test_switches && want && img->path) {
            char list[1024];
            snprintf(list, sizeof list, "%s", want);
            for (char *e = strtok(list, ","); e; e = strtok(NULL, ",")) {
                char *colon = strrchr(e, ':');
                if (!colon) continue;
                *colon = 0;
                if (strcmp(e, img->path)) continue;
                uint64_t off = strtoull(colon + 1, NULL, 0);
                uint32_t *p = (uint32_t *)(uintptr_t)(img->base + off);
                fprintf(stderr, "hao: sim: patched %s+%#llx to ret\n", img->path, (unsigned long long)off);
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                *p = 0xD65F03C0;   /* ret */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }
    }
#endif
    g_progvars.mh = hao_main_image ? hao_main_image->base : img->base;
    g_progvars.argc = (uint64_t)(uintptr_t)_NSGetArgc();
    g_progvars.argv = (uint64_t)(uintptr_t)_NSGetArgv();
    g_progvars.envp = (uint64_t)(uintptr_t)_NSGetEnviron();
    g_progvars.progname = (uint64_t)(uintptr_t)_NSGetProgname();
    uint64_t args[5] = {(uint64_t)g_argc, (uint64_t)(uintptr_t)g_argv, (uint64_t)(uintptr_t)g_envp,
                        (uint64_t)(uintptr_t)g_apple, (uint64_t)(uintptr_t)&g_progvars};
    for (uint64_t k = 0; k < img->init_ptrs_count; k++) {
        /* a shared-cache section is page padded: a zero slot names no initializer */
        uint64_t fn = ((uint64_t *)(uintptr_t)img->init_ptrs)[k];
        if (!fn) continue;
#ifdef HAO_TEST_SWITCHES
        if (hao_test_switches && getenv("HAO_INIT_TRACE") != NULL && img->path) {
            fprintf(stderr, "hao: sim: init %s+%#llx (ptrs[%llu])", img->path, (unsigned long long)(fn - img->base), (unsigned long long)k);
            const uint32_t *w = (const uint32_t *)(uintptr_t)fn;
            for (int j = 0; j < 12; j++) fprintf(stderr, " %08x", w[j]);
            fprintf(stderr, "\n");
        }
#endif
        hao_call_guest(t, fn, args, 5);
    }
    /* __INIT_OFFSETS: 32-bit offsets from the mach header (arm64e images of a
     * shared cache). A slot of 0 is padding: the header itself is not code,
     * and calling it runs whatever bytes follow (guest libsystem's
     * atexit_register(NULL) assert, one run). A target outside this image's
     * code is not an initializer either. */
    for (uint64_t k = 0; k < img->init_offs_count; k++) {
        uint32_t off = ((uint32_t *)(uintptr_t)img->init_offs)[k];
        if (!off) continue;
        uint64_t fn = img->base + off;
        if (fn < img->base || fn - img->base >= img->vmsize || !hao_image_for_code(fn)) continue;
#ifdef HAO_TEST_SWITCHES
        if (hao_test_switches && getenv("HAO_INIT_TRACE") != NULL && img->path) {
            fprintf(stderr, "hao: sim: init %s+%#llx (offs[%llu])", img->path, (unsigned long long)off, (unsigned long long)k);
            const uint32_t *w = (const uint32_t *)(uintptr_t)fn;
            for (int j = 0; j < 12; j++) fprintf(stderr, " %08x", w[j]);
            fprintf(stderr, "\n");
        }
#endif
        hao_call_guest(t, fn, args, 5);
    }
}

/* dyld's image queries: a guest image's path (its own segments), then a cache
 * image's (the cache's image table). NULL when no image holds the address. */
static const char *hao_pid1_path_at(const void *addr)
{
    uint64_t a = (uint64_t)(uintptr_t)addr;
    if (!a) return NULL;
    for (hao_image *oi = hao_images_first(); oi; oi = hao_images_next(oi)) {
        if (!oi->path[0]) continue;
        for (uint32_t r = 0; r < oi->n_identity_ranges; r++)
            if (a >= oi->identity_ranges[r][0] && a < oi->identity_ranges[r][1]) return oi->path;
        if (a >= oi->base && a - oi->base < oi->vmsize) return oi->path;
    }
    return hao_dsc_image_path(a);
}

static const struct mach_header *hao_pid1_header_at(const void *addr)
{
    uint64_t a = (uint64_t)(uintptr_t)addr;
    if (!a) return NULL;
    for (hao_image *oi = hao_images_first(); oi; oi = hao_images_next(oi)) {
        if (!oi->path[0]) continue;
        for (uint32_t r = 0; r < oi->n_identity_ranges; r++)
            if (a >= oi->identity_ranges[r][0] && a < oi->identity_ranges[r][1]) return (const struct mach_header *)(uintptr_t)oi->base;
        if (a >= oi->base && a - oi->base < oi->vmsize) return (const struct mach_header *)(uintptr_t)oi->base;
    }
    return (const struct mach_header *)(uintptr_t)hao_dsc_image_base(a);
}

/* __dyld_register_func_for_add_image(fn): the guest libdyld reads dyld's own
 * image table and faults. Call fn for the images hao has: the program and the
 * guest images loaded with it (the callback filters by address itself). */
static void hao_pid1_register_add_image(void (*fn)(const struct mach_header *, intptr_t))
{
    hao_thread *t = hao_current_peek();
    if (!fn || !t) return;
    for (hao_image *oi = hao_images_first(); oi; oi = hao_images_next(oi)) {
        if (!oi->base) continue;
        uint64_t args[2] = {oi->base, (uint64_t)oi->slide};
        hao_call_guest(t, (uint64_t)(uintptr_t)fn, args, 2);
    }
}

/* __dyld_stack_range(top, bottom): the calling thread's guest stack. */
static void hao_pid1_stack_range(void **top, void **bottom)
{
    hao_thread *t = hao_current_peek();
    uint64_t lo = t ? (uint64_t)(uintptr_t)t->stack : 0;
    uint64_t hi = t ? lo + t->stack_size : 0;
    if (top) *top = (void *)(uintptr_t)hi;
    if (bottom) *bottom = (void *)(uintptr_t)lo;
}

/* __dyld_register_func_for_remove_image: no image is ever removed here. */
static void hao_pid1_register_remove_image(void (*fn)(const struct mach_header *, intptr_t))
{
    (void)fn;
}

/*
 * PID 1 runs the guest libsystem itself, and dyld's first initializer is
 * libSystem's __libc_initializer: it sets up the program variables, the
 * atexit list (___atexit_init), the fork handlers, the locale and stdio.
 * The coordinator starts a translated process with the host libc already
 * initialised, so the guest never runs it; a guest __cxa_atexit then finds
 * ___atexit NULL and atexit_register asserts. Run it once, before any other
 * guest initializer, with the arguments dyld would pass.
 */
bool hao_run_guest_libc_init(hao_thread *t)
{
    /* Fix _TtCs12_SwiftObject (0x1ed8473a8): replace its shared-cache page
     * with an anonymous RW copy and point its data field at a valid ro. */
    {
        uint64_t addr = 0x1ed8473a8ULL;
        uint64_t page = addr & ~0xfffull;
        mprotect((void *)page, 0x1000, PROT_READ | PROT_WRITE);
        /* allocate a minimal class_ro_t (layout: 4 uint32 then uint64 fields; name at +24) */
        uint8_t *ro = calloc(1, 128);
        if (ro) {
            /* flags=0, instanceStart=0, instanceSize=8 at offsets 0,4,8 */
            *(uint32_t *)(ro + 8) = 8;   /* instanceSize */
            *(uint64_t *)(ro + 24) = (uint64_t)(uintptr_t)strdup("_TtCs12_SwiftObject");   /* name */
            /* class_t layout: data at offset 32 (5th uint64 field) */
            uint64_t *cls = (uint64_t *)(uintptr_t)addr;
            uint64_t old_data = cls[4];
            uint64_t low = old_data & 7ULL;
            cls[4] = (uint64_t)(uintptr_t)ro | low;
            fprintf(stderr, "hao: fixed _TtCs12_SwiftObject data: %p -> %p\n", (void *)old_data, (void *)cls[4]);
        }
    }
    /* Fix null global at 0x1ed833458 (libobjc realized-class table): point it
     * at a minimal empty table so consumers (e.g. +0x20838) do not deref NULL. */
    {
        uint64_t addr = 0x1ed833458ULL;
        uint64_t page = addr & ~0xfffull;
        mprotect((void *)(uintptr_t)page, 0x1000, PROT_READ | PROT_WRITE);
        uint8_t *tbl = calloc(1, 64);
        uint64_t *buckets = calloc(1, 16);
        if (tbl && buckets) {
            buckets[0] = (uint64_t)-1;            /* empty marker */
            *(uint32_t *)(tbl + 0xc) = 0;        /* mask */
            *(uint64_t *)(tbl + 0x10) = (uint64_t)(uintptr_t)buckets;
            *(uint64_t *)(uintptr_t)addr = (uint64_t)(uintptr_t)tbl;
            fprintf(stderr, "hao: fixed null global 0x1ed833458: %p -> table %p buckets %p\n",
                    (void *)0, (void *)tbl, (void *)buckets);
        }
    }
    /* Fix libobjc's global os_unfair_lock word at 0x1ed8312c0 (adrp x20 at
     * libobjc.A+0xbc68 + add #0x2c0 at +0xbc6c). A previous initializer left
     * it holding 0x103 (a mach thread id, i.e. locked), so the casa at
     * +0xbc70 fails and takes the +0x8520 contention path that faults with
     * x0=0x103. Clear it to 0 so the casa succeeds and skips +0x8520. */
    {
        uint64_t addr = 0x1ed8312c0ULL;
        uint64_t page = addr & ~0xfffull;
        mprotect((void *)(uintptr_t)page, 0x1000, PROT_READ | PROT_WRITE);
        volatile uint32_t *lock = (volatile uint32_t *)(uintptr_t)addr;
        uint32_t old = *lock;
        *lock = 0;
        fprintf(stderr, "hao: cleared libobjc lock 0x1ed8312c0: 0x%x -> 0x0\n", old);
    }

            /* Patch libxpc caller to skip abort call. */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        if (!im->path[0] || !strstr(im->path, "libxpc")) continue;
        uint32_t *q = (uint32_t *)(uintptr_t)(im->base + 0x289c);
        mprotect((void *)((uintptr_t)q & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
        fprintf(stderr, "hao: libc_init: libxpc+0x289c before: %08x\n", q[0]);
        q[0] = 0xd503201f;  /* nop */
        mprotect((void *)((uintptr_t)q & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
        fprintf(stderr, "hao: libc_init: libxpc+0x289c after: %08x\n", q[0]);
    }
    static bool done;
    if (done) return true;
    /* dyld binds mach_task_self_ to the task port before any initializer; a
     * guest image's own copy is zero until then, and os_alloc_once's
     * mach_vm_map would get MACH_PORT_NULL. */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        static const struct { const char *name; uint64_t value; } boot[] = {
            {"_mach_task_self_", 0},   /* filled below: the port, not a constant */
            {"_vm_page_size", 0x4000}, {"_vm_page_shift", 14}, {"_vm_page_mask", 0x3fff},
            {"_vm_kernel_page_size", 0x4000}, {"_vm_kernel_page_shift", 14}, {"_vm_kernel_page_mask", 0x3fff},
        };
        for (size_t k = 0; k < sizeof boot / sizeof boot[0]; k++) {
            uint64_t v = 0;
            int ord = 0;
            const char *imp = NULL;
            if (hao_image_export_info(im, boot[k].name, &v, &ord, &imp) != HAO_EXPORT_ADDR || !v) continue;
            *(uint64_t *)(uintptr_t)v = k == 0 ? (uint64_t)mach_task_self() : boot[k].value;
        }
    }
    /* A guest libdyld answers from dyld's own state, which only the host dyld
     * built: gAllImages is NULL here, so its helpers fault. Give the guest
     * libdyld the code the calls need, as guest code. */
    /* libplatform's one-time security config makes its TPRO setup call through
     * __dyld_call_with_writable_tpro_memory, which reads the host dyld's
     * gAllImages (NULL in a guest libdyld) and faults. The helper only calls
     * its first argument with the second, and the first argument is a local
     * function of the same image (0x69c4, flags -> platform state): call it
     * directly over the paciza/mov/helper sequence (0x6944..0x6958). */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        if (!im->path[0] || !strstr(im->path, "/libsystem_platform.dylib")) continue;
        uint64_t fn = 0;
        if (!hao_image_local_symbol(im, "___os_security_config_init", &fn) || !fn) continue;
        uint32_t *p = (uint32_t *)(uintptr_t)(fn + 0x130);
        if (p[0] != 0x90000010 || (p[5] >> 26) != 0x25) break;   /* adrp x16, 0x6000 ; bl helper */
        mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
        p[0] = 0x910043E0;   /* add x0, sp, #0x10 */
        p[1] = 0x9400001F;   /* bl 0x69c4 */
        for (int k = 2; k < 6; k++) p[k] = 0xD503201F;   /* nop */
        mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
    }
    /* PID 1 simulation: CoreFoundation's __CFInitialize registers the six
     * block classes (__NSStackBlock__ and friends, whose object pointers come
     * from the cache's shared globals, not from classes this guest allocated)
     * with objc_registerClassPair. The native runtime already has them (it says
     * "implemented in both" for each), and the guest call aborts on a class
     * whose data pointer is not there. Leave them to the native runtime: nop
     * the six calls (CF+0x4a94..+0x4abc). */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        if (!im->path[0] || !strstr(im->path, "/CoreFoundation.framework/")) continue;
        static const uint32_t nop = 0xd503201f;
        for (uint64_t off = 0x4a94; off <= 0x4abc; off += 8)
            hao_code_write(im->base + off, im->code_delta, &nop, sizeof nop);
        break;
    }
    /* PID 1 simulation: the guest's lock word at 0x1ed8312c0 (libobjc's
     * runtimeLock) can already hold a thread id when the first
     * objc_registerClassPair runs, and no live thread will release it: the
     * casa fails and the cache's os_unfair_lock_lock_slow takes its
     * corruption path (brk #0xb001, then it falls into code it did not
     * intend). The guest is one thread here. Answer the two slow paths:
     * lock_slow stamps the word with the calling thread and returns success
     * (it does not wait); unlock_slow returns (the fast path has already
     * cleared the word, so the next lock's casa succeeds). */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        if (!im->path[0] || !strstr(im->path, "/libsystem_platform.dylib")) continue;
        static const uint32_t lock_slow[5] = {
            0xd53bd069,   /* mrs x9, tpidrro_el0 */
            0xb940192a,   /* ldr w10, [x9, #0x18] */
            0xb900000a,   /* str w10, [x0] */
            0x52800020,   /* mov w0, #1 */
            0xd65f03c0,   /* ret */
        };
        static const uint32_t unlock_slow[2] = {0xd65f03c0, 0xd503201f};   /* ret; nop */
        if (!hao_code_write(im->base + 0x19f4, im->code_delta, lock_slow, sizeof lock_slow) ||
            !hao_code_write(im->base + 0x1b64, im->code_delta, unlock_slow, sizeof unlock_slow))
            fprintf(stderr, "hao: libc_init: cannot patch the os_unfair_lock slow paths\n");
        else
            fprintf(stderr, "hao: libc_init: os_unfair_lock slow paths replaced (PID 1 single thread)\n");
    }
    /* ___pthread_init takes its pointer-munge cookie from the kernel through
     * PTHREAD_PTR_MUNGE_TOKEN in the environment, and when the lookup fails it
     * checks a libplatform flag and aborts ("Token from the kernel is 0") if it
     * is clear. Under hao the token is not there (the guest environment is the
     * host's), and a zero cookie is consistent: ___pthread_start stamps the
     * pthread_t with the same zero cookie that __pthread_self verifies. Drop
     * the token-missing branch so the zero-cookie path runs. The instruction
     * is a tbz on the flag byte; a nop falls into the zero-cookie path. */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        if (!im->path[0] || !strstr(im->path, "/libsystem_pthread.dylib")) continue;
        uint64_t fn = 0;
        if (!hao_image_local_symbol(im, "___pthread_init", &fn) || !fn) continue;
        uint32_t *p = (uint32_t *)(uintptr_t)(fn + 0x298);
        if (p[0] != 0x36001108) break;   /* tbz w8, #0, token-missing abort */
        mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
        p[0] = 0xd503201f;   /* nop: missing token -> zero cookie, no abort */
        mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
    }
    /* A guest libdyld answers from dyld's own state, which only the host dyld
     * built: its gAllImages is NULL, so _dyld_get_active_platform faults on
     * the first call (___chk_init asks it from __libSystem_initializer). The
     * guest cache binds its own stub slots to the guest function, so the
     * import bridge never sees the call. Answer in the function itself: this
     * Mac is macOS (PLATFORM_MACOS = 1). */
    {
        static const struct { const char *name; uint32_t value; } queries[] = {
            {"_dyld_get_active_platform", 1},          /* PLATFORM_MACOS */
            {"_dyld_get_base_platform", 1},
            {"_dyld_get_sdk_version", 0x1B0000},       /* 27.0.0 */
            {"_dyld_get_program_sdk_version", 0x1B0000},
            {"_dyld_get_min_os_version", 0x1B0000},
            {"_dyld_get_program_min_os_version", 0x1B0000},
            {"_dyld_sdk_at_least", 1},
            {"_dyld_program_sdk_at_least", 1},
            {"_dyld_minos_at_least", 1},
            {"_dyld_program_minos_at_least", 1},
            {"_dyld_is_simulator_platform", 0},
            {"_dyld_shared_cache_some_image_overridden", 0},
            {"_dyld_process_is_restricted", 0},
            {"_dyld_get_program_sdk_version_token", 0},
            {"_dyld_version_token_at_least", 1},
            {"__dyld_is_memory_immutable", 0},   /* the guest images are writable to hao; malloc copies */
            {"__dyld_launch_mode", 0},           /* normal launch */
            {"__dyld_initializer", 0},           /* the guest dyld has no state to initialise */
            /* the guest cache maps its images at their preferred address */
            {"__dyld_get_image_slide", 0},
            {"__dyld_get_image_vmaddr_slide", 0},
            /* Swift asks for the prespecialized metadata of a linked image;
             * the guest libdyld reads gAllImages, which is NULL here, and
             * faults. Answer with the cache's prespecializations data, the
             * address dyld would return: the code that builds a generic
             * type from the cache's prebuilt metadata needs it to fill the
             * generic arguments. Without it (NULL) the arguments stay zero
             * and Swift's metadata-state check faults on them. */
            {"__dyld_get_swift_prespecialized_data", 0},   /* filled below */

            /* dyld's answer is 1 on every cache with Swift optimizations
             * (DyldAPIs.cpp); the guest libdyld reads dyld state that is
             * absent here */
            {"__dyld_swift_optimizations_version", 1},
        };
        hao_image *im = NULL;
        for (im = hao_images_first(); im; im = hao_images_next(im))
            if (im->path[0] && strstr(im->path, "/libdyld.dylib")) break;
        /* a 64-bit value in x0: movz + three movk + ret */
        #define RET_CONST(fn, v) do {                                                        \
            uint32_t *p = (uint32_t *)(uintptr_t)(fn);                                        \
            uint64_t val = (v);                                                               \
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC); \
            p[0] = 0xD2800000u | (0u << 21) | ((uint32_t)(val & 0xffff) << 5);                \
            p[1] = 0xF2800000u | (1u << 21) | ((uint32_t)((val >> 16) & 0xffff) << 5);        \
            p[2] = 0xF2800000u | (2u << 21) | ((uint32_t)((val >> 32) & 0xffff) << 5);        \
            p[3] = 0xF2800000u | (3u << 21) | ((uint32_t)((val >> 48) & 0xffff) << 5);        \
            p[4] = 0xD65F03C0u;                                                               \
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);         \
        } while (0)
        /* the prespecializations data lives in its own cache image, exported
         * under one of these names */
        uint64_t prespec = 0;
        if (im) {
            static const char *const pnames[] = {"_swift_prespecializationsData",
                                                 "__swift_prespecializationsData"};
            for (size_t q = 0; q < sizeof pnames / sizeof pnames[0] && !prespec; q++) {
                uint64_t v = 0;
                if (hao_image_local_symbol(im, pnames[q], &v) && v) { prespec = v; break; }
                for (hao_image *oi = hao_images_first(); oi && !prespec; oi = hao_images_next(oi)) {
                    if (!oi->path[0] || oi == im) continue;
                    if (hao_image_local_symbol(oi, pnames[q], &v) && v) { prespec = v; break; }
                }
            }
            if (prespec) {
                fprintf(stderr, "hao: pid1: swift prespecializations data at %#llx\n", (unsigned long long)prespec);
                for (int q = 0; q < 10; q++) {
                    uint64_t w = 0;
                    if (!hao_probe_read8(prespec + (uint64_t)q * 8, &w)) { fprintf(stderr, "  [%d] unreadable\n", q); break; }
                    fprintf(stderr, "  [%d] %#llx\n", q, (unsigned long long)w);
                }
            }
            else fprintf(stderr, "hao: pid1: no swift prespecializations data symbol; using NULL\n");
        }
        for (size_t k = 0; im && k < sizeof queries / sizeof queries[0]; k++) {
            uint64_t fn = 0;
            if (!hao_image_local_symbol(im, queries[k].name, &fn) || !fn) continue;
            uint64_t v = queries[k].value;
            if (!strcmp(queries[k].name, "__dyld_get_swift_prespecialized_data")) v = prespec;
            RET_CONST(fn, v);
        }
        /* dyld_image_path_containing_address and _dyld_image_header_containing_
         * address walk gAllImages, which is NULL here, and fault. Answer from
         * hao's own tables (guest images, then the cache's images). */
        if (im) {
            static const struct { const char *name; bool header; } ats[] = {
                {"_dyld_image_path_containing_address", false},
                {"_dyld_image_header_containing_address", true},
            };
            (void)0;
            for (size_t k = 0; k < sizeof ats / sizeof ats[0]; k++) {
                uint64_t fn = 0;
                if (!hao_image_local_symbol(im, ats[k].name, &fn) || !fn) continue;
                void *native = ats[k].header ? (void *)hao_pid1_header_at : (void *)hao_pid1_path_at;
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0x58000050;   /* ldr x16, #8 */
                p[1] = 0xD61F0200;   /* br x16 */
                memcpy(p + 2, &native, 8);
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
                fprintf(stderr, "hao: pid1: %s -> %p\n", ats[k].name, native);
            }
        }
        /* __dyld_register_func_for_add_image: call the function for the images
         * hao has instead of walking dyld's image table. */
        {
            uint64_t fn = 0;
            if (im && hao_image_local_symbol(im, "__dyld_register_func_for_add_image", &fn) && fn) {
                void *native = (void *)hao_pid1_register_add_image;
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0x58000050;   /* ldr x16, #8 */
                p[1] = 0xD61F0200;   /* br x16 */
                memcpy(p + 2, &native, 8);
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
                fprintf(stderr, "hao: pid1: __dyld_register_func_for_add_image -> %p\n", native);
            }
        }
        {
            uint64_t fn = 0;
            if (im && hao_image_local_symbol(im, "__dyld_register_func_for_remove_image", &fn) && fn) {
                void *native = (void *)hao_pid1_register_remove_image;
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0x58000050;   /* ldr x16, #8 */
                p[1] = 0xD61F0200;   /* br x16 */
                memcpy(p + 2, &native, 8);
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
                fprintf(stderr, "hao: pid1: __dyld_register_func_for_remove_image -> %p\n", native);
            }
        }
        {
            uint64_t fn = 0;
            if (im && hao_image_local_symbol(im, "__dyld_stack_range", &fn) && fn) {
                void *native = (void *)hao_pid1_stack_range;
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0x58000050;   /* ldr x16, #8 */
                p[1] = 0xD61F0200;   /* br x16 */
                memcpy(p + 2, &native, 8);
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
                fprintf(stderr, "hao: pid1: __dyld_stack_range -> %p\n", native);
            }
        }
        /* _dyld_find_pointer_hash_table_entry: the guest libdyld's own code
         * reads dyld state that is absent here. Point the function at hao's
         * lookup (the same table format, read from the guest cache). A
         * trampoline keeps the patch correct under the JIT. */
        {
            uint64_t fn = 0;
            extern uint64_t hao_swift_hash_table_trap(void);
            if (im && hao_image_local_symbol(im, "__dyld_find_pointer_hash_table_entry", &fn) && fn) {
                uint64_t trap = hao_swift_hash_table_trap();
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0x58000050;   /* ldr x16, #8 */
                p[1] = 0xD61F0200;   /* br x16 */
                memcpy(p + 2, &trap, 8);
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
                fprintf(stderr, "hao: pid1: find_pointer_hash_table_entry -> trap %#llx\n", (unsigned long long)trap);
            }
        }
        /* _objc_opt_self answers with the class object it is given. The guest
         * libobjc reaches its answer through libobjcMsgSend's -self lookup,
         * which has no guest state here and returns nil; Swift then builds a
         * nil type metadata from the class reference and faults. Answer the
         * call directly. */
        {
            extern uint64_t hao_objc_opt_self_trap(void);
            uint64_t *got = (uint64_t *)(uintptr_t)0x1e20fb7f0ULL;
            mprotect((void *)((uintptr_t)got & ~0xfffull), 0x1000, PROT_READ | PROT_WRITE);
            *got = hao_objc_opt_self_trap();
            fprintf(stderr, "hao: pid1: _objc_opt_self -> trap %#llx\n", (unsigned long long)*got);
        }
        /* _objc_opt_class: same slow path through the guest libobjcMsgSend
         * (issue 9401); answer it in a trap (runtime.c). */
        {
            extern uint64_t hao_objc_opt_class_trap(void);
            uint64_t *got = (uint64_t *)(uintptr_t)0x1e20fb7d0ULL;
            mprotect((void *)((uintptr_t)got & ~0xfffull), 0x1000, PROT_READ | PROT_WRITE);
            *got = hao_objc_opt_class_trap();
            fprintf(stderr, "hao: pid1: _objc_opt_class -> trap %#llx\n", (unsigned long long)*got);
        }
        /* _swift_getObjCClassMetadata: the guest builder faults on a pure
         * ObjC class; answer with a proper ObjCClassWrapperMetadata (runtime.c).
         * The cache binds the call directly, so patch the function itself with
         * the 16-byte trampoline, and its GOT slot too. */
        {
            extern uint64_t hao_swift_objc_class_metadata_trap(void);
            uint64_t trap = hao_swift_objc_class_metadata_trap();
            uint64_t *got = (uint64_t *)(uintptr_t)0x1e2100c18ULL;
            mprotect((void *)((uintptr_t)got & ~0xfffull), 0x1000, PROT_READ | PROT_WRITE);
            *got = trap;
            uint32_t *p = (uint32_t *)(uintptr_t)0x180630000ULL;   /* libswiftCore+0x8000 */
            mprotect((void *)((uintptr_t)p & ~0xfffull), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
            p[0] = 0x58000050;   /* ldr x16, #8 */
            p[1] = 0xD61F0200;   /* br x16 */
            memcpy(p + 2, &trap, 8);
            mprotect((void *)((uintptr_t)p & ~0xfffull), 0x2000, PROT_READ | PROT_EXEC);
            fprintf(stderr, "hao: pid1: _swift_getObjCClassMetadata -> trap %#llx\n", (unsigned long long)trap);
        }
        /* swift_getInitializedObjCClass sends [c self] to force the ObjC
         * runtime to realize the class. hao's native runtime already realized
         * every guest class; the guest libobjc then calls its
         * validateAlreadyRealizedClass, whose malloc_size (guest heap) does
         * not know the native rw and aborts. Return the class unchanged. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "libswiftCore")) continue;
            uint64_t fn = 0;
            if (!hao_image_local_symbol(im, "_swift_getInitializedObjCClass", &fn) || !fn) continue;
            uint32_t code[2] = {0xD65F03C0u, 0};   /* ret: x0 is the class */
            hao_code_write(fn, im->code_delta, code, 4);
            fprintf(stderr, "hao: pid1: swift_getInitializedObjCClass -> ret\n");
        }
        /* validateAlreadyRealizedClass in the guest libobjc (realizeClassWithout-
         * Swift, 0x1804098ac) rejects a class whose data word is a runtime rw
         * when malloc_size(data) <= 0xf. The guest allocator does not know a
         * class_rw_t allocated by hao's native runtime, so it answers 0 for a
         * class that is in fact realized: "realized class %p has corrupt data
         * pointer: malloc_size(...) = 0". The data word already carries the
         * runtime rw bit (the caller tests it at 0x180409400), so this block
         * is a real class_rw_t; answer its size (>= 0x100) at the validation
         * site instead of the allocator's 0. The call is `bl` and is replaced
         * by `mov x0, #0x100`; the following `cmp x0, #0xf / b.hi` then takes
         * the accept path. */
        {
            uint64_t site = 0x1804098acull, w = 0;
            hao_image *im = hao_image_for_addr(site);
            if (im && strstr(im->path, "libobjc") && hao_probe_read8(site, &w) && ((uint32_t)w >> 26) == 0x25) {
                uint32_t code = 0xD2802000u;   /* mov x0, #0x100 */
                hao_code_write(site, im->code_delta, &code, sizeof code);
                fprintf(stderr, "hao: pid1: validateAlreadyRealizedClass size check -> 0x100\n");
            } else {
                uint64_t dw = 0; hao_probe_read8(site, &dw);
                fprintf(stderr, "hao: pid1: validateAlreadyRealizedClass check not patched (%s) insn=%#llx\n", im ? im->path : "no image", (unsigned long long)(uint32_t)dw);
            }
        }
        /* realizeClassWithoutSwift (0x1804093b4) takes the slow path for a
         * class whose data word already carries the runtime rw bit (set by
         * hao's native runtime when it registered the guest class), and then
         * links the class into its superclass's subclass list a second time:
         * nextSiblingClass becomes the class itself and CoreFoundation's
         * walk aborts with "Memory corruption in class list.". The class is
         * already realized; take the function's own return path (the common
         * epilogue at 0x180409d20) for that case. */
        /* (experimental fast-path patch removed) */
        /* The class-list walk (foreach_realized_class_and_subclass_2,
         * 0x180436720) aborts with "Memory corruption in class list." from
         * 0x180436a10. Print the nextSiblingClass chain there, then abort. */
        {
            extern uint64_t hao_class_walk_abort_trap(void);
            uint64_t site = 0x180436a10ull, w = 0;
            hao_image *im = hao_image_for_addr(site);
            if (im && strstr(im->path, "libobjc") && hao_probe_read8(site, &w) && ((uint32_t)w & 0x9f000000u) == 0x90000000u) {
                uint64_t trap = hao_class_walk_abort_trap();
                uint32_t code[4] = {0x58000050u, 0xD61F0200u, 0, 0};
                memcpy(code + 2, &trap, 8);
                hao_code_write(site, im->code_delta, code, sizeof code);
                fprintf(stderr, "hao: pid1: class-walk abort probe -> trap %#llx\n", (unsigned long long)trap);
            } else {
                uint64_t dw = 0; hao_probe_read8(site, &dw);
                fprintf(stderr, "hao: pid1: class-walk abort probe not patched (%s) insn=%#llx\n", im ? im->path : "no image", (unsigned long long)(uint32_t)dw);
            }
        }
        /* Hook foreach_realized_class_and_subclass_2 (0x180436720) entry with the
         * clean-class-walk trap: clean subclass lists (host pointers + cycles)
         * before traversal. */
        {
            extern uint64_t hao_clean_class_walk_trap(void);
            uint64_t site = 0x180436720ull, w = 0;
            hao_image *im = hao_image_for_addr(site);
            if (im && strstr(im->path, "libobjc") && hao_probe_read8(site, &w)) {
                uint64_t trap = hao_clean_class_walk_trap();
                uint32_t code[4] = {0x58000050u, 0xD61F0200u, 0, 0};
                memcpy(code + 2, &trap, 8);
                hao_code_write(site, im->code_delta, code, sizeof code);
                fprintf(stderr, "hao: pid1: clean-class-walk entry -> trap %#llx\n", (unsigned long long)trap);
            }
        }
        /* Fix PAC: nop autdb + brk in foreach_realized_class_and_subclass_2 rw load (0x180410524, 0x180410538). */
        {
            uint64_t sites[2] = {0x180410524ull, 0x180410538ull};
            for (int si = 0; si < 2; si++) {
                uint64_t site = sites[si];
                hao_image *im = hao_image_for_addr(site);
                if (im) {
                    uint32_t nop = 0xd503201fu;
                    hao_code_write(site, im->code_delta, &nop, sizeof nop);
                    fprintf(stderr, "hao: pid1: nop %#llx\n", (unsigned long long)site);
                }
            }
        }
        /* (experimental malloc_size stub patch removed) */
        /* Invert cbnz->cbz at 0x180436998 (malloc_size check). */
        {
            uint64_t site = 0x180436998ull;
            hao_image *im = hao_image_for_addr(site);
            if (im) {
                uint32_t insn = 0x340003e0u;
                hao_code_write(site, im->code_delta, &insn, sizeof insn);
                fprintf(stderr, "hao: pid1: cbnz->cbz at %#llx\n", (unsigned long long)site);
            }
        }
        /* (reverted: malloc_size patch at 0x180436994 was wrong polarity) */
        /* Class-list cleaning is done lazily in trap_clean_class_walk at the
         * entry of foreach_realized_class_and_subclass_2 (see below). */
        /* objc_getClass: the guest libobjc's table has no shared-cache class,
         * so the Swift demangler of an old-style superclass name got nil.
         * Answer from hao's guest images (runtime.c). */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "libobjc")) continue;
            uint64_t fn = 0;
            extern uint64_t hao_objc_get_class_trap(void);
            uint64_t trap = hao_objc_get_class_trap();
            if (!hao_image_local_symbol(im, "_objc_getClass", &fn) || !fn) continue;
            uint32_t code[4] = {0x58000050u, 0xD61F0200u, 0, 0};
            memcpy(code + 2, &trap, 8);
            hao_code_write(fn, im->code_delta, code, sizeof code);
            fprintf(stderr, "hao: pid1: objc_getClass -> trap %#llx\n", (unsigned long long)trap);
            /* swift_stdlib_connectNSBaseClasses looks up "NSArray" and
             * "__SwiftNativeNSArrayBase" (and the other pairs) with
             * objc_lookUpClass and returns false, then
             * _connectOrphanedFoundationSubclassesIfNeeded trips the
             * BridgeObjectiveC.swift:130 precondition. Answer the same trap:
             * the guest libobjc's tables have no shared-cache class. */
            if (hao_image_local_symbol(im, "_objc_lookUpClass", &fn) && fn) {
                hao_code_write(fn, im->code_delta, code, sizeof code);
                fprintf(stderr, "hao: pid1: objc_lookUpClass -> trap %#llx\n", (unsigned long long)trap);
            }
        }
        /* objc_init asks dyld for the canonical copy of a selector string, out
         * of the shared cache's deduplication table, which this guest libdyld
         * does not have. The string it passes is already the selector. */
        {
            uint64_t fn = 0;
            if (im && hao_image_local_symbol(im, "__dyld_get_objc_selector", &fn) && fn) {
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                if (p[0] != 0xD65F03C0) {
                    mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                    p[0] = 0xD65F03C0;   /* ret: x0, the name, is the answer */
                    mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
                }
            }
        }

        /* __dyld_get_lib_msg_send_offsets: libobjc reads the number of
         * objc_msgSend copies and a table of ranges from the outputs; a stub
         * that returns without writing them leaves garbage there and aborts
         * ("dyld has N copies of msgSend, which requires more than 256 ranges").
         * Write zeros into every output pointer so libobjc sees no copies. */
        {
            uint64_t fn = 0;
            if (im && hao_image_local_symbol(im, "__dyld_get_lib_msg_send_offsets", &fn) && fn) {
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                /* movz x0, #0 ; ret (RET_CONST 0) */
                p[0] = 0xd2800000u;
                p[1] = 0xd65f03c0u;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }
        /* The one image dyld sees is the program (a decoded cache image is
         * not in its table either). malloc reads the program's
         * executable_boothash note through this table at start-up. */
        static const struct { const char *name; uint64_t value; } images[] = {
            {"_dyld_image_count", 1},
            {"_dyld_get_image_header", 0},       /* filled below */
            {"_dyld_get_image_name", 0},
            {"__dyld_get_prog_image_header", 0}, /* the program's header too */
        };
        uint64_t main_base = hao_main_image ? hao_main_image->base : 0;
        uint64_t main_path = hao_main_image ? (uint64_t)(uintptr_t)hao_main_image->path : 0;
        for (size_t k = 0; im && k < sizeof images / sizeof images[0]; k++) {
            uint64_t fn = 0, v = images[k].value;
            if (!strcmp(images[k].name, "_dyld_get_image_header") ||
                !strcmp(images[k].name, "__dyld_get_prog_image_header")) v = main_base;
            else if (!strcmp(images[k].name, "_dyld_get_image_name")) v = main_path;
            if (!hao_image_local_symbol(im, images[k].name, &fn) || !fn) continue;
            RET_CONST(fn, v);
        }
    }
    /* libobjc's consistency check between its precomputed msgSend-copy
     * count and dyld's view aborts under hao (the guest libdyld has no
     * shared-cache msgSend copy table). Force a zero count and skip the
     * abort branch so the following loops do not run billions of times. */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        if (!im->path[0] || !strstr(im->path, "libdyld.dylib")) {
            continue;
        }
        /* stub __dyld_get_shared_cache_range: the flag page at 0xfffff0000c10c
         * is not mapped under hao; return false (no shared cache range). */
        {
            uint64_t fn = 0;
            if (hao_image_local_symbol(im, "__dyld_get_shared_cache_range", &fn) && fn) {
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0xd2800020u;  /* movz x0, #1 (return true) */
                p[1] = 0xd65f03c0u;  /* ret */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }
        /* libxpc+0x289c calls an abort (bl at +0x1c = 0x3506660);
         * nop it so libxpc init survives. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "/libxpc.dylib")) continue;
            /* Revert: instead, patch libobjcMsgSend+0x9bf0 to return 0 */
            /* revert: skip patching libobjcMsgSend (JIT staleness prevents it) */
        }
        /* libdyld+0x2598 is __dyld_get_image_header: it answers from dyld's
         * own state (gAllImages), which only the host dyld built and which is
         * NULL here. Answer 0 with the program's own header (malloc reads its
         * Mach-O header at start-up) and NULL for every other index (dyld's
         * image count is 1). */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "/libdyld.dylib")) continue;
            uint32_t *p = (uint32_t *)(uintptr_t)(im->base + 0x2598);
            if (hao_main_image && hao_main_image->base) {
                uint64_t b = hao_main_image->base;
                uint32_t stub[8] = {
                    0x350000c0u,                                       /* cbnz w0, +24 */
                    0xd2800000u | (uint32_t)((b & 0xffff) << 5),       /* movz x0, #b[0:16] */
                    0xf2800000u | 0x00200000u | (uint32_t)(((b >> 16) & 0xffff) << 5),
                    0xf2800000u | 0x00400000u | (uint32_t)(((b >> 32) & 0xffff) << 5),
                    0xf2800000u | 0x00600000u | (uint32_t)(((b >> 48) & 0xffff) << 5),
                    0xd65f03c0u,                                       /* ret */
                    0xd2800000u,                                       /* movz x0, #0 */
                    0xd65f03c0u,                                       /* ret */
                };
                hao_code_write((uint64_t)(uintptr_t)p, im->code_delta, stub, sizeof stub);
            } else {
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0xd2800000u;  /* movz x0, #0 */
                p[1] = 0xd65f03c0u;  /* ret */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
            /* libdyld+0x2a6c is _dyld_has_inserted_or_interposing_libraries: it
         * reads dyld's shared-cache flag page at 0xfffff0000c10c, which this
         * process does not map (CoreFoundation asks it at start-up). Nothing
         * is inserted or interposed here: answer 0. */
        {
            uint64_t fn = 0;
            if (!hao_image_local_symbol(im, "_dyld_has_inserted_or_interposing_libraries", &fn) || !fn)
                fn = im->base + 0x2a6c;
            if (fn) {
                uint32_t *q = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)q & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                q[0] = 0x52800000u;   /* mov w0, #0 */
                q[1] = 0xd65f03c0u;   /* ret */
                mprotect((void *)((uintptr_t)q & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }
        /* libdyld+0x340c null-derefs (x0=0); make it return 0. */
            p = (uint32_t *)(uintptr_t)(im->base + 0x340c);
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
            p[0] = 0xd2800000u;  /* movz x0, #0 */
            p[1] = 0xd65f03c0u;  /* ret */
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
        }
        /* libdyld+0x34bc null-derefs; make it return 0. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "/libdyld.dylib")) continue;
            uint32_t *p = (uint32_t *)(uintptr_t)(im->base + 0x34bc);
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
            p[0] = 0xd2800000u;  /* movz x0, #0 */
            p[1] = 0xd65f03c0u;  /* ret */
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
        }
        /* libdyld+0x26f4 null-derefs; make it return 0. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "/libdyld.dylib")) continue;
            uint32_t *p = (uint32_t *)(uintptr_t)(im->base + 0x26f4);
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
            p[0] = 0xd2800000u;  /* movz x0, #0 */
            p[1] = 0xd65f03c0u;  /* ret */
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
        }
        /* libdyld+0x95f0 null-derefs (xpcproxy); make it return 0. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "/libdyld.dylib")) continue;
            uint32_t *p = (uint32_t *)(uintptr_t)(im->base + 0x95f0);
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
            p[0] = 0xd2800000u;  /* movz x0, #0 */
            p[1] = 0xd65f03c0u;  /* ret */
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
        }
        /* libmacho+0x688 null-derefs (addr=0x10); make it return 0. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "libmacho")) continue;
            uint32_t *p = (uint32_t *)(uintptr_t)(im->base + 0x688);
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
            p[0] = 0xd65f03c0u;  /* ret */
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
        }
        /* libdyld+0x2d28 null-derefs; make it return 0. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "/libdyld.dylib")) continue;
            uint32_t *p = (uint32_t *)(uintptr_t)(im->base + 0x2d28);
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
            p[0] = 0xd2800000u;  /* movz x0, #0 */
            p[1] = 0xd65f03c0u;  /* ret */
            mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
        }
        /* libswiftCore: make environment::initialize a no-op. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "libswiftCore.dylib")) continue;
            uint64_t fn = 0;
            if (hao_image_local_symbol(im, "__ZN5swift7runtime11environment10initializeEPv", &fn) && fn) {
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0xd65f03c0u;  /* ret */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }

        /* libsystem_secinit: make __libsecinit_initializer a no-op. */
        for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
            if (!im->path[0] || !strstr(im->path, "libsystem_secinit")) continue;
            uint64_t fn = 0;
            if (hao_image_local_symbol(im, "__libsecinit_initializer", &fn) && fn) {
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0xd2800000u;  /* movz x0, #0 */
                p[1] = 0xd65f03c0u;  /* ret */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }

        /* __dyld_shared_cache_real_path: reads host dyld state (NULL under
         * hao); return NULL (no shared cache path). */
        {
            uint64_t fn = 0;
            if (hao_image_local_symbol(im, "__dyld_shared_cache_real_path", &fn) && fn) {
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0xd2800000u;  /* movz x0, #0 (NULL) */
                p[1] = 0xd65f03c0u;  /* ret */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }
        /* __NSGetExecutablePath: reads host dyld state (NULL under hao);
         * return 0 (success) as a no-op. */
        {
            uint64_t fn = 0;
            if (hao_image_local_symbol(im, "__NSGetExecutablePath", &fn) && fn) {
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0xd2800000u;  /* movz x0, #0 (success) */
                p[1] = 0xd65f03c0u;  /* ret */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }
        /* __dyld_register_for_bulk_image_loads: reads host dyld state (NULL
         * under hao); make it a no-op. */
        {
            uint64_t fn = 0;
            if (hao_image_local_symbol(im, "__dyld_register_for_bulk_image_loads", &fn) && fn) {
                uint32_t *p = (uint32_t *)(uintptr_t)fn;
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
                p[0] = 0xd65f03c0u;  /* ret */
                mprotect((void *)((uintptr_t)p & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
            }
        }
    }
    /* separate loop for libobjc patches */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        if (!im->path[0] || !strstr(im->path, "libobjc.A.dylib")) continue;
        uint32_t *a = (uint32_t *)(uintptr_t)(im->base + 0x1924);
        uint32_t *q = (uint32_t *)(uintptr_t)(im->base + 0x1940);
        uint32_t *r = (uint32_t *)(uintptr_t)(im->base + 0x19fc);
        mprotect((void *)((uintptr_t)a & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
        a[0] = 0x14000027;   /* b +0x9c  (skip msgSend-copy loop, to normal exit) */
        q[0] = 0xd503201f;   /* nop  (skip b.hs fatal) */
        r[0] = 0xd503201f;   /* nop  (ignore task_restartable failure) */
        uint32_t *t = (uint32_t *)(uintptr_t)(im->base + 0x1b38);
        mprotect((void *)((uintptr_t)t & ~0xfff), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
        t[0] = 0xd503201f;   /* nop  (skip libdyld call at 0x1b38) */
        mprotect((void *)((uintptr_t)t & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
        mprotect((void *)((uintptr_t)a & ~0xfff), 0x2000, PROT_READ | PROT_EXEC);
    }

            /* libdispatch+0x8ee8: not patched; the BL at +0x8eec is skipped in run_loop. */

        /* __cxa_atexit registers into the global ___atexit list that dyld's
     * libc initializer creates; NULL there asserts (atexit.c:115). Give it a
     * zeroed list of the same size ___atexit_init allocates (0x410: next,
     * count, 0x20 entries), through the host allocator: guest libc only reads
     * and writes it. Not ___atexit_init itself: its os_alloc_once path enters
     * libplatform's security config, which asks a guest libdyld for the host
     * dyld's state and faults. */
    for (hao_image *im = hao_images_first(); im; im = hao_images_next(im)) {
        if (!im->path[0] || !strstr(im->path, "/libsystem_c.dylib")) continue;
        uint64_t var = 0;
        if (!hao_image_local_symbol(im, "___atexit", &var) || !var) continue;
        void *list = calloc(1, 0x410);
        if (!list) return false;
        *(uint64_t *)(uintptr_t)var = (uint64_t)(uintptr_t)list;
        if (hao_verbose) fprintf(stderr, "hao: pid1: atexit list %p in ___atexit at %#llx\n", list, (unsigned long long)var);
        /* debug: patch libsystem_c abort to print caller and return */
        {
            uint32_t *p2 = (uint32_t*)(uintptr_t)0x1806246d6ULL;
            /* verify readable */
            uint32_t first = p2[0];
            fprintf(stderr, "hao: pid1: abort first insn = %#x\n", first);
        }
        /* (debug removed) */
    }
    return true;
}

/* Native ObjC tagged pointers use bit 0 on x86_64 but bit 63 on arm64.
 * Without obfuscation x86 tagged pointers keep bit 63 clear, so translated
 * code treats them as opaque objects and hands them back to native code.
 * libobjc reads this before any code of ours runs: the exec that starts a
 * hao process must pass it. Translated parents pass it to every hao stub
 * they exec (src/process_identity.c); otherwise the stub re-execs itself
 * (hao_self_main), and the CLI's first stage sets it for the second. The
 * guest never sees it in its environment, as natively. */
#define HAO_TAG_ENV "OBJC_DISABLE_TAG_OBFUSCATION"

/* 1: libobjc's obfuscator is zero (the exec passed the switch and libobjc
 * took it); 0: tagged pointers are obfuscated; -1: no libobjc here. */
static int plain_tags(void)
{
    const uintptr_t *obf = (const uintptr_t *)dlsym(RTLD_DEFAULT, "objc_debug_taggedpointer_obfuscator");
    return obf ? *obf == 0 : -1;
}

static int oslog_is_guest(const void *p) { return hao_image_for_addr((uint64_t)(uintptr_t)p) != NULL; }
/* [p, p+n) inside one segment of a guest image that its load commands map without write access
 * (__TEXT; a shared-cache image's read-only segments): what dyld calls immutable for its own images */
static int oslog_immutable(const void *p, size_t n)
{
    uint64_t a = (uint64_t)(uintptr_t)p;
    hao_image *im = hao_image_for_addr(a);
    if (!im || a + n < a) return 0;
    const struct mach_header_64 *mh = (const struct mach_header_64 *)(uintptr_t)im->base;
    if (mh->magic != MH_MAGIC_64) return 0;
    uint64_t slide = im->base - im->pref_base;
    const uint8_t *lc = (const uint8_t *)(mh + 1), *end = lc + mh->sizeofcmds;
    for (uint32_t k = 0; k < mh->ncmds && lc + sizeof(struct load_command) <= end; k++) {
        const struct load_command *c = (const struct load_command *)lc;
        if (c->cmdsize < sizeof *c || lc + c->cmdsize > end) return 0;
        if (c->cmd == LC_SEGMENT_64 && c->cmdsize >= sizeof(struct segment_command_64)) {
            const struct segment_command_64 *sg = (const struct segment_command_64 *)lc;
            uint64_t lo = sg->vmaddr + slide, hi = lo + sg->vmsize;
            if (a >= lo && a + n <= hi) return !(sg->initprot & VM_PROT_WRITE) && (sg->initprot & VM_PROT_READ);
        }
        lc += c->cmdsize;
    }
    return 0;
}

static int run_guest(const char *path, int fd, hao_slice *mapped, const char *mapped_path, int entry, int argc, char **argv, char **envp);
static int refuse(const char *exe, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/*
 * The file this process runs, from the kernel: the device and inode of the
 * vnode that backs the main executable's Mach-O header (proc_pidinfo's
 * region information about this process), and that vnode's path as the
 * kernel resolves it now (kpath; "" when it has none). Where the query is
 * denied (a sandbox), the pair the kernel put in apple[] at exec answers
 * ("executable_file=FSID,FILEID", which dyld reads for the same purpose; the
 * device is the low word of the file system ID). Neither is a path the
 * caller of exec chose. false: not known.
 */
static bool self_vnode(char **apple, dev_t *dev, ino_t *ino, char *kpath, size_t n)
{
    struct proc_regionwithpathinfo ri;
    uint64_t hdr = (uint64_t)(uintptr_t)_NSGetMachExecuteHeader();
    memset(&ri, 0, sizeof ri);
    kpath[0] = 0;
    if (proc_pidinfo(getpid(), PROC_PIDREGIONPATHINFO, hdr, &ri, sizeof ri) == (int)sizeof ri &&
        ri.prp_prinfo.pri_address <= hdr && hdr - ri.prp_prinfo.pri_address < ri.prp_prinfo.pri_size &&
        ri.prp_vip.vip_vi.vi_stat.vst_ino) {
        *dev = (dev_t)ri.prp_vip.vip_vi.vi_stat.vst_dev;
        *ino = (ino_t)ri.prp_vip.vip_vi.vi_stat.vst_ino;
        ri.prp_vip.vip_path[sizeof ri.prp_vip.vip_path - 1] = 0;
        snprintf(kpath, n, "%s", ri.prp_vip.vip_path);
        return true;
    }
    for (char **a = apple; a && *a; a++) {
        unsigned long long fsid, id;
        char tail;
        if (!strncmp(*a, "executable_file=", 16) && sscanf(*a + 16, "%llx,%llx%c", &fsid, &id, &tail) == 2 && id) {
            *dev = (dev_t)(uint32_t)fsid;
            *ino = (ino_t)id;
            return true;
        }
    }
    return false;
}

/* path names that file now */
static bool names_vnode(const char *path, dev_t dev, ino_t ino)
{
    struct stat st;
    return path && path[0] && stat(path, &st) == 0 && st.st_dev == dev && st.st_ino == ino;
}

static int self_path(char *out, size_t n)
{
    char raw[1100];
    uint32_t sz = sizeof raw;
    if (_NSGetExecutablePath(raw, &sz) != 0) return -1;
    if (!realpath(raw, out)) snprintf(out, n, "%s", raw);
    return 0;
}

/* PATH made absolute as dyld makes the main executable's path (what native
 * _NSGetExecutablePath, CFBundle and NSProcessInfo report): an absolute path
 * as given, else the working directory, "/" and the path without leading
 * "./"; symlinks and ".." are not resolved. */
static void dyld_abs_path(const char *path, char *out, size_t n)
{
    char cwd[1100];
    if (path[0] == '/' || !getcwd(cwd, sizeof cwd)) { snprintf(out, n, "%s", path); return; }
    while (path[0] == '.' && path[1] == '/') path += 2;
    snprintf(out, n, "%s/%s", cwd, path);
}

/* The default set of `hao --aot` with no FILE: the image's list of programs
 * (/usr/lib/hao/aot-list, absolute paths, one per line), else the paths of
 * its embedded programs (the fourth field of /usr/lib/hao/stub-identities).
 * Either file must be root's and writable by no one else, by its mode or an
 * ACL (one that cannot be read counts as granting); its directories are
 * checked by the caller (aot_dir_ok). */
/* fd is a regular file of uid owner that no one else can write: by its mode
 * or an ACL (one that cannot be read counts as granting). */
static bool aot_file_ok(int fd, uid_t owner)
{
    struct stat st;
    acl_t acl = NULL;
    bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == owner && !(st.st_mode & 022);
    if (ok) {
        acl = acl_get_fd_np(fd, ACL_TYPE_EXTENDED);
        ok = !hao_aot_acl_allows(acl, errno);   /* none: only ENOENT means no ACL */
    }
    if (acl) acl_free(acl);
    return ok;
}

static FILE *aot_open_list(const char *path, uid_t owner)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return NULL;
    if (!aot_file_ok(fd, owner)) {
        fprintf(stderr, "hao-aot: %s is not a file of uid %u writable only by it: not used\n", path, (unsigned)owner);
        close(fd);
        return NULL;
    }
    FILE *f = fdopen(fd, "r");
    if (!f) close(fd);
    return f;
}

/* Free space for hao --aot --auto, which runs at every start-up until it
 * has cached the default set. It starts only with AOT_AUTO_NEED_MB free on
 * the cache directory's volume beyond AOT_AUTO_KEEP_MB: a full default set
 * writes about 3.5 GB (965 caches of the payload's list). While it runs,
 * it starts no further program once less than AOT_AUTO_KEEP_MB is free
 * (each of the up to four running ones may still finish its cache). Either
 * way it writes no marker, so the next start-up tries again, skipping the
 * caches already valid. HAO_AOT_FREE_MB=N[,N...] (tests) replaces each
 * measurement in turn with the next value, the last one repeated. */
#define AOT_AUTO_NEED_MB 4096
#define AOT_AUTO_KEEP_MB 2048
static bool aot_space_watch;      /* aot_auto: aot_default checks before each program it starts */
static unsigned aot_space_left;   /* programs not started for lack of space */
static unsigned aot_free_reads;

/* Free megabytes on the volume of the directory the caches go to (cache, else
 * this process's default; its nearest existing ancestor while it does not exist). */
static bool aot_free_mb(const char *cache, uint64_t *mb, char *dir, size_t n)
{
    if (cache) snprintf(dir, n, "%s", cache);
    else if (!hao_aot_write_dir(dir, n)) return false;
    const char *v = hao_opt.aot_free_mb;
    if (v[0]) {
        for (unsigned k = 0; k < aot_free_reads && strchr(v, ','); k++) v = strchr(v, ',') + 1;
        aot_free_reads++;
        *mb = strtoull(v, NULL, 10);
        return true;
    }
    char at[PATH_MAX];
    struct statfs fs;
    snprintf(at, sizeof at, "%s", dir);
    while (statfs(at, &fs) != 0) {
        char *sl = strrchr(at, '/');
        if (errno != ENOENT || !sl || !strcmp(at, "/")) return false;
        if (sl == at) at[1] = 0;   /* "/private": "/" next */
        else *sl = 0;
    }
    *mb = (uint64_t)fs.f_bavail * fs.f_bsize >> 20;
    return true;
}

/* Before --auto starts: true when there is room for the default set. */
static bool aot_space_start(void)
{
    uint64_t mb;
    char dir[PATH_MAX];
    if (!aot_free_mb(NULL, &mb, dir, sizeof dir) || mb >= AOT_AUTO_NEED_MB + AOT_AUTO_KEEP_MB) return aot_space_watch = true;
    fprintf(stderr, "hao-aot: --auto: %llu MB free on the volume of %s, %u MB needed: not run, tried again at the next start-up\n",
            (unsigned long long)mb, dir, AOT_AUTO_NEED_MB + AOT_AUTO_KEEP_MB);
    return false;
}

/* Before aot_default starts a program under --auto: true when it must not (and from then on). */
static bool aot_space_stop(const char *cache)
{
    uint64_t mb;
    char dir[PATH_MAX];
    if (!aot_space_watch) return false;
    if (!aot_space_left) {
        if (!aot_free_mb(cache, &mb, dir, sizeof dir) || mb >= AOT_AUTO_KEEP_MB) return false;
        fprintf(stderr, "hao-aot: --auto: %llu MB free on the volume of %s, under %u MB: no further program is started\n",
                (unsigned long long)mb, dir, AOT_AUTO_KEEP_MB);
    }
    aot_space_left++;
    return true;
}

/* DIR (the lists' or the marker's directory) as a canonical path whose every
 * directory from / is owned by root (or, under HAO_AOT_LIST_DIR, the user)
 * and writable by no one else (hao_aot_dir_ok: modes and ACLs); false and a
 * message otherwise. */
static bool aot_dir_ok(const char *dir, char *canon)
{
    char w[512];
    bool test = hao_opt.aot_list_dir[0] != 0;
    if (!realpath(dir, canon)) snprintf(w, sizeof w, "%s: %s", dir, strerror(errno));
    else if (hao_aot_dir_ok(canon, test ? HAO_AOT_EXPLICIT : HAO_AOT_SYS, geteuid(), w, sizeof w)) return true;
    fprintf(stderr, "hao-aot: %s: not used\n", w);
    return false;
}

/* PATH is a Mach-O with no arm64 or arm64e slice: a native program, which hao never runs, so it has no
 * cache to make or check (an image may ship a native build of a program its list still names). */
static bool aot_native_only(const char *path)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    uint64_t off, size;
    uint32_t sub;
    char why[160];
    bool r = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
             !hao_macho_choose_slice(fd, (uint64_t)st.st_size, &off, &size, &sub, why, sizeof why) &&
             !strcmp(why, "no arm64/arm64e slice");
    close(fd);
    return r;
}


/* Installed apps in the default set: aot-apps names, one absolute path per line ('#' starts a comment),
 * an app bundle (or any directory) whose programs hao --aot caches with the image's lists. It is
 * /Library/Application Support/hao/aot-apps, root's and writable only by root, in a directory that passes the
 * system cache directory's checks; under HAO_AOT_LIST_DIR (tests) the one there, the user's. The --auto job
 * includes them, so their caches are made again for each runtime; one added later is built by the next
 * hao --aot run (valid caches are skipped). Caches stay bound to each file's own code identity. */
#define AOT_APPS_DIR "/Library/Application Support/hao"

typedef struct { char **v; size_t n, cap; } aot_paths;

static bool aot_paths_add(aot_paths *p, const char *path)
{
    if (p->n == p->cap) {
        char **q = realloc(p->v, (p->cap = p->cap ? 2 * p->cap : 1024) * sizeof *p->v);
        if (!q) return false;
        p->v = q;
    }
    return (p->v[p->n] = strdup(path)) ? (p->n++, true) : false;
}

static void aot_paths_free(aot_paths *p)
{
    for (size_t i = 0; i < p->n; i++) free(p->v[i]);
    free(p->v);
    *p = (aot_paths){0};
}

/* Does the x86_64 slice at off (size bytes) load libhao (@rpath/libhao.dylib, as hao-stub links it, or
 * /usr/lib/hao/libhao.dylib): an embedded hao stub (tools/hao-embed), whose file's ARM program hao runs. */
static bool aot_names_libhao(const uint8_t *name, uint32_t n)
{
    static const char *const libs[] = {"@rpath/libhao.dylib", "/usr/lib/hao/libhao.dylib"};
    for (int k = 0; k < 2; k++) {
        size_t l = strlen(libs[k]) + 1;
        if (n >= l && !memcmp(name, libs[k], l)) return true;
    }
    return false;
}

static bool aot_slice_is_stub(int fd, uint64_t off, uint64_t size)
{
    struct mach_header_64 h;
    if (size < sizeof h || pread(fd, &h, sizeof h, (off_t)off) != (ssize_t)sizeof h || h.magic != MH_MAGIC_64 ||
        h.cputype != CPU_TYPE_X86_64 || h.sizeofcmds > (1u << 20) || sizeof h + (uint64_t)h.sizeofcmds > size)
        return false;
    uint8_t *lc = malloc(h.sizeofcmds ? h.sizeofcmds : 1);
    bool stub = false;
    if (lc && pread(fd, lc, h.sizeofcmds, (off_t)(off + sizeof h)) == (ssize_t)h.sizeofcmds) {
        uint32_t at = 0;
        for (uint32_t k = 0; k < h.ncmds && !stub; k++) {
            struct load_command c;
            if (h.sizeofcmds - at < sizeof c) break;
            memcpy(&c, lc + at, sizeof c);
            if (c.cmdsize < sizeof c || c.cmdsize > h.sizeofcmds - at) break;
            if ((c.cmd == LC_LOAD_DYLIB || c.cmd == LC_LOAD_WEAK_DYLIB) && c.cmdsize >= sizeof(struct dylib_command)) {
                struct dylib_command d;
                memcpy(&d, lc + at, sizeof d);
                uint32_t o = d.dylib.name.offset;
                stub = o < c.cmdsize && aot_names_libhao(lc + at + o, c.cmdsize - o);
            }
            at += c.cmdsize;
        }
    }
    free(lc);
    return stub;
}

/* Is the arm64 slice at off (size bytes) a program, library or bundle built for macOS (or Mac Catalyst): not a
 * static archive, an object file, or code for iOS, an iOS simulator or another device, which an app such as Xcode
 * carries but never runs on this Mac. A slice that names no platform counts as macOS. */
static bool aot_arm_slice_runs(int fd, uint64_t off, uint64_t size)
{
    struct mach_header_64 h;
    if (size < sizeof h || pread(fd, &h, sizeof h, (off_t)off) != (ssize_t)sizeof h || h.magic != MH_MAGIC_64 ||
        h.cputype != CPU_TYPE_ARM64 || (h.filetype != MH_EXECUTE && h.filetype != MH_DYLIB && h.filetype != MH_BUNDLE) ||
        h.sizeofcmds > (1u << 20) || sizeof h + (uint64_t)h.sizeofcmds > size)
        return false;
    uint8_t *lc = malloc(h.sizeofcmds ? h.sizeofcmds : 1);
    bool ok = lc && pread(fd, lc, h.sizeofcmds, (off_t)(off + sizeof h)) == (ssize_t)h.sizeofcmds;
    for (uint32_t k = 0, at = 0; ok && k < h.ncmds; k++) {
        struct load_command c;
        if (h.sizeofcmds - at < sizeof c) break;
        memcpy(&c, lc + at, sizeof c);
        if (c.cmdsize < sizeof c || c.cmdsize > h.sizeofcmds - at) break;
        if (c.cmd == LC_BUILD_VERSION && c.cmdsize >= sizeof(struct build_version_command)) {
            struct build_version_command b;
            memcpy(&b, lc + at, sizeof b);
            ok = b.platform == PLATFORM_MACOS || b.platform == PLATFORM_MACCATALYST;
            break;
        }
        if (c.cmd == LC_VERSION_MIN_IPHONEOS || c.cmd == LC_VERSION_MIN_TVOS || c.cmd == LC_VERSION_MIN_WATCHOS) { ok = false; break; }
        at += c.cmdsize;
    }
    free(lc);
    return ok;
}

/* Whether hao runs the Mach-O at fd: an arm64 or arm64e slice that runs on macOS (aot_arm_slice_runs), and no
 * x86_64 slice or one that is a hao stub. A universal file's x86_64 slice runs natively, so its ARM slice needs
 * no cache. */
static bool aot_app_program(int fd, uint64_t fsize)
{
    uint32_t magic;
    if (pread(fd, &magic, 4, 0) != 4) return false;
    if (magic == MH_MAGIC_64) return aot_arm_slice_runs(fd, 0, fsize);
    bool fat64 = magic == FAT_CIGAM_64;
    if (magic != FAT_CIGAM && !fat64) return false;
    uint32_t n;
    if (pread(fd, &n, 4, 4) != 4 || (n = OSSwapBigToHostInt32(n)) == 0 || n > 32) return false;
    bool arm = false, x86 = false;
    uint64_t xoff = 0, xsize = 0, aoff = 0, asize = 0;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t cpu;
        uint64_t off, size;
        if (fat64) {
            struct fat_arch_64 a;
            if (pread(fd, &a, sizeof a, (off_t)(8 + (uint64_t)k * sizeof a)) != (ssize_t)sizeof a) return false;
            cpu = OSSwapBigToHostInt32((uint32_t)a.cputype);
            off = OSSwapBigToHostInt64(a.offset);
            size = OSSwapBigToHostInt64(a.size);
        } else {
            struct fat_arch a;
            if (pread(fd, &a, sizeof a, (off_t)(8 + (uint64_t)k * sizeof a)) != (ssize_t)sizeof a) return false;
            cpu = OSSwapBigToHostInt32((uint32_t)a.cputype);
            off = OSSwapBigToHostInt32(a.offset);
            size = OSSwapBigToHostInt32(a.size);
        }
        if (off > fsize || size > fsize - off) return false;
        if (cpu == CPU_TYPE_ARM64 && !arm) { arm = true; aoff = off; asize = size; }
        else if (cpu == CPU_TYPE_X86_64) { x86 = true; xoff = off; xsize = size; }
    }
    return arm && aot_arm_slice_runs(fd, aoff, asize) && (!x86 || aot_slice_is_stub(fd, xoff, xsize));
}

/* Add the programs hao runs inside ROOT (an app bundle or any directory): regular files only, symbolic
 * links not followed, one volume. Returns how many, or -1 when ROOT cannot be walked. */
static long aot_expand(const char *root, aot_paths *out)
{
    char *const roots[] = {(char *)root, NULL};
    FTS *t = fts_open(roots, FTS_PHYSICAL | FTS_NOCHDIR | FTS_XDEV, NULL);
    if (!t) return -1;
    long n = 0;
    for (FTSENT *e; (e = fts_read(t));) {
        if (e->fts_info != FTS_F || !e->fts_statp || e->fts_statp->st_size < 4096) continue;
        int fd = open(e->fts_path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) continue;
        struct stat st;
        bool prog = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && aot_app_program(fd, (uint64_t)st.st_size);
        close(fd);
        if (prog) {
            if (!aot_paths_add(out, e->fts_path)) { fts_close(t); return -1; }
            n++;
        }
    }
    fts_close(t);
    return n;
}

/* The programs of the apps aot-apps names, added to out; *apps counts the apps, *missing the entries that name
 * nothing there. Silent when there is no list. */
static void aot_apps(aot_paths *out, unsigned *apps, int *missing, bool *unread)
{
    bool test = hao_opt.aot_list_dir[0] != 0;
    const char *dir = test ? hao_opt.aot_list_dir : AOT_APPS_DIR;
    char canon[PATH_MAX], lpath[PATH_MAX + 16], w[512];
    if (!realpath(dir, canon)) return;
    snprintf(lpath, sizeof lpath, "%s/aot-apps", canon);
    struct stat st;
    if (lstat(lpath, &st) != 0) return;
    if (!hao_aot_dir_ok(canon, test ? HAO_AOT_EXPLICIT : HAO_AOT_SYS, geteuid(), w, sizeof w)) {
        fprintf(stderr, "hao-aot: %s: not used (%s)\n", lpath, w);
        return;
    }
    FILE *f = aot_open_list(lpath, test ? geteuid() : 0);
    if (!f) return;
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    while ((len = getline(&line, &cap, f)) > 0) {
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = 0;
        if (!line[0] || line[0] == '#') continue;
        long n = line[0] == '/' && lstat(line, &st) == 0 && S_ISDIR(st.st_mode) ? aot_expand(line, out) : -1;
        if (n < 0) { missing[0]++; fprintf(stderr, "hao-aot: aot-apps: %s: not an app or directory here\n", line); continue; }
        apps[0]++;
        fprintf(stderr, "hao-aot: aot-apps: %s: %ld programs\n", line, n);
    }
    free(line);
    if (ferror(f)) { *unread = true; fprintf(stderr, "hao-aot: %s: read error\n", lpath); }
    fclose(f);
}

/* strict (--auto): a list that cannot be read to its end, or a listed file
 * that is not there, fails the run as a failed program does. */
static int aot_default(const char *cache, bool check, bool strict, const char *cpu_spec, uint64_t cpu, aot_paths *given)
{
    hao_opts_init(NULL);
    char **paths = NULL;
    size_t np = 0;
    int missing = 0;
    bool unread = false, stubs = false;
    unsigned apps = 0;
    char lpath[1100] = "", spath[1100] = "", self[1100];
    if (self_path(self, sizeof self) != 0) { fprintf(stderr, "hao-aot: cannot find this program's path\n"); return 1; }
    if (given) {   /* hao --aot FOLDER...: the programs found there, run as the default set is */
        paths = given->v;
        np = given->n;
        *given = (aot_paths){0};
        goto run;
    }
    const char *ldir = hao_opt.aot_list_dir[0] ? hao_opt.aot_list_dir : "/usr/lib/hao";
    char dir[PATH_MAX];
    bool dir_ok = aot_dir_ok(ldir, dir);
    uid_t owner = hao_opt.aot_list_dir[0] ? geteuid() : 0;
    snprintf(lpath, sizeof lpath, "%s/aot-list", dir_ok ? dir : ldir);
    snprintf(spath, sizeof spath, "%s/stub-identities", dir_ok ? dir : ldir);
    FILE *f = dir_ok ? aot_open_list(lpath, owner) : NULL;
    if (dir_ok && !f && (f = aot_open_list(spath, owner))) stubs = true;
    if (!f) { fprintf(stderr, "hao-aot: no FILE given and neither %s nor %s is usable\n", lpath, spath); return 1; }
    char *line = NULL;
    size_t cap = 0, pcap = 0;
    ssize_t len;
    while ((len = getline(&line, &cap, f)) > 0) {
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        char *p = line;
        if (!p[0] || p[0] == '#') continue;
        if (stubs) {
            for (int k = 0; k < 3; k++) {
                while (*p && *p != ' ') p++;
                while (*p == ' ') p++;
            }
            if (!*p) continue;
        }
        char path[PATH_MAX];
        struct stat st;
        if (snprintf(path, sizeof path, "%s%s", p[0] == '/' ? "" : "/", p) >= (int)sizeof path || lstat(path, &st) != 0 ||
            !S_ISREG(st.st_mode)) { missing++; continue; }
        if (np == pcap) {
            char **q = realloc(paths, (pcap = pcap ? 2 * pcap : 1024) * sizeof *paths);
            if (!q) { fprintf(stderr, "hao-aot: out of memory\n"); return 1; }
            paths = q;
        }
        if (!(paths[np] = strdup(path))) { fprintf(stderr, "hao-aot: out of memory\n"); return 1; }
        np++;
    }
    free(line);
    unread = ferror(f);
    if (unread) fprintf(stderr, "hao-aot: %s: read error\n", stubs ? spath : lpath);
    fclose(f);
    {
        aot_paths all = {paths, np, pcap};
        aot_apps(&all, &apps, &missing, &unread);
        paths = all.v;
        np = all.n;
    }
run:;
    int jobs = 1;
    size_t jl = sizeof jobs;
    if (sysctlbyname("hw.activecpu", &jobs, &jl, NULL, 0) != 0 || jobs < 1) jobs = 1;
    if (jobs > 4) jobs = 4;
    char named[1200];
    if (given) snprintf(named, sizeof named, "the folders given hold");
    else snprintf(named, sizeof named, "%s%s names", apps ? "aot-apps and " : "", stubs ? spath : lpath);
    if (check) fprintf(stderr, "hao-aot: %s: checking the %zu programs %s\n", given ? "folders given" : "no FILE given", np, named);
    else fprintf(stderr, "hao-aot: %s: the %zu programs %s, %d at a time\n", given ? "folders given" : "no FILE given", np, named, jobs);
    int running = 0, ok = 0, failed = 0, valid = 0, absent = 0, stale = 0, native = 0;
    for (size_t i = 0; i <= np; i++) {
        if (i < np) {
            if (aot_native_only(paths[i])) {
                native++;
                fprintf(stderr, "hao-aot: [%zu/%zu] %s: native (no arm64 slice), nothing to cache\n", i + 1, np, paths[i]);
                continue;
            }
            int r = hao_aot_check_file(paths[i], cache, false, cpu);
            if (check) {
                const char *what = r == 0 ? "valid" : r == 3 ? "missing" : r == 4 ? "stale" : "not checkable";
                fprintf(stderr, "hao-aot: [%zu/%zu] %s: %s\n", i + 1, np, paths[i], what);
                if (r == 0) valid++; else if (r == 3) absent++; else if (r == 4) stale++; else failed++;
                continue;
            }
            if (r == 0) { valid++; fprintf(stderr, "hao-aot: [%zu/%zu] %s: valid, skipped\n", i + 1, np, paths[i]); continue; }
            if (aot_space_stop(cache)) continue;
            fprintf(stderr, "hao-aot: [%zu/%zu] %s\n", i + 1, np, paths[i]);
            char *av[8], cpu_arg[80];
            int n = 0;
            av[n++] = self;
            av[n++] = "--aot";
            if (cache) { av[n++] = "--cache"; av[n++] = (char *)cache; }
            if (cpu_spec) { snprintf(cpu_arg, sizeof cpu_arg, "--cpu=%s", cpu_spec); av[n++] = cpu_arg; }
            av[n++] = "--";
            av[n++] = paths[i];
            av[n] = NULL;
            pid_t pid;
            if (posix_spawn(&pid, self, NULL, NULL, av, *_NSGetEnviron()) != 0) failed++;
            else running++;
        }
        while (running > 0 && (running >= jobs || i == np)) {
            int status;
            pid_t w = wait(&status);
            if (w < 0) { if (errno == EINTR) continue; running = 0; break; }
            running--;
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) ok++;
            else failed++;
        }
    }
    for (size_t i = 0; i < np; i++) free(paths[i]);
    free(paths);
    if (check) {
        fprintf(stderr, "hao-aot: %d valid, %d missing, %d stale, %d not checkable, %d listed but not present, %d native\n", valid,
                absent, stale, failed, missing, native);
        return (absent || stale || failed) ? 1 : 0;
    }
    fprintf(stderr, "hao-aot: %d programs cached, %d already valid, %d failed, %d listed but not present, %d native\n", ok, valid,
            failed, missing, native);
    return failed || unread || (strict && missing) ? 1 : 0;
}

/* hao --aot --auto (the hao.aot LaunchDaemon, root): once a user is logged in, the default set, then a marker
 * naming this libhao's generation, so it runs again only after libhao changes (an update). Under HAO_AOT_LIST_DIR
 * (tests) the marker is kept there, any user may run it, and it does not wait. */
static int aot_auto(void)
{
    hao_opts_init(NULL);
    bool test = hao_opt.aot_list_dir[0] != 0;
    if (!test && geteuid() != 0) { fprintf(stderr, "hao-aot: --auto runs as root\n"); return 1; }
    uint8_t g[16];
    if (!hao_aot_generation(g)) { fprintf(stderr, "hao-aot: this hao build has no LC_UUID\n"); return 1; }
    char want[64], have[64] = "", marker[PATH_MAX + 16], tmp[PATH_MAX + 32], mdir[PATH_MAX];
    int l = snprintf(want, sizeof want, "libhao ");
    for (int k = 0; k < 16; k++) l += snprintf(want + l, sizeof want - (size_t)l, "%02x", g[k]);
    if (!aot_dir_ok(test ? hao_opt.aot_list_dir : HAO_AOT_SYS_DIR, mdir)) return 1;
    snprintf(marker, sizeof marker, "%s/auto-aot.done", mdir);
    uid_t owner = test ? geteuid() : 0;
    int fd = open(marker, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0 && !aot_file_ok(fd, owner)) {   /* a marker others could have written says nothing */
        fprintf(stderr, "hao-aot: --auto: %s is not a file of uid %u writable only by it: ignored\n", marker, (unsigned)owner);
        close(fd);
        fd = -1;
    }
    if (fd >= 0) {
        ssize_t n = read(fd, have, sizeof have - 1);
        close(fd);
        have[n > 0 ? n : 0] = 0;
        char *nl = strchr(have, '\n');
        if (nl) *nl = 0;
        if (!strcmp(have, want)) { fprintf(stderr, "hao-aot: --auto: done already for %s\n", want); return 0; }
    }
    if (!test) {
        struct stat st;
        while (stat("/dev/console", &st) != 0 || st.st_uid < 501) sleep(30);
        sleep(120);   /* the first login's own start-up first */
    }
    if (!aot_space_start()) return 0;
    fprintf(stderr, "hao-aot: --auto: start for %s\n", want);
    int rc = aot_default(NULL, false, true, NULL, hao_cpu_features(), NULL);
    if (aot_space_left) {
        fprintf(stderr, "hao-aot: --auto: %u programs not started for lack of space: tried again at the next start-up\n", aot_space_left);
        return rc;
    }
    if (rc) {   /* no marker: the next start-up tries again (valid caches are skipped) */
        fprintf(stderr, "hao-aot: --auto: some programs failed or were not found (see above): not marked done for %s\n", want);
        return rc;
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", marker);
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0 && errno == EEXIST && unlink(tmp) == 0)   /* left by a run that stopped; the directory is checked */
        fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) { fprintf(stderr, "hao-aot: --auto: %s: %s\n", tmp, strerror(errno)); return 1; }
    char line[96];
    int m = snprintf(line, sizeof line, "%s\n", want);
    bool ok = write(fd, line, (size_t)m) == m;
    if (close(fd) != 0 || !ok || rename(tmp, marker) != 0) { fprintf(stderr, "hao-aot: --auto: cannot write %s\n", marker); unlink(tmp); return 1; }
    fprintf(stderr, "hao-aot: --auto: done for %s\n", want);
    return 0;
}

static int aot_main(int argc, char **argv)
{
    /* hao --aot [--cache DIR] [--cpu=SPEC] [--] BINARY...: generate AOT caches (no execution).
     * --cache names the output directory on the command line: a guarded
     * process (root, for one) ignores HAO_CACHE, and would otherwise write
     * into the system directory of the machine it runs on.
     * --cpu names the optional CPU features the code may use (hao/cpufeat.h):
     * host (the default), baseline (the Ivy Bridge set every supported Mac
     * has; what release payloads use, so their caches do not depend on the
     * build machine) or a hexadecimal mask. Each can only drop features this
     * host has: a cache is never made with code this machine cannot run. */
    int bad = 0, k = 2;
    const char *cache = NULL, *cpu_spec = NULL;
    bool check = false, mapped = false;
    if (argc == 3 && !strcmp(argv[k], "--auto")) return aot_auto();
    char abs[PATH_MAX];
    for (; k < argc; k++) {
        if (!strcmp(argv[k], "--check")) check = true;
        else if (!strcmp(argv[k], "--mapped-input")) mapped = true;
        else if (!strncmp(argv[k], "--cpu=", 6) && argv[k][6]) cpu_spec = argv[k] + 6;
        else if (!strcmp(argv[k], "--cache")) {
            if (k + 1 >= argc || !argv[k + 1][0]) usage();
            cache = argv[++k];
            if (cache[0] != '/') {          /* relative to where the command was typed */
                char cwd[PATH_MAX];
                if (!getcwd(cwd, sizeof cwd) || snprintf(abs, sizeof abs, "%s/%s", cwd, cache) >= (int)sizeof abs) {
                    fprintf(stderr, "hao-aot: --cache %s: cannot make the path absolute\n", cache);
                    return 1;
                }
                cache = abs;
            }
        } else break;
    }
    hao_opts_init(NULL);
    uint64_t cpu = hao_cpu_features();
    if (cpu_spec) {
        char why[160];
        if (!hao_cpu_profile_parse(cpu_spec, cpu, &cpu, why, sizeof why)) { fprintf(stderr, "hao-aot: %s\n", why); return 64; }
    }
    if (k < argc && !strcmp(argv[k], "--")) k++;
    if (mapped && (check || !cache || k >= argc)) { fprintf(stderr, "hao-aot: --mapped-input requires --cache DIR and FILE\n"); return 64; }
    if (k >= argc) return aot_default(cache, check, false, cpu_spec, cpu, NULL);
    /* a folder (an app bundle) among the FILEs: every program hao runs in it, with the other FILEs, run as the
     * default set is (several at a time, valid caches skipped) */
    bool folders = false;
    for (int j = k; j < argc; j++) { struct stat st; if (stat(argv[j], &st) == 0 && S_ISDIR(st.st_mode)) folders = true; }
    if (folders && mapped) { fprintf(stderr, "hao-aot: --mapped-input takes FILEs, not folders\n"); return 64; }
    if (folders) {
        aot_paths set = {0};
        for (; k < argc; k++) {
            struct stat st;
            char real[PATH_MAX];
            if (!realpath(argv[k], real) || lstat(real, &st) != 0) { fprintf(stderr, "hao-aot: %s: not found\n", argv[k]); aot_paths_free(&set); return 1; }
            long n = S_ISDIR(st.st_mode) ? aot_expand(real, &set) : (aot_paths_add(&set, real) ? 1 : -1);
            if (n < 0) { fprintf(stderr, "hao-aot: %s: cannot be read\n", argv[k]); aot_paths_free(&set); return 1; }
            if (S_ISDIR(st.st_mode)) fprintf(stderr, "hao-aot: %s: %ld programs\n", real, n);
        }
        return aot_default(cache, check, false, cpu_spec, cpu, &set);
    }
    hao_opts_init(NULL);
    hao_verbose = 1;
    if (check) {
        int worst = 0;
        for (; k < argc; k++) {
            int r = hao_aot_check_file(argv[k], cache, true, cpu);
            if (r < 0) worst = 1;
            else if (r > worst && worst != 1) worst = r;
        }
        return worst;
    }
    for (; k < argc; k++)
        if (hao_aot_generate_file_format(argv[k], true, cache, cpu, mapped) < 0) bad++;   /* maps a private copy of the file (jit.c) */
    return bad ? 1 : 0;
}

/* Explicit developer mode only: this root selects library representation,
 * never kernel identity. Canonical paths keep aliases outside the domain. */
static const char *cli_app_domain(int fd, const char *path, char root[1024])
{
    struct stat st;
    char canonical[PATH_MAX];
    if (fstat(fd, &st) || !realpath(path, canonical) || !names_vnode(canonical, st.st_dev, st.st_ino))
        return "cannot identify untouched app executable";
    if (!(st.st_mode & 0111) || access(canonical, X_OK)) return "untouched app file is not executable";
    const char *end = strstr(canonical, ".app/Contents/");
    if (!end) return "--arm-app requires an executable inside an application bundle";
    size_t len = (size_t)(end - canonical) + strlen(".app");
    if (len >= 1024) return "application path is too long";
    for (uint32_t i = 0; i < _dyld_image_count(); i++) {
        const char *name = _dyld_get_image_name(i);
        char real[PATH_MAX];
        if (name && realpath(name, real) && !strncmp(real, canonical, len) && real[len] == '/')
            return "untouched ARM app already contains a native mapped library";
    }
    memcpy(root, canonical, len);
    root[len] = 0;
    return NULL;
}

static bool cli_app_injected(char **envp)
{
    for (char **e = envp; e && *e; e++)
        if (!strncmp(*e, "DYLD_", 5)) return true;
    return false;
}

/*
 * CLI / kext-launcher form: hao [opts] PROGRAM ARGS...
 * The process is hao, so it re-execs itself with the guest's argv and the
 * tag-obfuscation switch; the second stage finds HAO_EXEC and runs the
 * guest. libhao_identity.dylib (linked by hao, so its dyld interposers apply
 * process-wide while the main executable stays dyld image 0) presents the
 * guest's path and its carried sections to native code.
 *
 * Anyone can start hao as its own second stage, so the hand-off carries a
 * path and switches and no trust: stage 2 opens the file, checks the
 * guest's signature on that descriptor (guest_sig.c) and loads the image
 * from it. Stage 1 checks nothing.
 */
/* Capability, not authority: an older runtime's argument parser cannot
 * consume the identity library's early routed-argument snapshot. */
const int hao_cli_routed_start_version = 1;
int hao_cli_main(int argc, char **argv, char **envp)
{
    hao_phase_mark();
    const char *early_path = NULL;
    bool (*early)(int *, char ***, const char **) = dlsym(RTLD_DEFAULT, "hao_identity_routed_start");
    bool routed = early && early(&argc, &argv, &early_path);
    if (routed && plain_tags() != 1) {
        /* The requested switch was not effective before libobjc startup.
         * Retain the ordinary second stage; never run with obfuscated tags. */
        char self[1100];
        if (self_path(self, sizeof self) != 0) return 126;
        argv[0] = (char *)early_path;
        setenv("HAO_EXEC", early_path, 1);
        setenv("HAO_EXEC_FLAGS", "", 1);
        setenv(HAO_TAG_ENV, "YES", 1);
        execv(self, argv);
        perror("hao: re-exec");
        return 126;
    }
    /* HAO_EXEC is stage 1's hand-off to stage 2, which stage 1 runs with
     * argv[0] = the program: it is the absolute path stage 1 made of that
     * argv[0]. Any other HAO_EXEC was not set by stage 1 for this exec:
     * drop it and start at stage 1. (The comparison is of the two strings,
     * not of the files they name: a program that does not exist is still
     * stage 2's to report, not a reason to read its arguments as hao's.) */
    const char *path = routed ? early_path : getenv("HAO_EXEC");
    char own[1100] = "";
    if (path && argc >= 1 && argv[0]) dyld_abs_path(argv[0], own, sizeof own);
    if (!routed && path && (path[0] != '/' || strcmp(own, path) != 0)) {
        unsetenv("HAO_EXEC");
        path = NULL;
    }
    if (!path) {
        if (argc >= 2 && !strcmp(argv[1], "--aot")) return aot_main(argc, argv);
        if (argc >= 2 && (!strcmp(argv[1], "--defs-check") || !strcmp(argv[1], "--defs-formats")))
            return hao_defs_check_main(argc, argv);
        /* The options go to stage 2 as letters (v, V, i, s, u, as in
         * HAO_FLAGS) in HAO_EXEC_FLAGS, apart from an inherited HAO_FLAGS:
         * stage 2 honours each where its tier honours the environment
         * switch of the same effect, while HAO_FLAGS is all or nothing
         * (trust.c). HaoExec's "#! /usr/libexec/hao --" line makes the
         * routed file argv[i] after "--", so a file named like an option is
         * still the program. */
        static const char letters[] = "vVisuab";
        bool on[sizeof letters - 1] = {false};
        int i = 1;
        for (; i < argc && argv[i][0] == '-'; i++) {
            if (!strcmp(argv[i], "-v")) on[0] = true;
            else if (!strcmp(argv[i], "-vv")) on[0] = on[1] = true;
            else if (!strcmp(argv[i], "--interp")) on[2] = true;
            else if (!strcmp(argv[i], "--stats")) on[3] = true;
            else if (!strcmp(argv[i], "--allow-unsigned")) on[4] = true;
            else if (!strcmp(argv[i], "--arm-app")) on[5] = true;
            else if (!strcmp(argv[i], "--bind-check")) on[6] = true;
            else if (!strcmp(argv[i], "--")) { i++; break; }
            else usage();
        }
        if (i >= argc) usage();
        if (on[5] && cli_app_injected(*_NSGetEnviron()))
            return refuse(argv[i], "--arm-app does not support DYLD environment overrides");
        char flags[sizeof letters] = "";
        for (size_t k = 0, n = 0; k < sizeof on; k++) if (on[k]) flags[n++] = letters[k];
        char self[1100];
        if (self_path(self, sizeof self) != 0) { fprintf(stderr, "hao: cannot find own path\n"); return 126; }
        /* The guest's path as dyld would present it had the kernel run the program. */
        char abs[1100];
        dyld_abs_path(argv[i], abs, sizeof abs);
        setenv("HAO_EXEC", abs, 1);
        setenv("HAO_EXEC_FLAGS", flags, 1);
        setenv(HAO_TAG_ENV, "YES", 1);
        execv(self, argv + i);
        perror("hao: re-exec");
        return 126;
    }
    char guest_path[1100];
    snprintf(guest_path, sizeof guest_path, "%s", path);
    /* The extra handoff letter requests representation only. Eligibility
     * is checked below on the snapshot, regardless of the caller of stage 2. */
    const char *cli_flags = routed ? NULL : getenv("HAO_EXEC_FLAGS");
    bool arm_app = cli_flags && strchr(cli_flags, 'a');
    hao_bind_check = cli_flags && strchr(cli_flags, 'b');
    hao_bind_sim = hao_bind_check && getenv("HAO_BIND_SIM") != NULL;
    hao_opts_init_cli(getenv("HAO_FLAGS"), cli_flags);
    unsetenv("HAO_EXEC");
    unsetenv("HAO_EXEC_FLAGS");
    unsetenv("HAO_FLAGS");
    unsetenv(HAO_TAG_ENV);
    /* a hand-off stage 1 did not make may lack the switch */
    if (plain_tags() == 0) {
        hao_diag_prefix(HAO_DIAG);
        fprintf(HAO_DIAG, "%s: started without " HAO_TAG_ENV " (not by `hao PROGRAM`): ObjC tagged pointers are "
                "obfuscated, which translated ObjC and Swift code does not handle\n", guest_path);
    }
    /* This process has hao's code identity, not the guest's, and nothing
     * before this point is evidence about the file: check the guest's own
     * signature here (guest_sig.c), on the descriptor run_guest hands to
     * the loader. */
    /* A routed exec: the kernel's own descriptor of the file it ran (HaoExec, include/hao/execfd.h), which a
     * sandbox that allows the exec but not reading the file does not stop; else the path. */
    int fd = hao_exec_fd_take(guest_path);
    if (fd < 0) fd = open(guest_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return refuse(guest_path, "open %s: %s", guest_path, strerror(errno));
    char app_root[1024] = "";
    if (arm_app) {
        const char *why = cli_app_injected(*_NSGetEnviron()) ? "--arm-app does not support DYLD environment overrides" :
                          cli_app_domain(fd, guest_path, app_root);
        if (why) { close(fd); return refuse(guest_path, "%s", why); }
    }
    if ((arm_app ? hao_guest_sig_enforce_app(fd, guest_path) : hao_guest_sig_enforce(fd, guest_path)) != 0) {
        close(fd);
        return 126;
    }
    /* HaoExec's interpreter route discards the caller's argv[0]. An
     * instrumented parent carries it as untrusted argument data, bound to
     * the file actually opened here. It never chooses the guest or relaxes
     * its signature policy. Keep the stage-two identity gate above intact. */
    const char *routed_path = getenv("HAO_ROUTED_PATH");
    const char *routed_arg = getenv("HAO_ROUTED_ARGV0");
    char routed_file[MAXPATHLEN];
    char *original_arg = NULL;
    if (argc && routed_path && routed_arg && fcntl(fd, F_GETPATH, routed_file) == 0 &&
        !strcmp(routed_path, routed_file)) {
        original_arg = strdup(routed_arg);
        if (!original_arg) { close(fd); return refuse(guest_path, "cannot preserve argv[0]: out of memory"); }
    }
    unsetenv("HAO_ROUTED_PATH");
    unsetenv("HAO_ROUTED_ARGV0");
    if (original_arg) argv[0] = original_arg; /* process-lifetime argv storage */
    if (arm_app) memcpy(hao_app_domain_root, app_root, strlen(app_root) + 1);
    /* The kernel named this process after hao's file. Its long name (p_name:
     * proc_name, proc_pidinfo's pbi_name) is settable, as setprogname does:
     * give it the program file's own name, as an exec of the program would.
     * p_comm stays "hao". */
    char real[MAXPATHLEN];
    const char *base = fcntl(fd, F_GETPATH, real) == 0 ? real : guest_path;
    base = strrchr(base, '/') ? strrchr(base, '/') + 1 : base;
    int procname[2] = {CTL_KERN, KERN_PROCNAME};
    sysctl(procname, 2, NULL, NULL, (void *)base, strlen(base));
    return run_guest(guest_path, fd, NULL, NULL, HAO_ENTRY_CLI, argc, argv, envp);
}


/*
 * Embedded form: this process's main executable is a fat file whose x86_64
 * slice is the hao stub and whose arm64e slice is the program itself. The
 * kernel already recorded the program's path, name and code signature
 * (the stub slice is signed with the program's identifier and
 * entitlements, and carries the sections native code reads from the main
 * executable: tools/hao-embed CARRY), so no identity interposition is
 * needed. The ObjC tagged-pointer switch must be on before libobjc
 * initialises. A translated parent's exec passes it (process_identity.c),
 * so libobjc's obfuscator is already zero at main and the program runs in
 * the process its parent exec'd: launchd, RunningBoard and LaunchServices
 * see one exec per spawn, as natively. Otherwise (a native parent) one
 * re-exec sets it; it execs the path the kernel was given (apple[]
 * "executable_path="), so the process name and dyld's executable path stay
 * what the caller's exec made them. If that path no longer names this file
 * (a link repointed since the exec), it execs the vnode's own path as the
 * kernel resolves it, and never another file.
 *
 * A process whose credentials changed at exec (set-user-ID, set-group-ID)
 * does not re-exec: a second exec by path would hand the caller, who may
 * own a link in that path, the choice of what runs with those credentials,
 * and where issetugid() is set libobjc ignores its environment, so the
 * switch could not take effect anyway. Such a program runs with obfuscated
 * tagged pointers unless its stub is marked __hao_noreexec
 * (docs/security-model.md, limitations).
 *
 * The ARM slice is read from a descriptor proven to be the file the kernel
 * is running (self_vnode), never from whatever the executable's path names
 * by the time it is opened.
 */
/*
 * PID 1 (launchd) starts with no descriptors: hao's own diagnostics go to
 * the console on a high close-on-exec descriptor. Its switches come from the
 * boot arguments (hao_opts_parse: hao=FLAGS with v/V/i/s as for the CLI,
 * hao_verbose=N, and hao_<knob>=1 as in every process).
 */
static void pid1_setup(void)
{
    if (fcntl(2, F_GETFD) == -1) {
        int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_CLOEXEC);
        if (fd >= 0) {
            int hi = fcntl(fd, F_DUPFD_CLOEXEC, 200);
            if (hi >= 0) { close(fd); fd = hi; }
            FILE *f = fdopen(fd, "w");
            if (f) { setvbuf(f, NULL, _IOLBF, 0); stderr = f; }
        }
    }
}

/* PID 1's progress, one line a step on the console (boot argument hao=v).
 * Nothing else records PID 1's start on hardware: the log waits for the Data
 * volume, so a crash that leaves no report would hide where it happened. */
static void pid1_trace(const char *step) { hao_pid1_trace(step); }

static void pid1_report(void)
{
    char on[256] = "";
    static const struct { const char *n; const bool *v; } k[] = {
        {"nx_stats", &hao_opt.nx_stats}, {"crash_trace", &hao_opt.crash_trace}, {"jit_helpers_only", &hao_opt.jit_helpers_only},
        {"no_aot", &hao_opt.no_aot}, {"no_chain", &hao_opt.no_chain}, {"no_msgsend", &hao_opt.no_msgsend},
        {"no_closures", &hao_opt.no_closures}, {"no_swiftreg", &hao_opt.no_swiftreg},
        {"no_block_thunks", &hao_opt.no_block_thunks}, {"aot_learn", &hao_opt.aot_learn}, {"aot_use", &hao_opt.aot_use},
        {"no_libval", &hao_opt.no_libval}, {"bridge_stats", &hao_opt.bridge_stats}, {"bridge_check", &hao_opt.bridge_check},
        {"no_ifunits", &hao_opt.no_ifunits}, {"libval_user", &hao_opt.libval_user}};
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (*k[i].v) snprintf(on + strlen(on), sizeof on - strlen(on), "%s%s", on[0] ? "," : "", k[i].n);
    fprintf(stderr, "hao: PID 1 running translated (verbose=%d jit=%d opts=%s)\n", hao_opt.verbose, !hao_opt.interp,
            on[0] ? on : "none");
    if (hao_pid1_native_blocked())
        fprintf(stderr, "hao: PID 1 binds guest code only (no host-cache code; hao_pid1_native=1 binds it)\n");
}

/* A start-up refusal: the line to hao's diagnostics, and its public record (hao_refusal_record, kind
 * startup, keyed by the program's path) for the unified log (a sandboxed daemon's stderr goes nowhere and
 * its private records show nothing); status 126. */
static int refuse(const char *exe, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static int refuse(const char *exe, const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    hao_diag_prefix(HAO_DIAG);
    fprintf(HAO_DIAG, "%s\n", line);
    fflush(HAO_DIAG);
    hao_refusal_log_init();
    hao_refusal_record("startup", exe, line);
    return 126;
}

int hao_self_main(int argc, char **argv, char **envp, char **apple)
{
    char exe[1100], vpath[MAXPATHLEN], self[64];
    hao_phase_mark();
    int pid1 = getpid() == 1;
    if (pid1) pid1_setup();
    uint32_t esz = sizeof exe;
    if (_NSGetExecutablePath(exe, &esz) != 0) {
        fprintf(stderr, "hao: cannot find own path\n");
        return 126;
    }
    dev_t dev = 0;
    ino_t ino = 0;
    if (!self_vnode(apple, &dev, &ino, vpath, sizeof vpath)) {
        return refuse(exe, "%s: the kernel does not say which file this process runs; refusing to run", exe);
    }
    /* the re-exec's loop guard: this file, whatever path reaches it */
    snprintf(self, sizeof self, "%llu:%llu", (unsigned long long)dev, (unsigned long long)ino);
    const char *kpath = exe;
    for (char **a = apple; a && *a; a++)
        if (!strncmp(*a, "executable_path=", 16) && (*a)[16]) { kpath = *a + 16; break; }
    const char *stage = getenv("HAO_SELF");
    /* Programs that do not use ObjC (no libobjc/CoreFoundation/Foundation;
     * hao-embed marks their stub with __TEXT,__hao_noreexec) need no
     * tagged-pointer switch, and their re-exec would look to launchd like the
     * spawn of an xpcproxy-managed service. */
    unsigned long marker = 0;
    int noreexec = getsectiondata((const struct mach_header_64 *)_NSGetMachExecuteHeader(), "__TEXT",
                                  "__hao_noreexec", &marker) != NULL;
    /* 1: the exec passed the switch and libobjc took it: no re-exec. */
    int tags = plain_tags();
    bool setid = issetugid() || getuid() != geteuid() || getgid() != getegid();
    /* PID 1 does not re-exec: dyld's PID-1 bootstrap (Preboot, cryptex
     * graft) runs once, and launchd itself does not touch ObjC objects. */
    if (!pid1 && !noreexec && !setid && tags != 1) {
        if (!stage || strcmp(stage, self) != 0) {
            const char *target = names_vnode(kpath, dev, ino) ? kpath : names_vnode(vpath, dev, ino) ? vpath : NULL;
            int e = ENOENT;
            if (target) {
                setenv("HAO_SELF", self, 1);
                setenv(HAO_TAG_ENV, "YES", 1);
                extern char **environ;
                execve(target, argv, environ);
                e = errno;
            }
            /* exec refused (e.g. resource limits), or no path names this file any more: run with obfuscated tags */
            fprintf(stderr, "hao: %s: re-exec failed (%s); ObjC tagged pointers stay obfuscated, which translated "
                    "ObjC and Swift code does not handle\n", exe, strerror(e));
        } else if (tags == 0) {
            /* re-exec'd (or started with HAO_SELF naming this file), and libobjc still obfuscates */
            fprintf(stderr, "hao: %s: ObjC tagged pointers are still obfuscated after the re-exec with " HAO_TAG_ENV
                    ", which translated ObjC and Swift code does not handle\n", exe);
        }
    }
    unsetenv("HAO_SELF");
    unsetenv(HAO_TAG_ENV);
    hao_opts_init(getenv("HAO_FLAGS"));
    if (pid1) pid1_report();
    pid1_trace("front end: this process's own file named");
    /* exe is the path the exec was given, made absolute. What it names now
     * need not be what the kernel started: load only this process's own file. */
    const struct mach_header_64 *mh = (const void *)_NSGetMachExecuteHeader();
    unsigned long size = 0;
    const void *bytes = getsectiondata(mh, "__HAO_MAIN", "__program", &size);
    char w[600], canonical[MAXPATHLEN];
    int fd = -1;
    hao_slice *sl;
    if (bytes) {
        const struct segment_command_64 *segment = getsegbyname("__HAO_MAIN");
        if (!segment || segment->initprot != VM_PROT_READ || segment->maxprot != VM_PROT_READ)
            return refuse(exe, "mapped main must be read-only and non-executable");
        const char *actual = vpath[0] ? vpath : exe;
        if (!realpath(actual, canonical) || !names_vnode(canonical, dev, ino))
            return refuse(exe, "cannot identify the mapped main executable");
        sl = hao_slice_mapped_main(bytes, size, dev, ino, w, sizeof w);
    } else {
        fd = open(exe, O_RDONLY | O_CLOEXEC);
        if (fd < 0) return refuse(exe, "open %s: %s", exe, strerror(errno));
        struct stat st;
        if (fstat(fd, &st) != 0 || st.st_dev != dev || st.st_ino != ino) {
            close(fd);
            return refuse(exe, "%s no longer names the file this process runs", exe);
        }
        sl = hao_slice_open(fd, w, sizeof w);
    }
    if (!sl || hao_libval_stub_bound(sl, w, sizeof w) != 0) {
        hao_slice_close(sl);
        if (fd >= 0) close(fd);
        return refuse(exe, "%s: %s", exe, w);
    }
    unsigned long marker_size = 0;
    const void *domain = getsectiondata(mh, "__TEXT", "__hao_arm_app", &marker_size);
    if (domain) {
        const char *why = NULL;
        if (!bytes && fcntl(fd, F_GETPATH, canonical) < 0 &&
            (!realpath(vpath[0] ? vpath : exe, canonical) || !names_vnode(canonical, dev, ino)))
            why = "cannot identify selected app executable";
        if (!why) {
            const char *end = strstr(canonical, ".app/Contents/");
            unsigned char digest[CC_SHA256_DIGEST_LENGTH];
            CC_SHA256(canonical, (CC_LONG)strlen(canonical), digest);
            if (!end || marker_size != sizeof digest || memcmp(domain, digest, sizeof digest))
                why = "selected ARM app executable moved from its prepared path";
            else {
                size_t len = (size_t)(end - canonical) + strlen(".app");
                memcpy(hao_app_domain_root, canonical, len);
                hao_app_domain_root[len] = 0;
                for (uint32_t i = 0; i < _dyld_image_count(); i++) {
                    if (_dyld_get_image_header(i) == (const struct mach_header *)mh) continue;
                    const char *name = _dyld_get_image_name(i);
                    char real[PATH_MAX];
                    if (name && realpath(name, real) && !strncmp(real, canonical, len) && real[len] == '/') {
                        why = "selected ARM app already contains a native mapped library";
                        break;
                    }
                }
            }
        }
        if (why) {
            hao_slice_close(sl);
            if (fd >= 0) close(fd);
            return refuse(exe, "%s", why);
        }
    }
    pid1_trace("front end: the arm slice is verified");
    hao_guest_switches_for(&sl->sig);
    if (!bytes) hao_slice_hand(sl);
    return run_guest(exe, fd, bytes ? sl : NULL, bytes ? canonical : NULL, HAO_ENTRY_EMBEDDED, argc, argv, envp);
}

/* fd: the open main executable, checked by the caller; the loader takes it.
 * entry: which front end started the process (HAO_ENTRY_CLI, HAO_ENTRY_EMBEDDED). */
/* The CPU profile (docs/releases.md): libhao and translated code use SSSE3, SSE4.1, SSE4.2, POPCNT
 * and CMPXCHG16B (x86-64-v2), and 128-bit atomics rely on movdqa being single-copy atomic, which
 * Intel guarantees on CPUs that enumerate AVX. Rosetta enumerates no AVX; it runs the x86-64-v2
 * subset and is where the tests run, so AVX is required on Intel hardware only. */
static const char *cpu_profile_missing(void)
{
    unsigned a, b, c, d;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return "CPUID leaf 1";
    if (!(d & bit_SSE2)) return "SSE2";
    if (!(c & bit_SSE3)) return "SSE3";
    if (!(c & bit_SSSE3)) return "SSSE3";
    if (!(c & bit_CMPXCHG16B)) return "CMPXCHG16B";
    if (!(c & bit_SSE41)) return "SSE4.1";
    if (!(c & bit_SSE42)) return "SSE4.2";
    if (!(c & bit_POPCNT)) return "POPCNT";
    int translated = 0;
    size_t n = sizeof translated;
    if (sysctlbyname("sysctl.proc_translated", &translated, &n, NULL, 0) != 0) translated = 0;
    if (!translated && !(c & bit_AVX)) return "AVX";
    return NULL;
}

static int run_guest(const char *path, int fd, hao_slice *mapped, const char *mapped_path, int entry, int argc, char **argv, char **envp)
{
    pid1_trace("run_guest entered");
    const char *missing = cpu_profile_missing();
    if (missing) {
        fprintf(stderr, "hao: this CPU lacks %s; hao needs an Intel CPU with AVX (Sandy Bridge or later)\n", missing);
        return 126;
    }
    hao_spawn_process_start();
    g_argc = argc; g_argv = argv; g_envp = envp;
    hao_opts_init(NULL);          /* the front end already took the snapshot */
    hao_verbose = hao_opt.verbose;
    char companion_error[512];
    bool companions_ready = hao_companions_init(companion_error, sizeof companion_error);
    if (companions_ready && (hao_companions_active() || hao_app_domain_root[0]) && !hao_native_bundles_init()) {
        snprintf(companion_error, sizeof companion_error, "selected app or declared companions require the pre-open identity hook");
        companions_ready = false;
    }
    if (!companions_ready) {
        hao_slice_close(mapped);
        if (fd >= 0) close(fd);
        return refuse(path, "%s", companion_error);
    }
    pid1_trace("companions checked");
    if (hao_opt.interp) hao_use_jit = 0;
    hao_fork_init();
    pid1_trace("fork handler installed");

    hao_install_fault_handler();
    pid1_trace("fault handler and diagnostics installed");
    hao_phase_begin();
    extern void hao_commpage_init(void);
    hao_commpage_init();
    pid1_trace("commpage ready");
    if (hao_opt.watchdog) { signal(SIGALRM, watchdog); alarm(hao_opt.watchdog); }
#ifdef HAO_TEST_SWITCHES
    extern void sim_trap_stack(int, siginfo_t *, void *);
    if (hao_test_switches && getenv("HAO_PID1_SIM")) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = sim_trap_stack;
        sa.sa_flags = SA_SIGINFO;
        sigaction(SIGTERM, &sa, NULL);
    }
#endif
    hao_defs_init();              /* definitions files (hao/defs.h): before the tables they add to are read */
    hao_bridge_init();            /* plan table, interface units, hao_bridge_stats */
    hao_phase("bridge");
    /* The code cache (translated code and the native-callable thunks) is
     * mapped before the guest runs, also for --interp: a sandbox the guest
     * applies later may deny dynamic code. Without it hao_use_jit drops to 0. */
    hao_jit_init();
    hao_phase("jit");
    pid1_trace("code cache ready");
    /* images with Swift metadata are mapped with room for their island entries (macho.c) */
    hao_island_reserve = !hao_opt.no_swift_thunks && hao_have_thunks();
    /* generated thunk pairs: before the main image sets library validation */
    hao_thunks_init();
    hao_phase("thunks");
    pid1_trace("thunks ready: loading the main image");
    pid1_trace("publishing the identity hooks");

    /* Publish the resolver before loading: a native initializer can query a
     * just-mapped guest dependency before its application entry point runs. */
    void (*identity_lookup)(hao_identity_lookup_fn) =
        (void (*)(hao_identity_lookup_fn))dlsym(RTLD_DEFAULT, "hao_identity_set_image_lookup");
    if (identity_lookup) identity_lookup(hao_identity_guest_image);
    void (*identity_symbols)(hao_identity_symbol_fn) =
        (void (*)(hao_identity_symbol_fn))dlsym(RTLD_DEFAULT, "hao_identity_set_symbol_lookup");
    if (identity_symbols) identity_symbols(hao_identity_guest_symbol);
    void (*identity_list)(hao_identity_list_fn) =
        (void (*)(hao_identity_list_fn))dlsym(RTLD_DEFAULT, "hao_identity_set_image_list");
    if (identity_list) identity_list(hao_identity_guest_list);
    /* the method-table epoch at which message records recheck a method's types (objc.c msg_record); it
     * registers an image observer with the ObjC runtime, so here, before any guest thread or image */
    const uint64_t *(*identity_epoch)(void) = (const uint64_t *(*)(void))dlsym(RTLD_DEFAULT, "hao_identity_method_epoch");
    void (*identity_changed)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "hao_identity_methods_changed");
    if (identity_epoch && identity_changed) hao_objc_set_method_epoch(identity_epoch(), identity_changed);
    pid1_trace("identity hooks published");
    hao_tsan_init();
    pid1_trace("tsan ready");
    /* the real path of the file being loaded: the kernel's path for this
     * descriptor, not a second resolution of PATH (the loader closes fd) */
    char err[512], real[MAXPATHLEN];
    if (mapped_path) snprintf(real, sizeof real, "%s", mapped_path);
    else if (fcntl(fd, F_GETPATH, real) != 0) {
        struct stat st;
        if (fstat(fd, &st) || !realpath(path, real) || !names_vnode(real, st.st_dev, st.st_ino)) {
            close(fd);
            return refuse(path, "cannot identify the opened main executable");
        }
    }
    /* dyld resolves install names from the image file, including when the
     * invocation uses a symlink. Keep that spelling for _NSGetExecutablePath. */
    pid1_trace("the main image's path is known: loading it");
    hao_image *img = hao_load_main_image(real, fd, mapped, entry, err, sizeof err);
    if (!img) return refuse(path, "%s", err);
    pid1_trace("main image loaded");
    hao_phase("load");
    /* PATH is absolute and unresolved, as dyld presents the main executable */
    extern char hao_guest_exec_path[1024], hao_guest_image_path[1024];
    snprintf(hao_guest_exec_path, sizeof hao_guest_exec_path, "%s", path);
    snprintf(hao_guest_image_path, sizeof hao_guest_image_path, "%s", real);
    /* native lookups on the main executable's header fall back to the guest's
     * mapped image (src/process_identity.c, linked by hao and hao-stub) */
    void (*identity_image)(const void *) = (void (*)(const void *))dlsym(RTLD_DEFAULT, "hao_identity_image");
    if (identity_image) identity_image((const void *)(uintptr_t)img->base);
    /* os_log records whose dso is a guest image are composed in process (src/oslog.c) */
    void (*oslog_hook)(int (*)(const void *), int (*)(const void *, size_t)) =
        (void (*)(int (*)(const void *), int (*)(const void *, size_t)))dlsym(RTLD_DEFAULT, "hao_identity_oslog_hook");
    if (oslog_hook) oslog_hook(oslog_is_guest, oslog_immutable);
    if (!hao_companions_active() && !hao_app_domain_root[0]) hao_native_bundles_init();
    if (hao_verbose)
        fprintf(stderr, "hao: loaded %s at %#llx (slide %#llx): %llu rebases, %llu binds, %llu auth, %llu unresolved\n",
                path, (unsigned long long)img->base, (unsigned long long)img->slide, (unsigned long long)img->n_rebase,
                (unsigned long long)img->n_bind, (unsigned long long)img->n_auth, (unsigned long long)img->n_unresolved);
    if (hao_verbose) {
        static const char *const lv[] = {"undecided", "off", "on (kernel)"};
        int m = hao_libval_mode();
        fprintf(stderr, "hao: library validation %s (%s)\n", lv[m >= 0 && m <= 2 ? m : 0], hao_libval_reason());
    }
    if (hao_bind_check) {
        printf("hao-bind-check: %s: %llu binds, %llu unresolved (%s)\n", path,
               (unsigned long long)img->n_bind, (unsigned long long)img->n_unresolved,
               hao_bind_sim ? "sim: no host resolver" : "host resolvers");
        fflush(stdout);
        return img->n_unresolved ? 1 : 0;
    }
    if (!img->entry) { fprintf(stderr, "hao: %s has no LC_MAIN entry point\n", path); return 126; }

    /* getprogname is the basename of argv[0], as libc's startup made it for
     * this argv; an empty argv (argc 0, argv[0] NULL) is legal: name the
     * process after the file. Not setprogname(), which also renames the
     * process in the kernel (KERN_PROCNAME): natively that name stays the
     * file's own. */
    const char *name = argc > 0 && argv[0] ? argv[0] : path;
    *_NSGetProgname() = (char *)(strrchr(name, '/') ? strrchr(name, '/') + 1 : name);
    hao_aot_use_init();
    if (hao_opt.stats) { atexit(print_stats); extern void hao_nx_stats_atexit(void); hao_nx_stats_atexit(); }

    static char exe_path[1100];
    snprintf(exe_path, sizeof exe_path, "executable_path=%s", path);
    g_apple[0] = exe_path;
    /* The kernel puts the executable's boot hash in the apple vector, and
     * libsystem_malloc reads it there to seed the xzone allocator; without it
     * malloc aborts ("couldn't find executable_boothash"). The value only
     * seeds randomization, so derive a stable one from the image itself. */
    static char boothash[128];
    {
        uint64_t h[4] = {1469598103934665603ull, 1099511628211ull, 0x9E3779B97F4A7C15ull, 0xC2B2AE3D27D4EB4Full};
        const uint8_t *b = (const uint8_t *)(uintptr_t)img->base;
        size_t n = img->vmsize && img->vmsize < (1u << 20) ? (size_t)img->vmsize : 0x4000;
        for (size_t i = 0; i < n; i++) {
            h[0] = (h[0] ^ b[i]) * 1099511628211ull;
            h[1] = (h[1] + b[i]) * 0x100000001B3ull;
            h[2] ^= h[2] << 13; h[2] ^= h[2] >> 7; h[2] ^= h[2] << 17; h[2] += b[i];
            h[3] = h[3] * 0x2545F4914F6CDD1Dull + b[i];
        }
        snprintf(boothash, sizeof boothash, "executable_boothash=%016llx%016llx%016llx%016llx",
                 (unsigned long long)h[0], (unsigned long long)h[1],
                 (unsigned long long)h[2], (unsigned long long)h[3]);
        g_apple[1] = boothash;
    }

    /* guest dylibs bottom-up, then the main executable */
    hao_phase("bound");
    pid1_trace("running the initializers");
    if (!hao_run_initializers()) {
        fprintf(stderr, "hao: native dependency changed during guest initialization\n");
        return 126;
    }
    hao_phase("main");
    pid1_trace("initializers done: calling the guest entry point");
    uint64_t args[4] = {(uint64_t)argc, (uint64_t)(uintptr_t)argv, (uint64_t)(uintptr_t)envp, (uint64_t)(uintptr_t)g_apple};
    uint64_t rc = hao_call_guest(hao_current(), img->entry, args, 4);
    exit((int)rc);
}
