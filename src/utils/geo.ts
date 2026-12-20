import { RouteWaypoint, Tower } from '../types/telemetry';

const EARTH_RADIUS_M = 6371000;

/**
 * Haversine great-circle distance in meters between two WGS84 coordinates.
 * Mirrors the real-time geofence check in cellular_discovery_d (C backend).
 */
export function haversineDistanceM(
  lat1: number,
  lon1: number,
  lat2: number,
  lon2: number
): number {
  const toRad = (deg: number) => (deg * Math.PI) / 180;
  const dLat = toRad(lat2 - lat1);
  const dLon = toRad(lon2 - lon1);
  const a =
    Math.sin(dLat / 2) * Math.sin(dLat / 2) +
    Math.cos(toRad(lat1)) *
      Math.cos(toRad(lat2)) *
      Math.sin(dLon / 2) *
      Math.sin(dLon / 2);
  const c = 2 * Math.atan2(Math.sqrt(a), Math.sqrt(1 - a));
  return EARTH_RADIUS_M * c;
}

/**
 * Nearest-neighbor routing sequence starting from the drone's live GPS position.
 * Mirrors GET /api/missions/:id/route in cellular_discovery_d.
 */
export function computeNearestNeighborRoute(
  towers: Tower[],
  startLat: number,
  startLon: number
): RouteWaypoint[] {
  const remaining = [...towers];
  const ordered: RouteWaypoint[] = [];
  let curLat = startLat;
  let curLon = startLon;
  let cumulative = 0;

  while (remaining.length > 0) {
    let bestIdx = 0;
    let bestDist = Infinity;
    for (let i = 0; i < remaining.length; i++) {
      const d = haversineDistanceM(curLat, curLon, remaining[i].lat, remaining[i].lon);
      if (d < bestDist) {
        bestDist = d;
        bestIdx = i;
      }
    }
    const next = remaining.splice(bestIdx, 1)[0];
    cumulative += bestDist;
    ordered.push({
      ...next,
      computed_order: ordered.length + 1,
      distance_from_prev_m: bestDist,
      cumulative_distance_m: cumulative,
    });
    curLat = next.lat;
    curLon = next.lon;
  }

  return ordered;
}

export function formatCoord(val: number, decimals = 5): string {
  return val.toFixed(decimals);
}

export function formatUtcTime(iso: string): string {
  const d = new Date(iso);
  if (Number.isNaN(d.getTime())) return iso;
  return d.toISOString().replace('T', ' ').slice(0, 19) + 'Z';
}

export function formatShortTime(iso: string): string {
  const d = new Date(iso);
  if (Number.isNaN(d.getTime())) return iso;
  return d.toISOString().slice(11, 19) + ' UTC';
}

export function formatUptime(sec: number): string {
  const h = Math.floor(sec / 3600);
  const m = Math.floor((sec % 3600) / 60);
  const s = Math.floor(sec % 60);
  if (h > 0) return `${h}h ${m}m ${s}s`;
  return `${m}m ${s}s`;
}

export function getOperatorColor(mno: string, mccMnc?: string): string {
  const key = `${mno} ${mccMnc ?? ''}`.toLowerCase();
  if (key.includes('telkomsel') || key.includes('510-10')) return '#EF4444';
  if (key.includes('indosat') || key.includes('ioh') || key.includes('510-01')) return '#F59E0B';
  if (key.includes('xl') || key.includes('510-11')) return '#0EA5E9';
  if (key.includes('smartfren') || key.includes('510-09')) return '#E11D48';
  if (key.includes('tri') || key.includes('hutchison 3') || key.includes('510-89')) return '#EC4899';
  if (key.includes('axis') || key.includes('510-08')) return '#7C3AED';
  return '#64748B';
}

export function getOperatorLogo(mno: string, mccMnc?: string): string | null {
  const key = `${mno} ${mccMnc ?? ''}`.toLowerCase();
  if (key.includes('telkomsel') || key.includes('510-10')) {
    return '/assets/aistudio/logo_telkomsel_86fc195f.png';
  }
  if (key.includes('indosat') || key.includes('ioh') || key.includes('510-01')) {
    return '/assets/aistudio/logo_indosat_21e8f26a.png';
  }
  if (key.includes('xl') || key.includes('510-11')) {
    return '/assets/aistudio/logo_xl_ab26eb22.png';
  }
  if (key.includes('smartfren') || key.includes('510-09')) {
    return '/assets/aistudio/logo_smartfrend_4964fdc1.png';
  }
  if (key.includes('tri') || key.includes('510-89')) {
    return '/assets/aistudio/logo_tri_e41bf844.png';
  }
  if (key.includes('axis') || key.includes('510-08')) {
    return '/assets/aistudio/logo_axis_b5af49b8.png';
  }
  return null;
}

export function getOperatorShortName(mno: string): string {
  const lower = mno.toLowerCase();
  if (lower.includes('telkomsel')) return 'Telkomsel';
  if (lower.includes('indosat')) return 'Indosat Ooredoo';
  if (lower.includes('xl')) return 'XL Axiata';
  if (lower.includes('smartfren')) return 'Smartfren';
  if (lower.includes('tri')) return 'Tri';
  if (lower.includes('axis')) return 'AXIS';
  return mno;
}

export function formatRatLabel(rat: 'LTE' | 'NR' | string): string {
  if (rat === 'NR' || rat === '5G NR') return '5G NR';
  return '4G LTE';
}
