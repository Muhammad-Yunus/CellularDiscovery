/**
 * Live REST + SSE API client connected directly to the Pure C Backend Daemon
 * (`cellular_discovery_d`) running on Raspberry Pi Zero.
 *
 * Zero mock data, zero localStorage, zero IndexedDB — all state is sourced
 * exclusively from SQLite3 and live hardware telemetry via `/api/*` and `/api/stream`.
 */
import {
  BandMaster,
  Mission,
  MissionLog,
  OperatorMaster,
  RouteWaypoint,
  ScanFilterParams,
  ScanRecord,
  SystemStatus,
  Tower,
} from '../types/telemetry';

const API_BASE = (import.meta.env.VITE_API_BASE as string | undefined)?.replace(/\/$/, '') || '';

async function fetchJson<T>(path: string, init?: RequestInit): Promise<T> {
  const res = await fetch(`${API_BASE}${path}`, {
    headers: { 'Content-Type': 'application/json' },
    ...init,
  });
  if (!res.ok) {
    let detail = `HTTP ${res.status} on ${path}`;
    try {
      const errBody = (await res.json()) as { error?: string };
      if (errBody?.error) detail = errBody.error;
    } catch {
      // ignore non-JSON error body
    }
    throw new Error(detail);
  }
  return res.json() as Promise<T>;
}

export const api = {
  /** GET /api/status */
  getStatus(): Promise<SystemStatus> {
    return fetchJson<SystemStatus>('/api/status');
  },

  /** GET /api/missions */
  getMissions(): Promise<Mission[]> {
    return fetchJson<Mission[]>('/api/missions');
  },

  /** POST /api/missions */
  createMission(payload: {
    name: string;
    description: string;
    radius_m: number;
  }): Promise<Mission> {
    return fetchJson<Mission>('/api/missions', {
      method: 'POST',
      body: JSON.stringify(payload),
    });
  },

  /** PUT /api/missions/:id */
  updateMission(
    id: number,
    patch: Partial<Pick<Mission, 'name' | 'description' | 'radius_m' | 'status'>>
  ): Promise<Mission> {
    return fetchJson<Mission>(`/api/missions/${id}`, {
      method: 'PUT',
      body: JSON.stringify(patch),
    });
  },

  /** POST /api/missions/:id/control */
  controlMission(
    id: number,
    action: 'start' | 'pause' | 'stop'
  ): Promise<{ mission: Mission; log: MissionLog }> {
    return fetchJson(`/api/missions/${id}/control`, {
      method: 'POST',
      body: JSON.stringify({ action }),
    });
  },

  /** GET /api/towers or /api/missions/:id/towers */
  getMissionTowers(missionId?: number): Promise<Tower[]> {
    return fetchJson<Tower[]>(
      missionId ? `/api/missions/${missionId}/towers` : '/api/towers'
    );
  },

  /** POST /api/missions/:id/towers */
  addTower(
    missionId: number,
    payload: Omit<Tower, 'id' | 'mission_id' | 'sequence_order' | 'status'>
  ): Promise<Tower> {
    return fetchJson<Tower>(`/api/missions/${missionId}/towers`, {
      method: 'POST',
      body: JSON.stringify(payload),
    });
  },

  /** GET /api/missions/:id/route */
  getMissionRoute(missionId: number): Promise<RouteWaypoint[]> {
    return fetchJson<RouteWaypoint[]>(`/api/missions/${missionId}/route`);
  },

  /** GET /api/missions/:id/logs */
  getMissionLogs(missionId: number): Promise<MissionLog[]> {
    return fetchJson<MissionLog[]>(`/api/missions/${missionId}/logs`);
  },

  /** GET /api/scans */
  getScans(params: ScanFilterParams = {}): Promise<ScanRecord[]> {
    const qs = new URLSearchParams();
    if (params.mission_id && params.mission_id !== 'all') qs.set('mission_id', String(params.mission_id));
    if (params.tower_id && params.tower_id !== 'all') qs.set('tower_id', params.tower_id);
    if (params.rat && params.rat !== 'ALL') qs.set('rat', params.rat);
    if (params.search?.trim()) qs.set('search', params.search.trim());
    if (params.date_range && params.date_range !== 'all') qs.set('date_range', params.date_range);
    const query = qs.toString();
    return fetchJson<ScanRecord[]>(query ? `/api/scans?${query}` : '/api/scans');
  },

  /** GET /api/bands */
  getBands(): Promise<BandMaster[]> {
    return fetchJson<BandMaster[]>('/api/bands');
  },

  /** PUT /api/bands/:id */
  toggleBand(id: number, enabled: boolean): Promise<BandMaster> {
    return fetchJson<BandMaster>(`/api/bands/${id}`, {
      method: 'PUT',
      body: JSON.stringify({ enabled }),
    });
  },

  /** POST /api/bands */
  addBand(payload: Omit<BandMaster, 'id'>): Promise<BandMaster> {
    return fetchJson<BandMaster>('/api/bands', {
      method: 'POST',
      body: JSON.stringify(payload),
    });
  },

  /** GET /api/operators */
  getOperators(): Promise<OperatorMaster[]> {
    return fetchJson<OperatorMaster[]>('/api/operators');
  },

  /** POST /api/operators */
  addOperator(payload: Omit<OperatorMaster, 'id'>): Promise<OperatorMaster> {
    return fetchJson<OperatorMaster>('/api/operators', {
      method: 'POST',
      body: JSON.stringify(payload),
    });
  },

  /** POST /api/registry/seed — idempotently inserts Indonesian MCC 510 operators & 3GPP/Kominfo bands */
  seedRegistryDefaults(): Promise<{
    seeded: boolean;
    inserted: number;
    operators_count: number;
    bands_count: number;
  }> {
    return fetchJson('/api/registry/seed', {
      method: 'POST',
    });
  },

  /** GET /api/stream (SSE live hardware telemetry pushed every 1s by cellular_discovery_d) */
  subscribeTelemetry(
    onData: (status: SystemStatus) => void,
    onError?: () => void
  ): () => void {
    const es = new EventSource(`${API_BASE}/api/stream`);
    es.onmessage = (ev) => {
      try {
        onData(JSON.parse(ev.data) as SystemStatus);
      } catch {
        // ignore malformed frame
      }
    };
    es.onerror = () => {
      onError?.();
    };
    return () => es.close();
  },
};
