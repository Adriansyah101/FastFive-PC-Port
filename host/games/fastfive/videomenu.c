#include <stdint.h>
#include <string.h>
#include "compat.h"

#include "fastfive.h"
#include "gpuprofile.h"
#include "log.h"
#include "menuui.h"
#include "shims.h"

#define VIDEO_PAGE               0x0d
#define VIDEO_ROWS               7
#define VIDEO_MAC_ROWS           2
#define VIDEO_TOP                100
#define VIDEO_PITCH              60
#define VSYNC_BLANK              "0"
#define RATE_LOCKED              "30"
#define GPU_UNKNOWN              "Unknown"
#define UI_PREVIOUS              (-1)

#define AB_VTABLE                0x992c08u
#define AB_CLICKED               0x90
#define AB_CLICKED_ORIG          0x3233c8u
#define AB_SET_STATE             0x50
#define AB_STATE_NORMAL          2

#define CHOSEN_WIDTH             0xa8f318u
#define CHOSEN_HEIGHT            0xa8f31cu
#define CHOSEN_FULLSCREEN        0x9caf04u
#define SCREEN_WIDTH_PTR         0x989834u
#define SCREEN_HEIGHT_PTR        0x989850u
#define IS_FULLSCREEN            0x4aa223u

#define DISPLAY_RESET_CALL       0x1fded4u
#define DISPLAY_RESET            0x1fc6c6u
#define REQ_FULLSCREEN           6
#define CALL_OPCODE              0xe8
#define CALL_LEN                 5

#define LOAD_TOUCH               0x2a998cu
#define LOAD_BUSY                0x0d
#define LOAD_WAITING             0x14
#define TOUCH_END                2
#define MAIN_PAGE                0x05
#define OPTIONS_PAGE             0x0b
#define ROUTE_TIMEOUT_MS         15000u
#define STATE_LOAD               "GS_MenuMain_Load"
#define STATE_MENU               "GS_MenuMain"

typedef char (*flag_fn)(void *self);
typedef void (*int_fn)(void *self, int v);
typedef char (*query_fn)(void);
typedef void (*game_fn)(void *game);
typedef void (*touch_fn)(void *state, int event);

enum { ROUTE_NONE, ROUTE_TITLE, ROUTE_MAIN };

#define VFN(obj, slot, type) ((type)((*(void ***)(obj))[(slot) / sizeof(void *)]))
#define GLOBAL32(at) (*(volatile int32_t *)(uintptr_t)(at))
#define GLOBAL32_AT(ptr) (*(volatile int32_t *)*(uintptr_t *)(uintptr_t)(ptr))

typedef struct {
    int32_t width, height, fullscreen;
} display_mode;

static const char *const rate_vals[] = {"0", "30", "60", "90", "120", "144", "165", "240"};
static const char *const rate_labels[] = {"Auto", "30 FPS", "60 FPS", "90 FPS", "120 FPS", "144 FPS", "165 FPS", "240 FPS"};
static const char *const msaa_vals[] = {"auto", "0", "2", "4", "8"};
static const char *const msaa_labels[] = {"Auto", "Off", "2x", "4x", "8x"};
static const char *const af_vals[] = {"auto", "0", "2", "4", "8", "16"};
static const char *const af_labels[] = {"Auto", "Off", "2x", "4x", "8x", "16x"};
static const char *const vsync_vals[] = {"0", "1"};
static const char *const vsync_labels[] = {"Off", "On"};

static const char *rate_fixed(void)
{
    return fastfive_high_fps_physics_active() ? NULL : RATE_LOCKED;
}

static const char *gpu_info(void)
{
    const char *n = fastfive_gpu_name();
    return n && *n ? n : GPU_UNKNOWN;
}

