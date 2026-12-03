#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "compat.h"
#ifndef _WIN32
#include <SDL3/SDL_events.h>
#endif

#include "game.h"
#include "layout.h"
#include "log.h"
#include "p2p.h"
#include "shims.h"

#define FN(mach_name, host_fn) {mach_name, (void *)(host_fn)}

#define kAudioUnitProperty_MaximumFramesPerSlice 14
#define kAudioUnitProperty_SetRenderCallback 23
#define kAudioUnitErr_InvalidProperty (-10879)

typedef void *(*msg_t)(void *self, const char *sel, ...);

static int in_image(const void *p)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    return a >= FASTFIVE_RESERVE_START && a < FASTFIVE_MACHO_END;
}

static void appkit_exedir(char *out, size_t n)
{
    char exe[MAX_PATH];
    DWORD k = GetModuleFileNameA(NULL, exe, (DWORD)sizeof exe);
    if (!k || k >= sizeof exe) { out[0] = 0; return; }
    char *slash = strrchr(exe, FASTFIVE_DIRSEP);
    if (slash) slash[1] = 0; else exe[0] = 0;
    snprintf(out, n, "%s", exe);
    out[n - 1] = 0;
}

static char g_cache_dir[MAX_PATH + 32];
static INIT_ONCE g_cache_once = INIT_ONCE_STATIC_INIT;
static volatile LONG g_dirs_logged;

static BOOL CALLBACK cache_dir_init(PINIT_ONCE once, void *param, void **ctx)
{
    (void)once;
    (void)param;
    (void)ctx;
    char exedir[MAX_PATH];
    appkit_exedir(exedir, sizeof exedir);
    if (exedir[0])
        snprintf(g_cache_dir, sizeof g_cache_dir, "%scache", exedir);
    else
        snprintf(g_cache_dir, sizeof g_cache_dir, "cache");
    g_cache_dir[sizeof g_cache_dir - 1] = 0;
    return TRUE;
}

static void *shim_NSSearchPathForDirectoriesInDomains(int dir, int mask, int expand)
{
    (void)mask;
    (void)expand;
    InitOnceExecuteOnce(&g_cache_once, cache_dir_init, NULL, NULL);
    if (GetFileAttributesA(g_cache_dir) == INVALID_FILE_ATTRIBUTES)
        CreateDirectoryA(g_cache_dir, NULL);
    LONG bit = (dir >= 0 && dir < 31) ? (1L << dir) : (1L << 31);
    if (!(InterlockedOr(&g_dirs_logged, bit) & bit))
        fastfive_log("[dirs] NSSearchPath dir=%d -> %s\n", dir, g_cache_dir);
    return fastfive_make_nsarray1(fastfive_make_nsstring(g_cache_dir));
}

static void au_fourcc(char out[5], uint32_t v)
{
    out[0] = (char)(v >> 24); out[1] = (char)(v >> 16);
    out[2] = (char)(v >> 8);  out[3] = (char)v; out[4] = 0;
    for (int i = 0; i < 4; i++)
        if ((unsigned char)out[i] < 32 || (unsigned char)out[i] > 126) out[i] = '.';
}

void    *fastfive_au_render_cb;
void    *fastfive_au_render_refcon;
double   fastfive_au_sample_rate = 44100.0;
uint32_t fastfive_au_channels = 2, fastfive_au_bits = 16, fastfive_au_format_flags, fastfive_au_fmtid;

