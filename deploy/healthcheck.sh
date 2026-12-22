#!/usr/bin/env bash
# ==============================================================================
# Cellular Discovery — Runtime Health & Diagnostics Script
# ==============================================================================
set -Eeuo pipefail

PREFIX="/opt/cellular-discovery"
PORT="8080"
SERVICE_NAME="cellular_discovery_d.service"
FAILURES=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --prefix) PREFIX="$2"; shift 2 ;;
    --port) PORT="$2"; shift 2 ;;
    -h|--help)
      echo "Usage: $0 [--prefix /opt/cellular-discovery] [--port 8080]"
      exit 0
      ;;
    *) echo "Unknown arg: $1" >&2; exit 1 ;;
  esac
done

if ! [[ "$PORT" =~ ^[0-9]+$ ]] || (( PORT < 1 || PORT > 65535 )); then
  echo "Invalid port: '${PORT}' (must be 1..65535)" >&2
  exit 1
fi

pass() { printf "  [PASS] %s\n" "$*"; }
warn() { printf "  [WARN] %s\n" "$*"; }
fail() { printf "  [FAIL] %s\n" "$*"; FAILURES=$((FAILURES + 1)); }

echo "=== Cellular Discovery Health Check ($(date -u +%Y-%m-%dT%H:%M:%SZ)) ==="

# 1. systemd status
if command -v systemctl >/dev/null 2>&1; then
  if systemctl is-active --quiet "$SERVICE_NAME"; then
    pass "Service ${SERVICE_NAME} is active"
    PID="$(systemctl show -p MainPID --value "$SERVICE_NAME" 2>/dev/null || echo 0)"
    if [[ "$PID" -gt 0 ]] && [[ -r "/proc/${PID}/status" ]]; then
      RSS_KB="$(awk '/VmRSS/ {print $2}' "/proc/${PID}/status" 2>/dev/null || echo 0)"
      pass "Daemon PID=${PID}, RSS=$((RSS_KB / 1024)) MB"
    fi
  else
    fail "Service ${SERVICE_NAME} is NOT active"
  fi
fi

