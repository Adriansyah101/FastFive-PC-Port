#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "compat.h"

#include "fastfive.h"
#include "log.h"
#include "menuui.h"
#include "p2p.h"
#include "shims.h"

#define MP_MAIN_UPDATE       0x2c3f44u
#define MP_MAIN_UPDATE_SLOT  0x991ba4u
#define ONLINE_GOTO_SWAP_CALL 0x2c4128u
#define ONLINE_GOTO_CALL     0x2c413du
#define ONLINE_STATE_CALL    0x2c4151u
#define UI_GOTO_SWAP         0x31629cu
#define UI_GOTO              0x315fa4u
#define CALL_OPCODE          0xe8
#define CALL_LEN             5
#define GAME_OBJECT          0x20c498u
#define GAME_MP_ONLINE       0x4d1
#define GAME_MP_WIFI         0x4d2
#define GAME_MP_BLUETOOTH    0x4d3
#define GAME_MP_OTHER        0x4d4
#define UI_HOSTING           0x96
#define STATE_CHANGE         0x2780a2u
#define STATE_MANAGER        0x277c88u
#define STATE_BACK_TO        0x2d1452u
#define STATE_MP_MAIN        7
#define PAGE_LAN             0x27
#define STATE_LAN            8
#define PAGE_CREATE          0x29
#define STATE_CREATE         9
#define PAGE_JOIN            0x2a
#define CREATE_SLOTS         0x640
#define SLOTS_FIRST          2
#define STATE_JOIN           0x0a
#define PAGE_LOBBY           0x25
#define STATE_LOBBY          0x0b
#define COMMS_OF             0x3a5708u
#define COMMS_SESSION        0x39cc76u
#define COMMS_SEARCH_END     0x39f534u
#define COMMS_SEARCH         0x39f680u
#define COMMS_CONNECT        0x3a0e56u
#define PROFILE              0x277ea6u
#define PROFILE_CAR          0x1fffe4u
#define CAR_ID               0x74
#define SET_MP_CAR           0x29e3deu
#define MP_CAR_LOCAL         0
#define STATE_NAME_LAN       "GS_MPLocalWifi"
#define STATE_NAME_JOIN      "GS_MPLocalWifiJoin"
#define STATE_NAME_SETUP     "GS_MPCreateDetails"
#define STATE_NAME_MP_MAIN   "GS_MPMain"
#define STATE_NAME_MENU      "GS_MenuMain"
#define STATE_NAME_LOAD      "GS_MenuMain_Load"
#define STATE_NAME_DEBRIEF   "GS_DebriefMP"
#define MENU_TO_MP_PTR       0x989830u
#define SESSION_DELETE       0x3a6d48u

#define STATE_DEBRIEF        0x41
#define RACE_INFO            0x20c488u
#define RACE_TYPE            0x1ff54eu
#define RACE_DRAG            5
#define CAR_OF               0x2d7912u
#define CAR_LOCAL            (-1)
#define CAR_WRECKED          0x16ac
#define CAR_PLACE            0x16c0
#define CAR_POINTS           0x1804
#define CAR_POINTS_2         0x1818
#define CAR_TAKEDOWNS        0x181c
#define TAKEDOWN_CASH        1000
#define DRAG_BONUS_SHIFT     2
#define PROFILE_ADD_CASH     0x40e726u
#define PROFILE_SAVE         0x2f70aeu

#define JOIN_CONTAINER_ID    0x56
#define JOIN_CONTAINER_IMM   0x381707u
#define JOIN_PAGE_IMM        0x381759u
#define JOIN_SLOT_IMM        0x381841u
#define JOIN_CONTAINER       0x660
#define JOIN_BACK            0x668
#define JOIN_TABLE           0x66c
#define JOIN_JOIN            0x670
#define JOIN_REFRESH         0x674
#define JOIN_FIELDS_SIZE     0x740
#define MENU_UI              0x730
#define TEXT_JOIN            0x400e6
#define NO_HEADER            (-1)

#define ON_PAGE              0x62
#define ON_CONTAINER         0x63
#define UI_PREVIOUS          (-1)
#define LIST_EVERY_MS        10000
#define ROUTE_TIMEOUT_MS     5000
#define AUTO_JOIN_MS         120000
#define SEARCH_EVERY_MS      3000
#define DOUBLE_CLICK_MS      500
#define CODE_LEN             6
#define DEFAULT_TRACK        "RIO, DAY"
#define LAYOUT_WIDTH         960

#define FIELD(obj, off) (*(void **)((char *)(obj) + (off)))

typedef void (*goto_fn)(void *ui, int page);
typedef void (*update_fn)(void *state, int ms);
typedef void *(*object_fn)(void);
typedef void (*state_fn)(int state, int force);
typedef void (*state_back_fn)(void *manager, int state);
typedef void *(*of_fn)(void *obj);
typedef int (*session_fn)(void *comms, int row);
typedef unsigned char (*connect_fn)(void *comms, int session);
typedef void (*car_fn)(int slot, int car);
typedef void (*void_fn)(void *obj);
typedef char *(*race_car_fn)(int slot);
typedef int (*race_type_fn)(void *info);
typedef void (*cash_fn)(void *data, unsigned amount);

enum { MODE_LIST, MODE_CREATE, MODE_HOST, MODE_JOINING };
enum { EDIT_NONE, EDIT_NAME, EDIT_CODE };
enum { B_CREATE, B_REFRESH, B_CODE, B_NAME, B_JOIN, BUTTONS };
enum { COL_NAME, COL_TRACK, COL_PLAYERS, COL_CLASS, COL_STATE, COLS };
enum { ALIGN_LEFT, ALIGN_CENTRE, ALIGN_RIGHT };
enum { ROUTE_NONE, ROUTE_POP, ROUTE_LAN, ROUTE_ROLE, ROUTE_HOME };
enum { SESSION_NONE, SESSION_STARTING, SESSION_IN_GAME, SESSION_RESULTS };

