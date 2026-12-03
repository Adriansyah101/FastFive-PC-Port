#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"

#include "fastfive.h"
#include "log.h"
#include "shims.h"

#define WAIT_MOV   0x1fe152u
#define FRAME_DT   0x9c89e0u
#define C_HALF     0x88aea8u
#define C_48       0x88da94u
#define C_16       0x88af74u
#define C_32       0x88af78u
#define C_08       0x88c0a0u
#define C_02       0x88c580u
#define C_09       0x88d350u
#define C_01       0x88af40u
#define C_03       0x88aec0u
#define C_07       0x88af4cu
#define C_MID32    0x88af7cu
#define C_STEP     0x88bb40u
#define C_MIN_DT   0x88d3bcu
#define C_MIN_GAP  0x88d3c8u
#define C_10       0x88af2cu
#define C_40       0x88bc88u
#define C_M10      0x88d398u
#define C_WALL_L   0x88c918u
#define C_WALL_R   0x88d310u
#define C_1E4      0x88c980u
#define C_8E5      0x88d3fcu
#define C_3        0x88af3cu
#define C_025      0x88aeacu
#define C_TC_STEP  0x88af30u
#define C_SND1     0x88c584u
#define C_SND2     0x88f268u
#define C_SND3     0x88d48cu

#define SND_K      0x488c6au
#define MP_SND_K   0x488e94u
#define MP_SND_DROP 0x488efeu
#define SND_ADD    0x488d8fu

#define WHEELS       0x3e998au
#define WHEEL_FRONT  0x3ea0b3u
#define WHEEL_REAR   0x3ea125u
#define SPEED_LOSS   0x3f38d3u
#define ROLL_CMP     0x3f59c6u
#define CAM_PITCH    0x422204u
#define CAM_ROLL     0x422226u
#define CAM_SLERP    0x289d56u
#define C_6          0x88ca70u
#define FOV_CMP      0x41be48u
#define C_M02        0x88d334u
#define TRAVEL_CMP   0x41c548u
#define C_001        0x88d058u

#define SUSPENSION     0x3ed880u
#define WORLD          0x277c96u
#define GEAR           0x3e8468u
#define REPLAY         0x2ff07au
#define SLOW_CLOCK     0x2d8238u
#define SLOW_SCALE     0x2d4c2eu
#define SLOW_SCALE_VAR 0x9899e4u
#define SLOW_CLOCK_VAR 0x9899f0u
#define MIN_DT         0.03f
#define MIN_GAP        0.024f
#define PI_2           1.57079637f
#define GRAVITY        9.80665f

static float s_rpm_keep = 0.9f, s_rpm_new = 0.1f;
static float s_dir_keep = 0.5f, s_dir_new = 0.5f;
static float s_a48 = 48.f, s_a16 = 16.f, s_b32k = 32.f, s_b32n = 32.f;
static float s_sway_keep = 0.8f, s_sway_new = 0.2f;
static float s_jerk_keep = 0.9f, s_jerk_new = 0.1f, s_lean_new = 0.1f;
static float s_wheel_keep = 32.f, s_wheel_mid = 32.f * PI_2;
static float s_tilt_keep = 0.3f, s_tilt_new = 0.7f;
static float s_step = 0.025f;
static float s_min_dt = MIN_DT, s_min_gap = MIN_GAP;
static float s_10 = 10.f, s_m10 = -10.f, s_40 = 40.f, s_wall_steer = 0.005f, s_wall_1e4 = 1e-4f, s_wall_8e5 = 8e-5f;
static float s_spring = 3.f, s_kick = 0.1f, s_roll = 0.25f;
static float s_wheel_front, s_wheel_rear;
static float s_frame = 1.f;
static float s_fov_step = 0.2f, s_fov_step_neg = -0.2f, s_slip_k = 6.f, s_lag10 = 10.f, s_travel = 0.01f;
static float s_tc_step = 2.5f;
static float s_snd1 = 0.001f, s_snd2 = 0.002f, s_snd3 = 0.003f;

static const struct { uint32_t at; float share; } cam_shares[] = {
    {0x41ca0b, 0.2f}, {0x41d46f, 0.2f}, {0x41d709, 0.2f}, {0x41d925, 0.17f},
    {0x41c8c0, 0.13f}, {0x41e9ee, 0.3f}, {0x41f0a8, 0.3f},
};
#define NCAM (sizeof cam_shares / sizeof *cam_shares)

