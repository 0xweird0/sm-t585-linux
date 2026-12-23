#!/usr/bin/env python3
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
"""Turn the animations of preview.html into theme files for tools/charger.c.

usage: make-themes.py [theme number ...]     (none: all of them)
needs: chromium, python3 with numpy, Pillow and lz4

A theme holds a short loop for every 5 % of battery. The number itself is not
in the pictures: the tablet draws it with the digits stored in the file.
"""
import http.server, json, os, shutil, struct, subprocess, sys, tempfile, threading
import numpy as np
from PIL import Image
import lz4.block

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "themes")
FPS, LOOP, FADE = 12, 41, 8
STAGES = list(range(0, 101, 5))

JS = r"""
{addEventListener('error',e=>fetch('/fail',{method:'POST',body:e.message}));const N=+new URLSearchParams(location.search).get('n');
const send=(p,b)=>fetch(p,{method:'POST',body:b});
(async()=>{on=false;run=false;tickStop=true;
 await document.fonts.load('700 100px "Barlow Condensed"');
 const px=A[N][0]==='The Fallen',w=px?150:A[N][0]==='Singularity'?400:600,h=w*1.6,cv=document.createElement('canvas');cv.width=w;cv.height=h;const c=cv.getContext('2d',{willReadFrequently:true});
 const shot=(p,tt)=>{c.setTransform(w/W,0,0,h/H,0,0);c.globalAlpha=1;c.globalCompositeOperation='source-over';c.lineCap='butt';c.lineJoin='miter';c.fillStyle='#000';c.fillRect(0,0,W,H);A[N][2](c,tt,p/100);return c.getImageData(0,0,w,h).data};
 const S=JOB.stages,pos=[];for(const p of S){label=null;shot(p,9);pos.push(label)}
 /* digits, as the tablet will show them: 1200 pixels wide */
 const L=pos[0],k=2,g0=document.createElement('canvas');g0.width=400;g0.height=Math.ceil((L.pix?25:L.size)*(L.pix?1:1.1)*(L.pix?1:k));if(L.pix)g0.height=40*1;
 const gw=[],gd=[];for(const ch of '0123456789%'){const q=document.createElement('canvas');let W1,H1;const x=q.getContext('2d');if(L.pix){W1=128;H1=200;q.width=W1;q.height=H1;x.fillStyle='#fff';NUM[ch].forEach((r,j)=>{for(let b=0;b<3;b++)if(r&(4>>b))x.fillRect(b*40,j*40,40,40)});W1=ch==='%'?120:160;const im=x.getImageData(0,0,128,200).data;const a=new Uint8Array(W1*H1);for(let j=0;j<H1;j++)for(let i=0;i<Math.min(W1,128);i++)a[j*W1+i]=im[(j*128+i)*4+3];gw.push(W1);gd.push(a)}
  else{F(x,L.size*k);W1=Math.ceil(x.measureText(ch).width);H1=Math.ceil(L.size*k*.86);q.width=W1;q.height=H1;F(x,L.size*k);x.textBaseline='middle';x.fillStyle='#fff';x.fillText(ch,0,H1/2+L.size*k*.02);const im=x.getImageData(0,0,W1,H1).data,a=new Uint8Array(W1*H1);for(let i=0;i<a.length;i++)a[i]=im[i*4+3];gw.push(W1);gd.push(a)}}
 await send('/meta',JSON.stringify({name:A[N][0],w,h,pos,gw,gh:gd[0].length/gw[0]}));await send('/glyphs',new Blob(gd));
 for(const p of S)await send('/sample',shot(p,9.6));
 for(const p of S)for(let i=0;i<JOB.loop+JOB.fade;i++)await send('/frame',shot(p,9+i/JOB.fps));
 await send('/done','')})().catch(e=>send('/fail',String(e.stack||e)))}
"""

def page():
    s = open(os.path.join(HERE, "preview.html"), encoding="utf-8").read()
    def r(a, b):
        nonlocal s
        assert s.count(a) == 1, (s.count(a), a)
        s = s.replace(a, b)
    r("const txt=(c,s,x,y,z,col,al='center')=>{", "let label=null,tickStop=false;const txt=(c,s,x,y,z,col,al='center')=>{if(/^\\d+%?$/.test(s)){label={x,y,size:z,col,left:al==='left',pct:String(s).endsWith('%')};return}")
    r("const num=(s,y,z,k,sh)=>{", "const num=(s,y,z,k,sh)=>{label={x:300,y:(y+z*2.5)*4,size:z,col:k,left:false,pct:true,pix:true};return;")
    r("const tick=n=>{", "const tick=n=>{if(tickStop)return;")
    job = json.dumps({"stages": STAGES, "loop": LOOP, "fade": FADE, "fps": FPS})
    i = s.rindex("}</script>")
    return (s[:i] + "const JOB=" + job + ";" + JS + s[i:]).encode()

def color(c):
    if c.startswith("#"):
        c = c[1:]
        return int("".join(x * 2 for x in c) if len(c) == 3 else c, 16)
    a = [int(float(v)) for v in c[c.index("(") + 1:-1].split(",")[:3]]
    return a[0] << 16 | a[1] << 8 | a[2]

