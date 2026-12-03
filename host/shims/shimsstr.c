#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "shims.h"

#define FN(mach_name, host_fn) {mach_name, (void *)(host_fn)}

typedef struct {
    uint32_t length;
    uint32_t capacity;
    int refcount;
} Rep;

#define REP_OF(data)   ((Rep *)((char *)(data) - sizeof(Rep)))
#define REP_DATA(rep)  ((char *)(rep) + sizeof(Rep))

static struct { Rep rep; char nul; } g_empty = {{0, 0, 0}, 0};

static char *empty_data(void) { return REP_DATA(&g_empty.rep); }

static char *mp(void *self)        { return *(char **)self; }
static void  set_mp(void *self, char *d) { *(char **)self = d; }

static char *rep_alloc(uint32_t len)
{
    Rep *r = malloc(sizeof(Rep) + len + 1);
    r->length = len;
    r->capacity = len;
    r->refcount = 0;
    char *d = REP_DATA(r);
    d[len] = 0;
    return d;
}

char *fastfive_std_string_new(const char *s, uint32_t len)
{
    char *d = rep_alloc(len);
    if (s && len)
        memcpy(d, s, len);
    return d;
}

static void rep_release(char *data)
{
    Rep *r = REP_OF(data);
    if (r == &g_empty.rep)
        return;
    if (__sync_fetch_and_add(&r->refcount, -1) <= 0)
        free(r);
}

static void str_rep_destroy(void *rep, const void *a)
{
    (void)a;
    if (rep != (void *)&g_empty.rep)
        free(rep);
}

static void str_set(void *self, const char *src, uint32_t len)
{
    char *d = rep_alloc(len);
    if (src && len)
        memcpy(d, src, len);
    rep_release(mp(self));
    set_mp(self, d);
}

static void *str_ctor_cstr(void *self, const char *s, void *a)
{
    (void)a;
    uint32_t len = s ? (uint32_t)strlen(s) : 0;
    char *d = rep_alloc(len);
    if (len)
        memcpy(d, s, len);
    set_mp(self, d);
    return self;
}

static void *str_ctor_default(void *self)
{
    __sync_add_and_fetch(&g_empty.rep.refcount, 1);
    set_mp(self, empty_data());
    return self;
}

static void *str_ctor_copy(void *self, void *other)
{
    char *d = mp(other);
    __sync_add_and_fetch(&REP_OF(d)->refcount, 1);
    set_mp(self, d);
    return self;
}

static void str_dtor(void *self)
{
    rep_release(mp(self));
}

static const char *str_c_str(void *self) { return mp(self); }

static void str_clear(void *self)
{
    rep_release(mp(self));
    __sync_add_and_fetch(&g_empty.rep.refcount, 1);
    set_mp(self, empty_data());
}

static void *str_assign_cstr_n(void *self, const char *s, uint32_t n)
{
    str_set(self, s, n);
    return self;
}
static void *str_assign_str(void *self, void *other)
{
    char *d = mp(other);
    str_set(self, d, REP_OF(d)->length);
    return self;
}
static void *str_op_assign_cstr(void *self, const char *s)
{
    str_set(self, s, s ? (uint32_t)strlen(s) : 0);
    return self;
}
static void *str_op_assign_str(void *self, void *other)
{
    return str_assign_str(self, other);
}

static void str_append_bytes(void *self, const char *add, uint32_t addlen)
{
    char *cur = mp(self);
    uint32_t curlen = REP_OF(cur)->length;
    char *nd = rep_alloc(curlen + addlen);
    memcpy(nd, cur, curlen);
    if (addlen)
        memcpy(nd + curlen, add, addlen);
    rep_release(cur);
    set_mp(self, nd);
}
static void *str_append_cstr(void *self, const char *s)
{
    str_append_bytes(self, s, s ? (uint32_t)strlen(s) : 0);
    return self;
}
static void *str_append_str(void *self, void *other)
{
    char *d = mp(other);
    str_append_bytes(self, d, REP_OF(d)->length);
    return self;
}