static const struct { uint32_t at, was; float *now; } sites[] = {
    {0x3e879a, C_09, &s_rpm_keep}, {0x3e87ae, C_01, &s_rpm_new},
    {0x41a52a, C_HALF, &s_dir_keep}, {0x41a544, C_HALF, &s_dir_new},
    {0x41a564, C_HALF, &s_dir_keep}, {0x41a57e, C_HALF, &s_dir_new},
    {0x41a59e, C_HALF, &s_dir_keep}, {0x41a5b8, C_HALF, &s_dir_new},
    {0x4151c7, C_HALF, &s_dir_keep}, {0x4151dd, C_HALF, &s_dir_new},
    {0x41bfa3, C_48, &s_a48}, {0x41bfbd, C_16, &s_a16},
    {0x41c086, C_32, &s_b32k}, {0x41c09a, C_32, &s_b32n},
    {0x42869a, C_08, &s_sway_keep}, {0x4286c3, C_02, &s_sway_new},
    {0x4286e3, C_08, &s_sway_keep}, {0x42870c, C_02, &s_sway_new},
    {0x42875e, C_09, &s_jerk_keep}, {0x428772, C_01, &s_jerk_new},
    {0x428798, C_09, &s_jerk_keep}, {0x4287ac, C_01, &s_lean_new},
    {0x212675, C_32, &s_wheel_keep}, {0x212681, C_MID32, &s_wheel_mid},
    {0x2144a6, C_07, &s_tilt_new}, {0x2144bd, C_03, &s_tilt_keep},
    {0x2144da, C_07, &s_tilt_new}, {0x2144f1, C_03, &s_tilt_keep},
    {0x21450e, C_07, &s_tilt_new}, {0x214525, C_03, &s_tilt_keep},
    {0x2862b3, C_STEP, &s_step}, {0x286323, C_STEP, &s_step}, {0x41cbf2, C_STEP, &s_step},
    {0x3edcdb, C_MIN_DT, &s_min_dt}, {0x3edcff, C_MIN_DT, &s_min_dt},
    {0x3edeae, C_MIN_DT, &s_min_dt}, {0x3eded2, C_MIN_DT, &s_min_dt},
    {0x3edf50, C_MIN_DT, &s_min_dt}, {0x3edf74, C_MIN_DT, &s_min_dt},
    {0x3ee211, C_MIN_DT, &s_min_dt}, {0x3ee244, C_MIN_GAP, &s_min_gap},
    {0x3ee41f, C_MIN_DT, &s_min_dt}, {0x3ee443, C_MIN_DT, &s_min_dt},
    {0x3ee6a8, C_MIN_DT, &s_min_dt}, {0x3ee6cc, C_MIN_DT, &s_min_dt},
    {0x3f1efd, C_10, &s_10}, {0x3f2068, C_40, &s_40}, {0x3f4cd5, C_10, &s_10}, {0x3f4e5b, C_10, &s_10},
    {0x3f1f95, C_10, &s_10}, {0x3f1fbc, C_10, &s_10}, {0x3f1fe3, C_M10, &s_m10}, {0x3f200a, C_M10, &s_m10},
    {0x3f2102, C_10, &s_10}, {0x3f2129, C_10, &s_10}, {0x3f2150, C_M10, &s_m10}, {0x3f2177, C_M10, &s_m10},
    {0x3f21cb, C_10, &s_10}, {0x3f21f2, C_10, &s_10}, {0x3f2219, C_M10, &s_m10}, {0x3f2240, C_M10, &s_m10},
    {0x3f2373, C_10, &s_10}, {0x3f239a, C_10, &s_10}, {0x3f23c1, C_M10, &s_m10}, {0x3f23e8, C_M10, &s_m10},
    {0x3f4d5d, C_10, &s_10}, {0x3f4d84, C_10, &s_10}, {0x3f4dab, C_M10, &s_m10}, {0x3f4dd2, C_M10, &s_m10},
    {0x3f4ee4, C_M10, &s_m10}, {0x3f4f0b, C_M10, &s_m10}, {0x3f4f32, C_10, &s_10}, {0x3f4f59, C_10, &s_10},
    {0x3f4f9b, C_M10, &s_m10}, {0x3f4fc2, C_10, &s_10}, {0x3f4fe9, C_M10, &s_m10}, {0x3f5010, C_10, &s_10},
    {0x3f5050, C_10, &s_10}, {0x3f5077, C_M10, &s_m10}, {0x3f509e, C_10, &s_10}, {0x3f50c5, C_M10, &s_m10},
    {0x3f2273, C_WALL_L, &s_wall_steer}, {0x3f22e7, C_WALL_R, &s_wall_steer},
    {0x3f241b, C_WALL_R, &s_wall_steer}, {0x3f2492, C_WALL_L, &s_wall_steer},
    {0x3f2f27, C_1E4, &s_wall_1e4}, {0x3f303e, C_1E4, &s_wall_1e4},
    {0x3f33c5, C_8E5, &s_wall_8e5}, {0x3f3671, C_8E5, &s_wall_8e5},
    {0x3f5af3, C_3, &s_spring}, {0x3f5b54, C_3, &s_spring}, {0x3f5bb5, C_3, &s_spring}, {0x3f5c16, C_3, &s_spring},
    {0x3f575b, C_01, &s_kick}, {0x3f582f, C_01, &s_kick},
    {0x3f59b0, C_025, &s_roll}, {0x3f5a08, C_025, &s_roll},
    {0x41be5d, C_02, &s_fov_step}, {0x41bebf, C_02, &s_fov_step}, {0x41c6d7, C_6, &s_slip_k},
    {0x41de84, C_10, &s_lag10}, {0x41deb8, C_10, &s_lag10}, {0x41f8ba, C_10, &s_lag10},
    {0x2118cc, C_TC_STEP, &s_tc_step}, {0x2118e8, C_TC_STEP, &s_tc_step},
    {0x21191c, C_TC_STEP, &s_tc_step}, {0x21193c, C_TC_STEP, &s_tc_step},
    {0x488c8f, C_SND1, &s_snd1}, {0x488cbf, C_SND2, &s_snd2}, {0x488cef, C_SND3, &s_snd3}, {0x488d28, C_SND2, &s_snd2},
};
#define NSITES (sizeof sites / sizeof *sites)

