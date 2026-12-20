import React, { useState } from 'react';
import { ArrowLeft, Database, Plus, RotateCw, Upload, X } from 'lucide-react';
import { OperatorLogo } from '../components/OperatorLogo';
import { BandMaster, OperatorMaster, RATType } from '../types/telemetry';
import { formatRatLabel } from '../utils/geo';

interface RegistryPageProps {
  operators: OperatorMaster[];
  bands: BandMaster[];
  daemonOnline: boolean;
  onBack: () => void;
  onToggleBand: (id: number, enabled: boolean) => Promise<void>;
  onAddOperator: (payload: Omit<OperatorMaster, 'id'>) => Promise<void>;
  onAddBand: (payload: Omit<BandMaster, 'id'>) => Promise<void>;
  onSeedDefaults: () => Promise<{
    seeded: boolean;
    inserted: number;
    operators_count: number;
    bands_count: number;
  }>;
}

export const RegistryPage: React.FC<RegistryPageProps> = ({
  operators,
  bands,
  daemonOnline,
  onBack,
  onToggleBand,
  onAddOperator,
  onAddBand,
  onSeedDefaults,
}) => {
  const [opModal, setOpModal] = useState(false);
  const [bandModal, setBandModal] = useState(false);
  const [seeding, setSeeding] = useState(false);
  const [seedFeedback, setSeedFeedback] = useState<{
    kind: 'ok' | 'err';
    text: string;
  } | null>(null);

  // Add Operator form
  const [opName, setOpName] = useState('');
  const [opMcc, setOpMcc] = useState('510');
  const [opMnc, setOpMnc] = useState('');
  const [opColor, setOpColor] = useState('#10B981');
  const [opBands, setOpBands] = useState('B1, B3');
  const [opLogoUrl, setOpLogoUrl] = useState<string | undefined>(undefined);
  const [opLogoFileName, setOpLogoFileName] = useState('');

  // Add Band form
  const [bandRat, setBandRat] = useState<RATType>('LTE');
  const [bandName, setBandName] = useState('');
  const [dlFreq, setDlFreq] = useState(1815.0);
  const [earfcnStart, setEarfcnStart] = useState(1200);
  const [earfcnEnd, setEarfcnEnd] = useState(1949);
  const [bandwidth, setBandwidth] = useState(20);
  const [bandOpName, setBandOpName] = useState('All Operators');

  const handleLogoFileChange = (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    if (!file) return;
    if (!file.type.startsWith('image/')) return;
    setOpLogoFileName(file.name);
    const reader = new FileReader();
    reader.onload = () => {
      if (typeof reader.result === 'string') {
        setOpLogoUrl(reader.result);
      }
    };
    reader.readAsDataURL(file);
  };

  const resetOperatorForm = () => {
    setOpName('');
    setOpMnc('');
    setOpBands('B1, B3');
    setOpLogoUrl(undefined);
    setOpLogoFileName('');
  };

  const submitOperator = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!opName.trim() || !opMnc.trim()) return;
    const parsedBands = opBands
      .split(',')
      .map((b) => b.trim())
      .filter(Boolean);
    await onAddOperator({
      name: opName.trim(),
      short_name: opName.trim().split(' ')[0],
      mcc: opMcc.trim(),
      mnc: opMnc.trim(),
      color: opColor,
      logo_url: opLogoUrl,
      bands: parsedBands.length ? parsedBands : ['B3'],
      sites_count: 0,
      active: true,
    });
    resetOperatorForm();
    setOpModal(false);
  };

  const submitBand = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!bandName.trim()) return;
    await onAddBand({
      rat: bandRat,
      band_name: bandName.trim().toUpperCase(),
      dl_freq_mhz: Number(dlFreq),
      earfcn_start: Number(earfcnStart),
      earfcn_end: Number(earfcnEnd),
      bandwidth_mhz: Number(bandwidth),
      mcc: '510',
      mnc: '10',
      operator_name: bandOpName.trim() || 'All Operators',
      enabled: true,
    });
    setBandName('');
    setBandModal(false);
  };

  const handleSeedDefaults = async () => {
    setSeeding(true);
    setSeedFeedback(null);
    try {
      const res = await onSeedDefaults();
      setSeedFeedback({
        kind: 'ok',
        text:
          res.inserted > 0
            ? `Added ${res.inserted} row(s) · ${res.operators_count} operators, ${res.bands_count} bands in SQLite`
            : `Already seeded · ${res.operators_count} operators, ${res.bands_count} bands in SQLite`,
      });
    } catch (err) {
      const detail = err instanceof Error ? err.message : '';
      setSeedFeedback({
        kind: 'err',
        text: daemonOnline && detail
          ? `Seed failed: ${detail}`
          : 'cellular_discovery_d is offline in this preview — run the C backend on Raspberry Pi Zero',
      });
    } finally {
      setSeeding(false);
    }
  };

  return (
    <div className="mx-auto flex h-full min-h-0 w-full max-w-[1400px] flex-col gap-5">
      {/* Header */}
      <div className="flex shrink-0 flex-wrap items-start justify-between gap-3">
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
              Operators &amp; Frequency Bands Registry
            </h1>
            <p className="mt-0.5 text-sm text-[#64748B]">
              Master Indonesian PLMN directory and scannable 4G LTE / 5G NR band plan configuration
            </p>
          </div>
        </div>

        <div className="flex flex-col items-end gap-1.5">
          <button
            type="button"
            onClick={() => void handleSeedDefaults()}
            disabled={seeding}
            className="aero-float inline-flex items-center gap-1.5 rounded-full bg-white px-4 py-2 text-xs font-semibold text-[#0F172A] ring-1 ring-[#E2E8F0] transition-colors hover:bg-[#F8FAFC] disabled:opacity-60 whitespace-nowrap"
          >
            {seeding ? (
              <RotateCw className="h-3.5 w-3.5 animate-spin text-[#84CC16]" />
            ) : (
              <Database className="h-3.5 w-3.5 text-[#84CC16]" />
            )}
            Load ID Defaults
          </button>
          {seedFeedback && (
            <span
              className={`text-[11px] font-medium ${
                seedFeedback.kind === 'ok' ? 'text-[#4D7C0F]' : 'text-[#E11D48]'
              }`}
            >
              {seedFeedback.text}
            </span>
          )}
        </div>
      </div>

      {/* Two Side-by-Side White rounded-2xl Cards — Independent Scrollable Tables */}
      <div className="grid min-h-0 flex-1 grid-cols-1 gap-5 overflow-y-auto pb-1 lg:grid-cols-12 lg:overflow-hidden">
        {/* Left Card: Telco Operators Master */}
        <section className="aero-float flex min-h-[300px] flex-col overflow-hidden rounded-[24px] lg:col-span-5 lg:min-h-0">
          <div className="flex shrink-0 items-center justify-between gap-3 border-b border-[#E2E8F0] px-6 py-4">
            <div>
              <h2 className="text-base font-bold text-[#0F172A]">Telco Operators Master</h2>
              <p className="text-xs text-[#64748B]">MCC 510 mobile network identifiers</p>
            </div>
            <button
              onClick={() => setOpModal(true)}
              className="inline-flex items-center gap-1.5 rounded-full bg-[#0F172A] px-3.5 py-2 text-xs font-semibold text-white hover:bg-[#1E293B] whitespace-nowrap"
            >
              <Plus className="h-3.5 w-3.5" />
              Add Operator
            </button>
          </div>

          <div className="min-h-0 flex-1 overflow-auto">
            <table className="w-full border-collapse text-left">
              <thead className="sticky top-0 z-10 bg-[#F8FAFC] shadow-[0_1px_0_#E2E8F0]">
                <tr className="text-[11px] font-semibold text-[#64748B]">
                  <th className="px-6 py-3 whitespace-nowrap">Operator Name</th>
                  <th className="px-4 py-3 whitespace-nowrap">MCC-MNC</th>
                  <th className="px-6 py-3 text-right whitespace-nowrap">Sites</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#F1F5F9] text-xs">
                {operators.length === 0 ? (
                  <tr>
                    <td colSpan={3} className="px-6 py-12 text-center">
                      <div className="text-xs font-semibold text-[#0F172A]">
                        No operators loaded from SQLite
                      </div>
                      <p className="mt-1 text-[11px] text-[#64748B]">
                        {daemonOnline
                          ? 'Click "Load ID Defaults" to insert the 6 Indonesian MCC 510 operators.'
                          : 'Waiting for cellular_discovery_d daemon (/api/operators).'}
                      </p>
                    </td>
                  </tr>
                ) : (
                  operators.map((op) => (
                    <tr key={op.id} className="hover:bg-[#F8FAFC]">
                      <td className="px-6 py-3.5">
                        <div className="flex items-center gap-3">
                          <OperatorLogo
                            name={op.name}
                            mccMnc={`${op.mcc}-${op.mnc}`}
                            logoUrl={op.logo_url}
                            color={op.color}
                            size="md"
                          />
                          <div className="min-w-0">
                            <div className="font-semibold text-[#0F172A]">{op.name}</div>
                            <div className="mt-0.5 font-mono text-[10.5px] text-[#64748B]">
                              {op.bands.join(' · ')}
                            </div>
                          </div>
                        </div>
                      </td>
                      <td className="px-4 py-3.5 font-mono text-[11.5px] font-medium text-[#334155] whitespace-nowrap">
                        {op.mcc}-{op.mnc}
                      </td>
                      <td className="px-6 py-3.5 text-right font-mono-tabular font-semibold text-[#0F172A]">
                        {op.sites_count}
                      </td>
                    </tr>
                  ))
                )}
              </tbody>
            </table>
          </div>
        </section>

        {/* Right Card: Frequency Band Spectrum Registry */}
        <section className="aero-float flex min-h-[300px] flex-col overflow-hidden rounded-[24px] lg:col-span-7 lg:min-h-0">
          <div className="flex shrink-0 items-center justify-between gap-3 border-b border-[#E2E8F0] px-6 py-4">
            <div>
              <h2 className="text-base font-bold text-[#0F172A]">
                Frequency Band Spectrum Registry
              </h2>
              <p className="text-xs text-[#64748B]">
                Toggle active Indonesian 4G LTE / 5G NR bands polled by the RTL-SDR V3 scanner loop
              </p>
            </div>
            <button
              onClick={() => setBandModal(true)}
              className="inline-flex items-center gap-1.5 rounded-full bg-[#0F172A] px-3.5 py-2 text-xs font-semibold text-white hover:bg-[#1E293B] whitespace-nowrap"
            >
              <Plus className="h-3.5 w-3.5" />
              Add Band
            </button>
          </div>

          <div className="min-h-0 flex-1 overflow-auto">
            <table className="w-full min-w-[600px] border-collapse text-left">
              <thead className="sticky top-0 z-10 bg-[#F8FAFC] shadow-[0_1px_0_#E2E8F0]">
                <tr className="text-[11px] font-semibold text-[#64748B]">
                  <th className="px-6 py-3 whitespace-nowrap">Band / DL Freq</th>
                  <th className="px-4 py-3 whitespace-nowrap">RAT</th>
                  <th className="px-4 py-3 whitespace-nowrap">EARFCN Range</th>
                  <th className="px-4 py-3 text-right whitespace-nowrap">Bandwidth</th>
                  <th className="px-6 py-3 text-right whitespace-nowrap">Active</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#F1F5F9] text-xs">
                {bands.length === 0 ? (
                  <tr>
                    <td colSpan={5} className="px-6 py-12 text-center">
                      <div className="text-xs font-semibold text-[#0F172A]">
                        No frequency bands loaded from SQLite
                      </div>
                      <p className="mt-1 text-[11px] text-[#64748B]">
                        {daemonOnline
                          ? 'Click "Load ID Defaults" to insert Indonesian 4G LTE & 5G NR band allocations.'
                          : 'Waiting for cellular_discovery_d daemon (/api/bands).'}
                      </p>
                    </td>
                  </tr>
                ) : (
                  bands.map((b) => (
                    <tr key={b.id} className="hover:bg-[#F8FAFC]">
                      <td className="px-6 py-3.5">
                        <div className="font-semibold text-[#0F172A]">
                          {b.band_name}{' '}
                          <span className="font-mono text-[11px] font-normal text-[#64748B]">
                            {b.dl_freq_mhz.toFixed(1)} MHz
                          </span>
                        </div>
                        <div className="text-[11px] text-[#64748B]">{b.operator_name}</div>
                      </td>
                      <td className="px-4 py-3.5 font-mono text-[11px] font-semibold text-[#334155] whitespace-nowrap">
                        {formatRatLabel(b.rat)}
                      </td>
                      <td className="px-4 py-3.5 font-mono-tabular text-[11px] text-[#475569]">
                        {b.earfcn_start} – {b.earfcn_end}
                      </td>
                      <td className="px-4 py-3.5 text-right font-mono-tabular text-[11px] text-[#334155]">
                        {b.bandwidth_mhz} MHz
                      </td>
                      <td className="px-6 py-3.5 text-right">
                        <button
                          type="button"
                          role="switch"
                          aria-checked={b.enabled}
                          onClick={() => onToggleBand(b.id, !b.enabled)}
                          className={`relative inline-flex h-6 w-11 shrink-0 cursor-pointer rounded-full transition-colors ${
                            b.enabled ? 'bg-[#84CC16]' : 'bg-[#CBD5E1]'
                          }`}
                        >
                          <span
                            className={`pointer-events-none inline-block h-5 w-5 transform rounded-full bg-white shadow transition-transform mt-0.5 ${
                              b.enabled ? 'translate-x-5.5' : 'translate-x-0.5'
                            }`}
                          />
                        </button>
                      </td>
                    </tr>
                  ))
                )}
              </tbody>
            </table>
          </div>
        </section>
      </div>

      {/* Add Operator Modal */}
      {opModal && (
        <div className="fixed inset-0 z-[700] flex items-center justify-center bg-[#0F172A]/25 p-4 backdrop-blur-[2px]">
          <div className="aero-float w-full max-w-sm rounded-[24px] p-6">
            <div className="flex items-center justify-between">
              <h2 className="text-base font-bold text-[#0F172A]">Add Telco Operator</h2>
              <button
                onClick={() => {
                  resetOperatorForm();
                  setOpModal(false);
                }}
                className="flex h-8 w-8 items-center justify-center rounded-full text-[#64748B] hover:bg-slate-100"
              >
                <X className="h-4 w-4" />
              </button>
            </div>
            <form onSubmit={submitOperator} className="mt-4 flex flex-col gap-3">
              <div className="flex items-center gap-3 rounded-2xl border border-dashed border-[#CBD5E1] bg-[#F8FAFC] p-3">
                <OperatorLogo
                  name={opName || 'Operator'}
                  logoUrl={opLogoUrl}
                  color={opColor}
                  size="md"
                />
                <div className="min-w-0 flex-1">
                  <div className="text-[11px] font-semibold text-[#0F172A]">Operator Logo</div>
                  <div className="truncate text-[10.5px] text-[#64748B]">
                    {opLogoFileName || 'Optional PNG, SVG, or JPG'}
                  </div>
                </div>
                <div className="flex items-center gap-1.5">
                  <label className="inline-flex cursor-pointer items-center gap-1 rounded-full bg-white px-3 py-1.5 text-[11px] font-semibold text-[#0F172A] ring-1 ring-[#E2E8F0] hover:bg-slate-50 whitespace-nowrap">
                    <Upload className="h-3 w-3" />
                    Upload
                    <input
                      type="file"
                      accept="image/*"
                      onChange={handleLogoFileChange}
                      className="sr-only"
                    />
                  </label>
                  {opLogoUrl && (
                    <button
                      type="button"
                      onClick={() => {
                        setOpLogoUrl(undefined);
                        setOpLogoFileName('');
                      }}
                      className="flex h-7 w-7 items-center justify-center rounded-full text-[#64748B] hover:bg-white hover:text-[#0F172A]"
                      aria-label="Remove uploaded logo"
                    >
                      <X className="h-3.5 w-3.5" />
                    </button>
                  )}
                </div>
              </div>
              <input
                required
                placeholder="Operator Name (e.g. Tri Indonesia)"
                value={opName}
                onChange={(e) => setOpName(e.target.value)}
                className="rounded-xl border border-[#CBD5E1] px-3 py-2 text-xs focus:outline-none"
              />
              <div className="grid grid-cols-2 gap-3">
                <input
                  required
                  placeholder="MCC (510)"
                  value={opMcc}
                  onChange={(e) => setOpMcc(e.target.value)}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:outline-none"
                />
                <input
                  required
                  placeholder="MNC (e.g. 89)"
                  value={opMnc}
                  onChange={(e) => setOpMnc(e.target.value)}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:outline-none"
                />
              </div>
              <input
                placeholder="Bands (e.g. B1, B3, B8, n40)"
                value={opBands}
                onChange={(e) => setOpBands(e.target.value)}
                className="rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:outline-none"
              />
              <div className="flex items-center gap-2">
                <span className="text-xs text-[#64748B]">Fallback Color</span>
                <input
                  type="color"
                  value={opColor}
                  onChange={(e) => setOpColor(e.target.value)}
                  className="h-7 w-10 cursor-pointer rounded border border-[#CBD5E1]"
                />
              </div>
              <div className="mt-2 flex justify-end gap-2">
                <button
                  type="button"
                  onClick={() => {
                    resetOperatorForm();
                    setOpModal(false);
                  }}
                  className="rounded-full border border-[#E2E8F0] px-4 py-1.5 text-xs font-semibold text-[#475569]"
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  className="rounded-full bg-[#0F172A] px-4 py-1.5 text-xs font-semibold text-white"
                >
                  Add
                </button>
              </div>
            </form>
          </div>
        </div>
      )}

      {/* Add Band Modal */}
      {bandModal && (
        <div className="fixed inset-0 z-[700] flex items-center justify-center bg-[#0F172A]/25 p-4 backdrop-blur-[2px]">
          <div className="aero-float w-full max-w-md rounded-[24px] p-6">
            <div className="flex items-center justify-between">
              <h2 className="text-base font-bold text-[#0F172A]">Add Frequency Band</h2>
              <button
                onClick={() => setBandModal(false)}
                className="flex h-8 w-8 items-center justify-center rounded-full text-[#64748B] hover:bg-slate-100"
              >
                <X className="h-4 w-4" />
              </button>
            </div>
            <form onSubmit={submitBand} className="mt-4 flex flex-col gap-3">
              <div className="grid grid-cols-2 gap-3">
                <select
                  value={bandRat}
                  onChange={(e) => setBandRat(e.target.value as RATType)}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-2 text-xs focus:outline-none"
                >
                  <option value="LTE">4G LTE</option>
                  <option value="NR">5G NR</option>
                </select>
                <input
                  required
                  placeholder="Band (e.g. B28)"
                  value={bandName}
                  onChange={(e) => setBandName(e.target.value)}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:outline-none"
                />
              </div>
              <div className="grid grid-cols-2 gap-3">
                <input
                  type="number"
                  step="0.1"
                  placeholder="DL Freq (MHz)"
                  value={dlFreq}
                  onChange={(e) => setDlFreq(Number(e.target.value))}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:outline-none"
                />
                <input
                  type="number"
                  placeholder="Bandwidth (MHz)"
                  value={bandwidth}
                  onChange={(e) => setBandwidth(Number(e.target.value))}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:outline-none"
                />
              </div>
              <div className="grid grid-cols-2 gap-3">
                <input
                  type="number"
                  placeholder="EARFCN Start"
                  value={earfcnStart}
                  onChange={(e) => setEarfcnStart(Number(e.target.value))}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:outline-none"
                />
                <input
                  type="number"
                  placeholder="EARFCN End"
                  value={earfcnEnd}
                  onChange={(e) => setEarfcnEnd(Number(e.target.value))}
                  className="rounded-xl border border-[#CBD5E1] px-3 py-2 font-mono text-xs focus:outline-none"
                />
              </div>
              <input
                placeholder="Operators Note"
                value={bandOpName}
                onChange={(e) => setBandOpName(e.target.value)}
                className="rounded-xl border border-[#CBD5E1] px-3 py-2 text-xs focus:outline-none"
              />
              <div className="mt-2 flex justify-end gap-2">
                <button
                  type="button"
                  onClick={() => setBandModal(false)}
                  className="rounded-full border border-[#E2E8F0] px-4 py-1.5 text-xs font-semibold text-[#475569]"
                >
                  Cancel
                </button>
                <button
                  type="submit"
                  className="rounded-full bg-[#0F172A] px-4 py-1.5 text-xs font-semibold text-white"
                >
                  Save Band
                </button>
              </div>
            </form>
          </div>
        </div>
      )}
    </div>
  );
};
