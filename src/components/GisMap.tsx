import React, { useEffect, useRef, useState } from 'react';
import L from 'leaflet';
import { Crosshair, Layers, Minus, Plus } from 'lucide-react';
import { RouteWaypoint, ScanRecord, Tower } from '../types/telemetry';
import { getOperatorColor } from '../utils/geo';

interface GisMapProps {
  towers: Tower[];
  scans?: ScanRecord[];
  routeWaypoints?: RouteWaypoint[];
  droneLat: number;
  droneLon: number;
  droneHeading?: number;
  droneLabel?: string;
  geofenceRadiusM: number;
  selectedTowerId?: string | null;
  onSelectTower?: (tower: Tower) => void;
  showNumberedRoute?: boolean;
  controlsPosition?: 'right' | 'top-right';
  fitKey?: string | number;
  className?: string;
}

type LayerMode = 'light-gray' | 'street' | 'offline';

const TILE_CONFIGS: Record<
  Exclude<LayerMode, 'offline'>,
  { url: string; refUrl?: string; attr: string; className?: string }
> = {
  'light-gray': {
    url: 'https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Light_Gray_Base/MapServer/tile/{z}/{y}/{x}',
    refUrl:
      'https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Light_Gray_Reference/MapServer/tile/{z}/{y}/{x}',
    attr: 'Tiles &copy; Esri',
  },
  street: {
    url: 'https://tile.openstreetmap.org/{z}/{x}/{y}.png',
    attr: '&copy; OpenStreetMap',
    className: 'aero-osm-tiles',
  },
};

