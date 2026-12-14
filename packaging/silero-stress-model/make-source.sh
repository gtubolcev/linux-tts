#!/bin/sh
# Makes the source package silero-stress-model for the PPA: the Silero Stress
# v1.5 (MIT, github.com/snakers4/silero-stress) model in GGUF form for the
# family silero_stress of audio.cpp (TextStressHomographs silero),
# /usr/share/linux-tts/silero-stress/silero-stress.gguf. The GGUF is made from
# accentor.pt by tools/gguf/silero_stress_convert.py (debian patch silero-stress
# of audiocpp-tts); its weights, word list and phrases are unchanged.
#
#   make-source.sh [codename]
#
#   GGUF      the converted file (required)
#   OUT       where the source package goes
#   REVISION  Debian revision (default 1~ppa1)
#   ORIG      -sa (default) uploads the orig tarball, -sd not
#   SIGN_KEY  sign with this key; unsigned without it
set -e
umask 022
HERE=$(cd "$(dirname "$0")" && pwd)
DIST=${1:-resolute}
GGUF=${GGUF:?set GGUF to the converted silero-stress.gguf}
OUT=${OUT:-/home/grigory/Storage/Claude/silero-stress-model/ppa}
SRC=silero-stress-model
UPSTREAM=${UPSTREAM:-1.5}
VERSION=$UPSTREAM-${REVISION:-1~ppa1}
export DEBFULLNAME=${DEBFULLNAME:-"Grigory Tuboltsev"}
export DEBEMAIL=${DEBEMAIL:-"gtubolcev@gmail.com"}
MAINT="$DEBFULLNAME <$DEBEMAIL>"

[ "$(head -c 4 "$GGUF")" = GGUF ] || { echo "$GGUF is not a GGUF file" >&2; exit 1; }

rm -rf "$OUT"
S=$OUT/$SRC-$UPSTREAM
mkdir -p "$S"
cp "$GGUF" "$S/silero-stress.gguf"
cp "$HERE/README" "$S/README"
chmod 644 "$S"/*
MTIME=2026-12-14T12:00:00+01:00
tar --sort=name --mtime="$MTIME" --owner=0 --group=0 --numeric-owner \
  -C "$OUT" -cf - "$SRC-$UPSTREAM" | xz -T0 -6 > "$OUT/${SRC}_$UPSTREAM.orig.tar.xz"
D=$S/debian
mkdir -p "$D/source"
echo "3.0 (quilt)" > "$D/source/format"
cat > "$D/rules" <<'X'
#!/usr/bin/make -f
%:
	dh $@

override_dh_builddeb:
	dh_builddeb -- -Zxz -z6
X
chmod 755 "$D/rules"
cat > "$D/changelog" <<X
$SRC ($VERSION~$DIST) $DIST; urgency=medium

  * Silero Stress v1.5 (homograph solver and accentor for Russian) as a
    GGUF for audio.cpp, used by the speech-dispatcher-modules with
    TextStressHomographs silero.

 -- $MAINT  $(date -R)
X
cat > "$D/$SRC.install" <<'X'
silero-stress.gguf usr/share/linux-tts/silero-stress/
X
cat > "$D/control" <<X
Source: $SRC
Section: text
Priority: optional
Maintainer: $MAINT
Build-Depends: debhelper-compat (= 13)
Standards-Version: 4.7.0
Homepage: https://github.com/gtubolcev/linux-tts
Rules-Requires-Root: no

Package: $SRC
Architecture: all
Depends: \${misc:Depends}
Recommends: libaudiocpp-tts
Enhances: speech-dispatcher-text-normalizer
Description: Silero Stress model for Russian stress and yo
 The model of Silero Stress v1.5 in GGUF form: a BERT homograph solver
 (2208 homographs such as замок/замок, chosen from the context) and an
 accentor for stress and the letter yo in ordinary words. It is run by
 libaudiocpp-tts (family silero_stress) when the speech-dispatcher-modules
 voices are set to TextStressHomographs silero.
X
cat > "$D/copyright" <<X
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: silero-stress
Source: https://github.com/snakers4/silero-stress

Files: silero-stress.gguf
Copyright: 2020-present Silero Team
License: MIT
Comment: converted from accentor.pt of Silero Stress v1.5 without changes
 to the weights, the word list or the phrases.

Files: *
Copyright: 2026 $MAINT
License: GPL-3+

License: MIT
 Permission is hereby granted, free of charge, to any person obtaining a
 copy of this software and associated documentation files (the "Software"),
 to deal in the Software without restriction, including without limitation
 the rights to use, copy, modify, merge, publish, distribute, sublicense,
 and/or sell copies of the Software, and to permit persons to whom the
 Software is furnished to do so, subject to the following conditions:
 .
 The above copyright notice and this permission notice shall be included in
 all copies or substantial portions of the Software.
 .
 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 DEALINGS IN THE SOFTWARE.

License: GPL-3+
 On Debian systems, the full text of the GNU General Public License
 version 3 can be found in /usr/share/common-licenses/GPL-3.
X
cd "$S"
if [ -n "${SIGN_KEY:-}" ]; then
  dpkg-buildpackage -S -d ${ORIG:--sa} --sign-key="$SIGN_KEY"
else
  dpkg-buildpackage -S -d -us -uc ${ORIG:--sa}
fi