static const char code_chars[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
#define NCODE_CHARS ((int)(sizeof code_chars - 1))

static const uint32_t debrief_calls[] = {0x2b40fb, 0x2b4407, 0x2b46c8, 0x2b47ec, 0x2b4933};
static const unsigned place_bonus[] = {10000, 6000, 4000};

static int g_hooked, g_built, g_last_page = -1;
static void *g_fields[JOIN_FIELDS_SIZE / sizeof(void *)];
static void *g_ui, *g_back, *g_table, *g_status, *g_btn[BUTTONS];
static char g_label[BUTTONS][MU_LABEL_MAX], g_btn_shown[BUTTONS][MU_LABEL_MAX + 8], g_status_shown[MU_LABEL_MAX];
static int g_btn_on[BUTTONS], g_status_font;
static char g_table_sig[P2P_ROOMS_MAX * 48 + 64];
static int g_mode, g_edit, g_focus, g_keys;
static char g_name[P2P_NAME_MAX + 1], g_name_before[P2P_NAME_MAX + 1], g_code[P2P_CODE_MAX + 1];
static char g_joining[MU_LABEL_MAX], g_note[MU_LABEL_MAX], g_sel_id[P2P_ID_LEN + 1];
static p2p_room g_rooms[P2P_ROOMS_MAX];
static int g_nrooms, g_list_state, g_tap_row = -1;
static DWORD g_list_at, g_tap_at;
static int g_route, g_route_host, g_host_private, g_intercepted, g_auto_join, g_rejoin, g_setup_seen, g_session;
static DWORD g_route_t0, g_auto_t0, g_search_t0, g_results_t0;

__attribute__((format(printf, 1, 2)))
static void note(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_note, sizeof g_note, fmt, ap);
    va_end(ap);
}

static void name_load(void)
{
    p2p_player_name(g_name, sizeof g_name);
}

static int name_char_ok(int c)
{
    return isalnum(c) || c == ' ' || c == '-' || c == '_';
}

static int code_index(char c)
{
    const char *p = strchr(code_chars, c);
    return p && c ? (int)(p - code_chars) : -1;
}

static void list_refresh(void)
{
    g_list_at = GetTickCount();
    p2p_refresh_rooms();
}

static void route_start(int host)
{
    g_route = ROUTE_POP;
    g_route_host = host;
    g_route_t0 = GetTickCount();
    fastfive_log("[mp] online: %s, to the game's %s\n", host ? "room open" : "connected to the host",
                 host ? "race setup" : "lobby");
}

static int start_ok(void)
{
    int st = p2p_state(NULL);
    if (st == P2P_IDLE || st == P2P_FAILED)
        return 1;
    fastfive_log("[mp] online: a room or a connection is already under way; ignored\n");
    return 0;
}

static void set_mode(int m)
{
    g_mode = m;
    g_edit = EDIT_NONE;
    g_focus = -1;
}

static int room_full(int i)
{
    return g_rooms[i].max > 0 && g_rooms[i].players >= g_rooms[i].max;
}

static int room_index(const char *id)
{
    for (int i = 0; id[0] && i < g_nrooms; i++)
        if (!strcmp(g_rooms[i].id, id))
            return i;
    return -1;
}

static int selected_room(void)
{
    int i = room_index(g_sel_id);
    return i >= 0 && !room_full(i) ? i : -1;
}

static void rooms(void)
{
    char sig[sizeof g_table_sig], s[16];
    g_nrooms = p2p_rooms(g_rooms, P2P_ROOMS_MAX, &g_list_state);
    const char *url = fastfive_getenv("FASTFIVE_LOBBY_URL");
    const char *empty = !url || !*url ? "No lobby server: set LOBBY_URL"
                      : g_list_state == P2P_LIST_FAILED ? "Lobby unreachable"
                      : g_list_state == P2P_LIST_READY ? "No open rooms" : "Searching...";
    size_t n = 0;
    sig[0] = 0;
    if (!g_nrooms)
        n = (size_t)snprintf(sig, sizeof sig, "-%s", empty);
    for (int i = 0; i < g_nrooms && n < sizeof sig; i++)
        n += (size_t)snprintf(sig + n, sizeof sig - n, "%s/%s/%d/%d;", g_rooms[i].id, g_rooms[i].name, g_rooms[i].players,
                              g_rooms[i].max);
    if (!strcmp(sig, g_table_sig))
        return;
    snprintf(g_table_sig, sizeof g_table_sig, "%s", sig);
    if (!g_nrooms) {
        mu_table_rows(g_table, 1);
        mu_table_cell(g_table, 0, COL_NAME, empty);
        for (int c = COL_TRACK; c < COLS; c++)
            mu_table_cell(g_table, 0, c, "");
    } else {
        mu_table_rows(g_table, g_nrooms);
        for (int i = 0; i < g_nrooms; i++) {
            snprintf(s, sizeof s, "%d/%d", g_rooms[i].players, g_rooms[i].max);
            mu_table_cell(g_table, i, COL_NAME, g_rooms[i].name);
            mu_table_cell(g_table, i, COL_TRACK, DEFAULT_TRACK);
            mu_table_cell(g_table, i, COL_PLAYERS, s);
            mu_table_cell(g_table, i, COL_CLASS, "");
            mu_table_cell(g_table, i, COL_STATE, room_full(i) ? "Full" : "Open");
        }
    }
    mu_table_select(g_table, room_index(g_sel_id));
}

