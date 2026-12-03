#include <stdint.h>
#include <string.h>

#include "fastfive.h"
#include "log.h"
#include "menuui.h"
#include "shims.h"

#define MENU_BUILD               0x36d3f6u
#define MENU_BUILD_LAST_CALL     0x3198fau
#define MENU_STATE_UPDATE        0x2aa6dcu
#define MENU_STATE_UPDATE_SLOT   0x991684u

#define CALL_OPCODE              0xe8
#define CALL_LEN                 5

#define GP_PAGE                  0x60
#define GP_CONTAINER             0x61
#define GP_ROWS                  8
#define GP_MAC_ROWS              1
#define GP_TOP                   56
#define GP_PITCH                 58
#define UI_PREVIOUS              (-1)

#define MENU_UI                  0x730
#define OPT_PAGE_OBJ             0x1c8
#define OPT_LANGUAGE             0x1dc
#define OPT_TUTORIAL             0x1e0
#define MAIN_MORE_GAMES          0x70
#define MAIN_GAMELOFT_LIVE       0x74

#define TB_X                     10
#define TB_Y                     11

#define OPT_TEXT_TUTORIAL        0x4010a
#define OPT_SLOT_LAST            5

#define ENTRY_TEXT               "GamePatch"
#define ACCEPT_TEXT              "Default"

typedef void (*build_fn)(void *menu, int page);
typedef void (*update_fn)(void *state, int ms);

#define FIELD(obj, off) (*(void **)((char *)(obj) + (off)))

static const char *const off_on_vals[] = {"0", "1"};
static const char *const off_on_labels[] = {"Off", "On"};
static const char *const speedo_vals[] = {"0", "1", "2"};
static const char *const speedo_labels[] = {"Off", "KM/H", "MPH"};
static const char *const pad_labels[] = {"Original", "Modern"};

#define SET(key, title) {key, title, off_on_vals, off_on_labels, 2, NULL, NULL, NULL}
static mu_setting sets[GP_ROWS] = {
    SET("ORIGINAL_MAC_EXPERIENCE", "Original Mac"),
    SET("HIGH_FPS_PHYSICS", "High FPS + Physics Fix"),
    SET("NO_FAKE_SHIFT", "No Fake Shift"),
    SET("HIDE_ONLINE_MENUS", "Hide Online Menus"),
    SET("BACKGROUND_THROTTLE", "Background Throttle"),
    SET("SHADER_CACHE", "Shader Cache"),
    {"SPEEDOMETER", "Speedometer", speedo_vals, speedo_labels, 3, NULL, NULL, NULL},
    {"MODERN_PAD_CONTROLS", "Pad Controls", off_on_vals, pad_labels, 2, NULL, NULL, NULL},
};

static void *g_menu;
static void *g_entry;
static mu_page g_page;
static int g_last_page = -1, g_mac = -1;

static void online_menus(void)
{
    const char *e = fastfive_getenv("FASTFIVE_HIDE_ONLINE_MENUS");
    int show = e && (!*e || *e == '0');
    void *w[] = {FIELD(g_menu, MAIN_MORE_GAMES), FIELD(g_menu, MAIN_GAMELOFT_LIVE)};
    for (size_t i = 0; i < sizeof w / sizeof *w; i++)
        if (w[i] && mu_shown(w[i]) != show) {
            mu_show(w[i], show);
            if (i == 0)
                fastfive_log("[menu] More games! and Gameloft LIVE! %s\n", show ? "shown" : "hidden");
        }
}

static void patch_mode(void)
{
    int mac = fastfive_config_mac() != 0;
    if (mac == g_mac)
        return;
    g_mac = mac;
    mu_page_rows(&g_page, GP_ROWS, mac ? GP_MAC_ROWS : GP_ROWS);
    fastfive_log("[menu] GamePatch: %d of %d rows%s\n", g_page.nrows, GP_ROWS, mac ? ", Original Mac only" : "");
}

static void reset_all(void)
{
    for (int k = 0; k < GP_ROWS; k++)
        mu_reset(&sets[k]);
}

static void poll_page(void *ui, int entered, unsigned nav)
{
    if (entered) {
        g_page.sel = 0;
        g_page.keys = 0;
    }
    for (int k = 0; k < g_page.nrows; k++) {
        mu_row *r = &g_page.row[k];
        int dir = mu_clicked(r->left) ? -1 : mu_clicked(r->right) ? 1 : 0;
        if (dir) {
            mu_step(r->set, dir);
            g_page.sel = k;
        }
    }
    if (mu_clicked(g_page.back) || (nav & FASTFIVE_NAV_BACK)) {
        mu_goto(ui, UI_PREVIOUS);
        return;
    }
    if (mu_clicked(g_page.accept) || (nav & FASTFIVE_NAV_DEFAULT))
        reset_all();
    mu_page_select(&g_page, nav);
    int dir = nav & FASTFIVE_NAV_LEFT ? -1 : nav & (FASTFIVE_NAV_RIGHT | FASTFIVE_NAV_ACCEPT) ? 1 : 0;
    if (dir)
        mu_step(g_page.row[g_page.sel].set, dir);
    patch_mode();
    mu_page_refresh(&g_page);
}

