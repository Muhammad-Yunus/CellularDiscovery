#!/usr/bin/env bash
# ==============================================================================
# Cellular Discovery — Production Installer for Raspberry Pi OS / Debian Linux
# ==============================================================================
# Features:
#   - Timestamped structured logging to console + /var/log/cellular-discovery-install.log
#   - Strict error handling (set -Eeuo pipefail) with ERR trap diagnostics
#   - Automatic architecture detection (armv6l Pi Zero, armv7l, aarch64, x86_64)
#   - Safe prebuilt binary smoke test (falls back to native compile if SIGILL/ABI mismatch)
#   - Full APT dependency checks (handles libmicrohttpd12 & libmicrohttpd12t64)
#   - Hardware setup with backups (RTL-SDR DVB-T blacklist, udev rules, UART0 checks)
#   - Safe SQLite backup before upgrade + idempotent Indonesian MCC 510 master seed
#   - Hardened systemd unit with journald logging & bounded Pi Zero RAM (MemoryMax=180M)
#   - Post-install live verification (/api/status, /api/registry/seed, /api/operators, UI)
# ==============================================================================
set -Eeuo pipefail

# Defaults
PREFIX="/opt/cellular-discovery"
PORT="8080"
GPS_DEV="/dev/ttyAMA0"
GPS_BAUD="0"
SDR_BIN="srsran_cell_search"
RF_MODE="auto"
SDR_DRIVER=""
SDR_ARGS=""
SDR_GAIN_DB=""
SCAN_FRAMES="200"
PPM="2"
SIB1_BURST="0"
NR_MODE="auto"
NR_MODEM_DEV=""
NR_MODEM_BAUD="115200"
NR_SDR_BIN="free5GRAN"
NR_CFG_PATH=""
SKIP_APT="0"
FORCE_BUILD="0"
SKIP_HW="0"
VERIFY_CHECKSUMS="1"
SERVICE_NAME="cellular_discovery_d.service"
LOG_FILE="/var/log/cellular-discovery-install.log"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUNDLE_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
MIN_DISK_MB="250"
BUILD_TMP=""

# ANSI colors (disabled if non-TTY)
if [[ -t 1 ]]; then
  C_INFO="\033[1;34m"
  C_OK="\033[1;32m"
  C_WARN="\033[1;33m"
  C_ERR="\033[1;31m"
  C_RST="\033[0m"
else
  C_INFO=""; C_OK=""; C_WARN=""; C_ERR=""; C_RST=""
fi

init_log() {
  local log_dir
  log_dir="$(dirname "$LOG_FILE")"
  if [[ -w "$log_dir" ]] || mkdir -p "$log_dir" 2>/dev/null; then
    touch "$LOG_FILE" 2>/dev/null || LOG_FILE="/tmp/cellular-discovery-install.log"
  else
    LOG_FILE="/tmp/cellular-discovery-install.log"
  fi
  touch "$LOG_FILE"
  exec > >(tee -a "$LOG_FILE") 2>&1
}

log_ts() { date -u +"%Y-%m-%dT%H:%M:%SZ"; }
info()  { printf "%b[%s] [INFO]%b  %s\n" "$C_INFO" "$(log_ts)" "$C_RST" "$*"; }
ok()    { printf "%b[%s] [OK]%b    %s\n" "$C_OK"   "$(log_ts)" "$C_RST" "$*"; }
warn()  { printf "%b[%s] [WARN]%b  %s\n" "$C_WARN" "$(log_ts)" "$C_RST" "$*"; }
err()   { printf "%b[%s] [ERROR]%b %s\n" "$C_ERR"  "$(log_ts)" "$C_RST" "$*" >&2; }

on_error() {
  local exit_code=$?
  local line_no="${1:-unknown}"
  local cmd="${2:-unknown}"
  err "Installation failed at line ${line_no} (exit=${exit_code}): ${cmd}"
  err "Full log saved at: ${LOG_FILE}"
  if [[ -n "${BUILD_TMP:-}" && "$BUILD_TMP" == /tmp/cellular-discovery-build.* ]]; then
    rm -rf "$BUILD_TMP" 2>/dev/null || true
  fi
  if command -v systemctl >/dev/null 2>&1 && systemctl list-unit-files "$SERVICE_NAME" >/dev/null 2>&1; then
    err "Recent service logs (if started):"
    journalctl -u "$SERVICE_NAME" -n 30 --no-pager 2>/dev/null || true
  fi
  exit "$exit_code"
}
trap 'on_error "$LINENO" "$BASH_COMMAND"' ERR

