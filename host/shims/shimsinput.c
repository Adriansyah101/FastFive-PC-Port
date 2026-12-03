#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "log.h"
#include "p2p.h"
#include "shims.h"

typedef void *(*msg_t)(void *self, const char *sel, ...);

extern void *fastfive_objc_last_eaglview;
void *fastfive_fnd_first_responder(void);
void *fastfive_fnd_content_view(void);
void *fastfive_make_nskey(unsigned keycode, unsigned mods, unsigned ch);
void fastfive_window_event(const char *sel);

static int g_trace = -1;
static int g_client_w = 1280, g_client_h = 720;
static int g_cursor_hidden;
static int g_mouse_inside;
static int g_buttons;
static int g_alt_enter;

static int trace(void)
{
    if (g_trace < 0) {
        const char *e = fastfive_dbgenv("FASTFIVE_INPUT_TRACE");
        g_trace = e && *e == '1';
    }
    return g_trace;
}

void fastfive_input_set_client_size(int w, int h)
{
    if (w > 0 && h > 0) {
        g_client_w = w;
        g_client_h = h;
    }
}

void fastfive_input_view_changed(void) {}

static int show_os_cursor(void)
{
    static int v = -1;
    if (v < 0) {
        const char *sc = fastfive_getenv("FASTFIVE_SHOW_CURSOR");
        v = sc && *sc == '1';
    }
    return v;
}

void fastfive_input_set_cursor_hidden(int hidden)
{
    g_cursor_hidden = hidden;
    if (show_os_cursor())
        return;
    if (hidden)
        SDL_HideCursor();
    else
        SDL_ShowCursor();
}

enum { EV_KEYDOWN, EV_KEYUP, EV_MOVE, EV_DRAG, EV_DOWN, EV_UP, EV_ENTER, EV_EXIT };
static const char *const ev_sel[] = {"keyDown:", "keyUp:", "mouseMoved:", "mouseDragged:", "mouseDown:",
                                     "mouseUp:", "mouseEntered:", "mouseExited:"};

#define QN 256
static struct ev { int kind; float x, y; unsigned keycode, mods, ch; } g_q[QN];
static int g_qh, g_qt;

static void push(int kind, float x, float y, unsigned keycode, unsigned mods, unsigned ch)
{
    int n = (g_qt + 1) % QN;
    if (n == g_qh)
        return;
    if (kind == EV_MOVE || kind == EV_DRAG) {
        int last = (g_qt + QN - 1) % QN;
        if (g_qt != g_qh && g_q[last].kind == kind) {
            g_q[last].x = x;
            g_q[last].y = y;
            return;
        }
    }
    g_q[g_qt] = (struct ev){kind, x, y, keycode, mods, ch};
    g_qt = n;
}

static float g_ptr_x, g_ptr_y;

static int game_height(void)
{
    int vx, vy, vw, vh, gw, gh;
    fastfive_gl_view_rect(&vx, &vy, &vw, &vh, &gw, &gh);
    return vw > 0 && vh > 0 ? gh : g_client_h;
}

static void to_game(float cx, float cy, float *x, float *y)
{
    int vx, vy, vw, vh, gw, gh;
    fastfive_gl_view_rect(&vx, &vy, &vw, &vh, &gw, &gh);
    if (vw <= 0 || vh <= 0) {
        vw = gw = g_client_w;
        vh = gh = g_client_h;
        vx = vy = 0;
    }
    float fx = (float)((int)cx - vx) * gw / vw, fy = (float)((int)cy - vy) * gh / vh;
    if (fx < 0) fx = 0;
    if (fy < 0) fy = 0;
    if (fx > gw - 1) fx = (float)(gw - 1);
    if (fy > gh - 1) fy = (float)(gh - 1);
    g_ptr_x = fx;
    g_ptr_y = fy;
    *x = fx;
    *y = (float)gh - fy;
}

#define NO_KEY 0xFFFFu

