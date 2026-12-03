#include <stdlib.h>
#include <string.h>
#include "compat.h"
#ifdef _WIN32
#include <winhttp.h>
#endif

#include "http.h"

#define GROW_MIN           4096
#define LOAD_WAIT_MS       1

static int cancelled(const http_body *b) { return b->cancel && *b->cancel; }

static int body_room(http_body *b, int want)
{
    if (b->max > b->cap && b->cap - 1 - b->len < want) {
        int cap = b->cap ? b->cap : GROW_MIN;
        while (cap < b->max && cap - 1 - b->len < want)
            cap = cap > b->max / 2 ? b->max : cap * 2;
        char *t = realloc(b->buf, (size_t)cap);
        if (t) {
            b->buf = t;
            b->cap = cap;
        }
    }
    return b->cap ? b->cap - 1 - b->len : 0;
}

static void body_took(http_body *b, int n)
{
    if (!b->buf)
        return;
    b->len += n;
    b->buf[b->len] = 0;
    if (b->got)
        InterlockedExchange(b->got, b->len);
}

#ifdef _WIN32
#define READ_CHUNK         65536
#define URL_MAX            2048

typedef HINTERNET (WINAPI *wh_open_fn)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
typedef HINTERNET (WINAPI *wh_connect_fn)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
typedef HINTERNET (WINAPI *wh_request_fn)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
typedef BOOL (WINAPI *wh_send_fn)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
typedef BOOL (WINAPI *wh_receive_fn)(HINTERNET, LPVOID);
typedef BOOL (WINAPI *wh_query_fn)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
typedef BOOL (WINAPI *wh_read_fn)(HINTERNET, LPVOID, DWORD, LPDWORD);
typedef BOOL (WINAPI *wh_close_fn)(HINTERNET);
typedef BOOL (WINAPI *wh_timeouts_fn)(HINTERNET, int, int, int, int);
static struct {
    int ok;
    wh_open_fn open;
    wh_connect_fn connect;
    wh_request_fn request;
    wh_send_fn send;
    wh_receive_fn receive;
    wh_query_fn query;
    wh_read_fn read;
    wh_close_fn close;
    wh_timeouts_fn timeouts;
} wh;

static void load_library(void)
{
    HMODULE m = LoadLibraryA("winhttp.dll");
    if (!m)
        return;
    wh.open = (wh_open_fn)(void *)GetProcAddress(m, "WinHttpOpen");
    wh.connect = (wh_connect_fn)(void *)GetProcAddress(m, "WinHttpConnect");
    wh.request = (wh_request_fn)(void *)GetProcAddress(m, "WinHttpOpenRequest");
    wh.send = (wh_send_fn)(void *)GetProcAddress(m, "WinHttpSendRequest");
    wh.receive = (wh_receive_fn)(void *)GetProcAddress(m, "WinHttpReceiveResponse");
    wh.query = (wh_query_fn)(void *)GetProcAddress(m, "WinHttpQueryHeaders");
    wh.read = (wh_read_fn)(void *)GetProcAddress(m, "WinHttpReadData");
    wh.close = (wh_close_fn)(void *)GetProcAddress(m, "WinHttpCloseHandle");
    wh.timeouts = (wh_timeouts_fn)(void *)GetProcAddress(m, "WinHttpSetTimeouts");
    wh.ok = wh.open && wh.connect && wh.request && wh.send && wh.receive && wh.query && wh.read && wh.close && wh.timeouts;
}

static int transport_ok(void) { return wh.ok; }

static void widen(wchar_t *d, size_t n, const char *s)
{
    size_t k = 0;
    for (; s[k] && k + 1 < n; k++)
        d[k] = (wchar_t)(unsigned char)s[k];
    d[k] = 0;
}

