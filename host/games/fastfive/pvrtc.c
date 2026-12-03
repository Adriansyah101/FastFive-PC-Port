#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#include <emmintrin.h>

#include "fastfive.h"
#include "log.h"
#include "shims.h"

#define PV_ENTRY 0x007c9a60u
static const unsigned char pv_pro[12] = {0x55, 0x89, 0xe5, 0x57, 0x56, 0x53, 0x81, 0xec, 0x1c, 0x06, 0x00, 0x00};

#define PV_MT_PIXELS (256 * 256)
#define PV_MAX_WORKERS 7
#define PV_CHUNK_ROWS 32

typedef void (*decode_fn)(const void *data, int is2bit, int w, int h, void *out);

static const uint8_t pv_mod[4] = {0, 3, 5, 8};
static const uint8_t pv_mod_punch[4] = {0, 4, 4, 8};

typedef struct {
    const uint32_t *blk[4];
    int col[4][8];
    uint8_t val[8 * 16];
    uint8_t mode[8 * 16];
} pv_state;

static uint32_t pv_twiddle(uint32_t y, uint32_t x, uint32_t nx, uint32_t ny)
{
    uint32_t high = ny < nx ? x : y, side = ny < nx ? ny : nx, r = 0;
    int n = 0;
    if (side >= 2)
        for (uint32_t bit = 1, shift = 1;; shift <<= 2) {
            if (y & bit)
                r |= shift;
            if (x & bit)
                r |= shift * 2;
            bit *= 2;
            n++;
            if (side <= bit)
                break;
        }
    return ((high >> (n & 31)) << ((n * 2) & 31)) | r;
}

typedef struct {
    int col[8];
    int mode;
    uint8_t val[4 * 8];
} pv_blk;

static void pv_blk_unpack(pv_blk *q, const uint32_t *blk, int is2bit)
{
    uint32_t d = blk[1], bits = blk[0], w = d & 0xfffe, hi = d >> 16, mode = d & 1;
    int *c = q->col;
    if (!(d & 0x8000)) {
        c[0] = w >> 7 & 0x1e;
        c[1] = w >> 3 & 0x1e;
        c[0] = c[0] >> 4 | c[0];
        c[1] = c[1] >> 4 | c[1];
        c[2] = (d & 0xe) * 2;
        c[2] = c[2] >> 3 | c[2];
        c[3] = w >> 11 & 0xe;
    } else {
        c[0] = w >> 10 & 0x1f;
        c[1] = w >> 5 & 0x1f;
        c[2] = (d & 0x1e) >> 4 | (d & 0x1e);
        c[3] = 0xf;
    }
    if (hi & 0x8000) {
        c[4] = d >> 26 & 0x1f;
        c[5] = d >> 21 & 0x1f;
        c[6] = hi & 0x1f;
        c[7] = 0xf;
    } else {
        int r = d >> 23 & 0x1e, g = d >> 19 & 0x1e;
        c[4] = r >> 4 | r;
        c[5] = g >> 4 | g;
        c[6] = (hi & 0xf) * 2;
        c[2] = c[2] >> 4 | c[2];
        c[7] = d >> 27 & 0xe;
    }
    q->mode = (int)mode;
    uint8_t *val = q->val;
    if (!is2bit) {
        for (int i = 0; i < 16; i++, bits >>= 2)
            val[i] = bits & 3;
    } else if (!mode) {
        for (int i = 0; i < 32; i++, bits >>= 1)
            val[i] = bits & 1 ? 3 : 0;
    } else {
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 8; x++)
                if (!((x ^ y) & 1)) {
                    val[y * 8 + x] = bits & 3;
                    bits >>= 2;
                } else
                    val[y * 8 + x] = 0;
    }
}

static void pv_unpack(pv_state *s, int b, const uint32_t *blk, int is2bit, int bw)
{
    pv_blk q;
    pv_blk_unpack(&q, blk, is2bit);
    memcpy(s->col[b], q.col, sizeof q.col);
    const int at = (b >> 1) * 4 * 16 + (b & 1) * bw;
    for (int y = 0; y < 4; y++) {
        memcpy(s->val + at + y * 16, q.val + y * bw, (size_t)bw);
        memset(s->mode + at + y * 16, q.mode, (size_t)bw);
    }
}

