#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "layout.h"
#include "log.h"
#include "platform.h"
#include "shims.h"

#define S fastfive_game_settings

static int g_mac;

#define ENV_PREFIX "FASTFIVE_"
#define ENV_PREFIX_LEN (sizeof ENV_PREFIX - 1)
#define MAC_KEY "ORIGINAL_MAC_EXPERIENCE"
#define MAXKEYS 256
static struct { char key[64], val[256]; int aliased; } g_kv[MAXKEYS];
static int g_nkv;
static char g_path[FASTFIVE_PATH_MAX + 64];

static void norm_key(char *dst, const char *src, size_t n)
{
    if (!_strnicmp(src, ENV_PREFIX, ENV_PREFIX_LEN))
        src += ENV_PREFIX_LEN;
    size_t i = 0;
    for (; src[i] && i + 1 < n; i++)
        dst[i] = (char)toupper((unsigned char)src[i]);
    dst[i] = 0;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = 0;
    return s;
}

static const char *alias_new(const char *k)
{
    for (size_t i = 0; i < S.nalias; i++)
        if (!_stricmp(k, S.alias[i].old_name))
            return S.alias[i].name;
    return NULL;
}

static const char *alias_old(const char *k)
{
    for (size_t i = 0; i < S.nalias; i++)
        if (!_stricmp(k, S.alias[i].name))
            return S.alias[i].old_name;
    return NULL;
}

static const char *help_of(const char *k)
{
    for (size_t i = 0; i < S.n; i++)
        if (!_stricmp(k, S.list[i].name))
            return S.list[i].help;
    return NULL;
}

static int kv_find(const char *k)
{
    for (int i = 0; i < g_nkv; i++)
        if (!strcmp(g_kv[i].key, k))
            return i;
    return -1;
}

static void write_defaults(void)
{
    FILE *f = fastfive_fopen(g_path, "w");
    if (!f)
        return;
    fputs(S.header, f);
    const char *sec = "";
    for (size_t i = 0; i < S.n; i++) {
        if (strcmp(sec, S.list[i].section)) {
            sec = S.list[i].section;
            fprintf(f, "\n[%s]\n", sec);
        }
        fprintf(f, "; %s\n%s=%s\n", S.list[i].help, S.list[i].name, S.list[i].def);
    }
    fclose(f);
}

static void parse_file(void)
{
    g_nkv = 0;
    FILE *f = fastfive_fopen(g_path, "r");
    if (!f)
        return;
    char line[512];
    while (fgets(line, sizeof line, f) && g_nkv < MAXKEYS) {
        char *s = trim(line);
        if (!*s || *s == ';' || *s == '#' || *s == '[')
            continue;
        char *eq = strchr(s, '=');
        if (!eq)
            continue;
        *eq = 0;
        char k[64];
        norm_key(k, trim(s), sizeof k);
        const char *to = alias_new(k);
        int at = kv_find(to ? to : k);
        if (at >= 0 && (to || !g_kv[at].aliased))
            continue;
        if (at < 0) {
            at = g_nkv++;
            snprintf(g_kv[at].key, sizeof g_kv[0].key, "%s", to ? to : k);
        }
        g_kv[at].aliased = to != NULL;
        snprintf(g_kv[at].val, sizeof g_kv[0].val, "%s", trim(eq + 1));
    }
    fclose(f);
}

static int buf_add(char **text, size_t *n, size_t *cap, const char *s)
{
    size_t l = strlen(s);
    if (*n + l + 1 > *cap) {
        size_t c = (*n + l + 1) * 2;
        char *t = realloc(*text, c);
        if (!t)
            return 0;
        *text = t;
        *cap = c;
    }
    memcpy(*text + *n, s, l + 1);
    *n += l;
    return 1;
}