static void labels(void)
{
    for (int k = 0; k < BUTTONS; k++)
        g_label[k][0] = 0;
    switch (g_mode) {
    case MODE_LIST:
        snprintf(g_label[B_CREATE], MU_LABEL_MAX, "Create Lobby");
        snprintf(g_label[B_REFRESH], MU_LABEL_MAX, "Refresh");
        if (g_edit == EDIT_CODE)
            snprintf(g_label[B_CODE], MU_LABEL_MAX, "Code: %s%.*s", g_code, CODE_LEN - (int)strlen(g_code), "______");
        else
            snprintf(g_label[B_CODE], MU_LABEL_MAX, "Private Code");
        snprintf(g_label[B_NAME], MU_LABEL_MAX, "Name: %s%s", g_name, g_edit == EDIT_NAME ? "_" : "");
        if (selected_room() >= 0)
            snprintf(g_label[B_JOIN], MU_LABEL_MAX, "Join");
        break;
    case MODE_CREATE:
        snprintf(g_label[B_CREATE], MU_LABEL_MAX, "Public Room");
        snprintf(g_label[B_REFRESH], MU_LABEL_MAX, "Cancel");
        snprintf(g_label[B_CODE], MU_LABEL_MAX, "Private Room");
        break;
    default:
        snprintf(g_label[B_REFRESH], MU_LABEL_MAX, "Cancel");
        break;
    }
}

static void status(char *s, size_t n)
{
    int st = p2p_state(NULL), peers = p2p_peer_count();
    char code[P2P_CODE_MAX + 1], p[P2P_STATUS_MAX];
    s[0] = 0;
    if (g_edit == EDIT_NAME)
        snprintf(s, n, "Type a name (up to %d) - Enter saves, Esc cancels", P2P_NAME_MAX);
    else if (g_edit == EDIT_CODE)
        snprintf(s, n, "Type the %d-character code - Esc cancels", CODE_LEN);
    else if (g_note[0])
        snprintf(s, n, "%s", g_note);
    else if (g_mode == MODE_HOST) {
        p2p_code(code, sizeof code);
        if (st == P2P_WAITING && g_host_private && peers)
            snprintf(s, n, "Room Code: %s - %d players in", code, peers + 1);
        else if (st == P2P_WAITING && g_host_private)
            snprintf(s, n, "Room Code: %s - waiting for players", code);
        else if (st == P2P_DISCOVER || st == P2P_REGISTER || st == P2P_WAITING)
            snprintf(s, n, "Creating %s room...", g_host_private ? "private" : "public");
        else
            p2p_status(s, n);
    } else if (g_mode == MODE_JOINING) {
        p2p_status(p, sizeof p);
        snprintf(s, n, "%.40s - %.80s", g_joining, p);
    } else if (g_mode == MODE_CREATE)
        snprintf(s, n, "Public: listed for everyone. Private: joined by its code");
}

static int focusable(int k)
{
    return k != B_JOIN && g_label[k][0];
}

static int focus_count(int *nrows)
{
    *nrows = g_mode == MODE_LIST ? g_nrooms : 0;
    int n = *nrows;
    for (int k = 0; k < BUTTONS; k++)
        n += focusable(k);
    return n;
}

static int focus_button(int f, int nrows)
{
    int i = f - nrows;
    for (int k = 0; k < BUTTONS; k++)
        if (focusable(k) && !i--)
            return k;
    return -1;
}

static void apply(void)
{
    char s[MU_LABEL_MAX], shown[MU_LABEL_MAX + 8];
    int nrows, nf = focus_count(&nrows);
    if (g_focus >= nf)
        g_focus = -1;
    int lit_button = g_focus >= nrows && g_keys ? focus_button(g_focus, nrows) : -1;
    if (g_edit == EDIT_NAME)
        lit_button = B_NAME;
    else if (g_edit == EDIT_CODE)
        lit_button = B_CODE;
    for (int k = 0; k < BUTTONS; k++) {
        int on = g_label[k][0] != 0;
        if (on != g_btn_on[k]) {
            g_btn_on[k] = on;
            mu_show(g_btn[k], on);
        }
        snprintf(shown, sizeof shown, k == lit_button ? "> %s <" : "%s", g_label[k]);
        if (on && strcmp(g_btn_shown[k], shown)) {
            memcpy(g_btn_shown[k], shown, sizeof g_btn_shown[k]);
            mu_set_text(g_btn[k], shown);
        }
    }
    status(s, sizeof s);
    int font = g_mode == MODE_HOST && g_host_private ? MU_FONT_MEDIUM : MU_FONT_SMALL;
    if (font != g_status_font) {
        g_status_font = font;
        mu_text_font(g_status, font);
    }
    if (strcmp(g_status_shown, s)) {
        snprintf(g_status_shown, sizeof g_status_shown, "%s", s);
        mu_set_text(g_status, s);
    }
}

static void name_edit(void)
{
    snprintf(g_name_before, sizeof g_name_before, "%s", g_name);
    g_edit = EDIT_NAME;
    fastfive_input_clear_chars();
}

static void name_cancel(void)
{
    snprintf(g_name, sizeof g_name, "%s", g_name_before);
    g_edit = EDIT_NONE;
}

