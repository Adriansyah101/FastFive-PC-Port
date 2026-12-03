#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"

#include "layout.h"
#include "log.h"
#include "p2p.h"
#include "shims.h"

#define NS_NOT_FOUND 0x7fffffff
#define NSSTR_TEXT   1
#define NSARR_COUNT  1
#define NSARR_ITEMS  2
#define NSNUM_VALUE  1
#define NSEV_X       1
#define NSEV_Y       2
#define NSEV_KEYCODE 4
#define NSEV_MODS    5
#define NSEV_CHARS   6
#define NSEV_TYPE    7
#define NS_KEY_DOWN  10

struct fnd_method {
    const char *cls;
    const char *sel;
    void *imp;
};

static void *make_nsstring(const char *cstr)
{
    void *o = fastfive_objc_new_instance("NSString");
    if (o)
        ((char **)o)[NSSTR_TEXT] = strdup(cstr ? cstr : "");
    return o;
}

void *fastfive_make_nsstring(const char *s) { return make_nsstring(s); }

static void *make_nsarray_n(void *const *elems, uint32_t n)
{
    void *a = fastfive_objc_new_instance("NSArray");
    if (!a)
        return NULL;
    void **buf = NULL;
    if (n) {
        buf = malloc((size_t)n * sizeof(void *));
        if (buf)
            memcpy(buf, elems, (size_t)n * sizeof(void *));
        else
            n = 0;
    }
    ((uint32_t *)a)[NSARR_COUNT] = n;
    ((void **)a)[NSARR_ITEMS] = buf;
    return a;
}

void *fastfive_make_nsarray1(void *elem) { return make_nsarray_n(&elem, 1); }

static void *fnd_NSArray_count(void *self, const char *sel, ...)
{
    (void)sel;
    return self ? (void *)(uintptr_t)((uint32_t *)self)[NSARR_COUNT] : NULL;
}
static void *fnd_NSArray_objectAtIndex(void *self, const char *sel, uint32_t idx)
{
    (void)sel;
    if (!self)
        return NULL;
    uint32_t n = ((uint32_t *)self)[NSARR_COUNT];
    void **buf = ((void **)self)[NSARR_ITEMS];
    return (buf && idx < n) ? buf[idx] : NULL;
}

static const char *nsstring_cstr(const void *o)
{
    if (!o)
        return NULL;
    if (fastfive_objc_is_cfstring(o))
        return *(const char *const *)((const char *)o + 8);
    const char *cn = fastfive_objc_instance_class_name(o);
    if (cn && (!strcmp(cn, "NSString") || !strcmp(cn, "NSMutableString")))
        return *(const char *const *)((const char *)o + 4);
    return NULL;
}

const char *fastfive_nsstring_cstr(const void *o) { return nsstring_cstr(o); }

static void *fnd_NSString_UTF8String(void *self, const char *sel, ...)
{
    (void)sel;
    return (void *)nsstring_cstr(self);
}

static void *fnd_NSString_appendPathComponent(void *self, const char *sel, void *comp)
{
    (void)sel;
    const char *a = nsstring_cstr(self), *b = nsstring_cstr(comp);
    char buf[1024];
    snprintf(buf, sizeof buf, "%s/%s", a ? a : "", b ? b : "");
    return make_nsstring(buf);
}
struct ns_thread { void *target; const char *sel; void *obj; };
__attribute__((force_align_arg_pointer))
static DWORD WINAPI ns_thread_tramp(void *p)
{
    struct ns_thread s = *(struct ns_thread *)p;
    free(p);
    void *(*msg)(void *, const char *, ...) = (void *(*)(void *, const char *, ...))(void *)fastfive_objc_msgSend;
    msg(s.target, s.sel, s.obj);
    return 0;
}
static void *fnd_NSThread_detach(void *cls, const char *sel, const char *selector, void *target, void *obj)
{
    (void)cls;
    (void)sel;
    struct ns_thread *s = malloc(sizeof *s);
    if (s) {
        s->target = target;
        s->sel = selector;
        s->obj = obj;
        HANDLE h = CreateThread(NULL, 0, ns_thread_tramp, s, 0, NULL);
        if (h)
            CloseHandle(h);
        else
            free(s);
    }
    return NULL;
}

static void *fnd_NSURL_urlWithString(void *cls, const char *sel, void *str)
{
    (void)cls;
    (void)sel;
    void *u = fastfive_objc_new_instance("NSURL");
    if (u)
        ((void **)u)[1] = str;
    return u;
}
static void *fnd_NSURL_absoluteString(void *self, const char *sel, ...)
{
    (void)sel;
    return self ? ((void **)self)[1] : NULL;
}
static void *fnd_NSURLRequest_with(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    return fastfive_objc_new_instance("NSURLRequest");
}

static void *fnd_NSString_percentEscapes(void *self, const char *sel, uint32_t enc)
{
    (void)sel;
    (void)enc;
    const char *s = nsstring_cstr(self);
    return make_nsstring(s ? s : "");
}
static void *fnd_NSString_replace(void *self, const char *sel, void *target, void *repl)
{
    (void)sel;
    const char *s = nsstring_cstr(self), *t = nsstring_cstr(target), *r = nsstring_cstr(repl);
    if (!s)
        return make_nsstring("");
    if (!t || !*t)
        return make_nsstring(s);
    if (!r)
        r = "";
    size_t tl = strlen(t), rl = strlen(r), n = 0;
    char out[4096];
    for (const char *p = s; *p && n + 1 < sizeof out;) {
        if (strncmp(p, t, tl) == 0) {
            for (size_t i = 0; i < rl && n + 1 < sizeof out; i++)
                out[n++] = r[i];
            p += tl;
        } else {
            out[n++] = *p++;
        }
    }
    out[n] = 0;
    return make_nsstring(out);
}
static void *fnd_NSString_writeToFile(void *self, const char *sel, void *path, int atomically,
                                      uint32_t enc, void **err)
{
    (void)sel;
    (void)atomically;
    (void)enc;
    (void)err;
    const char *s = nsstring_cstr(self), *p = nsstring_cstr(path);
    if (p && s) {
        FILE *f = fopen(p, "wb");
        if (f) {
            fwrite(s, 1, strlen(s), f);
            fclose(f);
            return (void *)1;
        }
    }
    return (void *)0;
}
static void *fnd_NSString_appendString(void *self, const char *sel, void *other)
{
    (void)sel;
    const char *a = nsstring_cstr(self), *b = nsstring_cstr(other);
    char buf[2048];
    snprintf(buf, sizeof buf, "%s%s", a ? a : "", b ? b : "");
    return make_nsstring(buf);
}

static void *fnd_NSString_substringToIndex(void *self, const char *sel, uint32_t idx)
{
    (void)sel;
    const char *s = nsstring_cstr(self);
    if (!s)
        return make_nsstring("");
    uint32_t len = (uint32_t)strlen(s);
    if (idx > len)
        idx = len;
    char tmp[1024];
    if (idx >= sizeof tmp)
        idx = sizeof tmp - 1;
    memcpy(tmp, s, idx);
    tmp[idx] = 0;
    return make_nsstring(tmp);
}
static void *fnd_NSString_hasPrefix(void *self, const char *sel, void *prefix)
{
    (void)sel;
    const char *s = nsstring_cstr(self), *p = nsstring_cstr(prefix);
    if (!s || !p)
        return (void *)0;
    return (void *)(uintptr_t)(strncmp(s, p, strlen(p)) == 0);
}