static SDL_Scancode keypad_as_arrows(SDL_Scancode sc)
{
    if (SDL_GetModState() & SDL_KMOD_NUM)
        return sc;
    switch (sc) {
    case SDL_SCANCODE_KP_8: return SDL_SCANCODE_UP;
    case SDL_SCANCODE_KP_2: return SDL_SCANCODE_DOWN;
    case SDL_SCANCODE_KP_4: return SDL_SCANCODE_LEFT;
    case SDL_SCANCODE_KP_6: return SDL_SCANCODE_RIGHT;
    case SDL_SCANCODE_KP_7: return SDL_SCANCODE_HOME;
    case SDL_SCANCODE_KP_1: return SDL_SCANCODE_END;
    case SDL_SCANCODE_KP_9: return SDL_SCANCODE_PAGEUP;
    case SDL_SCANCODE_KP_3: return SDL_SCANCODE_PAGEDOWN;
    case SDL_SCANCODE_KP_0: return SDL_SCANCODE_INSERT;
    case SDL_SCANCODE_KP_PERIOD: return SDL_SCANCODE_DELETE;
    case SDL_SCANCODE_KP_5: return SDL_SCANCODE_UNKNOWN;
    default: return sc;
    }
}

static unsigned key_to_mac(SDL_Scancode sc)
{
    static const unsigned char letters[26] = {
        0x00, 0x0B, 0x08, 0x02, 0x0E, 0x03, 0x05, 0x04, 0x22, 0x26, 0x28, 0x25, 0x2E,
        0x2D, 0x1F, 0x23, 0x0C, 0x0F, 0x01, 0x11, 0x20, 0x09, 0x0D, 0x07, 0x10, 0x06};
    static const struct { char ch; unsigned char mac; } punct[] = {
        {'-', 0x1B}, {'=', 0x18}, {'[', 0x21}, {']', 0x1E}, {'\\', 0x2A}, {';', 0x29},
        {'\'', 0x27}, {',', 0x2B}, {'.', 0x2F}, {'/', 0x2C}, {'`', 0x32},
    };
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_0) {
        static const unsigned char digits[10] = {0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1A, 0x1C, 0x19, 0x1D};
        return digits[sc - SDL_SCANCODE_1];
    }
    int typing = (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) || (sc >= SDL_SCANCODE_MINUS && sc <= SDL_SCANCODE_SLASH) ||
                 sc == SDL_SCANCODE_NONUSBACKSLASH;
    if (typing) {
        SDL_Keycode k = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
        if (k >= 'a' && k <= 'z')
            return letters[k - 'a'];
        for (unsigned i = 0; i < sizeof punct / sizeof punct[0]; i++)
            if (k == (SDL_Keycode)punct[i].ch)
                return punct[i].mac;
        if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z)
            return letters[sc - SDL_SCANCODE_A];
    }
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_0) {
        static const unsigned char pad[10] = {0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5B, 0x5C, 0x52};
        return pad[sc - SDL_SCANCODE_KP_1];
    }
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) {
        static const unsigned char fkeys[12] = {0x7A, 0x78, 0x63, 0x76, 0x60, 0x61, 0x62, 0x64, 0x65, 0x6D, 0x67, 0x6F};
        return fkeys[sc - SDL_SCANCODE_F1];
    }
    switch (sc) {
    case SDL_SCANCODE_RETURN: return 0x24;
    case SDL_SCANCODE_KP_ENTER: return 0x4C;
    case SDL_SCANCODE_TAB: return 0x30;
    case SDL_SCANCODE_SPACE: return 0x31;
    case SDL_SCANCODE_BACKSPACE: return 0x33;
    case SDL_SCANCODE_ESCAPE: return 0x35;
    case SDL_SCANCODE_LEFT: return 0x7B;
    case SDL_SCANCODE_RIGHT: return 0x7C;
    case SDL_SCANCODE_DOWN: return 0x7D;
    case SDL_SCANCODE_UP: return 0x7E;
    case SDL_SCANCODE_INSERT: return 0x72;
    case SDL_SCANCODE_DELETE: return 0x75;
    case SDL_SCANCODE_HOME: return 0x73;
    case SDL_SCANCODE_END: return 0x77;
    case SDL_SCANCODE_PAGEUP: return 0x74;
    case SDL_SCANCODE_PAGEDOWN: return 0x79;
    case SDL_SCANCODE_MINUS: return 0x1B;
    case SDL_SCANCODE_EQUALS: return 0x18;
    case SDL_SCANCODE_LEFTBRACKET: return 0x21;
    case SDL_SCANCODE_RIGHTBRACKET: return 0x1E;
    case SDL_SCANCODE_BACKSLASH: return 0x2A;
    case SDL_SCANCODE_SEMICOLON: return 0x29;
    case SDL_SCANCODE_APOSTROPHE: return 0x27;
    case SDL_SCANCODE_COMMA: return 0x2B;
    case SDL_SCANCODE_PERIOD: return 0x2F;
    case SDL_SCANCODE_SLASH: return 0x2C;
    case SDL_SCANCODE_GRAVE: return 0x32;
    case SDL_SCANCODE_KP_PERIOD: return 0x41;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x43;
    case SDL_SCANCODE_KP_PLUS: return 0x45;
    case SDL_SCANCODE_KP_DIVIDE: return 0x4B;
    case SDL_SCANCODE_KP_MINUS: return 0x4E;
    default: return NO_KEY;
    }
}

