import React, { useMemo, useState } from 'react';
import { ArrowLeft, Plus, Search, X } from 'lucide-react';
import { Mission, MissionStatus, RATType, ScanRecord, Tower } from '../types/telemetry';

interface MissionsPageProps {
  missions: Mission[];
  towers: Tower[];
  scans: ScanRecord[];
  onBack: () => void;
  onSelectMission: (missionId: number) => void;
  onCreateMission: (payload: {
    name: string;
    description: string;
    radius_m: number;
  }) => Promise<void>;
}

const STATUS_FILTERS: { id: 'ALL' | MissionStatus; label: string }[] = [
  { id: 'ALL', label: 'All' },
  { id: 'RUNNING', label: 'Running' },
  { id: 'COMPLETED', label: 'Completed' },
  { id: 'PLANNING', label: 'Planning' },
  { id: 'STOPPED', label: 'Stopped' },
];

const RAT_FILTERS: { id: 'ALL' | RATType; label: string }[] = [
  { id: 'ALL', label: 'All RAT' },
  { id: 'LTE', label: '4G LTE' },
  { id: 'NR', label: '5G NR' },
];

export const MissionsPage: React.FC<MissionsPageProps> = ({
  missions,
  towers,
  scans,
  onBack,
  onSelectMission,
  onCreateMission,
}) => {
  const [search, setSearch] = useState('');
  const [statusFilter, setStatusFilter] = useState<'ALL' | MissionStatus>('ALL');
  const [ratFilter, setRatFilter] = useState<'ALL' | RATType>('ALL');
  const [modalOpen, setModalOpen] = useState(false);

  // New mission modal form state
  const [name, setName] = useState('');
  const [description, setDescription] = useState('');
  const [radiusM, setRadiusM] = useState(20);
  const [submitting, setSubmitting] = useState(false);

  const filtered = useMemo(() => {
    const q = search.trim().toLowerCase();
    return missions.filter((m) => {
      if (statusFilter !== 'ALL' && m.status !== statusFilter) return false;
      if (ratFilter !== 'ALL') {
        const hasRatScan = scans.some((s) => s.mission_id === m.id && s.rat === ratFilter);
        if (!hasRatScan) return false;
      }
      if (q && !`${m.name} ${m.description} ${m.id}`.toLowerCase().includes(q)) return false;
      return true;
    });
  }, [missions, scans, statusFilter, ratFilter, search]);

  const handleSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!name.trim()) return;
    setSubmitting(true);
    try {
      await onCreateMission({ name, description, radius_m: radiusM });
      setName('');
      setDescription('');
      setRadiusM(20);
      setModalOpen(false);
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <div className="mx-auto flex h-full min-h-0 w-full max-w-[1400px] flex-col gap-5">
      {/* Header Row */}
      <div className="flex shrink-0 flex-col justify-between gap-4 sm:flex-row sm:items-center">
        <div className="flex items-start gap-3.5">
          <button
            onClick={onBack}
            className="aero-float mt-0.5 flex h-10 w-10 shrink-0 items-center justify-center rounded-full text-[#0F172A] transition-transform hover:scale-105"
            aria-label="Back to Dashboard"
          >
            <ArrowLeft className="h-4 w-4" />
          </button>
          <div>
            <h1 className="text-[26px] font-bold tracking-tight text-[#0F172A]">Mission Planner</h1>
            <p className="mt-0.5 text-sm text-[#64748B]">
              Plan, monitor, and execute multi-tower drone scanning missions
            </p>
          </div>
        </div>

        <div className="flex flex-wrap items-center gap-2.5">
          <div className="aero-float flex items-center gap-2 rounded-full px-3.5 py-2">
            <Search className="h-4 w-4 shrink-0 text-[#64748B]" />
            <input
              type="text"
              value={search}
              onChange={(e) => setSearch(e.target.value)}
              placeholder="Search missions..."
              className="w-44 bg-transparent text-xs font-medium text-[#0F172A] placeholder:text-[#94A3B8] focus:outline-none"
            />
          </div>
          <button
            onClick={() => setModalOpen(true)}
            className="inline-flex items-center gap-1.5 rounded-full bg-[#0F172A] px-4 py-2.5 text-xs font-semibold text-white transition-colors hover:bg-[#1E293B] whitespace-nowrap"
          >
            <Plus className="h-3.5 w-3.5" />
            New Mission
          </button>
        </div>
      </div>

      {/* Filter Pills: Status + RAT (4G LTE / 5G NR) */}
      <div className="flex shrink-0 flex-wrap items-center justify-between gap-3">
        <div className="flex flex-wrap items-center gap-2">
          {STATUS_FILTERS.map((f) => {
            const active = statusFilter === f.id;
            return (
              <button
                key={f.id}
                onClick={() => setStatusFilter(f.id)}
                className={`rounded-full px-4 py-1.5 text-xs font-semibold transition-colors whitespace-nowrap ${
                  active
                    ? 'bg-[#BEF264] text-[#0F172A] shadow-sm'
                    : 'border border-[#E2E8F0] bg-white text-[#475569] hover:bg-slate-50 hover:text-[#0F172A]'
                }`}
              >
                {f.label}
              </button>
            );
          })}
        </div>

        <div className="flex flex-wrap items-center gap-2">
          {RAT_FILTERS.map((r) => {
            const active = ratFilter === r.id;
            return (
              <button
                key={r.id}
                onClick={() => setRatFilter(r.id)}
                className={`rounded-full px-3.5 py-1.5 text-xs font-semibold transition-colors whitespace-nowrap ${
                  active
                    ? 'bg-[#0F172A] text-white shadow-sm'
                    : 'border border-[#E2E8F0] bg-white text-[#475569] hover:bg-slate-50 hover:text-[#0F172A]'
                }`}
              >
                {r.label}
              </button>
            );
          })}
        </div>
      </div>

      {/* Mission Card Grid — Dedicated Scroll Container */}
      <div className="-mx-1 min-h-0 flex-1 overflow-y-auto px-1 pt-1 pb-4">
        {filtered.length === 0 ? (
          <div className="aero-float rounded-[24px] p-12 text-center">
            <p className="text-sm text-[#64748B]">No missions match your filter.</p>
          </div>
        ) : (
          <div className="grid grid-cols-1 gap-5 md:grid-cols-2 xl:grid-cols-3">
          {filtered.map((mission) => {
            const mTowers = towers.filter((t) => t.mission_id === mission.id);
            const mScans = scans.filter((s) => s.mission_id === mission.id);
            const scannedIds = new Set(mScans.map((s) => s.tower_id));
            const scannedCount = mTowers.filter(
              (t) => scannedIds.has(t.tower_id) || t.status === 'COMPLETED'
            ).length;
            const locPct = mTowers.length ? Math.round((scannedCount / mTowers.length) * 100) : 0;
            const rfPct =
              mission.status === 'COMPLETED'
                ? 100
                : mScans.length > 0
                ? Math.min(96, Math.round((mScans.length / Math.max(1, mTowers.length * 4)) * 100))
                : 0;

            return (
              <button
                key={mission.id}
                onClick={() => onSelectMission(mission.id)}
                className="aero-float group flex flex-col overflow-hidden rounded-[24px] p-4 text-left transition-all duration-150 hover:-translate-y-0.5 hover:shadow-[0_14px_34px_rgba(15,23,42,0.11)]"
              >
                {/* Minimalist Trajectory Map Preview Thumbnail */}
                <div className="relative h-36 w-full overflow-hidden rounded-2xl bg-[#0F172A]">
                  <MiniTrajectorySvg towers={mTowers} status={mission.status} />
                  <span
                    className={`absolute left-3 top-3 inline-flex items-center gap-1.5 rounded-full px-2.5 py-1 text-[10.5px] font-bold ${
                      mission.status === 'RUNNING'
                        ? 'bg-[#D9F99D] text-[#0F172A]'
                        : mission.status === 'COMPLETED'
                        ? 'bg-[#BEF264] text-[#0F172A]'
                        : mission.status === 'PAUSED'
                        ? 'bg-[#FEF08A] text-[#713F12]'
                        : mission.status === 'STOPPED' || mission.status === 'ERROR'
                        ? 'bg-[#FECDD3] text-[#881337]'
                        : 'bg-white/90 text-[#0F172A]'
                    }`}
                  >
                    {mission.status}
                  </span>
                </div>

                {/* Card Copy */}
                <div className="mt-4 flex flex-1 flex-col">
                  <span className="font-mono text-[11px] font-medium text-[#64748B]">
                    ID #{mission.id} · Radius {mission.radius_m}m
                  </span>
                  <h2 className="mt-1 truncate text-[17px] font-bold tracking-tight text-[#0F172A] group-hover:text-[#0284C7] transition-colors">
                    {mission.name}
                  </h2>
                  <p className="mt-1 text-xs text-[#64748B]">
                    {mTowers.length} Towers · {mScans.length} Scans · Drone:{' '}
                    {mission.drone_name || 'Passive RF'}
                  </p>

                  {/* Two Slim Aero Tower Progress Bars */}
                  <div className="mt-4 space-y-2.5 border-t border-[#F1F5F9] pt-3.5">
                    <div>
                      <div className="mb-1 flex items-center justify-between text-[11px]">
                        <span className="font-medium text-[#64748B]">Locations Scanned</span>
                        <span className="font-mono font-semibold text-[#0F172A]">
                          {scannedCount}/{mTowers.length} · {locPct}%
                        </span>
                      </div>
                      <div className="h-1.5 w-full overflow-hidden rounded-full bg-[#E2E8F0]">
                        <div
                          className="h-full rounded-full bg-[#0EA5E9] transition-all"
                          style={{ width: `${locPct}%` }}
                        />
                      </div>
                    </div>

                    <div>
                      <div className="mb-1 flex items-center justify-between text-[11px]">
                        <span className="font-medium text-[#64748B]">RF Verified</span>
                        <span className="font-mono font-semibold text-[#0F172A]">{rfPct}%</span>
                      </div>
                      <div className="h-1.5 w-full overflow-hidden rounded-full bg-[#E2E8F0]">
                        <div
                          className="h-full rounded-full bg-[#84CC16] transition-all"
                          style={{ width: `${rfPct}%` }}
                        />
                      </div>
                    </div>
                  </div>
                </div>
              </button>
            );
          })}
          </div>
        )}
      </div>

      {/* Create New Mission Modal */}
      {modalOpen && (
        <div className="fixed inset-0 z-[700] flex items-center justify-center bg-[#0F172A]/25 p-4 backdrop-blur-[2px]">
          <div className="aero-float w-full max-w-md rounded-[24px] p-6">
            <div className="flex items-center justify-between">
              <h2 className="text-lg font-bold text-[#0F172A]">Create New Mission</h2>
              <button
                onClick={() => setModalOpen(false)}
                className="flex h-8 w-8 items-center justify-center rounded-full text-[#64748B] hover:bg-slate-100 hover:text-[#0F172A]"
                aria-label="Close modal"
              >
                <X className="h-4 w-4" />
              </button>
            </div>
            <p className="mt-1 text-xs text-[#64748B]">
              Define geofence trigger parameters for the Raspberry Pi Zero daemon.
            </p>

            <form onSubmit={handleSubmit} className="mt-5 flex flex-col gap-4">
              <div>
                <label className="mb-1 block text-xs font-semibold text-[#334155]">
                  Mission Name
                </label>
                <input
                  required
                  type="text"
                  value={name}
                  onChange={(e) => setName(e.target.value)}
                  placeholder="e.g. BEKASI-TIMUR-RING-004"
                  className="w-full rounded-xl border border-[#CBD5E1] px-3.5 py-2.5 text-sm text-[#0F172A] focus:border-[#0F172A] focus:outline-none"
                />
              </div>

              <div>
                <label className="mb-1 block text-xs font-semibold text-[#334155]">
                  Description
                </label>
                <textarea
                  rows={3}
                  value={description}
                  onChange={(e) => setDescription(e.target.value)}
                  placeholder="Target towers, altitude rings, or band sweep notes..."
                  className="w-full resize-none rounded-xl border border-[#CBD5E1] px-3.5 py-2.5 text-sm text-[#0F172A] focus:border-[#0F172A] focus:outline-none"
                />
              </div>

              <div>
                <label className="mb-1 block text-xs font-semibold text-[#334155]">
                  Geofence Trigger Radius (m)
                </label>
                <input
                  type="number"
                  min={5}
                  max={500}
                  value={radiusM}
                  onChange={(e) => setRadiusM(Number(e.target.value))}
                  className="w-full rounded-xl border border-[#CBD5E1] px-3.5 py-2.5 font-mono text-sm text-[#0F172A] focus:border-[#0F172A] focus:outline-none"
                />
              </div>

              <div className="mt-2 flex items-center justify-end gap-2">
                <button
                  type="button"
                  onClick={() => setModalOpen(false)}
                  className="rounded-full border border-[#E2E8F0] bg-white px-4 py-2 text-xs font-semibold text-[#475569] hover:bg-slate-50"
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  disabled={submitting}
                  className="rounded-full bg-[#0F172A] px-5 py-2 text-xs font-semibold text-white hover:bg-[#1E293B] disabled:opacity-60"
                >
                  {submitting ? 'Creating...' : 'Create Mission'}
                </button>
              </div>
            </form>
          </div>
        </div>
      )}
    </div>
  );
};

