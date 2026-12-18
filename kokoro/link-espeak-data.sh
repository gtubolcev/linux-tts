#!/bin/sh
# link-espeak-data.sh SYSTEM-DATA KOKORO-DATA VOICE-FILE MASTER-DIR
# links everything of the system's espeak-ng-data into KOKORO-DATA (which has
# our ru-kokoro_dict), except the phoneme tables: those are the espeak-ng
# master's (MASTER-DIR, copied), which keep the soft sign at the end of a word
# (ɭʲ); a language whose phonemes differ from the system's is Swedish (ʉ→ʉː)
# and, in one word of 600, Polish (dʑ→dz). The script adds the voice
# "ru-kokoro" (VOICE-FILE) next to the system's voices. The Russian rules are the espeak-ng master's (they honour
# U+0301), so the voice ru of this directory (libaudiocpp's Piper) gets the
# same dictionary as the voice ru-kokoro: ru_dict is a link to ru-kokoro_dict,
# the system's own ru_dict stays untouched
set -e
SYS=$1
DEST=${DESTDIR}${MESON_INSTALL_PREFIX%/}/${2#/}
case "$2" in /*) DEST=${DESTDIR}$2 ;; esac
for f in "$SYS"/*; do
  b=$(basename "$f")
  case "$b" in
    voices|phontab|phonindex|phondata|phondata-manifest|intonations) ;;
    *) ln -sfn "$f" "$DEST/$b" ;;
  esac
done
for b in phontab phonindex phondata phondata-manifest intonations; do
  rm -f "$DEST/$b"
  install -m644 "$4/$b" "$DEST/$b"
done
mkdir -p "$DEST/voices"
for f in "$SYS"/voices/*; do
  ln -sfn "$f" "$DEST/voices/$(basename "$f")"
done
install -m644 "$3" "$DEST/voices/ru-kokoro"
ln -sfn ru-kokoro_dict "$DEST/ru_dict"
