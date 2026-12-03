#include "netsock.h"
#include <ctype.h>
#include <errno.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wctype.h>
#include "compat.h"

#include "log.h"
#include "p2p.h"
#include "shims.h"

#define FN(mach_name, host_fn) {mach_name, (void *)(host_fn)}

#define MAC_EBADF 9
#define MAC_EACCES 13
#define MAC_EFAULT 14
#define MAC_EINVAL 22
#define MAC_EPIPE 32
#define MAC_EAGAIN 35
#define MAC_EINPROGRESS 36
#define MAC_EALREADY 37
#define MAC_ENOTSOCK 38
#define MAC_EDESTADDRREQ 39
#define MAC_EMSGSIZE 40
#define MAC_EPROTOTYPE 41
#define MAC_ENOPROTOOPT 42
#define MAC_EPROTONOSUPPORT 43
#define MAC_EAFNOSUPPORT 47
#define MAC_EADDRINUSE 48
#define MAC_EADDRNOTAVAIL 49
#define MAC_ENETDOWN 50
#define MAC_ENETUNREACH 51
#define MAC_ENETRESET 52
#define MAC_ECONNABORTED 53
#define MAC_ECONNRESET 54
#define MAC_ENOBUFS 55
#define MAC_EISCONN 56
#define MAC_ENOTCONN 57
#define MAC_ETIMEDOUT 60
#define MAC_ECONNREFUSED 61
#define MAC_EHOSTUNREACH 65
#define MAC_EOPNOTSUPP 102
#define MAC_EAI_NONAME 8
#define MAC_EAI_SERVICE 9
#define MAC_EAI_MEMORY 6

#define MAC_AF_INET 2
#define MAC_SOCK_STREAM 1
#define MAC_SOCK_DGRAM 2
#define MAC_IPPROTO_TCP 6
#define MAC_IPPROTO_UDP 17
#define MAC_SOL_SOCKET 0xffff
#define MAC_SO_REUSEADDR 0x0004
#define MAC_SO_KEEPALIVE 0x0008
#define MAC_SO_BROADCAST 0x0020
#define MAC_SO_REUSEPORT 0x0200
#define MAC_SO_SNDBUF 0x1001
#define MAC_SO_RCVBUF 0x1002
#define MAC_SO_SNDTIMEO 0x1005
#define MAC_SO_RCVTIMEO 0x1006
#define MAC_SO_ERROR 0x1007
#define MAC_SO_NOSIGPIPE 0x1022
#define MAC_TCP_NODELAY 0x01
#define MAC_F_GETFL 3
#define MAC_F_SETFL 4
#define MAC_O_RDWR 0x0002
#define MAC_O_NONBLOCK 0x0004
#define MAC_FIONBIO 0x8004667eu
#define MAC_FIONREAD 0x4004667fu
#define MAC_MSG_PEEK 0x2
#define MAC_MSG_DONTWAIT 0x80
#define MAC_AI_PASSIVE 0x1
#define MAC_SOCKADDR_LEN 16
#define MAC_FD_BITS 32
#define MAC_FD_MAX 1024
#define MAC_HOSTENT_ADDR 4

#define SOCK_FD_BASE 896
#define SOCK_MAX 128
#define SELECT_SLICE_MS 10
#define SELECT_IDLE_CAP_MS 100
#define BLOCK_SLICE_MS 50
#define NAME_LEN 20

#define NET_LOOPBACK 0x7f000000u
#define NET_PRIV10 0x0a000000u
#define NET_PRIV172 0xac100000u
#define NET_PRIV192 0xc0a80000u
#define NET_LINK 0xa9fe0000u
#define MASK8 0xff000000u
#define MASK12 0xfff00000u
#define MASK16 0xffff0000u

#pragma pack(push, 1)
typedef struct {
    uint8_t len, family;
    uint16_t port;
    uint32_t addr;
    uint8_t zero[8];
} mac_sockaddr_in;
#pragma pack(pop)

typedef struct {
    int32_t flags, family, socktype, protocol;
    uint32_t addrlen;
    char *canonname;
    mac_sockaddr_in *addr;
    void *next;
} mac_addrinfo;

typedef struct {
    mac_addrinfo ai;
    mac_sockaddr_in sa;
} mac_addrinfo_block;

typedef struct {
    int used, type, nonblock, bound;
    ns_sock s;
    uint16_t lport;
} gsock;

static void set_errno(int e) { errno = e; }

static gsock g_socks[SOCK_MAX];
static CRITICAL_SECTION g_socks_lock;
static INIT_ONCE g_socks_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK socks_init(PINIT_ONCE o, void *p, void **c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&g_socks_lock);
    return TRUE;
}

static int g_net_logged;
static void net_note(const char *what)
{
    if (!g_net_logged) {
        g_net_logged = 1;
        fastfive_log("[net] %s: MULTIPLAYER=0, networking is off\n", what);
    }
}

static int g_far_logged;
static void far_note(void)
{
    if (!g_far_logged) {
        g_far_logged = 1;
        fastfive_log("[net] a connection outside the local network was refused (only LAN and room players are reached)\n");
    }
}

static int net_on(const char *what)
{
    if (p2p_enabled() && fastfive_net_startup())
        return 1;
    net_note(what);
    return 0;
}

static int net_fail(void) { set_errno(MAC_ENETDOWN); return -1; }

static gsock *gs(int fd)
{
    int i = fd - SOCK_FD_BASE;
    return i >= 0 && i < SOCK_MAX && g_socks[i].used ? &g_socks[i] : NULL;
}

