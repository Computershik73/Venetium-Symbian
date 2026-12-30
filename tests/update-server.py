#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""GitHub's releases for tests/update.sh: update-server.py PORT PACKAGE.
/CASE/latest is the answer of releases/latest, /CASE/Venetium_VERSION.sis the package. A
CASE is words with "-" between: vVERSION the version; cut: every connection ends
after 1 MB; whole: it knows of no parts; slow: half a MB a second; bad: another digest;
gone: no package there; none: no release."""
import hashlib, http.server, json, sys, time

port = int(sys.argv[1]); data = open(sys.argv[2], "rb").read()


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        case, name = self.path.strip("/").split("/", 1)
        words = case.split("-")
        if name == "latest":
            version = [w for w in words if w[0] == "v"][0]
            digest = hashlib.sha256(data + (b"x" if "bad" in words else b"")).hexdigest()
            answer = {"tag_name": version, "body": "New.\n\ninstalled-bytes: 104171965\n", "assets": [
                {"name": "notes.txt", "size": 5, "digest": "sha256:" + "0" * 64, "browser_download_url": "http://127.0.0.1:%d/x" % port},
                {"name": "Venetium_%s.sis" % version[1:], "size": len(data), "digest": "sha256:" + digest,
                 "browser_download_url": "http://127.0.0.1:%d/%s/Venetium_%s.sis" % (port, case, version[1:])}]}
            if "none" in words:
                return self.answer(404, b'{"message": "Not Found"}', {})
            return self.answer(200, json.dumps(answer).encode(), {"Content-Type": "application/json"})
        if "gone" in words:
            return self.answer(404, b"", {})
        first, wanted = 0, self.headers.get("Range")
        if wanted and "whole" not in words:
            first = int(wanted.split("=")[1].split("-")[0])
        body = data[first:]
        self.send_response(206 if first else 200)
        self.send_header("Content-Length", str(len(body)))
        if first:
            self.send_header("Content-Range", "bytes %d-%d/%d" % (first, len(data) - 1, len(data)))
        self.end_headers()
        sent = 0
        while sent < len(body):
            if "cut" in words and sent >= 1 << 20:
                self.close_connection = True
                return
            self.wfile.write(body[sent:sent + 65536]); sent += 65536
            if "slow" in words:
                time.sleep(1 / 8)

    def answer(self, code, body, headers):
        self.send_response(code)
        for name, value in headers.items():
            self.send_header(name, value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, form, *args):
        print(self.headers.get("Range") if hasattr(self, "headers") else "", form % args, flush=True)


http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