static void *audio_find_next(void *inComponent, void *desc)
{
    (void)inComponent;
    if (desc) {
        const uint32_t *d = (const uint32_t *)desc;
        char t[5], s[5], m[5];
        au_fourcc(t, d[0]); au_fourcc(s, d[1]); au_fourcc(m, d[2]);
        fastfive_log("[audio] AudioComponentFindNext type='%s' sub='%s' manu='%s'\n", t, s, m);
    }
    return (void *)1;
}
static int audio_instance_new(void *comp, void **outInstance)
{
    (void)comp;
    if (outInstance)
        *outInstance = (void *)1;
    fastfive_log("[audio] AudioComponentInstanceNew -> handle 1\n");
    return 0;
}
static int audio_set_property(void *unit, uint32_t id, uint32_t scope, uint32_t elem,
                              const void *data, uint32_t size)
{
    (void)unit;
    fastfive_log("[audio] AudioUnitSetProperty id=%u scope=%u elem=%u size=%u\n", id, scope, elem, size);
    if (id == 8 && data && size >= 40) {
        double sr; uint32_t f[8];
        memcpy(&sr, data, 8);
        memcpy(f, (const unsigned char *)data + 8, 32);
        char fid[5]; au_fourcc(fid, f[0]);
        fastfive_au_sample_rate = sr; fastfive_au_fmtid = f[0]; fastfive_au_format_flags = f[1];
        fastfive_au_channels = f[5]; fastfive_au_bits = f[6];
        fastfive_log("[audio]   StreamFormat sr=%.0f fmtid='%s' flags=0x%x bytesPerPkt=%u framesPerPkt=%u "
                "bytesPerFrame=%u chans=%u bitsPerChan=%u\n",
                sr, fid, f[1], f[2], f[3], f[4], f[5], f[6]);
    }
    if (id == kAudioUnitProperty_SetRenderCallback && data && size >= 8) {
        void *const *p = (void *const *)data;
        fastfive_au_render_cb = p[0]; fastfive_au_render_refcon = p[1];
        fastfive_log("[audio]   SetRenderCallback proc=%p refcon=%p\n", p[0], p[1]);
    }
    return 0;
}
static int audio_output_start(void *unit)
{
    (void)unit;
    fastfive_log("[audio] AudioOutputUnitStart (cb=%p refcon=%p sr=%.0f ch=%u bits=%u flags=0x%x)\n",
            fastfive_au_render_cb, fastfive_au_render_refcon, fastfive_au_sample_rate,
            fastfive_au_channels, fastfive_au_bits, fastfive_au_format_flags);
    fastfive_audio_start();
    return 0;
}
static int audio_output_stop(void *unit)
{
    (void)unit;
    fastfive_log("[audio] AudioOutputUnitStop\n");
    fastfive_audio_stop();
    return 0;
}
static int audio_get_property(void *unit, uint32_t id, uint32_t scope, uint32_t elem,
                              void *data, uint32_t *size)
{
    (void)unit;
    fastfive_log("[audio] AudioUnitGetProperty id=%u scope=%u elem=%u\n", id, scope, elem);
    if (id == kAudioUnitProperty_MaximumFramesPerSlice && data && size && *size >= 4) {
        uint32_t frames = fastfive_audio_frames();
        memcpy(data, &frames, 4);
        *size = 4;
        fastfive_log("[audio]   MaximumFramesPerSlice -> %u\n", frames);
        return 0;
    }
    return kAudioUnitErr_InvalidProperty;
}
static int audio_ok(void) { return 0; }

static void *cf_null(void) { return NULL; }
static int cf_zero(void) { return 0; }
static void *cf_main_bundle(void) { return (void *)1; }

static int io_zero_out3(uint32_t a, void *b, uint32_t *out) { (void)a; (void)b; if (out) *out = 0; return 0; }
static int io_masterport(int bootstrap, uint32_t *portOut) { (void)bootstrap; if (portOut) *portOut = 0; return 0; }
static uint32_t g_io_master_port_default;

static int shim_Gestalt(uint32_t selector, int *response) { (void)selector; if (response) *response = 0; return 0; }

#define SC_REACHABLE   (1u << 1)
#define SC_IS_DIRECT   (1u << 17)
#define SC_AF_INET     2
#define LINK_LOCAL_NET 0xa9fe0000u
#define LINK_LOCAL_MASK 0xffff0000u
static char g_sc_reach_dummy, g_sc_reach_link;
static void *sc_reach_create_name(void *allocator, const void *target) { (void)allocator; (void)target; return &g_sc_reach_dummy; }
static void *sc_reach_create_addr(void *allocator, const void *target)
{
    (void)allocator;
    const uint8_t *sa = target;
    if (sa && sa[1] == SC_AF_INET) {
        uint32_t a = (uint32_t)sa[4] << 24 | (uint32_t)sa[5] << 16 | (uint32_t)sa[6] << 8 | sa[7];
        if ((a & LINK_LOCAL_MASK) == LINK_LOCAL_NET)
            return &g_sc_reach_link;
    }
    return &g_sc_reach_dummy;
}
static int sc_reach_get_flags(void *ref, uint32_t *flagsOut)
{
    if (flagsOut)
        *flagsOut = ref == &g_sc_reach_link && p2p_enabled() ? SC_REACHABLE | SC_IS_DIRECT : 0;
    return 1;
}