static void poll(void)
{
    unsigned nav = mu_nav();
    void *ui = mu_ui();
    if (!ui || !g_menu || mu_ui_menu(ui) != g_menu)
        return;
    if (mu_button_clicked(g_entry)) {
        fastfive_log("[menu] GamePatch page opened\n");
        mu_goto(ui, GP_PAGE);
        return;
    }
    online_menus();
    int page = mu_top_page(ui), entered = page != g_last_page;
    g_last_page = page;
    fastfive_videomenu_poll(ui, page, entered, nav);
    if (page == GP_PAGE && g_page.page)
        poll_page(ui, entered, nav);
}

static int build_page(void)
{
    static unsigned char scratch[MU_FIELDS_SIZE];
    if (!mu_page_clone(&g_page, scratch, sizeof scratch, GP_PAGE, GP_CONTAINER)) {
        fastfive_log("[menu] the Video Menu's code is not as expected; no GamePatch page\n");
        return 0;
    }
    mu_page_layout(&g_page, GP_ROWS, GP_TOP, GP_PITCH);
    for (int k = 0; k < g_page.nrows; k++) {
        mu_row *r = &g_page.row[k];
        r->set = &sets[k];
        mu_arrow_reach(r->left, mu_text_x(r->text), 1);
        mu_arrow_reach(r->right, mu_text_x(r->text), 0);
    }
    mu_set_text(g_page.accept_text, ACCEPT_TEXT);
    if (g_page.nrows != GP_ROWS)
        return 0;
    patch_mode();
    mu_page_refresh(&g_page);
    return 1;
}

static void build_entry(void)
{
    void *ui = FIELD(g_menu, MENU_UI);
    void *page = FIELD(g_menu, OPT_PAGE_OBJ);
    int *lang = FIELD(g_menu, OPT_LANGUAGE), *tut = FIELD(g_menu, OPT_TUTORIAL);
    if (!ui || !page || !lang || !tut)
        return;
    void *b = mu_button_new(ui, page, OPT_SLOT_LAST, OPT_TEXT_TUTORIAL);
    mu_set_text(b, ENTRY_TEXT);
    int *me = b;
    me[TB_X] = tut[TB_X] + (tut[TB_X] - lang[TB_X]);
    me[TB_Y] = tut[TB_Y] + (tut[TB_Y] - lang[TB_Y]);
    g_entry = b;
}

__attribute__((force_align_arg_pointer, noinline))
static void menu_build(void *menu, int page)
{
    ((build_fn)(uintptr_t)MENU_BUILD)(menu, page);
    g_menu = NULL;
    g_entry = NULL;
    g_last_page = -1;
    g_mac = -1;
    memset(&g_page, 0, sizeof g_page);
    fastfive_videomenu_build(menu);
    fastfive_mp_build(menu);
    if (!build_page())
        return;
    g_menu = menu;
    online_menus();
    build_entry();
    fastfive_log("[menu] GamePatch page %d (%d of %d rows) and Options entry built\n", GP_PAGE, g_page.nrows, GP_ROWS);
}

__attribute__((force_align_arg_pointer, noinline))
static void menu_update(void *state, int ms)
{
    ((update_fn)(uintptr_t)MENU_STATE_UPDATE)(state, ms);
    poll();
}

void fastfive_gamepatch_install(void)
{
    const unsigned char *c = (const unsigned char *)(uintptr_t)MENU_BUILD_LAST_CALL;
    if (*c != CALL_OPCODE || MENU_BUILD_LAST_CALL + CALL_LEN + *(const uint32_t *)(c + 1) != MENU_BUILD ||
        *(const uint32_t *)(uintptr_t)MENU_STATE_UPDATE_SLOT != MENU_STATE_UPDATE) {
        fastfive_log("[menu] the main menu's code is not as expected; no GamePatch menu\n");
        return;
    }
    fastfive_videomenu_install();
    mu_poke32(MENU_BUILD_LAST_CALL + 1, (uint32_t)(uintptr_t)menu_build - (MENU_BUILD_LAST_CALL + CALL_LEN));
    mu_poke32(MENU_STATE_UPDATE_SLOT, (uint32_t)(uintptr_t)menu_update);
}
