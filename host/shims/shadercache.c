#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#include <GL/gl.h>

#include "log.h"
#include "shims.h"
#include "shadercache.h"

#define COMPILE_STATUS       0x8B81
#define LINK_STATUS          0x8B82
#define INFO_LOG_LENGTH      0x8B84
#define BINARY_RETRIEVABLE   0x8257
#define BINARY_LENGTH        0x8741
#define NUM_BINARY_FORMATS   0x87FE

#define MAGIC                0x43534c47u
#define VERSION              1u
#define MAXSH                8
#define MAXBIN               (16u << 20)
#define MAXFILE              (64u << 20)
#define MAXID                65536

static struct {
    void(APIENTRY *GetProgramBinary)(GLuint, GLsizei, GLsizei *, GLenum *, void *);
    void(APIENTRY *ProgramBinary)(GLuint, GLenum, const void *, GLsizei);
    void(APIENTRY *ProgramParameteri)(GLuint, GLenum, GLint);
    void(APIENTRY *GetProgramiv)(GLuint, GLenum, GLint *);
    void(APIENTRY *GetAttachedShaders)(GLuint, GLsizei, GLsizei *, GLuint *);
    void(APIENTRY *GetShaderiv)(GLuint, GLenum, GLint *);
    void(APIENTRY *CompileShader)(GLuint);
    GLuint(APIENTRY *CreateProgram)(void);
    void(APIENTRY *DeleteProgram)(GLuint);
    void(APIENTRY *BindAttribLocation)(GLuint, GLuint, const char *);
} r;

typedef struct {
    uint64_t key;
    uint32_t nsh, format, len;
    uint64_t sh[MAXSH];
    const uint8_t *bin;
} entry;

static int g_on, g_ready;
static uint64_t g_device;
static char g_path[MAX_PATH + 32];
static int g_loaded;
static uint8_t *g_file;
static entry *g_ent;
static size_t g_nent, g_cap;
static size_t g_bytes;

#define MAXQ 512
static struct { GLuint p; entry e; } g_q[MAXQ];
static size_t g_nq;

static uint64_t *g_known;
static size_t g_nknown;

static struct { uint64_t hash; uint8_t set, deferred; } *g_shader;
static uint64_t *g_binds;

static struct { unsigned compiled, deferred, late, hits, linked, refused, stored; double compile_ms, hit_ms, link_ms, store_ms; } g_st,
    g_st_logged;

static uint64_t fnv1a64(uint64_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= 0x100000001b3ull;
    }
    return h;
}
#define FNV0 0xcbf29ce484222325ull