static int cmp_bytes(const char *a, uint32_t alen, const char *b, uint32_t blen)
{
    uint32_t n = alen < blen ? alen : blen;
    int r = n ? memcmp(a, b, n) : 0;
    if (r)
        return r;
    return (alen > blen) - (alen < blen);
}
static int str_compare_cstr(void *self, const char *s)
{
    char *d = mp(self);
    return cmp_bytes(d, REP_OF(d)->length, s, s ? (uint32_t)strlen(s) : 0);
}
static int str_compare_str(void *self, void *other)
{
    char *a = mp(self), *b = mp(other);
    return cmp_bytes(a, REP_OF(a)->length, b, REP_OF(b)->length);
}

extern void fastfive_throw_out_of_range(const char *what);
extern void fastfive_throw_length_error(const char *what);
extern void fastfive_throw_bad_alloc(void);

static int str_compare_sub(void *self, uint32_t pos1, uint32_t n1, void *other, uint32_t pos2, uint32_t n2)
{
    char *a = mp(self), *b = mp(other);
    uint32_t la = REP_OF(a)->length, lb = REP_OF(b)->length;
    if (pos1 > la || pos2 > lb)
        fastfive_throw_out_of_range("basic_string::compare");
    if (n1 > la - pos1)
        n1 = la - pos1;
    if (n2 > lb - pos2)
        n2 = lb - pos2;
    uint32_t n = n1 < n2 ? n1 : n2;
    int r = n ? memcmp(a + pos1, b + pos2, n) : 0;
    return r ? r : (int)(n1 - n2);
}

static Rep *str_rep_create(uint32_t capacity, uint32_t old_capacity, const void *a)
{
    (void)a;
    const uint32_t max_size = (0xffffffffu - sizeof(Rep) - 1) / 4;
    if (capacity > max_size)
        fastfive_throw_length_error("basic_string::_S_create");
    if (capacity > old_capacity && capacity < 2 * old_capacity)
        capacity = 2 * old_capacity;
    uint32_t size = capacity + 1 + sizeof(Rep);
    const uint32_t adj = size + 4 * sizeof(void *);
    if (adj > 4096 && capacity > old_capacity) {
        capacity += 4096 - adj % 4096;
        if (capacity > max_size)
            capacity = max_size;
        size = capacity + 1 + sizeof(Rep);
    }
    Rep *r = malloc(size);
    if (!r)
        fastfive_throw_bad_alloc();
    r->capacity = capacity;
    r->refcount = 0;
    return r;
}

#define NPOS 0xffffffffu
static uint32_t slen(void *self) { return REP_OF(mp(self))->length; }

static uint32_t str_size(void *self) { return slen(self); }
static const char *str_index_const(void *self, uint32_t i) { return mp(self) + i; }

static void str_leak_hard(void *self)
{
    char *d = mp(self);
    Rep *r = REP_OF(d);
    if (r == &g_empty.rep) {
        char *nd = rep_alloc(0);
        set_mp(self, nd);
        REP_OF(nd)->refcount = -1;
        return;
    }
    if (r->refcount > 0) {
        char *nd = rep_alloc(r->length);
        memcpy(nd, d, r->length);
        rep_release(d);
        set_mp(self, nd);
        r = REP_OF(nd);
    }
    r->refcount = -1;
}
static char *str_begin(void *self) { str_leak_hard(self); return mp(self); }
static char *str_end(void *self) { str_leak_hard(self); return mp(self) + slen(self); }
static char *str_at(void *self, uint32_t i)
{
    if (i >= slen(self))
        fastfive_throw_out_of_range("basic_string::at");
    str_leak_hard(self);
    return mp(self) + i;
}