static void name_confirm(void)
{
    size_t n = strlen(g_name);
    while (n && g_name[n - 1] == ' ')
        g_name[--n] = 0;
    if (!n) {
        note("The name cannot be empty");
        return;
    }
    g_edit = EDIT_NONE;
    if (!strcmp(g_name, g_name_before))
        return;
    if (fastfive_config_set("PLAYER_NAME", g_name)) {
        note("Name saved");
        fastfive_log("[mp] online: player name changed\n");
    } else
        note("PLAYER_NAME is set by the environment");
    name_load();
}

static void code_edit(void)
{
    g_code[0] = 0;
    g_edit = EDIT_CODE;
    fastfive_input_clear_chars();
}

static void code_submit(void)
{
    if (!start_ok())
        return;
    fastfive_log("[mp] online: joining by code\n");
    snprintf(g_joining, sizeof g_joining, "Code %s", g_code);
    p2p_join_code(g_code);
    set_mode(MODE_JOINING);
}

static void code_step(int dir)
{
    size_t n = strlen(g_code);
    if (!n) {
        g_code[0] = code_chars[dir > 0 ? 0 : NCODE_CHARS - 1];
        g_code[1] = 0;
        return;
    }
    int i = code_index(g_code[n - 1]);
    g_code[n - 1] = code_chars[((i < 0 ? 0 : i) + dir + NCODE_CHARS) % NCODE_CHARS];
}

static void code_accept(void)
{
    size_t n = strlen(g_code);
    if (n < CODE_LEN) {
        g_code[n] = code_chars[0];
        g_code[n + 1] = 0;
    } else
        code_submit();
}

static int race_slots(void *ui)
{
    void *menu = ui ? mu_ui_menu(ui) : NULL;
    int slots = menu ? mu_choice_index(FIELD(menu, CREATE_SLOTS)) + SLOTS_FIRST : 0;
    return slots >= P2P_PLAYERS_MIN && slots <= P2P_PLAYERS_MAX ? slots : P2P_PLAYERS_MAX;
}

static void slots_sync(void *ui, const char *name)
{
    if (!p2p_hosting() || p2p_state(NULL) == P2P_IDLE) {
        g_setup_seen = 0;
        return;
    }
    if (!strcmp(name, STATE_NAME_SETUP))
        g_setup_seen = 1;
    if (g_setup_seen)
        p2p_set_max_players(race_slots(ui));
}

static void host(int private_room)
{
    if (!start_ok())
        return;
    g_host_private = private_room;
    g_setup_seen = 0;
    p2p_host(private_room);
    fastfive_log("[mp] online: hosting a %s room for %d players until the race setup sets Slots\n",
                 private_room ? "private" : "public", p2p_max_players());
    set_mode(MODE_HOST);
}

static void join_room(int i)
{
    if (i < 0 || i >= g_nrooms)
        return;
    if (room_full(i)) {
        note("That room is full");
        return;
    }
    if (!start_ok())
        return;
    fastfive_log("[mp] online: joining a public room from the list\n");
    snprintf(g_joining, sizeof g_joining, "Joining %s", g_rooms[i].name);
    p2p_join_room(g_rooms[i].id);
    set_mode(MODE_JOINING);
}

static void press(int k)
{
    g_note[0] = 0;
    if (g_edit == EDIT_NAME && k != B_NAME)
        name_cancel();
    if (g_edit == EDIT_CODE && k != B_CODE) {
        g_edit = EDIT_NONE;
        g_code[0] = 0;
    }
    switch (g_mode) {
    case MODE_LIST:
        switch (k) {
        case B_CREATE: set_mode(MODE_CREATE); break;
        case B_REFRESH: list_refresh(); break;
        case B_CODE:
            if (g_edit == EDIT_CODE)
                code_accept();
            else
                code_edit();
            break;
        case B_NAME:
            if (g_edit == EDIT_NAME)
                name_confirm();
            else
                name_edit();
            break;
        default: join_room(room_index(g_sel_id)); break;
        }
        break;
    case MODE_CREATE:
        if (k == B_CREATE)
            host(0);
        else if (k == B_CODE)
            host(1);
        else
            set_mode(MODE_LIST);
        break;
    default:
        p2p_stop();
        set_mode(MODE_LIST);
        list_refresh();
        break;
    }
}

static int back(void *ui)
{
    g_note[0] = 0;
    if (g_edit == EDIT_NAME) {
        name_cancel();
        return 0;
    }
    if (g_edit == EDIT_CODE) {
        g_edit = EDIT_NONE;
        g_code[0] = 0;
        return 0;
    }
    switch (g_mode) {
    case MODE_HOST:
        p2p_stop();
        note("Room closed");
        fastfive_log("[mp] online: room closed\n");
        set_mode(MODE_LIST);
        list_refresh();
        return 0;
    case MODE_JOINING:
        p2p_stop();
        set_mode(MODE_LIST);
        list_refresh();
        return 0;
    case MODE_CREATE:
        set_mode(MODE_LIST);
        return 0;
    default:
        p2p_stop();
        mu_goto(ui, UI_PREVIOUS);
        fastfive_log("[mp] Online page closed\n");
        return 1;
    }
}

static void typed(unsigned *nav)
{
    int c, erased = 0;
    while ((c = fastfive_input_take_char())) {
        size_t n;
        if (g_edit == EDIT_NAME) {
            n = strlen(g_name);
            if (c == '\b') {
                erased = 1;
                if (n)
                    g_name[n - 1] = 0;
            } else if (name_char_ok(c) && n < P2P_NAME_MAX && (n || c != ' ')) {
                g_name[n] = (char)c;
                g_name[n + 1] = 0;
            }
        } else if (g_edit == EDIT_CODE) {
            n = strlen(g_code);
            if (c == '\b') {
                erased = 1;
                if (n)
                    g_code[n - 1] = 0;
            } else if (isalnum(c) && n < CODE_LEN) {
                g_code[n] = (char)toupper(c);
                g_code[n + 1] = 0;
                if (n + 1 == CODE_LEN) {
                    code_submit();
                    fastfive_input_clear_chars();
                    break;
                }
            }
        }
    }
    if (erased)
        *nav &= ~(unsigned)FASTFIVE_NAV_BACK;
}