static unsigned key_char(SDL_Scancode sc, unsigned mac, SDL_Keymod mod)
{
    switch (mac) {
    case 0x7B: return 0xF702;
    case 0x7C: return 0xF703;
    case 0x7D: return 0xF701;
    case 0x7E: return 0xF700;
    case 0x72: return 0xF727;
    case 0x75: return 0xF728;
    case 0x73: return 0xF729;
    case 0x77: return 0xF72B;
    case 0x74: return 0xF72C;
    case 0x79: return 0xF72D;
    case 0x24: case 0x4C: return '\r';
    case 0x30: return '\t';
    case 0x33: return 0x7F;
    case 0x35: return 0x1B;
    }
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12)
        return 0xF704 + (sc - SDL_SCANCODE_F1);
    SDL_Keycode k = SDL_GetKeyFromScancode(sc, mod & (SDL_KMOD_SHIFT | SDL_KMOD_CAPS | SDL_KMOD_MODE), false);
    return k && !(k & SDLK_SCANCODE_MASK) && k < 0x110000 ? (unsigned)k : 0;
}

static unsigned mac_mods(SDL_Keymod m)
{
    return (m & SDL_KMOD_SHIFT ? 0x20000u : 0) | (m & SDL_KMOD_CTRL ? 0x40000u : 0) |
           (m & SDL_KMOD_ALT ? 0x80000u : 0) | (m & SDL_KMOD_CAPS ? 0x10000u : 0);
}

#define TYPED_MAX 32
#define TYPED_BACKSPACE 8
#define TYPED_FIRST 0x20
#define TYPED_LAST 0x7e
static char g_typed[TYPED_MAX];
static int g_typed_n, g_capture_escape;

static void typed_put(int c)
{
    if (g_typed_n < TYPED_MAX)
        g_typed[g_typed_n++] = (char)c;
}

int fastfive_input_take_char(void)
{
    if (!g_typed_n)
        return 0;
    int c = (unsigned char)g_typed[0];
    memmove(g_typed, g_typed + 1, (size_t)--g_typed_n);
    return c;
}

void fastfive_input_clear_chars(void) { g_typed_n = 0; }

void fastfive_input_capture_escape(int on) { g_capture_escape = on; }

