#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0600
#endif
#ifndef _WIN32
#define _GNU_SOURCE
#endif

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "compat.h"
#ifdef _WIN32
#include <mmsystem.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "log.h"
#include "shims.h"

#define FN(mach_name, host_fn) {mach_name, (void *)(host_fn)}

#define MAC_ESRCH 3
#define MAC_EBUSY 16
#define MAC_ETIMEDOUT 60
#define MAC_SCHED_OTHER 1
#define ERR_NO_THREAD 11
#ifdef _WIN32
#define PROC_POWER_THROTTLING 4
#endif

struct mac_timespec { int32_t tv_sec; int32_t tv_nsec; };
struct mac_timeval  { int32_t tv_sec; int32_t tv_usec; };
struct mac_tm {
    int sec, min, hour, mday, mon, year, wday, yday, isdst;
    long gmtoff;
    const char *zone;
};

#define RL_A 0x00000100u
#define RL_C 0x00000200u
#define RL_D 0x00000400u
#define RL_G 0x00000800u
#define RL_L 0x00001000u
#define RL_P 0x00002000u
#define RL_S 0x00004000u
#define RL_U 0x00008000u
#define RL_X 0x00010000u
#define RL_B 0x00020000u
#define RL_R 0x00040000u
static struct {
    char magic[8];
    char encoding[32];
    void *sgetrune, *sputrune;
    uint32_t invalid_rune;
    uint32_t runetype[256];
    uint32_t maplower[256];
    uint32_t mapupper[256];
    char tail[64];
} g_rune;

static void rune_init(void)
{
    memcpy(g_rune.magic, "RuneMagi", 8);
    memcpy(g_rune.encoding, "UTF-8", 5);
    for (int c = 0; c < 256; c++) {
        uint32_t t = 0;
        if (isalpha(c)) t |= RL_A;
        if (iscntrl(c)) t |= RL_C;
        if (isdigit(c)) t |= RL_D;
        if (isgraph(c)) t |= RL_G;
        if (islower(c)) t |= RL_L;
        if (ispunct(c)) t |= RL_P;
        if (isspace(c)) t |= RL_S;
        if (isupper(c)) t |= RL_U;
        if (isxdigit(c)) t |= RL_X;
        if (c == ' ' || c == '\t') t |= RL_B;
        if (isprint(c)) t |= RL_R;
        g_rune.runetype[c] = t;
        g_rune.maplower[c] = (uint32_t)tolower(c);
        g_rune.mapupper[c] = (uint32_t)toupper(c);
    }
}

static CRITICAL_SECTION g_lock;
static FILE *shim_stderrp;
static int g_ready;

void fastfive_timer_period(int fine)
{
#ifdef _WIN32
    if (fine)
        timeBeginPeriod(1);
    else
        timeEndPeriod(1);
#else
    (void)fine;
#endif
}

static void timer_resolution_init(void)
{
#ifndef _WIN32
}
#else
    timeBeginPeriod(1);
    typedef struct { ULONG Version, ControlMask, StateMask; } power_throttling;
    BOOL (WINAPI *setpi)(HANDLE, int, void *, DWORD) = (BOOL (WINAPI *)(HANDLE, int, void *, DWORD))
        (uintptr_t)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetProcessInformation");
    if (setpi) {
        power_throttling pt = {1, 0x4, 0};
        setpi(GetCurrentProcess(), PROC_POWER_THROTTLING, &pt, sizeof pt);
    }
}
#endif

void fastfive_shims_init(void)
{
    if (g_ready)
        return;
    InitializeCriticalSection(&g_lock);
    shim_stderrp = stderr;
    rune_init();
    timer_resolution_init();
    g_ready = 1;
}

#define MUTEX_MAGIC 0x584d564du
#define COND_MAGIC  0x56433546u

typedef struct { uint32_t magic; CRITICAL_SECTION cs; } shim_mutex;
#ifdef _WIN32
typedef struct { uint32_t magic; CONDITION_VARIABLE cv; } shim_cond;
#define COND_CV(c) (&(c)->cv)
#else
typedef struct { uint32_t magic; CONDITION_VARIABLE *cv; } shim_cond;
#define COND_CV(c) ((c)->cv)
_Static_assert(sizeof(shim_mutex) <= 44, "a mutex must fit the Mac's pthread_mutex_t");
static void cond_make(shim_cond *c)
{
    c->cv = malloc(sizeof *c->cv);
    InitializeConditionVariable(c->cv);
}
#endif

static shim_mutex *mutex_of(void *p)
{
    shim_mutex *m = p;
    if (m->magic != MUTEX_MAGIC) {
        EnterCriticalSection(&g_lock);
        if (m->magic != MUTEX_MAGIC) {
            InitializeCriticalSection(&m->cs);
            m->magic = MUTEX_MAGIC;
        }
        LeaveCriticalSection(&g_lock);
    }
    return m;
}

static int shim_mutex_init(void *mutex, const void *attr)
{
    (void)attr;
    shim_mutex *m = mutex;
    InitializeCriticalSection(&m->cs);
    m->magic = MUTEX_MAGIC;
    return 0;
}

static int shim_mutex_lock(void *mutex)
{
    shim_mutex *m = mutex_of(mutex);
    EnterCriticalSection(&m->cs);
    return 0;
}
static int shim_mutex_unlock(void *mutex)  { LeaveCriticalSection(&mutex_of(mutex)->cs); return 0; }
static int shim_mutex_trylock(void *mutex) { return TryEnterCriticalSection(&mutex_of(mutex)->cs) ? 0 : MAC_EBUSY; }

static int shim_mutex_destroy(void *mutex)
{
    shim_mutex *m = mutex;
    if (m->magic == MUTEX_MAGIC) {
        DeleteCriticalSection(&m->cs);
        m->magic = 0;
    }
    return 0;
}

static int shim_mutexattr_noop(void *a)        { (void)a; return 0; }
static int shim_mutexattr_settype(void *a, int type) { (void)a; (void)type; return 0; }

static shim_cond *cond_of(void *p)
{
    shim_cond *c = p;
    if (c->magic != COND_MAGIC) {
        EnterCriticalSection(&g_lock);
        if (c->magic != COND_MAGIC) {
#ifdef _WIN32
            InitializeConditionVariable(&c->cv);
#else
            cond_make(c);
#endif
            c->magic = COND_MAGIC;
        }
        LeaveCriticalSection(&g_lock);
    }
    return c;
}

static int shim_cond_init(void *cond, const void *attr)
{
    (void)attr;
    shim_cond *c = cond;
#ifdef _WIN32
    InitializeConditionVariable(&c->cv);
#else
    cond_make(c);
#endif
    c->magic = COND_MAGIC;
    return 0;
}

static int g_thread_trace = -1;
static int thread_trace_on(void)
{
    if (!FASTFIVE_DEV)
        return 0;
    if (g_thread_trace < 0) {
        const char *e = fastfive_dbgenv("FASTFIVE_THREAD_TRACE");
        g_thread_trace = e && *e && *e != '0';
    }
    return g_thread_trace;
}

#ifdef _WIN32
static int shim_cond_destroy(void *cond)   { ((shim_cond *)cond)->magic = 0; return 0; }
#else
static int shim_cond_destroy(void *cond)
{
    shim_cond *c = cond;
    if (c->magic == COND_MAGIC) {
        pthread_cond_destroy(c->cv);
        free(c->cv);
        c->magic = 0;
    }
    return 0;
}
#endif
static int shim_cond_signal(void *cond)
{
    if (thread_trace_on())
        fastfive_log("[thread] t%lu cond_signal    %p\n", GetCurrentThreadId(), cond);
    WakeConditionVariable(COND_CV(cond_of(cond)));
    return 0;
}
static int shim_cond_broadcast(void *cond)
{
    if (thread_trace_on())
        fastfive_log("[thread] t%lu cond_broadcast %p\n", GetCurrentThreadId(), cond);
    WakeAllConditionVariable(COND_CV(cond_of(cond)));
    return 0;
}

