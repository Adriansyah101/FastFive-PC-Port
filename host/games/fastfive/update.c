#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "compat.h"

#include "fastfive.h"
#include "http.h"
#include "log.h"
#include "menuui.h"
#include "p2p.h"
#include "shims.h"
#include "update.h"

#define GITHUB_API       "https://api.github.com/repos/" FASTFIVE_REPO "/releases/latest"
#define DOWNLOAD_PREFIX  "https://github.com/" FASTFIVE_REPO "/releases/download/"
#define AGENT            "FastFive-PC-Port/" FASTFIVE_VERSION
#define TITLE            "Fast Five PC Port Update"
#ifdef _WIN32
#define ASSET_SUFFIX     "-Windows-x86.zip"
#else
#define ASSET_SUFFIX     "-Linux-x86.tar.gz"
#endif

#define CHECK_MS         4000
#define CHECK_BODY_MAX   (1 << 20)
#define DOWNLOAD_MS      15000
#define DOWNLOAD_MAX     (64 << 20)
#define MAIN_PAGE        0x05
#define MENU_STATE       "GS_MenuMain"
#define TITLE_STATE      "GS_MenuMain_Load"

#define BAR_W            460
#define BAR_H            64
#define BAR_EDGE         16
#define BAR_WAIT_MS      30
#define BAR_GROUND       0x20, 0x20, 0x20
#define BAR_EMPTY        0x50, 0x50, 0x50
#define BAR_FULL         0xe0, 0x8a, 0x1e

enum { CHECK_IDLE, CHECK_RUNNING, CHECK_FOUND, CHECK_DONE };
enum { BUTTON_LATER, BUTTON_NOW };

static char g_exe_dir[FASTFIVE_PATH_MAX];
static int g_argc;
static char **g_argv;
static volatile LONG g_check;
static update_release g_release;

static struct {
    http_body body;
    volatile long got, cancel, done;
    int status;
} g_dl;

static SDL_WindowID g_bar_id;

static const char *check_url(void)
{
    return FASTFIVE_DEV ? fastfive_dbgenv("FASTFIVE_UPDATE_URL") : GITHUB_API;
}

static int trusted(const char *url)
{
    return FASTFIVE_DEV || !strncmp(url, DOWNLOAD_PREFIX, strlen(DOWNLOAD_PREFIX));
}

static DWORD WINAPI check_thread(LPVOID arg)
{
    const http_options o = {AGENT, CHECK_MS, CHECK_MS};
    http_body b = {.max = CHECK_BODY_MAX};
    int status = http_load() ? http_do("GET", check_url(), NULL, &b, &o) : -1, found = 0;
    (void)arg;
    if (status == HTTP_OK && b.buf)
        found = update_parse(b.buf, ASSET_SUFFIX, &g_release) && update_newer(g_release.tag, FASTFIVE_VERSION)
            && trusted(g_release.url);
    if (status == HTTP_OK)
        fastfive_log("[update] this is " FASTFIVE_VERSION ", latest release %s: %s\n",
                     g_release.tag[0] ? g_release.tag : "unknown", found ? "update offered" : "no update");
    else
        fastfive_log("[update] no answer about the latest release (%d)\n", status);
    free(b.buf);
    InterlockedExchange(&g_check, found ? CHECK_FOUND : CHECK_DONE);
    return 0;
}

static void start_check(void)
{
    if (!check_url())
        return;
    g_check = CHECK_RUNNING;
    HANDLE t = CreateThread(NULL, 0, check_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    else
        InterlockedExchange(&g_check, CHECK_DONE);
}

static void show_error(const char *text)
{
    fastfive_release_cursor();
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, TITLE, text, fastfive_gl_window());
}

static void not_installed(const char *why)
{
    char text[256];
    fastfive_log("[update] not installed: %s\n", why);
    snprintf(text, sizeof text, "The update was not installed: %s.\n\nThe game goes on with version " FASTFIVE_VERSION ".", why);
    update_clean(g_exe_dir);
    show_error(text);
}

static int wanted(void)
{
    static const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, BUTTON_LATER, "Later"},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, BUTTON_NOW, "Update Now"},
    };
    char text[UPDATE_NOTES_BUF + 256];
    int button = BUTTON_LATER;
    snprintf(text, sizeof text,
             "A newer version of this port is available.\n\n"
             "Current version: " FASTFIVE_VERSION "\nNew version: %s\n\nWhat's New:\n%s\n\n"
             "Download and install the update now?", g_release.tag, g_release.notes);
    const char *answer = fastfive_dbgenv("FASTFIVE_UPDATE_ANSWER");
    if (answer && *answer) {
        fastfive_log("[update] prompt, answered by the test:\n%s\n", text);
        return *answer == '1';
    }
    const SDL_MessageBoxData box = {SDL_MESSAGEBOX_INFORMATION, fastfive_gl_window(), TITLE, text,
                                    sizeof buttons / sizeof *buttons, buttons, NULL};
    fastfive_release_cursor();
    if (!SDL_ShowMessageBox(&box, &button))
        fastfive_log("[update] the message box could not be shown (%s)\n", SDL_GetError());
    fastfive_log("[update] %s\n", button == BUTTON_NOW ? "Update Now" : "Later");
    return button == BUTTON_NOW;
}