static void pv_rows(const uint8_t *data, int is2bit, int w, int h, uint8_t *out, int y0, int y1)
{
    const int bw = is2bit ? 8 : 4, full = bw;
    const int rgb_shift = is2bit ? 2 : 1, a_shift = is2bit ? 1 : 0;
    const uint32_t nx = (uint32_t)(w / bw) < 2 ? 2 : (uint32_t)(w / bw);
    const uint32_t ny = h < 8 ? 2 : (uint32_t)(h >> 2);
    pv_state s;
    memset(s.blk, 0, sizeof s.blk);

    for (int y = y0; y < y1; y++) {
        const uint32_t by = (((uint32_t)y - 2) & ((uint32_t)h - 1)) >> 2, by1 = (by + 1) & (ny - 1);
        const int row = ((~y & 2) * 2 | (y & 3));
        const int v = row - 2;
        uint8_t *o = out + (size_t)y * (size_t)w * 4;
        uint32_t last_bx = (uint32_t)-1;
        for (int x = 0; x < w; x++, o += 4) {
            const uint32_t bx = (uint32_t)((int)(((uint32_t)w - 1) & (uint32_t)(x - bw / 2)) / bw);
            if (bx != last_bx) {
                const uint32_t bx1 = (bx + 1) & (nx - 1);
                const uint32_t *b[4] = {
                    (const uint32_t *)(data + pv_twiddle(by, bx, nx, ny) * 8u),
                    (const uint32_t *)(data + pv_twiddle(by, bx1, nx, ny) * 8u),
                    (const uint32_t *)(data + pv_twiddle(by1, bx, nx, ny) * 8u),
                    (const uint32_t *)(data + pv_twiddle(by1, bx1, nx, ny) * 8u),
                };
                last_bx = bx;
                if (memcmp(b, s.blk, sizeof b)) {
                    memcpy(s.blk, b, sizeof b);
                    for (int k = 0; k < 4; k++)
                        pv_unpack(&s, k, b[k], is2bit, bw);
                }
            }

            const int col = is2bit ? ((~x & 4) * 2 | (x & 7)) : ((~x & 2) * 2 | (x & 3));
            const int u = col - (is2bit ? 4 : 2);

            int c[8];
            for (int k = 0; k < 8; k++) {
                const int top = (s.col[1][k] - s.col[0][k]) * u + s.col[0][k] * full;
                const int bot = (s.col[3][k] - s.col[2][k]) * u + s.col[2][k] * full;
                c[k] = (bot - top) * v + top * 4;
            }
            for (int k = 0; k < 8; k++)
                if ((k & 3) == 3) {
                    c[k] >>= a_shift;
                    c[k] += c[k] >> 4;
                } else {
                    c[k] >>= rgb_shift;
                    c[k] += c[k] >> 5;
                }

            const int i = row * 16 + col;
            int m, punch = 0;
            const uint8_t *V = s.val;
            if (s.mode[i] && !is2bit) {
                m = pv_mod_punch[V[i]];
                punch = V[i] == 2;
            } else if (s.mode[i] && ((row ^ col) & 1)) {
                m = (pv_mod[V[i + 16]] + pv_mod[V[i - 16]] + 2 + pv_mod[V[i - 1]] + pv_mod[V[i + 1]]) >> 2;
            } else
                m = pv_mod[V[i]];

            o[0] = (uint8_t)(((c[4] - c[0]) * m + c[0] * 8) >> 3);
            o[1] = (uint8_t)(((c[5] - c[1]) * m + c[1] * 8) >> 3);
            o[2] = (uint8_t)(((c[6] - c[2]) * m + c[2] * 8) >> 3);
            o[3] = punch ? 0 : (uint8_t)(((c[7] - c[3]) * m + c[3] * 8) >> 3);
        }
    }
}

static inline __m128i pv_vec(const int *c)
{
    return _mm_packs_epi32(_mm_loadu_si128((const __m128i *)c), _mm_loadu_si128((const __m128i *)(c + 4)));
}

