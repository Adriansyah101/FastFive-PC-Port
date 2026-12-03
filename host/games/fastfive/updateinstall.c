#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL_filesystem.h>
#include "compat.h"
#ifndef _WIN32
#include <fcntl.h>
#include <sys/wait.h>
#endif

#include "layout.h"
#include "log.h"
#include "update.h"

#define UPDATE_DIR     "_update_tmp"
#define PATH_CAP       (FASTFIVE_PATH_MAX + 128)
#define EXE_NAME       FASTFIVE_GAME_NAME FASTFIVE_EXE_SUFFIX
#define PATCH_NAME     "fastfive_patch.bin"
#define FAILED_NAME    "failed"

#ifdef _WIN32
#define ARCHIVE_NAME   "update.zip"
#define ARCHIVE_FOLDER "FastFive PC Port Windows x86"
#define SCRIPT_NAME    "update.cmd"
#define ARGS_VARIABLE  L"FASTFIVE_UPDATE_ARGS"
#define COMMAND_MS     60000
#define COMMAND_CAP    1024
static const unsigned char archive_magic[] = {'P', 'K', 3, 4};
#else
#define ARCHIVE_NAME   "update.tar.gz"
#define ARCHIVE_FOLDER "FastFive PC Port Linux x86"
#define PROGRAM_MODE   0755
#define FIRST_FD       3
#define FDS_MAX        4096
static const unsigned char archive_magic[] = {0x1f, 0x8b};
static const char *const kept[] = {FASTFIVE_GAME_NAME ".app", "savegame", FASTFIVE_GAME_NAME ".ini", "shader_cache"};
#endif

int update_archive_ok(const void *data, size_t n)
{
    return n > sizeof archive_magic && !memcmp(data, archive_magic, sizeof archive_magic);
}

static SDL_EnumerationResult SDLCALL remove_entry(void *userdata, const char *dir, const char *name)
{
    char path[PATH_CAP * 2];
    (void)userdata;
    snprintf(path, sizeof path, "%s%s", dir, name);
    if (!SDL_RemovePath(path) && SDL_EnumerateDirectory(path, remove_entry, NULL))
        SDL_RemovePath(path);
    return SDL_ENUM_CONTINUE;
}

void update_clean(const char *exe_dir)
{
    char dir[PATH_CAP];
    snprintf(dir, sizeof dir, "%s" FASTFIVE_SEP UPDATE_DIR, exe_dir);
    if (!SDL_GetPathInfo(dir, NULL))
        return;
    SDL_EnumerateDirectory(dir, remove_entry, NULL);
    SDL_RemovePath(dir);
}

int update_failed(const char *exe_dir)
{
    char path[PATH_CAP + 32];
    snprintf(path, sizeof path, "%s" FASTFIVE_SEP UPDATE_DIR FASTFIVE_SEP FAILED_NAME, exe_dir);
    return fastfive_is_file(path);
}

static int write_file(const char *path, const void *data, size_t n)
{
    FILE *f = fastfive_fopen(path, "wb");
    if (!f)
        return 0;
    int ok = fwrite(data, 1, n, f) == n;
    return !fclose(f) && ok;
}

static int unpacked(const char *dir)
{
    static const char *const needed[] = {EXE_NAME, PATCH_NAME};
    for (size_t i = 0; i < sizeof needed / sizeof *needed; i++) {
        char path[PATH_CAP + 64];
        snprintf(path, sizeof path, "%s" FASTFIVE_SEP ARCHIVE_FOLDER FASTFIVE_SEP "%s", dir, needed[i]);
        if (!fastfive_is_file(path))
            return 0;
    }
    return 1;
}

#ifdef _WIN32
static int wide(const char *s, wchar_t *w, int n)
{
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) != 0;
}

static int system_program(const wchar_t *name, wchar_t *out, size_t n)
{
    static const wchar_t *const dirs[] = {L"Sysnative", L"System32"};
    wchar_t windows[MAX_PATH];
    UINT l = GetSystemWindowsDirectoryW(windows, MAX_PATH);
    if (!l || l >= MAX_PATH)
        return 0;
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        int k = _snwprintf(out, n, L"%ls\\%ls\\%ls", windows, dirs[i], name);
        if (k > 0 && (size_t)k < n && GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
            return 1;
    }
    return 0;
}

