"""Serve the built Glacier UI and relay same-origin requests to the local engine."""
import http.client
import json
import os
import re
import secrets
import shutil
import subprocess
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit, unquote
import mimetypes

ROOT = Path(__file__).resolve().parents[1]
DIST = Path(__file__).resolve().parent / "dist"
SAMPLES = ROOT / "samples"
MAX_UPLOAD = 64 * 1024 * 1024

class Gateway(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def respond(self, status, data, kind="application/json"):
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy", "default-src 'self'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'; object-src 'none'")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def dispatch(self):
        path = unquote(urlsplit(self.path).path)
        host = f"127.0.0.1:{self.server.server_port}"
        if self.headers.get("Host") != host or self.headers.get("Origin", "http://"+host) != "http://"+host:
            raise ValueError("Open the printed local address")
        if path.startswith("/api/") and self.headers.get("X-ByteFetch") != "Glacier":
            raise ValueError("Use the ByteFetch interface")
        if self.command == "POST" and path == "/api/upload":
            suffix = self.headers.get("X-Extension","").lower()
            size = int(self.headers.get("Content-Length",0))
            if suffix not in {"jpg","jpeg","png","webp","pdf"} or not 0 < size <= MAX_UPLOAD:
                raise ValueError("Choose a supported file up to 64 MiB")
            name = secrets.token_hex(12)+"."+suffix
            target = SAMPLES / name
            with target.open("xb") as f:
                try:
                    left = size
                    while left:
                        block = self.rfile.read(min(left, 65536))
                        if not block: raise ValueError("Upload interrupted")
                        f.write(block)
                        left -= len(block)
                except BaseException:
                    target.unlink(missing_ok=True)
                    raise
            return self.respond(201,json.dumps({"name":name}).encode())
        if self.command == "GET" and path.startswith("/api/result/"):
            name = path.removeprefix("/api/result/")
            if not re.fullmatch(r"[0-9a-f]{24}-(?:cutout\.png|compressed\.(?:jpg|pdf))",name):
                raise ValueError("Invalid output")
            file = SAMPLES / name
            if file.is_symlink(): raise ValueError("Invalid output")
            return self.respond(200,file.read_bytes(),mimetypes.guess_type(name)[0])
        if path in ("/api/health","/api/queue","/api/jobs") or re.fullmatch(r"/api/jobs/[0-9]+",path):
            length = int(self.headers.get("Content-Length",0))
            if not 0 <= length <= 32768: raise ValueError("Request too large")
            conn = http.client.HTTPConnection("127.0.0.1",self.server.engine_port,timeout=10)
            try:
                conn.request(self.command,path,self.rfile.read(length) if length else None,
                    {"Authorization":"Bearer "+self.server.token,"Content-Type":"application/json"})
                response=conn.getresponse()
                return self.respond(response.status,response.read())
            finally: conn.close()
        if self.command!="GET": raise ValueError("Unknown operation")
        file=(DIST/(path.lstrip("/") or "index.html")).resolve()
        if not file.is_relative_to(DIST) or not file.is_file(): raise FileNotFoundError()
        self.respond(200,file.read_bytes(),mimetypes.guess_type(file.name)[0] or "application/octet-stream")

    def do_GET(self):
        try: self.dispatch()
        except FileNotFoundError: self.respond(404,b'{"error":"File unavailable"}')
        except ValueError as e: self.respond(400,json.dumps({"error":str(e)}).encode())
        except (ConnectionResetError,BrokenPipeError): pass
        except OSError: self.respond(503,b'{"error":"Local engine unavailable"}')
    do_POST = do_GET

if __name__ == "__main__":
    os.umask(0o077)
    SAMPLES.mkdir(exist_ok=True)
    if SAMPLES.is_symlink(): sys.exit("Use a real samples directory")
    if not (DIST/"index.html").exists(): sys.exit("Build the frontend first")
    with ThreadingHTTPServer(("127.0.0.1",int(os.getenv("BYTEFETCH_UI_PORT","8788"))),Gateway) as server:
        proc=subprocess.Popen([ROOT/"build/bytefetch_api","--test"],cwd=ROOT,stdout=subprocess.PIPE,text=True)
        try:
            server.engine_port=urlsplit(proc.stdout.readline().strip()).port
            server.token=proc.stdout.readline().removeprefix("Token: ").strip()
            if not server.engine_port or not server.token: sys.exit("Phase 10 API could not start")
            print(f"Open http://127.0.0.1:{server.server_port} in Windows Chrome",flush=True)
            server.serve_forever()
        except KeyboardInterrupt: pass
        finally:
            proc.terminate()
            proc.wait()
