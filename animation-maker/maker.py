#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
"""Charging animation maker: opens in the browser and writes .anim files.

usage: maker.py [--port 8585] [--no-browser] [--tablet USER@ADDRESS]
needs: python3 with Flask; ffmpeg for videos and GIFs

It answers only this computer, because it can write files and reach the tablet.
"""
import argparse, atexit, json, os, re, shutil, socket, subprocess, tempfile, threading, time, webbrowser

try:
    from flask import Flask, Response, abort, jsonify, request, send_from_directory
except ImportError:
    raise SystemExit("Flask is missing. Install it: pip install flask, or: sudo apt install python3-flask")

HERE = os.path.dirname(os.path.abspath(__file__))
THEMES = os.path.join(HERE, "themes")
GALLERY = os.path.join(HERE, "preview.html")
ON_TABLET = "/data/linux/charging"
TABLET_USB = ("10.55.0.2", 4585)
TMP = tempfile.mkdtemp(prefix="anim-maker-")
CLIP = os.path.join(TMP, "clip")
atexit.register(shutil.rmtree, TMP, ignore_errors=True)

app = Flask(__name__, static_folder=None)
app.config["MAX_CONTENT_LENGTH"] = 4 << 30
args = None
info = {}


@app.before_request
def only_our_page():
    """Other web sites must not be able to use this server through the browser."""
    if request.host.rsplit(":", 1)[0] not in ("127.0.0.1", "localhost"):
        abort(403)
    if request.method != "GET" and request.headers.get("X-Maker") != "1":
        abort(403)


@app.errorhandler(400)
@app.errorhandler(404)
@app.errorhandler(500)
@app.errorhandler(502)
def say(e):
    return jsonify(error=e.description), e.code


@app.get("/")
def index():
    return send_from_directory(HERE, "index.html", max_age=0)


@app.get("/<name>.js")
def script(name):
    return send_from_directory(HERE, name + ".js", max_age=0)


@app.get("/fx.wasm")
def effects():
    return send_from_directory(HERE, "fx.wasm", mimetype="application/wasm", max_age=0)


@app.get("/builtin")
def builtin():
    """The gallery, changed to draw on request and to report the battery number."""
    with open(GALLERY, encoding="utf-8") as f:
        s = f.read()
    for old, new in (
        ("const txt=(c,s,x,y,z,col,al='center')=>{",
         "let label=null,still=false;const txt=(c,s,x,y,z,col,al='center')=>{if(/^\\d+%?$/.test(s)){"
         "label={x,y,size:z,col,left:al==='left',pct:String(s).endsWith('%')};return}"),
        ("const num=(s,y,z,k,sh)=>{",
         "const num=(s,y,z,k,sh)=>{label={x:300,y:(y+z*2.5)*4,size:z,col:k,left:false,pct:true,pix:true};return;"),
        ("const tick=n=>{", "const tick=n=>{if(still)return;"),
    ):
        if s.count(old) != 1:
            abort(500, "preview.html changed: maker.py no longer finds its drawing code")
        s = s.replace(old, new)
    s = re.sub(r'<link rel="stylesheet"[^>]*>', "", s)
    i = s.rindex("}</script>")
    return s[:i] + """still=true;on=run=false;window.CH={names:A.map(a=>a[0]),draw(n,c,w,h,t,p){label=null;
c.setTransform(w/W,0,0,h/H,0,0);c.globalAlpha=1;c.globalCompositeOperation='source-over';c.lineCap='butt';c.lineJoin='miter';
c.fillStyle='#000';c.fillRect(0,0,W,H);A[n][2](c,t,p);c.setTransform(1,0,0,1,0,0);c.globalAlpha=1;return label}};""" + s[i:]


@app.post("/clip")
def clip():
    if not shutil.which("ffmpeg"):
        abort(400, "Install ffmpeg to open videos and GIFs")
    with open(CLIP, "wb") as f:
        shutil.copyfileobj(request.stream, f, 1 << 20)
    p = subprocess.run(
        ["ffprobe", "-v", "error", "-protocol_whitelist", "file", "-select_streams", "v:0", "-show_entries",
         "stream=width,height,duration,avg_frame_rate,nb_frames:format=duration,format_name", "-of", "json", CLIP],
        capture_output=True, text=True, timeout=60)
    d = json.loads(p.stdout or "{}")
    if p.returncode or not d.get("streams"):
        abort(400, "This file has no picture ffmpeg can read")
    s, fmt = d["streams"][0], d.get("format", {})
    try:
        length = float(s.get("duration") or fmt.get("duration") or 0)
    except ValueError:
        length = 0
    a, _, b = s.get("avg_frame_rate", "0/1").partition("/")
    rate = int(a) / int(b) if int(b or 0) else 0
    still = "image2" in fmt.get("format_name", "") or "_pipe" in fmt.get("format_name", "") or length < 0.1
    info.clear()
    info.update(w=s["width"], h=s["height"], length=0 if still else length, fps=round(rate, 2), still=still)
    return jsonify(info)