static int start_hidden(const wchar_t *program, const wchar_t *args, const wchar_t *dir, PROCESS_INFORMATION *pi)
{
    wchar_t path[MAX_PATH + 64], line[COMMAND_CAP];
    if (!system_program(program, path, sizeof path / sizeof *path))
        return 0;
    int k = _snwprintf(line, COMMAND_CAP, L"\"%ls\" %ls", path, args);
    if (k <= 0 || k >= COMMAND_CAP)
        return 0;
    STARTUPINFOW si = {.cb = sizeof si};
    return CreateProcessW(path, line, NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, NULL, dir, &si, pi);
}

static int run_hidden(const wchar_t *program, const wchar_t *args, const wchar_t *dir)
{
    PROCESS_INFORMATION pi;
    if (!start_hidden(program, args, dir, &pi))
        return 0;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, COMMAND_MS) == WAIT_OBJECT_0)
        GetExitCodeProcess(pi.hProcess, &code);
    else
        TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

static int extract(const char *dir)
{
    wchar_t w[MAX_PATH];
    if (!wide(dir, w, MAX_PATH))
        return 0;
    if (run_hidden(L"tar.exe", L"-xf " ARCHIVE_NAME, w) && unpacked(dir))
        return 1;
    fastfive_log("[update] tar.exe could not unpack the archive; trying PowerShell\n");
    return run_hidden(L"WindowsPowerShell\\v1.0\\powershell.exe",
                      L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '"
                      ARCHIVE_NAME L"' -DestinationPath '.' -Force\"", w) && unpacked(dir);
}

static const wchar_t *own_arguments(void)
{
    const wchar_t *p = GetCommandLineW();
    int quoted = 0;
    for (; *p && (quoted || (*p != L' ' && *p != L'\t')); p++)
        if (*p == L'"')
            quoted = !quoted;
    while (*p == L' ' || *p == L'\t')
        p++;
    return p;
}