static int native_errno(int e)
{
    static const struct { int from, to; } map[] = {
#ifdef _WIN32
        {WSAEWOULDBLOCK, MAC_EAGAIN}, {WSAEINPROGRESS, MAC_EINPROGRESS}, {WSAEALREADY, MAC_EALREADY},
        {WSAENOTSOCK, MAC_ENOTSOCK}, {WSAEDESTADDRREQ, MAC_EDESTADDRREQ}, {WSAEMSGSIZE, MAC_EMSGSIZE},
        {WSAEPROTOTYPE, MAC_EPROTOTYPE}, {WSAENOPROTOOPT, MAC_ENOPROTOOPT}, {WSAEPROTONOSUPPORT, MAC_EPROTONOSUPPORT},
        {WSAEOPNOTSUPP, MAC_EOPNOTSUPP}, {WSAEAFNOSUPPORT, MAC_EAFNOSUPPORT}, {WSAEADDRINUSE, MAC_EADDRINUSE},
        {WSAEADDRNOTAVAIL, MAC_EADDRNOTAVAIL}, {WSAENETDOWN, MAC_ENETDOWN}, {WSAENETUNREACH, MAC_ENETUNREACH},
        {WSAENETRESET, MAC_ENETRESET}, {WSAECONNABORTED, MAC_ECONNABORTED}, {WSAECONNRESET, MAC_ECONNRESET},
        {WSAENOBUFS, MAC_ENOBUFS}, {WSAEISCONN, MAC_EISCONN}, {WSAENOTCONN, MAC_ENOTCONN},
        {WSAETIMEDOUT, MAC_ETIMEDOUT}, {WSAECONNREFUSED, MAC_ECONNREFUSED}, {WSAEHOSTUNREACH, MAC_EHOSTUNREACH},
        {WSAEINVAL, MAC_EINVAL}, {WSAEBADF, MAC_EBADF}, {WSAEACCES, MAC_EACCES}, {WSAEFAULT, MAC_EFAULT},
        {WSAESHUTDOWN, MAC_EPIPE},
#else
        {EAGAIN, MAC_EAGAIN}, {EINPROGRESS, MAC_EINPROGRESS}, {EALREADY, MAC_EALREADY}, {ENOTSOCK, MAC_ENOTSOCK},
        {EDESTADDRREQ, MAC_EDESTADDRREQ}, {EMSGSIZE, MAC_EMSGSIZE}, {EPROTOTYPE, MAC_EPROTOTYPE},
        {ENOPROTOOPT, MAC_ENOPROTOOPT}, {EPROTONOSUPPORT, MAC_EPROTONOSUPPORT}, {EOPNOTSUPP, MAC_EOPNOTSUPP},
        {EAFNOSUPPORT, MAC_EAFNOSUPPORT}, {EADDRINUSE, MAC_EADDRINUSE}, {EADDRNOTAVAIL, MAC_EADDRNOTAVAIL},
        {ENETDOWN, MAC_ENETDOWN}, {ENETUNREACH, MAC_ENETUNREACH}, {ENETRESET, MAC_ENETRESET},
        {ECONNABORTED, MAC_ECONNABORTED}, {ECONNRESET, MAC_ECONNRESET}, {ENOBUFS, MAC_ENOBUFS}, {EISCONN, MAC_EISCONN},
        {ENOTCONN, MAC_ENOTCONN}, {ETIMEDOUT, MAC_ETIMEDOUT}, {ECONNREFUSED, MAC_ECONNREFUSED},
        {EHOSTUNREACH, MAC_EHOSTUNREACH}, {EINVAL, MAC_EINVAL}, {EBADF, MAC_EBADF}, {EACCES, MAC_EACCES},
        {EFAULT, MAC_EFAULT}, {EPIPE, MAC_EPIPE},
#endif
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; i++)
        if (map[i].from == e)
            return map[i].to;
    return MAC_EINVAL;
}

static int sock_fail(void) { set_errno(native_errno(ns_error())); return -1; }

static int sa_from_mac(const void *p, uint32_t len, struct sockaddr_in *out)
{
    const mac_sockaddr_in *m = p;
    if (!m || len < 8 || m->family != MAC_AF_INET)
        return 0;
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = m->port;
    out->sin_addr.s_addr = m->addr;
    return 1;
}

static void sa_to_mac(uint32_t addr, uint16_t port, void *p, uint32_t *lenp)
{
    if (!p || !lenp)
        return;
    mac_sockaddr_in m;
    memset(&m, 0, sizeof m);
    m.len = MAC_SOCKADDR_LEN;
    m.family = MAC_AF_INET;
    m.port = port;
    m.addr = addr;
    uint32_t n = *lenp < sizeof m ? *lenp : sizeof m;
    memcpy(p, &m, n);
    *lenp = sizeof m;
}

static int addr_near(uint32_t be)
{
    uint32_t a = ntohl(be);
    return !a || p2p_is_broadcast(be) || (a & MASK8) == NET_LOOPBACK || (a & MASK8) == NET_PRIV10 ||
           (a & MASK12) == NET_PRIV172 || (a & MASK16) == NET_PRIV192 || (a & MASK16) == NET_LINK;
}

static void sock_note_port(gsock *g)
{
    struct sockaddr_in a;
    ns_len al = sizeof a;
    if (!getsockname(g->s, (struct sockaddr *)&a, &al)) {
        g->lport = a.sin_port;
        g->bound = a.sin_port != 0;
    }
}

static int sock_bind_any(gsock *g)
{
    if (g->bound)
        return 1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    if (bind(g->s, (struct sockaddr *)&a, sizeof a))
        return 0;
    sock_note_port(g);
    return g->bound;
}

