#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#include <GL/gl.h>
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include "game.h"
#include "layout.h"
#include "log.h"
#include "shims.h"
#include "glenhance.h"
#include "shadercache.h"
#include "streamvbo.h"

#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_BGR
#define GL_BGR 0x80E0
#endif
#ifdef _WIN32
#define TIMER_HIGH_RES 0x2
#endif
#define CGL_SURFACE_BACKING_SIZE 0x130
#define OP_MOV_EAX_IMM32 0xB8
#define OP_JMP_REL32 0xE9

static SDL_Window *g_window;
static GLboolean g_st_scissor;
static GLboolean g_st_mask[4] = {1, 1, 1, 1};
static GLfloat g_st_clear[4];
static SDL_GLContext g_glctx;
static int g_fullscreen;
static int g_pad_h;
#ifdef _WIN32
static HWND g_cover_hwnd;
#endif
static int g_back_w = 1280, g_back_h = 720;
static unsigned g_frames;
static int g_gl_trace;

static void *gl_real(const char *name);

static void swap_interval_apply(void);

static double g_pace_ms = -1.0;

double fastfive_pace_frame_ms(void)
{
    if (g_pace_ms < 0.0) {
        const char *fm = fastfive_getenv("FASTFIVE_FRAME_MS");
        if (fm && *fm) {
            g_pace_ms = atof(fm);
            if (g_pace_ms < 0.0)
                g_pace_ms = 0.0;
            fastfive_log("[pace] FRAME_MS=%s: %.3f ms a frame\n", fm, g_pace_ms);
            return g_pace_ms;
        }
        const char *fr = fastfive_getenv("FASTFIVE_FRAME_RATE");
        double r = (fr && *fr) ? atof(fr) : 60.0;
        if (fr && *fr && r == 0.0) {
            SDL_DisplayID d = g_window ? SDL_GetDisplayForWindow(g_window) : SDL_GetPrimaryDisplay();
            const SDL_DisplayMode *m = d ? SDL_GetCurrentDisplayMode(d) : NULL;
            r = m && m->refresh_rate > 1.0f ? (double)m->refresh_rate : 60.0;
            fastfive_log("[pace] FRAME_RATE=0: the monitor's %.2f Hz\n", m ? (double)m->refresh_rate : 0.0);
        }
        if (r < 30.0)
            r = 30.0;
        if (r > 240.0)
            r = 240.0;
        g_pace_ms = 1000.0 / r;
        fastfive_log("[pace] %.2f frames/s (%.3f ms a frame)\n", r, g_pace_ms);
    }
    return g_pace_ms;
}

unsigned fastfive_gl_frame_no(void) { return g_frames; }

void *fastfive_gl_window(void) { return g_window; }

int fastfive_gl_is_minimized(void) { return g_window && (SDL_GetWindowFlags(g_window) & SDL_WINDOW_MINIMIZED) != 0; }

static void client_size(int *w, int *h)
{
    *w = *h = 0;
#ifdef _WIN32
    RECT r;
    if (g_cover_hwnd && GetClientRect(g_cover_hwnd, &r) && r.right > 0 && r.bottom > g_pad_h) {
        *w = r.right;
        *h = r.bottom - g_pad_h;
        return;
    }
#endif
    if (g_window && !SDL_GetWindowSizeInPixels(g_window, w, h))
        *w = *h = 0;
    if (*h > g_pad_h)
        *h -= g_pad_h;
}

