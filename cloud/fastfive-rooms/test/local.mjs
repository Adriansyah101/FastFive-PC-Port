import { DatabaseSync } from "node:sqlite";
import { readFileSync } from "node:fs";
import http from "node:http";
import worker, { cleanName, makeCode, resetIsolate, validIp, validPort } from "../src/index.js";

const schema = readFileSync(new URL("../schema.sql", import.meta.url), "utf8");
const DEFAULT_PORT = 8787;
const LOCAL_HOST = "127.0.0.1";

class Stmt {
  constructor(d1, sql, args) { this.d1 = d1; this.sql = sql; this.args = args; }
  bind(...args) { return new Stmt(this.d1, this.sql, args); }
  async all() {
    const rows = this.d1.db.prepare(this.sql).all(...this.args);
    this.d1.count(rows.length, 0);
    return { results: rows, success: true };
  }
  async first() {
    const row = this.d1.db.prepare(this.sql).get(...this.args) ?? null;
    this.d1.count(row ? 1 : 0, 0);
    return row;
  }
  async run() {
    const r = this.d1.db.prepare(this.sql).run(...this.args);
    this.d1.count(0, Number(r.changes));
    return { success: true, meta: { changes: Number(r.changes) } };
  }
}

class D1 {
  constructor(file = ":memory:") {
    this.db = new DatabaseSync(file);
    this.db.exec(schema);
    this.stats = { queries: 0, reads: 0, writes: 0 };
  }
  count(reads, writes) { this.stats.queries++; this.stats.reads += reads; this.stats.writes += writes; }
  prepare(sql) { return new Stmt(this, sql, []); }
}

const realNow = Date.now;
let skew = 0;
Date.now = () => realNow() + skew;

async function call(env, method, path, body, headers = {}) {
  const init = { method, headers: { ...headers } };
  if (body !== undefined) {
    init.headers["content-type"] = "application/json";
    init.body = typeof body === "string" ? body : JSON.stringify(body);
  }
  const resp = await worker.fetch(new Request("http://rooms.test" + path, init), env);
  const text = await resp.text();
  let value = null;
  try { value = JSON.parse(text); } catch { }
  return { status: resp.status, value, text };
}

const EP_A = { pub_ip: "203.0.113.10", pub_port: 40001, lan_ip: "192.168.1.10", lan_port: 50001 };
const EP_B = { pub_ip: "198.51.100.20", pub_port: 40002, lan_ip: "192.168.1.20", lan_port: 50002 };
const EP_C = { pub_ip: "198.51.100.30", pub_port: 40003, lan_ip: "10.0.0.30", lan_port: 50003 };

function counted(env) {
  const c = env.DB.stats;
  return { queries: c.queries, reads: c.reads, writes: c.writes };
}

function since(env, before) {
  const c = counted(env);
  return { queries: c.queries - before.queries, reads: c.reads - before.reads, writes: c.writes - before.writes };
}

function ep(n) {
  return { pub_ip: "198.51.100." + (40 + n), pub_port: 41000 + n, lan_ip: "10.0.1." + (40 + n), lan_port: 51000 + n };
}

