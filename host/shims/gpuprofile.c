#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#ifdef _WIN32
#include <d3d11.h>
#include <dxgi.h>
#else
#include <dirent.h>
#endif

#include "log.h"
#include "shims.h"
#include "gpuprofile.h"

#define PCI_VENDOR_AMD    0x1002u
#define PCI_VENDOR_NVIDIA 0x10deu
#define PCI_VENDOR_INTEL  0x8086u

static const char *const software_names[] = {
    "llvmpipe", "softpipe", "swrast", "gdi generic", "basic render", "svga3d", "virgl", "virtio", NULL,
};
static const char *const amd_discrete_names[] = {
    "radeon rx", " rx ", "radeon pro", "firepro", "radeon hd", "radeon r9", "radeon vii", "instinct", NULL,
};
static const char *const amd_integrated_names[] = {
    "graphics", "renoir", "cezanne", "lucienne", "barcelo", "rembrandt", "phoenix", "hawk point", "raphael",
    "mendocino", "vangogh", "van gogh", "picasso", "raven", "stoney", "carrizo", "bristol", "kaveri", "kabini",
    "mullins", "beema", "strix", "krackan", "gfx1103", "gfx1150", "gfx1151", "gfx1152", NULL,
};
static const char *const intel_discrete_names[] = {
    "arc(tm) a", "arc a", "arc(tm) b", "arc b", "arc(tm) pro", "arc pro", "(dg1)", "(dg2)", "iris(r) xe max", NULL,
};
static const char *const apu_suffixes = "ms";
enum { APU_MODEL_DIGITS = 3 };

#define GPU_NAME_MAX 128
#define GPU_NAME_FIT 28
#define ASCII_LAST   0x7e
static const char *const name_noise[] = {
    "(TM)", "(R)", " with Max-Q Design", " Laptop GPU", " Laptop", NULL,
};
static const char *const name_prefixes[] = {"Mesa ", NULL};
static const char *const vendor_prefixes[] = {"NVIDIA ", "AMD ", "ATI ", "Intel ", NULL};
static char g_name[GPU_NAME_MAX];

static int starts(const char *s, const char *w)
{
    size_t i = 0;
    while (w[i] && s[i] && tolower((unsigned char)s[i]) == tolower((unsigned char)w[i]))
        i++;
    return !w[i];
}

static int has(const char *s, const char *w)
{
    for (; s && *s; s++)
        if (starts(s, w))
            return 1;
    return 0;
}

static int has_any(const char *s, const char *const *list)
{
    for (; *list; list++)
        if (has(s, *list))
            return 1;
    return 0;
}

static int amd_apu_model(const char *s)
{
    for (; s && *s; s++) {
        if (!starts(s, "radeon"))
            continue;
        const char *p = s + strlen("radeon");
        if (starts(p, "(tm)"))
            p += strlen("(tm)");
        while (*p == ' ')
            p++;
        int d = 0;
        while (isdigit((unsigned char)p[d]))
            d++;
        if (d == APU_MODEL_DIGITS && p[d] && strchr(apu_suffixes, tolower((unsigned char)p[d])))
            return 1;
    }
    return 0;
}

static unsigned vendor_of(const char *vendor, const char *renderer)
{
    if (has(vendor, "nvidia") || has(renderer, "nvidia") || has(renderer, "geforce") || has(renderer, "quadro"))
        return PCI_VENDOR_NVIDIA;
    if (has(vendor, "ati technologies") || has(vendor, "amd") || has(vendor, "advanced micro") || has(renderer, "radeon") || has(renderer, "amd "))
        return PCI_VENDOR_AMD;
    if (has(vendor, "intel") || has(renderer, "intel"))
        return PCI_VENDOR_INTEL;
    return 0;
}