static void shim_NSLog(void *format, ...)
{
    const char *s = NULL;
    if (in_image(format)) {
        const char *cand = *(const char *const *)((const char *)format + 8);
        if (in_image(cand))
            s = cand;
    } else {
        s = fastfive_nsstring_cstr(format);
    }
    if (!s) {
        fastfive_log("[NSLog] (game log message)\n");
        return;
    }
    char out[2048];
    va_list ap;
    va_start(ap, format);
    fastfive_nsformat(out, sizeof out, s, ap);
    va_end(ap);
    fastfive_log("[NSLog] %s\n", out);
}

static void *g_nsapp;
void *fastfive_appkit_nsapp(void) { return g_nsapp; }

static void *g_c_viewframe, *g_c_wswake, *g_c_wssleep, *g_c_pboard,
            *g_c_country, *g_c_bundlever,
            *g_c_cf_rl_default, *g_c_err_url;

static char g_cf_type_array_cb[64];
static void *g_cf_alloc_default;

void fastfive_appkit_init_constants(void)
{
    g_c_viewframe   = fastfive_make_nsstring("NSViewGlobalFrameDidChangeNotification");
    g_c_wswake      = fastfive_make_nsstring("NSWorkspaceDidWakeNotification");
    g_c_wssleep     = fastfive_make_nsstring("NSWorkspaceWillSleepNotification");
    g_c_pboard      = fastfive_make_nsstring("NSStringPboardType");
    g_c_country     = fastfive_make_nsstring("kCFLocaleCountryCode");
    g_c_bundlever   = fastfive_make_nsstring("CFBundleVersion");
    g_c_cf_rl_default = fastfive_make_nsstring("kCFRunLoopDefaultMode");
    g_c_err_url     = fastfive_make_nsstring("NSErrorFailingURLStringKey");
}

int fastfive_timers_fire(void);
double fastfive_timers_wait(void);

__attribute__((force_align_arg_pointer, noinline))
static void run_loop_turn(void *delegate)
{
    msg_t msg = (msg_t)(void *)fastfive_objc_msgSend;
    fastfive_input_pump();
    static int will_update = -1;
    if (will_update < 0)
        will_update = delegate && fastfive_objc_responds(delegate, "applicationWillUpdate:");
    if (will_update)
        msg(delegate, "applicationWillUpdate:", NULL);
    fastfive_timers_fire();
}

