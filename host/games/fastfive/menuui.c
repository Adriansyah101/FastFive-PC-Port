#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"

#include "fastfive.h"
#include "game.h"
#include "menuui.h"
#include "shims.h"

#define GAME_NEW                 0xee58bu
#define ARROW_NEW                0x3251ccu
#define TEXT_BUTTON_NEW          0x3440ecu
#define UI_SPRITE                0x31810au
#define TABLE_SET_ROWS           0x33ad58u
#define TABLE_SET_CELL           0x33a92au
#define TABLE_SET_HEADER         0x339ab0u
#define TABLE_SELECT             0x339816u
#define TEXT_NEW                 0x33fa8eu
#define WIDGET_SET_TEXT          0x33f37eu
#define SPRITE_PLAY              0x321c2cu
#define UI_MANAGER               0x276fd0u
#define UI_GOTO                  0x315fa4u
#define UI_TOP                   0x31363cu
#define MENU_BUILD               0x36d3f6u
#define VIDEO_PAGE               0x0d
#define VIDEO_CONTAINER_ID       0x3a
#define VIDEO_CONTAINER_IMM      0x385ed8u
#define VIDEO_PAGE_IMM           0x385f2au
#define VIDEO_SLOT_IMM           0x386012u

#define UI_MENU                  0xd0
#define PAGE_ID                  0x08

#define ARROW_SIZE               0x90
#define ARROW_KIND               3
#define TEXT_SIZE                0x5c
#define TEXT_KIND                0x0a
#define TEXT_BUTTON_SIZE         0xc4
#define TEXT_BUTTON_KIND         0x0e
#define WIDGET_AUTO_ID           (-1)

#define W_ENABLE                 0x2c
#define W_VISIBLE                0x30
#define W_VISIBLE_FLAG           0x11
#define W_SHOWN                  0x34
#define W_INIT                   0x44
#define W_SPRITE                 0x14
#define AB_SET_STATE             0x50
#define AB_CLICKED               0x90
#define AB_STATE_NORMAL          2
#define AB_STATE                 0x34

#define SI_POS_Y                 0x1a
#define SI_HIT_X0                0x20
#define SI_HIT_Y0                0x22
#define SI_HIT_X1                0x24
#define SI_HIT_Y1                0x26
#define SI_BASE_Y                0x32

#define TX_X                     0x28
#define TX_Y                     0x2c
#define TX_FONT                  0x54

#define TB_INIT                  0x58
#define TB_FONT                  0x60
#define TB_FONT_PRESSED          0x64
#define TB_ACTIVATED             0x78
#define TB_ACTIVATED_FLAG        0x70
#define TB_LAYOUT                0xb3
#define TB_FRAME_NORMAL          0x13
#define TB_FRAME_HOVER           0x14
#define TB_FRAME_PRESSED         0x15
#define TB_ALIGN                 1
#define TB_SOUND                 0x15b
#define TB_FONT_A                0x16d
#define TB_FONT_B                0x66
#define TB_FONT_PRESSED_A        0x175
#define TB_FONT_PRESSED_B        0x69
#define UI_SPRITE_MENU           0
#define TB_PLACE                 0x7c
#define BAR_LAYOUT               0xb6
#define BAR_SLOT                 1
#define BAR_FRAME                0
#define BAR_LINES                2
#define BAR_FONT_A               0x17b
#define BAR_FONT_B               0xaa
#define BAR_FONT_C               0xab
#define BAR_PRESSED_A            0x184
#define BAR_PRESSED_B            0xad
#define BAR_PRESSED_C            0xae

#define TABLE_SELECTED           0x50
#define TABLE_ROWS               0x54
#define TABLE_TAPPED             0x4c
#define CHOICE_INDEX             0x64

#define ROW_LAYOUT               0xb4
#define ARROW_SOUND              0x14b
#define ARROW_FRAME_PRESSED      1
#define ARROW_FRAME_LAST         2
#define TEXT_STRING              0x40123
#define TEXT_ALIGN_CENTRE        1
#define NO_TARGET                (-1)

#define VID_CONTAINER            0x200
#define VID_BACK                 0x208
#define VID_LEFT1                0x20c
#define VID_RIGHT1               0x210
#define VID_LEFT2                0x214
#define VID_RIGHT2               0x218
#define VID_TEXT1                0x21c
#define VID_TEXT2                0x220
#define VID_ACCEPT               0x224
#define VID_ACCEPT_TEXT          0x228