static void key_event(const SDL_KeyboardEvent *e)
{
    int down = e->down;
    if (e->scancode == SDL_SCANCODE_F4 && (e->mod & SDL_KMOD_ALT))
        return;
    if (down && (e->scancode == SDL_SCANCODE_RETURN || e->scancode == SDL_SCANCODE_KP_ENTER) && (e->mod & SDL_KMOD_ALT)) {
        g_alt_enter = 1;
        return;
    }
    if (g_capture_escape && e->scancode == SDL_SCANCODE_ESCAPE)
        return;
    SDL_Scancode sc = keypad_as_arrows(e->scancode);
    unsigned mac = key_to_mac(sc);
    if (mac == NO_KEY)
        return;
    unsigned ch = key_char(sc, mac, e->mod);
    if (down && e->scancode == SDL_SCANCODE_BACKSPACE)
        typed_put(TYPED_BACKSPACE);
    else if (down && ch >= TYPED_FIRST && ch <= TYPED_LAST && !(e->mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT)))
        typed_put((int)ch);
    if (!ch)
        ch = 0xF8FF;
    if (trace())
        fastfive_log("[input] key %s sc=%d mac=0x%02x char=0x%04x%s\n", down ? "down" : "up", (int)e->scancode, mac, ch,
               e->repeat ? " (repeat)" : "");
    push(down ? EV_KEYDOWN : EV_KEYUP, 0, 0, mac, mac_mods(e->mod), ch);
}

static void mouse_at(float wx, float wy, float *x, float *y)
{
    SDL_Window *w = fastfive_gl_window();
    float d = w ? SDL_GetWindowPixelDensity(w) : 1.0f;
    if (d > 0.0f && d != 1.0f) {
        wx *= d;
        wy *= d;
    }
    to_game(wx, wy, x, y);
}

static int g_key_window;

static void input_event(const SDL_Event *e)
{
    float x, y;
    switch (e->type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        fastfive_log("[input] close box / Alt+F4\n");
        fastfive_app_close();
        p2p_shutdown();
        log_close();
        _Exit(0);
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        key_event(&e->key);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        mouse_at(e->motion.x, e->motion.y, &x, &y);
        if (!g_mouse_inside) {
            g_mouse_inside = 1;
            push(EV_ENTER, x, y, 0, 0, 0);
        }
        push(g_buttons ? EV_DRAG : EV_MOVE, x, y, 0, 0, 0);
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        if (g_mouse_inside) {
            g_mouse_inside = 0;
            push(EV_EXIT, 0, 0, 0, 0, 0);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.button != SDL_BUTTON_LEFT)
            break;
        g_buttons = e->button.down;
        mouse_at(e->button.x, e->button.y, &x, &y);
        push(e->button.down ? EV_DOWN : EV_UP, x, y, 0, 0, 0);
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_RESTORED:
        if (!g_key_window && (e->type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
                              (fastfive_gl_window() && (SDL_GetWindowFlags(fastfive_gl_window()) & SDL_WINDOW_INPUT_FOCUS)))) {
            g_key_window = 1;
            fastfive_window_event("windowDidBecomeKey:");
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_MINIMIZED:
        if (g_key_window && !fastfive_dbgenv("FASTFIVE_TEST_KEEP_FOCUS")) {
            g_key_window = 0;
            fastfive_window_event("windowDidResignKey:");
        }
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        fastfive_input_set_client_size(e->window.data1, e->window.data2);
        break;
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
        fastfive_gl_display_scale_changed();
        break;
    default:
        break;
    }
}

#ifdef _WIN32
#include <windows.h>
#if FASTFIVE_DEV
static volatile int g_test_toggle;
#endif

static bool SDLCALL win_messages(void *userdata, MSG *m)
{
    (void)userdata;
    if (m->message == WM_KEYDOWN || m->message == WM_KEYUP || m->message == WM_SYSKEYDOWN || m->message == WM_SYSKEYUP) {
        UINT vk = (UINT)m->wParam;
        if (vk >= VK_BROWSER_BACK && vk <= VK_LAUNCH_APP2) {
            DefWindowProcW(m->hwnd, m->message, m->wParam, m->lParam);
            return false;
        }
        int nav = (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE || vk == VK_DIVIDE;
        LPARAM l = m->lParam;
        if (!((l >> 16) & 0xFF))
            l |= (LPARAM)(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) & 0xFF) << 16;
        if (nav)
            l |= (LPARAM)1 << 24;
        m->lParam = l;
    }
#if FASTFIVE_DEV
    if (m->message == WM_APP + 1) {
        extern void fastfive_gl_request_dump(void);
        fastfive_gl_request_dump();
    } else if (m->message == WM_APP + 2) {
        g_test_toggle = 1;
    } else if (m->message == WM_APP + 3 || m->message == WM_APP + 4) {
        float x, y;
        mouse_at((float)(short)LOWORD(m->lParam), (float)(short)HIWORD(m->lParam), &x, &y);
        if (m->message == WM_APP + 3) {
            push(EV_MOVE, x, y, 0, 0, 0);
            push(EV_DOWN, x, y, 0, 0, 0);
        } else
            push(EV_UP, x, y, 0, 0, 0);
        return false;
    }
#endif
    return true;
}
#endif

void fastfive_input_drain(int *skip)
{
#ifdef _WIN32
    static int hooked;
    if (!hooked) {
        hooked = 1;
        SDL_SetWindowsMessageHook(win_messages, NULL);
    }
#endif
    SDL_Event e;
    SDL_PumpEvents();
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1) {
        if (skip) {
            if (e.type == SDL_EVENT_KEY_DOWN && (e.key.scancode == SDL_SCANCODE_ESCAPE ||
                e.key.scancode == SDL_SCANCODE_SPACE || e.key.scancode == SDL_SCANCODE_RETURN)) {
                *skip = 1;
                continue;
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
                *skip = 1;
                continue;
            }
        }
        input_event(&e);
    }
#if FASTFIVE_DEV && defined(_WIN32)
    if (g_test_toggle) {
        g_test_toggle = 0;
        g_alt_enter = 1;
    }
#endif
}

