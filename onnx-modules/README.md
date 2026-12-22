# Retired ONNX Runtime modules

`sd_vosk`, `sd_kokoro` (with `kokoro-vulkan-rs`) and `sd_teratts`, kept for reference
(2026-12-22). They are not built, packaged or shown by the settings app; the paths
in their build scripts are those of the old layout. The last version that built them
is the tag `v0.1.2`.

Kokoro and TeraTTS voices are served by `sd_audiocpp`, which uses the text front ends
still in `kokoro/` and `teratts/`. Vosk TTS has no replacement yet. ONNX Runtime itself
stays: the homograph models of the stress stage run on it.
