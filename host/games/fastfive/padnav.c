#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "compat.h"

#include "fastfive.h"
#include "log.h"
#include "menuui.h"
#include "shims.h"

#define PAD_MAP_CALL             0x1fddd4u
#define PAD_MAP                  0x1fcc2cu
#define PROFILE_MGR              0x277ea6u
#define PROFILE_OF               0x1fffe4u
#define PROFILE_PAD_MAP          0x19c
#define PAD_SLOT_STATE           0x2d
#define PAD_ACTIONS              14
#define PAD_SLOTS                26
#define CALL_OPCODE              0xe8
#define CALL_LEN                 5

#define GAME_STATE_ID            0x2156c6u
#define STATE_RACE               0x34
#define STATE_CRASH              0x35
#define STATE_REWIND             0x3a
#define STATE_TUTORIAL_CRASH     0x46
#define STATE_TUTORIAL_REWIND    0x47
#define STATE_PAUSE              0x49

#define CAMERA_GET               0x276a86u
#define CAMERA_SET               0x2834d4u
#define CAMERA_MODE              0x238
#define CAMERA_CHASE             3
#define CAMERA_DRIVE_LAST        6
#define CAMERA_LOOK_BACK         0x11

#define UI_TOP                   0x31363cu
#define CONTAINER_ADD_CHILD      0x3112b0u
#define VT_ADD_CHILD             0x48
#define C_CHILDREN               0x18
#define W_ENABLED                0x10
#define W_VISIBLE                0x11
#define W_SPRITE                 0x14
#define SI_HIT                   0x20
#define TB_HIT                   0x60
#define VT_TEXT_BUTTON           0x993308u
#define VT_SPRITE_BUTTON         0x992c08u
#define VT_TOGGLE                0x993148u
#define VT_LIST                  0x992f08u
#define VT_SLIDER                0x992e88u
#define VT_TABLE                 0x9931c8u
#define SLIDER_KNOB              0x18
#define TABLE_SCROLL             0x38
#define TABLE_SELECTED           0x50
#define TABLE_ROWS               0x54
#define TABLE_PITCH              0x58
#define WIDGET_PAGE              0x31e528u
#define PAGE_KIND                0
#define PAGE_VT_TO_LOCAL         0x6c
#define XFORM_DELTA              8.0f
#define XFORM_STEPS              8
#define XFORM_DONE_PX            0.5f
#define XFORM_DET_MIN            1e-4f
#define LIST_ITEMS               0x20
#define LIST_VT_CURRENT          0x58
#define LIST_ALPHA_MIN           0xe0
#define ITEM_X                   0x04
#define ITEM_Y                   0x08
#define ITEM_VISIBLE             0x16
#define ITEM_HIT                 0x18
#define ITEM_ALPHA               0x68
#define W_ID                     0x08
#define PAGE_SLOTS               0x40
#define PAGE_SLOT_COUNT          4
#define UI_SLOT_CONTAINERS       0x54
#define SCREEN_INFO              0x29020au
#define SCREEN_SCALE_X           0x4c
#define SCREEN_SCALE_Y           0x50
#define ARROW_WIDTH              140
#define TREE_DEPTH_MAX           6
#define TARGETS_MAX              64

#define PAGE_VIDEO               0x0d
#define PAGE_GAMEPATCH           0x60
#define PAGE_LOBBIES             0x62

#define PAD_SOUTH                (1u << 1)
#define PAD_EAST                 (1u << 2)
#define HAT_UP                   1
#define HAT_RIGHT                2
#define HAT_DOWN                 4
#define HAT_LEFT                 8

#define MAC_KEY_ESCAPE           0x35
#define CHAR_ESCAPE              0x1b

#define STICK_SPEED_PX_S         1500.0f
#define DPAD_SPEED_PX_S          700.0f
#define STICK_DIRECTION          0.6f
#define SLIDER_STEP              0.1f
#define SCREEN_EDGE_PX           6.0f
#define REPEAT_FIRST_MS          350u
#define FOCUS_SETTLE_MS          150u
#define FOLLOW_MS                1500u
#define REPEAT_NEXT_MS           140u
#define FRAME_MS_MAX             100.0f
#define AHEAD_MIN_PX             4.0f
#define ACROSS_WEIGHT            2.5f
#define CONE_RATIO               0.6f
#define REFERENCE_WIDTH          1280.0f
#define GLIDE_MS                 120.0f
#define GLIDE_MIN_PX             1.0f

