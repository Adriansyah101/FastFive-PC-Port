#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#include <GL/gl.h>

#include "log.h"
#include "shims.h"
#include "streamvbo.h"

#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif

#define ARRAY       0x8892
#define ELEMENT     0x8893
#define STREAM_DRAW 0x88E0
#define RING        (4u << 20)
#define NATTR       16
#define NBUF        65536

static struct {
    void(APIENTRY *BindBuffer)(GLenum, GLuint);
    void(APIENTRY *GenBuffers)(GLsizei, GLuint *);
    void(APIENTRY *DeleteBuffers)(GLsizei, const GLuint *);
    void(APIENTRY *BufferData)(GLenum, ptrdiff_t, const void *, GLenum);
    void(APIENTRY *BufferSubData)(GLenum, ptrdiff_t, ptrdiff_t, const void *);
    void(APIENTRY *GetBufferSubData)(GLenum, ptrdiff_t, ptrdiff_t, void *);
    void *(APIENTRY *MapBuffer)(GLenum, GLenum);
    void(APIENTRY *VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
    void(APIENTRY *EnableVertexAttribArray)(GLuint);
    void(APIENTRY *DisableVertexAttribArray)(GLuint);
    void(APIENTRY *DrawElements)(GLenum, GLsizei, GLenum, const void *);
    void(APIENTRY *DrawArrays)(GLenum, GLint, GLsizei);
} r;
static void(APIENTRY *g_base_vertex)(GLenum, GLsizei, GLenum, const void *, GLint);

static int g_on;
static GLuint g_abuf, g_ebuf;
typedef struct {
    GLint size;
    GLenum type;
    GLboolean norm;
    GLsizei stride;
    const uint8_t *ptr;
    GLuint buf;
} attr;
static attr g_at[NATTR];
static unsigned g_en;
static unsigned g_moved;

typedef struct {
    uint8_t *d;
    size_t n;
    uint8_t want, ok;
} shadow;
static shadow *g_sh;

static GLuint g_ring;
static size_t g_off;

static struct { unsigned long long draws, moved, bytes, readback, nofit, noshadow, badidx; } g_st;

static unsigned type_size(GLenum t)
{
    switch (t) {
    case 0x1400: case 0x1401: return 1;
    case 0x1402: case 0x1403: return 2;
    case 0x1404: case 0x1405: case 0x1406: case 0x140C: return 4;
    case GL_DOUBLE: return 8;
    case GL_HALF_FLOAT: return 2;
    default: return 0;
    }
}

static shadow *sh_of(GLuint b)
{
    return g_sh && b && b < NBUF ? &g_sh[b] : NULL;
}

static void APIENTRY wr_BindBuffer(GLenum t, GLuint b)
{
    if (t == ARRAY)
        g_abuf = b;
    else if (t == ELEMENT)
        g_ebuf = b;
    r.BindBuffer(t, b);
}

static void APIENTRY wr_BufferData(GLenum t, ptrdiff_t n, const void *d, GLenum usage)
{
    r.BufferData(t, n, d, usage);
    shadow *s = t == ELEMENT ? sh_of(g_ebuf) : t == ARRAY ? sh_of(g_abuf) : NULL;
    if (!s)
        return;
    s->n = n > 0 ? (size_t)n : 0;
    s->ok = 0;
    if (s->want && t == ELEMENT && n > 0) {
        uint8_t *nd = realloc(s->d, s->n);
        if (nd) {
            s->d = nd;
            if (d) {
                memcpy(s->d, d, s->n);
                s->ok = 1;
            }
        }
    }
}

static void APIENTRY wr_BufferSubData(GLenum t, ptrdiff_t o, ptrdiff_t n, const void *d)
{
    r.BufferSubData(t, o, n, d);
    shadow *s = t == ELEMENT ? sh_of(g_ebuf) : NULL;
    if (s && s->d && d && o >= 0 && n >= 0 && (size_t)o + (size_t)n <= s->n) {
        memcpy(s->d + o, d, (size_t)n);
        if (o == 0 && (size_t)n == s->n)
            s->ok = 1;
    } else if (s)
        s->ok = 0;
}

static void *APIENTRY wr_MapBuffer(GLenum t, GLenum access)
{
    shadow *s = t == ELEMENT ? sh_of(g_ebuf) : NULL;
    if (s)
        s->ok = 0;
    return r.MapBuffer(t, access);
}

static void APIENTRY wr_DeleteBuffers(GLsizei n, const GLuint *ids)
{
    for (GLsizei i = 0; ids && i < n; i++) {
        shadow *s = sh_of(ids[i]);
        if (s) {
            free(s->d);
            memset(s, 0, sizeof *s);
        }
        if (ids[i] == g_abuf)
            g_abuf = 0;
        if (ids[i] == g_ebuf)
            g_ebuf = 0;
    }
    r.DeleteBuffers(n, ids);
}

static void APIENTRY wr_VertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride,
                                            const void *p)
{
    if (i < NATTR) {
        g_at[i] = (attr){size, type, norm, stride, p, g_abuf};
        g_moved &= ~(1u << i);
    }
    r.VertexAttribPointer(i, size, type, norm, stride, p);
}

