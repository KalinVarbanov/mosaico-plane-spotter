#!/usr/bin/env python3
"""Save simulator canvas captures: POST {"name": ..., "data": "data:image/png;base64,..."}
to http://127.0.0.1:3299/ and the PNG lands in the output folder.

    python tools/store_shots/receiver.py <out_dir>

In the simulator page (http://127.0.0.1:3222/):
    fetch('http://127.0.0.1:3299/', {method: 'POST', body: JSON.stringify(
        {name: 'radar', data: document.querySelector('canvas').toDataURL('image/png')})})
"""
import base64
import http.server
import json
import pathlib
import re
import sys

OUT = pathlib.Path(sys.argv[1])
OUT.mkdir(parents=True, exist_ok=True)


class Handler(http.server.BaseHTTPRequestHandler):
    def _cors(self):
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Headers", "*")
        self.send_header("Access-Control-Allow-Methods", "POST, OPTIONS")

    def do_OPTIONS(self):
        self.send_response(204)
        self._cors()
        self.end_headers()

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        name = re.sub(r"[^a-z0-9_]", "", body["name"].lower()) or "shot"
        data = base64.b64decode(body["data"].split(",", 1)[1])
        (OUT / f"{name}.png").write_bytes(data)
        self.send_response(200)
        self._cors()
        self.end_headers()
        self.wfile.write(f"saved {name}.png {len(data)}".encode())


http.server.HTTPServer(("127.0.0.1", 3299), Handler).serve_forever()
