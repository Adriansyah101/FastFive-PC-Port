#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#ifndef _WIN32
#include <dirent.h>
#include <SDL3/SDL_clipboard.h>
#endif

#include "layout.h"
#include "log.h"
#include "shims.h"

typedef void *(*msg_t)(void *, const char *, ...);
static msg_t msg_send = (msg_t)(void *)fastfive_objc_msgSend;
#define MSG msg_send

struct fnd_method { const char *cls, *sel; void *imp; };

static void *f_zero(void *self, const char *sel, ...) { (void)self; (void)sel; return NULL; }
static void *f_yes(void *self, const char *sel, ...) { (void)self; (void)sel; return (void *)1; }
static void *f_self(void *self, const char *sel, ...) { (void)sel; return self; }

static const char *cstr(const void *o) { return fastfive_nsstring_cstr(o); }

static void *new_string(const char *cls, const char *s)
{
    void *o = fastfive_objc_new_instance(cls);
    if (o)
        ((char **)o)[1] = _strdup(s ? s : "");
    return o;
}

static void *s_appendingFormat(void *self, const char *sel, void *fmt, ...)
{
    (void)sel;
    char out[4096];
    va_list ap;
    va_start(ap, fmt);
    fastfive_nsformat(out, sizeof out, cstr(fmt), ap);
    va_end(ap);
    const char *a = cstr(self);
    size_t la = a ? strlen(a) : 0, lb = strlen(out);
    char *buf = malloc(la + lb + 1);
    memcpy(buf, a ? a : "", la);
    memcpy(buf + la, out, lb + 1);
    void *r = new_string("NSString", buf);
    free(buf);
    return r;
}
static void ms_set(void *self, const char *s)
{
    char *old = ((char **)self)[1];
    ((char **)self)[1] = _strdup(s ? s : "");
    if (old && !fastfive_objc_is_cfstring(self))
        free(old);
}
static void ms_cat(void *self, const char *add)
{
    const char *a = cstr(self);
    size_t la = a ? strlen(a) : 0, lb = add ? strlen(add) : 0;
    char *buf = malloc(la + lb + 1);
    memcpy(buf, a ? a : "", la);
    memcpy(buf + la, add ? add : "", lb);
    buf[la + lb] = 0;
    ms_set(self, buf);
    free(buf);
}
static void *ms_appendFormat(void *self, const char *sel, void *fmt, ...)
{
    (void)sel;
    char out[4096];
    va_list ap;
    va_start(ap, fmt);
    fastfive_nsformat(out, sizeof out, cstr(fmt), ap);
    va_end(ap);
    ms_cat(self, out);
    return NULL;
}
static void *ms_appendString(void *self, const char *sel, void *s) { (void)sel; ms_cat(self, cstr(s)); return NULL; }
static void *ms_setString(void *self, const char *sel, void *s) { (void)sel; ms_set(self, cstr(s)); return NULL; }
static void *ms_stringWithCapacity(void *cls, const char *sel, uint32_t n) { (void)cls; (void)sel; (void)n; return new_string("NSMutableString", ""); }
static void *s_string(void *cls, const char *sel, ...) { (void)sel; return new_string(strcmp((const char *)cls, "NSMutableString") ? "NSString" : "NSMutableString", ""); }
static void *s_init(void *self, const char *sel, ...) { (void)sel; if (!((char **)self)[1]) ((char **)self)[1] = _strdup(""); return self; }