const MiniTrajectorySvg: React.FC<{ towers: Tower[]; status: MissionStatus }> = ({
  towers,
  status,
}) => {
  const accent =
    status === 'RUNNING' ? '#BEF264' : status === 'COMPLETED' ? '#38BDF8' : '#94A3B8';

  // Generate normalized node coordinates
  const pts =
    towers.length > 0
      ? (() => {
          const lats = towers.map((t) => t.lat);
          const lons = towers.map((t) => t.lon);
          const minLat = Math.min(...lats);
          const maxLat = Math.max(...lats);
          const minLon = Math.min(...lons);
          const maxLon = Math.max(...lons);
          return towers.map((t, i) => {
            const x =
              maxLon - minLon < 0.0001
                ? 80 + i * 70
                : 55 + ((t.lon - minLon) / (maxLon - minLon)) * 210;
            const y =
              maxLat - minLat < 0.0001
                ? 72
                : 110 - ((t.lat - minLat) / (maxLat - minLat)) * 68;
            return { x, y, id: t.tower_id };
          });
        })()
      : [
          { x: 90, y: 84, id: '1' },
          { x: 215, y: 58, id: '2' },
        ];

  const pathD = pts.map((p, i) => `${i === 0 ? 'M' : 'L'} ${p.x} ${p.y}`).join(' ');

  return (
    <svg viewBox="0 0 320 144" className="h-full w-full" aria-hidden="true">
      {/* Subtle blueprint grid */}
      {[28, 56, 84, 112].map((y) => (
        <line key={y} x1="0" y1={y} x2="320" y2={y} stroke="#1E293B" strokeWidth="0.8" />
      ))}
      {[40, 80, 120, 160, 200, 240, 280].map((x) => (
        <line key={x} x1={x} y1="0" x2={x} y2="144" stroke="#1E293B" strokeWidth="0.8" />
      ))}
      {/* Geofence rings */}
      {pts.map((p) => (
        <circle
          key={`ring-${p.id}`}
          cx={p.x}
          cy={p.y}
          r={20}
          fill={accent}
          fillOpacity={0.12}
          stroke={accent}
          strokeOpacity={0.45}
          strokeDasharray="3 3"
        />
      ))}
      {/* Trajectory path */}
      <path d={pathD} fill="none" stroke={accent} strokeWidth="2.2" strokeDasharray="5 5" />
      {/* Tower dots */}
      {pts.map((p) => (
        <g key={`dot-${p.id}`}>
          <circle cx={p.x} cy={p.y} r="6" fill="#0F172A" stroke={accent} strokeWidth="2.5" />
          <circle cx={p.x} cy={p.y} r="2" fill={accent} />
        </g>
      ))}
    </svg>
  );
};
