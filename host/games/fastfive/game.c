#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "compat.h"

#include "fastfive.h"
#include "game.h"
#include "log.h"
#include "menuui.h"
#include "shims.h"

#define SND_CALL_RPM    0x488a36u
#define SND_CALL_TYPE   0x488b02u
#define SND_DRAG_CMP    0x488b07u
#define SND_JOLT_STORE  0x488c0au
#define CAR_RPM_GET     0x288296u
#define RACE_TYPE_GET   0x1ff54eu
#define RACE_INFO_GET   0x20c488u
#define CALL_OPCODE     0xe8
#define CALL_LEN        5
#define NOP_OPCODE      0x90
#define RACE_DRAG       5

#define FRAME_RACE      8
#define FRAME_MS        0xc
#define FRAME_INDEX     (-0x50)
#define FRAME_CAR       (-0x54)
#define CAR_PHYS        0x64
#define CAR_VT_NITRO    0x80
#define PHYS_Y          0x270
#define PHYS_SPEED      0x794
#define PHYS_RPM        0x7b0
#define PHYS_GEAR       0x77c
#define PHYS_GEARS      0x550
#define PHYS_LIMIT      0x53c
#define PHYS_REDLINE    0x540
#define RACE_FAKE_RPM   0x6ec

#define CARS_MAX        16
#define WHEELS_DOWN_MIN 2
#define KMH_PER_MPS     3.6f
#define MS_PER_S        1000.0f
#define MIN_TRAVEL      0.05f
#define GRADE_TAU_MS    300.0f
#define DOWNHILL_GRADE  0.04f
#define OVER_HOLD_MS    1500
#define AIR_MIN_MS      250
#define AIR_REV_PER_S   10000.0f
#define FLAT_KNEE_RPM   500.0f
#define FLAT_MARGIN_RPM 100.0f
#define RPM_SLEW_PER_S  4000.0f
#define HANDOVER_RPM    50.0f

enum { MODE_REAL, MODE_FLAT, MODE_GAME, MODE_AIR };

static const unsigned short wheel_down[] = {0x970, 0x9bc, 0xa08, 0xa54};
static const unsigned char jolt_store[] = {0x88, 0x82, 0x8c, 0x07, 0x00, 0x00};
static const unsigned char drag_cmp[] = {0x83, 0xf8, RACE_DRAG, 0x74, 0x09};

static struct { char *phys; float q, off, y, grade; int hold, slope, air, gear; char mode; } g_cars[CARS_MAX];
static int g_shift_on, g_flat;

static void patch(uint32_t at, const void *src, size_t n)
{
    DWORD old;
    if (VirtualProtect((void *)(uintptr_t)at, n, PAGE_EXECUTE_READWRITE, &old)) {
        memcpy((void *)(uintptr_t)at, src, n);
        VirtualProtect((void *)(uintptr_t)at, n, old, &old);
        FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)at, n);
    }
}

static int calls_to(uint32_t at, uint32_t to)
{
    const unsigned char *c = (const unsigned char *)(uintptr_t)at;
    return c[0] == CALL_OPCODE && at + CALL_LEN + *(const uint32_t *)(c + 1) == to;
}

static void set_call(uint32_t at, const void *to)
{
    uint32_t rel = (uint32_t)(uintptr_t)to - (at + CALL_LEN);
    patch(at + 1, &rel, sizeof rel);
}

static float approach(float k_ms, int ms) { return 1.0f - expf(-(float)ms / k_ms); }

static float soft_ceiling(float rpm, float knee, float limit)
{
    float span = limit - knee;
    if (rpm <= knee || span <= 0.0f)
        return rpm;
    return knee + span * (1.0f - expf(-(rpm - knee) / span));
}

