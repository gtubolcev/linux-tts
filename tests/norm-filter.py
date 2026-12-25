#!/usr/bin/python3 -I
"""norm-filter.py TTS-NORM-TEST TTS-NORMALIZE: the line-filter engines (command, prolog).

A fake filter program answers "F[text]<pid>"; checks that it is shared, restarted after a
crash, killed when it hangs, that an empty answer gives the text back, that a missing
program or an empty command leaves the text as it is, and that it ends with the server.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

TEST, HELPER = sys.argv[1], sys.argv[2]
ROOT = tempfile.mkdtemp(prefix="norm-filter-")
PYTHON = shutil.which("python3")
failed = []

FILTER = '''
import os, sys, time
flag = os.environ.get("FILTER_FLAG", "")
for line in sys.stdin:
    t = line.rstrip("\\n")
    if "DIE" in t and not os.path.exists(flag):
        open(flag, "w").close()
        os._exit(1)
    if "HANG" in t:
        time.sleep(60)
    if "EMPTY" in t:
        print("", flush=True)
        continue
    if "FLOOD" in t:
        sys.stdout.write("x" * 3000000 + "\\n")
        sys.stdout.flush()
        continue
    print("F[%s]%d" % (t, os.getpid()), flush=True)
'''
FPATH = os.path.join(ROOT, "filter.py")
with open(FPATH, "w") as f:
    f.write(FILTER)
# a "swipl" that the prolog engine starts with <data>/prolog/filter.pl as its argument
os.makedirs(os.path.join(ROOT, "data", "prolog"))
SWIPL = os.path.join(ROOT, "fakeswipl")
with open(SWIPL, "w") as f:
    f.write("#!/bin/sh\nexec %s %s\n" % (PYTHON, FPATH))
os.chmod(SWIPL, 0o755)
open(os.path.join(ROOT, "data", "prolog", "filter.pl"), "w").close()


def run(name, lines, *opts, env=None, timeout=90):
    rt = os.path.join(ROOT, "rt-" + name)
    os.makedirs(rt, mode=0o700, exist_ok=True)
    e = dict(os.environ, XDG_RUNTIME_DIR=rt, FILTER_FLAG=os.path.join(ROOT, "flag-" + name),
             **(env or {}))
    r = subprocess.run([TEST, "--python", PYTHON, "--helper", HELPER, "--idle", "2", *opts],
                       input="".join(x + "\n" for x in lines), capture_output=True, text=True,
                       env=e, timeout=timeout)
    return [x.split("\t", 1)[1] for x in r.stdout.splitlines()], rt


def check(name, ok, detail=""):
    print("%-4s %s %s" % ("ok" if ok else "FAIL", name, "" if ok else detail))
    if not ok:
        failed.append(name)


CMD = ["--engine", "command", "--command", "%s %s" % (PYTHON, FPATH)]
out, rt = run("basic", ["Мне 5 кг", "вторая", "третья"], *CMD)
check("command: answers", len(out) == 3 and out[0].startswith("F[Мне 5 кг]"), out)
check("command: one filter process", len({o.rsplit("]", 1)[1] for o in out}) == 1, out)

out, _ = run("prolog", ["Мне 5 кг"], "--engine", "ru_tn_prolog", "--prolog", SWIPL,
             "--data", os.path.join(ROOT, "data"))
check("prolog: answers", out and out[0].startswith("F[Мне 5 кг]"), out)

out, _ = run("nopl", ["Мне 5 кг"], "--engine", "ru_tn_prolog", "--prolog", SWIPL,
             "--data", os.path.join(ROOT, "nodata"))
check("prolog: no filter.pl -> text unchanged", out == ["Мне 5 кг"], out)

out, _ = run("empty-cmd", ["Мне 5 кг"], "--engine", "command", "--command", "")
check("command: empty command -> unchanged", out == ["Мне 5 кг"], out)

out, _ = run("missing", ["Мне 5 кг"], "--engine", "command", "--command", "/nonexistent/prog")
check("command: missing program -> unchanged", out == ["Мне 5 кг"], out)

out, _ = run("die", ["раз", "DIE два", "три"], *CMD)
check("crash: the line is retried on a fresh process", out[1].startswith("F[DIE два]"), out)
check("crash: later lines served", out[2].startswith("F[три]"), out)

t0 = time.monotonic()
out, _ = run("hang", ["раз", "HANG два", "три"], *CMD, "--timeout", "30000")
check("hang: answers unchanged, no deadlock", out[1] == "HANG два" or out[1].startswith("F["), out)
check("hang: finished in time", time.monotonic() - t0 < 60, time.monotonic() - t0)

out, _ = run("empty", ["раз", "EMPTY два", "три"], *CMD)
check("empty answer -> original text", out[1] == "EMPTY два", out)
check("after empty answer still works", out[2].startswith("F[три]"), out)

out, _ = run("flood", ["FLOOD", "после"], *CMD)
check("endless line -> original text", out[0] == "FLOOD", out[0][:40])
check("flood: next line served", out[1].startswith("F[после]") or out[1] == "после", out[1][:40])

out, rt = run("many", ["строка %d" % i for i in range(300)], *CMD)
check("many lines", len(out) == 300 and all(o.startswith("F[строка") for o in out), len(out))

time.sleep(5)
def cmdline(pid):
    try:
        with open("/proc/%s/cmdline" % pid, "rb") as f:
            return f.read()
    except OSError:     # it ended while we looked
        return b""

left = [p for p in os.listdir("/proc") if p.isdigit() and FPATH.encode() in cmdline(p)]
check("no filter process left after idle exit", not left, left)

shutil.rmtree(ROOT, ignore_errors=True)
sys.exit(1 if failed else 0)