static struct {
    void(APIENTRY *GenFramebuffers)(GLsizei, GLuint *);
    void(APIENTRY *BindFramebuffer)(GLenum, GLuint);
    void(APIENTRY *DeleteFramebuffers)(GLsizei, const GLuint *);
    void(APIENTRY *GenRenderbuffers)(GLsizei, GLuint *);
    void(APIENTRY *BindRenderbuffer)(GLenum, GLuint);
    void(APIENTRY *DeleteRenderbuffers)(GLsizei, const GLuint *);
    void(APIENTRY *RenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
    void(APIENTRY *FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
    GLenum(APIENTRY *CheckFramebufferStatus)(GLenum);
    void(APIENTRY *BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
} fbf;

#define FB_FRAMEBUFFER  0x8D40
#define FB_READ         0x8CA8
#define FB_DRAW         0x8CA9
#define FB_BINDING      0x8CA6
#define FB_READ_BINDING 0x8CAA
#define FB_RENDERBUFFER 0x8D41
#define FB_DEPTH24_STENCIL8 0x88F0
#define FB_COLOR0       0x8CE0
#define FB_DEPTH        0x8D00
#define FB_STENCIL      0x8D20

static int g_fb_ok;
static GLuint g_fb, g_fb_rb[2];
static int g_fb_w, g_fb_h;
static GLuint g_game_fb;

static void *fb_proc(const char *core, const char *ext)
{
    void *p = gl_real(core);
    return p || !ext ? p : gl_real(ext);
}

static void fb_init(void)
{
    const char *off = fastfive_dbgenv("FASTFIVE_NO_SCREEN_FBO");
    if (off && *off == '1')
        return;
    fbf.GenFramebuffers = fb_proc("glGenFramebuffers", "glGenFramebuffersEXT");
    fbf.BindFramebuffer = fb_proc("glBindFramebuffer", "glBindFramebufferEXT");
    fbf.DeleteFramebuffers = fb_proc("glDeleteFramebuffers", "glDeleteFramebuffersEXT");
    fbf.GenRenderbuffers = fb_proc("glGenRenderbuffers", "glGenRenderbuffersEXT");
    fbf.BindRenderbuffer = fb_proc("glBindRenderbuffer", "glBindRenderbufferEXT");
    fbf.DeleteRenderbuffers = fb_proc("glDeleteRenderbuffers", "glDeleteRenderbuffersEXT");
    fbf.RenderbufferStorage = fb_proc("glRenderbufferStorage", "glRenderbufferStorageEXT");
    fbf.FramebufferRenderbuffer = fb_proc("glFramebufferRenderbuffer", "glFramebufferRenderbufferEXT");
    fbf.CheckFramebufferStatus = fb_proc("glCheckFramebufferStatus", "glCheckFramebufferStatusEXT");
    fbf.BlitFramebuffer = fb_proc("glBlitFramebuffer", "glBlitFramebufferEXT");
    g_fb_ok = fbf.GenFramebuffers && fbf.BindFramebuffer && fbf.GenRenderbuffers && fbf.BindRenderbuffer &&
              fbf.RenderbufferStorage && fbf.FramebufferRenderbuffer && fbf.CheckFramebufferStatus &&
              fbf.BlitFramebuffer && fbf.DeleteFramebuffers && fbf.DeleteRenderbuffers;
    fastfive_log("[gl] screen FBO %s\n", g_fb_ok ? "available" : "not available: drawing straight into the window");
}

static void fb_alloc(int w, int h)
{
    if (!g_fb_ok || w <= 0 || h <= 0 || (g_fb && w == g_fb_w && h == g_fb_h))
        return;
    if (g_fb) {
        fbf.DeleteFramebuffers(1, &g_fb);
        fbf.DeleteRenderbuffers(2, g_fb_rb);
        g_fb = 0;
    }
    fbf.GenFramebuffers(1, &g_fb);
    fbf.GenRenderbuffers(2, g_fb_rb);
    fbf.BindRenderbuffer(FB_RENDERBUFFER, g_fb_rb[0]);
    fbf.RenderbufferStorage(FB_RENDERBUFFER, GL_RGBA8, w, h);
    fbf.BindRenderbuffer(FB_RENDERBUFFER, g_fb_rb[1]);
    fbf.RenderbufferStorage(FB_RENDERBUFFER, FB_DEPTH24_STENCIL8, w, h);
    fbf.BindFramebuffer(FB_FRAMEBUFFER, g_fb);
    fbf.FramebufferRenderbuffer(FB_FRAMEBUFFER, FB_COLOR0, FB_RENDERBUFFER, g_fb_rb[0]);
    fbf.FramebufferRenderbuffer(FB_FRAMEBUFFER, FB_DEPTH, FB_RENDERBUFFER, g_fb_rb[1]);
    fbf.FramebufferRenderbuffer(FB_FRAMEBUFFER, FB_STENCIL, FB_RENDERBUFFER, g_fb_rb[1]);
    GLenum st = fbf.CheckFramebufferStatus(FB_FRAMEBUFFER);
    if (st != 0x8CD5) {
        fastfive_log("[gl] screen FBO %dx%d incomplete (0x%x): drawing straight into the window\n", w, h, st);
        fbf.BindFramebuffer(FB_FRAMEBUFFER, 0);
        fbf.DeleteFramebuffers(1, &g_fb);
        fbf.DeleteRenderbuffers(2, g_fb_rb);
        g_fb = 0;
        g_fb_ok = 0;
        return;
    }
    g_fb_w = w;
    g_fb_h = h;
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glClearColor(g_st_clear[0], g_st_clear[1], g_st_clear[2], g_st_clear[3]);
    if (g_st_scissor)
        glEnable(GL_SCISSOR_TEST);
    fbf.BindFramebuffer(FB_FRAMEBUFFER, fastfive_glx_current(g_fb));
    fastfive_log("[gl] screen FBO %dx%d\n", w, h);
}

static void APIENTRY wr_Enable(GLenum cap)
{
    if (cap == GL_SCISSOR_TEST)
        g_st_scissor = 1;
    glEnable(cap);
}

static void APIENTRY wr_Disable(GLenum cap)
{
    if (cap == GL_SCISSOR_TEST)
        g_st_scissor = 0;
    glDisable(cap);
}

static void APIENTRY wr_ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
    g_st_mask[0] = r;
    g_st_mask[1] = g;
    g_st_mask[2] = b;
    g_st_mask[3] = a;
    glColorMask(r, g, b, a);
}

static void APIENTRY wr_ClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
    g_st_clear[0] = r;
    g_st_clear[1] = g;
    g_st_clear[2] = b;
    g_st_clear[3] = a;
    glClearColor(r, g, b, a);
}

int fastfive_gl_scissor_on(void)
{
    return g_st_scissor;
}

void fastfive_gl_state_movie(void)
{
    g_st_scissor = 0;
    g_st_clear[0] = g_st_clear[1] = g_st_clear[2] = 0;
    g_st_clear[3] = 1;
}

void fastfive_gl_view_rect(int *x, int *y, int *w, int *h, int *gw, int *gh)
{
    int cw, ch;
    client_size(&cw, &ch);
    if (cw <= 0 || ch <= 0) {
        cw = g_back_w;
        ch = g_back_h;
    }
    int sw = g_fb ? g_fb_w : cw, sh = g_fb ? g_fb_h : ch;
    int vw = cw, vh = ch;
    if (sw != cw || sh != ch) {
        if ((long long)cw * sh > (long long)ch * sw)
            vw = (int)(((long long)sw * ch + sh / 2) / sh);
        else
            vh = (int)(((long long)sh * cw + sw / 2) / sw);
    }
    if (x) *x = (cw - vw) / 2;
    if (y) *y = (ch - vh) / 2;
    if (w) *w = vw;
    if (h) *h = vh;
    if (gw) *gw = sw;
    if (gh) *gh = sh;
}

static void fb_present(void)
{
    if (!g_fb)
        return;
    int x, y, w, h, cw, ch;
    client_size(&cw, &ch);
    if (cw <= 0 || ch <= 0) {
        cw = g_fb_w;
        ch = g_fb_h;
    }
    fastfive_gl_view_rect(&x, &y, &w, &h, NULL, NULL);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    fbf.BindFramebuffer(FB_DRAW, 0);
    fbf.BindFramebuffer(FB_READ, g_fb);
    if (w != cw || h != ch) {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glClearColor(g_st_clear[0], g_st_clear[1], g_st_clear[2], g_st_clear[3]);
    }
    ch += g_pad_h;
    fbf.BlitFramebuffer(0, 0, g_fb_w, g_fb_h, x, ch - y - h, x + w, ch - y,
                        GL_COLOR_BUFFER_BIT, (w == g_fb_w && h == g_fb_h) ? GL_NEAREST : GL_LINEAR);
    fbf.BindFramebuffer(FB_FRAMEBUFFER, fastfive_glx_current(g_fb));
    glColorMask(g_st_mask[0], g_st_mask[1], g_st_mask[2], g_st_mask[3]);
    if (g_st_scissor)
        glEnable(GL_SCISSOR_TEST);
}

static void APIENTRY wr_BindFramebuffer(GLenum target, GLuint fb)
{
    g_game_fb = fb;
    if (target == FB_FRAMEBUFFER)
        fbf.BindFramebuffer(target, fastfive_glx_bind(fb, g_fb));
    else
        fbf.BindFramebuffer(target, fb ? fb : g_fb);
}

static void APIENTRY wr_GetIntegerv(GLenum pname, GLint *v)
{
    glGetIntegerv(pname, v);
    if (v && (pname == FB_BINDING || pname == FB_READ_BINDING)) {
        if (g_fb && (GLuint)*v == g_fb)
            *v = 0;
        else
            *v = (GLint)fastfive_glx_game_name((GLuint)*v);
    }
}

static struct {
    void(APIENTRY *CompileShader)(GLuint);
    void(APIENTRY *GetShaderiv)(GLuint, GLenum, GLint *);
    void(APIENTRY *GetShaderInfoLog)(GLuint, GLsizei, GLsizei *, char *);
    void(APIENTRY *GetShaderSource)(GLuint, GLsizei, GLsizei *, char *);
    void(APIENTRY *LinkProgram)(GLuint);
    void(APIENTRY *GetProgramiv)(GLuint, GLenum, GLint *);
    void(APIENTRY *GetProgramInfoLog)(GLuint, GLsizei, GLsizei *, char *);
    void(APIENTRY *ShaderSource)(GLuint, GLsizei, const char *const *, const GLint *);
} shf;
static int g_shader_fail, g_shader_ok;

static void sh_resolve(void)
{
    if (shf.CompileShader)
        return;
    shf.CompileShader = gl_real("glCompileShader");
    shf.GetShaderiv = gl_real("glGetShaderiv");
    shf.GetShaderInfoLog = gl_real("glGetShaderInfoLog");
    shf.GetShaderSource = gl_real("glGetShaderSource");
    shf.LinkProgram = gl_real("glLinkProgram");
    shf.GetProgramiv = gl_real("glGetProgramiv");
    shf.GetProgramInfoLog = gl_real("glGetProgramInfoLog");
    shf.ShaderSource = gl_real("glShaderSource");
}

static void log_lines(const char *tag, const char *text, int max)
{
    int n = 0;
    for (const char *p = text; p && *p && n < max; n++) {
        const char *e = strchr(p, '\n');
        int l = e ? (int)(e - p) : (int)strlen(p);
        fastfive_log("%s %.*s\n", tag, l > 200 ? 200 : l, p);
        p = e ? e + 1 : NULL;
    }
}

static void APIENTRY wr_ShaderSource(GLuint sh, GLsizei count, const char *const *str, const GLint *len)
{
    sh_resolve();
    size_t total = 0;
    for (GLsizei i = 0; i < count; i++)
        total += len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i]);
    char *src = malloc(total + 1), *o = src;
    if (!src) {
        fastfive_sc_source(sh, NULL, 0);
        shf.ShaderSource(sh, count, str, len);
        return;
    }
    for (GLsizei i = 0; i < count; i++) {
        size_t l = len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i]);
        memcpy(o, str[i], l);
        o += l;
    }
    *o = 0;
    int fixed = 0;
    for (char *line = src; line && *line;) {
        char *nl = strchr(line, '\n'), *p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#') {
            char *d = p + 1;
            while (*d == ' ' || *d == '\t')
                d++;
            int k = !strncmp(d, "endif", 5) ? 5 : !strncmp(d, "else", 4) ? 4 : 0;
            if (k) {
                char *q = d + k, *end = nl ? nl : q + strlen(q);
                while (q < end && (*q == ' ' || *q == '\t' || *q == '\r'))
                    q++;
                if (q < end && !(q[0] == '/' && (q[1] == '/' || q[1] == '*'))) {
                    memset(d + k, ' ', (size_t)(end - (d + k)));
                    fixed++;
                }
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    if (fixed) {
        static int logged;
        if (!logged++)
            fastfive_log("[shader] cleaned junk after #endif/#else (Apple's compiler ignored it, NVIDIA's does not)\n");
    }
    int renamed = 0;
    for (char *p = src; (p = strstr(p, "GL_ES")); p += 5) {
        char b = p > src ? p[-1] : ' ', a = p[5];
        int idb = (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') || b == '_';
        int ida = (a >= 'A' && a <= 'Z') || (a >= 'a' && a <= 'z') || (a >= '0' && a <= '9') || a == '_';
        if (!idb && !ida) {
            memcpy(p, "GLES_", 5);
            renamed++;
        }
    }
    if (renamed) {
        static int logged;
        if (!logged++)
            fastfive_log("[shader] renamed the shaders' own GL_ES to GLES_ (a reserved name; Mesa rejects it)\n");
    }
    const char *one = src;
    shf.ShaderSource(sh, 1, &one, NULL);
    fastfive_sc_source(sh, src, (size_t)(o - src));
    free(src);
}

static void APIENTRY wr_CompileShader(GLuint sh)
{
    sh_resolve();
    if (fastfive_sc_compile(sh, shf.CompileShader)) {
        g_shader_ok++;
        return;
    }
    GLint ok = 1;
    shf.GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (ok) {
        g_shader_ok++;
        return;
    }
    if (++g_shader_fail > 400)
        return;
    char log[4096] = "", *src = malloc(65536);
    shf.GetShaderInfoLog(sh, sizeof log, NULL, log);
    fastfive_log("[shader] compile of shader %u FAILED:\n", sh);
    log_lines("[shader]   log:", log, 12);
    if (src) {
        src[0] = 0;
        shf.GetShaderSource(sh, 65536, NULL, src);
        if (g_shader_fail <= 2) log_lines("[shader]   src:", src, 40);
        free(src);
    }
}

static void APIENTRY wr_LinkProgram(GLuint p)
{
    sh_resolve();
    fastfive_sc_link(p, shf.LinkProgram);
    GLint ok = 1;
    shf.GetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok && ++g_shader_fail <= 12) {
        char log[4096] = "";
        shf.GetProgramInfoLog(p, sizeof log, NULL, log);
        fastfive_log("[shader] link of program %u FAILED:\n", p);
        log_lines("[shader]   log:", log, 12);
    }
}

void fastfive_video_start(void)
{
    if (fastfive_dpi_mode())
        SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", fastfive_dpi_mode());
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
#ifdef _WIN32
    SDL_RegisterApp(FASTFIVE_GAME_NAME "Window", 0, NULL);
#endif
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        fastfive_log("[gl] SDL video failed (%s)\n", SDL_GetError());
        fastfive_fatal(10, "The game's window could not be set up (%s).", SDL_GetError());
    }
}

