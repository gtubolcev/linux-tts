# sd_sherpa-onnx (retired)

Taken from `docs/ARCHITECTURE.md` when the module was retired (2026-12-26). The paths and
package names are those of that time; the last commit that built the module is 2df6ec7.

## One module, two synthesizers

speech-dispatcher starts a synthesizer `<name>` as the program
`sd_<name>` with the config `modules/<name>.conf`. `sd_sherpa-onnx` is
installed once; `sd_sherpa-onnx-vulkan-rs` is a link to it:

| Synthesizer | Config | Families | Provider |
|---|---|---|---|
| `sherpa-onnx` | `sherpa-onnx.conf` | supertonic piper pocket vits | cpu |
| `sherpa-onnx-vulkan-rs` | generated from it (`sherpa/vulkan-conf.sh`) | supertonic piper vits | vulkan |

The first is in speech-dispatcher-sherpa-onnx, the second (link and config,
meson option `sherpa_vulkan`) in speech-dispatcher-sherpa-onnx-vulkan-rs,
which depends on onnxruntime-ep-vulkan. The packaged Piper voices
(piper-voice-*) are GGUF models of `sd_audiocpp`. Until 2026-11-16 Piper was a
synthesizer of its own, `piper-sherpa-onnx` (a further link with
`PiperFamilies "piper"`); the module still reads options with the prefix
`Piper` (`PiperVoice`), so such a config keeps working. A `-vulkan-rs`
synthesizer fails to start without the plugin, and speech-dispatcher then
does not list it. The names say what runs under them (sherpa on ONNX
Runtime on onnx-vulkan-rs), leaving room for `sherpa-ncnn` or others later.

Up to `SherpaMaxModels` (2) models stay loaded, the one used longest ago
goes first: a text in two languages spoken by voices of two models does not
load a model at every change of language.

## The layer

**sherpa-onnx** is not an engine. It sits between the text and ONNX Runtime:

- it knows the model families: which `.onnx` files a family has, what goes in
  and out of each, and in which order to call them (one call for VITS/Piper;
  acoustic model plus vocoder for Matcha; the denoising loop for Supertonic;
  the language model loop for Pocket TTS);
- the text front end: number and date reading rules (FST), lexicons,
  characters for MMS. Since 2.0 it no longer runs espeak-ng for Piper, Kokoro
  and Kitten: the caller passes the phonemes (`phoneme_codepoints`);
  `sd_sherpa.c` does it for Piper the way piper-phonemize does;
- sentence splitting, speed, speaker id, a callback per finished chunk;
- a C API (and bindings for many languages) and a collection of models
  converted to its layout;
- the choice of the execution provider ("cpu", "cuda", ...; our patch adds
  "vulkan").

The arithmetic itself is done by ONNX Runtime.

## The Vulkan path

```
sd_sherpa-onnx as sherpa-onnx-vulkan-rs
  -> sherpa-onnx, provider "vulkan"             (packaging/sherpa-onnx-tts/debian/patches)
                                                libsherpa-onnx-tts, same directory
  -> ONNX Runtime 1.32, private copy            libonnxruntime-tts:
                                                  /usr/lib/x86_64-linux-gnu/linux-tts/
  -> libonnxruntime_ep_vulkan.so (onnx-vulkan-rs) onnxruntime-ep-vulkan, same directory
  -> the Vulkan driver (Mesa radv/anv, NVIDIA)
```

- Ubuntu's ONNX Runtime 1.23 cannot load the plugin (it needs the kernel API
  of 1.24), and its symbols are versioned `VERS_1.23`, so a newer library
  cannot be dropped in under programs built against it. The PPA has its own
  ONNX Runtime 1.32 (packaging/onnxruntime-tts) in a private directory, and
  sherpa-onnx, `sd_vosk`, `sd_kokoro` and `sd_teratts` are built against it
  (RUNPATH); Ubuntu's libonnxruntime stays untouched for other programs.
  sherpa-onnx itself is private the same way (libsherpa-onnx-tts, headers
  in /usr/include/linux-tts): its C API passes config structs that grow
  with each release, so the modules depend on the exact version they were
  built against, and a distribution sherpa-onnx can be installed beside it.
  `silero-server` uses the Python module of the same release
  (python3-onnxruntime-tts, in /usr/lib/python3/linux-tts, off Python's
  search path; noble has no python3-onnxruntime at all).
- github.com/microsoft/onnxruntime is gone since 2026-11-17; the source is
  the commit of the v1.32.0 tag as archived by Software Heritage on
  2026-11-14, fetched by its hash from a fork.
- The plugin compiles the graph for the device on the first run
  (`VULKAN_EP_COMPILE=1`, set by the patch); without it the card is slower
  than the CPU.
- Inputs of any length run in one session; no padding to fixed lengths is
  needed (checked with a Piper voice).
- The first run on a machine takes about 8 s more: the shaders are compiled
  and kept in Mesa's cache (`~/.cache/mesa_shader_cache`); later starts are
  as fast as on the CPU.
- The VITS graphs (Piper, MMS) and Supertonic run. Supertonic uses Pad mode
  "edge", which the upstream plugin accepts but cannot run (the error ends
  the process: sherpa-onnx throws through its C API); onnxruntime-ep-vulkan
  carries a patch with the Pad modes edge, reflect and wrap. Pocket TTS is
  not tried yet.
- Measured with a Piper voice (one phrase, ms; CPU time while on the card):

  | Card | CPU | Vulkan |
  |---|---|---|
  | AMD Vega 8 (integrated) | 245-440 | 240-370, CPU load /40 |
  | NVIDIA GTX 1060 | 138 | 124 |
  | Intel HD 620 (integrated) | ~190, 0.36 s CPU | 450-545, 0.1 s CPU |

  On integrated graphics the card shares the system memory, so it saves no
  RAM; it only takes the load off the CPU.
- Risk: onnx-vulkan-rs has one author, started in October 2026, and is not
  packaged anywhere.
