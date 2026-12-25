#!/bin/sh
# Makes the source package piper-voices for the PPA: the voices of voices.list
# as GGUF for sd_audiocpp (family piper_tts, convert.sh), with the MODEL_CARD
# and JSON of each; debian/ is generated from voices.list.
#
#   make-source.sh [codename]
#
#   DL        gguf/ (convert.sh's output) and dl/ (download.py's directory)
#   OUT       where the source package goes
#   REVISION  the Debian revision (default 1~ppa1)
#   ORIG      -sa (default) uploads the orig tarball, -sd not
#   SIGN_KEY  sign with this key; unsigned without it
set -e
umask 022
HERE=$(cd "$(dirname "$0")" && pwd)
DIST=${1:-resolute}
DL=${DL:-/home/grigory/Storage/Claude/piper-voices2}
OUT=${OUT:-/home/grigory/Storage/Claude/piper-voices2/ppa}
UPSTREAM=2.0
REV=$(sed -n 's/^REV = "\([0-9a-f]*\)".*/\1/p' "$HERE/download.py")
VERSION=$UPSTREAM-${REVISION:-1~ppa1}
export DEBFULLNAME=${DEBFULLNAME:-"Grigory Tuboltsev"}
export DEBEMAIL=${DEBEMAIL:-"gtubolcev@gmail.com"}
MAINT="$DEBFULLNAME <$DEBEMAIL>"
# the speakers of kk_KZ-issai, as its JSON names them
ISSAI_MALE="ISSAI_KazakhTTS2_M2 ISSAI_KazakhTTS_M1_Iseke"
ISSAI_FEMALE="ISSAI_KazakhTTS2_F3 ISSAI_KazakhTTS_F1_Raya ISSAI_KazakhTTS2_F1 ISSAI_KazakhTTS2_F2"

suffix () {
  echo "$1" | tr 'A-Z_' 'a-z-'
}

licence_text () {
  case $1 in
    CC0-1.0) echo " https://creativecommons.org/publicdomain/zero/1.0/legalcode" ;;
    CC-BY-4.0) echo " https://creativecommons.org/licenses/by/4.0/legalcode" ;;
    public-domain) echo " The recordings and the model are in the public domain." ;;
    *) echo "unknown licence $1" >&2; exit 1 ;;
  esac
}

voices () {
  grep -v '^#' "$HERE/voices.list" | grep -v '^[[:space:]]*$'
}

# what the MODEL_CARD says the model was trained from, and the credit
base_model () {
  grep -ohE '(Finetuned from|Trained from scratch).*' "$1" | head -1
}

