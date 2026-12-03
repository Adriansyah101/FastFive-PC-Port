#ifndef FASTFIVE_MENUUI_H
#define FASTFIVE_MENUUI_H

#include <stddef.h>
#include <stdint.h>

#define MU_LABEL_MAX 128

enum { MU_FONT_BIG = 0, MU_FONT_MEDIUM = 2, MU_FONT_SMALL = 4 };
enum { MU_LOCK_NONE, MU_LOCK_ENV, MU_LOCK_MAC, MU_LOCK_FIXED, MU_LOCK_INFO };
enum { MU_SLOT_TEXT1 = 1, MU_SLOT_LEFT1 = 3, MU_SLOT_RIGHT1 = 6 };
enum { MU_FRAME_LEFT = 0x0d, MU_FRAME_RIGHT = 0x10 };

typedef struct {
    const char *key, *title;
    const char *const *vals, *const *labels;
    int n;
    const char *blank;
    const char *(*fixed)(void);
    const char *(*info)(void);
} mu_setting;

typedef struct {
    void *left, *right, *text;
    mu_setting *set;
    char shown[MU_LABEL_MAX];
    int lock, lit, hidden;
} mu_row;

#define MU_ROWS_MAX 8
#define MU_FIELDS_SIZE 0x300

typedef struct {
    void *page, *back, *accept, *accept_text;
    mu_row row[MU_ROWS_MAX];
    int nrows, sel, keys, side;
} mu_page;

typedef struct {
    int saved, left, right, text, font;
} mu_place;

typedef struct {
    mu_place row[MU_ROWS_MAX];
    int accept, accept_text;
} mu_layout;

int mu_poke32(uint32_t at, uint32_t v);
void *mu_ui(void);
void *mu_ui_menu(void *ui);
int mu_top_page(void *ui);
void mu_goto(void *ui, int page);

typedef struct {
    uint32_t at, was, now;
} mu_imm;

void *mu_arrow_new(void *page, int slot, int frame);
void *mu_button_new(void *ui, void *parent, int slot, int text);
int mu_button_clicked(void *b);
void *mu_bar_button_new(void *ui, void *parent, int text, int align);
void mu_table_rows(void *t, int n);
int mu_table_row_count(void *t);
void mu_table_cell(void *t, int row, int col, const char *text);
void mu_table_header(void *t, int col, int text);
void mu_table_select(void *t, int row);
int mu_table_selected(void *t);
int mu_table_tapped(void *t);
int mu_choice_index(void *w);
void *mu_text_new(void *page, int slot, int font);
int mu_arrow_y(void *w);
void mu_arrow_shift(void *w, int dy);
void mu_arrow_reach(void *w, int x, int is_left);
int mu_text_x(void *w);
int mu_text_y(void *w);
void mu_text_place(void *w, int x, int y);
void mu_text_shift(void *w, int dy);
void mu_text_font(void *w, int font);
void mu_set_text(void *w, const char *s);
int mu_clicked(void *w);
void mu_enable(void *w, int on);
void mu_show(void *w, int on);
int mu_shown(void *w);
void mu_light(void *w, int frame, int on);

void mu_page_from(mu_page *p, void *fields);
void mu_page_layout(mu_page *p, int nrows, int top, int pitch);
void mu_page_refresh(mu_page *p);
int mu_page_select(mu_page *p, unsigned nav);
void mu_layout_save(const mu_page *p, mu_layout *l);
void mu_layout_apply(mu_page *p, const mu_layout *l);
void mu_page_rows(mu_page *p, int total, int visible);

const char *mu_default(const char *key);
const char *mu_value(const mu_setting *s);
int mu_lock(const mu_setting *s);
void mu_label(const mu_setting *s, char *buf, size_t n);
void mu_step(const mu_setting *s, int dir);
void mu_reset(const mu_setting *s);

int mu_clone(void *fields, int build, const mu_imm *imm, size_t n);
int mu_page_clone(mu_page *p, void *scratch, size_t n, int page, int container);

unsigned mu_nav(void);

void fastfive_videomenu_build(void *menu);
void fastfive_videomenu_poll(void *ui, int page, int entered, unsigned nav);
void fastfive_videomenu_install(void);
void fastfive_videomenu_between_frames(void *state, const char *name);

void fastfive_mp_install(void);
void fastfive_mp_build(void *menu);
void fastfive_mp_between_frames(void *state, const char *name);

#endif
