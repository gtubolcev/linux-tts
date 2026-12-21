#!/usr/bin/env bash
# Builds the source package of NormNorm plus our line filter (debian/filter) for the PPA.
#   packaging/normnorm/make-source.sh [codename]
# The orig tarball is the upstream commit in packaging/normnorm/commit (git archive);
# NormNorm has no crates.io dependencies, so nothing is vendored.
# NO_UPLOAD=1: unsigned, no upload. SIGN_KEY, PPA as in upload-ubuntu-ppa.sh.
set -euo pipefail
VER=0.2.1
REPO=${REPO:-https://github.com/usunrise88/NormNorm}
. /etc/os-release
DIST=${1:-$VERSION_CODENAME}
PPA=${PPA:-ppa:gtubolcev/linux-tts}
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(dirname "$(dirname "$HERE")")/_build/normnorm
CACHE=${CACHE:-$WORK/cache}
mkdir -p "$CACHE"
G=$CACHE/git
[ -d "$G" ] || git clone -q --bare "$REPO" "$G"
HASH=$(cat "$HERE/commit")
git -C "$G" cat-file -e "$HASH^{commit}" 2>/dev/null || git -C "$G" fetch -q "$REPO"
git -C "$G" show "$HASH:Cargo.toml" | grep -qx "version = \"$VER\""
PKG=speech-dispatcher-text-normalizer-normnorm
ORIG=${PKG}_$VER.orig.tar.xz
S=$PKG-$VER
rm -rf "$WORK/$DIST"; mkdir -p "$WORK/$DIST"; cd "$WORK/$DIST"
git -C "$G" archive --prefix="$S/" "$HASH" | tar x
T=$(git -C "$G" log -1 --format=%ct "$HASH")
find "$S" -exec touch -h -d "@$T" {} +
tar --sort=name --owner=0 --group=0 --numeric-owner -cJf "$ORIG" "$S"
cp -r "$HERE/debian" "$S/"
cd "$S"
N=1
sed -i "1s/(\([^)]*\)) [a-z]*;/(\1~ppa$N~$DIST) $DIST;/" debian/changelog
if [ -n "${NO_UPLOAD:-}" ]; then dpkg-buildpackage -S -d -us -uc -sa; exit 0; fi
dpkg-buildpackage -S -d -sa ${SIGN_KEY:+--sign-key="$SIGN_KEY"}
cd ..
dput "$PPA" ./*_source.changes