usage() {
  cat <<EOF
Usage: sudo ./scripts/install.sh [options]

Options:
  --prefix <dir>          Install directory (default: ${PREFIX})
  --port <port>           HTTP listen port (default: ${PORT})
  --gps-dev <path>        u-blox NEO-M8N UART device (default: ${GPS_DEV})
  --gps-baud <baud>       UART baud rate, 0=auto-probe (default: ${GPS_BAUD})
  --sdr-bin <name/path>   srsRAN 4G cell_search binary (default: ${SDR_BIN})
  --rf-mode <mode>        auto (HackRF > RTL-SDR), hackrf, or rtlsdr (default: ${RF_MODE})
  --sdr-driver <name>     Optional explicit srsRAN -d driver override
  --sdr-args <args>       Optional explicit srsRAN -a args override
  --gain-db <float>       Override RF gain in dB (auto-tuned per SDR when omitted)
  --scan-frames <int>     Capture frames per EARFCN slice -n (default: ${SCAN_FRAMES})
  --ppm <int>             RTL-SDR PPM calibration metadata (default: ${PPM})
  --sib1-burst            Enable secondary higher-frame retry on empty slices (-S)
  --nr-mode <mode>        5G NR engine: auto (modem > free5gran), modem, free5gran, off (default: ${NR_MODE})
  --nr-modem-dev <path>   Optional explicit 5G AT modem serial port (e.g. /dev/ttyUSB2)
  --nr-modem-baud <baud>  5G AT modem baud rate (default: ${NR_MODEM_BAUD})
  --nr-sdr-bin <name>     Optional free5GRAN binary name/path (default: ${NR_SDR_BIN})
  --nr-cfg <path>         Optional free5GRAN libconfig file path (-C)
  --force-build           Always compile cellular_discovery_d from backend/ source
  --skip-apt              Skip apt-get dependency installation
  --skip-hardware-config  Skip DVB-T blacklist, udev rules, and UART0 boot checks
  --skip-checksum         Skip SHA256SUMS bundle integrity verification
  -h, --help              Show this help message
EOF
}