static int by_name(unsigned vid, const char *renderer)
{
    if (has_any(renderer, software_names) || has(renderer, "apple m") || has(renderer, "tegra"))
        return FASTFIVE_GPU_INTEGRATED;
    if (vid == PCI_VENDOR_NVIDIA)
        return FASTFIVE_GPU_DISCRETE;
    if (vid == PCI_VENDOR_AMD) {
        if (has_any(renderer, amd_discrete_names))
            return FASTFIVE_GPU_DISCRETE;
        return has_any(renderer, amd_integrated_names) || amd_apu_model(renderer) ? FASTFIVE_GPU_INTEGRATED
                                                                                  : FASTFIVE_GPU_DISCRETE;
    }
    if (vid == PCI_VENDOR_INTEL)
        return has_any(renderer, intel_discrete_names) ? FASTFIVE_GPU_DISCRETE : FASTFIVE_GPU_INTEGRATED;
    return FASTFIVE_GPU_UNKNOWN;
}

static void cut(char *s, size_t at, size_t n)
{
    memmove(s + at, s + at + n, strlen(s + at + n) + 1);
}

static void drop_prefix(char *s, const char *const *list)
{
    for (; *list; list++)
        if (starts(s, *list)) {
            cut(s, 0, strlen(*list));
            return;
        }
}

static void clean_name(char *out, size_t n, const char *src)
{
    size_t k = 0;
    for (; src && *src && *src != '/' && k + 1 < n; src++)
        if ((unsigned char)*src >= ' ' && (unsigned char)*src <= ASCII_LAST)
            out[k++] = *src;
    out[k] = 0;
    for (const char *const *w = name_noise; *w; w++)
        for (size_t i = 0; out[i];)
            if (starts(out + i, *w))
                cut(out, i, strlen(*w));
            else
                i++;
    for (char *o; (o = strchr(out, '('));) {
        char *c = strchr(o, ')');
        cut(out, (size_t)(o - out), c ? (size_t)(c - o) + 1 : strlen(o));
    }
    k = 0;
    for (size_t i = 0; out[i]; i++)
        if (out[i] != ' ' || (k && out[k - 1] != ' '))
            out[k++] = out[i];
    while (k && out[k - 1] == ' ')
        k--;
    out[k] = 0;
    drop_prefix(out, name_prefixes);
    if (strlen(out) > GPU_NAME_FIT)
        drop_prefix(out, vendor_prefixes);
    if (strlen(out) > GPU_NAME_FIT) {
        out[GPU_NAME_FIT + 1] = 0;
        char *sp = strrchr(out, ' ');
        if (sp)
            *sp = 0;
        else
            out[GPU_NAME_FIT] = 0;
    }
}

const char *fastfive_gpu_name(void)
{
    return g_name;
}

const char *fastfive_gpu_profile_name(int kind)
{
    return kind == FASTFIVE_GPU_INTEGRATED ? "integrated" : kind == FASTFIVE_GPU_DISCRETE ? "discrete" : "unknown";
}

static int forced_profile(void)
{
    const char *v = fastfive_getenv("FASTFIVE_GPU_PROFILE");
    if (!v || !*v || !_stricmp(v, "auto"))
        return FASTFIVE_GPU_UNKNOWN;
    if (!_stricmp(v, "integrated"))
        return FASTFIVE_GPU_INTEGRATED;
    if (!_stricmp(v, "discrete"))
        return FASTFIVE_GPU_DISCRETE;
    fastfive_log("[gpu] GPU_PROFILE=%s is not auto, integrated or discrete: auto\n", v);
    return FASTFIVE_GPU_UNKNOWN;
}

#ifdef _WIN32

#define MAX_ADAPTERS  8
#define PROBE_WAIT_MS 2000
#define MS_PER_S      1000.0
#define NAME_MAX_LEN  128

typedef HRESULT(WINAPI *create_factory_fn)(const IID *, void **);
static const GUID iid_dxgi_factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};

