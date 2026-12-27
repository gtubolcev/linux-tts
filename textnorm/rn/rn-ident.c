/* identifiers.py: letter suffixes, vehicle plates, phone numbers, labelled identifiers,
 * superscript footnotes, glued numbers */
#include <stdlib.h>
#include <string.h>

#include "rn-morph.h"
#include "rn-num.h"
#include "rn-nx.h"
#include "rn-pat.h"
#include "rn-ph.h"
#include "rn-pre.h"
#include "rn-pystr.h"
#include "rn-tables.h"
#include "rn-units.h"
#include "rn-util.h"

#define ID(id) rn_pat(RN_IDENTIFIERS_##id)

/* letter_vowel_mode of NormalizeOptions.tts() */
int rn_letter_double = 1;

static int put_g(const rn_match *m, const rn_re *re, const char *name, rn_str *out)
{
	size_t n;
	const uint32_t *s = rn_group(m, rn_re_group(re, name), &n);
	return rn_str_put(out, s, n);
}

static int put_whole(const rn_match *m, rn_str *out)
{
	return rn_str_put(out, m->s + m->start[0], m->end[0] - m->start[0]);
}

static const uint32_t *grp(const rn_match *m, const rn_re *re, const char *name, size_t *n)
{
	return rn_group(m, rn_re_group(re, name), n);
}

/* inflect_numeral_string(s, "nomn"): num2words(int(s), case="nominative"); s if it raises */
static int put_nomn(rn_str *out, const uint32_t *s, size_t n)
{
	char *num = n && n <= 4300 ? malloc(n + 1) : NULL;
	int r = 1;
	if (num && rn_int_str(s, n, num, n + 1) > 0)
		r = rn_put_cardinal_a(out, num);
	free(num);
	return r == 1 ? rn_str_put(out, s, n) : r;
}

/* ---- letter suffixes, plates, phones ---- */

static int letter_suffix_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	const rn_re *re = ID(IDENTIFIER_LETTER_SUFFIX_PATTERN);
	size_t n;
	uint32_t letter = *grp(m, re, "letter", &n);
	const char *name = rn_letter_name(letter, letter < 0x80 && rn_letter_double);
	if (!name)
		return put_whole(m, out);
	return put_g(m, re, "prefix", out) < 0 || put_g(m, re, "number", out) < 0 ||
	                       rn_str_putc(out, ' ') < 0 || rn_str_utf8(out, name) < 0
	               ? -1
	               : 0;
}

int rn_pre_normalize_identifier_letter_suffixes(const rn_str *in, rn_str *out)
{
	return rn_sub(ID(IDENTIFIER_LETTER_SUFFIX_PATTERN), in->s, in->n, letter_suffix_repl, NULL, 0,
	              out) < 0
	               ? -1
	               : 0;
}

static int plate_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	const rn_re *re = ID(VEHICLE_PLATE_PATTERN);
	size_t n;
	uint32_t letter = *grp(m, re, "leading", &n);
	const char *name = rn_letter_name(letter, letter < 0x80 && rn_letter_double);
	if (!name)
		return put_whole(m, out);
	return put_g(m, re, "prefix", out) < 0 || rn_str_utf8(out, name) < 0 ||
	                       rn_str_putc(out, ' ') < 0 || put_g(m, re, "number", out) < 0 ||
	                       rn_str_putc(out, ' ') < 0 || put_g(m, re, "series", out) < 0 ||
	                       rn_str_putc(out, ' ') < 0 || put_g(m, re, "region", out) < 0
	               ? -1
	               : 0;
}

int rn_pre_normalize_vehicle_registration_plates(const rn_str *in, rn_str *out)
{
	return rn_sub(ID(VEHICLE_PLATE_PATTERN), in->s, in->n, plate_repl, NULL, 0, out) < 0 ? -1 : 0;
}

static int phone_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	const rn_re *re = ID(PHONE_NUMBER_PATTERN);
	size_t pos = m->start[0], a = pos > 48 ? pos - 48 : 0;
	rn_match cm;
	int f = rn_search(ID(PHONE_CONTEXT_PATTERN), m->s + a, pos - a, 0, &cm);
	if (f < 0)
		return -1;
	if (!f)
		return put_whole(m, out);
	static const char *const G[] = {"country", "area", "first", "second", "third"};
	for (int i = 0; i < 5; i++)
		if ((i && rn_puts(out, RN_U(", ")) < 0) || put_g(m, re, G[i], out) < 0)
			return -1;
	return 0;
}

int rn_pre_normalize_phone_numbers(const rn_str *in, rn_str *out)
{
	return rn_sub(ID(PHONE_NUMBER_PATTERN), in->s, in->n, phone_repl, NULL, 0, out) < 0 ? -1 : 0;
}

/* ---- labelled identifiers ---- */

static int is_sep(uint32_t c)
{
	return c == '.' || c == '-' || c == ':';
}

