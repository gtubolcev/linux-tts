# linux-tts

**English** | [Русский](README.ru.md)

**General-purpose speech synthesis for Linux, with an emphasis on low resource use.** Voices
run locally, on the CPU or the graphics card; your text is never sent anywhere.

The project plugs into [speech-dispatcher](https://github.com/brailcom/speechd), so it works
with Orca, Firefox, `spd-say` and other programs that speak through speech-dispatcher.

At present the project is tested with Russian, and partly with English. Adding and testing
English, German and other languages will follow soon.

The modules are built on a common frame. Each voice has a profile: which text stages it
needs and in what form it takes stress marks. The stages are shared by all of them:

- **Normalization** (numbers, dates, abbreviations). For Russian the default is our own C
  port of [ru-normalizr](https://github.com/NickZaitsev/ru-normalizr) with improvements; the
  original ru-normalizr, ru-tn-prolog, normnorm or a command of your own can be chosen
  instead. Other languages go to [zyphra-textnorm](https://github.com/Zyphra/zyphra-textnorm).
- **Stress and ё** from dictionaries.
- **Homographs** are resolved by Silero Stress, with RUAccent and rules as fallbacks.
- **Latin words** in Russian text are written in Russian letters (planned).

The main voices run on [audio.cpp](https://github.com/0xShug0/audio.cpp) (GGML; CPU or
Vulkan).

Some engines and voices come as packages; others are fetched by the downloader in the
settings app. Engines and voices under non-free licences are not part of the packages: you
install them yourself.

Alongside this:

- [xfce4-speech-settings](https://github.com/gtubolcev/xfce4-speech-settings), a graphical
  app (GTK3, also outside Xfce) to choose a voice, set up text processing and download
  voices;
- a browser extension that reads web pages aloud, in the spirit of Read Aloud (in
  development);
- a command-line interface and a text-terminal interface (planned).

## Modules

The main module is `sd_audiocpp` (`audiocpp/`), on
[audio.cpp](https://github.com/0xShug0/audio.cpp) (ggml; CPU or Vulkan). Its voices:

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
| [Silero TTS v5_6](https://github.com/snakers4/silero-models) | ru | CC BY-NC-SA 4.0 (non-commercial; downloaded by the user) |

The former modules on ONNX Runtime (`sd_sherpa-onnx` and others) are retired: their voices
run on audio.cpp, and the sources are kept in `onnx-modules/`.

The PPA also carries RHVoice and espeak-ng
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
   A DOI is announced as «ди о ай» without its long number; `TextNormalizationReadDOI yes`
   has the number read as well.

   Not handled yet: English homographs ("read", "wind") get one reading, and CamelCase
   names are read badly.
2. **Stress and ё** (`TextStress`, on by default). Russian stress dictionaries, homographs
   resolved by Silero Stress with RUAccent and rules as fallback. The mark depends on the
   voice (U+0301, "+", or only ё); Kokoro and TeraTTS find the stress themselves.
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
`onnx-modules/vosk/vosk.c` ports the Python `vosk_tts` package and `kokoro/ru-g2p.c` ports `ru_g2p.py`
of kokoro-ru, both Apache-2.0. The models have licenses of their own (OpenRAIL-M,
Apache-2.0, CC-BY-4.0, CC-BY-NC-4.0 …), see the model packages. The Silero models and
silero-tts-onnx are CC BY-NC-SA 4.0 and are not packaged here.
