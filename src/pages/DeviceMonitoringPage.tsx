import React from 'react';
import { ArrowLeft, Cpu, Radio, Satellite } from 'lucide-react';
import { SystemStatus } from '../types/telemetry';
import { formatCoord, formatShortTime, formatUptime } from '../utils/geo';

interface DeviceMonitoringPageProps {
  status: SystemStatus;
  onBack: () => void;
}

export const DeviceMonitoringPage: React.FC<DeviceMonitoringPageProps> = ({
  status,
  onBack,
}) => {
  const ramPct = Math.round((status.pi.ram_used_mb / status.pi.ram_total_mb) * 100);
  const diskPct = Math.round((status.pi.disk_used_gb / status.pi.disk_total_gb) * 100);

  return (
    <div className="mx-auto flex max-w-[1400px] flex-col gap-5">
      {/* Header */}
      <div className="flex items-start gap-3.5">
        <button
          onClick={onBack}
          className="aero-float mt-0.5 flex h-10 w-10 shrink-0 items-center justify-center rounded-full text-[#0F172A] transition-transform hover:scale-105"
          aria-label="Back to Dashboard"
        >
          <ArrowLeft className="h-4 w-4" />
        </button>
        <div>
          <h1 className="text-[26px] font-bold tracking-tight text-[#0F172A]">
            Device Monitoring
          </h1>
          <p className="mt-0.5 text-sm text-[#64748B]">
            Live telemetry from Raspberry Pi Zero, RTL-SDR V3 dongle, and u-blox NEO-M8N on UART0
          </p>
        </div>
      </div>

      {/* 3 Clean White Telemetry Cards */}
      <div className="grid grid-cols-1 gap-5 lg:grid-cols-3">
        {/* Card 1: u-blox NEO-M8N GPS */}
        <section className="aero-float flex flex-col gap-4 rounded-[24px] p-6">
          <div className="flex items-center justify-between gap-2">
            <div className="flex items-center gap-3">
              <div className="flex h-10 w-10 items-center justify-center rounded-xl bg-[#D9F99D] text-[#0F172A]">
                <Satellite className="h-5 w-5" />
              </div>
              <div>
                <h2 className="text-[15px] font-bold text-[#0F172A]">u-blox NEO-M8N GPS</h2>
                <p className="font-mono text-[11px] text-[#64748B]">
                  {status.gps.serial_port} @ {status.gps.baud_rate}
                </p>
              </div>
            </div>
            <span className="rounded-full bg-[#D9F99D] px-2.5 py-1 text-[10.5px] font-bold text-[#0F172A]">
              {status.gps.fix_type}
            </span>
          </div>

          <div className="grid grid-cols-2 gap-3 rounded-2xl bg-[#F8FAFC] p-4">
            <StatItem label="Satellites" value={`${status.gps.satellites} locked`} />
            <StatItem label="HDOP" value={status.gps.hdop.toFixed(2)} />
            <StatItem label="Latitude" value={formatCoord(status.gps.lat, 6)} />
            <StatItem label="Longitude" value={formatCoord(status.gps.lon, 6)} />
            <StatItem label="Altitude MSL" value={`${status.gps.altitude_msl.toFixed(1)} m`} />
            <StatItem label="UTC Time" value={formatShortTime(status.gps.utc_timestamp)} />
          </div>

          <div>
            <div className="mb-1.5 text-[11px] font-semibold text-[#64748B]">
              Raw NMEA Stream Preview
            </div>
            <div className="space-y-1.5 overflow-x-auto rounded-xl bg-[#0B1220] p-3 font-mono text-[10px] leading-relaxed text-[#BEF264]">
              <div className="whitespace-nowrap">{status.gps.nmea_gga}</div>
              <div className="whitespace-nowrap text-sky-300">{status.gps.nmea_rmc}</div>
            </div>
          </div>
        </section>

        {/* Card 2: RTL-SDR V3 Dongle */}
        <section className="aero-float flex flex-col gap-4 rounded-[24px] p-6">
          <div className="flex items-center justify-between gap-2">
            <div className="flex items-center gap-3">
              <div className="flex h-10 w-10 items-center justify-center rounded-xl bg-[#E0F2FE] text-[#0369A1]">
                <Radio className="h-5 w-5" />
              </div>
              <div>
                <h2 className="text-[15px] font-bold text-[#0F172A]">RTL-SDR V3 Dongle</h2>
                <p className="font-mono text-[11px] text-[#64748B]">{status.sdr.usb_bus}</p>
              </div>
            </div>
            <span
              className={`rounded-full px-2.5 py-1 text-[10.5px] font-bold ${
                status.sdr.connected
                  ? 'bg-[#D9F99D] text-[#0F172A]'
                  : 'bg-[#FFE4E6] text-[#9F1239]'
              }`}
            >
              {status.sdr.connected ? 'CONNECTED' : 'OFFLINE'}
            </span>
          </div>

          <div className="grid grid-cols-2 gap-3 rounded-2xl bg-[#F8FAFC] p-4">
            <StatItem label="Tuner IC" value={status.sdr.tuner} />
            <StatItem
              label="Gain Mode"
              value={`${status.sdr.gain_mode} (${status.sdr.gain_db.toFixed(1)} dB)`}
            />
            <StatItem
              label="Sample Rate"
              value={`${status.sdr.sample_rate_msps.toFixed(3)} MSPS`}
            />
            <StatItem label="PPM Offset" value={`+${status.sdr.ppm_correction} ppm`} />
            <StatItem
              label="Tuned Band"
              value={`${status.sdr.current_band} · ${status.sdr.current_freq_mhz.toFixed(1)} MHz`}
            />
            <StatItem label="Decoder State" value={status.sdr.decoder_state} />
          </div>

          <div className="rounded-2xl border border-[#E2E8F0] p-4">
            <div className="text-[11px] font-medium text-[#64748B]">Last srsRAN 4G Lock</div>
            <div className="mt-1 font-mono text-xs font-bold text-[#0F172A]">
              {status.sdr.last_decoded_cell}
            </div>
            <div className="mt-1 text-[11px] text-[#64748B]">
              Geofence state: <strong className="text-[#0F172A]">{status.geofence.state}</strong> (
              {status.geofence.distance_m.toFixed(1)} m / {status.geofence.radius_m} m)
            </div>
          </div>
        </section>

        {/* Card 3: Raspberry Pi Zero Health */}
        <section className="aero-float flex flex-col gap-4 rounded-[24px] p-6">
          <div className="flex items-center justify-between gap-2">
            <div className="flex items-center gap-3">
              <div className="flex h-10 w-10 items-center justify-center rounded-xl bg-[#F1F5F9] text-[#0F172A]">
                <Cpu className="h-5 w-5" />
              </div>
              <div>
                <h2 className="text-[15px] font-bold text-[#0F172A]">Raspberry Pi Zero</h2>
                <p className="font-mono text-[11px] text-[#64748B]">{status.pi.hostname}</p>
              </div>
            </div>
            <span className="rounded-full bg-[#DCE5EE] px-2.5 py-1 font-mono text-[10.5px] font-bold text-[#0F172A]">
              {status.pi.soc_temp_c.toFixed(1)}°C
            </span>
          </div>

          <div className="flex flex-col gap-3.5 rounded-2xl bg-[#F8FAFC] p-4">
            <ProgressRow
              label="CPU Load"
              value={`${status.pi.cpu_load_pct}%`}
              pct={status.pi.cpu_load_pct}
              color={status.pi.cpu_load_pct > 75 ? '#F59E0B' : '#84CC16'}
            />
            <ProgressRow
              label="RAM Usage"
              value={`${status.pi.ram_used_mb} / ${status.pi.ram_total_mb} MB`}
              pct={ramPct}
              color="#0EA5E9"
            />
            <ProgressRow
              label="SD Card"
              value={`${status.pi.disk_used_gb.toFixed(1)} / ${status.pi.disk_total_gb.toFixed(0)} GB`}
              pct={diskPct}
              color="#0F172A"
            />
          </div>

          <div className="grid grid-cols-2 gap-3 rounded-2xl border border-[#E2E8F0] p-4">
            <StatItem label="SQLite DB Size" value={`${status.pi.sqlite_db_mb.toFixed(1)} MB`} />
            <StatItem label="Uptime" value={formatUptime(status.pi.uptime_sec)} />
            <StatItem label="Daemon" value={status.pi.daemon_name} />
            <StatItem label="Kernel" value={status.pi.kernel.replace('Linux ', '')} />
          </div>
        </section>
      </div>
    </div>
  );
};

const StatItem: React.FC<{ label: string; value: string }> = ({ label, value }) => (
  <div>
    <div className="text-[10.5px] font-medium text-[#64748B]">{label}</div>
    <div className="mt-0.5 truncate font-mono text-xs font-semibold text-[#0F172A]">{value}</div>
  </div>
);

const ProgressRow: React.FC<{
  label: string;
  value: string;
  pct: number;
  color: string;
}> = ({ label, value, pct, color }) => (
  <div>
    <div className="mb-1.5 flex items-center justify-between text-xs">
      <span className="font-medium text-[#475569]">{label}</span>
      <span className="font-mono text-[11px] font-semibold text-[#0F172A]">{value}</span>
    </div>
    <div className="h-2 w-full overflow-hidden rounded-full bg-[#E2E8F0]">
      <div
        className="h-full rounded-full transition-all duration-300"
        style={{ width: `${Math.min(100, Math.max(2, pct))}%`, backgroundColor: color }}
      />
    </div>
  </div>
);