static int slowed_ms(double *carry, float s, int ms)
{
    double due = *carry + floor((double)s * 33.0) * ms / 33.0;
    int whole = (int)due;
    *carry = due - whole;
    return whole;
}

static float scale_for(double *carry, int ms)
{
    float s = **(float **)(uintptr_t)SLOW_SCALE_VAR;
    if (s >= 1.0f || ms <= 0) {
        *carry = 0;
        return s;
    }
    return ((float)slowed_ms(carry, s, ms) + 0.5f) / (float)ms;
}

static float scale_game(void) { static double carry; return scale_for(&carry, *(volatile int *)(uintptr_t)FRAME_DT); }
static float scale_race(void) { static double carry; return scale_for(&carry, *(volatile int *)(uintptr_t)FRAME_DT); }
static float scale_race2(void) { static double carry; return scale_for(&carry, *(volatile int *)(uintptr_t)FRAME_DT); }

static float s_replay_scale = 1.0f;

__attribute__((force_align_arg_pointer))
static void replay(void *self, int ms)
{
    static double carry;
    s_replay_scale = scale_for(&carry, ms);
    ((void (*)(void *, int))(uintptr_t)REPLAY)(self, ms);
}

static float replay_scale(void) { return s_replay_scale; }

__attribute__((force_align_arg_pointer))
static void slow_clock(void *self, int ms)
{
    static double carry;
    int *clock = *(int **)(uintptr_t)SLOW_CLOCK_VAR;
    int before = *clock;
    ((void (*)(void *, int))(uintptr_t)SLOW_CLOCK)(self, ms);
    float s = **(float **)(uintptr_t)SLOW_SCALE_VAR;
    if (s >= 1.0f || ms <= 0) {
        carry = 0;
        return;
    }
    *clock = before + slowed_ms(&carry, s, ms);
}

#define GEAR_N 16
static struct { int *car; int left; } gear_tab[GEAR_N];
__attribute__((force_align_arg_pointer))
static void gear(int *car, int flag)
{
    int full = car[0x163], t = car[0x1e0], slot = -1, free_at = -1;
    for (int i = 0; i < GEAR_N && slot < 0; i++) {
        if (gear_tab[i].car == car)
            slot = i;
        else if (free_at < 0 && !gear_tab[i].car)
            free_at = i;
    }
    if (slot < 0)
        slot = free_at >= 0 ? free_at : (int)(((uintptr_t)car >> 4) % GEAR_N);
    int ours = gear_tab[slot].car == car && gear_tab[slot].left == t;
    if (s_frame < 1.0f && full > 0 && (t == full || t == -full) && !ours) {
        int whole = (full + 32) / 33 * 33;
        car[0x1e0] = t > 0 ? whole : -whole;
    }
    ((void (*)(int *, int))(uintptr_t)GEAR)(car, flag);
    gear_tab[slot].car = car;
    gear_tab[slot].left = car[0x1e0];
}