parse_args() {
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --prefix) PREFIX="$2"; shift 2 ;;
      --port) PORT="$2"; shift 2 ;;
      --gps-dev) GPS_DEV="$2"; shift 2 ;;
      --gps-baud) GPS_BAUD="$2"; shift 2 ;;
      --sdr-bin) SDR_BIN="$2"; shift 2 ;;
      --rf-mode) RF_MODE="$2"; shift 2 ;;
      --sdr-driver) SDR_DRIVER="$2"; shift 2 ;;
      --sdr-args) SDR_ARGS="$2"; shift 2 ;;
      --gain-db) SDR_GAIN_DB="$2"; shift 2 ;;
      --scan-frames) SCAN_FRAMES="$2"; shift 2 ;;
      --ppm) PPM="$2"; shift 2 ;;
      --sib1-burst) SIB1_BURST="1"; shift ;;
      --nr-mode) NR_MODE="$2"; shift 2 ;;
      --nr-modem-dev) NR_MODEM_DEV="$2"; shift 2 ;;
      --nr-modem-baud) NR_MODEM_BAUD="$2"; shift 2 ;;
      --nr-sdr-bin) NR_SDR_BIN="$2"; shift 2 ;;
      --nr-cfg) NR_CFG_PATH="$2"; shift 2 ;;
      --force-build) FORCE_BUILD="1"; shift ;;
      --skip-apt) SKIP_APT="1"; shift ;;
      --skip-hardware-config) SKIP_HW="1"; shift ;;
      --skip-checksum) VERIFY_CHECKSUMS="0"; shift ;;
      -h|--help) usage; exit 0 ;;
      *) err "Unknown option: $1"; usage; exit 1 ;;
    esac
  done

  if ! [[ "$PORT" =~ ^[0-9]+$ ]] || (( PORT < 1 || PORT > 65535 )); then
    err "Invalid port: '${PORT}' (must be 1..65535)"
    exit 1
  fi
  if ! [[ "$GPS_BAUD" =~ ^(0|4800|9600|19200|38400|57600|115200)$ ]]; then
    err "Invalid GPS baud rate: '${GPS_BAUD}' (allowed: 0, 4800, 9600, 19200, 38400, 57600, 115200)"
    exit 1
  fi
  if ! [[ "$PPM" =~ ^-?[0-9]+$ ]] || (( PPM < -100 || PPM > 100 )); then
    err "Invalid PPM correction: '${PPM}' (must be -100..100)"
    exit 1
  fi
  if ! [[ "$RF_MODE" =~ ^(auto|hackrf|rtlsdr)$ ]]; then
    err "Invalid --rf-mode: '${RF_MODE}' (allowed: auto, hackrf, rtlsdr)"
    exit 1
  fi
  if ! [[ "$NR_MODE" =~ ^(auto|modem|free5gran|off)$ ]]; then
    err "Invalid --nr-mode: '${NR_MODE}' (allowed: auto, modem, free5gran, off)"
    exit 1
  fi
  if ! [[ "$NR_MODEM_BAUD" =~ ^(9600|19200|38400|57600|115200|230400|460800|921600)$ ]]; then
    err "Invalid --nr-modem-baud: '${NR_MODEM_BAUD}'"
    exit 1
  fi
  if ! [[ "$SCAN_FRAMES" =~ ^[0-9]+$ ]] || (( SCAN_FRAMES < 20 || SCAN_FRAMES > 2000 )); then
    err "Invalid --scan-frames: '${SCAN_FRAMES}' (must be 20..2000)"
    exit 1
  fi
  if [[ -n "$SDR_GAIN_DB" ]]; then
    if ! [[ "$SDR_GAIN_DB" =~ ^[0-9]+(\.[0-9]+)?$ ]] || \
       ! awk -v g="$SDR_GAIN_DB" 'BEGIN{exit (g>=0 && g<=90)?0:1}'; then
      err "Invalid --gain-db: '${SDR_GAIN_DB}' (must be 0..90)"
      exit 1
    fi
  fi

  # Guard systemd ExecStart against whitespace, quotes, backslashes, or % specifier injection
  validate_safe_arg() {
    local name="$1"
    local val="$2"
    [[ -z "$val" ]] && return 0
    if ! [[ "$val" =~ ^[A-Za-z0-9_./:=,-]+$ ]]; then
      err "Unsafe characters in ${name}: '${val}' (allowed: A-Z a-z 0-9 _ . / : = , -)"
      exit 1
    fi
  }
  validate_safe_arg "--prefix" "$PREFIX"
  validate_safe_arg "--gps-dev" "$GPS_DEV"
  validate_safe_arg "--sdr-bin" "$SDR_BIN"
  validate_safe_arg "--sdr-driver" "$SDR_DRIVER"
  validate_safe_arg "--sdr-args" "$SDR_ARGS"
  validate_safe_arg "--nr-modem-dev" "$NR_MODEM_DEV"
  validate_safe_arg "--nr-sdr-bin" "$NR_SDR_BIN"
  validate_safe_arg "--nr-cfg" "$NR_CFG_PATH"
}

check_root_and_env() {
  if [[ "$EUID" -ne 0 ]]; then
    err "Please run as root: sudo $0 $*"
    exit 1
  fi

  info "Bundle root : ${BUNDLE_ROOT}"
  info "Install dir : ${PREFIX}"
  info "Log file    : ${LOG_FILE}"

  if [[ -f "${BUNDLE_ROOT}/VERSION" ]]; then
    info "Release info: $(tr '\n' ' ' < "${BUNDLE_ROOT}/VERSION")"
  fi

  ARCH="$(uname -m)"
  info "Detected CPU architecture: ${ARCH}"
  if [[ -f /etc/os-release ]]; then
    # shellcheck disable=SC1091
    . /etc/os-release
    info "Detected OS: ${PRETTY_NAME:-unknown}"
  fi

  local free_mb
  free_mb="$(df -Pm /opt 2>/dev/null | awk 'NR==2{print $4}' || df -Pm / | awk 'NR==2{print $4}')"
  info "Available disk space: ${free_mb} MB (minimum required: ${MIN_DISK_MB} MB)"
  if (( free_mb < MIN_DISK_MB )); then
    err "Insufficient disk space (${free_mb} MB free < ${MIN_DISK_MB} MB required)."
    exit 1
  fi

  local total_ram_mb
  total_ram_mb="$(awk '/MemTotal/ {printf "%d", $2/1024}' /proc/meminfo 2>/dev/null || echo 0)"
  info "Total RAM: ${total_ram_mb} MB"
  if (( total_ram_mb > 0 && total_ram_mb < 384 )); then
    warn "Very low RAM detected (${total_ram_mb} MB). Ensure swap is configured if compiling natively."
  fi

  if [[ ! -d "${BUNDLE_ROOT}/www" ]] || [[ ! -f "${BUNDLE_ROOT}/www/index.html" ]]; then
    err "Bundle missing www/index.html — please re-download or extract the full ZIP archive."
    exit 1
  fi
  if [[ ! -d "${BUNDLE_ROOT}/backend" ]] || [[ ! -f "${BUNDLE_ROOT}/backend/Makefile" ]]; then
    err "Bundle missing backend/ source directory."
    exit 1
  fi
}