/* _read_code_groups */
static int code_groups(rn_str *out, const uint32_t *s, size_t n)
{
	rn_str t = {0};
	int r = -1;
	size_t g = 0;   /* start of the digit group */
	int ing = 0;
	for (size_t i = 0; i <= n; i++) {
		if (i < n && rn_py_isdecimal(s[i])) {
			if (!ing)
				g = i;
			ing = 1;
			continue;
		}
		if (ing && put_nomn(&t, s + g, i - g) < 0)
			goto done;
		ing = 0;
		if (i == n)
			break;
		const uint32_t *rd = s[i] == '.' ? RN_U(" точка ") : s[i] == ':' ? RN_U(", ") : RN_U(" ");
		if (rn_puts(&t, rd) < 0)
			goto done;
	}
	size_t a, b;
	rn_py_strip(t.s ? t.s : RN_U(""), t.n, &a, &b);
	r = rn_str_put(out, t.s + a, b - a);
done:
	rn_str_free(&t);
	return r;
}

static int labelled_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	static const uint32_t *const DIGIT_LABELS[] = {RN_U("ИНН"), RN_U("ОГРНИП"), RN_U("ОГРН"),
	                                               RN_U("КПП"), RN_U("БИК"), RN_U("ОКПО")};
	const rn_re *re = ID(LABELLED_IDENTIFIER_PATTERN);
	size_t ln, cn, sn;
	const uint32_t *label = grp(m, re, "label", &ln);
	const uint32_t *code = grp(m, re, "code", &cn);
	const uint32_t *series = grp(m, re, "series", &sn);
	int digits = 0;
	for (size_t i = 0; i < sizeof DIGIT_LABELS / sizeof *DIGIT_LABELS; i++)
		if (rn_u32len(DIGIT_LABELS[i]) == ln && !memcmp(DIGIT_LABELS[i], label, ln * 4))
			digits = 1;
	rn_str reading = {0};
	int r = -1;
	if (digits) {
		int dec = 1;
		for (size_t i = 0; i < cn; i++)
			dec &= rn_py_isdecimal(code[i]);
		if (!dec || cn < 6) {
			r = put_whole(m, out);
			goto done;
		}
		for (size_t i = 0; i < cn; i++)
			if ((i && rn_str_putc(&reading, ' ') < 0) || put_nomn(&reading, code + i, 1) < 0)
				goto done;
	} else {
		int sep = 0;
		for (size_t i = 0; i < cn; i++)
			sep |= is_sep(code[i]);
		if (!sep) {
			r = put_whole(m, out);
			goto done;
		}
		if (code_groups(&reading, code, cn) < 0)
			goto done;
	}
	r = rn_str_put(out, label, ln) < 0 || rn_str_put(out, series, sn) < 0 ||
	                    rn_str_putc(out, ' ') < 0 || rn_str_put(out, reading.s, reading.n) < 0
	            ? -1
	            : 0;
done:
	rn_str_free(&reading);
	return r;
}

static int unit_token(const uint32_t *s, size_t n)
{
	return rn_unit_resolve(s, n) != NULL;
}

static int compact_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	const rn_re *re = ID(COMPACT_ALPHANUMERIC_CODE_PATTERN);
	size_t n;
	uint32_t letter = *grp(m, re, "letter", &n);
	if ((letter | 0x20) == 'x' || (letter | 0x20) == 'e')
		return put_whole(m, out);
	if (unit_token(m->s + m->start[0], m->end[0] - m->start[0]))
		return put_whole(m, out);
	const char *name = rn_letter_name(letter, rn_letter_double);
	if (!name)
		return put_whole(m, out);
	size_t hn, tn;
	const uint32_t *head = grp(m, re, "head", &hn), *tail = grp(m, re, "tail", &tn);
	return put_nomn(out, head, hn) < 0 || rn_str_putc(out, ' ') < 0 || rn_str_utf8(out, name) < 0 ||
	                       rn_str_putc(out, ' ') < 0 || put_nomn(out, tail, tn) < 0
	               ? -1
	               : 0;
}

int rn_pre_normalize_labelled_identifiers(const rn_str *in, rn_str *out)
{
	rn_str t = {0};
	int r = rn_sub(ID(LABELLED_IDENTIFIER_PATTERN), in->s, in->n, labelled_repl, NULL, 0, &t) < 0 ||
	                        rn_sub(ID(COMPACT_ALPHANUMERIC_CODE_PATTERN), t.s ? t.s : RN_U(""), t.n,
	                               compact_repl, NULL, 0, out) < 0
	                ? -1
	                : 0;
	rn_str_free(&t);
	return r;
}

/* ---- superscript footnotes ---- */

static int superscript_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *host = grp(m, ID(SUPERSCRIPT_FOOTNOTE_PATTERN), "host", &n);
	if (unit_token(host, n))
		return put_whole(m, out);
	return rn_str_put(out, host, n);
}

int rn_pre_drop_superscript_footnote_markers(const rn_str *in, rn_str *out)
{
	return rn_sub(ID(SUPERSCRIPT_FOOTNOTE_PATTERN), in->s, in->n, superscript_repl, NULL, 0, out) < 0
	               ? -1
	               : 0;
}

