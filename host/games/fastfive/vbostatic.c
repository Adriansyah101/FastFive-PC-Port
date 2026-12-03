#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#include <GL/gl.h>
#include <emmintrin.h>

#include "fastfive.h"
#include "log.h"
#include "shims.h"

static const uint32_t vs_skip[] = {0x3479a4u, 0x3975d4u, 0x255228u, 0x26d0dau, 0x26d198u};

#define VS_CTOR_SITE 0x007528f9u
#define VS_CTOR 0x00716750u
#define VS_VTBL 0x009bd8a8u
#define VS_DTOR0 0x00754020u
#define VS_DTOR1 0x00753f10u
#define VS_BIND 0x00754e60u
#define VS_MAP 0x00769380u
#define VS_MAPC 0x00769470u
#define VS_SETDATA 0x00769180u
#define VS_CACHE 0x234
#define CB_USAGE 0x11
#define CB_FLAGS 0x12
#define CB_STATIC_DRAW 0
#define CB_MAKE_GL 2
static const unsigned char vs_map_pro[7] = {0x55, 0x89, 0xe5, 0x53, 0x8b, 0x4d, 0x08};
static const unsigned char vs_mapc_pro[7] = {0x55, 0x89, 0xe5, 0x53, 0x83, 0xec, 0x14};
static const unsigned char vs_set_pro[6] = {0x55, 0x89, 0xe5, 0x83, 0xec, 0x28};

#define VS_QUIET 4
#define VS_BUDGET (3u << 20)
#define VS_BUDGET_STATIC (512u << 10)

typedef void (*ctor_fn)(void *obj, void *drv, int type, int usage, unsigned size, void *data, int keep);
typedef void *(*map_fn)(void *buf, int access);
typedef void (*setdata_fn)(void *buf, unsigned size, void *data, int own);
typedef void (*dtor_fn)(void *obj);
typedef void (*bind_fn)(void *buf, int drop);
static map_fn g_map, g_mapc;
static setdata_fn g_setdata;
static dtor_fn g_dtor0, g_dtor1;
static bind_fn g_bind;

static int g_static;
static volatile LONG g_lockv;
static DWORD g_gl_tid;

#define VS_SITES 64
#define CREATE_BUFFER_RET_OFS 0x3c
#define VS_SITE_MAX 50000
static struct site {
    uint32_t ret;
    unsigned n, by_usage[6], by_type[4];
    unsigned conv, rev_map, rev_set, rev_hash;
    unsigned long long bytes, conv_bytes;
} g_site[VS_SITES];
static int g_nsite;
static unsigned g_more;

enum { W_WATCH, W_STATIC, W_NEVER };
typedef struct {
    uint8_t *obj;
    uint32_t s1, s2;
    uint16_t quiet;
    uint8_t state, site;
} went;
static went *g_w;
static int g_nw, g_wcap;
static int32_t *g_ix;
static uint32_t g_ixcap;
static int g_cursor, g_scursor;
static struct { unsigned conv, rev_map, rev_hash, rev_set, leaked, gone, kept; unsigned long long conv_bytes; } g_tot;

static void vs_lock(void)
{
    while (InterlockedCompareExchange(&g_lockv, 1, 0))
        YieldProcessor();
}

static void vs_unlock(void)
{
    InterlockedExchange(&g_lockv, 0);
}

static uint32_t vs_slot(const void *obj)
{
    uint32_t h = (uint32_t)(uintptr_t)obj;
    h ^= h >> 16;
    h *= 0x45d9f3bu;
    h ^= h >> 16;
    return h & (g_ixcap - 1);
}

static int vs_find(const void *obj)
{
    if (!g_ixcap)
        return -1;
    for (uint32_t i = vs_slot(obj);; i = (i + 1) & (g_ixcap - 1)) {
        int32_t k = g_ix[i];
        if (k < 0)
            return -1;
        if (g_w[k].obj == obj)
            return k;
    }
}