#define LAYOUT_ROW1_Y            232
#define LAYOUT_ROW_PITCH         109
#define LAYOUT_ACCEPT_DROP       90

#define SUFFIX_ENV               " (Env)"
#define SUFFIX_MAC               " (Mac)"
#define SUFFIX_FIXED             " (Locked)"

typedef void *(*new_fn)(size_t size, int hint);
typedef void (*ctor_fn)(void *self, void *parent, int id, int kind);
typedef void (*arrow_init_fn)(void *self, int sprite, int layout, int slot, int normal, int hover, int pressed,
                              int held, int off, int target, int b, int c, int d, int sound);
typedef void (*tb_init_fn)(void *self, int text, int font, int layout, int slot, int normal, int hover, int pressed,
                           int align, int b, int c, int d, int sound);
typedef void (*tb_font_fn)(void *self, void *sprite, int a, int b, int c);
typedef void *(*sprite_fn)(void *ui, int n);
typedef void (*place_fn)(void *self, int a, int b);
typedef void (*cell_fn)(void *table, int row, int col, const char *text);
typedef void (*header_fn)(void *table, int col, int text);
typedef void (*text_init_fn)(void *self, int text, int sprite, int layout, int slot, int valign, int halign,
                             int font, int wrap);
typedef void (*int_fn)(void *self, int v);
typedef int (*index_fn)(void *self);
typedef char (*flag_fn)(void *self);
typedef void (*set_text_fn)(void *self, const char *text);
typedef void (*play_fn)(void *sprite, int frame, int loop);
typedef void *(*ui_fn)(void);
typedef void (*goto_fn)(void *ui, int page);
typedef void *(*top_fn)(void *ui);
typedef void (*build_fn)(void *menu, int page);

#define VFN(obj, slot, type) ((type)((*(void ***)(obj))[(slot) / sizeof(void *)]))
#define FIELD(obj, off) (*(void **)((char *)(obj) + (off)))
#define AT16(obj, off) (*(int16_t *)((char *)(obj) + (off)))
#define AT32(obj, off) (*(int32_t *)((char *)(obj) + (off)))

