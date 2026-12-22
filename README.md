# linux-tts

Local neural text-to-speech for Linux desktops, through
[speech-dispatcher](https://github.com/brailcom/speechd): Orca, Firefox, `spd-say` and
everything else that speaks through it. The voices run on your computer, on the CPU or on
the graphics card.

Settings: [xfce4-speech-settings](https://github.com/gtubolcev/xfce4-speech-settings)
(GTK3, also outside Xfce): synthesizer, voice, speed, pitch, voice downloads.

## Modules

| Module | Engine | Languages |
|---|---|---|
| `audiocpp/` — `sd_audiocpp` | [audio.cpp](https://github.com/0xShug0/audio.cpp) (ggml; CPU or Vulkan); voices below | many |
| `sherpa/` — `sd_sherpa-onnx` (legacy, ONNX) | [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) (ONNX Runtime): Piper, Supertonic 3, Pocket TTS, MMS | 40+ |
| `kokoro/` — `sd_kokoro` (legacy, ONNX) | Russian [Kokoro](https://huggingface.co/zaakirio/kokoro-ru), ONNX, with a C port of its G2P | ru |
| `teratts/` — `sd_teratts` (legacy, ONNX) | [TeraTTS](https://huggingface.co/TeraTTS) (OpenRAIL-M), ONNX | ru, en |
| `silero/` — `sd_silero` (legacy, ONNX) | [Silero](https://github.com/snakers4/silero-models) v5_6_ru; the model is CC BY-NC-SA and is installed by the user, not packaged | ru |

Voices of `sd_audiocpp`:

| Voices | Languages | Licence of the model |
|---|---|---|
| [Supertonic 3](https://huggingface.co/Supertone/supertonic-3) | ru in our catalogue | OpenRAIL-M |
| [Piper](https://github.com/OHF-Voice/piper1-gpl) | ru, en, de, fr, es, it, pl, kk packaged; more in the settings app | per voice |
| [Pocket TTS](https://huggingface.co/kyutai/pocket-tts) | en, fr, de, it, es, pt | CC BY 4.0 |
| [Shtorm](https://huggingface.co/ArtShtorm/Shtorm-PocketTTS-RU) (Pocket TTS), 206 voices | ru | CC BY 4.0 |
| [tiny-voca-ru](https://huggingface.co/egnch/tiny-voca-ru) | ru | Apache-2.0 |
| [Kokoro-82M](https://huggingface.co/hexgrad/Kokoro-82M) | en, es, fr, hi, it, pt | Apache-2.0 |
| [Kokoro-ru](https://huggingface.co/zaakirio/kokoro-ru) | ru | OpenRAIL |
| [TeraTTS v2](https://huggingface.co/TeraSpace/TeraTTSv2) | ru, en | OpenRAIL-M |

`sd_audiocpp` is the main module. The ONNX modules are legacy: they stay as a fallback for
machines without a usable ggml back end and get no new engines. The PPA also carries RHVoice and espeak-ng
(`linux-tts-espeak`) with our fixes, and a speech-dispatcher with the reload fixes
(they are merged upstream, in no release yet). `extra/` holds modules that are not
packaged (`zonos3`).

How modules, runtimes and hardware fit together: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).
Recipes of the packages around them: [packaging/README.md](packaging/README.md).

## Text stages

Before a voice reads the text, the modules run the same stages:

1. **Normalization.** Numbers, dates, units and abbreviations become words. Russian goes
   through `textnorm/rn`, a C port of [ru-normalizr](https://github.com/NickZaitsev/ru-normalizr)
   with its quirks fixed (`textnorm/QUIRKS.md`); `TextNormalizationEngine` chooses
   another one: `ru_normalizr`, `ru_tn_prolog`, `normnorm`, `command`. Other languages go
   to [zyphra-textnorm](https://github.com/Zyphra/zyphra-textnorm). `TextNormalization no`
   in a module's `.conf` turns it off.
   **Latin words in Russian text** (`TextNormalizationLatin`, on by default; also after
   the other Russian normalizers) are written in Russian letters:
   - names and terms from a small table of our own ("Linux" → «линукс», "Xiaomi" → «сяоми»);
   - English words from the CMUdict pronunciations; words it lacks as `espeak-ng` says
     them, or by spelling rules without it;
   - Russian surnames letter for letter ("Ivanov" → «иванов»);
   - in web and mail addresses a known word is read, anything else is spelled letter by
     letter, and a dot is «точка».

   Not handled yet: English homographs ("read", "wind") get one reading, and CamelCase
   names are read badly.
2. **Stress and ё** (`TextStress`, on by default). Russian stress dictionaries, homographs
   resolved by Silero Stress with RUAccent and rules as fallback. The mark depends on the
   voice (U+0301, "+", or only ё); Vosk, Kokoro and TeraTTS find the stress themselves.
3. **Respelling and phonemes** for engines that need them.

The stages are also a private library, `liblinux-tts-text.so.0` (package
`linux-tts-text`), which the PPA's `sd_rhvoice` loads.

## Install

Ubuntu 24.04 and 26.04:

    sudo add-apt-repository ppa:gtubolcev/linux-tts
    sudo apt install xfce4-speech-settings linux-tts-ru     # or linux-tts-en

Debian 13 (`.deb` files) and Arch Linux (packages) are attached to each
[GitHub release](https://github.com/gtubolcev/linux-tts/releases). Then choose the
synthesizer and download voices in the settings app. Status: early; see
[packaging/README.md](packaging/README.md) for what the PPA contains.

## Building

Every directory has `build.sh` (in docker) and `build-deb.sh`; the models are packaged
separately.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE) (until 2026-11-20 the code was MIT).
`vosk/vosk.c` ports the Python `vosk_tts` package and `kokoro/ru-g2p.c` ports `ru_g2p.py`
of kokoro-ru, both Apache-2.0. The models have licenses of their own (OpenRAIL-M,
Apache-2.0, CC-BY-4.0, CC-BY-NC-4.0 …), see the model packages. The Silero models and
silero-tts-onnx are CC BY-NC-SA 4.0 and are not packaged here.
