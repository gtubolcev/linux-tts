#!/usr/bin/python3 -I
"""Makes ru-hard-e.inc from ru-hard-e.tsv (lemma<TAB>spelling with э).

Every lemma becomes a stem with a class of inflectional endings; ru-respell.c
rewrites a word when it is stem + one of the endings of that class.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import os, sys

here = os.path.dirname(os.path.abspath(__file__))
# parts of hyphenated lemmas that are words of their own
EXTRA = [("веб", "вэб"), ("флеш", "флэш"), ("плей", "плэй"), ("трек", "трэк")]

# endings, by class
CLASSES = [
    ("INDECL", [""]),
    ("MASC", ["", "а", "у", "ом", "е", "ы", "и", "ов", "ам", "ами", "ах", "ей", "ем", "ев"]),
    ("FEM", ["а", "ы", "е", "у", "ой", "ою", "и", "ам", "ами", "ах", ""]),
    ("SOFT", ["ь", "я", "ю", "ем", "е", "и", "ей", "ям", "ями", "ях", "ью"]),
    ("YOD", ["й", "я", "ю", "ем", "е", "и", "ев", "ям", "ями", "ях", "ей"]),
    ("IY", ["ий", "ия", "ию", "ием", "ии", "иев", "иям", "иями", "иях"]),
    ("IA", ["ия", "ии", "ию", "ией", "иям", "иями", "иях", "ий", "ие", "ием"]),
    ("PLUR", ["ы", "ов", "ам", "ами", "ах", ""]),
    ("ADJ", ["ый", "ий", "ой", "ого", "его", "ому", "ему", "ым", "им", "ом", "ем", "ая", "яя",
             "ую", "юю", "ое", "ее", "ые", "ие", "ых", "их", "ыми", "ими", "ой", "ей", "ою",
             "ый", "ен", "на", "но", "ны"]),
    ("VERB", ["овать", "евать", "овал", "овала", "овало", "овали", "ую", "уешь", "ует", "уем",
              "уете", "уют", "уй", "уйте", "ованный", "ованная", "ованное", "ованные",
              "овавший", "уя", "овано", "ована", "ованы", "овался", "овалась", "овались"]),
]
IDX = {n: i for i, (n, _) in enumerate(CLASSES)}


def classify(w):
    """-> (stem length, class name)"""
    if w.endswith(("овать", "евать")):
        return len(w) - 5, "VERB"
    # "-кий", "-гий" and after a hushing consonant: adjectives (энергетический);
    # the other "-ий" are nouns (критерий)
    if w.endswith(("ый", "ой", "кий", "гий", "хий", "жий", "чий", "ший", "щий")):
        return len(w) - 2, "ADJ"
    if w.endswith("ий"):
        return len(w) - 2, "IY"
    if w.endswith("ия"):
        return len(w) - 2, "IA"
    if w.endswith("ь"):
        return len(w) - 1, "SOFT"
    if w.endswith("й"):
        return len(w) - 1, "YOD"
    if w.endswith(("а", "я")):
        return len(w) - 1, "FEM"
    if w.endswith("ы"):
        return len(w) - 1, "PLUR"
    if w.endswith(("е", "и", "о", "у", "ю", "э")):
        return len(w), "INDECL"
    return len(w), "MASC"


entries = {}
bad = []
rows = [l.rstrip("\n").split("\t") for l in open(os.path.join(here, "ru-hard-e.tsv"), encoding="utf8")
        if l.strip() and not l.startswith("#")]
for w, s in rows + [list(x) for x in EXTRA]:
    if "-" in w:
        continue
    if len(w) != len(s) or any(a != b and not (a == "е" and b == "э") for a, b in zip(w, s)):
        bad.append((w, s)); continue
    n, cls = classify(w)
    if n < 3:
        bad.append((w, "stem too short")); continue
    if "э" in s[n:] and cls != "INDECL":
        bad.append((w, s, "э in the ending")); continue
    key = w[:n]
    sp = s[:n]
    if key in entries and entries[key][0] != sp:
        bad.append((w, s, "spelling differs from " + entries[key][0])); continue
    entries.setdefault(key, [sp, 0])[1] |= 1 << IDX[cls]
if bad:
    print("SKIPPED:", bad, file=sys.stderr)

out = ["/* made by gen-ru-hard-e.py from ru-hard-e.tsv: do not edit */\n"]
out.append("static const char *const hard_e_endings[][32] = {\n")
for n, ends in CLASSES:
    out.append("  { " + ", ".join('"%s"' % e for e in dict.fromkeys(ends)) + ", NULL },  /* %s */\n" % n)
out.append("};\n\nstatic const struct { const char *stem, *spelling; unsigned classes; } hard_e_tab[] = {\n")
for k in sorted(entries):
    out.append('  { "%s", "%s", 0x%x },\n' % (k, entries[k][0], entries[k][1]))
out.append("};\n")
open(os.path.join(here, "ru-hard-e.inc"), "w", encoding="utf8").write("".join(out))
print(len(entries), "stems", file=sys.stderr)