static void follow(void)
{
    int st = p2p_state(NULL);
    char s[P2P_STATUS_MAX];
    if (g_mode == MODE_HOST) {
        if (st == P2P_FAILED || st == P2P_IDLE) {
            p2p_status(s, sizeof s);
            note("%s", st == P2P_FAILED ? s : "Room closed");
            set_mode(MODE_LIST);
        } else if (st == P2P_WAITING && (!g_host_private || p2p_peer_count() > 0))
            route_start(1);
    } else if (g_mode == MODE_JOINING) {
        if (st == P2P_FAILED || st == P2P_IDLE) {
            p2p_status(s, sizeof s);
            note("%s", st == P2P_FAILED ? s : "Not connected");
            set_mode(MODE_LIST);
        } else if (st == P2P_CONNECTED)
            route_start(0);
    } else if (g_mode == MODE_LIST && g_edit == EDIT_NONE && (st == P2P_IDLE || st == P2P_FAILED) &&
               GetTickCount() - g_list_at > LIST_EVERY_MS)
        list_refresh();
}

static void table_input(void)
{
    if (!mu_table_tapped(g_table))
        return;
    int row = mu_table_selected(g_table);
    if (g_mode != MODE_LIST || row < 0 || row >= g_nrooms) {
        mu_table_select(g_table, room_index(g_sel_id));
        return;
    }
    DWORD now = GetTickCount();
    int twice = row == g_tap_row && now - g_tap_at < DOUBLE_CLICK_MS;
    g_tap_row = row;
    g_tap_at = now;
    snprintf(g_sel_id, sizeof g_sel_id, "%s", g_rooms[row].id);
    g_focus = row;
    if (twice)
        press(B_JOIN);
}

static void keys(unsigned nav)
{
    int nrows, nf = focus_count(&nrows);
    int dir = nav & FASTFIVE_NAV_UP ? -1 : nav & FASTFIVE_NAV_DOWN ? 1 : 0;
    int side = nav & FASTFIVE_NAV_LEFT ? -1 : nav & FASTFIVE_NAV_RIGHT ? 1 : 0;
    if (g_edit == EDIT_CODE && side)
        code_step(side);
    if (g_edit == EDIT_NONE && dir && nf) {
        g_focus = g_focus < 0 ? (dir > 0 ? 0 : nf - 1) : (g_focus + dir + nf) % nf;
        if (g_focus < nrows)
            snprintf(g_sel_id, sizeof g_sel_id, "%s", g_rooms[g_focus].id);
        mu_table_select(g_table, room_index(g_sel_id));
        fastfive_padnav_point_at(g_focus < nrows ? g_table : g_btn[focus_button(g_focus, nrows)]);
    }
    if (nav & FASTFIVE_NAV_DEFAULT) {
        if (g_edit == EDIT_CODE && g_code[0])
            g_code[strlen(g_code) - 1] = 0;
        else if (g_edit == EDIT_NAME && g_name[0])
            g_name[strlen(g_name) - 1] = 0;
        else if (g_mode == MODE_LIST && g_edit == EDIT_NONE)
            list_refresh();
    }
    if (nav & FASTFIVE_NAV_ACCEPT) {
        if (g_edit == EDIT_NAME)
            press(B_NAME);
        else if (g_edit == EDIT_CODE)
            press(B_CODE);
        else if (g_focus >= 0 && g_focus < nrows)
            press(B_JOIN);
        else if (g_focus >= nrows)
            press(focus_button(g_focus, nrows));
        if (g_edit == EDIT_NONE && g_focus < 0 && focus_count(&nrows) > 0) {
            g_focus = nrows;
            fastfive_padnav_point_at(g_btn[focus_button(g_focus, nrows)]);
        }
    }
}

static void open_page(void)
{
    set_mode(MODE_LIST);
    g_keys = 0;
    g_note[0] = 0;
    g_code[0] = 0;
    g_sel_id[0] = 0;
    g_tap_row = -1;
    name_load();
    fastfive_input_clear_chars();
    list_refresh();
}

static void poll_page(void *ui, int entered, unsigned nav)
{
    if (entered) {
        open_page();
        fastfive_log("[mp] Online page opened\n");
    }
    if (nav)
        g_keys = 1;
    typed(&nav);
    follow();
    if (g_route != ROUTE_NONE)
        return;
    rooms();
    labels();
    table_input();
    int clicked = -1;
    for (int k = 0; k < BUTTONS; k++)
        if (mu_button_clicked(g_btn[k]) && g_label[k][0])
            clicked = k;
    if (mu_clicked(g_back) || (nav & FASTFIVE_NAV_BACK)) {
        if (back(ui))
            return;
    } else if (clicked >= 0)
        press(clicked);
    else
        keys(nav);
    rooms();
    labels();
    apply();
}

static int online_ours(void)
{
    return g_built && g_route == ROUTE_NONE && p2p_enabled();
}

__attribute__((force_align_arg_pointer, noinline))
static void online_goto(void *ui, int page)
{
    g_intercepted = online_ours();
    ((goto_fn)(uintptr_t)UI_GOTO)(ui, g_intercepted ? ON_PAGE : page);
}