/* ---- powers (R52; rn has no such pass) ---- */

static int sup_digit(uint32_t c)
{
	if (c == 0x2070)
		return 0;
	if (c == 0xB9)
		return 1;
	if (c == 0xB2 || c == 0xB3)
		return c == 0xB2 ? 2 : 3;
	return c >= 0x2074 && c <= 0x2079 ? (int)(c - 0x2070) : -1;
}

static int is_latin(uint32_t c)
{
	return (c | 0x20) >= 'a' && (c | 0x20) <= 'z';
}

static int one_of(uint32_t c, const uint32_t *set)
{
	for (; *set; set++)
		if (*set == c)
			return 1;
	return 0;
}

struct power {
	size_t end;       /* after the exponent */
	char digits[16];  /* "" for ⁿ */
	int neg, caret;
};

static int power_at(const uint32_t *s, size_t n, size_t i, struct power *p)
{
	size_t j = i, k = 0;
	p->neg = 0;
	p->caret = 0;
	if (s[j] == 0x207F) {
		p->digits[0] = 0;
		p->end = j + 1;
		return 1;
	}
	if (s[j] == '^') {
		p->caret = 1;
		j++;
		if (j < n && (s[j] == '-' || s[j] == 0x2212)) {
			p->neg = 1;
			j++;
		}
		if (j < n && s[j] == 'n' && (j + 1 >= n || !rn_py_isalpha(s[j + 1]))) {
			p->digits[0] = 0;
			p->end = j + 1;
			return 1;
		}
		while (j < n && s[j] >= '0' && s[j] <= '9' && k + 1 < sizeof p->digits)
			p->digits[k++] = (char)s[j++];
	} else {
		if ((s[j] == 0x207A || s[j] == 0x207B) && j + 1 < n)
			p->neg = s[j++] == 0x207B;
		while (j < n && sup_digit(s[j]) >= 0 && k + 1 < sizeof p->digits)
			p->digits[k++] = (char)('0' + sup_digit(s[j++]));
	}
	p->digits[k] = 0;
	p->end = j;
	return k > 0;
}

/* " в квадрате", " в минус третьей степени"; 1 if the number cannot be read */
static int put_power(rn_str *out, const struct power *p)
{
	if (!p->digits[0])
		return rn_str_utf8(out, p->neg ? " в степени минус эн" : " в степени эн");
	if (!p->neg && !strcmp(p->digits, "2"))
		return rn_str_utf8(out, " в квадрате");
	if (!p->neg && !strcmp(p->digits, "3"))
		return rn_str_utf8(out, " в кубе");
	size_t before = out->n;
	if (rn_str_utf8(out, p->neg ? " в минус " : " в ") < 0)
		return -1;
	int r = rn_put_ordinal(out, p->digits, N2W_LOCT, N2W_FEMN, 0, 1);
	if (r) {
		out->n = before;
		return r;
	}
	return rn_str_utf8(out, " степени");
}

enum { P_KEEP, P_DROP, P_SAY };

/* is there a number before the unit at s[at], at most three words back ("5 тыс. км")? */
static int unit_of_number(const uint32_t *s, size_t at)
{
	for (int words = 0; at && words <= 2; words++) {
		while (at && (rn_py_isspace(s[at - 1]) || one_of(s[at - 1], RN_U("./·⋅"))))
			at--;
		if (!at || rn_py_decimal(s[at - 1]) >= 0)
			return at != 0;
		if (!rn_py_isalpha(s[at - 1]))
			return 0;
		while (at && rn_py_isalpha(s[at - 1]))
			at--;
	}
	return 0;
}

/* "10⁶ м": the unit after a said power of a number, "метров"; 0 if there is none */
static int power_unit(const uint32_t *s, size_t n, size_t at, rn_str *out, size_t *end)
{
	size_t a = at;
	while (a < n && (s[a] == ' ' || s[a] == 0xA0))
		a++;
	size_t b = a;
	while (b < n && rn_py_isalpha(s[b]))
		b++;
	size_t len = b - a;
	/* "с", "в", "к", "а", "г": more likely words than units here */
	if (!len || len > 3 || (len == 1 && one_of(s[a], RN_U("свкаг"))) || !unit_token(s + a, len))
		return 0;
	const rn_unit *u = rn_unit_resolve(s + a, len);
	if (!u)
		return 0;
	if (rn_str_putc(out, ' ') < 0)
		return -1;
	nx_render_unit(out, u, nx_gs("gent plur"), 0);
	*end = b;
	return 1;
}