static double now_ms(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

static int has_ext(const char *name)
{
    const char *e = (const char *)glGetString(GL_EXTENSIONS);
    size_t n = strlen(name);
    for (const char *p = e; p && (p = strstr(p, name)); p += n)
        if ((p == e || p[-1] == ' ') && (p[n] == ' ' || !p[n]))
            return 1;
    return 0;
}

static int key_on(void)
{
    const char *e = fastfive_getenv("FASTFIVE_SHADER_CACHE");
    return !(e && (!*e || *e == '0'));
}

void fastfive_sc_init(void *(*real)(const char *core, const char *ext))
{
    const char *ver = (const char *)glGetString(GL_VERSION), *ren = (const char *)glGetString(GL_RENDERER);
    int major = ver ? atoi(ver) : 0, minor = ver && strchr(ver, '.') ? atoi(strchr(ver, '.') + 1) : 0;
    if (major * 10 + minor < 41 && !has_ext("GL_ARB_get_program_binary")) {
        fastfive_log("[shader] SHADER_CACHE: the driver cannot hand out program binaries (GL %s)\n", ver ? ver : "?");
        return;
    }
    r.GetProgramBinary = real("glGetProgramBinary", NULL);
    r.ProgramBinary = real("glProgramBinary", NULL);
    r.ProgramParameteri = real("glProgramParameteri", NULL);
    r.GetProgramiv = real("glGetProgramiv", NULL);
    r.GetAttachedShaders = real("glGetAttachedShaders", NULL);
    r.GetShaderiv = real("glGetShaderiv", NULL);
    r.CompileShader = real("glCompileShader", NULL);
    r.CreateProgram = real("glCreateProgram", NULL);
    r.DeleteProgram = real("glDeleteProgram", NULL);
    r.BindAttribLocation = real("glBindAttribLocation", NULL);
    GLint formats = 0;
    if (r.GetProgramBinary && r.ProgramBinary)
        glGetIntegerv(NUM_BINARY_FORMATS, &formats);
    if (!r.GetProgramBinary || !r.ProgramBinary || !r.ProgramParameteri || !r.GetProgramiv || !r.GetAttachedShaders
        || !r.GetShaderiv || !r.CompileShader || !r.CreateProgram || !r.DeleteProgram || !r.BindAttribLocation || formats <= 0) {
        fastfive_log("[shader] SHADER_CACHE: the driver has no program binary format\n");
        return;
    }
    g_shader = calloc(MAXID, sizeof *g_shader);
    g_binds = calloc(MAXID, sizeof *g_binds);
    if (!g_shader || !g_binds) {
        free(g_shader);
        free(g_binds);
        return;
    }
    g_device = fnv1a64(fnv1a64(FNV0, ren ? ren : "", strlen(ren ? ren : "") + 1), ver ? ver : "", strlen(ver ? ver : "") + 1);
    char exe[MAX_PATH];
    DWORD k = GetModuleFileNameA(NULL, exe, (DWORD)sizeof exe);
    char *sl = k && k < sizeof exe ? strrchr(exe, FASTFIVE_DIRSEP) : NULL;
    if (sl)
        sl[1] = 0;
    else
        exe[0] = 0;
    snprintf(g_path, sizeof g_path, "%ssavegame%cshadercache.bin", exe, FASTFIVE_DIRSEP);
    g_ready = 1;
    g_on = key_on();
    if (!g_on)
        fastfive_log("[shader] SHADER_CACHE=0\n");
}

void fastfive_sc_set_enabled(int on)
{
    if (!g_ready) {
        if (on)
            fastfive_log("[shader] SHADER_CACHE=1: the driver cannot hand out program binaries\n");
        return;
    }
    if (!on)
        g_nq = 0;
    if (on != g_on)
        fastfive_log("[shader] SHADER_CACHE=%d\n", on);
    g_on = on;
}

void fastfive_sc_reload(void)
{
    fastfive_sc_set_enabled(key_on());
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static int known(uint64_t h)
{
    return g_nknown && bsearch(&h, g_known, g_nknown, sizeof *g_known, cmp_u64) != NULL;
}

static void add_known(const uint64_t *h, size_t n)
{
    uint64_t *k = realloc(g_known, (g_nknown + n) * sizeof *k);
    if (!k)
        return;
    g_known = k;
    for (size_t i = 0; i < n; i++)
        if (!known(h[i])) {
            g_known[g_nknown++] = h[i];
            qsort(g_known, g_nknown, sizeof *g_known, cmp_u64);
        }
}

static int add_entry(const entry *e)
{
    if (g_nent == g_cap) {
        size_t cap = g_cap ? g_cap * 2 : 128;
        entry *n = realloc(g_ent, cap * sizeof *n);
        if (!n)
            return 0;
        g_ent = n;
        g_cap = cap;
    }
    g_ent[g_nent++] = *e;
    g_bytes += e->len;
    add_known(e->sh, e->nsh);
    return 1;
}

static uint32_t check32(const uint8_t *p, uint32_t n)
{
    uint64_t h = fnv1a64(FNV0, p, n);
    return (uint32_t)(h ^ h >> 32);
}

static int put(FILE *f, const void *p, size_t n) { return fwrite(p, 1, n, f) == n; }

static int write_entry(FILE *f, const entry *e)
{
    uint32_t chk = check32(e->bin, e->len);
    return put(f, &e->key, 8) && put(f, &e->nsh, 4) && put(f, e->sh, 8 * (size_t)e->nsh) && put(f, &e->format, 4)
           && put(f, &e->len, 4) && put(f, &chk, 4) && put(f, e->bin, e->len);
}

static void rewrite(void)
{
    FILE *f = fopen(g_path, "wb");
    if (!f)
        return;
    uint32_t hdr[2] = {MAGIC, VERSION}, n = 0;
    int ok = put(f, hdr, 8) && put(f, &g_device, 8) && put(f, &n, 4);
    for (size_t i = 0; ok && i < g_nent; i++) {
        int later = 0;
        for (size_t j = i + 1; j < g_nent && !later; j++)
            later = g_ent[j].key == g_ent[i].key;
        if (!later) {
            ok = write_entry(f, &g_ent[i]);
            n++;
        }
    }
    if (ok && !fseek(f, 16, SEEK_SET))
        put(f, &n, 4);
    fclose(f);
}

static void load(void)
{
    g_loaded = 1;
    FILE *f = fopen(g_path, "rb");
    long size = -1;
    if (f && !fseek(f, 0, SEEK_END))
        size = ftell(f);
    if (f && size >= 20 && size <= (long)MAXFILE && !fseek(f, 0, SEEK_SET) && (g_file = malloc((size_t)size))
        && fread(g_file, 1, (size_t)size, f) != (size_t)size) {
        free(g_file);
        g_file = NULL;
    }
    if (f)
        fclose(f);
    uint32_t magic = 0, ver = 0, count = 0;
    uint64_t dev = 0;
    if (g_file) {
        memcpy(&magic, g_file, 4);
        memcpy(&ver, g_file + 4, 4);
        memcpy(&dev, g_file + 8, 8);
        memcpy(&count, g_file + 16, 4);
    }
    if (!g_file || magic != MAGIC || ver != VERSION || dev != g_device) {
        if (g_file)
            fastfive_log("[shader] SHADER_CACHE: savegame%cshadercache.bin is for another driver or version: started again\n", FASTFIVE_DIRSEP);
        free(g_file);
        g_file = NULL;
        rewrite();
        return;
    }
    size_t at = 20, end = (size_t)size;
    uint32_t got = 0;
    while (got < count && end - at >= 12) {
        entry e = {0};
        uint32_t chk;
        memcpy(&e.key, g_file + at, 8);
        memcpy(&e.nsh, g_file + at + 8, 4);
        if (e.nsh < 1 || e.nsh > MAXSH || end - at - 12 < 8 * (size_t)e.nsh + 12)
            break;
        memcpy(e.sh, g_file + at + 12, 8 * (size_t)e.nsh);
        size_t p = at + 12 + 8 * (size_t)e.nsh;
        memcpy(&e.format, g_file + p, 4);
        memcpy(&e.len, g_file + p + 4, 4);
        memcpy(&chk, g_file + p + 8, 4);
        p += 12;
        if (!e.len || e.len > MAXBIN || end - p < e.len || check32(g_file + p, e.len) != chk)
            break;
        e.bin = g_file + p;
        if (!add_entry(&e))
            break;
        at = p + e.len;
        got++;
    }
    fastfive_log("[shader] SHADER_CACHE: %u programs in savegame%cshadercache.bin (%.1f KB)\n", got, FASTFIVE_DIRSEP, g_bytes / 1024.0);
    if (got != count || at != end) {
        fastfive_log("[shader] SHADER_CACHE: the file ended in a damaged entry: written again with %u\n", got);
        rewrite();
    }
}

static void store(const entry *e)
{
    if (g_bytes + e->len > MAXFILE)
        return;
    uint8_t *copy = malloc(e->len);
    if (!copy)
        return;
    memcpy(copy, e->bin, e->len);
    entry k = *e;
    k.bin = copy;
    if (!add_entry(&k)) {
        free(copy);
        return;
    }
    FILE *f = fopen(g_path, "r+b");
    uint32_t n = 0;
    if (!f)
        return;
    if (!fseek(f, 16, SEEK_SET) && fread(&n, 1, 4, f) == 4 && !fseek(f, 0, SEEK_END) && write_entry(f, &k)) {
        n++;
        if (!fseek(f, 16, SEEK_SET))
            put(f, &n, 4);
        g_st.stored++;
    }
    fclose(f);
}

static void unqueue(GLuint p)
{
    for (size_t i = 0; i < g_nq; i++)
        if (g_q[i].p == p) {
            memmove(g_q + i, g_q + i + 1, (g_nq - i - 1) * sizeof *g_q);
            g_nq--;
            return;
        }
}

static uint64_t program_key(GLuint p, entry *e)
{
    GLuint ids[MAXSH];
    GLsizei n = 0;
    r.GetAttachedShaders(p, MAXSH, &n, ids);
    if (n < 1 || n > MAXSH)
        return 0;
    for (GLsizei i = 0; i < n; i++) {
        if (ids[i] >= MAXID || !g_shader[ids[i]].set)
            return 0;
        e->sh[i] = g_shader[ids[i]].hash;
    }
    e->nsh = (uint32_t)n;
    qsort(e->sh, (size_t)n, sizeof *e->sh, cmp_u64);
    uint64_t h = fnv1a64(FNV0, e->sh, 8 * (size_t)n);
    uint64_t b = p < MAXID ? g_binds[p] : 0;
    h = fnv1a64(h, &b, 8);
    h = fnv1a64(h, &g_device, 8);
    return h ? h : 1;
}

static const entry *find(uint64_t key)
{
    for (size_t i = g_nent; i-- > 0;)
        if (g_ent[i].key == key)
            return &g_ent[i];
    return NULL;
}

void fastfive_sc_source(GLuint shader, const char *src, size_t len)
{
    if (!g_ready || shader >= MAXID)
        return;
    g_shader[shader].hash = src ? fnv1a64(FNV0, src, len) : 0;
    g_shader[shader].set = src != NULL;
    g_shader[shader].deferred = 0;
}

int fastfive_sc_compile(GLuint shader, void(APIENTRY *compile)(GLuint))
{
    if (g_on && !g_loaded)
        load();
    if (g_on && shader < MAXID && g_shader[shader].set && known(g_shader[shader].hash)) {
        g_shader[shader].deferred = 1;
        g_st.deferred++;
        return 1;
    }
    double t0 = now_ms();
    compile(shader);
    if (g_on) {
        GLint ok;
        r.GetShaderiv(shader, COMPILE_STATUS, &ok);
        g_st.compiled++;
        g_st.compile_ms += now_ms() - t0;
    }
    return 0;
}

static void compile_deferred(GLuint p)
{
    GLuint ids[MAXSH];
    GLsizei n = 0;
    r.GetAttachedShaders(p, MAXSH, &n, ids);
    for (GLsizei i = 0; i < n && i < MAXSH; i++)
        if (ids[i] < MAXID && g_shader[ids[i]].deferred) {
            g_shader[ids[i]].deferred = 0;
            r.CompileShader(ids[i]);
            g_st.late++;
        }
}

void fastfive_sc_link(GLuint p, void(APIENTRY *link)(GLuint))
{
    if (!g_on) {
        if (g_ready)
            compile_deferred(p);
        link(p);
        return;
    }
    if (!g_loaded)
        load();
    double t0 = now_ms();
    entry e = {0};
    e.key = program_key(p, &e);
    const entry *c = e.key ? find(e.key) : NULL;
    GLint ok = 0;
    if (c) {
        r.ProgramBinary(p, c->format, c->bin, (GLsizei)c->len);
        r.GetProgramiv(p, LINK_STATUS, &ok);
        if (ok) {
            g_st.hits++;
            g_st.hit_ms += now_ms() - t0;
            return;
        }
        while (glGetError() != GL_NO_ERROR) {
        }
        if (!g_st.refused++)
            fastfive_log("[shader] SHADER_CACHE: the driver refused a stored program: linked again\n");
    }
    compile_deferred(p);
    r.ProgramParameteri(p, BINARY_RETRIEVABLE, GL_TRUE);
    link(p);
    r.GetProgramiv(p, LINK_STATUS, &ok);
    g_st.linked++;
    g_st.link_ms += now_ms() - t0;
    unqueue(p);
    if (ok && e.key && g_nq < MAXQ) {
        g_q[g_nq].p = p;
        g_q[g_nq++].e = e;
    }
}

static void fetch(size_t i)
{
    double t0 = now_ms();
    entry e = g_q[i].e;
    GLuint p = g_q[i].p;
    memmove(g_q + i, g_q + i + 1, (g_nq - i - 1) * sizeof *g_q);
    g_nq--;
    GLint len = 0;
    r.GetProgramiv(p, BINARY_LENGTH, &len);
    if (len <= 0 || (uint32_t)len > MAXBIN)
        return;
    uint8_t *bin = malloc((size_t)len);
    if (!bin)
        return;
    GLsizei got = 0;
    GLenum fmt = 0;
    r.GetProgramBinary(p, len, &got, &fmt, bin);
    if (got > 0) {
        e.format = fmt;
        e.len = (uint32_t)got;
        e.bin = bin;
        store(&e);
    }
    free(bin);
    g_st.store_ms += now_ms() - t0;
}

void fastfive_sc_frame(void)
{
    if (g_nq)
        fetch(0);
}

static void APIENTRY wr_DeleteProgram(GLuint p)
{
    for (size_t i = 0; i < g_nq; i++)
        if (g_q[i].p == p) {
            fetch(i);
            break;
        }
    r.DeleteProgram(p);
}

static void APIENTRY wr_GetShaderiv(GLuint sh, GLenum pname, GLint *v)
{
    if (v && sh < MAXID && g_shader[sh].deferred && (pname == COMPILE_STATUS || pname == INFO_LOG_LENGTH)) {
        *v = pname == COMPILE_STATUS ? GL_TRUE : 0;
        return;
    }
    r.GetShaderiv(sh, pname, v);
}

static GLuint APIENTRY wr_CreateProgram(void)
{
    GLuint p = r.CreateProgram();
    if (p < MAXID)
        g_binds[p] = 0;
    return p;
}

static void APIENTRY wr_BindAttribLocation(GLuint p, GLuint index, const char *name)
{
    if (p < MAXID && name) {
        uint64_t h = g_binds[p] ? g_binds[p] : FNV0;
        h = fnv1a64(h, &index, 4);
        g_binds[p] = fnv1a64(h, name, strlen(name) + 1);
    }
    r.BindAttribLocation(p, index, name);
}

void *fastfive_sc_wrap(const char *name)
{
    if (!g_ready)
        return NULL;
    if (!strcmp(name, "glGetShaderiv"))
        return (void *)wr_GetShaderiv;
    if (!strcmp(name, "glCreateProgram"))
        return (void *)wr_CreateProgram;
    if (!strcmp(name, "glDeleteProgram"))
        return (void *)wr_DeleteProgram;
    if (!strcmp(name, "glBindAttribLocation"))
        return (void *)wr_BindAttribLocation;
    return NULL;
}

void fastfive_sc_report(void)
{
    if (!g_ready || !memcmp(&g_st, &g_st_logged, sizeof g_st))
        return;
    g_st_logged = g_st;
    fastfive_log("[shader] shaders: %u compiled (%.1f ms), %u left to a link (%u of them compiled there); programs: %u from "
           "the cache (%.1f ms), %u linked (%.1f ms), %u refused, %u stored (%.1f ms)\n",
           g_st.compiled, g_st.compile_ms, g_st.deferred, g_st.late, g_st.hits, g_st.hit_ms, g_st.linked, g_st.link_ms,
           g_st.refused, g_st.stored, g_st.store_ms);
}
