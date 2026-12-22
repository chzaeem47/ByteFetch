#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
root="$PWD"

if [[ "$(uname -s)" != Linux ]]; then
  echo "Run this in Ubuntu or Ubuntu WSL."
  exit 1
fi

if [[ "${1:-}" != "--no-apt" ]]; then
  sudo apt-get update
  sudo apt-get install -y build-essential cmake pkg-config \
    libcurl4-openssl-dev zlib1g-dev libsqlite3-dev nlohmann-json3-dev \
    python3 python3-venv curl ca-certificates
fi

# Local Python environment, no system-wide pip changes.
python3 -m venv "$root/.media"
"$root/.media/bin/python" -m pip install --only-binary=:all: -r requirements-media.txt

hash="8d10d2f3bb75ae3b6d527c77944fc5e7dcd94b29809d47a739a7a728a912b491"
model="$root/.media/u2net.onnx"
if ! printf '%s  %s\n' "$hash" "$model" | sha256sum -c --status; then
  temp=$(mktemp "$root/.media/model.XXXXXXXX")
  trap 'rm -f -- "$temp"' EXIT
  curl --fail --location --retry 3 \
    https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2net.onnx \
    -o "$temp"
  printf '%s  %s\n' "$hash" "$temp" | sha256sum -c -
  mv -- "$temp" "$model"
  trap - EXIT
fi

if [[ ! -f frontend/dist/index.html ]]; then
  if ! command -v npm >/dev/null; then
    echo "Frontend build missing. Use a release with frontend/dist or install Node 20+ and npm."
    exit 1
  fi
  (cd frontend && npm ci && npm run build)
fi

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure

echo "ByteFetch is ready. Run: bash scripts/launch.sh"
