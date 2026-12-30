#!/usr/bin/env python3
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
"""Files for tests/files.sh: files-server.py PORT PICTURE. /page has links to them, a
picture and a field for files; /file.sis comes as a download, /cut/... breaks off
after each 300 KB (and goes on where it is asked to), /slow/... takes its time,
/huge says that it has 90 GB; /upload tells what it was given."""
import http.server, re, sys, time

port = int(sys.argv[1]); picture = open(sys.argv[2], "rb").read()
data = bytes((i * 7 + i // 251) % 256 for i in range(1000003))
PAGE = """<!doctype html><meta charset=utf-8><meta name=viewport content="width=device-width"><title>Files</title>
<style>*{margin:0}a,input,img{position:absolute;left:10px}</style>
<a style="top:10px" href="/file.sis">a file</a><a style="top:50px" href="/cut/broken.zip">one that breaks off</a>
<a style="top:90px" href="/slow/slow.mp3">a slow one</a><a style="top:130px" target=_blank href="/file.sis">in a tab</a>
<a style="top:170px" href="/huge">a huge one</a><a style="top:210px" download="Мой: файл?.txt" href="data:text/plain,hello">of the page's own</a>
<input style="top:250px;height:30px;width:200px" type=file id=f accept=".txt,image/*"><img style="top:300px" width=120 src="/picture.jpg">
<input style="top:400px;height:30px;width:200px" type=file id=g multiple>
<script>for (const e of [f, g]) e.onchange = async () => { const d = new FormData; for (const x of e.files) d.append('x', x);
console.log('PAGE chosen: ' + [...e.files].map(x => x.name + ' ' + x.size).join(', ')); console.log('PAGE ' + await (await fetch('/upload', {method: 'POST', body: d})).text()) }
f.oncancel = () => console.log('PAGE nothing chosen')</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def send(self, code, body, kind, more={}):
        self.send_response(code); self.send_header("Content-Type", kind); self.send_header("Content-Length", str(len(body)))
        for k, v in more.items(): self.send_header(k, v)
        self.end_headers(); self.wfile.write(body)

    def do_GET(self):
        if self.path == "/page": return self.send(200, PAGE.encode(), "text/html")
        if self.path == "/picture.jpg": return self.send(200, picture, "image/jpeg", {"Cache-Control": "max-age=9999"})
        name = self.path.rsplit("/", 1)[-1]
        if self.path == "/huge":
            self.send_response(200); self.send_header("Content-Type", "application/zip"); self.send_header("Content-Length", str(90 << 30)); self.end_headers()
            self.wfile.write(data); self.close_connection = True; return
        if not name.endswith((".sis", ".zip", ".mp3")): return self.send(404, b"", "text/plain")
        first, wanted = 0, self.headers.get("Range")
        if wanted: first = int(re.match(r"bytes=(\d+)", wanted).group(1))
        body = data[first:]
        self.send_response(206 if wanted else 200)
        for k, v in {"Content-Type": "application/octet-stream", "Content-Length": str(len(body)), "ETag": '"1"', "Accept-Ranges": "bytes",
                     "Content-Disposition": 'attachment; filename="%s"' % name}.items(): self.send_header(k, v)
        if wanted: self.send_header("Content-Range", "bytes %d-%d/%d" % (first, len(data) - 1, len(data)))
        self.end_headers()
        for at in range(0, len(body), 20000):
            if "/cut/" in self.path and at >= 300000:
                self.close_connection = True; return
            self.wfile.write(body[at:at + 20000])
            if "/slow/" in self.path: time.sleep(0.4)

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        self.send(200, ("uploaded: %d bytes, %s" % (len(body), ", ".join(re.findall(r'filename="([^"]*)"', body.decode("latin-1"))))).encode(), "text/plain")

    def log_message(self, form, *args):
        print(self.headers.get("Range") if hasattr(self, "headers") else "", form % args, flush=True)


if len(sys.argv) > 3: open(sys.argv[3], "wb").write(data)
http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
