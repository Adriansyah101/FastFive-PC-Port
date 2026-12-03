CREATE TABLE IF NOT EXISTS rooms (
  room_id TEXT PRIMARY KEY,
  room_code TEXT NOT NULL UNIQUE,
  host_token TEXT NOT NULL,
  host_name TEXT NOT NULL,
  is_private INTEGER NOT NULL DEFAULT 0 CHECK (is_private IN (0, 1)),
  host_pub_ip TEXT NOT NULL,
  host_pub_port INTEGER NOT NULL,
  host_lan_ip TEXT NOT NULL,
  host_lan_port INTEGER NOT NULL,
  guests TEXT NOT NULL DEFAULT '[]',
  player_count INTEGER NOT NULL DEFAULT 1,
  max_players INTEGER NOT NULL DEFAULT 10 CHECK (max_players BETWEEN 2 AND 10),
  expires_at INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_rooms_public_expires ON rooms (is_private, expires_at);