static void migrate_aliases(void)
{
    if (!S.nalias)
        return;
    FILE *f = fastfive_fopen(g_path, "r");
    if (!f)
        return;
    char *text = NULL, line[512];
    size_t n = 0, cap = 0, last = 0;
    int changed = 0, ok = 1, last_note = 0;
    while (ok && fgets(line, sizeof line, f)) {
        char copy[512], *s, *eq;
        snprintf(copy, sizeof copy, "%s", line);
        s = trim(copy);
        eq = strchr(s, '=');
        const char *to = NULL;
        char k[64] = "";
        if (eq && *s != ';' && *s != '#') {
            *eq = 0;
            norm_key(k, trim(s), sizeof k);
            to = alias_new(k);
        }
        if (!to) {
            last = n;
            last_note = *s == ';';
            ok = buf_add(&text, &n, &cap, line);
            continue;
        }
        changed = 1;
        if (last_note) {
            n = last;
            text[n] = 0;
        }
        last_note = 0;
        int at = kv_find(to);
        if (at >= 0 && !g_kv[at].aliased) {
            fastfive_log("[config] %s dropped from the ini file: %s is there\n", k, to);
            continue;
        }
        const char *help = help_of(to);
        char out[600];
        if (help) {
            snprintf(out, sizeof out, "; %s\n", help);
            ok = buf_add(&text, &n, &cap, out);
        }
        snprintf(out, sizeof out, "%s=%s\n", to, trim(eq + 1));
        ok = ok && buf_add(&text, &n, &cap, out);
        fastfive_log("[config] %s renamed %s in the ini file\n", k, to);
    }
    fclose(f);
    if (ok && changed && (f = fastfive_fopen(g_path, "w"))) {
        if (n)
            fwrite(text, 1, n, f);
        fclose(f);
    }
    free(text);
    if (changed)
        parse_file();
}

static void append_missing(void)
{
    FILE *f = NULL;
    const char *sec = "";
    for (size_t i = 0; i < S.n; i++) {
        char k[64];
        int have = 0;
        norm_key(k, S.list[i].name, sizeof k);
        for (int j = 0; j < g_nkv && !have; j++)
            have = !strcmp(g_kv[j].key, k);
        if (have)
            continue;
        if (!f && !(f = fastfive_fopen(g_path, "a")))
            return;
        if (strcmp(sec, S.list[i].section)) {
            sec = S.list[i].section;
            fprintf(f, "\n[%s]\n", sec);
        }
        fprintf(f, "; %s\n%s=%s\n", S.list[i].help, S.list[i].name, S.list[i].def);
    }
    if (f) {
        fclose(f);
        parse_file();
    }
}

void fastfive_config_load(const char *exe_dir)
{
    char dir[FASTFIVE_PATH_MAX + 16];
    snprintf(dir, sizeof dir, "%s" FASTFIVE_SEP "savegame", exe_dir);
    fastfive_mkdir(dir);
    snprintf(g_path, sizeof g_path, "%s" FASTFIVE_SEP FASTFIVE_GAME_NAME ".ini", dir);
    if (!fastfive_is_file(g_path))
        write_defaults();
    parse_file();
    migrate_aliases();
    append_missing();
    const char *m = fastfive_getenv(ENV_PREFIX MAC_KEY);
    if (!(m && *m && *m != '0'))
        return;
    for (size_t p = 0; p < S.npreset; p++) {
        const char *v = fastfive_getenv(S.preset[p].name), *want = S.preset[p].val;
        if (v && *v && (!want || strcmp(v, want)))
            fastfive_log("[config] %s=%s overridden by ORIGINAL_MAC_EXPERIENCE (now %s)\n", S.preset[p].name, v,
                   want ? want : "default");
    }
    g_mac = 1;
    fastfive_log("%s", S.preset_log);
}

int fastfive_config_mac(void)
{
    return g_mac;
}

static const char *kv_get(const char *name)
{
    char k[64];
    norm_key(k, name, sizeof k);
    const char *to = alias_new(k);
    int i = kv_find(to ? to : k);
    return i >= 0 && g_kv[i].val[0] ? g_kv[i].val : NULL;
}

static const char *env_get(const char *k)
{
    char env[80];
    snprintf(env, sizeof env, ENV_PREFIX "%s", k);
    const char *e = getenv(env);
    const char *old = e ? NULL : alias_old(k);
    if (old) {
        snprintf(env, sizeof env, ENV_PREFIX "%s", old);
        e = getenv(env);
    }
    return e;
}

static void kv_put(const char *name, const char *val)
{
    char k[64];
    norm_key(k, name, sizeof k);
    int i = kv_find(k);
    if (i < 0) {
        if (g_nkv == MAXKEYS)
            return;
        i = g_nkv++;
        snprintf(g_kv[i].key, sizeof g_kv[0].key, "%s", k);
    }
    g_kv[i].aliased = 0;
    snprintf(g_kv[i].val, sizeof g_kv[0].val, "%s", val ? val : "");
}

