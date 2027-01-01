/* latinization.py apply_latinization with the tts() options (backend "ipa"): Latin letter
 * labels by name, then every Latin token through eng_to_ipa's CMU transcription
 * (rn_lat_open loads the word → IPA table made by gen-ipa.py) and _ipa_to_russian; words
 * not in CMU through the bundled latinization_rules.dic (rn-dic.c). */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rn-dic.h"
#include "rn-lat.h"
#include "rn-morph.h"
#include "rn-num.h"
#include "rn-nx.h"
#include "rn.h"
#include "rn-pass.h"
#include "rn-pat.h"
#include "rn-pystr.h"
#include "rn-tables.h"
#include "rn-util.h"
#include "rn-latdic.h"

#define LAT(id) rn_pat(RN_LATINIZATION_##id)

extern int rn_letter_double;
int rn_lat_stress = 0;   /* enable_latinization_stress_marks */

/* ---- the IPA table ---- */

static char *ipa_buf;
static const char **ipa_line;   /* "word\tipa" lines, sorted */
static size_t ipa_n;

void rn_lat_close(void)
{
	free(ipa_buf);
	free(ipa_line);
	ipa_buf = NULL;
	ipa_line = NULL;
	ipa_n = 0;
}

int rn_lat_open(const char *path, const char **err)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		*err = "cannot open";
		return -1;
	}
	char *buf = NULL;
	size_t n = 0, cap = 0, k;
	char tmp[65536];
	while ((k = fread(tmp, 1, sizeof tmp, f)) > 0) {
		if (n + k + 1 > cap) {
			cap = (n + k + 1) * 2;
			char *p = realloc(buf, cap);
			if (!p) {
				free(buf);
				fclose(f);
				*err = "out of memory";
				return -1;
			}
			buf = p;
		}
		memcpy(buf + n, tmp, k);
		n += k;
	}
	int bad = ferror(f);
	fclose(f);
	if (bad || !buf) {
		free(buf);
		*err = bad ? "read error" : "empty";
		return -1;
	}
	buf[n] = 0;
	size_t lines = 0;
	for (size_t i = 0; i < n; i++)
		lines += buf[i] == '\n';
	const char **idx = malloc((lines + 1) * sizeof *idx);
	if (!idx) {
		free(buf);
		*err = "out of memory";
		return -1;
	}
	size_t m = 0;
	for (char *p = buf; *p;) {
		char *e = strchr(p, '\n');
		if (e)
			*e = 0;
		if (*p != '#' && strchr(p, '\t')) {
			if (m && strcmp(idx[m - 1], p) >= 0) {
				free(idx);
				free(buf);
				*err = "not sorted";
				return -1;
			}
			idx[m++] = p;
		}
		if (!e)
			break;
		p = e + 1;
	}
	rn_lat_close();
	ipa_buf = buf;
	ipa_line = idx;
	ipa_n = m;
	return 0;
}

