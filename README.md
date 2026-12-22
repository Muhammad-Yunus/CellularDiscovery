<p align="center">
  <img src="docs/logo.svg" alt="Cellular Discovery Logo" width="96" height="96" />
</p>

<h1 align="center">Cellular Discovery</h1>

<p align="center">
  <strong>Drone-mounted Passive 4G LTE &amp; 5G NR RF Scanner dengan Pure C11 Daemon untuk Raspberry Pi Zero 2 W</strong>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Backend-Pure%20C11-00599C?style=for-the-badge&logo=c&logoColor=white" alt="Pure C11" />
  <img src="https://img.shields.io/badge/Frontend-React%2019-61DAFB?style=for-the-badge&logo=react&logoColor=black" alt="React 19" />
  <img src="https://img.shields.io/badge/TypeScript-7.x-3178C6?style=for-the-badge&logo=typescript&logoColor=white" alt="TypeScript" />
  <img src="https://img.shields.io/badge/Tailwind%20CSS-v4-38BDF8?style=for-the-badge&logo=tailwindcss&logoColor=white" alt="Tailwind CSS v4" />
  <img src="https://img.shields.io/badge/Vite-8.x-646CFF?style=for-the-badge&logo=vite&logoColor=white" alt="Vite 8" />
  <img src="https://img.shields.io/badge/Database-SQLite3%20WAL-003B57?style=for-the-badge&logo=sqlite&logoColor=white" alt="SQLite3 WAL" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Raspberry%20Pi%20Zero%202%20W-C51A4A?style=flat-square&logo=raspberrypi&logoColor=white" alt="Raspberry Pi Zero 2 W" />
  <img src="https://img.shields.io/badge/Arch-arm64%20%7C%20armv7l%20%7C%20amd64%20%7C%20armv6l-475569?style=flat-square" alt="Architectures" />
  <img src="https://img.shields.io/badge/4G%20LTE-HackRF%20One%20%7C%20RTL--SDR%20V3-C5F868?style=flat-square&labelColor=0F172A" alt="4G LTE SDR" />
  <img src="https://img.shields.io/badge/5G%20NR-AT%20Modem%20%7C%20free5GRAN-38BDF8?style=flat-square&labelColor=0F172A" alt="5G NR" />
  <img src="https://img.shields.io/badge/GPS-u--blox%20NEO--M8N-F59E0B?style=flat-square&labelColor=0F172A" alt="u-blox NEO-M8N" />
  <img src="https://img.shields.io/badge/Telemetry-REST%20%2B%20SSE-10B981?style=flat-square&labelColor=0F172A" alt="REST + SSE" />
</p>

---

**Cellular Discovery** adalah platform pemindaian sinyal seluler pasif berbasis drone yang dirancang khusus agar ringan, *thread-safe*, *memory-safe*, dan tahan gangguan saat berjalan di perangkat terbatas seperti **Raspberry Pi Zero 2 W**. Seluruh data berasal langsung dari perangkat keras RF dan GPS nyata (tanpa data simulasi atau mock).

### Highlight Utama

- **Dual-RAT Modular Scanning (4G LTE & 5G NR)** — Mendukung rotasi otomatis seluruh band aktif lintas operator (`LTE` + `NR`) tanpa mengganggu jalur 4G saat modul 5G belum terpasang.
- **Hot-Plug Auto-Probe Hardware** — Deteksi otomatis **HackRF One** (prioritas 1, 20 MHz wideband, decode penuh MIB+SIB1) atau **RTL-SDR Blog V3** (prioritas 2, 1.92 MSPS, PSS/SSS/MIB `PENDING_SIB1`).
- **Dual-Engine 5G NR** — Prioritas 1 via **5G AT Modem** (`AT+QENG="servingcell"` & `"neighbourcell"`, SA/NSA, konversi resmi 3GPP TS 38.104 `NR-ARFCN → MHz`), prioritas 2 opsional via **`free5GRAN`** (membutuhkan SDR wideband & konfigurasi `-C`).
- **Geofence Haversine Otomatis** — Perekaman RF terikat posisi GPS real-time dari **u-blox NEO-M8N** (auto-baud `9600 → 115200 → 38400 → 57600`) dan jarak ke koordinat tower misi.
- **Resilient & Pi-Friendly** — Pure C11 daemon (`execvp` tanpa shell), watchdog proses (`setpgid` + `kill(-pid)`), backoff eksponensial per-RAT, SQLite3 WAL dengan batas ukuran log/journal, batas RAM `MemoryMax=180M` via `systemd`, dan logging terstruktur ke `journald`.

