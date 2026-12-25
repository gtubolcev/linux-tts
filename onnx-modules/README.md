# Retired ONNX Runtime modules

`sd_vosk`, `sd_kokoro` (with `kokoro-vulkan-rs`), `sd_teratts` and `sd_silero`, kept for reference
(2026-12-22, `sd_silero` 2026-12-23). They are not built, packaged or shown by the settings app; the paths
in their build scripts are those of the old layout. The last version that built them
is the tag `v0.1.2`.

`sd_sherpa-onnx` (with `sherpa-onnx-vulkan-rs`) followed on 2026-12-26; it was built until
commit 2df6ec7. How it worked: `sherpa/ARCHITECTURE.md`. Its Piper and Pocket voices are
audio.cpp models now.

Kokoro and TeraTTS voices are served by `sd_audiocpp`, which uses the text front ends
still in `kokoro/` and `teratts/`. Silero is an audio.cpp model (from the model downloader). Vosk TTS has no replacement yet. ONNX Runtime itself
stays: the homograph models of the stress stage run on it.
