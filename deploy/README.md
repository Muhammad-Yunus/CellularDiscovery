# Cellular Discovery — Panduan Instalasi & Operasi (Raspberry Pi OS)

Bundle rilis ini berisi seluruh paket siap pasang untuk **Cellular Discovery** (Passive RF & GPS drone scanner):

```text
cellular-discovery-<version>/
├── www/                  # Frontend React + Vite ter-compile (termasuk 6 logo operator Indonesia)
├── bin/
│   ├── linux-amd64/      # Binary Pure C daemon siap pakai (x86_64)
│   ├── linux-arm64/      # Binary Pure C daemon siap pakai (Raspberry Pi Zero 2 W / 3 / 4 / 5 64-bit)
│   └── linux-armv7l/     # Binary Pure C daemon siap pakai (Raspberry Pi OS 32-bit ARMv7)
├── backend/              # Source code Pure C lengkap + Makefile + schema_seed.sql (otomatis di-compile di Pi Zero armv6l)
├── scripts/
│   ├── install.sh        # Installer otomatis dengan logging, backup DB, hardware check & systemd
│   ├── healthcheck.sh    # Cek kesehatan runtime, API, SQLite integrity, USB SDR & UART0 GPS
│   └── uninstall.sh      # Uninstall aman (default menyimpan database SQLite)
├── VERSION               # Informasi versi & commit build
├── SHA256SUMS            # Checksum verifikasi integritas file bundle
└── README.md             # Panduan ini
```

> **Catatan Arsitektur Raspberry Pi Zero (Original `armv6l`):**
> Prebuilt `armv7l` tidak aman untuk CPU `armv6l` (bisa menyebabkan `SIGILL`). Karena itu, `scripts/install.sh` otomatis mendeteksi `armv6l` dan meng-compile binary native langsung dari folder `backend/` menggunakan GCC di Raspberry Pi Zero Anda.

---

## 1. Instalasi Cepat

```bash
# 1. Ekstrak file ZIP
unzip cellular-discovery-<version>.zip
cd cellular-discovery-<version>

# 2. (Opsional) Verifikasi checksum arsip sebelum ekstraksi:
# sha256sum -c cellular-discovery-<version>.zip.sha256

# 3. Jalankan installer
sudo ./scripts/install.sh
```

Log instalasi lengkap selalu tersimpan di:
```bash
/var/log/cellular-discovery-install.log
```

Setelah selesai, buka Web UI dari browser pada jaringan yang sama:
```text
http://<ip-raspberry-pi>:8080
```

---

## 2. Opsi Installer (`scripts/install.sh`)

```bash
sudo ./scripts/install.sh \
  --port 8080 \
  --gps-dev /dev/ttyAMA0 \
  --gps-baud 0 \
  --rf-mode auto \
  --sdr-bin srsran_cell_search \
  --ppm 2 \
  --sib1-burst
```

| Flag | Default | Fungsi |
| :--- | :--- | :--- |
| `--prefix <dir>` | `/opt/cellular-discovery` | Lokasi instalasi aplikasi & database |
| `--port <port>` | `8080` | Port HTTP server web UI & REST/SSE API |
| `--gps-dev <path>` | `/dev/ttyAMA0` | Device serial UART0 untuk u-blox NEO-M8N |
| `--gps-baud <baud>` | `0` | `0` = auto-probe (`9600 -> 115200 -> 38400 -> 57600`) |
| `--rf-mode <mode>` | `auto` | Sumber RF: `auto` (prioritas **HackRF One > RTL-SDR V3**), `hackrf`, atau `rtlsdr` |
| `--sdr-bin <path>` | `srsran_cell_search` | Nama atau path binary `srsRAN_4G` cell search |
| `--sdr-driver <name>` | *(auto)* | Override flag `-d` `srsRAN_4G` (default otomatis `soapy`) |
| `--sdr-args <args>` | *(auto)* | Override flag `-a` `srsRAN_4G` (default `driver=hackrf` / `driver=rtlsdr`) |
| `--gain-db <float>` | *(auto)* | Override gain RF dalam dB (default otomatis: **32.0 dB** HackRF, **45.0 dB** RTL-SDR) |
| `--scan-frames <int>` | `200` | Jumlah frame per potongan EARFCN (`-n`) agar tetap ringan di Pi |
| `--ppm <int>` | `2` | Metadata kalibrasi PPM untuk RTL-SDR V3 |
| `--sib1-burst` | off | Aktifkan retry frame lebih tinggi (`-S`) saat potongan EARFCN kosong |
| `--nr-mode <mode>` | `auto` | Engine 5G NR: `auto` (prioritas **5G AT Modem > free5GRAN**), `modem`, `free5gran`, atau `off` |
| `--nr-modem-dev <path>` | *(auto)* | Port serial modem 5G AT eksplisit (mis. `/dev/ttyUSB2`; otomatis skip port GPS) |
| `--nr-modem-baud <baud>` | `115200` | Baud rate serial modem 5G AT |
| `--nr-sdr-bin <name>` | `free5GRAN` | Binary opsional `free5GRAN` untuk passive 5G SA SDR |
| `--nr-cfg <path>` | *(kosong)* | Path file konfigurasi `libconfig` (`-C`) untuk `free5GRAN` |
| `--force-build` | off | Paksa compile ulang dari source `backend/` |
| `--skip-apt` | off | Lewati `apt-get` (jika offline / dependensi sudah terpasang) |
| `--skip-hardware-config` | off | Lewati blacklist DVB-T, udev rule & pengecekan UART0 |
| `--skip-checksum` | off | Lewati verifikasi `SHA256SUMS` |