static void *fnd_NSString_stringWithUTF8String(void *cls, const char *sel, const char *s, ...)
{
    (void)cls;
    (void)sel;
    return make_nsstring(s);
}
static void *fnd_NSString_stringWithCString(void *cls, const char *sel, const char *s, uint32_t enc)
{
    (void)cls;
    (void)sel;
    (void)enc;
    return make_nsstring(s);
}
static void *g_date;
static void *fnd_NSDate_date(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    if (!g_date)
        g_date = fastfive_objc_new_instance("NSDate");
    return g_date;
}
static void *fnd_NSDateFormatter_stringFromDate(void *self, const char *sel, void *date)
{
    (void)self;
    (void)sel;
    (void)date;
    return make_nsstring("2026-01-01 00:00:00");
}

static void *fnd_NSString_initWithString(void *self, const char *sel, void *other)
{
    (void)sel;
    const char *s = nsstring_cstr(other);
    ((char **)self)[1] = strdup(s ? s : "");
    return self;
}
static void *fnd_NSString_initWithUTF8String(void *self, const char *sel, const char *s)
{
    (void)sel;
    ((char **)self)[1] = strdup(s ? s : "");
    return self;
}

static uint32_t fnd_NSString_length(void *self, const char *sel, ...)
{
    (void)sel;
    const char *s = nsstring_cstr(self);
    return s ? (uint32_t)strlen(s) : 0;
}

static const char *utf8_next(const char *p, unsigned *c)
{
    const unsigned char *s = (const unsigned char *)p;
    if (s[0] < 0x80) { *c = s[0]; return p + 1; }
    if ((s[0] & 0xE0) == 0xC0 && s[1]) { *c = (s[0] & 0x1F) << 6 | (s[1] & 0x3F); return p + 2; }
    if ((s[0] & 0xF0) == 0xE0 && s[1] && s[2]) {
        *c = (s[0] & 0x0F) << 12 | (s[1] & 0x3F) << 6 | (s[2] & 0x3F);
        return p + 3;
    }
    *c = s[0];
    return p + 1;
}
static unsigned fnd_NSString_characterAtIndex(void *self, const char *sel, uint32_t idx)
{
    (void)sel;
    const char *s = nsstring_cstr(self);
    unsigned c = 0;
    for (uint32_t i = 0; s && *s; i++) {
        s = utf8_next(s, &c);
        if (i == idx)
            return c & 0xFFFF;
    }
    return 0;
}
static const char *fnd_NSString_cStringUsingEncoding(void *self, const char *sel, uint32_t enc)
{
    (void)sel;
    const char *s = nsstring_cstr(self);
    if (!s)
        return NULL;
    if (enc == 4)
        return s;
    static char ring[8][1024];
    static LONG slot;
    char *o = ring[InterlockedIncrement(&slot) & 7];
    size_t n = 0;
    while (*s && n + 1 < sizeof ring[0]) {
        unsigned c;
        s = utf8_next(s, &c);
        o[n++] = c < 0x100 ? (char)c : '?';
    }
    o[n] = 0;
    return o;
}
static void *fnd_NSString_getCString(void *self, const char *sel, char *buf, uint32_t max, uint32_t enc)
{
    const char *s = fnd_NSString_cStringUsingEncoding(self, sel, enc);
    if (!buf || !max || !s)
        return (void *)0;
    size_t l = strlen(s);
    if (l + 1 > max)
        return (void *)0;
    memcpy(buf, s, l + 1);
    return (void *)1;
}
static void *fnd_NSString_initWithCString(void *self, const char *sel, const char *s, ...)
{
    (void)sel;
    ((char **)self)[1] = strdup(s ? s : "");
    return self;
}
typedef struct { uint32_t loc, len; } ns_range;
static ns_range range_of(const char *s, const char *t, uint32_t opts)
{
    ns_range r = {NS_NOT_FOUND, 0};
    if (!s || !t || !*t)
        return r;
    size_t sl = strlen(s), tl = strlen(t);
    if (tl > sl)
        return r;
    int back = (opts & 4) != 0, ci = (opts & 1) != 0;
    for (size_t k = 0; k + tl <= sl; k++) {
        size_t i = back ? sl - tl - k : k;
        if (ci ? !_strnicmp(s + i, t, tl) : !strncmp(s + i, t, tl)) {
            r.loc = (uint32_t)i;
            r.len = (uint32_t)tl;
            return r;
        }
    }
    return r;
}
static ns_range fnd_NSString_rangeOfStringOptions(void *self, const char *sel, void *t, uint32_t opts)
{
    (void)sel;
    return range_of(nsstring_cstr(self), nsstring_cstr(t), opts);
}
static ns_range fnd_NSString_rangeOfString(void *self, const char *sel, void *t)
{
    (void)sel;
    return range_of(nsstring_cstr(self), nsstring_cstr(t), 0);
}
static void *fnd_NSString_hasSuffix(void *self, const char *sel, void *suffix)
{
    (void)sel;
    const char *s = nsstring_cstr(self), *p = nsstring_cstr(suffix);
    if (!s || !p)
        return (void *)0;
    size_t sl = strlen(s), pl = strlen(p);
    return (void *)(uintptr_t)(pl <= sl && !strcmp(s + sl - pl, p));
}
static void *fnd_NSString_isAbsolutePath(void *self, const char *sel, ...)
{
    (void)sel;
    const char *s = nsstring_cstr(self);
    return (void *)(uintptr_t)(s && (s[0] == '/' || s[0] == '\\' || (s[0] && s[1] == ':')));
}
static void *fnd_NSString_self_copy(void *self, const char *sel, ...)
{
    (void)sel;
    const char *s = nsstring_cstr(self);
    return make_nsstring(s ? s : "");
}
static void *fnd_NSString_stringWithString(void *cls, const char *sel, void *other)
{
    (void)cls;
    (void)sel;
    const char *s = nsstring_cstr(other);
    return make_nsstring(s ? s : "");
}
static void *fnd_NSString_intValue(void *self, const char *sel, ...)
{
    (void)sel;
    const char *s = nsstring_cstr(self);
    return (void *)(intptr_t)(s ? atoi(s) : 0);
}

static void *fnd_NSString_isEqual(void *self, const char *sel, void *other)
{
    (void)sel;
    const char *a = nsstring_cstr(self), *b = nsstring_cstr(other);
    if (!a || !b)
        return (void *)(uintptr_t)(a == b);
    return (void *)(uintptr_t)(strcmp(a, b) == 0);
}

static void fmt_put(char *buf, size_t cap, size_t *n, const char *s)
{
    while (*s && *n + 1 < cap)
        buf[(*n)++] = *s++;
}