static void *s_components(void *self, const char *sel, void *sep)
{
    (void)sel;
    const char *s = cstr(self), *p = cstr(sep);
    void *tmp[256];
    uint32_t n = 0;
    if (s && p && *p) {
        size_t pl = strlen(p);
        const char *start = s;
        for (;;) {
            const char *hit = strstr(start, p);
            size_t l = hit ? (size_t)(hit - start) : strlen(start);
            char *piece = malloc(l + 1);
            memcpy(piece, start, l);
            piece[l] = 0;
            if (n < 256)
                tmp[n++] = new_string("NSString", piece);
            free(piece);
            if (!hit)
                break;
            start = hit + pl;
        }
    } else if (s)
        tmp[n++] = new_string("NSString", s);
    extern void *fastfive_make_nsarray(void *const *elems, uint32_t n);
    return fastfive_make_nsarray(tmp, n);
}
static void *s_initWithBytes(void *self, const char *sel, const void *b, uint32_t len, uint32_t enc)
{
    (void)sel;
    (void)enc;
    char *s = malloc(len + 1);
    if (b && len)
        memcpy(s, b, len);
    s[len] = 0;
    ((char **)self)[1] = s;
    return self;
}
static void *s_initWithData(void *self, const char *sel, void *data, uint32_t enc)
{
    const uint8_t *b = data ? ((uint8_t **)data)[1] : NULL;
    uint32_t len = data ? ((uint32_t *)data)[2] : 0;
    return s_initWithBytes(self, sel, b, len, enc);
}
static void *s_withContentsOfFile(void *cls, const char *sel, void *path, uint32_t enc, void **err)
{
    (void)cls; (void)sel; (void)enc;
    (void)err;
    const char *p = cstr(path);
    FILE *f = p ? fopen(p, "rb") : NULL;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(n > 0 ? n + 1 : 1);
    size_t got = n > 0 ? fread(buf, 1, (size_t)n, f) : 0;
    buf[got] = 0;
    fclose(f);
    void *r = new_string("NSString", buf);
    free(buf);
    return r;
}
static void *s_dataUsingEncoding(void *self, const char *sel, uint32_t enc, ...)
{
    (void)sel;
    (void)enc;
    const char *s = cstr(self);
    extern void *fastfive_make_nsdata(const void *b, uint32_t n);
    return fastfive_make_nsdata(s, s ? (uint32_t)strlen(s) : 0);
}
static void *s_lowercase(void *self, const char *sel, ...)
{
    (void)sel;
    char *t = _strdup(cstr(self) ? cstr(self) : "");
    for (char *p = t; *p; p++)
        if (*p >= 'A' && *p <= 'Z')
            *p += 32;
    void *r = new_string("NSString", t);
    free(t);
    return r;
}
static void *s_lastPathComponent(void *self, const char *sel, ...)
{
    (void)sel;
    const char *s = cstr(self), *b = s;
    for (const char *p = s; p && *p; p++)
        if (*p == '/' || *p == '\\')
            b = p + 1;
    return new_string("NSString", b ? b : "");
}
static void *s_deletingLastPathComponent(void *self, const char *sel, ...)
{
    (void)sel;
    char *t = _strdup(cstr(self) ? cstr(self) : "");
    char *slash = NULL;
    for (char *p = t; *p; p++)
        if (*p == '/' || *p == '\\')
            slash = p;
    if (slash)
        *slash = 0;
    else
        *t = 0;
    void *r = new_string("NSString", t);
    free(t);
    return r;
}
static void *s_pathExtension(void *self, const char *sel, ...)
{
    (void)sel;
    const char *s = cstr(self), *dot = s ? strrchr(s, '.') : NULL;
    return new_string("NSString", dot ? dot + 1 : "");
}
static void *s_description(void *self, const char *sel, ...) { (void)sel; return self; }
static float s_floatValue(void *self, const char *sel, ...) { (void)sel; return cstr(self) ? (float)atof(cstr(self)) : 0.0f; }
static double s_doubleValue(void *self, const char *sel, ...) { (void)sel; return cstr(self) ? atof(cstr(self)) : 0.0; }
static void *s_boolValue(void *self, const char *sel, ...)
{
    (void)sel;
    const char *s = cstr(self);
    return (void *)(uintptr_t)(s && (*s == 'Y' || *s == 'y' || *s == 'T' || *s == 't' || (*s >= '1' && *s <= '9')));
}
static void *s_hash(void *self, const char *sel, ...)
{
    (void)sel;
    uint32_t h = 5381;
    for (const char *s = cstr(self); s && *s; s++)
        h = h * 33 + (unsigned char)*s;
    return (void *)(uintptr_t)h;
}
static void *s_compare(void *self, const char *sel, void *o)
{
    (void)sel;
    const char *a = cstr(self), *b = cstr(o);
    int r = strcmp(a ? a : "", b ? b : "");
    return (void *)(intptr_t)(r < 0 ? -1 : r > 0);
}

static void *data_new(const char *cls, const void *b, uint32_t n)
{
    void *d = fastfive_objc_new_instance(cls);
    if (d) {
        uint8_t *buf = malloc(n ? n : 1);
        if (b && n)
            memcpy(buf, b, n);
        ((uint8_t **)d)[1] = buf;
        ((uint32_t *)d)[2] = n;
        ((uint32_t *)d)[3] = n;
    }
    return d;
}
void *fastfive_make_nsdata(const void *b, uint32_t n) { return data_new("NSData", b, n); }