/* what the exponent at s[at] is, by what stands before it */
static int power_kind(const uint32_t *s, size_t n, size_t at, const struct power *p)
{
	if (!at)
		return P_KEEP;
	uint32_t c = s[at - 1];
	if (rn_py_decimal(c) >= 0) {
		if (p->caret)
			return P_KEEP;          /* "10^6" is read by the math stage */
		if (!p->digits[0])
			return P_SAY;
		if (p->neg)
			return P_KEEP;          /* "10⁻³": SCIENTIFIC_EXPONENT_PATTERN */
		if (!strcmp(p->digits, "1"))
			return P_DROP;          /* a footnote mark */
		size_t a = at;
		long v = 0;
		while (a && rn_py_decimal(s[a - 1]) >= 0 && at - a < 5)
			a--;
		for (size_t i = a; i < at; i++)
			v = v * 10 + rn_py_decimal(s[i]);
		return at - a == 4 && v >= 1500 && v <= 2100 ? P_DROP : P_SAY;   /* a year */
	}
	if (rn_py_isalpha(c)) {
		size_t a = at;
		while (a && rn_py_isalpha(s[a - 1]))
			a--;
		size_t len = at - a;
		int latin = is_latin(c);
		if (p->caret)
			return latin && len == 1 ? P_SAY : P_KEEP;
		if (unit_token(s + a, len) && (len > 1 || !latin || unit_of_number(s, a))) {
			if (p->neg || !unit_of_number(s, a))
				return P_SAY;       /* "цена за м²": the unit passes want a number */
			return P_KEEP;          /* "5 м²" is read with the unit */
		}
		size_t roman = a;
		while (roman < at && one_of(s[roman], RN_U("IVXLC")))
			roman++;
		if (len > 1 && roman == at)
			return P_DROP;          /* "глава IV²" is a footnote mark */
		if (len == 1 || (latin && len == 2))
			return P_SAY;
		if (latin)   /* "sin²x"; a word with a footnote mark is left to the next pass */
			return p->end < n && (rn_py_isalpha(s[p->end]) || s[p->end] == '(') ? P_SAY : P_KEEP;
		return p->neg ? P_KEEP : P_DROP;
	}
	if (c == ')') {
		size_t a = at - 1;
		int depth = 0, math = 0;
		for (;; a--) {
			if (s[a] == ')')
				depth++;
			else if (s[a] == '(' && !--depth)
				break;
			else if (one_of(s[a], RN_U("+-−*·⋅×/=^")))
				math = 1;
			if (!a)
				return P_KEEP;
		}
		if (math || at - a <= 5 || p->neg || p->caret)
			return P_SAY;
		return P_DROP;
	}
	if (!p->neg && !p->caret && p->digits[0] && one_of(c, RN_U(".,!?;:…»\"”'")) && at > 1 &&
	    !rn_py_isspace(s[at - 2]))
		return P_DROP;                  /* a footnote mark after the punctuation */
	return P_KEEP;
}

/* is there a power that gets read in the formula on this side of s[at]? */
static int power_beside(const uint32_t *s, size_t n, const uint8_t *said, size_t at, int step)
{
	for (size_t j = at + step; j < n; j += step) {   /* j wraps below 0 */
		uint32_t c = s[j];
		if (said[j])
			return 1;
		if (one_of(c, RN_U(".!?")) && j + 1 < n && rn_py_isspace(s[j + 1]))
			break;                  /* the end of the sentence */
		if (c == '\n' || !(rn_py_isalpha(c) || rn_py_decimal(c) >= 0 || rn_py_isspace(c) ||
		                   sup_digit(c) >= 0 ||
		                   one_of(c, RN_U("_,.%()+-−*/^=·⋅°№\x207A\x207B\x207F"))))
			break;
	}
	return 0;
}

/* "=", "+", "−" of a formula with a power: the later passes read them only next to digits,
 * and the power is words by then */
static const char *power_operator(const uint32_t *s, size_t n, const uint8_t *said, size_t i)
{
	const char *word = s[i] == '=' ? "равно" : s[i] == '+' ? "плюс" : s[i] == 0x2212 ? "минус" : NULL;
	if (!word || !i || i + 1 >= n)
		return NULL;
	uint32_t l = s[i - 1], r = s[i + 1];
	int spaced = rn_py_isspace(l) && rn_py_isspace(r);
	int tight = (rn_py_isalpha(l) || rn_py_decimal(l) >= 0 || sup_digit(l) >= 0 || l == ')' ||
	             l == 0x207F) &&
	            (rn_py_isalpha(r) || rn_py_decimal(r) >= 0 || r == '(');
	if (!spaced && !tight)
		return NULL;                    /* "C++" */
	return power_beside(s, n, said, i, -1) || power_beside(s, n, said, i, 1) ? word : NULL;
}

