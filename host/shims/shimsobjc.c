#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"

#include "layout.h"
#include "log.h"
#include "macho.h"
#include "shims.h"

#define FN(mach_name, host_fn) {mach_name, (void *)(host_fn)}

#define OC_ISA   0
#define OC_SUPER 4
#define OC_NAME  8
#define CLS_HAS_CXX_STRUCTORS 0x2000
#define OC_SIZE  20
#define OC_METHODS 28

static uint32_t u32(uint32_t addr) { return *(const uint32_t *)(uintptr_t)addr; }

static int in_image(uint32_t a) { return a >= FASTFIVE_RESERVE_START && a < FASTFIVE_MACHO_END; }

#define MAX_CLASS 64
static uint32_t g_class[MAX_CLASS];
static int g_nclass;
static int g_ready;
static uint32_t g_cfstr_lo, g_cfstr_hi;

#define MAX_CAT 32
static struct { const char *cls; uint32_t inst, meta; } g_cat[MAX_CAT];
static int g_ncat;

static uint32_t category_imp(const char *cls, const char *sel, int meta);

static int is_registered(uint32_t cls)
{
    for (int i = 0; i < g_nclass; i++)
        if (g_class[i] == cls)
            return 1;
    return 0;
}

static uint32_t class_by_name(const char *name)
{
    for (int i = 0; i < g_nclass; i++)
        if (!strcmp((const char *)(uintptr_t)u32(g_class[i] + OC_NAME), name))
            return g_class[i];
    return 0;
}

void fastfive_objc_init(const macho *m)
{
    if (g_ready)
        return;
    g_ready = 1;
    const macho_sect *mod = macho_sect_named(m, "__OBJC", "__module_info");
    if (!mod) {
        fastfive_log("[objc] no __OBJC,__module_info -- runtime has no classes\n");
        return;
    }
    for (uint32_t a = mod->addr; a + 16 <= mod->addr + mod->size; a += 16) {
        uint32_t symtab = u32(a + 12);
        if (!symtab || !in_image(symtab))
            continue;
        uint16_t cls_cnt = *(const uint16_t *)(uintptr_t)(symtab + 8);
        uint16_t cat_cnt = *(const uint16_t *)(uintptr_t)(symtab + 10);
        for (uint16_t i = 0; i < cls_cnt && g_nclass < MAX_CLASS; i++) {
            uint32_t cls = u32(symtab + 12 + 4 * i);
            if (in_image(cls))
                g_class[g_nclass++] = cls;
        }
        for (uint16_t i = 0; i < cat_cnt && g_ncat < MAX_CAT; i++) {
            uint32_t cat = u32(symtab + 12 + 4 * (cls_cnt + i));
            if (!in_image(cat) || !in_image(u32(cat + 4)))
                continue;
            g_cat[g_ncat].cls = (const char *)(uintptr_t)u32(cat + 4);
            g_cat[g_ncat].inst = u32(cat + 8);
            g_cat[g_ncat].meta = u32(cat + 12);
            fastfive_log("[objc] category %s (%s)\n", (const char *)(uintptr_t)u32(cat), g_cat[g_ncat].cls);
            g_ncat++;
        }
    }
    const macho_sect *cf = macho_sect_named(m, "__DATA", "__cfstring");
    if (cf) {
        g_cfstr_lo = cf->addr;
        g_cfstr_hi = cf->addr + cf->size;
    }
    fastfive_log("[objc] registered %d class(es):", g_nclass);
    for (int i = 0; i < g_nclass; i++)
        fastfive_log(" %s", (const char *)(uintptr_t)u32(g_class[i] + OC_NAME));
    fastfive_log("\n");
}

int fastfive_objc_is_cfstring(const void *p)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    return g_cfstr_hi && a >= g_cfstr_lo && a < g_cfstr_hi;
}

static uint32_t method_in_list(uint32_t mlist, const char *sel)
{
    if (!mlist || !in_image(mlist))
        return 0;
    uint32_t count = u32(mlist + 4);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t e = mlist + 8 + 12 * i;
        const char *name = (const char *)(uintptr_t)u32(e);
        if (name && !strcmp(name, sel))
            return u32(e + 8);
    }
    return 0;
}

static uint32_t category_imp(const char *cls, const char *sel, int meta)
{
    for (int i = 0; i < g_ncat; i++)
        if (!strcmp(g_cat[i].cls, cls)) {
            uint32_t imp = method_in_list(meta ? g_cat[i].meta : g_cat[i].inst, sel);
            if (imp)
                return imp;
        }
    return 0;
}

static uint32_t find_instance_imp(uint32_t cls, const char *sel)
{
    while (cls && is_registered(cls)) {
        uint32_t imp = method_in_list(u32(cls + OC_METHODS), sel);
        if (!imp)
            imp = category_imp((const char *)(uintptr_t)u32(cls + OC_NAME), sel, 0);
        if (imp)
            return imp;
        uint32_t super = u32(cls + OC_SUPER);
        cls = super ? class_by_name((const char *)(uintptr_t)super) : 0;
    }
    return 0;
}