static void APIENTRY wr_EnableVertexAttribArray(GLuint i)
{
    if (i < NATTR)
        g_en |= 1u << i;
    r.EnableVertexAttribArray(i);
}

static void APIENTRY wr_DisableVertexAttribArray(GLuint i)
{
    if (i < NATTR)
        g_en &= ~(1u << i);
    r.DisableVertexAttribArray(i);
}

static void put_back(unsigned m)
{
    if (!m)
        return;
    r.BindBuffer(ARRAY, 0);
    for (int i = 0; i < NATTR; i++)
        if (m & (1u << i))
            r.VertexAttribPointer(i, g_at[i].size, g_at[i].type, g_at[i].norm, g_at[i].stride, g_at[i].ptr);
    r.BindBuffer(ARRAY, g_abuf);
    g_moved &= ~m;
}

static unsigned client_arrays(void)
{
    unsigned m = 0;
    for (int i = 0; i < NATTR; i++)
        if ((g_en & (1u << i)) && !g_at[i].buf && g_at[i].ptr && type_size(g_at[i].type) && g_at[i].size > 0)
            m |= 1u << i;
    return m;
}

static int move_arrays(unsigned m, uint32_t first, uint32_t last, int rebase)
{
    struct { uintptr_t lo, hi; int i; } a[NATTR];
    int na = 0;
    for (int i = 0; i < NATTR; i++) {
        if (!(m & (1u << i)))
            continue;
        uintptr_t es = (uintptr_t)g_at[i].size * type_size(g_at[i].type);
        uintptr_t st = g_at[i].stride ? (uintptr_t)g_at[i].stride : es;
        uintptr_t p = (uintptr_t)g_at[i].ptr;
        a[na].lo = p + first * st;
        a[na].hi = p + last * st + es;
        a[na].i = i;
        na++;
    }
    for (int x = 1; x < na; x++)
        for (int y = x; y > 0 && a[y].lo < a[y - 1].lo; y--) {
            __typeof__(a[0]) t = a[y];
            a[y] = a[y - 1];
            a[y - 1] = t;
        }
    int moved_any = 0;
    for (int x = 0; x < na;) {
        uintptr_t glo = a[x].lo, ghi = a[x].hi;
        int y = x + 1;
        while (y < na && a[y].lo < ghi) {
            if (a[y].hi > ghi)
                ghi = a[y].hi;
            y++;
        }
        uintptr_t need = 0;
        for (int k = x; k < y && !rebase; k++) {
            uintptr_t p = (uintptr_t)g_at[a[k].i].ptr;
            if (glo > p && glo - p > need)
                need = glo - p;
        }
        size_t bytes = ghi - glo;
        if (need > RING || bytes > RING - need) {
            g_st.nofit++;
            return 0;
        }
        size_t off = (g_off + 15) & ~(size_t)15;
        if (off < need)
            off = (need + 15) & ~(size_t)15;
        if (!moved_any)
            r.BindBuffer(ARRAY, g_ring);
        if (off + bytes > RING) {
            r.BufferData(ARRAY, RING, NULL, STREAM_DRAW);
            off = (need + 15) & ~(size_t)15;
        }
        moved_any = 1;
        r.BufferSubData(ARRAY, (ptrdiff_t)off, (ptrdiff_t)bytes, (const void *)glo);
        g_off = off + bytes;
        g_st.bytes += bytes;
        for (int k = x; k < y; k++) {
            int i = a[k].i;
            uintptr_t at = rebase ? off + (a[k].lo - glo) : off + ((uintptr_t)g_at[i].ptr - glo);
            r.VertexAttribPointer(i, g_at[i].size, g_at[i].type, g_at[i].norm, g_at[i].stride, (const void *)at);
            g_moved |= 1u << i;
        }
        x = y;
    }
    if (moved_any)
        r.BindBuffer(ARRAY, g_abuf);
    return 1;
}

static const uint8_t *indices_of(const void *ix, size_t bytes)
{
    if (!g_ebuf)
        return ix;
    shadow *s = sh_of(g_ebuf);
    if (!s || !s->n) {
        g_st.noshadow++;
        return NULL;
    }
    if (!s->ok) {
        if (!s->d || !s->want) {
            uint8_t *nd = realloc(s->d, s->n);
            if (!nd)
                return NULL;
            s->d = nd;
        }
        s->want = 1;
        r.GetBufferSubData(ELEMENT, 0, (ptrdiff_t)s->n, s->d);
        s->ok = 1;
        g_st.readback++;
    }
    uintptr_t o = (uintptr_t)ix;
    if (o > s->n || bytes > s->n - o) {
        g_st.badidx++;
        return NULL;
    }
    return s->d + o;
}

