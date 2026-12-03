#ifdef _WIN32
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>

#include "layout.h"
#include "log.h"
#include "platform.h"
#include "shims.h"

extern char fastfive_reserve_start[], fastfive_reserve_end[];

static int to_wide(const char *s, wchar_t *w, int n)
{
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) != 0;
}

static int to_utf8(const wchar_t *w, char *s, size_t n)
{
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, s, (int)n, NULL, NULL) != 0;
}

int wmain(int argc, wchar_t **argv)
{
    static char *args[64];
    static char text[64][FASTFIVE_PATH_MAX];
    if (argc > 64)
        argc = 64;
    for (int i = 0; i < argc; i++) {
        to_utf8(argv[i], text[i], FASTFIVE_PATH_MAX);
        args[i] = text[i];
    }
    return fastfive_main(argc, args);
}

void fastfive_exe_dir(char *out, size_t n)
{
    wchar_t w[MAX_PATH];
    GetModuleFileNameW(NULL, w, MAX_PATH);
    *wcsrchr(w, L'\\') = 0;
    to_utf8(w, out, n);
}

FILE *fastfive_fopen(const char *path, const char *mode)
{
    wchar_t w[MAX_PATH], m[16];
    return to_wide(path, w, MAX_PATH) && to_wide(mode, m, 16) ? _wfopen(w, m) : NULL;
}

int fastfive_mkdir(const char *path)
{
    wchar_t w[MAX_PATH];
    return to_wide(path, w, MAX_PATH) && (CreateDirectoryW(w, NULL) || GetLastError() == ERROR_ALREADY_EXISTS);
}

int fastfive_remove(const char *path)
{
    wchar_t w[MAX_PATH];
    return to_wide(path, w, MAX_PATH) && DeleteFileW(w);
}

int fastfive_rename(const char *from, const char *to)
{
    wchar_t a[MAX_PATH], b[MAX_PATH];
    return to_wide(from, a, MAX_PATH) && to_wide(to, b, MAX_PATH) && MoveFileW(a, b);
}

int fastfive_replace(const char *from, const char *to)
{
    wchar_t a[MAX_PATH], b[MAX_PATH];
    return to_wide(from, a, MAX_PATH) && to_wide(to, b, MAX_PATH) && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
}

int fastfive_is_file(const char *path)
{
    wchar_t w[MAX_PATH];
    if (!to_wide(path, w, MAX_PATH))
        return 0;
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

int fastfive_full_path(const char *path, char *out, size_t n)
{
    wchar_t w[MAX_PATH], full[MAX_PATH];
    return to_wide(path, w, MAX_PATH) && GetFullPathNameW(w, MAX_PATH, full, NULL) && to_utf8(full, out, n);
}

unsigned long fastfive_last_error(void)
{
    return GetLastError();
}

int fastfive_protect(uint32_t addr, uint32_t size, int prot)
{
    static const DWORD win[] = {PAGE_NOACCESS, PAGE_READONLY, PAGE_READWRITE, PAGE_EXECUTE_READ};
    DWORD old;
    return VirtualProtect((void *)(uintptr_t)addr, size, win[prot], &old) != 0;
}

int fastfive_readable(const void *p, size_t n)
{
    return !IsBadReadPtr(p, n);
}

void fastfive_secure_zero(void *p, size_t n)
{
    SecureZeroMemory(p, n);
}

int fastfive_module_of(uint32_t addr, char *name, size_t n, uint32_t *base)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((const void *)(uintptr_t)addr, &mbi, sizeof mbi) ||
        !GetModuleFileNameA((HMODULE)mbi.AllocationBase, name, (DWORD)n))
        return 0;
    *base = (uint32_t)(uintptr_t)mbi.AllocationBase;
    return 1;
}

uint32_t fastfive_thread_id(void)
{
    return GetCurrentThreadId();
}

static DWORD WINAPI thread_start(void *fn)
{
    ((void (*)(void))fn)();
    return 0;
}

int fastfive_thread_run(void (*fn)(void), int wait)
{
    HANDLE t = CreateThread(NULL, 0, thread_start, (void *)fn, 0, NULL);
    if (!t)
        return 0;
    if (wait)
        WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    return 1;
}

void fastfive_sleep_forever(void)
{
    for (;;)
        Sleep(INFINITE);
}

void fastfive_exit(int code)
{
    ExitProcess((UINT)code);
}