static int shim_cond_wait(void *cond, void *mutex)
{
    if (thread_trace_on())
        fastfive_log("[thread] t%lu cond_wait ->   %p\n", GetCurrentThreadId(), cond);
    SleepConditionVariableCS(COND_CV(cond_of(cond)), &mutex_of(mutex)->cs, INFINITE);
    return 0;
}

static int shim_cond_timedwait(void *cond, void *mutex, const struct mac_timespec *abstime)
{
    DWORD ms = INFINITE;
    if (abstime) {
        struct mac_timeval now;
        extern int fastfive_gettimeofday(struct mac_timeval *, void *);
        fastfive_gettimeofday(&now, NULL);
        long long rel = ((long long)abstime->tv_sec - now.tv_sec) * 1000
                      + ((long long)abstime->tv_nsec / 1000000 - now.tv_usec / 1000);
        ms = rel <= 0 ? 0 : (DWORD)rel;
    }
    BOOL woke = SleepConditionVariableCS(COND_CV(cond_of(cond)), &mutex_of(mutex)->cs, ms);
    DWORD err = woke ? 0 : GetLastError();
    if (woke)
        return 0;
    return err == ERROR_TIMEOUT ? MAC_ETIMEDOUT : 0;
}

static struct { unsigned long tid; HANDLE h; } g_threads[256];
static int g_nthreads;

typedef void *(*pthread_fn)(void *);
typedef struct { pthread_fn fn; void *arg; } thread_start;

__attribute__((force_align_arg_pointer))
static DWORD WINAPI thread_tramp(LPVOID p)
{
    thread_start s = *(thread_start *)p;
    free(p);
    return (DWORD)(uintptr_t)s.fn(s.arg);
}

static int shim_pthread_create(unsigned long *thread, const void *attr, pthread_fn fn, void *arg)
{
    (void)attr;
    thread_start *s = malloc(sizeof *s);
    if (!s)
        return ERR_NO_THREAD;
    s->fn = fn;
    s->arg = arg;
    DWORD tid = 0;
    HANDLE h = CreateThread(NULL, 0, thread_tramp, s, 0, &tid);
    if (!h) {
        free(s);
        return ERR_NO_THREAD;
    }
    if (FASTFIVE_DEV) {
        static int tr = -1;
        if (tr < 0) { const char *e = fastfive_dbgenv("FASTFIVE_THREAD_TRACE"); tr = e && *e && *e != '0'; }
        if (tr)
            fastfive_log("[thread] pthread_create fn=0x%08x arg=0x%08x -> tid=%lu\n",
                    (unsigned)(uintptr_t)fn, (unsigned)(uintptr_t)arg, (unsigned long)tid);
    }
    EnterCriticalSection(&g_lock);
    if (g_nthreads < (int)(sizeof g_threads / sizeof *g_threads)) {
        g_threads[g_nthreads].tid = tid;
        g_threads[g_nthreads].h = h;
        g_nthreads++;
    } else {
        CloseHandle(h);
    }
    LeaveCriticalSection(&g_lock);
    *thread = tid;
    return 0;
}

static int shim_pthread_join(unsigned long thread, void **retval)
{
    HANDLE h = NULL;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < g_nthreads; i++)
        if (g_threads[i].tid == thread) {
            h = g_threads[i].h;
            g_threads[i] = g_threads[--g_nthreads];
            break;
        }
    LeaveCriticalSection(&g_lock);
    if (!h)
        return MAC_ESRCH;
    WaitForSingleObject(h, INFINITE);
    if (retval) {
        DWORD code = 0;
        GetExitCodeThread(h, &code);
        *retval = (void *)(uintptr_t)code;
    }
    CloseHandle(h);
    return 0;
}

static int shim_pthread_detach(unsigned long thread)
{
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < g_nthreads; i++)
        if (g_threads[i].tid == thread) {
            CloseHandle(g_threads[i].h);
            g_threads[i] = g_threads[--g_nthreads];
            break;
        }
    LeaveCriticalSection(&g_lock);
    return 0;
}
#ifdef _WIN32
static void shim_pthread_exit(void *ret) { ExitThread((DWORD)(uintptr_t)ret); }
#else
static void shim_pthread_exit(void *ret) { pthread_exit(ret); }
#endif
static int shim_pthread_ret0(void) { return 0; }
static void shim_pthread_testcancel(void) {}
static int shim_sched_prio_max(int policy) { (void)policy; return 47; }
static int shim_sched_prio_min(int policy) { (void)policy; return 15; }

static unsigned long shim_pthread_self(void)              { return GetCurrentThreadId(); }
static int shim_pthread_getschedparam(unsigned long t, int *policy, void *param)
{
    (void)t;
    if (policy) *policy = MAC_SCHED_OTHER;
    (void)param;
    return 0;
}

static int shim_attr_noop(void *a)                        { (void)a; return 0; }
static int shim_attr_set1(void *a, long v)                { (void)a; (void)v; return 0; }

static int shim_sched_yield(void)
{
    SwitchToThread();
    return 0;
}

static void sleep_us(uint64_t usec)
{
    if (usec < 1000)
        Sleep(0);
    else
        Sleep((DWORD)((usec + 500) / 1000));
}

static int shim_nanosleep(const struct mac_timespec *req, struct mac_timespec *rem)
{
    if (req)
        sleep_us((uint64_t)req->tv_sec * 1000000u + (uint32_t)req->tv_nsec / 1000u);
    if (rem) {
        rem->tv_sec = 0;
        rem->tv_nsec = 0;
    }
    return 0;
}

static int shim_usleep(unsigned int usec) { sleep_us(usec); return 0; }

static int shim_sysctl(int *name, unsigned namelen, void *oldp, size_t *oldlenp,
                       void *newp, size_t newlen)
{
    (void)name; (void)namelen; (void)oldp; (void)oldlenp; (void)newp; (void)newlen;
    return -1;
}
static int shim_sysctlbyname(const char *name, void *oldp, size_t *oldlenp,
                             void *newp, size_t newlen)
{
    (void)newp; (void)newlen;
    if (name && !strcmp(name, "hw.machine") && oldlenp) {
        static const char machine[] = "x86_64";
        if (oldp) {
            if (*oldlenp < sizeof machine)
                return -1;
            memcpy(oldp, machine, sizeof machine);
        }
        *oldlenp = sizeof machine;
        return 0;
    }
    return -1;
}