#ifdef _WIN32
static LRESULT CALLBACK pf_wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

static HWND pf_window(void)
{
    const char *own = fastfive_dbgenv("FASTFIVE_SDL_FORMAT");
    if (own && *own == '1')
        return NULL;
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = pf_wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = FASTFIVE_GAME_NAME "Format";
    wc.style = CS_OWNDC;
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "", WS_POPUP, 0, 0, 16, 16, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd)
        return NULL;
    HDC dc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {0};
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    int pf = ChoosePixelFormat(dc, &pfd);
    if (!pf || !SetPixelFormat(dc, pf, &pfd)) {
        fastfive_log("[gl] no pixel format of our own (%lu); SDL chooses\n", GetLastError());
        ReleaseDC(hwnd, dc);
        DestroyWindow(hwnd);
        return NULL;
    }
    if (FASTFIVE_DEV) {
        PIXELFORMATDESCRIPTOR got = {0};
        DescribePixelFormat(dc, pf, sizeof got, &got);
        fastfive_log("[gl] pixel format #%d: swap %s, color %d alpha %d depth %d stencil %d\n", pf,
               (got.dwFlags & PFD_SWAP_COPY) ? "copy" : (got.dwFlags & PFD_SWAP_EXCHANGE) ? "exchange" : "undefined",
               got.cColorBits, got.cAlphaBits, got.cDepthBits, got.cStencilBits);
    }
    ReleaseDC(hwnd, dc);
    return hwnd;
}

