# How the pieces fit together

From the application down to the hardware. There are three kinds of layer:
the speech-dispatcher modules, the libraries that turn text into model
inputs (the front end), and the runtimes that run the neural network.

```
            application (Orca, Firefox, spd-say, ...)
                           |
                    speech-dispatcher
                           |
  +---------------+---------+-------------+------------+-----------+
  |               |         |             |            |           |
sd_sherpa-onnx  sd_kokoro  sd_teratts   sd_vosk     sd_silero   sd_rhvoice,
(+ -vulkan-rs:    |         |             |            |         espeak-ng
 one binary,      |         |             |            |           |
 2 names)         |         |             |            |           |
  |               v         v             v            v           v
  |   phonemizer: our C code: text -> phonemes      silero-     no neural
  |   espeak-ng   (espeak-ng, dictionaries)          server     network:
  |   (Piper),        |         |             |     (Python)    rule-based
  |   sherpa front    |         |             |        |        synthesis,
  |   end (others)    |         |             |        |        nothing to
  v                   |         |             |        |        accelerate
sherpa-onnx           |         |             |        |
(model families)      |         |             |        |
  |                   |         |             |        |
  +---------+---------+---------+-------------+        |
            |                                          |
            v                                          v
   +-------- ONNX Runtime (C) ----------+         ONNX Runtime 1.32
   | CPU execution provider             |        (Python, CPU,
   |                                    |    python3-onnxruntime-tts)
   | 1.32, private: libonnxruntime-tts  |
   | + Vulkan plugin EP (onnx-vulkan-rs,|
   |   needs ONNX Runtime >= 1.24):     |
   |   the *-vulkan-rs synthesizers     |
   +------------------------------------+
```

Not packaged: `extra/zonos3` (ZONOS3-Mini on ggml/Vulkan, until its model
stops inventing words). Pied's `piper-generic` (the `piper` command) is
replaced by the Piper voices of `sherpa-onnx`.

| Module | Models | Front end | Runtime | Graphics card |
|---|---|---|---|---|
| `sd_sherpa-onnx` (synthesizers `sherpa-onnx`, `sherpa-onnx-vulkan-rs`) | Supertonic 3, Piper voices (`vits-piper-*`: piper-voice-* packages, the downloader), MMS, Pocket TTS | sherpa-onnx; for Piper espeak-ng in `sd_sherpa.c`, as piper-phonemize | ONNX Runtime | Piper, MMS, Supertonic: `-vulkan-rs`; Pocket: no |
| `sd_kokoro` (ONNX, kept as a fallback; Kokoro-ru runs on `sd_audiocpp`) | Kokoro (Russian) | `kokoro/ru-g2p.c`, espeak-ng | ONNX Runtime | `kokoro-vulkan-rs` (ONNX Runtime Vulkan EP) |
| `sd_audiocpp` (synthesizers `audiocpp`, `audiocpp-vulkan-rs`) | GGUF models of audio.cpp (`libaudiocpp-tts`): Piper (the Russian voices Irina, Denis, Ruslan), Supertonic, Pocket TTS, Kitten TTS, TeraTTS; Kokoro-ru; Silero Stress (stress, not a voice) | inside the library: espeak-ng (the private `linux-tts-espeak`) for Piper, the Kokoro-ru mapping (patch `kokoro-ru`) for Kokoro-ru; the module only prepares the text (stress, respell, lower case) | audio.cpp (ggml) | Vulkan: `-vulkan-rs` |
| `sd_teratts` | TeraTTS | `teratts/`, stress dictionary | ONNX Runtime | not yet, as above |
| `sd_vosk` | Vosk TTS | `vosk/vosk.c` | ONNX Runtime | not yet, as above |
| `sd_zonos3` (`extra/`, not packaged) | ZONOS3-Mini | zonos3.cpp | ggml | Vulkan (`Zonos3Gpu`) |
| (none yet) | kokoro.cpp | kokoro.cpp | ggml | Vulkan; a candidate, not tested |
| `sd_silero` | Silero v5 (user-installed, non-commercial) | silero-tts-onnx | ONNX Runtime (Python) | no |
| `sd_rhvoice`, espeak-ng | RHVoice voices, espeak-ng | built in | no neural network | not needed |

## The module frame

All modules are built on `common/tts-module.c`; an engine file
(`sherpa/sd_sherpa.c`, `audiocpp/sd_audiocpp.c`, `vosk/sd_vosk.c`, ...) only
fills a `TtsEngine`: its configuration keys, its voices, how to load a model,
how to speak one piece of text, and (`text_profile`) which text stages its
voice wants (`TtsTextProfile`: `stress`, the stress `mark`, `lowercase`,
`respell`). The frame does the rest the same way for everyone:

