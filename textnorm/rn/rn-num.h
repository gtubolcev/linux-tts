/* numbers for the rn passes: num2words (../num2words) and roman, as ru_normalizr calls them */
#ifndef RN_NUM_H
#define RN_NUM_H

#include "../num2words/n2w-ru.h"
#include "rn-re.h"

/* N2W_FIX_* used by every num2words call; 0 (the default) = the oracle's output */
extern unsigned rn_n2w_fixes;
/* RN_FIX_* (QUIRKS.md, R…) used by the rn passes; 0 (the default) = the oracle's output */
extern unsigned long long rn_fixes;
#define RN_FIX_ROMAN_RANGE_NOUN 0x1u   /* R5 */
#define RN_FIX_TIME_NO_COMMA 0x2u      /* R6 */
#define RN_FIX_SECONDS_FEMN 0x4u       /* R7 */
#define RN_FIX_TIME_GENT_FEMN 0x8u     /* R8 */
#define RN_FIX_TIME_GENT_ZERO 0x10u    /* R9 */
#define RN_FIX_DATE_PREP_CASE 0x20u    /* R10 */
#define RN_FIX_COUNTED_ONE 0x40u       /* R11 */
#define RN_FIX_SO 0x80u                /* R4, rn_run_so at the end */
#define RN_FIX_YEAR_HIGH 0x100u        /* R12 */
#define RN_FIX_YEAR_LIST_DOT 0x200u    /* R13 */
#define RN_FIX_YEAR_GLUED 0x400u       /* R14 */
#define RN_FIX_YEAR_RANGE_WORD 0x800u  /* R15 */
#define RN_FIX_YEAR_PAREN 0x1000u      /* R16 */
#define RN_FIX_NUM_RANGE_DASH 0x2000u  /* R17 */
#define RN_FIX_YEAR_BARE_AGREE 0x4000u /* R19 */
#define RN_FIX_FRAC_STALE_TEXT 0x8000u /* R20 */
#define RN_FIX_ABBR_GG 0x10000u        /* R18, "гг. депутаты" */
#define RN_FIX_GEO_RIVER 0x20000u      /* R21, "р. Волга" */
#define RN_FIX_GEO_MOTION 0x40000u     /* R22, "ездил в г. Тверь" */
#define RN_FIX_ABBR_MIXED 0x80000u     /* R23, "СПбГУ" */
#define RN_FIX_ABBR_MORE 0x100000u     /* R24, "проф.", "т. н.", "в т. ч.", "ок.", "ж. д." */
#define RN_FIX_ABBR_SENT_CAP 0x200000u /* R25, "Ок. 5 тысяч" → "Около пяти тысяч" */
#define RN_FIX_TECH_NUM 0x400000u      /* R27, "с GNOME 50", "Python 3.10" (rn-tech.c) */
#define RN_FIX_NO_SIGN 0x800000u       /* R28, "No 5" → "№ 5" */
#define RN_FIX_DIV_SLASH 0x1000000u    /* R29, "10 / 2" → "10 делить на 2" */
#define RN_FIX_LAT_WORDS 0x2000000u    /* R30, "Linux" → "линукс" (rn_tech_word) */
#define RN_FIX_ACRONYMS 0x4000000u     /* R31, "ООН" → "оон", "ГИБДД" → "гэ ии бэ дэ дэ" */
#define RN_FIX_PAGE_CARD 0x8000000u    /* R32, "см. стр. 5" → "смотри страницу пять" */
#define RN_FIX_NO_SCHEME 0x10000000u   /* R33, "https://a.ru" → "a.ru" */
#define RN_FIX_PAUCAL_NOUN 0x20000000u /* R34, "цена 2 доллара" → "два доллара" */
#define RN_FIX_URL_READ 0x100000000ull   /* R46, unknown words of an address are spelled */
#define RN_FIX_LAT_G2P 0x200000000ull    /* R47, unknown English words as espeak-ng says them */
#define RN_FIX_LAT_SURNAME 0x400000000ull /* R48, "Ivanov" → "иванов" */
#define RN_FIX_LAT_ING 0x800000000ull    /* R49, "-ing" → "-инг" */
#define RN_FIX_LAT_CAMEL 0x1000000000ull /* R50, "RUAccent" → "RU" spelled, "Accent" */
#define RN_FIX_POWER 0x2000000000ull    /* R52, "10⁶" → "в шестой степени", "x²" */
#define RN_FIX_VITAMIN 0x4000000000ull  /* R54, "витамин С" → "витамин цэ" */
#define RN_FIX_TEXTS 0x8000000000ull   /* R55, readings found wrong in articles (rn-fixes.c) */
#define RN_FIX_MONEY_PRICE 0x20000000000ull /* R68, "Цена $100" → "сто долларов" */
#define RN_FIX_ERA_INITIALS 0x40000000000ull /* R69, "Н. Э. Бауман" is not the era */
#define RN_FIX_NEWTON_METRE 0x80000000000ull /* R70, "210 Нм" are not nanometres */
#define RN_FIX_ABBR_DICT 0x100000000000ull /* R71, "АМН" → "аэм+эн", "ГУП" → "гуп" */
#define RN_FIX_FILES 0x200000000000ull  /* R72, ".apk", "en_US" by the letters, "ru" as "ру" */
#define RN_FIX_LAT_SES 0x400000000000ull /* R73, "prices" → "прайсэс", a hard "с" */
#define RN_FIX_TEXTS74 0x800000000000ull /* R74, years, designations and Latin abbreviations
                                            * of encyclopedia texts; domain names as words */
#define RN_FIX_DOT_NAMES 0x1000000000000ull /* R75, "build.profile" → "билд точка профайл" */
#define RN_FIX_RUST_ATTR 0x2000000000000ull /* R76, "#[optimize(size)]": the words only */
#define RN_FIX_LAT_SHORT_O 0x4000000000000ull /* R77, "box" → "бокс", the "o" as written */
#define RN_FIX_LAT_CAPS 0x8000000000000ull /* R78, "VDI, VHD", "OVF/OVA" read by letters */
#define RN_FIX_DESIGNATIONS 0x10000000000000ull /* R79, "12М" → "эм", "пр. 445Н" → "проекта" */
#define RN_FIX_UNIT_RANGE 0x20000000000000ull /* R80, "94-704 мл" → "от … до …" */
#define RN_FIX_SCIENCES 0x40000000000000ull /* R81, "Р450", "CYP2D6", "S-флуоксетин" */
#define RN_FIX_ZERO_WHOLE 0x80000000000000ull /* R82, "около 0,8" → "ноля целых…" */
#define RN_FIX_WIKI_NAMES 0x100000000000000ull /* R83, designations, abbreviations, words */
#define RN_FIX_WIKI_GRAMMAR 0x200000000000000ull /* R84, case and gender of numerals */
#define RN_FIX_NIGHT 0x400000000000000ull /* R85, ordinals, results, abbreviations */
#define RN_FIX_LIST_CASE 0x800000000000000ull /* R86, "…амина и др." → "и других" */
#define RN_FIX_PILOT 0x1000000000000000ull /* R87, years without "год", lists of films */
#define RN_FIX_PHARM 0x2000000000000000ull /* R88, "фармакол. группа" → "фармакологическая" */
#define RN_FIX_DATE_NOMN 0x40000000u   /* R3, "Сегодня 23 ноября." → "двадцать третье" */
#define RN_FIX_ABBR_READ 0x80000000u   /* R35, "ГИБДД" → "гибэдэд+э", "Гашек Я." → "Гашек, йа" */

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