static void set_window_icon(void)
{
    HWND hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(g_window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    HINSTANCE inst = GetModuleHandleA(NULL);
    HICON big = (HICON)LoadImageA(inst, MAKEINTRESOURCEA(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                  GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    HICON sml = (HICON)LoadImageA(inst, MAKEINTRESOURCEA(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                  GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (hwnd && big) SendMessageA(hwnd, WM_SETICON, ICON_BIG, (LPARAM)big);
    if (hwnd && sml) SendMessageA(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)sml);
}
#elif defined(FASTFIVE_ICON_FILE)
__asm__(".pushsection .rodata\n"
        "fastfive_icon_ico:\n"
        ".incbin \"" FASTFIVE_ICON_FILE "\"\n"
        "fastfive_icon_ico_end:\n"
        ".popsection\n");
extern const unsigned char fastfive_icon_ico[], fastfive_icon_ico_end[];

static unsigned ico16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t ico32(const unsigned char *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static SDL_Surface *ico_picture(const unsigned char *ico, size_t n, const unsigned char *entry)
{
    uint32_t len = ico32(entry + 8), off = ico32(entry + 12);
    if (off > n || len > n - off || len < 40)
        return NULL;
    const unsigned char *h = ico + off;
    uint32_t hs = ico32(h);
    int w = (int)ico32(h + 4), ht = (int)ico32(h + 8) / 2;
    if (hs < 40 || ico16(h + 14) != 32 || ico32(h + 16) != 0 || w <= 0 || w > 256 || ht != w
        || len - hs < (uint32_t)w * (uint32_t)ht * 4)
        return NULL;
    SDL_Surface *s = SDL_CreateSurface(w, ht, SDL_PIXELFORMAT_ARGB8888);
    if (!s)
        return NULL;
    for (int y = 0; y < ht; y++)
        memcpy((unsigned char *)s->pixels + (size_t)y * s->pitch, h + hs + (size_t)(ht - 1 - y) * w * 4, (size_t)w * 4);
    return s;
}

static void set_window_icon(void)
{
    const unsigned char *ico = fastfive_icon_ico;
    size_t n = (size_t)(fastfive_icon_ico_end - fastfive_icon_ico);
    if (n < 6 || ico16(ico + 2) != 1)
        return;
    unsigned count = ico16(ico + 4);
    SDL_Surface *pic[16];
    int np = 0;
    for (unsigned i = 0; i < count && np < 16 && 6 + 16 * (size_t)(i + 1) <= n; i++) {
        SDL_Surface *s = ico_picture(ico, n, ico + 6 + 16 * i);
        if (s)
            pic[np++] = s;
    }
    if (!np) {
        fastfive_log("[gl] window icon: no picture in the built-in app.ico\n");
        return;
    }
    int big = 0;
    for (int i = 1; i < np; i++)
        if (pic[i]->w > pic[big]->w)
            big = i;
    for (int i = 0; i < np; i++)
        if (i != big) {
            SDL_AddSurfaceAlternateImage(pic[big], pic[i]);
            SDL_DestroySurface(pic[i]);
        }
    if (SDL_SetWindowIcon(g_window, pic[big]))
        fastfive_log("[gl] window icon: %d sizes, largest %dx%d\n", np, pic[big]->w, pic[big]->h);
    else
        fastfive_log("[gl] window icon not set (%s)\n", SDL_GetError());
    SDL_DestroySurface(pic[big]);
}
#endif

static void ensure_gl(void)
{
    if (g_glctx)
        return;
    long rw = 1280, rh = 720;
    int fs = 0;
    fastfive_effective_screen(&rw, &rh, &fs);
    g_back_w = (int)rw;
    g_back_h = (int)rh;
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, FASTFIVE_GAME_TITLE);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, g_back_w);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, g_back_h);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN, true);
#ifdef _WIN32
    HWND format_of = pf_window();
    if (format_of)
        SDL_SetPointerProperty(props, SDL_PROP_WINDOW_CREATE_WIN32_PIXEL_FORMAT_HWND_POINTER, format_of);
#endif
    g_window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
#ifdef _WIN32
    if (format_of)
        DestroyWindow(format_of);
#endif
    if (!g_window) {
        fastfive_log("[gl] window failed (%s)\n", SDL_GetError());
        fastfive_fatal(10, "The game's window could not be made with OpenGL (%s). Updating the graphics driver may help.",
                 SDL_GetError());
    }
    fastfive_log("[gl] window %dx%d\n", g_back_w, g_back_h);
#if defined(_WIN32) || defined(FASTFIVE_ICON_FILE)
    set_window_icon();
#endif
    g_glctx = SDL_GL_CreateContext(g_window);
    if (!g_glctx) {
        fastfive_log("[gl] context failed (%s)\n", SDL_GetError());
        fastfive_fatal(10, "The graphics driver could not start OpenGL for this game (%s). "
                     "Updating the graphics driver may help.", SDL_GetError());
    }
    const char *ver = (const char *)glGetString(GL_VERSION);
    const char *ren = (const char *)glGetString(GL_RENDERER);
    fastfive_log("[gl] GL context ready: GL %s, %s\n", ver ? ver : "?", ren ? ren : "?");
    swap_interval_apply();
    fb_init();
    fastfive_glx_init(fb_proc);
    fastfive_sv_init(fb_proc);
    fastfive_sc_init(fb_proc);
    fb_alloc(g_back_w, g_back_h);
    fastfive_input_set_client_size(g_back_w, g_back_h);
}

void fastfive_gl_make_current_raw(void)
{
    ensure_gl();
    SDL_GL_MakeCurrent(g_window, g_glctx);
}

void fastfive_gl_present_raw(void)
{
    if (g_window) {
        fb_present();
        SDL_GL_SwapWindow(g_window);
    }
}

void fastfive_gl_render_size(int *w, int *h)
{
    if (w) *w = g_back_w;
    if (h) *h = g_back_h;
}

#ifdef _WIN32
#define COVER_PAD_PX 1
static int g_cover, g_restore_x, g_restore_y;

static void cover_monitor(void)
{
    HWND hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(g_window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    MONITORINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    if (!hwnd || !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
        return;
    if (!g_cover) {
        SDL_GetWindowPosition(g_window, &g_restore_x, &g_restore_y);
        SDL_SetWindowBordered(g_window, false);
        g_cover = 1;
    }
    RECT m = mi.rcMonitor, c = {0, 0, 0, 0};
    int mw = m.right - m.left, mh = m.bottom - m.top;
    g_pad_h = COVER_PAD_PX;
    SetWindowPos(hwnd, HWND_NOTOPMOST, m.left, m.top, mw, mh + COVER_PAD_PX, SWP_NOACTIVATE | SWP_FRAMECHANGED);
    SDL_SetWindowSize(g_window, mw, mh + COVER_PAD_PX);
    SDL_SyncWindow(g_window);
    GetClientRect(hwnd, &c);
    if (c.right != mw || c.bottom != mh + COVER_PAD_PX) {
        SetWindowPos(hwnd, HWND_NOTOPMOST, m.left, m.top, mw, mh + COVER_PAD_PX, SWP_NOACTIVATE | SWP_FRAMECHANGED);
        GetClientRect(hwnd, &c);
    }
    g_cover_hwnd = hwnd;
    int sw = 0, sh = 0;
    SDL_GetWindowSizeInPixels(g_window, &sw, &sh);
    fastfive_log("[gl] full screen: %dx%d monitor, client %ldx%ld (SDL %dx%d), %d pixel below the screen, not topmost\n",
                 mw, mh, c.right, c.bottom, sw, sh, COVER_PAD_PX);
}

static void uncover_monitor(void)
{
    if (!g_cover)
        return;
    g_cover = 0;
    g_pad_h = 0;
    g_cover_hwnd = NULL;
    SDL_SetWindowBordered(g_window, true);
    SDL_SetWindowPosition(g_window, g_restore_x, g_restore_y);
    SDL_SyncWindow(g_window);
}
#endif

static void apply_window(void)
{
    if (!g_window)
        return;
    if (g_fullscreen) {
#ifdef _WIN32
        cover_monitor();
#else
        SDL_SetWindowFullscreenMode(g_window, NULL);
        SDL_SetWindowFullscreen(g_window, true);
#endif
    } else {
#ifdef _WIN32
        uncover_monitor();
#endif
        if (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) {
            SDL_SetWindowFullscreen(g_window, false);
            SDL_SyncWindow(g_window);
        }
        SDL_Rect wa = {0, 0, 0, 0};
        int top = 0, left = 0, bottom = 0, right = 0, cw = g_back_w, ch = g_back_h;
        SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(g_window), &wa);
        SDL_GetWindowBordersSize(g_window, &top, &left, &bottom, &right);
        int aw = wa.w - left - right, ah = wa.h - top - bottom;
        if (g_fb && aw > 0 && ah > 0 && (cw > aw || ch > ah)) {
            if ((long long)aw * g_back_h > (long long)ah * g_back_w)
                aw = (int)((long long)ah * g_back_w / g_back_h);
            else
                ah = (int)((long long)aw * g_back_h / g_back_w);
            cw = aw;
            ch = ah;
        }
        int ow = 0, oh = 0;
        SDL_GetWindowSize(g_window, &ow, &oh);
        if (ow != cw || oh != ch)
            SDL_SetWindowSize(g_window, cw, ch);
        int x = 0, y = 0;
        SDL_GetWindowPosition(g_window, &x, &y);
        int nx = x, ny = y;
        if (wa.w > 0 && wa.h > 0) {
            if (nx + cw + right > wa.x + wa.w) nx = wa.x + wa.w - right - cw;
            if (ny + ch + bottom > wa.y + wa.h) ny = wa.y + wa.h - bottom - ch;
            if (nx - left < wa.x) nx = wa.x + left;
            if (ny - top < wa.y) ny = wa.y + top;
        }
        if (nx != x || ny != y)
            SDL_SetWindowPosition(g_window, nx, ny);
    }
    SDL_SyncWindow(g_window);
    fastfive_input_view_changed();
}

void fastfive_gl_display_scale_changed(void)
{
    if (!g_window)
        return;
    int w = 0, h = 0;
    client_size(&w, &h);
    fastfive_log("[gl] display or its scale (%.0f%%) changed: window %dx%d pixels, fitted again\n",
                 SDL_GetWindowDisplayScale(g_window) * 100.0f, w, h);
#ifndef _WIN32
    if (g_fullscreen)
        return;
#endif
    apply_window();
}

void fastfive_gl_set_backing(int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    int changed = w != g_back_w || h != g_back_h;
    g_back_w = w;
    g_back_h = h;
    fastfive_log("[gl] backing size %dx%d\n", w, h);
    if (g_glctx)
        fb_alloc(w, h);
    if (changed || !g_fb)
        apply_window();
    fastfive_input_set_client_size(w, h);
}

void fastfive_gl_set_fullscreen(int on)
{
    on = on ? 1 : 0;
    if (on == g_fullscreen)
        return;
    g_fullscreen = on;
    fastfive_log("[gl] %s\n", on ? "full screen (borderless, scaled)" : "windowed");
    if (!g_fb && on) {
        fastfive_log("[gl] no screen FBO: staying in a window\n");
        g_fullscreen = 0;
    }
    apply_window();
}

int fastfive_gl_is_fullscreen(void) { return g_fullscreen; }

void *fastfive_gl_context_init(void *self, const char *sel, void *format, void *share)
{
    (void)sel;
    (void)format;
    (void)share;
    ensure_gl();
    return self;
}

void *fastfive_gl_make_current(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    ensure_gl();
    if (SDL_GL_GetCurrentContext() != g_glctx)
        SDL_GL_MakeCurrent(g_window, g_glctx);
    return NULL;
}

static void swap_interval_apply(void)
{
    const char *si = fastfive_getenv("FASTFIVE_SWAP_INTERVAL");
    int v = (si && *si) ? atoi(si) : (fastfive_pace_frame_ms() > 0.0 ? 0 : 1);
    if (!SDL_GL_SetSwapInterval(v))
        fastfive_log("[gl] swap interval %d not available (%s)\n", v, SDL_GetError());
}

static int key_on(const char *name)
{
    const char *e = fastfive_getenv(name);
    return !(e && (!*e || *e == '0'));
}

static int g_precise = -1;
static double g_pw_margin = 0.5;
static float g_pw_late[64];
static unsigned g_pw_n;

static void pw_learn(double late)
{
    g_pw_late[g_pw_n++ & 63] = (float)late;
    if (g_pw_n < 16 || (g_pw_n & 15))
        return;
    float s[64];
    unsigned n = g_pw_n < 64 ? g_pw_n : 64;
    memcpy(s, g_pw_late, n * sizeof *s);
    for (unsigned i = 1; i < n; i++) {
        float v = s[i];
        unsigned j = i;
        for (; j > 0 && s[j - 1] > v; j--)
            s[j] = s[j - 1];
        s[j] = v;
    }
    double m = s[n * 9 / 10] + 0.05;
    g_pw_margin = m < 0.05 ? 0.05 : m > 2.0 ? 2.0 : m;
}

static void timer_sleep(double ms)
{
#ifdef _WIN32
    static HANDLE t;
    static int made;
    if (!made) {
        made = 1;
        t = CreateWaitableTimerExW(NULL, NULL, TIMER_HIGH_RES, TIMER_ALL_ACCESS);
        if (!t)
            t = CreateWaitableTimerW(NULL, TRUE, NULL);
    }
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)(ms * 10000.0);
    if (t && SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE)) {
        WaitForSingleObject(t, INFINITE);
        return;
    }
    Sleep((DWORD)ms);
#else
    struct timespec ts = {(time_t)(ms / 1000.0), (long)(fmod(ms, 1000.0) * 1e6)};
    while (nanosleep(&ts, &ts) && errno == EINTR) {
    }
#endif
}

