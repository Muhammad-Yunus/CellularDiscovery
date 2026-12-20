/**
 * @license
 * SPDX-License-Identifier: Apache-2.0
 */
import { useEffect, useMemo, useState } from 'react';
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

export default function App() {
  const [currentPage, setCurrentPage] = useState<AppPage>('home');
  const [selectedMissionId, setSelectedMissionId] = useState<number>(79);
  const [selectedTowerId, setSelectedTowerId] = useState<string | null>('TWR-BKS-001');
  const [globalSearch, setGlobalSearch] = useState('');

  const [missions, setMissions] = useState<Mission[]>([]);
  const [towers, setTowers] = useState<Tower[]>([]);
  const [scans, setScans] = useState<ScanRecord[]>([]);
  const [logs, setLogs] = useState<MissionLog[]>([]);
  const [bands, setBands] = useState<BandMaster[]>([]);
  const [operators, setOperators] = useState<OperatorMaster[]>([]);
  const [status, setStatus] = useState<SystemStatus | null>(null);
  const [loading, setLoading] = useState(true);

  useEffect(() => {
    let active = true;
    const loadInitial = async () => {
      try {
        const [mList, tList, sList, bList, opList, sysStatus] = await Promise.all([
          api.getMissions(),
          api.getMissionTowers(),
          api.getScans(),
          api.getBands(),
          api.getOperators(),
          api.getStatus(),
        ]);
        const lList = await api.getMissionLogs(79);
        if (!active) return;
        setMissions(mList);
        setTowers(tList);
        setScans(sList);
        setBands(bList);
        setOperators(opList);
        setStatus(sysStatus);
        setLogs(lList);
      } finally {
        if (active) setLoading(false);
      }
    };
    loadInitial();

    const unsubscribe = api.subscribeTelemetry((nextStatus) => {
      if (active) setStatus(nextStatus);
    });

    return () => {
      active = false;
      unsubscribe();
    };
  }, []);

  // Load mission logs when switching selected mission
  useEffect(() => {
    api.getMissionLogs(selectedMissionId).then((mLogs) => {
      setLogs((prev) => {
        const others = prev.filter((l) => l.mission_id !== selectedMissionId);
        return [...mLogs, ...others];
      });
    });
  }, [selectedMissionId]);

  const activeMission = useMemo(() => {
    return (
      missions.find((m) => m.id === selectedMissionId) ||
      missions.find((m) => m.status === 'RUNNING') ||
      missions[0] ||
      null
    );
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

  if (loading || !status || !activeMission) {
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

  // Pages with their own inline search bars suppress the global header search icon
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

      {currentPage === 'mission-detail' && (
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

      {currentPage === 'registry' && (
        <RegistryPage
          operators={operators}
          bands={bands}
          onBack={() => setCurrentPage('home')}
          onToggleBand={handleToggleBand}
          onAddOperator={handleAddOperator}
          onAddBand={handleAddBand}
        />
      )}

      {currentPage === 'device' && (
        <DeviceMonitoringPage
          status={status}
          onBack={() => setCurrentPage('home')}
        />
      )}
    </FloatingShell>
  );
}