verify_bundle_checksums() {
  if [[ "$VERIFY_CHECKSUMS" != "1" ]]; then
    warn "Skipping SHA256SUMS verification (--skip-checksum)."
    return 0
  fi
  if [[ -f "${BUNDLE_ROOT}/SHA256SUMS" ]] && command -v sha256sum >/dev/null 2>&1; then
    info "Verifying bundle integrity via SHA256SUMS..."
    (cd "${BUNDLE_ROOT}" && sha256sum -c SHA256SUMS >/dev/null)
    ok "Bundle integrity check passed."
  else
    warn "SHA256SUMS not present or sha256sum unavailable; skipping verification."
  fi
}

pkg_exists() {
  apt-cache show "$1" >/dev/null 2>&1
}

install_apt_deps() {
  local need_build="$1"
  if [[ "$SKIP_APT" == "1" ]]; then
    warn "Skipping APT installation (--skip-apt)."
    return 0
  fi
  if ! command -v apt-get >/dev/null 2>&1; then
    warn "apt-get not found; please ensure runtime libraries (libmicrohttpd, sqlite3, librtlsdr) are installed manually."
    return 0
  fi

  info "Updating APT package index..."
  export DEBIAN_FRONTEND=noninteractive
  if ! apt-get update; then
    warn "apt-get update failed (offline or DNS issue). Continuing with already-installed packages."
    return 0
  fi

  local pkgs=(ca-certificates curl sqlite3 usbutils)

  # Handle Debian Bookworm (libmicrohttpd12) vs Trixie (libmicrohttpd12t64)
  if pkg_exists libmicrohttpd12t64; then
    pkgs+=(libmicrohttpd12t64)
  elif pkg_exists libmicrohttpd12; then
    pkgs+=(libmicrohttpd12)
  else
    pkgs+=(libmicrohttpd-dev)
  fi

  if pkg_exists libsqlite3-0; then
    pkgs+=(libsqlite3-0)
  fi
  if pkg_exists librtlsdr2; then
    pkgs+=(librtlsdr2)
  elif pkg_exists librtlsdr0; then
    pkgs+=(librtlsdr0)
  fi
  if pkg_exists rtl-sdr; then
    pkgs+=(rtl-sdr)
  fi
  # Optional SoapySDR drivers for HackRF One + RTL-SDR Blog V3 modular scanning
  for opt_pkg in soapysdr-tools soapysdr-module-hackrf soapysdr-module-rtlsdr hackrf; do
    if pkg_exists "$opt_pkg"; then
      pkgs+=("$opt_pkg")
    fi
  done

  if [[ "$need_build" == "1" ]]; then
    info "Build toolchain required — adding compiler & development headers."
    pkgs+=(build-essential pkg-config libmicrohttpd-dev libsqlite3-dev librtlsdr-dev)
  fi

  info "Installing packages: ${pkgs[*]}"
  apt-get install -y --no-install-recommends "${pkgs[@]}"
  ok "APT dependencies installed successfully."
}

