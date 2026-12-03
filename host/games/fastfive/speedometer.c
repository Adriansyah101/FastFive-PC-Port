#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fastfive.h"
#include "game.h"
#include "log.h"
#include "menuui.h"
#include "shims.h"

#define HUD_DRAW_CALL      0x28759du
#define HUD_DRAW           0x35072au
#define CALL_OPCODE        0xe8
#define CALL_LEN           5

#define CAR_OF             0x2d7912u
#define CAR_LOCAL          (-1)
#define RACE_INFO_GET      0x20c488u
#define RACE_TYPE_GET      0x1ff54eu
#define RACE_DRAG          5
#define SPRITE_CACHE       0x277034u
#define FONT_FIND          0x2e3c58u
#define SPRITE_FIND        0x2e3c0eu
#define TEXT_DRAW          0x2dd8ecu
#define FRAME_PAINT        0x2e0bb4u
#define SCREEN_INFO        0x29020au

#define SCREEN_W           0x40
#define SCREEN_H           0x44
#define SCREEN_SCALE_Y     0x4c
#define SCREEN_SCALE_X     0x50
#define FONT_SCALE_X       0xa4
#define FONT_SCALE_Y       0xa8
#define FONT_COLOUR        0xb1

#define CAR_PHYS           0x64
#define CAR_FINISHED       0x16b8
#define CAR_RACE_MS        0x1094
#define PHYS_GEAR          0x77c
#define PHYS_SPEED         0x794
#define GEAR_REVERSE       0
#define GEAR_NEUTRAL       (-1)

#define DRAG_GEAR_FRAME    0x1d
#define ANCHOR_HCENTRE     0x01
#define ANCHOR_RIGHT       0x02
#define ANCHOR_VCENTRE     0x10
#define TEXT_ALL           0x10000
#define ALPHA_FULL         0xff

#define MPH_PER_KMH        0.621371f
#define DISC_RADIUS        42
#define MARGIN_X           10
#define MARGIN_Y           8
#define SPEED_GAP          4
#define SPEED_RISE         11
#define UNIT_DROP          13

enum { SPEEDO_OFF, SPEEDO_KMH, SPEEDO_MPH };

typedef void (*hud_draw_fn)(void *hud);
typedef void *(*object_fn)(void);
typedef char *(*car_fn)(int index);
typedef int (*race_type_fn)(void *info);
typedef void *(*find_fn)(void *cache, const char *name);
typedef int (*text_fn)(void *font, const char *s, int x, int y, int anchor, int alpha, int from, int to, const char *tail);
typedef void (*paint_fn)(void *sprite, int frame, int x, int y, int flags, int a, int b, int alpha);

static const char FONT_BIG[] = "Sprites/menu_font_medium.bsprite";
static const char FONT_SMALL[] = "Sprites/menu_font_sm.bsprite";
static const char INTERFACE[] = "Sprites/interface.bsprite";
static const unsigned char WHITE[4] = {0xff, 0xff, 0xff, 0xff};

static int g_mode = -1, g_hooked, g_drawn;

void fastfive_speedometer_reload(void)
{
    const char *e = fastfive_getenv("FASTFIVE_SPEEDOMETER");
    int m = !e || !*e ? SPEEDO_KMH : *e - '0';
    if (m < SPEEDO_OFF || m > SPEEDO_MPH)
        m = SPEEDO_KMH;
    if (m != g_mode)
        fastfive_log("[hud] SPEEDOMETER=%d%s\n", m, g_hooked ? "" : " (not installed)");
    g_mode = m;
}

static void text(void *font, const char *s, int x, int y, int anchor, const char *screen)
{
    char *f = font;
    float sx = *(float *)(f + FONT_SCALE_X), sy = *(float *)(f + FONT_SCALE_Y);
    *(float *)(f + FONT_SCALE_X) = *(const float *)(screen + SCREEN_SCALE_X);
    *(float *)(f + FONT_SCALE_Y) = *(const float *)(screen + SCREEN_SCALE_Y);
    memcpy(f + FONT_COLOUR, WHITE, sizeof WHITE);
    ((text_fn)(uintptr_t)TEXT_DRAW)(font, s, x, y, anchor, ALPHA_FULL, 0, TEXT_ALL, NULL);
    *(float *)(f + FONT_SCALE_X) = sx;
    *(float *)(f + FONT_SCALE_Y) = sy;
}