/* the IPA of an ASCII word, or NULL (not in CMU) */
static const char *ipa_get(const char *w)
{
	size_t lo = 0, hi = ipa_n, wl = strlen(w);
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		const char *l = ipa_line[mid];
		int c = strncmp(l, w, wl);
		if (!c)
			c = l[wl] == '\t' ? 0 : 1;   /* the line's word is longer */
		if (!c)
			return l + wl + 1;
		if (c < 0)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

/* eng_to_ipa.convert(word) for a token word ([a-z][a-z'-]*): the IPA with the stripped
 * trailing "'"/"-" put back, appended to out; 0 when the word is unknown (eng_to_ipa marks
 * it with "*"), 1 found, -1 error */
static int convert(const uint32_t *w, size_t n, rn_str *out)
{
	size_t e = n;
	while (e && (w[e - 1] == '\'' || w[e - 1] == '-'))
		e--;
	char *a = malloc(e + 1);
	if (!a)
		return -1;
	for (size_t i = 0; i < e; i++)
		a[i] = (char)w[i];
	a[e] = 0;
	const char *ipa = e ? ipa_get(a) : NULL;
	free(a);
	if (!ipa)
		return 0;
	const char *t = strchr(ipa, '\n');
	size_t len = t ? (size_t)(t - ipa) : strlen(ipa);
	char *z = malloc(len + 1);
	if (!z)
		return -1;
	memcpy(z, ipa, len);
	z[len] = 0;
	int r = rn_str_utf8(out, z) < 0 || rn_str_put(out, w + e, n - e) < 0 ? -1 : 1;
	free(z);
	return r;
}

/* ---- _ipa_to_russian ---- */

static const char32_t *const IPA_MAP[][2] = {
	{U"wɝr", U"вор"}, {U"wɜːr", U"вор"}, {U"wɚr", U"вор"}, {U"wɝ", U"вор"},
	{U"wɜː", U"вор"}, {U"wɜ", U"вор"},   {U"wɚ", U"вор"},  {U"ʧ", U"ч"},
	{U"ʤ", U"дж"},   {U"tʃ", U"ч"},     {U"dʒ", U"дж"},   {U"aɪ", U"ай"},
	{U"eɪ", U"ей"},  {U"ɔɪ", U"ой"},    {U"aʊ", U"ау"},   {U"oʊ", U"оу"},
	{U"əʊ", U"оу"},  {U"ju", U"ю"},     {U"jʊ", U"ю"},    {U"ɪə", U"иэ"},
	{U"eə", U"эа"},  {U"ʊə", U"уэ"},    {U"ɝr", U"эр"},   {U"ɝ", U"эр"},
	{U"ɜːr", U"эр"}, {U"ɜː", U"эр"},    {U"ɚ", U"эр"},    {U"ɾ", U"т"},
	{U"ŋ", U"н"},    {U"ʃ", U"ш"},      {U"ʒ", U"ж"},     {U"θ", U"с"},
	{U"ð", U"з"},    {U"ə", U"э"},      {U"ɜ", U"э"},     {U"e", U"е"},
	{U"æ", U"э"},    {U"ɪ", U"и"},      {U"ɛ", U"э"},     {U"i", U"и"},
	{U"ɒ", U"о"},    {U"ɔ", U"о"},      {U"ʊ", U"у"},     {U"u", U"у"},
	{U"ʌ", U"а"},    {U"a", U"а"},      {U"ɑ", U"а"},     {U"p", U"п"},
	{U"b", U"б"},    {U"t", U"т"},      {U"d", U"д"},     {U"k", U"к"},
	{U"g", U"г"},    {U"f", U"ф"},      {U"v", U"в"},     {U"s", U"с"},
	{U"z", U"з"},    {U"h", U"х"},      {U"m", U"м"},     {U"n", U"н"},
	{U"l", U"л"},    {U"r", U"р"},      {U"j", U"й"},     {U"w", U"в"},
	{U"ʔ", U"т"},    {U"ˌ", U""},
};

static const char32_t *const LONG_VOWELS[][2] = {
	{U"iː", U"ii"}, {U"uː", U"uu"}, {U"ɑː", U"aa"}, {U"ɔː", U"oo"},
};

#define STRESS 0x2C8u   /* ˈ */

static int one_word(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	const uint32_t *s = m->s + m->start[0];
	size_t n = m->end[0] - m->start[0], i = 0;
	while (i < n && s[i] != STRESS)
		i++;
	if (i == n)
		return rn_str_put(out, s, n);
	if (rn_str_put(out, s, i) < 0 || rn_str_putc(out, '+') < 0)
		return -1;
	for (i++; i < n; i++)
		if (s[i] != STRESS && rn_str_putc(out, s[i]) < 0)
			return -1;
	return 0;
}

/* _ipa_to_russian(t) in place */
static int ipa_to_russian(rn_str *t)
{
	if (rn_py_rereplace(t, RN_U("ˌ"), RN_U("")) < 0)
		return -1;
	for (size_t i = 0; i < sizeof LONG_VOWELS / sizeof *LONG_VOWELS; i++)
		if (rn_py_rereplace(t, (const uint32_t *)LONG_VOWELS[i][0],
		                    (const uint32_t *)LONG_VOWELS[i][1]) < 0)
			return -1;
	for (size_t i = 0; i < sizeof IPA_MAP / sizeof *IPA_MAP; i++)
		if (rn_py_rereplace(t, (const uint32_t *)IPA_MAP[i][0], (const uint32_t *)IPA_MAP[i][1]) < 0)
			return -1;
	if (rn_py_rereplace(t, RN_U("ː"), RN_U("")) < 0)
		return -1;
	/* move_stress_marker_ru */
	int pending = 0;
	rn_str r = {0};
	for (size_t i = 0; i < t->n; i++) {
		uint32_t c = t->s[i];
		if (c == STRESS) {
			pending = 1;
			continue;
		}
		if (pending) {
			const uint32_t *v = RN_U("аеёиоуыэюя");
			while (*v && *v != c)
				v++;
			if (*v) {
				if (rn_str_putc(&r, STRESS) < 0)
					goto oom;
				pending = 0;
			}
		}
		if (rn_str_putc(&r, c) < 0)
			goto oom;
	}
	t->n = 0;
	if (rn_str_put(t, r.s ? r.s : RN_U(""), r.n) < 0)
		goto oom;
	rn_str_free(&r);
	if (!rn_lat_stress)
		return rn_py_rereplace(t, (const uint32_t *)U"ˈ", RN_U(""));
	/* _single_stress_per_word */
	if (rn_resub(LAT(WORD_WITH_STRESS_RE), t, one_word, NULL) < 0)
		return -1;
	return rn_py_rereplace(t, (const uint32_t *)U"ˈ", RN_U("+"));
oom:
	rn_str_free(&r);
	return -1;
}

/* ---- the dictionary fallback ---- */

static rn_dic *lat_dic;
static pthread_once_t lat_once = PTHREAD_ONCE_INIT;

static void lat_dic_init(void)
{
	char err[300];
	lat_dic = rn_dic_parse(RN_LATIN_DIC, sizeof RN_LATIN_DIC - 1, err, sizeof err);
	if (!lat_dic)
		fprintf(stderr, "latinization_rules.dic: %s\n", err);
}

/* _resolve_unknown_latin_fallback(word) in place: up to six passes of the rules */
static int dic_fallback(rn_str *w)
{
	pthread_once(&lat_once, lat_dic_init);
	if (!lat_dic)
		return -1;
	rn_str prev = {0};
	int r = 0;
	for (int i = 0; i < 6 && !r; i++) {
		if (rn_str_copy(&prev, w) < 0 || rn_dic_apply(lat_dic, w) < 0) {
			r = -1;
			break;
		}
		if (rn_str_eq(&prev, w))
			break;
	}
	rn_str_free(&prev);
	return r;
}

static int surname_letters(const uint32_t *w, size_t n, rn_str *ru);
static int known_surname(const rn_str *ru);

int rn_lat_known(const uint32_t *w, size_t n)
{
	char a[40];
	if (!ipa_line || !n || n >= sizeof a)
		return 0;
	for (size_t i = 0; i < n; i++) {
		if (w[i] >= 0x80)
			return 0;
		a[i] = (char)w[i];
	}
	a[n] = 0;
	if (ipa_get(a) != NULL)
		return 1;
	rn_str ru = {0};
	int yes = surname_letters(w, n, &ru) > 0 && known_surname(&ru);
	rn_str_free(&ru);
	return yes;
}

/* ---- apply_latinization ---- */

static int neighbour_letter(uint32_t c)
{
	return rn_is_ascii_alpha(c) || (c >= 0x410 && c <= 0x44F) || c == 0x401 || c == 0x451;
}

/* _reads_as_letter_label(text, start, end) */
static int reads_as_label(const uint32_t *s, size_t n, size_t start, size_t end)
{
	size_t a = start > 48 ? start - 48 : 0, b = end + 48 < n ? end + 48 : n;
	int have = 0;
	/* left[-1:]: the last word of s[a:start] */
	size_t i = start;
	while (i > a && !neighbour_letter(s[i - 1]))
		i--;
	if (i > a) {
		size_t j = i;
		while (j > a && neighbour_letter(s[j - 1]))
			j--;
		if (s[j] < 0x80)
			return 0;
		have = 1;
	}
	/* right[:1] */
	i = end;
	while (i < b && !neighbour_letter(s[i]))
		i++;
	if (i < b) {
		if (s[i] < 0x80)
			return 0;
		have = 1;
	}
	return have;
}

static int letter_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	const rn_re *p = LAT(ALPHANUMERIC_SUFFIX_LETTER_PATTERN);
	size_t n;
	const uint32_t *l = rn_group(m, rn_re_group(p, "letter"), &n);
	if (!l) {
		l = rn_group(m, rn_re_group(p, "label"), &n);
		if (!reads_as_label(m->s, m->n, m->start[0], m->end[0]))
			return rn_str_put(out, l, n);
	}
	const char *name = rn_letter_name(l[0], rn_letter_double);
	return name ? rn_str_utf8(out, name) : rn_str_put(out, l, n);
}

