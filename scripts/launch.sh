#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
if [[ ! -x build/bytefetch_api || ! -x build/bytefetch || ! -f frontend/dist/index.html ]]; then
  echo "Run bash scripts/install.sh first."
  exit 1
fi
exec python3 frontend/launch.py
