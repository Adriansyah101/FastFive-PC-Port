#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"

#include "layout.h"
#include "log.h"
#include "shims.h"

#define FN(mach_name, host_fn) {mach_name, (void *)(host_fn)}

extern char *fastfive_std_string_new(const char *s, uint32_t len);

#define MAX_STREAM 64
#define WIN_LO 208
#define WIN_HI 320

static struct stream {
    uint32_t lo, hi, center;
    char *buf;
    size_t len, cap;
} g_stream[MAX_STREAM];

static SRWLOCK g_stream_lock = SRWLOCK_INIT;
#define LOCK()   AcquireSRWLockExclusive(&g_stream_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&g_stream_lock)

static struct stream *stream_find(const void *p)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    struct stream *best = NULL;
    uint32_t bestd = 0;
    for (int i = 0; i < MAX_STREAM; i++)
        if (g_stream[i].buf && a >= g_stream[i].lo && a < g_stream[i].hi) {
            uint32_t d = a > g_stream[i].center ? a - g_stream[i].center : g_stream[i].center - a;
            if (!best || d < bestd) {
                best = &g_stream[i];
                bestd = d;
            }
        }
    return best;
}

static struct stream *stream_create(const void *anchor)
{
    uint32_t t = (uint32_t)(uintptr_t)anchor;
    for (int i = 0; i < MAX_STREAM; i++) {
        if (!g_stream[i].buf) {
            g_stream[i].lo = t - WIN_LO;
            g_stream[i].hi = t + WIN_HI;
            g_stream[i].center = t;
            g_stream[i].cap = 128;
            g_stream[i].len = 0;
            g_stream[i].buf = malloc(g_stream[i].cap);
            if (g_stream[i].buf)
                g_stream[i].buf[0] = 0;
            return &g_stream[i];
        }
    }
    static int warned;
    if (!warned) {
        warned = 1;
        fastfive_log("[stream] all %d stream slots in use; text written to a new stream is lost\n", MAX_STREAM);
    }
    return NULL;
}

static void stream_register(const void *ios_base)
{
    struct stream *s = stream_find(ios_base);
    if (s) {
        s->len = 0;
        s->center = (uint32_t)(uintptr_t)ios_base;
        if (s->buf)
            s->buf[0] = 0;
        return;
    }
    stream_create(ios_base);
}

static void stream_free(const void *p)
{
    struct stream *s = stream_find(p);
    if (s) {
        free(s->buf);
        s->buf = NULL;
    }
}

static void *g_vt_stringbuf[24];

static void gsb_sync(const void *p, const struct stream *s)
{
    uint32_t vt = FASTFIVE_STRINGBUF_VTABLE_SLOT ? *(const uint32_t *)(uintptr_t)FASTFIVE_STRINGBUF_VTABLE_SLOT : 0;
    if (vt)
        vt += 8;
    uint32_t vs = (uint32_t)(uintptr_t)g_vt_stringbuf + 8;
    uint32_t *q = (uint32_t *)(uintptr_t)p, *sb = NULL;
    if ((vt && q[0] == vt) || q[0] == vs)
        sb = q;
    else if ((vt && q[1] == vt) || q[1] == vs)
        sb = q + 1;
    if (!sb)
        return;
    uint32_t b = (uint32_t)(uintptr_t)s->buf, e = b + (uint32_t)s->len;
    sb[1] = b; sb[2] = b; sb[3] = e;
    sb[4] = b; sb[5] = e; sb[6] = e;
}

static void stream_append(const void *p, const char *d, size_t n)
{
    struct stream *s = stream_find(p);
    if (!s)
        s = stream_create(p);
    if (!s || !d || !n)
        return;
    if (s->len + n + 1 > s->cap) {
        size_t nc = s->cap * 2;
        while (nc < s->len + n + 1)
            nc *= 2;
        char *nb = realloc(s->buf, nc);
        if (!nb)
            return;
        s->buf = nb;
        s->cap = nc;
    }
    memcpy(s->buf + s->len, d, n);
    s->len += n;
    s->buf[s->len] = 0;
    gsb_sync(p, s);
}

static void append_locked(const void *p, const char *d, size_t n) { LOCK(); stream_append(p, d, n); UNLOCK(); }