static void gear_name(int gear, char *buf, size_t n)
{
    if (gear == GEAR_NEUTRAL)
        snprintf(buf, n, "N");
    else if (gear == GEAR_REVERSE)
        snprintf(buf, n, "R");
    else
        snprintf(buf, n, "%d", gear);
}

static void draw_cluster(void)
{
    const char *state = fastfive_game_state_name();
    if (!state || strcmp(state, "GS_Race"))
        return;
    char *car = ((car_fn)(uintptr_t)CAR_OF)(CAR_LOCAL);
    const char *screen = ((object_fn)(uintptr_t)SCREEN_INFO)();
    void *cache = ((object_fn)(uintptr_t)SPRITE_CACHE)();
    if (!car || !screen || !cache || car[CAR_FINISHED])
        return;
    if (*(int *)(car + CAR_RACE_MS) <= 0) {
        g_drawn = 0;
        return;
    }
    void *big = ((find_fn)(uintptr_t)FONT_FIND)(cache, FONT_BIG);
    void *small = ((find_fn)(uintptr_t)FONT_FIND)(cache, FONT_SMALL);
    if (!big || !small)
        return;
    char *phys = car + CAR_PHYS;
    int gear = *(int *)(phys + PHYS_GEAR);
    float kmh = fabsf(*(float *)(phys + PHYS_SPEED));
    int speed = (int)((g_mode == SPEEDO_MPH ? kmh * MPH_PER_KMH : kmh) + 0.5f);
    int w = *(const int *)(screen + SCREEN_W), h = *(const int *)(screen + SCREEN_H);
    int drag = ((race_type_fn)(uintptr_t)RACE_TYPE_GET)(((object_fn)(uintptr_t)RACE_INFO_GET)()) == RACE_DRAG;
    int gx = w - MARGIN_X - DISC_RADIUS, gy = h - MARGIN_Y - DISC_RADIUS;
    int right = drag ? w - MARGIN_X : gx - DISC_RADIUS - SPEED_GAP;
    char buf[16];
    if (!drag) {
        void *sprite = ((find_fn)(uintptr_t)SPRITE_FIND)(cache, INTERFACE);
        if (sprite) {
            unsigned char was[4];
            memcpy(was, (char *)sprite + FONT_COLOUR, sizeof was);
            memcpy((char *)sprite + FONT_COLOUR, WHITE, sizeof WHITE);
            ((paint_fn)(uintptr_t)FRAME_PAINT)(sprite, DRAG_GEAR_FRAME, gx, gy, 0, 0, 0, ALPHA_FULL);
            memcpy((char *)sprite + FONT_COLOUR, was, sizeof was);
        }
        gear_name(gear, buf, sizeof buf);
        text(big, buf, gx, gy, ANCHOR_HCENTRE | ANCHOR_VCENTRE, screen);
    }
    snprintf(buf, sizeof buf, "%d", speed);
    text(big, buf, right, gy - SPEED_RISE, ANCHOR_RIGHT | ANCHOR_VCENTRE, screen);
    text(small, g_mode == SPEEDO_MPH ? "MPH" : "KM/H", right, gy + UNIT_DROP, ANCHOR_RIGHT | ANCHOR_VCENTRE, screen);
    if (!g_drawn) {
        g_drawn = 1;
        fastfive_log("[hud] speedometer drawn at %d ms of the race: HUD %dx%d, gear %d, %d %s%s\n",
                     *(int *)(car + CAR_RACE_MS), w, h, gear, speed,
                     g_mode == SPEEDO_MPH ? "mph" : "km/h", drag ? ", drag race (speed only)" : "");
    }
}

__attribute__((force_align_arg_pointer))
static void hud_draw(void *hud)
{
    ((hud_draw_fn)(uintptr_t)HUD_DRAW)(hud);
    if (g_mode > SPEEDO_OFF)
        draw_cluster();
}

void fastfive_speedometer_install(void)
{
    const unsigned char *c = (const unsigned char *)(uintptr_t)HUD_DRAW_CALL;
    if (*c != CALL_OPCODE || HUD_DRAW_CALL + CALL_LEN + *(const uint32_t *)(c + 1) != HUD_DRAW) {
        fastfive_log("[hud] the race HUD's code is not as expected; SPEEDOMETER skipped\n");
        return;
    }
    mu_poke32(HUD_DRAW_CALL + 1, (uint32_t)(uintptr_t)hud_draw - (HUD_DRAW_CALL + CALL_LEN));
    g_hooked = 1;
    fastfive_speedometer_reload();
}
