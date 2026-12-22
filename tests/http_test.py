"""Offline integration tests. Only the loopback interface is used."""
import os
import sys
import subprocess
import tempfile
import threading
import time
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

payload = bytes(range(256)) * 128

class Server(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == '/redirect':
            self.send_response(302)
            self.send_header('Location', '/sample.bin?key=test')
            self.end_headers()
            return
        if self.path == '/missing':
            self.send_error(404)
            return
        part = self.headers.get('Range') == 'bytes=0-0' and self.path != '/ignore'
        self.send_response(206 if part else 200)
        if part:
            segment = '1-1' if self.path == '/bad' else '0-0'
            self.send_header('Content-Range', f'bytes {segment}/{len(payload)}')
        self.send_header('Content-Length', str(1 if part else len(payload)))
        self.end_headers()
        if part or self.path == '/truncated':
            self.wfile.write(payload[:1])
        elif self.path == '/slow':
            self.wfile.write(payload[:4000])
            time.sleep(0.35)
            self.wfile.write(payload[4000:])
        else:
            self.wfile.write(payload)

exe = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory() as tmp, ThreadingHTTPServer(('127.0.0.1', 0), Server) as server:
    threading.Thread(target=server.serve_forever, daemon=True).start()
    def run(cmd, path, *args, ok=True):
        url = f'http://127.0.0.1:{server.server_port}/{path}'
        p = subprocess.run([exe, cmd, url, *args], cwd=tmp, capture_output=True,
                           text=True, timeout=5, env=dict(os.environ, no_proxy='127.0.0.1'))
        assert (p.returncode == 0) == ok, (p.stdout, p.stderr)
        return p.stdout + p.stderr
    folder = Path(tmp) / 'downloads'
    assert 'Size: 32768 bytes' in run('probe', 'redirect')
    assert 'Range support: no' in run('probe', 'ignore')
    run('probe', 'bad', ok=False)
    assert not folder.exists()
    run('download', 'redirect')
    dest = folder / 'sample.bin'
    assert dest.read_bytes() == payload
    dest.write_bytes(b'keep')
    run('download', 'redirect', ok=False)
    assert dest.read_bytes() == b'keep'
    assert 'ETA' in run('download', 'slow', 'demo.bin')
    assert (folder / 'demo.bin').read_bytes() == payload
    run('download', 'missing', ok=False)
    run('download', 'truncated', ok=False)
    run('download', 'sample.bin', '../outside', ok=False)
    assert sorted(p.name for p in folder.iterdir()) == ['demo.bin', 'sample.bin']
    server.shutdown()