int fastfive_input_focused(void)
{
    return g_key_window || fastfive_dbgenv("FASTFIVE_TEST_KEEP_FOCUS");
}

void fastfive_input_pointer(float *x, float *y)
{
    *x = g_ptr_x;
    *y = g_ptr_y;
}

void fastfive_input_post_pointer(int action, float x, float y)
{
    static const int kind[] = {EV_MOVE, EV_DRAG, EV_DOWN, EV_UP};
    if (action < 0 || action >= (int)(sizeof kind / sizeof *kind))
        return;
    g_ptr_x = x;
    g_ptr_y = y;
    float gy = (float)game_height() - y;
    if (!g_mouse_inside) {
        g_mouse_inside = 1;
        push(EV_ENTER, x, gy, 0, 0, 0);
    }
    push(kind[action], x, gy, 0, 0, 0);
}

void fastfive_input_post_key(unsigned keycode, unsigned ch, int down)
{
    push(down ? EV_KEYDOWN : EV_KEYUP, 0, 0, keycode, 0, ch);
}

#define TAP_KEYS 16

__attribute__((force_align_arg_pointer, noinline))
static void deliver(void)
{
    msg_t msg = (msg_t)(void *)fastfive_objc_msgSend;
    unsigned down[TAP_KEYS];
    int ndown = 0;
    while (g_qh != g_qt) {
        struct ev e = g_q[g_qh];
        if (e.kind == EV_KEYUP) {
            int same = 0;
            for (int i = 0; i < ndown && !same; i++)
                same = down[i] == e.keycode;
            if (same)
                break;
        }
        if (e.kind == EV_KEYDOWN && ndown < TAP_KEYS)
            down[ndown++] = e.keycode;
        g_qh = (g_qh + 1) % QN;
        int key = e.kind == EV_KEYDOWN || e.kind == EV_KEYUP;
        void *to = key ? fastfive_fnd_first_responder() : fastfive_fnd_content_view();
        if (!to)
            to = fastfive_objc_last_eaglview;
        if (!to)
            continue;
        const char *sel = ev_sel[e.kind];
        if (!fastfive_objc_responds(to, sel))
            continue;
        void *ev = key ? fastfive_make_nskey(e.keycode, e.mods, e.ch) : fastfive_make_nsevent(e.x, e.y);
        if (!ev)
            continue;
        if (trace() && e.kind != EV_MOVE && e.kind != EV_DRAG)
            fastfive_log("[input] -> [%s %s] (%.0f,%.0f)\n", fastfive_objc_instance_class_name(to), sel, e.x, e.y);
        msg(to, sel, ev);
        free(ev);
    }
}