static rn_g2p_fn g2p;

void rn_set_g2p(rn_g2p_fn fn)
{
	g2p = fn;
}

/* R48: a Russian surname in Latin letters, letter for letter in Cyrillic (the stress stage
 * then finds it in the dictionaries).  0 not such a word, 1 written to ru, -1 out of memory. */
static int surname_letters(const uint32_t *w, size_t n, rn_str *ru)
{
	static const char *const END[] = {"ov", "ova", "ev", "eva", "enko", "chuk", "sky", "skiy", "skaya"};
	/* longest first */
	static const struct {
		const char *from;
		const char32_t *to;
	} MAP[] = {
		{"shch", U"щ"}, {"skiy", U"ский"}, {"sky", U"ский"}, {"tch", U"ч"}, {"iev", U"ьев"}, {"vyov", U"вьёв"},
		{"zh", U"ж"}, {"kh", U"х"}, {"ts", U"ц"}, {"ch", U"ч"}, {"sh", U"ш"}, {"ya", U"я"},
		{"yu", U"ю"}, {"yo", U"ё"}, {"ye", U"е"}, {"ai", U"ай"}, {"ei", U"ей"}, {"oi", U"ой"},
		{"ay", U"ай"}, {"ey", U"ей"}, {"oy", U"ой"}, {"a", U"а"}, {"b", U"б"}, {"c", U"к"},
		{"d", U"д"}, {"e", U"е"}, {"f", U"ф"}, {"g", U"г"}, {"h", U"х"}, {"i", U"и"},
		{"j", U"й"}, {"k", U"к"}, {"l", U"л"}, {"m", U"м"}, {"n", U"н"}, {"o", U"о"},
		{"p", U"п"}, {"q", U"к"}, {"r", U"р"}, {"s", U"с"}, {"t", U"т"}, {"u", U"у"},
		{"v", U"в"}, {"w", U"в"}, {"x", U"кс"}, {"y", U"ы"}, {"z", U"з"},
	};
	char a[41];
	if (!(rn_fixes & RN_FIX_LAT_SURNAME) || n >= sizeof a)
		return 0;
	for (size_t i = 0; i < n; i++) {
		if (w[i] < 'a' || w[i] > 'z')
			return 0;
		a[i] = (char)w[i];
	}
	a[n] = 0;
	int ours = 0;
	for (size_t i = 0; i < sizeof END / sizeof *END; i++) {
		size_t k = strlen(END[i]);
		ours |= n >= k + 2 && !strcmp(a + n - k, END[i]);
	}
	for (size_t i = 0; ours && i < n;) {
		size_t m = 0;
		while (m < sizeof MAP / sizeof *MAP && strncmp(a + i, MAP[m].from, strlen(MAP[m].from)))
			m++;
		if (m == sizeof MAP / sizeof *MAP)
			return 0;
		if (rn_str_put(ru, (const uint32_t *)MAP[m].to,
		               MAP[m].to[1] == 0 ? 1 : MAP[m].to[2] == 0 ? 2 : MAP[m].to[3] == 0 ? 3 : 4) < 0)
			return -1;
		i += strlen(MAP[m].from);
	}
	return ours;
}