static int shim_socket(int dom, int type, int proto)
{
    if (!net_on("socket"))
        return net_fail();
    if (dom != MAC_AF_INET) {
        set_errno(MAC_EAFNOSUPPORT);
        return -1;
    }
    if (type != MAC_SOCK_STREAM && type != MAC_SOCK_DGRAM) {
        set_errno(MAC_EPROTOTYPE);
        return -1;
    }
    int p = proto ? proto : type == MAC_SOCK_STREAM ? MAC_IPPROTO_TCP : MAC_IPPROTO_UDP;
    ns_sock s = socket(AF_INET, type == MAC_SOCK_STREAM ? SOCK_STREAM : SOCK_DGRAM, p == MAC_IPPROTO_TCP ? IPPROTO_TCP : IPPROTO_UDP);
    if (s == NS_BAD)
        return sock_fail();
    ns_set_nonblock(s, 1);
#ifdef _WIN32
    if (type == MAC_SOCK_DGRAM) {
        BOOL off = FALSE;
        DWORD got = 0;
        WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof off, NULL, 0, &got, NULL, NULL);
    }
#endif
    InitOnceExecuteOnce(&g_socks_once, socks_init, NULL, NULL);
    EnterCriticalSection(&g_socks_lock);
    int fd = -1;
    for (int i = 0; i < SOCK_MAX && fd < 0; i++)
        if (!g_socks[i].used) {
            memset(&g_socks[i], 0, sizeof g_socks[i]);
            g_socks[i].used = 1;
            g_socks[i].s = s;
            g_socks[i].type = type;
            fd = SOCK_FD_BASE + i;
        }
    LeaveCriticalSection(&g_socks_lock);
    if (fd < 0) {
        ns_close(s);
        set_errno(MAC_ENOBUFS);
        return -1;
    }
    return fd;
}

static int sock_wait(gsock *g, int for_write, int ms)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(g->s, &set);
    struct timeval tv = {ms / 1000, (ms % 1000) * 1000};
    return select((int)g->s + 1, for_write ? NULL : &set, for_write ? &set : NULL, NULL, &tv);
}

static int tunnel_ready(gsock *g)
{
    return g->type == MAC_SOCK_DGRAM && g->bound && p2p_tunnel_active() && p2p_ready(g->lport);
}

static int shim_bind(int fd, const void *addr, uint32_t len)
{
    gsock *g = gs(fd);
    struct sockaddr_in a;
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    if (!sa_from_mac(addr, len, &a)) {
        set_errno(MAC_EINVAL);
        return -1;
    }
    if (bind(g->s, (struct sockaddr *)&a, sizeof a))
        return sock_fail();
    sock_note_port(g);
    return 0;
}

static int shim_connect(int fd, const void *addr, uint32_t len)
{
    gsock *g = gs(fd);
    struct sockaddr_in a;
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    if (!sa_from_mac(addr, len, &a)) {
        set_errno(MAC_EINVAL);
        return -1;
    }
    if (p2p_is_virtual(a.sin_addr.s_addr)) {
        set_errno(MAC_EOPNOTSUPP);
        return -1;
    }
    if (!addr_near(a.sin_addr.s_addr)) {
        far_note();
        set_errno(MAC_ENETUNREACH);
        return -1;
    }
    if (!connect(g->s, (struct sockaddr *)&a, sizeof a)) {
        sock_note_port(g);
        return 0;
    }
    int e = ns_error();
#ifdef _WIN32
    int pending = e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
#else
    int pending = e == EINPROGRESS;
#endif
    if (!pending)
        return sock_fail();
    if (g->nonblock) {
        set_errno(MAC_EINPROGRESS);
        return -1;
    }
    while (sock_wait(g, 1, BLOCK_SLICE_MS) == 0) {
    }
    int err = 0;
    ns_len el = sizeof err;
    getsockopt(g->s, SOL_SOCKET, SO_ERROR, (char *)&err, &el);
    if (err) {
        set_errno(native_errno(err));
        return -1;
    }
    sock_note_port(g);
    return 0;
}

static int shim_listen(int fd, int backlog)
{
    gsock *g = gs(fd);
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    return listen(g->s, backlog) ? sock_fail() : 0;
}

static int shim_accept(int fd, void *addr, uint32_t *lenp)
{
    gsock *g = gs(fd);
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    for (;;) {
        struct sockaddr_in a;
        ns_len al = sizeof a;
        ns_sock s = accept(g->s, (struct sockaddr *)&a, &al);
        if (s != NS_BAD) {
            ns_set_nonblock(s, 1);
            EnterCriticalSection(&g_socks_lock);
            int nfd = -1;
            for (int i = 0; i < SOCK_MAX && nfd < 0; i++)
                if (!g_socks[i].used) {
                    memset(&g_socks[i], 0, sizeof g_socks[i]);
                    g_socks[i].used = 1;
                    g_socks[i].s = s;
                    g_socks[i].type = MAC_SOCK_STREAM;
                    nfd = SOCK_FD_BASE + i;
                }
            LeaveCriticalSection(&g_socks_lock);
            if (nfd < 0) {
                ns_close(s);
                set_errno(MAC_ENOBUFS);
                return -1;
            }
            sock_note_port(gs(nfd));
            sa_to_mac(a.sin_addr.s_addr, a.sin_port, addr, lenp);
            return nfd;
        }
        if (!ns_would_block(ns_error()) || g->nonblock)
            return sock_fail();
        sock_wait(g, 0, BLOCK_SLICE_MS);
    }
}

static int shim_sendto(int fd, const void *buf, size_t n, int flags, const void *to, uint32_t tolen)
{
    (void)flags;
    gsock *g = gs(fd);
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    if (!to)
        return (int)send(g->s, (const char *)buf, (int)n, 0) < 0 ? sock_fail() : (int)n;
    struct sockaddr_in a;
    if (!sa_from_mac(to, tolen, &a)) {
        set_errno(MAC_EINVAL);
        return -1;
    }
    uint32_t dst = a.sin_addr.s_addr;
    if (g->type == MAC_SOCK_DGRAM && p2p_tunnel_active() && (p2p_is_broadcast(dst) || p2p_is_virtual(dst))) {
        if (!sock_bind_any(g))
            return sock_fail();
        if (p2p_send(dst, g->lport, a.sin_port, buf, (int)n) < 0) {
            set_errno(MAC_EHOSTUNREACH);
            return -1;
        }
        return (int)n;
    }
    if (p2p_is_virtual(dst)) {
        set_errno(MAC_EHOSTUNREACH);
        return -1;
    }
    if (!addr_near(dst)) {
        far_note();
        set_errno(MAC_ENETUNREACH);
        return -1;
    }
    int r = sendto(g->s, (const char *)buf, (int)n, 0, (struct sockaddr *)&a, sizeof a);
    if (r < 0)
        return sock_fail();
    if (!g->bound)
        sock_note_port(g);
    return r;
}

