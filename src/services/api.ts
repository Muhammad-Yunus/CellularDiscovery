/**
 * Unified API abstraction layer mapping 1:1 to the lightweight Pure C Backend Daemon
 * (`cellular_discovery_d`) running on Raspberry Pi Zero.
 *
 * Flip `USE_MOCK_API` to `false` when building static assets into `/www` on the Pi Zero
 * so the app communicates directly with `/api/*` and `/api/stream` (SSE).
 */
import {
  INITIAL_BANDS,
  INITIAL_LOGS,
  INITIAL_MISSIONS,
  INITIAL_OPERATORS,
  INITIAL_SCANS,
  INITIAL_STATUS,
  INITIAL_TOWERS,
} from '../data/mockData';
import {
  BandMaster,
  Mission,
  MissionLog,
  MissionStatus,
  OperatorMaster,
  RouteWaypoint,
  ScanFilterParams,
  ScanRecord,
  SystemStatus,
  Tower,
} from '../types/telemetry';
import { computeNearestNeighborRoute, haversineDistanceM } from '../utils/geo';

export const USE_MOCK_API = true;
const API_BASE = '';

/** In-memory state used when USE_MOCK_API = true */
class MockStore {
  missions: Mission[] = structuredClone(INITIAL_MISSIONS);
  towers: Tower[] = structuredClone(INITIAL_TOWERS);
  scans: ScanRecord[] = structuredClone(INITIAL_SCANS);
  logs: MissionLog[] = structuredClone(INITIAL_LOGS);
  bands: BandMaster[] = structuredClone(INITIAL_BANDS);
  operators: OperatorMaster[] = structuredClone(INITIAL_OPERATORS);
  status: SystemStatus = structuredClone(INITIAL_STATUS);
  private orbitPhase = 0;

  tickTelemetry(): SystemStatus {
    const activeMission = this.missions.find((m) => m.status === 'RUNNING');
    const now = new Date().toISOString();

    if (activeMission) {
      const mTowers = this.towers.filter((t) => t.mission_id === activeMission.id);
      const primary = mTowers[0];
      if (primary) {
        this.orbitPhase += 0.14;
        const radiusDeg = 0.00018;
        const lat = primary.lat + Math.sin(this.orbitPhase) * radiusDeg;
        const lon = primary.lon + Math.cos(this.orbitPhase) * radiusDeg * 1.05;
        const alt = 38 + Math.sin(this.orbitPhase * 0.7) * 5.5;
        const dist = haversineDistanceM(lat, lon, primary.lat, primary.lon);

        this.status.gps.lat = lat;
        this.status.gps.lon = lon;
        this.status.gps.altitude_msl = Number(alt.toFixed(1));
        this.status.gps.heading_deg = Math.round(((this.orbitPhase * 180) / Math.PI + 90) % 360);
        this.status.gps.speed_mps = 3.2 + Number((Math.cos(this.orbitPhase) * 0.5).toFixed(1));
        this.status.gps.utc_timestamp = now;

        const degLat = Math.abs(lat);
        const degLon = Math.abs(lon);
        const latMin = ((degLat - Math.floor(degLat)) * 60).toFixed(4).padStart(7, '0');
        const lonMin = ((degLon - Math.floor(degLon)) * 60).toFixed(4).padStart(7, '0');
        const hhmmss = now.slice(11, 19).replace(/:/g, '');
        this.status.gps.nmea_gga = `$GNGGA,${hhmmss}.00,0${Math.floor(degLat)}${latMin},S,${Math.floor(degLon)}${lonMin},E,1,${this.status.gps.satellites},0.82,${alt.toFixed(1)},M,19.4,M,,*5E`;
        this.status.gps.nmea_rmc = `$GNRMC,${hhmmss}.00,A,0${Math.floor(degLat)}${latMin},S,${Math.floor(degLon)}${lonMin},E,6.40,${this.status.gps.heading_deg}.0,191226,,,A*6B`;

        const enabledBands = this.bands.filter((b) => b.enabled && b.rat === 'LTE');
        const band = enabledBands[Math.floor(this.orbitPhase / 0.3) % Math.max(1, enabledBands.length)];
        if (band) {
          this.status.sdr.current_band = band.band_name;
          this.status.sdr.current_freq_mhz = band.dl_freq_mhz;
        }
        const inside = dist <= activeMission.radius_m;
        this.status.sdr.decoder_state = inside ? 'DECODING' : 'SEARCHING';
        this.status.geofence = {
          active_mission_id: activeMission.id,
          nearest_tower_id: primary.tower_id,
          distance_m: Number(dist.toFixed(1)),
          radius_m: activeMission.radius_m,
          state: inside ? 'INSIDE' : 'OUTSIDE',
          recording: inside,
        };
      }
    } else {
      this.status.sdr.decoder_state = 'IDLE';
      this.status.gps.speed_mps = 0;
      this.status.gps.utc_timestamp = now;
      this.status.geofence.recording = false;
    }

    // Gentle realistic Pi Zero health fluctuations
    this.status.pi.cpu_load_pct = Math.max(
      18,
      Math.min(82, Math.round(this.status.pi.cpu_load_pct + (Math.random() - 0.5) * 4))
    );
    this.status.pi.soc_temp_c = Number(
      Math.max(41, Math.min(62, this.status.pi.soc_temp_c + (Math.random() - 0.5) * 0.4)).toFixed(1)
    );
    this.status.pi.uptime_sec += 1;
    this.status.timestamp_utc = now;

    return structuredClone(this.status);
  }
}

