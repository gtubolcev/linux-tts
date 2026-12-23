#!/usr/bin/env python3
"""download.py DIR: the voices of voices.list from rhasspy/piper-voices at the
pinned revision, into DIR (<key>.onnx, <key>.onnx.json, <key>.MODEL_CARD).

With SHA256SUMS.src beside this script every file is checked against it.
"""
import hashlib
import sys
import time
import urllib.request
from pathlib import Path

REV = "97f2183611472245675bc257b5849a85ad0e853e"
BASE = "https://huggingface.co/rhasspy/piper-voices/resolve/" + REV + "/"

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)

sums = {}
listed = here / "SHA256SUMS.src"
if listed.exists():
    for line in listed.read_text().splitlines():
        digest, name = line.split()
        sums[name] = digest

for line in (here / "voices.list").read_text().splitlines():
    if not line.strip() or line.startswith("#"):
        continue
    key = line.split()[0]
    lang, name, quality = key.split("-", 2)
    base = f"{BASE}{lang.split('_')[0]}/{lang}/{name}/{quality}/"
    for remote, local in ((f"{key}.onnx", f"{key}.onnx"),
                          (f"{key}.onnx.json", f"{key}.onnx.json"),
                          ("MODEL_CARD", f"{key}.MODEL_CARD")):
        path = out / local
        if not path.exists():
            request = urllib.request.Request(base + remote,
                                             headers={"User-Agent": "linux-tts-packaging"})
            with urllib.request.urlopen(request, timeout=600) as response:
                part = out / (local + ".part")
                part.write_bytes(response.read())
                part.rename(path)
            time.sleep(1)
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        if sums and sums.get(local) != digest:
            sys.exit(f"{local}: checksum differs from SHA256SUMS.src")
        print(f"{digest}  {local}", flush=True)