@app.get("/frames")
def frames():
    """Raw RGBA pictures, already in the size of the theme."""
    if not info:
        abort(404, "Open a file first")
    q = request.args
    try:
        w, h, n = int(q["w"]), int(q["h"]), int(q["n"])
        fps, start, x = float(q["fps"]), float(q["start"]), float(q["x"])
    except (KeyError, ValueError):
        abort(400, "bad request")
    if not (16 <= w <= 1200 and 16 <= h <= 1920 and 1 <= n <= 700 and 0.01 <= fps <= 60 and start >= 0 and 0 <= x <= 1):
        abort(400, "bad request")
    if q.get("fit") == "whole":
        size = f"scale={w}:{h}:force_original_aspect_ratio=decrease:flags=lanczos,pad={w}:{h}:(ow-iw)/2:(oh-ih)/2"
    else:
        size = f"scale={w}:{h}:force_original_aspect_ratio=increase:flags=lanczos,crop={w}:{h}:(iw-ow)*{x}:(ih-oh)/2"
    cmd = ["ffmpeg", "-v", "error", "-nostdin", "-protocol_whitelist", "file,pipe"]
    if not info["still"]:
        cmd += ["-ss", str(start)]
    cmd += ["-i", CLIP, "-an", "-sn", "-vf", ("" if info["still"] else f"fps={fps},") + size + ",setsar=1",
            "-frames:v", str(1 if info["still"] else n), "-f", "rawvideo", "-pix_fmt", "rgba", "-"]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)

    def stream():
        try:
            while b := p.stdout.read(1 << 20):
                yield b
        finally:
            p.kill()
            p.wait()
    return Response(stream(), mimetype="application/octet-stream")


def theme_path(name):
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,50}\.anim", name):
        abort(400, "bad file name")
    return os.path.join(THEMES, name)


@app.get("/themes")
def themes():
    os.makedirs(THEMES, exist_ok=True)
    return jsonify([{"file": f, "size": os.path.getsize(os.path.join(THEMES, f))}
                    for f in sorted(os.listdir(THEMES)) if f.endswith(".anim")])


@app.post("/themes/<name>")
def save(name):
    path = theme_path(name)
    if os.path.exists(path) and request.args.get("replace") != "1":
        return jsonify(error="exists"), 409
    data = request.get_data()
    if data[:8] != b"GTXCHG1\0":
        abort(400, "not a theme file")
    os.makedirs(THEMES, exist_ok=True)
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)
    return jsonify(path=path)


def usb_connect(wait):
    """The tablet, when its page "Add from PC" is open."""
    end = time.monotonic() + wait
    while True:
        try:
            s = socket.create_connection(TABLET_USB, 2)
            s.settimeout(30)
            f = s.makefile("rb")
            if f.readline(64) == b"T585 READY 1\n":
                return s, f
            s.close()
        except OSError:
            pass
        if time.monotonic() > end:
            abort(502, "The tablet did not answer. In its boot menu open Charging look, then Add from PC, "
                       "and connect the USB cable. Then send again")
        time.sleep(0.5)


def send_usb(path, name):
    s, f = usb_connect(20)

    def answer():
        a = f.readline(200).decode("ascii", "replace").strip()
        if a.startswith("ERROR"):
            abort(502, "Tablet: " + a[6:])
        return a
    try:
        with s, open(path, "rb") as data:
            s.sendall(f"T585ANIM 1 {name} {os.path.getsize(path)}\n".encode())
            if answer() == "GO":
                s.sendfile(data)
                if answer() == "OK":
                    return
    except OSError:
        pass
    abort(502, "The connection stopped. Check the cable and send again")


@app.post("/send/<name>")
def send(name):
    path = theme_path(name)
    if not os.path.exists(path):
        abort(404, "Save the theme first")
    if not args.tablet:
        send_usb(path, name)
        return jsonify(chosen=True)
    dest = f"{ON_TABLET}/{name}"
    put = f"mkdir -p {ON_TABLET} && cat > {dest}.new && mv {dest}.new {dest}"
    cmd = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=6", "--", args.tablet, put]
    try:
        with open(path, "rb") as f:
            p = subprocess.run(cmd, stdin=f, capture_output=True, text=True, timeout=300)
    except FileNotFoundError:
        abort(502, "Install ssh, or start maker.py without --tablet and use the USB cable")
    except subprocess.TimeoutExpired:
        abort(502, "The tablet did not answer over SSH")
    if p.returncode:
        abort(502, "SSH: " + ((p.stderr or p.stdout).strip()[-200:] or "failed"))
    return jsonify(chosen=False)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", type=int, default=8585)
    ap.add_argument("--no-browser", action="store_true")
    ap.add_argument("--tablet", metavar="USER@ADDRESS", help="send over SSH instead of the USB cable")
    args = ap.parse_args()
    url = f"http://127.0.0.1:{args.port}/"
    print("Charging animation maker:", url)
    if not args.no_browser:
        threading.Timer(0.7, webbrowser.open, [url]).start()
    app.run("127.0.0.1", args.port, threaded=True)
