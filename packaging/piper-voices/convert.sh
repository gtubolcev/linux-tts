#!/bin/sh
# Converts the voices of voices.list to GGUF for sd_audiocpp (family
# piper_tts). The result goes into the source package as is (make-source.sh
# checks it against SHA256SUMS).
#
#   convert.sh AUDIOCPP_SRC AUDIOCPP_BIN DL OUT
#
#   AUDIOCPP_SRC  audio.cpp tree with our patches (packaging/audiocpp-tts)
#   AUDIOCPP_BIN  directory with its audiocpp_gguf
#   DL            download.py's directory
#   OUT           <key>.gguf
#
# Needs python3 with onnx, numpy and safetensors (PYTHON, default python3).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$1 BIN=$2 DL=$3 OUT=$4
PYTHON=${PYTHON:-python3}
mkdir -p "$OUT"
"$PYTHON" -I "$HERE/download.py" "$DL" >"$OUT/downloaded.sha256"
grep -v '^#' "$HERE/voices.list" | while read -r KEY _; do
  [ -n "$KEY" ] || continue
  W=$OUT/work-$KEY
  rm -rf "$W"
  "$PYTHON" -I "$SRC/tools/gguf/piper_tts_onnx_weights_prepare.py" \
    --onnx "$DL/$KEY.onnx" --config "$DL/$KEY.onnx.json" --output-dir "$W"
  LD_LIBRARY_PATH=$BIN "$BIN/audiocpp_gguf" --input "weights=$W/model.safetensors" \
    --root "$W" --output "$OUT/$KEY.gguf" --type orig --family piper_tts \
    --model-spec "$SRC/model_specs/piper_tts.json" >/dev/null </dev/null
  rm -rf "$W"
  echo "$KEY" >&2
done
(cd "$OUT" && sha256sum ./*.gguf | sed 's| \./| |' >SHA256SUMS)
