#!/usr/bin/python3 -I
"""Installs a voice of the Piper voice collection (rhasspy/piper-voices on
Hugging Face) for sd_audiocpp: downloads it from a fixed revision and
converts it to GGUF with piper-convert.py, into
~/.local/share/audiocpp-tts/piper-<key>.

usage: piper-voices.py install KEY [--force]     KEY: de_DE-thorsten-medium
       piper-voices.py remove KEY

Output, exit status and cancelling are those of audiocpp-models.py, which
does the work; sizes and MD5 sums come from the collection's voices.json,
itself checked by SHA-256. The list of voices and their licences is shown by
the settings app from the same file.
"""
import hashlib, importlib.util, json, os, re, signal, sys, urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("acpp_models", HERE / "audiocpp-models.py")
acpp = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(acpp)
Failure = acpp.Failure

# the revision the settings app lists, too (voice-source-piper.c)
BASE = ("https://huggingface.co/rhasspy/piper-voices/resolve/"
        "97f2183611472245675bc257b5849a85ad0e853e/")
INDEX = {"path": "voices.json", "size": 265361,
         "sha256": "5e571307ac4f203715786998940ad2188efe6af733b7a4f004b3a7f7139d1bdc"}
SMALL = 1 << 20
KEY = r"([a-z]{2,3})_([A-Z]{2})-([A-Za-z0-9_]+)-(x_low|low|medium|high)"


def fetch(path, limit, digest, want):
    try:
        req = urllib.request.Request(BASE + path, headers={"User-Agent": acpp.USER_AGENT})
        with urllib.request.urlopen(req, timeout=acpp.TIMEOUT) as r:
            if not r.geturl().startswith("https://"):
                raise Failure("download", "redirected away from https: " + path)
            data = r.read(limit + 1)
    except OSError as e:
        raise Failure("download", "%s: %s" % (path, getattr(e, "reason", e)))
    if len(data) > limit or hashlib.new(digest, data).hexdigest() != want:
        raise Failure("checksum", "%s is not the expected file" % path)
    return data


def dir_name(key):
    return "piper-" + key.lower().replace("_", "-")


def licence_of(card):
    m = re.search(r"(?im)^[\s*-]*licen[sc]e\s*:\s*(.{1,200}?)\s*$", card)
    if not m:
        return "not stated"
    licence = m.group(1)
    # "See URL": the card names a page instead of a licence
    url = re.search(r"(?im)^[\s*-]*URL\s*:\s*(https?://\S{1,200})", card)
    if licence.lower().rstrip(".") == "see url" and url:
        # the M-AILABS dataset states its terms (BSD-like) in its repository
        return ("M-AILABS (BSD-like)" if "m-ailabs" in url.group(1)
                else "see " + url.group(1))
    return licence


def model_entry(key):
    """what audiocpp-models.py needs to install the voice"""
    m = re.fullmatch(KEY, key)
    lang, region, name, quality = m.groups()
    index = json.loads(fetch(INDEX["path"], INDEX["size"], "sha256", INDEX["sha256"]))
    voice = index.get(key)
    if voice is None:
        raise Failure("unknown", "no voice %s in the collection" % key)
    folder = "%s/%s_%s/%s/%s/" % (lang, lang, region, name, quality)
    files = {}
    for f in (key + ".onnx.json", "MODEL_CARD", key + ".onnx"):
        info = voice["files"].get(folder + f)
        if info is None:
            if f == "MODEL_CARD":
                continue
            raise Failure("catalogue", "the collection has no " + f)
        files[f] = {"url": BASE + folder + f, "to": f, "size": int(info["size_bytes"]),
                    "md5": info["md5_digest"]}
    # refused before the big download
    conf = files[key + ".onnx.json"]
    config = json.loads(fetch(folder + conf["to"], SMALL, "md5", conf["md5"]))
    kind = config.get("phoneme_type", "espeak")
    if kind not in ("espeak", "PhonemeType.ESPEAK"):
        raise Failure("unsupported", str(kind))
    licence, homepage = "not stated", BASE + folder
    if "MODEL_CARD" in files:
        card = files["MODEL_CARD"]
        licence = licence_of(fetch(folder + "MODEL_CARD", SMALL, "md5", card["md5"])
                             .decode("utf-8", "replace"))
        card["keep"] = True
    onnx = files[key + ".onnx"]["size"]
    return {"id": dir_name(key), "label": "Piper " + key, "languages": [lang],
            "homepage": homepage, "licence": {"spdx": licence, "url": homepage},
            "disk": 2 * onnx, "downloads": list(files.values()),
            "convert": ["piper-convert.py", "{data}/piper-gguf-spec.json", key,
                        "{src}", "{out}"]}


def main(argv):
    for s in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(s, acpp.on_signal)
    os.umask(0o022)
    if len(argv) < 3 or argv[1] not in ("install", "remove") \
            or not re.fullmatch(KEY, argv[2]):
        sys.exit(__doc__.strip())
    key = argv[2]
    try:
        if argv[1] == "remove":
            acpp.cmd_remove([{"id": dir_name(key)}], dir_name(key))
        else:
            acpp.cmd_install([model_entry(key)], dir_name(key), "--force" in argv[3:])
    except Failure as e:
        acpp.emit(stage="error", code=e.code, message=str(e))
        return 1
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as e:
        acpp.emit(stage="error", code="catalogue", message=str(e))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
