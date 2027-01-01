/* rn: Russian text normalization for TTS, the C port of ru_normalizr (NormalizeOptions.tts()).
 *
 * The data is loaded once per process and stays until rn_close(): the cmorphy3 dictionary
 * (mapped, shared between processes) and the English IPA table for Latin words. Calls are
 * serialized inside, so any thread may call rn_normalize().
 */
#ifndef RN_H
#define RN_H

#include <stddef.h>

/* RN_FIX_* / N2W_FIX_* masks: what rn_open() takes for "all fixes" (QUIRKS.md); 0 gives the
 * output of ru_normalizr itself */
#define RN_FIXES_ALL 0xFFFFFFFFFFFFFFFFull
/* "DOI 10.1038/..." is said as "ди о ай" alone; leave the bit out to have the number read */
#define RN_FIX_DOI_SKIP 0x10000000000ull
#define RN_N2W_FIXES_ALL 0xFu

/* load the data (morph: cmorphy3-ru.bin, ipa: en-ipa.tsv) and compile the patterns; 0, or -1 with a message in err. Once loaded, later
 * calls only return 0 (the first fixes stay). */
int rn_open(const char *morph, const char *ipa, unsigned long long fixes, unsigned n2w_fixes, char *err,
            size_t errlen);
int rn_is_open(void);
/* the normalized text (malloc'd, NUL-terminated UTF-8), or NULL: not open, text not valid
 * UTF-8, out of memory, or a regex limit hit */
char *rn_normalize(const char *text, size_t len);
/* only the latinization stage, for the output of another normalizer: every Latin word and
 * letter left in the text in Cyrillic, the rest untouched. Same conditions as rn_normalize(). */
char *rn_latinize(const char *text, size_t len);
/* R47: how to pronounce an English word the IPA table lacks (espeak-ng style IPA into ipa,
 * 0 or -1). Without it, or when it fails, the letters are transliterated by rules. */
typedef int (*rn_g2p_fn)(const char *word, char *ipa, size_t len);
void rn_set_g2p(rn_g2p_fn fn);
/* marks of the weak places: called from inside rn_normalize() when a reading is a guess
 * rather than a rule or a dictionary entry. kind "case": no case rule matched the number,
 * nominative by default; "latin": a word the IPA table lacks, read by g2p or letter rules.
 * word: the token, UTF-8. A place may be reported more than once. The function runs under
 * rn's lock and must not call rn. NULL (the default) turns the marks off. */
typedef void (*rn_guess_fn)(const char *kind, const char *word, void *ctx);
void rn_set_guess(rn_guess_fn fn, void *ctx);
/* frees everything, for leak checkers at exit; rn_open() may not be called again */
void rn_close(void);

#endif