int update_install(const char *exe_dir, int argc, char **argv)
{
    static const char script[] =
        "@echo off\r\n"
        "setlocal\r\n"
        "set \"S=%%SystemRoot%%\\System32\"\r\n"
        "set /a N=0\r\n"
        ":wait\r\n"
        "\"%%S%%\\tasklist.exe\" /FI \"PID eq %lu\" /NH 2>nul | \"%%S%%\\find.exe\" \" %lu \" >nul || goto copy\r\n"
        "set /a N+=1\r\n"
        "if %%N%% geq 60 goto fail\r\n"
        "\"%%S%%\\ping.exe\" -n 2 127.0.0.1 >nul\r\n"
        "goto wait\r\n"
        ":copy\r\n"
        "\"%%S%%\\robocopy.exe\" \"" UPDATE_DIR "\\" ARCHIVE_FOLDER "\" . /E /IS /IT /R:10 /W:1"
        " /XD " FASTFIVE_GAME_NAME ".app savegame shader_cache /XF " FASTFIVE_GAME_NAME ".ini >nul\r\n"
        "if errorlevel 8 goto fail\r\n"
        "set \"F=\"\r\n"
        "goto done\r\n"
        ":fail\r\n"
        "set \"F=1\"\r\n"
        ":done\r\n"
        "(\r\n"
        "rmdir /s /q " UPDATE_DIR "\r\n"
        "if defined F mkdir " UPDATE_DIR "\r\n"
        "if defined F type nul > " UPDATE_DIR "\\" FAILED_NAME "\r\n"
        "start \"\" " EXE_NAME " %%FASTFIVE_UPDATE_ARGS%%\r\n"
        "exit\r\n"
        ")\r\n";
    char text[sizeof script + 32], path[PATH_CAP + 32];
    wchar_t w[MAX_PATH];
    (void)argc;
    (void)argv;
    if (exe_dir[0] == '\\' && exe_dir[1] == '\\') {
        fastfive_log("[update] the game is on a network path\n");
        return 0;
    }
    DWORD pid = GetCurrentProcessId();
    int n = snprintf(text, sizeof text, script, pid, pid);
    snprintf(path, sizeof path, "%s\\" UPDATE_DIR "\\" SCRIPT_NAME, exe_dir);
    if (!write_file(path, text, (size_t)n) || !wide(exe_dir, w, MAX_PATH))
        return 0;
    SetEnvironmentVariableW(ARGS_VARIABLE, own_arguments());
    PROCESS_INFORMATION pi;
    if (!start_hidden(L"cmd.exe", L"/d /c " UPDATE_DIR L"\\" SCRIPT_NAME, w, &pi)) {
        fastfive_log("[update] the update script could not be started (%lu)\n", GetLastError());
        return 0;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}
#else
static int extract(const char *dir)
{
    int status = 0;
    pid_t pid = fork();
    if (pid < 0)
        return 0;
    if (!pid) {
        if (!chdir(dir))
            execlp("tar", "tar", "-xzf", ARCHIVE_NAME, (char *)NULL);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    return WIFEXITED(status) && !WEXITSTATUS(status) && unpacked(dir);
}

typedef struct {
    const char *to;
    int top, ok;
} move_context;

static int is_kept(const char *name)
{
    for (size_t i = 0; i < sizeof kept / sizeof *kept; i++)
        if (!strcmp(name, kept[i]))
            return 1;
    return 0;
}

static SDL_EnumerationResult SDLCALL move_entry(void *userdata, const char *dir, const char *name)
{
    move_context *c = userdata;
    char from[PATH_CAP * 2], to[PATH_CAP * 2];
    SDL_PathInfo info;
    if (c->top && is_kept(name))
        return SDL_ENUM_CONTINUE;
    snprintf(from, sizeof from, "%s%s", dir, name);
    snprintf(to, sizeof to, "%s/%s", c->to, name);
    if (!SDL_GetPathInfo(from, &info))
        c->ok = 0;
    else if (info.type == SDL_PATHTYPE_DIRECTORY) {
        move_context in = {to, 0, 1};
        if (!fastfive_mkdir(to) || !SDL_EnumerateDirectory(from, move_entry, &in) || !in.ok)
            c->ok = 0;
    } else {
        if (c->top && !strcmp(name, EXE_NAME) && chmod(from, PROGRAM_MODE))
            c->ok = 0;
        if (!c->ok || !fastfive_replace(from, to))
            c->ok = 0;
    }
    return c->ok ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
}

static int relaunch_at_exit(const char *exe_dir, int argc, char **argv)
{
    static char program[PATH_CAP];
    int ends[2];
    char **args = calloc((size_t)argc + 2, sizeof *args);
    if (!args || pipe2(ends, O_CLOEXEC)) {
        free(args);
        return 0;
    }
    snprintf(program, sizeof program, "%s/" EXE_NAME, exe_dir);
    args[0] = program;
    for (int i = 1; i < argc; i++)
        args[i] = argv[i];
    pid_t pid = fork();
    if (!pid) {
        char c;
        setsid();
        for (int fd = FIRST_FD; fd < FDS_MAX; fd++)
            if (fd != ends[0])
                close(fd);
        while (read(ends[0], &c, 1) < 0 && errno == EINTR)
            ;
        execv(program, args);
        _exit(127);
    }
    close(ends[0]);
    free(args);
    return pid > 0;
}

int update_install(const char *exe_dir, int argc, char **argv)
{
    char from[PATH_CAP];
    move_context c = {exe_dir, 1, 1};
    snprintf(from, sizeof from, "%s/" UPDATE_DIR "/" ARCHIVE_FOLDER, exe_dir);
    if (!SDL_EnumerateDirectory(from, move_entry, &c) || !c.ok) {
        fastfive_log("[update] the new files could not be put in place (%s)\n", strerror(errno));
        return 0;
    }
    update_clean(exe_dir);
    return relaunch_at_exit(exe_dir, argc, argv);
}
#endif

int update_unpack(const char *exe_dir, const void *data, size_t n)
{
    char dir[PATH_CAP], path[PATH_CAP + 32];
    update_clean(exe_dir);
    snprintf(dir, sizeof dir, "%s" FASTFIVE_SEP UPDATE_DIR, exe_dir);
    snprintf(path, sizeof path, "%s" FASTFIVE_SEP ARCHIVE_NAME, dir);
    if (!fastfive_mkdir(dir) || !write_file(path, data, n)) {
        fastfive_log("[update] the archive could not be written (%lu)\n", fastfive_last_error());
        return 0;
    }
    if (extract(dir))
        return 1;
    fastfive_log("[update] the archive could not be unpacked\n");
    return 0;
}