static float wheel_step(float h, float gain)
{
    if (s_frame >= 1.0f)
        return h;
    float then = h / s_frame;
    float den = 1.0f - gain * (then - h);
    float step = den > 0 ? h / den : then;
    return step < then ? step : then;
}

__attribute__((force_align_arg_pointer))
static void wheels(float *car)
{
    s_wheel_front = wheel_step(car[0xef], 2.0f * car[0x190] * GRAVITY);
    s_wheel_rear = wheel_step(car[0xef], 2.0f * car[0x191] * GRAVITY);
    ((void (*)(float *))(uintptr_t)WHEELS)(car);
}

__attribute__((force_align_arg_pointer))
static float cam_pitch(void *car) { return ((float (*)(void *))(uintptr_t)CAM_PITCH)(car) / s_frame; }
__attribute__((force_align_arg_pointer))
static float cam_roll(void *car) { return ((float (*)(void *))(uintptr_t)CAM_ROLL)(car) / s_frame; }

typedef struct { float q[4]; } quat4;
__attribute__((force_align_arg_pointer))
static void *cam_slerp(void *out, quat4 from, quat4 to, float t)
{
    if (s_frame < 1.0f && t > 0.0f && t < 1.0f)
        t = 1.0f - powf(1.0f - t, s_frame);
    return ((void *(*)(void *, quat4, quat4, float))(uintptr_t)CAM_SLERP)(out, from, to, t);
}

#define EMIT_A 0x4b967eu
#define EMIT_B 0x4b8b48u
#define EMIT_N 1024
typedef unsigned (*emit_fn)(void *, float, void *, void *);
static struct { void *e; unsigned frame; float dt, share; } emit_tab[EMIT_N];

static unsigned emit(emit_fn fn, void *e, float dt, void *pool, void *x)
{
    unsigned now = fastfive_gl_frame_no(), h = (unsigned)(((uintptr_t)e >> 3) * 2654435761u) % EMIT_N;
    if (s_frame >= 1.0f || dt >= 0.03f)
        return fn(e, dt, pool, x);
    int at = -1, free_at = -1;
    for (int i = 0; i < 16 && at < 0; i++) {
        int k = (int)((h + i) % EMIT_N);
        if (emit_tab[k].e == e)
            at = k;
        else if (free_at < 0 && (!emit_tab[k].e || now - emit_tab[k].frame > 120))
            free_at = k;
    }
    if (at < 0 && free_at >= 0) {
        at = free_at;
        emit_tab[at].e = e;
        emit_tab[at].dt = emit_tab[at].share = 0;
    }
    if (at < 0)
        return fn(e, dt, pool, x);
    emit_tab[at].frame = now;
    emit_tab[at].dt += dt;
    emit_tab[at].share += s_frame;
    if (emit_tab[at].share < 0.9f && emit_tab[at].dt < 0.03f)
        return 0;
    dt = emit_tab[at].dt;
    emit_tab[at].dt = emit_tab[at].share = 0;
    return fn(e, dt, pool, x);
}

__attribute__((force_align_arg_pointer))
static unsigned emit_a(void *e, float dt, void *pool, void *x) { return emit((emit_fn)(uintptr_t)EMIT_A, e, dt, pool, x); }
__attribute__((force_align_arg_pointer))
static unsigned emit_b(void *e, float dt, void *pool, void *x) { return emit((emit_fn)(uintptr_t)EMIT_B, e, dt, pool, x); }

#define SKIDS 0x26c17eu
__attribute__((force_align_arg_pointer))
static void skids(void *mgr)
{
    static unsigned frame;
    static float share;
    static int run;
    unsigned now = fastfive_gl_frame_no();
    if (now != frame) {
        frame = now;
        share += s_frame;
        run = s_frame >= 1.0f || share >= 0.9f;
        if (run)
            share = 0;
    }
    if (run)
        ((void (*)(void *))(uintptr_t)SKIDS)(mgr);
}