select_or_build_binary() {
  local candidate=""
  case "$ARCH" in
    x86_64|amd64)   candidate="${BUNDLE_ROOT}/bin/linux-amd64/cellular_discovery_d" ;;
    aarch64|arm64)  candidate="${BUNDLE_ROOT}/bin/linux-arm64/cellular_discovery_d" ;;
    armv7l|armv7*)  candidate="${BUNDLE_ROOT}/bin/linux-armv7l/cellular_discovery_d" ;;
    armv6l|armv6*)  candidate="" ; info "Pi Zero (armv6l) detected — native compilation required to prevent SIGILL." ;;
    *)              candidate="" ; warn "Unrecognized arch '${ARCH}' — will compile natively from backend/ source." ;;
  esac

  local need_build="0"
  if [[ "$FORCE_BUILD" == "1" ]] || [[ -z "$candidate" ]] || [[ ! -f "$candidate" ]]; then
    need_build="1"
  fi

  install_apt_deps "$need_build"

  if [[ "$need_build" == "0" ]]; then
    info "Testing prebuilt binary compatibility: ${candidate}"
    chmod 0755 "$candidate"
    if "$candidate" -h >/dev/null 2>&1 || [[ $? -eq 0 ]]; then
      if command -v ldd >/dev/null 2>&1 && ldd "$candidate" | grep -q "not found"; then
        warn "Prebuilt binary is missing shared libraries on this OS — falling back to native compile."
        ldd "$candidate" | grep "not found" || true
        need_build="1"
      else
        ok "Prebuilt binary passed compatibility check."
        SELECTED_BIN="$candidate"
      fi
    else
      warn "Prebuilt binary failed execution check on ${ARCH} — falling back to native compile."
      need_build="1"
    fi
  fi

  if [[ "$need_build" == "1" ]]; then
    if [[ "$SKIP_APT" == "1" ]] && ! command -v gcc >/dev/null 2>&1; then
      err "gcc is required to build natively but --skip-apt was specified."
      exit 1
    fi
    # Ensure dev headers are present if fallback happened after APT already ran
    if command -v apt-get >/dev/null 2>&1 && [[ "$SKIP_APT" != "1" ]]; then
      if ! pkg-config --exists libmicrohttpd sqlite3 2>/dev/null; then
        info "Installing missing development headers for native build..."
        apt-get install -y --no-install-recommends build-essential pkg-config libmicrohttpd-dev libsqlite3-dev librtlsdr-dev
      fi
    fi

    info "Compiling cellular_discovery_d natively from backend/ source for ${ARCH}..."
    BUILD_TMP="/tmp/cellular-discovery-build.$$"
    rm -rf "$BUILD_TMP"
    cp -r "${BUNDLE_ROOT}/backend" "$BUILD_TMP"
    (
      cd "$BUILD_TMP"
      make clean
      make -j"$(nproc 2>/dev/null || echo 1)"
    )
    SELECTED_BIN="${BUILD_TMP}/cellular_discovery_d"
    if [[ ! -x "$SELECTED_BIN" ]]; then
      err "Native compilation did not produce executable binary."
      exit 1
    fi
    ok "Native compilation succeeded for ${ARCH}."
  fi

  if command -v ldd >/dev/null 2>&1; then
    info "Linked libraries:"
    ldd "$SELECTED_BIN" | sed 's/^/    /' || true
  fi
}

