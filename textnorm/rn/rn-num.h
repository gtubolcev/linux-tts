/* numbers for the rn passes: num2words (../num2words) and roman, as ru_normalizr calls them */
#ifndef RN_NUM_H
#define RN_NUM_H

#include "../num2words/n2w-ru.h"
#include "rn-re.h"

/* N2W_FIX_* used by every num2words call; 0 (the default) = the oracle's output */
extern unsigned rn_n2w_fixes;
/* RN_FIX_* (QUIRKS.md, R…) used by the rn passes; 0 (the default) = the oracle's output */
extern unsigned long long rn_fixes;
#define RN_FIX_ROMAN_RANGE_NOUN 0x1u   /* R5 #roman #range #case */
#define RN_FIX_TIME_NO_COMMA 0x2u      /* R6 #time */
#define RN_FIX_SECONDS_FEMN 0x4u       /* R7 #time #case */
#define RN_FIX_TIME_GENT_FEMN 0x8u     /* R8 #time #case */
#define RN_FIX_TIME_GENT_ZERO 0x10u    /* R9 #time #case */
#define RN_FIX_DATE_PREP_CASE 0x20u    /* R10 #date #case */
#define RN_FIX_COUNTED_ONE 0x40u       /* R11 #case */
#define RN_FIX_SO 0x80u                /* R4, rn_run_so at the end #case */
#define RN_FIX_YEAR_HIGH 0x100u        /* R12 #year */
#define RN_FIX_YEAR_LIST_DOT 0x200u    /* R13 #year */
#define RN_FIX_YEAR_GLUED 0x400u       /* R14 #year */
#define RN_FIX_YEAR_RANGE_WORD 0x800u  /* R15 #year #range */
#define RN_FIX_YEAR_PAREN 0x1000u      /* R16 #year */
#define RN_FIX_NUM_RANGE_DASH 0x2000u  /* R17 #range */
#define RN_FIX_YEAR_BARE_AGREE 0x4000u /* R19 #year #case */
#define RN_FIX_FRAC_STALE_TEXT 0x8000u /* R20 #fraction */
#define RN_FIX_ABBR_GG 0x10000u        /* R18, "гг. депутаты" #abbr #year */
#define RN_FIX_GEO_RIVER 0x20000u      /* R21, "р. Волга" #geo #abbr */
#define RN_FIX_GEO_MOTION 0x40000u     /* R22, "ездил в г. Тверь" #geo #abbr #case */
#define RN_FIX_ABBR_MIXED 0x80000u     /* R23, "СПбГУ" #acronym */
#define RN_FIX_ABBR_MORE 0x100000u     /* R24, "проф.", "т. н.", "в т. ч.", "ок.", "ж. д." #abbr */
#define RN_FIX_ABBR_SENT_CAP 0x200000u /* R25, "Ок. 5 тысяч" → "Около пяти тысяч" #abbr */
#define RN_FIX_TECH_NUM 0x400000u      /* R27, "с GNOME 50", "Python 3.10" (rn-tech.c) #tech #number */
#define RN_FIX_NO_SIGN 0x800000u       /* R28, "No 5" → "№ 5" #symbol */
#define RN_FIX_DIV_SLASH 0x1000000u    /* R29, "10 / 2" → "10 делить на 2" #symbol #number */
#define RN_FIX_LAT_WORDS 0x2000000u    /* R30, "Linux" → "линукс" (rn_tech_word) #latin */
#define RN_FIX_ACRONYMS 0x4000000u     /* R31, "ООН" → "оон", "ГИБДД" → "гэ ии бэ дэ дэ" #acronym */
#define RN_FIX_PAGE_CARD 0x8000000u    /* R32, "см. стр. 5" → "смотри страницу пять" #ref #abbr */
#define RN_FIX_NO_SCHEME 0x10000000u   /* R33, "https://a.ru" → "a.ru" #tech */
#define RN_FIX_PAUCAL_NOUN 0x20000000u /* R34, "цена 2 доллара" → "два доллара" #money #case */
#define RN_FIX_URL_READ 0x100000000ull   /* R46, unknown words of an address are spelled #tech */
#define RN_FIX_LAT_G2P 0x200000000ull    /* R47, unknown English words as espeak-ng says them #latin */
#define RN_FIX_LAT_SURNAME 0x400000000ull /* R48, "Ivanov" → "иванов" #latin #name */
#define RN_FIX_LAT_ING 0x800000000ull    /* R49, "-ing" → "-инг" #latin */
#define RN_FIX_LAT_CAMEL 0x1000000000ull /* R50, "RUAccent" → "RU" spelled, "Accent" #latin */
#define RN_FIX_POWER 0x2000000000ull    /* R52, "10⁶" → "в шестой степени", "x²" #science #symbol #supsub */
#define RN_FIX_VITAMIN 0x4000000000ull  /* R54, "витамин С" → "витамин цэ" #chem */
#define RN_FIX_TEXTS 0x8000000000ull   /* R55, readings found wrong in articles (rn-fixes.c) #batch */
#define RN_FIX_MONEY_PRICE 0x20000000000ull /* R68, "Цена $100" → "сто долларов" #money #case */
#define RN_FIX_ERA_INITIALS 0x40000000000ull /* R69, "Н. Э. Бауман" is not the era #name */
#define RN_FIX_NEWTON_METRE 0x80000000000ull /* R70, "210 Нм" are not nanometres #unit #science */
#define RN_FIX_ABBR_DICT 0x100000000000ull /* R71, "АМН" → "аэм+эн", "ГУП" → "гуп" #acronym */
#define RN_FIX_FILES 0x200000000000ull  /* R72, ".apk", "en_US" by the letters, "ru" as "ру" #tech #latin */
#define RN_FIX_LAT_SES 0x400000000000ull /* R73, "prices" → "прайсэс", a hard "с" #latin */
#define RN_FIX_TEXTS74 0x800000000000ull /* R74, years, designations and Latin abbreviations
                                            * of encyclopedia texts; domain names as words #batch */
