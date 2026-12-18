#!/usr/bin/env bash
# Builds the linux-tts-espeak source package for the PPA:
#   packaging/linux-tts-espeak/make-source.sh [codename]
# The orig tarball is the espeak-ng commit COMMIT as GitHub archives it
# (checked against release.sha256), repacked as an .orig.tar.xz.
# NO_UPLOAD=1: unsigned, no upload. SIGN_KEY, PPA as in upload-ppa.sh.
set -euo pipefail
COMMIT=688cb60368d6e0998f3632af8d1c3c2ad4191fc2
VER=1.53.0~git20261108.688cb60
. /etc/os-release
DIST=${1:-$VERSION_CODENAME}
PPA=${PPA:-ppa:gtubolcev/linux-tts}
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(dirname "$(dirname "$HERE")")/_build/linux-tts-espeak
CACHE=${CACHE:-$WORK/cache}
mkdir -p "$CACHE"
F=$CACHE/espeak-ng-$COMMIT.tar.gz
SUM=$(cat "$HERE/release.sha256")
if ! { [ -f "$F" ] && echo "$SUM  $F" | sha256sum -c --quiet; }; then
  curl -fsSL --retry 5 -o "$F" "https://github.com/espeak-ng/espeak-ng/archive/$COMMIT.tar.gz"
  echo "$SUM  $F" | sha256sum -c --quiet
fi
S=linux-tts-espeak-$VER
rm -rf "$WORK/$DIST"; mkdir -p "$WORK/$DIST"; cd "$WORK/$DIST"
tar xf "$F"
mv espeak-ng-$COMMIT "$S"
tar --sort=name --owner=0 --group=0 --numeric-owner -cJf "linux-tts-espeak_$VER.orig.tar.xz" "$S"
cp -r "$HERE/debian" "$S/"
cd "$S"
N=1
sed -i "1s/(\([^)]*\)) [a-z]*;/(\1~ppa$N~$DIST) $DIST;/" debian/changelog
if [ -n "${NO_UPLOAD:-}" ]; then dpkg-buildpackage -S -d -us -uc -sa; exit 0; fi
dpkg-buildpackage -S -d -sa ${SIGN_KEY:+--sign-key="$SIGN_KEY"}
cd ..
dput "$PPA" ./*_source.changes