__attribute__((force_align_arg_pointer, noinline))
static void online_goto_swap(void *ui, int page)
{
    g_intercepted = online_ours();
    ((goto_fn)(uintptr_t)UI_GOTO_SWAP)(ui, g_intercepted ? ON_PAGE : page);
}

__attribute__((force_align_arg_pointer, noinline))
static void online_state(int state, int force)
{
    if (g_intercepted) {
        g_intercepted = 0;
        return;
    }
    ((state_fn)(uintptr_t)STATE_CHANGE)(state, force);
}

__attribute__((force_align_arg_pointer, noinline))
static void mp_main_update(void *state, int ms)
{
    ((update_fn)(uintptr_t)MP_MAIN_UPDATE)(state, ms);
    void *ui = mu_ui();
    int top = mu_top_page(ui);
    unsigned nav = mu_nav();
    int entered = top != g_last_page;
    g_last_page = top;
    if (g_built && top == ON_PAGE && g_route == ROUTE_NONE)
        poll_page(ui, entered, nav);
}

static int cash_on(void)
{
    const char *e = fastfive_getenv("FASTFIVE_MULTIPLAYER_CASH");
    return !(e && (!*e || *e == '0'));
}

static void race_cash(void)
{
    char *car = ((race_car_fn)(uintptr_t)CAR_OF)(CAR_LOCAL);
    void *profile = ((object_fn)(uintptr_t)PROFILE)();
    if (!car || !profile)
        return;
    int drag = ((race_type_fn)(uintptr_t)RACE_TYPE)(((object_fn)(uintptr_t)RACE_INFO)()) == RACE_DRAG;
    int place = *(int *)(car + CAR_PLACE), wrecked = car[CAR_WRECKED] != 0;
    unsigned points = *(unsigned *)(car + CAR_POINTS) + *(unsigned *)(car + CAR_POINTS_2) +
                      *(unsigned *)(car + CAR_TAKEDOWNS) * TAKEDOWN_CASH;
    unsigned bonus = 0;
    if (place >= 1 && place <= (int)(sizeof place_bonus / sizeof *place_bonus) && !(drag && wrecked))
        bonus = place_bonus[place - 1] >> (drag ? DRAG_BONUS_SHIFT : 0);
    ((cash_fn)(uintptr_t)PROFILE_ADD_CASH)(((of_fn)(uintptr_t)PROFILE_CAR)(profile), points + bonus);
    ((void_fn)(uintptr_t)PROFILE_SAVE)(profile);
    fastfive_log("[mp] race over: place %d, %u points + %u bonus paid\n", place, points, bonus);
}

__attribute__((force_align_arg_pointer, noinline))
static void debrief_state(int state, int force)
{
    ((state_fn)(uintptr_t)STATE_CHANGE)(state, force);
    if (state == STATE_DEBRIEF && cash_on())
        race_cash();
}

static void set_flag(void *obj, int off, int v)
{
    ((unsigned char *)obj)[off] = (unsigned char)v;
}

static int room_up(void)
{
    return p2p_state(NULL) == (p2p_hosting() ? P2P_WAITING : P2P_CONNECTED);
}

static void leave_join_page(void *ui)
{
    fastfive_log("[mp] online: the room closed\n");
    g_auto_join = 0;
    ((void_fn)(uintptr_t)SESSION_DELETE)(((object_fn)(uintptr_t)GAME_OBJECT)());
    mu_goto(ui, UI_PREVIOUS);
    ((state_back_fn)(uintptr_t)STATE_BACK_TO)(((object_fn)(uintptr_t)STATE_MANAGER)(), STATE_LAN);
}

static void auto_join(void *ui, const char *name)
{
    if (g_rejoin && !strcmp(name, STATE_NAME_JOIN) && !room_up()) {
        leave_join_page(ui);
        return;
    }
    if (!g_rejoin && GetTickCount() - g_auto_t0 > AUTO_JOIN_MS) {
        fastfive_log("[mp] online: the host's race did not appear in time; pick it in the list\n");
        g_auto_join = 0;
        return;
    }
    if (strcmp(name, STATE_NAME_JOIN)) {
        if (strcmp(name, STATE_NAME_LAN) && strcmp(name, STATE_NAME_MP_MAIN))
            g_auto_join = 0;
        return;
    }
    void *menu = mu_ui_menu(ui);
    void *t = menu ? FIELD(menu, JOIN_TABLE) : NULL;
    void *comms = ((of_fn)(uintptr_t)COMMS_OF)(((object_fn)(uintptr_t)GAME_OBJECT)());
    if (!t || !comms)
        return;
    if (mu_table_row_count(t) < 1) {
        if (GetTickCount() - g_search_t0 > SEARCH_EVERY_MS) {
            g_search_t0 = GetTickCount();
            ((void_fn)(uintptr_t)COMMS_SEARCH_END)(comms);
            ((void_fn)(uintptr_t)COMMS_SEARCH)(comms);
        }
        return;
    }
    g_auto_join = 0;
    int s = ((session_fn)(uintptr_t)COMMS_SESSION)(comms, 0);
    if (s < 0 || !((connect_fn)(uintptr_t)COMMS_CONNECT)(comms, s)) {
        fastfive_log("[mp] online: the host's race did not take the join; pick it in the list\n");
        return;
    }
    mu_goto(ui, PAGE_LOBBY);
    ((state_fn)(uintptr_t)STATE_CHANGE)(STATE_LOBBY, 0);
    void *car = ((of_fn)(uintptr_t)PROFILE_CAR)(((object_fn)(uintptr_t)PROFILE)());
    ((car_fn)(uintptr_t)SET_MP_CAR)(MP_CAR_LOCAL, *(int *)((char *)car + CAR_ID));
    fastfive_log("[mp] online: joined the host's race\n");
}