check_and_configure_hardware() {
  if [[ "$SKIP_HW" == "1" ]]; then
    warn "Skipping hardware configuration (--skip-hardware-config)."
    return 0
  fi

  info "Checking RTL-SDR V3 & u-blox NEO-M8N hardware configuration..."

  # 1. Blacklist kernel DVB-T driver so librtlsdr/srsRAN can claim USB OTG
  local bl_file="/etc/modprobe.d/blacklist-rtlsdr.conf"
  if [[ ! -f "$bl_file" ]] || ! grep -q "dvb_usb_rtl28xxu" "$bl_file"; then
    cat > "$bl_file" <<'EOF'
blacklist dvb_usb_rtl28xxu
blacklist rtl2832
blacklist rtl2830
EOF
    ok "Wrote RTL-SDR DVB-T blacklist: ${bl_file}"
  else
    ok "RTL-SDR DVB-T blacklist already configured."
  fi

  # Unload conflicting kernel module if currently loaded
  if command -v lsmod >/dev/null 2>&1 && lsmod | grep -q "^dvb_usb_rtl28xxu"; then
    info "Unloading active dvb_usb_rtl28xxu kernel module..."
    modprobe -r dvb_usb_rtl28xxu 2>/dev/null || warn "Could not unload dvb_usb_rtl28xxu (a reboot may be required)."
  fi

  # 2. udev rules for RTL-SDR Blog V3 (0bda:2838 / 0bda:2832) & HackRF One (1d50:6089)
  local udev_rtl="/etc/udev/rules.d/20-rtlsdr.rules"
  if [[ ! -f "$udev_rtl" ]]; then
    cat > "$udev_rtl" <<'EOF'
SUBSYSTEM=="usb", ATTRS{idVendor}=="0bda", ATTRS{idProduct}=="2838", GROUP="plugdev", MODE="0660"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0bda", ATTRS{idProduct}=="2832", GROUP="plugdev", MODE="0660"
EOF
    ok "Wrote RTL-SDR udev rule: ${udev_rtl}"
  else
    ok "RTL-SDR udev rule already present: ${udev_rtl}"
  fi

  local udev_hackrf="/etc/udev/rules.d/53-hackrf.rules"
  if [[ ! -f "$udev_hackrf" ]]; then
    cat > "$udev_hackrf" <<'EOF'
# HackRF One / Jawbreaker / DFU
ATTR{idVendor}=="1d50", ATTR{idProduct}=="6089", SYMLINK+="hackrf-one-%k", MODE="0660", GROUP="plugdev"
ATTR{idVendor}=="1d50", ATTR{idProduct}=="604b", SYMLINK+="hackrf-jawbreaker-%k", MODE="0660", GROUP="plugdev"
ATTR{idVendor}=="1fc9", ATTR{idProduct}=="000c", SYMLINK+="nxp-dfu-%k", MODE="0660", GROUP="plugdev"
EOF
    ok "Wrote HackRF One udev rule: ${udev_hackrf}"
  else
    ok "HackRF One udev rule already present: ${udev_hackrf}"
  fi

  if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules 2>/dev/null || true
    udevadm trigger 2>/dev/null || true
  fi

  # 3. Probe connected SDR USB devices (HackRF One takes priority in auto mode)
  if command -v lsusb >/dev/null 2>&1; then
    local found_any="0"
    if lsusb | grep -qiE "1d50:6089|HackRF"; then
      ok "HackRF One USB detected (priority 1, 20 MHz): $(lsusb | grep -iE '1d50:6089|HackRF' | head -n1)"
      found_any="1"
    fi
    if lsusb | grep -qiE "0bda:(2838|2832)|RTL283"; then
      ok "RTL-SDR V3 USB detected (priority 2, 1.92 MSPS): $(lsusb | grep -iE '0bda:(2838|2832)|RTL283' | head -n1)"
      found_any="1"
    fi
    if [[ "$found_any" == "0" ]]; then
      warn "Neither HackRF One nor RTL-SDR V3 detected right now. Daemon will auto-probe USB continuously once plugged in."
    fi
  fi

  # 4. Check srsRAN 4G cell_search binary
  if command -v "$SDR_BIN" >/dev/null 2>&1 || [[ -x "$SDR_BIN" ]]; then
    ok "Found srsRAN 4G scanner binary: $(command -v "$SDR_BIN" || echo "$SDR_BIN")"
  else
    warn "'${SDR_BIN}' not found in PATH! Web UI, SQLite & GPS will run normally, but LTE RF scanning requires srsRAN_4G cell_search."
    warn "See README.md for srsRAN_4G lightweight build instructions (-DENABLE_GUI=OFF -DENABLE_SRSUE=OFF -DENABLE_SRSENB=OFF)."
  fi

  # 5. Check UART0 (/dev/ttyAMA0) for u-blox NEO-M8N
  if [[ -e "$GPS_DEV" ]]; then
    ok "GPS UART device present: ${GPS_DEV}"
  else
    warn "GPS UART device '${GPS_DEV}' not found right now."
  fi

  local boot_cfg=""
  if [[ -f /boot/firmware/config.txt ]]; then
    boot_cfg="/boot/firmware/config.txt"
  elif [[ -f /boot/config.txt ]]; then
    boot_cfg="/boot/config.txt"
  fi
  if [[ -n "$boot_cfg" ]]; then
    if ! grep -qE '^\s*enable_uart=1' "$boot_cfg"; then
      warn "'enable_uart=1' not found in ${boot_cfg}. Add 'enable_uart=1' and 'dtoverlay=disable-bt' (then reboot) to enable UART0 for u-blox NEO-M8N."
    fi
  fi

  local boot_cmd=""
  if [[ -f /boot/firmware/cmdline.txt ]]; then
    boot_cmd="/boot/firmware/cmdline.txt"
  elif [[ -f /boot/cmdline.txt ]]; then
    boot_cmd="/boot/cmdline.txt"
  fi
  if [[ -n "$boot_cmd" ]] && grep -q "console=serial0" "$boot_cmd"; then
    warn "'console=serial0' is still enabled in ${boot_cmd}. Remove it via raspi-config (disable serial login shell) so Linux doesn't fight the GPS UART."
  fi
}