__attribute__((force_align_arg_pointer))
static int shim_NSApplicationMain(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    msg_t msg = (msg_t)(void *)fastfive_objc_msgSend;

    fastfive_log("[appkit] NSApplicationMain: making NSApp and the " FASTFIVE_CLASS_DELEGATE " (MainWindow_Mac.nib)\n");
    g_nsapp = fastfive_objc_new_instance("NSApplication");
    void *delegate = fastfive_objc_new_instance(FASTFIVE_CLASS_DELEGATE);
    void *note = fastfive_objc_new_instance("NSNotification");
    if (note)
        ((void **)note)[1] = g_nsapp;
    if (fastfive_objc_responds(delegate, "applicationWillFinishLaunching:"))
        msg(delegate, "applicationWillFinishLaunching:", note);
    fastfive_log("[appkit] -> -applicationDidFinishLaunching:\n");
    msg(delegate, "applicationDidFinishLaunching:", note);
    fastfive_log("[appkit] -applicationDidFinishLaunching: returned; running the event loop\n");
    if (fastfive_objc_responds(delegate, "applicationDidBecomeActive:"))
        msg(delegate, "applicationDidBecomeActive:", note);

    for (;;) {
        fastfive_game_between_frames();
        run_loop_turn(delegate);
        double w = fastfive_timers_wait();
        if (w > 0.0015) {
            DWORD ms = (DWORD)((w - 0.001) * 1000.0);
            if (ms > 100)
                ms = 100;
#ifdef _WIN32
            MsgWaitForMultipleObjectsEx(0, NULL, ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
#else
            SDL_WaitEventTimeout(NULL, (Sint32)ms);
#endif
        } else if (w > 0)
            fastfive_wait_s(w);
    }
    return 0;
}

static int shim_CFRunLoopRunInMode(void *mode, double seconds, int ret_after)
{
    (void)mode;
    (void)seconds;
    (void)ret_after;
    extern void *fastfive_objc_app_delegate;
    run_loop_turn(fastfive_objc_app_delegate);
    return 3;
}

static char g_cv_link;
static void *g_cv_cb, *g_cv_ctx;
static int cv_create(void **out) { if (out) *out = &g_cv_link; return 0; }
static int cv_set_cb(void *link, void *cb, void *ctx) { (void)link; g_cv_cb = cb; g_cv_ctx = ctx; return 0; }
static int cv_zero(void) { return 0; }

static uint32_t g_vendor_data[2];
static void *io_search_property(uint32_t entry, const char *plane, void *key, void *alloc, uint32_t opts)
{
    (void)entry; (void)plane; (void)key; (void)alloc; (void)opts;
    if (!g_vendor_data[1]) {
#ifdef _WIN32
        DISPLAY_DEVICEA dd;
        memset(&dd, 0, sizeof dd);
        dd.cb = sizeof dd;
        for (DWORD i = 0; EnumDisplayDevicesA(NULL, i, &dd, 0); i++)
            if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) {
                const char *v = strstr(dd.DeviceID, "VEN_");
                if (v)
                    g_vendor_data[0] = (uint32_t)strtoul(v + 4, NULL, 16);
                break;
            }
#else
        for (int i = 0; i < 8 && !g_vendor_data[0]; i++) {
            char p[64], v[16] = "";
            snprintf(p, sizeof p, "/sys/class/drm/card%d/device/vendor", i);
            FILE *f = fopen(p, "r");
            if (f) {
                if (fgets(v, sizeof v, f))
                    g_vendor_data[0] = (uint32_t)strtoul(v, NULL, 16);
                fclose(f);
            }
        }
#endif
        g_vendor_data[1] = 1;
        fastfive_log("[iokit] display vendor-id 0x%04x\n", g_vendor_data[0]);
    }
    return g_vendor_data;
}
static const void *cf_data_bytes(const void *d) { return d; }
static uint32_t cg_display_service_port(uint32_t display) { (void)display; return 1; }

struct cf_marray { uint32_t n, cap; const void **v; };
static void *cf_array_create_mutable(void *alloc, long cap, const void *cb)
{
    (void)alloc; (void)cap; (void)cb;
    return calloc(1, sizeof(struct cf_marray));
}
static void cf_array_append(struct cf_marray *a, const void *v)
{
    if (!a)
        return;
    if (a->n == a->cap) {
        uint32_t c = a->cap ? a->cap * 2 : 8;
        const void **nv = realloc(a->v, c * sizeof *nv);
        if (!nv)
            return;
        a->v = nv;
        a->cap = c;
    }
    a->v[a->n++] = v;
}
static void cf_array_remove_all(struct cf_marray *a) { if (a) a->n = 0; }

static const char *ns_selector_from_string(void *s)
{
    const char *c = fastfive_nsstring_cstr(s);
    return c ? _strdup(c) : NULL;
}

static int sc_true(void) { return 1; }

