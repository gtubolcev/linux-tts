# How the pieces fit together

From the application down to the hardware. There are three kinds of layer:
the speech-dispatcher modules, the libraries that turn text into model
inputs (the front end), and the runtimes that run the neural network.

```
            application (Orca, Firefox, spd-say, ...)
                           |
                    speech-dispatcher
                           |
          +----------------+----------------+
          |                                 |
     sd_audiocpp                       sd_rhvoice,
     (+ -vulkan-rs)                     espeak-ng
          |                                 |
          v                                 v
      audio.cpp                     no neural network:
  (ggml: CPU, Vulkan)               rule-based synthesis,
                                    nothing to accelerate
```

The ONNX Runtime modules (`sd_sherpa-onnx`, `sd_vosk`, `sd_kokoro`, `sd_teratts`,
`sd_silero`) are retired (`onnx-modules/`). ONNX Runtime still runs the RUAccent
homograph models of the stress stage: the distribution's library, loaded with
dlopen (Ubuntu 24.04 has none, so no RUAccent there).

Not packaged: `extra/zonos3` (ZONOS3-Mini on ggml/Vulkan, until its model
stops inventing words). Pied's `piper-generic` (the `piper` command) is
replaced by the Piper voices of `audiocpp`.

| Module | Models | Front end | Runtime | Graphics card |
|---|---|---|---|---|
| `sd_audiocpp` (synthesizers `audiocpp`, `audiocpp-vulkan-rs`) | GGUF models of audio.cpp (`libaudiocpp-tts`): Piper (the piper-voice-* packages), Supertonic, Pocket TTS, Kitten TTS, TeraTTS; Kokoro-ru; Silero TTS (Russian, non-commercial, downloaded by the user); Silero Stress (stress, not a voice) | inside the library: espeak-ng (the private `linux-tts-espeak`) for Piper, the Kokoro-ru mapping (patch `kokoro-ru`) for Kokoro-ru; the module only prepares the text (stress, respell, lower case) | audio.cpp (ggml) | Vulkan: `-vulkan-rs` |
| `sd_zonos3` (`extra/`, not packaged) | ZONOS3-Mini | zonos3.cpp | ggml | Vulkan (`Zonos3Gpu`) |
| (none yet) | kokoro.cpp | kokoro.cpp | ggml | Vulkan; a candidate, not tested |
| `sd_rhvoice`, espeak-ng | RHVoice voices, espeak-ng | built in | no neural network | not needed |

## The module frame

All modules are built on `common/tts-module.c`; an engine file
(`audiocpp/sd_audiocpp.c`; `tests/sd_dummy.c` in the tests) only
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

## Phonemizers

What turns the text into the model's input, per voice family:

| Voices | Text normalization (numbers, abbreviations) | Stress | Phonemes |
|---|---|---|---|
| Piper on audio.cpp (`sd_audiocpp`, the default for Russian) | the normalizer (`TextNormalizationEngine`) | `tts-stress` (U+0301 after the vowel) | espeak-ng master from `linux-tts-espeak` inside libaudiocpp, after respelling; a phoneme missing from the model's vocabulary is a model problem (Dmitri is off for that) |
| Kokoro-ru on audio.cpp | the normalizer | `tts-stress`, lower case | inside libaudiocpp: espeak-ng master, then the `russian_kokoro_mapping` of patch `kokoro-ru` (`ɭʲ` -> `lʲ`, vowel reduction) |
| Supertonic 3 | none: digits and Latin letters go to the model as they are, so "2026 году" is read wrongly | none (the model) | none: characters |
| MMS | none | none | characters (`tokens.txt`) |
| Pocket TTS | the model | the model | the model's tokenizer |
| Kokoro | espeak-ng | stress dictionaries (`common/ru-stress.c`, below) | IPA from espeak-ng, as kokoro-ru's `ru_g2p.py` (`kokoro/ru-g2p.c`) |
| TeraTTS | numbers spelt out in `teratts/tera-text.c` | stress dictionaries (`common/ru-stress.c`, below); "+" before a vowel wins | characters with stress marks |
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