int rn_fix_powers(const rn_str *in, rn_str *out)
{
	const uint32_t *s = in->s;
	size_t n = in->n, done = 0;
	uint8_t *said = calloc(n + 1, 1);
	int ret = -1;
	if (!said)
		return -1;
	for (size_t i = 0; i < n; i++) {
		struct power p;
		if (!power_at(s, n, i, &p))
			continue;
		said[i] = power_kind(s, n, i, &p) == P_SAY;
		i = p.end - 1;
	}
	for (size_t i = 0; i < n; i++) {
		struct power p;
		if (!power_at(s, n, i, &p)) {
			const char *word = power_operator(s, n, said, i);
			if (!word)
				continue;
			if (rn_str_put(out, s + done, i - done) < 0 ||
			    (!rn_py_isspace(s[i - 1]) && rn_str_putc(out, ' ') < 0) ||
			    rn_str_utf8(out, word) < 0 ||
			    (!rn_py_isspace(s[i + 1]) && rn_str_putc(out, ' ') < 0))
				goto end;
			done = i + 1;
			continue;
		}
		int kind = power_kind(s, n, i, &p);
		if (kind == P_KEEP) {
			i = p.end - 1;
			continue;
		}
		if (rn_str_put(out, s + done, i - done) < 0)
			goto end;
		done = p.end;
		if (kind == P_SAY) {
			int r = put_power(out, &p), u = 0;
			if (r < 0)
				goto end;
			if (!r && !p.neg && i && rn_py_decimal(s[i - 1]) >= 0 &&
			    (u = power_unit(s, n, p.end, out, &done)) < 0)
				goto end;
			if (r)
				done = i;   /* unreadable: as written */
			else if (u)
				p.end = done;
			else if (p.end < n && (rn_py_isalpha(s[p.end]) || rn_py_decimal(s[p.end]) >= 0) &&
			         rn_str_putc(out, ' ') < 0)
				goto end;
		}
		i = p.end - 1;
	}
	ret = rn_str_put(out, s + done, n - done);
end:
	free(said);
	return ret;
}

/* ---- glued numbers ---- */

static int in_str(uint32_t c, const uint32_t *set)
{
	for (; *set; set++)
		if (*set == c)
			return 1;
	return 0;
}

/* _standalone_letter_precedes */
static int standalone_letter_precedes(const uint32_t *s, size_t start)
{
	size_t p = start;
	while (p > 0 && rn_py_isspace(s[p - 1]))
		p--;
	if (p == start || p == 0)
		return 0;
	if (!rn_py_isalpha(s[p - 1]))
		return 0;
	if (p < 2)
		return 1;
	size_t before = p - 2;
	if (in_str(s[before], RN_U("-'’")))
		return before == 0 || !rn_py_isalnum(s[before - 1]);
	return !rn_py_isalnum(s[before]);
}

static int str_isascii(const uint32_t *s, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (s[i] >= 0x80)
			return 0;
	return 1;
}

/* classify_glued_numeric_rhs: 'k' thousand_suffix, 'h' hyphen, 's' space; -1 error */
static int classify_rhs(const uint32_t *w, size_t n)
{
	if (n == 1 && w[0] == 'k')
		return 'k';
	rn_str low = {0};
	int r = -1;
	if (rn_py_lower(w, n, &low) < 0)
		goto done;
	if (rn_table_get32(RN_T_NUMERIC_SUFFIXES, low.s, low.n) ||
	    (low.n == 1 && (low.s[0] == U'о' || low.s[0] == U'а'))) {
		r = 'h';
		goto done;
	}
	if (unit_token(w, n) || rn_table_get32(RN_T_GLUED_PREPOSITIONS, low.s, low.n)) {
		r = 's';
		goto done;
	}
	cmorphy3_arena *a = cmorphy3_arena_new();
	cmorphy3_form *f;
	if (!a)
		goto done;
	if (rn_parse(a, low.s, low.n, &f) < 1) {
		cmorphy3_arena_free(a);
		goto done;
	}
	uint16_t tag = f[0].tag;
	cmorphy3_arena_free(a);
	if (rn_tag_has(tag, "ADJF"))
		r = 'h';
	else if (rn_tag_has(tag, "NOUN"))
		r = 's';
	else if (rn_tag_has(tag, "UNKN") || str_isascii(w, n))
		r = 's';
	else
		r = 'h';
done:
	rn_str_free(&low);
	return r;
}

static int glued_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	size_t nn, wn;
	const uint32_t *num = rn_group(m, 1, &nn), *w = rn_group(m, 2, &wn);
	size_t start = m->start[0];
	int prev_letter = start > 0 && rn_py_isalpha(m->s[start - 1]);
	int embedded = (prev_letter || standalone_letter_precedes(m->s, start)) && wn == 1;
	int kind = embedded ? 'h' : classify_rhs(w, wn);
	if (kind < 0 || rn_str_put(out, num, nn) < 0)
		return -1;
	if (kind == 'k')
		return rn_puts(out, RN_U(" тыс"));
	return rn_str_putc(out, kind == 's' ? ' ' : '-') < 0 ? -1 : rn_str_put(out, w, wn);
}

static int any_parse(const uint32_t *s, size_t n, int mode)
{
	/* mode 0: normal_form in LABEL_NOUN_LEMMAS; 1: NOUN and gent; 2: NOUN, gent, no Abbr */
	cmorphy3_arena *a = cmorphy3_arena_new();
	cmorphy3_form *f;
	int res = -1;
	if (!a)
		return -1;
	int k = rn_parse(a, s, n, &f);
	if (k >= 0) {
		res = 0;
		for (int i = 0; i < k && !res; i++) {
			if (mode == 0)
				res = rn_table_get(RN_T_LABEL_NOUN_LEMMAS, f[i].normal_form) != NULL;
			else
				res = rn_tag_has(f[i].tag, "NOUN") && rn_tag_case_is(f[i].tag, "gent") &&
				      (mode == 1 || !rn_tag_has(f[i].tag, "Abbr"));
		}
	}
	cmorphy3_arena_free(a);
	return res;
}