enum {
    SLOT_WEST, SLOT_SOUTH, SLOT_EAST, SLOT_NORTH, SLOT_LB, SLOT_RB, SLOT_LT, SLOT_RT, SLOT_BACK, SLOT_START,
    SLOT_HAT_UP, SLOT_HAT_UP_RIGHT, SLOT_HAT_RIGHT, SLOT_HAT_DOWN_RIGHT, SLOT_HAT_DOWN, SLOT_HAT_DOWN_LEFT,
    SLOT_HAT_LEFT, SLOT_HAT_UP_LEFT, SLOT_LY_UP, SLOT_LY_DOWN, SLOT_LX_LEFT, SLOT_LX_RIGHT, SLOT_RY_UP,
    SLOT_RY_DOWN, SLOT_RX_LEFT, SLOT_RX_RIGHT,
};

enum { SLOT_REWIND = SLOT_HAT_UP, SLOT_LOOK = SLOT_HAT_DOWN, SLOT_NITRO = SLOT_SOUTH };

static const int modern_map[PAD_ACTIONS] = {
    SLOT_RT, SLOT_LT, SLOT_HAT_LEFT, SLOT_HAT_RIGHT, SLOT_LX_LEFT, SLOT_LX_RIGHT, SLOT_NORTH,
    SLOT_NITRO, SLOT_LOOK, SLOT_LB, SLOT_RB, SLOT_REWIND, SLOT_EAST, SLOT_WEST,
};

static const int hold_in_rewind[] = {SLOT_SOUTH, SLOT_LB, SLOT_RB, SLOT_RT, SLOT_HAT_LEFT, SLOT_HAT_RIGHT};
static const int hold_in_crash[] = {SLOT_SOUTH, SLOT_RB};
static const int hold_in_race[] = {SLOT_SOUTH};

typedef void (*pad_map_fn)(void *pad);
typedef void *(*object_fn)(void);
typedef void *(*object1_fn)(void *);
typedef void *(*top_fn)(void *ui);
typedef int (*index_fn)(void *self);
typedef int (*state_id_fn)(void);
typedef void (*camera_set_fn)(void *camera, int mode, int blend);
typedef void *(*owner_fn)(const void *w, int kind);
typedef char (*xform_fn)(void *page, float x, float y, float *lx, float *ly);

enum { LIST_NONE, LIST_ITEM, LIST_CURRENT, LIST_SLIDER };

typedef struct {
    float x0, y0, x1, y1, cx, cy, knob;
    int list;
} box;

static int g_modern = -1, g_hooked;
static box g_t[TARGETS_MAX];
static int g_nt;
static unsigned g_prev_buttons, g_prev_dirs, g_repeat_at;
static int g_a_down, g_b_down, g_active, g_focus_pending;
static unsigned g_focus_at, g_follow_end;
static int g_follow = -1;
static float g_seen_x = -1.0f, g_seen_y = -1.0f;
static float g_view_w, g_view_h;
static const void *g_last_top;
static const char *g_last_state;
static int g_glide;
static float g_glide_ms, g_from_x, g_from_y, g_to_x, g_to_y;
static unsigned char g_wait[PAD_SLOTS], g_sent[PAD_SLOTS];
static int g_last_id = -1, g_rewind_pulse, g_rb_was, g_look, g_look_camera;

void fastfive_padnav_reload(void)
{
    const char *e = fastfive_getenv("FASTFIVE_MODERN_PAD_CONTROLS");
    int on = !(e && (!*e || *e == '0'));
    if (on != g_modern)
        fastfive_log("[pad] MODERN_PAD_CONTROLS=%d%s\n", on, g_hooked ? "" : " (race layout not installed)");
    g_modern = on;
}

static void wait_release(const int *slots, size_t n)
{
    for (size_t k = 0; k < n; k++)
        g_wait[slots[k]] = 1;
}

static int crash_state(int id)
{
    return id == STATE_CRASH || id == STATE_TUTORIAL_CRASH;
}

static int rewind_state(int id)
{
    return id == STATE_REWIND || id == STATE_TUTORIAL_REWIND;
}

static void look_back(int id, int held)
{
    char *camera = id == STATE_RACE ? ((object_fn)(uintptr_t)CAMERA_GET)() : NULL;
    if (!camera)
        return;
    int mode = *(const int *)(camera + CAMERA_MODE), drive = mode >= CAMERA_CHASE && mode <= CAMERA_DRIVE_LAST;
    if (held && !g_look && drive) {
        g_look = 1;
        g_look_camera = mode;
        ((camera_set_fn)(uintptr_t)CAMERA_SET)(camera, CAMERA_LOOK_BACK, 0);
    } else if (g_look && (!held || mode != CAMERA_LOOK_BACK)) {
        g_look = 0;
        if (mode == CAMERA_LOOK_BACK)
            ((camera_set_fn)(uintptr_t)CAMERA_SET)(camera, g_look_camera, 0);
    }
}

