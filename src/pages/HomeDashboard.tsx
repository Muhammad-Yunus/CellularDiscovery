import React, { useMemo, useState } from 'react';
import { ArrowLeft, ArrowRight } from 'lucide-react';
import { GisMap } from '../components/GisMap';
import { OperatorLogo } from '../components/OperatorLogo';
import { RfPreviewVisual } from '../components/RfPreviewVisual';
import { Mission, OperatorMaster, RATType, ScanRecord, SystemStatus, Tower } from '../types/telemetry';
import { formatCoord, formatRatLabel, formatShortTime } from '../utils/geo';

interface HomeDashboardProps {
  mission: Mission | null;
  towers: Tower[];
  scans: ScanRecord[];
  operators: OperatorMaster[];
  status: SystemStatus;
  selectedTowerId: string | null;
  onSelectTower: (tower: Tower) => void;
  onOpenMissionDetail: (missionId: number) => void;
  onOpenMissions: () => void;
  searchQuery: string;
}

export const HomeDashboard: React.FC<HomeDashboardProps> = ({
  mission,
  towers,
  scans,
  operators,
  status,
  selectedTowerId,
  onSelectTower,
  onOpenMissionDetail,
  onOpenMissions,
  searchQuery,
}) => {
  const [ratFilter, setRatFilter] = useState<'ALL' | RATType>('ALL');

  const missionTowers = useMemo(
    () => (mission ? towers.filter((t) => t.mission_id === mission.id) : []),
    [towers, mission]
  );

  const missionScans = useMemo(
    () =>
      mission
        ? scans.filter(
            (s) => s.mission_id === mission.id && (ratFilter === 'ALL' || s.rat === ratFilter)
          )
        : [],
    [scans, mission, ratFilter]
  );

  const visibleTowers = useMemo(() => {
    const q = searchQuery.trim().toLowerCase();
    if (!q) return missionTowers;
    return missionTowers.filter((t) =>
      `${t.tower_id} ${t.tower_name}`.toLowerCase().includes(q)
    );
  }, [missionTowers, searchQuery]);

  const activeTower =
    missionTowers.find((t) => t.tower_id === selectedTowerId) || missionTowers[0] || null;

  const latestScan = useMemo(() => {
    if (activeTower) {
      const forTower = missionScans.filter((s) => s.tower_id === activeTower.tower_id);
      if (forTower.length > 0) return forTower[0];
    }
    return missionScans[0] || null;
  }, [missionScans, activeTower]);

  const scannedTowerCount = useMemo(() => {
    const ids = new Set(missionScans.map((s) => s.tower_id));
    return missionTowers.filter((t) => ids.has(t.tower_id) || t.status === 'COMPLETED').length;
  }, [missionTowers, missionScans]);

  const rfCoveragePct = missionTowers.length
    ? Math.round((scannedTowerCount / missionTowers.length) * 100)
    : 0;

  const activeOpCount = useMemo(() => {
    const set = new Set(missionScans.map((s) => `${s.mcc}-${s.mnc}`));
    return set.size;
  }, [missionScans]);

  const isInside = status.geofence.state === 'INSIDE';
  const isScanning = mission?.status === 'RUNNING' && isInside;
  const hasGpsFix = status.gps.fix_type !== 'NO FIX' && (status.gps.lat !== 0 || status.gps.lon !== 0);
  const mapDroneLat = hasGpsFix ? status.gps.lat : activeTower?.lat ?? -6.2088;
  const mapDroneLon = hasGpsFix ? status.gps.lon : activeTower?.lon ?? 106.8456;

  return (
    <div className="relative h-full w-full">
      {/* Full-Bleed Light GIS Map */}
      <GisMap
        towers={visibleTowers.length ? visibleTowers : missionTowers}
        scans={missionScans}
        droneLat={mapDroneLat}
        droneLon={mapDroneLon}
        droneHeading={status.gps.heading_deg}
        droneLabel={mission?.drone_name || 'Passive RF'}
        geofenceRadiusM={mission?.radius_m ?? 30}
        selectedTowerId={activeTower?.tower_id ?? null}
        onSelectTower={onSelectTower}
        fitKey={`home-${mission?.id ?? 'none'}`}
      />

      {/* Floating Circular Back Button directly below Top-Left Brand Mark */}
      <button
        onClick={onOpenMissions}
        className="aero-glass absolute left-4 top-[54px] z-[460] flex h-8 w-8 items-center justify-center rounded-full text-[#0F172A] transition-transform hover:scale-105 active:scale-95 md:left-5"
        title="Open Missions Directory"
        aria-label="Back to Missions"
      >
        <ArrowLeft className="h-3.5 w-3.5" />
      </button>

      {/* Left Floating Detail Card — Sleek Aero Tower proportions next to the left dock cutout */}
      <aside className="aero-card absolute left-[74px] top-[72px] z-[420] hidden w-[308px] flex-col gap-3 rounded-[24px] p-4 md:flex lg:left-[80px] lg:w-[332px] lg:p-5">
        {/* Top Lime Status Badge + Compact RAT Filter (All / 4G LTE / 5G NR) */}
        <div className="flex items-center justify-between gap-2">
          <span
            className={`inline-flex items-center gap-1.5 rounded-full px-2.5 py-0.5 text-[10.5px] font-medium whitespace-nowrap ${
              isScanning
                ? 'bg-[#D9F99D] text-[#1E293B]'
                : 'bg-[#F1F5F9] text-[#475569]'
            }`}
          >
            <span
              className={`h-1.5 w-1.5 rounded-full ${
                isScanning ? 'bg-[#16A34A]' : 'bg-[#64748B]'
              }`}
            />
            {isScanning
              ? 'Active Scan'
              : mission?.status === 'PAUSED'
              ? 'PAUSED'
              : 'IDLE'}
          </span>

          <div className="inline-flex items-center gap-0.5 rounded-full bg-[#F1F5F9] p-0.5">
            {(
              [
                { id: 'ALL', label: 'All' },
                { id: 'LTE', label: '4G LTE' },
                { id: 'NR', label: '5G NR' },
              ] as const
            ).map((opt) => (
              <button
                key={opt.id}
                onClick={() => setRatFilter(opt.id)}
                className={`rounded-full px-2 py-0.5 text-[9.5px] font-semibold transition-colors whitespace-nowrap ${
                  ratFilter === opt.id
                    ? 'bg-white text-[#0F172A] shadow-sm'
                    : 'text-[#64748B] hover:text-[#0F172A]'
                }`}
              >
                {opt.label}
              </button>
            ))}
          </div>
        </div>

        {/* Sleek Medium-Weight Title & Quiet Monospace Subtitle (matches Aero Tower lightness) */}
        <div>
          <h1 className="truncate text-[20px] font-medium leading-tight tracking-[-0.02em] text-[#0F172A] lg:text-[22px]">
            {activeTower ? activeTower.tower_name : mission ? mission.name : 'Passive RF Scanner'}
          </h1>
          <p className="mt-1 truncate text-[11px] text-[#64748B]">
            <span className="font-mono">
              {activeTower
                ? `${activeTower.tower_id} · ${formatCoord(activeTower.lat)}, ${formatCoord(activeTower.lon)}`
                : mission
                ? mission.name
                : 'No active mission loaded from SQLite'}
            </span>
            {activeTower && mission && ` · ${activeTower.height_m}m · R ${mission.radius_m}m`}
          </p>
        </div>

        {/* Dark Spectrum / Polar / Band Visual Preview */}
        <RfPreviewVisual
          scans={missionScans}
          currentBand={status.sdr.current_band}
          currentFreqMhz={status.sdr.current_freq_mhz}
          altitudeM={status.gps.altitude_msl}
        />

        {/* Quiet Unboxed 2-Line Telemetry Summary (Exact Aero Tower breathing room!) */}
        {latestScan ? (
          <p className="text-[12px] leading-[1.55] text-[#475569]">
            Locked{' '}
            <span className="font-semibold text-[#0F172A]">{latestScan.mno}</span> (
            <span className="font-mono text-[11px]">
              {latestScan.mcc}-{latestScan.mnc}
            </span>
            ) on{' '}
            <span className="font-mono text-[11px]">
              {formatRatLabel(latestScan.rat)} {latestScan.band}
            </span>{' '}
            ·
            EARFCN <span className="font-mono text-[11px]">{latestScan.earfcn}</span> · PCI{' '}
            <span className="font-mono text-[11px]">{latestScan.pci}</span> · RSRP{' '}
            <span className="font-mono text-[11px] font-medium text-[#0F172A]">
              {latestScan.rsrp.toFixed(1)} dBm
            </span>{' '}
            ({status.geofence.distance_m.toFixed(1)} m from site).
          </p>
        ) : (
          <p className="text-[12px] leading-[1.55] text-[#64748B]">
            {mission
              ? `No ${ratFilter === 'ALL' ? '' : `${formatRatLabel(ratFilter)} `}measurements recorded within the ${mission.radius_m}m geofence radius yet.`
              : 'Connect cellular_discovery_d on Raspberry Pi Zero and create a mission to begin Passive RF recording.'}
          </p>
        )}

        {/* Inner Floating White CTA Bar (Exact Aero Tower signature footer card) */}
        <div className="rounded-[18px] border border-[#E2E8F0]/75 bg-white p-3 shadow-[0_6px_20px_rgba(15,23,42,0.05)]">
          <div className="flex items-center justify-between gap-2.5">
            <div className="min-w-0">
              <div className="truncate text-[10.5px] font-semibold text-[#0F172A] font-mono">
                {hasGpsFix
                  ? `GPS ${formatCoord(status.gps.lat)}, ${formatCoord(status.gps.lon)}`
                  : `GPS ${status.gps.fix_type} · ${status.gps.serial_port}`}
              </div>
              <div className="mt-0.5 truncate text-[10px] text-[#64748B] font-mono">
                {status.gps.utc_timestamp
                  ? `${formatShortTime(status.gps.utc_timestamp)} · Alt ${status.gps.altitude_msl.toFixed(1)}m`
                  : `${status.gps.satellites} SAT · Waiting for NEO-M8N`}
              </div>
            </div>
            <button
              onClick={() => (mission ? onOpenMissionDetail(mission.id) : onOpenMissions())}
              className="inline-flex shrink-0 items-center gap-1.5 rounded-full bg-[#0F172A] px-3.5 py-2 text-[10.5px] font-semibold text-white transition-colors hover:bg-[#1E293B] whitespace-nowrap"
            >
              {mission ? 'Details' : 'Missions'}
              <ArrowRight className="h-3 w-3" />
            </button>
          </div>

          <div className="mt-2.5 flex flex-wrap items-center gap-x-2.5 gap-y-1.5">
            {operators.map((op) => (
              <span
                key={op.id}
                className="inline-flex items-center gap-1 text-[10px] font-medium text-[#475569] whitespace-nowrap"
              >
                <OperatorLogo
                  name={op.name}
                  mccMnc={`${op.mcc}-${op.mnc}`}
                  logoUrl={op.logo_url}
                  color={op.color}
                  size="xs"
                />
                {op.short_name}
              </span>
            ))}
          </div>
        </div>
      </aside>

      {/* Bottom-Right Floating 2x2 KPI Cluster — Anchored inside rounded viewport frame */}
      <div className="pointer-events-none absolute bottom-6 right-3.5 z-[420] hidden grid-cols-2 gap-2.5 md:grid md:right-4">
        <div className="pointer-events-auto aero-glass flex w-[136px] flex-col justify-between rounded-[20px] p-3.5 lg:w-[144px]">
          <span className="text-[10.5px] font-medium text-[#64748B]">Total Scans</span>
          <div className="mt-3 flex items-baseline justify-between gap-1">
            <span className="text-[24px] font-semibold leading-none tracking-tight text-[#0F172A] tabular-nums lg:text-[26px]">
              {missionScans.length}
            </span>
            <span className="text-[10.5px] text-[#64748B] whitespace-nowrap">on site</span>
          </div>
        </div>

        <div className="pointer-events-auto flex w-[144px] flex-col justify-between rounded-[20px] border border-[#BEF264]/80 bg-[#D9F99D]/95 p-3.5 shadow-[0_8px_26px_rgba(132,204,22,0.18)] backdrop-blur-md lg:w-[152px]">
          <span className="text-[10.5px] font-medium text-[#3F6212]">RF Scanned</span>
          <div className="mt-3 flex items-baseline justify-between gap-1">
            <span className="text-[24px] font-semibold leading-none tracking-tight text-[#0F172A] tabular-nums lg:text-[26px]">
              {rfCoveragePct}%
            </span>
            <span className="font-mono text-[10px] font-medium text-[#365314] whitespace-nowrap">
              {scannedTowerCount}/{missionTowers.length}
            </span>
          </div>
        </div>

        <div className="pointer-events-auto aero-glass flex w-[136px] flex-col justify-between rounded-[20px] p-3.5 lg:w-[144px]">
          <span className="text-[10.5px] font-medium text-[#64748B]">Active Operators</span>
          <div className="mt-3 flex items-end justify-between gap-1">
            <div className="flex flex-col">
              <span className="text-[24px] font-semibold leading-none tracking-tight text-[#0F172A] tabular-nums">
                {activeOpCount}
              </span>
              <span className="mt-1 text-[11px] font-medium text-[#0F172A]">Telcos</span>
            </div>
            <span className="font-mono text-[10px] font-semibold leading-tight text-[#0284C7] text-right">
              MCC
              <br />
              510
            </span>
          </div>
        </div>

        <div className="pointer-events-auto flex w-[144px] flex-col justify-between rounded-[20px] border border-white/60 bg-[#DCE5EE]/85 p-3.5 shadow-[0_8px_26px_rgba(15,23,42,0.08)] backdrop-blur-md lg:w-[152px]">
          <span className="text-[10.5px] font-medium text-[#475569]">Geofence</span>
          <div className="mt-3 flex items-end justify-between gap-1">
            <span className="text-[18px] font-semibold leading-none tracking-tight text-[#0F172A] lg:text-[19px]">
              {status.geofence.state}
            </span>
            <span className="font-mono text-[10px] font-medium text-[#334155] whitespace-nowrap">
              {status.geofence.distance_m.toFixed(1)} m
            </span>
          </div>
        </div>
      </div>

      {/* Mobile-only compact bottom bar (< md) */}
      <div className="aero-card absolute bottom-3.5 left-[72px] right-3.5 z-[420] flex items-center justify-between gap-3 rounded-2xl p-3 md:hidden">
        <div className="min-w-0">
          <div className="truncate text-xs font-semibold text-[#0F172A]">
            {mission ? mission.name : 'Passive RF Scanner'}
          </div>
          <div className="font-mono text-[10px] text-[#64748B]">
            {status.geofence.state} · {status.geofence.distance_m.toFixed(1)}m · {missionScans.length} scans
          </div>
        </div>
        <button
          onClick={() => (mission ? onOpenMissionDetail(mission.id) : onOpenMissions())}
          className="shrink-0 rounded-full bg-[#0F172A] px-3 py-1.5 text-[11px] font-semibold text-white whitespace-nowrap"
        >
          {mission ? 'Details →' : 'Missions →'}
        </button>
      </div>
    </div>
  );
};
