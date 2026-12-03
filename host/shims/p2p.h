#ifndef FASTFIVE_P2P_H
#define FASTFIVE_P2P_H

#include <stddef.h>
#include <stdint.h>

#define P2P_NAME_MAX  16
#define P2P_CODE_MAX  8
#define P2P_ID_LEN    16
#define P2P_ROOMS_MAX 16
#define P2P_PLAYERS_MIN 2
#define P2P_PLAYERS_MAX 10
#define P2P_PEERS_MAX (P2P_PLAYERS_MAX - 1)
#define P2P_STATUS_MAX 96

enum { P2P_IDLE, P2P_DISCOVER, P2P_REGISTER, P2P_WAITING, P2P_JOINING, P2P_PUNCHING, P2P_CONNECTED, P2P_FAILED };
enum {
    P2P_ERR_NONE, P2P_ERR_OFF, P2P_ERR_NO_URL, P2P_ERR_NO_HTTP, P2P_ERR_SOCKET, P2P_ERR_STUN, P2P_ERR_LOBBY,
    P2P_ERR_NO_ROOM, P2P_ERR_FULL, P2P_ERR_PUNCH, P2P_ERR_LOST
};
enum { P2P_LIST_IDLE, P2P_LIST_LOADING, P2P_LIST_READY, P2P_LIST_FAILED };

typedef struct {
    char id[P2P_ID_LEN + 1];
    char name[P2P_NAME_MAX + 1];
    int players, max;
} p2p_room;

int p2p_enabled(void);
void p2p_player_name(char *out, size_t n);
void p2p_host(int is_private);
void p2p_join_room(const char *room_id);
void p2p_join_code(const char *code);
void p2p_refresh_rooms(void);
int p2p_rooms(p2p_room *out, int max, int *list_state);
int p2p_state(int *err);
int p2p_hosting(void);
void p2p_code(char *out, size_t n);
void p2p_status(char *out, size_t n);
int p2p_peer_count(void);
void p2p_set_max_players(int max_players);
int p2p_max_players(void);
void p2p_stop(void);
void p2p_shutdown(void);

int p2p_tunnel_active(void);
int p2p_is_virtual(uint32_t addr_be);
int p2p_is_broadcast(uint32_t addr_be);
int p2p_send(uint32_t dst_be, uint16_t sport_be, uint16_t dport_be, const void *data, int n);
int p2p_ready(uint16_t dport_be);
int p2p_pop(uint16_t dport_be, void *buf, int cap, uint32_t *src_be, uint16_t *sport_be);

int p2p_stun_encode(uint8_t *out, const uint8_t txid[12]);
int p2p_stun_decode(const uint8_t *p, int n, const uint8_t txid[12], uint32_t *ip_be, uint16_t *port_be);

#endif