static int something_released(const unsigned char *s)
{
    for (int k = 0; k < PAD_ACTIONS; k++)
        if (modern_map[k] != SLOT_REWIND && g_sent[modern_map[k]] && !s[modern_map[k]])
            return 1;
    return 0;
}

static void modern_slots(unsigned char *s)
{
    static unsigned char shifted[2];
    static const int shift_slot[2] = {SLOT_EAST, SLOT_WEST};
    for (int k = 0; k < 2; k++) {
        unsigned char now = s[shift_slot[k]];
        s[shift_slot[k]] = now && !shifted[k];
        shifted[k] = now;
    }
    s[SLOT_BACK] |= s[SLOT_START];
    s[SLOT_HAT_RIGHT] |= s[SLOT_HAT_UP_RIGHT] | s[SLOT_HAT_DOWN_RIGHT];
    s[SLOT_HAT_LEFT] |= s[SLOT_HAT_UP_LEFT] | s[SLOT_HAT_DOWN_LEFT];
    int id = ((state_id_fn)(uintptr_t)GAME_STATE_ID)();
    int race = id == STATE_RACE, crash = crash_state(id), rewinding = rewind_state(id);
    if (id != g_last_id) {
        g_last_id = id;
        memset(g_wait, 0, sizeof g_wait);
        g_rewind_pulse = 0;
        if (rewinding)
            wait_release(hold_in_rewind, sizeof hold_in_rewind / sizeof *hold_in_rewind);
        else if (crash)
            wait_release(hold_in_crash, sizeof hold_in_crash / sizeof *hold_in_crash);
        else if (race)
            wait_release(hold_in_race, sizeof hold_in_race / sizeof *hold_in_race);
    }
    int look = s[SLOT_LB] || s[SLOT_RX_LEFT], rb = s[SLOT_RB];
    for (int k = 0; k < PAD_SLOTS; k++) {
        if (!s[k])
            g_wait[k] = 0;
        if (g_wait[k])
            s[k] = 0;
    }
    look_back(id, look);
    int press_rewind = race ? 0 : s[SLOT_SOUTH] || (crash && s[SLOT_RB]);
    s[SLOT_LOOK] = !race && look;
    s[SLOT_LB] = rewinding && s[SLOT_LB];
    s[SLOT_RB] = rewinding && s[SLOT_RB];
    s[SLOT_NITRO] = s[SLOT_SOUTH] && !crash && !rewinding && id != STATE_PAUSE;
    if (race && rb && !g_rb_was)
        g_rewind_pulse = 1;
    else if (race && g_rewind_pulse)
        g_rewind_pulse = something_released(s);
    g_rb_was = rb;
    s[SLOT_REWIND] = (unsigned char)(race ? g_rewind_pulse : press_rewind);
    memcpy(g_sent, s, sizeof g_sent);
}

__attribute__((force_align_arg_pointer))
static void pad_map(void *pad)
{
    int saved[PAD_ACTIONS], *map = NULL;
    unsigned char *s = (unsigned char *)pad + PAD_SLOT_STATE, raw[PAD_SLOTS];
    memcpy(raw, s, sizeof raw);
    if (g_modern > 0) {
        char *profile = ((object1_fn)(uintptr_t)PROFILE_OF)(((object_fn)(uintptr_t)PROFILE_MGR)());
        if (profile) {
            map = (int *)(profile + PROFILE_PAD_MAP);
            memcpy(saved, map, sizeof saved);
            memcpy(map, modern_map, sizeof modern_map);
            modern_slots(s);
        }
    } else {
        g_look = 0;
    }
    ((pad_map_fn)(uintptr_t)PAD_MAP)(pad);
    if (map) {
        memcpy(map, saved, sizeof saved);
        memcpy(s, raw, sizeof raw);
    }
}

void fastfive_padnav_install(void)
{
    const unsigned char *c = (const unsigned char *)(uintptr_t)PAD_MAP_CALL;
    if (*c == CALL_OPCODE && PAD_MAP_CALL + CALL_LEN + *(const uint32_t *)(c + 1) == PAD_MAP) {
        mu_poke32(PAD_MAP_CALL + 1, (uint32_t)(uintptr_t)pad_map - (PAD_MAP_CALL + CALL_LEN));
        g_hooked = 1;
    } else {
        fastfive_log("[pad] the game's pad code is not as expected; the modern race layout is skipped\n");
    }
    fastfive_padnav_reload();
}