static void wait_until(LONGLONG until, LONGLONG freq)
{
    if (g_precise < 0) {
        g_precise = key_on("FASTFIVE_PRECISE_WAIT");
        fastfive_log("[pace] PRECISE_WAIT=%d\n", g_precise);
    }
    for (;;) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        LONGLONG left = until - now.QuadPart;
        if (left <= 0)
            return;
        double lms = (double)left * 1000.0 / (double)freq;
        if (g_precise) {
            if (lms > g_pw_margin) {
                double want = lms - g_pw_margin;
                timer_sleep(want);
                LARGE_INTEGER woke;
                QueryPerformanceCounter(&woke);
                pw_learn((double)(woke.QuadPart - now.QuadPart) * 1000.0 / (double)freq - want);
            } else
                __builtin_ia32_pause();
        } else if (lms > 1.5)
            Sleep((DWORD)(lms - 1.0));
        else
            Sleep(0);
    }
}

void fastfive_wait_s(double s)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER now;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    wait_until(now.QuadPart + (LONGLONG)(s * (double)f.QuadPart), f.QuadPart);
}

static int g_throttle = -1;
enum { TH_FRONT = 1, TH_BACK, TH_MIN };
static double g_back_ms = 1000.0 / 30.0, g_min_ms = 100.0;

