#!/usr/bin/env bash
# ==============================================================================
# Cellular Discovery — Safe Uninstaller
# ==============================================================================
set -Eeuo pipefail

PREFIX="/opt/cellular-discovery"
SERVICE_NAME="cellular_discovery_d.service"
PURGE_DATA="0"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --prefix) PREFIX="$2"; shift 2 ;;
    --purge-data) PURGE_DATA="1"; shift ;;
    -h|--help)
      echo "Usage: sudo $0 [--prefix /opt/cellular-discovery] [--purge-data]"
      exit 0
      ;;
    *) echo "Unknown option: $1" >&2; exit 1 ;;
  esac
done

if [[ "$EUID" -ne 0 ]]; then
  echo "Please run as root: sudo $0" >&2
  exit 1
fi

echo "[INFO] Stopping and disabling ${SERVICE_NAME}..."
if command -v systemctl >/dev/null 2>&1; then
  systemctl stop "$SERVICE_NAME" 2>/dev/null || true
  systemctl disable "$SERVICE_NAME" 2>/dev/null || true
  rm -f "/etc/systemd/system/${SERVICE_NAME}"
  systemctl daemon-reload || true
fi

if [[ "$PURGE_DATA" == "1" ]]; then
  echo "[WARN] Removing ${PREFIX} INCLUDING SQLite database..."
  rm -rf "$PREFIX"
else
  echo "[INFO] Removing binary & www while preserving ${PREFIX}/data..."
  rm -rf "${PREFIX}/www" "${PREFIX}/scripts" "${PREFIX}/cellular_discovery_d" "${PREFIX}/schema_seed.sql" "${PREFIX}/VERSION"
  echo "[OK] SQLite database preserved at ${PREFIX}/data"
fi

echo "[OK] Cellular Discovery uninstalled."