static int is_container(const void *w)
{
    return (*(const uint32_t *const *)w)[VT_ADD_CHILD / 4] == CONTAINER_ADD_CHILD;
}

static int to_screen(void *t, xform_fn f, float lx, float ly, float *x, float *y, float jinv[4])
{
    float sx = *x, sy = *y;
    for (int it = 0; it < XFORM_STEPS; it++) {
        float u, v, ux, vx, uy, vy;
        if (!f(t, sx, sy, &u, &v) || !f(t, sx + XFORM_DELTA, sy, &ux, &vx) || !f(t, sx, sy + XFORM_DELTA, &uy, &vy))
            return 0;
        float a = (ux - u) / XFORM_DELTA, b = (uy - u) / XFORM_DELTA, c = (vx - v) / XFORM_DELTA,
              d = (vy - v) / XFORM_DELTA, det = a * d - b * c;
        if (fabsf(det) < XFORM_DET_MIN)
            return 0;
        jinv[0] = d / det, jinv[1] = -b / det, jinv[2] = -c / det, jinv[3] = a / det;
        float ex = lx - u, ey = ly - v, mx = jinv[0] * ex + jinv[1] * ey, my = jinv[2] * ex + jinv[3] * ey;
        sx += mx;
        sy += my;
        if (fabsf(mx) + fabsf(my) < XFORM_DONE_PX)
            break;
    }
    *x = sx;
    *y = sy;
    return 1;
}

static void add_target(const void *w, const int16_t *r, float sx, float sy, int list)
{
    if (g_nt >= TARGETS_MAX || r[2] <= r[0] || r[3] <= r[1])
        return;
    float lx0 = r[0] * sx, ly0 = r[1] * sy, lx1 = r[2] * sx, ly1 = r[3] * sy;
    float lcx = (lx0 + lx1) * 0.5f, lcy = (ly0 + ly1) * 0.5f;
    box b = {lx0, ly0, lx1, ly1, lcx, lcy, lcx, list};
    void *t = list == LIST_SLIDER ? NULL : ((owner_fn)(uintptr_t)WIDGET_PAGE)(w, PAGE_KIND);
    xform_fn f = t ? (xform_fn)(*(void *const *const *)t)[PAGE_VT_TO_LOCAL / sizeof(void *)] : NULL;
    float jinv[4], cx = lcx, cy = lcy;
    if (f && to_screen(t, f, lcx, lcy, &cx, &cy, jinv)) {
        b.cx = cx;
        b.cy = cy;
        for (int k = 0; k < 4; k++) {
            float ex = (k & 1 ? lx1 : lx0) - lcx, ey = (k & 2 ? ly1 : ly0) - lcy;
            float x = cx + jinv[0] * ex + jinv[1] * ey, y = cy + jinv[2] * ex + jinv[3] * ey;
            if (!k || x < b.x0) b.x0 = x;
            if (!k || x > b.x1) b.x1 = x;
            if (!k || y < b.y0) b.y0 = y;
            if (!k || y > b.y1) b.y1 = y;
        }
    }
    if (b.cx < SCREEN_EDGE_PX || b.cy < SCREEN_EDGE_PX || b.cx > g_view_w - SCREEN_EDGE_PX || b.cy > g_view_h - SCREEN_EDGE_PX)
        return;
    g_t[g_nt++] = b;
}

