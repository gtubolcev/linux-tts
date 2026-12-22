#!/usr/bin/python3
"""Silero TTS v5_6_ru.pt -> the model directory of audio.cpp's silero_tts family.

    python3 -I silero-convert.py v5_6_ru.pt OUT_DIR

The .pt (from the Silero Team's server) is a torch.package archive: the weights
are in the pickle of the TorchScript object tree.  It is read without torch and
without running anything from it: the unpickler below accepts only tensors,
containers and dummy objects.  The weight values are copied unchanged, only
renamed, into model.safetensors; config.json and NOTICE are written beside it.
"""
import collections
import io
import json
import pickle
import re
import sys
import zipfile
from pathlib import Path

import numpy as np

ROOT = "ru_emph_q_public/.data/"
DATA_PKL = ROOT + "ts_code/2/data.pkl"
TENSORS = 294

SYMBOLS = ["_", "~", "|", "!", "+", ",", "-", ".", ":", ";", "?"] + [chr(c) for c in range(0x430, 0x450)] + \
          ["\u0451", "\u2013", "\u2026", " "]

# .pt names -> the engine's, applied in this order
RENAMES = [
    (r"^tacotron\.decoder\.(pre|post)_vanilla_layers\.0\.", r"ac.decoder.\1."),
    (r"^tacotron\.decoder\.shorten_layers\.1\.", r"ac.decoder.short1."),
    (r"^tacotron\.decoder\.pos_encoder\.", r"ac.decoder.pos."),
    (r"^tacotron\.decoder\.", r"ac.decoder."),
    (r"^tacotron\.embedding\.", r"ac.encoder.embedding."),
    (r"^tacotron\.encoder\.pos_encoder\.", r"ac.encoder.pos."),
    (r"^tacotron\.encoder\.", r"ac.encoder."),
    (r"^tacotron\.speaker_embedding\.", r"ac.spk_emb."),
    (r"^tacotron\.", r"ac."),
    (r"^(dur|pitch)_predictor\.(?:dur|pitch)_pred\.transformer\.pos_encoder\.", r"\1.pos."),
    (r"^(dur|pitch)_predictor\.(?:dur|pitch)_pred\.(?:transformer\.)?", r"\1."),
    (r"^vocoder\.backbone\.convnext\.", r"voc.backbone.blocks."),
    (r"^vocoder\.backbone\.final_layer_norm\.", r"voc.backbone.final_norm."),
    (r"^vocoder\.backbone\.", r"voc.backbone."),
    (r"^vocoder\.head\.istft\.", r"voc."),
    (r"^vocoder\.head\.", r"voc."),
    (r"\.self_attn\.", r".attn."),
]

DTYPES = {"FloatStorage": np.float32, "DoubleStorage": np.float64, "HalfStorage": np.float16,
          "LongStorage": np.int64, "IntStorage": np.int32, "ShortStorage": np.int16,
          "CharStorage": np.int8, "ByteStorage": np.uint8, "BoolStorage": np.bool_}


class Obj:
    """stands for any TorchScript object: only its attributes are kept"""
    def __init__(self):
        self.state = {}

    def __setstate__(self, state):
        self.state = state


# in the checkpoint but not used by the voice (and not in the engine)
UNUSED = re.compile(r"^ac\.(decoder\.shorten_layers\.0|energy_proj)\.|\.(emotion|emphasis)_embedding\.")


def rebuild_tensor(storage, offset, size, stride, *_):
    if any(s < 0 for s in size) or any(t < 0 for t in stride) or offset < 0:
        raise pickle.UnpicklingError("bad tensor")
    if not all(size):
        return np.zeros(size, storage.dtype)
    if offset + sum((s - 1) * t for s, t in zip(size, stride)) >= len(storage):
        raise pickle.UnpicklingError("tensor outside its storage")
    return np.lib.stride_tricks.as_strided(
        storage[offset:], size, [t * storage.itemsize for t in stride]).copy()