#define SET(key, title, v, l, blank, fixed) {key, title, v, l, (int)(sizeof v / sizeof *v), blank, fixed, NULL}
#define INFO(key, title, fn) {key, title, NULL, NULL, 0, NULL, NULL, fn}
static mu_setting sets[] = {
    INFO("GPU_PROFILE", "GPU", gpu_info),
    SET("MSAA", "Anti-Aliasing", msaa_vals, msaa_labels, NULL, NULL),
    SET("ANISOTROPIC_FILTERING", "Texture Filter", af_vals, af_labels, NULL, NULL),
    SET("FRAME_RATE", "Frame Rate", rate_vals, rate_labels, NULL, rate_fixed),
    SET("SWAP_INTERVAL", "VSync", vsync_vals, vsync_labels, VSYNC_BLANK, NULL),
};
#define NSETS ((int)(sizeof sets / sizeof *sets))

static mu_page g_page;
static mu_layout g_mac_layout, g_port_layout;
static int g_total, g_mac = -1;
static void *g_inject;
static int g_hooked, g_back, g_route;
static unsigned g_route_t0;
static display_mode g_opened;

static display_mode chosen_mode(void)
{
    display_mode m = {GLOBAL32(CHOSEN_WIDTH), GLOBAL32(CHOSEN_HEIGHT), GLOBAL32(CHOSEN_FULLSCREEN) != 0};
    return m;
}

static int mode_changed(void)
{
    display_mode now = chosen_mode();
    display_mode live = {GLOBAL32_AT(SCREEN_WIDTH_PTR), GLOBAL32_AT(SCREEN_HEIGHT_PTR),
                         ((query_fn)(uintptr_t)IS_FULLSCREEN)() != 0};
    return memcmp(&now, &g_opened, sizeof now) || memcmp(&now, &live, sizeof now);
}

__attribute__((force_align_arg_pointer, noinline))
static char arrow_clicked(void *self)
{
    char hit;
    if (self && self == g_inject) {
        g_inject = NULL;
        hit = 1;
    } else
        hit = ((flag_fn)(uintptr_t)AB_CLICKED_ORIG)(self);
    if (hit && self && self == g_page.accept && mu_top_page(mu_ui()) == VIDEO_PAGE && !mode_changed()) {
        VFN(self, AB_SET_STATE, int_fn)(self, AB_STATE_NORMAL);
        g_back = 1;
        return 0;
    }
    return hit;
}

__attribute__((force_align_arg_pointer, noinline))
static void display_reset(void *game)
{
    fastfive_log("[menu] Video Menu Accept: %dx%d%s; the menu is built again, then Options\n",
                 GLOBAL32_AT(SCREEN_WIDTH_PTR), GLOBAL32_AT(SCREEN_HEIGHT_PTR),
                 ((unsigned char *)game)[REQ_FULLSCREEN] ? ", display mode switched" : "");
    ((game_fn)(uintptr_t)DISPLAY_RESET)(game);
    g_route = ROUTE_TITLE;
    g_route_t0 = GetTickCount();
}

void fastfive_videomenu_between_frames(void *state, const char *name)
{
    if (!g_route)
        return;
    if (GetTickCount() - g_route_t0 > ROUTE_TIMEOUT_MS) {
        fastfive_log("[menu] Options not reached after the menu was built again\n");
        g_route = ROUTE_NONE;
        return;
    }
    if (g_route != ROUTE_TITLE || !state || !name)
        return;
    const unsigned char *st = state;
    if (!strcmp(name, STATE_LOAD) && !st[LOAD_BUSY] && st[LOAD_WAITING]) {
        ((touch_fn)(uintptr_t)LOAD_TOUCH)(state, TOUCH_END);
        g_route = ROUTE_MAIN;
    } else if (!strcmp(name, STATE_MENU))
        g_route = ROUTE_MAIN;
}

static int route_poll(void *ui, int page)
{
    if (g_route != ROUTE_MAIN || page != MAIN_PAGE)
        return 0;
    g_route = ROUTE_NONE;
    mu_goto(ui, OPTIONS_PAGE);
    fastfive_log("[menu] back to Options after the new display mode\n");
    return 1;
}