- three threads. The main thread only reads speech-dispatcher's commands:
  SPEAK queues the message, STOP and PAUSE answer at once. A worker speaks the
  queue; a loader loads the models (`<Prefix>MaxModels`, the one used longest
  ago goes; all of them after `<Prefix>IdleTimeout` s without speech);
- the events: every message gets one `701 BEGIN` and one of `702`/`703`/`704`,
  index marks (`700`) in order, nothing of a message after its final event;
- the text: SSML with its marks, CHAR/KEY, the normalizer, the stress stage
  (`common/tts-stress.c`), respelling (`common/ru-respell.c`), the sentence
  splitter with `<Prefix>FirstChunk`, the audio copy; which stages run is the
  voice's `TtsTextProfile` (see "The Russian text path" below);
- the normalizer (`common/tts-norm.c`): one `tts-normalize` per user and
  helper path, `$XDG_RUNTIME_DIR/tts-normalize-<hash>.sock`; the first module
  that finds nobody there starts it detached, a lock file keeps a second one
  from staying, it exits `TextNormalizationIdleTimeout` s (60) after the last
  connection; every failure reads the text as it is, counted in the log;
- CHAR and KEY (`common/tts-keys.c`): the letter, punctuation or key name as
  words of the voice's language (ru, de, en; "control_alt_delete" ->
  "контрол альт делит"), past the normalizer;
- rate and volume: rate 0..100 is speed 1..`<Prefix>MaxRate` (default 4,
  -100 is 0.5). An engine asks `tts_model_speed()` for its speed parameter,
  which goes up to `<Prefix>ModelMaxSpeed` (default 1.3; Supertonic
  at 1.7 speaks garbage, Kokoro slurs); the frame speeds the audio up by the rest with libsonic, at the
  same pitch. Volume above 0 makes it up to 2 times louder with soft peaks;
- the common keys: `<Prefix>Voice`, `<Prefix>Preload` (1 or a voice),
  `<Prefix>IdleTimeout`, `<Prefix>FirstChunk`, `<Prefix>MaxModels`,
  `<Prefix>MaxRate`, `<Prefix>ModelMaxSpeed`, `Debug`.
- the configuration: the system file, then the user's file on top
  (`common/tts-config.c`); the user's one holds only what differs. The main
  thread looks every 2 s and on each message whether either file changed and
  then reads the frame's keys again (voices, Preload, IdleTimeout, rate scale,
  normalizer, AudioCopyDir); the worker takes the new normalizer and copy
  settings before its next message. So the settings dialog needs no server
  restart for them; the engine's own keys still do.

`tests/sd_dummy.c` is a fake engine; `tests/module-protocol.py` checks the
protocol against it in `meson test` (also under ASan), and with
`--real MODULE "CONF"` against a real module and model.

silero's model is its server: loading starts or adopts silero-server, the idle
unload stops it, QUIT leaves it running for the next module. It listens on
`$XDG_RUNTIME_DIR/sd_silero-<serial>.sock` (HTTP, user only; no TCP port that
web pages or other users could reach) and imports the downloaded runtime
`silero_onnx` only if its files match the sha256 list of the known release.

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
which depends on onnxruntime-ep-vulkan; speech-dispatcher-piper-sherpa-onnx
only brings the packaged Piper voices. Until 2026-11-16 Piper was a
synthesizer of its own, `piper-sherpa-onnx` (a further link with
`PiperFamilies "piper"`); the module still reads options with the prefix
`Piper` (`PiperVoice`), so such a config keeps working. A `-vulkan-rs`
synthesizer fails to start without the plugin, and speech-dispatcher then
does not list it. The names say what runs under them (sherpa on ONNX
Runtime on onnx-vulkan-rs), leaving room for `sherpa-ncnn` or others later.

Up to `SherpaMaxModels` (2) models stay loaded, the one used longest ago
goes first: a text in two languages spoken by voices of two models does not
load a model at every change of language.

## Phonemizers

What turns the text into the model's input, per voice family:

