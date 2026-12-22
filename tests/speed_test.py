import tempfile
import threading
import time
import sys
import subprocess as sp

from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

exe = str(Path(sys.argv[1]).resolve())

data = bytes(range(256)) * 2048


class Handler(BaseHTTPRequestHandler):

    def do_GET(self):

        self.send_response(200)

        self.send_header(
            "Content-Length",
            str(len(data))
        )

        self.end_headers()

        self.wfile.write(data)


with tempfile.TemporaryDirectory() as root, \
     ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:

    threading.Thread(
        target=server.serve_forever,
        daemon=True
    ).start()

    args = [exe, "queue"]

    def run(*a):

        sp.run(
            args + list(a),
            cwd=root,
            check=True
        )

    out = Path(root) / "downloads"

    for i, level in enumerate(
        ["high", "medium", "low"], 1
    ):

        run(
            "add",
            f"http://127.0.0.1:{server.server_port}/",
            f"{i}.bin"
        )

        run("priority", str(i), level)

    def sizes():

        return [
            (out / ".queue" / f"{i}.part").stat().st_size
            for i in range(1, 4)
        ]

    start = time.monotonic()

    p = sp.Popen(
        args + ["run", "256"],
        cwd=root
    )

    try:

        time.sleep(2)

        a = sizes()

        print("First interval:", a, flush=True)

        assert a[0] > a[1] > a[2] > 0

        print("PASS: Priority scheduling", flush=True)

        print("Switching priorities...", flush=True)

        run("priority", "1", "low")
        run("priority", "3", "high")

        time.sleep(2)

        b = [
            x - y
            for x, y in zip(sizes(), a)
        ]

        print("After priority switch:", b, flush=True)

        assert b[2] > b[1] > b[0] > 0

        print("PASS: Dynamic priority switch", flush=True)

        assert p.wait(timeout=12) == 0

        elapsed = time.monotonic() - start

        print("Total seconds:", round(elapsed, 2))

        assert 5.8 <= elapsed < 14

        print("PASS: Shared bandwidth limit")

        for i in range(1, 4):

            assert (
                out / f"{i}.bin"
            ).read_bytes() == data

        print("PASS: File integrity")
        print("PASS: All downloads completed")

    finally:

        if p.poll() is None:

            p.kill()
            p.wait()

        server.shutdown()
