#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "update.h"

#define NO_NOTES       "See PATCHNOTES.md after updating."
#define ELLIPSIS       "..."
#define WRAP_COLUMNS   60
#define NOTES_LINES    22
#define VERSION_PARTS  3
#define SURROGATE_HIGH 0xd800u
#define SURROGATE_LOW  0xdc00u
#define SURROGATE_END  0xe000u
#define SURROGATE_BITS 10
#define PLANE_1        0x10000u

static int version_of(const char *s, long v[VERSION_PARTS])
{
    if (*s == 'v' || *s == 'V')
        s++;
    for (int k = 0; k < VERSION_PARTS; k++) {
        char *end;
        v[k] = 0;
        if (k && *s != '.')
            continue;
        s += k != 0;
        if (!isdigit((unsigned char)*s))
            return 0;
        v[k] = strtol(s, &end, 10);
        s = end;
    }
    return 1;
}

int update_newer(const char *tag, const char *than)
{
    long a[VERSION_PARTS], b[VERSION_PARTS];
    if (!version_of(tag, a) || !version_of(than, b))
        return 0;
    for (int k = 0; k < VERSION_PARTS; k++)
        if (a[k] != b[k])
            return a[k] > b[k];
    return 0;
}

static unsigned hex4(const char *p)
{
    unsigned v = 0;
    for (int k = 0; k < 4; k++) {
        if (!isxdigit((unsigned char)p[k]))
            return 0;
        int c = tolower((unsigned char)p[k]);
        v = v << 4 | (unsigned)(isdigit(c) ? c - '0' : c - 'a' + 10);
    }
    return v;
}

