import React, { useMemo, useState } from 'react';
import {
  AlertTriangle,
  ArrowLeft,
  Check,
  CheckCircle2,
  Edit3,
  Pause,
  Play,
  Plus,
  Square,
  X,
} from 'lucide-react';
import { GisMap } from '../components/GisMap';
import { OperatorLogo } from '../components/OperatorLogo';
import {
  Mission,
  MissionLog,
  MissionStatus,
  RATType,
  ScanRecord,
  SystemStatus,
  Tower,
} from '../types/telemetry';
import {
  computeNearestNeighborRoute,
  formatCoord,
  formatRatLabel,
  formatShortTime,
  formatUtcTime,
} from '../utils/geo';

interface MissionDetailPageProps {
  mission: Mission;
  towers: Tower[];
  scans: ScanRecord[];
  logs: MissionLog[];
  status: SystemStatus;
  onBackToMissions: () => void;
  onGoHome: () => void;
  onControlMission: (missionId: number, action: 'start' | 'pause' | 'stop') => Promise<void>;
  onUpdateMission: (
    missionId: number,
    patch: Partial<Pick<Mission, 'name' | 'description' | 'radius_m'>>
  ) => Promise<void>;
  onAddTower: (
    missionId: number,
    payload: Omit<Tower, 'id' | 'mission_id' | 'sequence_order' | 'status'>
  ) => Promise<void>;
}

type DetailTab = 'locations' | 'route' | 'scans' | 'logs';

const LIFECYCLE_STEPS: MissionStatus[] = [
  'IDLE',
  'PLANNING',
  'READY',
  'STARTING',
  'RUNNING',
  'COMPLETED',
];