/* the Russian dictionary has it as a surname */
static int known_surname(const rn_str *ru)
{
	cmorphy3_arena *a = cmorphy3_arena_new();
	cmorphy3_form *f = NULL;
	int yes = 0;
	if (a && rn_word_is_known(ru->s, ru->n)) {
		int k = rn_parse(a, ru->s, ru->n, &f);
		for (int i = 0; i < k; i++)
			yes |= rn_tag_has(f[i].tag, "Surn") != 0;
	}
	cmorphy3_arena_free(a);
	return yes;
}

/* R47 (the user's choice, 2026-12-22): a word the table lacks is read as espeak-ng says it.
 * 1 and appended to out, 0 not ours, -1 out of memory. */
static int guess_reading(const rn_str *w, rn_str *out)
{
	/* espeak symbols that _ipa_to_russian does not have; θ is "т" ("тандерберд") */
	static const char32_t *const ESPEAK[][2] = {
		{U"ɐ", U"a"}, {U"ᵻ", U"ɪ"}, {U"ɹ", U"r"}, {U"ɡ", U"g"}, {U"ɫ", U"l"}, {U"o", U"ɔ"},
		{U"x", U"h"}, {U"θ", U"t"}, {U"\u200d", U""}, {U"\u02d0", U""}, {U"\u0329", U""}, {U"\u0303", U""},
	};
	char a[41], ipa[256];
	if (!g2p || !(rn_fixes & RN_FIX_LAT_G2P) || w->n < 3 || w->n >= sizeof a)
		return 0;
	for (size_t i = 0; i < w->n; i++) {
		if (w->s[i] < 'a' || w->s[i] > 'z')
			return 0;
		a[i] = (char)w->s[i];
	}
	a[w->n] = 0;
	if (g2p(a, ipa, sizeof ipa) < 0 || !*ipa)
		return 0;
	rn_str t = {0};
	int r = rn_str_utf8(&t, ipa) < 0 ? -1 : 0;
	for (size_t i = 0; r == 0 && i < sizeof ESPEAK / sizeof *ESPEAK; i++)
		if (rn_py_rereplace(&t, (const uint32_t *)ESPEAK[i][0], (const uint32_t *)ESPEAK[i][1]) < 0)
			r = -1;
	/* ipa_to_russian() drops the stress unless asked: keep it here */
	int vowels = 0;
	rn_str u = {0};
	for (size_t i = 0; r == 0 && i < t.n; i++)
		if (rn_str_putc(&u, t.s[i] == STRESS ? '\'' : t.s[i]) < 0)
			r = -1;
	if (r == 0 && ipa_to_russian(&u) < 0)
		r = -1;
	for (size_t i = 0; r == 0 && i < u.n; i++)
		for (const uint32_t *v = RN_U("аеёиоуыэюя"); *v; v++)
			vowels += u.s[i] == *v;
	/* "'" stands before the syllable: the mark goes before its vowel, in words of two or more */
	int pending = 0;
	for (size_t i = 0; r == 0 && i < u.n; i++) {
		uint32_t c = u.s[i];
		int vowel = 0;
		for (const uint32_t *v = RN_U("аеёиоуыэюя"); *v; v++)
			vowel |= c == *v;
		if (c == '\'') {
			pending = 1;
			continue;
		}
		if (pending && vowel) {
			if (vowels > 1 && rn_str_putc(out, '+') < 0)
				r = -1;
			pending = 0;
		}
		/* only Russian letters and spaces may come out */
		if (r == 0 && (c == ' ' || (c >= 0x430 && c <= 0x44F) || c == 0x451) &&
		    rn_str_putc(out, c) < 0)
			r = -1;
	}
	rn_str_free(&u);
	rn_str_free(&t);
	return r < 0 ? -1 : 1;
}