# 2. HTTP & REST API checks
if command -v curl >/dev/null 2>&1; then
  STATUS_JSON="$(curl -fsS --max-time 3 "http://127.0.0.1:${PORT}/api/status" 2>/dev/null || true)"
  if [[ -n "$STATUS_JSON" ]]; then
    pass "GET /api/status reachable on port ${PORT}"
    if printf '%s' "$STATUS_JSON" | grep -q '"nr":{'; then
      NR_BLOCK="$(printf '%s' "$STATUS_JSON" | grep -oE '"nr":\{[^}]*\}' | head -n1 || true)"
      NR_ENG="$(printf '%s' "$NR_BLOCK" | grep -oE '"engine":"[^"]*"' | head -n1 | cut -d'"' -f4 || true)"
      NR_MODE="$(printf '%s' "$NR_BLOCK" | grep -oE '"mode":"[^"]*"' | head -n1 | cut -d'"' -f4 || true)"
      NR_AVAIL="$(printf '%s' "$NR_BLOCK" | grep -oE '"available":(true|false)' | head -n1 | cut -d':' -f2 || true)"
      pass "5G NR status: mode=${NR_MODE:-unknown} engine=${NR_ENG:-none} available=${NR_AVAIL:-false}"
    else
      warn "GET /api/status missing 'nr' telemetry block (older binary?)"
    fi
  else
    fail "GET /api/status unreachable on http://127.0.0.1:${PORT}"
  fi

  OPS_JSON="$(curl -fsS --max-time 3 "http://127.0.0.1:${PORT}/api/operators" 2>/dev/null || true)"
  if [[ -n "$OPS_JSON" ]]; then
    OP_COUNT="$( (printf '%s' "$OPS_JSON" | grep -o '"mcc"' || true) | wc -l | tr -d ' ')"
    if (( OP_COUNT >= 6 )); then
      pass "GET /api/operators returned ${OP_COUNT} operator(s)"
    else
      warn "GET /api/operators returned only ${OP_COUNT} operator(s) — run: curl -X POST http://127.0.0.1:${PORT}/api/registry/seed"
    fi
  else
    fail "GET /api/operators failed"
  fi

  BANDS_JSON="$(curl -fsS --max-time 3 "http://127.0.0.1:${PORT}/api/bands" 2>/dev/null || true)"
  if [[ -n "$BANDS_JSON" ]]; then
    BAND_COUNT="$( (printf '%s' "$BANDS_JSON" | grep -o '"band_name"' || true) | wc -l | tr -d ' ')"
    pass "GET /api/bands returned ${BAND_COUNT} band(s)"
  else
    fail "GET /api/bands failed"
  fi
fi

# 3. SQLite database integrity
DB_FILE="${PREFIX}/data/cellular_discovery.db"
if [[ -f "$DB_FILE" ]]; then
  if command -v sqlite3 >/dev/null 2>&1; then
    INT_RES="$(sqlite3 "$DB_FILE" "PRAGMA integrity_check;" 2>/dev/null || echo "error")"
    if [[ "$INT_RES" == "ok" ]]; then
      pass "SQLite integrity_check OK (${DB_FILE})"
    else
      fail "SQLite integrity_check FAILED: ${INT_RES}"
    fi
  else
    pass "SQLite file exists (${DB_FILE})"
  fi
else
  fail "SQLite file missing: ${DB_FILE}"
fi

# 4. Hardware checks (advisory warnings — daemon stays healthy even without peripherals)
if command -v lsusb >/dev/null 2>&1; then
  SDR_FOUND=0
  if lsusb | grep -qiE "1d50:6089|HackRF"; then
    pass "HackRF One USB detected (priority 1, 20 MHz wideband)"
    SDR_FOUND=1
  fi
  if lsusb | grep -qiE "0bda:(2838|2832)|RTL283"; then
    pass "RTL-SDR V3 USB detected (priority 2, 1.92 MSPS)"
    SDR_FOUND=1
  fi
  if [[ "$SDR_FOUND" -eq 0 ]]; then
    warn "No SDR USB dongle detected (expecting HackRF One or RTL-SDR V3)"
  fi
fi

if command -v SoapySDRUtil >/dev/null 2>&1; then
  if SoapySDRUtil --find 2>/dev/null | grep -qiE "hackrf|rtlsdr"; then
    pass "SoapySDRUtil sees SDR driver module"
  else
    warn "SoapySDRUtil did not find hackrf/rtlsdr modules"
  fi
fi

if [[ -e /dev/ttyAMA0 ]]; then
  pass "GPS UART device /dev/ttyAMA0 present"
else
  warn "GPS UART device /dev/ttyAMA0 not present"
fi

if command -v srsran_cell_search >/dev/null 2>&1; then
  pass "srsran_cell_search available in PATH"
else
  warn "srsran_cell_search not found in PATH (RF LTE cell search disabled until installed)"
fi

if ls /dev/ttyUSB* /dev/ttyACM* >/dev/null 2>&1; then
  pass "USB serial port(s) present for optional 5G AT modem: $(ls /dev/ttyUSB* /dev/ttyACM* 2>/dev/null | tr '\n' ' ')"
elif command -v free5GRAN >/dev/null 2>&1; then
  pass "free5GRAN available in PATH (requires -C <cfg> and wideband SDR for 5G SA)"
else
  warn "No 5G AT modem (/dev/ttyUSB*/ttyACM*) or free5GRAN detected (LTE scanning unaffected)"
fi

if [[ -r /sys/class/thermal/thermal_zone0/temp ]]; then
  TEMP_C="$(awk '{printf "%.1f", $1/1000}' /sys/class/thermal/thermal_zone0/temp)"
  pass "SoC temperature: ${TEMP_C} C"
fi

echo "=== Summary: ${FAILURES} failure(s) ==="
exit "$FAILURES"