static size_t shim_wcslen(const uint32_t *s) { size_t n = 0; if (s) while (s[n]) n++; return n; }
static int shim_wcscmp(const uint32_t *a, const uint32_t *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a < *b ? -1 : (*a > *b ? 1 : 0);
}
static uint32_t *shim_wcscpy(uint32_t *d, const uint32_t *s)
{
    uint32_t *r = d;
    while ((*d++ = *s++)) {}
    return r;
}
static void *shim_wmemcpy(uint32_t *d, const uint32_t *s, size_t n) { for (size_t i = 0; i < n; i++) d[i] = s[i]; return d; }
static void *shim_wmemmove(uint32_t *d, const uint32_t *s, size_t n) { memmove(d, s, n * 4); return d; }
static void *shim_wmemchr(const uint32_t *s, uint32_t c, size_t n) { for (size_t i = 0; i < n; i++) if (s[i] == c) return (void *)(s + i); return NULL; }
static int shim_wmemcmp(const uint32_t *a, const uint32_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

static int wide_put_str(uint32_t *out, size_t n, size_t *o, const void *s, int wide,
                        int width, int prec, int left)
{
    static const uint32_t wnull[] = {'(', 'n', 'u', 'l', 'l', ')', 0};
    size_t len = 0;
    if (!s)
        s = wide ? (const void *)wnull : (const void *)"(null)";
    if (wide) {
        const uint32_t *w = s;
        while ((prec < 0 || (int)len < prec) && w[len])
            len++;
    } else {
        const unsigned char *c = s;
        while ((prec < 0 || (int)len < prec) && c[len])
            len++;
    }
    int pad = width > (int)len ? width - (int)len : 0;
    int over = 0;
    for (int pass = 0; pass < 3; pass++) {
        size_t cnt = pass == 1 ? len : (size_t)((pass == 0) != left ? pad : 0);
        for (size_t i = 0; i < cnt; i++, (*o)++) {
            uint32_t ch = pass != 1 ? ' ' : wide ? ((const uint32_t *)s)[i] : ((const unsigned char *)s)[i];
            if (*o + 1 < n)
                out[*o] = ch;
            else
                over = 1;
        }
    }
    return over;
}

static int shim_swprintf(uint32_t *out, size_t n, const uint32_t *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    size_t o = 0;
    int over = 0;
    for (const uint32_t *f = fmt; f && *f; f++) {
        if (*f != '%') {
            if (o + 1 < n) out[o] = *f; else over = 1;
            o++;
            continue;
        }
        char spec[48];
        int k = 0, width = -1, prec = -1, left = 0, lng = 0, half = 0, ldbl = 0;
        spec[k++] = '%';
        f++;
        while (*f == '-' || *f == '+' || *f == ' ' || *f == '#' || *f == '0') {
            left |= *f == '-';
            spec[k++] = (char)*f++;
        }
        if (*f == '*') {
            width = va_arg(ap, int);
            if (width < 0) { left = 1; spec[k++] = '-'; width = -width; }
            f++;
        } else if (*f >= '0' && *f <= '9') {
            for (width = 0; *f >= '0' && *f <= '9'; f++)
                width = width * 10 + (int)(*f - '0');
        }
        if (width >= 0)
            k += snprintf(spec + k, 12, "%d", width);
        if (*f == '.') {
            f++;
            if (*f == '*') {
                prec = va_arg(ap, int);
                f++;
            } else {
                for (prec = 0; *f >= '0' && *f <= '9'; f++)
                    prec = prec * 10 + (int)(*f - '0');
            }
            if (prec >= 0)
                k += snprintf(spec + k, 12, ".%d", prec);
        }
        for (;; f++) {
            if (*f == 'l') lng++;
            else if (*f == 'q' || *f == 'j') lng = 2;
            else if (*f == 'h') half++;
            else if (*f == 'L') ldbl = 1;
            else if (*f != 'z' && *f != 't') break;
        }
        uint32_t c = *f;
        if (!c)
            break;
        char tmp[128];
        int m = 0;
        switch (c) {
        case '%':
            tmp[0] = '%';
            m = 1;
            break;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o':
            if (lng >= 2) {
                spec[k++] = 'l'; spec[k++] = 'l'; spec[k++] = (char)c; spec[k] = 0;
                m = snprintf(tmp, sizeof tmp, spec, va_arg(ap, long long));
            } else {
                for (int i = 0; i < half && i < 2; i++)
                    spec[k++] = 'h';
                spec[k++] = (char)c; spec[k] = 0;
                m = snprintf(tmp, sizeof tmp, spec, va_arg(ap, int));
            }
            break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
            double v = ldbl ? (double)va_arg(ap, long double) : va_arg(ap, double);
            spec[k++] = (char)c; spec[k] = 0;
            m = snprintf(tmp, sizeof tmp, spec, v);
            break;
        }
        case 'p':
            spec[k++] = 'p'; spec[k] = 0;
            m = snprintf(tmp, sizeof tmp, spec, va_arg(ap, void *));
            break;
        case 'c': case 'C': {
            uint32_t ch = (c == 'C' || lng) ? va_arg(ap, uint32_t) : (unsigned char)va_arg(ap, int);
            uint32_t one[2] = {ch, 0};
            over |= wide_put_str(out, n, &o, one, 1, width, -1, left);
            continue;
        }
        case 's': case 'S':
            over |= wide_put_str(out, n, &o, va_arg(ap, const void *), c == 'S' || lng, width, prec, left);
            continue;
        case 'n':
            *va_arg(ap, int *) = (int)o;
            continue;
        default:
            tmp[0] = '%';
            tmp[1] = c < 0x80 ? (char)c : '?';
            m = 2;
            break;
        }
        if (m < 0)
            m = 0;
        if (m >= (int)sizeof tmp)
            m = (int)sizeof tmp - 1;
        for (int i = 0; i < m; i++, o++) {
            if (o + 1 < n) out[o] = (unsigned char)tmp[i]; else over = 1;
        }
    }
    va_end(ap);
    if (n)
        out[o < n ? o : n - 1] = 0;
    return over ? -1 : (int)o;
}

#define MAC_DIRENT_SIZE 1048
static void st_put16(char *p, uint16_t v);
static void st_put64(char *p, uint64_t v);
#ifndef _WIN32
typedef struct {
    DIR *d;
    uint32_t count;
    unsigned char ent[MAC_DIRENT_SIZE];
} shim_dir;

static void *shim_opendir(const char *path)
{
    shim_dir *d = path ? calloc(1, sizeof *d) : NULL;
    if (!d) {
        errno = path ? ENOMEM : ENOENT;
        return NULL;
    }
    if (!(d->d = opendir(path))) {
        free(d);
        return NULL;
    }
    return d;
}

static void *shim_readdir(void *dir)
{
    shim_dir *d = dir;
    struct dirent *de = d ? readdir(d->d) : NULL;
    if (!de)
        return NULL;
    unsigned char *e = d->ent;
    memset(e, 0, MAC_DIRENT_SIZE);
    size_t nl = strlen(de->d_name);
    if (nl > 1023)
        nl = 1023;
    st_put64((char *)e + 0, ++d->count);
    st_put64((char *)e + 8, d->count);
    st_put16((char *)e + 16, MAC_DIRENT_SIZE);
    st_put16((char *)e + 18, (uint16_t)nl);
    e[20] = de->d_type == DT_DIR ? 4 : 8;
    memcpy(e + 21, de->d_name, nl);
    return e;
}

static int shim_closedir(void *dir)
{
    shim_dir *d = dir;
    if (!d)
        return -1;
    closedir(d->d);
    free(d);
    return 0;
}
#else
typedef struct {
    HANDLE h;
    int pending;
    uint32_t count;
    WIN32_FIND_DATAA fd;
    unsigned char ent[MAC_DIRENT_SIZE];
} shim_dir;