/* R77: the letters of a word as runs of vowels and consonants; the run number k of the
 * vowels, counted from 0, or from the end when k < 0: is it a lone "o" (1), has it an "a"
 * (-1), else 0 */
static int vowel_run(const uint32_t *w, size_t n, long k)
{
	size_t at[40], len[40], runs = 0;
	for (size_t i = 0; i < n;) {
		size_t e = i;
		while (e < n && w[e] < 0x80 && strchr("aeiouy", (int)w[e]) &&
		       !(w[e] == 'y' && !e && n > 1 && w[1] < 0x80 && strchr("aeiou", (int)w[1])))
			e++;
		if (e > i && runs < 40) {
			at[runs] = i;
			len[runs++] = e - i;
		}
		i = e > i ? e : i + 1;
	}
	if (k < 0)
		k += (long)runs;
	if (k < 0 || k >= (long)runs)
		return 0;
	for (size_t i = 0; i < len[k]; i++)
		if (w[at[k] + i] == 'a')
			return -1;
	return len[k] == 1 && w[at[k]] == 'o';
}

/* R77: CMU writes the short "o" as ɑ, "box" → "бакс"; Russian keeps the letter.  The ɑ
 * that stands for an "o" becomes ɒ; before "r" it stays ("car", "carbon"). */