static void nsformat(char *out, size_t cap, const char *f, va_list ap)
{
    size_t n = 0;
    if (!f) {
        out[0] = 0;
        return;
    }
    for (const char *p = f; *p && n + 1 < cap;) {
        if (*p != '%') {
            out[n++] = *p++;
            continue;
        }
        const char *start = p++;
        if (*p == '%') {
            out[n++] = '%';
            p++;
            continue;
        }
        char spec[32];
        int si = 0;
        spec[si++] = '%';
        while (*p && strchr("-+ #0123456789.", *p) && si < 28)
            spec[si++] = *p++;
        while (*p && strchr("lhqLzjt", *p))
            p++;
        char conv = *p ? *p++ : 0;
        char tmp[512];
        if (conv == '@') {
            void *o = va_arg(ap, void *);
            const char *cs = nsstring_cstr(o);
            if (!cs)
                cs = o ? fastfive_objc_instance_class_name(o) : "(null)";
            fmt_put(out, cap, &n, cs ? cs : "<obj>");
        } else if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'x' ||
                   conv == 'X' || conv == 'o' || conv == 'c') {
            spec[si++] = conv;
            spec[si] = 0;
            snprintf(tmp, sizeof tmp, spec, va_arg(ap, int));
            fmt_put(out, cap, &n, tmp);
        } else if (conv == 'f' || conv == 'F' || conv == 'g' || conv == 'G' ||
                   conv == 'e' || conv == 'E') {
            spec[si++] = conv;
            spec[si] = 0;
            snprintf(tmp, sizeof tmp, spec, va_arg(ap, double));
            fmt_put(out, cap, &n, tmp);
        } else if (conv == 's') {
            spec[si++] = 's';
            spec[si] = 0;
            snprintf(tmp, sizeof tmp, spec, va_arg(ap, char *));
            fmt_put(out, cap, &n, tmp);
        } else if (conv == 'p') {
            spec[si++] = 'p';
            spec[si] = 0;
            snprintf(tmp, sizeof tmp, spec, va_arg(ap, void *));
            fmt_put(out, cap, &n, tmp);
        } else {
            while (start < p && n + 1 < cap)
                out[n++] = *start++;
        }
    }
    out[n] = 0;
}

void fastfive_nsformat(char *out, size_t cap, const char *f, va_list ap)
{
    nsformat(out, cap, f, ap);
}

static void *fnd_NSString_stringWithFormat(void *cls, const char *sel, void *format, ...)
{
    (void)cls;
    (void)sel;
    char out[2048];
    va_list ap;
    va_start(ap, format);
    nsformat(out, sizeof out, nsstring_cstr(format), ap);
    va_end(ap);
    return make_nsstring(out);
}

static void *fnd_NSString_initWithFormat(void *self, const char *sel, void *format, ...)
{
    (void)sel;
    char out[2048];
    va_list ap;
    va_start(ap, format);
    nsformat(out, sizeof out, nsstring_cstr(format), ap);
    va_end(ap);
    ((char **)self)[1] = strdup(out);
    return self;
}

static void *g_main_bundle;
static char g_bundle_path[520];

const char *fastfive_fnd_bundle_path(void) { return g_bundle_path; }

int fastfive_in_bundle(const char *path)
{
    size_t n = strlen(g_bundle_path);
    return n && !strncmp(path, g_bundle_path, n) && (path[n] == '/' || path[n] == '\\' || !path[n]);
}

void fastfive_fnd_set_bundle_path(const char *path)
{
    if (path) {
        strncpy(g_bundle_path, path, sizeof g_bundle_path - 1);
        g_bundle_path[sizeof g_bundle_path - 1] = 0;
    }
}

static void *fnd_NSBundle_mainBundle(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    if (!g_main_bundle)
        g_main_bundle = fastfive_objc_new_instance("NSBundle");
    return g_main_bundle;
}

static void *fnd_NSBundle_bundlePath(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    return make_nsstring(g_bundle_path);
}

static void *g_info_dict;
static void *fnd_NSBundle_infoDictionary(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    if (!g_info_dict)
        g_info_dict = fastfive_objc_new_instance("NSDictionary");
    return g_info_dict;
}

static void *fnd_NSBundle_resourcePath(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    char path[1024];
    snprintf(path, sizeof path, "%s/Contents/Resources", g_bundle_path);
    return make_nsstring(path);
}

static void *fnd_NSBundle_pathForResource(void *self, const char *sel, void *name, void *ext)
{
    (void)self;
    (void)sel;
    const char *n = nsstring_cstr(name);
    const char *e = nsstring_cstr(ext);
    if (!n)
        return NULL;
    char path[1024];
    snprintf(path, sizeof path, "%s/Contents/Resources/%s%s%s",
             g_bundle_path, n, (e && *e) ? "." : "", e ? e : "");
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
        return NULL;
    return make_nsstring(path);
}

static void *fnd_NSWindow_initWithContentRect(void *self, const char *sel,
                                              float x, float y, float w, float h,
                                              uint32_t style, int backing, int defer)
{
    (void)sel; (void)x; (void)y; (void)w; (void)h; (void)style; (void)backing; (void)defer;
    return self;
}

static void *fnd_NSView_initWithFrame(void *self, const char *sel,
                                      float x, float y, float w, float h)
{
    (void)sel; (void)x; (void)y; (void)w; (void)h;
    return self;
}

extern void *fastfive_objc_last_window;
static void *fnd_NSView_window(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    return fastfive_objc_last_window;
}

static void *make_nsnumber(long v)
{
    void *n = fastfive_objc_new_instance("NSNumber");
    if (n)
        ((long *)n)[NSNUM_VALUE] = v;
    return n;
}

static void *g_user_defaults;

static int ud_trace(void)
{
    static int t = -1;
    if (!FASTFIVE_DEV)
        return 0;
    if (t < 0) { const char *e = fastfive_dbgenv("FASTFIVE_RES_TRACE"); t = (e && *e && *e != '0') ? 1 : 0; }
    return t;
}

struct fastfive_pref { char key[48]; long val; int used; };
static struct fastfive_pref g_prefs[64];

static int ini_pref_get(const char *name, long *out)
{
    char env[64];
    snprintf(env, sizeof env, "FASTFIVE_%s", name);
    const char *s = getenv(env);
    if (!s) s = fastfive_config_file_value(name);
    char *end;
    long v = s ? strtol(s, &end, 10) : 0;
    if (!s || end == s) return 0;
    *out = v;
    return 1;
}
static int prefs_get(const char *key, long *out)
{
    for (int i = 0; i < 64; i++)
        if (g_prefs[i].used && !strcmp(g_prefs[i].key, key)) { *out = g_prefs[i].val; return 1; }
    return 0;
}

void fastfive_effective_screen(long *w, long *h, int *fullscreen)
{
    long ww = 1280, hh = 720, v;
    if (ini_pref_get("SCREEN_WIDTH", &v) && v >= 320) ww = v;
    if (ini_pref_get("SCREEN_HEIGHT", &v) && v >= 240) hh = v;
    if (w) *w = ww;
    if (h) *h = hh;
    if (fullscreen) *fullscreen = 0;
}

static void *fnd_NSUserDefaults_objectForKey(void *self, const char *sel, void *key)
{
    (void)self;
    (void)sel;
    const char *k = nsstring_cstr(key);
    if (ud_trace())
        fastfive_log("[res] objectForKey: '%s'\n", k ? k : "?");
    long v;
    if (k && prefs_get(k, &v))
        return make_nsnumber(v);
    return NULL;
}

static void *fnd_NSUserDefaults_setObject(void *self, const char *sel, void *val, void *key)
{
    (void)self; (void)sel;
    if (ud_trace()) {
        const char *k = nsstring_cstr(key), *vs = nsstring_cstr(val);
        fastfive_log("[res] setObject:forKey: key='%s' val='%s'\n", k ? k : "?", vs ? vs : "(non-string)");
    }
    return (void *)0;
}

static void *fnd_NSUserDefaults_standard(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    if (!g_user_defaults)
        g_user_defaults = fastfive_objc_new_instance("NSUserDefaults");
    return g_user_defaults;
}

static void *g_notif_center;
static void *fnd_NSNotificationCenter_default(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    if (!g_notif_center)
        g_notif_center = fastfive_objc_new_instance("NSNotificationCenter");
    return g_notif_center;
}