__attribute__((force_align_arg_pointer))
static int top_gear_rpm(char *phys)
{
    int rpm = *(int *)(phys + PHYS_RPM);
    char *frame = *(char **)__builtin_frame_address(0);
    g_flat = 0;
    if ((uint32_t)(uintptr_t)__builtin_return_address(0) != SND_CALL_RPM + CALL_LEN || !frame
        || *(char **)(frame + FRAME_CAR) + CAR_PHYS != phys)
        return rpm;
    int idx = *(int *)(frame + FRAME_INDEX), ms = *(int *)(frame + FRAME_MS);
    if (idx < 0 || idx >= CARS_MAX)
        return rpm;
    char *car = phys - CAR_PHYS;
    int *fake = (int *)(*(char **)(frame + FRAME_RACE) + RACE_FAKE_RPM) + idx;
    float y = *(float *)(phys + PHYS_Y);
    int gear = *(int *)(phys + PHYS_GEAR), gears = *(int *)(phys + PHYS_GEARS);
    if (g_cars[idx].phys != phys) {
        memset(&g_cars[idx], 0, sizeof g_cars[idx]);
        g_cars[idx].phys = phys;
        g_cars[idx].q = (float)rpm;
        g_cars[idx].y = y;
        g_cars[idx].gear = gear;
    }
    int down = 0;
    for (size_t i = 0; i < sizeof wheel_down / sizeof *wheel_down; i++)
        down += phys[wheel_down[i]] != 0;
    if (ms > 0) {
        float ds = *(float *)(phys + PHYS_SPEED) / KMH_PER_MPS * (float)ms / MS_PER_S, k = approach(GRADE_TAU_MS, ms);
        float grade = ds > MIN_TRAVEL && down >= WHEELS_DOWN_MIN ? (g_cars[idx].y - y) / ds : 0.0f;
        g_cars[idx].grade += (grade - g_cars[idx].grade) * k;
    }
    g_cars[idx].y = y;
    g_cars[idx].air = down < WHEELS_DOWN_MIN ? g_cars[idx].air + (ms > 0 ? ms : 0) : 0;
    int limit = *(int *)(phys + PHYS_LIMIT), redline = *(int *)(phys + PHYS_REDLINE);
    int nitro = ((int (*)(void *, int))(*(void ***)car)[CAR_VT_NITRO / sizeof(void *)])(car, 0) >= 0;
    g_cars[idx].hold = nitro ? OVER_HOLD_MS : g_cars[idx].hold > ms ? g_cars[idx].hold - ms : 0;
    g_cars[idx].slope = g_cars[idx].grade > DOWNHILL_GRADE ? OVER_HOLD_MS : g_cars[idx].slope > ms ? g_cars[idx].slope - ms : 0;
    int type = ((int (*)(void *))(uintptr_t)RACE_TYPE_GET)(((void *(*)(void))(uintptr_t)RACE_INFO_GET)());
    if (type == RACE_DRAG) {
        g_cars[idx].q = (float)rpm;
        g_cars[idx].off = 0.0f;
        g_cars[idx].mode = MODE_REAL;
        g_cars[idx].gear = gear;
        return rpm;
    }
    int top = gears >= 2 && gear >= gears;
    float flat = soft_ceiling((float)rpm, (float)redline - FLAT_KNEE_RPM, (float)redline - FLAT_MARGIN_RPM);
    int game = top && (g_cars[idx].hold > 0
        || (g_cars[idx].mode == MODE_GAME && *fake > 0 && (float)*fake < flat - HANDOVER_RPM));
    int mode = game ? MODE_GAME : g_cars[idx].air >= AIR_MIN_MS ? MODE_AIR
        : top && g_cars[idx].slope <= 0 ? MODE_FLAT : MODE_REAL;
    float target = mode == MODE_AIR ? (float)limit : mode == MODE_FLAT ? flat : (float)rpm;
    if (gear != g_cars[idx].gear)
        g_cars[idx].off = 0.0f;
    else if (mode != g_cars[idx].mode)
        g_cars[idx].off = (g_cars[idx].mode == MODE_GAME && *fake > 0 ? (float)*fake : g_cars[idx].q) - target;
    g_cars[idx].mode = (char)mode;
    g_cars[idx].gear = gear;
    float rate = mode == MODE_AIR ? AIR_REV_PER_S : RPM_SLEW_PER_S;
    float step = rate * (float)(ms > 0 ? ms : 0) / MS_PER_S, o = g_cars[idx].off;
    g_cars[idx].off = o > step ? o - step : o < -step ? o + step : 0.0f;
    g_cars[idx].q = target + g_cars[idx].off;
    if (top && mode != MODE_GAME) {
        *fake = 0;
        g_flat = 1;
    }
    return (int)(g_cars[idx].q + 0.5f);
}

__attribute__((force_align_arg_pointer))
static int top_gear_race_type(void *info)
{
    return g_flat ? RACE_DRAG : ((int (*)(void *))(uintptr_t)RACE_TYPE_GET)(info);
}

static void fake_shift_apply(void)
{
    const char *e = fastfive_getenv("FASTFIVE_NO_FAKE_SHIFT");
    int want = !(e && (!*e || *e == '0'));
    if (want && !g_shift_on) {
        if (!calls_to(SND_CALL_RPM, CAR_RPM_GET) || !calls_to(SND_CALL_TYPE, RACE_TYPE_GET)
            || memcmp((const void *)(uintptr_t)SND_JOLT_STORE, jolt_store, sizeof jolt_store)
            || memcmp((const void *)(uintptr_t)SND_DRAG_CMP, drag_cmp, sizeof drag_cmp)) {
            fastfive_log("[sound] the engine sound's code is not as expected; NO_FAKE_SHIFT skipped\n");
            want = 0;
        } else {
            static const unsigned char nops[sizeof jolt_store] = {NOP_OPCODE, NOP_OPCODE, NOP_OPCODE, NOP_OPCODE, NOP_OPCODE, NOP_OPCODE};
            memset(g_cars, 0, sizeof g_cars);
            g_flat = 0;
            set_call(SND_CALL_RPM, top_gear_rpm);
            set_call(SND_CALL_TYPE, top_gear_race_type);
            patch(SND_JOLT_STORE, nops, sizeof nops);
        }
    } else if (!want && g_shift_on) {
        set_call(SND_CALL_RPM, (const void *)(uintptr_t)CAR_RPM_GET);
        set_call(SND_CALL_TYPE, (const void *)(uintptr_t)RACE_TYPE_GET);
        patch(SND_JOLT_STORE, jolt_store, sizeof jolt_store);
        g_flat = 0;
    }
    g_shift_on = want;
    fastfive_log("[sound] NO_FAKE_SHIFT=%d\n", g_shift_on);
}