---

## Screenshots

<p align="center">
  <img src="docs/dashboard.png" alt="Cellular Discovery Live GIS Dashboard" width="100%" />
  <br />
  <sub><strong>Live GIS Dashboard</strong> — Peta interaktif Leaflet, status geofence, filter RAT (4G LTE / 5G NR), dan indikator kesiapan GPS/SDR real-time.</sub>
</p>

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/scan-history.png" alt="Cellular Discovery Scan History" />
      <br />
      <sub><strong>Scan History &amp; Export</strong> — Riwayat pengukuran terfilter per RAT, misi, tower, dan waktu dengan ekspor CSV &amp; GeoJSON.</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/mission-planner.png" alt="Cellular Discovery Mission Planner" />
      <br />
      <sub><strong>Mission Planner</strong> — Pengelolaan misi survei multi-tower, status operasi, dan filter band 4G LTE / 5G NR.</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/registry.png" alt="Operators & Frequency Bands Registry" />
      <br />
      <sub><strong>Operators &amp; Frequency Bands Registry</strong> — Master direktori PLMN Indonesia (MCC 510) dan toggle band 4G LTE / 5G NR aktif.</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/device-monitoring.png" alt="Device Monitoring" />
      <br />
      <sub><strong>Device Monitoring</strong> — Telemetri langsung u-blox NEO-M8N GPS (UART0), dongle SDR, dan kesehatan sistem Raspberry Pi.</sub>
    </td>
  </tr>
</table>

---

## Project Structure

```text
.
├── .github/
│   └── workflows/
│       └── build-release.yml      # CI/CD: build frontend, backend (amd64/arm64/armv7l) & release ZIP
├── backend/                       # Pure C11 daemon (cellular_discovery_d)
│   ├── include/
│   │   ├── daemon.h               # Konfigurasi global, struct telemetri, API DB/thread/HTTP
│   │   ├── rf_source.h            # Antarmuka modular driver SDR (HackRF One / RTL-SDR V3)
│   │   └── nr_scanner.h           # Antarmuka modular dual-engine 5G NR (AT modem / free5GRAN)
│   ├── src/
│   │   ├── main.c                 # Entry point, validasi CLI ketat, lifecycle & signal handler
│   │   ├── http_server.c          # libmicrohttpd REST API, SSE /api/stream, static server ./www
│   │   ├── db.c                   # SQLite3 WAL (thread-safe mutex, parameterized queries, seeding)
│   │   ├── gps_nmea.c             # Thread UART NMEA parser (GGA/RMC, checksum, auto-baud, stale fix)
│   │   ├── rf_source.c            # Auto-probe USB sysfs/librtlsdr (deteksi DFU HackRF, hot-plug)
│   │   ├── sdr_scanner.c          # Thread unified dual-RAT loop & runner srsRAN_4G cell_search
│   │   ├── nr_scanner.c           # Engine 5G NR AT modem (+QENG) & adapter opsional free5GRAN
│   │   ├── sys_health.c           # Monitoring CPU, RAM, suhu SoC, disk, WAL checkpoint berkala
│   │   └── json_util.c            # String buffer dinamis (OOM-safe), JSON parser & Haversine
│   ├── Makefile                   # Build strict (-O2 -Wall -Wextra -Werror -std=gnu11)
│   ├── schema_seed.sql            # Skema SQLite3 & master seed 6 operator MCC 510 Indonesia
│   └── cellular_discovery_d.service
├── deploy/                        # Script instalasi & operasional Linux / Raspberry Pi OS
│   ├── install.sh                 # Installer otomatis (validasi arg, udev, backup DB, systemd)
│   ├── healthcheck.sh             # Audit runtime (service, API, NR status, SQLite, USB, UART)
│   ├── uninstall.sh               # Uninstaller aman (default menyimpan database SQLite)
│   └── README.md                  # Panduan operasional bundle rilis
├── docs/                          # Dokumentasi visual & screenshot aplikasi
│   ├── logo.svg
│   ├── dashboard.png
│   ├── scan-history.png
│   ├── mission-planner.png
│   ├── registry.png
│   └── device-monitoring.png
├── public/
│   └── assets/
│       └── operators/             # 6 logo resmi operator seluler Indonesia (di-track git)
├── src/                           # Frontend React 19 + TypeScript + Tailwind CSS v4
│   ├── components/
│   │   ├── FloatingShell.tsx      # Navigation rail, top KPI bar & floating shell layout
│   │   ├── GisMap.tsx             # Peta Leaflet interaktif, geofence ring & marker tower/drone
│   │   ├── OperatorLogo.tsx       # Render logo operator seluler Indonesia
│   │   └── RfPreviewVisual.tsx    # Visualisasi ringkas spektrum & status RF
│   ├── pages/
│   │   ├── HomeDashboard.tsx      # Dashboard live telemetri & kontrol cepat
│   │   ├── ScanHistoryPage.tsx    # Tabel riwayat scan, filter & ekspor CSV/GeoJSON
│   │   ├── MissionsPage.tsx       # Manajemen misi survei & geofence
│   │   ├── MissionDetailPage.tsx  # Detail rute tower, kontrol START/PAUSE/STOP & log misi
│   │   ├── RegistryPage.tsx       # Master data operator MCC/MNC & toggle band LTE/NR
│   │   └── DeviceMonitoringPage.tsx # Status Raspberry Pi, GPS, SDR, 5G NR & daemon
│   ├── services/
│   │   └── api.ts                 # Klien REST API & langganan SSE real-time
│   ├── types/
│   │   └── telemetry.ts           # Definisi tipe TypeScript kontrak backend
│   ├── utils/
│   │   └── geo.ts                 # Utilitas koordinat, formatting & pemetaan operator
│   ├── App.tsx
│   ├── index.css
│   └── main.tsx
├── index.html
├── metadata.json
├── package.json
├── tsconfig.json
└── vite.config.ts
```