deploy_files() {
  info "Deploying files to ${PREFIX}..."
  mkdir -p "${PREFIX}/www" "${PREFIX}/data" "${PREFIX}/scripts"

  # Stop running service cleanly before overwriting binary
  if command -v systemctl >/dev/null 2>&1 && systemctl is-active --quiet "$SERVICE_NAME" 2>/dev/null; then
    info "Stopping existing ${SERVICE_NAME}..."
    systemctl stop "$SERVICE_NAME"
  fi

  # Backup existing SQLite database if present
  local db_file="${PREFIX}/data/cellular_discovery.db"
  if [[ -f "$db_file" ]]; then
    local ts
    ts="$(date -u +%Y%m%dT%H%M%SZ)"
    local backup_file="${db_file}.bak.${ts}"
    if command -v sqlite3 >/dev/null 2>&1; then
      info "Backing up existing SQLite database via online .backup -> ${backup_file}"
      sqlite3 "$db_file" ".backup '${backup_file}'" || cp -p "$db_file" "$backup_file"
    else
      cp -p "$db_file" "$backup_file"
    fi
    ok "Database backup created: ${backup_file}"
  fi

  # Install binary atomically
  install -m 0755 "$SELECTED_BIN" "${PREFIX}/cellular_discovery_d.new"
  mv -f "${PREFIX}/cellular_discovery_d.new" "${PREFIX}/cellular_discovery_d"
  ok "Installed binary: ${PREFIX}/cellular_discovery_d"

  # Cleanly replace static frontend files
  rm -rf "${PREFIX}/www.new"
  mkdir -p "${PREFIX}/www.new"
  cp -r "${BUNDLE_ROOT}/www/"* "${PREFIX}/www.new/"
  rm -rf "${PREFIX}/www.old"
  if [[ -d "${PREFIX}/www" ]]; then
    mv "${PREFIX}/www" "${PREFIX}/www.old"
  fi
  mv "${PREFIX}/www.new" "${PREFIX}/www"
  rm -rf "${PREFIX}/www.old"
  ok "Installed React frontend into ${PREFIX}/www"

  # Install schema seed SQL and ops scripts for maintenance
  install -m 0644 "${BUNDLE_ROOT}/backend/schema_seed.sql" "${PREFIX}/schema_seed.sql"
  install -m 0755 "${BUNDLE_ROOT}/scripts/healthcheck.sh" "${PREFIX}/scripts/healthcheck.sh"
  install -m 0755 "${BUNDLE_ROOT}/scripts/uninstall.sh" "${PREFIX}/scripts/uninstall.sh"
  if [[ -f "${BUNDLE_ROOT}/VERSION" ]]; then
    install -m 0644 "${BUNDLE_ROOT}/VERSION" "${PREFIX}/VERSION"
  fi

  # Check port availability before starting service
  if command -v ss >/dev/null 2>&1 && ss -tln 2>/dev/null | awk '{print $4}' | grep -qE "[:.]${PORT}$"; then
    warn "Port ${PORT} appears to be in use by another process:"
    ss -tlnp 2>/dev/null | grep -E "[:.]${PORT}\b" || true
  fi

  # Clean up temp build folder if we created one
  if [[ "$SELECTED_BIN" == /tmp/cellular-discovery-build.* ]]; then
    rm -rf "$(dirname "$SELECTED_BIN")"
  fi
}

install_systemd_service() {
  if ! command -v systemctl >/dev/null 2>&1; then
    warn "systemd not detected. Start manually with:"
    warn "  ${PREFIX}/cellular_discovery_d -p ${PORT} -w ${PREFIX}/www -d ${PREFIX}/data/cellular_discovery.db -g ${GPS_DEV} -b ${GPS_BAUD} -s ${SDR_BIN} -P ${PPM}"
    return 0
  fi

  local extra_flags=""
  if [[ -n "$SDR_DRIVER" ]]; then
    extra_flags="${extra_flags} -D ${SDR_DRIVER}"
  fi
  if [[ -n "$SDR_ARGS" ]]; then
    extra_flags="${extra_flags} -A ${SDR_ARGS}"
  fi
  if [[ -n "$SDR_GAIN_DB" ]]; then
    extra_flags="${extra_flags} -G ${SDR_GAIN_DB}"
  fi
  if [[ "$SIB1_BURST" == "1" ]]; then
    extra_flags="${extra_flags} -S"
  fi
  if [[ -n "$NR_MODEM_DEV" ]]; then
    extra_flags="${extra_flags} -U ${NR_MODEM_DEV}"
  fi
  if [[ "$NR_MODEM_BAUD" != "115200" && -n "$NR_MODEM_BAUD" ]]; then
    extra_flags="${extra_flags} -B ${NR_MODEM_BAUD}"
  fi
  if [[ "$NR_SDR_BIN" != "free5GRAN" && -n "$NR_SDR_BIN" ]]; then
    extra_flags="${extra_flags} -F ${NR_SDR_BIN}"
  fi
  if [[ -n "$NR_CFG_PATH" ]]; then
    extra_flags="${extra_flags} -C ${NR_CFG_PATH}"
  fi

  # Ensure groups exist so SupplementaryGroups never fails unit start
  local supp_groups=""
  for grp in dialout plugdev; do
    if getent group "$grp" >/dev/null 2>&1; then
      supp_groups="${supp_groups:+${supp_groups} }${grp}"
    fi
  done

  local unit_path="/etc/systemd/system/${SERVICE_NAME}"
  info "Writing systemd unit: ${unit_path}"
  cat > "$unit_path" <<EOF
[Unit]
Description=Cellular Discovery Pure C Passive RF & GPS Daemon
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
WorkingDirectory=${PREFIX}
Environment="PATH=/usr/local/bin:/usr/bin:/bin"
ExecStart=${PREFIX}/cellular_discovery_d -p ${PORT} -w ${PREFIX}/www -d ${PREFIX}/data/cellular_discovery.db -g ${GPS_DEV} -b ${GPS_BAUD} -s ${SDR_BIN} -M ${RF_MODE} -R ${NR_MODE} -N ${SCAN_FRAMES} -P ${PPM}${extra_flags}
Restart=always
RestartSec=3
MemoryMax=180M
OOMScoreAdjust=100
${supp_groups:+SupplementaryGroups=${supp_groups}}
NoNewPrivileges=true
ProtectSystem=strict
ReadWritePaths=${PREFIX}/data
StandardOutput=journal
StandardError=journal
SyslogIdentifier=cellular_discovery_d

[Install]
WantedBy=multi-user.target
EOF

  systemctl daemon-reload
  systemctl enable "$SERVICE_NAME"
  systemctl restart "$SERVICE_NAME"
  ok "Service ${SERVICE_NAME} enabled and started."
}