static void collect(const unsigned char *w, int depth, float sx, float sy)
{
    if (!w[W_VISIBLE])
        return;
    if (is_container(w)) {
        if (depth >= TREE_DEPTH_MAX)
            return;
        void *const *it = *(void *const *const *)(w + C_CHILDREN);
        void *const *end = *(void *const *const *)(w + C_CHILDREN + sizeof(void *));
        for (; it && it < end; it++)
            if (*it)
                collect(*it, depth + 1, sx, sy);
        return;
    }
    if (!w[W_ENABLED])
        return;
    int16_t r[4];
    uint32_t vt = *(const uint32_t *)w;
    const unsigned char *si = *(const unsigned char *const *)(w + W_SPRITE);
    if (vt == VT_TEXT_BUTTON) {
        memcpy(r, w + TB_HIT, sizeof r);
        add_target(w, r, sx, sy, 0);
    } else if ((vt == VT_SPRITE_BUTTON || vt == VT_TOGGLE) && si) {
        memcpy(r, si + SI_HIT, sizeof r);
        add_target(w, r, sx, sy, 0);
    } else if (vt == VT_SLIDER && si && *(const unsigned char *const *)(w + SLIDER_KNOB)) {
        int16_t k[4];
        memcpy(r, si + SI_HIT, sizeof r);
        memcpy(k, *(const unsigned char *const *)(w + SLIDER_KNOB) + SI_HIT, sizeof k);
        int n = g_nt;
        add_target(w, r, sx, sy, LIST_SLIDER);
        if (g_nt > n)
            g_t[n].knob = (k[0] + k[2]) * 0.5f * sx;
    } else if (vt == VT_TABLE && si) {
        memcpy(r, si + SI_HIT, sizeof r);
        int rows = *(const int *)(w + TABLE_ROWS), pitch = *(const int *)(w + TABLE_PITCH);
        int top = r[1] + (int)*(const float *)(w + TABLE_SCROLL), selected = *(const int *)(w + TABLE_SELECTED);
        for (int n = 0; pitch > 0 && n < rows; n++) {
            int y = top + n * pitch;
            if (y + pitch / 2 < r[1] || y + pitch / 2 >= r[3])
                continue;
            int16_t q[4] = {r[0], (int16_t)y, r[2], (int16_t)(y + pitch)};
            add_target(w, q, sx, sy, n == selected ? LIST_CURRENT : LIST_ITEM);
        }
    } else if (vt == VT_LIST && si) {
        int current = ((index_fn)(*(void *const *const *)w)[LIST_VT_CURRENT / sizeof(void *)])((void *)w);
        int alpha_min = *(const int *)(w + LIST_ALPHA_MIN);
        void *const *li = *(void *const *const *)(w + LIST_ITEMS);
        void *const *le = *(void *const *const *)(w + LIST_ITEMS + sizeof(void *));
        for (int n = 0; li && li < le; li++, n++) {
            const unsigned char *it = *li;
            if (!it || !it[ITEM_VISIBLE] || it[ITEM_ALPHA] < alpha_min)
                continue;
            float x = *(const float *)(it + ITEM_X), y = *(const float *)(it + ITEM_Y);
            const int16_t *ir = (const int16_t *)(it + ITEM_HIT);
            int16_t q[4] = {(int16_t)(x + ir[0]), (int16_t)(y + ir[1]), (int16_t)(x + ir[2]), (int16_t)(y + ir[3])};
            add_target(w, q, sx, sy, n == current ? LIST_CURRENT : LIST_ITEM);
        }
    }
}

static void find_targets(const void *ui, const void *top)
{
    g_nt = 0;
    const char *screen = ((object_fn)(uintptr_t)SCREEN_INFO)();
    if (!top || !screen)
        return;
    float sx = *(const float *)(screen + SCREEN_SCALE_X), sy = *(const float *)(screen + SCREEN_SCALE_Y);
    collect(top, 0, sx, sy);
    const int *slot = (const int *)((const char *)top + PAGE_SLOTS);
    void *const *it = *(void *const *const *)((const char *)ui + UI_SLOT_CONTAINERS);
    void *const *end = *(void *const *const *)((const char *)ui + UI_SLOT_CONTAINERS + sizeof(void *));
    for (; it && it < end; it++) {
        const unsigned char *c = *it;
        if (!c)
            continue;
        for (int k = 0; k < PAGE_SLOT_COUNT; k++)
            if (slot[k] >= 0 && *(const int *)(c + W_ID) == slot[k])
                collect(c, 0, sx, sy);
    }
}

static int inside(const box *b, float x, float y)
{
    return x >= b->x0 && x < b->x1 && y >= b->y0 && y < b->y1;
}

static void centre(const box *b, float *x, float *y)
{
    *x = b->cx;
    *y = b->cy;
}

static void move_to(float x, float y)
{
    fastfive_input_post_pointer(g_a_down ? FASTFIVE_POINTER_DRAG : FASTFIVE_POINTER_MOVE, x, y);
}

static void glide_to(float x, float y)
{
    if (g_glide && x == g_to_x && y == g_to_y)
        return;
    fastfive_input_pointer(&g_from_x, &g_from_y);
    g_to_x = x;
    g_to_y = y;
    g_glide_ms = 0.0f;
    g_glide = !g_a_down && fabsf(x - g_from_x) + fabsf(y - g_from_y) >= GLIDE_MIN_PX;
    if (!g_glide)
        move_to(x, y);
}

