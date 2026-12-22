#!/usr/bin/env python3
"""Silero TTS v5_6_ru (ONNX export of silero-tts-onnx) -> staging dir for audiocpp_gguf.

The model and its export are CC BY-NC-SA 4.0 (non-commercial use only); so is the GGUF.

Reads <onnx-dir>/{dur_predictor,pitch_predictor,acoustic,vocoder}_v5_6_ru.onnx and writes

  <staging>/model.safetensors   dur.* pitch.* ac.* voc.* tensors, F32, PyTorch layout
  <staging>/config.json
  <staging>/NOTICE

and the audiocpp_gguf command line (--command-out). Needs onnx, numpy, safetensors.
"""
import argparse, json, math, shutil
from pathlib import Path

PARTS = (("dur", "dur_predictor", "inner."), ("pitch", "pitch_predictor", "inner."),
         ("ac", "acoustic", "tacotron."), ("voc", "vocoder", ""))
SYMBOLS = ["_", "~", "|", "!", "+", ",", "-", ".", ":", ";", "?"] + [chr(c) for c in range(0x430, 0x450)] + \
          ["\u0451", "\u2013", "\u2026", " "]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--onnx-dir", required=True, type=Path)
    ap.add_argument("--staging-dir", required=True, type=Path)
    ap.add_argument("--command-out", required=True, type=Path)
    ap.add_argument("--output", type=Path, default=Path("silero-tts-v5_6-ru.gguf"))
    ap.add_argument("--converter", type=Path, default=Path("build/debug/bin/audiocpp_gguf"))
    ap.add_argument("--spec", type=Path, default=Path("model_specs/silero_tts.json"))
    ap.add_argument("--license", type=Path, help="licence text of the model, kept inside the GGUF")
    args = ap.parse_args()

    import numpy as np, onnx
    from onnx import numpy_helper
    from safetensors.numpy import save_file

    tensors = {}
    for prefix, stem, strip in PARTS:
        g = onnx.load(str(args.onnx_dir / f"{stem}_v5_6_ru.onnx")).graph
        init = {i.name: numpy_helper.to_array(i) for i in g.initializer}
        uses = {}
        for n in g.node:
            for i in n.input:
                uses.setdefault(i, []).append(n)

        def put(name, a):
            name = name[len(strip):] if strip and name.startswith(strip) else name
            key = f"{prefix}.{name}"
            assert key not in tensors, key
            tensors[key] = np.ascontiguousarray(a.astype(np.float32))

        # linear layers exported as MatMul(x, W^T) + bias: the name is the bias's
        matmul = set()
        for n in g.node:
            if n.op_type != "MatMul" or n.input[1] not in init or n.input[1].startswith("istft."):
                continue
            add = [u for u in uses[n.output[0]] if u.op_type == "Add"]
            assert len(add) == 1, n.name
            bias = [i for i in add[0].input if i != n.output[0]][0]
            assert bias.endswith("bias") and bias in init, bias
            put(bias[:-4] + "weight", init[n.input[1]].T)
            matmul.add(n.input[1])

        for name, a in init.items():
            if name in matmul or name.startswith(("val_", "clone", "scalar_tensor", "istft.")):
                continue
            if name.endswith("pos.pe"):
                # sinusoidal, computed by the engine
                length, _, dim = a.shape
                pos = np.arange(length, dtype=np.float32)[:, None]
                div = np.exp(np.arange(0, dim, 2, dtype=np.float32) * np.float32(-math.log(10000.0) / dim))
                pe = np.zeros((length, dim), dtype=np.float32)
                pe[:, 0::2], pe[:, 1::2] = np.sin(pos * div), np.cos(pos * div)
                assert np.abs(pe - a[:, 0]).max() < 1e-3, name
                continue
            if name == "unsqueeze_1":
                put("window", a.reshape(-1))
                continue
            if name == "pow_11":
                continue
            if a.dtype != np.float32:
                continue
            put(name, a)

    st = args.staging_dir
    if st.exists():
        shutil.rmtree(st)
    st.mkdir(parents=True)
    save_file(tensors, str(st / "model.safetensors"))
    cfg = {"format": "silero_tts_v1", "language": "ru", "sample_rate": 48000, "n_fft": 2400, "hop_length": 600,
           "symbols": SYMBOLS, "speakers": ["aidar", "baya", "kseniya", "eugene", "xenia"],
           "source": "snakers4/silero-models v5_6_ru.pt via silero-tts-onnx 0.5.0", "license": "CC-BY-NC-SA-4.0"}
    (st / "config.json").write_text(json.dumps(cfg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    (st / "NOTICE").write_text(
        "Silero TTS v5_6_ru (https://github.com/snakers4/silero-models), Copyright Silero Team.\n"
        "Licence: CC BY-NC-SA 4.0, non-commercial use only. Converted from the ONNX export of\n"
        "silero-tts-onnx (CC BY-NC-SA 4.0) without changes of the weight values.\n", encoding="utf-8")
    sidecars = ["config.json", "NOTICE"]
    if args.license:
        shutil.copyfile(args.license, st / "LICENSE-silero-models")
        sidecars.append("LICENSE-silero-models")
    cmd = [str(args.converter), "--input", str(st / "model.safetensors"), "--output", str(args.output),
           "--type", "orig", "--family", "silero_tts", "--model-spec", str(args.spec), "--root", str(st)]
    for name in sidecars:
        cmd += ["--sidecar", f"{st / name}={name}"]
    args.command_out.write_text("\n".join(cmd) + "\n")
    print(f"tensors {len(tensors)}, parameters {sum(v.size for v in tensors.values())}")


if __name__ == "__main__":
    main()