int mu_poke32(uint32_t at, uint32_t v)
{
    DWORD old;
    if (!VirtualProtect((void *)(uintptr_t)at, 4, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    *(volatile uint32_t *)(uintptr_t)at = v;
    VirtualProtect((void *)(uintptr_t)at, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)at, 4);
    return 1;
}

void *mu_ui(void)
{
    return ((ui_fn)(uintptr_t)UI_MANAGER)();
}

void *mu_ui_menu(void *ui)
{
    return ui ? FIELD(ui, UI_MENU) : NULL;
}

int mu_top_page(void *ui)
{
    void *top = ui ? ((top_fn)(uintptr_t)UI_TOP)(ui) : NULL;
    return top ? AT32(top, PAGE_ID) : -1;
}

void mu_goto(void *ui, int page)
{
    ((goto_fn)(uintptr_t)UI_GOTO)(ui, page);
}

void *mu_arrow_new(void *page, int slot, int frame)
{
    void *b = ((new_fn)(uintptr_t)GAME_NEW)(ARROW_SIZE, 0);
    ((ctor_fn)(uintptr_t)ARROW_NEW)(b, page, WIDGET_AUTO_ID, ARROW_KIND);
    VFN(b, W_INIT, arrow_init_fn)(b, 0, ROW_LAYOUT, slot, frame, frame, frame + ARROW_FRAME_PRESSED,
                                  frame + ARROW_FRAME_LAST, frame, NO_TARGET, 0, 0, 0, ARROW_SOUND);
    VFN(b, W_SHOWN, int_fn)(b, 1);
    return b;
}

void *mu_text_new(void *page, int slot, int font)
{
    void *t = ((new_fn)(uintptr_t)GAME_NEW)(TEXT_SIZE, 0);
    ((ctor_fn)(uintptr_t)TEXT_NEW)(t, page, WIDGET_AUTO_ID, TEXT_KIND);
    VFN(t, W_INIT, text_init_fn)(t, TEXT_STRING, 0, ROW_LAYOUT, slot, TEXT_ALIGN_CENTRE, TEXT_ALIGN_CENTRE, font, 0);
    return t;
}

static void *menu_sprite(void *ui)
{
    return ((sprite_fn)(uintptr_t)UI_SPRITE)(ui, UI_SPRITE_MENU);
}

void *mu_button_new(void *ui, void *parent, int slot, int text)
{
    void *b = ((new_fn)(uintptr_t)GAME_NEW)(TEXT_BUTTON_SIZE, 0);
    ((ctor_fn)(uintptr_t)TEXT_BUTTON_NEW)(b, parent, WIDGET_AUTO_ID, TEXT_BUTTON_KIND);
    VFN(b, TB_INIT, tb_init_fn)(b, text, 0, TB_LAYOUT, slot, TB_FRAME_NORMAL, TB_FRAME_HOVER, TB_FRAME_PRESSED, TB_ALIGN,
                                0, 0, 0, TB_SOUND);
    VFN(b, TB_FONT, tb_font_fn)(b, menu_sprite(ui), TB_FONT_A, TB_FONT_B, TB_FONT_A);
    VFN(b, TB_FONT_PRESSED, tb_font_fn)(b, menu_sprite(ui), TB_FONT_PRESSED_A, TB_FONT_PRESSED_B, TB_FONT_PRESSED_A);
    return b;
}

void *mu_bar_button_new(void *ui, void *parent, int text, int align)
{
    void *b = ((new_fn)(uintptr_t)GAME_NEW)(TEXT_BUTTON_SIZE, 0);
    ((ctor_fn)(uintptr_t)TEXT_BUTTON_NEW)(b, parent, WIDGET_AUTO_ID, TEXT_BUTTON_KIND);
    VFN(b, TB_INIT, tb_init_fn)(b, text, 0, BAR_LAYOUT, BAR_SLOT, BAR_FRAME, BAR_FRAME, BAR_FRAME, TB_ALIGN, align,
                                BAR_LINES, 0, TB_SOUND);
    VFN(b, TB_FONT, tb_font_fn)(b, menu_sprite(ui), BAR_FONT_A, BAR_FONT_B, BAR_FONT_C);
    VFN(b, TB_FONT_PRESSED, tb_font_fn)(b, menu_sprite(ui), BAR_PRESSED_A, BAR_PRESSED_B, BAR_PRESSED_C);
    VFN(b, TB_PLACE, place_fn)(b, 0, 0);
    return b;
}

void mu_table_rows(void *t, int n)
{
    ((int_fn)(uintptr_t)TABLE_SET_ROWS)(t, n);
}

int mu_table_row_count(void *t)
{
    return AT32(t, TABLE_ROWS);
}

void mu_table_cell(void *t, int row, int col, const char *text)
{
    ((cell_fn)(uintptr_t)TABLE_SET_CELL)(t, row, col, text);
}

void mu_table_header(void *t, int col, int text)
{
    ((header_fn)(uintptr_t)TABLE_SET_HEADER)(t, col, text);
}

void mu_table_select(void *t, int row)
{
    ((int_fn)(uintptr_t)TABLE_SELECT)(t, row);
}

int mu_table_selected(void *t)
{
    return AT32(t, TABLE_SELECTED);
}

int mu_choice_index(void *w)
{
    return w ? VFN(w, CHOICE_INDEX, index_fn)(w) : -1;
}

int mu_table_tapped(void *t)
{
    return VFN(t, TABLE_TAPPED, flag_fn)(t) != 0;
}

int mu_button_clicked(void *b)
{
    if (!b || !VFN(b, TB_ACTIVATED, flag_fn)(b))
        return 0;
    *((unsigned char *)b + TB_ACTIVATED_FLAG) = 0;
    return 1;
}

int mu_arrow_y(void *w)
{
    return AT16(FIELD(w, W_SPRITE), SI_POS_Y);
}

void mu_arrow_shift(void *w, int dy)
{
    void *si = FIELD(w, W_SPRITE);
    AT16(si, SI_POS_Y) += (int16_t)dy;
    AT16(si, SI_HIT_Y0) += (int16_t)dy;
    AT16(si, SI_HIT_Y1) += (int16_t)dy;
    AT16(si, SI_BASE_Y) += (int16_t)dy;
}

void mu_arrow_reach(void *w, int x, int is_left)
{
    void *si = FIELD(w, W_SPRITE);
    AT16(si, is_left ? SI_HIT_X1 : SI_HIT_X0) = (int16_t)x;
}

int mu_text_x(void *w)
{
    return AT32(w, TX_X);
}

int mu_text_y(void *w)
{
    return AT32(w, TX_Y);
}

void mu_text_place(void *w, int x, int y)
{
    AT32(w, TX_X) = x;
    AT32(w, TX_Y) = y;
}

void mu_text_shift(void *w, int dy)
{
    AT32(w, TX_Y) += dy;
}

void mu_text_font(void *w, int font)
{
    AT32(w, TX_FONT) = font;
}

void mu_set_text(void *w, const char *s)
{
    ((set_text_fn)(uintptr_t)WIDGET_SET_TEXT)(w, s);
}

int mu_clicked(void *w)
{
    if (!w || !VFN(w, AB_CLICKED, flag_fn)(w))
        return 0;
    VFN(w, AB_SET_STATE, int_fn)(w, AB_STATE_NORMAL);
    return 1;
}

void mu_enable(void *w, int on)
{
    VFN(w, W_ENABLE, int_fn)(w, on);
}

int mu_shown(void *w)
{
    return w && *((unsigned char *)w + W_VISIBLE_FLAG);
}

void mu_show(void *w, int on)
{
    if (!w)
        return;
    VFN(w, W_VISIBLE, int_fn)(w, on);
    VFN(w, W_ENABLE, int_fn)(w, on);
}

void mu_light(void *w, int frame, int on)
{
    if (AT32(w, AB_STATE) != AB_STATE_NORMAL)
        return;
    if (on)
        ((play_fn)(uintptr_t)SPRITE_PLAY)(FIELD(w, W_SPRITE), frame + ARROW_FRAME_PRESSED, 0);
    else
        VFN(w, AB_SET_STATE, int_fn)(w, AB_STATE_NORMAL);
}

typedef struct {
    int left_y, right_dy, text_dy, pitch;
} geometry;

static int px(const geometry *g, int layout_units)
{
    return layout_units * g->pitch / LAYOUT_ROW_PITCH;
}

static void row_place(mu_row *r, const geometry *g, int left_y)
{
    mu_arrow_shift(r->left, left_y - mu_arrow_y(r->left));
    mu_arrow_shift(r->right, left_y + g->right_dy - mu_arrow_y(r->right));
    mu_text_shift(r->text, left_y + g->text_dy - mu_text_y(r->text));
    mu_text_font(r->text, MU_FONT_MEDIUM);
}

void mu_page_from(mu_page *p, void *fields)
{
    memset(p, 0, sizeof *p);
    p->page = FIELD(fields, VID_CONTAINER);
    p->back = FIELD(fields, VID_BACK);
    p->accept = FIELD(fields, VID_ACCEPT);
    p->accept_text = FIELD(fields, VID_ACCEPT_TEXT);
    p->row[0].left = FIELD(fields, VID_LEFT1);
    p->row[0].right = FIELD(fields, VID_RIGHT1);
    p->row[0].text = FIELD(fields, VID_TEXT1);
    p->row[1].left = FIELD(fields, VID_LEFT2);
    p->row[1].right = FIELD(fields, VID_RIGHT2);
    p->row[1].text = FIELD(fields, VID_TEXT2);
    p->nrows = 2;
}

void mu_page_layout(mu_page *p, int nrows, int top, int pitch)
{
    geometry g;
    g.left_y = mu_arrow_y(p->row[0].left);
    g.right_dy = mu_arrow_y(p->row[0].right) - g.left_y;
    g.text_dy = mu_text_y(p->row[0].text) - g.left_y;
    g.pitch = mu_arrow_y(p->row[1].left) - g.left_y;
    int y0 = g.left_y + px(&g, top - LAYOUT_ROW1_Y);
    for (int k = p->nrows; k < nrows && k < MU_ROWS_MAX; k++) {
        p->row[k].left = mu_arrow_new(p->page, MU_SLOT_LEFT1, MU_FRAME_LEFT);
        p->row[k].right = mu_arrow_new(p->page, MU_SLOT_RIGHT1, MU_FRAME_RIGHT);
        p->row[k].text = mu_text_new(p->page, MU_SLOT_TEXT1, MU_FONT_MEDIUM);
        p->nrows = k + 1;
    }
    for (int k = 0; k < p->nrows; k++)
        row_place(&p->row[k], &g, y0 + px(&g, k * pitch));
    mu_arrow_shift(p->accept, px(&g, LAYOUT_ACCEPT_DROP));
    mu_text_shift(p->accept_text, px(&g, LAYOUT_ACCEPT_DROP));
}

static void row_refresh(mu_row *r, int lit)
{
    if (r->set) {
        char label[MU_LABEL_MAX];
        mu_label(r->set, label, sizeof label);
        if (strcmp(label, r->shown)) {
            snprintf(r->shown, sizeof r->shown, "%s", label);
            mu_set_text(r->text, label);
        }
        int lock = mu_lock(r->set);
        if (lock != r->lock) {
            r->lock = lock;
            mu_enable(r->left, !lock);
            mu_enable(r->right, !lock);
        }
    }
    if (lit) {
        mu_light(r->left, MU_FRAME_LEFT, 1);
        mu_light(r->right, MU_FRAME_RIGHT, 1);
    } else if (r->lit) {
        mu_light(r->left, MU_FRAME_LEFT, 0);
        mu_light(r->right, MU_FRAME_RIGHT, 0);
    }
    r->lit = lit;
}

void mu_page_refresh(mu_page *p)
{
    for (int k = 0; k < p->nrows; k++)
        row_refresh(&p->row[k], p->keys && k == p->sel);
}

int mu_page_select(mu_page *p, unsigned nav)
{
    int dir = nav & FASTFIVE_NAV_UP ? -1 : nav & FASTFIVE_NAV_DOWN ? 1 : 0;
    if (nav)
        p->keys = 1;
    p->side = nav & FASTFIVE_NAV_LEFT ? -1 : nav & FASTFIVE_NAV_RIGHT ? 1 : p->side;
    if (dir)
        p->sel = (p->sel + dir + p->nrows) % p->nrows;
    if (nav & (FASTFIVE_NAV_UP | FASTFIVE_NAV_DOWN | FASTFIVE_NAV_LEFT | FASTFIVE_NAV_RIGHT)) {
        const mu_row *r = &p->row[p->sel];
        fastfive_padnav_point_at_arrow(p->side < 0 ? r->left : r->right, p->side < 0);
    }
    return dir != 0;
}

void mu_layout_save(const mu_page *p, mu_layout *l)
{
    memset(l, 0, sizeof *l);
    for (int k = 0; k < MU_ROWS_MAX; k++) {
        const mu_row *r = &p->row[k];
        if (!r->left || !r->right || !r->text)
            continue;
        l->row[k] = (mu_place){1, mu_arrow_y(r->left), mu_arrow_y(r->right), mu_text_y(r->text), AT32(r->text, TX_FONT)};
    }
    l->accept = mu_arrow_y(p->accept);
    l->accept_text = mu_text_y(p->accept_text);
}

void mu_layout_apply(mu_page *p, const mu_layout *l)
{
    for (int k = 0; k < MU_ROWS_MAX; k++) {
        mu_row *r = &p->row[k];
        const mu_place *at = &l->row[k];
        if (!at->saved || !r->left || !r->right || !r->text)
            continue;
        mu_arrow_shift(r->left, at->left - mu_arrow_y(r->left));
        mu_arrow_shift(r->right, at->right - mu_arrow_y(r->right));
        mu_text_shift(r->text, at->text - mu_text_y(r->text));
        mu_text_font(r->text, at->font);
    }
    mu_arrow_shift(p->accept, l->accept - mu_arrow_y(p->accept));
    mu_text_shift(p->accept_text, l->accept_text - mu_text_y(p->accept_text));
}

void mu_page_rows(mu_page *p, int total, int visible)
{
    for (int k = 0; k < total && k < MU_ROWS_MAX; k++) {
        mu_row *r = &p->row[k];
        int hide = k >= visible;
        if (hide == r->hidden)
            continue;
        r->hidden = hide;
        if (r->lit) {
            mu_light(r->left, MU_FRAME_LEFT, 0);
            mu_light(r->right, MU_FRAME_RIGHT, 0);
        }
        mu_show(r->left, !hide);
        mu_show(r->right, !hide);
        mu_show(r->text, !hide);
        if (hide)
            mu_set_text(r->text, "");
        r->lock = -1;
        r->lit = 0;
        r->shown[0] = 0;
    }
    p->nrows = visible;
    if (p->sel >= visible)
        p->sel = 0;
}

const char *mu_default(const char *key)
{
    for (size_t i = 0; i < fastfive_game_settings.n; i++)
        if (!_stricmp(fastfive_game_settings.list[i].name, key))
            return fastfive_game_settings.list[i].def;
    return "";
}

static int mac_locked(const mu_setting *s)
{
    return fastfive_config_mac() && fastfive_config_in_preset(s->key);
}

static const char *fixed_value(const mu_setting *s)
{
    return s->fixed && !mac_locked(s) ? s->fixed() : NULL;
}

const char *mu_value(const mu_setting *s)
{
    const char *f = fixed_value(s);
    if (f)
        return f;
    const char *v = fastfive_getenv(s->key);
    if (!v || !*v)
        v = mu_default(s->key);
    return *v || !s->blank ? v : s->blank;
}

int mu_lock(const mu_setting *s)
{
    if (s->info)
        return MU_LOCK_INFO;
    if (mac_locked(s))
        return MU_LOCK_MAC;
    if (fixed_value(s))
        return MU_LOCK_FIXED;
    return fastfive_config_env_set(s->key) ? MU_LOCK_ENV : MU_LOCK_NONE;
}

static int value_index(const mu_setting *s, const char *v)
{
    for (int i = 0; i < s->n; i++)
        if (!_stricmp(s->vals[i], v))
            return i;
    return -1;
}

void mu_label(const mu_setting *s, char *buf, size_t n)
{
    if (s->info) {
        snprintf(buf, n, "%s: %s", s->title, s->info());
        return;
    }
    const char *v = mu_value(s);
    int k = value_index(s, v), lock = mu_lock(s);
    const char *suffix = lock == MU_LOCK_MAC ? SUFFIX_MAC : lock == MU_LOCK_FIXED ? SUFFIX_FIXED
                       : lock == MU_LOCK_ENV ? SUFFIX_ENV : "";
    snprintf(buf, n, "%s: %s%s", s->title, k >= 0 ? s->labels[k] : v, suffix);
}

void mu_step(const mu_setting *s, int dir)
{
    if (mu_lock(s))
        return;
    int k = value_index(s, mu_value(s));
    k = k < 0 ? 0 : (k + dir + s->n) % s->n;
    fastfive_config_set(s->key, s->vals[k]);
}

void mu_reset(const mu_setting *s)
{
    const char *d = mu_default(s->key), *v = fastfive_getenv(s->key);
    if (!mu_lock(s) && _stricmp(v ? v : "", d))
        fastfive_config_set(s->key, d);
}

int mu_clone(void *fields, int build, const mu_imm *imm, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (*(const uint32_t *)(uintptr_t)imm[i].at != imm[i].was)
            return 0;
    for (size_t i = 0; i < n; i++)
        mu_poke32(imm[i].at, imm[i].now);
    ((build_fn)(uintptr_t)MENU_BUILD)(fields, build);
    for (size_t i = 0; i < n; i++)
        mu_poke32(imm[i].at, imm[i].was);
    return 1;
}

int mu_page_clone(mu_page *p, void *scratch, size_t n, int page, int container)
{
    const mu_imm imm[] = {
        {VIDEO_CONTAINER_IMM, VIDEO_CONTAINER_ID, (uint32_t)container},
        {VIDEO_PAGE_IMM, VIDEO_PAGE, (uint32_t)page},
        {VIDEO_SLOT_IMM, VIDEO_CONTAINER_ID, (uint32_t)container},
    };
    memset(p, 0, sizeof *p);
    if (n < MU_FIELDS_SIZE)
        return 0;
    memset(scratch, 0, n);
    if (!mu_clone(scratch, VIDEO_PAGE, imm, sizeof imm / sizeof *imm))
        return 0;
    mu_page_from(p, scratch);
    return p->page && p->row[0].left && p->row[1].left && p->accept && p->back;
}

unsigned mu_nav(void)
{
    static unsigned held;
    unsigned now = fastfive_input_nav(), hit = now & ~held;
    held = now;
    return hit;
}