static double fps_key(const char *name, double dflt)
{
    const char *e = fastfive_getenv(name);
    double v = e && *e ? atof(e) : dflt;
    return v < 1.0 ? 1.0 : v > 60.0 ? 60.0 : v;
}

static int throttle_state(void)
{
    if (g_throttle < 0) {
        g_throttle = key_on("FASTFIVE_BACKGROUND_THROTTLE") ? TH_FRONT : 0;
        g_back_ms = 1000.0 / fps_key("FASTFIVE_BACKGROUND_FPS", 30.0);
        g_min_ms = 1000.0 / fps_key("FASTFIVE_MINIMIZED_FPS", 10.0);
        fastfive_log("[pace] BACKGROUND_THROTTLE=%d (%.1f ms behind other windows, %.1f ms minimized)\n", g_throttle != 0, g_back_ms, g_min_ms);
    }
    if (!g_throttle || !g_window)
        return g_throttle;
    SDL_WindowFlags fl = SDL_GetWindowFlags(g_window);
    int st = fl & SDL_WINDOW_MINIMIZED ? TH_MIN : fl & SDL_WINDOW_INPUT_FOCUS ? TH_FRONT : TH_BACK;
    if (st != g_throttle) {
        if (st == TH_MIN || g_throttle == TH_MIN)
            fastfive_timer_period(st != TH_MIN);
        if (FASTFIVE_DEV)
            fastfive_log("[pace] %s (frame %u)\n", st == TH_MIN ? "minimized" : st == TH_BACK ? "behind other windows" : "in front", g_frames);
        g_throttle = st;
    }
    return st;
}

static int key_is(const char *key, const char *name)
{
    return !key || !_stricmp(key, name);
}

void fastfive_live_reload(const char *key)
{
    if (key_is(key, "FRAME_RATE") || key_is(key, "FRAME_MS") || key_is(key, "SWAP_INTERVAL")) {
        g_pace_ms = -1.0;
        fastfive_pace_frame_ms();
        fastfive_timer_repace();
        if (g_window)
            swap_interval_apply();
    }
    if (key_is(key, "BACKGROUND_THROTTLE") || key_is(key, "BACKGROUND_FPS") || key_is(key, "MINIMIZED_FPS")) {
        if (g_throttle == TH_MIN)
            fastfive_timer_period(1);
        g_throttle = -1;
    }
    if (key_is(key, "PRECISE_WAIT"))
        g_precise = -1;
    if (key_is(key, "MSAA") || key_is(key, "ANISOTROPIC_FILTERING") || key_is(key, "GPU_PROFILE"))
        fastfive_glx_reload();
    if (key_is(key, "SHADER_CACHE"))
        fastfive_sc_reload();
}

