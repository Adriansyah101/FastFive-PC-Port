#ifndef FASTFIVE_SHIMS_H
#define FASTFIVE_SHIMS_H

#include <stdarg.h>
#include <wchar.h>

#include "imports.h"
#include "log.h"
#include "platform.h"

extern const host_symbol fastfive_host_symbols[];
extern const host_symbol fastfive_host_symbols_win32[];
extern const host_symbol fastfive_host_symbols_cxx[];
extern const host_symbol fastfive_host_symbols_sdl[];
extern const host_symbol fastfive_host_symbols_objc[];
extern const host_symbol fastfive_host_symbols_appkit[];
extern const host_symbol fastfive_host_symbols_str[];
extern const host_symbol fastfive_host_symbols_stream[];
extern const host_symbol fastfive_host_symbols_cg[];
extern const host_symbol fastfive_host_symbols_gl[];
extern const host_symbol fastfive_host_symbols_net[];

void fastfive_shims_init(void);

void fastfive_config_load(const char *exe_dir);
const char *fastfive_getenv(const char *name);
int fastfive_config_mac(void);
#if FASTFIVE_DEV
#define fastfive_dbgenv(name) fastfive_getenv(name)
#else
#define fastfive_dbgenv(name) ((const char *)0)
#endif
const char *fastfive_config_file_value(const char *name);
int fastfive_config_save(const char *name, const char *val);
const char *fastfive_config_stored(const char *name);
int fastfive_config_env_set(const char *name);
int fastfive_config_in_preset(const char *name);
int fastfive_config_set(const char *name, const char *val);
void fastfive_live_reload(const char *key);

void *fastfive_shim_lookup(const char *name);

void fastfive_wait_s(double s);
void fastfive_timer_period(int fine);
void fastfive_timer_repace(void);

void *fastfive_gl_resolve(const char *name);
double fastfive_pace_frame_ms(void);
void fastfive_gl_render_size(int *w, int *h);
void fastfive_gl_view_rect(int *x, int *y, int *w, int *h, int *gw, int *gh);
int fastfive_gl_scissor_on(void);
void fastfive_gl_state_movie(void);
void fastfive_gl_display_scale_changed(void);
void fastfive_video_start(void);
void fastfive_gpu_probe_start(void);
void *fastfive_gl_window(void);
int fastfive_gl_is_minimized(void);
void fastfive_gl_make_current_raw(void);
void fastfive_gl_present_raw(void);
unsigned fastfive_gl_frame_no(void);

void fastfive_objc_init(const macho *m);

void fastfive_objc_msgSend(void);
void *fastfive_objc_new_instance(const char *clsname);
int fastfive_objc_responds(void *self, const char *sel);
int fastfive_objc_is_cfstring(const void *p);
const char *fastfive_objc_instance_class_name(const void *p);

void *fastfive_fnd_class_method(const char *cls, const char *sel);
void *fastfive_fnd_instance_method(const char *cls, const char *sel);
void *fastfive_fnd_stret_method(const char *cls, const char *sel);
void fastfive_fnd_set_bundle_path(const char *path);
const char *fastfive_fnd_bundle_path(void);
int fastfive_in_bundle(const char *path);
void fastfive_effective_screen(long *w, long *h, int *fullscreen);
void *fastfive_make_nsstring(const char *s);
const char *fastfive_nsstring_cstr(const void *o);
void fastfive_nsformat(char *out, size_t cap, const char *fmt, va_list ap);
extern void    *fastfive_au_render_cb;
extern void    *fastfive_au_render_refcon;
extern double   fastfive_au_sample_rate;
extern uint32_t fastfive_au_channels, fastfive_au_bits, fastfive_au_format_flags, fastfive_au_fmtid;
void fastfive_snd_init(void);
void fastfive_audio_start(void);
void fastfive_audio_stop(void);
uint32_t fastfive_audio_frames(void);
void *fastfive_snd_open(uint32_t rate, uint32_t chans, uint32_t bits);
void fastfive_snd_write(void *st, const void *pcm, size_t len);
int fastfive_snd_queued(void *st);
void fastfive_snd_close(void *st);
void *fastfive_make_nsevent(float x, float y);

void fastfive_app_close(void);

void fastfive_input_pump(void);
void fastfive_input_drain(int *skip);
void fastfive_input_set_client_size(int w, int h);
void fastfive_input_view_changed(void);
void fastfive_input_set_cursor_hidden(int hidden);
enum {
    FASTFIVE_NAV_UP = 1 << 0,
    FASTFIVE_NAV_DOWN = 1 << 1,
    FASTFIVE_NAV_LEFT = 1 << 2,
    FASTFIVE_NAV_RIGHT = 1 << 3,
    FASTFIVE_NAV_DEFAULT = 1 << 4,
    FASTFIVE_NAV_BACK = 1 << 5,
    FASTFIVE_NAV_ACCEPT = 1 << 6,
};
unsigned fastfive_input_nav(void);
enum { FASTFIVE_POINTER_MOVE, FASTFIVE_POINTER_DRAG, FASTFIVE_POINTER_DOWN, FASTFIVE_POINTER_UP };
int fastfive_input_focused(void);
void fastfive_input_pointer(float *x, float *y);
void fastfive_input_post_pointer(int action, float x, float y);
void fastfive_input_post_key(unsigned keycode, unsigned ch, int down);
int fastfive_input_take_char(void);
void fastfive_input_clear_chars(void);
void fastfive_input_capture_escape(int on);
void  fastfive_joy_start(void);
void  fastfive_joy_init(uint32_t flags);
void  fastfive_joy_quit(uint32_t flags);
void *fastfive_joy_open(int index);
int   fastfive_joy_opened(int index);
void  fastfive_joy_close(void *joystick);
void  fastfive_joy_update(void);
int   fastfive_joy_num_axes(void *joystick);
int   fastfive_joy_num_buttons(void *joystick);
int   fastfive_joy_num_hats(void *joystick);
int   fastfive_joy_axis(void *joystick, int axis);
int   fastfive_joy_button(void *joystick, int button);
int   fastfive_joy_hat(void *joystick, int hat);
int   fastfive_joy_peek(float *x, float *y, unsigned *buttons, int *hat);
void  fastfive_joy_peek_right(float *x, float *y);
void *fastfive_make_nsarray1(void *elem);
void fastfive_appkit_init_constants(void);

void fastfive_notif_post(const char *name, void *notification);

const char *fastfive_intro_movie_path(void);
void fastfive_intro_play(void);

#ifndef _WIN32
int fastfive_ff_start(const char *const *argv, int *fd);
size_t fastfive_ff_read(int fd, void *buf, size_t n);
int fastfive_ff_stop(int pid, int fd);
char *fastfive_ff_output(const char *const *argv);
#endif

void *fastfive_gl_context_init(void *self, const char *sel, void *format, void *share);
void *fastfive_gl_make_current(void *self, const char *sel, ...);
void *fastfive_gl_flush_buffer(void *self, const char *sel, ...);

#endif