static void ios_base_ctor(void *self) { LOCK(); stream_register(self); UNLOCK(); }
static void stream_dtor(void *self)   { LOCK(); stream_free(self); UNLOCK(); }
static void stream_noop(void *self)   { (void)self; }

static void *ls_int(void *os, int v)        { char t[32]; int n = snprintf(t, sizeof t, "%d", v); append_locked(os, t, n); return os; }
static void *ls_ulong(void *os, uint32_t v) { char t[32]; int n = snprintf(t, sizeof t, "%u", v); append_locked(os, t, n); return os; }
static void *ls_float(void *os, float v)    { char t[48]; int n = snprintf(t, sizeof t, "%g", (double)v); append_locked(os, t, n); return os; }
static void *ls_cstr(void *os, const char *s) { if (s) append_locked(os, s, strlen(s)); return os; }
static void *ostream_insert(void *os, const char *s, int n) { if (s && n > 0) append_locked(os, s, (size_t)n); return os; }

extern void fastfive_oss_str(void);

char *oss_str_impl(void *self)
{
    LOCK();
    struct stream *s = stream_find(self);
    char *r = fastfive_std_string_new(s ? s->buf : "", s ? (uint32_t)s->len : 0);
    UNLOCK();
    return r;
}

extern uint32_t *fastfive_std_wstring_new(const uint32_t *s, uint32_t len);
extern void fastfive_woss_str(void);

static void w_append(const void *os, const char *ascii)
{
    uint32_t tmp[64];
    size_t n = 0;
    while (ascii[n] && n < 64) {
        tmp[n] = (unsigned char)ascii[n];
        n++;
    }
    append_locked(os, (const char *)tmp, n * 4);
}
static void *wss_ctor(void *self, int mode) { (void)mode; LOCK(); stream_register(self); UNLOCK(); return self; }
static void *wls_cstr(void *os, const uint32_t *s)
{
    size_t n = 0;
    if (s)
        while (s[n])
            n++;
    if (n)
        append_locked(os, (const char *)s, n * 4);
    return os;
}
static void *wls_int(void *os, int v) { char t[32]; snprintf(t, sizeof t, "%d", v); w_append(os, t); return os; }
static void *wls_float(void *os, float v) { char t[48]; snprintf(t, sizeof t, "%g", (double)v); w_append(os, t); return os; }
static void *w_endl(void *os) { w_append(os, "\n"); return os; }
static void *wls_manip(void *os, void *(*pf)(void *)) { return pf ? pf(os) : os; }

uint32_t *woss_str_impl(void *self)
{
    LOCK();
    struct stream *s = stream_find(self);
    uint32_t *r = fastfive_std_wstring_new(s ? (const uint32_t *)s->buf : NULL, s ? (uint32_t)(s->len / 4) : 0);
    UNLOCK();
    return r;
}

static void *ls_double(void *os, double v) { char t[64]; int n = snprintf(t, sizeof t, "%g", v); append_locked(os, t, n); return os; }
static void *os_write(void *os, const char *s, int n);
static void *os_flush(void *os) { return os; }

#define MAX_FSTREAM 8
#define FSTREAM_SPAN 0x2a0
static struct { uint32_t base; FILE *f; } g_fs[MAX_FSTREAM];