static int vs_rehash(uint32_t cap)
{
    int32_t *ix = malloc(cap * sizeof *ix);
    if (!ix)
        return 0;
    for (uint32_t i = 0; i < cap; i++)
        ix[i] = -1;
    free(g_ix);
    g_ix = ix;
    g_ixcap = cap;
    for (int k = 0; k < g_nw; k++) {
        uint32_t i = vs_slot(g_w[k].obj);
        while (g_ix[i] >= 0)
            i = (i + 1) & (cap - 1);
        g_ix[i] = k;
    }
    return 1;
}

static void vs_add(uint8_t *obj, int site)
{
    if (vs_find(obj) >= 0)
        return;
    if (g_nw == g_wcap) {
        int c = g_wcap ? g_wcap * 2 : 1024;
        went *w = realloc(g_w, (size_t)c * sizeof *w);
        if (!w)
            return;
        g_w = w;
        g_wcap = c;
    }
    if ((uint32_t)(g_nw + 1) * 2 > g_ixcap && !vs_rehash(g_ixcap ? g_ixcap * 2 : 4096))
        return;
    went *e = &g_w[g_nw];
    memset(e, 0, sizeof *e);
    e->obj = obj;
    e->site = (uint8_t)site;
    uint32_t i = vs_slot(obj);
    while (g_ix[i] >= 0)
        i = (i + 1) & (g_ixcap - 1);
    g_ix[i] = g_nw++;
}

static void vs_ix_del(uint32_t i)
{
    uint32_t m = g_ixcap - 1;
    g_ix[i] = -1;
    for (uint32_t j = (i + 1) & m; g_ix[j] >= 0; j = (j + 1) & m) {
        int32_t k = g_ix[j];
        uint32_t h = vs_slot(g_w[k].obj);
        if (((j - h) & m) >= ((j - i) & m)) {
            g_ix[i] = k;
            g_ix[j] = -1;
            i = j;
        }
    }
}

static void vs_remove(const void *obj)
{
    int k = vs_find(obj);
    if (k < 0)
        return;
    uint32_t i = vs_slot(obj);
    while (g_ix[i] != k)
        i = (i + 1) & (g_ixcap - 1);
    vs_ix_del(i);
    int last = g_nw - 1;
    if (k != last) {
        uint32_t j = vs_slot(g_w[last].obj);
        while (g_ix[j] != last)
            j = (j + 1) & (g_ixcap - 1);
        g_w[k] = g_w[last];
        g_ix[j] = k;
    }
    g_nw--;
    g_tot.gone++;
}

__attribute__((target("sse2")))
static void vs_sum(const uint8_t *p, uint32_t n, uint32_t *a, uint32_t *b)
{
    __m128i v1 = _mm_setzero_si128(), v2 = _mm_setzero_si128();
    uint32_t k = n / 16;
    for (uint32_t i = 0; i < k; i++) {
        v1 = _mm_add_epi32(v1, _mm_loadu_si128((const __m128i *)(p + i * 16)));
        v2 = _mm_add_epi32(v2, v1);
    }
    uint32_t l1[4], l2[4];
    _mm_storeu_si128((__m128i *)l1, v1);
    _mm_storeu_si128((__m128i *)l2, v2);
    uint32_t s1 = 0x12345678u ^ n, s2 = 0;
    for (int j = 0; j < 4; j++) {
        s1 = s1 * 31 + l1[j];
        s2 = s2 * 31 + l2[j];
    }
    for (uint32_t i = k * 16; i < n; i++) {
        s1 += p[i];
        s2 += s1;
    }
    *a = s1;
    *b = s2;
}