---

## System Architecture

```mermaid
flowchart TB
    subgraph HW["Hardware Layer (Drone Payload)"]
        GPS["u-blox NEO-M8N\nUART0 /dev/ttyAMA0"]
        HACKRF["HackRF One (1d50:6089)\n20 MHz Wideband · MIB+SIB1"]
        RTLSDR["RTL-SDR Blog V3 (0bda:2838)\n1.92 MSPS · MIB Only"]
        MODEM5G["5G AT Modem\n/dev/ttyUSB2 · AT+QENG"]
        F5G["free5GRAN (Opsional)\nWideband SDR + -C cfg"]
    end

    subgraph DAEMON["Pure C11 Daemon — cellular_discovery_d (MemoryMax=180M)"]
        direction TB
        GPST["GPS Thread\n(gps_nmea.c)\nAuto-baud + Stale Check"]
        RFPROBE["RF Auto-Probe\n(rf_source.c)\nHackRF > RTL-SDR"]
        NRENGINE["5G NR Engine\n(nr_scanner.c)\nModem AT > free5GRAN"]
        SCANT["Unified Dual-RAT Scanner\n(sdr_scanner.c)\nGeofence + Band Rotation"]
        HEALTH["Health Thread\n(sys_health.c)\nCPU/RAM/Temp/WAL"]
        DB[("SQLite3 WAL\n(db.c)\nMutex + 8MB Journal Cap")]
        HTTP["libmicrohttpd Server\n(http_server.c)\nREST API + SSE + Static ./www"]
    end

    subgraph UI["Embedded Web UI (React 19 + Vite + Leaflet)"]
        DASH["Live GIS Dashboard"]
        HIST["Scan History\nCSV / GeoJSON Export"]
        MISS["Missions & Geofence"]
        REG["Operator & Band Registry"]
        MON["Device Monitoring"]
    end

    GPS -->|"NMEA GGA/RMC"| GPST
    HACKRF -->|"SoapySDR / srsran_cell_search"| RFPROBE
    RTLSDR -->|"SoapySDR / srsran_cell_search"| RFPROBE
    MODEM5G -->|"flock + Read-Only AT"| NRENGINE
    F5G -->|"fork/execvp"| NRENGINE

    RFPROBE --> SCANT
    NRENGINE --> SCANT
    GPST -->|"state_lock snapshot"| SCANT
    SCANT -->|"db_lock parameterized INSERT"| DB
    HEALTH -->|"Passive WAL Checkpoint"| DB
    HEALTH --> HTTP
    DB <--> HTTP

    HTTP <-->|"HTTP REST & 1Hz SSE /api/stream"| UI
    UI --- DASH
    UI --- HIST
    UI --- MISS
    UI --- REG
    UI --- MON
```