static int fs_slot(const void *p)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    for (int i = 0; i < MAX_FSTREAM; i++)
        if (g_fs[i].base && a >= g_fs[i].base && a < g_fs[i].base + FSTREAM_SPAN)
            return i;
    return -1;
}
static FILE *fs_file(const void *p)
{
    LOCK();
    int i = fs_slot(p);
    FILE *f = i >= 0 ? g_fs[i].f : NULL;
    UNLOCK();
    return f;
}
static void *fs_ctor(void *self)
{
    LOCK();
    int i = fs_slot(self);
    if (i < 0)
        for (i = 0; i < MAX_FSTREAM && g_fs[i].base; i++)
            ;
    if (i < MAX_FSTREAM) {
        g_fs[i].base = (uint32_t)(uintptr_t)self;
        g_fs[i].f = NULL;
    }
    UNLOCK();
    return self;
}
static void fs_close(void *self)
{
    LOCK();
    int i = fs_slot(self);
    if (i >= 0 && g_fs[i].f) {
        fclose(g_fs[i].f);
        g_fs[i].f = NULL;
    }
    UNLOCK();
}
static void fs_dtor(void *self)
{
    fs_close(self);
    LOCK();
    int i = fs_slot(self);
    if (i >= 0)
        g_fs[i].base = 0;
    UNLOCK();
}
static void fs_open(void *self, const char *path, int mode)
{
    const char *m = (mode & 8) && (mode & 16) ? ((mode & 32) ? "w+b" : "r+b")
                  : (mode & 16) ? ((mode & 1) ? "ab" : "wb") : "rb";
    extern FILE *fastfive_fopen_game(const char *path, const char *mode);
    FILE *f = fastfive_fopen_game(path, m);
    if (!f && (mode & 16) && !(mode & 32) && (mode & 8))
        f = fastfive_fopen_game(path, "w+b");
    LOCK();
    int i = fs_slot(self);
    if (i >= 0) {
        if (g_fs[i].f)
            fclose(g_fs[i].f);
        g_fs[i].f = f;
    } else if (f)
        fclose(f);
    UNLOCK();
}
static void *fs_open_m(void *self, const char *path, int mode) { fs_ctor(self); fs_open(self, path, mode); return self; }
static int fs_is_open(void *self) { return fs_file(self) != NULL; }
static void *if_ctor(void *self, const char *path, int mode) { fs_ctor(self); fs_open(self, path, mode | 8); return self; }

static void *is_read(void *is, char *buf, int n)
{
    FILE *f = fs_file(is);
    if (f && buf && n > 0)
        fread(buf, 1, (size_t)n, f);
    return is;
}
static void *is_seekg(void *is, long long off, int dir)
{
    FILE *f = fs_file(is);
    if (f)
        _fseeki64(f, off, dir == 2 ? SEEK_END : dir == 1 ? SEEK_CUR : SEEK_SET);
    return is;
}
void *tellg_impl(void *sret, void *is)
{
    FILE *f = fs_file(is);
    long long pos = f ? _ftelli64(f) : -1;
    memset(sret, 0, 136);
    memcpy(sret, &pos, 8);
    return sret;
}
extern void fastfive_tellg(void);

static void *os_write(void *os, const char *s, int n)
{
    FILE *f = fs_file(os);
    if (f) {
        if (s && n > 0)
            fwrite(s, 1, (size_t)n, f);
    } else if (s && n > 0)
        append_locked(os, s, (size_t)n);
    return os;
}

static void cxa_fatal(void)
{
    fastfive_log("\n[shim] C++ exception handling reached (__cxa_begin_catch/rethrow) -- stopping\n");
    fastfive_fatal(9, "The game stopped on a C++ error (an exception nothing caught).");
}
static void ios_init_dtor(void *self) { (void)self; }

static struct { char tag[16]; } g_nothrow;
static void *g_vt_vmi_class_type_info[8];
static uint32_t g_cfstring_class[16];

#define OSS_VBASE 0x2c

static uint32_t g_ti_dummy[4];

static void *vt_noop(void *self) { (void)self; return NULL; }
static int vt_zero(void) { return 0; }
static int vt_eof(void) { return -1; }
static int sb_overflow(void *sb, int c)
{
    if (c != -1) {
        char ch = (char)c;
        append_locked(sb, &ch, 1);
    }
    return c == -1 ? 0 : c;
}
static int sb_xsputn(void *sb, const char *s, int n) { if (s && n > 0) append_locked(sb, s, (size_t)n); return n; }

#define STREAMBUF_SLOTS(d1, d0) (void *)(d1), (void *)(d0), (void *)vt_noop, (void *)vt_noop, \
    (void *)vt_eof, (void *)vt_eof, (void *)vt_zero, (void *)vt_zero, (void *)vt_zero, (void *)vt_eof, \
    (void *)vt_eof, (void *)vt_eof, (void *)sb_xsputn, (void *)sb_overflow

static void *g_vt_streambuf[24] = {0, g_ti_dummy, STREAMBUF_SLOTS(vt_noop, vt_noop)};
static void *g_vt_stringbuf[24] = {0, g_ti_dummy, STREAMBUF_SLOTS(vt_noop, vt_noop)};
static void *g_vt_basic_ios[8] = {0, g_ti_dummy, (void *)vt_noop, (void *)vt_noop};
static void *g_vt_ostringstream[16] = {
    (void *)OSS_VBASE, 0, g_ti_dummy, (void *)stream_dtor, (void *)stream_dtor,
    0, (void *)-OSS_VBASE, g_ti_dummy, (void *)stream_dtor, (void *)stream_dtor};
