# ByteFetch Glacier

A local intelligent download manager and offline media toolkit for Ubuntu Linux and WSL2. Built for an operating systems lab project with C++20, React and SQLite.

## Features

- Inspect remote ZIP files, then download selected files or directories using HTTP range requests.
- Browse public GitHub repositories and download individual files or folders.
- Persistent download queue, pause, resume, cancellation and retries.
- Four concurrent queue workers, a shared payload speed limit, and three priorities with weighted scheduling.
- JPEG and scanned PDF target-size compression.
- Offline CPU-based U²-Net background removal with original-resolution transparent PNG output.
- Local Glacier GUI with live speed monitoring.

## Installation

Target: x86-64 Ubuntu 24.04+ or WSL2 with a compatible compiler, Python and ONNX Runtime wheels. Internet access is required during setup. Allow at least 2 GB of free space.

```bash
git clone https://github.com/chzaeem47/ByteFetch.git
cd ByteFetch
bash scripts/install.sh
bash scripts/launch.sh
```

The installer uses sudo for Ubuntu packages, creates a local Python environment, verifies a one-time ~168 MiB model download and runs the automated tests. Existing build files and download history stay in the project. Run with --no-apt if all system packages are already installed. A release includes the compiled frontend. For frontend development, use Node 20+ and run npm ci and npm run build in frontend/.

Open http://127.0.0.1:8788 in a browser, including Chrome on Windows for WSL. Ctrl+C stops the launcher. To start again, run bash scripts/launch.sh from the project directory. Use BYTEFETCH_UI_PORT=8790 bash scripts/launch.sh if the default port is busy.

The web interface and API bind to the local loopback address. Keep them local.

## Examples

```bash
./build/bytefetch --help
./build/bytefetch probe https://curl.se/download/curl-8.12.1.zip
./build/bytefetch explore https://curl.se/download/curl-8.12.1.zip
./build/bytefetch extract https://curl.se/download/curl-8.12.1.zip --folder curl-8.12.1/winbuild/
./build/bytefetch github list https://github.com/chzaeem47/ByteFetch
./build/bytefetch github folder https://github.com/chzaeem47/ByteFetch include
./build/bytefetch queue list
```

## Testing

```bash
ctest --test-dir build --output-on-failure
python3 tests/benchmark.py
```

Recorded WSL results: all 8 automated tests passed. Four-download controlled benchmark: 0.869 s sequential and 0.238 s concurrent (3.66x). Selective extraction: 239 bytes of payload from a 10,486,037-byte synthetic ZIP (99.9977% savings, rounded). Actual performance depends on file composition, server support and network conditions. See benchmark-results.txt.

## Limitations and local data

Selective ZIP extraction requires range support and supported unencrypted ZIP entries. Public GitHub API rate limits apply. Direct downloads need direct file URLs. Byte-perfect resumption depends on server support and a strong ETag. The speed cap controls application payload processing. Media uploads are limited to 64 MiB. Scanned-PDF compression rasterizes pages. Foreground segmentation can miss complex edges. Local inputs, processed files and history are kept in samples/ and downloads/. These directories are ignored by Git. Remove files only when they are no longer needed.

## Team

- Zaeem Ahmad — FA24-BCS-240
- Arslan Ahmad — FA24-BCS-238
- Ali Imran — FA24-BCS-228

## Third-party software

See THIRD_PARTY.md for dependencies and model attribution.

Project license: MIT (see LICENSE).
