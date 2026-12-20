import React from 'react';
import { ScanRecord } from '../types/telemetry';
import { getOperatorColor } from '../utils/geo';

interface RfPreviewVisualProps {
  scans: ScanRecord[];
  currentBand: string;
  currentFreqMhz: number;
  altitudeM: number;
}

const BANDS = ['B1', 'B3', 'B5', 'B8', 'B40'];

/**
 * Pure telemetry visualization — ZERO hardcoded/fake signal curves, sectors, or dots.
 * Renders honest standby baselines when `scans` is empty and populates dynamically
 * from real SQLite ScanRecord measurements once decoded by cellular_discovery_d.
 */
export const RfPreviewVisual: React.FC<RfPreviewVisualProps> = ({
  scans,
  currentBand,
  currentFreqMhz,
  altitudeM,
}) => {
  const hasScans = scans.length > 0;
  const hasTunedFreq = currentFreqMhz > 0 && currentBand !== '-';

  // Compute real per-band counts and average RSRP (zero fallback height when count === 0)
  const bandStats = BANDS.map((band) => {
    const matches = scans.filter((s) => s.band === band);
    const avgRsrp = matches.length
      ? matches.reduce((sum, s) => sum + s.rsrp, 0) / matches.length
      : null;
    const strengthPct =
      avgRsrp !== null
        ? Math.max(8, Math.min(100, Math.round(((avgRsrp + 120) / 55) * 100)))
        : 0;
    return { band, count: matches.length, avgRsrp, strengthPct };
  });

  // Real RSRP history sparkline (only drawn when >= 2 real measurements exist)
  const sorted = [...scans].slice(0, 12).reverse();
  const points =
    sorted.length >= 2
      ? sorted.map((s, idx, arr) => {
          const x = 10 + (idx / Math.max(1, arr.length - 1)) * 160;
          const norm = Math.max(0, Math.min(1, (s.rsrp + 105) / 38));
          const y = 78 - norm * 52;
          return { x, y };
        })
      : [];

  const linePath = points
    .map((p, i) => `${i === 0 ? 'M' : 'L'} ${p.x.toFixed(1)} ${p.y.toFixed(1)}`)
    .join(' ');
  const areaPath =
    points.length >= 2
      ? `${linePath} L ${points[points.length - 1].x.toFixed(1)} 90 L ${points[0].x.toFixed(1)} 90 Z`
      : '';

  // Real detected operator colors derived strictly from actual ScanRecord rows
  const detectedOpColors = Array.from(
    new Map(
      scans.map((s) => [`${s.mcc}-${s.mnc}`, getOperatorColor(s.mno, `${s.mcc}-${s.mnc}`)])
    ).values()
  ).slice(0, 6);

  return (
    <div className="grid grid-cols-12 gap-2">
      {/* Main Dark Spectrum / RSRP Panel */}
      <div className="relative col-span-8 h-[116px] overflow-hidden rounded-xl bg-[#0B1220] p-2">
        <div className="flex items-center justify-between">
          <span className="font-mono text-[8.5px] font-medium tracking-wider text-slate-400">
            {hasTunedFreq
              ? `RF SPECTRUM · ${currentBand} ${currentFreqMhz.toFixed(1)} MHz`
              : 'RF SPECTRUM · STANDBY'}
          </span>
        </div>

        <svg viewBox="0 0 180 96" className="mt-0.5 h-[84px] w-full" aria-label="RF Signal Spectrum">
          <defs>
            <linearGradient id="rfAreaGrad" x1="0" y1="0" x2="0" y2="1">
              <stop offset="0%" stopColor="#BEF264" stopOpacity="0.45" />
              <stop offset="100%" stopColor="#BEF264" stopOpacity="0.02" />
            </linearGradient>
          </defs>
          {/* Reference grid */}
          {[22, 44, 66, 88].map((y) => (
            <line
              key={y}
              x1="8"
              y1={y}
              x2="172"
              y2={y}
              stroke="#1E293B"
              strokeWidth="0.6"
              strokeDasharray="2 3"
            />
          ))}
          {[36, 72, 108, 144].map((x) => (
            <line key={x} x1={x} y1="14" x2={x} y2="90" stroke="#1E293B" strokeWidth="0.5" />
          ))}

          {!hasScans ? (
            <>
              <line x1="8" y1="88" x2="172" y2="88" stroke="#334155" strokeWidth="1" />
              <text
                x="90"
                y="49"
                textAnchor="middle"
                fill="#64748B"
                fontSize="8.5"
                fontFamily="JetBrains Mono, monospace"
              >
                NO RF SCANS YET
              </text>
              <text
                x="90"
                y="62"
                textAnchor="middle"
                fill="#475569"
                fontSize="6.5"
                fontFamily="JetBrains Mono, monospace"
              >
                Waiting for RTL-SDR V3
              </text>
            </>
          ) : (
            <>
              {/* Real band average RSRP bars */}
              {bandStats.map((b, i) => {
                if (b.count === 0) return null;
                const cx = 24 + i * 33;
                const h = Math.max(6, (b.strengthPct / 100) * 56);
                const active = b.band === currentBand;
                return (
                  <rect
                    key={b.band}
                    x={cx - 8}
                    y={90 - h}
                    width={16}
                    height={h}
                    rx={3}
                    fill={active ? '#BEF264' : '#334155'}
                    fillOpacity={active ? 0.85 : 0.7}
                  />
                );
              })}

              {/* Real RSRP trajectory line */}
              {points.length >= 2 && (
                <>
                  <path d={areaPath} fill="url(#rfAreaGrad)" />
                  <path
                    d={linePath}
                    fill="none"
                    stroke="#D9F99D"
                    strokeWidth="1.8"
                    strokeLinecap="round"
                    strokeLinejoin="round"
                  />
                  {points.map((p, i) => (
                    <circle key={i} cx={p.x} cy={p.y} r="2" fill="#BEF264" />
                  ))}
                </>
              )}
              {points.length === 0 && sorted.length === 1 && (
                <circle
                  cx={90}
                  cy={78 - Math.max(0, Math.min(1, (sorted[0].rsrp + 105) / 38)) * 52}
                  r="3.2"
                  fill="#BEF264"
                />
              )}
            </>
          )}
        </svg>

        <span className="absolute bottom-1.5 left-1.5 rounded-md bg-white/95 px-2 py-0.5 text-[9px] font-semibold text-[#0F172A] shadow-sm">
          Alt {altitudeM.toFixed(1)}m
        </span>
      </div>

      {/* Right Column: 3 Stacked Dark Mini-Visuals (Strictly Real Data) */}
      <div className="col-span-4 flex flex-col gap-1.5">
        {/* Mini 1: Detected Operator Bearing / Sector Radar */}
        <div className="flex h-[35px] items-center justify-center rounded-lg bg-[#0B1220] px-2">
          <svg viewBox="0 0 80 34" className="h-full w-full" aria-label="Detected sector radar">
            <circle cx="40" cy="17" r="13" fill="none" stroke="#334155" strokeWidth="0.8" />
            <circle cx="40" cy="17" r="8" fill="none" stroke="#1E293B" strokeWidth="0.7" />
            {detectedOpColors.map((color, idx) => {
              const total = Math.max(1, detectedOpColors.length);
              const startDeg = (idx * 360) / total - 90;
              const endDeg = startDeg + Math.min(100, 360 / total - 8);
              const rad = (deg: number) => (deg * Math.PI) / 180;
              const r = 12.5;
              const x1 = 40 + r * Math.cos(rad(startDeg));
              const y1 = 17 + r * Math.sin(rad(startDeg));
              const x2 = 40 + r * Math.cos(rad(endDeg));
              const y2 = 17 + r * Math.sin(rad(endDeg));
              return (
                <path
                  key={`${color}-${idx}`}
                  d={`M40,17 L${x1.toFixed(1)},${y1.toFixed(1)} A${r},${r} 0 0,1 ${x2.toFixed(1)},${y2.toFixed(1)} Z`}
                  fill={color}
                  fillOpacity="0.68"
                />
              );
            })}
            <circle cx="40" cy="17" r="2" fill={hasScans ? '#BEF264' : '#475569'} />
          </svg>
        </div>

        {/* Mini 2: Real LTE Band Occupancy */}
        <div className="flex h-[36px] items-end justify-between gap-1 rounded-lg bg-[#0B1220] px-2 pb-1 pt-1.5">
          {bandStats.map((b) => (
            <div key={b.band} className="flex flex-1 flex-col items-center gap-0.5">
              <div className="flex h-[16px] w-full items-end">
                <div
                  className="w-full rounded-[2px]"
                  style={{
                    height: b.count > 0 ? `${b.strengthPct}%` : '2px',
                    backgroundColor:
                      b.count === 0 ? '#334155' : b.band === currentBand ? '#BEF264' : '#38BDF8',
                    opacity: b.count > 0 ? 0.95 : 0.6,
                  }}
                />
              </div>
              <span className="font-mono text-[6px] leading-none text-slate-400">{b.band}</span>
            </div>
          ))}
        </div>

        {/* Mini 3: Real Detected Operator Indicators */}
        <div className="flex h-[33px] items-center justify-center gap-1.5 rounded-lg bg-[#0B1220] px-2">
          {detectedOpColors.length > 0 ? (
            detectedOpColors.map((color, idx) => (
              <span
                key={idx}
                className="h-2.5 w-2.5 rounded-full"
                style={{
                  backgroundColor: color,
                  boxShadow: `0 0 0 2px ${color}33`,
                }}
              />
            ))
          ) : (
            <span className="font-mono text-[7px] tracking-wide text-slate-500">0 DETECTED</span>
          )}
        </div>
      </div>
    </div>
  );
};