static void d_reserve(void *d, uint32_t n)
{
    uint32_t cap = ((uint32_t *)d)[3];
    if (n <= cap && ((uint8_t **)d)[1])
        return;
    uint32_t nc = cap ? cap : 64;
    while (nc < n)
        nc *= 2;
    uint8_t *b = realloc(((uint8_t **)d)[1], nc);
    if (!b)
        return;
    if (nc > cap)
        memset(b + cap, 0, nc - cap);
    ((uint8_t **)d)[1] = b;
    ((uint32_t *)d)[3] = nc;
}
static void *d_init(void *self, const char *sel, ...) { (void)sel; d_reserve(self, 0); return self; }
static void *d_bytes(void *self, const char *sel, ...) { (void)sel; return self ? ((void **)self)[1] : NULL; }
static void *d_length(void *self, const char *sel, ...) { (void)sel; return self ? (void *)(uintptr_t)((uint32_t *)self)[2] : NULL; }
static void *d_setLength(void *self, const char *sel, uint32_t n)
{
    (void)sel;
    d_reserve(self, n);
    uint32_t old = ((uint32_t *)self)[2];
    if (n > old)
        memset(((uint8_t **)self)[1] + old, 0, n - old);
    ((uint32_t *)self)[2] = n;
    return NULL;
}
static void *d_appendBytes(void *self, const char *sel, const void *b, uint32_t n)
{
    (void)sel;
    uint32_t l = ((uint32_t *)self)[2];
    d_reserve(self, l + n);
    if (b && n)
        memcpy(((uint8_t **)self)[1] + l, b, n);
    ((uint32_t *)self)[2] = l + n;
    return NULL;
}
static void *d_appendData(void *self, const char *sel, void *o)
{
    if (!o)
        return NULL;
    return d_appendBytes(self, sel, ((void **)o)[1], ((uint32_t *)o)[2]);
}
static void *d_withBytes(void *cls, const char *sel, const void *b, uint32_t n, ...)
{
    (void)sel;
    return data_new(strcmp((const char *)cls, "NSMutableData") ? "NSData" : "NSMutableData", b, n);
}
static void *d_withLength(void *cls, const char *sel, uint32_t n)
{
    void *d = d_withBytes(cls, sel, NULL, 0);
    d_setLength(d, sel, n);
    return d;
}
static void *d_data(void *cls, const char *sel, ...) { return d_withBytes(cls, sel, NULL, 0); }
static void *d_isEqual(void *self, const char *sel, void *o)
{
    (void)sel;
    if (!self || !o)
        return (void *)(uintptr_t)(self == o);
    uint32_t a = ((uint32_t *)self)[2], b = ((uint32_t *)o)[2];
    return (void *)(uintptr_t)(a == b && !memcmp(((void **)self)[1], ((void **)o)[1], a));
}
static void *d_writeToFile(void *self, const char *sel, void *path, int atomically)
{
    (void)sel; (void)atomically;
    const char *p = cstr(path);
    FILE *f = p ? fopen(p, "wb") : NULL;
    if (!f)
        return NULL;
    fwrite(((void **)self)[1], 1, ((uint32_t *)self)[2], f);
    fclose(f);
    return (void *)1;
}
static void *d_withContentsOfFile(void *cls, const char *sel, void *path, ...)
{
    (void)cls; (void)sel;
    const char *p = cstr(path);
    FILE *f = p ? fopen(p, "rb") : NULL;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *d = fastfive_make_nsdata(NULL, 0);
    d_setLength(d, NULL, n > 0 ? (uint32_t)n : 0);
    if (n > 0)
        fread(((void **)d)[1], 1, (size_t)n, f);
    fclose(f);
    return d;
}