static void short_o(const rn_str *w, rn_str *ipa)
{
	static const char32_t VOWELS[] = U"aeiouæɑɔɛɪʊʌəɝɚɜ";
	size_t at[40], nuclei = 0;
	for (size_t i = 0; i < ipa->n && nuclei < 40; i++) {
		if (!nx_inset(ipa->s[i], VOWELS))
			continue;
		at[nuclei++] = i;
		uint32_t c = ipa->s[i], d = i + 1 < ipa->n ? ipa->s[i + 1] : 0;
		if ((d == U'ɪ' && (c == 'a' || c == 'e' || c == U'ɔ')) || (d == U'ʊ' && (c == 'a' || c == 'o')))
			i++;
	}
	for (size_t k = 0; k < nuclei; k++) {
		size_t i = at[k], next = i + 1;
		if (ipa->s[i] != U'ɑ')
			continue;
		while (next < ipa->n && (ipa->s[next] == U'ˈ' || ipa->s[next] == U'ˌ'))
			next++;
		if (next < ipa->n && ipa->s[next] == 'r')
			continue;
		int from_start = vowel_run(w->s, w->n, (long)k);
		int from_end = vowel_run(w->s, w->n, (long)k - (long)nuclei);
		if (from_start >= 0 && from_end >= 0 && from_start + from_end > 0)
			ipa->s[i] = U'ɒ';
	}
}

/* the reading of one lowered token ("’" already "'") */
static int english_reading(const rn_str *w, rn_str *out)
{
	rn_str t = {0};
	int k = convert(w->s, w->n, &t);
	/* R83: a possessive the table lacks is its stem and the ending: "Columb's" */
	if (k == 0 && (rn_fixes & RN_FIX_WIKI_NAMES) && w->n > 3 && w->s[w->n - 2] == '\'' &&
	    w->s[w->n - 1] == 's') {
		rn_str_free(&t);
		rn_str stem = *w;
		stem.n -= 2;
		if (english_reading(&stem, out) < 0)
			return -1;
		uint32_t last = out->n ? out->s[out->n - 1] : 0;
		const uint32_t *end = RN_U("з");
		if (last == U'п' || last == U'т' || last == U'к' || last == U'ф')
			end = RN_U("с");
		else if (last == U'с' || last == U'з' || last == U'ш' || last == U'ж' || last == U'ч')
			end = RN_U("из");
		return rn_puts(out, end) < 0 ? -1 : 0;
	}
	if (k == 0) {
		/* elision ("d'orge"): retry without the apostrophes, then the dictionary */
		rn_str fused = {0};
		for (size_t i = 0; i < w->n && k >= 0; i++)
			if (w->s[i] != '\'' && rn_str_putc(&fused, w->s[i]) < 0)
				k = -1;
		if (k == 0 && fused.n != w->n)
			k = convert(fused.s, fused.n, &t);
		if (k == 0) {
			rn_guess("latin", w->s, w->n);
			int g = guess_reading(w, out);
			if (g) {
				rn_str_free(&fused);
				rn_str_free(&t);
				return g < 0 ? -1 : 0;
			}
			if (!fused.s && rn_str_put(&fused, RN_U(""), 0) < 0)
				k = -1;
			else if (dic_fallback(&fused) < 0 || rn_str_put(out, fused.s, fused.n) < 0)
				k = -1;
			rn_str_free(&fused);
			rn_str_free(&t);
			return k < 0 ? -1 : 0;
		}
		rn_str_free(&fused);
	}
	if (k > 0 && (rn_fixes & RN_FIX_LAT_SHORT_O))
		short_o(w, &t);
	if (k < 0 || ipa_to_russian(&t) < 0 || rn_str_put(out, t.s, t.n) < 0) {
		rn_str_free(&t);
		return -1;
	}
	rn_str_free(&t);
	return 0;
}

/* R48: a surname the Russian dictionary knows, or one the English table lacks, is read in
 * Russian; R49: "-ing" keeps its "г" */
