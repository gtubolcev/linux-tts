#!/bin/sh
# Makes the source package ru-stress-dict for the PPA: the Russian stress
# and ё dictionary of the speech-dispatcher-modules (common/ru-stress.c),
# /usr/share/linux-tts/ru-stress/ru-stress.tsv. Built by data/ru-stress/
# build.py from Wiktionary (kaikki.org) and our own verdicts; CC-BY-SA-4.0.
# Never the Jugger-Naut list (ru-stress-jn.tsv) or the Vosk dictionary.
#
#   make-source.sh [codename]
#
#   TSV       the built ru-stress.tsv (required, shippable one)
#   OUT       where the source package goes
#   REVISION  Debian revision (default 1~ppa1)
#   ORIG      -sa (default) uploads the orig tarball, -sd not
#   SIGN_KEY  sign with this key; unsigned without it
set -e
umask 022
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(dirname "$(dirname "$HERE")")
DIST=${1:-resolute}
TSV=${TSV:?set TSV to the built ru-stress.tsv}
OUT=${OUT:-/home/grigory/Storage/Claude/ru-stress-dict/ppa}
SRC=ru-stress-dict
UPSTREAM=${UPSTREAM:-1.0+20261123}
VERSION=$UPSTREAM-${REVISION:-1~ppa1}
export DEBFULLNAME=${DEBFULLNAME:-"Grigory Tuboltsev"}
export DEBEMAIL=${DEBEMAIL:-"gtubolcev@gmail.com"}
MAINT="$DEBFULLNAME <$DEBEMAIL>"

# the file must not contain the local-only sources: a sanity check
[ "$(head -c 3 "$TSV" | od -An -c | tr -d ' ')" != "" ] || { echo "empty $TSV" >&2; exit 1; }
case "$TSV" in *-jn*) echo "refusing the Jugger-Naut list" >&2; exit 1;; esac

rm -rf "$OUT"
S=$OUT/$SRC-$UPSTREAM
mkdir -p "$S"
cp "$TSV" "$S/ru-stress.tsv"
cp "$ROOT/data/ru-stress/README.md" "$S/README.md"
cp "$ROOT/data/ru-stress/verdicts.json" "$S/verdicts.json"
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

  * Russian stress and yo dictionary (Wiktionary + own verdicts) for the
    speech-dispatcher-modules; replaces the Vosk dictionary as the source
    of stress marks.

 -- $MAINT  $(date -R)
X
cat > "$D/$SRC.install" <<'X'
ru-stress.tsv usr/share/linux-tts/ru-stress/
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
Enhances: speech-dispatcher-text-normalizer
Description: Russian word stress and yo dictionary for speech synthesis
 About 2.9 million Russian word forms with their stress (and the letter
 yo where it is written е), taken from Wiktionary and checked by hand
 where the sources disagree. Words with several readings carry flags
 for proper names, rare and default readings. Read by the
 speech-dispatcher-modules voices; the data are licensed CC-BY-SA-4.0.
X
cat > "$D/copyright" <<X
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: ru-stress
Source: https://github.com/gtubolcev/linux-tts
Comment: ru-stress.tsv is built by data/ru-stress/build.py from the
 Russian and English Wiktionary (extracts by kaikki.org) and from own
 verdicts (verdicts.json).

Files: ru-stress.tsv
Copyright: Wiktionary contributors (https://en.wiktionary.org, https://ru.wiktionary.org)
 2026 $MAINT (selection, verdicts, flags)
License: CC-BY-SA-4.0

Files: *
Copyright: 2026 $MAINT
License: GPL-3+

License: CC-BY-SA-4.0
 This work is licensed under the Creative Commons Attribution-ShareAlike
 4.0 International License. To view a copy of this license, visit
 https://creativecommons.org/licenses/by-sa/4.0/legalcode
 .
 On Debian systems the text is not shipped; see the URL above.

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
