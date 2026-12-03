const ROOM_TTL_MS = 45000;
const REFRESH_BELOW_MS = 20000;
const PURGE_EVERY_MS = 60000;
const PURGE_GRACE_MS = 60000;
const LIST_CACHE_MS = 3000;
const CODE_ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
const CODE_LENGTH = 6;
const CODE_TRIES = 8;
const ID_BYTES = 8;
const TOKEN_BYTES = 16;
const NAME_MAX = 16;
const BODY_MAX = 2048;
const LIST_MAX = 20;
const PLAYERS_MIN = 2;
const PLAYERS_MAX = 10;
const PLAYERS_DEFAULT = 10;
const GUESTS_MAX = PLAYERS_MAX - 1;
const PORT_MAX = 65535;
const NO_GUESTS = "[]";

const HTTP_OK = 200;
const HTTP_BAD = 400;
const HTTP_FORBIDDEN = 403;
const HTTP_NOT_FOUND = 404;
const HTTP_METHOD = 405;
const HTTP_CONFLICT = 409;
const HTTP_TOO_LARGE = 413;
const HTTP_ERROR = 500;

const ROUTE_LIST = "/rooms";
const ROUTE_HOST = "/rooms/host";
const ROUTE_HEARTBEAT = "/rooms/heartbeat";
const ROUTE_JOIN = "/rooms/join";
const ROUTE_CLOSE = "/rooms/close";