static void *g_workspace;
static void *fnd_NSWorkspace_shared(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    if (!g_workspace)
        g_workspace = fastfive_objc_new_instance("NSWorkspace");
    return g_workspace;
}
static void *fnd_NSWorkspace_notifCenter(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    return fnd_NSNotificationCenter_default(NULL, NULL);
}

#define MAX_OBS 64
static struct { void *observer; const char *sel; const char *name; } g_obs[MAX_OBS];
static int g_nobs;

static void *fnd_nc_addObserver(void *self, const char *cmd, void *observer,
                                const char *selector, void *name, void *object)
{
    (void)self;
    (void)cmd;
    (void)object;
    const char *nm = name ? nsstring_cstr(name) : NULL;
    if (g_nobs < MAX_OBS) {
        g_obs[g_nobs].observer = observer;
        g_obs[g_nobs].sel = selector;
        g_obs[g_nobs].name = nm;
        g_nobs++;
    }
    fastfive_log("[notif] observe %s -> sel %s\n", nm ? nm : "(any)", selector ? selector : "?");
    return NULL;
}

__attribute__((force_align_arg_pointer))
void fastfive_notif_post(const char *name, void *notification)
{
    void *(*msg)(void *, const char *, ...) = (void *(*)(void *, const char *, ...))(void *)fastfive_objc_msgSend;
    for (int i = 0; i < g_nobs; i++)
        if (g_obs[i].name && name && !strcmp(g_obs[i].name, name))
            msg(g_obs[i].observer, g_obs[i].sel, notification);
}

static void *fnd_nc_post(void *self, const char *cmd, void *name, void *object)
{
    (void)self;
    (void)cmd;
    const char *nm = name ? nsstring_cstr(name) : NULL;
    if (nm)
        fastfive_notif_post(nm, object);
    return NULL;
}

static char g_qtmovie_path[1024];

const char *fastfive_intro_movie_path(void) { return g_qtmovie_path; }

static void *fnd_QTMovie_initWithFile(void *self, const char *sel, void *file, void **errorOut)
{
    (void)sel;
    (void)errorOut;
    const char *fp = file ? nsstring_cstr(file) : NULL;
    if (fp) {
        strncpy(g_qtmovie_path, fp, sizeof g_qtmovie_path - 1);
        g_qtmovie_path[sizeof g_qtmovie_path - 1] = 0;
    }
    fastfive_log("[QTMovie] initWithFile: %s\n", fp ? fp : "(null)");
    return self;
}

static void *fnd_QTMovie_play(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    static int played;
    if (!played) {
        played = 1;
        fastfive_intro_play();
    }
    return NULL;
}
static float fnd_QTMovie_rate(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    return 0.0f;
}

static void *fnd_notification_object(void *self, const char *sel, ...)
{
    (void)sel;
    return self ? ((void **)self)[1] : NULL;
}

static void *g_color;
static void *fnd_NSColor_color(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    if (!g_color)
        g_color = fastfive_objc_new_instance("NSColor");
    return g_color;
}

static void *fnd_NSLocale_preferredLanguages(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    return fastfive_make_nsarray1(fastfive_make_nsstring("en"));
}
static void *g_locale;
static void *fnd_NSLocale_current(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    if (!g_locale)
        g_locale = fastfive_objc_new_instance("NSLocale");
    return g_locale;
}

static void *g_main_screen;
static void *fnd_NSScreen_mainScreen(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    if (!g_main_screen)
        g_main_screen = fastfive_objc_new_instance("NSScreen");
    return g_main_screen;
}

#define MAX_TIMER 16
static struct ns_timer {
    void *obj, *target, *info;
    const char *sel;
    double interval, asked, next;
    int repeats, valid, firing;
} g_timers[MAX_TIMER];

#define FRAME_TIMER_MAX_S (1.0 / 60.0 + 1e-6)
#define TIMER_MIN_S       0.0001

static double frame_interval(double asked)
{
    double pace = fastfive_pace_frame_ms() / 1000.0;
    if (asked <= FRAME_TIMER_MAX_S && pace < asked)
        return pace > TIMER_MIN_S ? pace : TIMER_MIN_S;
    return asked;
}

void fastfive_timer_repace(void)
{
    for (int i = 0; i < MAX_TIMER; i++)
        if (g_timers[i].valid && g_timers[i].repeats)
            g_timers[i].interval = frame_interval(g_timers[i].asked);
}

