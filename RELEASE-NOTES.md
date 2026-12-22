# ByteFetch Glacier v0.10.0-beta.1

First public beta for Ubuntu and WSL2.

- Selective remote ZIP extraction and public GitHub repository browsing.
- Concurrent downloads, persistent queue, recovery, live speed visualization, and weighted bandwidth scheduling.
- Local JPEG/scanned PDF compression and offline U²-Net background removal.

Install with `bash scripts/install.sh`, then launch with `bash scripts/launch.sh`. Open http://127.0.0.1:8788. Internet access is required for initial dependency/model installation. The source archive includes prebuilt frontend assets.

Measured on the team's WSL laptop: 8/8 automated tests passed. Four-download controlled benchmark: 3.66x median speedup. Selective extraction used 239 payload bytes from a synthetic 10,486,037-byte ZIP. Results vary by archive, server and connection.

This beta requires Ubuntu/WSL2 and a compatible x86-64 CPU/Python environment. See README.md for current format, download, and image-processing limitations. The installer does not bundle third-party AI model weights.