static inline __attribute__((always_inline)) void pv_group(const pv_blk *q0, const pv_blk *q1, const pv_blk *q2,
                                                          const pv_blk *q3, uint8_t *const rows[4], uint32_t x0,
                                                          uint32_t wmask, const int bw)
{
    const int half = bw / 2;
    const __m128i fac = _mm_setr_epi16(1, 1, 1, 2, 1, 1, 1, 2);
    const __m128i add = _mm_setr_epi16(2048, 2048, 2048, 4096, 2048, 2048, 2048, 4096);
    const __m128i C0 = pv_vec(q0->col), C1 = pv_vec(q1->col), C2 = pv_vec(q2->col), C3 = pv_vec(q3->col);
    const __m128i DT = _mm_sub_epi16(C1, C0), DB = _mm_sub_epi16(C3, C2);
    const int sh = bw == 8 ? 2 : 1;
    const int lg = bw == 8 ? 3 : 2;
    __m128i top = _mm_slli_epi16(C0, lg), bot = _mm_slli_epi16(C2, lg);
    __m128i base[8], dv[8];
    for (int u = 0; u < bw; u++) {
        base[u] = _mm_slli_epi16(top, 2);
        dv[u] = _mm_sub_epi16(bot, top);
        top = _mm_add_epi16(top, DT);
        bot = _mm_add_epi16(bot, DB);
    }
    uint8_t grid[8 * 16];
    if (bw == 8) {
        for (int r = 0; r < 4; r++) {
            memcpy(grid + r * 16, q0->val + r * 8, 8);
            memcpy(grid + r * 16 + 8, q1->val + r * 8, 8);
            memcpy(grid + (r + 4) * 16, q2->val + r * 8, 8);
            memcpy(grid + (r + 4) * 16 + 8, q3->val + r * 8, 8);
        }
    }
    const pv_blk *qs[4] = {q0, q1, q2, q3};
    for (int v = 0; v < 4; v++) {
        uint8_t *rp = rows[v];
        const int row = v + 2, lr = row & 3, bv = v >= 2 ? 2 : 0;
        for (int u = 0; u < bw; u++) {
            const int col = u + half;
            const pv_blk *q = qs[bv + (u >= half)];
            int m, punch = 0;
            if (bw == 4) {
                const int val = q->val[lr * 4 + (col & 3)];
                if (q->mode) {
                    m = pv_mod_punch[val];
                    punch = val == 2;
                } else
                    m = pv_mod[val];
            } else {
                const int i = row * 16 + col;
                if (q->mode && ((row ^ col) & 1))
                    m = (pv_mod[grid[i + 16]] + pv_mod[grid[i - 16]] + 2 + pv_mod[grid[i - 1]] + pv_mod[grid[i + 1]]) >> 2;
                else
                    m = pv_mod[grid[i]];
            }
            __m128i c = _mm_add_epi16(base[u], _mm_mullo_epi16(dv[u], _mm_set1_epi16((short)v)));
            c = _mm_srli_epi16(_mm_mullo_epi16(c, fac), sh);
            c = _mm_add_epi16(c, _mm_mulhi_epu16(c, add));
            const __m128i a = c, b = _mm_srli_si128(c, 8);
            __m128i r = _mm_add_epi16(_mm_slli_epi16(a, 3), _mm_mullo_epi16(_mm_sub_epi16(b, a), _mm_set1_epi16((short)m)));
            r = _mm_srai_epi16(r, 3);
            uint32_t px = (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(r, r));
            if (punch)
                px &= 0x00ffffffu;
            memcpy(rp + ((x0 + (uint32_t)u) & wmask) * 4, &px, 4);
        }
    }
}

static inline __attribute__((always_inline)) void pv_bands_k(const uint8_t *data, int w, int h, uint8_t *out, int b0,
                                                            int b1, const int bw)
{
    const int is2bit = bw == 8;
    const uint32_t nx = (uint32_t)w / (uint32_t)bw, ny = (uint32_t)h >> 2, wmask = (uint32_t)w - 1;
    const size_t stride = (size_t)w * 4;
    for (int by = b0; by < b1; by++) {
        const uint32_t by1 = ((uint32_t)by + 1) & (ny - 1);
        uint8_t *rows[4];
        for (int v = 0; v < 4; v++)
            rows[v] = out + (size_t)((by * 4 + 2 + v) & (h - 1)) * stride;
        pv_blk q[4];
        pv_blk_unpack(&q[0], (const uint32_t *)(data + pv_twiddle((uint32_t)by, 0, nx, ny) * 8u), is2bit);
        pv_blk_unpack(&q[2], (const uint32_t *)(data + pv_twiddle(by1, 0, nx, ny) * 8u), is2bit);
        int l = 0;
        for (uint32_t bx = 0; bx < nx; bx++) {
            const uint32_t bx1 = (bx + 1) & (nx - 1);
            const int r = l ^ 1;
            pv_blk_unpack(&q[r], (const uint32_t *)(data + pv_twiddle((uint32_t)by, bx1, nx, ny) * 8u), is2bit);
            pv_blk_unpack(&q[r + 2], (const uint32_t *)(data + pv_twiddle(by1, bx1, nx, ny) * 8u), is2bit);
            pv_group(&q[l], &q[r], &q[l + 2], &q[r + 2], rows, bx * (uint32_t)bw + (uint32_t)(bw / 2), wmask, bw);
            l = r;
        }
    }
}

