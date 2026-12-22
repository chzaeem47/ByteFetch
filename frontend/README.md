# ByteFetch Glacier
Run from the Phase 10 project with `python3 frontend/launch.py` and open http://127.0.0.1:8788. Ctrl+C stops the gateway and its child API. BYTEFETCH_UI_PORT changes the gateway port. The launcher uses the API's ephemeral-loopback-port mode, and keeps its session token in the local process.
## Frontend development
Use Node 20 or newer. Run `npm ci` and `npm run build` in frontend/. The launcher serves dist/. The included build runs without npm or an internet connection. Public URL tools still need network access. The media features require the Phase 9 environment and model.
## Download monitoring
Queue rows come from the engine. Throughput is estimated from the change in partial-file bytes across samples roughly 800 ms apart. The chart retains 45 seconds in memory. Workers use the existing scheduler. The limit applies when starting a run. A separate probe supplies the expected size for new dashboard jobs when the server reports it. Size hints are cached in the browser.
## Files
Queue and archive/repository downloads use the existing downloads directory. Uploads and outputs are stored in samples under unique names. Save result copies a processed file to the browser's downloads. Uploaded copies and outputs remain on disk until removed. Each upload is limited to 64 MiB. PDF compression is for scanned documents and rasterizes their pages.