static void glide_finish(void)
{
    if (g_glide)
        move_to(g_to_x, g_to_y);
    g_glide = 0;
}

static void glide_step(float ms)
{
    if (!g_glide)
        return;
    g_glide_ms += ms;
    if (g_glide_ms >= GLIDE_MS) {
        glide_finish();
        return;
    }
    float left = 1.0f - g_glide_ms / GLIDE_MS, k = 1.0f - left * left * left;
    move_to(g_from_x + (g_to_x - g_from_x) * k, g_from_y + (g_to_y - g_from_y) * k);
}

static void focus_point(float *x, float *y)
{
    fastfive_input_pointer(x, y);
    if (g_glide) {
        *x = g_to_x;
        *y = g_to_y;
    }
}

static float frame_ms(void)
{
    static LONGLONG last;
    LARGE_INTEGER now, hz;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&hz);
    float ms = last ? (float)((double)(now.QuadPart - last) * 1000.0 / (double)hz.QuadPart) : 0.0f;
    last = now.QuadPart;
    return ms > FRAME_MS_MAX ? FRAME_MS_MAX : ms;
}

static int first_target(void)
{
    int best = -1;
    for (int i = 0; i < g_nt; i++)
        if (g_t[i].list == LIST_CURRENT)
            return i;
    for (int i = 0; i < g_nt; i++)
        if (best < 0 || g_t[i].y0 < g_t[best].y0 || (g_t[i].y0 == g_t[best].y0 && g_t[i].x0 < g_t[best].x0))
            best = i;
    return best;
}

static float gap(float a0, float a1, float b0, float b1)
{
    return a1 < b0 ? b0 - a1 : b1 < a0 ? a0 - b1 : 0.0f;
}

static int focused(float px, float py)
{
    int best = -1;
    float best_d = 0.0f;
    for (int i = 0; i < g_nt; i++) {
        if (!inside(&g_t[i], px, py))
            continue;
        float d = fabsf(g_t[i].cx - px) + fabsf(g_t[i].cy - py);
        if (best < 0 || d < best_d) {
            best = i;
            best_d = d;
        }
    }
    return best;
}

static void snap(unsigned dir, float px, float py)
{
    int from = focused(px, py);
    if (from < 0) {
        int i = first_target();
        if (i >= 0) {
            float x, y;
            centre(&g_t[i], &x, &y);
            glide_to(x, y);
        }
        return;
    }
    if (g_t[from].list == LIST_SLIDER && (dir == HAT_LEFT || dir == HAT_RIGHT)) {
        const box *b = &g_t[from];
        float to = b->knob + (dir == HAT_LEFT ? -SLIDER_STEP : SLIDER_STEP) * (b->x1 - b->x0);
        to = to < b->x0 ? b->x0 : to > b->x1 - 1.0f ? b->x1 - 1.0f : to;
        g_glide = 0;
        fastfive_input_post_pointer(FASTFIVE_POINTER_MOVE, to, b->cy);
        fastfive_input_post_pointer(FASTFIVE_POINTER_DOWN, to, b->cy);
        fastfive_input_post_pointer(FASTFIVE_POINTER_UP, to, b->cy);
        return;
    }
    float fx, fy;
    centre(&g_t[from], &fx, &fy);
    float dx = dir == HAT_LEFT ? -1.0f : dir == HAT_RIGHT ? 1.0f : 0.0f;
    float dy = dir == HAT_UP ? -1.0f : dir == HAT_DOWN ? 1.0f : 0.0f;
    int best = -1;
    float best_score = 0.0f;
    for (int cone = 1; cone >= 0 && best < 0; cone--)
        for (int i = 0; i < g_nt; i++) {
            if (i == from)
                continue;
            float cx, cy;
            centre(&g_t[i], &cx, &cy);
            float ahead = (cx - fx) * dx + (cy - fy) * dy;
            float across = dx != 0.0f ? gap(g_t[i].y0, g_t[i].y1, g_t[from].y0, g_t[from].y1)
                                      : gap(g_t[i].x0, g_t[i].x1, g_t[from].x0, g_t[from].x1);
            if (ahead < AHEAD_MIN_PX || (cone && ahead < CONE_RATIO * across))
                continue;
            float score = ahead + ACROSS_WEIGHT * across;
            if (best < 0 || score < best_score) {
                best = i;
                best_score = score;
            }
        }
    if (best >= 0) {
        float x, y;
        centre(&g_t[best], &x, &y);
        glide_to(x, y);
    }
}