static void pv_bands(const uint8_t *data, int is2bit, int w, int h, uint8_t *out, int b0, int b1)
{
    if (is2bit)
        pv_bands_k(data, w, h, out, b0, b1, 8);
    else
        pv_bands_k(data, w, h, out, b0, b1, 4);
}

static int pv_fast(int is2bit, int w, int h)
{
    return !(w & (w - 1)) && !(h & (h - 1)) && w >= (is2bit ? 16 : 8) && h >= 8;
}

static struct {
    const uint8_t *data;
    uint8_t *out;
    int is2bit, w, h, fast;
    LONG n;
    volatile LONG next, left;
} g_job;
static int g_nworkers = -1;
static volatile LONG g_busy;

#ifdef _WIN32
static HANDLE g_wake, g_done;
static int pv_sync_init(int n)
{
    g_wake = CreateSemaphoreW(NULL, 0, n, NULL);
    g_done = CreateEventW(NULL, FALSE, FALSE, NULL);
    return g_wake && g_done;
}
static void pv_wake(int n)       { ReleaseSemaphore(g_wake, n, NULL); }
static void pv_wait_wake(void)   { WaitForSingleObject(g_wake, INFINITE); }
static void pv_signal_done(void) { SetEvent(g_done); }
static void pv_wait_done(void)   { WaitForSingleObject(g_done, INFINITE); }
static int pv_cpus(void)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (int)si.dwNumberOfProcessors;
}
#else
#include <semaphore.h>
static sem_t g_wake, g_done;
static int pv_sync_init(int n)
{
    (void)n;
    return !sem_init(&g_wake, 0, 0) && !sem_init(&g_done, 0, 0);
}
static void pv_wake(int n)
{
    while (n-- > 0)
        sem_post(&g_wake);
}
static void pv_wait_wake(void)   { while (sem_wait(&g_wake) && errno == EINTR) {} }
static void pv_signal_done(void) { sem_post(&g_done); }
static void pv_wait_done(void)   { while (sem_wait(&g_done) && errno == EINTR) {} }
static int pv_cpus(void)         { return (int)sysconf(_SC_NPROCESSORS_ONLN); }
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0
#endif

static void pv_take(void)
{
    const LONG step = g_job.fast ? PV_CHUNK_ROWS / 4 : PV_CHUNK_ROWS;
    for (;;) {
        LONG y = InterlockedExchangeAdd(&g_job.next, step);
        if (y >= g_job.n)
            return;
        LONG e = y + step < g_job.n ? y + step : g_job.n;
        if (g_job.fast)
            pv_bands(g_job.data, g_job.is2bit, g_job.w, g_job.h, g_job.out, y, e);
        else
            pv_rows(g_job.data, g_job.is2bit, g_job.w, g_job.h, g_job.out, y, e);
    }
}

__attribute__((force_align_arg_pointer))
static DWORD WINAPI pv_worker(void *arg)
{
    (void)arg;
    for (;;) {
        pv_wait_wake();
        pv_take();
        if (!InterlockedDecrement(&g_job.left))
            pv_signal_done();
    }
    return 0;
}