static struct { unsigned vendor; int uma; char name[NAME_MAX_LEN]; } g_ad[MAX_ADAPTERS];
static int g_nad;
static HANDLE g_probe;

static DWORD WINAPI probe_main(LPVOID arg)
{
    (void)arg;
    HMODULE dxgi = LoadLibraryA("dxgi.dll"), d3d = LoadLibraryA("d3d11.dll");
    create_factory_fn mk = dxgi ? (create_factory_fn)(uintptr_t)GetProcAddress(dxgi, "CreateDXGIFactory1") : NULL;
    PFN_D3D11_CREATE_DEVICE dev_of = d3d ? (PFN_D3D11_CREATE_DEVICE)(uintptr_t)GetProcAddress(d3d, "D3D11CreateDevice")
                                         : NULL;
    IDXGIFactory1 *f = NULL;
    if (!mk || !dev_of || FAILED(mk(&iid_dxgi_factory1, (void **)&f)))
        return 0;
    IDXGIAdapter1 *a = NULL;
    for (UINT i = 0; g_nad < MAX_ADAPTERS && SUCCEEDED(f->lpVtbl->EnumAdapters1(f, i, &a)); i++) {
        DXGI_ADAPTER_DESC1 d;
        if (FAILED(a->lpVtbl->GetDesc1(a, &d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            a->lpVtbl->Release(a);
            continue;
        }
        int uma = -1;
        ID3D11Device *dev = NULL;
        if (SUCCEEDED(dev_of((IDXGIAdapter *)a, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev,
                             NULL, NULL))) {
            D3D11_FEATURE_DATA_D3D11_OPTIONS2 o;
            memset(&o, 0, sizeof o);
            if (SUCCEEDED(dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_D3D11_OPTIONS2, &o, sizeof o)))
                uma = o.UnifiedMemoryArchitecture ? 1 : 0;
            dev->lpVtbl->Release(dev);
        }
        g_ad[g_nad].vendor = d.VendorId;
        g_ad[g_nad].uma = uma;
        if (!WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, g_ad[g_nad].name, NAME_MAX_LEN, NULL, NULL))
            g_ad[g_nad].name[0] = 0;
        g_nad++;
        a->lpVtbl->Release(a);
    }
    f->lpVtbl->Release(f);
    return 0;
}

void fastfive_gpu_probe_start(void)
{
    if (!g_probe && forced_profile() == FASTFIVE_GPU_UNKNOWN)
        g_probe = CreateThread(NULL, 0, probe_main, NULL, 0, NULL);
}

static int by_platform(unsigned vid, const char *renderer, const char **how, const char **name)
{
    if (!g_probe)
        fastfive_gpu_probe_start();
    DWORD r = g_probe ? WaitForSingleObject(g_probe, 0) : WAIT_FAILED;
    if (r == WAIT_TIMEOUT) {
        LARGE_INTEGER hz, t0, t1;
        QueryPerformanceFrequency(&hz);
        QueryPerformanceCounter(&t0);
        r = WaitForSingleObject(g_probe, PROBE_WAIT_MS);
        QueryPerformanceCounter(&t1);
        fastfive_log("[gpu] the window waited %.0f ms for the Direct3D 11 probe\n",
                     (double)(t1.QuadPart - t0.QuadPart) * MS_PER_S / (double)hz.QuadPart);
    }
    if (r != WAIT_OBJECT_0) {
        *how = "D3D11 not answered";
        return FASTFIVE_GPU_UNKNOWN;
    }
    int pick = -1;
    for (int i = 0; i < g_nad; i++) {
        fastfive_log("[gpu] adapter %d: %s, vendor 0x%04x, unified memory %s\n", i, g_ad[i].name, g_ad[i].vendor,
                     g_ad[i].uma < 0 ? "not reported" : g_ad[i].uma ? "yes" : "no");
        if (g_ad[i].vendor == vid && (pick < 0 || (g_ad[i].name[0] && has(renderer, g_ad[i].name))))
            pick = i;
    }
    if (pick >= 0 && g_ad[pick].name[0])
        *name = g_ad[pick].name;
    if (pick < 0 || g_ad[pick].uma < 0) {
        *how = pick < 0 ? "no D3D11 adapter of the GL vendor" : "D3D11 without unified memory report";
        return FASTFIVE_GPU_UNKNOWN;
    }
    *how = "D3D11 unified memory";
    return g_ad[pick].uma ? FASTFIVE_GPU_INTEGRATED : FASTFIVE_GPU_DISCRETE;
}