static uint32_t find_class_imp(uint32_t cls, const char *sel)
{
    uint32_t meta = u32(cls + OC_ISA);
    uint32_t imp = in_image(meta) ? method_in_list(u32(meta + OC_METHODS), sel) : 0;
    return imp ? imp : category_imp((const char *)(uintptr_t)u32(cls + OC_NAME), sel, 1);
}

static struct fakecls { const char *name; } g_fake[128];
static int g_nfake;

static struct fakecls *fake_class(const char *name)
{
    for (int i = 0; i < g_nfake; i++)
        if (!strcmp(g_fake[i].name, name))
            return &g_fake[i];
    if (g_nfake >= (int)(sizeof g_fake / sizeof *g_fake))
        return &g_fake[0];
    g_fake[g_nfake].name = name;
    return &g_fake[g_nfake++];
}

static int is_fake(uint32_t p)
{
    return p >= (uint32_t)(uintptr_t)g_fake && p < (uint32_t)(uintptr_t)(g_fake + g_nfake);
}

const char *fastfive_objc_instance_class_name(const void *p)
{
    uint32_t s = (uint32_t)(uintptr_t)p;
    if (!s || in_image(s))
        return NULL;
    uint32_t isa = u32(s);
    if (is_registered(isa))
        return (const char *)(uintptr_t)u32(isa + OC_NAME);
    if (is_fake(isa))
        return ((struct fakecls *)(uintptr_t)isa)->name;
    return NULL;
}

void *fastfive_objc_last_eaglview;
void *fastfive_objc_last_window;
void *fastfive_objc_app_delegate;

__attribute__((force_align_arg_pointer, noinline))
static void cxx_construct(void *obj, uint32_t imp)
{
    ((void *(*)(void *, const char *))(uintptr_t)imp)(obj, ".cxx_construct");
}

void *fastfive_objc_new_instance(const char *name)
{
    uint32_t cls = class_by_name(name);
    uint32_t isz = cls ? u32(cls + OC_SIZE) : 64;
    if (isz < 16)
        isz = 16;
    void *obj = calloc(1, isz);
    if (obj)
        *(uint32_t *)obj = cls ? cls : (uint32_t)(uintptr_t)fake_class(name);
    if (obj && name && !strcmp(name, FASTFIVE_CLASS_VIEW)) {
        fastfive_objc_last_eaglview = obj;
        fastfive_log("[input] captured EAGLView instance 0x%08x\n", (unsigned)(uintptr_t)obj);
    }
    if (obj && name && !strcmp(name, FASTFIVE_CLASS_WINDOW))
        fastfive_objc_last_window = obj;
    if (obj && name && !strcmp(name, FASTFIVE_CLASS_DELEGATE))
        fastfive_objc_app_delegate = obj;
    if (obj && cls && (u32(cls + 16) & CLS_HAS_CXX_STRUCTORS)) {
        uint32_t ctor = find_instance_imp(cls, ".cxx_construct");
        if (ctor)
            cxx_construct(obj, ctor);
    }
    return obj;
}

static void *fnd_alloc(void *self, const char *sel, ...)
{
    (void)sel;
    return fastfive_objc_new_instance((const char *)self);
}

static void *fnd_self(void *self, const char *sel, ...) { (void)sel; return self; }

static void objc_unhandled(const char *cls, const char *sel, const void *self)
{
    fastfive_log("\n[objc] unhandled message [%s %s] (receiver 0x%08x)\n",
            cls ? cls : "?", sel ? sel : "?", (unsigned)(uintptr_t)self);
    fastfive_log("stopping: this Objective-C class/selector needs a shim before the game gets further\n");
    fastfive_fatal(7, "The game asked for something this port does not have yet: [%s %s].", cls ? cls : "?", sel ? sel : "?");
}

static int is_nsobject_init(const char *s)
{
    return !strcmp(s, "init") || !strcmp(s, "self") || !strcmp(s, "retain") ||
           !strcmp(s, "autorelease");
}
static int is_nsobject_noop(const char *s)
{
    return !strcmp(s, "release") || !strcmp(s, "drain") || !strcmp(s, "dealloc");
}

