#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""tests/pages with files from any place in them, as films want: media-server.py PORT."""
import http.server, os, re, sys

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), "pages"))


class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        path = self.translate_path(self.path)
        if not os.path.isfile(path):
            return self.send_error(404)
        data = open(path, "rb").read()
        asked = re.match(r"bytes=(\d+)-(\d*)", self.headers.get("Range") or "")
        first, last = (int(asked[1]), int(asked[2] or len(data) - 1)) if asked else (0, len(data) - 1)
        last = min(last, len(data) - 1)
        self.send_response(206 if asked else 200)
        self.send_header("Content-Type", self.guess_type(path)); self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(last - first + 1))
        if asked: self.send_header("Content-Range", "bytes %d-%d/%d" % (first, last, len(data)))
        self.end_headers()
        try: self.wfile.write(data[first:last + 1])
        except OSError: self.close_connection = True


http.server.ThreadingHTTPServer((sys.argv[2] if len(sys.argv) > 2 else "127.0.0.1", int(sys.argv[1])), Handler).serve_forever()