static DWORD WINAPI download_thread(LPVOID arg)
{
    const http_options o = {AGENT, DOWNLOAD_MS, 0};
    (void)arg;
    g_dl.status = http_do("GET", g_release.url, NULL, &g_dl.body, &o);
    InterlockedExchange(&g_dl.done, 1);
    return 0;
}

static bool SDLCALL bar_events(void *userdata, SDL_Event *e)
{
    (void)userdata;
    switch (e->type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        return false;
    default:
        break;
    }
    if (e->type < SDL_EVENT_WINDOW_FIRST || e->type > SDL_EVENT_WINDOW_LAST || e->window.windowID != g_bar_id)
        return true;
    if (e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
        InterlockedExchange(&g_dl.cancel, 1);
    return false;
}

static void bar_draw(SDL_Window *w, long got, long size)
{
    char title[96];
    int percent = size > 0 ? (int)((double)got * 100.0 / (double)size) : 0;
    snprintf(title, sizeof title, "Downloading %s: %d%%", g_release.tag, percent > 100 ? 100 : percent);
    SDL_SetWindowTitle(w, title);
    SDL_Surface *s = SDL_GetWindowSurface(w);
    if (!s)
        return;
    SDL_Rect bar = {BAR_EDGE, BAR_EDGE, s->w - 2 * BAR_EDGE, s->h - 2 * BAR_EDGE};
    SDL_FillSurfaceRect(s, NULL, SDL_MapSurfaceRGB(s, BAR_GROUND));
    SDL_FillSurfaceRect(s, &bar, SDL_MapSurfaceRGB(s, BAR_EMPTY));
    bar.w = bar.w * (percent > 100 ? 100 : percent) / 100;
    SDL_FillSurfaceRect(s, &bar, SDL_MapSurfaceRGB(s, BAR_FULL));
    SDL_UpdateWindowSurface(w);
}

static int download(void)
{
    memset(&g_dl, 0, sizeof g_dl);
    g_dl.body.max = DOWNLOAD_MAX;
    g_dl.body.got = &g_dl.got;
    g_dl.body.cancel = &g_dl.cancel;
    HANDLE t = CreateThread(NULL, 0, download_thread, NULL, 0, NULL);
    if (!t)
        return 0;
    SDL_Window *game = SDL_GL_GetCurrentWindow();
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    SDL_Window *w = SDL_CreateWindow(TITLE, BAR_W, BAR_H, SDL_WINDOW_ALWAYS_ON_TOP);
    g_bar_id = w ? SDL_GetWindowID(w) : 0;
    SDL_SetEventFilter(bar_events, NULL);
    while (!g_dl.done) {
        SDL_PumpEvents();
        if (w)
            bar_draw(w, g_dl.got, g_release.size);
        SDL_Delay(BAR_WAIT_MS);
    }
    SDL_DestroyWindow(w);
    SDL_PumpEvents();
    SDL_SetEventFilter(NULL, NULL);
    if (context)
        SDL_GL_MakeCurrent(game, context);
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    fastfive_log("[update] download: HTTP %d, %d of %ld bytes%s\n", g_dl.status, g_dl.body.len, g_release.size,
                 g_dl.cancel ? ", cancelled" : "");
    return 1;
}

static int installed(void)
{
    int ok = 0;
    if (!download() || g_dl.status != HTTP_OK || !g_dl.body.len || (g_release.size > 0 && g_dl.body.len != g_release.size)) {
        if (g_dl.cancel)
            fastfive_log("[update] the player closed the download\n");
        else
            not_installed("the download failed");
    } else if (!update_archive_ok(g_dl.body.buf, (size_t)g_dl.body.len))
        not_installed("the downloaded file is not a release archive");
    else if (!update_unpack(g_exe_dir, g_dl.body.buf, (size_t)g_dl.body.len))
        not_installed("the archive could not be unpacked into the game's folder");
    else if (!(ok = update_install(g_exe_dir, g_argc, g_argv)))
        not_installed("the new files could not be put in place");
    free(g_dl.body.buf);
    g_dl.body.buf = NULL;
    if (ok)
        fastfive_log("[update] %s is ready; the game closes and starts again\n", g_release.tag);
    return ok;
}

static int offer(void)
{
    if (g_check != CHECK_FOUND)
        return 0;
    g_check = CHECK_DONE;
    return wanted() && installed();
}

void fastfive_update_start(int argc, char **argv, const char *exe_dir)
{
    g_argc = argc;
    g_argv = argv;
    snprintf(g_exe_dir, sizeof g_exe_dir, "%s", exe_dir);
    if (update_failed(exe_dir))
        not_installed("the new files could not be put in place");
    else
        start_check();
}

void fastfive_update_before_run(void)
{
    if (!offer())
        return;
    log_close();
    fastfive_exit(0);
}

static int at_rest(const char *state_name, int loading)
{
    if (!strcmp(state_name, TITLE_STATE))
        return !loading;
    void *ui = strcmp(state_name, MENU_STATE) ? NULL : mu_ui();
    return ui && mu_top_page(ui) == MAIN_PAGE;
}

void fastfive_update_between_frames(const char *state_name, int loading)
{
    if (g_check != CHECK_FOUND || p2p_state(NULL) != P2P_IDLE || !at_rest(state_name, loading) || !offer())
        return;
    fastfive_app_close();
    log_close();
    fastfive_exit(0);
}