Installer otomatis:
1. Mengecek ruang disk (minimal 250 MB), RAM, arsitektur CPU, dan integritas `SHA256SUMS`.
2. Menginstall dependensi runtime (`libmicrohttpd12`/`libmicrohttpd12t64`, `sqlite3`, `librtlsdr`, `rtl-sdr`, `curl`, `usbutils`) serta modul SoapySDR opsional (`soapysdr-tools`, `soapysdr-module-hackrf`, `soapysdr-module-rtlsdr`, `hackrf`), dan header build jika compile native diperlukan.
3. Menguji binary prebuilt (`-h` + `ldd`) dan otomatis fallback compile native jika ABI berbeda.
4. Memasang blacklist `dvb_usb_rtl28xxu` + udev rule RTL-SDR V3 (`/etc/udev/rules.d/20-rtlsdr.rules`) dan HackRF One (`/etc/udev/rules.d/53-hackrf.rules`).
5. Mem-backup database SQLite lama (`cellular_discovery.db.bak.<timestamp>`) sebelum upgrade.
6. Menulis & mengaktifkan service `systemd` (`cellular_discovery_d.service`, `MemoryMax=180M`, `Restart=always`).
7. Menjalankan verifikasi langsung `/api/status`, memicu `POST /api/registry/seed` (idempotent 6 operator Indonesia & 7 band), dan memastikan frontend `www/` merespons HTTP 200.

---

## 3. Persiapan Hardware Raspberry Pi Zero

### A. u-blox NEO-M8N GPS (UART0 `/dev/ttyAMA0`)
1. Wiring: `VCC -> 3.3V`, `GND -> GND`, `GPS TX -> GPIO15 (RXD0 / Pin 10)`, `GPS RX -> GPIO14 (TXD0 / Pin 8)`.
2. Pastikan konfigurasi boot:
   - Pada `/boot/firmware/config.txt` (Bookworm) atau `/boot/config.txt` (Bullseye):
     ```ini
     enable_uart=1
     dtoverlay=disable-bt
     ```
   - Matikan serial login shell lewat `sudo raspi-config` → **Interface Options → Serial Port** (`Login shell: No`, `Serial hardware: Yes`), lalu **reboot**.

### B. Sumber RF Modular & Auto-Probe (HackRF One / RTL-SDR Blog V3)
Daemon `cellular_discovery_d` memiliki arsitektur driver modular (`backend/src/rf_source.c`) yang melakukan **auto-probe USB tanpa mengunci perangkat** (aman untuk hot-plug). Pada mode default (`--rf-mode auto`), prioritas otomatis adalah:
1. **HackRF One (`1d50:6089`)** — 20 MHz wideband, `-d soapy -a driver=hackrf`, gain default **32.0 dB**, irisan **100 EARFCN**.
2. **RTL-SDR Blog V3 (`0bda:2838` / `0bda:2832`)** — 1.92 MSPS, `-d soapy -a driver=rtlsdr`, gain default **45.0 dB**, irisan **50 EARFCN**.

Installer otomatis menambahkan:
- `/etc/modprobe.d/blacklist-rtlsdr.conf` & `/etc/udev/rules.d/20-rtlsdr.rules` (RTL-SDR Blog V3)
- `/etc/udev/rules.d/53-hackrf.rules` (HackRF One)

Cek perangkat USB & modul SoapySDR:
```bash
lsusb | grep -iE '1d50:6089|0bda:283[28]'
SoapySDRUtil --find
```
Jika `dvb_usb_rtl28xxu` sempat ter-load sebelum instalasi, lakukan **reboot** sekali setelah install.

### C. `srsran_cell_search` (`srsRAN_4G`) & Realitas Teknis 4G LTE / 5G NR
- Web UI, GPS, dan SQLite tetap berjalan normal tanpa `srsran_cell_search`, tetapi scanning sel 4G LTE aktif membutuhkan `srsran_cell_search` (dibangun dengan dukungan SoapySDR) di `PATH` (mis. `/usr/local/bin/srsran_cell_search`).
- Saat membangun `srsRAN_4G` untuk Raspberry Pi, gunakan mode ringan:
  ```bash
  cmake ../ -DENABLE_GUI=OFF -DENABLE_SRSUE=OFF -DENABLE_SRSENB=OFF
  ```
