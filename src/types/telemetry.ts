/**
 * TypeScript schema mirroring the Pure C Backend Daemon (cellular_discovery_d)
 * SQLite3 database tables and REST/SSE API contract on Raspberry Pi Zero.
 */

export type MissionStatus =
  | 'IDLE'
  | 'PLANNING'
  | 'READY'
  | 'STARTING'
  | 'RUNNING'
  | 'PAUSED'
  | 'STOPPED'
  | 'COMPLETED'
  | 'ERROR';

export type TowerStatus = 'PENDING' | 'SCANNING' | 'COMPLETED' | 'SKIPPED';

export type RATType = 'LTE' | 'NR';

export type LogLevel = 'INFO' | 'WARN' | 'ERROR';

export type AppPage =
  | 'home'
  | 'history'
  | 'missions'
  | 'mission-detail'
  | 'registry'
  | 'device';

/** SQLite table: missions */
export interface Mission {
  id: number;
  name: string;
  description: string;
  radius_m: number;
  status: MissionStatus;
  created_at: string;
  updated_at: string;
  drone_name?: string;
}

/** SQLite table: towers */
export interface Tower {
  id: number;
  mission_id: number;
  tower_id: string;
  tower_name: string;
  lat: number;
  lon: number;
  height_m: number;
  ring_notes: string;
  sequence_order: number;
  status: TowerStatus;
}

/** SQLite table: scans */
export interface ScanRecord {
  id: number;
  mission_id: number;
  tower_id: string;
  timestamp_utc: string;
  mno: string;
  mcc: string;
  mnc: string;
  rat: RATType;
  band: string;
  freq_mhz: number;
  earfcn: number;
  pci: number;
  cell_id: string;
  rsrp: number; // dBm
  rsrq: number; // dB
  rssi: number; // dBm
  snr: number;  // dB
  lat: number;
  lon: number;
  altitude_m: number;
  distance_to_tower_m: number;
}

/** SQLite table: mission_logs */
export interface MissionLog {
  id: number;
  mission_id: number;
  level: LogLevel;
  stage: string;
  message: string;
  created_at: string;
}

/** SQLite table: bands_master */
export interface BandMaster {
  id: number;
  rat: RATType;
  band_name: string;
  dl_freq_mhz: number;
  earfcn_start: number;
  earfcn_end: number;
  bandwidth_mhz: number;
  mcc: string;
  mnc: string;
  operator_name: string;
  enabled: boolean;
}

/** Master Indonesian Telco Operator registry */
export interface OperatorMaster {
  id: number;
  name: string;
  short_name: string;
  mcc: string;
  mnc: string;
  color: string;
  logo_url?: string;
  bands: string[];
  sites_count: number;
  active: boolean;
}

/** GPS Telemetry from u-blox NEO-M8N over UART0 */
export interface GpsTelemetry {
  serial_port: string;
  baud_rate: number;
  fix_type: 'NO FIX' | '2D FIX' | '3D FIX';
  satellites: number;
  hdop: number;
  lat: number;
  lon: number;
  altitude_msl: number;
  speed_mps: number;
  heading_deg: number;
  utc_timestamp: string;
  nmea_gga: string;
  nmea_rmc: string;
}

/** RTL-SDR V3 Dongle + srsRAN 4G Decoder State */
export interface SdrTelemetry {
  connected: boolean;
  device_name: string;
  tuner: string;
  gain_mode: 'AUTO' | 'MANUAL';
  gain_db: number;
  sample_rate_msps: number;
  current_band: string;
  current_freq_mhz: number;
  decoder_state: 'IDLE' | 'SEARCHING' | 'DECODING';
  last_decoded_cell: string;
  usb_bus: string;
  ppm_correction: number;
}

/** Raspberry Pi Zero System Health */
export interface PiHealthTelemetry {
  hostname: string;
  daemon_name: string;
  cpu_load_pct: number;
  ram_used_mb: number;
  ram_total_mb: number;
  disk_used_gb: number;
  disk_total_gb: number;
  sqlite_db_mb: number;
  soc_temp_c: number;
  uptime_sec: number;
  kernel: string;
}

/** Response shape for GET /api/status */
export interface SystemStatus {
  gps: GpsTelemetry;
  sdr: SdrTelemetry;
  pi: PiHealthTelemetry;
  geofence: {
    active_mission_id: number | null;
    nearest_tower_id: string | null;
    distance_m: number;
    radius_m: number;
    state: 'INSIDE' | 'OUTSIDE';
    recording: boolean;
  };
  stream_connected: boolean;
  timestamp_utc: string;
}

/** Route waypoint returned by GET /api/missions/:id/route */
export interface RouteWaypoint extends Tower {
  distance_from_prev_m: number;
  cumulative_distance_m: number;
  computed_order: number;
}

/** Query filters for GET /api/scans */
export interface ScanFilterParams {
  mission_id?: number | 'all';
  tower_id?: string | 'all';
  rat?: RATType | 'ALL';
  search?: string;
  date_range?: 'all' | '24h' | '7d' | '30d';
}