static void *str_ctor_copy_cow(void *self, void *other)
{
    char *d = mp(other);
    if (REP_OF(d)->refcount < 0) {
        char *nd = rep_alloc(REP_OF(d)->length);
        memcpy(nd, d, REP_OF(d)->length);
        set_mp(self, nd);
        return self;
    }
    return str_ctor_copy(self, other);
}

static void str_rep_dispose(void *rep, const void *a)
{
    (void)a;
    Rep *r = rep;
    if (r != &g_empty.rep && __sync_fetch_and_add(&r->refcount, -1) <= 0)
        free(r);
}

static uint32_t find_mem(const char *h, uint32_t hl, uint32_t pos, const char *n, uint32_t nl)
{
    if (nl == 0)
        return pos <= hl ? pos : NPOS;
    for (uint32_t i = pos; i + nl <= hl; i++)
        if (h[i] == n[0] && !memcmp(h + i, n, nl))
            return i;
    return NPOS;
}
static uint32_t str_find_cstr(void *self, const char *s, uint32_t pos)
{
    return find_mem(mp(self), slen(self), pos, s, s ? (uint32_t)strlen(s) : 0);
}
static uint32_t str_find_str(void *self, void *other, uint32_t pos)
{
    return find_mem(mp(self), slen(self), pos, mp(other), slen(other));
}
static uint32_t str_find_char(void *self, int c, uint32_t pos)
{
    const char *d = mp(self);
    for (uint32_t i = pos, n = slen(self); i < n; i++)
        if (d[i] == (char)c)
            return i;
    return NPOS;
}
static uint32_t str_rfind_char(void *self, int c, uint32_t pos)
{
    const char *d = mp(self);
    uint32_t n = slen(self);
    if (!n)
        return NPOS;
    uint32_t i = pos < n - 1 ? pos : n - 1;
    for (;; i--) {
        if (d[i] == (char)c)
            return i;
        if (!i)
            break;
    }
    return NPOS;
}
static uint32_t str_find_last_of(void *self, const char *set, uint32_t pos)
{
    const char *d = mp(self);
    uint32_t n = slen(self);
    if (!n || !set || !*set)
        return NPOS;
    uint32_t i = pos < n - 1 ? pos : n - 1;
    for (;; i--) {
        if (strchr(set, d[i]) && d[i])
            return i;
        if (!i)
            break;
    }
    return NPOS;
}
static int str_compare_pn_str(void *self, uint32_t pos, uint32_t n, void *other)
{
    return str_compare_sub(self, pos, n, other, 0, NPOS);
}

char *str_substr_impl(void *self, uint32_t pos, uint32_t n)
{
    uint32_t l = slen(self);
    if (pos > l)
        fastfive_throw_out_of_range("basic_string::substr");
    if (n > l - pos)
        n = l - pos;
    return fastfive_std_string_new(mp(self) + pos, n);
}
extern void fastfive_str_substr(void);

