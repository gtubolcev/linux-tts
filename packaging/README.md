# Packaging recipes

How the packages around the modules were built. These are the scripts that made the
local `~local` packages; they still use fixed paths on the build machine and will be
replaced by `debian/` directories for a PPA.

| Directory | Package | Upstream | What we change |
|---|---|---|---|
| `speech-dispatcher/` | speech-dispatcher 0.12.1-2ubuntu1+fix7 | Ubuntu source package | `reload-leaks.patch`: on a configuration reload (SIGHUP) the punctuation was spoken once per reload, audio connections leaked, PulseAudio did not reconnect. `reload-race.patch` (resolute only for now): the speak thread crashed (SIGSEGV) when a reload freed the module list or the speaking module under it; found with an ASan SIGHUP stress test. Added to `debian/patches/series`. Also in upstream master, not sent yet. `pulse-race.patch` (resolute only; noble has no such race): the server aborted when speech was stopped while the PulseAudio output reopened its connection for another sample rate; found in a coredump, reproduced with concurrent stop and rate changes against a null sink. Sent upstream: brailcom/speechd#1191 (2026-12-25). `symbols-norep.patch` (from `gen-symbols-patch.py`, own versions for resolute and noble): with punctuation "none" speechd deleted `% + = / * ° № . @` before the module ("3,5%" → "3,5", "км/ч" → "км ч", "opennet.ru" → "opennet ru", "3.5%" → "three point five") and turned "€20" into "евро 20"; +fix7 keeps "[" "]" the same way, so the normalizer sees a footnote mark "[5]" and drops it instead of reading "пять"; preserve norep in the base table (the other languages inherit it) and in the lines that do not inherit keeps them for the module's normalizer (+fix4 had it for ru only); levels stay as they were. Until 2026-12-25 it wrote `some` into lines that inherit their level (French `$`, `_`) and missed the languages with an emojis.dic only (en_GB, kk …). Sent upstream as brailcom/speechd#1155; declined there: symbols.dic is imported from NVDA, emojis.dic generated from CLDR by the import script. |
| `rhvoice/` | rhvoice 1.14.0+ds-3+voice4 (noble 1.8.0+dfsg2-3build3+voice4) | Ubuntu multiverse source package, repacked without `data/voices` (`repack`: several voices are CC-BY-NC-ND or non-free); the language data (GPL/LGPL/AGPL) stays | `apply-voice-patch.py <src/sd_module>`: adds `RHVoiceVoice "<language>" "<voice>"` to the speech-dispatcher module, the voice used for a language when the client does not name one. `patches/sd-module-user-voices`: the module also loads languages and voices from `$XDG_DATA_HOME/RHVoice/{languages,voices}`, where xfce4-speech-settings installs them without root. `patches/sd-module-text-stages`: the module passes the text through `liblinux-tts-text` (package `linux-tts-text`) when it is installed: normalization, ё, "+" stress marks. `patches/config-stress-marker`: RHVoice.conf sets `stress_marker=+`, so RHVoice reads those marks. |
| `sherpa-onnx-tts/` | sherpa-onnx 2.0.1 | github.com/k2-fsa/sherpa-onnx tag v2.0.1 (af2d8d8) | `debian/patches/vulkan-provider.patch`: the provider "vulkan", which registers the onnx-vulkan-rs plugin (`libonnxruntime_ep_vulkan.so` next to libonnxruntime, or `SHERPA_ONNX_VULKAN_EP`). Private paths like onnxruntime-tts, so a distribution sherpa-onnx can sit beside it: `libsherpa-onnx-tts` in `/usr/lib/<triplet>/linux-tts`, headers and `sherpa-onnx.pc` in `-dev` (`/usr/include/linux-tts`, `linux-tts/pkgconfig`), the tools in `linux-tts/sherpa-onnx/bin` with `sherpa-say`; the modules depend on its exact version (no stable C ABI). Built against the private onnxruntime of `onnxruntime-tts/` (RUNPATH); `make-source.sh` builds the PPA source package (the CMake dependencies from `deps.txt` go into the orig tarball, so the build needs no network). `debian/sherpa-say` is a small command line helper (model family detected from the files). |
| `audiocpp-tts/` | libaudiocpp-tts, libaudiocpp-tts-dev 0.9.6+ds | github.com/0xShug0/audio.cpp tag v0.9.6 (04a37f2e) | Only the C library (`libaudiocpp`) with the TTS families sd_audiocpp uses (piper_tts, kokoro_tts, supertonic, pocket_tts(_small), kitten_tts(2); `AUDIOCPP_MODEL_SET=custom`), ggml as shared libraries with one CPU backend per x86-64 level and Vulkan, loaded from libaudiocpp's directory. Private: `/usr/lib/<triplet>/linux-tts/audiocpp/`, header `/usr/include/linux-tts/audiocpp.h`, `linux-tts/pkgconfig/audiocpp.pc` (our own, upstream has neither install rules nor .pc); meson finds it through pkg-config and sets its libdir as RUNPATH. The orig tarball (`make-source.sh`, Files-Excluded) leaves out model weights, test and demo audio, web UI, docs, cpp-httplib/BoringSSL and `lfm_d1_omni` (LFM Open License, not free); `demo-voices-optional.patch` and `no-lfm-d1-omni.patch` let CMake configure without them. Piper voices need the system espeak-ng (dlopen). No LTO. |
| `onnxruntime-tts/` | libonnxruntime-tts, libonnxruntime-tts-dev, python3-onnxruntime-tts 1.32.0 | onnxruntime v1.32.0 = fab30a46 (github.com/microsoft/onnxruntime is gone since 2026-11-17: the commit as archived by Software Heritage on 2026-11-14, fetched by hash from a fork) | Nothing in the code. Private: `/usr/lib/<triplet>/linux-tts/` (library, `pkgconfig/libonnxruntime.pc`), `/usr/include/linux-tts/onnxruntime`; consumers set RUNPATH and `dh_shlibdeps -l`. The Python module (for silero-server) in `/usr/lib/python3/linux-tts/onnxruntime`, off sys.path; the program adds the directory. Distribution packages stay untouched. CPU only, no XNNPACK, no LTO, no dwz (too many DIEs). Dependencies in `mirror/` of the orig tarball as for `onnxruntime/`. |
| `onnxruntime-ep-vulkan/` | onnxruntime-ep-vulkan 0.0.1~git8625ef9 | github.com/automataIA/onnx-vulkan-rs 8625ef9 | `debian/patches/pad-modes.patch`: Pad modes edge, reflect, wrap (Supertonic). Rust 1.97 from the archive (`rustc-1.97`), crates vendored into the orig tarball (`make-source.sh`, `VENDOR_HOST=` runs `cargo vendor` on the build machine; `check-vendor.py` checks them against Cargo.lock). The plugin goes next to the private libonnxruntime. |
| `zyphra-textnorm/` | zyphra-textnorm 0.3.2 | github.com/Zyphra/zyphra-textnorm 8a73d05 (release 0.3.2, untagged) | The C ABI (`--features capi`) as a shared library `libzyphra_textnorm.so.0` (upstream builds a static one, ~60 MB per module) in the private directory; the modules dlopen it for non-Russian voices. Rust 1.97 from the archive, crates vendored as for onnxruntime-ep-vulkan (`VENDOR_HOST=`), `debian/ctest.c` smoke-tests en/de. |
| `sherpa-onnx-models/` | sherpa-onnx-tts-* | sherpa-onnx `tts-models` release | `build-model-debs.sh`: one arch-independent package per model, files under `/usr/share/sherpa-onnx/tts/<name>/`. |
| `kokoro-models/` | kokoro-tts-model-mul 1.0 | huggingface.co/onnx-community/Kokoro-82M-v1.0-ONNX (export of hexgrad/Kokoro-82M) | Nothing: model, config and the voices of `voices.list` (languages with a front end in sd_kokoro), pinned by revision and `SHA256SUMS`; `make-source.sh` builds the PPA source package. Layout: `/usr/share/kokoro-tts/kokoro-mul/`. |
| `ruaccent-models/` | ruaccent-model-tiny, ruaccent-model-turbo | huggingface.co/ruaccent/accentuator (RUAccent, MIT) | The models as GGUF files for audio.cpp, weights unchanged (our release `models-ruaccent-1`): the homograph models tiny2.1/turbo3.1 and the ё model, with upstream's tokenizers and dictionaries, downloaded and sha256-checked by ruaccent-models.py from `data/ruaccent/models.json` (pinned revision); `make-source.sh` builds the PPA source package. Layout: `/usr/share/linux-tts/ruaccent/<tiny\|turbo>/`; a model of one's own in ~/.local/share/linux-tts/ruaccent is used instead. |
| `piper-voices/` | piper-voices 2.0 | huggingface.co/rhasspy/piper-voices 97f2183 | The `piper-voice-*` packages: GGUF models for sd_audiocpp. `download.py` fetches the voices of `voices.list`, `convert.sh` converts them, `make-source.sh` builds the source package. |
| `piper-tts/` | piper-tts 1.8.0 | github.com/OHF-Voice/piper1-gpl tag v1.8.0 (639388b) | `debian/patches/num-threads.patch`: onnxruntime picks the thread count (was fixed at 1), `PIPER_NUM_THREADS` overrides it; `local-espeak-ng.patch`: espeak-ng 212928b from the orig tarball instead of a git clone. `make-source.sh` builds the PPA source package (like sherpa-onnx's). Layout: `/usr/lib/piper-tts/{piper,libpiper.so,espeak-ng-data}`, command `piper-tts`. |
| `onnxruntime/` | libonnxruntime1, libonnxruntime-dev 1.23.2 (noble only) | github.com/microsoft/onnxruntime tag v1.23.2 | Superseded by `onnxruntime-tts/`: none of our packages build against it any more. Nothing in the code; for releases without onnxruntime (noble). CPU only, no Python, no XNNPACK, no LTO. `make-source.sh` puts the archives of the CMake dependencies named in `deps` (URL and SHA1 from the release's `cmake/deps.txt`) into `mirror/` of the orig tarball, where onnxruntime's CMake looks first. Upstream soname `libonnxruntime.so.1` (Debian's is `.so.1.23`). |

sherpa-onnx was first configured in an `ubuntu:26.04` container with `libonnxruntime-dev`:

```sh
cmake -S src -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DBUILD_SHARED_LIBS=ON -DSHERPA_ONNX_ENABLE_PORTAUDIO=OFF \
  -DSHERPA_ONNX_ENABLE_WEBSOCKET=OFF -DSHERPA_ONNX_ENABLE_PYTHON=OFF \
  -DSHERPA_ONNX_ENABLE_TESTS=OFF -DSHERPA_ONNX_ENABLE_BINARY=ON \
  -DSHERPA_ONNX_BUILD_C_API_EXAMPLES=OFF
cmake --build build -j4
DESTDIR=$PWD/stage cmake --install build
```

## Distribution packages we rebuild

speech-dispatcher (`+fixN`) and rhvoice (`+voiceN`) are the only packages the PPA carries
under a distribution package name, an explicit exception to "never replace distro
packages": our version is the Ubuntu one plus a suffix, so a newer Ubuntu upload (SRU,
security) wins in apt and the patch is gone. rhvoice is the exception: the repacked
upstream version (+ds) sorts above every Ubuntu revision of the same upstream release, so
apt keeps ours until we rebuild on the newer one. `scripts/check-distro-versions.py` compares
both with Ubuntu's archive (also -proposed) per series and says when to rebuild; run it
daily (`packaging/systemd/` has a `systemd --user` timer). The lasting fix is upstream:
reload-leaks and reload-race are merged in speechd master (PRs 1144, 1145, 1146, 1151) but in no
release yet (last: 0.12.1); drop the patches when a release has them, RHVoiceVoice is not
upstream yet.

## onnxruntime 1.32 is frozen

github.com/microsoft/onnxruntime is gone since 2026-11-17; `onnxruntime-tts/make-source.sh`
builds the orig tarball from the Software Heritage snapshot and GitHub forks, all of them
checked by hash. The tarball `onnxruntime-tts_1.32.0+deps.orig.tar.xz` (sha256
`4631ad375988e5dbfe90cbf39990757e515b67242e759645e8d740b71be63844`, 258 MB) is kept by
Launchpad with the PPA source, on the build machine under
`/mnt/storage1/Grigory/claude-archive/onnxruntime-tts-1.32.0/` and on the laptop under
`~/Storage/Claude/archive/`. There is no newer ORT until a living upstream or successor
fork appears; security fixes for the .onnx parser do not come from anywhere, so models
stay untrusted input. Plan B is the ggml path, which the project moves to anyway.

## Model licences (what may go into a PPA)

| Model package | Licence | PPA |
|---|---|---|
| kitten-nano-en | Apache-2.0 | yes |
| vosk-tts-model-ru-0.9-multi | Apache-2.0 | yes |
| pocket | CC-BY-4.0 | yes |
| supertonic-3 | OpenRAIL-M (model), MIT (code) | to check: OpenRAIL-M has use restrictions |
| kokoro-tts-model-mul | Apache-2.0 (Kokoro-82M v1.0) | yes |
| kokoro-tts-model-ru | OpenRAIL (kokoro-ru) | to check, as above |
| teratts-model-v2 | OpenRAIL-M + commercial attribution (TeraSpace); LICENSE and LICENSE-OPENRAIL must ship with it | to check, as Supertonic |
| mms-ru | CC-BY-NC-4.0 | no, non-commercial |
| Silero | CC BY-NC-SA 4.0 | no, installed by the user |