static unsigned directions(float sx, float sy, int hat)
{
    unsigned d = (unsigned)hat & (HAT_UP | HAT_RIGHT | HAT_DOWN | HAT_LEFT);
    d |= sy < -STICK_DIRECTION ? HAT_UP : sy > STICK_DIRECTION ? HAT_DOWN : 0;
    d |= sx < -STICK_DIRECTION ? HAT_LEFT : sx > STICK_DIRECTION ? HAT_RIGHT : 0;
    return d;
}

static int pad_pressed(void)
{
    float sx, sy;
    unsigned buttons;
    int hat;
    return g_modern > 0 && fastfive_input_focused() && fastfive_joy_peek(&sx, &sy, &buttons, &hat) &&
           (buttons || directions(sx, sy, hat));
}

void fastfive_padnav_point_at(const void *widget)
{
    const char *screen = ((object_fn)(uintptr_t)SCREEN_INFO)();
    if (!widget || !screen || !pad_pressed())
        return;
    g_nt = 0;
    collect(widget, 0, *(const float *)(screen + SCREEN_SCALE_X), *(const float *)(screen + SCREEN_SCALE_Y));
    int i = first_target();
    if (i >= 0)
        glide_to(g_t[i].cx, g_t[i].cy);
}

void fastfive_padnav_point_at_arrow(const void *arrow, int is_left)
{
    const char *screen = ((object_fn)(uintptr_t)SCREEN_INFO)();
    const unsigned char *si = arrow ? *(const unsigned char *const *)((const unsigned char *)arrow + W_SPRITE) : NULL;
    if (!si || !screen || !pad_pressed())
        return;
    int16_t r[4];
    memcpy(r, si + SI_HIT, sizeof r);
    if (is_left)
        r[2] = (int16_t)(r[0] + ARROW_WIDTH);
    else
        r[0] = (int16_t)(r[2] - ARROW_WIDTH);
    g_nt = 0;
    add_target(arrow, r, *(const float *)(screen + SCREEN_SCALE_X), *(const float *)(screen + SCREEN_SCALE_Y), LIST_NONE);
    if (g_nt)
        glide_to(g_t[0].cx, g_t[0].cy);
}

static void release_all(void)
{
    float x, y;
    fastfive_input_pointer(&x, &y);
    if (g_a_down)
        fastfive_input_post_pointer(FASTFIVE_POINTER_UP, x, y);
    if (g_b_down)
        fastfive_input_post_key(MAC_KEY_ESCAPE, CHAR_ESCAPE, 0);
    g_a_down = g_b_down = 0;
}

static unsigned one_direction(unsigned d)
{
    return d & HAT_UP ? HAT_UP : d & HAT_DOWN ? HAT_DOWN : d & HAT_LEFT ? HAT_LEFT : d & HAT_RIGHT ? HAT_RIGHT : 0;
}

static int menu_state(const char *name)
{
    return strcmp(name, "GS_Race") && strcmp(name, "GS_Video") && strcmp(name, "GS_UniversalLogo") &&
           strcmp(name, "GS_Init") && strcmp(name, "GS_Race_Load");
}

