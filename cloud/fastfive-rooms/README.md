# Fast Five rooms server

The server behind Multiplayer > Online Racing in the PC port: a Cloudflare Worker with one D1 (SQLite) table. It lists
rooms and swaps the players' addresses. Race traffic goes straight between the players' PCs (STUN and UDP hole punching
in `host/shims/p2p.c`) and does not pass through it.

The port's own server is `https://fastfive-rooms.adriansyah101.workers.dev`, the game's default `LOBBY_URL`. Deploy this
folder to run your own.

| File | What it is |
|---|---|
| `schema.sql` | The `rooms` table and its index |
| `src/index.js` | The Worker: five endpoints and a cron purge |
| `wrangler.toml` | The Worker, its D1 binding (`database_id` is the port's database; put yours there to deploy your own), `ROOM_TTL_MS` and the cron (every 15 min) |
| `test/local.mjs` | The same Worker on your PC, with Node's SQLite standing in for D1 |

## Endpoints

| Call | Body | Answer |
|---|---|---|
| `POST /rooms/host` | `is_private` (0 or 1), `host_name`, `pub_ip`, `pub_port`, `lan_ip`, `lan_port`, optional `max_players` (2-10, default 10) | `room_id`, `room_code` (6 characters), `host_token` |
| `POST /rooms/heartbeat` | `room_id`, `host_token`, optional `pub_ip` + `pub_port`, `player_count` (1-10), `max_players` (2-10) | `guests`: the endpoints of the players waiting to be punched, in order, each given once |
| `GET /rooms` | | `rooms` (up to 20): public rooms whose TTL has not run out: `room_id`, `host_name`, `player_count`, `max_players` |
| `POST /rooms/join` | `room_id` (public rooms) or `room_code` (any room), `pub_ip`, `pub_port`, `lan_ip`, `lan_port` | the host's `pub_ip`, `pub_port`, `lan_ip`, `lan_port`, `host_name` |
| `POST /rooms/close` | `room_id`, `host_token` | `ok` |

- A private room is never listed and cannot be joined by its id; only its code finds it.
- `host_token` is never sent back after `/rooms/host`; the list carries no address and no code.
- Up to 9 guests wait in the room's queue; the same guest twice is queued once. A join is 409 `full` when
  `player_count` plus the queue reaches `max_players`; 409 `busy` only when two joins race (the port retries for
  10 s); an unknown or expired room 404.
- `max_players` follows the host's Slots and is never set below `player_count`. Guests handed over by a heartbeat
  count as players until the next one.
- A heartbeat or a host renews the room's TTL (`ROOM_TTL_MS`, 45 000). An expired room leaves the list; a late
  heartbeat brings it back. Rows over a minute past their TTL are deleted by hosting (at most once a minute per
  isolate) and by the cron.
- A missing or invalid `pub_ip` is taken from Cloudflare's `CF-Connecting-IP`.
- Names are 1-16 printable ASCII characters without `<`, `>`, `&`, `"` or `\`.
- The game sends a heartbeat every 8 s while nobody has joined, every 20 s with players, and at once when the player
  count or size changes. A closed game sends `/rooms/close`; after a crash the TTL ends the room.

## Load on D1

- `GET /rooms` never writes. Its answer is kept in the isolate's memory for 3 s and dropped when a host, join,
  close or a heartbeat that changes the list runs there; otherwise it is one seek on
  `idx_rooms_public_expires (is_private, expires_at)`.
- A heartbeat with nothing changed and over 20 s of TTL left only reads the room. It writes when the count, size,
  address or queue changed, or to renew the TTL.
- `node test/local.mjs test` counts queries: 10 minutes of one waiting host (heartbeat every 8 s) and one Lobbies
  page (list every 10 s) make 153 queries and 18 rows written. The earlier server and timings (heartbeat 3 s, list 5 s)
  made 520 and 200. The count is of changed rows; D1 also counts index rows, and the cron adds 96 queries a day.

## Deploying

```sh
npx wrangler d1 create fastfive-rooms
npx wrangler d1 execute fastfive-rooms --remote --file=schema.sql
npx wrangler deploy
```

Put the `database_id` that the first command prints into `wrangler.toml` before the other two. The last command prints
the Worker's address. Put it in `LOBBY_URL` in the game's `FastFive.ini`, or in the `FASTFIVE_LOBBY_URL` environment
variable.

To upgrade a database made with the first table (columns `updated_at` and `guest_*`, index `rooms_public`), drop the
table and create it again before deploying. This deletes the open rooms, which the players can host again:

```sh
npx wrangler d1 execute fastfive-rooms --remote --command "DROP TABLE IF EXISTS rooms"
npx wrangler d1 execute fastfive-rooms --remote --file=schema.sql
npx wrangler deploy
```

## Testing on your PC

```sh
node test/local.mjs test               # the checks
node test/local.mjs serve --port 8787  # http://127.0.0.1:8787 for the game's LOBBY_URL
```