static int key_is(const char *key, const char *name)
{
    return !key || !_stricmp(key, name);
}

void fastfive_game_setting_changed(const char *key)
{
    if (key_is(key, "HIGH_FPS_PHYSICS"))
        fastfive_high_fps_physics_reload();
    if (key_is(key, "NO_FAKE_SHIFT"))
        fake_shift_apply();
    if (key_is(key, "SPEEDOMETER"))
        fastfive_speedometer_reload();
    if (key_is(key, "MODERN_PAD_CONTROLS"))
        fastfive_padnav_reload();
}

void fastfive_game_start(int argc, char **argv, const char *exe_dir)
{
    fastfive_update_start(argc, argv, exe_dir);
}

void fastfive_game_before_run(void)
{
    fastfive_update_before_run();
}

void fastfive_apply_gamepatch(void)
{
    fastfive_vbostatic_install();
    fastfive_pvrtc_install();
    fake_shift_apply();
    fastfive_mp_install();
    fastfive_speedometer_install();
    fastfive_padnav_install();
    fastfive_gamepatch_install();
}

#define GS_MGR_SLOT 0x9c89a8u
#define GS_TOP      0x2d15c0u
#define LOAD_ICON_FRAME 0xa1e168u
#define MENU_LOAD_BUSY  0xd
#define RACE_LOAD_BUSY  0x20
static int g_load_nopace;
static const char *g_state_name;

__attribute__((force_align_arg_pointer))
static void poll_load(void)
{
    static const unsigned char top_pro[] = {0x55, 0x89, 0xe5, 0x83, 0xec, 0x28, 0x8b, 0x45, 0x08, 0x89, 0x04, 0x24};
    static int on = -1;
    if (on < 0) {
        const char *e = fastfive_getenv("FASTFIVE_FAST_LOAD");
        on = !(e && (!*e || *e == '0'));
        if (on && memcmp((const void *)(uintptr_t)GS_TOP, top_pro, sizeof top_pro)) {
            fastfive_log("[pace] the game's state code is not as expected; FAST_LOAD skipped\n");
            on = 0;
        }
        fastfive_log("[pace] FAST_LOAD=%d\n", on);
    }
    void *mgr = *(void **)(uintptr_t)GS_MGR_SLOT;
    if (!mgr)
        return;
    char *state = ((char *(*)(void *))(uintptr_t)GS_TOP)(mgr);
    const char *name = state ? (*(const char *(**)(void *))*(void **)state)(state) : "";
    g_state_name = name;
    fastfive_videomenu_between_frames(state, name);
    fastfive_mp_between_frames(state, name);
    fastfive_padnav_between_frames(state, name);
    int load = (!strcmp(name, "GS_MenuMain_Load") && state[MENU_LOAD_BUSY]) || (!strcmp(name, "GS_Race_Load") && state[RACE_LOAD_BUSY]);
    g_load_nopace = on && load;
    fastfive_update_between_frames(name, load);
    if (FASTFIVE_DEV) {
        static const char *last = "";
        static int last_load;
        if (strcmp(name, last) || load != last_load) {
            fastfive_log("[state] %s load=%d frame %u icon %d t=%lu\n", name, load, fastfive_gl_frame_no(),
                   *(int *)(uintptr_t)LOAD_ICON_FRAME, GetTickCount());
            last = name;
            last_load = load;
        }
    }
}

__attribute__((force_align_arg_pointer))
void fastfive_game_between_frames(void)
{
    fastfive_high_fps_physics_tick();
    poll_load();
}

int fastfive_game_pace_free(int early)
{
    static int icon;
    if (!g_load_nopace)
        return 0;
    volatile int *c = (volatile int *)(uintptr_t)LOAD_ICON_FRAME;
    if (early && *c > icon)
        --*c;
    icon = *c;
    return 1;
}

const char *fastfive_game_state_name(void) { return g_state_name; }

void fastfive_game_after_present(void)
{
    fastfive_vbostatic_frame();
}