static void *array_new(const char *cls, void *const *elems, uint32_t n)
{
    void *a = fastfive_objc_new_instance(cls);
    if (!a)
        return NULL;
    void **buf = malloc((n ? n : 1) * sizeof(void *));
    if (n)
        memcpy(buf, elems, n * sizeof(void *));
    ((uint32_t *)a)[1] = n;
    ((void **)a)[2] = buf;
    ((uint32_t *)a)[3] = n ? n : 1;
    return a;
}
void *fastfive_make_nsarray(void *const *elems, uint32_t n) { return array_new("NSArray", elems, n); }
static void *a_arrayWithObject(void *cls, const char *sel, void *o) { (void)cls; (void)sel; return fastfive_make_nsarray(&o, o ? 1 : 0); }
static void *a_array(void *cls, const char *sel, ...)
{
    (void)sel;
    return array_new(strcmp((const char *)cls, "NSMutableArray") ? "NSArray" : "NSMutableArray", NULL, 0);
}
static void *a_init(void *self, const char *sel, ...)
{
    (void)sel;
    if (!((void **)self)[2]) {
        ((void **)self)[2] = malloc(4 * sizeof(void *));
        ((uint32_t *)self)[3] = 4;
    }
    return self;
}
static void *a_addObject(void *self, const char *sel, void *o)
{
    a_init(self, sel);
    uint32_t n = ((uint32_t *)self)[1], cap = ((uint32_t *)self)[3];
    if (n == cap) {
        cap = cap ? cap * 2 : 4;
        void **b = realloc(((void **)self)[2], cap * sizeof(void *));
        if (!b)
            return NULL;
        ((void **)self)[2] = b;
        ((uint32_t *)self)[3] = cap;
    }
    ((void **)((void **)self)[2])[n] = o;
    ((uint32_t *)self)[1] = n + 1;
    return NULL;
}
static void *a_removeAll(void *self, const char *sel, ...) { (void)sel; ((uint32_t *)self)[1] = 0; return NULL; }
static void *a_containsObject(void *self, const char *sel, void *o)
{
    (void)sel;
    uint32_t n = ((uint32_t *)self)[1];
    void **b = ((void **)self)[2];
    for (uint32_t i = 0; i < n; i++)
        if (b[i] == o || (cstr(b[i]) && cstr(o) && !strcmp(cstr(b[i]), cstr(o))))
            return (void *)1;
    return NULL;
}
static void *a_objectEnumerator(void *self, const char *sel, ...)
{
    (void)sel;
    void *e = fastfive_objc_new_instance("NSEnumerator");
    if (e)
        ((void **)e)[1] = self;
    return e;
}
static void *e_nextObject(void *self, const char *sel, ...)
{
    (void)sel;
    void *a = ((void **)self)[1];
    uint32_t i = ((uint32_t *)self)[2];
    if (!a || i >= ((uint32_t *)a)[1])
        return NULL;
    ((uint32_t *)self)[2] = i + 1;
    return ((void **)((void **)a)[2])[i];
}
static unsigned long g_mutations;
static void *a_countByEnumerating(void *self, const char *sel, unsigned long *state, void **buf, unsigned long len)
{
    (void)sel;
    (void)buf;
    (void)len;
    if (!state || state[0])
        return NULL;
    state[0] = 1;
    state[1] = (unsigned long)(uintptr_t)((void **)self)[2];
    state[2] = (unsigned long)(uintptr_t)&g_mutations;
    return (void *)(uintptr_t)((uint32_t *)self)[1];
}

static int key_eq(const void *a, const void *b)
{
    if (a == b)
        return 1;
    const char *x = cstr(a), *y = cstr(b);
    return x && y && !strcmp(x, y);
}
static void *dict_new(const char *cls)
{
    void *d = fastfive_objc_new_instance(cls);
    return d;
}
static void *dc_dictionary(void *cls, const char *sel, ...)
{
    (void)sel;
    return dict_new(!strcmp((const char *)cls, "NSDictionary") ? "NSDictionary" : "NSMutableDictionary");
}
static void *dc_objectForKey(void *self, const char *sel, void *k)
{
    (void)sel;
    uint32_t n = ((uint32_t *)self)[1];
    void **keys = ((void **)self)[2], **vals = ((void **)self)[3];
    for (uint32_t i = 0; i < n; i++)
        if (key_eq(keys[i], k))
            return vals[i];
    return NULL;
}
static void *dc_setObject(void *self, const char *sel, void *v, void *k)
{
    (void)sel;
    uint32_t *w = self;
    void ***p = self;
    for (uint32_t i = 0; i < w[1]; i++)
        if (key_eq(p[2][i], k)) {
            p[3][i] = v;
            return NULL;
        }
    if (w[1] == w[4]) {
        uint32_t c = w[4] ? w[4] * 2 : 8;
        void **nk = realloc(p[2], c * sizeof(void *)), **nv = realloc(p[3], c * sizeof(void *));
        if (!nk || !nv)
            return NULL;
        p[2] = nk;
        p[3] = nv;
        w[4] = c;
    }
    p[2][w[1]] = k;
    p[3][w[1]] = v;
    w[1]++;
    return NULL;
}
static void *dc_count(void *self, const char *sel, ...) { (void)sel; return (void *)(uintptr_t)((uint32_t *)self)[1]; }

