#!/bin/bash
set -e
DIR="$(cd "$(dirname "$0")" && pwd)"
DATA_DIR="/Users/Shared/TRIES_FX30_Suite"
VENV_DIR="$DATA_DIR/.venv"
mkdir -p "$DATA_DIR/out"
export FX30_DATA_DIR="$DATA_DIR"
cd "$DIR"

PY="$(command -v python3 || true)"
if [ -z "$PY" ]; then
  osascript -e 'display alert "Python 3 not found" message "Install Xcode Command Line Tools (xcode-select --install) or Homebrew Python 3, then reopen FX30 Suite."'
  exit 1
fi

if [ ! -d "$VENV_DIR" ] || [ ! -f "$VENV_DIR/.deps_ok" ]; then
  echo "=== TRIES PROJECT: First-time setup (pyusb + libusb + pycryptodomex) ==="
  "$PY" -m venv "$VENV_DIR"
  "$VENV_DIR/bin/pip" install --quiet --upgrade pip
  "$VENV_DIR/bin/pip" install --quiet pyusb libusb-package pycryptodomex
  touch "$VENV_DIR/.deps_ok"
fi

PORT=18432
"$VENV_DIR/bin/python" "$DIR/mac_server.py" --port "$PORT" >/tmp/fx30_suite_mac.log 2>&1 &
SRV_PID=$!
trap 'kill "$SRV_PID" 2>/dev/null || true' EXIT

for i in $(seq 1 40); do
  if curl -s "http://127.0.0.1:$PORT/api/status" >/dev/null 2>&1; then
    break
  fi
  sleep 0.15
done

URL="http://127.0.0.1:$PORT"
CHROME="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
BRAVE="/Applications/Brave Browser.app/Contents/MacOS/Brave Browser"
EDGE="/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge"

if [ -x "$CHROME" ]; then
  "$CHROME" --app="$URL" --window-size=980,700 --user-data-dir="$DATA_DIR/out/.mac_profile" --no-first-run
elif [ -x "$BRAVE" ]; then
  "$BRAVE" --app="$URL" --window-size=980,700 --user-data-dir="$DATA_DIR/out/.mac_profile" --no-first-run
elif [ -x "$EDGE" ]; then
  "$EDGE" --app="$URL" --window-size=980,700 --user-data-dir="$DATA_DIR/out/.mac_profile" --no-first-run
else
  open "$URL"
  echo "FX30 Suite running at $URL — close this window to exit."
  wait "$SRV_PID"
fi