static int shim_send(int fd, const void *buf, size_t n, int flags)
{
    return shim_sendto(fd, buf, n, flags, NULL, 0);
}

static int shim_recvfrom(int fd, void *buf, size_t n, int flags, void *from, uint32_t *fromlen)
{
    gsock *g = gs(fd);
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    int nf = (flags & MAC_MSG_PEEK) ? MSG_PEEK : 0;
    for (;;) {
        if (tunnel_ready(g) && !(flags & MAC_MSG_PEEK)) {
            uint32_t src;
            uint16_t sport;
            int k = p2p_pop(g->lport, buf, (int)n, &src, &sport);
            if (k >= 0) {
                sa_to_mac(src, sport, from, fromlen);
                return k;
            }
        }
        struct sockaddr_in a;
        ns_len al = sizeof a;
        int r = recvfrom(g->s, (char *)buf, (int)n, nf, (struct sockaddr *)&a, &al);
        if (r >= 0) {
            if (from && fromlen && al >= (ns_len)sizeof a)
                sa_to_mac(a.sin_addr.s_addr, a.sin_port, from, fromlen);
            else if (fromlen)
                *fromlen = 0;
            return r;
        }
        int e = ns_error();
#ifdef _WIN32
        if (e == WSAEMSGSIZE) {
            sa_to_mac(a.sin_addr.s_addr, a.sin_port, from, fromlen);
            return (int)n;
        }
        if (e == WSAECONNRESET && g->type == MAC_SOCK_DGRAM)
            continue;
#endif
        if (!ns_would_block(e) || g->nonblock || (flags & MAC_MSG_DONTWAIT))
            return sock_fail();
        if (!tunnel_ready(g))
            sock_wait(g, 0, p2p_tunnel_active() ? SELECT_SLICE_MS : BLOCK_SLICE_MS);
    }
}

static int shim_recv(int fd, void *buf, size_t n, int flags)
{
    uint32_t len = 0;
    return shim_recvfrom(fd, buf, n, flags, NULL, &len);
}

static int sock_level_opt(int level, int opt, int *nl, int *no)
{
    if (level == MAC_SOL_SOCKET) {
        *nl = SOL_SOCKET;
        switch (opt) {
        case MAC_SO_REUSEADDR: *no = SO_REUSEADDR; return 1;
        case MAC_SO_KEEPALIVE: *no = SO_KEEPALIVE; return 1;
        case MAC_SO_BROADCAST: *no = SO_BROADCAST; return 1;
        case MAC_SO_SNDBUF: *no = SO_SNDBUF; return 1;
        case MAC_SO_RCVBUF: *no = SO_RCVBUF; return 1;
        case MAC_SO_SNDTIMEO: *no = SO_SNDTIMEO; return 1;
        case MAC_SO_RCVTIMEO: *no = SO_RCVTIMEO; return 1;
        case MAC_SO_ERROR: *no = SO_ERROR; return 1;
        }
        return 0;
    }
    if (level == MAC_IPPROTO_TCP && opt == MAC_TCP_NODELAY) {
        *nl = IPPROTO_TCP;
        *no = TCP_NODELAY;
        return 1;
    }
    return 0;
}

static int shim_setsockopt(int fd, int level, int opt, const void *val, uint32_t len)
{
    gsock *g = gs(fd);
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    if (level == MAC_SOL_SOCKET && (opt == MAC_SO_NOSIGPIPE || opt == MAC_SO_REUSEPORT))
        return 0;
    int nl, no;
    if (!sock_level_opt(level, opt, &nl, &no)) {
        set_errno(MAC_ENOPROTOOPT);
        return -1;
    }
    if (no == SO_SNDTIMEO || no == SO_RCVTIMEO) {
        const int32_t *tv = val;
        if (!tv || len < 8) {
            set_errno(MAC_EINVAL);
            return -1;
        }
#ifdef _WIN32
        DWORD ms = (DWORD)(tv[0] * 1000 + tv[1] / 1000);
        return setsockopt(g->s, nl, no, (const char *)&ms, sizeof ms) ? sock_fail() : 0;
#else
        struct timeval t = {tv[0], tv[1]};
        return setsockopt(g->s, nl, no, &t, sizeof t) ? sock_fail() : 0;
#endif
    }
    int v = val && len >= 4 ? *(const int *)val : 0;
    return setsockopt(g->s, nl, no, (const char *)&v, sizeof v) ? sock_fail() : 0;
}

static int shim_getsockopt(int fd, int level, int opt, void *val, uint32_t *lenp)
{
    gsock *g = gs(fd);
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    int nl, no;
    if (!val || !lenp || *lenp < 4 || !sock_level_opt(level, opt, &nl, &no) || no == SO_SNDTIMEO || no == SO_RCVTIMEO) {
        set_errno(MAC_ENOPROTOOPT);
        return -1;
    }
    int v = 0;
    ns_len vl = sizeof v;
    if (getsockopt(g->s, nl, no, (char *)&v, &vl))
        return sock_fail();
    if (no == SO_ERROR && v)
        v = native_errno(v);
    *(int *)val = v;
    *lenp = 4;
    return 0;
}

