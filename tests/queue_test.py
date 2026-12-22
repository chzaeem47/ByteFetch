import subprocess as sp
import sys
import threading
import tempfile
import time

from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

exe = str(Path(sys.argv[1]).resolve())
data = bytes(range(256)) * 2048
calls = []

class Server(BaseHTTPRequestHandler):

    def log_message(self, *args):
        pass

    def do_GET(self):

        offset = int(
            self.headers.get("Range", "bytes=0-")[6:-1]
        )

        calls.append((
            self.path,
            offset,
            self.headers.get("If-Range")
        ))

        if (
            self.path == "/retry"
            and sum(c[0] == "/retry" for c in calls) == 1
        ):
            self.send_error(503)
            return

        changed = (
            self.path == "/change"
            and any(
                p == "/change" and o
                for p, o, _ in calls
            )
        )

        tag = '"new"' if changed else '"old"'
        payload = data[::-1] if changed else data

        if self.headers.get("If-Range") != tag:
            offset = 0

        self.send_response(206 if offset else 200)

        if offset:
            self.send_header(
                "Content-Range",
                f"bytes {offset}-{len(payload)-1}/{len(payload)}"
            )

        self.send_header("ETag", tag)

        self.send_header(
            "Content-Length",
            str(len(payload) - offset)
        )

        self.end_headers()

        for i in range(offset, len(payload), 8192):

            try:
                self.wfile.write(payload[i:i+8192])
            except OSError:
                return

            if self.path != "/retry":
                time.sleep(.014)


with tempfile.TemporaryDirectory() as root, \
     ThreadingHTTPServer(("127.0.0.1", 0), Server) as server:

    threading.Thread(
        target=server.serve_forever,
        daemon=True
    ).start()

    url = f"http://127.0.0.1:{server.server_port}"
    out = Path(root) / "downloads"

    def run(*args, fail=False):

        result = sp.run(
            [exe, "queue", *args],
            cwd=root,
            text=True,
            capture_output=True,
            timeout=10
        )

        assert (result.returncode != 0) == fail, (
            args, result.stdout, result.stderr
        )

        return result.stdout

    def start(i):

        process = sp.Popen(
            [exe, "queue", "run"],
            cwd=root
        )

        for _ in range(200):

            file = out / ".queue" / f"{i}.part"

            if file.exists() and file.stat().st_size > 16000:
                return process

            time.sleep(.01)

        process.kill()
        raise AssertionError("No partial data")

    run("add", url, "../bad", fail=True)

    run("add", url + "/file", "first.bin")

    process = start(1)

    run("run", fail=True)
    run("pause", "1")

    assert process.wait(timeout=4) == 0
    assert "paused" in run("list")

    run("resume", "1")
    run("run")

    assert calls[-1][1] > 0
    assert calls[-1][2] == '"old"'
    assert (out / "first.bin").read_bytes() == data

    print("PASS: Pause and resume")

    run("add", url + "/change", "changed.bin")

    process = start(2)
    process.kill()
    process.wait()

    run("run")

    assert (out / "changed.bin").read_bytes() == data[::-1]

    print("PASS: Crash recovery and changed remote file")

    run("add", url + "/file", "cancel.bin")

    process = start(3)

    run("cancel", "3")

    assert process.wait(timeout=4) == 0
    assert not (out / "cancel.bin").exists()
    assert not (out / ".queue/3.part").exists()

    print("PASS: Cancellation")

    run("add", url + "/retry", "retry.bin")
    run("run")

    assert (out / "retry.bin").read_bytes() == data

    print("PASS: Automatic retry")

    run("add", url + "/file", "existing.bin")

    (out / "existing.bin").write_bytes(b"preserve")

    run("run", fail=True)

    assert (out / "existing.bin").read_bytes() == b"preserve"

    print("PASS: File overwrite protection")
    print(run("list"))

    server.shutdown()
