import React, { useMemo, useState } from 'react';
import { ArrowLeft, Download, Search, X } from 'lucide-react';
import { OperatorLogo } from '../components/OperatorLogo';
import { Mission, RATType, ScanRecord, Tower } from '../types/telemetry';
import { formatCoord, formatRatLabel, formatUtcTime } from '../utils/geo';

interface ScanHistoryPageProps {
  scans: ScanRecord[];
  missions: Mission[];
  towers: Tower[];
  onBack: () => void;
}

const RAT_FILTERS: { id: RATType | 'ALL'; label: string }[] = [
  { id: 'ALL', label: 'All' },
  { id: 'LTE', label: '4G LTE' },
  { id: 'NR', label: '5G NR' },
];

export const ScanHistoryPage: React.FC<ScanHistoryPageProps> = ({
  scans,
  missions,
  towers,
  onBack,
}) => {
  const [search, setSearch] = useState('');
  const [ratFilter, setRatFilter] = useState<RATType | 'ALL'>('ALL');
  const [missionFilter, setMissionFilter] = useState<string>('all');
  const [towerFilter, setTowerFilter] = useState<string>('all');
  const [dateRange, setDateRange] = useState<'all' | '24h' | '7d' | '30d'>('all');
  const [selectedScan, setSelectedScan] = useState<ScanRecord | null>(null);

  const missionMap = useMemo(() => {
    const map = new Map<number, Mission>();
    missions.forEach((m) => map.set(m.id, m));
    return map;
  }, [missions]);

  const availableTowers = useMemo(() => {
    if (missionFilter === 'all') return towers;
    return towers.filter((t) => String(t.mission_id) === missionFilter);
  }, [towers, missionFilter]);

  const filteredScans = useMemo(() => {
    const q = search.trim().toLowerCase();
    const refNow = new Date('2026-12-19T12:00:00Z').getTime();

    return scans
      .filter((s) => {
        if (ratFilter !== 'ALL' && s.rat !== ratFilter) return false;
        if (missionFilter !== 'all' && String(s.mission_id) !== missionFilter) return false;
        if (towerFilter !== 'all' && s.tower_id !== towerFilter) return false;
        if (dateRange !== 'all') {
          const maxAge =
            dateRange === '24h'
              ? 24 * 3600 * 1000
              : dateRange === '7d'
              ? 7 * 24 * 3600 * 1000
              : 30 * 24 * 3600 * 1000;
          if (refNow - new Date(s.timestamp_utc).getTime() > maxAge) return false;
        }
        if (q) {
          const hay = `${s.mno} ${s.mcc}-${s.mnc} ${s.tower_id} ${s.cell_id} ${s.band} ${s.rat} ${s.earfcn}`.toLowerCase();
          if (!hay.includes(q)) return false;
        }
        return true;
      })
      .sort((a, b) => new Date(b.timestamp_utc).getTime() - new Date(a.timestamp_utc).getTime());
  }, [scans, ratFilter, missionFilter, towerFilter, dateRange, search]);

  const exportCsv = () => {
    const headers = [
      'timestamp_utc',
      'mission_id',
      'tower_id',
      'mno',
      'mcc',
      'mnc',
      'rat',
      'band',
      'freq_mhz',
      'earfcn',
      'pci',
      'cell_id',
      'rsrp',
      'rsrq',
      'rssi',
      'snr',
      'lat',
      'lon',
      'altitude_m',
      'distance_to_tower_m',
    ];
    const lines = [
      headers.join(','),
      ...filteredScans.map((r) =>
        headers.map((h) => JSON.stringify(r[h as keyof ScanRecord] ?? '')).join(',')
      ),
    ];
    downloadFile('cellular_discovery_scans.csv', lines.join('\n'), 'text/csv;charset=utf-8;');
  };

  const exportGeoJson = () => {
    const fc = {
      type: 'FeatureCollection',
      features: filteredScans.map((r) => ({
        type: 'Feature',
        geometry: { type: 'Point', coordinates: [r.lon, r.lat, r.altitude_m] },
        properties: { ...r },
      })),
    };
    downloadFile(
      'cellular_discovery_scans.geojson',
      JSON.stringify(fc, null, 2),
      'application/geo+json'
    );
  };

  return (
    <div className="mx-auto flex h-full min-h-0 w-full max-w-[1400px] flex-col gap-4">
      {/* Header Row */}
      <div className="flex shrink-0 flex-col justify-between gap-4 lg:flex-row lg:items-center">
        <div className="flex items-start gap-3.5">
          <button
            onClick={onBack}
            className="aero-float mt-0.5 flex h-10 w-10 shrink-0 items-center justify-center rounded-full text-[#0F172A] transition-transform hover:scale-105"
            aria-label="Back to Dashboard"
          >
            <ArrowLeft className="h-4 w-4" />
          </button>
          <div>
            <h1 className="text-[26px] font-bold tracking-tight text-[#0F172A]">Scan History</h1>
            <p className="mt-0.5 text-sm text-[#64748B]">
              Explore, filter, and review all collected Passive RF scan measurements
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
              placeholder="Search operator, MCC, MNC, Cell ID..."
              className="w-56 bg-transparent text-xs font-medium text-[#0F172A] placeholder:text-[#94A3B8] focus:outline-none sm:w-64"
            />
          </div>
          <button
            onClick={exportCsv}
            className="inline-flex items-center gap-1.5 rounded-full bg-[#0F172A] px-4 py-2.5 text-xs font-semibold text-white transition-colors hover:bg-[#1E293B] whitespace-nowrap"
          >
            <Download className="h-3.5 w-3.5" />
            Export CSV
          </button>
          <button
            onClick={exportGeoJson}
            className="inline-flex items-center gap-1.5 rounded-full bg-[#0F172A] px-4 py-2.5 text-xs font-semibold text-white transition-colors hover:bg-[#1E293B] whitespace-nowrap"
          >
            <Download className="h-3.5 w-3.5" />
            Export GeoJSON
          </button>
        </div>
      </div>

      {/* Filter Row — Clean Rounded Pills (Locked in Viewport) */}
      <div className="flex shrink-0 flex-wrap items-center justify-between gap-3">
        <div className="flex flex-wrap items-center gap-2">
          {RAT_FILTERS.map((rat) => {
            const active = ratFilter === rat.id;
            return (
              <button
                key={rat.id}
                onClick={() => setRatFilter(rat.id)}
                className={`rounded-full px-4 py-1.5 text-xs font-semibold transition-colors whitespace-nowrap ${
                  active
                    ? 'bg-[#BEF264] text-[#0F172A] shadow-sm'
                    : 'bg-white text-[#475569] border border-[#E2E8F0] hover:bg-slate-50 hover:text-[#0F172A]'
                }`}
              >
                {rat.label}
              </button>
            );
          })}
        </div>

        <div className="flex flex-wrap items-center gap-2">
          <select
            value={missionFilter}
            onChange={(e) => {
              setMissionFilter(e.target.value);
              setTowerFilter('all');
            }}
            className="rounded-full border border-[#E2E8F0] bg-white px-3.5 py-1.5 text-xs font-medium text-[#334155] focus:outline-none"
          >
            <option value="all">All Missions</option>
            {missions.map((m) => (
              <option key={m.id} value={String(m.id)}>
                #{m.id} {m.name}
              </option>
            ))}
          </select>

          <select
            value={towerFilter}
            onChange={(e) => setTowerFilter(e.target.value)}
            className="rounded-full border border-[#E2E8F0] bg-white px-3.5 py-1.5 text-xs font-medium text-[#334155] focus:outline-none"
          >
            <option value="all">All Towers</option>
            {availableTowers.map((t) => (
              <option key={t.id} value={t.tower_id}>
                {t.tower_id} — {t.tower_name}
              </option>
            ))}
          </select>

          <select
            value={dateRange}
            onChange={(e) => setDateRange(e.target.value as 'all' | '24h' | '7d' | '30d')}
            className="rounded-full border border-[#E2E8F0] bg-white px-3.5 py-1.5 text-xs font-medium text-[#334155] focus:outline-none"
          >
            <option value="all">All Time</option>
            <option value="24h">Last 24 Hours</option>
            <option value="7d">Last 7 Days</option>
            <option value="30d">Last 30 Days</option>
          </select>
        </div>
      </div>

      {/* Borderless Data Table Inside Soft White Surface Card — Only Rows Scroll */}
      <div className="aero-float flex min-h-0 flex-1 flex-col overflow-hidden rounded-[24px]">
        <div className="min-h-0 flex-1 overflow-auto">
          <table className="w-full min-w-[1160px] border-collapse text-left">
            <thead className="sticky top-0 z-10 bg-[#F8FAFC] shadow-[0_1px_0_#E2E8F0]">
              <tr className="text-[11px] font-semibold text-[#64748B]">
                <th className="px-5 py-3.5 whitespace-nowrap">Timestamp (UTC)</th>
                <th className="px-4 py-3.5 whitespace-nowrap">Mission</th>
                <th className="px-4 py-3.5 whitespace-nowrap">Tower ID</th>
                <th className="px-4 py-3.5 whitespace-nowrap">MNO (MCC-MNC)</th>
                <th className="px-4 py-3.5 whitespace-nowrap">RAT / Band / Freq</th>
                <th className="px-4 py-3.5 text-right whitespace-nowrap">RSRP / RSRQ</th>
                <th className="px-4 py-3.5 whitespace-nowrap">Lat / Lon</th>
                <th className="px-4 py-3.5 text-right whitespace-nowrap">Altitude (m)</th>
                <th className="px-5 py-3.5 text-right whitespace-nowrap">Dist to Tower (m)</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-[#F1F5F9] text-xs">
              {filteredScans.length === 0 ? (
                <tr>
                  <td colSpan={9} className="px-5 py-12 text-center text-sm text-[#64748B]">
                    No scan measurements match the current filters.
                  </td>
                </tr>
              ) : (
                filteredScans.map((row) => {
                  const mName = missionMap.get(row.mission_id)?.name ?? `Mission #${row.mission_id}`;
                  return (
                    <tr
                      key={row.id}
                      onClick={() => setSelectedScan(row)}
                      className="cursor-pointer transition-colors hover:bg-[#F8FAFC]"
                    >
                      <td className="px-5 py-3.5 font-mono-tabular text-[11px] text-[#334155] whitespace-nowrap">
                        {formatUtcTime(row.timestamp_utc)}
                      </td>
                      <td className="px-4 py-3.5 max-w-[180px] truncate font-medium text-[#0F172A]">
                        {mName}
                      </td>
                      <td className="px-4 py-3.5 font-mono text-[11px] font-semibold text-[#0F172A] whitespace-nowrap">
                        {row.tower_id}
                      </td>
                      <td className="px-4 py-3.5 whitespace-nowrap">
                        <div className="flex items-center gap-2">
                          <OperatorLogo
                            name={row.mno}
                            mccMnc={`${row.mcc}-${row.mnc}`}
                            size="xs"
                          />
                          <span className="font-semibold text-[#0F172A]">{row.mno}</span>
                          <span className="font-mono text-[10.5px] text-[#64748B]">
                            {row.mcc}-{row.mnc}
                          </span>
                        </div>
                      </td>
                      <td className="px-4 py-3.5 font-mono-tabular text-[11px] text-[#334155] whitespace-nowrap">
                        <span className="font-semibold text-[#0F172A]">
                          {formatRatLabel(row.rat)}
                        </span>{' '}
                        · {row.band} · {row.freq_mhz.toFixed(1)} MHz
                      </td>
                      <td className="px-4 py-3.5 text-right font-mono-tabular text-[11px] whitespace-nowrap">
                        <span className="font-semibold text-[#0F172A]">
                          {row.rsrp.toFixed(1)} dBm
                        </span>{' '}
                        <span className="text-[#64748B]">/ {row.rsrq.toFixed(1)} dB</span>
                      </td>
                      <td className="px-4 py-3.5 font-mono-tabular text-[11px] text-[#475569] whitespace-nowrap">
                        {formatCoord(row.lat)}, {formatCoord(row.lon)}
                      </td>
                      <td className="px-4 py-3.5 text-right font-mono-tabular text-[11px] text-[#334155]">
                        {row.altitude_m.toFixed(1)}
                      </td>
                      <td className="px-5 py-3.5 text-right font-mono-tabular text-[11px] font-semibold text-[#0F172A]">
                        {row.distance_to_tower_m.toFixed(1)}
                      </td>
                    </tr>
                  );
                })
              )}
            </tbody>
          </table>
        </div>
        <div className="flex shrink-0 items-center justify-between border-t border-[#F1F5F9] bg-white px-5 py-3 text-[11px] text-[#64748B]">
          <span>
            Showing <strong className="font-semibold text-[#0F172A]">{filteredScans.length}</strong>{' '}
            of {scans.length} records
          </span>
          <span className="font-mono">Click any row to inspect decoded MIB/SIB1 details</span>
        </div>
      </div>

      {/* Right-Side Measurement Detail Drawer */}
      {selectedScan && (
        <div className="fixed inset-0 z-[700] flex justify-end bg-[#0F172A]/20 backdrop-blur-[2px]">
          <div className="flex h-full w-full max-w-md flex-col bg-white shadow-2xl">
            <div className="flex items-center justify-between border-b border-[#E2E8F0] px-6 py-4">
              <div>
                <h2 className="text-base font-bold text-[#0F172A]">RF Measurement #{selectedScan.id}</h2>
                <p className="font-mono text-[11px] text-[#64748B]">
                  {formatUtcTime(selectedScan.timestamp_utc)}
                </p>
              </div>
              <button
                onClick={() => setSelectedScan(null)}
                className="flex h-8 w-8 items-center justify-center rounded-full text-[#64748B] hover:bg-slate-100 hover:text-[#0F172A]"
                aria-label="Close drawer"
              >
                <X className="h-4 w-4" />
              </button>
            </div>

            <div className="flex-1 overflow-y-auto p-6">
              <div className="mb-5 flex items-center gap-3">
                <OperatorLogo
                  name={selectedScan.mno}
                  mccMnc={`${selectedScan.mcc}-${selectedScan.mnc}`}
                  size="md"
                />
                <div className="min-w-0">
                  <div className="text-lg font-bold leading-tight text-[#0F172A]">
                    {selectedScan.mno}
                  </div>
                  <div className="font-mono text-xs text-[#64748B]">
                    {selectedScan.mcc}-{selectedScan.mnc}
                  </div>
                </div>
              </div>

              <div className="grid grid-cols-2 gap-3 rounded-2xl bg-[#F8FAFC] p-4">
                <DrawerField label="Tower ID" value={selectedScan.tower_id} />
                <DrawerField
                  label="RAT / Band"
                  value={`${formatRatLabel(selectedScan.rat)} · ${selectedScan.band}`}
                />
                <DrawerField label="DL Frequency" value={`${selectedScan.freq_mhz.toFixed(1)} MHz`} />
                <DrawerField label="EARFCN" value={String(selectedScan.earfcn)} />
                <DrawerField label="PCI" value={String(selectedScan.pci)} />
                <DrawerField label="Cell ID" value={selectedScan.cell_id} />
                <DrawerField label="RSRP" value={`${selectedScan.rsrp.toFixed(1)} dBm`} />
                <DrawerField label="RSRQ" value={`${selectedScan.rsrq.toFixed(1)} dB`} />
                <DrawerField label="RSSI" value={`${selectedScan.rssi.toFixed(1)} dBm`} />
                <DrawerField label="SNR" value={`${selectedScan.snr.toFixed(1)} dB`} />
              </div>

              <h3 className="mt-6 mb-2.5 text-xs font-semibold text-[#64748B]">
                Synchronized u-blox NEO-M8N Tag
              </h3>
              <div className="grid grid-cols-2 gap-3 rounded-2xl border border-[#E2E8F0] p-4">
                <DrawerField label="Latitude" value={formatCoord(selectedScan.lat, 6)} />
                <DrawerField label="Longitude" value={formatCoord(selectedScan.lon, 6)} />
                <DrawerField label="Altitude MSL" value={`${selectedScan.altitude_m.toFixed(1)} m`} />
                <DrawerField
                  label="Dist to Tower"
                  value={`${selectedScan.distance_to_tower_m.toFixed(1)} m`}
                />
              </div>
            </div>
          </div>
        </div>
      )}
    </div>
  );
};

const DrawerField: React.FC<{ label: string; value: string }> = ({ label, value }) => (
  <div>
    <div className="text-[10.5px] font-medium text-[#64748B]">{label}</div>
    <div className="mt-0.5 font-mono text-xs font-semibold text-[#0F172A]">{value}</div>
  </div>
);

function downloadFile(filename: string, content: string, mimeType: string) {
  const blob = new Blob([content], { type: mimeType });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  a.click();
  URL.revokeObjectURL(url);
}