static int shim_getsockname(int fd, void *addr, uint32_t *lenp)
{
    gsock *g = gs(fd);
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    struct sockaddr_in a;
    ns_len al = sizeof a;
    if (getsockname(g->s, (struct sockaddr *)&a, &al))
        return sock_fail();
    sa_to_mac(a.sin_addr.s_addr, a.sin_port, addr, lenp);
    return 0;
}

static int shim_getpeername(int fd, void *addr, uint32_t *lenp)
{
    gsock *g = gs(fd);
    if (!g) {
        set_errno(MAC_EBADF);
        return -1;
    }
    struct sockaddr_in a;
    ns_len al = sizeof a;
    if (getpeername(g->s, (struct sockaddr *)&a, &al))
        return sock_fail();
    sa_to_mac(a.sin_addr.s_addr, a.sin_port, addr, lenp);
    return 0;
}

static int fd_isset(const uint32_t *set, int fd) { return set && (set[fd / MAC_FD_BITS] >> (fd % MAC_FD_BITS)) & 1u; }
static void fd_clr(uint32_t *set, int fd) { if (set) set[fd / MAC_FD_BITS] &= ~(1u << (fd % MAC_FD_BITS)); }

static int shim_select(int n, uint32_t *r, uint32_t *w, uint32_t *e, const int32_t *tv)
{
    long ms = tv ? (long)tv[0] * 1000 + tv[1] / 1000 : -1;
    if (n > MAC_FD_MAX)
        n = MAC_FD_MAX;
    int have = 0;
    for (int fd = SOCK_FD_BASE; fd < n; fd++)
        if (gs(fd) && (fd_isset(r, fd) || fd_isset(w, fd) || fd_isset(e, fd)))
            have = 1;
    if (!have) {
        if (ms > 0)
            Sleep(ms > SELECT_IDLE_CAP_MS ? SELECT_IDLE_CAP_MS : (DWORD)ms);
        for (int fd = 0; fd < n; fd++) {
            fd_clr(r, fd);
            fd_clr(w, fd);
            fd_clr(e, fd);
        }
        return 0;
    }
    DWORD t0 = GetTickCount();
    for (;;) {
        fd_set nr, nw, ne;
        FD_ZERO(&nr);
        FD_ZERO(&nw);
        FD_ZERO(&ne);
        int maxs = 0, virt = 0;
        for (int fd = SOCK_FD_BASE; fd < n; fd++) {
            gsock *g = gs(fd);
            if (!g)
                continue;
            if (fd_isset(r, fd)) {
                FD_SET(g->s, &nr);
                virt |= tunnel_ready(g);
            }
            if (fd_isset(w, fd))
                FD_SET(g->s, &nw);
            if (fd_isset(e, fd))
                FD_SET(g->s, &ne);
            if ((int)g->s > maxs)
                maxs = (int)g->s;
        }
        long left = ms < 0 ? SELECT_SLICE_MS : ms - (long)(GetTickCount() - t0);
        if (left < 0)
            left = 0;
        long slice = virt ? 0 : p2p_tunnel_active() && left > SELECT_SLICE_MS ? SELECT_SLICE_MS : left;
        struct timeval t = {slice / 1000, (slice % 1000) * 1000};
        int k = select(maxs + 1, &nr, &nw, &ne, &t);
        if (k < 0)
            return sock_fail();
        int total = 0;
        for (int fd = SOCK_FD_BASE; fd < n; fd++) {
            gsock *g = gs(fd);
            if (!g)
                continue;
            if (fd_isset(r, fd) && (FD_ISSET(g->s, &nr) || tunnel_ready(g)))
                total++;
            if (fd_isset(w, fd) && FD_ISSET(g->s, &nw))
                total++;
            if (fd_isset(e, fd) && FD_ISSET(g->s, &ne))
                total++;
        }
        int done = total || (ms >= 0 && (long)(GetTickCount() - t0) >= ms);
        if (!done)
            continue;
        for (int fd = 0; fd < n; fd++) {
            gsock *g = fd >= SOCK_FD_BASE ? gs(fd) : NULL;
            if (!g) {
                fd_clr(r, fd);
                fd_clr(w, fd);
                fd_clr(e, fd);
                continue;
            }
            if (fd_isset(r, fd) && !(FD_ISSET(g->s, &nr) || tunnel_ready(g)))
                fd_clr(r, fd);
            if (fd_isset(w, fd) && !FD_ISSET(g->s, &nw))
                fd_clr(w, fd);
            if (fd_isset(e, fd) && !FD_ISSET(g->s, &ne))
                fd_clr(e, fd);
        }
        return total;
    }
}

static mac_addrinfo *addrinfo_new(uint32_t addr, uint16_t port, int socktype, int protocol, int flags)
{
    mac_addrinfo_block *b = calloc(1, sizeof *b);
    if (!b)
        return NULL;
    b->sa.len = MAC_SOCKADDR_LEN;
    b->sa.family = MAC_AF_INET;
    b->sa.port = port;
    b->sa.addr = addr;
    b->ai.flags = flags;
    b->ai.family = MAC_AF_INET;
    b->ai.socktype = socktype ? socktype : MAC_SOCK_DGRAM;
    b->ai.protocol = protocol ? protocol : b->ai.socktype == MAC_SOCK_STREAM ? MAC_IPPROTO_TCP : MAC_IPPROTO_UDP;
    b->ai.addrlen = MAC_SOCKADDR_LEN;
    b->ai.addr = &b->sa;
    return &b->ai;
}

static int parse_ipv4(const char *s, uint32_t *out)
{
    unsigned a[4];
    int n = 0;
    if (!s || sscanf(s, "%u.%u.%u.%u%n", &a[0], &a[1], &a[2], &a[3], &n) != 4 || s[n])
        return 0;
    for (int i = 0; i < 4; i++)
        if (a[i] > 255)
            return 0;
    *out = a[0] | a[1] << 8 | a[2] << 16 | a[3] << 24;
    return 1;
}