static void *shim_opendir(const char *path)
{
    if (!path) {
        errno = ENOENT;
        return NULL;
    }
    if (path[0] == '.' && (path[1] == '/' || path[1] == '\\') && path[2] && path[3] == ':')
        path += 2;
    char pat[MAX_PATH + 4];
    size_t l = strlen(path);
    if (l + 3 > MAX_PATH) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    memcpy(pat, path, l);
    if (l && pat[l - 1] != '/' && pat[l - 1] != '\\')
        pat[l++] = '\\';
    pat[l++] = '*';
    pat[l] = 0;
    shim_dir *d = calloc(1, sizeof *d);
    if (!d) {
        errno = ENOMEM;
        return NULL;
    }
    d->h = FindFirstFileA(pat, &d->fd);
    if (d->h == INVALID_HANDLE_VALUE) {
        free(d);
        errno = ENOENT;
        return NULL;
    }
    d->pending = 1;
    return d;
}

static void *shim_readdir(void *dir)
{
    shim_dir *d = dir;
    if (!d)
        return NULL;
    if (!d->pending && !FindNextFileA(d->h, &d->fd))
        return NULL;
    d->pending = 0;
    unsigned char *e = d->ent;
    memset(e, 0, MAC_DIRENT_SIZE);
    size_t nl = strlen(d->fd.cFileName);
    if (nl > 1023)
        nl = 1023;
    st_put64((char *)e + 0, ++d->count);
    st_put64((char *)e + 8, d->count);
    st_put16((char *)e + 16, MAC_DIRENT_SIZE);
    st_put16((char *)e + 18, (uint16_t)nl);
    e[20] = (d->fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 4 : 8;
    memcpy(e + 21, d->fd.cFileName, nl);
    return e;
}

static int shim_closedir(void *dir)
{
    shim_dir *d = dir;
    if (!d)
        return -1;
    FindClose(d->h);
    free(d);
    return 0;
}
#endif

extern void fastfive_setjmp(void);
extern void fastfive_longjmp(void);
static void *shim_ret_null(void) { return NULL; }
static void *g_tis_keylayout_key;

static int shim_chdir(const char *path) { return SetCurrentDirectoryA(path) ? 0 : -1; }

#define MAC_STAT_SIZE 108
static void st_put16(char *p, uint16_t v) { memcpy(p, &v, 2); }
static void st_put32(char *p, uint32_t v) { memcpy(p, &v, 4); }
static void st_put64(char *p, uint64_t v) { memcpy(p, &v, 8); }

static __attribute__((noinline)) int savegame_redirect(const char *path, char *out, size_t n);

#ifndef _WIN32
static int shim_stat(const char *path, void *buf)
{
    char redir[MAX_PATH * 2];
    if (savegame_redirect(path, redir, sizeof redir))
        path = redir;
    struct stat st;
    if (!path || !buf || stat(path, &st))
        return -1;
    char *b = buf;
    memset(b, 0, MAC_STAT_SIZE);
    st_put32(b + 0, (uint32_t)st.st_dev);
    st_put16(b + 4, (uint16_t)st.st_mode);
    st_put16(b + 6, (uint16_t)st.st_nlink);
    st_put64(b + 8, (uint64_t)st.st_ino);
    st_put32(b + 16, st.st_uid);
    st_put32(b + 20, st.st_gid);
    st_put32(b + 24, (uint32_t)st.st_rdev);
    st_put32(b + 28, (uint32_t)st.st_atim.tv_sec); st_put32(b + 32, (uint32_t)st.st_atim.tv_nsec);
    st_put32(b + 36, (uint32_t)st.st_mtim.tv_sec); st_put32(b + 40, (uint32_t)st.st_mtim.tv_nsec);
    st_put32(b + 44, (uint32_t)st.st_ctim.tv_sec); st_put32(b + 48, (uint32_t)st.st_ctim.tv_nsec);
    st_put32(b + 52, (uint32_t)st.st_ctim.tv_sec); st_put32(b + 56, (uint32_t)st.st_ctim.tv_nsec);
    st_put64(b + 60, (uint64_t)st.st_size);
    st_put64(b + 68, (uint64_t)st.st_blocks);
    st_put32(b + 76, (uint32_t)st.st_blksize);
    return 0;
}
#else
static uint32_t filetime_to_unix(const FILETIME *ft)
{
    uint64_t t = ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
    if (t < 116444736000000000ULL)
        return 0;
    return (uint32_t)((t - 116444736000000000ULL) / 10000000ULL);
}

static int shim_stat(const char *path, void *buf)
{
    char redir[MAX_PATH * 2];
    if (savegame_redirect(path, redir, sizeof redir))
        path = redir;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!path || !buf || !GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) {
        errno = ENOENT;
        return -1;
    }
    char *b = buf;
    memset(b, 0, MAC_STAT_SIZE);
    int isdir = (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    uint64_t size = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    uint32_t at = filetime_to_unix(&fad.ftLastAccessTime);
    uint32_t mt = filetime_to_unix(&fad.ftLastWriteTime);
    uint32_t ct = filetime_to_unix(&fad.ftCreationTime);

    st_put32(b + 0, 0);
    st_put16(b + 4, isdir ? (0040000 | 0777) : (0100000 | 0666));
    st_put16(b + 6, 1);
    st_put64(b + 8, 1);
    st_put32(b + 16, 0);
    st_put32(b + 20, 0);
    st_put32(b + 24, 0);
    st_put32(b + 28, at); st_put32(b + 32, 0);
    st_put32(b + 36, mt); st_put32(b + 40, 0);
    st_put32(b + 44, ct); st_put32(b + 48, 0);
    st_put32(b + 52, ct); st_put32(b + 56, 0);
    st_put64(b + 60, size);
    st_put64(b + 68, (size + 511) / 512);
    st_put32(b + 76, 4096);
    return 0;
}
#endif

static uint64_t shim_mach_absolute_time(void)
{
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
}

static int shim_mach_timebase_info(uint32_t *info)
{
    if (info) {
        info[0] = 1;
        info[1] = 1;
    }
    return 0;
}

static int32_t shim_time(int32_t *t)
{
    int32_t v = (int32_t)time(NULL);
    if (t)
        *t = v;
    return v;
}

int fastfive_gettimeofday(struct mac_timeval *tv, void *tz)
{
    (void)tz;
#ifndef _WIN32
    if (tv) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        tv->tv_sec = (int32_t)ts.tv_sec;
        tv->tv_usec = (int32_t)(ts.tv_nsec / 1000);
    }
#else
    if (tv) {
        static void (WINAPI *precise)(LPFILETIME) = NULL;
        static int resolved = 0;
        if (!resolved) {
            resolved = 1;
            HMODULE k = GetModuleHandleA("kernel32.dll");
            if (k)
                precise = (void (WINAPI *)(LPFILETIME))(uintptr_t)
                          GetProcAddress(k, "GetSystemTimePreciseAsFileTime");
        }
        FILETIME ft;
        if (precise)
            precise(&ft);
        else
            GetSystemTimeAsFileTime(&ft);
        uint64_t t = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
        t -= 116444736000000000ULL;
        tv->tv_sec = (int32_t)(t / 10000000ULL);
        tv->tv_usec = (int32_t)((t % 10000000ULL) / 10);
    }
#endif
    if (FASTFIVE_DEV) {
        static int lt = -1;
        if (lt < 0) { const char *e = fastfive_dbgenv("FASTFIVE_LOOP_TRACE"); lt = (e && *e && *e != '0') ? 1 : 0; }
        if (lt) {
            void *caller = __builtin_return_address(0);
            static void *who[32]; static unsigned cnt[32], nw, total;
            int idx = -1;
            for (unsigned i = 0; i < nw; i++) if (who[i] == caller) { idx = (int)i; break; }
            if (idx < 0 && nw < 32) { idx = (int)nw++; who[idx] = caller; }
            if (idx >= 0) cnt[idx]++;
            if ((++total % 600) == 0) {
                fastfive_log("[loop] gettimeofday callers after %u calls:\n", total);
                for (unsigned i = 0; i < nw; i++)
                    fastfive_log("[loop]   caller %p : %u calls\n", who[i], cnt[i]);
            }
        }
    }
    return 0;
}

