#!/bin/sh
# compile-ru-dict.sh ESPEAK-NG SYSTEM-DATA SOURCE-DIR OUTPUT MASTER-DIR
# compiles ru_rules, ru_list and ru_emoji of SOURCE-DIR into OUTPUT against a
# copy of the system's espeak-ng-data whose phoneme tables are replaced by the
# espeak-ng master's (MASTER-DIR, see espeak-master/README): the dictionary
# stores phoneme codes of the table it is compiled with
set -e
ESPEAK=$1; DATA=$2; SRC=$3; OUT=$4; MASTER=$5
OUT=$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")
T=$OUT.tmp
rm -rf "$T"; mkdir -p "$T"
cp -r "$DATA" "$T/espeak-ng-data"
chmod -R u+w "$T"
rm -f "$T/espeak-ng-data/ru_dict"
for f in phontab phonindex phondata phondata-manifest intonations; do
  cp "$MASTER/$f" "$T/espeak-ng-data/$f"
done
(cd "$SRC" && "$ESPEAK" --path="$T" --compile=ru >/dev/null)
mv "$T/espeak-ng-data/ru_dict" "$OUT"
rm -rf "$T"