static int g_name_logged;
static int shim_getaddrinfo(const char *node, const char *svc, const void *hints, void **res)
{
    if (res)
        *res = NULL;
    if (!net_on("getaddrinfo"))
        return MAC_EAI_NONAME;
    const int32_t *h = hints;
    int flags = h ? h[0] : 0, socktype = h ? h[2] : 0, protocol = h ? h[3] : 0;
    if (h && h[1] && h[1] != MAC_AF_INET)
        return MAC_EAI_NONAME;
    uint32_t addr;
    if (!node)
        addr = flags & MAC_AI_PASSIVE ? 0 : htonl(NET_LOOPBACK + 1);
    else if (!parse_ipv4(node, &addr)) {
        if (!g_name_logged) {
            g_name_logged = 1;
            fastfive_log("[net] host names are not looked up (only addresses of the local network)\n");
        }
        return MAC_EAI_NONAME;
    }
    char *end = NULL;
    long port = svc ? strtol(svc, &end, 10) : 0;
    if (svc && (*end || port < 0 || port > 0xffff))
        return MAC_EAI_SERVICE;
    mac_addrinfo *ai = addrinfo_new(addr, htons((uint16_t)port), socktype, protocol, flags);
    if (!ai)
        return MAC_EAI_MEMORY;
    if (res)
        *res = ai;
    else
        free(ai);
    return 0;
}

static void shim_freeaddrinfo(void *ai)
{
    while (ai) {
        void *next = ((mac_addrinfo *)ai)->next;
        free(ai);
        ai = next;
    }
}

static int shim_getnameinfo(void) { return MAC_EAI_NONAME; }

static void *shim_gethostbyname(const char *name)
{
    static uint32_t addr;
    static char *list[2];
    static char hname[NAME_LEN * 4];
    static struct { char *name; char **aliases; int32_t type, length; char **addrs; } he;
    if (!net_on("gethostbyname") || !parse_ipv4(name, &addr))
        return NULL;
    snprintf(hname, sizeof hname, "%s", name);
    list[0] = (char *)&addr;
    list[1] = NULL;
    he.name = hname;
    he.aliases = list + 1;
    he.type = MAC_AF_INET;
    he.length = MAC_HOSTENT_ADDR;
    he.addrs = list;
    return &he;
}

static void *shim_gethostbyaddr(void) { return NULL; }

static int shim_gethostname(char *buf, size_t n)
{
    if (!buf || !n)
        return -1;
    if (p2p_enabled()) {
        char name[P2P_NAME_MAX + 1];
        p2p_player_name(name, sizeof name);
        for (char *p = name; *p; p++)
            if (*p == '.')
                *p = ' ';
        snprintf(buf, n, "%s", name);
    } else
        snprintf(buf, n, "localhost");
    return 0;
}

static uint32_t shim_inet_addr(const char *s)
{
    uint32_t v;
    return parse_ipv4(s, &v) ? v : 0xFFFFFFFFu;
}
static int shim_inet_aton(const char *s, uint32_t *out)
{
    uint32_t v;
    if (!parse_ipv4(s, &v))
        return 0;
    if (out)
        *out = v;
    return 1;
}

static int shim_close(int fd)
{
    gsock *g = gs(fd);
    if (g) {
        EnterCriticalSection(&g_socks_lock);
        ns_close(g->s);
        g->used = 0;
        LeaveCriticalSection(&g_socks_lock);
        return 0;
    }
#ifdef _WIN32
    return _close(fd);
#else
    return close(fd);
#endif
}

static int shim_fcntl(int fd, int cmd, ...)
{
    gsock *g = gs(fd);
    if (!g)
        return 0;
    va_list ap;
    va_start(ap, cmd);
    int arg = cmd == MAC_F_SETFL ? va_arg(ap, int) : 0;
    va_end(ap);
    if (cmd == MAC_F_GETFL)
        return MAC_O_RDWR | (g->nonblock ? MAC_O_NONBLOCK : 0);
    if (cmd == MAC_F_SETFL)
        g->nonblock = (arg & MAC_O_NONBLOCK) != 0;
    return 0;
}

static int shim_ioctl(int fd, unsigned long req, ...)
{
    gsock *g = gs(fd);
    va_list ap;
    va_start(ap, req);
    int *arg = va_arg(ap, int *);
    va_end(ap);
    if (!g || !arg) {
        set_errno(g ? MAC_EFAULT : MAC_EINVAL);
        return -1;
    }
    if (req == MAC_FIONBIO) {
        g->nonblock = *arg != 0;
        return 0;
    }
    if (req == MAC_FIONREAD) {
        int k = 0;
        if (ns_pending(g->s, &k))
            return sock_fail();
        *arg = k + (tunnel_ready(g) ? 1 : 0);
        return 0;
    }
    set_errno(MAC_EINVAL);
    return -1;
}

#define AIO_MAX 64
#define AIOCB_OFFSET 4
#define AIOCB_BUF 12
#define AIOCB_NBYTES 16
static struct { const void *cb; long long result; int err; } g_aio[AIO_MAX];
static CRITICAL_SECTION g_aio_lock;
static INIT_ONCE g_aio_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK aio_init(PINIT_ONCE o, void *p, void **c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&g_aio_lock);
    return TRUE;
}