static void *o_performSelector(void *self, const char *sel, const char *s, ...)
{
    (void)sel;
    return s ? MSG(self, s) : NULL;
}
static void *o_performSelectorWith(void *self, const char *sel, const char *s, void *a)
{
    (void)sel;
    return s ? MSG(self, s, a) : NULL;
}
static void *o_performSelectorWith2(void *self, const char *sel, const char *s, void *a, void *b)
{
    (void)sel;
    return s ? MSG(self, s, a, b) : NULL;
}
static void *o_isKindOfClass(void *self, const char *sel, const char *cls)
{
    (void)sel;
    const char *n = fastfive_objc_instance_class_name(self);
    if (!n && fastfive_objc_is_cfstring(self))
        n = "NSString";
    return (void *)(uintptr_t)(n && cls && !strcmp(n, cls));
}
static void *o_respondsToSelector(void *self, const char *sel, const char *s) { (void)sel; return (void *)(uintptr_t)fastfive_objc_responds(self, s); }
static void *o_class(void *self, const char *sel, ...)
{
    (void)sel;
    const char *n = fastfive_objc_instance_class_name(self);
    return (void *)n;
}
static void *o_copy(void *self, const char *sel, ...) { (void)sel; return self; }

static uint32_t g_presentation;
static void *app_presentationOptions(void *self, const char *sel, ...) { (void)self; (void)sel; return (void *)(uintptr_t)g_presentation; }
static void *app_setPresentationOptions(void *self, const char *sel, uint32_t o) { (void)self; (void)sel; g_presentation = o; return NULL; }
static void *app_shared(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    extern void *fastfive_appkit_nsapp(void);
    return fastfive_appkit_nsapp();
}
static void *app_keyWindow(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    extern void *fastfive_objc_last_window;
    return fastfive_objc_last_window;
}

static void *ah_current(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    static void *h;
    if (!h)
        h = fastfive_objc_new_instance("NSAssertionHandler");
    return h;
}
static void *ah_failMethod(void *self, const char *sel, const char *method, void *obj, void *file, int line, void *fmt, ...)
{
    (void)self; (void)sel; (void)obj;
    char out[1024];
    va_list ap;
    va_start(ap, fmt);
    fastfive_nsformat(out, sizeof out, cstr(fmt), ap);
    va_end(ap);
    fastfive_log("[assert] %s (%s:%d): %s\n", method ? method : "?", cstr(file) ? cstr(file) : "?", line, out);
    return NULL;
}

static void *pb_general(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    static void *pb;
    if (!pb)
        pb = fastfive_objc_new_instance("NSPasteboard");
    return pb;
}
static void *pb_setString(void *self, const char *sel, void *s, void *type)
{
    (void)self; (void)sel; (void)type;
    const char *t = cstr(s);
#ifndef _WIN32
    return t && SDL_SetClipboardText(t) ? (void *)1 : NULL;
#else
    if (!t || !OpenClipboard(NULL))
        return NULL;
    EmptyClipboard();
    int n = MultiByteToWideChar(CP_UTF8, 0, t, -1, NULL, 0);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (size_t)n * 2);
    if (g) {
        MultiByteToWideChar(CP_UTF8, 0, t, -1, GlobalLock(g), n);
        GlobalUnlock(g);
        SetClipboardData(CF_UNICODETEXT, g);
    }
    CloseClipboard();
    return (void *)1;
#endif
}
static void *pb_stringForType(void *self, const char *sel, void *type)
{
    (void)self; (void)sel; (void)type;
    void *r = NULL;
#ifndef _WIN32
    char *u = SDL_GetClipboardText();
    if (u && *u)
        r = new_string("NSString", u);
    SDL_free(u);
    return r;
#else
    if (!OpenClipboard(NULL))
        return NULL;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *w = h ? GlobalLock(h) : NULL;
    if (w) {
        int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
        char *u = malloc(n > 0 ? n : 1);
        WideCharToMultiByte(CP_UTF8, 0, w, -1, u, n, NULL, NULL);
        r = new_string("NSString", u);
        free(u);
        GlobalUnlock(h);
    }
    CloseClipboard();
    return r;
#endif
}

static void *nc_notificationWithName(void *cls, const char *sel, void *name, void *obj)
{
    (void)cls;
    (void)sel;
    void *n = fastfive_objc_new_instance("NSNotification");
    if (n) {
        ((void **)n)[1] = obj;
        ((void **)n)[2] = name;
    }
    return n;
}
static void *n_name(void *self, const char *sel, ...) { (void)sel; return self ? ((void **)self)[2] : NULL; }
static void *rl_current(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    static void *rl;
    if (!rl)
        rl = fastfive_objc_new_instance("NSRunLoop");
    return rl;
}
static void *fm_currentDirectoryPath(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    char buf[MAX_PATH];
#ifdef _WIN32
    if (!GetCurrentDirectoryA(sizeof buf, buf))
#else
    if (!getcwd(buf, sizeof buf))
#endif
        buf[0] = 0;
    return new_string("NSString", buf);
}
static void *fm_directoryContents(void *self, const char *sel, void *path)
{
    (void)self;
    (void)sel;
    const char *p = cstr(path);
    void *tmp[512];
    uint32_t n = 0;
#ifndef _WIN32
    DIR *d = p ? opendir(p) : NULL;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && n < 512)
                tmp[n++] = new_string("NSString", e->d_name);
        closedir(d);
    }