static void reset_install(void)
{
    const unsigned char *c = (const unsigned char *)(uintptr_t)DISPLAY_RESET_CALL;
    if (*c != CALL_OPCODE || DISPLAY_RESET_CALL + CALL_LEN + *(const uint32_t *)(c + 1) != DISPLAY_RESET) {
        fastfive_log("[menu] the display-mode code is not as expected; Accept reloads at the title screen\n");
        return;
    }
    mu_poke32(DISPLAY_RESET_CALL + 1, (uint32_t)(uintptr_t)display_reset - (DISPLAY_RESET_CALL + CALL_LEN));
}

void fastfive_videomenu_install(void)
{
    reset_install();
    uint32_t slot = AB_VTABLE + AB_CLICKED;
    if (*(const uint32_t *)(uintptr_t)slot != AB_CLICKED_ORIG) {
        fastfive_log("[menu] the arrow button's code is not as expected; Video Menu keys off\n");
        return;
    }
    g_hooked = mu_poke32(slot, (uint32_t)(uintptr_t)arrow_clicked);
}

static void video_mode(void)
{
    int mac = fastfive_config_mac() != 0;
    if (!g_page.page || mac == g_mac)
        return;
    g_mac = mac;
    mu_layout_apply(&g_page, mac ? &g_mac_layout : &g_port_layout);
    mu_page_rows(&g_page, g_total, mac ? VIDEO_MAC_ROWS : g_total);
    fastfive_log("[menu] Video Menu: %d rows%s\n", g_page.nrows, mac ? ", the Mac's own" : "");
}

void fastfive_videomenu_build(void *menu)
{
    memset(&g_page, 0, sizeof g_page);
    g_mac = -1;
    mu_page p;
    mu_page_from(&p, menu);
    if (!p.page || !p.row[0].left || !p.row[1].left || !p.row[0].text || !p.row[1].text || !p.accept || !p.back)
        return;
    mu_layout_save(&p, &g_mac_layout);
    mu_page_layout(&p, VIDEO_ROWS, VIDEO_TOP, VIDEO_PITCH);
    mu_layout_save(&p, &g_port_layout);
    for (int k = 0; k < NSETS && p.nrows - NSETS + k >= 0; k++)
        p.row[p.nrows - NSETS + k].set = &sets[k];
    g_total = p.nrows;
    g_page = p;
    video_mode();
    mu_page_refresh(&g_page);
}

void fastfive_videomenu_poll(void *ui, int page, int entered, unsigned nav)
{
    g_inject = NULL;
    video_mode();
    if (route_poll(ui, page) || page != VIDEO_PAGE || !g_page.page)
        return;
    if (entered) {
        g_page.sel = 0;
        g_page.keys = 0;
        g_back = 0;
        g_opened = chosen_mode();
    }
    if (g_back) {
        g_back = 0;
        g_inject = g_page.back;
        fastfive_log("[menu] Video Menu Accept: same resolution and display mode, back to Options\n");
        return;
    }
    for (int k = 0; k < g_page.nrows; k++) {
        mu_row *r = &g_page.row[k];
        if (!r->set)
            continue;
        int dir = mu_clicked(r->left) ? -1 : mu_clicked(r->right) ? 1 : 0;
        if (dir) {
            mu_step(r->set, dir);
            g_page.sel = k;
        }
    }
    mu_page_select(&g_page, nav);
    mu_row *r = &g_page.row[g_page.sel];
    int dir = nav & FASTFIVE_NAV_LEFT ? -1 : nav & FASTFIVE_NAV_RIGHT ? 1 : 0;
    if (dir && r->set)
        mu_step(r->set, dir);
    else if (dir && g_hooked)
        g_inject = dir < 0 ? r->left : r->right;
    if ((nav & FASTFIVE_NAV_DEFAULT) && r->set)
        mu_reset(r->set);
    if ((nav & FASTFIVE_NAV_ACCEPT) && g_hooked)
        g_inject = g_page.accept;
    if (nav & FASTFIVE_NAV_BACK) {
        mu_goto(ui, UI_PREVIOUS);
        return;
    }
    mu_page_refresh(&g_page);
}