static int shim_aio_read(void *cb)
{
    InitOnceExecuteOnce(&g_aio_once, aio_init, NULL, NULL);
    const uint8_t *a = cb;
    int fd = *(const int *)a;
    long long off;
    memcpy(&off, a + AIOCB_OFFSET, 8);
    void *buf = *(void *const *)(a + AIOCB_BUF);
    size_t n = *(const size_t *)(a + AIOCB_NBYTES);
    long long got = -1;
    int err = 0;
#ifndef _WIN32
    ssize_t rd = pread(fd, buf, n, (off_t)off);
    if (rd >= 0)
        got = rd;
    else
        err = errno == EBADF ? 9 : 5;
#else
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) {
        err = MAC_EBADF;
    } else {
        OVERLAPPED ov = {0};
        ov.Offset = (DWORD)off;
        ov.OffsetHigh = (DWORD)(off >> 32);
        DWORD rd = 0;
        if (ReadFile(h, buf, (DWORD)n, &rd, &ov) || GetLastError() == ERROR_HANDLE_EOF)
            got = rd;
        else
            err = 5;
    }
#endif
    EnterCriticalSection(&g_aio_lock);
    int slot = -1;
    for (int i = 0; i < AIO_MAX; i++)
        if (g_aio[i].cb == cb || (slot < 0 && !g_aio[i].cb))
            slot = i;
    if (slot < 0)
        slot = 0;
    g_aio[slot].cb = cb;
    g_aio[slot].result = got;
    g_aio[slot].err = err;
    LeaveCriticalSection(&g_aio_lock);
    return 0;
}
static int aio_find(const void *cb)
{
    for (int i = 0; i < AIO_MAX; i++)
        if (g_aio[i].cb == cb)
            return i;
    return -1;
}
static int shim_aio_error(const void *cb)
{
    InitOnceExecuteOnce(&g_aio_once, aio_init, NULL, NULL);
    EnterCriticalSection(&g_aio_lock);
    int i = aio_find(cb), e = i >= 0 ? g_aio[i].err : MAC_EINVAL;
    LeaveCriticalSection(&g_aio_lock);
    return e;
}
static long shim_aio_return(const void *cb)
{
    InitOnceExecuteOnce(&g_aio_once, aio_init, NULL, NULL);
    EnterCriticalSection(&g_aio_lock);
    int i = aio_find(cb);
    long r = i >= 0 ? (long)g_aio[i].result : -1;
    if (i >= 0)
        g_aio[i].cb = NULL;
    LeaveCriticalSection(&g_aio_lock);
    return r;
}

static int shim_sig0(void) { return 0; }

static unsigned long shim_maskrune(int c, unsigned long mask)
{
    unsigned long m = 0;
    if (c < 0)
        return 0;
    if (iswalpha((wint_t)c)) m |= 0x100;
    if (iswcntrl((wint_t)c)) m |= 0x200;
    if (iswdigit((wint_t)c)) m |= 0x400;
    if (iswgraph((wint_t)c)) m |= 0x800;
    if (iswlower((wint_t)c)) m |= 0x1000;
    if (iswpunct((wint_t)c)) m |= 0x2000;
    if (iswspace((wint_t)c)) m |= 0x4000;
    if (iswupper((wint_t)c)) m |= 0x8000;
    if (iswxdigit((wint_t)c)) m |= 0x10000;
    if (c == ' ' || c == '\t') m |= 0x20000;
    if (iswprint((wint_t)c)) m |= 0x40000;
    return m & mask;
}
static void *shim_memset_chk(void *d, int c, size_t n, size_t dlen) { (void)dlen; return memset(d, c, n); }
static void shim_unwind_resume(void *exc)
{
    fastfive_log("\n[shim] _Unwind_Resume(%p): a C++ exception is unwinding -- not supported, stopping\n", exc);
    fastfive_fatal(9, "The game stopped on a C++ error (an exception nothing caught).");
}
static size_t shim_strlcpy(char *d, const char *s, size_t n)
{
    size_t l = strlen(s);
    if (n) {
        size_t k = l < n - 1 ? l : n - 1;
        memcpy(d, s, k);
        d[k] = 0;
    }
    return l;
}
static int shim_strerror_r(int e, char *buf, size_t n)
{
    if (!buf || !n)
        return MAC_EINVAL;
    snprintf(buf, n, "%s", strerror(e));
    return 0;
}
static char *shim_getcwd(char *buf, size_t n)
{
#ifndef _WIN32
    return getcwd(buf, n);
#else
    char *r = _getcwd(buf, (int)n);
    if (r)
        for (char *p = r; *p; p++)
            if (*p == '\\') *p = '/';
    return r;
#endif
}
static char *shim_realpath(const char *path, char *out)
{
#ifndef _WIN32
    return path ? realpath(path, out) : NULL;
#else
    static char own[MAX_PATH];
    char *dst = out ? out : own;
    if (!path || !_fullpath(dst, path, MAX_PATH))
        return NULL;
    return out ? out : _strdup(own);
#endif
}
static int shim_fscanf(FILE *f, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfscanf(f, fmt, ap);
    va_end(ap);
    return r;
}
static float shim_atan2f(float y, float x) { return atan2f(y, x); }
static float shim_powf(float x, float y) { return powf(x, y); }
static float shim_tanf(float x) { return tanf(x); }
static double shim_nearbyint(double x) { return nearbyint(x); }
static void memset_zero_alias(void *p, size_t n) { memset(p, 0, n); }

#ifndef _WIN32
static void md5_block(uint32_t h[4], const unsigned char *p)
{
    static const uint32_t k[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const unsigned char r[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    uint32_t w[16], a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 16; i++)
        w[i] = p[i * 4] | p[i * 4 + 1] << 8 | p[i * 4 + 2] << 16 | (uint32_t)p[i * 4 + 3] << 24;
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16)      f = (b & c) | (~b & d), g = i;
        else if (i < 32) f = (d & b) | (~d & c), g = (5 * i + 1) & 15;
        else if (i < 48) f = b ^ c ^ d,          g = (3 * i + 5) & 15;
        else             f = c ^ (b | ~d),       g = (7 * i) & 15;
        uint32_t t = d, s = r[(i >> 4) * 4 + (i & 3)], x = a + f + k[i] + w[g];
        d = c;
        c = b;
        b += x << s | x >> (32 - s);
        a = t;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d;
}