static void set_game_flags(int online)
{
    void *game = ((object_fn)(uintptr_t)GAME_OBJECT)();
    set_flag(game, GAME_MP_ONLINE, online);
    set_flag(game, GAME_MP_WIFI, online);
    set_flag(game, GAME_MP_BLUETOOTH, 0);
    set_flag(game, GAME_MP_OTHER, 0);
}

static void role_open(void *ui, int hosting)
{
    set_flag(ui, UI_HOSTING, hosting);
    mu_goto(ui, hosting ? PAGE_CREATE : PAGE_JOIN);
    ((state_fn)(uintptr_t)STATE_CHANGE)(hosting ? STATE_CREATE : STATE_JOIN, 0);
    g_route = ROUTE_NONE;
    g_session = SESSION_STARTING;
    g_auto_join = !hosting;
    g_auto_t0 = g_search_t0 = GetTickCount();
}

static int after_results(void *ui, int top, const char *name)
{
    if (g_session == SESSION_IN_GAME && !strcmp(name, STATE_NAME_DEBRIEF))
        g_session = SESSION_RESULTS;
    if (g_session != SESSION_RESULTS)
        return 0;
    if (!strcmp(name, STATE_NAME_DEBRIEF)) {
        g_results_t0 = GetTickCount();
        return 1;
    }
    unsigned char *to_mp = *(unsigned char **)(uintptr_t)MENU_TO_MP_PTR;
    if (!strcmp(name, STATE_NAME_LOAD)) {
        set_game_flags(1);
        *to_mp = 1;
        g_results_t0 = GetTickCount();
        return 1;
    }
    if (strcmp(name, STATE_NAME_LAN) || top != PAGE_LAN) {
        if (GetTickCount() - g_results_t0 <= ROUTE_TIMEOUT_MS)
            return 1;
        fastfive_log("[mp] online: the menu did not open after the race (%s, page %d)\n", name, top);
        *to_mp = 0;
        g_session = SESSION_NONE;
        return 0;
    }
    if (!room_up()) {
        fastfive_log("[mp] online: the room is closed, to the Lobbies page\n");
        g_session = SESSION_IN_GAME;
        return 0;
    }
    fastfive_log("[mp] online: the room is still open, back to the game's %s\n",
                 p2p_hosting() ? "race setup" : "lobby");
    g_setup_seen = 0;
    g_rejoin = 1;
    role_open(ui, p2p_hosting());
    return 1;
}

static int go_home(void *ui, int top, const char *name)
{
    if (g_route == ROUTE_HOME) {
        if (strcmp(name, STATE_NAME_MP_MAIN) || top == PAGE_LAN)
            return 1;
        set_game_flags(0);
        g_last_page = -1;
        mu_goto(ui, ON_PAGE);
        g_route = ROUTE_NONE;
        fastfive_log("[mp] online: back to the Lobbies page\n");
        return 1;
    }
    if (g_session == SESSION_STARTING && strcmp(name, STATE_NAME_LAN) && strcmp(name, STATE_NAME_MP_MAIN))
        g_session = SESSION_IN_GAME;
    if (!strcmp(name, STATE_NAME_MENU))
        g_session = SESSION_NONE;
    if (g_session != SESSION_IN_GAME || g_route != ROUTE_NONE || top != PAGE_LAN || strcmp(name, STATE_NAME_LAN))
        return 0;
    g_session = SESSION_NONE;
    g_auto_join = 0;
    p2p_stop();
    mu_goto(ui, UI_PREVIOUS);
    ((state_back_fn)(uintptr_t)STATE_BACK_TO)(((object_fn)(uintptr_t)STATE_MANAGER)(), STATE_MP_MAIN);
    g_route = ROUTE_HOME;
    g_route_t0 = GetTickCount();
    return 1;
}

void fastfive_mp_between_frames(void *state, const char *name)
{
    (void)state;
    if (!g_hooked || !name)
        return;
    void *ui = mu_ui();
    if (!ui)
        return;
    int top = mu_top_page(ui);
    fastfive_input_capture_escape(g_built && top == ON_PAGE && g_route == ROUTE_NONE);
    if (g_route != ROUTE_NONE && GetTickCount() - g_route_t0 > ROUTE_TIMEOUT_MS) {
        fastfive_log("[mp] online: the game's pages did not open in time\n");
        g_route = ROUTE_NONE;
    }
    if (g_route == ROUTE_POP) {
        mu_goto(ui, UI_PREVIOUS);
        g_route = ROUTE_LAN;
        return;
    }
    if (g_route == ROUTE_LAN && top != ON_PAGE && !strcmp(name, STATE_NAME_MP_MAIN)) {
        set_game_flags(1);
        mu_goto(ui, PAGE_LAN);
        ((state_fn)(uintptr_t)STATE_CHANGE)(STATE_LAN, 0);
        g_route = ROUTE_ROLE;
        return;
    }
    if (g_route == ROUTE_ROLE && top == PAGE_LAN && !strcmp(name, STATE_NAME_LAN)) {
        g_rejoin = 0;
        role_open(ui, g_route_host);
        return;
    }
    if (after_results(ui, top, name))
        return;
    if (go_home(ui, top, name))
        return;
    if (g_auto_join)
        auto_join(ui, name);
    slots_sync(ui, name);
    if (g_route == ROUTE_NONE && g_session != SESSION_RESULTS && p2p_state(NULL) != P2P_IDLE &&
        (!strcmp(name, STATE_NAME_MENU) || (!strcmp(name, STATE_NAME_MP_MAIN) && top != ON_PAGE)))
        p2p_stop();
}