class Theme:
    def __init__(self):
        self.done, self.error = threading.Event(), None
        self.samples, self.lut, self.buf, self.blobs = [], None, [], []

    def rgb(self, b):
        return np.frombuffer(b, np.uint8).reshape(self.m["h"], self.m["w"], 4)[:, :, :3]

    def palette(self):
        im = Image.fromarray(np.concatenate(self.samples))
        pal = im.quantize(255, method=Image.Quantize.MEDIANCUT, kmeans=2).getpalette()[:765]
        p = np.array(pal + [0] * (765 - len(pal)), np.int32).reshape(-1, 3)
        p = np.concatenate([[[0, 0, 0]], p])
        self.pal = p
        v = np.arange(64) * 255 // 63
        g = np.stack(np.meshgrid(v, v, v, indexing="ij"), -1).reshape(-1, 3)
        self.lut = np.concatenate([((x[:, None] - p[None]) ** 2).sum(-1).argmin(1) for x in np.array_split(g, 64)]).astype(np.uint8)

    def stage(self):
        """One loop; its start is faded into what follows its end."""
        f, prev = self.buf, None
        for i in range(LOOP):
            a = f[i]
            if i < FADE:
                k = (i + 1) / (FADE + 1)
                a = (f[LOOP + i] * (1 - k) + a * k).astype(np.uint8)
            q = (a >> 2).astype(np.int32)
            idx = self.lut[q[:, :, 0] << 12 | q[:, :, 1] << 6 | q[:, :, 2]]
            d = idx if prev is None else idx ^ prev
            self.blobs.append(lz4.block.compress(d.tobytes(), mode="high_compression", compression=9, store_size=False))
            prev = idx
        self.buf = []

    def post(self, path, b):
        if path == "/meta": self.m = json.loads(b)
        elif path == "/glyphs": self.glyphs = b
        elif path == "/sample": self.samples.append(self.rgb(b))
        elif path == "/frame":
            if self.lut is None: self.palette()
            self.buf.append(self.rgb(b))
            if len(self.buf) == LOOP + FADE: self.stage()
        elif path == "/fail": self.error = b.decode(); self.done.set()
        elif path == "/done": self.done.set()

    def write(self):
        m, z = self.m, 1200 // self.m["w"]
        p = m["pos"]
        h = struct.pack("<8s24s8I", b"GTXCHG1\0", m["name"].encode(), m["w"], m["h"], z, FPS, len(STAGES), LOOP,
                        color(p[0]["col"]), p[0]["left"] | p[0]["pct"] << 1)
        h += b"".join(struct.pack("<I", int(c[0]) << 16 | int(c[1]) << 8 | int(c[2])) for c in self.pal)
        for s, q in zip(STAGES, p): h += struct.pack("<3i", s, round(q["x"] * 2), round(q["y"] * 2))
        h += struct.pack("<I11I", m["gh"], *m["gw"]) + self.glyphs
        h += b"\0" * (-len(h) % 4)
        pos, tab = len(h) + 4 * (len(self.blobs) + 1), []
        for b in self.blobs: tab.append(pos); pos += len(b)
        tab.append(pos)
        os.makedirs(OUT, exist_ok=True)
        name = os.path.join(OUT, m["name"].lower().replace(" ", "-") + ".anim")
        with open(name + ".tmp", "wb") as f:
            f.write(h + struct.pack("<%dI" % len(tab), *tab) + b"".join(self.blobs))
        os.replace(name + ".tmp", name)
        print("%-28s %6.1f MB" % (os.path.basename(name), pos / 1e6), flush=True)

def make(n):
    th, html = Theme(), page()
    class H(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        def log_message(self, *a): pass
        def reply(self, b):
            self.send_response(200); self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
        def do_GET(self): self.reply(html if self.path.startswith("/?") else b"")
        def do_POST(self):
            b = self.rfile.read(int(self.headers["Content-Length"]))
            try: th.post(self.path, b)
            except Exception as e: th.error = repr(e); th.done.set()
            self.reply(b"")
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    prof = tempfile.mkdtemp(prefix="charging-")
    br = subprocess.Popen([shutil.which("chromium") or "google-chrome", "--headless=new", "--disable-gpu", "--user-data-dir=" + prof,
                           "--remote-debugging-port=0", "http://127.0.0.1:%d/?n=%d" % (srv.server_port, n)],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    ok = th.done.wait(600)
    br.terminate(); br.wait(); shutil.rmtree(prof, ignore_errors=True)
    if th.error or not ok: sys.exit("theme %d: %s" % (n, th.error or "timed out"))
    th.write()

if __name__ == "__main__":
    want = [int(a) for a in sys.argv[1:]] or range(10)
    if len(list(want)) == 1: make(list(want)[0])
    else:
        run, bad = [], 0
        for n in want:
            run.append(subprocess.Popen([sys.executable, os.path.abspath(__file__), str(n)]))
            while len([p for p in run if p.poll() is None]) >= 5: run[0].poll(); threading.Event().wait(.3)
        for p in run: bad |= p.wait()
        sys.exit(bad)