static unsigned char *shim_cc_md5(const void *data, uint32_t len, unsigned char *md)
{
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    const unsigned char *p = data;
    uint32_t left = len;
    for (; left >= 64; left -= 64, p += 64)
        md5_block(h, p);
    unsigned char tail[128] = {0};
    memcpy(tail, p, left);
    tail[left] = 0x80;
    uint32_t n = left < 56 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++)
        tail[n - 8 + i] = (unsigned char)(bits >> (8 * i));
    md5_block(h, tail);
    if (n == 128)
        md5_block(h, tail + 64);
    for (int i = 0; i < 16; i++)
        md[i] = (unsigned char)(h[i / 4] >> (8 * (i % 4)));
    return md;
}
#else
#include <wincrypt.h>
static unsigned char *shim_cc_md5(const void *data, uint32_t len, unsigned char *md)
{
    HCRYPTPROV prov = 0;
    HCRYPTHASH h = 0;
    DWORD n = 16;
    memset(md, 0, 16);
    if (CryptAcquireContextA(&prov, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
        if (CryptCreateHash(prov, CALG_MD5, 0, 0, &h)) {
            CryptHashData(h, data, len, 0);
            CryptGetHashParam(h, HP_HASHVAL, md, &n, 0);
            CryptDestroyHash(h);
        }
        CryptReleaseContext(prov, 0);
    }
    return md;
}
#endif
#ifdef _WIN32
#define MAC_CLOCKS_PER_SEC 1000000
static long shim_clock(void) { return (long)clock() * (MAC_CLOCKS_PER_SEC / CLOCKS_PER_SEC); }
#else
static long shim_clock(void) { return (long)clock(); }
#endif
static int shim_getifaddrs(void **out) { if (out) *out = NULL; set_errno(MAC_ENETDOWN); return -1; }
static void shim_freeifaddrs(void *p) { (void)p; }
static char *shim_inet_ntoa(uint32_t a)
{
    static char buf[16];
    snprintf(buf, sizeof buf, "%u.%u.%u.%u", a & 255, (a >> 8) & 255, (a >> 16) & 255, a >> 24);
    return buf;
}
static int shim_uname(char *u)
{
    if (!u)
        return -1;
    memset(u, 0, 5 * 256);
    strcpy(u, "Darwin");
    strcpy(u + 256, "localhost");
    strcpy(u + 512, "10.8.0");
    strcpy(u + 768, "Darwin Kernel Version 10.8.0");
    strcpy(u + 1024, "i386");
    return 0;
}
static void shim_dyld_stub_binder(void)
{
    fastfive_log("\n[shim] dyld_stub_binder reached (an unbound lazy pointer) -- stopping\n");
    fastfive_fatal(9, "The game called something this port did not connect (dyld_stub_binder).");
}

const host_symbol fastfive_host_symbols_net[] = {
    FN("_CC_MD5", shim_cc_md5),
    FN("_clock$UNIX2003", shim_clock),
    FN("_getifaddrs", shim_getifaddrs),
    FN("_freeifaddrs", shim_freeifaddrs),
    FN("_inet_ntoa", shim_inet_ntoa),
    FN("_uname", shim_uname),
    FN("dyld_stub_binder", shim_dyld_stub_binder),
    FN("_socket", shim_socket),
    FN("_accept$UNIX2003", shim_accept),
    FN("_bind$UNIX2003", shim_bind),
    FN("_connect$UNIX2003", shim_connect),
    FN("_listen$UNIX2003", shim_listen),
    FN("_recv$UNIX2003", shim_recv),
    FN("_recvfrom$UNIX2003", shim_recvfrom),
    FN("_send$UNIX2003", shim_send),
    FN("_sendto$UNIX2003", shim_sendto),
    FN("_setsockopt", shim_setsockopt),
    FN("_getsockopt", shim_getsockopt),
    FN("_getpeername$UNIX2003", shim_getpeername),
    FN("_getsockname$UNIX2003", shim_getsockname),
    FN("_select$UNIX2003", shim_select),
    FN("_gethostbyname", shim_gethostbyname),
    FN("_gethostbyaddr", shim_gethostbyaddr),
    FN("_getaddrinfo", shim_getaddrinfo),
    FN("_freeaddrinfo", shim_freeaddrinfo),
    FN("_getnameinfo", shim_getnameinfo),
    FN("_gethostname", shim_gethostname),
    FN("_inet_addr", shim_inet_addr),
    FN("_inet_aton", shim_inet_aton),
    FN("_close$UNIX2003", shim_close),
    FN("_fcntl$UNIX2003", shim_fcntl),
    FN("_ioctl", shim_ioctl),
    FN("_aio_read", shim_aio_read),
    FN("_aio_error", shim_aio_error),
    FN("_aio_return", shim_aio_return),
    FN("_sigaction", shim_sig0),
    FN("_sigprocmask", shim_sig0),
    FN("___maskrune", shim_maskrune),
    FN("___memset_chk", shim_memset_chk),
    FN("__Unwind_Resume", shim_unwind_resume),
    FN("_bzero", memset_zero_alias),
    FN("_strlcpy", shim_strlcpy),
    FN("_strncat", strncat),
    FN("_strtok", strtok),
    FN("_strerror_r", shim_strerror_r),
    FN("_perror", perror),
    FN("_getcwd", shim_getcwd),
    FN("_realpath$DARWIN_EXTSN", shim_realpath),
    FN("_ferror", ferror),
    FN("_fputc", fputc),
    FN("_fscanf", shim_fscanf),
    FN("_atan2f", shim_atan2f),
    FN("_powf", shim_powf),
    FN("_tanf", shim_tanf),
    FN("_nearbyint", shim_nearbyint),
    {NULL, NULL},
};