#define RPM_HOLD 0x3e7c30u
__attribute__((force_align_arg_pointer))
static void rpm_hold(char *car, int ms)
{
    ((void (*)(char *, int))(uintptr_t)RPM_HOLD)(car, ms);
    *(int *)(car + 0x7b0) = (int)(2250.0f / s_rpm_keep) + 1;
}

#define CUT_SPIN 0x2852beu
__attribute__((force_align_arg_pointer))
static void cut_spin(char *car, float front, float rear)
{
    if (isfinite(front) && isfinite(rear))
        ((void (*)(char *, float, float))(uintptr_t)CUT_SPIN)(car, front, rear);
}

#define DRIFT 0x43d2aeu
#define DRIFT_N 16
static struct { char *car; unsigned frame; float carry; } drift_tab[DRIFT_N];

__attribute__((force_align_arg_pointer))
static void drift(char *car, int ms, char reset)
{
    unsigned *points = (unsigned *)(car + 0x1808), was = *points;
    float secs = *(float *)(car + 0x1810);
    ((void (*)(char *, int, char))(uintptr_t)DRIFT)(car, ms, reset);
    if (reset || !(*(float *)(car + 0x1810) > secs))
        return;
    unsigned now = fastfive_gl_frame_no();
    int at = -1, free_at = -1;
    for (int i = 0; i < DRIFT_N && at < 0; i++) {
        if (drift_tab[i].car == car)
            at = i;
        else if (free_at < 0 && (!drift_tab[i].car || now - drift_tab[i].frame > 120))
            free_at = i;
    }
    if (at < 0) {
        if (free_at < 0)
            return;
        at = free_at;
        drift_tab[at].car = car;
        drift_tab[at].frame = 0;
    }
    if (drift_tab[at].frame + 1 != now)
        drift_tab[at].carry = 0;
    drift_tab[at].frame = now;
    if (ms >= 30 || ms <= 0) {
        drift_tab[at].carry = 0;
        return;
    }
    float per33 = (float)(33 * 100) / 1000.0f * (float)*(unsigned *)(car + 0x180c);
    drift_tab[at].carry += (float)(unsigned)per33 * (float)ms / 33.0f;
    unsigned gain = (unsigned)drift_tab[at].carry;
    drift_tab[at].carry -= (float)gain;
    *points = was + gain;
}

static int world(void *game, int ms);
static const struct { uint32_t at, was; const void *now; } calls[] = {
    {0x447e08, DRIFT, drift},
    {0x284950, CUT_SPIN, cut_spin},
    {0x28a525, RPM_HOLD, rpm_hold},
    {0x28b329, RPM_HOLD, rpm_hold},
    {0x28c82a, RPM_HOLD, rpm_hold},
    {0x241d6a, SKIDS, skids},
    {0x4bae0a, EMIT_A, emit_a},
    {0x4baaca, EMIT_B, emit_b},
    {0x41d4f4, CAM_PITCH, cam_pitch},
    {0x41d505, CAM_ROLL, cam_roll},
    {0x41cd75, CAM_SLERP, cam_slerp},
    {0x3f8443, WHEELS, wheels},
    {0x3fa048, WHEELS, wheels},
    {0x3fbab6, WHEELS, wheels},
    {0x3f842d, GEAR, gear},
    {0x3fa032, GEAR, gear},
    {0x3fbaa0, GEAR, gear},
    {0x1fe361, WORLD, world},
    {0x1fe3ac, WORLD, world},
    {0x2fa00f, REPLAY, replay},
    {0x2ff08b, SLOW_SCALE, replay_scale},
    {0x277d16, SLOW_CLOCK, slow_clock},
    {0x277d47, SLOW_SCALE, scale_game},
    {0x2b603b, SLOW_SCALE, scale_race},
    {0x2bb533, SLOW_SCALE, scale_race2},
};
#define NCALLS (sizeof calls / sizeof *calls)

__attribute__((force_align_arg_pointer))
static unsigned char suspension(float *car, int a, int b)
{
    float front = car[0x298], rear = car[0x299];
    unsigned char r = ((unsigned char (*)(float *, int, int))(uintptr_t)SUSPENSION)(car, a, b);
    float k = (car[0xef] > s_min_dt ? car[0xef] : s_min_dt) / 0.033f;
    if (!(a & 0xff) && k < 1.0f) {
        const unsigned char *down = (const unsigned char *)car;
        if (down[0x970] && down[0x9bc])
            car[0x298] = front + (car[0x298] - front) * k;
        if (down[0xa08] && down[0xa54])
            car[0x299] = rear + (car[0x299] - rear) * k;
    }
    return r;
}

