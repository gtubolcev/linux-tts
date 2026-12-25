#!/bin/sh
# vulkan-conf.sh IN OUT: writes sherpa-onnx-vulkan-rs.conf from
# sherpa-onnx.conf: the provider "vulkan" and the families that run there
set -eu
{
  echo "# sd_sherpa-onnx-vulkan-rs: the synthesizer sherpa-onnx on the graphics card,"
  echo "# through the onnx-vulkan-rs plugin of onnxruntime (onnxruntime-ep-vulkan);"
  echo "# hidden without it. Only voices that run there are listed: Piper voices,"
  echo "# Supertonic (and, if the families name "vits", MMS). The settings are those of"
  echo "# sherpa-onnx.conf."
  echo
  sed -e '1,/^$/d' -e 's/^#\(SherpaProvider\) .*/\1 "vulkan"/' \
      -e 's/^\(SherpaFamilies\) .*/\1 "supertonic piper"/' "$1"
} > "$2.tmp"
grep -q '^SherpaProvider "vulkan"' "$2.tmp"
grep -q '^SherpaFamilies "supertonic piper"' "$2.tmp"
mv "$2.tmp" "$2"