static double now_s(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

static void *fnd_NSTimer_scheduled(void *cls, const char *sel, double interval,
                                   void *target, const char *selector, void *userInfo, int repeats)
{
    (void)cls;
    (void)sel;
    int i = 0;
    while (i < MAX_TIMER && g_timers[i].valid)
        i++;
    if (i == MAX_TIMER) {
        fastfive_log("[NSTimer] too many timers; [target %s] dropped\n", selector ? selector : "?");
        return NULL;
    }
    struct ns_timer *t = &g_timers[i];
    if (!t->obj)
        t->obj = fastfive_objc_new_instance("NSTimer");
    ((uint32_t *)t->obj)[1] = (uint32_t)i + 1;
    t->target = target;
    t->sel = selector;
    t->info = userInfo;
    t->asked = interval > TIMER_MIN_S ? interval : TIMER_MIN_S;
    t->interval = frame_interval(t->asked);
    t->next = now_s() + t->interval;
    t->repeats = repeats & 0xff;
    t->valid = 1;
    t->firing = 0;
    fastfive_log("[NSTimer] #%d every %.4fs%s -> [%s %s]\n", i, interval, t->repeats ? "" : " (once)",
            fastfive_objc_instance_class_name(target) ? fastfive_objc_instance_class_name(target) : "?",
            selector ? selector : "?");
    return t->obj;
}

static struct ns_timer *timer_of(void *self)
{
    uint32_t k = self ? ((uint32_t *)self)[1] : 0;
    return k >= 1 && k <= MAX_TIMER && g_timers[k - 1].obj == self ? &g_timers[k - 1] : NULL;
}
static void *fnd_NSTimer_invalidate(void *self, const char *sel, ...)
{
    (void)sel;
    struct ns_timer *t = timer_of(self);
    if (t && t->valid) {
        t->valid = 0;
        fastfive_log("[NSTimer] #%d invalidated\n", (int)(t - g_timers));
    }
    return NULL;
}
static void *fnd_NSTimer_isValid(void *self, const char *sel, ...)
{
    (void)sel;
    struct ns_timer *t = timer_of(self);
    return (void *)(uintptr_t)(t && t->valid);
}
static void *fnd_NSTimer_userInfo(void *self, const char *sel, ...)
{
    (void)sel;
    struct ns_timer *t = timer_of(self);
    return t ? t->info : NULL;
}

__attribute__((force_align_arg_pointer))
int fastfive_timers_fire(void)
{
    void *(*msg)(void *, const char *, ...) = (void *(*)(void *, const char *, ...))(void *)fastfive_objc_msgSend;
    int fired = 0;
    for (int i = 0; i < MAX_TIMER; i++) {
        struct ns_timer *t = &g_timers[i];
        double now = now_s();
        if (!t->valid || t->firing || now < t->next)
            continue;
        if (t->repeats) {
            t->next += t->interval;
            if (t->next < now - 0.25)
                t->next = now + t->interval;
        } else
            t->valid = 0;
        t->firing = 1;
        msg(t->target, t->sel, t->obj);
        t->firing = 0;
        fired++;
    }
    return fired;
}

double fastfive_timers_wait(void)
{
    double now = now_s(), best = 1.0;
    for (int i = 0; i < MAX_TIMER; i++)
        if (g_timers[i].valid && !g_timers[i].firing && g_timers[i].next - now < best)
            best = g_timers[i].next - now;
    return best;
}

static void *g_filemgr;
static void *fnd_fm_default(void *cls, const char *sel, ...)
{
    (void)cls;
    (void)sel;
    if (!g_filemgr)
        g_filemgr = fastfive_objc_new_instance("NSFileManager");
    return g_filemgr;
}
static void *fnd_fm_fileExists(void *self, const char *sel, void *path)
{
    (void)self;
    (void)sel;
    const char *p = nsstring_cstr(path);
    return (void *)(uintptr_t)(p && GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES);
}
static void *fnd_fm_fileExistsIsDir(void *self, const char *sel, void *path, char *isDir)
{
    (void)self;
    (void)sel;
    const char *p = nsstring_cstr(path);
    DWORD a = p ? GetFileAttributesA(p) : INVALID_FILE_ATTRIBUTES;
    if (isDir)
        *isDir = (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
    return (void *)(uintptr_t)(a != INVALID_FILE_ATTRIBUTES);
}
static void *fnd_fm_createDir(void *self, const char *sel, void *path, int interm, void *attrs, void **err)
{
    (void)self;
    (void)sel;
    (void)interm;
    (void)attrs;
    const char *p = nsstring_cstr(path);
    (void)err;
    if (p)
        CreateDirectoryA(p, NULL);
    return (void *)1;
}

static void *fnd_zero(void *self, const char *sel, ...) { (void)self; (void)sel; return (void *)0; }
static void *fnd_yes(void *self, const char *sel, ...)  { (void)self; (void)sel; return (void *)1; }
static void *fnd_ret_self(void *self, const char *sel, ...) { (void)sel; return self; }

static void *fnd_NSCursor_hide(void *self, const char *sel, ...)   { (void)self; (void)sel; fastfive_input_set_cursor_hidden(1); return NULL; }
static void *fnd_NSCursor_unhide(void *self, const char *sel, ...) { (void)self; (void)sel; fastfive_input_set_cursor_hidden(0); return NULL; }

static void *fnd_NSApp_terminate(void *self, const char *sel, ...)
{
    (void)self; (void)sel;
    uint32_t caller = (uint32_t)(uintptr_t)__builtin_return_address(0);
    const char *noop = fastfive_dbgenv("FASTFIVE_TERM_NOOP");
    int do_noop = noop && *noop && *noop != '0';
    fastfive_log("[appkit] -[NSApplication terminate:] sent by game (caller 0x%08x); %s\n",
            caller, do_noop ? "NO-OP so play continues" : "quitting cleanly (ExitProcess 0)");
    uint32_t *fp = (uint32_t *)__builtin_frame_address(0);
    for (int d = 0; FASTFIVE_DEV && d < 16 && fp && !IsBadReadPtr(fp, 8); d++) {
        uint32_t ret = fp[1], prev = fp[0];
        if (ret >= FASTFIVE_LOW_START && ret < FASTFIVE_LOWCOPY_BASE)
            fastfive_log("        terminate# %-2d ret 0x%08x\n", d, ret);
        if (prev <= (uint32_t)(uintptr_t)fp) break;
        fp = (uint32_t *)(uintptr_t)prev;
    }
    if (do_noop)
        return (void *)0;
    p2p_shutdown();
    log_close();
    ExitProcess(0);
    return (void *)0;
}

static void *fnd_setViewDelegate(void *self, const char *sel, void *d)
{
    (void)self;
    (void)sel;
    (void)d;
    return NULL;
}

typedef struct { float x, y, w, h; } NSRectF;

#define MAC_TITLE_H 22.0f
static int g_win_titled = 1;

int fastfive_gl_is_fullscreen(void);
void fastfive_gl_set_fullscreen(int on);

static void back_size(float *w, float *h)
{
    int bw = 1280, bh = 720;
    fastfive_gl_render_size(&bw, &bh);
    *w = (float)bw;
    *h = (float)bh;
}

#ifndef _WIN32
static void sdl_screen(SDL_Rect *full, SDL_Rect *usable)
{
    SDL_DisplayID d = SDL_GetPrimaryDisplay();
    if (!d || !SDL_GetDisplayBounds(d, full))
        *full = (SDL_Rect){0, 0, 1280, 720};
    if (!usable)
        return;
    if (!d || !SDL_GetDisplayUsableBounds(d, usable))
        *usable = *full;
}
#endif

__attribute__((callee_pop_aggregate_return(1)))
static NSRectF fnd_screen_frame(void *self, const char *sel)
{
    (void)self;
    (void)sel;
#ifdef _WIN32
    NSRectF r = {0.0f, 0.0f, (float)GetSystemMetrics(SM_CXSCREEN), (float)GetSystemMetrics(SM_CYSCREEN)};
#else
    SDL_Rect s;
    sdl_screen(&s, NULL);
    NSRectF r = {0.0f, 0.0f, (float)s.w, (float)s.h};
#endif
    return r;
}
__attribute__((callee_pop_aggregate_return(1)))
static NSRectF fnd_screen_visible(void *self, const char *sel)
{
    (void)self;
    (void)sel;
#ifndef _WIN32
    SDL_Rect s, u;
    sdl_screen(&s, &u);
    NSRectF r = {(float)(u.x - s.x), (float)((s.y + s.h) - (u.y + u.h)), (float)u.w, (float)u.h};
    return r;
#else
    RECT wa;
    float sh = (float)GetSystemMetrics(SM_CYSCREEN);
    NSRectF r = {0.0f, 0.0f, (float)GetSystemMetrics(SM_CXSCREEN), sh};
    if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0)) {
        r.x = (float)wa.left;
        r.y = sh - (float)wa.bottom;
        r.w = (float)(wa.right - wa.left);
        r.h = (float)(wa.bottom - wa.top);
    }
    return r;
#endif
}
__attribute__((callee_pop_aggregate_return(1)))
static NSRectF fnd_window_frame(void *self, const char *sel)
{
    (void)self;
    (void)sel;
    NSRectF r = {0.0f, 0.0f, 0.0f, 0.0f};
    back_size(&r.w, &r.h);
    if (g_win_titled && !fastfive_gl_is_fullscreen())
        r.h += MAC_TITLE_H;
    return r;
}
__attribute__((callee_pop_aggregate_return(1)))
static NSRectF fnd_window_content_rect(void *self, const char *sel, float x, float y, float w, float h)
{
    (void)self;
    (void)sel;
    NSRectF r = {x, y, w, h};
    if (g_win_titled)
        r.h -= MAC_TITLE_H;
    return r;
}
__attribute__((callee_pop_aggregate_return(1)))
static NSRectF fnd_window_frame_rect(void *self, const char *sel, float x, float y, float w, float h)
{
    (void)self;
    (void)sel;
    NSRectF r = {x, y, w, h};
    if (g_win_titled)
        r.h += MAC_TITLE_H;
    return r;
}
__attribute__((callee_pop_aggregate_return(1)))
static NSRectF fnd_view_frame(void *self, const char *sel)
{
    (void)self;
    (void)sel;
    NSRectF r = {0.0f, 0.0f, 0.0f, 0.0f};
    back_size(&r.w, &r.h);
    return r;
}