void fastfive_padnav_between_frames(void *state, const char *name)
{
    (void)state;
    unsigned now = GetTickCount();
    float ms = frame_ms();
    float sx, sy, rx, ry;
    unsigned buttons;
    int hat;
    void *ui = mu_ui();
    if (g_modern <= 0 || !name || !ui || !fastfive_input_focused() || !fastfive_joy_peek(&sx, &sy, &buttons, &hat)) {
        release_all();
        g_glide = 0;
        g_prev_buttons = ~0u;
        return;
    }
    fastfive_joy_peek_right(&rx, &ry);
    int vx, vy, vw, vh, gw, gh;
    fastfive_gl_view_rect(&vx, &vy, &vw, &vh, &gw, &gh);
    g_view_w = (float)gw;
    g_view_h = (float)gh;
    float px, py;
    fastfive_input_pointer(&px, &py);
    if (px != g_seen_x || py != g_seen_y) {
        g_active = 0;
        g_glide = 0;
    }
    if (rx != 0.0f || ry != 0.0f)
        g_glide = 0;
    int page = mu_top_page(ui);
    if (!menu_state(name) || page == PAGE_VIDEO || page == PAGE_GAMEPATCH || page == PAGE_LOBBIES) {
        release_all();
        if (!menu_state(name))
            g_glide = 0;
        else if (buttons & ~g_prev_buttons & PAD_SOUTH)
            glide_finish();
        glide_step(ms);
        fastfive_input_pointer(&g_seen_x, &g_seen_y);
        g_prev_buttons = buttons;
        g_prev_dirs = directions(sx, sy, hat);
        return;
    }
    const void *top = ((top_fn)(uintptr_t)UI_TOP)(ui);
    find_targets(ui, top);
    if (!g_nt && !strcmp(name, "GS_Tutorial")) {
        release_all();
        g_glide = 0;
        g_prev_buttons = buttons;
        g_prev_dirs = directions(sx, sy, hat);
        return;
    }
    unsigned dirs = directions(sx, sy, hat), pressed = buttons & ~g_prev_buttons;
    if (buttons || dirs || rx != 0.0f || ry != 0.0f)
        g_active = 1;
    int changed = top != g_last_top || name != g_last_state;
    g_last_top = top;
    g_last_state = name;
    if (FASTFIVE_DEV && changed)
        fastfive_log("[pad] %s page %d: %d targets\n", name, page, g_nt);
    if (changed) {
        g_focus_pending = 1;
        g_focus_at = now + FOCUS_SETTLE_MS;
        g_follow = -1;
    }
    if (g_nt) {
        if (g_focus_pending && (int)(now - g_focus_at) >= 0) {
            g_focus_pending = 0;
            g_follow = g_active ? first_target() : -1;
            g_follow_end = now + FOLLOW_MS;
            if (g_follow >= 0)
                glide_to(g_t[g_follow].cx, g_t[g_follow].cy);
        }
        if (g_follow >= 0 && (dirs || pressed || rx != 0.0f || ry != 0.0f || (int)(now - g_follow_end) >= 0))
            g_follow = -1;
        if (g_follow >= 0 && g_follow < g_nt) {
            centre(&g_t[g_follow], &g_to_x, &g_to_y);
            if (!g_glide && (g_to_x != px || g_to_y != py))
                move_to(g_to_x, g_to_y);
        }
        focus_point(&px, &py);
        unsigned d = one_direction(dirs), fresh = one_direction(dirs & ~g_prev_dirs);
        if (fresh) {
            snap(fresh, px, py);
            g_repeat_at = now + REPEAT_FIRST_MS;
        } else if (d && (int)(now - g_repeat_at) >= 0) {
            snap(d, px, py);
            g_repeat_at = now + REPEAT_NEXT_MS;
        }
    }
    if (!g_nt && dirs)
        g_glide = 0;
    if (pressed & PAD_SOUTH)
        glide_finish();
    glide_step(ms);
    fastfive_input_pointer(&px, &py);
    if ((!g_nt && dirs) || rx != 0.0f || ry != 0.0f) {
        float k = ms / 1000.0f * (float)gw / REFERENCE_WIDTH;
        float mx = rx * fabsf(rx) * STICK_SPEED_PX_S, my = ry * fabsf(ry) * STICK_SPEED_PX_S;
        if (!g_nt) {
            mx += dirs & HAT_LEFT ? -DPAD_SPEED_PX_S : dirs & HAT_RIGHT ? DPAD_SPEED_PX_S : 0.0f;
            my += dirs & HAT_UP ? -DPAD_SPEED_PX_S : dirs & HAT_DOWN ? DPAD_SPEED_PX_S : 0.0f;
        }
        float nx = px + mx * k, ny = py + my * k;
        nx = nx < 0.0f ? 0.0f : nx > gw - 1 ? (float)(gw - 1) : nx;
        ny = ny < 0.0f ? 0.0f : ny > gh - 1 ? (float)(gh - 1) : ny;
        if (nx != px || ny != py)
            move_to(nx, ny);
    }
    fastfive_input_pointer(&px, &py);
    if (pressed & PAD_SOUTH) {
        fastfive_input_post_pointer(FASTFIVE_POINTER_DOWN, px, py);
        g_a_down = 1;
    } else if (g_a_down && !(buttons & PAD_SOUTH)) {
        fastfive_input_post_pointer(FASTFIVE_POINTER_UP, px, py);
        g_a_down = 0;
    }
    if (pressed & PAD_EAST) {
        fastfive_input_post_key(MAC_KEY_ESCAPE, CHAR_ESCAPE, 1);
        g_b_down = 1;
    } else if (g_b_down && !(buttons & PAD_EAST)) {
        fastfive_input_post_key(MAC_KEY_ESCAPE, CHAR_ESCAPE, 0);
        g_b_down = 0;
    }
    fastfive_input_pointer(&g_seen_x, &g_seen_y);
    g_prev_buttons = buttons;
    g_prev_dirs = dirs;
}