#else
    if (p) {
        char pat[MAX_PATH + 4];
        snprintf(pat, sizeof pat, "%s\\*", p);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (strcmp(fd.cFileName, ".") && strcmp(fd.cFileName, "..") && n < 512)
                    tmp[n++] = new_string("NSString", fd.cFileName);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
    }
#endif
    return fastfive_make_nsarray(tmp, n);
}
static void *b_executablePath(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    const char *bp = fastfive_fnd_bundle_path();
    char path[1024];
    snprintf(path, sizeof path, "%s/Contents/MacOS/" FASTFIVE_GAME_NAME, bp ? bp : ".");
    return new_string("NSString", path);
}
static void *ws_openURL(void *self, const char *sel, void *url)
{
    (void)self;
    (void)sel;
    const char *u = url ? cstr(((void **)url)[1]) : NULL;
    fastfive_log("[appkit] openURL: %s (not opened: offline port)\n", u ? u : "?");
    return NULL;
}
static void *pf_getValues(void *self, const char *sel, int *vals, int attr, int screen)
{
    (void)self; (void)sel; (void)screen;
    if (vals)
        *vals = attr == 8 ? 32 : attr == 12 ? 24 : attr == 13 ? 8 : attr == 5 ? 1 : 0;
    return NULL;
}
static void *ctx_view(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    extern void *fastfive_objc_last_eaglview;
    return fastfive_objc_last_eaglview;
}
static void *gc_default(void *cls, const char *sel, ...) { (void)cls; (void)sel; return NULL; }
static void *img_named(void *cls, const char *sel, ...) { (void)cls; (void)sel; return fastfive_objc_new_instance("NSImage"); }
static void *cursor_init(void *self, const char *sel, ...) { (void)sel; return self; }

static const struct fnd_method g_cls2[] = {
    {"NSString", "string", (void *)s_string},
    {"NSString", "stringWithContentsOfFile:encoding:error:", (void *)s_withContentsOfFile},
    {"NSMutableString", "stringWithCapacity:", (void *)ms_stringWithCapacity},
    {"NSMutableString", "string", (void *)s_string},
    {"NSData", "dataWithBytes:length:", (void *)d_withBytes},
    {"NSData", "dataWithBytesNoCopy:length:freeWhenDone:", (void *)d_withBytes},
    {"NSData", "dataWithBytesNoCopy:length:", (void *)d_withBytes},
    {"NSData", "dataWithLength:", (void *)d_withLength},
    {"NSData", "data", (void *)d_data},
    {"NSData", "dataWithContentsOfFile:", (void *)d_withContentsOfFile},
    {"NSArray", "arrayWithObject:", (void *)a_arrayWithObject},
    {"NSArray", "array", (void *)a_array},
    {"NSDictionary", "dictionary", (void *)dc_dictionary},
    {"NSNotification", "notificationWithName:object:", (void *)nc_notificationWithName},
    {"NSRunLoop", "currentRunLoop", (void *)rl_current},
    {"NSRunLoop", "mainRunLoop", (void *)rl_current},
    {"NSApplication", "sharedApplication", (void *)app_shared},
    {"NSAssertionHandler", "currentHandler", (void *)ah_current},
    {"NSPasteboard", "generalPasteboard", (void *)pb_general},
    {"NSGarbageCollector", "defaultCollector", (void *)gc_default},
    {"NSImage", "imageNamed:", (void *)img_named},
    {NULL, NULL, NULL},
};