static void pv_start_workers(void)
{
    int n = pv_cpus() - 1;
    g_nworkers = 0;
    if (n > PV_MAX_WORKERS)
        n = PV_MAX_WORKERS;
    if (n < 1)
        return;
    if (!pv_sync_init(n))
        return;
    for (int i = 0; i < n; i++) {
        HANDLE t = CreateThread(NULL, 64 * 1024, pv_worker, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
        if (!t)
            break;
        CloseHandle(t);
        g_nworkers++;
    }
}

static void pv_decode(const void *data, int is2bit, int w, int h, void *out)
{
    if (w < 1 || h < 1)
        return;
    const int fast = pv_fast(is2bit, w, h);
    if ((int64_t)w * h >= PV_MT_PIXELS && !InterlockedCompareExchange(&g_busy, 1, 0)) {
        if (g_nworkers < 0)
            pv_start_workers();
        if (g_nworkers > 0) {
            g_job.data = data;
            g_job.out = out;
            g_job.is2bit = is2bit;
            g_job.w = w;
            g_job.h = h;
            g_job.fast = fast;
            g_job.n = fast ? h >> 2 : h;
            g_job.next = 0;
            g_job.left = g_nworkers;
            pv_wake(g_nworkers);
            pv_take();
            pv_wait_done();
            InterlockedExchange(&g_busy, 0);
            return;
        }
        InterlockedExchange(&g_busy, 0);
    }
    if (fast)
        pv_bands(data, is2bit, w, h, out, 0, h >> 2);
    else
        pv_rows(data, is2bit, w, h, out, 0, h);
}

static int pv_jump(uint32_t at, const void *to)
{
    unsigned char j[5] = {0xe9};
    int32_t r = (int32_t)((uint32_t)(uintptr_t)to - (at + 5));
    DWORD old;
    memcpy(j + 1, &r, 4);
    if (!VirtualProtect((void *)(uintptr_t)at, 5, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    memcpy((void *)(uintptr_t)at, j, 5);
    VirtualProtect((void *)(uintptr_t)at, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)at, 5);
    return 1;
}

#if FASTFIVE_DEV
static decode_fn g_game_decode;
static unsigned g_nv, g_nbad;
static unsigned long long g_pixels;
static double g_game_ms, g_my_ms, g_all_ms;

static double pv_now_ms(void)
{
    LARGE_INTEGER f, n;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&n);
    return (double)n.QuadPart * 1000.0 / (double)f.QuadPart;
}

static void pv_report(void)
{
    if (g_nv % 64 && (g_nv & (g_nv - 1)))
        return;
    if (g_game_ms > 0.0)
        fastfive_log("[pvrtc] verify: %u textures, %.1f MPixel, %u differ; game's code %.0f ms, this code %.0f ms\n", g_nv,
               (double)g_pixels / 1e6, g_nbad, g_game_ms, g_my_ms);
    else
        fastfive_log("[pvrtc] %u textures, %.1f MPixel, %.0f ms\n", g_nv, (double)g_pixels / 1e6, g_all_ms);
}

static int pv_compare(const void *data, int is2bit, int w, int h, uint8_t *mine, uint8_t *game)
{
    double t0 = pv_now_ms();
    g_game_decode(data, is2bit, w, h, game);
    double t1 = pv_now_ms();
    pv_decode(data, is2bit, w, h, mine);
    g_game_ms += t1 - t0;
    g_my_ms += pv_now_ms() - t1;
    size_t n = (size_t)w * (size_t)h * 4;
    if (!memcmp(mine, game, n))
        return 1;
    size_t i = 0;
    while (mine[i] == game[i])
        i++;
    g_nbad++;
    if (g_nbad <= 20)
        fastfive_log("[pvrtc] DIFFERS: %dx%d %s at x %d y %d byte %d: this code %u, game's %u\n", w, h, is2bit ? "2bpp" : "4bpp",
               (int)(i / 4 % (size_t)w), (int)(i / 4 / (size_t)w), (int)(i & 3), mine[i], game[i]);
    return 0;
}

static void pv_verify_hook(const void *data, int is2bit, int w, int h, void *out)
{
    size_t n = (size_t)w * (size_t)h * 4;
    uint8_t *mine = w > 0 && h > 0 ? malloc(n) : NULL;
    if (!mine) {
        g_game_decode(data, is2bit, w, h, out);
        return;
    }
    pv_compare(data, is2bit, w, h, mine, out);
    free(mine);
    g_nv++;
    g_pixels += (uint64_t)w * (uint64_t)h;
    pv_report();
}

static void pv_timed_hook(const void *data, int is2bit, int w, int h, void *out)
{
    double t0 = pv_now_ms();
    pv_decode(data, is2bit, w, h, out);
    g_all_ms += pv_now_ms() - t0;
    g_nv++;
    g_pixels += (uint64_t)((w > 0 ? w : 0)) * (uint64_t)((h > 0 ? h : 0));
    pv_report();
}

static void pv_selftest(void)
{
    static const int sizes[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 15, 16, 17, 24, 31, 32, 33, 48, 64, 100, 128, 256, 512};
    enum { NS = sizeof sizes / sizeof *sizes };
    uint32_t x = 0x1234567u;
    size_t nsrc = 8u << 20;
    uint8_t *src = malloc(nsrc), *a = malloc(512 * 512 * 4 + 16), *b = malloc(512 * 512 * 4 + 16);
    if (!src || !a || !b)
        return;
    for (int round = 0; round < 6; round++) {
        for (size_t i = 0; i + 8 <= nsrc; i += 8) {
            uint32_t p, q;
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            p = x;
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            q = x;
            if (round == 3)
                q |= 1;
            else if (round == 4)
                q &= ~1u;
            else if (round == 5) {
                p &= 0x11111111u * 3 * (i >> 3 & 1);
                q &= 0x80018001u | 0x7c007c00u;
            }
            memcpy(src + i, &p, 4);
            memcpy(src + i + 4, &q, 4);
        }
        for (int bit = 0; bit < 2; bit++)
            for (int iw = 0; iw < NS; iw++)
                for (int ih = 0; ih < NS; ih++) {
                    int w = sizes[iw], h = sizes[ih];
                    if (w * h > 1 << 18 && (iw != ih))
                        continue;
                    a[(size_t)w * (size_t)h * 4] = b[(size_t)w * (size_t)h * 4] = 0xa5;
                    pv_compare(src, bit, w, h, a, b);
                    if (a[(size_t)w * (size_t)h * 4] != 0xa5 || b[(size_t)w * (size_t)h * 4] != 0xa5) {
                        fastfive_log("[pvrtc] wrote past the end at %dx%d\n", w, h);
                        g_nbad++;
                    }
                    g_nv++;
                    g_pixels += (uint64_t)w * (uint64_t)h;
                }
    }
    fastfive_log("[pvrtc] selftest: %u pictures, %.1f MPixel, %u differ; game's code %.0f ms, this code %.0f ms\n", g_nv,
           (double)g_pixels / 1e6, g_nbad, g_game_ms, g_my_ms);
    log_close();
    ExitProcess(g_nbad ? 3 : 0);
}
#endif

void fastfive_pvrtc_install(void)
{
    const char *e = fastfive_getenv("FASTFIVE_FAST_PVRTC");
    if (e && (!*e || *e == '0')) {
        fastfive_log("[pvrtc] FAST_PVRTC=0: the game's own decoder\n");
        return;
    }
    if (memcmp((const void *)(uintptr_t)PV_ENTRY, pv_pro, sizeof pv_pro)) {
        fastfive_log("[pvrtc] the decoder is not as expected; skipped\n");
        return;
    }
    const void *hook = pv_decode;
#if FASTFIVE_DEV
    unsigned char *tr = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (tr) {
        memcpy(tr, pv_pro, sizeof pv_pro);
        tr[sizeof pv_pro] = 0xe9;
        int32_t r = (int32_t)(PV_ENTRY + (uint32_t)sizeof pv_pro - (uint32_t)(uintptr_t)(tr + sizeof pv_pro + 5));
        memcpy(tr + sizeof pv_pro + 1, &r, 4);
        FlushInstructionCache(GetCurrentProcess(), tr, 4096);
        g_game_decode = (decode_fn)tr;
    }
    const char *st = fastfive_dbgenv("FASTFIVE_PVRTC_SELFTEST");
    if (st && *st && *st != '0' && tr)
        pv_selftest();
    const char *v = fastfive_dbgenv("FASTFIVE_PVRTC_VERIFY");
    hook = v && *v && *v != '0' && tr ? (const void *)pv_verify_hook : (const void *)pv_timed_hook;
#endif
    if (!pv_jump(PV_ENTRY, hook)) {
        fastfive_log("[pvrtc] patch failed (%lu)\n", GetLastError());
        return;
    }
    fastfive_log("[pvrtc] FAST_PVRTC=1: PVRTC textures unpacked by the host\n");
}
