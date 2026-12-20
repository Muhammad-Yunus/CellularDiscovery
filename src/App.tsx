/**
 * @license
 * SPDX-License-Identifier: Apache-2.0
 */
import { useCallback, useEffect, useMemo, useState } from 'react';
import { RefreshCw, WifiOff } from 'lucide-react';
import { FloatingShell } from './components/FloatingShell';
import { DeviceMonitoringPage } from './pages/DeviceMonitoringPage';
import { HomeDashboard } from './pages/HomeDashboard';
import { MissionDetailPage } from './pages/MissionDetailPage';
import { MissionsPage } from './pages/MissionsPage';
import { RegistryPage } from './pages/RegistryPage';
import { ScanHistoryPage } from './pages/ScanHistoryPage';
import { api } from './services/api';
import {
  AppPage,
  BandMaster,
  Mission,
  MissionLog,
  OperatorMaster,
  ScanRecord,
  SystemStatus,
  Tower,
} from './types/telemetry';

/**
 * Neutral disconnected hardware state shown ONLY when the Pure C daemon
 * (`cellular_discovery_d`) is unreachable — contains zero fabricated telemetry.
 */
const OFFLINE_STATUS: SystemStatus = {
  gps: {
    serial_port: '/dev/ttyAMA0',
    baud_rate: 0,
    fix_type: 'NO FIX',
    satellites: 0,
    hdop: 99.9,
    lat: 0,
    lon: 0,
    altitude_msl: 0,
    speed_mps: 0,
    heading_deg: 0,
    utc_timestamp: '',
    nmea_gga: '',
    nmea_rmc: '',
  },
  sdr: {
    connected: false,
    device_name: 'RTL-SDR Blog V3',
    tuner: 'Rafael Micro R820T2',
    gain_mode: 'AUTO',
    gain_db: 0,
    sample_rate_msps: 1.92,
    current_band: '-',
    current_freq_mhz: 0,
    decoder_state: 'IDLE',
    last_decoded_cell: 'None',
    usb_bus: 'Not connected',
    ppm_correction: 2,
  },
  pi: {
    hostname: 'unreachable',
    daemon_name: 'cellular_discovery_d',
    cpu_load_pct: 0,
    ram_used_mb: 0,
    ram_total_mb: 0,
    disk_used_gb: 0,
    disk_total_gb: 0,
    sqlite_db_mb: 0,
    soc_temp_c: 0,
    uptime_sec: 0,
    kernel: 'Unavailable',
  },
  geofence: {
    active_mission_id: null,
    nearest_tower_id: null,
    distance_m: 0,
    radius_m: 0,
    state: 'OUTSIDE',
    recording: false,
  },
  stream_connected: false,
  timestamp_utc: '',
};

