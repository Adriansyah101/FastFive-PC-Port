#include <stdint.h>
#include <string.h>

#include "imports.h"
#include "layout.h"
#include "log.h"
#include "platform.h"
#include "veh.h"

#define SELFTEST_ADDR 0x800

static uint32_t low_start, low_end;
static volatile uint32_t redirects, selftest_hits;
static volatile uint32_t cur_init = 0xFFFFFFFFu, cur_init_addr;
static volatile int in_main;
static volatile uint32_t main_entry;

void veh_note_init(uint32_t index, uint32_t addr)
{
    cur_init = index;
    cur_init_addr = addr;
}

void veh_clear_init(void)
{
    cur_init = 0xFFFFFFFFu;
}

void veh_note_main(uint32_t addr)
{
    in_main = 1;
    main_entry = addr;
}

void fault_set_low_range(uint32_t lo, uint32_t hi)
{
    low_start = lo;
    low_end = hi;
}

static int __cdecl selftest_target(void)
{
    return 0x5A17;
}

const char *fault_where(uint32_t a)
{
    if (a - low_start < low_end - low_start)
        return "game low range (should have been redirected)";
    if (a - FASTFIVE_LOWCOPY_BASE < FASTFIVE_LOWCOPY_CAP)
        return "game code (low copy)";
    if (a >= FASTFIVE_RESERVE_START && a < FASTFIVE_MACHO_END)
        return "game image";
    if (a - FASTFIVE_THUNK_BASE < FASTFIVE_THUNK_SIZE)
        return "import thunk";
    if (a - FASTFIVE_DATAGUARD_BASE < FASTFIVE_DATAGUARD_SIZE)
        return "missing data import";
    return "host or system";
}

const char *fault_access_name(int access)
{
    return access == FASTFIVE_ACCESS_EXEC ? "execute" : access == FASTFIVE_ACCESS_WRITE ? "write" : "read";
}

int fault_redirect(uint32_t eip, uint32_t *to)
{
    if (eip - SELFTEST_ADDR < 16) {
        *to = (uint32_t)(uintptr_t)selftest_target;
        __sync_add_and_fetch(&selftest_hits, 1);
        return 1;
    }
    if (low_end && eip - low_start < low_end - low_start) {
        *to = eip + FASTFIVE_LOW_DELTA;
        __sync_add_and_fetch(&redirects, 1);
        return 1;
    }
    return 0;
}

void fault_report(const fastfive_regs *r, int access, uint32_t addr)
{
    uint32_t eip = r->eip;
    fastfive_log("\n[fault] access violation (%s 0x%08x) at eip 0x%08x in %s\n", fault_access_name(access), addr, eip,
            fault_where(eip));
    fastfive_log("        eax=%08x ecx=%08x edx=%08x ebx=%08x\n", r->eax, r->ecx, r->edx, r->ebx);
    fastfive_log("        esi=%08x edi=%08x ebp=%08x esp=%08x\n", r->esi, r->edi, r->ebp, r->esp);
    {
        char modname[FASTFIVE_PATH_MAX] = {0};
        uint32_t base;
        if (fastfive_module_of(eip, modname, sizeof modname, &base))
            fastfive_log("        eip module: %s (base 0x%08x)\n", modname, base);
    }
    {
        const uint32_t *sp = (const uint32_t *)(uintptr_t)r->esp;
        if (fastfive_readable(sp, 64 * sizeof(uint32_t)))
            for (int k = 0; k < 64; k++)
                if (sp[k] >= 0x1000 && sp[k] < FASTFIVE_TEXT_END)
                    fastfive_log("        [esp+%02x] -> game 0x%08x\n", k * 4, sp[k]);
    }
    {
        const uint32_t *fp = (const uint32_t *)(uintptr_t)r->ebp;
        for (int depth = 0; depth < 24 && fp && fastfive_readable(fp, 8); depth++) {
            uint32_t ret = fp[1], prev = fp[0];
            if (ret >= 0x1000)
                fastfive_log("        #%-2d ret 0x%08x (%s)\n", depth, ret, fault_where(ret));
            if (prev <= (uint32_t)(uintptr_t)fp)
                break;
            fp = (const uint32_t *)(uintptr_t)prev;
        }
    }
#if FASTFIVE_DEV
    {
        const unsigned char *sp = (const unsigned char *)(uintptr_t)r->esp;
        int shown = 0;
        for (int k = 0; k < 4096 && shown < 32; k++) {
            const uint32_t *w = (const uint32_t *)(sp + k * 4);
            if (((uintptr_t)w & 0xfff) == 0 || k == 0)
                if (!fastfive_readable(w, 4096 - ((uintptr_t)w & 0xfff)))
                    break;
            uint32_t ra = *w;
            if (ra < 0x1000 || !fastfive_readable((const void *)(uintptr_t)(ra - 6), 6))
                continue;
            const unsigned char *c = (const unsigned char *)(uintptr_t)ra;
            int call = c[-5] == 0xe8 || (c[-6] == 0xff && (c[-5] & 0x38) == 0x10) ||
                       (c[-2] == 0xff && (c[-1] & 0x38) == 0x10) || (c[-3] == 0xff && (c[-2] & 0x38) == 0x10);
            if (!call)
                continue;
            char mod[FASTFIVE_PATH_MAX] = {0};
            uint32_t base;
            if (ra < FASTFIVE_TEXT_END)
                fastfive_log("        [esp+%03x] ret game 0x%06x\n", k * 4, ra);
            else if (fastfive_module_of(ra, mod, sizeof mod, &base)) {
                const char *b = strrchr(mod, FASTFIVE_SEP[0]);
                fastfive_log("        [esp+%03x] ret %s+0x%x\n", k * 4, b ? b + 1 : mod, (unsigned)(ra - base));
            } else
                fastfive_log("        [esp+%03x] ret 0x%08x (no module)\n", k * 4, ra);
            shown++;
        }
    }
#endif
}

int fault_stop_note(void)
{
    if (cur_init == 0xFFFFFFFFu && !in_main)
        return 0;
    if (in_main)
        fastfive_log("        while running main (entry 0x%08x)\n", main_entry);
    else
        fastfive_log("        while running static initializer [%u] @ 0x%08x\n", cur_init, cur_init_addr);
    return 1;
}

int veh_selftest(void)
{
    int (*fn)(void) = (int (*)(void))(uintptr_t)SELFTEST_ADDR;
    uint32_t before = selftest_hits;
    int r = fn();
    return r == 0x5A17 && selftest_hits == before + 1 ? 0 : -1;
}

uint32_t veh_redirect_count(void)
{
    return redirects;
}