# audiocpp.ini of one voice
manifest () {  # KEY GENDER
  LANG_=${1%%_*}; REST=${1#*-}
  printf '[model]\nfamily=piper_tts\nfile=%s.gguf\nname=piper\nlanguage=%s\n' "$1" "$LANG_"
  if [ "$1" = kk_KZ-issai-high ]; then
    for s in $ISSAI_MALE; do
      printf '\n[voice %s-%s]\ngender=male\nspeaker=%s\n' "$REST" "$s" "$s"
    done
    for s in $ISSAI_FEMALE; do
      printf '\n[voice %s-%s]\ngender=female\nspeaker=%s\n' "$REST" "$s" "$s"
    done
  else
    printf '\n[voice %s]\ngender=%s\n' "$REST" "$2"
  fi
}

(cd "$DL/gguf" && sha256sum -c --quiet "$HERE/SHA256SUMS")
(cd "$DL/dl" && grep -v '\.onnx$' "$HERE/SHA256SUMS.src" | sha256sum -c --quiet)

rm -rf "$OUT"
S=$OUT/piper-voices-$UPSTREAM
mkdir -p "$S/voices"
cp "$HERE/voices.list" "$HERE/convert.sh" "$HERE/download.py" \
  "$HERE/SHA256SUMS" "$HERE/SHA256SUMS.src" "$S/"
voices | while read -r KEY LIC GENDER; do
  V=$S/voices/$KEY
  mkdir "$V"
  cp "$DL/gguf/$KEY.gguf" "$V/"
  cp "$DL/dl/$KEY.onnx.json" "$V/"
  cp "$DL/dl/$KEY.MODEL_CARD" "$V/MODEL_CARD"
  manifest "$KEY" "$GENDER" > "$V/audiocpp.ini"
done
find "$S" -type d -exec chmod 755 {} + -o -type f -exec chmod 644 {} +
# the same tarball for every series (the PPA takes one orig per version)
MTIME=$(git -C "$HERE" log -1 --format=%cI -- .)
tar --sort=name --mtime="$MTIME" --owner=0 --group=0 --numeric-owner \
  -C "$OUT" -cf - "piper-voices-$UPSTREAM" | xz -T0 -1 > "$OUT/piper-voices_$UPSTREAM.orig.tar.xz"

# debian/
D=$S/debian
mkdir -p "$D/source"
echo "3.0 (quilt)" > "$D/source/format"
cat > "$D/rules" <<'X'
#!/usr/bin/make -f
%:
	dh $@

# the models hardly compress; xz -9 would only cost time
override_dh_builddeb:
	dh_builddeb -- -Zxz -z1
X
chmod 755 "$D/rules"
cat > "$D/changelog" <<X
piper-voices ($VERSION~$DIST) $DIST; urgency=medium

  * The voices are now GGUF models for sd_audiocpp (audio.cpp), converted
    from the current rhasspy/piper-voices (revision $REV).
    These are retrained: none derives from the lessac voice, whose data is
    for research only.
  * Drop ru_RU-dmitri-medium (unstable soft consonants) and the package
    piper-espeak-ng-data.

 -- $MAINT  $(date -R)
X

{
  cat <<X
Source: piper-voices
Section: sound
Priority: optional
Maintainer: $MAINT
Build-Depends: debhelper-compat (= 13)
Standards-Version: 4.7.0
Homepage: https://huggingface.co/rhasspy/piper-voices
Rules-Requires-Root: no
X
  voices | while read -r KEY LIC GENDER; do
    LANG_=${KEY%%-*}; REST=${KEY#*-}; NAME=${REST%-*}; QUALITY=${REST##*-}
    cat <<X

Package: piper-voice-$(suffix "$KEY")
Architecture: all
Depends: \${misc:Depends}
Recommends: speech-dispatcher-audiocpp, libaudiocpp-tts (>= 0.9.8+git20261217.7c0253d+ds-4~)
Enhances: speech-dispatcher-audiocpp
Provides: piper-voice
Description: Piper voice "$NAME" ($LANG_, $QUALITY quality) for audio.cpp
 The Piper neural voice $KEY in GGUF form, for the
 speech-dispatcher synthesizer audiocpp (speech-dispatcher-audiocpp).
X
  done
} > "$D/control"

# copyright: the source as a whole, and each binary its own
{
  cat <<X
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: piper-voices
Source: https://huggingface.co/rhasspy/piper-voices
Comment: revision $REV. The .gguf files hold the weights
 of the .onnx models, converted by convert.sh.

Files: *
Copyright: see the MODEL_CARD of each voice
License: CC0-1.0

Files: debian/* convert.sh download.py voices.list SHA256SUMS*
Copyright: 2026 $MAINT
License: CC0-1.0
X
  voices | while read -r KEY LIC GENDER; do
    echo
    echo "Files: voices/$KEY/*"
    echo "Copyright: see voices/$KEY/MODEL_CARD"
    echo "License: $LIC"
  done
  for l in CC0-1.0 CC-BY-4.0 public-domain; do
    printf '\nLicense: %s\n' "$l"
    licence_text "$l"
  done
} > "$D/copyright"

voices | while read -r KEY LIC GENDER; do
  P=piper-voice-$(suffix "$KEY")
  M=usr/share/audiocpp-tts/piper-$(suffix "$KEY")
  printf 'voices/%s/audiocpp.ini %s/\nvoices/%s/%s.gguf %s/\n' \
    "$KEY" "$M" "$KEY" "$KEY" "$M" > "$D/$P.install"
  echo "voices/$KEY/MODEL_CARD" > "$D/$P.docs"
  BASE=$(base_model "$S/voices/$KEY/MODEL_CARD")
  {
    echo "Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/"
    echo "Upstream-Name: Piper voice $KEY"
    echo "Source: https://huggingface.co/rhasspy/piper-voices"
    echo
    echo "Files: *"
    echo "Copyright: see /usr/share/doc/$P/MODEL_CARD"
    echo "License: $LIC"
    licence_text "$LIC"
    echo "Comment: converted to GGUF from revision"
    echo " $REV."
    [ -z "$BASE" ] || echo " The model card: $BASE"
    case $BASE in
      *hifi_tts*) echo " The base model's data is Hi-Fi TTS (CC BY 4.0, Bakhturina et al. 2021)." ;;
    esac
  } > "$D/$P.copyright"
done

cd "$S"
if [ -n "${SIGN_KEY:-}" ]; then
  dpkg-buildpackage -S -d ${ORIG:--sa} --sign-key="$SIGN_KEY"
else
  dpkg-buildpackage -S -d -us -uc ${ORIG:--sa}
fi
