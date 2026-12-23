#!/usr/bin/env python3
"""A Piper voice (ONNX + JSON) -> the model directory of sd_audiocpp.

A port of audio.cpp's tools/gguf/piper_tts_onnx_weights_prepare.py followed
by `audiocpp_gguf --type orig`, with the standard library only (neither onnx
nor numpy): the weights are copied byte for byte out of the ONNX file.

usage: piper-convert.py SPEC KEY SRC OUT
  SPEC  piper-gguf-spec.json (audio.cpp's model_specs/piper_tts.json, as
        audiocpp_gguf writes it)
  KEY   the voice, "de_DE-thorsten-medium"
  SRC   directory with KEY.onnx and KEY.onnx.json
  OUT   gets KEY.gguf and audiocpp.ini

Run with python3 -I; the input is downloaded data.
"""
import json, re, struct, sys
from pathlib import Path

ALIGN = 32
MAX_SPEAKERS = 16                  # listed voices of a multi-speaker model
KEEP = "/dp/flows.0/Exp_output_0"  # the one computed constant that is needed
V_U8, V_I32, V_U32, V_STRING, V_ARRAY, V_U64, V_I64 = 0, 5, 4, 8, 9, 10, 11


class Bad(Exception):
    pass


# ---------------------------------------------------------- ONNX (protobuf)

def varint(b, i):
    v = shift = 0
    while True:
        if i >= len(b) or shift > 63:
            raise Bad("truncated ONNX file")
        c = b[i]
        i += 1
        v |= (c & 0x7f) << shift
        if not c & 0x80:
            return v, i
        shift += 7


def fields(b):
    """(number, value) of a message: an int, or a memoryview"""
    i = 0
    while i < len(b):
        key, i = varint(b, i)
        num, wire = key >> 3, key & 7
        if wire == 0:
            v, i = varint(b, i)
        else:
            if wire == 2:
                n, i = varint(b, i)
            elif wire in (1, 5):
                n = 8 if wire == 1 else 4
            else:
                raise Bad("unknown protobuf wire type")
            if i + n > len(b):
                raise Bad("truncated ONNX file")
            v = b[i:i + n]
            i += n
        yield num, v


def text(v):
    return bytes(v).decode("utf-8")


def tensor(msg):
    """(name, shape, float32 bytes), or None when it is not floating"""
    dims, dtype, name, raw, floats = [], 0, "", None, []
    for num, v in fields(msg):
        if num == 1:
            if isinstance(v, int):
                dims.append(v)
            else:
                i = 0
                while i < len(v):
                    d, i = varint(v, i)
                    dims.append(d)
        elif num == 2:
            dtype = v
        elif num == 4:
            floats.append(bytes(v))
        elif num == 5 and dtype == 10:       # float16 in int32_data
            i = 0
            while i < len(v):
                d, i = varint(v, i)
                floats.append(struct.pack("<H", d & 0xffff))
        elif num == 8:
            name = text(v)
        elif num == 9:
            raw = bytes(v)
        elif num == 14 and v != 0:
            raise Bad("external tensor data")
    if dtype not in (1, 10):
        if dtype == 11:
            raise Bad("double tensors are not supported")
        return None
    data = raw if raw is not None else b"".join(floats)
    count = 1
    for d in dims:
        count *= d
    if len(dims) > 8 or len(data) != count * (4 if dtype == 1 else 2):
        raise Bad("tensor %s does not fit its shape" % name)
    if dtype == 10:
        data = struct.pack("<%df" % count, *struct.unpack("<%de" % count, data))
    return name, dims, data


def conv_name(name, node, inputs):
    """the weight an exporter left unnamed, from the node that uses it"""
    if node.startswith("/flow/flows.") and node.endswith("/Conv"):
        return node[1:-len("/Conv")].replace("/", ".") + ".weight"
    # nodes called "Conv_5293" (mls, libritts): the bias has the layer's name
    for other in inputs:
        if other.startswith("flow.flows.") and other.endswith(".bias"):
            return other[:-len(".bias")] + ".weight"
    raise Bad("cannot name the tensor %s" % name)


def onnx_weights(path):
    model = memoryview(path.read_bytes())
    graph = next((v for n, v in fields(model) if n == 7), None)
    if graph is None:
        raise Bad("no graph in the ONNX file")
    consumers, initializers = {}, []
    for num, v in fields(graph):
        if num == 1:                                   # node
            inputs, node = [], ""
            for n2, v2 in fields(v):
                if n2 == 1:
                    inputs.append(text(v2))
                elif n2 == 3:
                    node = text(v2)
            for name in inputs:
                consumers[name] = (node, inputs)
        elif num == 5:
            initializers.append(v)
    out = {}
    for msg in initializers:
        t = tensor(msg)
        if t is None:
            continue
        name, dims, data = t
        if name.startswith("/") and name != KEEP:
            continue
        if name == "sid":
            name = "enc_p.emb.weight"
        elif name.startswith("onnx::Conv_"):
            name = conv_name(name, *consumers.get(name, ("", [])))
        out[name] = (dims, data)
    if KEEP not in out:
        # the same constant of a model exported without hierarchical names:
        # the only 2x1 factor there is
        found = [n for n, (dims, _) in out.items()
                 if n.startswith("onnx::Mul_") and dims == [2, 1]]
        if len(found) != 1:
            raise Bad("no duration predictor scale in the ONNX file")
        out[KEEP] = out.pop(found[0])
    # what is left of these are the exporter's own constants
    out = {n: t for n, t in out.items() if not n.startswith("onnx::")}
    return out


# --------------------------------------------------------------------- GGUF

def s(v):
    b = v.encode("utf-8")
    return struct.pack("<Q", len(b)) + b