/* _glued_digits_are_footnote: 1, 0, -1 error */
static int glued_footnote(const uint32_t *letters, size_t ln, const uint32_t *num, size_t nn,
                          const uint32_t *s, size_t n, size_t end)
{
	rn_match m;
	if (nn > 2 || num[0] == '0')
		return 0;
	if (end < n && (rn_py_isalnum(s[end]) || in_str(s[end], RN_U("-–—%°"))))
		return 0;
	if (rn_search(ID(FOOTNOTE_HOST_WORD_PATTERN), letters, ln, 0, &m) != 1) {
		if (rn_search(ID(CAPITALIZED_FOOTNOTE_HOST_PATTERN), letters, ln, 0, &m) != 1)
			return 0;
		if (end < n && !in_str(s[end], RN_U(".,;:!?…")))
			return 0;
	}
	int k;
	if ((k = any_parse(letters, ln, 0)) != 0 || (k = any_parse(letters, ln, 1)) != 0)
		return k < 0 ? -1 : 0;
	/* _next_word_after */
	size_t p = end;
	while (p < n && rn_py_isspace(s[p]))
		p++;
	size_t ws = p;
	while (p < n && (rn_py_isalpha(s[p]) || in_str(s[p], RN_U("-'’"))))
		p++;
	if (p > ws) {
		size_t a = ws, b = p;
		while (a < b && in_str(s[a], RN_U("-'’")))
			a++;
		while (b > a && in_str(s[b - 1], RN_U("-'’")))
			b--;
		rn_str clean = {0};
		if (rn_py_lower(s + a, b - a, &clean) < 0)
			return -1;
		int res = 1;
		if (clean.n && unit_token(clean.s, clean.n))
			res = 0;
		else if (clean.n >= 3 && (k = any_parse(clean.s, clean.n, 2)) != 0)
			res = k < 0 ? -1 : 0;
		rn_str_free(&clean);
		return res;
	}
	return 1;
}

static int leading_repl(const rn_match *m, rn_str *out, void *ctx)
{
	(void)ctx;
	const rn_re *re = ID(LEADING_LETTER_DIGIT_PATTERN);
	if (unit_token(m->s + m->start[0], m->end[0] - m->start[0]))
		return put_whole(m, out);
	size_t ln, nn;
	const uint32_t *letters = grp(m, re, "letters", &ln), *num = grp(m, re, "number", &nn);
	int f = glued_footnote(letters, ln, num, nn, m->s, m->n, m->end[0]);
	if (f < 0 || rn_str_put(out, letters, ln) < 0)
		return -1;
	return f ? 0 : rn_str_putc(out, ' ') < 0 ? -1 : rn_str_put(out, num, nn);
}

static int protect_repl(const rn_match *m, rn_str *out, void *ctx)
{
	long p = rn_ph_alloc(ctx, m->s + m->start[0], m->end[0] - m->start[0]);
	if (p < 0)
		return -1;
	return p ? rn_str_putc(out, (uint32_t)p) : put_whole(m, out);
}

int rn_pre_fix_glued_numbers(const rn_str *in, rn_str *out)
{
	rn_ph codes;
	rn_str t = {0}, u = {0};
	int r = -1;
	if (rn_ph_init(&codes, RN_PH_GLUED_CODES, in->s ? in->s : RN_U(""), in->n) < 0)
		return -1;
	if (rn_sub(ID(EMBEDDED_NUMERIC_SUFFIX_CODE_PATTERN), in->s ? in->s : RN_U(""), in->n,
	           protect_repl, &codes, 0, &t) < 0)
		goto done;
	if (rn_sub(ID(LEADING_LETTER_DIGIT_PATTERN), t.s, t.n, leading_repl, NULL, 0, &u) < 0)
		goto done;
	for (int it = 0; it < 5; it++) {
		t.n = 0;
		long k = rn_sub(ID(GLUED_NUMBER_WORD_PATTERN), u.s, u.n, glued_repl, NULL, 0, &t);
		if (k < 0)
			goto done;
		int same = rn_str_eq(&t, &u);
		rn_str x = t;
		t = u;
		u = x;
		if (same)
			break;
	}
	r = rn_ph_restore(&codes, u.s ? u.s : RN_U(""), u.n, out);
done:
	rn_str_free(&t);
	rn_str_free(&u);
	rn_ph_free(&codes);
	return r;
}

/* ---- vitamins and hepatitis (R54; rn has no such pass) ---- */

/* the names of the letters, which are Latin ones also when typed in Cyrillic
 * ("С" is C) */
