#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "image.h"
#include "imports.h"
#include "layout.h"
#include "log.h"
#include "macho.h"
#include "platform.h"
#include "runinit.h"
#include "shims.h"
#include "veh.h"

static int failures;

static int check(int ok, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static int check(int ok, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fastfive_log("[%s] %s\n", ok ? " ok " : "FAIL", buf);
    if (!ok)
        failures++;
    return ok;
}

static uint8_t *read_file(const char *path, uint32_t *size)
{
    FILE *f = fastfive_fopen(path, "rb");
    if (!f)
        return NULL;
    uint8_t *buf = NULL;
    long sz = 0;
    if (!fseek(f, 0, SEEK_END) && (sz = ftell(f)) > 0 && sz < 0x10000000 && !fseek(f, 0, SEEK_SET) &&
        (buf = malloc((size_t)sz)) && fread(buf, 1, (size_t)sz, f) == (size_t)sz) {
        *size = (uint32_t)sz;
    } else {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    return buf;
}

static int is_app(const char *p)
{
    char exe[FASTFIVE_PATH_MAX + 64];
    snprintf(exe, sizeof exe, "%s" FASTFIVE_SEP "Contents" FASTFIVE_SEP "MacOS" FASTFIVE_SEP FASTFIVE_GAME_NAME, p);
    return fastfive_is_file(exe);
}

static int find_app(int argc, char **argv, const char *exe_dir, char *app, size_t n)
{
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--app")) {
            if (!fastfive_full_path(argv[i + 1], app, n))
                snprintf(app, n, "%s", argv[i + 1]);
            return is_app(app);
        }
    static const char *const rel[] = {
        FASTFIVE_GAME_NAME ".app",
        ".." FASTFIVE_SEP FASTFIVE_GAME_NAME ".app",
        ".." FASTFIVE_SEP ".." FASTFIVE_SEP FASTFIVE_GAME_NAME ".app",
        ".." FASTFIVE_SEP ".." FASTFIVE_SEP ".." FASTFIVE_SEP FASTFIVE_GAME_NAME ".app",
        ".." FASTFIVE_SEP ".." FASTFIVE_SEP ".." FASTFIVE_SEP ".." FASTFIVE_SEP FASTFIVE_GAME_NAME ".app",
    };
    for (size_t i = 0; i < sizeof rel / sizeof *rel; i++) {
        char tmp[FASTFIVE_PATH_MAX + 128];
        snprintf(tmp, sizeof tmp, "%s" FASTFIVE_SEP "%s", exe_dir, rel[i]);
        if (fastfive_full_path(tmp, app, n) && is_app(app))
            return 1;
    }
    return 0;
}

static void tell_user(const char *msg)
{
    if (!FASTFIVE_DEV)
        fastfive_alert(msg, 0);
}

typedef struct {
    const macho *m;
    const fastfive_pt *t;
    uint32_t total, ok, external, strong, bad;
} weak_ctx;

static int weak_cb(void *ctx, uint32_t slot, const char *name, int ordinal, int32_t addend, int flags)
{
    weak_ctx *w = ctx;
    (void)ordinal;
    if (flags & BINDF_STRONG_DEF) {
        w->strong++;
        return 0;
    }
    w->total++;
    uint32_t def = macho_lookup(w->m, name);
    if (!def) {
        w->external++;
        return 0;
    }
    uint32_t want = def + (uint32_t)addend, have = *(const uint32_t *)(uintptr_t)image_code_addr(w->t, slot);
    if (have == want || have == image_code_addr(w->t, want))
        w->ok++;
    else if (w->bad++ < 5)
        fastfive_log("       weak slot 0x%06x %s: holds 0x%08x, definition is 0x%08x\n", slot, name, have, want);
    return 0;
}

#define OP_CALL_REL32 0xE8
#define MOV_ESP_EAX_CALL "\x89\x04\x24\xE8"
static uint32_t find_main(const macho *m)
{
    static const uint8_t push0_movebp_andesp16[] = {0x6A, 0x00, 0x89, 0xE5, 0x83, 0xE4, 0xF0};
    const uint8_t *e = macho_bytes(m, m->entry, 64);
    if (!e || memcmp(e, push0_movebp_andesp16, sizeof push0_movebp_andesp16))
        return 0;
    for (int i = 0; i + 13 <= 64; i++)
        if (e[i] == OP_CALL_REL32 && !memcmp(e + i + 5, MOV_ESP_EAX_CALL, 4))
            return m->entry + i + 5 + *(const int32_t *)(e + i + 1);
    return 0;
}

static const char *stub_import(const import_table *it, uint32_t stub)
{
    if (stub < FASTFIVE_RESERVE_START || stub + 6 > FASTFIVE_MACHO_END)
        return "?";
    const uint8_t *p = (const uint8_t *)(uintptr_t)stub;
    if (p[0] != 0xFF || p[1] != 0x25)
        return "?";
    uint32_t slot = *(const uint32_t *)(p + 2);
    if (slot < FASTFIVE_RESERVE_START || slot + 4 > FASTFIVE_MACHO_END)
        return "?";
    uint32_t v = *(const uint32_t *)(uintptr_t)slot;
    for (int i = 0; i < it->n; i++)
        if (it->imp[i].how != IMP_WEAK_NULL && it->imp[i].target == v)
            return it->imp[i].name;
    return "?";
}

static int protect(uint32_t lo, uint32_t hi, int prot, const char *what)
{
    lo &= ~0xFFFu;
    hi = (hi + 0xFFF) & ~0xFFFu;
    if (hi <= lo)
        return 1;
    return check(fastfive_protect(lo, hi - lo, prot), "protect %-34s 0x%06x..0x%06x", what, lo, hi);
}

static int apply_protections(const macho *m, const fastfive_pt *t)
{
    int ok = protect(FASTFIVE_LOWCOPY_BASE, FASTFIVE_LOWCOPY_BASE + (t->low_end - t->low_start),
                     FASTFIVE_PROT_RX, "low copy (code) r-x");
    for (int i = 0; i < m->nsegs; i++) {
        const macho_seg *s = &m->segs[i];
        if (!strcmp(s->name, "__PAGEZERO"))
            continue;
        uint32_t lo = s->vmaddr < FASTFIVE_RESERVE_START ? FASTFIVE_RESERVE_START : s->vmaddr;
        int prot = s->initprot == 5 ? FASTFIVE_PROT_RX : s->initprot == 3 ? FASTFIVE_PROT_RW :
                   s->initprot == 1 ? FASTFIVE_PROT_R : FASTFIVE_PROT_NONE;
        char what[64];
        snprintf(what, sizeof what, "%s (initprot %u)", s->name, s->initprot);
        ok &= protect(lo, s->vmaddr + s->vmsize, prot, what);
    }
    return ok;
}

int fastfive_main(int argc, char **argv)
{
    char exe_dir[FASTFIVE_PATH_MAX], path[FASTFIVE_PATH_MAX + 64], app[FASTFIVE_PATH_MAX];
    char err[256] = "";
    fastfive_exe_dir(exe_dir, sizeof exe_dir);
    log_hide_path(exe_dir, "%EXE%");
    snprintf(path, sizeof path, "%s" FASTFIVE_SEP "cache", exe_dir);
    fastfive_mkdir(path);
    snprintf(path, sizeof path, "%s" FASTFIVE_SEP "cache" FASTFIVE_SEP FASTFIVE_GAME_NAME ".log", exe_dir);
    fastfive_config_load(exe_dir);
    fastfive_platform_early();
    const char *lg = fastfive_getenv("FASTFIVE_LOG");
    int log_on = !(lg && *lg == '0');
    if (!log_on) {
        log_discard();
        fastfive_remove(path);
    } else
        log_open(path);
    snprintf(path, sizeof path, "%s" FASTFIVE_SEP "cache" FASTFIVE_SEP FASTFIVE_GAME_NAME ".dmp", exe_dir);
    fastfive_remove(path);
    if (log_on)
        fastfive_dump_arm(path);
    fastfive_shims_init();
    fastfive_log(FASTFIVE_GAME_NAME " " FASTFIVE_PLATFORM_NAME " host -- stage 1: load and verify\n\n");
    fastfive_platform_log_start();
    fastfive_game_start(argc, argv, exe_dir);

    fastfive_platform_address_space(check);
    if (failures) {
        fastfive_log("\nthe address-space layout is wrong; nothing else can be trusted\n");
        return 1;
    }

    if (!check(find_app(argc, argv, exe_dir, app, sizeof app), "found " FASTFIVE_GAME_NAME ".app")) {
        fastfive_log("       put " FASTFIVE_GAME_NAME ".app next to the exe, or pass --app <path>\n");
        tell_user("The game was not found.\n\nPut your own copy of the Mac game's " FASTFIVE_GAME_NAME ".app folder next to "
                  FASTFIVE_GAME_NAME FASTFIVE_EXE_SUFFIX ", so that "
                  FASTFIVE_GAME_NAME ".app" FASTFIVE_SEP "Contents" FASTFIVE_SEP "MacOS" FASTFIVE_SEP FASTFIVE_GAME_NAME " is there, then start "
                  FASTFIVE_GAME_NAME FASTFIVE_EXE_SUFFIX " again.");
        return 1;
    }
    log_hide_path(app, "%APP%");
    fastfive_log("       %s\n", app);
    fastfive_fnd_set_bundle_path(app);
    uint32_t msize = 0, psize = 0;
    snprintf(path, sizeof path, "%s" FASTFIVE_SEP "Contents" FASTFIVE_SEP "MacOS" FASTFIVE_SEP FASTFIVE_GAME_NAME, app);
    uint8_t *mdata = read_file(path, &msize);
    if (!check(mdata != NULL, "read Contents" FASTFIVE_SEP "MacOS" FASTFIVE_SEP FASTFIVE_GAME_NAME " (%u bytes)", msize))
        return 1;
    macho m;
    if (!check(macho_parse(&m, mdata, msize, err, sizeof err) == 0, "Mach-O header and load commands %s", err))
        return 1;
    fastfive_log("       i386 executable, entry 0x%06x, %d segments, %d sections, %u symbols, %d dylibs\n",
            m.entry, m.nsegs, m.nsects, m.nsyms, m.ndylibs);
    for (int i = 0; i < m.nsegs; i++)
        fastfive_log("       %-12s 0x%08x..0x%08x  file 0x%07x+0x%07x  prot %u\n", m.segs[i].name, m.segs[i].vmaddr,
                m.segs[i].vmaddr + m.segs[i].vmsize, m.segs[i].fileoff, m.segs[i].filesize, m.segs[i].initprot);
    snprintf(path, sizeof path, "%s" FASTFIVE_SEP "fastfive_patch.bin", exe_dir);
    uint8_t *pdata = read_file(path, &psize);
    if (!check(pdata != NULL, "read fastfive_patch.bin next to the exe (%u bytes)", psize)) {
        tell_user("fastfive_patch.bin is missing: keep it in the same folder as " FASTFIVE_GAME_NAME FASTFIVE_EXE_SUFFIX ".");
        return 1;
    }
    fastfive_pt t;
    if (!check(fastfive_pt_parse(&t, pdata, psize, &m, err, sizeof err) == 0, "patch table matches this binary %s", err))
        return 1;
    fastfive_log("       low range 0x%06x..0x%06x runs from 0x%06x, %u patches\n",
            t.low_start, t.low_end, FASTFIVE_LOWCOPY_BASE, t.npatch);

    const macho_sect *text = macho_sect_named(&m, "__TEXT", "__text");
    check(veh_install(text->addr, t.low_end) == 0, "exception handler installed");
    check(veh_selftest() == 0, "exception handler redirects a faulting jump (host-only self-test)");

    image_stats st;
    if (!check(image_copy(&m, &t, &st, err, sizeof err) == 0, "segments copied %s", err))
        return 1;
    fastfive_log("       %u bytes at their own addresses, %u bytes into the low copy\n", st.mapped_bytes, st.copied_low_bytes);
    uint32_t diff = image_compare(&m, &t);
    check(diff == 0, "mapped image is byte-identical to the file (%u bytes differ)", diff);
    if (!check(image_patch(&m, &t, &st, err, sizeof err) == 0, "low-range patches verified and applied %s", err))
        return 1;
    fastfive_log("       REL32_OUT %u, PIC_POP %u, REL32_IN %u, PTR_IN %u\n", st.applied[FASTFIVE_PT_REL32_OUT],
            st.applied[FASTFIVE_PT_PIC_POP], st.applied[FASTFIVE_PT_REL32_IN], st.applied[FASTFIVE_PT_PTR_IN]);

    weak_ctx w = {&m, &t, 0, 0, 0, 0, 0};
    int wr = macho_binds(&m, BIND_WEAK, weak_cb, &w, err, sizeof err);
    check(wr == 0 && w.bad == 0 && w.ok + w.external == w.total,
          "weak binds already point at the game's own definitions (%u ok, %u bad, %u external, %u strong defs) %s",
          w.ok, w.bad, w.external, w.strong, err);

    import_table it;
    if (!check(imports_collect(&m, &it, err, sizeof err) == 0, "bind streams decoded %s", err))
        return 1;
    fastfive_log("       %d imported symbols, %u bind slots\n", it.n, it.nslots);
    if (!check(imports_bind(&m, &it, err, sizeof err) == 0, "every bind slot written %s", err))
        return 1;
    fastfive_log("       implemented %u, missing code %u (thunk reports the name), missing data %u (no-access stand-in), weak->NULL %u\n",
            it.count[IMP_HOST], it.count[IMP_MISSING_CODE], it.count[IMP_MISSING_DATA], it.count[IMP_WEAK_NULL]);
    fastfive_log("       by library:\n");
    for (int lib = 1; lib <= m.ndylibs; lib++) {
        int n = 0, impl = 0, data = 0;
        for (int i = 0; i < it.n; i++)
            if (it.imp[i].ordinal == lib) {
                n++;
                impl += it.imp[i].how == IMP_HOST;
                data += it.imp[i].is_data;
            }
        if (n)
            fastfive_log("         %-28s %4d (%d data, %d implemented)\n", imports_lib_name(&m, lib), n, data, impl);
    }
    fastfive_logfile("\nimport list (status, slots lazy/nl/data, library, name):\n");
    static const char *const how[] = {"host", "MISSING", "MISSING-DATA", "weak-null"};
    for (int i = 0; i < it.n; i++) {
        const import *im = &it.imp[i];
        fastfive_logfile("  %-12s %3d/%3d/%4d  %-24s %s\n", how[im->how], im->lazy_slots, im->nl_slots,
                    im->data_slots, imports_lib_name(&m, im->ordinal), im->name);
    }
    fastfive_logfile("\n");

    uint32_t main_addr = find_main(&m), exit_stub = 0;
    check(m.entry - text->addr < text->size, "entry point 0x%06x is in __text (runs at 0x%06x)",
          m.entry, image_code_addr(&t, m.entry));
    if (main_addr) {
        const uint8_t *e = macho_bytes(&m, m.entry, 64);
        for (int i = 0; i + 13 <= 64; i++)
            if (e[i] == OP_CALL_REL32 && !memcmp(e + i + 5, MOV_ESP_EAX_CALL, 4)) {
                exit_stub = m.entry + i + 13 + *(const int32_t *)(e + i + 9);
                break;
            }
    }
    const char *exit_name = stub_import(&it, exit_stub);
    check(main_addr - text->addr < text->size && !strcmp(exit_name, "_exit"),
          "main found through crt1 start: 0x%06x (runs at 0x%06x), then stub 0x%06x -> %s",
          main_addr, image_code_addr(&t, main_addr), exit_stub, exit_name);
    const macho_sect *init = macho_sect_named(&m, "__DATA", "__mod_init_func");
    uint32_t ninit = init ? init->size / 4 : 0, bad_init = 0;
    for (uint32_t i = 0; i < ninit; i++) {
        uint32_t f = ((const uint32_t *)(uintptr_t)init->addr)[i];
        uint32_t orig = f - FASTFIVE_LOWCOPY_BASE < FASTFIVE_LOWCOPY_CAP ? f - FASTFIVE_LOW_DELTA : f;
        bad_init += !(orig - text->addr < text->size) || image_code_addr(&t, orig) != f;
    }
    check(bad_init == 0, "%u static initializers all point at runnable game code", ninit);

    apply_protections(&m, &t);

    fastfive_log("\n");
    if (failures) {
        fastfive_log("STAGE 1 FAILED: %d check(s) failed (see above)\n", failures);
        tell_user(FASTFIVE_GAME_NAME " could not load the game: its files do not match what this port expects "
                  "(see cache" FASTFIVE_SEP FASTFIVE_GAME_NAME ".log; LOG=1 in savegame" FASTFIVE_SEP FASTFIVE_GAME_NAME ".ini writes it).");
    } else {
        fastfive_log("STAGE 1 PASSED: the game image is loaded at its own addresses, %u patches applied,\n"
                "%u bind slots written (%u of %d imports implemented so far).\n",
                t.npatch, it.nslots, it.count[IMP_HOST], it.n);
    }

    int want_init = 0, want_main = 0, verify_only = 0;
    uint32_t init_limit = 0;
    for (int i = 1; FASTFIVE_DEV && i < argc; i++) {
        if (!strcmp(argv[i], "--run-init")) {
            want_init = 1;
            if (i + 1 < argc) {
                char *end = NULL;
                unsigned long v = strtoul(argv[i + 1], &end, 10);
                if (end && *end == 0)
                    init_limit = (uint32_t)v;
            }
        } else if (!strcmp(argv[i], "--run-main")) {
            want_main = 1;
        } else if (!strcmp(argv[i], "--verify-only") || !strcmp(argv[i], "--no-run")) {
            verify_only = 1;
        }
    }
    if (!want_init && !want_main && !verify_only)
        want_main = 1;
    if (!failures && (want_init || want_main)) {
        char err2[256] = "";
        fastfive_gpu_probe_start();
        fastfive_video_start();
        fastfive_game_before_run();
        fastfive_snd_init();
        fastfive_joy_start();
        uint32_t lim = want_main ? 0 : init_limit;
        if (run_initializers(&m, &t, lim, err2, sizeof err2) != 0) {
            fastfive_log("stage 2d: run_initializers failed: %s\n", err2);
            fastfive_fatal(1, "The game could not start: %s.", err2);
        } else if (want_main && run_main(&m, &t, main_addr, err2, sizeof err2) != 0) {
            fastfive_log("stage 3: run_main failed: %s\n", err2);
            fastfive_fatal(1, "The game could not start: %s.", err2);
        }
    }

    fastfive_log("log: cache" FASTFIVE_SEP FASTFIVE_GAME_NAME ".log\n");
    log_close();
    return failures ? 1 : 0;
}