#else

#define DRM_DIR   "/sys/class/drm"
#define CARD_NAME "card"
#define VENDOR_FILE "/device/vendor"

void fastfive_gpu_probe_start(void)
{
}

static int by_platform(unsigned vid, const char *renderer, const char **how, const char **name)
{
    (void)renderer;
    (void)name;
    DIR *d = opendir(DRM_DIR);
    if (!d) {
        *how = "no " DRM_DIR;
        return FASTFIVE_GPU_UNKNOWN;
    }
    int cards = 0, bus = -1;
    struct dirent *e;
    while ((e = readdir(d))) {
        const char *n = e->d_name;
        if (strncmp(n, CARD_NAME, strlen(CARD_NAME)) || !n[strlen(CARD_NAME)] ||
            strspn(n + strlen(CARD_NAME), "0123456789") != strlen(n + strlen(CARD_NAME)))
            continue;
        char p[sizeof DRM_DIR + sizeof e->d_name + sizeof VENDOR_FILE];
        snprintf(p, sizeof p, DRM_DIR "/%s" VENDOR_FILE, n);
        FILE *f = fopen(p, "r");
        unsigned v = 0;
        if (!f)
            continue;
        if (fscanf(f, "%x", &v) != 1)
            v = 0;
        fclose(f);
        if (v != vid)
            continue;
        snprintf(p, sizeof p, DRM_DIR "/%s/device", n);
        char *rp = realpath(p, NULL);
        const char *slot = rp ? strrchr(rp, '/') : NULL;
        unsigned dom = 0, b = 0, dev = 0, fn = 0;
        if (slot && sscanf(slot + 1, "%x:%x:%x.%x", &dom, &b, &dev, &fn) == 4) {
            cards++;
            bus = (int)b;
        }
        free(rp);
    }
    closedir(d);
    if (cards == 1 && bus == 0) {
        *how = "sysfs: the GL vendor's only GPU is on PCI bus 0";
        return FASTFIVE_GPU_INTEGRATED;
    }
    *how = cards ? "sysfs: not decisive" : "sysfs: no GPU of the GL vendor";
    return FASTFIVE_GPU_UNKNOWN;
}

#endif

int fastfive_gpu_profile(const char *vendor, const char *renderer)
{
    const char *how = "GPU_PROFILE", *name = renderer;
    int kind = forced_profile();
    unsigned vid = vendor_of(vendor, renderer);
    if (kind == FASTFIVE_GPU_UNKNOWN)
        kind = by_platform(vid, renderer, &how, &name);
    if (kind == FASTFIVE_GPU_UNKNOWN) {
        const char *was = how;
        kind = by_name(vid, renderer);
        fastfive_log("[gpu] %s; by the renderer's name: %s\n", was, fastfive_gpu_profile_name(kind));
        how = "renderer name";
    }
    fastfive_log("[gpu] profile %s (%s): %s, %s\n", fastfive_gpu_profile_name(kind), how, vendor ? vendor : "?",
                 renderer ? renderer : "?");
    clean_name(g_name, sizeof g_name, name);
    if (!g_name[0])
        clean_name(g_name, sizeof g_name, renderer);
    fastfive_log("[gpu] name in the Video Menu: %s\n", g_name[0] ? g_name : "(none)");
    return kind;
}