static const struct {
	uint32_t c;
	const char *name;
} VITAMINS[] = {
	{'a', "а"}, {'b', "бэ"}, {'c', "цэ"}, {'d', "дэ"}, {'e', "е"}, {'f', "эф"},
	{'g', "джи"}, {'h', "аш"}, {'k', "ка"}, {'l', "эль"}, {'m', "эм"}, {'n', "эн"},
	{'p', "пэ"}, {'q', "ку"}, {'t', "тэ"}, {'u', "у"},
	{U'а', "а"}, {U'б', "бэ"}, {U'в', "бэ"}, {U'с', "цэ"}, {U'д', "дэ"}, {U'е', "е"},
	{U'ф', "эф"}, {U'н', "аш"}, {U'к', "ка"}, {U'м', "эм"}, {U'п', "пэ"}, {U'р', "пэ"},
	{U'т', "тэ"}, {U'у', "у"},
};

struct vitamin {
	size_t letter, after, digits, ndigits, end;  /* [letter, after) is replaced */
	const char *name;
};

static uint32_t low(uint32_t c)
{
	return (c >= 'A' && c <= 'Z') || (c >= U'А' && c <= U'Я') ? c + 32 : c;
}

static int ascii_digit(uint32_t c)
{
	return c >= '0' && c <= '9';
}

/* is there the word w (lower case) at s[at], with no letter after it? */
static int word_is(const uint32_t *s, size_t n, size_t at, const uint32_t *w)
{
	for (; *w; w++, at++)
		if (at >= n || low(s[at]) != *w)
			return 0;
	return at >= n || !rn_py_isalnum(s[at]);
}

/* a letter at s[at]: "С", "в12", "«D»", "B-12", "РР".  loose: after "вит. С и" and
 * the like, where a Russian one-letter word cannot be meant */
static int vitamin_at(const uint32_t *s, size_t n, size_t at, int strict, struct vitamin *v)
{
	size_t p = at;
	int quote = p < n && one_of(s[p], RN_U("«\"'„“‘"));
	p += quote;
	if (p >= n)
		return 0;
	uint32_t c = s[p], l = low(c);
	v->name = NULL;
	for (size_t i = 0; i < sizeof VITAMINS / sizeof *VITAMINS; i++)
		if (VITAMINS[i].c == l)
			v->name = VITAMINS[i].name;
	if (!v->name)
		return 0;
	v->letter = p++;
	int twice = (l == 'p' || l == U'р') && p < n && low(s[p]) == l;
	if (twice) {
		v->name = "пэп+э";
		p++;
	}
	v->after = p;
	v->digits = p + (p + 1 < n && s[p] == '-' && ascii_digit(s[p + 1]));
	p = v->digits;
	while (p < n && ascii_digit(s[p]))
		p++;
	v->ndigits = p - v->digits;
	if (v->ndigits)
		v->after = p;
	else
		p = v->after;
	if (quote) {
		if (p >= n || !one_of(s[p], RN_U("»\"'“”’")))
			return 0;
		p++;
	}
	v->end = p;
	if (p < n && rn_py_isalnum(s[p]))
		return 0;
	int bare = !quote && !v->ndigits;
	size_t next = p;
	while (next < n && s[next] == ' ')
		next++;
	int ends = p >= n || one_of(s[p], RN_U(".,;:!?)…/+\n")) ||
	           (next < n && one_of(s[next], RN_U("—–")));
	/* "витамин с кальцием": a lower-case Russian word, not a letter */
	if (bare && c >= U'а' && c <= U'я') {
		if (one_of(c, RN_U("авксу")) && !ends)
			return 0;
		if (p + 2 < n && s[p] == '.' && rn_py_isspace(s[p + 1]) && rn_py_islower(s[p + 2]))
			return 0;                /* "т. е." */
	}
	/* after a colon or a dash, "Совет: В холода …" */
	if (bare && strict && !ends && one_of(c, RN_U("АВКСУ"))) {
		size_t q = p;
		while (q < n && rn_py_isspace(s[q]))
			q++;
		if (q < n && !ascii_digit(s[q]) && !word_is(s, n, q, RN_U("и")) &&
		    !word_is(s, n, q, RN_U("или")))
			return 0;
	}
	return 1;
}

static int put_vitamin(rn_str *out, const uint32_t *s, const struct vitamin *v, size_t from)
{
	if (rn_str_put(out, s + from, v->letter - from) < 0 || rn_str_utf8(out, v->name) < 0)
		return -1;
	if (v->ndigits && (rn_str_putc(out, ' ') < 0 ||
	                   rn_put_cardinal(out, s + v->digits, v->ndigits) < 0))
		return -1;
	return rn_str_put(out, s + v->after, v->end - v->after);
}

static size_t skip_blanks(const uint32_t *s, size_t n, size_t p)
{
	while (p < n && (s[p] == ' ' || s[p] == '\t' || s[p] == 0xA0))
		p++;
	return p;
}

/* "А — для зрения, С — ...": the next item of such a list, or n */
static size_t next_dashed(const uint32_t *s, size_t n, size_t p)
{
	while (p < n && !one_of(s[p], RN_U(",;.!?…\n")))
		p++;
	if (p >= n || (s[p] != ',' && s[p] != ';'))
		return n;
	p = skip_blanks(s, n, p + 1);
	struct vitamin v;
	if (!vitamin_at(s, n, p, 0, &v))
		return n;
	size_t q = skip_blanks(s, n, v.end);
	return q < n && one_of(s[q], RN_U("—–-")) ? p : n;
}