static void str_splice(void *self, uint32_t pos, uint32_t n1, const char *s, uint32_t n2)
{
    char *d = mp(self);
    uint32_t l = REP_OF(d)->length;
    if (pos > l)
        fastfive_throw_out_of_range("basic_string::replace");
    if (n1 > l - pos)
        n1 = l - pos;
    char *nd = rep_alloc(l - n1 + n2);
    memcpy(nd, d, pos);
    if (n2)
        memcpy(nd + pos, s, n2);
    memcpy(nd + pos + n2, d + pos + n1, l - pos - n1);
    rep_release(d);
    set_mp(self, nd);
}
static void *str_erase(void *self, uint32_t pos, uint32_t n) { str_splice(self, pos, n, NULL, 0); return self; }
static void *str_replace_cstr(void *self, uint32_t pos, uint32_t n, const char *s)
{
    char *tmp = _strdup(s ? s : "");
    str_splice(self, pos, n, tmp, (uint32_t)strlen(tmp));
    free(tmp);
    return self;
}
static void *str_replace_str(void *self, uint32_t pos, uint32_t n, void *other)
{
    char *o = mp(other);
    uint32_t ol = REP_OF(o)->length;
    char *tmp = malloc(ol + 1);
    memcpy(tmp, o, ol);
    str_splice(self, pos, n, tmp, ol);
    free(tmp);
    return self;
}
static void *str_append_cstr_n(void *self, const char *s, uint32_t n) { str_append_bytes(self, s, n); return self; }
static void *str_assign_cstr(void *self, const char *s) { return str_op_assign_cstr(self, s); }
static void str_push_back(void *self, int c) { char ch = (char)c; str_append_bytes(self, &ch, 1); }
static void str_reserve(void *self, uint32_t cap)
{
    char *d = mp(self);
    Rep *r = REP_OF(d);
    if (cap <= r->capacity && r->refcount <= 0 && r != &g_empty.rep)
        return;
    uint32_t l = r->length, c = cap > l ? cap : l;
    Rep *nr = malloc(sizeof(Rep) + c + 1);
    nr->length = l;
    nr->capacity = c;
    nr->refcount = 0;
    memcpy(REP_DATA(nr), d, l + 1);
    rep_release(d);
    set_mp(self, REP_DATA(nr));
}

typedef uint32_t wch;
static struct { Rep rep; wch nul; } g_wempty = {{0, 0, 0}, 0};
#define WREP_DATA(rep) ((wch *)((char *)(rep) + sizeof(Rep)))

static wch *wmp(void *self) { return *(wch **)self; }
static void set_wmp(void *self, wch *d) { *(wch **)self = d; }
static wch *wrep_alloc(uint32_t len)
{
    Rep *r = malloc(sizeof(Rep) + (len + 1) * sizeof(wch));
    r->length = len;
    r->capacity = len;
    r->refcount = 0;
    wch *d = WREP_DATA(r);
    d[len] = 0;
    return d;
}
static void wrep_release(wch *d)
{
    Rep *r = REP_OF(d);
    if (r != &g_wempty.rep && __sync_fetch_and_add(&r->refcount, -1) <= 0)
        free(r);
}
static uint32_t wlen(const wch *s) { uint32_t n = 0; if (s) while (s[n]) n++; return n; }

wch *fastfive_std_wstring_new(const wch *s, uint32_t len)
{
    wch *d = wrep_alloc(len);
    if (s && len)
        memcpy(d, s, len * sizeof(wch));
    return d;
}
static void *wstr_ctor_default(void *self) { set_wmp(self, WREP_DATA(&g_wempty.rep)); return self; }
static void *wstr_ctor_cstr(void *self, const wch *s, void *a)
{
    (void)a;
    set_wmp(self, fastfive_std_wstring_new(s, wlen(s)));
    return self;
}
static void *wstr_ctor_copy(void *self, void *other)
{
    wch *d = wmp(other);
    Rep *r = REP_OF(d);
    if (r == &g_wempty.rep) {
        set_wmp(self, d);
    } else if (r->refcount < 0) {
        set_wmp(self, fastfive_std_wstring_new(d, r->length));
    } else {
        __sync_add_and_fetch(&r->refcount, 1);
        set_wmp(self, d);
    }
    return self;
}
static void wstr_dtor(void *self) { wrep_release(wmp(self)); }
static const wch *wstr_c_str(void *self) { return wmp(self); }
static void wstr_clear(void *self)
{
    wrep_release(wmp(self));
    set_wmp(self, WREP_DATA(&g_wempty.rep));
}
static void *wstr_op_assign(void *self, void *other)
{
    if (wmp(self) == wmp(other))
        return self;
    wch *old = wmp(self);
    wstr_ctor_copy(self, other);
    wrep_release(old);
    return self;
}
static void *walloc_noop(void *self) { return self; }