- **Realitas Radio & Hardware (Jujur Tanpa Simulasi):**
  - **4G LTE dengan HackRF One (20 MHz):** Mampu menangkap bandwidth penuh carrier 4G LTE sehingga decode **PSS/SSS/MIB + SIB1 (`MCC`, `MNC`, `ECI`/`Cell ID`)** dapat berjalan penuh lewat `srsRAN_4G`. Catatan: beban CPU DSP 20 MHz sangat tinggi untuk Pi Zero single-core; **Pi Zero 2 W / Pi 4** sangat disarankan untuk kestabilan real-time.
  - **4G LTE dengan RTL-SDR Blog V3 (~2.4 MSPS):** Cukup untuk sinkronisasi **PSS/SSS/MIB** (PCI, EARFCN, DL Freq, RSRP/RSRQ/SNR). Karena SIB1 sering berada di luar passband 2 MHz, `cell_id` dicatat jujur sebagai `PENDING_SIB1`.
  - **5G NR Dual-Engine Modular (`backend/src/nr_scanner.c`):** Scanner otomatis berputar melewati **semua band aktif (`LTE` dan `NR`) lintas seluruh operator** tanpa mengganggu jalur 4G LTE:
    1. **Modem 5G AT (Prioritas 1 — paling ringan & ideal untuk drone Raspberry Pi Zero 2 W):** Auto-probe `/dev/ttyUSB2`, `ttyUSB3`, `ttyACM0`, dll. (tidak pernah mengambil port GPS UART0), membaca `AT+QENG="servingcell"` dan `"neighbourcell"` (read-only) untuk **5G SA maupun NSA/EN-DC** (`n40`, `n3`, `n1`, `n78`), lalu mengonversi `NR-ARFCN → MHz` memakai rumus resmi **3GPP TS 38.104**.
    2. **`free5GRAN` Passive SA SDR (Prioritas 2 — opsional):** Hanya aktif jika binary `free5GRAN`, file konfigurasi `-C <path>`, dan SDR wideband (HackRF One, bukan RTL-SDR V3) tersedia.
    - Jika tidak ada engine 5G NR yang terpasang, band `NR` dilewati otomatis sehingga scanning **4G LTE tetap berjalan penuh**.

---

## 4. Monitoring, Verifikasi & Seed Manual

```bash
# Cek status menyeluruh (service, API, jumlah operator/band, SQLite integrity, USB SDR, GPS, suhu)
sudo /opt/cellular-discovery/scripts/healthcheck.sh --port 8080

# Lihat log real-time daemon
sudo journalctl -u cellular_discovery_d.service -f

# Lihat status & memori daemon
sudo systemctl status cellular_discovery_d.service

# Seed manual master data operator Indonesia & band (idempotent, aman diulang)
curl -X POST http://127.0.0.1:8080/api/registry/seed

# Atau langsung via SQLite CLI
sudo sqlite3 /opt/cellular-discovery/data/cellular_discovery.db < /opt/cellular-discovery/schema_seed.sql
```

---

## 5. Troubleshooting Umum

| Gejala | Penyebab & Solusi |
| :--- | :--- |
| Service gagal start (`Address already in use`) | Port `8080` dipakai proses lain. Cek `sudo ss -tlnp \| grep 8080` atau install ulang dengan `--port 8081`. |
| Registry kosong | Pastikan Anda membuka UI dari `http://<ip-pi>:8080`, bukan dev preview. Klik **Load ID Defaults** atau jalankan `curl -X POST http://127.0.0.1:8080/api/registry/seed`. |
| GPS tetap `NO FIX` / offline | Pastikan `/dev/ttyAMA0` ada, `console=serial0` sudah dihapus dari `cmdline.txt`, dan modul NEO-M8N mendapat sinyal langit terbuka. |
| RTL-SDR / HackRF tidak terdeteksi | Cek `lsusb` dan `SoapySDRUtil --find`. Untuk RTL-SDR pastikan `/etc/modprobe.d/blacklist-rtlsdr.conf` ada lalu reboot; untuk HackRF pastikan `/etc/udev/rules.d/53-hackrf.rules` dan paket `soapysdr-module-hackrf` terpasang. |
| `SIGILL` pada binary prebuilt | Terjadi jika memakai binary ARMv7 di Pi Zero `armv6l`. Jalankan `sudo ./scripts/install.sh --force-build`. |
| `srsran_cell_search not found` | Install `srsRAN_4G` cell search (dengan SoapySDR) ke `/usr/local/bin` atau jalankan installer dengan `--sdr-bin /path/ke/srsran_cell_search`. |

---

## 6. Uninstall

```bash
# Hapus aplikasi & service, simpan database SQLite
sudo /opt/cellular-discovery/scripts/uninstall.sh

# Hapus seluruhnya termasuk database SQLite
sudo /opt/cellular-discovery/scripts/uninstall.sh --purge-data
```