void fastfive_mp_build(void *menu)
{
    static const mu_imm imm[] = {
        {JOIN_CONTAINER_IMM, JOIN_CONTAINER_ID, ON_CONTAINER},
        {JOIN_PAGE_IMM, PAGE_JOIN, ON_PAGE},
        {JOIN_SLOT_IMM, JOIN_CONTAINER_ID, ON_CONTAINER},
    };
    g_built = 0;
    g_last_page = -1;
    if (!g_hooked || !menu || !(g_ui = FIELD(menu, MENU_UI)))
        return;
    memset(g_fields, 0, sizeof g_fields);
    FIELD(g_fields, MENU_UI) = g_ui;
    if (!mu_clone(g_fields, PAGE_JOIN, imm, sizeof imm / sizeof *imm)) {
        fastfive_log("[mp] the Join page's code is not as expected; no Online page\n");
        return;
    }
    void *box = FIELD(g_fields, JOIN_CONTAINER);
    g_back = FIELD(g_fields, JOIN_BACK);
    g_table = FIELD(g_fields, JOIN_TABLE);
    g_btn[B_JOIN] = FIELD(g_fields, JOIN_JOIN);
    g_btn[B_REFRESH] = FIELD(g_fields, JOIN_REFRESH);
    if (!box || !g_back || !g_table || !g_btn[B_JOIN] || !g_btn[B_REFRESH]) {
        fastfive_log("[mp] the Join page has no list, Join, Refresh or Back; no Online page\n");
        return;
    }
    int rx = mu_text_x(g_btn[B_REFRESH]), ry = mu_text_y(g_btn[B_REFRESH]);
    int jx = mu_text_x(g_btn[B_JOIN]), jy = mu_text_y(g_btn[B_JOIN]);
    g_btn[B_CREATE] = mu_bar_button_new(g_ui, box, TEXT_JOIN, ALIGN_LEFT);
    mu_text_place(g_btn[B_CREATE], LAYOUT_WIDTH - jx, ry);
    g_btn[B_CODE] = mu_bar_button_new(g_ui, box, TEXT_JOIN, ALIGN_RIGHT);
    mu_text_place(g_btn[B_CODE], jx, ry);
    g_btn[B_NAME] = mu_bar_button_new(g_ui, box, TEXT_JOIN, ALIGN_CENTRE);
    mu_text_place(g_btn[B_NAME], rx, jy);
    g_status = mu_text_new(box, MU_SLOT_TEXT1, MU_FONT_SMALL);
    mu_text_place(g_status, rx, ry - (jy - ry));
    mu_set_text(g_status, "");
    mu_table_header(g_table, COL_CLASS, NO_HEADER);
    mu_table_header(g_table, COL_STATE, NO_HEADER);
    for (int k = 0; k < BUTTONS; k++) {
        g_btn_on[k] = -1;
        g_btn_shown[k][0] = 0;
    }
    g_status_shown[0] = 0;
    g_status_font = MU_FONT_SMALL;
    g_table_sig[0] = 0;
    open_page();
    rooms();
    labels();
    apply();
    g_built = 1;
    fastfive_log("[mp] Online page %d (Lobbies) built\n", ON_PAGE);
}

static int call_is(uint32_t at, uint32_t target)
{
    const unsigned char *c = (const unsigned char *)(uintptr_t)at;
    return *c == CALL_OPCODE && at + CALL_LEN + *(const uint32_t *)(c + 1) == target;
}

static void call_to(uint32_t at, void *fn)
{
    mu_poke32(at + 1, (uint32_t)(uintptr_t)fn - (at + CALL_LEN));
}

static void lobby_default(void)
{
    if (fastfive_config_env_set(FASTFIVE_LOBBY_KEY) || fastfive_config_stored(FASTFIVE_LOBBY_KEY))
        return;
    fastfive_config_set(FASTFIVE_LOBBY_KEY, FASTFIVE_LOBBY_DEFAULT);
}

static void cash_install(void)
{
    const size_t n = sizeof debrief_calls / sizeof *debrief_calls;
    for (size_t i = 0; i < n; i++)
        if (!call_is(debrief_calls[i], STATE_CHANGE)) {
            fastfive_log("[mp] the multiplayer finish code is not as expected; MULTIPLAYER_CASH skipped\n");
            return;
        }
    for (size_t i = 0; i < n; i++)
        call_to(debrief_calls[i], (void *)debrief_state);
}

void fastfive_mp_install(void)
{
    lobby_default();
    cash_install();
    if (*(const uint32_t *)(uintptr_t)MP_MAIN_UPDATE_SLOT != MP_MAIN_UPDATE || !call_is(ONLINE_GOTO_SWAP_CALL, UI_GOTO_SWAP) ||
        !call_is(ONLINE_GOTO_CALL, UI_GOTO) || !call_is(ONLINE_STATE_CALL, STATE_CHANGE)) {
        fastfive_log("[mp] the multiplayer menu's code is not as expected; Online keeps the game's own page\n");
        return;
    }
    call_to(ONLINE_GOTO_SWAP_CALL, (void *)online_goto_swap);
    call_to(ONLINE_GOTO_CALL, (void *)online_goto);
    call_to(ONLINE_STATE_CALL, (void *)online_state);
    g_hooked = mu_poke32(MP_MAIN_UPDATE_SLOT, (uint32_t)(uintptr_t)mp_main_update);
}