export const MissionDetailPage: React.FC<MissionDetailPageProps> = ({
  mission,
  towers,
  scans,
  logs,
  status,
  onBackToMissions,
  onGoHome,
  onControlMission,
  onUpdateMission,
  onAddTower,
}) => {
  const [activeTab, setActiveTab] = useState<DetailTab>('locations');
  const [scanRatFilter, setScanRatFilter] = useState<'ALL' | RATType>('ALL');
  const [addTowerOpen, setAddTowerOpen] = useState(false);
  const [editingInfo, setEditingInfo] = useState(false);
  const [editName, setEditName] = useState(mission.name);
  const [editDesc, setEditDesc] = useState(mission.description);
  const [editRadius, setEditRadius] = useState(mission.radius_m);

  // Add tower form
  const [towerId, setTowerId] = useState('');
  const [towerName, setTowerName] = useState('');
  const [towerLat, setTowerLat] = useState('-6.37590');
  const [towerLon, setTowerLon] = useState('106.92580');
  const [towerHeight, setTowerHeight] = useState(38);
  const [ringNotes, setRingNotes] = useState('30m ring sweep');
  const [busyAction, setBusyAction] = useState<string | null>(null);

  const missionTowers = useMemo(
    () => towers.filter((t) => t.mission_id === mission.id),
    [towers, mission.id]
  );

  const missionScans = useMemo(
    () =>
      scans
        .filter((s) => s.mission_id === mission.id)
        .sort((a, b) => new Date(b.timestamp_utc).getTime() - new Date(a.timestamp_utc).getTime()),
    [scans, mission.id]
  );

  const filteredMissionScans = useMemo(
    () =>
      scanRatFilter === 'ALL'
        ? missionScans
        : missionScans.filter((s) => s.rat === scanRatFilter),
    [missionScans, scanRatFilter]
  );

  const missionLogs = useMemo(
    () =>
      logs
        .filter((l) => l.mission_id === mission.id)
        .sort((a, b) => new Date(b.created_at).getTime() - new Date(a.created_at).getTime()),
    [logs, mission.id]
  );

  // Nearest-neighbor routing sequence from live drone GPS position
  const routeWaypoints = useMemo(
    () => computeNearestNeighborRoute(missionTowers, status.gps.lat, status.gps.lon),
    [missionTowers, status.gps.lat, status.gps.lon]
  );

  const scannedTowerIds = useMemo(() => new Set(missionScans.map((s) => s.tower_id)), [missionScans]);
  const completedCount = missionTowers.filter(
    (t) => scannedTowerIds.has(t.tower_id) || t.status === 'COMPLETED'
  ).length;
  const progressPct = missionTowers.length
    ? ((completedCount / missionTowers.length) * 100).toFixed(1)
    : '0.0';

  const currentStepIdx = useMemo(() => {
    if (mission.status === 'PAUSED' || mission.status === 'STOPPED' || mission.status === 'ERROR') {
      return LIFECYCLE_STEPS.indexOf('RUNNING');
    }
    const idx = LIFECYCLE_STEPS.indexOf(mission.status);
    return idx === -1 ? 0 : idx;
  }, [mission.status]);

  const handleControl = async (action: 'start' | 'pause' | 'stop') => {
    setBusyAction(action);
    try {
      await onControlMission(mission.id, action);
    } finally {
      setBusyAction(null);
    }
  };

  const handleSaveEdit = async (e: React.FormEvent) => {
    e.preventDefault();
    await onUpdateMission(mission.id, {
      name: editName.trim() || mission.name,
      description: editDesc.trim(),
      radius_m: Math.max(5, Math.min(500, Number(editRadius) || mission.radius_m)),
    });
    setEditingInfo(false);
  };

  const handleAddTowerSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!towerId.trim() || !towerName.trim()) return;
    await onAddTower(mission.id, {
      tower_id: towerId,
      tower_name: towerName,
      lat: Number(towerLat),
      lon: Number(towerLon),
      height_m: Number(towerHeight),
      ring_notes: ringNotes,
    });
    setTowerId('');
    setTowerName('');
    setAddTowerOpen(false);
  };

  return (
    <div className="mx-auto flex max-w-[1440px] flex-col gap-5">
      {/* Header & Breadcrumb */}
      <div className="flex flex-col gap-2 sm:flex-row sm:items-center sm:justify-between">
        <div className="flex items-center gap-3">
          <button
            onClick={onBackToMissions}
            className="aero-float inline-flex items-center gap-1.5 rounded-full px-3.5 py-2 text-xs font-semibold text-[#0F172A] transition-colors hover:bg-slate-50 whitespace-nowrap"
          >
            <ArrowLeft className="h-3.5 w-3.5" />
            Back to Missions
          </button>
          <nav className="hidden items-center gap-1.5 text-xs text-[#64748B] sm:flex">
            <button onClick={onGoHome} className="hover:text-[#0F172A]">
              Home
            </button>
            <span>&gt;</span>
            <button onClick={onBackToMissions} className="hover:text-[#0F172A]">
              Missions
            </button>
            <span>&gt;</span>
            <span className="font-semibold text-[#0F172A]">
              {mission.id} — {mission.name}
            </span>
          </nav>
        </div>

        <span className="font-mono text-xs text-[#64748B]">
          Drone: <strong className="text-[#0F172A]">{mission.drone_name || 'Passive RF'}</strong> ·{' '}
          {status.geofence.state} ({status.geofence.distance_m.toFixed(1)} m)
        </span>
      </div>

      {/* Two-Column Clean Layout */}
      <div className="grid grid-cols-1 gap-5 lg:grid-cols-[320px_minmax(0,1fr)] lg:items-start">
        {/* LEFT COLUMN (320px) */}
        <div className="flex flex-col gap-4">
          {/* 1. Mission Info Card */}
          <div className="aero-float rounded-[24px] p-5">
            {editingInfo ? (
              <form onSubmit={handleSaveEdit} className="flex flex-col gap-3">
                <input
                  type="text"
                  value={editName}
                  onChange={(e) => setEditName(e.target.value)}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-1.5 text-sm font-bold text-[#0F172A] focus:outline-none"
                />
                <textarea
                  rows={2}
                  value={editDesc}
                  onChange={(e) => setEditDesc(e.target.value)}
                  className="resize-none rounded-xl border border-[#CBD5E1] px-3 py-1.5 text-xs text-[#334155] focus:outline-none"
                />
                <div className="flex items-center gap-2">
                  <span className="text-xs font-medium text-[#64748B]">Radius (m)</span>
                  <input
                    type="number"
                    min={5}
                    max={500}
                    value={editRadius}
                    onChange={(e) => setEditRadius(Number(e.target.value))}
                    className="w-20 rounded-lg border border-[#CBD5E1] px-2 py-1 font-mono text-xs focus:outline-none"
                  />
                </div>
                <div className="flex justify-end gap-2">
                  <button
                    type="button"
                    onClick={() => setEditingInfo(false)}
                    className="rounded-full border border-[#E2E8F0] px-3 py-1 text-xs font-medium text-[#475569]"
                  >
                    Cancel
                  </button>
                  <button
                    type="submit"
                    className="rounded-full bg-[#0F172A] px-3 py-1 text-xs font-semibold text-white"
                  >
                    Save
                  </button>
                </div>
              </form>
            ) : (
              <>
                <div className="flex items-start justify-between gap-2">
                  <span
                    className={`inline-flex items-center gap-1.5 rounded-full px-2.5 py-1 text-[10.5px] font-bold ${
                      mission.status === 'RUNNING'
                        ? 'bg-[#D9F99D] text-[#0F172A]'
                        : mission.status === 'COMPLETED'
                        ? 'bg-[#BEF264] text-[#0F172A]'
                        : mission.status === 'PAUSED'
                        ? 'bg-[#FEF08A] text-[#713F12]'
                        : mission.status === 'STOPPED' || mission.status === 'ERROR'
                        ? 'bg-[#FECDD3] text-[#881337]'
                        : 'bg-[#F1F5F9] text-[#475569]'
                    }`}
                  >
                    {mission.status}
                  </span>
                  <button
                    onClick={() => {
                      setEditName(mission.name);
                      setEditDesc(mission.description);
                      setEditRadius(mission.radius_m);
                      setEditingInfo(true);
                    }}
                    className="flex h-7 w-7 items-center justify-center rounded-full text-[#64748B] hover:bg-slate-100 hover:text-[#0F172A]"
                    title="Edit mission metadata"
                    aria-label="Edit mission"
                  >
                    <Edit3 className="h-3.5 w-3.5" />
                  </button>
                </div>

                <h1 className="mt-3 text-[19px] font-bold leading-snug tracking-tight text-[#0F172A] break-words">
                  {mission.name}
                </h1>
                <p className="mt-1.5 text-xs leading-relaxed text-[#64748B]">
                  {mission.description}
                </p>

                <div className="mt-4 flex flex-wrap items-center gap-2 text-[11px] text-[#475569]">
                  <span className="rounded-full bg-[#F1F5F9] px-2.5 py-1 font-mono font-semibold text-[#0F172A]">
                    Radius {mission.radius_m} m
                  </span>
                  <span className="font-mono text-[#64748B]">
                    Created {formatShortTime(mission.created_at)}
                  </span>
                </div>

                {/* Locations Progress Bar */}
                <div className="mt-4 border-t border-[#F1F5F9] pt-4">
                  <div className="mb-1.5 flex items-center justify-between text-[11px]">
                    <span className="font-medium text-[#64748B]">Locations Progress</span>
                    <span className="font-mono font-semibold text-[#0F172A]">
                      {completedCount} / {missionTowers.length} · {progressPct}%
                    </span>
                  </div>
                  <div className="h-2 w-full overflow-hidden rounded-full bg-[#E2E8F0]">
                    <div
                      className="h-full rounded-full bg-[#84CC16] transition-all"
                      style={{ width: `${progressPct}%` }}
                    />
                  </div>
                </div>
              </>
            )}
          </div>

          {/* 2. Mission Controls Card */}
          <div className="aero-float rounded-[24px] p-5">
            <h2 className="mb-3 text-xs font-semibold text-[#64748B]">Mission Controls</h2>
            <div className="flex flex-col gap-2">
              <button
                onClick={() => handleControl('start')}
                disabled={busyAction !== null || mission.status === 'RUNNING'}
                className="inline-flex w-full items-center justify-center gap-2 rounded-full bg-[#0F172A] px-4 py-2.5 text-xs font-semibold text-white transition-colors hover:bg-[#1E293B] disabled:opacity-45"
              >
                <Play className="h-3.5 w-3.5 fill-current" />
                {mission.status === 'PAUSED' ? 'Resume Mission' : 'Start Mission'}
              </button>

              <div className="grid grid-cols-2 gap-2">
                <button
                  onClick={() => handleControl('pause')}
                  disabled={busyAction !== null || mission.status !== 'RUNNING'}
                  className="inline-flex items-center justify-center gap-1.5 rounded-full bg-[#FEF9C3] px-3 py-2 text-xs font-semibold text-[#854D0E] transition-colors hover:bg-[#FEF08A] disabled:opacity-45"
                >
                  <Pause className="h-3.5 w-3.5" />
                  Pause
                </button>
                <button
                  onClick={() => handleControl('stop')}
                  disabled={
                    busyAction !== null ||
                    mission.status === 'STOPPED' ||
                    mission.status === 'COMPLETED'
                  }
                  className="inline-flex items-center justify-center gap-1.5 rounded-full bg-[#FFE4E6] px-3 py-2 text-xs font-semibold text-[#9F1239] transition-colors hover:bg-[#FECDD3] disabled:opacity-45"
                >
                  <Square className="h-3 w-3 fill-current" />
                  Stop
                </button>
              </div>
            </div>
          </div>

          {/* 3. Mission Lifecycle Stepper Card */}
          <div className="aero-float rounded-[24px] p-5">
            <h2 className="mb-3.5 text-xs font-semibold text-[#64748B]">Mission Lifecycle</h2>

            {(mission.status === 'PAUSED' ||
              mission.status === 'STOPPED' ||
              mission.status === 'ERROR') && (
              <div className="mb-3.5 flex items-center gap-2 rounded-xl bg-[#FFFBEB] px-3 py-2 text-[11px] font-medium text-[#92400E]">
                <AlertTriangle className="h-3.5 w-3.5 shrink-0" />
                State suspended: {mission.status}
              </div>
            )}

            <ol className="relative flex flex-col gap-3">
              {LIFECYCLE_STEPS.map((step, idx) => {
                const done = idx < currentStepIdx || (step === 'COMPLETED' && mission.status === 'COMPLETED');
                const active = step === mission.status;
                return (
                  <li key={step} className="relative flex items-center gap-3">
                    {idx < LIFECYCLE_STEPS.length - 1 && (
                      <span
                        className={`absolute left-[11px] top-[24px] h-[16px] w-[1.5px] ${
                          done ? 'bg-[#84CC16]' : 'bg-[#E2E8F0]'
                        }`}
                        aria-hidden="true"
                      />
                    )}
                    <span
                      className={`flex h-6 w-6 shrink-0 items-center justify-center rounded-full text-[10px] font-bold ${
                        done
                          ? 'bg-[#BEF264] text-[#0F172A]'
                          : active
                          ? 'bg-[#0F172A] text-white ring-4 ring-[#D9F99D]'
                          : 'bg-[#F1F5F9] text-[#94A3B8]'
                      }`}
                    >
                      {done ? <Check className="h-3.5 w-3.5" /> : idx + 1}
                    </span>
                    <div className="flex flex-1 items-center justify-between">
                      <span
                        className={`text-xs font-semibold ${
                          done || active ? 'text-[#0F172A]' : 'text-[#94A3B8]'
                        }`}
                      >
                        {step}
                      </span>
                      {(done || active) && (
                        <span className="font-mono text-[10px] text-[#64748B]">
                          {formatShortTime(
                            idx === 0 ? mission.created_at : mission.updated_at
                          ).slice(0, 8)}
                        </span>
                      )}
                    </div>
                  </li>
                );
              })}
            </ol>
          </div>
        </div>

        {/* RIGHT COLUMN (Main Content) */}
        <div className="flex min-w-0 flex-col gap-4">
          {/* Clean Tab Bar */}
          <div className="aero-float inline-flex w-fit flex-wrap items-center gap-1 rounded-full p-1.5">
            {(
              [
                { id: 'locations', label: 'Locations' },
                { id: 'route', label: 'Route' },
                { id: 'scans', label: 'Tower Scans' },
                { id: 'logs', label: 'Logs' },
              ] as const
            ).map((tab) => {
              const active = activeTab === tab.id;
              return (
                <button
                  key={tab.id}
                  onClick={() => setActiveTab(tab.id)}
                  className={`rounded-full px-4 py-1.5 text-xs font-semibold transition-colors whitespace-nowrap ${
                    active
                      ? 'bg-[#BEF264] text-[#0F172A] shadow-sm'
                      : 'text-[#475569] hover:bg-slate-100 hover:text-[#0F172A]'
                  }`}
                >
                  {tab.label}
                </button>
              );
            })}
          </div>

          {/* TAB 1: LOCATIONS */}
          {activeTab === 'locations' && (
            <div className="aero-float overflow-hidden rounded-[24px]">
              <div className="flex flex-wrap items-center justify-between gap-3 border-b border-[#E2E8F0] px-6 py-4">
                <div>
                  <h2 className="text-base font-bold text-[#0F172A]">Mission Tower Locations</h2>
                  <p className="text-xs text-[#64748B]">
                    Geofence targets evaluated against live u-blox NEO-M8N coordinates
                  </p>
                </div>
                <button
                  onClick={() => setAddTowerOpen(true)}
                  className="inline-flex items-center gap-1.5 rounded-full bg-[#0F172A] px-4 py-2 text-xs font-semibold text-white transition-colors hover:bg-[#1E293B] whitespace-nowrap"
                >
                  <Plus className="h-3.5 w-3.5" />
                  Add / Upload Tower
                </button>
              </div>

              <div className="overflow-x-auto">
                <table className="w-full min-w-[760px] border-collapse text-left">
                  <thead>
                    <tr className="border-b border-[#E2E8F0] bg-[#F8FAFC]/70 text-[11px] font-semibold text-[#64748B]">
                      <th className="px-5 py-3 whitespace-nowrap">Tower ID</th>
                      <th className="px-4 py-3 whitespace-nowrap">Tower Name</th>
                      <th className="px-4 py-3 whitespace-nowrap">Latitude</th>
                      <th className="px-4 py-3 whitespace-nowrap">Longitude</th>
                      <th className="px-4 py-3 text-right whitespace-nowrap">Height (m)</th>
                      <th className="px-4 py-3 whitespace-nowrap">Ring Notes</th>
                      <th className="px-5 py-3 whitespace-nowrap">Status</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#F1F5F9] text-xs">
                    {missionTowers.length === 0 ? (
                      <tr>
                        <td colSpan={7} className="px-5 py-10 text-center text-[#64748B]">
                          No towers added yet. Click &ldquo;Add / Upload Tower&rdquo; to begin.
                        </td>
                      </tr>
                    ) : (
                      missionTowers.map((t) => (
                        <tr key={t.id} className="hover:bg-[#F8FAFC]">
                          <td className="px-5 py-3.5 font-mono text-[11px] font-semibold text-[#0F172A] whitespace-nowrap">
                            {t.tower_id}
                          </td>
                          <td className="px-4 py-3.5 font-semibold text-[#0F172A]">
                            {t.tower_name}
                          </td>
                          <td className="px-4 py-3.5 font-mono-tabular text-[11px] text-[#475569]">
                            {formatCoord(t.lat)}
                          </td>
                          <td className="px-4 py-3.5 font-mono-tabular text-[11px] text-[#475569]">
                            {formatCoord(t.lon)}
                          </td>
                          <td className="px-4 py-3.5 text-right font-mono-tabular text-[11px] text-[#334155]">
                            {t.height_m}
                          </td>
                          <td className="px-4 py-3.5 text-[#64748B]">{t.ring_notes}</td>
                          <td className="px-5 py-3.5">
                            <span
                              className={`inline-flex items-center gap-1 rounded-full px-2.5 py-0.5 text-[10.5px] font-semibold ${
                                t.status === 'COMPLETED'
                                  ? 'bg-[#D9F99D] text-[#0F172A]'
                                  : t.status === 'SCANNING'
                                  ? 'bg-[#E0F2FE] text-[#0369A1]'
                                  : 'bg-[#F1F5F9] text-[#475569]'
                              }`}
                            >
                              {t.status === 'COMPLETED' && <CheckCircle2 className="h-3 w-3" />}
                              {t.status}
                            </span>
                          </td>
                        </tr>
                      ))
                    )}
                  </tbody>
                </table>
              </div>
            </div>
          )}

          {/* TAB 2: ROUTE (Nearest-Neighbor GIS Map) */}
          {activeTab === 'route' && (
            <div className="flex flex-col gap-4">
              <div className="aero-float h-[460px] overflow-hidden rounded-[24px]">
                <GisMap
                  towers={missionTowers}
                  scans={missionScans}
                  routeWaypoints={routeWaypoints}
                  droneLat={status.gps.lat}
                  droneLon={status.gps.lon}
                  droneHeading={status.gps.heading_deg}
                  droneLabel={mission.drone_name || 'Passive RF'}
                  geofenceRadiusM={mission.radius_m}
                  showNumberedRoute
                  controlsPosition="top-right"
                  fitKey={`route-${mission.id}-${missionTowers.length}`}
                />
              </div>

              <div className="aero-float overflow-hidden rounded-[24px]">
                <div className="flex items-center justify-between border-b border-[#E2E8F0] px-6 py-3.5">
                  <div>
                    <h3 className="text-sm font-bold text-[#0F172A]">
                      Nearest-Neighbor Sequenced Waypoints
                    </h3>
                    <p className="text-xs text-[#64748B]">
                      Dynamically ordered from live drone GPS ({formatCoord(status.gps.lat)},{' '}
                      {formatCoord(status.gps.lon)})
                    </p>
                  </div>
                  <span className="font-mono text-xs font-semibold text-[#0F172A]">
                    Total:{' '}
                    {routeWaypoints.length
                      ? routeWaypoints[routeWaypoints.length - 1].cumulative_distance_m.toFixed(0)
                      : 0}{' '}
                    m
                  </span>
                </div>
                <div className="divide-y divide-[#F1F5F9]">
                  {routeWaypoints.map((wp) => (
                    <div
                      key={wp.id}
                      className="flex flex-wrap items-center justify-between gap-3 px-6 py-3 text-xs"
                    >
                      <div className="flex items-center gap-3">
                        <span className="flex h-6 w-6 items-center justify-center rounded-full bg-[#0284C7] font-mono text-[11px] font-bold text-white">
                          {wp.computed_order}
                        </span>
                        <div>
                          <div className="font-semibold text-[#0F172A]">{wp.tower_name}</div>
                          <div className="font-mono text-[10.5px] text-[#64748B]">
                            {wp.tower_id} · {formatCoord(wp.lat)}, {formatCoord(wp.lon)}
                          </div>
                        </div>
                      </div>
                      <div className="flex items-center gap-4 font-mono-tabular text-[11px] text-[#334155]">
                        <span>Leg {wp.distance_from_prev_m.toFixed(0)} m</span>
                        <span className="text-[#64748B]">
                          Cum {wp.cumulative_distance_m.toFixed(0)} m
                        </span>
                      </div>
                    </div>
                  ))}
                </div>
              </div>
            </div>
          )}

          {/* TAB 3: TOWER SCANS */}
          {activeTab === 'scans' && (
            <div className="aero-float overflow-hidden rounded-[24px]">
              <div className="flex flex-wrap items-center justify-between gap-3 border-b border-[#E2E8F0] px-6 py-4">
                <div>
                  <h2 className="text-base font-bold text-[#0F172A]">
                    Mission Tower Scans ({filteredMissionScans.length})
                  </h2>
                  <p className="text-xs text-[#64748B]">
                    Passive RF measurements grouped with altitude ring band indicators
                  </p>
                </div>
                <div className="flex items-center gap-1.5">
                  {(
                    [
                      { id: 'ALL', label: 'All' },
                      { id: 'LTE', label: '4G LTE' },
                      { id: 'NR', label: '5G NR' },
                    ] as const
                  ).map((f) => (
                    <button
                      key={f.id}
                      onClick={() => setScanRatFilter(f.id)}
                      className={`rounded-full px-3.5 py-1 text-xs font-semibold transition-colors whitespace-nowrap ${
                        scanRatFilter === f.id
                          ? 'bg-[#BEF264] text-[#0F172A] shadow-sm'
                          : 'border border-[#E2E8F0] bg-white text-[#475569] hover:bg-slate-50'
                      }`}
                    >
                      {f.label}
                    </button>
                  ))}
                </div>
              </div>
              <div className="overflow-x-auto">
                <table className="w-full min-w-[780px] border-collapse text-left">
                  <thead>
                    <tr className="border-b border-[#E2E8F0] bg-[#F8FAFC]/70 text-[11px] font-semibold text-[#64748B]">
                      <th className="px-5 py-3 whitespace-nowrap">Timestamp (UTC)</th>
                      <th className="px-4 py-3 whitespace-nowrap">Tower</th>
                      <th className="px-4 py-3 whitespace-nowrap">MNO (MCC-MNC)</th>
                      <th className="px-4 py-3 whitespace-nowrap">Band / EARFCN</th>
                      <th className="px-4 py-3 text-right whitespace-nowrap">RSRP / RSRQ</th>
                      <th className="px-4 py-3 whitespace-nowrap">Altitude Ring</th>
                      <th className="px-5 py-3 text-right whitespace-nowrap">Dist (m)</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#F1F5F9] text-xs">
                    {filteredMissionScans.length === 0 ? (
                      <tr>
                        <td colSpan={7} className="px-5 py-10 text-center text-[#64748B]">
                          No scans match the selected RAT filter.
                        </td>
                      </tr>
                    ) : (
                      filteredMissionScans.map((s) => {
                        const ring =
                          s.altitude_m >= 40 ? 'Upper Ring' : s.altitude_m >= 32 ? 'Mid Ring' : 'Lower Ring';
                        return (
                          <tr key={s.id} className="hover:bg-[#F8FAFC]">
                            <td className="px-5 py-3 font-mono-tabular text-[11px] text-[#475569] whitespace-nowrap">
                              {formatShortTime(s.timestamp_utc)}
                            </td>
                            <td className="px-4 py-3 font-mono text-[11px] font-semibold text-[#0F172A]">
                              {s.tower_id}
                            </td>
                            <td className="px-4 py-3 whitespace-nowrap">
                              <span className="inline-flex items-center gap-2">
                                <OperatorLogo
                                  name={s.mno}
                                  mccMnc={`${s.mcc}-${s.mnc}`}
                                  size="xs"
                                />
                                <span className="font-semibold text-[#0F172A]">{s.mno}</span>
                                <span className="font-mono text-[10px] text-[#64748B]">
                                  {s.mcc}-{s.mnc}
                                </span>
                              </span>
                            </td>
                            <td className="px-4 py-3 font-mono text-[11px] text-[#334155] whitespace-nowrap">
                              {formatRatLabel(s.rat)} {s.band} · {s.earfcn}
                            </td>
                            <td className="px-4 py-3 text-right font-mono-tabular text-[11px] whitespace-nowrap">
                              <span className="font-semibold text-[#0F172A]">
                                {s.rsrp.toFixed(1)}
                              </span>{' '}
                              <span className="text-[#64748B]">/ {s.rsrq.toFixed(1)}</span>
                            </td>
                            <td className="px-4 py-3 font-mono text-[11px] text-[#334155] whitespace-nowrap">
                              {ring} · {s.altitude_m.toFixed(1)}m
                            </td>
                            <td className="px-5 py-3 text-right font-mono-tabular text-[11px] font-semibold text-[#0F172A]">
                              {s.distance_to_tower_m.toFixed(1)}
                            </td>
                          </tr>
                        );
                      })
                    )}
                  </tbody>
                </table>
              </div>
            </div>
          )}

          {/* TAB 4: LOGS */}
          {activeTab === 'logs' && (
            <div className="overflow-hidden rounded-[24px] bg-[#0B1220] p-5 shadow-[0_8px_30px_rgba(15,23,42,0.12)]">
              <div className="mb-3 flex items-center justify-between border-b border-slate-800 pb-3">
                <span className="font-mono text-xs font-semibold text-slate-200">
                  cellular_discovery_d · mission #{mission.id} event stream
                </span>
                <span className="font-mono text-[10.5px] text-[#BEF264]">
                  {missionLogs.length} entries
                </span>
              </div>
              <div className="max-h-[460px] space-y-2 overflow-y-auto font-mono text-[11.5px] leading-relaxed">
                {missionLogs.length === 0 ? (
                  <p className="text-slate-500">No daemon events recorded yet.</p>
                ) : (
                  missionLogs.map((log) => (
                    <div key={log.id} className="flex flex-wrap items-baseline gap-2.5">
                      <span className="shrink-0 text-slate-500">
                        {formatUtcTime(log.created_at).slice(11)}
                      </span>
                      <span
                        className={`shrink-0 rounded px-1.5 py-0.5 text-[9.5px] font-bold ${
                          log.level === 'ERROR'
                            ? 'bg-rose-500/20 text-rose-300'
                            : log.level === 'WARN'
                            ? 'bg-amber-500/20 text-amber-300'
                            : 'bg-[#BEF264]/15 text-[#BEF264]'
                        }`}
                      >
                        {log.level}
                      </span>
                      <span className="shrink-0 text-sky-400">[{log.stage}]</span>
                      <span className="text-slate-200">{log.message}</span>
                    </div>
                  ))
                )}
              </div>
            </div>
          )}
        </div>
      </div>

      {/* Add / Upload Tower Modal */}
      {addTowerOpen && (
        <div className="fixed inset-0 z-[700] flex items-center justify-center bg-[#0F172A]/25 p-4 backdrop-blur-[2px]">
          <div className="aero-float w-full max-w-md rounded-[24px] p-6">
            <div className="flex items-center justify-between">
              <h2 className="text-lg font-bold text-[#0F172A]">Add Tower Waypoint</h2>
              <button
                onClick={() => setAddTowerOpen(false)}
                className="flex h-8 w-8 items-center justify-center rounded-full text-[#64748B] hover:bg-slate-100"
                aria-label="Close modal"
              >
                <X className="h-4 w-4" />
              </button>
            </div>
            <form onSubmit={handleAddTowerSubmit} className="mt-4 flex flex-col gap-3.5">
              <div className="grid grid-cols-2 gap-3">
                <div>
                  <label className="mb-1 block text-xs font-semibold text-[#334155]">Tower ID</label>
                  <input
                    required
                    type="text"
                    value={towerId}
                    onChange={(e) => setTowerId(e.target.value)}
                    placeholder="TWR-BKS-004"
                    className="w-full rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:border-[#0F172A] focus:outline-none"
                  />
                </div>
                <div>
                  <label className="mb-1 block text-xs font-semibold text-[#334155]">
                    Height (m)
                  </label>
                  <input
                    type="number"
                    value={towerHeight}
                    onChange={(e) => setTowerHeight(Number(e.target.value))}
                    className="w-full rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:border-[#0F172A] focus:outline-none"
                  />
                </div>
              </div>
              <div>
                <label className="mb-1 block text-xs font-semibold text-[#334155]">Tower Name</label>
                <input
                  required
                  type="text"
                  value={towerName}
                  onChange={(e) => setTowerName(e.target.value)}
                  placeholder="Kranggan South Monopole"
                  className="w-full rounded-xl border border-[#CBD5E1] px-3 py-2 text-xs focus:border-[#0F172A] focus:outline-none"
                />
              </div>
              <div className="grid grid-cols-2 gap-3">
                <div>
                  <label className="mb-1 block text-xs font-semibold text-[#334155]">Latitude</label>
                  <input
                    required
                    type="number"
                    step="any"
                    value={towerLat}
                    onChange={(e) => setTowerLat(e.target.value)}
                    className="w-full rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:border-[#0F172A] focus:outline-none"
                  />
                </div>
                <div>
                  <label className="mb-1 block text-xs font-semibold text-[#334155]">
                    Longitude
                  </label>
                  <input
                    required
                    type="number"
                    step="any"
                    value={towerLon}
                    onChange={(e) => setTowerLon(e.target.value)}
                    className="w-full rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:border-[#0F172A] focus:outline-none"
                  />
                </div>
              </div>
              <div>
                <label className="mb-1 block text-xs font-semibold text-[#334155]">Ring Notes</label>
                <input
                  type="text"
                  value={ringNotes}
                  onChange={(e) => setRingNotes(e.target.value)}
                  className="w-full rounded-xl border border-[#CBD5E1] px-3 py-2 text-xs focus:border-[#0F172A] focus:outline-none"
                />
              </div>
              <div className="mt-2 flex justify-end gap-2">
                <button
                  type="button"
                  onClick={() => setAddTowerOpen(false)}
                  className="rounded-full border border-[#E2E8F0] px-4 py-2 text-xs font-semibold text-[#475569]"
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  className="rounded-full bg-[#0F172A] px-5 py-2 text-xs font-semibold text-white hover:bg-[#1E293B]"
                >
                  Save Tower
                </button>
              </div>
            </form>
          </div>
        </div>
      )}
    </div>
  );
};