static size_t put_utf8(char *out, uint32_t c)
{
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        out[0] = (char)(0xc0 | c >> 6);
        out[1] = (char)(0x80 | (c & 0x3f));
        return 2;
    }
    if (c < PLANE_1) {
        out[0] = (char)(0xe0 | c >> 12);
        out[1] = (char)(0x80 | (c >> 6 & 0x3f));
        out[2] = (char)(0x80 | (c & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | c >> 18);
    out[1] = (char)(0x80 | (c >> 12 & 0x3f));
    out[2] = (char)(0x80 | (c >> 6 & 0x3f));
    out[3] = (char)(0x80 | (c & 0x3f));
    return 4;
}

static const char *string_end(const char *p)
{
    for (; *p && *p != '"'; p++)
        if (*p == '\\' && p[1])
            p++;
    return p;
}

static void unescape(const char *p, char *out, size_t cap)
{
    const char *end = string_end(p);
    size_t k = 0;
    while (p < end && k + 5 < cap) {
        if (*p != '\\') {
            out[k++] = *p++;
            continue;
        }
        char c = p[1];
        p += 2;
        if (c == 'u') {
            uint32_t u = end - p >= 4 ? hex4(p) : 0;
            p = end - p >= 4 ? p + 4 : end;
            if (u >= SURROGATE_HIGH && u < SURROGATE_LOW && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                uint32_t low = hex4(p + 2);
                p += 6;
                u = low >= SURROGATE_LOW && low < SURROGATE_END
                    ? PLANE_1 + ((u - SURROGATE_HIGH) << SURROGATE_BITS) + (low - SURROGATE_LOW) : 0;
            }
            if (u && !(u >= SURROGATE_HIGH && u < SURROGATE_END))
                k += put_utf8(out + k, u);
        } else if (c == 'n')
            out[k++] = '\n';
        else if (c == 't')
            out[k++] = '\t';
        else if (c == '"' || c == '\\' || c == '/')
            out[k++] = c;
    }
    out[k] = 0;
}

static const char *value_of(const char *from, const char *key)
{
    char quoted[40];
    snprintf(quoted, sizeof quoted, "\"%s\"", key);
    for (const char *p = from; (p = strstr(p, quoted)); p += strlen(quoted)) {
        const char *v = p + strlen(quoted);
        while (isspace((unsigned char)*v))
            v++;
        if (*v != ':')
            continue;
        v++;
        while (isspace((unsigned char)*v))
            v++;
        return v;
    }
    return NULL;
}

static int text_of(const char *from, const char *key, char *out, size_t cap)
{
    const char *v = value_of(from, key);
    out[0] = 0;
    if (!v || *v != '"')
        return 0;
    unescape(v + 1, out, cap);
    return 1;
}

static int is_link(const char *s)
{
    size_t l = strcspn(s, "]\n");
    return s[l] == ']' && s[l + 1] == '(';
}

static size_t strip_markdown(const char *s, char *out)
{
    size_t k = 0;
    int start = 1, blank = 2;
    while (*s) {
        if (start) {
            const char *h = s;
            while (*h == '#')
                h++;
            if (h > s && (*h == ' ' || *h == '\n' || !*h))
                for (s = h; *s == ' '; s++)
                    ;
            start = 0;
            continue;
        }
        if (*s == '[' && is_link(s)) {
            s++;
            continue;
        }
        if (s[0] == ']' && s[1] == '(') {
            size_t l = strcspn(s, ")\n");
            s += s[l] == ')' ? l + 1 : 1;
            continue;
        }
        if (*s == '`' || (s[0] == '*' && s[1] == '*')) {
            s += *s == '`' ? 1 : 2;
            continue;
        }
        if (*s == '\r' || (unsigned char)*s == 0x7f || ((unsigned char)*s < ' ' && *s != '\n' && *s != '\t')) {
            s++;
            continue;
        }
        char c = *s++;
        if (c == '\n') {
            while (k && out[k - 1] == ' ')
                k--;
            start = 1;
            if (blank++ >= 2)
                continue;
        } else if (c == '\t')
            c = ' ';
        if (c != '\n')
            blank = 0;
        out[k++] = c;
    }
    while (k && (out[k - 1] == '\n' || out[k - 1] == ' '))
        k--;
    out[k] = 0;
    return k;
}

static size_t whole_chars(const char *s, size_t n)
{
    while (n && ((unsigned char)s[n] & 0xc0) == 0x80)
        n--;
    return n;
}

static size_t columns(const char *s, size_t n)
{
    size_t c = 0;
    for (size_t k = 0; k < n; k++)
        c += ((unsigned char)s[k] & 0xc0) != 0x80;
    return c;
}

static size_t line_length(const char *s)
{
    size_t n = strcspn(s, "\n"), fit = 0;
    if (columns(s, n) <= WRAP_COLUMNS)
        return n;
    size_t space = 0;
    for (size_t c = 0; fit < n; fit++) {
        c += ((unsigned char)s[fit] & 0xc0) != 0x80;
        if (c > WRAP_COLUMNS)
            break;
        if (s[fit] == ' ' && fit)
            space = fit;
    }
    return space ? space : fit;
}

void update_notes(const char *markdown, char *out, size_t n)
{
    char *plain = malloc(strlen(markdown) + 1);
    size_t len = plain ? strip_markdown(markdown, plain) : 0;
    if (!len) {
        snprintf(out, n, "%s", NO_NOTES);
        free(plain);
        return;
    }
    int cut = 0;
    if (len > UPDATE_NOTES_MAX) {
        plain[whole_chars(plain, UPDATE_NOTES_MAX)] = 0;
        cut = 1;
    }
    size_t k = 0;
    const char *s = plain;
    for (int line = 0; *s; line++) {
        size_t l = line_length(s);
        if (line == NOTES_LINES || k + l + sizeof ELLIPSIS + 2 > n) {
            cut = 1;
            break;
        }
        if (line)
            out[k++] = '\n';
        memcpy(out + k, s, l);
        k += l;
        s += l;
        if (*s == '\n' || *s == ' ')
            s++;
    }
    while (k && (out[k - 1] == '\n' || out[k - 1] == ' '))
        k--;
    snprintf(out + k, n - k, "%s", cut ? ELLIPSIS : "");
    free(plain);
}

static int ends_with(const char *s, const char *end)
{
    size_t a = strlen(s), b = strlen(end);
    return a >= b && !strcmp(s + a - b, end);
}

static int tag_ok(const char *tag)
{
    for (; *tag; tag++)
        if (!isalnum((unsigned char)*tag) && !strchr(".-+_", *tag))
            return 0;
    return 1;
}

int update_parse(const char *json, const char *asset_suffix, update_release *r)
{
    memset(r, 0, sizeof *r);
    size_t n = strlen(json);
    char *body = malloc(n + 8);
    if (!body)
        return 0;
    text_of(json, "body", body, n + 8);
    update_notes(body, r->notes, sizeof r->notes);
    free(body);
    if (!text_of(json, "tag_name", r->tag, sizeof r->tag) || !r->tag[0] || !tag_ok(r->tag))
        return 0;
    const char *assets = value_of(json, "assets"), *v = assets;
    while (v && (v = value_of(v, "browser_download_url")) && *v == '"') {
        unescape(v + 1, r->url, sizeof r->url);
        if (ends_with(r->url, asset_suffix)) {
            for (const char *p = assets; (p = value_of(p, "size")) && p < v;)
                r->size = strtol(p, NULL, 10);
            return 1;
        }
    }
    r->url[0] = 0;
    return 0;
}
