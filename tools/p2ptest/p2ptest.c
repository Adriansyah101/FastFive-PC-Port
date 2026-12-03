#include "netsock.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"

#include "p2p.h"
#include "shims.h"

#define VIP_HOST          0x0afefe01u
#define TEST_PORT         7891
#define GUEST_PORT        50123
#define WAIT_STEP_MS      50
#define CONNECT_WAIT_MS   30000
#define CROWD_WAIT_MS     60000
#define TIMEOUT_WAIT_MS   55000
#define DATA_WAIT_MS      10000
#define LIST_WAIT_MS      15000
#define LIST_EVERY_MS     1000
#define SLOTS_DELAY_MS    3000
#define SLOTS_SMALL       4
#define SLOTS_HOLD_MS     20000
#define PING_TEXT         "ping from the guest"
#define PONG_TEXT         "pong from the host"
#define STUN_COOKIE_TEST  0x2112a442u

static int g_checks, g_fails;

static void check(int ok, const char *what)
{
    g_checks++;
    if (!ok) {
        g_fails++;
        printf("FAIL: %s\n", what);
    }
}

const char *fastfive_getenv(const char *name)
{
    return getenv(name);
}

void fastfive_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static int stun_answer(uint8_t *out, const uint8_t tx[12], int type, uint32_t ip, uint16_t port)
{
    out[0] = 0x01;
    out[1] = 0x01;
    out[2] = 0;
    out[3] = 12;
    put32(out + 4, STUN_COOKIE_TEST);
    memcpy(out + 8, tx, 12);
    out[20] = (uint8_t)(type >> 8);
    out[21] = (uint8_t)type;
    out[22] = 0;
    out[23] = 8;
    out[24] = 0;
    out[25] = 1;
    int x = type != 0x0001;
    uint16_t p = x ? (uint16_t)(port ^ (STUN_COOKIE_TEST >> 16)) : port;
    uint32_t a = x ? ip ^ STUN_COOKIE_TEST : ip;
    out[26] = (uint8_t)(p >> 8);
    out[27] = (uint8_t)p;
    put32(out + 28, a);
    return 32;
}