const ID_RE = /^[0-9a-f]{16}$/;
const TOKEN_RE = /^[0-9a-f]{32}$/;
const CODE_RE = /^[A-Z0-9]{6,8}$/;
const IPV4_RE = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/;
const NAME_RE = /^[\x20-\x7e]+$/;
const NAME_BANNED_RE = /[<>&"\\]/;

const isolate = { list: null, listAt: 0, purgedAt: 0 };

export function now() {
  return Date.now();
}

export function resetIsolate() {
  isolate.list = null;
  isolate.listAt = 0;
  isolate.purgedAt = 0;
}

function ttl(env) {
  const v = parseInt(env && env.ROOM_TTL_MS, 10);
  return v > 0 ? v : ROOM_TTL_MS;
}

function forgetList() {
  isolate.list = null;
}

function respond(status, text) {
  return new Response(text, {
    status,
    headers: { "content-type": "application/json", "cache-control": "no-store" },
  });
}

function json(status, value) {
  return respond(status, JSON.stringify(value));
}

function fail(status, error) {
  return json(status, { error });
}

function hex(bytes) {
  const b = new Uint8Array(bytes);
  crypto.getRandomValues(b);
  return Array.from(b, (x) => x.toString(16).padStart(2, "0")).join("");
}

export function makeCode() {
  const b = new Uint8Array(CODE_LENGTH);
  crypto.getRandomValues(b);
  return Array.from(b, (x) => CODE_ALPHABET[x % CODE_ALPHABET.length]).join("");
}

export function validIp(s) {
  const m = typeof s === "string" ? IPV4_RE.exec(s) : null;
  if (!m) return false;
  const parts = m.slice(1).map(Number);
  return parts.every((p) => p <= 255) && parts.some((p) => p !== 0);
}

export function validPort(p) {
  return Number.isInteger(p) && p > 0 && p <= PORT_MAX;
}

export function cleanName(s) {
  if (typeof s !== "string") return null;
  const t = s.trim();
  if (!t.length || t.length > NAME_MAX || !NAME_RE.test(t) || NAME_BANNED_RE.test(t)) return null;
  return t;
}

function validMax(m) {
  return Number.isInteger(m) && m >= PLAYERS_MIN && m <= PLAYERS_MAX;
}

function guestList(text) {
  try {
    const v = JSON.parse(text || NO_GUESTS);
    return Array.isArray(v) ? v : [];
  } catch {
    return [];
  }
}

function endpoint(body, request) {
  let pub_ip = body.pub_ip;
  if (!validIp(pub_ip)) pub_ip = request.headers.get("cf-connecting-ip");
  if (!validIp(pub_ip) || !validPort(body.pub_port)) return null;
  if (!validIp(body.lan_ip) || !validPort(body.lan_port)) return null;
  return { pub_ip, pub_port: body.pub_port, lan_ip: body.lan_ip, lan_port: body.lan_port };
}

async function readBody(request) {
  const text = await request.text();
  if (text.length > BODY_MAX) return { error: HTTP_TOO_LARGE };
  try {
    const v = JSON.parse(text);
    if (!v || typeof v !== "object" || Array.isArray(v)) return { error: HTTP_BAD };
    return { value: v };
  } catch {
    return { error: HTTP_BAD };
  }
}

async function purgeNow(env, t) {
  const r = await env.DB.prepare("DELETE FROM rooms WHERE expires_at <= ?").bind(t - PURGE_GRACE_MS).run();
  return (r.meta && r.meta.changes) || 0;
}

async function purge(env, t) {
  if (t - isolate.purgedAt < PURGE_EVERY_MS) return;
  isolate.purgedAt = t;
  await purgeNow(env, t);
}

async function owned(env, body) {
  if (typeof body.room_id !== "string" || !ID_RE.test(body.room_id)) return null;
  if (typeof body.host_token !== "string" || !TOKEN_RE.test(body.host_token)) return null;
  return env.DB.prepare("SELECT * FROM rooms WHERE room_id = ? AND host_token = ?")
    .bind(body.room_id, body.host_token).first();
}

async function host(env, request, body) {
  const name = cleanName(body.host_name);
  const ep = endpoint(body, request);
  if (!name || !ep || (body.is_private !== 0 && body.is_private !== 1)) return fail(HTTP_BAD, "bad room");
  const max = body.max_players === undefined ? PLAYERS_DEFAULT : body.max_players;
  if (!validMax(max)) return fail(HTTP_BAD, "bad max_players");
  const t = now();
  await purge(env, t);
  const room_id = hex(ID_BYTES), host_token = hex(TOKEN_BYTES);
  for (let i = 0; i < CODE_TRIES; i++) {
    const room_code = makeCode();
    try {
      await env.DB.prepare(
        "INSERT INTO rooms (room_id, room_code, host_token, host_name, is_private, host_pub_ip, host_pub_port, " +
        "host_lan_ip, host_lan_port, guests, player_count, max_players, expires_at) " +
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 1, ?, ?)")
        .bind(room_id, room_code, host_token, name, body.is_private, ep.pub_ip, ep.pub_port, ep.lan_ip, ep.lan_port,
              NO_GUESTS, max, t + ttl(env)).run();
      if (!body.is_private) forgetList();
      return json(HTTP_OK, { room_id, room_code, host_token });
    } catch (e) {
      if (!/UNIQUE/i.test(String(e && e.message))) throw e;
    }
  }
  return fail(HTTP_ERROR, "no free room code");
}

async function heartbeat(env, request, body) {
  const row = await owned(env, body);
  if (!row) return fail(HTTP_FORBIDDEN, "not your room");
  let pub_ip = row.host_pub_ip, pub_port = row.host_pub_port, count = row.player_count, max = row.max_players;
  if (body.pub_ip !== undefined || body.pub_port !== undefined) {
    if (!validIp(body.pub_ip) || !validPort(body.pub_port)) return fail(HTTP_BAD, "bad endpoint");
    pub_ip = body.pub_ip;
    pub_port = body.pub_port;
  }
  if (body.player_count !== undefined) {
    if (!Number.isInteger(body.player_count) || body.player_count < 1 || body.player_count > PLAYERS_MAX)
      return fail(HTTP_BAD, "bad player_count");
    count = body.player_count;
  }
  if (body.max_players !== undefined) {
    if (!validMax(body.max_players)) return fail(HTTP_BAD, "bad max_players");
    max = body.max_players;
  }
  max = Math.max(max, count);
  const t = now();
  const guests = guestList(row.guests);
  const shown = count !== row.player_count || max !== row.max_players || row.expires_at <= t;
  const moved = pub_ip !== row.host_pub_ip || pub_port !== row.host_pub_port;
  if (!shown && !moved && !guests.length && row.expires_at - t > REFRESH_BELOW_MS)
    return json(HTTP_OK, { ok: true, room_code: row.room_code, guests: [] });
  const r = await env.DB.prepare(
    "UPDATE rooms SET host_pub_ip = ?, host_pub_port = ?, player_count = ?, max_players = ?, expires_at = ?, guests = ? " +
    "WHERE room_id = ? AND guests = ?")
    .bind(pub_ip, pub_port, Math.min(count + guests.length, max), max, t + ttl(env), NO_GUESTS, row.room_id, row.guests).run();
  let given = guests;
  if (!r.meta || !r.meta.changes) {
    given = [];
    await env.DB.prepare(
      "UPDATE rooms SET host_pub_ip = ?, host_pub_port = ?, player_count = ?, max_players = ?, expires_at = ? WHERE room_id = ?")
      .bind(pub_ip, pub_port, count, max, t + ttl(env), row.room_id).run();
  }
  if ((shown || guests.length) && !row.is_private) forgetList();
  return json(HTTP_OK, { ok: true, room_code: row.room_code, guests: given });
}

async function list(env) {
  const t = now();
  if (isolate.list !== null && t - isolate.listAt < LIST_CACHE_MS) return respond(HTTP_OK, isolate.list);
  const r = await env.DB.prepare(
    "SELECT room_id, host_name, player_count, max_players FROM rooms WHERE is_private = 0 AND expires_at > ? " +
    "ORDER BY expires_at DESC LIMIT ?").bind(t, LIST_MAX).all();
  isolate.list = JSON.stringify({ rooms: r.results || [] });
  isolate.listAt = t;
  return respond(HTTP_OK, isolate.list);
}

async function join(env, request, body) {
  const ep = endpoint(body, request);
  if (!ep) return fail(HTTP_BAD, "bad endpoint");
  let row = null;
  const t = now();
  if (typeof body.room_id === "string") {
    if (!ID_RE.test(body.room_id)) return fail(HTTP_BAD, "bad room_id");
    row = await env.DB.prepare("SELECT * FROM rooms WHERE room_id = ? AND is_private = 0 AND expires_at > ?")
      .bind(body.room_id, t).first();
  } else if (typeof body.room_code === "string") {
    const code = body.room_code.trim().toUpperCase();
    if (!CODE_RE.test(code)) return fail(HTTP_BAD, "bad room_code");
    row = await env.DB.prepare("SELECT * FROM rooms WHERE room_code = ? AND expires_at > ?").bind(code, t).first();
  } else {
    return fail(HTTP_BAD, "room_id or room_code");
  }
  if (!row) return fail(HTTP_NOT_FOUND, "no such room");
  const answer = {
    room_id: row.room_id, host_name: row.host_name,
    pub_ip: row.host_pub_ip, pub_port: row.host_pub_port, lan_ip: row.host_lan_ip, lan_port: row.host_lan_port,
  };
  const guests = guestList(row.guests);
  if (guests.some((g) => g.pub_ip === ep.pub_ip && g.pub_port === ep.pub_port)) return json(HTTP_OK, answer);
  if (row.player_count + guests.length >= row.max_players || guests.length >= GUESTS_MAX) return fail(HTTP_CONFLICT, "full");
  const r = await env.DB.prepare("UPDATE rooms SET guests = ? WHERE room_id = ? AND guests = ?")
    .bind(JSON.stringify([...guests, ep]), row.room_id, row.guests).run();
  if (!r.meta || !r.meta.changes) return fail(HTTP_CONFLICT, "busy");
  return json(HTTP_OK, answer);
}

async function close(env, request, body) {
  const row = await owned(env, body);
  if (!row) return fail(HTTP_FORBIDDEN, "not your room");
  await env.DB.prepare("DELETE FROM rooms WHERE room_id = ?").bind(row.room_id).run();
  if (!row.is_private) forgetList();
  return json(HTTP_OK, { ok: true });
}

const POSTS = { [ROUTE_HOST]: host, [ROUTE_HEARTBEAT]: heartbeat, [ROUTE_JOIN]: join, [ROUTE_CLOSE]: close };

export default {
  async fetch(request, env) {
    const path = new URL(request.url).pathname.replace(/\/+$/, "") || "/";
    try {
      if (path === ROUTE_LIST) {
        if (request.method !== "GET") return fail(HTTP_METHOD, "GET only");
        return await list(env);
      }
      const fn = POSTS[path];
      if (!fn) return fail(HTTP_NOT_FOUND, "no such route");
      if (request.method !== "POST") return fail(HTTP_METHOD, "POST only");
      const b = await readBody(request);
      if (b.error) return fail(b.error, "bad body");
      return await fn(env, request, b.value);
    } catch {
      return fail(HTTP_ERROR, "server error");
    }
  },
  async scheduled(event, env) {
    const t = now();
    isolate.purgedAt = t;
    if (await purgeNow(env, t)) forgetList();
  },
};