static const struct fnd_method g_inst2[] = {
    {"NSString", "stringByAppendingFormat:", (void *)s_appendingFormat},
    {"NSString", "componentsSeparatedByString:", (void *)s_components},
    {"NSString", "initWithBytes:length:encoding:", (void *)s_initWithBytes},
    {"NSString", "initWithData:encoding:", (void *)s_initWithData},
    {"NSString", "dataUsingEncoding:allowLossyConversion:", (void *)s_dataUsingEncoding},
    {"NSString", "dataUsingEncoding:", (void *)s_dataUsingEncoding},
    {"NSString", "lowercaseString", (void *)s_lowercase},
    {"NSString", "lastPathComponent", (void *)s_lastPathComponent},
    {"NSString", "stringByDeletingLastPathComponent", (void *)s_deletingLastPathComponent},
    {"NSString", "pathExtension", (void *)s_pathExtension},
    {"NSString", "description", (void *)s_description},
    {"NSString", "floatValue", (void *)s_floatValue},
    {"NSString", "doubleValue", (void *)s_doubleValue},
    {"NSString", "boolValue", (void *)s_boolValue},
    {"NSString", "hash", (void *)s_hash},
    {"NSString", "compare:", (void *)s_compare},
    {"NSString", "init", (void *)s_init},
    {"NSMutableString", "appendFormat:", (void *)ms_appendFormat},
    {"NSMutableString", "appendString:", (void *)ms_appendString},
    {"NSMutableString", "setString:", (void *)ms_setString},
    {"NSData", "init", (void *)d_init},
    {"NSData", "bytes", (void *)d_bytes},
    {"NSData", "mutableBytes", (void *)d_bytes},
    {"NSData", "length", (void *)d_length},
    {"NSData", "setLength:", (void *)d_setLength},
    {"NSData", "appendBytes:length:", (void *)d_appendBytes},
    {"NSData", "appendData:", (void *)d_appendData},
    {"NSData", "isEqualToData:", (void *)d_isEqual},
    {"NSData", "writeToFile:atomically:", (void *)d_writeToFile},
    {"NSArray", "init", (void *)a_init},
    {"NSArray", "addObject:", (void *)a_addObject},
    {"NSArray", "removeAllObjects", (void *)a_removeAll},
    {"NSArray", "containsObject:", (void *)a_containsObject},
    {"NSArray", "objectEnumerator", (void *)a_objectEnumerator},
    {"NSArray", "countByEnumeratingWithState:objects:count:", (void *)a_countByEnumerating},
    {"NSEnumerator", "nextObject", (void *)e_nextObject},
    {"NSDictionary", "objectForKey:", (void *)dc_objectForKey},
    {"NSDictionary", "setObject:forKey:", (void *)dc_setObject},
    {"NSDictionary", "setValue:forKey:", (void *)dc_setObject},
    {"NSDictionary", "count", (void *)dc_count},
    {"NSNotification", "name", (void *)n_name},
    {"NSObject", "performSelector:", (void *)o_performSelector},
    {"NSObject", "performSelector:withObject:", (void *)o_performSelectorWith},
    {"NSObject", "performSelector:withObject:withObject:", (void *)o_performSelectorWith2},
    {"NSObject", "isKindOfClass:", (void *)o_isKindOfClass},
    {"NSObject", "isMemberOfClass:", (void *)o_isKindOfClass},
    {"NSObject", "respondsToSelector:", (void *)o_respondsToSelector},
    {"NSObject", "class", (void *)o_class},
    {"NSObject", "copy", (void *)o_copy},
    {"NSObject", "mutableCopy", (void *)o_copy},
    {"NSObject", "isEqual:", (void *)NULL},
    {"NSApplication", "presentationOptions", (void *)app_presentationOptions},
    {"NSApplication", "currentSystemPresentationOptions", (void *)app_presentationOptions},
    {"NSApplication", "setPresentationOptions:", (void *)app_setPresentationOptions},
    {"NSApplication", "keyWindow", (void *)app_keyWindow},
    {"NSApplication", "mainWindow", (void *)app_keyWindow},
    {"NSApplication", "unhide", (void *)f_zero},
    {"NSApplication", "unhide:", (void *)f_zero},
    {"NSApplication", "hide:", (void *)f_zero},
    {"NSApplication", "hideOtherApplications:", (void *)f_zero},
    {"NSApplication", "setMainMenu:", (void *)f_zero},
    {"NSApplication", "setWindowsMenu:", (void *)f_zero},
    {"NSApplication", "updateWindows", (void *)f_zero},
    {"NSApplication", "requestUserAttention:", (void *)f_zero},
    {"NSAssertionHandler", "handleFailureInMethod:object:file:lineNumber:description:", (void *)ah_failMethod},
    {"NSPasteboard", "declareTypes:owner:", (void *)f_zero},
    {"NSPasteboard", "setString:forType:", (void *)pb_setString},
    {"NSPasteboard", "stringForType:", (void *)pb_stringForType},
    {"NSRunLoop", "getCFRunLoop", (void *)f_self},
    {"NSFileManager", "currentDirectoryPath", (void *)fm_currentDirectoryPath},
    {"NSFileManager", "directoryContentsAtPath:", (void *)fm_directoryContents},
    {"NSFileManager", "contentsOfDirectoryAtPath:error:", (void *)fm_directoryContents},
    {"NSBundle", "executablePath", (void *)b_executablePath},
    {"NSWorkspace", "openURL:", (void *)ws_openURL},
    {"NSOpenGLPixelFormat", "getValues:forAttribute:forVirtualScreen:", (void *)pf_getValues},
    {"NSOpenGLPixelFormat", "CGLPixelFormatObj", (void *)f_self},
    {"NSOpenGLContext", "view", (void *)ctx_view},
    {"NSWindow", "setLevel:", (void *)f_zero},
    {"NSWindow", "setHidesOnDeactivate:", (void *)f_zero},
    {"NSWindow", "setFrame:display:", (void *)f_zero},
    {"NSWindow", "setFrameOrigin:", (void *)f_zero},
    {"NSWindow", "orderOut:", (void *)f_zero},
    {"NSWindow", "setShowsResizeIndicator:", (void *)f_zero},
    {"NSWindow", "setContentMinSize:", (void *)f_zero},
    {"NSWindow", "setContentMaxSize:", (void *)f_zero},
    {"NSWindow", "setContentAspectRatio:", (void *)f_zero},
    {"NSWindow", "setReleasedWhenClosed:", (void *)f_zero},
    {"NSWindow", "deminiaturize:", (void *)f_zero},
    {"NSWindow", "screen", (void *)f_zero},
    {"NSView", "subviews", (void *)f_zero},
    {"NSView", "isHidden", (void *)f_zero},
    {"NSView", "superview", (void *)f_zero},
    {"NSView", "display", (void *)f_zero},
    {"NSView", "setWantsLayer:", (void *)f_zero},
    {"NSView", "updateTrackingAreas", (void *)f_zero},
    {"NSImage", "initWithContentsOfFile:", (void *)cursor_init},
    {"NSImage", "initWithSize:", (void *)cursor_init},
    {"NSCursor", "initWithImage:hotSpot:", (void *)cursor_init},
    {"NSCursor", "set", (void *)f_zero},
    {"NSCursor", "push", (void *)f_zero},
    {"NSCursor", "pop", (void *)f_zero},
    {"NSMenu", "addItem:", (void *)f_zero},
    {"NSMenuItem", "setEnabled:", (void *)f_zero},
    {"NSMenuItem", "setState:", (void *)f_zero},
    {"NSMenuItem", "setTitle:", (void *)f_zero},
    {"NSResponder", "mouseDown:", (void *)f_zero},
    {"NSResponder", "mouseUp:", (void *)f_zero},
    {"NSResponder", "mouseMoved:", (void *)f_zero},
    {"NSResponder", "mouseDragged:", (void *)f_zero},
    {"NSResponder", "mouseEntered:", (void *)f_zero},
    {"NSResponder", "mouseExited:", (void *)f_zero},
    {"NSResponder", "rightMouseDown:", (void *)f_zero},
    {"NSResponder", "rightMouseUp:", (void *)f_zero},
    {"NSResponder", "rightMouseDragged:", (void *)f_zero},
    {"NSResponder", "otherMouseDown:", (void *)f_zero},
    {"NSResponder", "otherMouseUp:", (void *)f_zero},
    {"NSResponder", "scrollWheel:", (void *)f_zero},
    {"NSResponder", "keyDown:", (void *)f_zero},
    {"NSResponder", "keyUp:", (void *)f_zero},
    {"NSResponder", "flagsChanged:", (void *)f_zero},
    {"NSResponder", "acceptsFirstResponder", (void *)f_zero},
    {"NSResponder", "becomeFirstResponder", (void *)f_yes},
    {"NSResponder", "resignFirstResponder", (void *)f_yes},
    {"NSObject", "setDelegate:", (void *)f_zero},
    {"NSObject", "autorelease", (void *)f_self},
    {"NSObject", "hash", (void *)f_self},
    {"NSObject", "isProxy", (void *)f_zero},
    {"NSObject", "zone", (void *)f_zero},
    {"NSObject", "retainCount", (void *)f_yes},
    {NULL, NULL, NULL},
};

static void *find(const struct fnd_method *t, const char *cls, const char *sel)
{
    for (; t->cls; t++)
        if (t->imp && !strcmp(t->cls, cls) && !strcmp(t->sel, sel))
            return t->imp;
    return NULL;
}
void *fastfive_fnd2_class_method(const char *cls, const char *sel) { return find(g_cls2, cls, sel); }
void *fastfive_fnd2_instance_method(const char *cls, const char *sel) { return find(g_inst2, cls, sel); }