static struct mac_tm *fill_tm(struct mac_tm *d, const struct tm *s, long gmtoff, const char *zone)
{
    if (!s)
        return NULL;
    d->sec = s->tm_sec;   d->min = s->tm_min;   d->hour = s->tm_hour;
    d->mday = s->tm_mday; d->mon = s->tm_mon;   d->year = s->tm_year;
    d->wday = s->tm_wday; d->yday = s->tm_yday; d->isdst = s->tm_isdst;
    d->gmtoff = gmtoff;
    d->zone = zone;
    return d;
}

static struct mac_tm *shim_gmtime(const int32_t *tp)
{
    static struct mac_tm out;
    time_t t = tp ? *tp : 0;
    return fill_tm(&out, gmtime(&t), 0, "UTC");
}

static struct mac_tm *shim_localtime_r(const int32_t *tp, struct mac_tm *out)
{
    time_t t = (time_t)*tp;
#ifdef _WIN32
    struct tm tmp, *s = localtime(&t);
    if (!s || !out)
        return NULL;
    tmp = *s;
    return fill_tm(out, &tmp, -_timezone, _tzname[0]);
#else
    struct tm tmp;
    if (!out || !localtime_r(&t, &tmp))
        return NULL;
    return fill_tm(out, &tmp, tmp.tm_gmtoff, tmp.tm_zone);
#endif
}

static struct mac_tm *shim_localtime(const int32_t *tp)
{
    static struct mac_tm out;
    time_t t = tp ? *tp : 0;
#ifdef _WIN32
    _tzset();
    return fill_tm(&out, localtime(&t), -_timezone, _tzname[0]);
#else
    static struct tm tm;
    return localtime_r(&t, &tm) ? fill_tm(&out, &tm, tm.tm_gmtoff, tm.tm_zone) : NULL;
#endif
}

static __attribute__((noinline)) int savegame_redirect(const char *path, char *out, size_t n)
{
    if (!path)
        return 0;
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '\\' || *p == '/')
            base = p + 1;
    size_t bl = strlen(base);
    if (bl < 5 || bl > 63)
        return 0;
    int is_save = (!strcmp(base + bl - 4,  ".sav"));
    int is_pref = (bl > 12 && !strcmp(base + bl - 12, ".preferences"));
    if (!is_save && !is_pref)
        return 0;
    char exe[MAX_PATH];
    DWORD k = GetModuleFileNameA(NULL, exe, (DWORD)sizeof exe);
    if (!k || k >= sizeof exe)
        return 0;
    char *slash = strrchr(exe, FASTFIVE_DIRSEP);
    if (!slash)
        return 0;
    slash[1] = 0;
    char dir[MAX_PATH + 16];
    snprintf(dir, sizeof dir, "%ssavegame", exe);
    CreateDirectoryA(dir, NULL);
    snprintf(out, n, "%s" FASTFIVE_SEP "%s", dir, base);
    out[n - 1] = 0;
    return 1;
}

static CRITICAL_SECTION g_wavmap_cs;
static int g_wavmap_mode = -1;
#define WAVPEND_SLOTS 64
static struct { DWORD tid; char wav[104]; } g_wavpend[WAVPEND_SLOTS];

static const char *wav_basename(const char *p)
{
    const char *b = p;
    for (const char *q = p; *q; q++)
        if (*q == '/' || *q == '\\') b = q + 1;
    return b;
}

static int wav_ends_ci(const char *s, const char *suf)
{
    size_t ls = strlen(s), lf = strlen(suf);
    if (lf > ls) return 0;
    for (size_t i = 0; i < lf; i++) {
        char a = s[ls - lf + i], c = suf[i];
        if ((a | 0x20) != (c | 0x20)) return 0;
    }
    return 1;
}

static void wavmap_note(const char *path, int ok)
{
    if (!FASTFIVE_DEV)
        return;
    if (g_wavmap_mode < 0) {
        const char *e = fastfive_dbgenv("FASTFIVE_WAVMAP");
        g_wavmap_mode = (e && *e && *e != '0') ? 1 : 0;
        if (g_wavmap_mode)
            InitializeCriticalSection(&g_wavmap_cs);
    }
    if (g_wavmap_mode != 1 || !path)
        return;

    const char *b = wav_basename(path);
    DWORD tid = GetCurrentThreadId();

    if (!ok && wav_ends_ci(b, ".wav")) {
        EnterCriticalSection(&g_wavmap_cs);
        int slot = -1, freeslot = -1;
        for (int i = 0; i < WAVPEND_SLOTS; i++) {
            if (g_wavpend[i].tid == tid) { slot = i; break; }
            if (freeslot < 0 && g_wavpend[i].tid == 0) freeslot = i;
        }
        if (slot < 0) slot = (freeslot >= 0) ? freeslot : 0;
        g_wavpend[slot].tid = tid;
        snprintf(g_wavpend[slot].wav, sizeof g_wavpend[slot].wav, "%.103s", b);
        LeaveCriticalSection(&g_wavmap_cs);
        return;
    }

    if (ok && strncmp(b, "file", 4) == 0 && wav_ends_ci(b, ".dat")) {
        char matched[104];
        matched[0] = 0;
        EnterCriticalSection(&g_wavmap_cs);
        for (int i = 0; i < WAVPEND_SLOTS; i++) {
            if (g_wavpend[i].tid == tid && g_wavpend[i].wav[0]) {
                snprintf(matched, sizeof matched, "%s", g_wavpend[i].wav);
                g_wavpend[i].tid = 0;
                g_wavpend[i].wav[0] = 0;
                break;
            }
        }
        LeaveCriticalSection(&g_wavmap_cs);
        if (matched[0])
            fastfive_log("[wavmap] %s -> %s\n", matched, b);
    }
}

static CRITICAL_SECTION g_fmiss_cs;
static struct { DWORD tid; int err; char name[104]; char path[MAX_PATH]; } g_fmiss[WAVPEND_SLOTS];

static void fmiss_note(const char *path, int ok)
{
    int err = errno;
    static int init;
    if (!init) {
        InitializeCriticalSection(&g_fmiss_cs);
        init = 1;
        fastfive_log("[fmiss] FASTFIVE_FOPEN_TRACE=2: logging only assets with no pack file\n");
    }
    if (!path)
        return;
    const char *b = wav_basename(path);
    int pack = ok && strncmp(b, "file", 4) == 0 && wav_ends_ci(b, ".dat");
    DWORD tid = GetCurrentThreadId();
    char missed[MAX_PATH];
    int missed_err = 0;
    missed[0] = 0;

    EnterCriticalSection(&g_fmiss_cs);
    int slot = -1, freeslot = -1;
    for (int i = 0; i < WAVPEND_SLOTS; i++) {
        if (g_fmiss[i].tid == tid) { slot = i; break; }
        if (freeslot < 0 && g_fmiss[i].tid == 0) freeslot = i;
    }
    if (slot >= 0 && strcmp(g_fmiss[slot].name, b) != 0 && !pack) {
        snprintf(missed, sizeof missed, "%s", g_fmiss[slot].path);
        missed_err = g_fmiss[slot].err;
    }
    if (!ok) {
        if (slot < 0) slot = (freeslot >= 0) ? freeslot : 0;
        g_fmiss[slot].tid = tid;
        g_fmiss[slot].err = err;
        snprintf(g_fmiss[slot].name, sizeof g_fmiss[slot].name, "%.103s", b);
        snprintf(g_fmiss[slot].path, sizeof g_fmiss[slot].path, "%.259s", path);
    } else if (slot >= 0) {
        g_fmiss[slot].tid = 0;
        g_fmiss[slot].name[0] = 0;
    }
    LeaveCriticalSection(&g_fmiss_cs);
    if (missed[0])
        fastfive_log("[fmiss] \"%s\" errno=%d (no pack file followed)\n", missed, missed_err);
}