const char *fastfive_config_stored(const char *name)
{
    return kv_get(name);
}

int fastfive_config_env_set(const char *name)
{
    char k[64];
    norm_key(k, name, sizeof k);
    return env_get(k) != NULL;
}

int fastfive_config_in_preset(const char *name)
{
    char k[64];
    norm_key(k, name, sizeof k);
    for (size_t p = 0; p < S.npreset; p++)
        if (!_stricmp(k, S.preset[p].name))
            return 1;
    return 0;
}

int fastfive_config_set(const char *name, const char *val)
{
    char k[64];
    norm_key(k, name, sizeof k);
    if (fastfive_config_env_set(k)) {
        fastfive_log("[config] %s not changed: the environment variable " ENV_PREFIX "%s wins\n", k, k);
        return 0;
    }
    kv_put(k, val);
    int saved = fastfive_config_save(k, val);
    fastfive_log("[config] %s=%s%s\n", k, val ? val : "", saved ? "" : " (the ini file could not be written)");
    if (!strcmp(k, MAC_KEY)) {
        int on = val && *val && *val != '0';
        if (on && !g_mac)
            fastfive_log("%s", S.preset_log);
        g_mac = on;
        fastfive_live_reload(NULL);
        fastfive_game_setting_changed(NULL);
    } else {
        fastfive_live_reload(k);
        fastfive_game_setting_changed(k);
    }
    return 1;
}

const char *fastfive_getenv(const char *name)
{
    if (g_mac) {
        const char *key = _strnicmp(name, ENV_PREFIX, ENV_PREFIX_LEN) ? name : name + ENV_PREFIX_LEN;
        for (size_t p = 0; p < S.npreset; p++)
            if (!_stricmp(key, S.preset[p].name))
                return S.preset[p].val;
    }
    char k[64];
    norm_key(k, name, sizeof k);
    const char *e = env_get(k);
    if (e)
        return e;
    return kv_get(name);
}

const char *fastfive_config_file_value(const char *name)
{
    static char buf[256];
    FILE *f = fastfive_fopen(g_path, "r");
    if (!f)
        return NULL;
    char k[64], line[512];
    norm_key(k, name, sizeof k);
    const char *r = NULL;
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line), *eq = strchr(s, '=');
        if (!eq || *s == ';' || *s == '#')
            continue;
        *eq = 0;
        char lk[64];
        norm_key(lk, trim(s), sizeof lk);
        if (!strcmp(lk, k)) {
            snprintf(buf, sizeof buf, "%s", trim(eq + 1));
            r = buf[0] ? buf : NULL;
        }
    }
    fclose(f);
    return r;
}

int fastfive_config_save(const char *name, const char *val)
{
    FILE *f = fastfive_fopen(g_path, "r");
    char *text = NULL;
    size_t n = 0, cap = 0;
    char k[64], line[512];
    int done = 0;
    norm_key(k, name, sizeof k);
    if (f) {
        while (fgets(line, sizeof line, f)) {
            char copy[512], *s, *eq;
            snprintf(copy, sizeof copy, "%s", line);
            s = trim(copy);
            eq = strchr(s, '=');
            char out[600];
            snprintf(out, sizeof out, "%s", line);
            if (eq && *s != ';' && *s != '#') {
                *eq = 0;
                char lk[64];
                norm_key(lk, trim(s), sizeof lk);
                if (!strcmp(lk, k) && !done) {
                    snprintf(out, sizeof out, "%s=%s\n", name, val ? val : "");
                    done = 1;
                }
            }
            size_t l = strlen(out);
            if (n + l + 1 > cap) {
                cap = (n + l + 1) * 2;
                char *t = realloc(text, cap);
                if (!t) { fclose(f); free(text); return 0; }
                text = t;
            }
            memcpy(text + n, out, l);
            n += l;
        }
        fclose(f);
    }
    f = fastfive_fopen(g_path, "w");
    if (!f) {
        free(text);
        return 0;
    }
    if (n)
        fwrite(text, 1, n, f);
    if (!done)
        fprintf(f, "%s=%s\n", name, val ? val : "");
    fclose(f);
    free(text);
    return 1;
}