static int unit(void)
{
    uint8_t tx[12], other[12], req[20], ans[64];
    for (int i = 0; i < 12; i++) {
        tx[i] = (uint8_t)(i * 7 + 1);
        other[i] = (uint8_t)(i * 7 + 2);
    }
    check(p2p_stun_encode(req, tx) == 20 && req[0] == 0 && req[1] == 1 && req[2] == 0 && req[3] == 0 &&
          req[4] == 0x21 && req[5] == 0x12 && req[6] == 0xa4 && req[7] == 0x42 && !memcmp(req + 8, tx, 12),
          "binding request bytes");
    uint32_t ip;
    uint16_t port;
    int n = stun_answer(ans, tx, 0x0020, 0xcb00710a, 40001);
    check(p2p_stun_decode(ans, n, tx, &ip, &port) && ip == htonl(0xcb00710a) && port == htons(40001), "XOR-MAPPED-ADDRESS");
    n = stun_answer(ans, tx, 0x0001, 0xc6336414, 40002);
    check(p2p_stun_decode(ans, n, tx, &ip, &port) && ip == htonl(0xc6336414) && port == htons(40002), "MAPPED-ADDRESS fallback");
    n = stun_answer(ans, tx, 0x8020, 0x0a000001, 1234);
    check(p2p_stun_decode(ans, n, tx, &ip, &port) && ip == htonl(0x0a000001) && port == htons(1234), "old XOR-MAPPED-ADDRESS");
    n = stun_answer(ans, tx, 0x0020, 0xcb00710a, 40001);
    check(!p2p_stun_decode(ans, n, other, &ip, &port), "another transaction id");
    check(!p2p_stun_decode(ans, n - 4, tx, &ip, &port), "a cut answer");
    ans[4] ^= 1;
    check(!p2p_stun_decode(ans, n, tx, &ip, &port), "a wrong cookie");
    n = stun_answer(ans, tx, 0x0020, 0xcb00710a, 40001);
    ans[1] = 0x11;
    check(!p2p_stun_decode(ans, n, tx, &ip, &port), "an error answer");
    n = stun_answer(ans, tx, 0x0022, 0xcb00710a, 40001);
    check(!p2p_stun_decode(ans, n, tx, &ip, &port), "no address attribute");
    check(p2p_is_virtual(htonl(VIP_HOST)) && !p2p_is_virtual(htonl(0x0a000001)), "virtual addresses");
    check(p2p_is_broadcast(htonl(0xffffffffu)) && p2p_is_broadcast(htonl(0xc0a801ffu)) && !p2p_is_broadcast(htonl(VIP_HOST)),
          "broadcast addresses");
    check(p2p_max_players() == P2P_PLAYERS_MAX, "10 players by default");
    p2p_set_max_players(1);
    check(p2p_max_players() == P2P_PLAYERS_MIN, "room size clamped to 2");
    p2p_set_max_players(11);
    check(p2p_max_players() == P2P_PLAYERS_MAX, "room size clamped to 10");
    p2p_set_max_players(SLOTS_SMALL);
    check(p2p_max_players() == SLOTS_SMALL, "room size 4");
    p2p_stop();
    check(p2p_max_players() == P2P_PLAYERS_MAX, "stopping restores 10");
    printf("unit: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int wait_state(int want, int ms, int *err)
{
    for (int t = 0; t < ms; t += WAIT_STEP_MS) {
        int st = p2p_state(err);
        if (st == want)
            return 1;
        if (st == P2P_FAILED && want != P2P_FAILED)
            return 0;
        Sleep(WAIT_STEP_MS);
    }
    return 0;
}

static int wait_data(uint16_t port, char *buf, int cap, uint32_t *src, uint16_t *sport)
{
    for (int t = 0; t < DATA_WAIT_MS; t += WAIT_STEP_MS) {
        int n = p2p_pop(htons(port), buf, cap - 1, src, sport);
        if (n >= 0) {
            buf[n] = 0;
            return n;
        }
        Sleep(WAIT_STEP_MS);
    }
    return -1;
}

static int host(int is_private)
{
    int err;
    char code[P2P_CODE_MAX + 1], status[P2P_STATUS_MAX], buf[256];
    p2p_host(is_private);
    check(wait_state(P2P_WAITING, CONNECT_WAIT_MS, &err), "room opened");
    p2p_code(code, sizeof code);
    p2p_status(status, sizeof status);
    printf("CODE %s\nSTATUS %s\n", code, status);
    fflush(stdout);
    for (int t = 0; t < CONNECT_WAIT_MS && !p2p_peer_count(); t += WAIT_STEP_MS)
        Sleep(WAIT_STEP_MS);
    check(p2p_peer_count() == 1, "a guest connected");
    uint32_t src;
    uint16_t sport;
    int n = wait_data(TEST_PORT, buf, sizeof buf, &src, &sport);
    check(n > 0 && !strcmp(buf, PING_TEXT) && p2p_is_virtual(src) && ntohs(sport) == GUEST_PORT, "guest data arrived");
    check(p2p_send(src, htons(TEST_PORT), sport, PONG_TEXT, (int)sizeof PONG_TEXT) > 0, "answer sent");
    Sleep(1000);
    p2p_stop();
    printf("host: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int guest(const char *how, const char *what)
{
    int err;
    char buf[256], status[P2P_STATUS_MAX];
    if (!strcmp(how, "list")) {
        p2p_room rooms[P2P_ROOMS_MAX];
        int state = P2P_LIST_IDLE, n = 0;
        p2p_refresh_rooms();
        for (int t = 0; t < DATA_WAIT_MS && (n = p2p_rooms(rooms, P2P_ROOMS_MAX, &state)) == 0; t += WAIT_STEP_MS)
            Sleep(WAIT_STEP_MS);
        check(n == 1 && state == P2P_LIST_READY && !strcmp(rooms[0].name, what), "the public room is listed");
        if (n < 1)
            return 1;
        p2p_join_room(rooms[0].id);
    } else
        p2p_join_code(what);
    check(wait_state(P2P_CONNECTED, CONNECT_WAIT_MS, &err), "connected to the host");
    p2p_status(status, sizeof status);
    printf("STATUS %s\n", status);
    check(p2p_send(htonl(VIP_HOST), htons(GUEST_PORT), htons(TEST_PORT), PING_TEXT, (int)sizeof PING_TEXT) > 0, "data sent");
    uint32_t src;
    uint16_t sport;
    int n = wait_data(GUEST_PORT, buf, sizeof buf, &src, &sport);
    check(n > 0 && !strcmp(buf, PONG_TEXT) && src == htonl(VIP_HOST) && ntohs(sport) == TEST_PORT, "host answer arrived");
    p2p_stop();
    printf("guest: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int crowd(int max, int want, int hold_ms)
{
    int err;
    char code[P2P_CODE_MAX + 1];
    p2p_host(1);
    p2p_set_max_players(max);
    check(wait_state(P2P_WAITING, CONNECT_WAIT_MS, &err), "room opened");
    p2p_code(code, sizeof code);
    printf("CODE %s\n", code);
    for (int t = 0; t < CROWD_WAIT_MS && p2p_peer_count() < want; t += WAIT_STEP_MS)
        Sleep(WAIT_STEP_MS);
    int n = p2p_peer_count();
    printf("PLAYERS %d/%d\n", n + 1, p2p_max_players());
    check(n == want, "every guest connected");
    for (int t = 0; t < hold_ms; t += WAIT_STEP_MS)
        Sleep(WAIT_STEP_MS);
    check(p2p_peer_count() == want, "no extra player let in");
    p2p_stop();
    printf("crowd: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int member(const char *code, int hold_ms)
{
    int err;
    p2p_join_code(code);
    check(wait_state(P2P_CONNECTED, CROWD_WAIT_MS, &err), "connected to the host");
    for (int t = 0; t < hold_ms && p2p_state(NULL) == P2P_CONNECTED; t += WAIT_STEP_MS)
        Sleep(WAIT_STEP_MS);
    p2p_stop();
    return g_fails ? 1 : 0;
}

static int full(const char *code)
{
    int err = 0;
    char status[P2P_STATUS_MAX];
    p2p_join_code(code);
    check(wait_state(P2P_FAILED, CONNECT_WAIT_MS, &err) && err == P2P_ERR_FULL, "a full room turns the guest away");
    p2p_status(status, sizeof status);
    printf("STATUS %s\n", status);
    printf("full: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int quit(void)
{
    int err;
    char code[P2P_CODE_MAX + 1];
    p2p_host(0);
    check(wait_state(P2P_WAITING, CONNECT_WAIT_MS, &err), "room opened");
    p2p_code(code, sizeof code);
    p2p_shutdown();
    check(p2p_state(NULL) == P2P_IDLE, "idle after the game closes");
    printf("CODE %s\n", code);
    printf("quit: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int leave(const char *when)
{
    int err, early = !strcmp(when, "early");
    p2p_host(0);
    check(wait_state(early ? P2P_REGISTER : P2P_WAITING, CONNECT_WAIT_MS, &err), "room under way");
    if (early)
        Sleep(WAIT_STEP_MS);
    if (!early)
        p2p_stop();
    p2p_shutdown();
    printf("leave %s: %d checks, %d failed\n", when, g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int unlisted(const char *name)
{
    p2p_room rooms[P2P_ROOMS_MAX];
    int state = P2P_LIST_IDLE, found = 0;
    p2p_refresh_rooms();
    Sleep(LIST_EVERY_MS);
    int n = p2p_rooms(rooms, P2P_ROOMS_MAX, &state);
    for (int i = 0; i < n; i++)
        found += !strcmp(rooms[i].name, name);
    check(state == P2P_LIST_READY && !found, "the room is gone from the list");
    return g_fails ? 1 : 0;
}

static int slots(void)
{
    int err;
    char code[P2P_CODE_MAX + 1];
    p2p_host(0);
    check(wait_state(P2P_WAITING, CONNECT_WAIT_MS, &err), "room opened");
    p2p_code(code, sizeof code);
    printf("CODE %s\n", code);
    Sleep(SLOTS_DELAY_MS);
    p2p_set_max_players(SLOTS_SMALL);
    printf("MAX %d\n", p2p_max_players());
    Sleep(SLOTS_HOLD_MS);
    p2p_stop();
    printf("slots: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int listed(const char *name, int players, int max)
{
    p2p_room rooms[P2P_ROOMS_MAX];
    int state = P2P_LIST_IDLE, found = 0;
    for (int t = 0; t < LIST_WAIT_MS && !found; t += LIST_EVERY_MS) {
        p2p_refresh_rooms();
        Sleep(LIST_EVERY_MS);
        int n = p2p_rooms(rooms, P2P_ROOMS_MAX, &state);
        for (int i = 0; i < n; i++)
            if (!strcmp(rooms[i].name, name) && rooms[i].players == players && rooms[i].max == max)
                found = 1;
    }
    printf("LISTED %s %d/%d: %s\n", name, players, max, found ? "yes" : "no");
    check(found, "the room is listed with the right size");
    return g_fails ? 1 : 0;
}

static int timeout(const char *code)
{
    int err = 0;
    char status[P2P_STATUS_MAX];
    p2p_join_code(code);
    check(wait_state(P2P_FAILED, TIMEOUT_WAIT_MS, &err) && err == P2P_ERR_PUNCH, "punch timeout reported");
    p2p_status(status, sizeof status);
    printf("STATUS %s\n", status);
    check(strstr(status, "symmetric CGNAT") != NULL, "timeout text");
    printf("timeout: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

static int missing(const char *code)
{
    int err = 0;
    char status[P2P_STATUS_MAX];
    p2p_join_code(code);
    check(wait_state(P2P_FAILED, CONNECT_WAIT_MS, &err) && err == P2P_ERR_NO_ROOM, "unknown code reported");
    p2p_status(status, sizeof status);
    printf("STATUS %s\n", status);
    printf("missing: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    fastfive_net_startup();
    if (argc >= 2 && !strcmp(argv[1], "unit"))
        return unit();
    if (argc >= 2 && !strcmp(argv[1], "host"))
        return host(argc >= 3 && !strcmp(argv[2], "private"));
    if (argc >= 4 && !strcmp(argv[1], "guest"))
        return guest(argv[2], argv[3]);
    if (argc >= 3 && !strcmp(argv[1], "timeout"))
        return timeout(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "missing"))
        return missing(argv[2]);
    if (argc >= 5 && !strcmp(argv[1], "crowd"))
        return crowd(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]));
    if (argc >= 4 && !strcmp(argv[1], "member"))
        return member(argv[2], atoi(argv[3]));
    if (argc >= 3 && !strcmp(argv[1], "full"))
        return full(argv[2]);
    if (argc >= 2 && !strcmp(argv[1], "quit"))
        return quit();
    if (argc >= 3 && !strcmp(argv[1], "leave"))
        return leave(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "unlisted"))
        return unlisted(argv[2]);
    if (argc >= 2 && !strcmp(argv[1], "slots"))
        return slots();
    if (argc >= 5 && !strcmp(argv[1], "listed"))
        return listed(argv[2], atoi(argv[3]), atoi(argv[4]));
    printf("p2ptest unit | host [private] | guest code <code> | guest list <name> | timeout <code> | missing <code> | "
           "quit | leave early|back | unlisted <name> | crowd <max> <guests> <hold ms> | member <code> <hold ms> | full <code> | slots | listed <name> <players> <max>\n");
    return 2;
}