#define FPOS_N 4096
static struct { FILE *f; long pos; int known, bin; } g_fpos[FPOS_N];
static int g_fpos_used;
static SRWLOCK g_fpos_lock = SRWLOCK_INIT;
static int g_fast_ftell = -1;

static int fast_ftell_on(void)
{
#ifndef _WIN32
    return 0;
#endif
    if (g_fast_ftell < 0) {
        const char *e = fastfive_getenv("FASTFIVE_FAST_FTELL");
        g_fast_ftell = e ? (*e && *e != '0') : 1;
    }
    return g_fast_ftell;
}

static unsigned fpos_hash(FILE *f)
{
    return ((uint32_t)(uintptr_t)f * 2654435761u) >> 20;
}

static __typeof__(&g_fpos[0]) fpos_find(FILE *f)
{
    for (unsigned i = fpos_hash(f); g_fpos[i].f; i = (i + 1) & (FPOS_N - 1))
        if (g_fpos[i].f == f)
            return &g_fpos[i];
    return NULL;
}

static void fpos_add(FILE *f, int bin)
{
    AcquireSRWLockExclusive(&g_fpos_lock);
    if (!fpos_find(f) && g_fpos_used < FPOS_N / 2) {
        unsigned i = fpos_hash(f);
        while (g_fpos[i].f)
            i = (i + 1) & (FPOS_N - 1);
        g_fpos[i].f = f;
        g_fpos[i].pos = 0;
        g_fpos[i].known = 1;
        g_fpos[i].bin = bin;
        g_fpos_used++;
    }
    ReleaseSRWLockExclusive(&g_fpos_lock);
}

static void fpos_remove(FILE *f)
{
    AcquireSRWLockExclusive(&g_fpos_lock);
    __typeof__(&g_fpos[0]) s = fpos_find(f);
    if (s) {
        unsigned i = (unsigned)(s - g_fpos), j = i;
        for (;;) {
            j = (j + 1) & (FPOS_N - 1);
            if (!g_fpos[j].f)
                break;
            unsigned k = fpos_hash(g_fpos[j].f);
            if (i <= j ? (i < k && k <= j) : (i < k || k <= j))
                continue;
            g_fpos[i] = g_fpos[j];
            i = j;
        }
        g_fpos[i].f = NULL;
        g_fpos_used--;
    }
    ReleaseSRWLockExclusive(&g_fpos_lock);
}

#define FREAD_BUF (64 * 1024)
static int g_fast_fseek = -1;

static int fast_fseek_on(void)
{
    if (g_fast_fseek < 0) {
        const char *e = fastfive_getenv("FASTFIVE_FAST_FSEEK");
        g_fast_fseek = (e ? (*e && *e != '0') : 1) && fast_ftell_on();
    }
    return g_fast_fseek;
}

static int seek_in_buffer(FILE *f, long pos, long to)
{
#ifndef _WIN32
    (void)f; (void)pos; (void)to;
    return 0;
#else
    int ok = 0;
    _lock_file(f);
    if ((f->_flag & (_IOREAD | _IOWRT | _IORW)) == _IOREAD && f->_base && f->_cnt > 0 &&
        f->_ptr >= f->_base && (f->_ptr - f->_base) + f->_cnt <= f->_bufsiz) {
        long start = pos - (long)(f->_ptr - f->_base), end = pos + f->_cnt;
        if (to >= start && to <= end) {
            f->_ptr = f->_base + (to - start);
            f->_cnt = (int)(end - to);
            f->_flag &= ~_IOEOF;
            ok = 1;
        }
    }
    _unlock_file(f);
    return ok;
#endif
}

static FILE *shim_fopen_inner(const char *path, const char *mode);

static FILE *shim_fopen(const char *path, const char *mode)
{
    FILE *f = shim_fopen_inner(path, mode);
    if (f && mode && mode[0] == 'r' && !strchr(mode, '+') && fast_ftell_on()) {
        int bin = strchr(mode, 'b') != NULL;
        if (bin && fast_fseek_on())
            setvbuf(f, NULL, _IOFBF, FREAD_BUF);
        fpos_add(f, bin);
    }
    return f;
}

static int shim_fclose(FILE *f)
{
    if (fast_ftell_on())
        fpos_remove(f);
    return fclose(f);
}

static size_t shim_fread(void *buf, size_t size, size_t n, FILE *f)
{
    size_t got = fread(buf, size, n, f);
    if (fast_ftell_on()) {
        AcquireSRWLockExclusive(&g_fpos_lock);
        __typeof__(&g_fpos[0]) s = fpos_find(f);
        if (s && s->known) {
            if (got == n)
                s->pos += (long)(got * size);
            else
                s->known = 0;
        }
        ReleaseSRWLockExclusive(&g_fpos_lock);
    }
    return got;
}

static int shim_fseek(FILE *f, long off, int whence)
{
    if (fast_fseek_on() && (whence == SEEK_SET || whence == SEEK_CUR)) {
        long pos = 0, to = -1;
        AcquireSRWLockShared(&g_fpos_lock);
        __typeof__(&g_fpos[0]) s = fpos_find(f);
        if (s && s->known && s->bin) {
            pos = s->pos;
            to = whence == SEEK_SET ? off : pos + off;
        }
        ReleaseSRWLockShared(&g_fpos_lock);
        if (to >= 0) {
            int r = seek_in_buffer(f, pos, to) ? 0 : fseek(f, to, SEEK_SET);
            AcquireSRWLockExclusive(&g_fpos_lock);
            s = fpos_find(f);
            if (s) {
                s->pos = to;
                s->known = r == 0;
            }
            ReleaseSRWLockExclusive(&g_fpos_lock);
            return r;
        }
    }
    int r = fseek(f, off, whence);
    if (fast_ftell_on()) {
        AcquireSRWLockExclusive(&g_fpos_lock);
        __typeof__(&g_fpos[0]) s = fpos_find(f);
        if (s) {
            if (r == 0 && whence == SEEK_SET) {
                s->pos = off;
                s->known = 1;
            } else if (r == 0 && whence == SEEK_CUR && s->known) {
                s->pos += off;
            } else {
                s->known = 0;
            }
        }
        ReleaseSRWLockExclusive(&g_fpos_lock);
    }
    return r;
}

static long shim_ftell(FILE *f)
{
    long r = -1;
    int cached = 0;
    if (fast_ftell_on()) {
        AcquireSRWLockShared(&g_fpos_lock);
        __typeof__(&g_fpos[0]) s = fpos_find(f);
        if (s && s->known) {
            r = s->pos;
            cached = 1;
        }
        ReleaseSRWLockShared(&g_fpos_lock);
    }
    if (!cached) {
        r = ftell(f);
        if (r >= 0 && fast_ftell_on()) {
            AcquireSRWLockExclusive(&g_fpos_lock);
            __typeof__(&g_fpos[0]) s = fpos_find(f);
            if (s) {
                s->pos = r;
                s->known = 1;
            }
            ReleaseSRWLockExclusive(&g_fpos_lock);
        }
    }
    return r;
}