static const struct fnd_method g_stret_methods[] = {
    {"NSScreen", "frame", (void *)fnd_screen_frame},
    {"NSScreen", "visibleFrame", (void *)fnd_screen_visible},
    {"NSWindow", "frame", (void *)fnd_window_frame},
    {"NSWindow", "contentRectForFrameRect:", (void *)fnd_window_content_rect},
    {"NSWindow", "frameRectForContentRect:", (void *)fnd_window_frame_rect},
    {"NSView", "frame", (void *)fnd_view_frame},
    {"NSView", "bounds", (void *)fnd_view_frame},
    {"NSView", "visibleRect", (void *)fnd_view_frame},
    {NULL, NULL, NULL},
};

static void *fnd_NSWindow_setStyleMask(void *self, const char *sel, uint32_t mask)
{
    (void)self;
    (void)sel;
    g_win_titled = (mask & 1) != 0;
    fastfive_gl_set_fullscreen(mask == 0);
    return NULL;
}

static void *g_first_responder, *g_window_content;
void *fastfive_fnd_first_responder(void) { return g_first_responder ? g_first_responder : g_window_content; }
void *fastfive_fnd_content_view(void) { return g_window_content; }

static void *fnd_NSWindow_setContentView(void *self, const char *sel, void *view)
{
    (void)self;
    (void)sel;
    g_window_content = view;
    if (view)
        fastfive_log("[appkit] content view: %s\n", fastfive_objc_instance_class_name(view) ? fastfive_objc_instance_class_name(view) : "?");
    return NULL;
}
static void *fnd_NSWindow_makeFirstResponder(void *self, const char *sel, void *r)
{
    (void)self;
    (void)sel;
    g_first_responder = r;
    return (void *)1;
}
static void *fnd_NSWindow_firstResponder(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    return g_first_responder;
}
static void *fnd_NSWindow_isMiniaturized(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    return (void *)(uintptr_t)fastfive_gl_is_minimized();
}

void fastfive_window_event(const char *sel);
extern void *fastfive_objc_app_delegate;
__attribute__((force_align_arg_pointer, noinline))
void fastfive_app_close(void)
{
    void *(*msg)(void *, const char *, ...) = (void *(*)(void *, const char *, ...))(void *)fastfive_objc_msgSend;
    void *d = fastfive_objc_app_delegate;
    fastfive_log("[appkit] the window closes\n");
    fastfive_window_event("windowWillClose:");
    int quit = 1;
    if (d && fastfive_objc_responds(d, "applicationShouldTerminateAfterLastWindowClosed:"))
        quit = ((uintptr_t)msg(d, "applicationShouldTerminateAfterLastWindowClosed:", NULL) & 0xff) != 0;
    if (!quit)
        return;
    fastfive_window_event("applicationWillTerminate:");
    fastfive_log("[appkit] terminating\n");
    p2p_shutdown();
    log_close();
    ExitProcess(0);
}
static void *fnd_NSWindow_performClose(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    fastfive_app_close();
    return NULL;
}

__attribute__((force_align_arg_pointer, noinline))
void fastfive_window_event(const char *sel)
{
    void *d = fastfive_objc_app_delegate;
    if (!d || !((const char *)d)[6] || !fastfive_objc_responds(d, sel))
        return;
    void *(*msg)(void *, const char *, ...) = (void *(*)(void *, const char *, ...))(void *)fastfive_objc_msgSend;
    void *note = fastfive_objc_new_instance("NSNotification");
    if (note)
        ((void **)note)[1] = fastfive_objc_last_window;
    fastfive_log("[appkit] -> [" FASTFIVE_CLASS_DELEGATE " %s]\n", sel);
    msg(d, sel, note);
}

void *fastfive_fnd_stret_method(const char *cls, const char *sel)
{
    for (const struct fnd_method *m = g_stret_methods; m->cls; m++)
        if (!strcmp(m->cls, cls) && !strcmp(m->sel, sel))
            return m->imp;
    return NULL;
}

static const struct fnd_method g_class_methods[] = {
    {"NSBundle", "mainBundle", (void *)fnd_NSBundle_mainBundle},
    {"NSString", "stringWithFormat:", (void *)fnd_NSString_stringWithFormat},
    {"NSString", "stringWithUTF8String:", (void *)fnd_NSString_stringWithUTF8String},
    {"NSString", "stringWithCString:encoding:", (void *)fnd_NSString_stringWithCString},
    {"NSString", "stringWithString:", (void *)fnd_NSString_stringWithString},
    {"NSDate", "date", (void *)fnd_NSDate_date},
    {"NSThread", "detachNewThreadSelector:toTarget:withObject:", (void *)fnd_NSThread_detach},
    {"NSURL", "URLWithString:", (void *)fnd_NSURL_urlWithString},
    {"NSURLRequest", "requestWithURL:", (void *)fnd_NSURLRequest_with},
    {"NSMutableURLRequest", "requestWithURL:", (void *)fnd_NSURLRequest_with},
    {"NSUserDefaults", "standardUserDefaults", (void *)fnd_NSUserDefaults_standard},
    {"NSNotificationCenter", "defaultCenter", (void *)fnd_NSNotificationCenter_default},
    {"NSColor", "blackColor", (void *)fnd_NSColor_color},
    {"NSScreen", "mainScreen", (void *)fnd_NSScreen_mainScreen},
    {"NSLocale", "preferredLanguages", (void *)fnd_NSLocale_preferredLanguages},
    {"NSLocale", "currentLocale", (void *)fnd_NSLocale_current},
    {"NSTimer", "scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:", (void *)fnd_NSTimer_scheduled},
    {"NSWorkspace", "sharedWorkspace", (void *)fnd_NSWorkspace_shared},
    {"NSFileManager", "defaultManager", (void *)fnd_fm_default},
    {"NSCursor", "hide", (void *)fnd_NSCursor_hide},
    {"NSCursor", "unhide", (void *)fnd_NSCursor_unhide},
    {NULL, NULL, NULL},
};

typedef struct { uint32_t x, y; } ns_point2;
static ns_point2 fnd_NSEvent_location(void *self, const char *sel, ...)
{
    (void)sel;
    ns_point2 p = {0, 0};
    if (self) {
        p.x = ((const uint32_t *)self)[NSEV_X];
        p.y = ((const uint32_t *)self)[NSEV_Y];
    }
    return p;
}
static void *fnd_NSEvent_zero(void *self, const char *sel, ...) { (void)self; (void)sel; return NULL; }

static void *fnd_NSEvent_keyCode(void *self, const char *sel, ...)
{
    (void)sel;
    return self ? (void *)(uintptr_t)((const uint32_t *)self)[NSEV_KEYCODE] : NULL;
}
static void *fnd_NSEvent_modifierFlags(void *self, const char *sel, ...)
{
    (void)sel;
    return self ? (void *)(uintptr_t)((const uint32_t *)self)[NSEV_MODS] : NULL;
}
static void *fnd_NSEvent_characters(void *self, const char *sel, ...)
{
    (void)sel;
    return self ? ((void **)self)[NSEV_CHARS] : NULL;
}
static void *fnd_NSEvent_type(void *self, const char *sel, ...)
{
    (void)sel;
    return self ? (void *)(uintptr_t)((const uint32_t *)self)[NSEV_TYPE] : NULL;
}

static int utf8_put(char *o, unsigned c)
{
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 0x3F)); return 2; }
    o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | ((c >> 6) & 0x3F)); o[2] = (char)(0x80 | (c & 0x3F));
    return 3;
}