const host_symbol fastfive_host_symbols_appkit[] = {
    FN("_CFRunLoopRunInMode", shim_CFRunLoopRunInMode),
    FN("_kCFRunLoopDefaultMode", &g_c_cf_rl_default),
    FN("_NSErrorFailingURLStringKey", &g_c_err_url),
    FN("_NSSelectorFromString", ns_selector_from_string),
    FN("_CVDisplayLinkCreateWithActiveCGDisplays", cv_create),
    FN("_CVDisplayLinkSetOutputCallback", cv_set_cb),
    FN("_CVDisplayLinkSetCurrentCGDisplayFromOpenGLContext", cv_zero),
    FN("_CVDisplayLinkIsRunning", cv_zero),
    FN("_CVDisplayLinkStop", cv_zero),
    FN("_CVDisplayLinkRelease", cv_zero),
    FN("_IORegistryEntrySearchCFProperty", io_search_property),
    FN("_CFDataGetBytePtr", cf_data_bytes),
    FN("_CGDisplayIOServicePort", cg_display_service_port),
    FN("_CFArrayCreateMutable", cf_array_create_mutable),
    FN("_CFArrayAppendValue", cf_array_append),
    FN("_CFArrayRemoveAllValues", cf_array_remove_all),
    FN("_SCNetworkReachabilityScheduleWithRunLoop", sc_true),
    FN("_SCNetworkReachabilityUnscheduleFromRunLoop", sc_true),
    FN("_SCNetworkReachabilitySetCallback", sc_true),
    FN("_NSApplicationMain", shim_NSApplicationMain),
    FN("_NSApp", &g_nsapp),
    FN("_NSLog", shim_NSLog),
    FN("_NSSearchPathForDirectoriesInDomains", shim_NSSearchPathForDirectoriesInDomains),
    FN("_AudioComponentFindNext", audio_find_next),
    FN("_AudioComponentInstanceNew", audio_instance_new),
    FN("_AudioComponentInstanceDispose", audio_ok),
    FN("_AudioUnitInitialize", audio_ok),
    FN("_AudioUnitUninitialize", audio_ok),
    FN("_AudioUnitSetProperty", audio_set_property),
    FN("_AudioUnitGetProperty", audio_get_property),
    FN("_AudioOutputUnitStart", audio_output_start),
    FN("_AudioOutputUnitStop", audio_output_stop),
    FN("_CFRelease", cf_zero),
    FN("_CFBundleGetMainBundle", cf_main_bundle),
    FN("_CFBundleGetValueForInfoDictionaryKey", cf_null),
    FN("_CFDictionaryGetValue", cf_null),
    FN("_CFNumberGetValue", cf_zero),
    FN("_CFBooleanGetValue", cf_zero),
    FN("_CFArrayCreate", cf_null),
    FN("_CFAllocatorGetDefault", cf_null),
    FN("_IOServiceMatching", cf_null),
    FN("_IOBSDNameMatching", cf_null),
    FN("_IOServiceGetMatchingService", cf_null),
    FN("_IOServiceGetMatchingServices", io_zero_out3),
    FN("_IORegistryEntryGetParentEntry", io_zero_out3),
    FN("_IORegistryEntryCreateCFProperty", cf_null),
    FN("_IOMasterPort", io_masterport),
    FN("_IOIteratorNext", cf_zero),
    FN("_IOObjectRelease", cf_zero),
    FN("_kIOMasterPortDefault", &g_io_master_port_default),
    FN("_Gestalt", shim_Gestalt),
    FN("_SCNetworkReachabilityCreateWithAddress", sc_reach_create_addr),
    FN("_SCNetworkReachabilityCreateWithName", sc_reach_create_name),
    FN("_SCNetworkReachabilityGetFlags", sc_reach_get_flags),
    FN("_NSViewGlobalFrameDidChangeNotification", &g_c_viewframe),
    FN("_NSWorkspaceDidWakeNotification", &g_c_wswake),
    FN("_NSWorkspaceWillSleepNotification", &g_c_wssleep),
    FN("_NSStringPboardType", &g_c_pboard),
    FN("_NSLocaleCountryCode", &g_c_country),
    FN("_kCFTypeArrayCallBacks", &g_cf_type_array_cb),
    FN("_kCFAllocatorDefault", &g_cf_alloc_default),
    FN("_kCFBundleVersionKey", &g_c_bundlever),

    {NULL, NULL},
};