static const char *cocoa_super(const char *name)
{
    static const struct { const char *cls, *super; } m[] = {
        {"QTMovieView", "NSView"},     {"NSControl", "NSView"},
        {"NSButton", "NSControl"},     {"NSTextField", "NSControl"},
        {"NSView", "NSResponder"},     {"NSWindow", "NSResponder"},
        {"NSApplication", "NSResponder"}, {"NSResponder", "NSObject"},
        {"NSViewController", "NSResponder"}, {"NSMutableString", "NSString"},
        {"NSMutableData", "NSData"}, {"NSMutableDictionary", "NSDictionary"},
        {"NSMutableArray", "NSArray"}, {"NSMutableURLRequest", "NSURLRequest"},
        {"NSProgressIndicator", "NSView"}, {"WebView", "NSView"}, {"NSOpenPanel", "NSSavePanel"},
        {"NSSavePanel", "NSWindow"}, {NULL, NULL},
    };
    if (!name || !strcmp(name, "NSObject"))
        return NULL;
    for (int i = 0; m[i].cls; i++)
        if (!strcmp(m[i].cls, name))
            return m[i].super;
    return "NSObject";
}

static void *app_web_skipped(void *self, const char *sel, int lang)
{
    (void)self;
    fastfive_log("[objc] -[%s %s] (language %d): Gameloft's web page, offline in this port; skipped\n", FASTFIVE_CLASS_DELEGATE,
           sel, lang);
    return NULL;
}

static void *game_override(const char *cls, const char *sel)
{
    if (!strcmp(cls, FASTFIVE_CLASS_DELEGATE) && (!strcmp(sel, "openIGP:") || !strcmp(sel, "openGlLive:")))
        return (void *)app_web_skipped;
    return NULL;
}

void *fastfive_objc_lookup(void *self, const char *sel)
{
    uint32_t s = (uint32_t)(uintptr_t)self;
    if (!s)
        return NULL;

    if (fastfive_objc_is_cfstring(self)) {
        if (is_nsobject_init(sel))
            return (void *)fnd_self;
        if (is_nsobject_noop(sel))
            return NULL;
        uint32_t cimp = category_imp("NSString", sel, 0);
        if (cimp)
            return (void *)(uintptr_t)cimp;
        void *f = fastfive_fnd_instance_method("NSString", sel);
        if (f)
            return f;
        objc_unhandled("NSString", sel, self);
    }

    if (in_image(s)) {
        const char *name = (const char *)self;
        uint32_t cls = class_by_name(name);
        if (cls) {
            uint32_t imp = find_class_imp(cls, sel);
            if (imp)
                return (void *)(uintptr_t)imp;
        }
        uint32_t cimp = cls ? 0 : category_imp(name, sel, 1);
        if (cimp)
            return (void *)(uintptr_t)cimp;
        if (!strcmp(sel, "alloc") || !strcmp(sel, "new") || !strcmp(sel, "allocWithZone:"))
            return (void *)fnd_alloc;
        if (!strcmp(sel, "class") || !strcmp(sel, "self"))
            return (void *)fnd_self;
        for (const char *cn = name; cn;) {
            void *fimp = fastfive_fnd_class_method(cn, sel);
            if (fimp)
                return fimp;
            uint32_t c = class_by_name(cn);
            if (c) {
                uint32_t super = u32(c + OC_SUPER);
                cn = super ? (const char *)(uintptr_t)super : NULL;
            } else
                cn = cocoa_super(cn);
        }
        objc_unhandled(name, sel, self);
    }

    uint32_t isa = u32(s);
    const char *name;
    if (is_registered(isa)) {
        void *ov = game_override((const char *)(uintptr_t)u32(isa + OC_NAME), sel);
        if (ov)
            return ov;
        uint32_t imp = find_instance_imp(isa, sel);
        if (imp)
            return (void *)(uintptr_t)imp;
        name = (const char *)(uintptr_t)u32(isa + OC_NAME);
    } else if (is_fake(isa)) {
        name = ((struct fakecls *)(uintptr_t)isa)->name;
    } else {
        objc_unhandled("<unknown receiver>", sel, self);
        return NULL;
    }
    if (is_nsobject_init(sel))
        return (void *)fnd_self;
    if (is_nsobject_noop(sel))
        return NULL;
    for (const char *cn = name; cn;) {
        uint32_t cimp = category_imp(cn, sel, 0);
        if (cimp)
            return (void *)(uintptr_t)cimp;
        void *fimp = fastfive_fnd_instance_method(cn, sel);
        if (fimp)
            return fimp;
        uint32_t c = class_by_name(cn);
        if (c) {
            uint32_t super = u32(c + OC_SUPER);
            cn = super ? (const char *)(uintptr_t)super : NULL;
        } else {
            cn = cocoa_super(cn);
        }
    }
    objc_unhandled(name, sel, self);
    return NULL;
}