static void pace(void)
{
    double ms = fastfive_pace_frame_ms();
    int th = throttle_state();
    double floor_ms = th == TH_MIN ? g_min_ms : th == TH_BACK ? g_back_ms : 0.0;
    if (ms < floor_ms)
        ms = floor_ms;
    if (ms <= 0.0)
        return;
    static LARGE_INTEGER f, next;
    LARGE_INTEGER now;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    LONGLONG period = (LONGLONG)(ms * (double)f.QuadPart / 1000.0);
    if (!next.QuadPart || now.QuadPart > next.QuadPart + period * 4)
        next.QuadPart = now.QuadPart;
    if (fastfive_game_pace_free(now.QuadPart < next.QuadPart)) {
        if (now.QuadPart >= next.QuadPart)
            next.QuadPart += period;
        return;
    }
    next.QuadPart += period;
    wait_until(next.QuadPart, f.QuadPart);
}

static volatile LONG g_dump_req;
void fastfive_gl_request_dump(void) { g_dump_req = 1; }

static void dump_frame(unsigned n)
{
    static int want[16], nwant = -1;
    if (nwant < 0) {
        nwant = 0;
        const char *e = fastfive_dbgenv("FASTFIVE_DUMP_FRAME");
        for (const char *p = e; p && *p && nwant < 16;) {
            want[nwant++] = atoi(p);
            p = strchr(p, ',');
            if (p)
                p++;
        }
    }
    int hit = InterlockedExchange(&g_dump_req, 0) != 0;
    for (int i = 0; i < nwant; i++)
        hit |= want[i] == (int)n;
    if (!hit)
        return;
    int w = g_fb ? g_fb_w : g_back_w, h = g_fb ? g_fb_h : g_back_h;
    int row = (w * 3 + 3) & ~3;
    unsigned char *px = malloc((size_t)row * h);
    if (!px)
        return;
    GLint rb = 0;
    glGetIntegerv(FB_READ_BINDING, &rb);
    if (g_fb)
        fbf.BindFramebuffer(FB_READ, g_fb);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, w, h, GL_BGR, GL_UNSIGNED_BYTE, px);
    if (g_fb)
        fbf.BindFramebuffer(FB_READ, (GLuint)rb);
    char exe[MAX_PATH], path[MAX_PATH + 32];
    GetModuleFileNameA(NULL, exe, sizeof exe);
    char *sl = strrchr(exe, FASTFIVE_DIRSEP);
    if (sl)
        sl[1] = 0;
    snprintf(path, sizeof path, "%sframe_%u.bmp", exe, n);
    FILE *f = fopen(path, "wb");
    if (f) {
        uint32_t size = 54 + (uint32_t)row * h;
        unsigned char hdr[54] = {'B', 'M'};
        memcpy(hdr + 2, &size, 4);
        hdr[10] = 54;
        hdr[14] = 40;
        memcpy(hdr + 18, &w, 4);
        memcpy(hdr + 22, &h, 4);
        hdr[26] = 1;
        hdr[28] = 24;
        fwrite(hdr, 1, 54, f);
        fwrite(px, 1, (size_t)row * h, f);
        fclose(f);
        fastfive_log("[gl] frame %u written to %s\n", n, path);
    }
    free(px);
}

static void log_cpu(void)
{
    static ULONGLONG last_t, last_p;
    static unsigned last_f;
    ULONGLONG t = 0, p = 0;
#ifdef _WIN32
    FILETIME c, e, k, u;
    if (GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u))
        t = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
    if (GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
        p = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
#else
    struct timespec ts;
    if (!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts))
        t = (ULONGLONG)ts.tv_sec * 10000000u + (ULONGLONG)ts.tv_nsec / 100u;
    if (!clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts))
        p = (ULONGLONG)ts.tv_sec * 10000000u + (ULONGLONG)ts.tv_nsec / 100u;
#endif
    if (g_frames > last_f)
        fastfive_log("[cpu] frames %u..%u: this thread %.2f ms/frame, process %.2f ms/frame\n", last_f, g_frames,
                (double)(t - last_t) / 10000.0 / (g_frames - last_f), (double)(p - last_p) / 10000.0 / (g_frames - last_f));
    last_t = t;
    last_p = p;
    last_f = g_frames;
}

static void log_rate(void)
{
    static ULONGLONG hist[31];
    static unsigned n;
    static int fast = -1;
    ULONGLONG now = GetTickCount64();
    ULONGLONG prev = n ? hist[(n - 1) % 31] : now;
    if (now - prev > 250)
        fastfive_log("[rate] frame %u took %llu ms (t=%lu)\n", g_frames, now - prev, GetTickCount());
    hist[n % 31] = now;
    n++;
    if (n < 31)
        return;
    int f = now - hist[n % 31] < 30 * 25;
    if (f != fast) {
        fast = f;
        fastfive_log("[rate] from frame %u %s (t=%lu)\n", g_frames, f ? "under 25 ms a frame" : "25 ms a frame or more", GetTickCount());
    }
}

static double g_spike_ms = -1.0;

static void spike_check(LONGLONG start, LONGLONG presented, LONGLONG swapped, LONGLONG end, LONGLONG freq)
{
    static LONGLONG second;
    static int lines, dropped;
    double total = (double)(end - start) * 1000.0 / (double)freq;
    if (total <= g_spike_ms || g_throttle == TH_BACK || g_throttle == TH_MIN)
        return;
    if (end - second >= freq) {
        if (dropped)
            fastfive_log("[spike] %d more in the second before\n", dropped);
        second = end;
        lines = dropped = 0;
    }
    if (++lines > 10) {
        dropped++;
        return;
    }
    const char *state = fastfive_game_state_name();
    fastfive_log("[spike] frame %u: %.1f ms (its work %.1f ms, of it the present %.1f ms)%s%s\n", g_frames, total,
           (double)(swapped - start) * 1000.0 / (double)freq, (double)(swapped - presented) * 1000.0 / (double)freq,
           state && *state ? ", in " : "", state && *state ? state : "");
}