static int url_split(const char *url, int *secure, wchar_t *host, size_t hcap, int *port, wchar_t *path, size_t pcap)
{
    const char *p = url;
    if (!_strnicmp(p, "https://", 8)) {
        *secure = 1;
        *port = INTERNET_DEFAULT_HTTPS_PORT;
        p += 8;
    } else if (!_strnicmp(p, "http://", 7)) {
        *secure = 0;
        *port = INTERNET_DEFAULT_HTTP_PORT;
        p += 7;
    } else
        return 0;
    size_t k = 0;
    while (*p && *p != '/' && *p != ':' && k + 1 < hcap)
        host[k++] = (wchar_t)(unsigned char)*p++;
    host[k] = 0;
    if (*p == ':') {
        *port = atoi(p + 1);
        while (*p && *p != '/')
            p++;
    }
    k = 0;
    if (*p != '/' && k + 1 < pcap)
        path[k++] = L'/';
    while (*p && k + 1 < pcap)
        path[k++] = (wchar_t)(unsigned char)*p++;
    path[k] = 0;
    return host[0] != 0;
}

int http_do(const char *method, const char *url, const char *body, http_body *out, const http_options *opt)
{
    int secure, port, status = -1;
    wchar_t host[256], path[URL_MAX], wmethod[8], agent[64];
    if (!url_split(url, &secure, host, sizeof host / sizeof *host, &port, path, sizeof path / sizeof *path))
        return -1;
    widen(wmethod, sizeof wmethod / sizeof *wmethod, method);
    widen(agent, sizeof agent / sizeof *agent, opt->agent);
    HINTERNET s = wh.open(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? wh.connect(s, host, (INTERNET_PORT)port, 0) : NULL;
    HINTERNET r = c ? wh.request(c, wmethod, path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 secure ? WINHTTP_FLAG_SECURE : 0) : NULL;
    if (r) {
        wh.timeouts(r, opt->timeout_ms, opt->timeout_ms, opt->timeout_ms, opt->timeout_ms);
        DWORD blen = body ? (DWORD)strlen(body) : 0;
        const wchar_t *hdr = body ? L"Content-Type: application/json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS;
        if (wh.send(r, hdr, body ? (DWORD)-1L : 0, (LPVOID)body, blen, blen, 0) && wh.receive(r, NULL)) {
            DWORD code = 0, cl = sizeof code;
            if (wh.query(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &cl,
                         WINHTTP_NO_HEADER_INDEX))
                status = (int)code;
            DWORD got = 0, t0 = GetTickCount();
            int room;
            while ((room = body_room(out, READ_CHUNK)) > 0 && !cancelled(out)) {
                if (opt->total_ms && GetTickCount() - t0 > (DWORD)opt->total_ms) {
                    status = -1;
                    break;
                }
                if (!wh.read(r, out->buf + out->len, (DWORD)(room < READ_CHUNK ? room : READ_CHUNK), &got)) {
                    status = -1;
                    break;
                }
                if (!got)
                    break;
                body_took(out, (int)got);
            }
            if (cancelled(out))
                status = -1;
        }
        wh.close(r);
    }
    if (c)
        wh.close(c);
    if (s)
        wh.close(s);
    return status;
}
#else
#define CURLOPT_WRITEDATA_      10001
#define CURLOPT_URL_            10002
#define CURLOPT_POSTFIELDS_     10015
#define CURLOPT_USERAGENT_      10018
#define CURLOPT_HTTPHEADER_     10023
#define CURLOPT_CUSTOMREQUEST_  10036
#define CURLOPT_WRITEFUNCTION_  20011
#define CURLOPT_LOW_SPEED_LIMIT_ 19
#define CURLOPT_LOW_SPEED_TIME_ 20
#define CURLOPT_FOLLOWLOCATION_ 52
#define CURLOPT_MAXREDIRS_      68
#define CURLOPT_NOSIGNAL_       99
#define CURLOPT_TIMEOUT_MS_     155
#define CURLOPT_CONNECTTIMEOUT_MS_ 156
#define CURLOPT_REDIR_PROTOCOLS_ 182
#define CURLPROTO_HTTPS_        2L
#define CURLINFO_RESPONSE_CODE_ 0x200002
#define CURL_GLOBAL_DEFAULT_    3
#define REDIRECTS_MAX           5
#define MS_PER_S                1000
typedef void *(*curl_init_fn)(void);
typedef int (*curl_setopt_fn)(void *, int, ...);
typedef int (*curl_perform_fn)(void *);
typedef int (*curl_getinfo_fn)(void *, int, ...);
typedef void (*curl_cleanup_fn)(void *);
typedef void *(*curl_slist_append_fn)(void *, const char *);
typedef void (*curl_slist_free_fn)(void *);
typedef int (*curl_global_fn)(long);
static struct {
    int ok;
    curl_init_fn init;
    curl_setopt_fn setopt;
    curl_perform_fn perform;
    curl_getinfo_fn getinfo;
    curl_cleanup_fn cleanup;
    curl_slist_append_fn slist_append;
    curl_slist_free_fn slist_free;
} cu;

static void load_library(void)
{
    void *m = dlopen("libcurl.so.4", RTLD_NOW);
    if (!m)
        return;
    curl_global_fn global = (curl_global_fn)dlsym(m, "curl_global_init");
    cu.init = (curl_init_fn)dlsym(m, "curl_easy_init");
    cu.setopt = (curl_setopt_fn)dlsym(m, "curl_easy_setopt");
    cu.perform = (curl_perform_fn)dlsym(m, "curl_easy_perform");
    cu.getinfo = (curl_getinfo_fn)dlsym(m, "curl_easy_getinfo");
    cu.cleanup = (curl_cleanup_fn)dlsym(m, "curl_easy_cleanup");
    cu.slist_append = (curl_slist_append_fn)dlsym(m, "curl_slist_append");
    cu.slist_free = (curl_slist_free_fn)dlsym(m, "curl_slist_free_all");
    cu.ok = global && cu.init && cu.setopt && cu.perform && cu.getinfo && cu.cleanup && cu.slist_append && cu.slist_free;
    if (cu.ok)
        global(CURL_GLOBAL_DEFAULT_);
}

static int transport_ok(void) { return cu.ok; }

static size_t curl_write(char *p, size_t size, size_t n, void *arg)
{
    http_body *b = arg;
    size_t k = size * n;
    if (cancelled(b))
        return 0;
    size_t room = (size_t)body_room(b, (int)k);
    size_t take = k < room ? k : room;
    memcpy(b->buf + b->len, p, take);
    body_took(b, (int)take);
    return k;
}

int http_do(const char *method, const char *url, const char *body, http_body *out, const http_options *opt)
{
    void *h = cu.init();
    if (!h)
        return -1;
    void *hdr = NULL;
    cu.setopt(h, CURLOPT_URL_, url);
    cu.setopt(h, CURLOPT_USERAGENT_, opt->agent);
    cu.setopt(h, CURLOPT_NOSIGNAL_, 1L);
    if (opt->total_ms)
        cu.setopt(h, CURLOPT_TIMEOUT_MS_, (long)opt->total_ms);
    cu.setopt(h, CURLOPT_CONNECTTIMEOUT_MS_, (long)opt->timeout_ms);
    cu.setopt(h, CURLOPT_LOW_SPEED_LIMIT_, 1L);
    cu.setopt(h, CURLOPT_LOW_SPEED_TIME_, (long)(opt->timeout_ms + MS_PER_S - 1) / MS_PER_S);
    cu.setopt(h, CURLOPT_WRITEFUNCTION_, curl_write);
    cu.setopt(h, CURLOPT_WRITEDATA_, out);
    if (body) {
        hdr = cu.slist_append(NULL, "Content-Type: application/json");
        cu.setopt(h, CURLOPT_HTTPHEADER_, hdr);
        cu.setopt(h, CURLOPT_POSTFIELDS_, body);
    } else {
        cu.setopt(h, CURLOPT_FOLLOWLOCATION_, 1L);
        cu.setopt(h, CURLOPT_MAXREDIRS_, (long)REDIRECTS_MAX);
        cu.setopt(h, CURLOPT_REDIR_PROTOCOLS_, CURLPROTO_HTTPS_);
    }
    cu.setopt(h, CURLOPT_CUSTOMREQUEST_, method);
    long code = -1;
    if (!cu.perform(h))
        cu.getinfo(h, CURLINFO_RESPONSE_CODE_, &code);
    if (hdr)
        cu.slist_free(hdr);
    cu.cleanup(h);
    return (int)code;
}
#endif

int http_load(void)
{
    static volatile LONG state;
    enum { UNTRIED, LOADING, LOADED };
    if (InterlockedCompareExchange(&state, LOADING, UNTRIED) == UNTRIED) {
        load_library();
        InterlockedExchange(&state, LOADED);
    }
    while (state != LOADED)
        Sleep(LOAD_WAIT_MS);
    return transport_ok();
}