def kv(key, vtype, val, sub=None):
    out = s(key) + struct.pack("<I", vtype)
    if vtype == V_STRING:
        return out + s(val)
    if vtype == V_U32:
        return out + struct.pack("<I", val)
    if sub == V_U8:
        return out + struct.pack("<IQ", sub, len(val)) + val
    if sub == V_STRING:
        return out + struct.pack("<IQ", sub, len(val)) + b"".join(s(x) for x in val)
    fmt = {V_I32: "i", V_U64: "Q", V_I64: "q"}[sub]
    return out + struct.pack("<IQ", sub, len(val)) + struct.pack("<%d%s" % (len(val), fmt), *val)


def pad(n):
    return (n + ALIGN - 1) // ALIGN * ALIGN


def write_gguf(out, name, spec, config, weights):
    names = sorted(weights)
    full = ["weights/" + n for n in names]
    ranks = [len(weights[n][0]) for n in names]
    shapes = [d for n in names for d in weights[n][0]]
    meta = [kv("general.architecture", V_STRING, "audiocpp"),
            kv("general.name", V_STRING, name),
            kv("audiocpp.tensor_name_format", V_STRING, "native"),
            kv("audiocpp.source_format", V_STRING, ".safetensors"),
            kv("audiocpp.weight_type", V_STRING, "orig"),
            kv("audiocpp.model_spec.version", V_U32, 1),
            kv("audiocpp.model_spec.family", V_STRING, "piper_tts"),
            kv("audiocpp.model_spec.json", V_STRING, spec),
            kv("audiocpp.tensor_sources.names", V_ARRAY, ["weights"], V_STRING),
            kv("audiocpp.tensor_sources.paths", V_ARRAY, ["model.safetensors"], V_STRING),
            kv("audiocpp.embedded_files.names", V_ARRAY, ["config.json"], V_STRING),
            kv("audiocpp.embedded_files.offsets", V_ARRAY, [0, len(config)], V_U64),
            kv("audiocpp.embedded_files.data", V_ARRAY, config, V_U8),
            kv("audiocpp.tensor_names", V_ARRAY, full, V_STRING),
            kv("audiocpp.tensor_ranks", V_ARRAY, ranks, V_I32),
            kv("audiocpp.tensor_shapes", V_ARRAY, shapes, V_I64)]
    infos, offset = [], 0
    for n, f in zip(names, full):
        # as ggml counts them: trailing ones of the reversed shape are dropped
        dims = weights[n][0][::-1] or [1]
        while len(dims) > 1 and dims[-1] == 1:
            dims = dims[:-1]
        infos.append(s(f) + struct.pack("<I", len(dims)) + struct.pack("<%dQ" % len(dims), *dims)
                     + struct.pack("<IQ", 0, offset))
        offset += pad(len(weights[n][1]))
    tmp = out.with_name(out.name + ".partial")
    with open(tmp, "wb") as fo:
        fo.write(struct.pack("<IIQQ", 0x46554747, 3, len(names), len(meta)))
        for part in meta + infos:
            fo.write(part)
        fo.write(b"\0" * (pad(fo.tell()) - fo.tell()))
        for n in names:
            data = weights[n][1]
            fo.write(data)
            fo.write(b"\0" * (pad(len(data)) - len(data)))
    tmp.replace(out)


# ----------------------------------------------------------------- manifest

def manifest(key, config):
    """audiocpp.ini as packaging/piper-voices/make-source.sh writes it"""
    lang = key.split("_", 1)[0]
    voice = key.split("-", 1)[1]
    ini = ("[model]\nfamily=piper_tts\nfile=%s.gguf\nname=piper\nlanguage=%s\n" % (key, lang))
    speakers = config.get("speaker_id_map")
    num = config.get("num_speakers", 1)
    names = []
    if isinstance(speakers, dict) and len(speakers) > 1:
        names = sorted((k for k, v in speakers.items() if isinstance(v, int)),
                       key=lambda k: speakers[k])
        names = [k for k in names if re.fullmatch(r"[A-Za-z0-9_.-]{1,48}", k)]
    elif isinstance(num, int) and num > 1:
        names = [str(i) for i in range(num)]
    if not names:
        return ini + "\n[voice %s]\n" % voice
    for n in names[:MAX_SPEAKERS]:
        ini += "\n[voice %s-%s]\nspeaker=%s\n" % (voice, n, n)
    return ini


def main(argv):
    if len(argv) != 4:
        sys.exit(__doc__.strip())
    spec_path, key, src, out = Path(argv[0]), argv[1], Path(argv[2]), Path(argv[3])
    if not re.fullmatch(r"[a-z]{2,3}_[A-Z]{2}-[A-Za-z0-9_]+-(x_low|low|medium|high)", key):
        sys.exit("bad voice key %r" % key)
    try:
        config = json.loads((src / (key + ".onnx.json")).read_text(encoding="utf-8"))
        if config.get("phoneme_type", "espeak") not in ("espeak", "PhonemeType.ESPEAK"):
            raise Bad("this voice does not use espeak-ng phonemes")
        ini = manifest(key, config)
        config["format"] = "piper_tts_inference_config_v1"
        cfg = (json.dumps(config, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
        out.mkdir(parents=True, exist_ok=True)
        write_gguf(out / (key + ".gguf"), "work-" + key,
                   spec_path.read_text(encoding="utf-8").rstrip("\n"), cfg,
                   onnx_weights(src / (key + ".onnx")))
        (out / "audiocpp.ini").write_text(ini, encoding="utf-8")
    except (Bad, OSError, ValueError, KeyError, AttributeError, TypeError) as e:
        sys.exit("piper-convert: %s" % e)


if __name__ == "__main__":
    main(sys.argv[1:])