static void vs_revert(uint8_t *b)
{
    uint8_t f = b[0x12];
    b[0x11] = 4;
    if ((f & 8) && !(f & 0x20)) {
        uint32_t name;
        memcpy(&name, b + 0x18, 4);
        if (name && GetCurrentThreadId() == g_gl_tid) {
            static void(APIENTRY * del)(GLsizei, const GLuint *);
            if (!del) del = (void(APIENTRY *)(GLsizei, const GLuint *))(void *)wglGetProcAddress("glDeleteBuffers");
            uint8_t *drv;
            memcpy(&drv, b + 0x14, 4);
            uint32_t *cache = (uint32_t *)(drv + VS_CACHE + 4 * (b[0x10] & 3));
            if (*cache == name)
                *cache = 0;
            if (del) {
                del(1, &name);
                memset(b + 0x18, 0, 4);
            } else
                g_tot.leaked++;
        } else if (name)
            g_tot.leaked++;
        b[0x12] = (uint8_t)(f & ~(8 | 2));
    } else
        b[0x12] = (uint8_t)(f & ~2);
}

static void vs_ctor(void *obj, void *drv, int type, int usage, unsigned size, void *data, int keep)
{
    uintptr_t at = (uintptr_t)&obj + CREATE_BUFFER_RET_OFS;
    uint32_t ret = *(const volatile uint32_t *)at;
    ((ctor_fn)(uintptr_t)VS_CTOR)(obj, drv, type, usage, size, data, keep);
    type &= 0xff;
    usage &= 0xff;
    vs_lock();
    int si = -1;
    for (int i = 0; i < g_nsite; i++)
        if (g_site[i].ret == ret) { si = i; break; }
    if (si < 0 && g_nsite < VS_SITES) {
        si = g_nsite++;
        g_site[si].ret = ret;
    }
    if (si >= 0) {
        struct site *s = &g_site[si];
        s->n++;
        s->by_usage[(unsigned)usage < 6 ? usage : 5]++;
        s->by_type[(unsigned)type < 4 ? type : 3]++;
        s->bytes += size;
        int skip = 0;
        for (size_t i = 0; i < sizeof vs_skip / sizeof *vs_skip; i++)
            skip |= ret == vs_skip[i];
        if (g_static && usage == 4 && (type == 0 || type == 1) && !skip && s->n <= VS_SITE_MAX)
            vs_add(obj, si);
    } else
        g_more++;
    vs_unlock();
}

static void vs_before_map(uint8_t *b)
{
    vs_lock();
    int k = vs_find(b);
    if (k >= 0) {
        went *e = &g_w[k];
        if (e->state == W_STATIC) {
            vs_revert(b);
            e->state = W_NEVER;
            g_tot.rev_map++;
            g_site[e->site].rev_map++;
        } else
            e->quiet = 0;
    }
    vs_unlock();
}

static void *vs_map(void *buf, int access)
{
    if (g_static)
        vs_before_map(buf);
    return g_map(buf, access);
}

static void *vs_mapc(void *buf, int access)
{
    if (g_static && (access & 0xff) != 1)
        vs_before_map(buf);
    return g_mapc(buf, access);
}

static void vs_bind(void *buf, int drop)
{
    if ((drop & 0xff) && g_static) {
        vs_lock();
        if (vs_find(buf) >= 0) {
            drop = 0;
            g_tot.kept++;
        }
        vs_unlock();
    }
    g_bind(buf, drop);
}

static void vs_setdata(void *buf, unsigned size, void *data, int own)
{
    if (!g_static) {
        g_setdata(buf, size, data, own);
        return;
    }
    uint8_t *b = buf;
    vs_lock();
    int k = vs_find(b);
    if (k >= 0) {
        went *e = &g_w[k];
        if (e->state == W_STATIC) {
            vs_revert(b);
            e->state = W_NEVER;
            g_tot.rev_set++;
            g_site[e->site].rev_set++;
        } else
            e->quiet = 0;
    }
    g_setdata(buf, size, data, own);
    vs_unlock();
}

static void vs_dtor0(void *obj)
{
    vs_lock();
    vs_remove(obj);
    vs_unlock();
    g_dtor0(obj);
}

static void vs_dtor1(void *obj)
{
    vs_lock();
    vs_remove(obj);
    vs_unlock();
    g_dtor1(obj);
}