static int word_reading(const rn_str *w, int capital, rn_str *out)
{
	rn_str ru = {0};
	int s = surname_letters(w->s, w->n, &ru);
	if (s > 0 && !known_surname(&ru)) {
		rn_str t = {0};
		int k = convert(w->s, w->n, &t);
		s = k < 0 ? -1 : k == 0;
		rn_str_free(&t);
	}
	/* a surname keeps its capital: the stress stage reads "петрова" and "Петрова" apart */
	if (s > 0 && capital && ru.s[0] >= 0x430 && ru.s[0] <= 0x44F)
		ru.s[0] -= 0x20;
	int r = s < 0 ? -1 : s > 0 ? rn_str_put(out, ru.s, ru.n) : 0;
	rn_str_free(&ru);
	if (s)
		return r < 0 ? -1 : 0;
	if (english_reading(w, out) < 0)
		return -1;
	size_t n = w->n, m = out->n;
	/* R73: the ending of "-ses" and "-ces" is hard, as in "releases"; "analyses" and
	 * "theses" have a long vowel and stay */
	if ((rn_fixes & RN_FIX_LAT_SES) && n > 3 && w->s[n - 1] == 's' && w->s[n - 2] == 'e' &&
	    (w->s[n - 3] == 's' || w->s[n - 3] == 'c') && !(n > 4 && w->s[n - 4] == 'y') &&
	    !(n > 5 && w->s[n - 4] == 'e' && w->s[n - 5] == 'h') && m >= 3) {
		uint32_t *t = out->s + m - 3;
		if ((t[0] == 0x441 || t[0] == 0x437) && (t[1] == 0x438 || t[1] == 0x44D) &&   /* с з, и э */
		    (t[2] == 0x437 || t[2] == 0x441)) {                                       /* з с */
			t[1] = 0x44D;
			t[2] = 0x441;
		}
	}
	int plural = n > 4 && w->s[n - 1] == 's';
	size_t e = n - plural;
	if ((rn_fixes & RN_FIX_LAT_ING) && e > 3 && w->s[e - 3] == 'i' && w->s[e - 2] == 'n' && w->s[e - 1] == 'g') {
		size_t at = m - (plural && m && (out->s[m - 1] == 0x437 || out->s[m - 1] == 0x441));   /* з, с */
		if (at >= 2 && out->s[at - 1] == 0x43D && out->s[at - 2] == 0x438) {   /* "ин" */
			uint32_t last = at < m ? out->s[m - 1] : 0;
			out->n = at;
			if (rn_str_putc(out, 0x433) < 0 || (last && rn_str_putc(out, last) < 0))
				return -1;
		}
	}
	return 0;
}

/* a lowered copy of a part of a token, to look it up and read it */
static int lowered(const uint32_t *s, size_t n, rn_str *w)
{
	w->n = 0;
	for (size_t i = 0; i < n; i++)
		if (rn_str_putc(w, s[i] | 0x20) < 0)
			return -1;
	return 0;
}

/* R50: a word in CamelCase that no table has is read part by part: "RUAccent" is "RU" spelled
 * and "Accent". A part begins at a capital after a small letter, or at a capital with two
 * small letters after it in a run of capitals ("APIs" stays whole). Short or vowelless
 * capitals and lone letters are spelled; every other part must be a known word.
 * 1 appended to out, 0 not such a word, -1 out of memory. */
static int camel_reading(const uint32_t *s, size_t n, rn_str *out)
{
	enum { PARTS = 6 };
	size_t cut[PARTS + 1], parts = 1;
	int spell[PARTS], r = 1;
	if (!(rn_fixes & RN_FIX_LAT_CAMEL) || n < 3 || n >= 40)
		return 0;
	for (size_t i = 0; i < n; i++)
		if (!rn_is_ascii_alpha(s[i]))
			return 0;
	cut[0] = 0;
	for (size_t i = 1; i < n; i++) {
		if (s[i] > 'Z')
			continue;
		if (s[i - 1] > 'Z' || (i + 2 < n && s[i + 1] > 'Z' && s[i + 2] > 'Z')) {
			if (parts == PARTS)
				return 0;
			cut[parts++] = i;
		}
	}
	if (parts < 2)
		return 0;
	cut[parts] = n;
	rn_str w = {0};
	for (size_t k = 0; k < parts && r == 1; k++) {
		size_t a = cut[k], len = cut[k + 1] - a;
		int small = 0, vowel = 0;
		for (size_t i = 0; i < len; i++) {
			small |= s[a + i] > 'Z';
			vowel |= strchr("aeiouy", (int)(s[a + i] | 0x20)) != NULL;
		}
		if (lowered(s + a, len, &w) < 0) {
			r = -1;
			break;
		}
		int known = rn_tech_word(w.s, w.n) != NULL || rn_lat_known(w.s, w.n);
		spell[k] = len == 1 || (!small && (len <= 3 || !vowel || !known));
		if (!spell[k] && !known)
			r = 0;
	}
	for (size_t k = 0; k < parts && r == 1; k++) {
		size_t a = cut[k], len = cut[k + 1] - a;
		if (k && rn_str_putc(out, ' ') < 0)
			r = -1;
		if (spell[k]) {
			for (size_t i = 0; i < len && r == 1; i++) {
				const char *name = rn_letter_name(s[a + i] | 0x20, 0);
				if ((i && rn_str_putc(out, ' ') < 0) || (name && rn_str_utf8(out, name) < 0))
					r = -1;
			}
			continue;
		}
		if (r == 1 && lowered(s + a, len, &w) < 0)
			r = -1;
		const uint32_t *own = r == 1 ? rn_tech_word(w.s, w.n) : NULL;
		if (r == 1 && (own ? rn_puts(out, own) : word_reading(&w, 0, out)) < 0)
			r = -1;
	}
	rn_str_free(&w);
	return r;
}