export const GisMap: React.FC<GisMapProps> = ({
  towers,
  scans = [],
  routeWaypoints,
  droneLat,
  droneLon,
  droneHeading = 0,
  droneLabel = 'Passive RF',
  geofenceRadiusM,
  selectedTowerId,
  onSelectTower,
  showNumberedRoute = false,
  controlsPosition = 'right',
  fitKey,
  className = 'h-full w-full',
}) => {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const mapRef = useRef<L.Map | null>(null);
  const baseLayerRef = useRef<L.TileLayer | null>(null);
  const refLayerRef = useRef<L.TileLayer | null>(null);
  const overlayGroupRef = useRef<L.LayerGroup | null>(null);
  const droneMarkerRef = useRef<L.Marker | null>(null);
  const onSelectTowerRef = useRef(onSelectTower);
  onSelectTowerRef.current = onSelectTower;

  const [layerMode, setLayerMode] = useState<LayerMode>('street');
  const [layersMenuOpen, setLayersMenuOpen] = useState(false);

  // Initialize full-bleed Leaflet map once
  useEffect(() => {
    if (!containerRef.current || mapRef.current) return;

    const map = L.map(containerRef.current, {
      center: [droneLat, droneLon],
      zoom: 15,
      zoomControl: false,
      attributionControl: true,
    });

    const cfg = TILE_CONFIGS.street;
    baseLayerRef.current = L.tileLayer(cfg.url, {
      attribution: cfg.attr,
      className: cfg.className,
      maxZoom: 19,
    }).addTo(map);

    overlayGroupRef.current = L.layerGroup().addTo(map);
    mapRef.current = map;

    const resizeTimer = window.setTimeout(() => map.invalidateSize(), 100);

    return () => {
      window.clearTimeout(resizeTimer);
      map.remove();
      mapRef.current = null;
      baseLayerRef.current = null;
      refLayerRef.current = null;
      overlayGroupRef.current = null;
      droneMarkerRef.current = null;
    };
  }, []);

  // Switch tile layer
  useEffect(() => {
    const map = mapRef.current;
    if (!map) return;
    if (baseLayerRef.current) {
      map.removeLayer(baseLayerRef.current);
      baseLayerRef.current = null;
    }
    if (refLayerRef.current) {
      map.removeLayer(refLayerRef.current);
      refLayerRef.current = null;
    }
    if (layerMode !== 'offline') {
      const cfg = TILE_CONFIGS[layerMode];
      baseLayerRef.current = L.tileLayer(cfg.url, {
        attribution: cfg.attr,
        className: cfg.className,
        maxZoom: layerMode === 'light-gray' ? 16 : 19,
      }).addTo(map);
      if (cfg.refUrl) {
        refLayerRef.current = L.tileLayer(cfg.refUrl, {
          maxZoom: 16,
        }).addTo(map);
      }
    }
  }, [layerMode]);

  // Fit bounds squarely in the open center area of the full-bleed map
  useEffect(() => {
    const map = mapRef.current;
    if (!map || towers.length === 0) return;
    const isDesktop = window.innerWidth >= 768;
    const pts: L.LatLngExpression[] = towers.map((t) => [t.lat, t.lon]);
    pts.push([droneLat, droneLon]);
    const bounds = L.latLngBounds(pts);
    map.fitBounds(bounds, {
      paddingTopLeft:
        controlsPosition === 'right' && isDesktop ? [445, 98] : [64, 72],
      paddingBottomRight:
        controlsPosition === 'right' && isDesktop ? [320, 175] : [64, 84],
      maxZoom: 15,
      animate: false,
    });
  }, [fitKey, towers.length, controlsPosition]);

  // Draw towers, geofences, measurement dots, and trajectory lines
  useEffect(() => {
    const group = overlayGroupRef.current;
    if (!group) return;
    group.clearLayers();

    const orderedPts = routeWaypoints && routeWaypoints.length > 0 ? routeWaypoints : towers;
    if (orderedPts.length > 0) {
      const lineCoords: L.LatLngExpression[] = [
        [droneLat, droneLon],
        ...orderedPts.map((t) => [t.lat, t.lon] as L.LatLngExpression),
      ];
      L.polyline(lineCoords, {
        color: '#0284C7',
        weight: 2.2,
        opacity: 0.72,
        dashArray: '5, 7',
      }).addTo(group);
    }

    // Color-coded RF measurement dots along flight path
    scans.forEach((s) => {
      const color = getOperatorColor(s.mno, `${s.mcc}-${s.mnc}`);
      L.circleMarker([s.lat, s.lon], {
        radius: 4.5,
        color: '#FFFFFF',
        weight: 1.5,
        fillColor: color,
        fillOpacity: 0.92,
      })
        .bindTooltip(
          `<div style="font-family:JetBrains Mono,monospace;font-size:10px;line-height:1.4;padding:1px 2px">
            <strong>${s.mno}</strong> (${s.mcc}-${s.mnc})<br/>
            ${s.band} · ${s.rsrp.toFixed(1)} dBm · Alt ${s.altitude_m.toFixed(1)}m
          </div>`,
          { direction: 'top', className: 'aero-map-label', opacity: 1 }
        )
        .addTo(group);
    });

    // Tower geofence radius circles and markers
    orderedPts.forEach((t, idx) => {
      const isSelected = t.tower_id === selectedTowerId;
      const numLabel = 'computed_order' in t ? (t as RouteWaypoint).computed_order : idx + 1;
      const circleColor =
        t.status === 'COMPLETED' ? '#84CC16' : t.status === 'SCANNING' ? '#0EA5E9' : '#64748B';

      L.circle([t.lat, t.lon], {
        radius: geofenceRadiusM,
        color: isSelected ? '#84CC16' : circleColor,
        weight: isSelected ? 2 : 1.5,
        dashArray: isSelected ? undefined : '4, 4',
        fillColor: isSelected ? '#BEF264' : circleColor,
        fillOpacity: isSelected ? 0.25 : 0.12,
      }).addTo(group);

      const bg = showNumberedRoute
        ? isSelected
          ? '#0F172A'
          : '#0284C7'
        : isSelected
        ? '#0284C7'
        : '#0F172A';
      const ring = isSelected
        ? '0 0 0 5px rgba(217,249,157,0.9)'
        : '0 4px 12px rgba(15,23,42,0.22)';

      const iconHtml = showNumberedRoute
        ? `<div style="width:30px;height:30px;border-radius:9999px;background:${bg};color:#fff;border:2.5px solid #fff;box-shadow:${ring};display:flex;align-items:center;justify-content:center;font-weight:700;font-size:11.5px;">${numLabel}</div>`
        : `<div style="width:34px;height:34px;border-radius:9999px;background:${bg};border:3px solid #fff;box-shadow:${ring};display:flex;align-items:center;justify-content:center;">
            <svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round">
              <path d="M4.9 19.1C1 15.2 1 8.8 4.9 4.9"/><path d="M7.8 16.2c-2.3-2.3-2.3-6.1 0-8.5"/>
              <circle cx="12" cy="12" r="2" fill="#BEF264" stroke="#BEF264"/>
              <path d="M16.2 7.8c2.3 2.3 2.3 6.1 0 8.5"/><path d="M19.1 4.9C23 8.8 23 15.1 19.1 19"/>
            </svg>
           </div>`;

      const marker = L.marker([t.lat, t.lon], {
        icon: L.divIcon({
          className: '',
          html: iconHtml,
          iconSize: showNumberedRoute ? [30, 30] : [34, 34],
          iconAnchor: showNumberedRoute ? [15, 15] : [17, 17],
        }),
      });

      // Short crisp tooltip positioned below selected marker to avoid hitting upper towers
      marker.bindTooltip(
        `<span style="color:#0F172A;font-weight:600">${t.tower_name}</span> <span style="color:#64748B;font-family:JetBrains Mono,monospace;font-size:9.5px;margin-left:3px">${t.tower_id}</span>`,
        {
          permanent: isSelected,
          direction: 'bottom',
          offset: [0, 22],
          className: 'aero-map-label',
        }
      );

      marker.on('click', () => {
        onSelectTowerRef.current?.(t);
      });
      marker.addTo(group);
    });
  }, [towers, scans, routeWaypoints, geofenceRadiusM, selectedTowerId, showNumberedRoute, droneLat, droneLon]);

  // Update live drone marker smoothly
  useEffect(() => {
    const map = mapRef.current;
    if (!map) return;

    const html = `
      <div style="position:relative;width:26px;height:26px;display:flex;align-items:center;justify-content:center;">
        <div class="drone-pulse-ring" style="position:absolute;inset:0;border-radius:9999px;background:rgba(132,204,22,0.45);"></div>
        <div style="position:relative;width:20px;height:20px;border-radius:9999px;background:#BEF264;border:2px solid #0F172A;display:flex;align-items:center;justify-content:center;box-shadow:0 3px 10px rgba(15,23,42,0.25);transform:rotate(${droneHeading}deg);">
          <svg width="9" height="9" viewBox="0 0 24 24" fill="#0F172A"><polygon points="12,2 21,21 12,17 3,21"/></svg>
        </div>
      </div>
    `;

    const icon = L.divIcon({
      className: '',
      html,
      iconSize: [26, 26],
      iconAnchor: [13, 13],
    });

    if (!droneMarkerRef.current) {
      droneMarkerRef.current = L.marker([droneLat, droneLon], { icon, zIndexOffset: 1000 })
        .bindTooltip(
          `<span style="font-weight:600">${droneLabel}</span> <span style="color:#64748B;font-size:9.5px;margin-left:3px">MOVING</span>`,
          { direction: 'top', offset: [0, -14], className: 'aero-map-label' }
        )
        .addTo(map);
    } else {
      droneMarkerRef.current.setLatLng([droneLat, droneLon]);
      droneMarkerRef.current.setIcon(icon);
    }
  }, [droneLat, droneLon, droneHeading, droneLabel]);

  const handleZoomIn = () => mapRef.current?.zoomIn();
  const handleZoomOut = () => mapRef.current?.zoomOut();
  const handleLocateDrone = () => mapRef.current?.setView([droneLat, droneLon], 16, { animate: true });

  return (
    <div className={`relative overflow-hidden ${className}`}>
      {layerMode === 'offline' && (
        <div
          className="pointer-events-none absolute inset-0 z-0"
          style={{
            backgroundColor: '#F1F5F9',
            backgroundImage:
              'linear-gradient(to right, #E2E8F0 1px, transparent 1px), linear-gradient(to bottom, #E2E8F0 1px, transparent 1px)',
            backgroundSize: '36px 36px',
          }}
        />
      )}

      <div ref={containerRef} className="h-full w-full" />

      {/* Subtle Cool Sky Glaze over street tiles — shifts warm beige OSM toward calm Aero Tower blue-white */}
      {layerMode === 'street' && (
        <div
          className="pointer-events-none absolute inset-0 z-[200]"
          style={{ backgroundColor: 'rgba(232, 243, 252, 0.24)' }}
          aria-hidden="true"
        />
      )}

      {/* Right Floating Map Controls Pill — Exact image_b9014939.png geometry */}
      <div
        className={`absolute z-[400] flex flex-col items-center rounded-full bg-white p-1 shadow-[0_6px_22px_rgba(15,23,42,0.08)] ${
          controlsPosition === 'right' ? 'right-3.5 top-[72px] md:right-4' : 'right-3.5 top-3.5'
        }`}
      >
        <button
          onClick={handleZoomIn}
          className="flex h-9 w-9 items-center justify-center rounded-full text-[#475569] transition-colors hover:bg-slate-100 hover:text-[#0F172A]"
          title="Zoom in"
          aria-label="Zoom in"
        >
          <Plus className="h-4 w-4" strokeWidth={1.7} />
        </button>
        <button
          onClick={handleZoomOut}
          className="flex h-9 w-9 items-center justify-center rounded-full text-[#475569] transition-colors hover:bg-slate-100 hover:text-[#0F172A]"
          title="Zoom out"
          aria-label="Zoom out"
        >
          <Minus className="h-4 w-4" strokeWidth={1.7} />
        </button>
        <button
          onClick={handleLocateDrone}
          className="flex h-9 w-9 items-center justify-center rounded-full text-[#475569] transition-colors hover:bg-[#D9F99D]/70 hover:text-[#0F172A]"
          title="Locate Drone (NEO-M8N GPS)"
          aria-label="Locate Drone"
        >
          <Crosshair className="h-[16px] w-[16px]" strokeWidth={1.7} />
        </button>
        <div className="my-0.5 h-px w-5 bg-[#E2E8F0]" />
        <div className="relative">
          <button
            onClick={() => setLayersMenuOpen((v) => !v)}
            className={`flex h-9 w-9 items-center justify-center rounded-full transition-colors ${
              layersMenuOpen
                ? 'bg-[#DCF98E] text-[#0F172A]'
                : 'text-[#475569] hover:bg-slate-100 hover:text-[#0F172A]'
            }`}
            title="Map Layers"
            aria-label="Map Layers"
          >
            <Layers className="h-[16px] w-[16px]" strokeWidth={1.7} />
          </button>

          {layersMenuOpen && (
            <div className="aero-float absolute right-11 top-0 flex w-36 flex-col gap-1 rounded-xl p-1.5">
              {(
                [
                  { id: 'street', label: 'Soft Street' },
                  { id: 'light-gray', label: 'Light Gray GIS' },
                  { id: 'offline', label: 'Offline Grid' },
                ] as const
              ).map((opt) => (
                <button
                  key={opt.id}
                  onClick={() => {
                    setLayerMode(opt.id);
                    setLayersMenuOpen(false);
                  }}
                  className={`rounded-lg px-2.5 py-1.5 text-left text-xs font-medium transition-colors ${
                    layerMode === opt.id
                      ? 'bg-[#D9F99D] text-[#0F172A]'
                      : 'text-[#475569] hover:bg-slate-100'
                  }`}
                >
                  {opt.label}
                </button>
              ))}
            </div>
          )}
        </div>
      </div>
    </div>
  );
};