async function selfTest() {
  let checks = 0, fails = 0;
  const check = (ok, what) => { checks++; if (!ok) { fails++; console.log("FAIL: " + what); } };
  const env = { DB: new D1(), ROOM_TTL_MS: "45000" };
  const beat = (room, extra = {}) =>
    call(env, "POST", "/rooms/heartbeat", { room_id: room.room_id, host_token: room.host_token, ...extra });

  check(validIp("1.2.3.4") && !validIp("0.0.0.0") && !validIp("256.1.1.1") && !validIp("1.2.3") && !validIp(7), "validIp");
  check(validPort(1) && validPort(65535) && !validPort(0) && !validPort(65536) && !validPort(1.5) && !validPort("80"), "validPort");
  check(cleanName(" Racer ") === "Racer" && !cleanName("") && !cleanName("x".repeat(17)) && !cleanName("<b>") &&
        !cleanName("a\nb") && !cleanName("é"), "cleanName");
  check(/^[A-Z2-9]{6}$/.test(makeCode()) && !/[IO01]/.test(makeCode() + makeCode() + makeCode()), "makeCode alphabet");

  let r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "Pub", ...EP_A });
  check(r.status === 200 && /^[0-9a-f]{16}$/.test(r.value.room_id) && /^[A-Z0-9]{6}$/.test(r.value.room_code) &&
        /^[0-9a-f]{32}$/.test(r.value.host_token), "host public: " + r.text);
  const pub = r.value;
  r = await call(env, "POST", "/rooms/host", { is_private: 1, host_name: "Priv", ...EP_B });
  check(r.status === 200, "host private: " + r.text);
  const priv = r.value;
  check(pub.room_code !== priv.room_code, "codes differ");

  r = await call(env, "GET", "/rooms");
  check(r.status === 200 && r.value.rooms.length === 1 && r.value.rooms[0].room_id === pub.room_id, "list = public only: " + r.text);
  check(!/host_token|pub_ip|lan_ip|room_code|guests|Priv/.test(r.text), "list hides token, endpoints, code, guests and private rooms");
  check(r.value.rooms[0].host_name === "Pub" && r.value.rooms[0].player_count === 1 && r.value.rooms[0].max_players === 10,
        "list row: 1/10 by default");

  r = await call(env, "POST", "/rooms/join", { room_id: priv.room_id, ...EP_C });
  check(r.status === 404, "private room not joinable by id: " + r.status);
  r = await call(env, "POST", "/rooms/join", { room_code: priv.room_code.toLowerCase(), ...EP_C });
  check(r.status === 200 && r.value.pub_ip === EP_B.pub_ip && r.value.pub_port === EP_B.pub_port &&
        r.value.lan_ip === EP_B.lan_ip && r.value.lan_port === EP_B.lan_port && r.value.host_name === "Priv",
        "join private by code (lower case): " + r.text);
  check(!/host_token/.test(r.text), "join hides the token");

  r = await call(env, "POST", "/rooms/join", { room_id: pub.room_id, ...EP_B });
  check(r.status === 200 && r.value.pub_ip === EP_A.pub_ip && r.value.lan_port === EP_A.lan_port, "join public by id: " + r.text);
  r = await call(env, "POST", "/rooms/join", { room_id: pub.room_id, ...EP_C });
  check(r.status === 200, "a second guest queues before the heartbeat: " + r.text);
  r = await call(env, "POST", "/rooms/join", { room_id: pub.room_id, ...EP_C });
  check(r.status === 200, "the same guest again is not queued twice");

  r = await beat(pub, { host_token: "0".repeat(32) });
  check(r.status === 403, "heartbeat with a wrong token");
  r = await beat(pub, { player_count: 1 });
  check(r.status === 200 && r.value.guests.length === 2 && r.value.guests[0].pub_ip === EP_B.pub_ip &&
        r.value.guests[0].lan_ip === EP_B.lan_ip && r.value.guests[0].lan_port === EP_B.lan_port &&
        r.value.guests[1].pub_ip === EP_C.pub_ip, "heartbeat gives both queued guests in order: " + r.text);
  r = await call(env, "GET", "/rooms");
  check(r.value.rooms[0].player_count === 3, "given guests hold their places until the next heartbeat");
  r = await beat(pub, { player_count: 3 });
  check(r.status === 200 && r.value.guests.length === 0, "guests are given once");

  r = await beat(pub, { max_players: 4 });
  check(r.status === 200, "Slots 10 -> 4: " + r.text);
  r = await call(env, "GET", "/rooms");
  check(r.value.rooms[0].player_count === 3 && r.value.rooms[0].max_players === 4, "list shows 3/4 at once: " + r.text);
  r = await call(env, "POST", "/rooms/join", { room_id: pub.room_id, ...ep(1) });
  check(r.status === 200, "the fourth player joins");
  r = await call(env, "POST", "/rooms/join", { room_id: pub.room_id, ...ep(2) });
  check(r.status === 409 && r.value.error === "full", "a queued guest counts: 3 + 1 of 4 is full");
  r = await beat(pub, { player_count: 3, max_players: 4 });
  r = await beat(pub, { player_count: 4, max_players: 4 });
  r = await call(env, "GET", "/rooms");
  check(r.value.rooms[0].player_count === 4 && r.value.rooms[0].max_players === 4, "list shows 4/4");
  r = await call(env, "POST", "/rooms/join", { room_id: pub.room_id, ...ep(3) });
  check(r.status === 409 && r.value.error === "full", "4/4 is full");
  r = await beat(pub, { player_count: 4, max_players: 2 });
  r = await call(env, "GET", "/rooms");
  check(r.status === 200 && r.value.rooms[0].max_players === 4, "max_players is never set below player_count");
  r = await beat(pub, { max_players: 11 });
  check(r.status === 400, "max_players 11");
  r = await beat(pub, { max_players: 1 });
  check(r.status === 400, "max_players 1");
  r = await beat(pub, { player_count: 11 });
  check(r.status === 400, "player_count 11");
  r = await beat(pub, { player_count: 1, max_players: 10, pub_ip: "203.0.113.99", pub_port: 41000 });
  r = await call(env, "POST", "/rooms/join", { room_id: pub.room_id, ...EP_C });
  check(r.status === 200 && r.value.pub_ip === "203.0.113.99" && r.value.pub_port === 41000, "heartbeat moves the endpoint");
  await beat(pub, { player_count: 1, max_players: 10 });

  r = await call(env, "POST", "/rooms/host", { is_private: 1, host_name: "Ten", ...EP_A, max_players: 10 });
  const ten = r.value;
  let joined = 0;
  for (let i = 0; i < 9; i++) {
    r = await call(env, "POST", "/rooms/join", { room_code: ten.room_code, ...ep(10 + i) });
    joined += r.status === 200;
  }
  check(joined === 9, "nine guests queue in a 10-player room: " + joined);
  r = await call(env, "POST", "/rooms/join", { room_code: ten.room_code, ...ep(30) });
  check(r.status === 409 && r.value.error === "full", "the tenth guest: full at 10/10");
  r = await beat(ten, { player_count: 1, max_players: 10 });
  check(r.status === 200 && r.value.guests.length === 9 && new Set(r.value.guests.map((g) => g.pub_port)).size === 9,
        "one heartbeat gives all nine guests");
  r = await beat(ten, { player_count: 10, max_players: 10 });
  r = await call(env, "POST", "/rooms/join", { room_code: ten.room_code, ...ep(31) });
  check(r.status === 409, "10/10 stays full");

  r = await call(env, "POST", "/rooms/join", { room_code: "ZZZZZZ", ...EP_C });
  check(r.status === 404, "unknown code");
  r = await call(env, "POST", "/rooms/join", { room_code: "AB", ...EP_C });
  check(r.status === 400, "short code");
  r = await call(env, "POST", "/rooms/join", { ...EP_C });
  check(r.status === 400, "no room named");

  r = await call(env, "POST", "/rooms/host", { is_private: 2, host_name: "X", ...EP_A });
  check(r.status === 400, "is_private 2");
  r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "<x>", ...EP_A });
  check(r.status === 400, "bad name");
  r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "X", ...EP_A, lan_port: 0 });
  check(r.status === 400, "bad port");
  r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "X", ...EP_A, max_players: 1 });
  check(r.status === 400, "max_players 1");
  r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "X", ...EP_A, max_players: 11 });
  check(r.status === 400, "max_players 11");
  r = await call(env, "POST", "/rooms/host", { is_private: 1, host_name: "Two", ...EP_A, max_players: 2 });
  check(r.status === 200, "max_players 2");
  r = await call(env, "POST", "/rooms/host", { is_private: 1, host_name: "X", ...EP_A, pub_ip: undefined },
                 { "cf-connecting-ip": "192.0.2.77" });
  check(r.status === 200, "pub_ip from cf-connecting-ip");
  const viaHeader = r.value;
  r = await call(env, "POST", "/rooms/join", { room_code: viaHeader.room_code, ...EP_C });
  check(r.value.pub_ip === "192.0.2.77", "cf-connecting-ip stored");
  r = await call(env, "POST", "/rooms/host", "{", {});
  check(r.status === 400, "bad JSON");
  r = await call(env, "POST", "/rooms/host", "[1]", {});
  check(r.status === 400, "an array body");
  r = await call(env, "POST", "/rooms/host", JSON.stringify({ host_name: "x".repeat(4000) }));
  check(r.status === 413, "body too large");
  r = await call(env, "GET", "/rooms/host");
  check(r.status === 405, "GET on a POST route");
  r = await call(env, "POST", "/rooms");
  check(r.status === 405, "POST on the list");
  r = await call(env, "GET", "/nothing");
  check(r.status === 404, "unknown route");
  r = await call(env, "GET", "/rooms/");
  check(r.status === 200, "trailing slash");

  r = await call(env, "POST", "/rooms/close", { room_id: priv.room_id, host_token: pub.host_token });
  check(r.status === 403, "close with another room's token");
  r = await call(env, "POST", "/rooms/close", { room_id: priv.room_id, host_token: priv.host_token });
  check(r.status === 200, "close");
  r = await call(env, "POST", "/rooms/join", { room_code: priv.room_code, ...EP_C });
  check(r.status === 404, "closed room is gone");

  resetIsolate();
  let c = counted(env);
  await call(env, "GET", "/rooms");
  let d = since(env, c);
  check(d.queries === 1 && d.writes === 0, "the list reads, writes nothing: " + JSON.stringify(d));
  c = counted(env);
  for (let i = 0; i < 5; i++) await call(env, "GET", "/rooms");
  d = since(env, c);
  check(d.queries === 0, "lists within 3 s come from the isolate: " + JSON.stringify(d));
  const plan = env.DB.db.prepare("EXPLAIN QUERY PLAN SELECT room_id FROM rooms WHERE is_private = 0 AND expires_at > ? " +
    "ORDER BY expires_at DESC LIMIT 20").all(0).map((x) => x.detail).join(" ");
  check(/idx_rooms_public_expires/.test(plan) && !/SCAN rooms(?! USING)/.test(plan), "the list seeks the index: " + plan);

  r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "Quiet", ...EP_A });
  const quiet = r.value;
  c = counted(env);
  r = await beat(quiet, { ...EP_A, player_count: 1, max_players: 10 });
  d = since(env, c);
  check(r.status === 200 && d.writes === 0 && d.queries === 1, "an unchanged heartbeat writes nothing: " + JSON.stringify(d));
  skew += 24000;
  c = counted(env);
  r = await beat(quiet, { ...EP_A, player_count: 1, max_players: 10 });
  d = since(env, c);
  check(d.writes === 0, "still 21 s left: no write");
  skew += 2000;
  c = counted(env);
  r = await beat(quiet, { ...EP_A, player_count: 1, max_players: 10 });
  d = since(env, c);
  check(d.writes === 1 && d.queries === 2, "19 s left: the TTL is renewed with one write: " + JSON.stringify(d));
  c = counted(env);
  r = await beat(quiet, { ...EP_A, player_count: 1, max_players: 6 });
  d = since(env, c);
  check(d.writes === 1, "a Slots change writes at once");
  r = await call(env, "GET", "/rooms");
  check(r.value.rooms.some((x) => x.host_name === "Quiet" && x.max_players === 6), "and the list shows it at once");
  await call(env, "POST", "/rooms/close", quiet);

  skew += 60000;
  r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "Idle", ...EP_A });
  const idle = r.value;
  c = counted(env);
  const SIM_MS = 600000, BEAT_MS = 8000, LIST_MS = 10000;
  const start = skew;
  let nextBeat = start + BEAT_MS, nextList = start + LIST_MS;
  for (;;) {
    const step = Math.min(nextBeat, nextList);
    if (step - start > SIM_MS) break;
    skew = step;
    if (step === nextBeat) { await beat(idle, { ...EP_A, player_count: 1, max_players: 10 }); nextBeat += BEAT_MS; }
    if (step === nextList) { await call(env, "GET", "/rooms"); nextList += LIST_MS; }
  }
  d = since(env, c);
  const before = { queries: (SIM_MS / 3000) * 2 + SIM_MS / 5000, writes: SIM_MS / 3000 };
  console.log(`10 min, one waiting host and one Lobbies page: ${d.queries} queries, ${d.reads} rows read, ` +
    `${d.writes} rows written (the last design: ${before.queries} queries, ${before.writes} rows written)`);
  check(d.writes * 5 <= before.writes, "writes drop by 80 % or more: " + d.writes);
  check(d.queries * 10 <= before.queries * 4, "queries drop by 60 % or more: " + d.queries);
  r = await call(env, "GET", "/rooms");
  check(r.value.rooms.some((x) => x.host_name === "Idle"), "the idle room stayed listed for 10 min");

  skew += 46000;
  resetIsolate();
  r = await call(env, "GET", "/rooms");
  check(r.status === 200 && !r.value.rooms.some((x) => x.host_name === "Idle"), "a room with no heartbeat for 45 s is not listed");
  r = await call(env, "POST", "/rooms/join", { room_id: idle.room_id, ...EP_C });
  check(r.status === 404, "nor joinable");
  r = await beat(idle, { player_count: 1, max_players: 10 });
  r = await call(env, "GET", "/rooms");
  check(r.value.rooms.some((x) => x.host_name === "Idle"), "a late heartbeat brings it back");
  skew += 120000;
  resetIsolate();
  r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "Fresh", ...EP_A });
  const left = env.DB.db.prepare("SELECT COUNT(*) AS n FROM rooms").get().n;
  check(r.status === 200 && left === 1, "hosting purges rooms a minute past their TTL: " + left + " left");
  c = counted(env);
  await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "Again", ...EP_A });
  d = since(env, c);
  check(d.queries === 1, "and purges at most once a minute per isolate: " + JSON.stringify(d));

  r = await call(env, "POST", "/rooms/host", { is_private: 0, host_name: "Killed", ...EP_A });
  skew += 46000;
  resetIsolate();
  r = await call(env, "GET", "/rooms");
  check(!r.value.rooms.some((x) => x.host_name === "Killed"), "a killed host's room leaves the list after 45 s");
  skew += 60000;
  c = counted(env);
  await worker.scheduled({}, env);
  d = since(env, c);
  const killed = env.DB.db.prepare("SELECT COUNT(*) AS n FROM rooms WHERE host_name = 'Killed'").get().n;
  check(killed === 0 && d.queries === 1, "the cron run deletes it with no one hosting: " + JSON.stringify(d));
  skew = 0;

  console.log(`${checks} checks, ${fails} failed`);
  process.exit(fails ? 1 : 0);
}