const host_symbol fastfive_host_symbols_str[] = {
    FN("__ZNSs4_Rep20_S_empty_rep_storageE", &g_empty.rep),
    FN("__ZNSs4_Rep10_M_destroyERKSaIcE", str_rep_destroy),

    FN("__ZNSsC1EPKcRKSaIcE", str_ctor_cstr),
    FN("__ZNSsC1Ev", str_ctor_default),
    FN("__ZNSsC1ERKSs", str_ctor_copy_cow),
    FN("__ZNSsD1Ev", str_dtor),

    FN("__ZNKSs5c_strEv", str_c_str),
    FN("__ZNKSs4dataEv", str_c_str),

    FN("__ZNSs5clearEv", str_clear),
    FN("__ZNSs6assignEPKcm", str_assign_cstr_n),
    FN("__ZNSs6assignERKSs", str_assign_str),
    FN("__ZNSsaSEPKc", str_op_assign_cstr),
    FN("__ZNSsaSERKSs", str_op_assign_str),
    FN("__ZNSs6appendEPKc", str_append_cstr),
    FN("__ZNSs6appendERKSs", str_append_str),
    FN("__ZNSspLEPKc", str_append_cstr),
    FN("__ZNKSs7compareEPKc", str_compare_cstr),
    FN("__ZNKSs7compareERKSs", str_compare_str),
    FN("__ZNSs4_Rep9_S_createEmmRKSaIcE", str_rep_create),

    FN("__ZNSs4_Rep10_M_disposeERKSaIcE", str_rep_dispose),
    FN("__ZNKSs4sizeEv", str_size),
    FN("__ZNKSs6lengthEv", str_size),
    FN("__ZNKSsixEm", str_index_const),
    FN("__ZNSs12_M_leak_hardEv", str_leak_hard),
    FN("__ZNSs5beginEv", str_begin),
    FN("__ZNSs3endEv", str_end),
    FN("__ZNSs2atEm", str_at),
    FN("__ZNKSs4findEPKcm", str_find_cstr),
    FN("__ZNKSs4findERKSsm", str_find_str),
    FN("__ZNKSs4findEcm", str_find_char),
    FN("__ZNKSs5rfindEcm", str_rfind_char),
    FN("__ZNKSs12find_last_ofEPKcm", str_find_last_of),
    FN("__ZNKSs7compareEmmRKSs", str_compare_pn_str),
    FN("__ZNKSs6substrEmm", fastfive_str_substr),
    FN("__ZNSs5eraseEmm", str_erase),
    FN("__ZNSs7replaceEmmPKc", str_replace_cstr),
    FN("__ZNSs7replaceEmmRKSs", str_replace_str),
    FN("__ZNSs6appendEPKcm", str_append_cstr_n),
    FN("__ZNSs6assignEPKc", str_assign_cstr),
    FN("__ZNSs9push_backEc", str_push_back),
    FN("__ZNSs7reserveEm", str_reserve),
    FN("__ZNSspLERKSs", str_append_str),

    FN("__ZNSbIwSt11char_traitsIwESaIwEEC1Ev", wstr_ctor_default),
    FN("__ZNSbIwSt11char_traitsIwESaIwEEC1EPKwRKS1_", wstr_ctor_cstr),
    FN("__ZNSbIwSt11char_traitsIwESaIwEEC1ERKS2_", wstr_ctor_copy),
    FN("__ZNSbIwSt11char_traitsIwESaIwEED1Ev", wstr_dtor),
    FN("__ZNKSbIwSt11char_traitsIwESaIwEE5c_strEv", wstr_c_str),
    FN("__ZNSbIwSt11char_traitsIwESaIwEE5clearEv", wstr_clear),
    FN("__ZNSbIwSt11char_traitsIwESaIwEEaSERKS2_", wstr_op_assign),
    FN("__ZNSaIwEC1Ev", walloc_noop),
    FN("__ZNSaIwED1Ev", walloc_noop),

    {NULL, NULL},
};