/* "витамины группы В", "гепатит С", "вит. D3+K2", "B-витамины": the letters by name */
int rn_fix_vitamins(const rn_str *in, rn_str *out)
{
	static const uint32_t *const FILL[] = {
		RN_U("группы"), RN_U("группа"), RN_U("группу"), RN_U("группе"), RN_U("группой"),
		RN_U("комплекс"), RN_U("комплекса"), RN_U("комплексе"), RN_U("комплексом"),
		RN_U("типа"),
	};
	const uint32_t *s = in->s;
	size_t n = in->n, done = 0;
	for (size_t i = 0; i < n; i++) {
		struct vitamin v;
		if (i && rn_py_isalnum(s[i - 1]))
			continue;
		/* "С-витамин" */
		if (vitamin_at(s, n, i, 0, &v) && v.end + 7 < n && s[v.end] == '-') {
			static const uint32_t *stem = RN_U("витамин");
			size_t k = 0;
			while (k < 7 && low(s[v.end + 1 + k]) == stem[k])
				k++;
			if (k == 7) {
				if (put_vitamin(out, s, &v, done) < 0)
					return -1;
				done = v.end;
				i = v.end;
				continue;
			}
		}
		uint32_t w[40];
		size_t j = i, len = 0;
		while (j < n && rn_py_isalpha(s[j]) && len < 39)
			w[len++] = low(s[j++]);
		w[len] = 0;
		int abbr = len == 3 && !memcmp(w, RN_U("вит"), 12) && j < n && s[j] == '.';
		int found = abbr || (len >= 7 && !memcmp(w, RN_U("гепатит"), 28));
		for (size_t k = 0; !found && k + 7 <= len; k++)
			found = !memcmp(w + k, RN_U("витамин"), 28);
		if (!found) {
			if (len)
				i = j - 1;
			continue;
		}
		size_t p = skip_blanks(s, n, j + abbr);
		for (size_t k = 0; k < sizeof FILL / sizeof *FILL; k++)
			if (word_is(s, n, p, FILL[k])) {
				p = skip_blanks(s, n, p);
				while (p < n && rn_py_isalpha(s[p]))
					p++;
				p = skip_blanks(s, n, p);
				k = (size_t)-1;          /* "комплекс группы" */
			}
		int strict = 0;
		if (p < n && one_of(s[p], RN_U(":—–-("))) {
			strict = s[p] != '(' && s[p] != '-';
			p = skip_blanks(s, n, p + 1);
		}
		int any = 0;
		while (vitamin_at(s, n, p, strict, &v)) {
			if (abbr && !any) {
				if (rn_str_put(out, s + done, i - done) < 0 ||
				    rn_str_utf8(out, s[i] == U'В' ? "Витамин" : "витамин") < 0)
					return -1;
				done = j + 1;
			}
			any = 1;
			strict = 0;
			if (put_vitamin(out, s, &v, done) < 0)
				return -1;
			done = v.end;
			p = skip_blanks(s, n, v.end);
			if (p < n && (s[p] == '+' || s[p] == '/')) {
				size_t q = skip_blanks(s, n, p + 1);
				struct vitamin next;
				if (!vitamin_at(s, n, q, 0, &next))
					break;
				if (rn_str_utf8(out, s[p] == '+' ? " плюс " : ", ") < 0)
					return -1;
				done = p = q;
			} else if (p < n && s[p] == ',') {
				p = skip_blanks(s, n, p + 1);
				if (word_is(s, n, p, RN_U("а")) &&
				    word_is(s, n, skip_blanks(s, n, p + 1), RN_U("также")))
					p = skip_blanks(s, n, skip_blanks(s, n, p + 1) + 5);
			} else if (p < n && one_of(s[p], RN_U("—–-")) && next_dashed(s, n, p) < n) {
				p = next_dashed(s, n, p);
			} else if (p < n && one_of(s[p], RN_U(":—–("))) {
				/* "группы В: В1, В6": only when numbered ones follow */
				struct vitamin next;
				p = skip_blanks(s, n, p + 1);
				if (!vitamin_at(s, n, p, 0, &next) || !next.ndigits)
					break;
			} else if (word_is(s, n, p, RN_U("и"))) {
				p = skip_blanks(s, n, p + 1);
			} else if (word_is(s, n, p, RN_U("или"))) {
				p = skip_blanks(s, n, p + 3);
			} else if (word_is(s, n, p, RN_U("а")) &&
			           word_is(s, n, skip_blanks(s, n, p + 1), RN_U("также"))) {
				p = skip_blanks(s, n, skip_blanks(s, n, p + 1) + 5);
			} else {
				break;
			}
		}
		i = any ? done - 1 : j - 1;
	}
	return rn_str_put(out, s + done, n - done);
}