int fastfive_objc_responds(void *self, const char *sel)
{
    uint32_t s = (uint32_t)(uintptr_t)self;
    if (!s)
        return 0;
    uint32_t isa = u32(s);
    const char *name;
    if (is_registered(isa)) {
        if (find_instance_imp(isa, sel))
            return 1;
        name = (const char *)(uintptr_t)u32(isa + OC_NAME);
    } else if (is_fake(isa)) {
        name = ((struct fakecls *)(uintptr_t)isa)->name;
    } else {
        return 0;
    }
    if (is_nsobject_init(sel) || is_nsobject_noop(sel))
        return 1;
    for (const char *cn = name; cn;) {
        if (fastfive_fnd_instance_method(cn, sel))
            return 1;
        uint32_t c = class_by_name(cn);
        if (c) {
            uint32_t super = u32(c + OC_SUPER);
            cn = super ? (const char *)(uintptr_t)super : NULL;
        } else {
            cn = cocoa_super(cn);
        }
    }
    return 0;
}

void *fastfive_objc_super_lookup(void *superptr, const char *sel)
{
    const uint32_t *sup = superptr;
    if (!sup)
        return NULL;
    uint32_t sclass = sup[1];
    const char *clsname;
    if (is_registered(sclass))
        clsname = (const char *)(uintptr_t)u32(sclass + OC_NAME);
    else if (in_image(sclass))
        clsname = (const char *)(uintptr_t)sclass;
    else
        return NULL;

    uint32_t c = class_by_name(clsname);
    if (c) {
        uint32_t imp = find_instance_imp(c, sel);
        if (imp)
            return (void *)(uintptr_t)imp;
    }
    if (is_nsobject_init(sel))
        return (void *)fnd_self;
    if (is_nsobject_noop(sel))
        return NULL;
    for (const char *cn = clsname; cn;) {
        uint32_t cimp = category_imp(cn, sel, 0);
        if (cimp)
            return (void *)(uintptr_t)cimp;
        void *f = fastfive_fnd_instance_method(cn, sel);
        if (f)
            return f;
        uint32_t cc = class_by_name(cn);
        if (!cc) {
            cn = cocoa_super(cn);
            continue;
        }
        uint32_t s2 = u32(cc + OC_SUPER);
        cn = s2 ? (const char *)(uintptr_t)s2 : NULL;
    }
    objc_unhandled(clsname, sel, superptr);
    return NULL;
}

void *fastfive_objc_stret_lookup(void *self, const char *sel)
{
    uint32_t s = (uint32_t)(uintptr_t)self;
    if (!s)
        return NULL;
    if (!in_image(s)) {
        uint32_t isa = u32(s);
        if (is_registered(isa)) {
            uint32_t imp = find_instance_imp(isa, sel);
            if (imp)
                return (void *)(uintptr_t)imp;
        }
    }
    const char *cn = fastfive_objc_instance_class_name(self);
    if (!cn && in_image(s))
        cn = (const char *)self;
    for (const char *c = cn; c;) {
        void *f = fastfive_fnd_stret_method(c, sel);
        if (f)
            return f;
        uint32_t cc = class_by_name(c);
        if (cc) {
            uint32_t sup = u32(cc + OC_SUPER);
            c = sup ? (const char *)(uintptr_t)sup : NULL;
        } else {
            c = cocoa_super(c);
        }
    }
    objc_unhandled(cn ? cn : "?", sel, self);
    return NULL;
}

extern void fastfive_objc_msgSend_fpret(void);
extern void fastfive_objc_msgSendSuper(void);
extern void fastfive_objc_msgSend_stret(void);

static void objc_exc_noop(void *data) { (void)data; }
static void *objc_exc_extract(void *data) { (void)data; return NULL; }
static void objc_exc_throw(void *exc)
{
    (void)exc;
    fastfive_log("\n[objc] objc_exception_throw -- unhandled ObjC exception, stopping\n");
    fastfive_fatal(8, "The game stopped on an Objective-C error (an exception nothing caught).");
}

static void objc_set_property(void *self, const char *cmd, int32_t offset, void *val, int atomic, int copy)
{
    (void)cmd; (void)atomic; (void)copy;
    if (self)
        *(void **)((char *)self + offset) = val;
}

static void objc_enum_mutation(void *obj)
{
    fastfive_log("[objc] objc_enumerationMutation on 0x%08x (ignored)\n", (unsigned)(uintptr_t)obj);
}

const host_symbol fastfive_host_symbols_objc[] = {
    FN("_objc_setProperty", objc_set_property),
    FN("_objc_enumerationMutation", objc_enum_mutation),
    FN("_objc_msgSend", fastfive_objc_msgSend),
    FN("_objc_msgSend_fpret", fastfive_objc_msgSend_fpret),
    FN("_objc_msgSendSuper", fastfive_objc_msgSendSuper),
    FN("_objc_msgSend_stret", fastfive_objc_msgSend_stret),
    FN("_objc_exception_try_enter", objc_exc_noop),
    FN("_objc_exception_try_exit", objc_exc_noop),
    FN("_objc_exception_extract", objc_exc_extract),
    FN("_objc_exception_throw", objc_exc_throw),

    {NULL, NULL},
};