#define MISS_BUCKETS 4096
typedef struct miss { struct miss *next; char path[]; } miss;
static miss *g_miss[MISS_BUCKETS];
static SRWLOCK g_miss_lock = SRWLOCK_INIT;
static int g_miss_on = -1;
static unsigned g_miss_hits;

static unsigned miss_hash(const char *s)
{
    unsigned h = 2166136261u;
    for (; *s; s++)
        h = (h ^ (unsigned char)*s) * 16777619u;
    return h % MISS_BUCKETS;
}

static int miss_known(const char *path)
{
    int hit = 0;
    AcquireSRWLockShared(&g_miss_lock);
    for (miss *m = g_miss[miss_hash(path)]; m && !hit; m = m->next)
        hit = !strcmp(m->path, path);
    ReleaseSRWLockShared(&g_miss_lock);
    return hit;
}

static void miss_add(const char *path)
{
    size_t n = strlen(path) + 1;
    miss *m = malloc(sizeof *m + n);
    if (!m)
        return;
    memcpy(m->path, path, n);
    unsigned h = miss_hash(path);
    AcquireSRWLockExclusive(&g_miss_lock);
    m->next = g_miss[h];
    g_miss[h] = m;
    ReleaseSRWLockExclusive(&g_miss_lock);
}

#define DIR_BUCKETS 64
enum { DIR_LISTED, DIR_NONE, DIR_UNKNOWN };
typedef struct dirl {
    struct dirl *next;
    int state;
    unsigned mask;
    char **slot;
    char key[];
} dirl;
static dirl *g_dirs[DIR_BUCKETS];
static unsigned g_dir_hits;

static void miss_forget(void)
{
    AcquireSRWLockExclusive(&g_miss_lock);
    for (int i = 0; i < MISS_BUCKETS; i++)
        while (g_miss[i]) {
            miss *m = g_miss[i];
            g_miss[i] = m->next;
            free(m);
        }
    for (int i = 0; i < DIR_BUCKETS; i++)
        while (g_dirs[i]) {
            dirl *d = g_dirs[i];
            g_dirs[i] = d->next;
            for (unsigned k = 0; d->slot && k <= d->mask; k++)
                free(d->slot[k]);
            free(d->slot);
            free(d);
        }
    ReleaseSRWLockExclusive(&g_miss_lock);
}

#ifdef _WIN32
#define NAME_CHAR(c) ((char)tolower((unsigned char)(c)))
#else
#define NAME_CHAR(c) (c)
#endif

static unsigned name_hash(const char *s, size_t n)
{
    unsigned h = 2166136261u;
    for (size_t i = 0; i < n; i++)
        h = (h ^ (unsigned char)NAME_CHAR(s[i])) * 16777619u;
    return h;
}

static void dir_put(dirl *d, const char *name)
{
    size_t n = strlen(name);
    char *c = malloc(n + 1);
    if (!c)
        return;
    for (size_t i = 0; i <= n; i++)
        c[i] = NAME_CHAR(name[i]);
    unsigned h = name_hash(c, n) & d->mask;
    while (d->slot[h])
        h = (h + 1) & d->mask;
    d->slot[h] = c;
}

static int dir_grow(char ***names, unsigned *cap, unsigned used)
{
    if (used < *cap)
        return 1;
    char **g = realloc(*names, (*cap ? *cap * 2 : 64) * sizeof **names);
    if (!g)
        return 0;
    *names = g;
    *cap = *cap ? *cap * 2 : 64;
    return 1;
}

static void dir_list(dirl *d, const char *dir, size_t n)
{
    char pat[MAX_PATH + 3];
    unsigned cap = 0, used = 0;
    char **names = NULL;
    d->state = DIR_UNKNOWN;
    memcpy(pat, dir, n);
#ifdef _WIN32
    memcpy(pat + n, "\\*", 3);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileExA(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_PATH_NOT_FOUND || e == ERROR_FILE_NOT_FOUND || e == ERROR_INVALID_NAME)
            d->state = DIR_NONE;
        return;
    }
    do {
        if (!dir_grow(&names, &cap, used) || !(names[used] = strdup(fd.cFileName)))
            break;
        used++;
    } while (FindNextFileA(h, &fd));
    int whole = GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(h);
#else
    pat[n] = 0;
    DIR *dh = opendir(pat);
    if (!dh) {
        if (errno == ENOENT || errno == ENOTDIR)
            d->state = DIR_NONE;
        return;
    }
    int whole = 1;
    errno = 0;
    for (struct dirent *e; (e = readdir(dh)); errno = 0) {
        if (!dir_grow(&names, &cap, used) || !(names[used] = strdup(e->d_name))) {
            whole = 0;
            break;
        }
        used++;
    }
    if (errno)
        whole = 0;
    closedir(dh);
#endif
    unsigned slots = 16;
    while (slots < used * 2)
        slots *= 2;
    if (whole && (d->slot = calloc(slots, sizeof *d->slot))) {
        d->mask = slots - 1;
        d->state = DIR_LISTED;
        for (unsigned i = 0; i < used; i++)
            dir_put(d, names[i]);
    }
    for (unsigned i = 0; i < used; i++)
        free(names[i]);
    free(names);
}

static int dir_has_not(const dirl *d, const char *name, size_t nn)
{
    if (d->state != DIR_LISTED)
        return d->state == DIR_NONE;
    for (unsigned h = name_hash(name, nn) & d->mask; d->slot[h]; h = (h + 1) & d->mask) {
        const char *s = d->slot[h];
        size_t i = 0;
        while (i < nn && s[i] == NAME_CHAR(name[i]))
            i++;
        if (i == nn && !s[i])
            return 0;
    }
    return 1;
}

static int dir_lacks(const char *path)
{
    const char *sep = NULL;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            sep = p;
    if (!sep || !sep[1] || sep - path >= MAX_PATH - 1)
        return 0;
    const char *name = sep + 1;
    size_t nn = strlen(name);
#ifdef _WIN32
    if (name[nn - 1] == '.' || name[nn - 1] == ' ')
        return 0;
    for (const char *p = name; *p; p++)
        if ((unsigned char)*p > 127 || *p == '~' || *p == ':' || *p == '*' || *p == '?')
            return 0;
#endif
    char key[MAX_PATH];
    size_t n = (size_t)(sep - path);
    for (size_t i = 0; i < n; i++)
        key[i] = path[i] == '\\' ? '/' : NAME_CHAR(path[i]);
    key[n] = 0;
    unsigned b = name_hash(key, n) % DIR_BUCKETS;
    AcquireSRWLockShared(&g_miss_lock);
    dirl *d = g_dirs[b];
    while (d && strcmp(d->key, key))
        d = d->next;
    int r = d ? dir_has_not(d, name, nn) : -1;
    ReleaseSRWLockShared(&g_miss_lock);
    if (r >= 0)
        return r;
    d = calloc(1, sizeof *d + n + 1);
    if (!d)
        return 0;
    memcpy(d->key, key, n + 1);
    dir_list(d, path, n);
    AcquireSRWLockExclusive(&g_miss_lock);
    d->next = g_dirs[b];
    g_dirs[b] = d;
    r = dir_has_not(d, name, nn);
    ReleaseSRWLockExclusive(&g_miss_lock);
    return r;
}

static FILE *bundle_fopen(const char *path, const char *mode, int ro)
{
    if (ro && g_miss_on && fastfive_in_bundle(path) && dir_lacks(path)) {
        if (FASTFIVE_DEV && !(++g_dir_hits % 1024))
            fastfive_log("[fopen] %u misses answered from folder listings\n", g_dir_hits);
        errno = ENOENT;
        return NULL;
    }
    return fopen(path, mode);
}