void fastfive_input_pump(void)
{
    fastfive_input_drain(NULL);
    if (g_alt_enter) {
        g_alt_enter = 0;
        fastfive_window_event("toggleFullScreen");
    }
    deliver();
#if FASTFIVE_DEV
    {
        static int fatal_kind = -1;
        if (fatal_kind < 0) {
            const char *e = fastfive_dbgenv("FASTFIVE_TEST_FATAL");
            fatal_kind = e ? atoi(e) : 0;
        }
        if (fatal_kind && fastfive_gl_frame_no() >= 600) {
            void __cdecl fastfive_missing_import(uint32_t index, uint32_t ret);
            fastfive_log("[input] TEST_FATAL=%d\n", fatal_kind);
            int kind = fatal_kind;
            fatal_kind = 0;
            static volatile uintptr_t bad = 4;
            if (kind == 1)
                *(volatile int *)bad = 1;
            else if (kind == 2)
                fastfive_missing_import(0, 0);
            else if (kind == 3)
                __asm__("ud2");
            else if (kind == 4) {
                SDL_CreateThread((SDL_ThreadFunction)(uintptr_t)bad, "fatal", NULL);
                for (;;)
                    SDL_Delay(1000);
            }
        }
    }
#endif
}

#define NAV_STICK  0.5f
#define PAD_BIT_A  (1u << 1)
#define PAD_BIT_B  (1u << 2)
#define PAD_BIT_Y  (1u << 3)

unsigned fastfive_input_nav(void)
{
    unsigned m = 0;
    const bool *k = SDL_GetKeyboardState(NULL);
    if (k) {
        m |= k[SDL_SCANCODE_UP] ? FASTFIVE_NAV_UP : 0;
        m |= k[SDL_SCANCODE_DOWN] ? FASTFIVE_NAV_DOWN : 0;
        m |= k[SDL_SCANCODE_LEFT] ? FASTFIVE_NAV_LEFT : 0;
        m |= k[SDL_SCANCODE_RIGHT] ? FASTFIVE_NAV_RIGHT : 0;
        m |= k[SDL_SCANCODE_DELETE] ? FASTFIVE_NAV_DEFAULT : 0;
        m |= k[SDL_SCANCODE_BACKSPACE] || (g_capture_escape && k[SDL_SCANCODE_ESCAPE]) ? FASTFIVE_NAV_BACK : 0;
        m |= k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_KP_ENTER] ? FASTFIVE_NAV_ACCEPT : 0;
    }
    float x, y;
    unsigned b;
    int hat;
    if (fastfive_joy_peek(&x, &y, &b, &hat)) {
        m |= (hat & SDL_HAT_UP) || y < -NAV_STICK ? FASTFIVE_NAV_UP : 0;
        m |= (hat & SDL_HAT_DOWN) || y > NAV_STICK ? FASTFIVE_NAV_DOWN : 0;
        m |= (hat & SDL_HAT_LEFT) || x < -NAV_STICK ? FASTFIVE_NAV_LEFT : 0;
        m |= (hat & SDL_HAT_RIGHT) || x > NAV_STICK ? FASTFIVE_NAV_RIGHT : 0;
        m |= b & PAD_BIT_Y ? FASTFIVE_NAV_DEFAULT : 0;
        m |= b & PAD_BIT_B ? FASTFIVE_NAV_BACK : 0;
        m |= b & PAD_BIT_A ? FASTFIVE_NAV_ACCEPT : 0;
    }
    return m;
}