void fastfive_alert(const char *text, int on_top)
{
    static wchar_t w[2048];
    if (!to_wide(text, w, 2048))
        w[0] = 0;
    MessageBoxW(NULL, w, L"" FASTFIVE_GAME_NAME, MB_OK | MB_ICONERROR | (on_top ? MB_TOPMOST | MB_SETFOREGROUND : 0));
}

void fastfive_release_cursor(void)
{
    ClipCursor(NULL);
}

static const char *g_dpi_mode = "system";

const char *fastfive_dpi_mode(void)
{
    return g_dpi_mode;
}

void fastfive_platform_early(void)
{
    const char *da = fastfive_getenv("FASTFIVE_DPI_AWARE");
    if (da && (!*da || *da == '0')) {
        g_dpi_mode = "unaware";
        return;
    }
    HMODULE u32 = GetModuleHandleA("user32.dll");
    BOOL(WINAPI *ctx)(HANDLE) = (BOOL(WINAPI *)(HANDLE))(void *)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
    if (ctx && ctx((HANDLE)(intptr_t)-4)) {
        g_dpi_mode = "permonitorv2";
        return;
    }
    HMODULE shc = LoadLibraryA("shcore.dll");
    HRESULT(WINAPI *pm)(int) = shc ? (HRESULT(WINAPI *)(int))(void *)GetProcAddress(shc, "SetProcessDpiAwareness") : NULL;
    if (pm && pm(2) >= 0) {
        g_dpi_mode = "permonitor";
        return;
    }
    SetProcessDPIAware();
}

void fastfive_platform_log_start(void)
{
    HDC dc = GetDC(NULL);
    fastfive_log("display scale %d%% (DPI awareness: %s%s)\n\n", GetDeviceCaps(dc, LOGPIXELSX) * 100 / 96, g_dpi_mode,
           strcmp(g_dpi_mode, "unaware") ? "" : "; Windows shows this program 100% and enlarges its window");
    ReleaseDC(NULL, dc);
}

static int range_owned_by_exe(uintptr_t lo, uintptr_t hi)
{
    for (uintptr_t a = lo; a < hi;) {
        MEMORY_BASIC_INFORMATION mbi = {0};
        if (!VirtualQuery((void *)a, &mbi, sizeof mbi)) {
            fastfive_log("       VirtualQuery(0x%08x) failed (%lu)\n", (unsigned)a, GetLastError());
            return 0;
        }
        if (mbi.AllocationBase != (void *)FASTFIVE_EXE_BASE || mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE) {
            fastfive_log("       region 0x%08x..0x%08x alloc=0x%08x state=0x%lx type=0x%lx prot=0x%lx\n",
                    (unsigned)(uintptr_t)mbi.BaseAddress,
                    (unsigned)((uintptr_t)mbi.BaseAddress + mbi.RegionSize),
                    (unsigned)(uintptr_t)mbi.AllocationBase, mbi.State, mbi.Type, mbi.Protect);
            return 0;
        }
        a = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    }
    return 1;
}

void fastfive_platform_address_space(fastfive_check_fn check)
{
    check(GetModuleHandleW(NULL) == (HMODULE)FASTFIVE_EXE_BASE, "exe mapped at 0x%08x (want 0x%08x)",
          (unsigned)(uintptr_t)GetModuleHandleW(NULL), FASTFIVE_EXE_BASE);
    check((uintptr_t)fastfive_reserve_start == FASTFIVE_RESERVE_START && (uintptr_t)fastfive_reserve_end == FASTFIVE_RESERVE_END &&
          range_owned_by_exe(FASTFIVE_RESERVE_START, FASTFIVE_RESERVE_END),
          "game range 0x%08x..0x%08x reserved by the exe image", FASTFIVE_RESERVE_START, FASTFIVE_RESERVE_END);
    DWORD dep = 0;
    BOOL perm = FALSE;
    GetProcessDEPPolicy(GetCurrentProcess(), &dep, &perm);
    if (!(dep & PROCESS_DEP_ENABLE)) {
        SetProcessDEPPolicy(PROCESS_DEP_ENABLE);
        GetProcessDEPPolicy(GetCurrentProcess(), &dep, &perm);
    }
    check(dep & PROCESS_DEP_ENABLE, "DEP enabled (stray jumps into the PE header page must fault)");
}
#endif