void *fastfive_make_nskey(unsigned keycode, unsigned mods, unsigned ch)
{
    void *e = fastfive_objc_new_instance("NSEvent");
    if (e) {
        char u[4] = {0};
        utf8_put(u, ch);
        ((uint32_t *)e)[NSEV_KEYCODE] = keycode;
        ((uint32_t *)e)[NSEV_MODS] = mods;
        ((void **)e)[NSEV_CHARS] = make_nsstring(u);
        ((uint32_t *)e)[NSEV_TYPE] = NS_KEY_DOWN;
    }
    return e;
}

void *fastfive_make_nsevent(float x, float y)
{
    void *e = fastfive_objc_new_instance("NSEvent");
    if (e) {
        ((float *)e)[NSEV_X] = x;
        ((float *)e)[NSEV_Y] = y;
    }
    return e;
}

struct nsalert {
    char *msg, *info;
    char *buttons[4];
    int nbuttons;
    int style;
};

static struct nsalert *alert_of(void *self)
{
    if (!self)
        return NULL;
    struct nsalert *a = ((struct nsalert **)self)[1];
    if (!a) {
        a = calloc(1, sizeof *a);
        ((struct nsalert **)self)[1] = a;
    }
    return a;
}

static void *fnd_NSAlert_setMessageText(void *self, const char *sel, void *s)
{
    (void)sel;
    struct nsalert *a = alert_of(self);
    if (a) { free(a->msg); const char *c = nsstring_cstr(s); a->msg = c ? strdup(c) : NULL; }
    return NULL;
}
static void *fnd_NSAlert_setInformativeText(void *self, const char *sel, void *s)
{
    (void)sel;
    struct nsalert *a = alert_of(self);
    if (a) { free(a->info); const char *c = nsstring_cstr(s); a->info = c ? strdup(c) : NULL; }
    return NULL;
}
static void *fnd_NSAlert_setAlertStyle(void *self, const char *sel, int style)
{
    (void)sel;
    struct nsalert *a = alert_of(self);
    if (a)
        a->style = style;
    return NULL;
}
static void *g_nsbutton_dummy;
static void *fnd_NSAlert_addButton(void *self, const char *sel, void *title)
{
    (void)sel;
    struct nsalert *a = alert_of(self);
    if (a && a->nbuttons < (int)(sizeof a->buttons / sizeof a->buttons[0])) {
        const char *t = nsstring_cstr(title);
        a->buttons[a->nbuttons++] = strdup(t ? t : "");
    }
    if (!g_nsbutton_dummy)
        g_nsbutton_dummy = fastfive_objc_new_instance("NSButton");
    return g_nsbutton_dummy;
}