function serve(args) {
  const opt = { port: DEFAULT_PORT, db: ":memory:", delay: 0 };
  for (let i = 0; i < args.length; i += 2) opt[args[i].replace(/^--/, "")] = args[i + 1];
  const env = { DB: new D1(opt.db), ROOM_TTL_MS: "45000" };
  http.createServer((req, res) => {
    const chunks = [];
    req.on("data", (c) => chunks.push(c));
    req.on("end", async () => {
      const body = chunks.length ? Buffer.concat(chunks) : undefined;
      const headers = { ...req.headers, "cf-connecting-ip": req.socket.remoteAddress.replace(/^::ffff:/, "") };
      const resp = await worker.fetch(new Request("http://" + req.headers.host + req.url,
        { method: req.method, headers, body: req.method === "GET" ? undefined : body }), env);
      const text = await resp.text();
      if (req.url === "/rooms/host") await new Promise((done) => setTimeout(done, Number(opt.delay)));
      console.log(`${req.method} ${req.url} ${resp.status} ${text.length} bytes`);
      res.writeHead(resp.status, { "content-type": "application/json" });
      res.end(text);
    });
  }).listen(Number(opt.port), LOCAL_HOST, () => console.log(`rooms on http://${LOCAL_HOST}:${opt.port}`));
}

const [mode, ...rest] = process.argv.slice(2);
if (mode === "test") await selfTest();
else if (mode === "serve") serve(rest);
else console.log("node test/local.mjs test | serve [--port n] [--db file] [--delay ms]");