export default function App() {
  const [currentPage, setCurrentPage] = useState<AppPage>('home');
  const [selectedMissionId, setSelectedMissionId] = useState<number | null>(null);
  const [selectedTowerId, setSelectedTowerId] = useState<string | null>(null);
  const [globalSearch, setGlobalSearch] = useState('');

  const [missions, setMissions] = useState<Mission[]>([]);
  const [towers, setTowers] = useState<Tower[]>([]);
  const [scans, setScans] = useState<ScanRecord[]>([]);
  const [logs, setLogs] = useState<MissionLog[]>([]);
  const [bands, setBands] = useState<BandMaster[]>([]);
  const [operators, setOperators] = useState<OperatorMaster[]>([]);
  const [status, setStatus] = useState<SystemStatus>(OFFLINE_STATUS);
  const [daemonOnline, setDaemonOnline] = useState<boolean>(false);
  const [loading, setLoading] = useState(true);
  const [retrying, setRetrying] = useState(false);

  const loadAllFromDaemon = useCallback(async () => {
    try {
      const [mList, tList, sList, bList, opList, sysStatus] = await Promise.all([
        api.getMissions(),
        api.getMissionTowers(),
        api.getScans(),
        api.getBands(),
        api.getOperators(),
        api.getStatus(),
      ]);
      setMissions(mList);
      setTowers(tList);
      setScans(sList);
      setBands(bList);
      setOperators(opList);
      setStatus(sysStatus);
      setDaemonOnline(true);

      const defaultMission =
        mList.find((m) => m.status === 'RUNNING') || mList[0] || null;
      if (defaultMission) {
        setSelectedMissionId((prev) =>
          prev && mList.some((m) => m.id === prev) ? prev : defaultMission.id
        );
        const firstTower = tList.find((t) => t.mission_id === defaultMission.id);
        setSelectedTowerId((prev) =>
          prev && tList.some((t) => t.tower_id === prev)
            ? prev
            : firstTower?.tower_id ?? null
        );
        const mLogs = await api.getMissionLogs(defaultMission.id);
        setLogs(mLogs);
      } else {
        setLogs([]);
      }
    } catch {
      setDaemonOnline(false);
      setStatus(OFFLINE_STATUS);
    } finally {
      setLoading(false);
      setRetrying(false);
    }
  }, []);

  useEffect(() => {
    void loadAllFromDaemon();

    const unsubscribe = api.subscribeTelemetry(
      (nextStatus) => {
        setDaemonOnline(true);
        setStatus(nextStatus);
      },
      () => {
        setDaemonOnline(false);
      }
    );

    return () => {
      unsubscribe();
    };
  }, [loadAllFromDaemon]);

  // Periodically refresh SQLite scans/towers while online so live SDR decodes appear automatically
  useEffect(() => {
    if (!daemonOnline) return;
    const timer = window.setInterval(async () => {
      try {
        const [sList, tList, mList] = await Promise.all([
          api.getScans(),
          api.getMissionTowers(),
          api.getMissions(),
        ]);
        setScans(sList);
        setTowers(tList);
        setMissions(mList);
      } catch {
        setDaemonOnline(false);
      }
    }, 5000);
    return () => window.clearInterval(timer);
  }, [daemonOnline]);

  // Load mission logs when switching selected mission
  useEffect(() => {
    if (!daemonOnline || !selectedMissionId) return;
    api
      .getMissionLogs(selectedMissionId)
      .then((mLogs) => {
        setLogs((prev) => {
          const others = prev.filter((l) => l.mission_id !== selectedMissionId);
          return [...mLogs, ...others];
        });
      })
      .catch(() => {
        // handled by connection banner
      });
  }, [daemonOnline, selectedMissionId]);

  const activeMission = useMemo(() => {
    if (selectedMissionId) {
      const match = missions.find((m) => m.id === selectedMissionId);
      if (match) return match;
    }
    return missions.find((m) => m.status === 'RUNNING') || missions[0] || null;
  }, [missions, selectedMissionId]);

  const summaryMetrics = useMemo(() => {
    const activeOpSet = new Set(operators.filter((o) => o.active).map((o) => `${o.mcc}-${o.mnc}`));
    return {
      totalTowers: towers.length,
      totalScans: scans.length,
      activeOperators: activeOpSet.size,
    };
  }, [towers.length, scans.length, operators]);

  const handleOpenMissionDetail = (missionId: number) => {
    setSelectedMissionId(missionId);
    const firstTower = towers.find((t) => t.mission_id === missionId);
    setSelectedTowerId(firstTower?.tower_id ?? null);
    setCurrentPage('mission-detail');
  };

  const handleCreateMission = async (payload: {
    name: string;
    description: string;
    radius_m: number;
  }) => {
    const created = await api.createMission(payload);
    setMissions((prev) => [created, ...prev]);
    setSelectedMissionId(created.id);
    const mLogs = await api.getMissionLogs(created.id);
    setLogs((prev) => [...mLogs, ...prev.filter((l) => l.mission_id !== created.id)]);
    setCurrentPage('mission-detail');
  };

  const handleControlMission = async (
    missionId: number,
    action: 'start' | 'pause' | 'stop'
  ) => {
    await api.controlMission(missionId, action);
    const [updatedMissions, updatedTowers, mLogs] = await Promise.all([
      api.getMissions(),
      api.getMissionTowers(),
      api.getMissionLogs(missionId),
    ]);
    setMissions(updatedMissions);
    setTowers(updatedTowers);
    setLogs((prev) => [...mLogs, ...prev.filter((l) => l.mission_id !== missionId)]);
  };

  const handleUpdateMission = async (
    missionId: number,
    patch: Partial<Pick<Mission, 'name' | 'description' | 'radius_m'>>
  ) => {
    const updated = await api.updateMission(missionId, patch);
    setMissions((prev) => prev.map((m) => (m.id === missionId ? updated : m)));
  };

  const handleAddTower = async (
    missionId: number,
    payload: Omit<Tower, 'id' | 'mission_id' | 'sequence_order' | 'status'>
  ) => {
    const added = await api.addTower(missionId, payload);
    setTowers((prev) => [...prev, added]);
    const mLogs = await api.getMissionLogs(missionId);
    setLogs((prev) => [...mLogs, ...prev.filter((l) => l.mission_id !== missionId)]);
  };

  const handleToggleBand = async (id: number, enabled: boolean) => {
    const updated = await api.toggleBand(id, enabled);
    setBands((prev) => prev.map((b) => (b.id === id ? updated : b)));
  };

  const handleAddOperator = async (payload: Omit<OperatorMaster, 'id'>) => {
    const added = await api.addOperator(payload);
    setOperators((prev) => [...prev, added]);
  };

  const handleAddBand = async (payload: Omit<BandMaster, 'id'>) => {
    const added = await api.addBand(payload);
    setBands((prev) => [...prev, added]);
  };

  const handleSeedRegistryDefaults = async () => {
    const res = await api.seedRegistryDefaults();
    const [opList, bList] = await Promise.all([api.getOperators(), api.getBands()]);
    setOperators(opList);
    setBands(bList);
    setDaemonOnline(true);
    return res;
  };

  if (loading) {
    return (
      <div className="flex h-screen w-screen items-center justify-center bg-[#F8FAFC]">
        <div className="aero-float flex items-center gap-3 rounded-full px-5 py-3">
          <span className="h-2.5 w-2.5 rounded-full bg-[#84CC16] animate-pulse" />
          <span className="text-sm font-bold tracking-tight text-[#0F172A]">
            Cellular <span className="text-[#84CC16]">Discovery</span>
          </span>
        </div>
      </div>
    );
  }

  const hasInlineSearch = currentPage === 'history' || currentPage === 'missions';

  return (
    <FloatingShell
      currentPage={currentPage}
      onNavigate={(page) => {
        setGlobalSearch('');
        setCurrentPage(page);
      }}
      onBack={() => setCurrentPage('missions')}
      showBackButton={currentPage === 'home'}
      hasInlineSearch={hasInlineSearch}
      globalSearch={globalSearch}
      onGlobalSearchChange={setGlobalSearch}
      status={status}
      summaryMetrics={summaryMetrics}
    >
      {currentPage === 'home' && (
        <HomeDashboard
          mission={activeMission}
          towers={towers}
          scans={scans}
          operators={operators}
          status={status}
          selectedTowerId={selectedTowerId}
          onSelectTower={(tower) => setSelectedTowerId(tower.tower_id)}
          onOpenMissionDetail={handleOpenMissionDetail}
          onOpenMissions={() => setCurrentPage('missions')}
          searchQuery={globalSearch}
        />
      )}

      {currentPage === 'history' && (
        <ScanHistoryPage
          scans={scans}
          missions={missions}
          towers={towers}
          onBack={() => setCurrentPage('home')}
        />
      )}

      {currentPage === 'missions' && (
        <MissionsPage
          missions={missions}
          towers={towers}
          scans={scans}
          onBack={() => setCurrentPage('home')}
          onSelectMission={handleOpenMissionDetail}
          onCreateMission={handleCreateMission}
        />
      )}

      {currentPage === 'mission-detail' && activeMission && (
        <MissionDetailPage
          mission={activeMission}
          towers={towers}
          scans={scans}
          logs={logs}
          status={status}
          onBackToMissions={() => setCurrentPage('missions')}
          onGoHome={() => setCurrentPage('home')}
          onControlMission={handleControlMission}
          onUpdateMission={handleUpdateMission}
          onAddTower={handleAddTower}
        />
      )}

      {currentPage === 'mission-detail' && !activeMission && (
        <div className="mx-auto flex h-full max-w-[600px] items-center justify-center">
          <div className="aero-float rounded-[24px] p-8 text-center">
            <h2 className="text-base font-bold text-[#0F172A]">No Mission Selected</h2>
            <p className="mt-1.5 text-xs text-[#64748B]">
              Create a mission from the Mission Planner once the Raspberry Pi daemon is connected.
            </p>
            <button
              onClick={() => setCurrentPage('missions')}
              className="mt-4 rounded-full bg-[#0F172A] px-4 py-2 text-xs font-semibold text-white"
            >
              Go to Missions
            </button>
          </div>
        </div>
      )}

      {currentPage === 'registry' && (
        <RegistryPage
          operators={operators}
          bands={bands}
          daemonOnline={daemonOnline}
          onBack={() => setCurrentPage('home')}
          onToggleBand={handleToggleBand}
          onAddOperator={handleAddOperator}
          onAddBand={handleAddBand}
          onSeedDefaults={handleSeedRegistryDefaults}
        />
      )}

      {currentPage === 'device' && (
        <DeviceMonitoringPage
          status={status}
          onBack={() => setCurrentPage('home')}
        />
      )}

      {/* Honest Hardware Daemon Connection Banner (shown when C backend is unreachable) */}
      {!daemonOnline && (
        <div className="pointer-events-auto fixed bottom-5 left-1/2 z-[650] flex -translate-x-1/2 items-center gap-3 rounded-full border border-[#FECDD3] bg-white/95 px-4 py-2 shadow-[0_10px_28px_rgba(15,23,42,0.12)] backdrop-blur-md">
          <WifiOff className="h-3.5 w-3.5 shrink-0 text-[#E11D48]" />
          <span className="text-[11px] font-medium text-[#0F172A] whitespace-nowrap">
            Waiting for <span className="font-mono font-semibold">cellular_discovery_d</span> on{' '}
            <span className="font-mono text-[#64748B]">/api/status</span>
          </span>
          <button
            onClick={() => {
              setRetrying(true);
              void loadAllFromDaemon();
            }}
            disabled={retrying}
            className="inline-flex items-center gap-1 rounded-full bg-[#0F172A] px-2.5 py-1 text-[10.5px] font-semibold text-white hover:bg-[#1E293B] disabled:opacity-60 whitespace-nowrap"
          >
            <RefreshCw className={`h-3 w-3 ${retrying ? 'animate-spin' : ''}`} />
            Retry
          </button>
        </div>
      )}
    </FloatingShell>
  );
}
