import re
import io
import time
import zipfile
import tempfile
import threading
import subprocess

from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

exe = Path("build/bytefetch").resolve()

payload = b"ByteFetch benchmark\n" * 32768
buffer = io.BytesIO()

with zipfile.ZipFile(buffer, "w") as archive:
    archive.writestr(
        "large.bin",
        b"x" * (10 * 1024 * 1024)
    )
    archive.writestr(
        "notes/readme.txt",
        payload[:4096],
        zipfile.ZIP_DEFLATED
    )

zip_data = buffer.getvalue()


class Server(BaseHTTPRequestHandler):

    def log_message(self, *args):
        pass

    def do_GET(self):

        is_zip = self.path == "/sample.zip"
        data = zip_data if is_zip else payload

        match = re.fullmatch(
            r"bytes=(\d+)-(\d*)",
            self.headers.get("Range", "")
        )

        start, end = 0, len(data) - 1

        if match:
            start = int(match[1])
            end = int(match[2]) if match[2] else end

            if not 0 <= start <= end < len(data):
                self.send_error(416)
                return

        body = data[start:end + 1]

        if not is_zip:
            time.sleep(0.20)

        self.send_response(206 if match else 200)

        if match:
            self.send_header(
                "Content-Range",
                f"bytes {start}-{end}/{len(data)}"
            )

        self.send_header("Content-Length", str(len(body)))
        self.send_header("ETag", '"benchmark-v1"')
        self.end_headers()
        self.wfile.write(body)


with tempfile.TemporaryDirectory() as tmp, \
     ThreadingHTTPServer(("127.0.0.1", 0), Server) as server:

    threading.Thread(
        target=server.serve_forever,
        daemon=True
    ).start()

    root = Path(tmp)
    url = f"http://127.0.0.1:{server.server_port}"

    def run(folder, *args):

        folder.mkdir(exist_ok=True)

        result = subprocess.run(
            [str(exe), *args],
            cwd=folder,
            capture_output=True,
            text=True,
            timeout=30
        )

        if result.returncode:
            raise RuntimeError(
                result.stdout + result.stderr
            )

        return result.stdout

    print("===== SELECTIVE ZIP EXTRACTION =====")

    print(run(
        root / "zip",
        "extract",
        url + "/sample.zip",
        "--file",
        "notes/readme.txt"
    ))

    target = list(
        (root / "zip" / "downloads").rglob("readme.txt")
    )

    assert len(target) == 1
    assert target[0].read_bytes() == payload[:4096]

    times = {}

    for mode in ("sequential", "parallel"):

        samples = []

        for trial in range(3):

            folder = root / f"{mode}-{trial}"
            start = time.monotonic()

            for i in range(4):

                run(
                    folder,
                    "queue",
                    "add",
                    url + "/file",
                    f"file{i}.bin"
                )

                if mode == "sequential":
                    run(folder, "queue", "run")

            if mode == "parallel":
                run(folder, "queue", "run")

            samples.append(time.monotonic() - start)

            for i in range(4):

                assert (
                    folder / "downloads" / f"file{i}.bin"
                ).read_bytes() == payload

        times[mode] = sorted(samples)[1]

    print("===== PERFORMANCE RESULTS =====")

    for mode, value in times.items():
        print(f"{mode}: {value:.3f} seconds")

    print(
        f"Speedup: "
        f"{times['sequential']/times['parallel']:.2f}x"
    )

    print("File integrity: PASS")
    server.shutdown()
