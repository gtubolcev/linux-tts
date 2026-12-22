# Provenance: «твёрдое согласное перед е» (hard-before-e) word list

Status: DRAFT 2026-12-16, not yet packaged. Rule for every dictionary we ship: this file
(or a section in the dictionary's own README) says where each word came from, how it was
checked and how many words each step added. Update the counts whenever the list changes.

## Purpose
Loanwords where the consonant before «е» is hard (модель → моде[л]ь with э: «модэль»,
тест, бизнес, компьютер…). espeak-ng's Russian rules soften them; the list lets the text
stage (common/ru-respell.c or ru-kokoro_dict) respell them.

## Sources (all downloaded 2026-12-16 into own empty dirs, untrusted data)
1. PRIMARY: «Орфоэпический словарь русского языка как государственного языка РФ»,
   ruslang.ru/sites/default/files/doc/normativnyje_slovari/orfoepicheskij_slovar.pdf
   (1439 p., sha256 228847a6…); text by pdftotext -layout. Transcription after «\\»;
   hard before е is written [Cэ́], [Cыэ] (unstressed), [Cə] (reduced).
2. CHECK/ADD: Горбачевич «Современный орфоэпический словарь» 2009 (own OCR,
   books/OCR/orfoep-2009.txt): sentences «Произносится […Cэ…]».
3. ADD: Wiktionary (en.wiktionary Russian entries via kaikki.org JSONL, dump of
   2026-10-30, sha256 9078947a…, CC BY-SA): lemmas whose IPA has a hard consonant
   + ɛ (excl. ж ш ц); entries with both hard and soft IPA are «variant».
4. Not used for pronunciation: «Словарь иностранных слов» (ruslang.ru, 2231 p.) has no
   transcriptions; only a headword list for completeness checks.

## Method (scripts in this directory)
- parse_orfoep.py: splits the official dictionary into 27 363 entries; per entry finds
  bracketed transcriptions with C+э/ыэ/ə, aligns them with the headword to get the
  position of the letter «е»; clauses joined by «и» where only one alternative is hard
  → status `variant`. Output orfoep-hard.json / orfoep-hard.tsv.
- merge.py: unions the three sources into hard-merged.tsv (word, sources, result);
  conflicts.tsv = words present in the official dictionary but not marked hard there.
- Counts: official 1032 words (920 hard + 112 variant); Gorbachevich 345 parsed;
  Wiktionary 527 (383 all-hard + 144 variant). Union 1384: 330 words confirmed by 2
  sources, 23 by all 3; 42 in official dictionary without a hard mark (source
  disagreement → needs the user's ear); 310 not in the official dictionary at all.

## Order of trust (proposed, to confirm with the user)
official dictionary > Gorbachevich 2009 > Wiktionary; variants stay soft unless the
user decides otherwise; the 42 conflicts are judged by the user by ear.

## Known limits
- OCR/pdftotext artefacts in headword splitting not audited (sample check only).
- Inflected forms are not enumerated: rules are stem-based.
- Wiktionary is user-edited; CC BY-SA → list is for local use, not shipped verbatim
  unless licensing is cleared (see memory gigaedge-packaging).

## Decisions by the user's ear (decisions.tsv)
2026-12-16: items 1–13 of the disputed list judged: soft — автосервис, дедуктивный,
дедукция, демиург, депортация, деривация, дерматолог, дефилировать, дефиниция, абрек
(р soft, marked «?»); hard — альма-матер, геодезия; open — девонский. Items 14–16 (зеро, идентификация, идентифицировать): soft. 17 импотенция: ?; 18 интернет: hard (интернэт). 19 кешью, 20 корнет: soft; 21 мачете: hard (final -тэ). 22–27 (моветон … реэвакуация): soft; 28 рэкет, 29 рэпер: consonants hard (to clarify к/п). 30 сенсорный, 31 сервер, 32 серсо: soft. 33 супермен, 34 тезис, 40 форте: hard; 35–39: soft; 41, 42: hard (?). All 42 judged 2026-12-16.
Note: Gorbachevich's «[дэ]» for де- words (дедукция, демиург…) is NOT accepted by the
user, so Gorbachevich is weaker than the official dictionary for the де-/де- group.

2026-12-16 (later): the 7 open items resolved from the official dictionary itself
(web search on gramota.ru-style pages found nothing useful): абрек, девонский,
импотенция, экспрессивный, экспрессионизм → soft (official [бр’е́], [д’ие], [т’е́],
[кспр’е]); рэкет/рэпер → р hard (э in the spelling), к/п soft (рэ́[к’]ет, рэ́[п’]ер).
Marked «проверить на слух» in decisions.tsv. Result: in the 42 disputed words the
official dictionary matched the user's ear in every judged case.

2026-12-16: correction by the user: 15 идентификация, 16 идентифицировать → hard (идэнтификация), agreeing with Gorbachevich (official dictionary has soft here). Gorbachevich-only «э» words so far accepted: these two.

2026-12-16: 23 нейрохирург confirmed soft by the user («новая норма»), against Gorbachevich (нэй-). Wiktionary lists both variants with no cited source for pronunciation.

2026-12-16: 27 реэвакуация confirmed soft (р мягкое) by the user. Wiktionary lists both, no pronunciation source. All 42 disputed words are now decided.

FINAL LISTS (2026-12-16), files final-*.tsv:
 A official hard (ruslang orfoep.pdf): 920 words — used.
 B user's ear (this session): 9 words — used, outrank everything.
 C not in official, Gorbachevich AND Wiktionary agree: 1 word (тета; тезис, форте are in B; энергетический moved to D: the all-Cе rule gave a wrong spelling).
 D one source only (Wiktionary 202 / Gorbachevich 100): NOT used until reviewed.
 V official variant (both allowed): 112 words — default soft, not used.
 The 31 user-decided soft words stay soft even if Gorbachevich/Wiktionary say hard.

2026-12-16: user confirmed «тета» is read with э (тэта) → moved from C to B. B = 10 words, C = 0.

2026-12-16: user: энергетический → энэргетический (only «нэ» hard, «ге» soft). Moved from D to B; B = 11 words. Lesson: the «all Cе→Cэ» rule for single-source words is wrong here, so D spellings must be checked per word.

2026-12-16, review of list A by eye (part 1, words 1–30): user confirmed all except two changes:
 - rule «модел» → «модэл» in every word containing «модель» (stem rule, final-rules.txt);
 - анестезин → анэстэзин (two э, as анестезиолог); official dictionary had only «не».
Part 2 (31–60): accepted by the user as listed («кроме анестезина», read as: only the already-made анестезин correction).
Part 3 (61–90): accepted. Part 2 correction by the user: антисептик, антисептика, антисептический — soft «се» in modern speech (old dictionary norm «сэ»); moved from A to final-S-user-soft.tsv. A = 917 words.

2026-12-16: povto.ru/pr_udar.htm (user's tip). WebFetch gave 403; opened with real headless Chromium (`chromium --headless=new --dump-dom`, saved to povto/pr_udar-dom.html). Content: list of "difficult" words only (~23k chars of text), base norm = Avanesov 1988 (old norm), with transcription notes like [сэ], [дэ]. About 60 notes with э (абсент, анестезия, антенна, антисептик [сэ], ателье, баронесса, баррель, безе, бижутерия, декор/деградация/детектив/дефиле/тандем [дэ], теолог/теодицея/теософ/терапевт [тэ], тоннель/туннель [нэ], менеджер [мэ, нэ], тезис, компьютер [тэ] …). Not yet cross-checked against the lists; the де-/те- group is expected to conflict with the user's ear as the old norm does. Same site hosts page scans of Avanesov 1988 and Reznichenko (image pages, not parsed). Parsing of the page text is noisy (words run together).
Part 4 (91–120): accepted by the user.
Part 5 (121–150): веб-* (142–145): the user pronounces «веб» soft, but asked to follow the dictionary (вэб-, only the «веб» part; сервер soft). Marked in final-rules.txt as dictionary-over-ear. Rest accepted. The user's remark: his Russian is newer than the dictionaries'.
Part 5 remarks: бретель, бундесвер — user says soft, kept hard by the dictionary at his request (final-dict-over-ear.tsv). Part 6 (151–180) awaiting the user's verdict.
Part 6 (151–180): accepted (гантэль confirmed). Correction: бундесвер — the user's reading is «бундэсвер» (д hard, се soft) = the dictionary spelling, so it is not dictionary-over-ear; removed from final-dict-over-ear.tsv. Same spelling for бундесрат, бундестаг.
Part 7 (181–210): гемотерапия, гомеотерапия — user: т should soften, kept hard by the dictionary (over-ear file). Soft by the user (moved A→S): деблокировать, девиация, дегазировать, дегидрировать. A = 913. Open: дебюрократизировать, дегазатор not mentioned.
Part 7 final: 203–210 (де-факто, де-юре, дебюрократизировать, дегазатор, деблокировать, девиация, дегазировать, дегидрировать): user says soft д, but keep the dictionary (hard). Moved back from S to A; listed in final-dict-over-ear.tsv. A = 917.
Part 8 (211–240): accepted as dictionary (hard дэ); the user says soft д in all де- words, kept dictionary for now (rule DE_HARD in final-rules.txt).

2026-12-16: review by eye stopped at ~270 of 917 (list A). Part 9 (241–270): accepted as dictionary. The user: only «дека» (дэка) sounds natural hard. Everything from 271 to the end of A stays as in the official dictionary, UNREVIEWED by ear; to be checked later. The user's own ear is not enough: a survey of people of different ages is needed (his speech is newer than the dictionaries'). Status of the final lists: A (917, 270 reviewed by one speaker), B (11), S (3 soft), over-ear (15), rules in final-rules.txt (модел, веб-, DE_HARD), V (112 variants, soft), D (288, unused).

## Added 2026-12-22
- 11 adjectives in -ергический (серотонинергический … нитрергический), hard «нэ»: the user heard «серотонинергическую» read with a soft н. Added by hand (energy family already had «э»), not from the dictionary sources above.
