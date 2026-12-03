#include <stdio.h>
#include <string.h>

#include "image.h"
#include "layout.h"

#define FAIL(...) do { snprintf(err, errsz, __VA_ARGS__); return -1; } while (0)

uint32_t crc32_bytes(const void *p, size_t n)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    const uint8_t *b = p;
    uint32_t c = 0xFFFFFFFFu;
    while (n--)
        c = table[(c ^ *b++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

#define PT_MAGIC "FASTFIVE"
#define PT_MAGIC_LEN (sizeof PT_MAGIC - 1)
#define PT_HEADER (PT_MAGIC_LEN + 24)

static uint32_t rd32(const void *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static void wr32(void *p, uint32_t v)
{
    memcpy(p, &v, 4);
}

int fastfive_pt_parse(fastfive_pt *t, const uint8_t *data, uint32_t size, const macho *m, char *err, size_t errsz)
{
    if (size < PT_HEADER || memcmp(data, PT_MAGIC, PT_MAGIC_LEN))
        FAIL("not a " PT_MAGIC " patch table");
    if (rd32(data + PT_MAGIC_LEN) != 1)
        FAIL("patch table version %u, host understands 1", rd32(data + PT_MAGIC_LEN));
    t->macho_size = rd32(data + PT_MAGIC_LEN + 4);
    t->text_crc32 = rd32(data + PT_MAGIC_LEN + 8);
    t->low_start = rd32(data + PT_MAGIC_LEN + 12);
    t->low_end = rd32(data + PT_MAGIC_LEN + 16);
    t->npatch = rd32(data + PT_MAGIC_LEN + 20);
    t->patch = (const fastfive_pt_patch *)(data + PT_HEADER);
    if (t->npatch > (size - PT_HEADER) / sizeof(fastfive_pt_patch) || PT_HEADER + t->npatch * sizeof(fastfive_pt_patch) != size)
        FAIL("patch table size does not match its count");
    if (t->macho_size != m->size)
        FAIL("patch table is for a %u-byte binary, this one is %u bytes", t->macho_size, m->size);
    const macho_seg *text = macho_seg_named(m, "__TEXT");
    if (!text)
        FAIL("no __TEXT segment");
    uint32_t crc = crc32_bytes(m->data + text->fileoff, text->filesize);
    if (crc != t->text_crc32)
        FAIL("patch table is for a different binary (__TEXT crc %08x, table %08x)", crc, t->text_crc32);
    if (t->low_start != FASTFIVE_LOW_START || t->low_end < FASTFIVE_RESERVE_START ||
        t->low_end - FASTFIVE_LOW_START > FASTFIVE_LOWCOPY_CAP)
        FAIL("low range 0x%x..0x%x does not fit the host layout", t->low_start, t->low_end);
    for (uint32_t i = 0; i < t->npatch; i++) {
        if (i && t->patch[i].addr <= t->patch[i - 1].addr)
            FAIL("patch table not sorted at entry %u", i);
        if (t->patch[i].kind < FASTFIVE_PT_REL32_OUT || t->patch[i].kind > FASTFIVE_PT_PTR_IN)
            FAIL("unknown patch kind %u at 0x%x", t->patch[i].kind, t->patch[i].addr);
    }
    return 0;
}

uint32_t image_code_addr(const fastfive_pt *t, uint32_t addr)
{
    return addr - t->low_start < t->low_end - t->low_start ? addr + FASTFIVE_LOW_DELTA : addr;
}

static int in_low(const fastfive_pt *t, uint32_t a)
{
    return a - t->low_start < t->low_end - t->low_start;
}

static int is_code(const macho *m, uint32_t a)
{
    const macho_sect *s = macho_sect_at(m, a);
    return s && (s->flags & 0x80000400u);
}

static const char *check_patch(const macho *m, const fastfive_pt *t, const fastfive_pt_patch *p)
{
    const macho_sect *text = macho_sect_named(m, "__TEXT", "__text");
    uint8_t *copy = (uint8_t *)(uintptr_t)(p->addr + FASTFIVE_LOW_DELTA);
    uint8_t *orig = (uint8_t *)(uintptr_t)p->addr;
    switch (p->kind) {
    case FASTFIVE_PT_REL32_OUT: {
        if (!in_low(t, p->addr) || !in_low(t, p->addr + 3))
            return "REL32_OUT field outside the low range";
        uint8_t op1 = copy[-1], op2 = copy[-2];
        if (op1 != 0xE8 && op1 != 0xE9 && !(op2 == 0x0F && (op1 & 0xF0) == 0x80))
            return "REL32_OUT field not after a call/jmp/jcc opcode";
        uint32_t tgt = p->addr + 4 + rd32(copy);
        if (in_low(t, tgt))
            return "REL32_OUT branch does not leave the low range";
        if (!is_code(m, tgt))
            return "REL32_OUT target is not code";
        return NULL;
    }
    case FASTFIVE_PT_PIC_POP:
        if (!in_low(t, p->addr) || !in_low(t, p->addr + 5))
            return "PIC_POP outside the low range";
        if (p->reg > 7 || p->reg == 4)
            return "PIC_POP bad register";
        if (copy[0] != 0xE8 || rd32(copy + 1) != 0 || copy[5] != 0x58 + p->reg)
            return "PIC_POP bytes are not call $+5; pop r";
        return NULL;
    case FASTFIVE_PT_REL32_IN: {
        if (in_low(t, p->addr) || p->addr < FASTFIVE_RESERVE_START)
            return "REL32_IN field inside the low range";
        if (orig[-1] != 0xE8 && orig[-1] != 0xE9)
            return "REL32_IN field not after a call/jmp opcode";
        uint32_t tgt = p->addr + 4 + rd32(orig);
        if (!in_low(t, tgt) || tgt < text->addr)
            return "REL32_IN target not in low-range code";
        return NULL;
    }
    case FASTFIVE_PT_PTR_IN: {
        if (in_low(t, p->addr) || p->addr < FASTFIVE_RESERVE_START || p->addr + 4 > FASTFIVE_MACHO_END)
            return "PTR_IN slot outside the mapped image";
        uint32_t v = rd32(orig);
        if (!in_low(t, v) || v < text->addr)
            return "PTR_IN slot does not hold low-range code";
        return NULL;
    }
    }
    return "unknown kind";
}

int image_copy(const macho *m, const fastfive_pt *t, image_stats *st, char *err, size_t errsz)
{
    memset(st, 0, sizeof *st);
    for (int i = 0; i < m->nsegs; i++) {
        const macho_seg *s = &m->segs[i];
        if (!strcmp(s->name, "__PAGEZERO"))
            continue;
        if (s->vmaddr < FASTFIVE_LOW_START || s->vmaddr + s->vmsize > FASTFIVE_MACHO_END ||
            s->vmaddr + s->vmsize < s->vmaddr)
            FAIL("segment %s 0x%x+0x%x does not fit the reserved range", s->name, s->vmaddr, s->vmsize);
    }
    for (int i = 0; i < m->nsegs; i++) {
        const macho_seg *s = &m->segs[i];
        if (!strcmp(s->name, "__PAGEZERO") || !s->filesize)
            continue;
        uint32_t lo = s->vmaddr, hi = s->vmaddr + s->filesize;
        const uint8_t *src = m->data + s->fileoff;
        if (lo < t->low_end) {
            uint32_t e = hi < t->low_end ? hi : t->low_end;
            memcpy((void *)(uintptr_t)(lo + FASTFIVE_LOW_DELTA), src, e - lo);
            st->copied_low_bytes += e - lo;
        }
        if (hi > FASTFIVE_RESERVE_START) {
            uint32_t b = lo > FASTFIVE_RESERVE_START ? lo : FASTFIVE_RESERVE_START;
            memcpy((void *)(uintptr_t)b, src + (b - lo), hi - b);
            st->mapped_bytes += hi - b;
        }
    }
    return 0;
}

static uint32_t count_diff(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    uint32_t d = 0;
    if (!memcmp(a, b, n))
        return 0;
    for (uint32_t i = 0; i < n; i++)
        d += a[i] != b[i];
    return d;
}

uint32_t image_compare(const macho *m, const fastfive_pt *t)
{
    uint32_t diff = 0;
    for (int i = 0; i < m->nsegs; i++) {
        const macho_seg *s = &m->segs[i];
        if (!strcmp(s->name, "__PAGEZERO"))
            continue;
        uint32_t lo = s->vmaddr, hi = s->vmaddr + s->filesize;
        const uint8_t *src = m->data + s->fileoff;
        if (lo < t->low_end) {
            uint32_t e = hi < t->low_end ? hi : t->low_end;
            diff += count_diff((const uint8_t *)(uintptr_t)(lo + FASTFIVE_LOW_DELTA), src, e - lo);
        }
        if (hi > FASTFIVE_RESERVE_START) {
            uint32_t b = lo > FASTFIVE_RESERVE_START ? lo : FASTFIVE_RESERVE_START;
            diff += count_diff((const uint8_t *)(uintptr_t)b, src + (b - lo), hi - b);
        }
        for (uint32_t a = (hi > FASTFIVE_RESERVE_START ? hi : FASTFIVE_RESERVE_START); a < s->vmaddr + s->vmsize; a++)
            diff += *(const uint8_t *)(uintptr_t)a != 0;
    }
    return diff;
}

int image_patch(const macho *m, const fastfive_pt *t, image_stats *st, char *err, size_t errsz)
{
    uint32_t prev_end = 0;
    for (uint32_t i = 0; i < t->npatch; i++) {
        const fastfive_pt_patch *p = &t->patch[i];
        const char *why = check_patch(m, t, p);
        if (why)
            FAIL("patch %u at 0x%06x: %s", i, p->addr, why);
        if (p->addr < prev_end)
            FAIL("patch %u at 0x%06x overlaps the previous one", i, p->addr);
        prev_end = p->addr + (p->kind == FASTFIVE_PT_PIC_POP ? 6 : 4);
    }
    for (uint32_t i = 0; i < t->npatch; i++) {
        const fastfive_pt_patch *p = &t->patch[i];
        uint8_t *copy = (uint8_t *)(uintptr_t)(p->addr + FASTFIVE_LOW_DELTA);
        uint8_t *orig = (uint8_t *)(uintptr_t)p->addr;
        switch (p->kind) {
        case FASTFIVE_PT_REL32_OUT:
            wr32(copy, rd32(copy) - FASTFIVE_LOW_DELTA);
            break;
        case FASTFIVE_PT_PIC_POP:
            copy[0] = 0xB8 + p->reg;
            wr32(copy + 1, p->addr + 5);
            copy[5] = 0x90;
            break;
        case FASTFIVE_PT_REL32_IN:
            wr32(orig, rd32(orig) + FASTFIVE_LOW_DELTA);
            break;
        case FASTFIVE_PT_PTR_IN:
            wr32(orig, rd32(orig) + FASTFIVE_LOW_DELTA);
            break;
        }
        st->applied[p->kind]++;
    }
    return 0;
}