static const struct fnd_method g_instance_methods[] = {
    {"NSEvent", "locationInWindow", (void *)fnd_NSEvent_location},
    {"NSEvent", "type", (void *)fnd_NSEvent_type},
    {"NSEvent", "modifierFlags", (void *)fnd_NSEvent_modifierFlags},
    {"NSEvent", "keyCode", (void *)fnd_NSEvent_keyCode},
    {"NSEvent", "characters", (void *)fnd_NSEvent_characters},
    {"NSEvent", "charactersIgnoringModifiers", (void *)fnd_NSEvent_characters},
    {"NSEvent", "isARepeat", (void *)fnd_NSEvent_zero},
    {"NSEvent", "clickCount", (void *)fnd_yes},
    {"NSEvent", "window", (void *)fnd_NSEvent_zero},
    {"NSBundle", "bundlePath", (void *)fnd_NSBundle_bundlePath},
    {"NSBundle", "pathForResource:ofType:", (void *)fnd_NSBundle_pathForResource},
    {"NSBundle", "resourcePath", (void *)fnd_NSBundle_resourcePath},
    {"NSBundle", "infoDictionary", (void *)fnd_NSBundle_infoDictionary},
    {"NSBundle", "objectForInfoDictionaryKey:", (void *)fnd_zero},
    {"NSDictionary", "objectForKey:", (void *)fnd_zero},
    {"NSLocale", "objectForKey:", (void *)fnd_zero},
    {"NSDateFormatter", "setDateFormat:", (void *)fnd_zero},
    {"NSDateFormatter", "stringFromDate:", (void *)fnd_NSDateFormatter_stringFromDate},
    {"NSAlert", "setMessageText:", (void *)fnd_NSAlert_setMessageText},
    {"NSAlert", "setInformativeText:", (void *)fnd_NSAlert_setInformativeText},
    {"NSAlert", "setAlertStyle:", (void *)fnd_NSAlert_setAlertStyle},
    {"NSAlert", "addButtonWithTitle:", (void *)fnd_NSAlert_addButton},
    {"NSArray", "count", (void *)fnd_NSArray_count},
    {"NSArray", "objectAtIndex:", (void *)fnd_NSArray_objectAtIndex},
    {"NSFileManager", "fileExistsAtPath:", (void *)fnd_fm_fileExists},
    {"NSFileManager", "fileExistsAtPath:isDirectory:", (void *)fnd_fm_fileExistsIsDir},
    {"NSFileManager", "createDirectoryAtPath:withIntermediateDirectories:attributes:error:", (void *)fnd_fm_createDir},
    {"NSString", "UTF8String", (void *)fnd_NSString_UTF8String},
    {"NSString", "characterAtIndex:", (void *)fnd_NSString_characterAtIndex},
    {"NSString", "cStringUsingEncoding:", (void *)fnd_NSString_cStringUsingEncoding},
    {"NSString", "getCString:maxLength:encoding:", (void *)fnd_NSString_getCString},
    {"NSString", "initWithCString:", (void *)fnd_NSString_initWithCString},
    {"NSString", "initWithCString:encoding:", (void *)fnd_NSString_initWithCString},
    {"NSString", "rangeOfString:options:", (void *)fnd_NSString_rangeOfStringOptions},
    {"NSString", "rangeOfString:", (void *)fnd_NSString_rangeOfString},
    {"NSString", "hasSuffix:", (void *)fnd_NSString_hasSuffix},
    {"NSString", "isAbsolutePath", (void *)fnd_NSString_isAbsolutePath},
    {"NSString", "stringByExpandingTildeInPath", (void *)fnd_NSString_self_copy},
    {"NSString", "copy", (void *)fnd_NSString_self_copy},
    {"NSString", "intValue", (void *)fnd_NSString_intValue},
    {"NSString", "integerValue", (void *)fnd_NSString_intValue},
    {"NSString", "length", (void *)fnd_NSString_length},
    {"NSString", "initWithString:", (void *)fnd_NSString_initWithString},
    {"NSString", "initWithUTF8String:", (void *)fnd_NSString_initWithUTF8String},
    {"NSString", "isEqual:", (void *)fnd_NSString_isEqual},
    {"NSString", "isEqualToString:", (void *)fnd_NSString_isEqual},
    {"NSString", "substringToIndex:", (void *)fnd_NSString_substringToIndex},
    {"NSString", "hasPrefix:", (void *)fnd_NSString_hasPrefix},
    {"NSString", "stringByAppendingPathComponent:", (void *)fnd_NSString_appendPathComponent},
    {"NSString", "stringByAppendingString:", (void *)fnd_NSString_appendString},
    {"NSString", "writeToFile:atomically:encoding:error:", (void *)fnd_NSString_writeToFile},
    {"NSString", "initWithFormat:", (void *)fnd_NSString_initWithFormat},
    {"NSString", "stringByReplacingOccurrencesOfString:withString:", (void *)fnd_NSString_replace},
    {"NSString", "stringByAddingPercentEscapesUsingEncoding:", (void *)fnd_NSString_percentEscapes},
    {"NSURL", "absoluteString", (void *)fnd_NSURL_absoluteString},
    {"NSMutableURLRequest", "setHTTPMethod:", (void *)fnd_zero},
    {"NSMutableURLRequest", "setHTTPBody:", (void *)fnd_zero},
    {"NSURLConnection", "initWithRequest:delegate:", (void *)fnd_zero},
    {"NSData", "initWithContentsOfURL:", (void *)fnd_zero},
    {"NSData", "length", (void *)fnd_zero},
    {"NSData", "bytes", (void *)fnd_zero},
    {"NSWindow", "initWithContentRect:styleMask:backing:defer:", (void *)fnd_NSWindow_initWithContentRect},
    {"NSWindow", "setAcceptsMouseMovedEvents:", (void *)fnd_zero},
    {"NSWindow", "setBackgroundColor:", (void *)fnd_zero},
    {"NSWindow", "setHidesOnDeactivate:", (void *)fnd_zero},
    {"NSWindow", "setOpaque:", (void *)fnd_zero},
    {"NSWindow", "setLevel:", (void *)fnd_zero},
    {"NSWindow", "setStyleMask:", (void *)fnd_NSWindow_setStyleMask},
    {"NSWindow", "firstResponder", (void *)fnd_NSWindow_firstResponder},
    {"NSWindow", "isMiniaturized", (void *)fnd_NSWindow_isMiniaturized},
    {"NSWindow", "makeMainWindow", (void *)fnd_zero},
    {"NSWindow", "makeKeyWindow", (void *)fnd_zero},
    {"NSWindow", "isKeyWindow", (void *)fnd_yes},
    {"NSWindow", "isVisible", (void *)fnd_yes},
    {"NSWindow", "performClose:", (void *)fnd_NSWindow_performClose},
    {"NSWindow", "setAppDelegate:", (void *)fnd_zero},
    {"NSWindow", "setPresentationOptions:", (void *)fnd_zero},
    {"NSWindow", "setPreservesContentDuringLiveResize:", (void *)fnd_zero},
    {"NSWindow", "setTitle:", (void *)fnd_zero},
    {"NSWindow", "setDelegate:", (void *)fnd_zero},
    {"NSWindow", "setContentView:", (void *)fnd_NSWindow_setContentView},
    {"NSWindow", "setFrame:display:", (void *)fnd_zero},
    {"NSWindow", "makeKeyAndOrderFront:", (void *)fnd_zero},
    {"NSWindow", "makeFirstResponder:", (void *)fnd_NSWindow_makeFirstResponder},
    {"NSWindow", "center", (void *)fnd_zero},
    {"NSWindow", "miniaturize:", (void *)fnd_zero},
    {"NSWindow", "zoom:", (void *)fnd_zero},
    {"NSOpenGLPixelFormat", "initWithAttributes:", (void *)fnd_ret_self},
    {"NSOpenGLContext", "initWithFormat:shareContext:", (void *)fastfive_gl_context_init},
    {"NSOpenGLContext", "makeCurrentContext", (void *)fastfive_gl_make_current},
    {"NSOpenGLContext", "flushBuffer", (void *)fastfive_gl_flush_buffer},
    {"NSOpenGLContext", "setView:", (void *)fnd_zero},
    {"NSOpenGLContext", "update", (void *)fnd_zero},
    {"NSOpenGLContext", "setValues:forParameter:", (void *)fnd_zero},
    {"NSOpenGLContext", "CGLContextObj", (void *)fnd_ret_self},
    {"NSView", "initWithFrame:", (void *)fnd_NSView_initWithFrame},
    {"NSView", "window", (void *)fnd_NSView_window},
    {"NSView", "setFrame:", (void *)fnd_zero},
    {"NSView", "setNeedsDisplay:", (void *)fnd_zero},
    {"NSView", "lockFocus", (void *)fnd_zero},
    {"NSView", "addTrackingRect:owner:userData:assumeInside:", (void *)fnd_yes},
    {"NSView", "removeTrackingRect:", (void *)fnd_zero},
    {"NSView", "removeFromSuperview", (void *)fnd_zero},
    {"NSView", "addSubview:", (void *)fnd_zero},
    {"NSView", "setHidden:", (void *)fnd_zero},
    {"NSApplication", "setPresentationOptions:", (void *)fnd_zero},
    {"NSApplication", "setDelegate:", (void *)fnd_zero},
    {"NSApplication", "isHidden", (void *)fnd_zero},
    {"NSApplication", "keyWindow", (void *)fnd_zero},
    {"NSApplication", "terminate:", (void *)fnd_NSApp_terminate},
    {"NSNotificationCenter", "addObserver:selector:name:object:", (void *)fnd_nc_addObserver},
    {"NSNotificationCenter", "removeObserver:name:object:", (void *)fnd_zero},
    {"NSNotification", "object", (void *)fnd_notification_object},
    {"NSNotification", "name", (void *)fnd_notification_object},
    {"NSWorkspace", "notificationCenter", (void *)fnd_NSWorkspace_notifCenter},
    {"NSNotificationCenter", "postNotificationName:object:", (void *)fnd_nc_post},
    {"QTMovie", "initWithFile:error:", (void *)fnd_QTMovie_initWithFile},
    {"QTMovie", "play", (void *)fnd_QTMovie_play},
    {"QTMovie", "rate", (void *)fnd_QTMovie_rate},
    {"QTMovieView", "play:", (void *)fnd_zero},
    {"QTMovieView", "pause:", (void *)fnd_zero},
    {"NSTimer", "invalidate", (void *)fnd_NSTimer_invalidate},
    {"NSTimer", "isValid", (void *)fnd_NSTimer_isValid},
    {"NSTimer", "userInfo", (void *)fnd_NSTimer_userInfo},
    {"QTMovie", "stop", (void *)fnd_zero},
    {"QTMovieView", "initWithFrame:", (void *)fnd_NSView_initWithFrame},
    {"QTMovieView", "setDelegate:", (void *)fnd_setViewDelegate},
    {"QTMovieView", "setMovie:", (void *)fnd_zero},
    {"QTMovieView", "setControllerVisible:", (void *)fnd_zero},
    {"QTMovieView", "setEditable:", (void *)fnd_zero},
    {"QTMovieView", "movie", (void *)fnd_zero},
    {"NSUserDefaults", "objectForKey:", (void *)fnd_NSUserDefaults_objectForKey},
    {"NSUserDefaults", "setObject:forKey:", (void *)fnd_NSUserDefaults_setObject},
    {NULL, NULL, NULL},
};

void *fastfive_fnd2_class_method(const char *cls, const char *sel);
void *fastfive_fnd2_instance_method(const char *cls, const char *sel);

void *fastfive_fnd_class_method(const char *cls, const char *sel)
{
    for (const struct fnd_method *m = g_class_methods; m->cls; m++)
        if (!strcmp(m->cls, cls) && !strcmp(m->sel, sel))
            return m->imp;
    return fastfive_fnd2_class_method(cls, sel);
}

void *fastfive_fnd_instance_method(const char *cls, const char *sel)
{
    for (const struct fnd_method *m = g_instance_methods; m->cls; m++)
        if (!strcmp(m->cls, cls) && !strcmp(m->sel, sel))
            return m->imp;
    return fastfive_fnd2_instance_method(cls, sel);
}
