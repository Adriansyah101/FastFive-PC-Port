#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#include <GL/gl.h>

#include "log.h"
#include "shims.h"
#include "glenhance.h"
#include "gpuprofile.h"

#define FB_FRAMEBUFFER  0x8D40
#define FB_READ         0x8CA8
#define FB_DRAW         0x8CA9
#define FB_RENDERBUFFER 0x8D41
#define RB_BINDING      0x8CA7
#define ATT_COLOR0      0x8CE0
#define ATT_DEPTH       0x8D00
#define ATT_STENCIL     0x8D20
#define ATT_DEPTH_STENCIL 0x821A
#define FB_COMPLETE     0x8CD5
#define MAX_SAMPLES     0x8D57
#define ANISO           0x84FE
#define ANISO_MAX       0x84FF
#define MSAA_INTEGRATED  2
#define MSAA_DISCRETE    4
#define ANISO_INTEGRATED 4
#define ANISO_DISCRETE   16
#define MSAA_MAX         8
#define ANISO_MAX_LEVEL  16

static struct {
    void(APIENTRY *BindFramebuffer)(GLenum, GLuint);
    void(APIENTRY *GenFramebuffers)(GLsizei, GLuint *);
    void(APIENTRY *DeleteFramebuffers)(GLsizei, const GLuint *);
    void(APIENTRY *GenRenderbuffers)(GLsizei, GLuint *);
    void(APIENTRY *BindRenderbuffer)(GLenum, GLuint);
    void(APIENTRY *DeleteRenderbuffers)(GLsizei, const GLuint *);
    void(APIENTRY *RenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei);
    void(APIENTRY *RenderbufferStorageMultisample)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
    void(APIENTRY *FramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
    void(APIENTRY *FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
    GLenum(APIENTRY *CheckFramebufferStatus)(GLenum);
    void(APIENTRY *BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
    void(APIENTRY *TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
    void(APIENTRY *DeleteTextures)(GLsizei, const GLuint *);
    void(APIENTRY *TexParameteri)(GLenum, GLenum, GLint);
    void(APIENTRY *TexParameterf)(GLenum, GLenum, GLfloat);
} x;

static int g_samples;
static float g_aniso;
static int g_ready;
static int g_fbo_ok, g_aniso_ok, g_reload;
static GLint g_max_samples;
static GLfloat g_max_aniso;

#define NTEX 32768
#define NRB  1024
#define NFB  1024
static uint16_t g_tex_w[NTEX], g_tex_h[NTEX];
static float g_tex_aniso[NTEX];
static GLint g_tex_minf[NTEX];
static struct rb { int w, h; GLenum fmt; GLuint twin; int tw, th; } g_rb[NRB];
static struct fb {
    int color;
    GLuint depth, stencil;
    GLuint shadow, shadow_rb;
    int sw, sh;
    GLuint sdepth;
    int bad;
} g_fb[NFB];

static GLuint g_game_bound;
static int g_twin_bound;

static GLuint bound_tex(void)
{
    GLint t = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &t);
    return (GLuint)t;
}

static void drop_shadow(struct fb *f)
{
    if (f->shadow) {
        x.DeleteFramebuffers(1, &f->shadow);
        x.DeleteRenderbuffers(1, &f->shadow_rb);
    }
    f->shadow = f->shadow_rb = 0;
    f->sw = f->sh = 0;
    f->sdepth = 0;
}

static void drop_twin(GLuint rb)
{
    if (rb < NRB && g_rb[rb].twin) {
        x.DeleteRenderbuffers(1, &g_rb[rb].twin);
        g_rb[rb].twin = 0;
        for (int i = 0; i < NFB; i++)
            if (g_fb[i].shadow && (g_fb[i].depth == rb || g_fb[i].stencil == rb))
                drop_shadow(&g_fb[i]);
    }
}

static GLuint depth_twin(GLuint rb)
{
    struct rb *r = &g_rb[rb];
    if (r->twin && r->tw == r->w && r->th == r->h)
        return r->twin;
    drop_twin(rb);
    GLint was = 0;
    glGetIntegerv(RB_BINDING, &was);
    x.GenRenderbuffers(1, &r->twin);
    x.BindRenderbuffer(FB_RENDERBUFFER, r->twin);
    x.RenderbufferStorageMultisample(FB_RENDERBUFFER, g_samples, r->fmt, r->w, r->h);
    x.BindRenderbuffer(FB_RENDERBUFFER, (GLuint)was);
    r->tw = r->w;
    r->th = r->h;
    return r->twin;
}

static GLuint shadow_of(GLuint id)
{
    if (id >= NFB)
        return 0;
    struct fb *f = &g_fb[id];
    if (f->bad || f->color <= 0 || f->color >= NTEX || !f->depth || f->depth >= NRB)
        return 0;
    int w = g_tex_w[f->color], h = g_tex_h[f->color];
    struct rb *d = &g_rb[f->depth];
    if (!w || w != d->w || h != d->h || !d->fmt)
        return 0;
    if (f->stencil && f->stencil != f->depth)
        return 0;
    GLuint dt = depth_twin(f->depth);
    if (f->shadow && f->sw == w && f->sh == h && f->sdepth == dt)
        return f->shadow;
    drop_shadow(f);
    GLint was = 0;
    glGetIntegerv(RB_BINDING, &was);
    x.GenRenderbuffers(1, &f->shadow_rb);
    x.BindRenderbuffer(FB_RENDERBUFFER, f->shadow_rb);
    x.RenderbufferStorageMultisample(FB_RENDERBUFFER, g_samples, GL_RGBA8, w, h);
    x.BindRenderbuffer(FB_RENDERBUFFER, (GLuint)was);
    x.GenFramebuffers(1, &f->shadow);
    x.BindFramebuffer(FB_FRAMEBUFFER, f->shadow);
    x.FramebufferRenderbuffer(FB_FRAMEBUFFER, ATT_COLOR0, FB_RENDERBUFFER, f->shadow_rb);
    x.FramebufferRenderbuffer(FB_FRAMEBUFFER, ATT_DEPTH, FB_RENDERBUFFER, dt);
    if (f->stencil)
        x.FramebufferRenderbuffer(FB_FRAMEBUFFER, ATT_STENCIL, FB_RENDERBUFFER, dt);
    GLenum st = x.CheckFramebufferStatus(FB_FRAMEBUFFER);
    if (st != FB_COMPLETE) {
        fastfive_log("[msaa] framebuffer %u (%dx%d): the %dx twin is incomplete (0x%x); this one stays without MSAA\n",
               id, w, h, g_samples, st);
        x.BindFramebuffer(FB_FRAMEBUFFER, id);
        drop_shadow(f);
        f->bad = 1;
        return 0;
    }
    f->sw = w;
    f->sh = h;
    f->sdepth = dt;
    int sc = fastfive_gl_scissor_on();
    if (sc)
        glDisable(GL_SCISSOR_TEST);
    x.BindFramebuffer(FB_READ, id);
    x.BindFramebuffer(FB_DRAW, f->shadow);
    x.BlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    if (sc)
        glEnable(GL_SCISSOR_TEST);
    fastfive_log("[msaa] framebuffer %u (%dx%d, depth renderbuffer %u): %dx twin %u\n", id, w, h, f->depth, g_samples, f->shadow);
    return f->shadow;
}

static void resolve(GLuint id)
{
    struct fb *f = &g_fb[id];
    if (!f->shadow)
        return;
    int sc = fastfive_gl_scissor_on();
    if (sc)
        glDisable(GL_SCISSOR_TEST);
    x.BindFramebuffer(FB_READ, f->shadow);
    x.BindFramebuffer(FB_DRAW, id);
    x.BlitFramebuffer(0, 0, f->sw, f->sh, 0, 0, f->sw, f->sh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    if (sc)
        glEnable(GL_SCISSOR_TEST);
}

GLuint fastfive_glx_bind(GLuint game_fb, GLuint screen_fb)
{
    if (g_twin_bound && g_game_bound != game_fb)
        resolve(g_game_bound);
    g_game_bound = game_fb;
    g_twin_bound = 0;
    if (g_samples && game_fb) {
        GLuint s = shadow_of(game_fb);
        if (s) {
            g_twin_bound = 1;
            return s;
        }
    }
    return game_fb ? game_fb : screen_fb;
}

GLuint fastfive_glx_current(GLuint screen_fb)
{
    if (g_twin_bound && g_game_bound < NFB && g_fb[g_game_bound].shadow)
        return g_fb[g_game_bound].shadow;
    return g_game_bound ? g_game_bound : screen_fb;
}

GLuint fastfive_glx_game_name(GLuint real)
{
    if (g_twin_bound && g_game_bound < NFB && real && real == g_fb[g_game_bound].shadow)
        return g_game_bound;
    return real;
}

static void own_bound(void)
{
    if (g_twin_bound) {
        x.BindFramebuffer(FB_FRAMEBUFFER, g_game_bound);
        g_twin_bound = 0;
    }
}

static void APIENTRY wr_FramebufferTexture2D(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint lv)
{
    own_bound();
    x.FramebufferTexture2D(t, a, tt, tex, lv);
    GLuint id = g_game_bound;
    if (id && id < NFB && a == ATT_COLOR0) {
        g_fb[id].color = (tt == GL_TEXTURE_2D && lv == 0 && tex) ? (int)tex : -1;
        if (!tex)
            g_fb[id].color = 0;
        drop_shadow(&g_fb[id]);
        g_fb[id].bad = 0;
    }
}

static void APIENTRY wr_FramebufferRenderbuffer(GLenum t, GLenum a, GLenum rt, GLuint rb)
{
    own_bound();
    x.FramebufferRenderbuffer(t, a, rt, rb);
    GLuint id = g_game_bound;
    if (!id || id >= NFB)
        return;
    struct fb *f = &g_fb[id];
    if (a == ATT_DEPTH || a == ATT_DEPTH_STENCIL)
        f->depth = rb;
    if (a == ATT_STENCIL || a == ATT_DEPTH_STENCIL)
        f->stencil = rb;
    if (a == ATT_COLOR0)
        f->color = rb ? -1 : 0;
    drop_shadow(f);
    f->bad = 0;
}

static void APIENTRY wr_RenderbufferStorage(GLenum t, GLenum fmt, GLsizei w, GLsizei h)
{
    x.RenderbufferStorage(t, fmt, w, h);
    GLint rb = 0;
    glGetIntegerv(RB_BINDING, &rb);
    if (rb > 0 && rb < NRB) {
        g_rb[rb].w = w;
        g_rb[rb].h = h;
        g_rb[rb].fmt = fmt;
    }
}

static void APIENTRY wr_DeleteFramebuffers(GLsizei n, const GLuint *ids)
{
    for (GLsizei i = 0; ids && i < n; i++)
        if (ids[i] && ids[i] < NFB) {
            if (g_game_bound == ids[i]) {
                own_bound();
                g_game_bound = 0;
            }
            drop_shadow(&g_fb[ids[i]]);
            memset(&g_fb[ids[i]], 0, sizeof g_fb[0]);
        }
    x.DeleteFramebuffers(n, ids);
}

static void APIENTRY wr_DeleteRenderbuffers(GLsizei n, const GLuint *ids)
{
    for (GLsizei i = 0; ids && i < n; i++)
        if (ids[i] && ids[i] < NRB) {
            drop_twin(ids[i]);
            memset(&g_rb[ids[i]], 0, sizeof g_rb[0]);
        }
    x.DeleteRenderbuffers(n, ids);
}

static void APIENTRY wr_TexImage2D(GLenum t, GLint lv, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum f,
                                   GLenum ty, const void *p)
{
    x.TexImage2D(t, lv, ifmt, w, h, b, f, ty, p);
    if (t == GL_TEXTURE_2D && lv == 0) {
        GLuint id = bound_tex();
        if (id && id < NTEX) {
            g_tex_w[id] = (uint16_t)(w > 0xffff ? 0 : w);
            g_tex_h[id] = (uint16_t)(h > 0xffff ? 0 : h);
        }
    }
}

static void APIENTRY wr_DeleteTextures(GLsizei n, const GLuint *ids)
{
    for (GLsizei i = 0; ids && i < n; i++)
        if (ids[i] && ids[i] < NTEX) {
            g_tex_w[ids[i]] = g_tex_h[ids[i]] = 0;
            g_tex_aniso[ids[i]] = 0;
            g_tex_minf[ids[i]] = 0;
        }
    x.DeleteTextures(n, ids);
}

static int is_mip(GLint f)
{
    return f == GL_NEAREST_MIPMAP_NEAREST || f == GL_LINEAR_MIPMAP_NEAREST || f == GL_NEAREST_MIPMAP_LINEAR ||
           f == GL_LINEAR_MIPMAP_LINEAR;
}

static float aniso_for(GLenum t, float game)
{
    GLint mf = 0;
    glGetTexParameteriv(t, GL_TEXTURE_MIN_FILTER, &mf);
    if (!is_mip(mf))
        return game;
    return game > g_aniso ? game : g_aniso;
}

static void APIENTRY wr_TexParameterf(GLenum t, GLenum p, GLfloat v)
{
    if (p == ANISO && t == GL_TEXTURE_2D) {
        GLuint id = bound_tex();
        if (id && id < NTEX)
            g_tex_aniso[id] = v;
        if (g_aniso > 1.0f)
            v = aniso_for(t, v);
    }
    x.TexParameterf(t, p, v);
}

static void APIENTRY wr_TexParameteri(GLenum t, GLenum p, GLint v)
{
    if (t != GL_TEXTURE_2D || (p != GL_TEXTURE_MIN_FILTER && p != ANISO)) {
        x.TexParameteri(t, p, v);
        return;
    }
    if (p == ANISO) {
        wr_TexParameterf(t, p, (GLfloat)v);
        return;
    }
    GLuint id = bound_tex();
    if (id && id < NTEX)
        g_tex_minf[id] = v;
    if (g_aniso <= 1.0f) {
        x.TexParameteri(t, p, v);
        return;
    }
    if (v == GL_LINEAR_MIPMAP_NEAREST)
        v = GL_LINEAR_MIPMAP_LINEAR;
    x.TexParameteri(t, p, v);
    float game = id && id < NTEX && g_tex_aniso[id] > 0 ? g_tex_aniso[id] : 1.0f;
    x.TexParameterf(t, ANISO, is_mip(v) && g_aniso > game ? g_aniso : game);
}

static void aniso_resync(void)
{
    if (!g_aniso_ok)
        return;
    GLint was = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &was);
    int n = 0;
    for (GLuint id = 1; id < NTEX; id++) {
        GLint f = g_tex_minf[id];
        if (!is_mip(f))
            continue;
        glBindTexture(GL_TEXTURE_2D, id);
        x.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        g_aniso > 1.0f && f == GL_LINEAR_MIPMAP_NEAREST ? GL_LINEAR_MIPMAP_LINEAR : f);
        float game = g_tex_aniso[id] > 0 ? g_tex_aniso[id] : 1.0f;
        x.TexParameterf(GL_TEXTURE_2D, ANISO, g_aniso > game ? g_aniso : game);
        n++;
    }
    glBindTexture(GL_TEXTURE_2D, (GLuint)was);
    fastfive_log("[aniso] %d mipmapped textures set again\n", n);
}

static void msaa_drop_all(void)
{
    if (g_twin_bound) {
        resolve(g_game_bound);
        x.BindFramebuffer(FB_FRAMEBUFFER, g_game_bound);
        g_twin_bound = 0;
    }
    for (int i = 0; i < NFB; i++) {
        drop_shadow(&g_fb[i]);
        g_fb[i].bad = 0;
    }
    for (GLuint i = 1; i < NRB; i++)
        if (g_rb[i].twin) {
            x.DeleteRenderbuffers(1, &g_rb[i].twin);
            g_rb[i].twin = 0;
        }
}

static int gfx_setting(const char *key, int kind, int integrated, int discrete, char *how, size_t n)
{
    const char *v = fastfive_getenv(key);
    if (v && *v && _stricmp(v, "auto")) {
        snprintf(how, n, "%d", atoi(v));
        return atoi(v);
    }
    int r = kind == FASTFIVE_GPU_INTEGRATED ? integrated : discrete;
    snprintf(how, n, "auto (%d on this %s GPU)", r, fastfive_gpu_profile_name(kind));
    return r;
}

static void settings_apply(int first)
{
    int kind = fastfive_gpu_profile((const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER));
    char how[64];
    int want = gfx_setting("FASTFIVE_MSAA", kind, MSAA_INTEGRATED, MSAA_DISCRETE, how, sizeof how);
    int s = want > MSAA_MAX ? MSAA_MAX : want;
    if (s > g_max_samples)
        s = g_max_samples;
    if (s < 2)
        s = 0;
    if (want > 1)
        fastfive_log("[msaa] MSAA=%s, GPU maximum %d: %s\n", how, g_max_samples,
                     s ? "the game's 3D scene framebuffers get a multisampled twin" : "off (not available)");
    else
        fastfive_log("[msaa] MSAA=%s: off\n", how);
    if (s && s != want)
        fastfive_log("[msaa] using %dx\n", s);
    if (!first && s != g_samples)
        msaa_drop_all();
    g_samples = s;

    int wa = gfx_setting("FASTFIVE_ANISOTROPIC_FILTERING", kind, ANISO_INTEGRATED, ANISO_DISCRETE, how, sizeof how);
    float a = 0;
    if (wa > 1 && g_aniso_ok) {
        a = (float)(wa > ANISO_MAX_LEVEL ? ANISO_MAX_LEVEL : wa);
        if (a > g_max_aniso)
            a = g_max_aniso;
        if (a <= 1.0f)
            a = 0;
        fastfive_log("[aniso] ANISOTROPIC_FILTERING=%s, GPU maximum %g: %s\n", how, g_max_aniso,
                     a > 1.0f ? "mipmapped textures get at least that, trilinear" : "off (not available)");
    } else
        fastfive_log("[aniso] ANISOTROPIC_FILTERING=%s: off (the game's own values)\n", how);
    int changed = a != g_aniso;
    g_aniso = a;
    if (!first && changed)
        aniso_resync();
}

void fastfive_glx_init(void *(*real)(const char *core, const char *ext))
{
    if (g_ready)
        return;
    g_ready = 1;
    x.BindFramebuffer = real("glBindFramebuffer", "glBindFramebufferEXT");
    x.GenFramebuffers = real("glGenFramebuffers", "glGenFramebuffersEXT");
    x.DeleteFramebuffers = real("glDeleteFramebuffers", "glDeleteFramebuffersEXT");
    x.GenRenderbuffers = real("glGenRenderbuffers", "glGenRenderbuffersEXT");
    x.BindRenderbuffer = real("glBindRenderbuffer", "glBindRenderbufferEXT");
    x.DeleteRenderbuffers = real("glDeleteRenderbuffers", "glDeleteRenderbuffersEXT");
    x.RenderbufferStorage = real("glRenderbufferStorage", "glRenderbufferStorageEXT");
    x.RenderbufferStorageMultisample = real("glRenderbufferStorageMultisample", "glRenderbufferStorageMultisampleEXT");
    x.FramebufferRenderbuffer = real("glFramebufferRenderbuffer", "glFramebufferRenderbufferEXT");
    x.FramebufferTexture2D = real("glFramebufferTexture2D", "glFramebufferTexture2DEXT");
    x.CheckFramebufferStatus = real("glCheckFramebufferStatus", "glCheckFramebufferStatusEXT");
    x.BlitFramebuffer = real("glBlitFramebuffer", "glBlitFramebufferEXT");
    x.TexImage2D = real("glTexImage2D", NULL);
    x.DeleteTextures = real("glDeleteTextures", NULL);
    x.TexParameteri = real("glTexParameteri", NULL);
    x.TexParameterf = real("glTexParameterf", NULL);

    g_fbo_ok = x.BindFramebuffer && x.GenFramebuffers && x.DeleteFramebuffers && x.GenRenderbuffers &&
               x.BindRenderbuffer && x.DeleteRenderbuffers && x.RenderbufferStorage &&
               x.RenderbufferStorageMultisample && x.FramebufferRenderbuffer && x.FramebufferTexture2D &&
               x.CheckFramebufferStatus && x.BlitFramebuffer && x.TexImage2D && x.DeleteTextures;
    if (g_fbo_ok)
        glGetIntegerv(MAX_SAMPLES, &g_max_samples);
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    if (x.TexParameteri && x.TexParameterf && ext &&
        (strstr(ext, "GL_EXT_texture_filter_anisotropic") || strstr(ext, "GL_ARB_texture_filter_anisotropic"))) {
        glGetFloatv(ANISO_MAX, &g_max_aniso);
        g_aniso_ok = g_max_aniso > 1.0f;
    }
    settings_apply(1);
}

void fastfive_glx_reload(void)
{
    g_reload = 1;
}

void fastfive_glx_frame(void)
{
    if (g_ready && g_reload) {
        g_reload = 0;
        settings_apply(0);
    }
}

void *fastfive_glx_wrap(const char *name)
{
    if (!g_ready)
        return NULL;
    size_t n = strlen(name);
    char core[64];
    if (n >= sizeof core)
        return NULL;
    memcpy(core, name, n + 1);
    if (n > 3 && !strcmp(core + n - 3, "EXT"))
        core[n - 3] = 0;
    if (g_fbo_ok) {
        if (!strcmp(core, "glFramebufferTexture2D")) return (void *)wr_FramebufferTexture2D;
        if (!strcmp(core, "glFramebufferRenderbuffer")) return (void *)wr_FramebufferRenderbuffer;
        if (!strcmp(core, "glRenderbufferStorage")) return (void *)wr_RenderbufferStorage;
        if (!strcmp(core, "glDeleteFramebuffers")) return (void *)wr_DeleteFramebuffers;
        if (!strcmp(core, "glDeleteRenderbuffers")) return (void *)wr_DeleteRenderbuffers;
        if (!strcmp(core, "glTexImage2D")) return (void *)wr_TexImage2D;
        if (!strcmp(core, "glDeleteTextures")) return (void *)wr_DeleteTextures;
    }
    if (g_aniso_ok) {
        if (!strcmp(core, "glTexParameteri")) return (void *)wr_TexParameteri;
        if (!strcmp(core, "glTexParameterf")) return (void *)wr_TexParameterf;
        if (!strcmp(core, "glDeleteTextures")) return (void *)wr_DeleteTextures;
    }
    return NULL;
}