static FILE *shim_fopen_inner(const char *path, const char *mode)
{
    if (g_miss_on < 0) {
        const char *e = fastfive_getenv("FASTFIVE_FILE_MISS_CACHE");
        g_miss_on = !(e && (!*e || *e == '0'));
        fastfive_log("[fopen] FILE_MISS_CACHE=%d\n", g_miss_on);
    }
    const char *asked = path;
    int ro = mode && mode[0] == 'r' && !strchr(mode, '+');
    if (g_miss_on && path) {
        if (!ro && fastfive_in_bundle(path))
            miss_forget();
        else if (ro && miss_known(path)) {
            if (FASTFIVE_DEV && !(++g_miss_hits % 4096))
                fastfive_log("[fopen] %u misses answered from FILE_MISS_CACHE\n", g_miss_hits);
            errno = ENOENT;
            return NULL;
        }
    }
    char redir[MAX_PATH * 2];
    if (savegame_redirect(path, redir, sizeof redir))
        path = redir;
    if (path && path[0] == '.' && (path[1] == '/' || path[1] == '\\') &&
        ((path[2] | 32) >= 'a' && (path[2] | 32) <= 'z') && path[3] == ':' &&
        (path[4] == '\\' || path[4] == '/'))
        path += 2;
#ifndef _WIN32
    else if (path && path[0] == '.' && path[1] == '/' && fastfive_in_bundle(path + 1))
        path += 1;
#endif
    FILE *f = path ? bundle_fopen(path, mode, ro) : fopen(path, mode);
    if (!f && path) {
        for (const char *p = path; p[0] && p[1] && p[2]; p++) {
            char c = p[0];
            if (((c | 32) >= 'a' && (c | 32) <= 'z') && p[1] == ':' && (p[2] == '\\' || p[2] == '/')) {
                if (p != path)
                    f = bundle_fopen(p, mode, ro);
                break;
            }
        }
    }
    if (!f && ro && g_miss_on && asked && fastfive_in_bundle(path))
        miss_add(asked);
    wavmap_note(path, f != NULL);
    if (!FASTFIVE_DEV)
        return f;
    static int trace = -1;
    if (trace < 0) {
        const char *e = fastfive_dbgenv("FASTFIVE_FOPEN_TRACE");
        trace = (e && *e && *e != '0') ? (*e == '2' ? 2 : 1) : 0;
    }
    if (trace == 1)
        fastfive_log("[fopen] %s \"%s\" (%s)\n", f ? "ok  " : "FAIL", path ? path : "(null)",
                mode ? mode : "?");
    else if (trace == 2)
        fmiss_note(path, f != NULL);
    return f;
}

FILE *fastfive_fopen_game(const char *path, const char *mode) { return shim_fopen(path, mode); }

const host_symbol fastfive_host_symbols_win32[] = {
    FN("_pthread_mutex_init", shim_mutex_init),
    FN("_pthread_mutex_lock", shim_mutex_lock),
    FN("_pthread_mutex_unlock", shim_mutex_unlock),
    FN("_pthread_mutex_trylock", shim_mutex_trylock),
    FN("_pthread_mutex_destroy", shim_mutex_destroy),
    FN("_pthread_mutexattr_init", shim_mutexattr_noop),
    FN("_pthread_mutexattr_settype", shim_mutexattr_settype),

    FN("_pthread_cond_init$UNIX2003", shim_cond_init),
    FN("_pthread_cond_destroy", shim_cond_destroy),
    FN("_pthread_cond_signal", shim_cond_signal),
    FN("_pthread_cond_broadcast", shim_cond_broadcast),
    FN("_pthread_cond_wait$UNIX2003", shim_cond_wait),
    FN("_pthread_cond_timedwait$UNIX2003", shim_cond_timedwait),

    FN("_pthread_create", shim_pthread_create),
    FN("_pthread_join$UNIX2003", shim_pthread_join),
    FN("_pthread_self", shim_pthread_self),
    FN("_pthread_detach", shim_pthread_detach),
    FN("_pthread_exit", shim_pthread_exit),
    FN("_pthread_kill", shim_pthread_ret0),
    FN("_pthread_cancel$UNIX2003", shim_pthread_ret0),
    FN("_pthread_setcanceltype$UNIX2003", shim_pthread_ret0),
    FN("_pthread_testcancel$UNIX2003", shim_pthread_testcancel),
    FN("_pthread_setschedparam", shim_pthread_ret0),
    FN("_sched_get_priority_max", shim_sched_prio_max),
    FN("_sched_get_priority_min", shim_sched_prio_min),
    FN("_localtime_r", shim_localtime_r),
    FN("_pthread_getschedparam", shim_pthread_getschedparam),
    FN("_pthread_attr_init", shim_attr_noop),
    FN("_pthread_attr_destroy", shim_attr_noop),
    FN("_pthread_attr_setdetachstate", shim_attr_set1),
    FN("_pthread_attr_setstacksize", shim_attr_set1),

    FN("_sched_yield", shim_sched_yield),
    FN("_nanosleep$UNIX2003", shim_nanosleep),
    FN("_usleep$UNIX2003", shim_usleep),
    FN("_sysctl", shim_sysctl),
    FN("_sysctlbyname", shim_sysctlbyname),
    FN("_chdir", shim_chdir),
    FN("_stat$INODE64", shim_stat),
    FN("__DefaultRuneLocale", &g_rune),
    FN("_wcslen", shim_wcslen),
    FN("_wcscmp", shim_wcscmp),
    FN("_wcscpy", shim_wcscpy),
    FN("_wmemcpy", shim_wmemcpy),
    FN("_wmemmove", shim_wmemmove),
    FN("_wmemchr", shim_wmemchr),
    FN("_wmemcmp", shim_wmemcmp),
    FN("_swprintf", shim_swprintf),
    FN("_opendir$INODE64$UNIX2003", shim_opendir),
    FN("_readdir$INODE64", shim_readdir),
    FN("_closedir$UNIX2003", shim_closedir),
    FN("_TISCopyCurrentKeyboardLayoutInputSource", shim_ret_null),
    FN("_TISGetInputSourceProperty", shim_ret_null),
    FN("_kTISPropertyInputSourceID", &g_tis_keylayout_key),
    FN("_setjmp", fastfive_setjmp),
    FN("__setjmp", fastfive_setjmp),
    FN("_longjmp", fastfive_longjmp),
    FN("_mach_absolute_time", shim_mach_absolute_time),
    FN("_mach_timebase_info", shim_mach_timebase_info),

    FN("_time", shim_time),
    FN("_gettimeofday", fastfive_gettimeofday),
    FN("_gmtime", shim_gmtime),
    FN("_localtime", shim_localtime),

    FN("_fopen$UNIX2003", shim_fopen),
    FN("_fclose", shim_fclose),
    FN("_fread", shim_fread),
    FN("_fwrite$UNIX2003", fwrite),
    FN("_fseek", shim_fseek),
    FN("_ftell", shim_ftell),
    FN("_fflush", fflush),
    FN("_fileno", _fileno),
    FN("_fprintf", fprintf),
    FN("_fputs$UNIX2003", fputs),
    FN("_printf", printf),
    FN("_vprintf", vprintf),
    FN("_puts", puts),
    FN("_putchar", putchar),

    FN("___stderrp", &shim_stderrp),

    {NULL, NULL},
};
