#!/usr/bin/python3 -I
"""piper-convert.py PIPER-CONVERT: the ONNX to GGUF converter of Piper voices.

The voices are made up here: a few small tensors in the protobuf form of
ONNX, named the ways the exporters of real voices name them.
"""
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


def varint(n):
    out = b""
    while True:
        c, n = n & 0x7f, n >> 7
        out += bytes([c | (0x80 if n else 0)])
        if not n:
            return out


def field(num, v):
    if isinstance(v, int):
        return varint(num << 3) + varint(v)
    if isinstance(v, str):
        v = v.encode()
    return varint(num << 3 | 2) + varint(len(v)) + v


def tensor(name, dims):
    count = 1
    for d in dims:
        count *= d
    return (b"".join(field(1, d) for d in dims) + field(2, 1) + field(8, name)
            + field(9, struct.pack("<%df" % count, *range(count))))


def node(name, *inputs):
    return b"".join(field(1, i) for i in inputs) + field(3, name)


def onnx(tensors, nodes):
    graph = (b"".join(field(1, n) for n in nodes)
             + b"".join(field(5, t) for t in tensors))
    return field(7, graph)


def gguf_tensors(path):
    """the tensor names of a GGUF file as the converter writes it"""
    data = path.read_bytes()
    assert data[:4] == b"GGUF"
    found, i = [], data.find(b"weights/", data.find(b"audiocpp.tensor_shapes"))
    while i >= 0:
        n = struct.unpack_from("<Q", data, i - 8)[0]
        found.append(data[i + len("weights/"):i + n].decode())
        i = data.find(b"weights/", i + n)
    return found


def convert(converter, work, key, config, model):
    src, out = work / "src" / key, work / "out" / key
    src.mkdir(parents=True)
    (src / (key + ".onnx")).write_bytes(model)
    (src / (key + ".onnx.json")).write_text(json.dumps(config))
    spec = work / "spec.json"
    spec.write_text("{}\n")
    run = subprocess.run([sys.executable, "-I", converter, spec, key, src, out],
                         capture_output=True, text=True, timeout=60)
    return run, out


def main():
    converter = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)

        # one speaker, hierarchical names
        model = onnx([tensor("sid", [3, 2]),
                      tensor("onnx::Conv_7", [2, 2, 1]),
                      tensor("/dp/flows.0/Exp_output_0", [2, 1]),
                      tensor("/some/Constant_output_0", [1])],
                     [node("/flow/flows.0/enc/in_layers.0/Conv", "x", "onnx::Conv_7")])
        run, out = convert(converter, work, "de_DE-a-low", {}, model)
        assert run.returncode == 0, run.stderr
        assert gguf_tensors(out / "de_DE-a-low.gguf") == [
            "/dp/flows.0/Exp_output_0", "enc_p.emb.weight",
            "flow.flows.0.enc.in_layers.0.weight"]
        ini = (out / "audiocpp.ini").read_text()
        assert "file=de_DE-a-low.gguf\n" in ini and "language=de\n" in ini
        assert ini.endswith("\n[voice a-low]\n")

        # many speakers, numbered nodes and an unnamed duration scale
        model = onnx([tensor("onnx::Conv_8", [2, 2, 1]),
                      tensor("flow.flows.2.enc.cond_layer.bias", [2]),
                      tensor("onnx::Mul_9", [2, 1]),
                      tensor("onnx::Add_10", [1])],
                     [node("Conv_5", "x", "onnx::Conv_8", "flow.flows.2.enc.cond_layer.bias")])
        speakers = {"s%d" % i: i for i in reversed(range(30))}
        run, out = convert(converter, work, "en_US-b-high",
                           {"speaker_id_map": speakers, "num_speakers": 30}, model)
        assert run.returncode == 0, run.stderr
        assert gguf_tensors(out / "en_US-b-high.gguf") == [
            "/dp/flows.0/Exp_output_0", "flow.flows.2.enc.cond_layer.bias",
            "flow.flows.2.enc.cond_layer.weight"]
        ini = (out / "audiocpp.ini").read_text()
        assert ini.count("[voice ") == 16
        assert "[voice b-high-s0]\nspeaker=s0\n" in ini and "b-high-s16" not in ini

        # refused: other phonemes, a damaged file, a weight nothing names
        run, _ = convert(converter, work, "uk_UA-c-low", {"phoneme_type": "text"}, model)
        assert run.returncode != 0 and "espeak" in run.stderr, run.stderr
        run, _ = convert(converter, work, "de_DE-d-low", {}, model[:-5])
        assert run.returncode != 0 and "truncated" in run.stderr, run.stderr
        run, _ = convert(converter, work, "de_DE-e-low", {},
                         onnx([tensor("onnx::Conv_1", [2])], []))
        assert run.returncode != 0 and "cannot name" in run.stderr, run.stderr


if __name__ == "__main__":
    main()
