-- Cellular Discovery — SQLite3 Schema & Default Indonesian Regulatory Master Seed
-- Automatically applied by cellular_discovery_d on startup (idempotent).
-- Contains ZERO fake missions, towers, or RF scans — only MCC 510 operators & Kominfo bands.

PRAGMA journal_mode = WAL;
PRAGMA synchronous = NORMAL;
PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS missions (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  name TEXT NOT NULL,
  description TEXT NOT NULL DEFAULT '',
  radius_m REAL NOT NULL DEFAULT 30.0,
  status TEXT NOT NULL DEFAULT 'PLANNING',
  drone_name TEXT NOT NULL DEFAULT 'Passive RF',
  created_at TEXT NOT NULL,
  updated_at TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS towers (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  mission_id INTEGER NOT NULL,
  tower_id TEXT NOT NULL,
  tower_name TEXT NOT NULL,
  lat REAL NOT NULL,
  lon REAL NOT NULL,
  height_m REAL NOT NULL DEFAULT 35.0,
  ring_notes TEXT NOT NULL DEFAULT '',
  sequence_order INTEGER NOT NULL DEFAULT 1,
  status TEXT NOT NULL DEFAULT 'PENDING',
  FOREIGN KEY (mission_id) REFERENCES missions(id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS idx_towers_mission ON towers(mission_id);

CREATE TABLE IF NOT EXISTS scans (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  mission_id INTEGER NOT NULL,
  tower_id TEXT NOT NULL,
  timestamp_utc TEXT NOT NULL,
  mno TEXT NOT NULL,
  mcc TEXT NOT NULL,
  mnc TEXT NOT NULL,
  rat TEXT NOT NULL,
  band TEXT NOT NULL,
  freq_mhz REAL NOT NULL,
  earfcn INTEGER NOT NULL,
  pci INTEGER NOT NULL,
  cell_id TEXT NOT NULL,
  rsrp REAL NOT NULL,
  rsrq REAL NOT NULL,
  rssi REAL NOT NULL,
  snr REAL NOT NULL,
  lat REAL NOT NULL,
  lon REAL NOT NULL,
  altitude_m REAL NOT NULL,
  distance_to_tower_m REAL NOT NULL,
  FOREIGN KEY (mission_id) REFERENCES missions(id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS idx_scans_mission ON scans(mission_id);
CREATE INDEX IF NOT EXISTS idx_scans_tower ON scans(tower_id);
CREATE INDEX IF NOT EXISTS idx_scans_ts ON scans(timestamp_utc DESC);

CREATE TABLE IF NOT EXISTS mission_logs (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  mission_id INTEGER NOT NULL,
  level TEXT NOT NULL,
  stage TEXT NOT NULL,
  message TEXT NOT NULL,
  created_at TEXT NOT NULL,
  FOREIGN KEY (mission_id) REFERENCES missions(id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS idx_logs_mission ON mission_logs(mission_id, created_at DESC);

CREATE TABLE IF NOT EXISTS operators_master (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  name TEXT NOT NULL,
  short_name TEXT NOT NULL,
  mcc TEXT NOT NULL,
  mnc TEXT NOT NULL,
  color TEXT NOT NULL DEFAULT '#64748B',
  logo_url TEXT,
  bands_json TEXT NOT NULL DEFAULT '["B3"]',
  active INTEGER NOT NULL DEFAULT 1,
  UNIQUE(mcc, mnc)
);

CREATE TABLE IF NOT EXISTS bands_master (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  rat TEXT NOT NULL,
  band_name TEXT NOT NULL,
  dl_freq_mhz REAL NOT NULL,
  earfcn_start INTEGER NOT NULL,
  earfcn_end INTEGER NOT NULL,
  bandwidth_mhz INTEGER NOT NULL,
  mcc TEXT NOT NULL DEFAULT '510',
  mnc TEXT NOT NULL DEFAULT '10',
  operator_name TEXT NOT NULL DEFAULT '',
  enabled INTEGER NOT NULL DEFAULT 1,
  UNIQUE(rat, band_name)
);

-- Default Indonesian Telco Operators (MCC 510) with official uploaded logo paths
INSERT OR IGNORE INTO operators_master (name, short_name, mcc, mnc, color, logo_url, bands_json, active) VALUES
  ('Telkomsel', 'Telkomsel', '510', '10', '#EF4444', '/assets/aistudio/logo_telkomsel_86fc195f.png', '["B1","B3","B8","B40","n40"]', 1),
  ('Indosat Ooredoo Hutchison', 'Indosat', '510', '01', '#F59E0B', '/assets/aistudio/logo_indosat_21e8f26a.png', '["B1","B3","B8","n3"]', 1),
  ('XL Axiata', 'XL Axiata', '510', '11', '#0EA5E9', '/assets/aistudio/logo_xl_ab26eb22.png', '["B1","B3","B8","n3"]', 1),
  ('Smartfren', 'Smartfren', '510', '09', '#E11D48', '/assets/aistudio/logo_smartfrend_4964fdc1.png', '["B5","B40"]', 1),
  ('Tri (3 Indonesia)', 'Tri', '510', '89', '#EC4899', '/assets/aistudio/logo_tri_e41bf844.png', '["B1","B3"]', 1),
  ('AXIS', 'AXIS', '510', '08', '#7C3AED', '/assets/aistudio/logo_axis_b5af49b8.png', '["B1","B3"]', 1);

-- Default Indonesian Regulated 4G LTE / 5G NR Frequency Bands (3GPP / Kominfo)
INSERT OR IGNORE INTO bands_master (rat, band_name, dl_freq_mhz, earfcn_start, earfcn_end, bandwidth_mhz, mcc, mnc, operator_name, enabled) VALUES
  ('LTE', 'B1',  2140.0,     0,    599, 20, '510', '10', 'Telkomsel / IOH (Indosat & Tri) / XL & AXIS', 1),
  ('LTE', 'B3',  1842.5,  1200,   1949, 20, '510', '01', 'Telkomsel / IOH (Indosat & Tri) / XL & AXIS', 1),
  ('LTE', 'B5',   874.0,  2400,   2649, 10, '510', '09', 'Smartfren', 1),
  ('LTE', 'B8',   942.5,  3450,   3799, 10, '510', '11', 'Telkomsel / Indosat / XL Axiata', 1),
  ('LTE', 'B40', 2350.0, 38650,  39649, 20, '510', '10', 'Telkomsel / Smartfren', 1),
  ('NR',  'n40', 2350.0, 460000, 480000, 40, '510', '10', 'Telkomsel 5G', 0),
  ('NR',  'n3',  1842.5, 361000, 376000, 20, '510', '01', 'Indosat / XL 5G DSS', 0);