const mockStore = new MockStore();

async function fetchJson<T>(path: string, init?: RequestInit): Promise<T> {
  const res = await fetch(`${API_BASE}${path}`, {
    headers: { 'Content-Type': 'application/json' },
    ...init,
  });
  if (!res.ok) {
    throw new Error(`HTTP ${res.status} on ${path}`);
  }
  return res.json() as Promise<T>;
}

export const api = {
  /** GET /api/status */
  async getStatus(): Promise<SystemStatus> {
    if (!USE_MOCK_API) return fetchJson<SystemStatus>('/api/status');
    return structuredClone(mockStore.status);
  },

  /** GET /api/missions */
  async getMissions(): Promise<Mission[]> {
    if (!USE_MOCK_API) return fetchJson<Mission[]>('/api/missions');
    return structuredClone(mockStore.missions);
  },

  /** POST /api/missions */
  async createMission(payload: {
    name: string;
    description: string;
    radius_m: number;
  }): Promise<Mission> {
    if (!USE_MOCK_API) {
      return fetchJson<Mission>('/api/missions', {
        method: 'POST',
        body: JSON.stringify(payload),
      });
    }
    const nextId = Math.max(0, ...mockStore.missions.map((m) => m.id)) + 1;
    const now = new Date().toISOString();
    const mission: Mission = {
      id: nextId,
      name: payload.name.trim(),
      description: payload.description.trim() || 'Passive 4G LTE / 5G NR aerial survey mission.',
      radius_m: Math.max(5, Math.min(500, payload.radius_m || 20)),
      status: 'PLANNING',
      created_at: now,
      updated_at: now,
      drone_name: 'Passive RF',
    };
    mockStore.missions = [mission, ...mockStore.missions];
    mockStore.logs.unshift({
      id: Date.now(),
      mission_id: mission.id,
      level: 'INFO',
      stage: 'MISSION',
      message: `Created mission #${mission.id} (${mission.name}) with ${mission.radius_m}m geofence radius`,
      created_at: now,
    });
    return structuredClone(mission);
  },

  /** PUT /api/missions/:id */
  async updateMission(
    id: number,
    patch: Partial<Pick<Mission, 'name' | 'description' | 'radius_m' | 'status'>>
  ): Promise<Mission> {
    if (!USE_MOCK_API) {
      return fetchJson<Mission>(`/api/missions/${id}`, {
        method: 'PUT',
        body: JSON.stringify(patch),
      });
    }
    const idx = mockStore.missions.findIndex((m) => m.id === id);
    if (idx === -1) throw new Error('Mission not found');
    mockStore.missions[idx] = {
      ...mockStore.missions[idx],
      ...patch,
      updated_at: new Date().toISOString(),
    };
    return structuredClone(mockStore.missions[idx]);
  },

  /** POST /api/missions/:id/control */
  async controlMission(
    id: number,
    action: 'start' | 'pause' | 'stop'
  ): Promise<{ mission: Mission; log: MissionLog }> {
    if (!USE_MOCK_API) {
      return fetchJson(`/api/missions/${id}/control`, {
        method: 'POST',
        body: JSON.stringify({ action }),
      });
    }
    const statusMap: Record<'start' | 'pause' | 'stop', MissionStatus> = {
      start: 'RUNNING',
      pause: 'PAUSED',
      stop: 'STOPPED',
    };
    const msgMap: Record<'start' | 'pause' | 'stop', string> = {
      start: 'Mission state -> RUNNING. Haversine geofence loop and RTL-SDR V3 capture armed.',
      pause: 'Mission state -> PAUSED. Holding current waypoint, RF decoder paused.',
      stop: 'Mission state -> STOPPED. Flushed SQLite WAL journal and idled R820T2 tuner.',
    };
    const now = new Date().toISOString();
    const idx = mockStore.missions.findIndex((m) => m.id === id);
    if (idx === -1) throw new Error('Mission not found');

    if (action === 'start') {
      // Ensure only one mission runs concurrently on single RTL-SDR hardware
      mockStore.missions = mockStore.missions.map((m) =>
        m.id !== id && m.status === 'RUNNING' ? { ...m, status: 'PAUSED', updated_at: now } : m
      );
      const tIdx = mockStore.towers.findIndex((t) => t.mission_id === id && t.status === 'PENDING');
      if (tIdx !== -1) mockStore.towers[tIdx].status = 'SCANNING';
    }

    mockStore.missions[idx] = {
      ...mockStore.missions[idx],
      status: statusMap[action],
      updated_at: now,
    };

    const log: MissionLog = {
      id: Date.now() + Math.floor(Math.random() * 1000),
      mission_id: id,
      level: action === 'stop' ? 'WARN' : 'INFO',
      stage: 'CONTROL',
      message: msgMap[action],
      created_at: now,
    };
    mockStore.logs.unshift(log);
    return { mission: structuredClone(mockStore.missions[idx]), log };
  },

  /** GET /api/missions/:id/towers */
  async getMissionTowers(missionId?: number): Promise<Tower[]> {
    if (!USE_MOCK_API) {
      return fetchJson<Tower[]>(
        missionId ? `/api/missions/${missionId}/towers` : '/api/towers'
      );
    }
    const list = missionId
      ? mockStore.towers.filter((t) => t.mission_id === missionId)
      : mockStore.towers;
    return structuredClone(list);
  },

  /** POST /api/missions/:id/towers */
  async addTower(
    missionId: number,
    payload: Omit<Tower, 'id' | 'mission_id' | 'sequence_order' | 'status'>
  ): Promise<Tower> {
    if (!USE_MOCK_API) {
      return fetchJson<Tower>(`/api/missions/${missionId}/towers`, {
        method: 'POST',
        body: JSON.stringify(payload),
      });
    }
    const existing = mockStore.towers.filter((t) => t.mission_id === missionId);
    const tower: Tower = {
      id: Math.max(0, ...mockStore.towers.map((t) => t.id)) + 1,
      mission_id: missionId,
      tower_id: payload.tower_id.trim().toUpperCase(),
      tower_name: payload.tower_name.trim(),
      lat: Number(payload.lat),
      lon: Number(payload.lon),
      height_m: Number(payload.height_m) || 35,
      ring_notes: payload.ring_notes.trim() || '30m ring sweep',
      sequence_order: existing.length + 1,
      status: 'PENDING',
    };
    mockStore.towers.push(tower);
    mockStore.logs.unshift({
      id: Date.now(),
      mission_id: missionId,
      level: 'INFO',
      stage: 'TOWER',
      message: `Added tower ${tower.tower_id} (${tower.lat.toFixed(5)}, ${tower.lon.toFixed(5)}) — route recalculated`,
      created_at: new Date().toISOString(),
    });
    return structuredClone(tower);
  },

  /** GET /api/missions/:id/route */
  async getMissionRoute(missionId: number): Promise<RouteWaypoint[]> {
    if (!USE_MOCK_API) {
      return fetchJson<RouteWaypoint[]>(`/api/missions/${missionId}/route`);
    }
    const mTowers = mockStore.towers.filter((t) => t.mission_id === missionId);
    return computeNearestNeighborRoute(
      mTowers,
      mockStore.status.gps.lat,
      mockStore.status.gps.lon
    );
  },

  /** GET /api/missions/:id/logs */
  async getMissionLogs(missionId: number): Promise<MissionLog[]> {
    if (!USE_MOCK_API) {
      return fetchJson<MissionLog[]>(`/api/missions/${missionId}/logs`);
    }
    return structuredClone(
      mockStore.logs
        .filter((l) => l.mission_id === missionId)
        .sort((a, b) => new Date(b.created_at).getTime() - new Date(a.created_at).getTime())
    );
  },

  /** GET /api/scans */
  async getScans(params: ScanFilterParams = {}): Promise<ScanRecord[]> {
    if (!USE_MOCK_API) {
      const qs = new URLSearchParams();
      if (params.mission_id && params.mission_id !== 'all') qs.set('mission_id', String(params.mission_id));
      if (params.tower_id && params.tower_id !== 'all') qs.set('tower_id', params.tower_id);
      if (params.rat && params.rat !== 'ALL') qs.set('rat', params.rat);
      if (params.search) qs.set('search', params.search);
      return fetchJson<ScanRecord[]>(`/api/scans?${qs.toString()}`);
    }
    let rows = [...mockStore.scans];
    if (params.mission_id && params.mission_id !== 'all') {
      rows = rows.filter((r) => r.mission_id === params.mission_id);
    }
    if (params.tower_id && params.tower_id !== 'all') {
      rows = rows.filter((r) => r.tower_id === params.tower_id);
    }
    if (params.rat && params.rat !== 'ALL') {
      rows = rows.filter((r) => r.rat === params.rat);
    }
    if (params.search && params.search.trim()) {
      const q = params.search.trim().toLowerCase();
      rows = rows.filter((r) =>
        [
          r.mno,
          r.mcc,
          r.mnc,
          `${r.mcc}-${r.mnc}`,
          r.tower_id,
          r.band,
          r.cell_id,
          r.rat,
        ]
          .join(' ')
          .toLowerCase()
          .includes(q)
      );
    }
    if (params.date_range && params.date_range !== 'all') {
      const refNow = new Date('2026-12-19T12:00:00Z').getTime();
      const windowMs =
        params.date_range === '24h'
          ? 24 * 3600 * 1000
          : params.date_range === '7d'
          ? 7 * 24 * 3600 * 1000
          : 30 * 24 * 3600 * 1000;
      rows = rows.filter((r) => refNow - new Date(r.timestamp_utc).getTime() <= windowMs);
    }
    return structuredClone(
      rows.sort((a, b) => new Date(b.timestamp_utc).getTime() - new Date(a.timestamp_utc).getTime())
    );
  },

  /** GET /api/bands */
  async getBands(): Promise<BandMaster[]> {
    if (!USE_MOCK_API) return fetchJson<BandMaster[]>('/api/bands');
    return structuredClone(mockStore.bands);
  },

  /** PUT /api/bands/:id */
  async toggleBand(id: number, enabled: boolean): Promise<BandMaster> {
    if (!USE_MOCK_API) {
      return fetchJson<BandMaster>(`/api/bands/${id}`, {
        method: 'PUT',
        body: JSON.stringify({ enabled }),
      });
    }
    const idx = mockStore.bands.findIndex((b) => b.id === id);
    if (idx === -1) throw new Error('Band not found');
    mockStore.bands[idx].enabled = enabled;
    return structuredClone(mockStore.bands[idx]);
  },

  async addBand(payload: Omit<BandMaster, 'id'>): Promise<BandMaster> {
    if (!USE_MOCK_API) {
      return fetchJson<BandMaster>('/api/bands', {
        method: 'POST',
        body: JSON.stringify(payload),
      });
    }
    const band: BandMaster = {
      ...payload,
      id: Math.max(0, ...mockStore.bands.map((b) => b.id)) + 1,
    };
    mockStore.bands.push(band);
    return structuredClone(band);
  },

  /** Operators Master */
  async getOperators(): Promise<OperatorMaster[]> {
    if (!USE_MOCK_API) return fetchJson<OperatorMaster[]>('/api/operators');
    return structuredClone(mockStore.operators);
  },

  async addOperator(payload: Omit<OperatorMaster, 'id'>): Promise<OperatorMaster> {
    if (!USE_MOCK_API) {
      return fetchJson<OperatorMaster>('/api/operators', {
        method: 'POST',
        body: JSON.stringify(payload),
      });
    }
    const op: OperatorMaster = {
      ...payload,
      id: Math.max(0, ...mockStore.operators.map((o) => o.id)) + 1,
    };
    mockStore.operators.push(op);
    return structuredClone(op);
  },

  /** GET /api/stream (SSE telemetry push every 1s) */
  subscribeTelemetry(onData: (status: SystemStatus) => void): () => void {
    if (!USE_MOCK_API) {
      const es = new EventSource(`${API_BASE}/api/stream`);
      es.onmessage = (ev) => {
        try {
          onData(JSON.parse(ev.data) as SystemStatus);
        } catch {
          // ignore malformed frame
        }
      };
      return () => es.close();
    }
    const timer = window.setInterval(() => {
      onData(mockStore.tickTelemetry());
    }, 1000);
    return () => window.clearInterval(timer);
  },
};
