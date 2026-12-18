#!/bin/sh
# link-espeak-data.sh ESPEAK-DATA KOKORO-DATA VOICE-FILE
# links everything of ESPEAK-DATA (the data of linux-tts-espeak, the espeak-ng
# master) into KOKORO-DATA, which has our ru-kokoro_dict, and adds the voice
# "ru-kokoro" (VOICE-FILE) next to the voices. The Russian rules are the
# espeak-ng master's (they honour U+0301), so the voice ru of this directory
# (libaudiocpp's Piper) gets the same dictionary as the voice ru-kokoro:
# ru_dict is a link to ru-kokoro_dict, the espeak-ng's own ru_dict stays
# untouched
set -e
SYS=$1
DEST=${DESTDIR}${MESON_INSTALL_PREFIX%/}/${2#/}
case "$2" in /*) DEST=${DESTDIR}$2 ;; esac
for f in "$SYS"/*; do
  b=$(basename "$f")
  [ "$b" = voices ] || ln -sfn "$f" "$DEST/$b"
done
mkdir -p "$DEST/voices"
for f in "$SYS"/voices/*; do
  ln -sfn "$f" "$DEST/voices/$(basename "$f")"
done
install -m644 "$3" "$DEST/voices/ru-kokoro"
ln -sfn ru-kokoro_dict "$DEST/ru_dict"
