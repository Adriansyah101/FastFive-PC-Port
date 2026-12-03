#pragma once

void fastfive_glx_init(void *(*real)(const char *core, const char *ext));
void *fastfive_glx_wrap(const char *name);
GLuint fastfive_glx_bind(GLuint game_fb, GLuint screen_fb);
GLuint fastfive_glx_current(GLuint screen_fb);
GLuint fastfive_glx_game_name(GLuint real);
void fastfive_glx_reload(void);
void fastfive_glx_frame(void);
