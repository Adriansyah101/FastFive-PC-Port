#ifdef _WIN32
#include <wchar.h>
#include <windows.h>
#include <dbghelp.h>

#include "layout.h"
#include "log.h"

#define MDMP_SIGNATURE 0x504d444du

typedef BOOL(WINAPI *minidump_fn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                  PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

enum { DUMP_WAIT_MS = 20000 };

static wchar_t dump_path[MAX_PATH];
static EXCEPTION_POINTERS *volatile crash_ep;
static volatile DWORD crash_tid, writer_tid;
static HANDLE dump_file = INVALID_HANDLE_VALUE;
static const char *volatile dump_err;

void fastfive_dump_arm(const char *path)
{
    MultiByteToWideChar(CP_UTF8, 0, path, -1, dump_path, MAX_PATH - 1);
}

void fastfive_dump_note(struct _EXCEPTION_POINTERS *ep)
{
    if (!InterlockedCompareExchangePointer((void *volatile *)&crash_ep, ep, NULL))
        crash_tid = GetCurrentThreadId();
}

int fastfive_dump_is_writer(void)
{
    return writer_tid && writer_tid == GetCurrentThreadId();
}

static void scrub_memory(unsigned char *d, DWORD n)
{
    const MINIDUMP_HEADER *h = (const MINIDUMP_HEADER *)d;
    if (n < sizeof *h || h->Signature != MDMP_SIGNATURE || h->StreamDirectoryRva > n ||
        h->NumberOfStreams > (n - h->StreamDirectoryRva) / sizeof(MINIDUMP_DIRECTORY))
        return;
    const MINIDUMP_DIRECTORY *dir = (const MINIDUMP_DIRECTORY *)(d + h->StreamDirectoryRva);
    for (ULONG i = 0; i < h->NumberOfStreams; i++) {
        DWORD rva = dir[i].Location.Rva;
        if (dir[i].StreamType != MemoryListStream || rva > n - 4)
            continue;
        ULONG cnt = *(const ULONG *)(d + rva);
        if (cnt > (n - rva - 4) / sizeof(MINIDUMP_MEMORY_DESCRIPTOR))
            continue;
        const MINIDUMP_MEMORY_DESCRIPTOR *m = (const MINIDUMP_MEMORY_DESCRIPTOR *)(d + rva + 4);
        for (ULONG j = 0; j < cnt; j++)
            if (m[j].Memory.Rva <= n && m[j].Memory.DataSize <= n - m[j].Memory.Rva)
                log_scrub_names(d + m[j].Memory.Rva, m[j].Memory.DataSize);
    }
}

static int scrub_file(HANDLE f)
{
    int ok = 0;
    DWORD n = GetFileSize(f, NULL);
    HANDLE map = n && n != INVALID_FILE_SIZE ? CreateFileMappingW(f, NULL, PAGE_READWRITE, 0, 0, NULL) : NULL;
    unsigned char *d = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0) : NULL;
    if (d) {
        log_scrub_bytes(d, n);
        scrub_memory(d, n);
        ok = UnmapViewOfFile(d);
    }
    if (map)
        CloseHandle(map);
    return ok;
}

static DWORD WINAPI dump_thread(void *unused)
{
    (void)unused;
    writer_tid = GetCurrentThreadId();
    HMODULE lib = LoadLibraryExW(L"dbghelp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    minidump_fn write = lib ? (minidump_fn)(void *)GetProcAddress(lib, "MiniDumpWriteDump") : NULL;
    if (!write) {
        dump_err = "no dbghelp";
        return 0;
    }
    dump_file = CreateFileW(dump_path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (dump_file == INVALID_HANDLE_VALUE) {
        dump_err = "cannot create the file";
        return 0;
    }
    MINIDUMP_EXCEPTION_INFORMATION ex = {crash_tid, crash_ep, FALSE};
    MINIDUMP_TYPE type = MiniDumpNormal | MiniDumpFilterModulePaths;
    if (!write(GetCurrentProcess(), GetCurrentProcessId(), dump_file, type, crash_ep ? &ex : NULL, NULL, NULL))
        dump_err = "MiniDumpWriteDump failed";
    else if (!scrub_file(dump_file))
        dump_err = "cannot clean the file";
    return 0;
}

int fastfive_dump_write(void)
{
    if (!dump_path[0])
        return 0;
    dump_err = NULL;
    HANDLE t = CreateThread(NULL, 0, dump_thread, NULL, 0, NULL);
    if (!t)
        dump_err = "no thread";
    else {
        if (WaitForSingleObject(t, DUMP_WAIT_MS) != WAIT_OBJECT_0) {
            TerminateThread(t, 0);
            dump_err = "timed out";
        }
        CloseHandle(t);
    }
    if (dump_file != INVALID_HANDLE_VALUE) {
        CloseHandle(dump_file);
        dump_file = INVALID_HANDLE_VALUE;
    }
    if (dump_err) {
        DeleteFileW(dump_path);
        fastfive_log("[crash] no dump: %s\n", dump_err);
        return 0;
    }
    fastfive_log("[crash] wrote cache\\" FASTFIVE_GAME_NAME ".dmp\n");
    return 1;
}
#endif
