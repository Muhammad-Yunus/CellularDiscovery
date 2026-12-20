import React, { useState } from 'react';
import {
  Clock,
  Cpu,
  LayoutGrid,
  Network,
  Rocket,
  Search,
  Settings,
  X,
} from 'lucide-react';
import { AppPage, SystemStatus } from '../types/telemetry';

interface FloatingShellProps {
  currentPage: AppPage;
  onNavigate: (page: AppPage) => void;
  onBack?: () => void;
  showBackButton?: boolean;
  hasInlineSearch?: boolean;
  globalSearch?: string;
  onGlobalSearchChange?: (val: string) => void;
  status: SystemStatus;
  summaryMetrics: {
    totalTowers: number;
    totalScans: number;
    activeOperators: number;
  };
  children: React.ReactNode;
}

const NOTCH_BG = '#F8FAFC';

const NAV_ITEMS: { id: AppPage; label: string; icon: React.ComponentType<{ className?: string; strokeWidth?: number }> }[] = [
  { id: 'home', label: 'GIS Dashboard', icon: LayoutGrid },
  { id: 'history', label: 'Scan History', icon: Clock },
  { id: 'missions', label: 'Missions', icon: Rocket },
  { id: 'registry', label: 'Operators & Bands', icon: Network },
  { id: 'device', label: 'Device Monitoring', icon: Cpu },
];

/**
 * Pixel-faithful Aero Tower notch/cutout architecture:
 * - Thin `#F8FAFC` outer bezel framing a `rounded-[24px]` viewport
 * - Top-Right capsule (`Search | Settings | RF`) sits inside a carved `#F8FAFC` cutout tab
 *   with smooth concave inverted-radius SVG corner fillets
 * - Left Vertical Icon Dock sits inside a carved `#F8FAFC` cutout tab
 *   attached flush to the left edge with smooth concave SVG corner fillets
 */
