#ifndef FASTFIVE_NETSOCK_H
#define FASTFIVE_NETSOCK_H

#ifdef _WIN32
#ifndef FD_SETSIZE
#define FD_SETSIZE 256
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
typedef SOCKET ns_sock;
typedef int ns_len;
#define NS_BAD INVALID_SOCKET
static inline int ns_close(ns_sock s) { return closesocket(s); }
static inline int ns_error(void) { return WSAGetLastError(); }
static inline int ns_would_block(int e) { return e == WSAEWOULDBLOCK; }
static inline int ns_set_nonblock(ns_sock s, int on)
{
    u_long v = (u_long)on;
    return ioctlsocket(s, FIONBIO, &v);
}
static inline int ns_pending(ns_sock s, int *n)
{
    u_long v = 0;
    int r = ioctlsocket(s, FIONREAD, &v);
    *n = (int)v;
    return r;
}
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int ns_sock;
typedef socklen_t ns_len;
#define NS_BAD (-1)
static inline int ns_close(ns_sock s) { return close(s); }
static inline int ns_error(void) { return errno; }
static inline int ns_would_block(int e) { return e == EAGAIN || e == EWOULDBLOCK; }
static inline int ns_set_nonblock(ns_sock s, int on)
{
    int f = fcntl(s, F_GETFL, 0);
    if (f < 0)
        return -1;
    return fcntl(s, F_SETFL, on ? f | O_NONBLOCK : f & ~O_NONBLOCK);
}
static inline int ns_pending(ns_sock s, int *n)
{
    return ioctl(s, FIONREAD, n);
}
#endif

int fastfive_net_startup(void);

#endif