static uint32_t vs_check(went *e)
{
    uint8_t *b = e->obj, *data;
    uint32_t size;
    memcpy(&data, b + 8, 4);
    memcpy(&size, b + 0xc, 4);
    if (!data || !size || b[0x13])
        return 0;
    uint32_t s1, s2;
    vs_sum(data, size, &s1, &s2);
    int same = s1 == e->s1 && s2 == e->s2;
    e->s1 = s1;
    e->s2 = s2;
    if (e->state == W_STATIC) {
        if (!same) {
            vs_revert(b);
            e->state = W_NEVER;
            g_tot.rev_hash++;
            g_site[e->site].rev_hash++;
        }
    } else if (!same)
        e->quiet = 0;
    else if (++e->quiet >= VS_QUIET && b[0x11] == 4 && !(b[0x12] & 8)) {
        b[CB_USAGE] = CB_STATIC_DRAW;
        b[CB_FLAGS] |= CB_MAKE_GL;
        e->state = W_STATIC;
        g_tot.conv++;
        g_tot.conv_bytes += size;
        g_site[e->site].conv++;
        g_site[e->site].conv_bytes += size;
    }
    return size;
}

static void vs_round(int *cur, int state, uint32_t budget)
{
    uint32_t done = 0;
    for (int visits = 0; g_nw && done < budget && visits < g_nw; visits++) {
        if (*cur >= g_nw)
            *cur = 0;
        went *e = &g_w[(*cur)++];
        if (e->state == state)
            done += vs_check(e);
    }
}

#if FASTFIVE_DEV
static void vs_report(void)
{
    static int trace = -1;
    if (trace < 0) {
        const char *e = fastfive_dbgenv("FASTFIVE_VBO_TRACE");
        trace = e && *e && *e != '0';
    }
    static unsigned frames, last_conv, last_rev, last_n;
    if (!trace || ++frames % 600)
        return;
    unsigned n = 0, rev = g_tot.rev_map + g_tot.rev_set + g_tot.rev_hash;
    for (int i = 0; i < g_nsite; i++)
        n += g_site[i].n;
    if (n == last_n && g_tot.conv == last_conv && rev == last_rev)
        return;
    last_n = n;
    last_conv = g_tot.conv;
    last_rev = rev;
    int nstatic = 0;
    for (int k = 0; k < g_nw; k++)
        nstatic += g_w[k].state == W_STATIC;
    fastfive_log("[vbostatic] buffers %u from %d sites%s; watched %d, static now %d; made static %u (%.1f MB), put back: "
            "map %u, new data %u, changed %u; GL buffers left %u, destroyed %u, data kept at bind %u\n", n, g_nsite,
            g_more ? " (more not listed)" : "", g_nw, nstatic, g_tot.conv, (double)g_tot.conv_bytes / 1048576.0,
            g_tot.rev_map, g_tot.rev_set, g_tot.rev_hash, g_tot.leaked, g_tot.gone, g_tot.kept);
    for (int i = 0; i < g_nsite; i++) {
        struct site *s = &g_site[i];
        fastfive_log("[vbostatic]   site 0x%06x: %u (vertex %u, index %u, other %u), usage 0/1/2/4 = %u/%u/%u/%u, %.1f MB; "
                "made static %u (%.1f MB), put back: map %u, new data %u, changed %u\n", s->ret, s->n, s->by_type[0],
                s->by_type[1], s->by_type[2] + s->by_type[3], s->by_usage[0], s->by_usage[1], s->by_usage[2],
                s->by_usage[4], (double)s->bytes / 1048576.0, s->conv, (double)s->conv_bytes / 1048576.0, s->rev_map,
                s->rev_set, s->rev_hash);
    }
}
#else
#define vs_report() ((void)0)
#endif

void fastfive_vbostatic_frame(void)
{
    if (!g_static)
        return;
    g_gl_tid = GetCurrentThreadId();
    vs_lock();
    vs_round(&g_cursor, W_WATCH, VS_BUDGET);
    vs_round(&g_scursor, W_STATIC, VS_BUDGET_STATIC);
    vs_report();
    vs_unlock();
}

