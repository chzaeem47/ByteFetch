import json
import sys
import tempfile
import threading
import time
import subprocess as sp

from pathlib import Path
from urllib.request import Request, urlopen
from urllib.error import HTTPError
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

data = b"ByteFetch" * 32768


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

    proc = sp.Popen(
        [
            str(Path(sys.argv[1]).resolve()),
            "--test"
        ],
        cwd=root,
        stdout=sp.PIPE,
        text=True
    )

    try:

        base = proc.stdout.readline().strip().removesuffix(
            "/health"
        )

        token = proc.stdout.readline().strip().split()[-1]

        def api(
            path,
            body=None,
            status=200,
            auth=True,
            origin=None
        ):

            headers = {
                "Content-Type": "application/json"
            }

            if auth:

                headers["Authorization"] = (
                    "Bearer " + token
                )

            if origin:

                headers["Origin"] = origin

            req = Request(
                base + path,
                None if body is None
                else json.dumps(body).encode(),
                headers
            )

            try:

                response = urlopen(req, timeout=5)

            except HTTPError as e:

                response = e

            with response:

                assert response.status == status, (
                    path,
                    response.status,
                    response.read()
                )

                return json.load(response)

        def start(**args):

            result = api("/jobs", args, 202)

            return "/jobs/" + str(result["job"])

        def done(path):

            for _ in range(150):

                result = api(path)

                if result["state"] != "running":

                    assert result["state"] == "done", result

                    return result

                time.sleep(.05)

            raise AssertionError("Timeout")

        assert api(
            "/health",
            auth=False
        )["status"] == "ready"

        print("PASS: API health check")

        api(
            "/queue",
            status=401,
            auth=False
        )

        print("PASS: Authentication")

        api(
            "/queue",
            status=403,
            origin="https://example.org"
        )

        print("PASS: Origin validation")

        api(
            "/jobs",
            {"action": "shell"},
            400
        )

        api(
            "/jobs",
            {
                "action": "remove-bg",
                "name": "../secret.jpg"
            },
            400
        )

        print("PASS: Invalid operation rejection")

        assert api("/queue") == []

        done(start(
            action="add",
            url=f"http://127.0.0.1:{server.server_port}/",
            name="demo.bin"
        ))

        print("PASS: Add download")

        done(start(
            action="priority",
            id="1",
            level="high"
        ))

        done(start(
            action="pause",
            id="1"
        ))

        assert api("/queue")[0]["state"] == "paused"

        done(start(
            action="resume",
            id="1"
        ))

        print("PASS: Queue controls")

        job = start(
            action="run",
            limit="256"
        )

        time.sleep(.35)

        row = api("/queue")[0]

        assert (
            row["state"] == "running"
            and 0 < row["bytes"] < len(data)
        ), row

        print("PASS: Live download progress")

        done(job)

        assert api("/queue")[0]["state"] == "done"

        assert (
            Path(root) / "downloads/demo.bin"
        ).read_bytes() == data

        print("PASS: Download integrity")
        print("PASS: Backend integration")

    finally:

        proc.terminate()

        proc.wait(timeout=5)

        server.shutdown()