static void *g_ctvt_ostream[16] = {
    (void *)OSS_VBASE, 0, g_ti_dummy, (void *)stream_dtor, (void *)stream_dtor,
    0, (void *)-OSS_VBASE, g_ti_dummy, (void *)stream_dtor, (void *)stream_dtor};
static void *g_tt_ostringstream[8] = {
    &g_vt_ostringstream[3], &g_ctvt_ostream[3], &g_ctvt_ostream[8], &g_vt_ostringstream[8]};

static void sb_m_sync(void *sb, char *base, uint32_t i, uint32_t o)
{
    (void)i;
    (void)o;
    LOCK();
    struct stream *s = stream_find(sb);
    if (s && s->buf) {
        uint32_t n = base ? *(const uint32_t *)(base - 12) : 0;
        if (n + 1 > s->cap) {
            char *nb = realloc(s->buf, n + 1);
            if (nb) {
                s->buf = nb;
                s->cap = n + 1;
            } else
                n = 0;
        }
        if (n)
            memcpy(s->buf, base, n);
        s->len = n;
        s->buf[n] = 0;
        gsb_sync(sb, s);
    }
    UNLOCK();
}
static void *g_vt_class_type_info[8];
static void *g_vt_si_class_type_info[8];

const host_symbol fastfive_host_symbols_stream[] = {
    FN("__ZNSt8ios_baseC2Ev", ios_base_ctor),
    FN("__ZNSt8ios_baseD2Ev", stream_dtor),
    FN("__ZNSt9basic_iosIcSt11char_traitsIcEE4initEPSt15basic_streambufIcS1_E", stream_noop),
    FN("__ZNSt15basic_stringbufIcSt11char_traitsIcESaIcEE7_M_syncEPcmm", sb_m_sync),
    FN("__ZNSt18basic_stringstreamIcSt11char_traitsIcESaIcEEC1ESt13_Ios_Openmode", stream_noop),
    FN("__ZNSt18basic_stringstreamIcSt11char_traitsIcESaIcEED1Ev", stream_dtor),
    FN("__ZNSt6localeC1Ev", stream_noop),
    FN("__ZNSt6localeD1Ev", stream_noop),
    FN("__ZNSdD0Ev", stream_dtor),
    FN("__ZNSdD1Ev", stream_dtor),
    FN("__ZNSiD0Ev", stream_dtor),
    FN("__ZNSiD1Ev", stream_dtor),
    FN("__ZNSoD0Ev", stream_dtor),
    FN("__ZNSoD1Ev", stream_dtor),
    FN("__ZThn8_NSdD0Ev", stream_dtor),
    FN("__ZThn8_NSdD1Ev", stream_dtor),
    FN("__ZTv0_n12_NSdD0Ev", stream_dtor),
    FN("__ZTv0_n12_NSdD1Ev", stream_dtor),
    FN("__ZTv0_n12_NSiD0Ev", stream_dtor),
    FN("__ZTv0_n12_NSiD1Ev", stream_dtor),
    FN("__ZTv0_n12_NSoD0Ev", stream_dtor),
    FN("__ZTv0_n12_NSoD1Ev", stream_dtor),

    FN("__ZNSt15basic_streambufIcSt11char_traitsIcEE4syncEv", stream_noop),
    FN("__ZNSt15basic_streambufIcSt11char_traitsIcEE5imbueERKSt6locale", stream_noop),
    FN("__ZNSt15basic_streambufIcSt11char_traitsIcEE5uflowEv", stream_noop),
    FN("__ZNSt15basic_streambufIcSt11char_traitsIcEE6xsgetnEPci", stream_noop),
    FN("__ZNSt15basic_streambufIcSt11char_traitsIcEE6xsputnEPKci", ostream_insert),

    FN("__ZNSolsEi", ls_int),
    FN("__ZNSolsEf", ls_float),
    FN("__ZNSo9_M_insertImEERSoT_", ls_ulong),
    FN("__ZSt16__ostream_insertIcSt11char_traitsIcEERSt13basic_ostreamIT_T0_ES6_PKS3_i", ostream_insert),
    FN("__ZStlsISt11char_traitsIcEERSt13basic_ostreamIcT_ES5_PKc", ls_cstr),

    FN("__ZNKSt18basic_stringstreamIcSt11char_traitsIcESaIcEE3strEv", fastfive_oss_str),

    FN("__ZNSt18basic_stringstreamIwSt11char_traitsIwESaIwEEC1ESt13_Ios_Openmode", wss_ctor),
    FN("__ZNSt18basic_stringstreamIwSt11char_traitsIwESaIwEED1Ev", stream_dtor),
    FN("__ZNKSt18basic_stringstreamIwSt11char_traitsIwESaIwEE3strEv", fastfive_woss_str),
    FN("__ZStlsIwSt11char_traitsIwEERSt13basic_ostreamIT_T0_ES6_PKS3_", wls_cstr),
    FN("__ZNSt13basic_ostreamIwSt11char_traitsIwEElsEi", wls_int),
    FN("__ZNSt13basic_ostreamIwSt11char_traitsIwEElsEf", wls_float),
    FN("__ZNSt13basic_ostreamIwSt11char_traitsIwEElsEPFRS2_S3_E", wls_manip),
    FN("__ZSt4endlIwSt11char_traitsIwEERSt13basic_ostreamIT_T0_ES6_", w_endl),

    FN("__ZNSo9_M_insertIdEERSoT_", ls_double),
    FN("__ZNSo5writeEPKci", os_write),
    FN("__ZNSo5flushEv", os_flush),
    FN("__ZNSt13basic_fstreamIcSt11char_traitsIcEEC1Ev", fs_ctor),
    FN("__ZNSt13basic_fstreamIcSt11char_traitsIcEED1Ev", fs_dtor),
    FN("__ZNSt13basic_fstreamIcSt11char_traitsIcEE4openEPKcSt13_Ios_Openmode", fs_open_m),
    FN("__ZNSt13basic_fstreamIcSt11char_traitsIcEE5closeEv", fs_close),
    FN("__ZNKSt13basic_filebufIcSt11char_traitsIcEE7is_openEv", fs_is_open),
    FN("__ZNSt14basic_ifstreamIcSt11char_traitsIcEEC1EPKcSt13_Ios_Openmode", if_ctor),
    FN("__ZNSt14basic_ifstreamIcSt11char_traitsIcEED1Ev", fs_dtor),
    FN("__ZNSt14basic_ifstreamIcSt11char_traitsIcEE5closeEv", fs_close),
    FN("__ZNSt14basic_ifstreamIcSt11char_traitsIcEE7is_openEv", fs_is_open),
    FN("__ZNSi4readEPci", is_read),
    FN("__ZNSi5seekgExSt12_Ios_Seekdir", is_seekg),
    FN("__ZNSi5tellgEv", fastfive_tellg),

    FN("___cxa_begin_catch", cxa_fatal),
    FN("___cxa_end_catch", cxa_fatal),
    FN("___cxa_rethrow", cxa_fatal),
    FN("___cxa_call_unexpected", cxa_fatal),
    FN("___gxx_personality_v0", cxa_fatal),
    FN("__ZNSt8ios_base4InitD1Ev", ios_init_dtor),
    FN("__ZSt7nothrow", &g_nothrow),
    FN("__ZTVN10__cxxabiv121__vmi_class_type_infoE", g_vt_vmi_class_type_info),
    FN("___CFConstantStringClassReference", g_cfstring_class),

    FN("__ZTVSt15basic_streambufIcSt11char_traitsIcEE", g_vt_streambuf),
    FN("__ZTVSt15basic_stringbufIcSt11char_traitsIcESaIcEE", g_vt_stringbuf),
    FN("__ZTVSt19basic_ostringstreamIcSt11char_traitsIcESaIcEE", g_vt_ostringstream),
    FN("__ZTVSt9basic_iosIcSt11char_traitsIcEE", g_vt_basic_ios),
    FN("__ZTTSt19basic_ostringstreamIcSt11char_traitsIcESaIcEE", g_tt_ostringstream),
    FN("__ZTVN10__cxxabiv117__class_type_infoE", g_vt_class_type_info),
    FN("__ZTVN10__cxxabiv120__si_class_type_infoE", g_vt_si_class_type_info),

    {NULL, NULL},
};