### Alur Ringkas Dual-RAT

1. **Startup & Auto-Probe**: `cellular_discovery_d` memvalidasi argumen CLI, membuka SQLite3 dalam mode **WAL**, melakukan seeding idempoten operator/band Indonesia (MCC `510`), dan menjalankan 3 thread pekerja (`gps`, `sdr`, `health`) bersama server HTTP/SSE.
2. **Geofence Gate**: Thread `sdr_scanner.c` menghitung jarak Haversine antara koordinat GPS valid terbaru dan daftar tower pada misi berstatus `RUNNING`. Pemindaian RF aktif hanya ketika posisi berada di dalam radius (`INSIDE`).
3. **Rotasi Band Lintas Operator**: Seluruh band aktif (`LTE` dan `NR`) diputar bergantian dengan *exponential backoff* per-RAT (`1s → 15s`). Setiap hasil decode melakukan *re-snapshot* GPS terbaru sebelum commit ke SQLite3.
4. **Streaming Real-Time**: Frontend React menerima snapshot telemetri setiap 1 detik lewat Server-Sent Events (`/api/stream`) serta melakukan aksi CRUD lewat endpoint REST (`/api/missions`, `/api/towers`, `/api/scans`, `/api/bands`, `/api/operators`, `/api/registry/seed`).

---

## Tech Stack

| Layer | Teknologi | Peran |
| :--- | :--- | :--- |
| **Backend Daemon** | Pure C11 (`gcc`, `gnu11`, `pthreads`) | Service ringan rendah RAM untuk Raspberry Pi Zero 2 W |
| **HTTP & Realtime** | `libmicrohttpd` | REST API, Server-Sent Events (`/api/stream`), static file server `./www` |
| **Database** | SQLite3 (`WAL`, `synchronous=NORMAL`) | Penyimpanan misi, tower, hasil scan, log, operator & band |
| **4G LTE Stack** | `srsRAN_4G` (`srsran_cell_search`) + SoapySDR | Pemindaian sel 4G LTE via HackRF One / RTL-SDR Blog V3 |
| **5G NR Stack** | Read-only AT (`+QENG`) / `free5GRAN` (opsional) | Pemindaian 5G NR SA/NSA tanpa mengganggu jalur LTE |
| **GPS Telemetry** | POSIX `termios` + `poll` NMEA parser | Parsing `$G*GGA`/`$G*RMC` dari u-blox NEO-M8N |
| **Frontend UI** | React 19, TypeScript, Vite 8, Tailwind CSS v4 | SPA modern yang disajikan langsung oleh daemon C |
| **Mapping & Icons** | Leaflet 1.9, Lucide React | Visualisasi GIS interaktif, radius geofence, dan ikon UI |
| **Ops & CI/CD** | `systemd`, `journald`, Bash, GitHub Actions, Docker QEMU | Cross-build (`amd64`, `arm64`, `armv7l`) & paket rilis ZIP |

---

## How to Build

### 1. Prasyarat Lokal

- **Frontend**: Node.js 22+ dan `npm`
- **Backend C (Debian / Ubuntu / Raspberry Pi OS)**:
  ```bash
  sudo apt-get update
  sudo apt-get install -y --no-install-recommends \
    build-essential pkg-config libmicrohttpd-dev libsqlite3-dev librtlsdr-dev
  ```
- **Opsional (untuk scanning 4G LTE aktif)**: `soapysdr-tools`, `soapysdr-module-hackrf`, `soapysdr-module-rtlsdr`, serta binary `srsran_cell_search` dari `srsRAN_4G` (mode ringan: `cmake ../ -DENABLE_GUI=OFF -DENABLE_SRSUE=OFF -DENABLE_SRSENB=OFF`).

### 2. Build Frontend (`dist/`)

```bash
npm install
npm run lint   # type-check TypeScript (tsc --noEmit)
npm run build  # output ke ./dist
```

### 3. Build Backend Pure C (`cellular_discovery_d`)

```bash
cd backend
make clean
make
```