#define RN_FIX_DOT_NAMES 0x1000000000000ull /* R75, "build.profile" → "билд точка профайл" #tech #latin */
#define RN_FIX_RUST_ATTR 0x2000000000000ull /* R76, "#[optimize(size)]": the words only #tech #symbol */
#define RN_FIX_LAT_SHORT_O 0x4000000000000ull /* R77, "box" → "бокс", the "o" as written #latin */
#define RN_FIX_LAT_CAPS 0x8000000000000ull /* R78, "VDI, VHD", "OVF/OVA" read by letters #latin #acronym */
#define RN_FIX_DESIGNATIONS 0x10000000000000ull /* R79, "12М" → "эм", "пр. 445Н" → "проекта" #code */
#define RN_FIX_UNIT_RANGE 0x20000000000000ull /* R80, "94-704 мл" → "от … до …" #unit #range #case */
#define RN_FIX_SCIENCES 0x40000000000000ull /* R81, "Р450", "CYP2D6", "S-флуоксетин" #chem #code */
#define RN_FIX_ZERO_WHOLE 0x80000000000000ull /* R82, "около 0,8" → "ноля целых…" #fraction */
#define RN_FIX_WIKI_NAMES 0x100000000000000ull /* R83, designations, abbreviations, words #batch */
#define RN_FIX_WIKI_GRAMMAR 0x200000000000000ull /* R84, case and gender of numerals #batch */
#define RN_FIX_NIGHT 0x400000000000000ull /* R85, ordinals, results, abbreviations #batch */
#define RN_FIX_LIST_CASE 0x800000000000000ull /* R86, "…амина и др." → "и других" #abbr #case */
#define RN_FIX_PILOT 0x1000000000000000ull /* R87, years without "год", lists of films #batch */
#define RN_FIX_PHARM 0x2000000000000000ull /* R88, "фармакол. группа", "период полувывед." #chem #abbr */
#define RN_FIX_NEMO 0x4000000000000000ull /* R89, "за 1 м²", "4-х тактный", "XIX — нач. XX вв." #unit #century #ordinal #code #case #supsub */
#define RN_FIX_CHECKED 0x8000000000000000ull /* R90, "C2H5OH", "2 р/сут", "М., 2007" #formula #chem #abbr #ref #unit #ordinal #supsub #century #sport #fraction #acronym #money */
#define RN_FIX_DATE_NOMN 0x40000000u   /* R3, "Сегодня 23 ноября." → "двадцать третье" #date #ordinal #case */
#define RN_FIX_ABBR_READ 0x80000000u   /* R35, "ГИБДД" → "гибэдэд+э", "Гашек Я." → "Гашек, йа" #acronym #name */

/* Topics of the rules without a flag of their own (the topics: ../tags.py):
 * R36 #money #case      R37 #date #fraction     R38 #case #unit       R39 #unit #year
 * R40 #unit             R41 #money              R42 #abbr             R43 #code
 * R44 #year #sport      R45 #year #date #ref    R51 #symbol #ref      R53 #latin #ordinal
 * R56 #year #date #range #ref                   R57 #abbr #ref #code  R58 #roman #ordinal #name
 * R59 #time #sport #unit                        R60 #symbol #latin    R61 #year #unit
 * R62 #year #ref        R63 #batch              R64 #batch            R65 #batch
 * R66 #batch            R67 #batch
 */

#define RN_NO_GENDER (-1)

/* str(int(s)) of decimal digits (any script) into buf: its length, -1 if cap is too small */
int rn_int_str(const uint32_t *s, size_t n, char *buf, size_t cap);
/* num_to_word(int(s)) of numbering.py: num2words cardinal, str(value) where it raises */
int rn_put_cardinal(rn_str *out, const uint32_t *s, size_t n);
/* num2words(int) of an ASCII int string; 1 if num2words raises (nothing appended) */
int rn_put_cardinal_a(rn_str *out, const char *number);
/* render_ordinal(number, case, gender, plural, inanimate) of ordinal_utils.py; number as
 * str(int); gender an n2w_gender or RN_NO_GENDER */
int rn_put_ordinal(rn_str *out, const char *number, enum n2w_case c, int gender, int plural,
                   int inanimate);
/* roman.fromRoman(s.upper()): the value, -1 if invalid */
long rn_roman_value(const uint32_t *s, size_t n);
/* out += s.capitalize() */
int rn_put_capitalized(rn_str *out, const uint32_t *s, size_t n);

#endif