void *fastfive_gl_flush_buffer(void *self, const char *sel, ...)
{
    (void)self;
    (void)sel;
    if (g_window) {
        static LARGE_INTEGER freq, last;
        LARGE_INTEGER t0 = {0}, t1 = {0}, t2;
        if (g_spike_ms < 0.0) {
            const char *e = fastfive_getenv("FASTFIVE_SPIKE_MS");
            g_spike_ms = e && *e ? atof(e) : 0.0;
            QueryPerformanceFrequency(&freq);
            if (g_spike_ms > 0.0)
                fastfive_log("[spike] frames over %.1f ms are logged\n", g_spike_ms);
        }
        if (g_spike_ms > 0.0)
            QueryPerformanceCounter(&t0);
        if (FASTFIVE_DEV)
            dump_frame(g_frames);
        if (g_throttle == TH_MIN)
            glFlush();
        else {
            fb_present();
            SDL_GL_SwapWindow(g_window);
        }
        if (g_spike_ms > 0.0)
            QueryPerformanceCounter(&t1);
        fastfive_game_after_present();
        fastfive_glx_frame();
        pace();
        if (g_spike_ms > 0.0) {
            QueryPerformanceCounter(&t2);
            if (last.QuadPart)
                spike_check(last.QuadPart, t0.QuadPart, t1.QuadPart, t2.QuadPart, freq.QuadPart);
            last = t2;
        }
        if (FASTFIVE_DEV)
            log_rate();
        if (g_frames % 600 == 0) {
            fastfive_log("[gl] presented frame %u (t=%lu ms)\n", g_frames, GetTickCount());
            fastfive_sc_report();
            if (FASTFIVE_DEV)
                log_cpu();
        }
        fastfive_sv_frame(g_frames);
        fastfive_sc_frame();
        g_frames++;
    }
    return NULL;
}

#define FN(mach_name, host_fn) {mach_name, (void *)(host_fn)}

static int cgl_set_parameter(void *ctx, int param, const int *val)
{
    (void)ctx;
    if (param == CGL_SURFACE_BACKING_SIZE && val)
        fastfive_gl_set_backing(val[0], val[1]);
    return 0;
}
static int cgl_enable(void *ctx, int feature) { (void)ctx; (void)feature; return 0; }
static int cgl_lock(void *ctx) { (void)ctx; return 0; }
static int cgl_unlock(void *ctx) { (void)ctx; return 0; }

extern void fastfive_gl_forward(void);
extern void fastfive_gl_lazy(void);

struct glcell {
    void *fn;
    const char *name;
    int tried;
};

static uint8_t *g_gl_thunks;
static size_t g_gl_off;

static void *gl_real(const char *name)
{
#ifdef _WIN32
    HMODULE gl = GetModuleHandleA("opengl32.dll");
    void *p = gl ? (void *)(uintptr_t)GetProcAddress(gl, name) : NULL;
#else
    void *p = NULL;
#endif
    if (!p) {
        p = (void *)(uintptr_t)SDL_GL_GetProcAddress(name);
        if ((uintptr_t)p <= 3 || (intptr_t)p == -1)
            p = NULL;
    }
    return p;
}

void *fastfive_gl_lookup(struct glcell *c)
{
    if (!c->fn && !c->tried) {
        c->tried = 1;
        if ((c->fn = fastfive_glx_wrap(c->name)) != NULL || (c->fn = fastfive_sv_wrap(c->name)) != NULL
            || (c->fn = fastfive_sc_wrap(c->name)) != NULL)
            return c->fn;
        if (!strcmp(c->name, "glBindFramebufferEXT") || !strcmp(c->name, "glBindFramebuffer")) {
            if (g_fb_ok) {
                c->fn = (void *)wr_BindFramebuffer;
                return c->fn;
            }
        } else if (!strcmp(c->name, "glGetIntegerv")) {
            c->fn = (void *)wr_GetIntegerv;
            return c->fn;
        } else if (!strcmp(c->name, "glEnable")) {
            c->fn = (void *)wr_Enable;
            return c->fn;
        } else if (!strcmp(c->name, "glDisable")) {
            c->fn = (void *)wr_Disable;
            return c->fn;
        } else if (!strcmp(c->name, "glColorMask")) {
            c->fn = (void *)wr_ColorMask;
            return c->fn;
        } else if (!strcmp(c->name, "glClearColor")) {
            c->fn = (void *)wr_ClearColor;
            return c->fn;
        } else if (!strcmp(c->name, "glCompileShader")) {
            c->fn = (void *)wr_CompileShader;
            return c->fn;
        } else if (!strcmp(c->name, "glLinkProgram")) {
            c->fn = (void *)wr_LinkProgram;
            return c->fn;
        } else if (!strcmp(c->name, "glShaderSource")) {
            c->fn = (void *)wr_ShaderSource;
            return c->fn;
        }
        c->fn = gl_real(c->name);
        if (!c->fn) {
            char core[64];
            size_t n = strlen(c->name);
            static const char *const sfx[] = {"EXT", "ARB", "APPLE"};
            for (int i = 0; i < 3 && !c->fn; i++) {
                size_t k = strlen(sfx[i]);
                if (n > k && n - k < sizeof core && !strcmp(c->name + n - k, sfx[i])) {
                    memcpy(core, c->name, n - k);
                    core[n - k] = 0;
                    c->fn = gl_real(core);
                }
            }
        }
        if (!c->fn)
            fastfive_log("[gl] unresolved %s -> no-op\n", c->name);
    }
    return c->fn;
}

void *fastfive_gl_resolve(const char *name)
{
    if (!name || strncmp(name, "_gl", 3) != 0)
        return NULL;
    static int once;
    if (!once) {
        once = 1;
        const char *t = fastfive_dbgenv("FASTFIVE_GL_TRACE");
        g_gl_trace = t && *t == '1';
    }
    if (!g_gl_thunks) {
        g_gl_thunks = VirtualAlloc(NULL, 0x20000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!g_gl_thunks)
            return NULL;
    }
    if (g_gl_off + 16 > 0x20000)
        return NULL;
    struct glcell *cell = calloc(1, sizeof *cell);
    if (!cell)
        return NULL;
    cell->name = _strdup(name + 1);
    uint8_t *p = g_gl_thunks + g_gl_off;
    g_gl_off += 16;
    p[0] = OP_MOV_EAX_IMM32;
    memcpy(p + 1, &cell, 4);
    p[5] = OP_JMP_REL32;
    uint32_t rel = (uint32_t)((uintptr_t)fastfive_gl_lazy - (uintptr_t)(p + 10));
    memcpy(p + 6, &rel, 4);
    return p;
}

const host_symbol fastfive_host_symbols_gl[] = {
    FN("_CGLSetParameter", cgl_set_parameter),
    FN("_CGLEnable", cgl_enable),
    FN("_CGLLockContext", cgl_lock),
    FN("_CGLUnlockContext", cgl_unlock),
    {NULL, NULL},
};