static const uint32_t susp_slots[] = {0x994218, 0x9943e8, 0x994544, 0x99575c};
#define NSLOTS (sizeof susp_slots / sizeof *susp_slots)

static int g_on;
static int g_reeval = 1;
static int g_last_dt;
static unsigned char g_snd_add = 1;

#define WAIT_MS_ORIG   33u
#define SND_K_ORIG     0.005f
#define MP_SND_DROP_ORIG 0.009f
#define SPEED_LOSS_ORIG 0.4f
#define SND_ADD_ORIG   1u

static int poke(uint32_t at, const void *src, size_t n)
{
    DWORD old;
    if (!VirtualProtect((void *)(uintptr_t)at, n, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    memcpy((void *)(uintptr_t)at, src, n);
    VirtualProtect((void *)(uintptr_t)at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)at, n);
    return 1;
}

static int code_as_expected(void)
{
    static const unsigned char wait[] = {0xc7, 0x45, 0xe8, 0x21, 0x00, 0x00, 0x00};
    static const unsigned char movss[] = {0xf3, 0x0f, 0x10};
    static const unsigned char wheel_dt[] = {0xf3, 0x0f, 0x10, 0x88, 0xbc, 0x03, 0x00, 0x00};
    static const unsigned char loss[] = {0xb8, 0xcd, 0xcc, 0xcc, 0x3e};
    static const unsigned char roll_cmp[] = {0x0f, 0x2e, 0x05};
    static const unsigned char snd_k[] = {0xb8, 0x0a, 0xd7, 0xa3, 0x3b, 0x89, 0x45, 0x9c};
    static const unsigned char snd_add[] = {0x8d, 0x50, 0x01, 0x8b, 0x45, 0x08};
    static const unsigned char mp_k[] = {0xb8, 0x0a, 0xd7, 0xa3, 0x3b, 0x89, 0x45, 0x94};
    static const unsigned char mp_drop[] = {0xb8, 0xbc, 0x74, 0x13, 0x3c, 0x89, 0x45, 0x90};
    if (memcmp((const void *)(uintptr_t)SND_K, snd_k, sizeof snd_k) || memcmp((const void *)(uintptr_t)SND_ADD, snd_add, sizeof snd_add))
        return 0;
    if (memcmp((const void *)(uintptr_t)MP_SND_K, mp_k, sizeof mp_k) || memcmp((const void *)(uintptr_t)MP_SND_DROP, mp_drop, sizeof mp_drop))
        return 0;
    if (memcmp((const void *)(uintptr_t)WHEEL_FRONT, wheel_dt, sizeof wheel_dt) || memcmp((const void *)(uintptr_t)WHEEL_REAR, wheel_dt, sizeof wheel_dt)
        || memcmp((const void *)(uintptr_t)SPEED_LOSS, loss, sizeof loss)
        || memcmp((const void *)(uintptr_t)ROLL_CMP, roll_cmp, sizeof roll_cmp) || *(const uint32_t *)(uintptr_t)(ROLL_CMP + 3) != C_025
        || memcmp((const void *)(uintptr_t)FOV_CMP, roll_cmp, sizeof roll_cmp) || *(const uint32_t *)(uintptr_t)(FOV_CMP + 3) != C_M02
        || memcmp((const void *)(uintptr_t)TRAVEL_CMP, roll_cmp, sizeof roll_cmp) || *(const uint32_t *)(uintptr_t)(TRAVEL_CMP + 3) != C_001)
        return 0;
    if (memcmp((const void *)(uintptr_t)WAIT_MOV, wait, sizeof wait))
        return 0;
    for (size_t i = 0; i < NCAM; i++) {
        const unsigned char *c = (const unsigned char *)(uintptr_t)cam_shares[i].at;
        if (c[0] != 0xb8 || *(const float *)(c + 1) != cam_shares[i].share)
            return 0;
    }
    for (size_t i = 0; i < NSITES; i++) {
        const unsigned char *c = (const unsigned char *)(uintptr_t)sites[i].at;
        if (memcmp(c, movss, sizeof movss) || (c[3] & 0xc7) != 0x05 || *(const uint32_t *)(c + 4) != sites[i].was)
            return 0;
    }
    for (size_t i = 0; i < NCALLS; i++) {
        const unsigned char *c = (const unsigned char *)(uintptr_t)calls[i].at;
        if (*c != 0xe8 || calls[i].at + 5 + *(const uint32_t *)(c + 1) != calls[i].was)
            return 0;
    }
    for (size_t i = 0; i < NSLOTS; i++)
        if (*(const uint32_t *)(uintptr_t)susp_slots[i] != SUSPENSION)
            return 0;
    return 1;
}

static void retune(int dt);

static const unsigned char wheel_dt_orig[] = {0xf3, 0x0f, 0x10, 0x88, 0xbc, 0x03, 0x00, 0x00};

static void fps_install(void)
{
    uint32_t one = 1;
    for (size_t i = 0; i < NSITES; i++) {
        uint32_t to = (uint32_t)(uintptr_t)sites[i].now;
        poke(sites[i].at + 4, &to, 4);
    }
    for (size_t i = 0; i < NCALLS; i++) {
        uint32_t rel = (uint32_t)(uintptr_t)calls[i].now - (calls[i].at + 5);
        poke(calls[i].at + 1, &rel, 4);
    }
    for (size_t i = 0; i < NSLOTS; i++) {
        uint32_t to = (uint32_t)(uintptr_t)suspension;
        poke(susp_slots[i], &to, 4);
    }
    static const unsigned char abs_xmm1[] = {0xf3, 0x0f, 0x10, 0x0d};
    uint32_t to = (uint32_t)(uintptr_t)&s_wheel_front;
    poke(WHEEL_FRONT, abs_xmm1, sizeof abs_xmm1);
    poke(WHEEL_FRONT + 4, &to, 4);
    to = (uint32_t)(uintptr_t)&s_wheel_rear;
    poke(WHEEL_REAR, abs_xmm1, sizeof abs_xmm1);
    poke(WHEEL_REAR + 4, &to, 4);
    to = (uint32_t)(uintptr_t)&s_roll;
    poke(ROLL_CMP + 3, &to, 4);
    to = (uint32_t)(uintptr_t)&s_fov_step_neg;
    poke(FOV_CMP + 3, &to, 4);
    to = (uint32_t)(uintptr_t)&s_travel;
    poke(TRAVEL_CMP + 3, &to, 4);
    poke(WAIT_MOV + 3, &one, 4);
    g_last_dt = 0;
    g_snd_add = SND_ADD_ORIG;
}

static void fps_remove(void)
{
    for (size_t i = 0; i < NSITES; i++)
        poke(sites[i].at + 4, &sites[i].was, 4);
    for (size_t i = 0; i < NCALLS; i++) {
        uint32_t rel = calls[i].was - (calls[i].at + 5);
        poke(calls[i].at + 1, &rel, 4);
    }
    for (size_t i = 0; i < NSLOTS; i++) {
        uint32_t to = SUSPENSION;
        poke(susp_slots[i], &to, 4);
    }
    poke(WHEEL_FRONT, wheel_dt_orig, sizeof wheel_dt_orig);
    poke(WHEEL_REAR, wheel_dt_orig, sizeof wheel_dt_orig);
    uint32_t v = C_025;
    poke(ROLL_CMP + 3, &v, 4);
    v = C_M02;
    poke(FOV_CMP + 3, &v, 4);
    v = C_001;
    poke(TRAVEL_CMP + 3, &v, 4);
    v = WAIT_MS_ORIG;
    poke(WAIT_MOV + 3, &v, 4);
    float f = SND_K_ORIG;
    poke(SND_K + 1, &f, 4);
    poke(MP_SND_K + 1, &f, 4);
    f = MP_SND_DROP_ORIG;
    poke(MP_SND_DROP + 1, &f, 4);
    f = SPEED_LOSS_ORIG;
    poke(SPEED_LOSS + 1, &f, 4);
    for (size_t i = 0; i < NCAM; i++)
        poke(cam_shares[i].at + 1, &cam_shares[i].share, 4);
    unsigned char add = SND_ADD_ORIG;
    poke(SND_ADD + 2, &add, 1);
    g_snd_add = SND_ADD_ORIG;
}

void fastfive_high_fps_physics_reload(void)
{
    g_reeval = 1;
}

int fastfive_high_fps_physics_active(void)
{
    return g_on;
}

void fastfive_high_fps_physics_tick(void)
{
    if (g_reeval) {
        g_reeval = 0;
        const char *e = fastfive_getenv("FASTFIVE_HIGH_FPS_PHYSICS");
        int want = !(e && (!*e || *e == '0'));
        if (want && !g_on) {
            if (!code_as_expected()) {
                fastfive_log("[pace] the game's frame code is not as expected; HIGH_FPS_PHYSICS skipped\n");
                want = 0;
            } else
                fps_install();
        } else if (!want && g_on)
            fps_remove();
        g_on = want;
        fastfive_log("[pace] HIGH_FPS_PHYSICS=%d\n", g_on);
    }
    if (!g_on)
        return;
    static unsigned snd_frame;
    static float snd_carry;
    if (fastfive_gl_frame_no() != snd_frame) {
        snd_frame = fastfive_gl_frame_no();
        snd_carry += 0.5f + 0.5f * s_frame;
        unsigned char add = snd_carry >= 1.0f;
        snd_carry -= add;
        if (add != g_snd_add && poke(SND_ADD + 2, &add, 1))
            g_snd_add = add;
    }
    retune(*(volatile int *)(uintptr_t)FRAME_DT);
}

__attribute__((force_align_arg_pointer))
static int world(void *game, int ms)
{
    if (g_on)
        retune(ms);
    return ((int (*)(void *, int))(uintptr_t)WORLD)(game, ms);
}

static void retune(int dt)
{
    if (dt <= 0 || dt > 100 || dt == g_last_dt)
        return;
    g_last_dt = dt;
    double f = dt / 33.0;
    s_rpm_keep = s_jerk_keep = (float)pow(0.9, f);
    s_rpm_new = s_lean_new = 1.0f - s_rpm_keep;
    s_jerk_new = (float)((1.0 - pow(0.9, f)) / f);
    s_dir_keep = s_b32k = (float)pow(0.5, f);
    s_dir_new = 1.0f - s_dir_keep;
    s_b32n = 64.0f * s_dir_new;
    s_b32k *= 64.0f;
    s_a48 = (float)(64.0 * pow(0.75, f));
    s_a16 = 64.0f - s_a48;
    s_sway_keep = (float)pow(0.8, f);
    s_sway_new = 1.0f - s_sway_keep;
    s_wheel_keep = 64.0f * (float)pow(0.5, f);
    s_wheel_mid = (64.0f - s_wheel_keep) * PI_2;
    s_tilt_keep = (float)pow(0.3, f);
    s_tilt_new = 1.0f - s_tilt_keep;
    s_step = 0.025f * (float)f;
    s_min_dt = f < 1.0 ? MIN_DT * (float)f : MIN_DT;
    s_min_gap = f < 1.0 ? MIN_GAP * (float)f : MIN_GAP;
    s_frame = f < 1.0 ? (float)f : 1.0f;
    s_10 = 10.0f * s_frame;
    s_40 = 40.0f * s_frame;
    s_m10 = -s_10;
    s_wall_steer = 0.005f * s_frame;
    s_wall_1e4 = 1e-4f / s_frame;
    s_wall_8e5 = 8e-5f / s_frame;
    s_spring = 3.0f / s_frame;
    s_kick = 0.1f * s_frame;
    s_roll = 0.25f * s_frame;
    s_tc_step = 2.5f * s_frame;
    s_snd1 = 0.001f * s_frame;
    s_snd2 = 0.002f * s_frame;
    s_snd3 = 0.003f * s_frame;
    float snd_k = 0.005f * s_frame;
    poke(SND_K + 1, &snd_k, 4);
    poke(MP_SND_K + 1, &snd_k, 4);
    float mp_drop = MP_SND_DROP_ORIG * s_frame;
    poke(MP_SND_DROP + 1, &mp_drop, 4);
    float loss = 1.0f - (float)pow(0.6, s_frame);
    poke(SPEED_LOSS + 1, &loss, 4);
    s_fov_step = 0.2f * s_frame;
    s_fov_step_neg = -s_fov_step;
    s_slip_k = 6.0f / s_frame;
    s_travel = 0.01f * s_frame * s_frame;
    s_lag10 = 1.0f / (1.0f - (float)pow(0.9, s_frame));
    for (size_t i = 0; i < NCAM; i++) {
        float share = 1.0f - (float)pow(1.0 - cam_shares[i].share, s_frame);
        poke(cam_shares[i].at + 1, &share, 4);
    }
}