verify_installation() {
  if ! command -v systemctl >/dev/null 2>&1; then
    return 0
  fi

  info "Running post-install health & seed verification..."
  local max_tries=15
  local ok_http="0"

  for ((i = 1; i <= max_tries; i++)); do
    if systemctl is-active --quiet "$SERVICE_NAME"; then
      if curl -fsS --max-time 2 "http://127.0.0.1:${PORT}/api/status" >/dev/null 2>&1; then
        ok_http="1"
        break
      fi
    fi
    sleep 1
  done

  if [[ "$ok_http" != "1" ]]; then
    err "Service did not respond on http://127.0.0.1:${PORT}/api/status within ${max_tries}s."
    systemctl status "$SERVICE_NAME" --no-pager || true
    journalctl -u "$SERVICE_NAME" -n 40 --no-pager || true
    exit 1
  fi
  ok "REST API /api/status is responding."

  # Trigger idempotent Indonesian master data seed (safe even on pre-existing DBs)
  local seed_resp=""
  local seed_ok="0"
  for attempt in 1 2 3; do
    if seed_resp="$(curl -fsS --max-time 5 -X POST "http://127.0.0.1:${PORT}/api/registry/seed" 2>/dev/null)"; then
      seed_ok="1"
      break
    fi
    sleep 1
  done
  if [[ "$seed_ok" == "1" ]]; then
    info "Registry seed response: ${seed_resp}"
  else
    warn "POST /api/registry/seed failed after 3 attempts — retry manually once daemon settles."
  fi

  # Verify frontend index.html is served
  if curl -fsS --max-time 3 "http://127.0.0.1:${PORT}/" | grep -qi "html"; then
    ok "React frontend is served cleanly on http://127.0.0.1:${PORT}/"
  else
    warn "Root URL did not return expected HTML content."
  fi

  # Run full healthcheck summary
  if [[ -x "${PREFIX}/scripts/healthcheck.sh" ]]; then
    "${PREFIX}/scripts/healthcheck.sh" --port "$PORT" --prefix "$PREFIX" || true
  fi
}

print_summary() {
  local ip_list
  ip_list="$(hostname -I 2>/dev/null | xargs || echo '<ip-raspberry-pi>')"
  echo
  ok "================================================================"
  ok " Cellular Discovery installation completed successfully!"
  ok "================================================================"
  echo "  Open Web UI  : http://${ip_list%% *}:${PORT}"
  echo "  Install Path : ${PREFIX}"
  echo "  Database     : ${PREFIX}/data/cellular_discovery.db"
  echo "  Install Log  : ${LOG_FILE}"
  echo "  Live Logs    : sudo journalctl -u ${SERVICE_NAME} -f"
  echo "  Health Check : sudo ${PREFIX}/scripts/healthcheck.sh --port ${PORT}"
  echo "  Uninstall    : sudo ${PREFIX}/scripts/uninstall.sh"
  echo
}

main() {
  init_log
  parse_args "$@"
  check_root_and_env "$@"
  verify_bundle_checksums
  select_or_build_binary
  check_and_configure_hardware
  deploy_files
  install_systemd_service
  verify_installation
  print_summary
}

main "$@"