| Voices | Text normalization (numbers, abbreviations) | Stress | Phonemes |
|---|---|---|---|
| Piper on audio.cpp (`sd_audiocpp`, the default for Russian) | the normalizer (`TextNormalizationEngine`) | `tts-stress` (U+0301 after the vowel) | espeak-ng master from `linux-tts-espeak` inside libaudiocpp, after respelling; a phoneme missing from the model's vocabulary is a model problem (Dmitri is off for that) |
| Piper on sherpa-onnx (fallback) | espeak-ng (its own number rules) | espeak-ng | espeak-ng, Piper's data (`piper-espeak-ng-data`), clause by clause as piper-phonemize; called from `sd_sherpa.c`. Voices with `phoneme_type "text"` (letters) are not supported yet |
| Kokoro-ru on audio.cpp | the normalizer | `tts-stress`, lower case | inside libaudiocpp: espeak-ng master, then the `russian_kokoro_mapping` of patch `kokoro-ru` (`ɭʲ` -> `lʲ`, vowel reduction) |
| Supertonic 3 | none: digits and Latin letters go to the model as they are, so "2026 году" is read wrongly | none (the model) | none: characters |
| MMS | none | none | characters (`tokens.txt`) |
| Pocket TTS | the model | the model | the model's tokenizer |
| Kokoro | espeak-ng | stress dictionaries (`common/ru-stress.c`, below) | IPA from espeak-ng, as kokoro-ru's `ru_g2p.py` (`kokoro/ru-g2p.c`) |
| TeraTTS | numbers spelt out in `teratts/teratts.c` | stress dictionaries (`common/ru-stress.c`, below); "+" before a vowel wins | characters with stress marks |
| Vosk | `vosk/vosk.c` (as vosk_tts) | the model's dictionary, g2p for missing words | the model's phonemes, plus BERT tokens |
| RHVoice, espeak-ng | built in | built in | built in |

### The Russian text path (audio.cpp voices)

```
text -> normalizer (tts-normalize: rn | ru_normalizr | ru_tn_prolog | normnorm | command)
     -> stress stage (common/tts-stress.c): dictionary, rules, Silero Stress
        for homographs and unknown words; writes U+0301 and ё
     -> respell (common/ru-respell.c, only Piper/Kokoro with the acute):
        ого -> ово, hard-е loanwords (модэ́ль), per-voice weak spots
     -> lower case (Kokoro-ru only)
     -> libaudiocpp: espeak-ng phonemes (linux-tts-espeak) -> model -> audio
```

Each stage runs once; the engine never repeats one. The profile of a voice
(`audiocpp_text_profile` in `sd_audiocpp.c`) decides which run.

**linux-tts-espeak** is espeak-ng master (1.53.0-dev, commit fe4ad0a) in
`/usr/lib/linux-tts/espeak-ng` with its own data, used by all modules and
libaudiocpp through RUNPATH and environment. The distribution's espeak-ng
1.52 ignores U+0301 and writes ль as hard `ɭ`; the master reads the mark and
writes soft `ɭʲ`. Nothing is replaced in the distribution (no
Provides/Replaces/Conflicts). `libespeak-guard` makes espeak start once per
process.

**Respell** exists because espeak's word exceptions do not see through a
stress mark. `ru_respell_voice` also writes a spelling the voice reads badly
(a weak spot found by listening) the safe way, per voice (for example
`эль` -> `ель`, kept for Ruslan, Irina, Denis, Dmitri and Kokoro-ru).

Stress dictionaries (`common/ru-stress.c`), tried in this order, the first
that knows a word decides:

1. `/usr/share/linux-tts/ru-stress/ru-stress.tsv`: built from Wiktionary
   (English and Russian, CC BY-SA 4.0) and our own checked words. Each word
   lists its readings with flags: proper name, rare reading, default
   reading. A capital letter inside a sentence takes the reading of a name
   (Ангары́), a small letter the common word (анга́ры); rare readings
   (Baikal wind ангары́) only when nothing else is left; the rest are
   ordered by the lemma frequency of the Russian National Corpus
   (уже́ before у́же).
2. the user's own dictionary (`common/user-stress.c`).
3. the Vosk TTS dictionary is no longer a default; it is not trusted for stress.

Homographs (за́мок/замо́к) and unknown words: `TextStressHomographs`
`silero` (the Silero Stress model, GGUF, MIT, run in libaudiocpp-tts through
dlopen; installed by `linux-tts-ruaccent-installer`/`silero-stress-model`),
first by context rules (`common/ru-homograph-rules.c`); the RUAccent models
(`tiny|turbo`) are a temporary alternative.

The text normalizer is one process per user (`tts-normalize`); its engine
is chosen by `TextNormalizationEngine` and names the normalizer, not the
language.

## The layers

**ONNX Runtime and ggml** do the same job: they compute a neural network on a
device (CPU, graphics card). They are used differently:

- ONNX Runtime is a general player. A model comes as a `.onnx` file that holds
  the whole computation graph, and one library runs any such model. Devices
  are *execution providers*; since 1.23 they can be plugins loaded at run time,
  which is how the Vulkan provider (onnx-vulkan-rs) comes in without
  rebuilding ONNX Runtime.
- ggml is a tensor library: the graph of each model is written again in C/C++
  by hand (llama.cpp, whisper.cpp, zonos3.cpp, kokoro.cpp). Every model is a
  port of its own, but the result is usually lighter and faster on Vulkan than
  the general ONNX Runtime.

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

The arithmetic itself is done by ONNX Runtime. Our own modules (`sd_kokoro`,
`sd_teratts`, `sd_vosk`) do sherpa's part themselves, in C, for models sherpa
does not know or does worse (the Russian stress dictionaries).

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