export const FloatingShell: React.FC<FloatingShellProps> = ({
  currentPage,
  onNavigate,
  hasInlineSearch = false,
  globalSearch = '',
  onGlobalSearchChange,
  status,
  summaryMetrics,
  children,
}) => {
  const [searchOpen, setSearchOpen] = useState(false);
  const isHome = currentPage === 'home';

  const isNavActive = (id: AppPage) => {
    if (id === 'missions' && currentPage === 'mission-detail') return true;
    return currentPage === id;
  };

  return (
    <div className="h-screen w-screen overflow-hidden bg-[#F8FAFC] p-2.5 text-[#0F172A] md:p-3">
      {/* Inner Rounded Viewport Frame */}
      <div className="relative h-full w-full overflow-hidden rounded-[24px] bg-[#EAF2F8]">
        {/* Page Content */}
        <main
          className={
            isHome
              ? 'h-full w-full'
              : currentPage === 'history' ||
                currentPage === 'missions' ||
                currentPage === 'registry'
              ? 'aero-subpage-canvas flex h-full w-full flex-col overflow-hidden pt-20 pb-5 pl-[78px] pr-5 md:pl-[92px] md:pr-8'
              : 'aero-subpage-canvas h-full w-full overflow-y-auto pt-20 pb-10 pl-[78px] pr-5 md:pl-[92px] md:pr-8'
          }
        >
          {children}
        </main>

        {/* Soft Feathered Top Scrim on Home for effortless brand legibility */}
        {isHome && (
          <div
            className="pointer-events-none absolute inset-x-0 top-0 z-[440] h-20"
            style={{
              background:
                'linear-gradient(180deg, rgba(248,250,252,0.72) 0%, rgba(248,250,252,0.18) 58%, rgba(248,250,252,0) 100%)',
            }}
            aria-hidden="true"
          />
        )}

        {/* Top-Left Brand Mark */}
        <div className="pointer-events-auto absolute left-4 top-3.5 z-[500] md:left-5 md:top-4">
          <button
            onClick={() => onNavigate('home')}
            className="flex items-center gap-1 text-left transition-opacity hover:opacity-80"
            aria-label="Go to Cellular Discovery Home"
          >
            <span className="text-[19px] font-extrabold tracking-tight text-[#0F172A] whitespace-nowrap">
              Cellular
            </span>
            <span className="text-[19px] font-extrabold tracking-tight text-[#84CC16] whitespace-nowrap">
              Discovery
            </span>
          </button>
        </div>

        {/* Top-Center 5-Column Frosted Glass Summary Metrics Pill (Home ONLY) */}
        {isHome && (
          <div className="pointer-events-auto aero-glass absolute left-1/2 top-3 z-[500] hidden -translate-x-1/2 items-center rounded-[18px] px-2.5 py-2 md:flex lg:px-4">
            <MetricCell label="Total Towers" value={String(summaryMetrics.totalTowers)} />
            <Divider />
            <MetricCell label="Total Scans" value={String(summaryMetrics.totalScans)} />
            <Divider />
            <MetricCell label="Active Operators" value={String(summaryMetrics.activeOperators)} />
            <Divider />
            <MetricCell
              label="GPS Fix"
              value={`${status.gps.fix_type} · ${status.gps.satellites} SAT`}
              mono
            />
            <Divider />
            <MetricCell
              label="RTL-SDR"
              value={status.sdr.connected ? 'OK' : 'OFF'}
              accent={status.sdr.connected ? 'sky' : 'rose'}
            />
          </div>
        )}

        {/* Top-Right Carved Cutout Tab with Concave Inverted-Radius Fillets (Exact image_b9014939.png) */}
        <div
          className="pointer-events-auto absolute right-0 top-0 z-[500] rounded-bl-[28px] pb-2 pl-2.5 pt-1.5 pr-1.5"
          style={{ backgroundColor: NOTCH_BG }}
        >
          {/* Concave Left Fillet (meets top edge of map) */}
          <svg
            width="22"
            height="22"
            viewBox="0 0 22 22"
            className="pointer-events-none absolute -left-[22px] top-0"
            aria-hidden="true"
          >
            <path d="M0,0 L22,0 L22,22 A22,22 0 0 0 0,0 Z" fill={NOTCH_BG} />
          </svg>

          {/* Concave Bottom Fillet (meets right edge of map) */}
          <svg
            width="22"
            height="22"
            viewBox="0 0 22 22"
            className="pointer-events-none absolute -bottom-[22px] right-0"
            aria-hidden="true"
          >
            <path d="M0,0 L22,0 L22,22 A22,22 0 0 0 0,0 Z" fill={NOTCH_BG} />
          </svg>

          {/* White Floating Capsule Inside the Carved Cutout */}
          <div className="flex items-center gap-0.5 rounded-full bg-white px-1.5 py-1 shadow-[0_4px_18px_rgba(15,23,42,0.06)]">
            {!hasInlineSearch && (
              <>
                {searchOpen ? (
                  <div className="flex items-center gap-1.5 pl-2 pr-0.5">
                    <Search className="h-3.5 w-3.5 shrink-0 text-[#64748B]" />
                    <input
                      type="text"
                      value={globalSearch}
                      onChange={(e) => onGlobalSearchChange?.(e.target.value)}
                      placeholder="Search tower..."
                      autoFocus
                      className="w-28 bg-transparent text-xs font-medium text-[#0F172A] placeholder:text-[#94A3B8] focus:outline-none sm:w-36"
                    />
                    <button
                      onClick={() => {
                        setSearchOpen(false);
                        onGlobalSearchChange?.('');
                      }}
                      className="flex h-7 w-7 items-center justify-center rounded-full text-[#64748B] hover:bg-slate-100 hover:text-[#0F172A]"
                      aria-label="Close search"
                    >
                      <X className="h-3.5 w-3.5" />
                    </button>
                  </div>
                ) : (
                  <button
                    onClick={() => setSearchOpen(true)}
                    className="flex h-8 w-8 items-center justify-center rounded-full text-[#475569] transition-colors hover:bg-slate-100 hover:text-[#0F172A]"
                    title="Search towers & operators"
                    aria-label="Open search"
                  >
                    <Search className="h-[15px] w-[15px]" strokeWidth={1.7} />
                  </button>
                )}
              </>
            )}

            <button
              onClick={() => onNavigate('device')}
              className={`flex h-8 w-8 items-center justify-center rounded-full transition-colors ${
                currentPage === 'device'
                  ? 'bg-[#D9F99D] text-[#0F172A]'
                  : 'text-[#475569] hover:bg-slate-100 hover:text-[#0F172A]'
              }`}
              title="Device Settings & Monitoring"
              aria-label="Device Settings"
            >
              <Settings className="h-[15px] w-[15px]" strokeWidth={1.7} />
            </button>

            <div className="mx-1 h-4 w-px bg-[#E2E8F0]" aria-hidden="true" />

            <button
              onClick={() => onNavigate('device')}
              className="flex h-8 w-8 items-center justify-center rounded-full bg-[#0F172A] text-[10px] font-bold tracking-wide text-white transition-transform hover:scale-105"
              title={
                status.sdr.connected
                  ? `RTL-SDR ${status.sdr.decoder_state} · ${status.gps.fix_type}`
                  : 'Hardware Offline'
              }
              aria-label="RF Hardware Account"
            >
              {status.sdr.connected ? 'RF' : 'OFF'}
            </button>
          </div>
        </div>

        {/* Left Edge Carved Cutout Tab with Concave Inverted-Radius Fillets (Exact image_6e93ebab.png) */}
        <div
          className="pointer-events-auto absolute left-0 top-1/2 z-[500] -translate-y-1/2 rounded-r-[30px] py-2.5 pl-1 pr-2.5"
          style={{ backgroundColor: NOTCH_BG }}
        >
          {/* Concave Top Fillet (meets left edge of map) */}
          <svg
            width="22"
            height="22"
            viewBox="0 0 22 22"
            className="pointer-events-none absolute -top-[22px] left-0"
            aria-hidden="true"
          >
            <path d="M0,0 L0,22 L22,22 A22,22 0 0 1 0,0 Z" fill={NOTCH_BG} />
          </svg>

          {/* Concave Bottom Fillet (meets left edge of map) */}
          <svg
            width="22"
            height="22"
            viewBox="0 0 22 22"
            className="pointer-events-none absolute -bottom-[22px] left-0"
            aria-hidden="true"
          >
            <path d="M0,22 L0,0 L22,0 A22,22 0 0 0 0,22 Z" fill={NOTCH_BG} />
          </svg>

          {/* White Vertical Icon Dock Pill Inside the Carved Cutout */}
          <nav
            aria-label="Primary navigation"
            className="flex flex-col items-center gap-1.5 rounded-full bg-white p-1.5 shadow-[0_6px_22px_rgba(15,23,42,0.06)]"
          >
            {NAV_ITEMS.map((item) => {
              const Icon = item.icon;
              const active = isNavActive(item.id);
              return (
                <button
                  key={item.id}
                  onClick={() => onNavigate(item.id)}
                  title={item.label}
                  aria-label={item.label}
                  aria-current={active ? 'page' : undefined}
                  className={`group relative flex h-10 w-10 items-center justify-center rounded-[14px] transition-all duration-150 ${
                    active
                      ? 'bg-[#DCF98E] text-[#0F172A] shadow-sm'
                      : 'text-[#475569] hover:bg-slate-100 hover:text-[#0F172A]'
                  }`}
                >
                  <Icon className="h-[18px] w-[18px]" strokeWidth={active ? 1.9 : 1.6} />
                  <span className="pointer-events-none absolute left-[calc(100%+14px)] z-[600] whitespace-nowrap rounded-lg bg-[#0F172A] px-2.5 py-1 text-[11px] font-medium text-white opacity-0 shadow-lg transition-opacity group-hover:opacity-100">
                    {item.label}
                  </span>
                </button>
              );
            })}
          </nav>
        </div>
      </div>
    </div>
  );
};

const MetricCell: React.FC<{
  label: string;
  value: string;
  mono?: boolean;
  accent?: 'sky' | 'rose';
}> = ({ label, value, mono, accent }) => (
  <div className="flex flex-col px-2.5 lg:px-3.5">
    <span className="text-[10px] font-medium leading-none text-[#64748B] whitespace-nowrap">
      {label}
    </span>
    <span
      className={`mt-1 leading-none whitespace-nowrap tabular-nums ${
        accent === 'sky'
          ? 'text-[14px] font-semibold text-[#0284C7]'
          : accent === 'rose'
          ? 'text-[14px] font-semibold text-[#E11D48]'
          : mono
          ? 'font-mono text-[11px] font-semibold tracking-tight text-[#0F172A]'
          : 'text-[14px] font-semibold text-[#0F172A]'
      }`}
    >
      {value}
    </span>
  </div>
);

const Divider: React.FC = () => (
  <div className="h-7 w-px shrink-0 bg-[#E2E8F0]/90" aria-hidden="true" />
);
