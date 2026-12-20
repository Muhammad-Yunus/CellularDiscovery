import React from 'react';
import { ScanRecord } from '../types/telemetry';

interface RfPreviewVisualProps {
  scans: ScanRecord[];
  currentBand: string;
  currentFreqMhz: number;
  altitudeM: number;
}

const BANDS = ['B1', 'B3', 'B5', 'B8', 'B40'];

/**
 * Matches the sleek dark main preview + 3 stacked dark mini-cards inside the
 * Aero Tower floating detail card, adapted for Passive RF spectrum & altitude telemetry.
 */
export const RfPreviewVisual: React.FC<RfPreviewVisualProps> = ({
  scans,
  currentBand,
  currentFreqMhz,
  altitudeM,
}) => {
  // Compute band counts and average RSRP
  const bandStats = BANDS.map((band) => {
    const matches = scans.filter((s) => s.band === band);
    const avgRsrp = matches.length
      ? matches.reduce((sum, s) => sum + s.rsrp, 0) / matches.length
      : -110;
    const strengthPct = Math.max(12, Math.min(100, Math.round(((avgRsrp + 120) / 55) * 100)));
    return { band, count: matches.length, avgRsrp, strengthPct };
  });

  // Build smooth SVG sparkline for RSRP history
  const sorted = [...scans].slice(0, 12).reverse();
  const points = (sorted.length > 1 ? sorted : [
    { rsrp: -89 }, { rsrp: -86 }, { rsrp: -83 }, { rsrp: -80 }, { rsrp: -78 }, { rsrp: -81 },
  ]).map((s, idx, arr) => {
    const x = 10 + (idx / Math.max(1, arr.length - 1)) * 160;
    const norm = Math.max(0, Math.min(1, (s.rsrp + 105) / 38));
    const y = 78 - norm * 52;
    return { x, y };
  });
  const linePath = points
    .map((p, i) => `${i === 0 ? 'M' : 'L'} ${p.x.toFixed(1)} ${p.y.toFixed(1)}`)
    .join(' ');
  const areaPath = `${linePath} L ${points[points.length - 1].x.toFixed(1)} 90 L ${points[0].x.toFixed(1)} 90 Z`;

  return (
    <div className="grid grid-cols-12 gap-2">
      {/* Main Dark Spectrum / Waterfall Panel */}
      <div className="relative col-span-8 h-[116px] overflow-hidden rounded-xl bg-[#0B1220] p-2">
        <div className="flex items-center justify-between">
          <span className="font-mono text-[8.5px] font-medium tracking-wider text-slate-400">
            RF SPECTRUM · {currentBand} {currentFreqMhz.toFixed(1)} MHz
          </span>
        </div>

        <svg viewBox="0 0 180 96" className="mt-0.5 h-[84px] w-full" aria-label="RF Signal Spectrum">
          <defs>
            <linearGradient id="rfAreaGrad" x1="0" y1="0" x2="0" y2="1">
              <stop offset="0%" stopColor="#BEF264" stopOpacity="0.45" />
              <stop offset="100%" stopColor="#BEF264" stopOpacity="0.02" />
            </linearGradient>
          </defs>
          {/* Subtle telemetry grid */}
          {[22, 44, 66, 88].map((y) => (
            <line key={y} x1="8" y1={y} x2="172" y2={y} stroke="#1E293B" strokeWidth="0.6" strokeDasharray="2 3" />
          ))}
          {[36, 72, 108, 144].map((x) => (
            <line key={x} x1={x} y1="14" x2={x} y2="90" stroke="#1E293B" strokeWidth="0.5" />
          ))}
          {/* Spectrum waterfall peaks */}
          {bandStats.map((b, i) => {
            const cx = 24 + i * 33;
            const h = Math.max(8, (b.strengthPct / 100) * 56);
            const active = b.band === currentBand;
            return (
              <g key={b.band}>
                <rect
                  x={cx - 8}
                  y={90 - h}
                  width={16}
                  height={h}
                  rx={3}
                  fill={active ? '#BEF264' : '#334155'}
                  fillOpacity={active ? 0.85 : 0.65}
                />
              </g>
            );
          })}
          {/* RSRP trajectory line */}
          <path d={areaPath} fill="url(#rfAreaGrad)" />
          <path d={linePath} fill="none" stroke="#D9F99D" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round" />
          {points.map((p, i) => (
            <circle key={i} cx={p.x} cy={p.y} r="2" fill="#BEF264" />
          ))}
        </svg>

        <span className="absolute bottom-1.5 left-1.5 rounded-md bg-white/95 px-2 py-0.5 text-[9px] font-semibold text-[#0F172A] shadow-sm">
          Alt {altitudeM.toFixed(1)}m
        </span>
      </div>

      {/* Right Column: 3 Stacked Dark Mini-Visuals */}
      <div className="col-span-4 flex flex-col gap-1.5">
        {/* Mini 1: Polar Sector Coverage */}
        <div className="flex h-[35px] items-center justify-center rounded-lg bg-[#0B1220] px-2">
          <svg viewBox="0 0 80 34" className="h-full w-full" aria-label="Sector polar chart">
            <circle cx="40" cy="17" r="13" fill="none" stroke="#334155" strokeWidth="0.8" />
            <circle cx="40" cy="17" r="8" fill="none" stroke="#1E293B" strokeWidth="0.7" />
            <path d="M40,17 L30,7 A14,14 0 0,1 50,7 Z" fill="#EF4444" fillOpacity="0.6" />
            <path d="M40,17 L52,13 A14,14 0 0,1 48,29 Z" fill="#F59E0B" fillOpacity="0.6" />
            <path d="M40,17 L34,29 A14,14 0 0,1 27,15 Z" fill="#0EA5E9" fillOpacity="0.6" />
            <circle cx="40" cy="17" r="2.2" fill="#BEF264" />
          </svg>
        </div>

        {/* Mini 2: LTE Band Occupancy */}
        <div className="flex h-[36px] items-end justify-between gap-1 rounded-lg bg-[#0B1220] px-2 pb-1 pt-1.5">
          {bandStats.map((b) => (
            <div key={b.band} className="flex flex-1 flex-col items-center gap-0.5">
              <div className="flex h-[16px] w-full items-end">
                <div
                  className="w-full rounded-[2px]"
                  style={{
                    height: `${Math.max(20, b.strengthPct)}%`,
                    backgroundColor: b.band === currentBand ? '#BEF264' : '#38BDF8',
                    opacity: b.count > 0 ? 0.95 : 0.35,
                  }}
                />
              </div>
              <span className="font-mono text-[6px] leading-none text-slate-400">{b.band}</span>
            </div>
          ))}
        </div>

        {/* Mini 3: Operator Detection Pulses */}
        <div className="flex h-[33px] items-center justify-center gap-1.5 rounded-lg bg-[#0B1220] px-2">
          {['#EF4444', '#F59E0B', '#0EA5E9', '#8B5CF6', '#BEF264'].map((color, idx) => (
            <span
              key={idx}
              className="h-2.5 w-2.5 rounded-full"
              style={{
                backgroundColor: color,
                boxShadow: `0 0 0 2px ${color}33`,
              }}
            />
          ))}
        </div>
      </div>
    </div>
  );
};