static void APIENTRY wr_DrawElements(GLenum mode, GLsizei count, GLenum type, const void *ix)
{
    unsigned m = client_arrays();
    g_st.draws++;
    if (m && count > 0) {
        unsigned ts = type == 0x1401 ? 1 : type == 0x1403 ? 2 : type == 0x1405 ? 4 : 0;
        const uint8_t *id = ts ? indices_of(ix, (size_t)count * ts) : NULL;
        if (id) {
            uint32_t lo = 0xffffffffu, hi = 0;
            for (GLsizei k = 0; k < count; k++) {
                uint32_t v = ts == 2 ? ((const uint16_t *)id)[k] : ts == 1 ? id[k] : ((const uint32_t *)id)[k];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            int rebase = lo == 0 || (g_base_vertex && lo <= 0x7fffffffu);
            if (move_arrays(m, lo, hi, rebase)) {
                g_st.moved++;
                if (rebase && lo)
                    g_base_vertex(mode, count, type, ix, -(GLint)lo);
                else
                    r.DrawElements(mode, count, type, ix);
                return;
            }
        }
    }
    put_back(g_moved & m);
    r.DrawElements(mode, count, type, ix);
}

static void APIENTRY wr_DrawArrays(GLenum mode, GLint first, GLsizei count)
{
    unsigned m = client_arrays();
    g_st.draws++;
    if (m && count > 0 && first >= 0 && move_arrays(m, (uint32_t)first, (uint32_t)first + (uint32_t)count - 1, 1)) {
        g_st.moved++;
        r.DrawArrays(mode, 0, count);
        return;
    }
    put_back(g_moved & m);
    r.DrawArrays(mode, first, count);
}

void fastfive_sv_array_buffer_unbound(void)
{
    g_abuf = 0;
}

void fastfive_sv_init(void *(*real)(const char *core, const char *ext))
{
    static int done;
    if (done)
        return;
    done = 1;
    const char *e = fastfive_getenv("FASTFIVE_STREAM_VBO");
    int want = !(e && (!*e || *e == '0'));
#define R(f) (*(void **)&r.f = real("gl" #f, NULL))
    R(BindBuffer); R(GenBuffers); R(DeleteBuffers); R(BufferData); R(BufferSubData); R(GetBufferSubData); R(MapBuffer);
    R(VertexAttribPointer); R(EnableVertexAttribArray); R(DisableVertexAttribArray); R(DrawElements); R(DrawArrays);
#undef R
    *(void **)&g_base_vertex = real("glDrawElementsBaseVertex", NULL);
    void **all = (void **)&r;
    int have = 1;
    for (size_t i = 0; i < sizeof r / sizeof(void *); i++)
        have &= all[i] != NULL;
    if (want && have) {
        g_sh = calloc(NBUF, sizeof *g_sh);
        r.GenBuffers(1, &g_ring);
        r.BindBuffer(ARRAY, g_ring);
        r.BufferData(ARRAY, RING, NULL, STREAM_DRAW);
        r.BindBuffer(ARRAY, 0);
    }
    g_on = want && have && g_sh && g_ring;
    fastfive_log("[vbo] STREAM_VBO=%d%s%s\n", g_on, want && !g_on ? " (a GL function is missing: off)" : "",
           g_on && !g_base_vertex ? " (no glDrawElementsBaseVertex: draws with a high first index stay as they are)" : "");
}

void *fastfive_sv_wrap(const char *name)
{
    if (!g_on)
        return NULL;
    static const struct { const char *n; void *f; } t[] = {
        {"glBindBuffer", (void *)wr_BindBuffer}, {"glBufferData", (void *)wr_BufferData},
        {"glBufferSubData", (void *)wr_BufferSubData}, {"glMapBuffer", (void *)wr_MapBuffer},
        {"glDeleteBuffers", (void *)wr_DeleteBuffers}, {"glVertexAttribPointer", (void *)wr_VertexAttribPointer},
        {"glEnableVertexAttribArray", (void *)wr_EnableVertexAttribArray},
        {"glDisableVertexAttribArray", (void *)wr_DisableVertexAttribArray},
        {"glDrawElements", (void *)wr_DrawElements}, {"glDrawArrays", (void *)wr_DrawArrays},
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++)
        if (!strcmp(name, t[i].n))
            return t[i].f;
    return NULL;
}

void fastfive_sv_frame(unsigned frame)
{
#if FASTFIVE_DEV
    if (g_on && frame % 600 == 0 && g_st.draws) {
        fastfive_log("[vbo] frames %u-%u: %.1f draws a frame, %.1f from the game's memory moved (%.0f KB a frame); "
               "element buffers read %llu, not moved: %llu too big, %llu no buffer copy, %llu indices outside\n",
               frame - 600, frame, g_st.draws / 600.0, g_st.moved / 600.0, g_st.bytes / 600.0 / 1024, g_st.readback,
               g_st.nofit, g_st.noshadow, g_st.badidx);
        memset(&g_st, 0, sizeof g_st);
    }
#else
    (void)frame;
#endif
}