> `Makefile` otomatis mendeteksi `librtlsdr` lewat `pkg-config`; jika tidak ada, `rf_source.c` otomatis fallback ke pemindaian USB `/sys/bus/usb/devices` tanpa dependensi tambahan.

### 4. Build Otomatis via GitHub Actions

Workflow `.github/workflows/build-release.yml` otomatis membangun dan mengemas:
- `www/` — bundle React produksi
- `bin/linux-amd64/`, `bin/linux-arm64/`, `bin/linux-armv7l/` — binary daemon Pure C
- `backend/` — source code lengkap (untuk compile native otomatis pada Pi Zero original `armv6l`)
- `scripts/` — `install.sh`, `healthcheck.sh`, `uninstall.sh`
- `VERSION` & `SHA256SUMS`

---

## How to Deploy

### Opsi A — Deploy dari Bundle Rilis (Direkomendasikan untuk Raspberry Pi Zero 2 W)

```bash
# 1. Ekstrak arsip rilis
unzip cellular-discovery-<version>.zip
cd cellular-discovery-<version>

# 2. (Opsional) Verifikasi checksum
sha256sum -c cellular-discovery-<version>.zip.sha256

# 3. Jalankan installer otomatis
sudo ./scripts/install.sh
```

Contoh dengan opsi hardware kustom:

```bash
sudo ./scripts/install.sh \
  --port 8080 \
  --gps-dev /dev/ttyAMA0 \
  --gps-baud 0 \
  --rf-mode auto \
  --nr-mode auto \
  --scan-frames 200 \
  --ppm 2
```

| Flag Installer | Default | Keterangan |
| :--- | :--- | :--- |
| `--prefix <dir>` | `/opt/cellular-discovery` | Direktori instalasi & database |
| `--port <port>` | `8080` | Port Web UI & API |
| `--gps-dev <path>` | `/dev/ttyAMA0` | Port UART GPS u-blox NEO-M8N |
| `--gps-baud <baud>` | `0` | `0` = auto-probe (`9600/115200/38400/57600`) |
| `--rf-mode <mode>` | `auto` | `auto` (HackRF > RTL-SDR), `hackrf`, atau `rtlsdr` |
| `--gain-db <float>` | *(auto)* | Override gain RF (`0..90` dB) |
| `--scan-frames <int>` | `200` | Jumlah frame per irisan EARFCN (`20..2000`) |
| `--nr-mode <mode>` | `auto` | `auto` (AT Modem > free5GRAN), `modem`, `free5gran`, `off` |
| `--nr-modem-dev <path>` | *(auto)* | Port serial modem 5G AT eksplisit (mis. `/dev/ttyUSB2`) |
| `--nr-cfg <path>` | *(kosong)* | Path file konfigurasi `libconfig` untuk `free5GRAN` |
| `--force-build` | `off` | Paksa kompilasi native dari `backend/` |

### Opsi B — Jalankan Langsung di Laptop Linux (`x86_64`) untuk Pengujian

```bash
./backend/cellular_discovery_d \
  -p 8080 \
  -w ./dist \
  -d ./cellular_discovery.db \
  -g /dev/ttyAMA0 \
  -M auto \
  -R auto
```

Buka UI melalui browser di: `http://<ip-perangkat>:8080`

### Monitoring & Health Check

```bash
# Audit menyeluruh (service, API, status 5G NR, SQLite integrity, USB SDR, GPS, suhu SoC)
sudo /opt/cellular-discovery/scripts/healthcheck.sh --port 8080

# Tracing log real-time ([main], [gps], [rf], [lte], [nr], [scanner], [db], [http])
sudo journalctl -u cellular_discovery_d.service -f

# Status & konsumsi memori daemon
sudo systemctl status cellular_discovery_d.service

# Seed ulang master data operator Indonesia (idempotent)
curl -X POST http://127.0.0.1:8080/api/registry/seed
```

### Uninstall

```bash
# Hapus aplikasi & service, simpan database SQLite
sudo /opt/cellular-discovery/scripts/uninstall.sh

# Hapus seluruhnya termasuk database SQLite
sudo /opt/cellular-discovery/scripts/uninstall.sh --purge-data
```

> Untuk detail persiapan hardware (wiring UART0, blacklist DVB-T `dvb_usb_rtl28xxu`, udev rules HackRF/RTL-SDR, dan troubleshooting), lihat [`deploy/README.md`](deploy/README.md).
