#!/usr/bin/env python3
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
"""Does every package in installer/shell.txt exist for ARM64 today?

Downloads the package lists of all distros (about 60 MB) and says what is
missing. Needs xz, zstd and tar.
"""
import concurrent.futures as cf, io, lzma, gzip, os, re, subprocess, sys, tarfile, urllib.request
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "installer")

def get(url):
    return urllib.request.urlopen(url, timeout=60).read()

def unpack(name, data):
    if name.endswith(".xz"): return lzma.decompress(data)
    if name.endswith(".gz"): return gzip.decompress(data)
    if name.endswith(".zst"): return subprocess.run(["zstd", "-dc"], input=data, capture_output=True, check=True).stdout
    return data

def fields(name):
    with open(os.path.join(ROOT, name)) as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                yield [x.strip() for x in line.split("|")]

LINKS = {f[0]: f for f in fields("links.txt")}

def apt(base, suite, parts):
    out = set()
    for p in parts:
        text = unpack(".xz", get(f"{base}/dists/{suite}/{p}/binary-arm64/Packages.xz")).decode()
        out |= set(re.findall(r"^Package: (\S+)", text, re.M))
        for x in re.findall(r"^Provides: (.+)", text, re.M):
            out |= {y.split()[0] for y in x.split(",")}
    return out

def debian():
    return apt("https://deb.debian.org/debian", LINKS["debian"][3].split()[1], ["main", "non-free-firmware"])

def ubuntu():
    text = get("https://cdimage.ubuntu.com/ubuntu-base/releases/" + LINKS["ubuntu"][3].split("/")[5] + "/release/").decode()
    suite = os.environ.get("UBUNTU_SUITE", "resolute")
    return apt("http://ports.ubuntu.com/ubuntu-ports", suite, ["main", "universe"])

def arch():
    out = set()
    for r in ("core", "extra", "alarm"):
        with tarfile.open(fileobj=io.BytesIO(get(f"http://mirror.archlinuxarm.org/aarch64/{r}/{r}.db"))) as t:
            for m in t:
                if m.name.endswith("/desc"):
                    d = t.extractfile(m).read().decode()
                    out.add(re.search(r"%NAME%\n(\S+)", d)[1])
                    g = re.search(r"%GROUPS%\n((?:.+\n)+)", d)
                    out |= {"@" + x for x in g[1].split()} if g else set()
    return out

def alpine():
    out = set()
    for r in ("main", "community"):
        with tarfile.open(fileobj=io.BytesIO(get(f"{LINKS['alpine'][3]}/{r}/aarch64/APKINDEX.tar.gz"))) as t:
            out |= set(re.findall(r"^P:(\S+)", t.extractfile("APKINDEX").read().decode(), re.M))
    return out

def fedora():
    v = re.search(r"releases/(\d+)/", LINKS["fedora"][3])[1]
    b = f"https://dl.fedoraproject.org/pub/fedora/linux/releases/{v}/Everything/aarch64/os/"
    md = get(b + "repodata/repomd.xml").decode()
    find = lambda k: next(h for h in re.findall(r'href="([^"]+)"', md) if re.search(k, h))
    p, c = find(r"primary\.xml"), find(r"comps[^/]*\.xml")
    out = set(re.findall(r"<name>([^<]+)</name>", unpack(p, get(b + p)).decode()))
    text = unpack(c, get(b + c)).decode()
    for e in re.findall(r"<(?:group|environment)>.*?</(?:group|environment)>", text, re.S):
        out.add("@" + re.search(r"<id>([^<]+)", e)[1])
    return out

want = [f for f in fields("shell.txt") if f[0] in LINKS]
with cf.ThreadPoolExecutor() as pool:
    have = dict(zip(names := [n for n in LINKS if n != "helper"], pool.map(lambda n: globals()[n](), names)))
have["helper"] = have["alpine"]
bad = 0
for d, what, pkgs in want:
    miss = [p for p in pkgs.split() if p not in have[d]]
    if miss:
        bad += 1
        print(f"{d:8}{what:10} missing: {' '.join(miss)}")
print("\n".join(f"{d:8}{len(have[d])} packages, {sum(w[0] == d for w in want)} lines checked" for d in names))
sys.exit(bad > 0)