static int word_token(const uint32_t *s, size_t n, rn_str *out)
{
	rn_str w = {0};
	int r = rn_py_lower(s, n, &w);
	for (size_t i = 0; i < w.n; i++)
		if (w.s[i] == 0x2019)
			w.s[i] = '\'';
	const uint32_t *own = r >= 0 ? rn_tech_word(w.s, w.n) : NULL;   /* R30 */
	int camel = 0;
	if (r >= 0 && !own && !rn_lat_known(w.s, w.n))
		camel = camel_reading(s, n, out);   /* R50 */
	if (own)
		r = rn_puts(out, own);
	else if (camel)
		r = camel < 0 ? -1 : 0;
	else if (r >= 0)
		r = word_reading(&w, s[0] >= 'A' && s[0] <= 'Z', out);
	rn_str_free(&w);
	return r;
}

static int has_hyphen(const uint32_t *s, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (s[i] == '-')
			return 1;
	return 0;
}

/* 1: the word is in our table or in CMU, 0: not, -1: no memory */
static int known_word(const uint32_t *s, size_t n)
{
	rn_str w = {0};
	int r = !n ? 0 : rn_py_lower(s, n, &w) < 0 ? -1 :
		rn_tech_word(w.s, w.n) != NULL || rn_lat_known(w.s, w.n);
	rn_str_free(&w);
	return r;
}

/* R30: a hyphen does not hide a word of the table: "Rust-программ" is "раст-программ",
 * and "Rust-based", unknown as a whole, is read by its parts. Short parts alone do not
 * split: "Ji-hye" and "Kang-ho" are names, not two English words. */
static int token_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	const uint32_t *s = m->s + m->start[0];
	size_t n = m->end[0] - m->start[0], e = n;
	if (!(rn_fixes & RN_FIX_LAT_WORDS))
		return word_token(s, n, out);
	while (e && s[e - 1] == '-')
		e--;
	int split = has_hyphen(s, e) ? !known_word(s, e) : 0;
	int ours = 0, short_part = 0;
	for (size_t i = 0; i <= e && split > 0;) {
		size_t k = i;
		while (k < e && s[k] != '-')
			k++;
		split = known_word(s + i, k - i);
		rn_str w = {0};
		if (split > 0 && rn_py_lower(s + i, k - i, &w) < 0)
			split = -1;
		ours |= split > 0 && rn_tech_word(w.s, w.n) != NULL;
		rn_str_free(&w);
		short_part |= k - i < 4;
		i = k + 1;
	}
	if (split > 0 && !ours && short_part)
		split = 0;
	if (split < 0)
		return -1;
	for (size_t i = 0; i < e;) {
		size_t k = split ? i : e;
		while (k < e && s[k] != '-')
			k++;
		if ((i && rn_str_putc(out, '-') < 0) || word_token(s + i, k - i, out) < 0)
			return -1;
		i = k + 1;
	}
	return rn_str_put(out, s + e, n - e);
}

int rn_run_latinization(const rn_str *in, rn_str *out)
{
	size_t i = 0;
	while (i < in->n && !rn_is_ascii_alpha(in->s[i]))
		i++;
	if (i == in->n)
		return rn_str_put(out, in->s ? in->s : RN_U(""), in->n);
	if (!ipa_line)
		return -1;   /* rn_lat_open was not called */
	rn_str t = {0};
	int err = rn_sub(LAT(ALPHANUMERIC_SUFFIX_LETTER_PATTERN), in->s, in->n, letter_repl, NULL, 0,
	                 &t) < 0;
	if (!err && !t.s)
		err = rn_str_put(&t, RN_U(""), 0) < 0;
	if (!err)
		err = rn_sub(LAT(LATIN_TOKEN_PATTERN), t.s, t.n, token_repl, NULL, 0, out) < 0;
	rn_str_free(&t);
	return err ? -1 : 0;
}