static int vs_patch(uint32_t at, const void *bytes, size_t n)
{
    DWORD old;
    if (!VirtualProtect((void *)(uintptr_t)at, n, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    memcpy((void *)(uintptr_t)at, bytes, n);
    VirtualProtect((void *)(uintptr_t)at, n, old, &old);
    return 1;
}

static void *vs_trampoline(unsigned char *tr, uint32_t at, const unsigned char *pro, size_t n)
{
    memcpy(tr, pro, n);
    tr[n] = 0xe9;
    int32_t r = (int32_t)(at + (uint32_t)n - (uint32_t)(uintptr_t)(tr + n + 5));
    memcpy(tr + n + 1, &r, 4);
    return tr;
}

static int vs_jump(uint32_t at, const void *to)
{
    unsigned char j[5] = {0xe9};
    int32_t r = (int32_t)((uint32_t)(uintptr_t)to - (at + 5));
    memcpy(j + 1, &r, 4);
    return vs_patch(at, j, 5);
}

void fastfive_vbostatic_install(void)
{
    const char *e = fastfive_getenv("FASTFIVE_STATIC_VBO");
    if (e && (!*e || *e == '0')) {
        fastfive_log("[vbostatic] STATIC_VBO=0: off\n");
        return;
    }
    const unsigned char *c = (const unsigned char *)(uintptr_t)VS_CTOR_SITE;
    const uint32_t *vt = (const uint32_t *)(uintptr_t)VS_VTBL;
    int32_t rel;
    memcpy(&rel, c + 1, 4);
    if (c[0] != 0xe8 || VS_CTOR_SITE + 5 + (uint32_t)rel != VS_CTOR || vt[0] != VS_DTOR0 || vt[1] != VS_DTOR1 ||
        vt[3] != VS_BIND || memcmp((const void *)(uintptr_t)VS_MAP, vs_map_pro, sizeof vs_map_pro) ||
        memcmp((const void *)(uintptr_t)VS_MAPC, vs_mapc_pro, sizeof vs_mapc_pro) ||
        memcmp((const void *)(uintptr_t)VS_SETDATA, vs_set_pro, sizeof vs_set_pro)) {
        fastfive_log("[vbostatic] the buffer code is not as expected; skipped\n");
        return;
    }
    unsigned char *tr = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr)
        return;
    g_map = (map_fn)vs_trampoline(tr, VS_MAP, vs_map_pro, sizeof vs_map_pro);
    g_mapc = (map_fn)vs_trampoline(tr + 16, VS_MAPC, vs_mapc_pro, sizeof vs_mapc_pro);
    g_setdata = (setdata_fn)vs_trampoline(tr + 32, VS_SETDATA, vs_set_pro, sizeof vs_set_pro);
    FlushInstructionCache(GetCurrentProcess(), tr, 4096);
    g_dtor0 = (dtor_fn)(uintptr_t)vt[0];
    g_dtor1 = (dtor_fn)(uintptr_t)vt[1];
    g_bind = (bind_fn)(uintptr_t)vt[3];
    uint32_t bnd = (uint32_t)(uintptr_t)vs_bind;
    uint32_t d[2] = {(uint32_t)(uintptr_t)vs_dtor0, (uint32_t)(uintptr_t)vs_dtor1};
    int32_t r = (int32_t)((uint32_t)(uintptr_t)vs_ctor - (VS_CTOR_SITE + 5));
    int ok = vs_patch(VS_VTBL, d, sizeof d) && vs_patch(VS_VTBL + 12, &bnd, 4) && vs_jump(VS_MAP, vs_map) &&
             vs_jump(VS_MAPC, vs_mapc) && vs_jump(VS_SETDATA, vs_setdata) && vs_patch(VS_CTOR_SITE + 1, &r, 4);
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
    if (!ok) {
        fastfive_log("[vbostatic] patch failed (%lu)\n", GetLastError());
        return;
    }
    g_static = 1;
    fastfive_log("[vbostatic] STATIC_VBO=1: the game's models that stay unchanged are kept in GL buffer objects\n");
}