class Loader(pickle.Unpickler):
    def __init__(self, data, archive):
        super().__init__(io.BytesIO(data), encoding="utf-8")
        self.archive = archive

    def find_class(self, module, name):
        if module == "collections" and name == "OrderedDict":
            return collections.OrderedDict
        if module == "torch._utils" and name in ("_rebuild_tensor", "_rebuild_tensor_v2"):
            return rebuild_tensor
        if module == "torch._utils" and name == "_rebuild_parameter":
            return lambda data, *_: data
        if module == "torch" and name in DTYPES:
            return name
        if module == "torch" and name == "device":
            return str
        if module == "torch.jit._pickle":
            return lambda value, *_: value
        if module.startswith("__torch__"):
            return type(name, (Obj,), {})
        raise pickle.UnpicklingError("refused: %s.%s" % (module, name))

    def persistent_load(self, pid):
        if pid[0] != "storage":
            raise pickle.UnpicklingError("unknown persistent id")
        return np.frombuffer(self.archive.read(ROOT + str(pid[2])), DTYPES[pid[1]])


def walk(obj, path, tensors, attrs, seen):
    if isinstance(obj, np.ndarray):
        tensors[path] = obj
        return
    if isinstance(obj, Obj):
        if id(obj) in seen:
            return
        seen.add(id(obj))
        obj = obj.state
    if isinstance(obj, dict):
        for k, v in obj.items():
            if k == "mean_std_coef":
                attrs[k] = v
            walk(v, "%s.%s" % (path, k) if path else str(k), tensors, attrs, seen)
    elif isinstance(obj, (list, tuple)):
        for i, v in enumerate(obj):
            walk(v, "%s.%d" % (path, i), tensors, attrs, seen)


def save_file(tensors, path, metadata):
    """a safetensors file without the safetensors package: JSON header, then the
    tensors in name order, little endian, 8-byte aligned header"""
    dtypes = {"float32": "F32", "float16": "F16", "int64": "I64", "int32": "I32",
              "int8": "I8", "uint8": "U8", "bool": "BOOL", "float64": "F64"}
    header, offset, arrays = {"__metadata__": metadata}, 0, []
    for name in sorted(tensors):
        a = np.ascontiguousarray(tensors[name])
        a = a.astype(a.dtype.newbyteorder("<"), copy=False)
        header[name] = {"dtype": dtypes[a.dtype.name], "shape": list(a.shape),
                        "data_offsets": [offset, offset + a.nbytes]}
        offset += a.nbytes
        arrays.append(a)
    head = json.dumps(header, separators=(",", ":")).encode()
    head += b" " * (-len(head) % 8)
    tmp = Path(str(path) + ".part")
    with open(tmp, "wb") as f:
        f.write(len(head).to_bytes(8, "little"))
        f.write(head)
        for a in arrays:
            f.write(a.tobytes())
    tmp.replace(path)


def main():
    pt, out = Path(sys.argv[1]), Path(sys.argv[2])
    found, attrs = {}, {}
    with zipfile.ZipFile(pt) as archive:
        walk(Loader(archive.read(DATA_PKL), archive).load(), "", found, attrs, set())
    tensors = {}
    for name, a in found.items():
        for pattern, to in RENAMES:
            name = re.sub(pattern, to, name)
        # the positional encoding tables are computed by the engine
        if not name.startswith(("ac.", "dur.", "pitch.", "voc.")) or name.endswith(".pos.pe") or UNUSED.search(name):
            continue
        if a.dtype != np.float32:
            continue
        assert name not in tensors, name
        tensors[name] = a
    tensors["ac.mean_std_table"] = np.array(attrs["mean_std_coef"], np.float32)
    if len(tensors) != TENSORS:
        sys.exit("expected %d tensors, found %d" % (TENSORS, len(tensors)))

    out.mkdir(parents=True, exist_ok=True)
    save_file(tensors, out / "model.safetensors", {"format": "silero_tts_v1"})
    config = {"format": "silero_tts_v1", "language": "ru", "sample_rate": 48000, "n_fft": 2400,
              "hop_length": 600, "symbols": SYMBOLS,
              "speakers": ["aidar", "baya", "kseniya", "eugene", "xenia"],
              "source": "snakers4/silero-models v5_6_ru.pt", "license": "CC-BY-NC-SA-4.0"}
    (out / "config.json").write_text(json.dumps(config, indent=2, ensure_ascii=False) + "\n",
                                     encoding="utf-8")
    (out / "NOTICE").write_text(
        "Silero TTS v5_6_ru (https://github.com/snakers4/silero-models), Copyright Silero Team.\n"
        "Licence: CC BY-NC-SA 4.0, non-commercial use only. Converted on this computer from\n"
        "v5_6_ru.pt: the weights renamed, their values unchanged.\n", encoding="utf-8")
    print("tensors %d, parameters %d" % (len(tensors), sum(a.size for a in tensors.values())))


if __name__ == "__main__":
    main()
