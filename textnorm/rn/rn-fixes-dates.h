/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Dates and months: the rewriting done before the date stage (rn-dates.c), in one place.
 *
 * The date stage reads two spellings, "09.07.1945" and "9 июля 1945 года", and takes the
 * case from the words around ("к 09.07.1945" → "к девятому июля ..."). So the rules here
 * do not read dates out: they bring every other spelling to one of these two.
 *
 * Included by rn-fixes.c after struct rule; DATE_RULES run after CASE_RULES.
 */

/* the century of a two-digit year: "07.03.35" → 1935, "05/01/13" → 2013 */
static long full_year(long yy)
{
	return yy + (yy > 30 ? 1900 : 2000);
}

/* Every numeric spelling → "dd.mm.yyyy".
 * 1: first number, 2: separator, 3: middle number, 4: last number.
 *   year first        2013/03/30, 2024.07.09          ("2024-07-09": the date stage)
 *   slashes           9/07/2024, 05/01/13, 7/14/2024  (month before day if the day says so)
 *   hyphens           09-07-2024
 *   dots, short year  09.07.45                        ("09.07.24": the date stage) */
static int fix_numeric_date(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16], out[40];
	size_t l1 = m->end[1] - m->start[1], l3 = m->end[3] - m->start[3],
	       l4 = m->end[4] - m->start[4];
	long a = number(m, 1, num, sizeof num), b = number(m, 3, num, sizeof num),
	     c = number(m, 4, num, sizeof num);
	uint32_t sep = m->s[m->start[2]];
	long d, mo, y;
	/* "09-07-2024-15" is some code; "09.07.46-27.08.46" is a range of dates */
	if (sep != '.' && m->end[0] + 1 < m->n && m->s[m->end[0]] == '-' &&
	    rn_py_isdecimal(m->s[m->end[0] + 1]))
		return keep(o, m);
	if (l1 == 4) {
		if (l3 != 2 || l4 != 2 || sep == '-')
			return keep(o, m);
		y = a, mo = b, d = c;
	} else {
		int two = l1 == 2 && l3 == 2;
		if (l1 > 2 || (l4 != 2 && l4 != 4))
			return keep(o, m);
		d = a, mo = b, y = c;
		if (sep == '.') {
			if (l4 != 2 || !two || c <= 30)
				return keep(o, m);
		} else if ((sep == '-' && (l4 != 4 || !two)) || (l4 == 2 && !two)) {
			return keep(o, m);
		}
		if (l4 == 2)
			y = full_year(c);
		if (sep == '/' && mo > 12 && d <= 12) {
			d = b, mo = a;
		}
	}
	if (y < 1000 || y > 2099 || d < 1 || d > 31 || mo < 1 || mo > 12)
		return keep(o, m);
	snprintf(out, sizeof out, "%02ld.%02ld.%ld", d, mo, y);
	return put(o, out);
}

/* The month as a Roman number → "dd.mm.yyyy"; 1: day, 2 or 3: month, 4: year.
 * The letters may be the Cyrillic look-alikes І and Х. */
static int fix_roman_date(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16], out[40];
	int g = has(m, 2) ? 2 : 3;
	long d = number(m, 1, num, sizeof num), y = number(m, 4, num, sizeof num);
	long mo = 0, prev = 0;
	for (size_t i = m->end[g]; i-- > m->start[g];) {
		uint32_t c = m->s[i];
		long v = c == 'V' ? 5 : c == 'X' || c == U'Х' ? 10 : 1;
		mo += v < prev ? -v : v;
		prev = v;
	}
	if (d < 1 || d > 31 || mo < 1 || mo > 12)
		return keep(o, m);
	snprintf(out, sizeof out, "%02ld.%02ld.%ld", d, mo, y);
	return put(o, out);
}

/* A numeric range of days → words for the months, "с 21 по 23 ноября 2003 года".
 * 1: "с ", 2: first day, 3: its month if written, 4: dash or "по", 5: second day,
 * 6: month, 7: year, 8: "года" or "г." already there */
static int fix_date_range(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 5, num, sizeof num),
	     mo = number(m, 6, num, sizeof num);
	long first = has(m, 3) ? number(m, 3, num, sizeof num) : mo;
	int with_s = m->end[1] > m->start[1];
	int po = m->end[4] - m->start[4] == 4 && m->s[m->start[4] + 1] == U'п';
	if (a < 1 || a > 31 || b < 1 || b > 31 || mo < 1 || mo > 12 || first < 1 || first > 12 ||
	    (first == mo && b <= a) || (po && !with_s))
		return keep(o, m);
	/* "на 21-23.11.2003": "на с" is no Russian, the dash stays */
	struct word w;
	int prep = !with_s && word_before(m, m->start[0], &w) &&
	           word_is(&w, " на от до в во за к ко по после для ");
	if (with_s ? gput(o, m, 1) < 0 : !prep && put(o, "с ") < 0)
		return -1;
	if (gput(o, m, 2) < 0 || (first != mo && (rn_str_putc(o, ' ') < 0 ||
	    put(o, MONTH_GEN[first - 1]) < 0)) || put(o, prep ? "—" : " по ") < 0 ||
	    gput(o, m, 5) < 0 || rn_str_putc(o, ' ') < 0 || put(o, MONTH_GEN[mo - 1]) < 0 ||
	    rn_str_putc(o, ' ') < 0 || gput(o, m, 7) < 0 || put(o, " года") < 0)
		return -1;
	return has(m, 8) && m->s[m->end[0] - 1] == '.' && ends_sentence(m, m->end[0])
	               ? rn_str_putc(o, '.') : 0;
}

/* A line that is only a date, "28.10.2015.": left as digits, the later stages take it for a
 * section number and read the dots. 1: day, 2: month, 3: year */
static int fix_date_line(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long d = number(m, 1, num, sizeof num), mo = number(m, 2, num, sizeof num),
	     y = number(m, 3, num, sizeof num);
	if (d < 1 || d > 31 || mo < 1 || mo > 12)
		return keep(o, m);
	if (ordv(o, d, N2W_NOMN, N2W_NEUT, 0) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, MONTH_GEN[mo - 1]) < 0 || rn_str_putc(o, ' ') < 0 ||
	    ordv(o, y, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " года") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) && (m->end[0] == m->n || m->s[m->end[0]] != '.')
	               ? rn_str_putc(o, '.') : 0;
}

#define DATE_ROMAN "[IVXІХ]{1,4}"

static const struct rule DATE_RULES[] = {
	/* numeric ranges, before the single dates:
	 * "21-23.11.2003", "с 21 по 23.11.2003", "30.11-02.12.2003" */
	{"(?<![\\p{N}.,/:-])((?:[Сс] )?)(\\d{1,2})(?:\\.(\\d{1,2})\\.?)?( ?[—–-] ?| по )"
	 "(\\d{1,2})\\.(\\d{1,2})\\.((?:19|20)\\d\\d)(?![\\p{N}])(?!\\s?[—–-]\\s?\\d{1,2}\\.\\d\\d\\.)"
	 "( ?(?:года(?![\\p{L}])|гг?\\.))?", fix_date_range, NULL},	/* #date #range */
	/* numeric dates: "09/07/45", "09-07-2024", "2024.07.09", "09.07.45" */
	{"(?<![\\p{L}\\p{N}./_])(?<![\\p{L}_]-)(\\d{1,4})([./-])(\\d{1,2})\\2(\\d{1,4})"
	 "(?![\\p{N}]|[./][\\p{L}\\p{N}]|-\\p{L}|T\\d)", fix_numeric_date, NULL},	/* #date */
	/* a Roman month: "5.IX.1840", "от 5. IX. 1840 г.", "5 IX 1840 года" */
	{"(?<![\\p{N}.,/:-])(\\d{1,2})(?:\\. ?(" DATE_ROMAN ")\\. ?| (" DATE_ROMAN ") "
	 "(?=(?:1\\d|20)\\d\\d ?(?:год[ау]?(?![\\p{L}])|г\\.)))((?:1\\d|20)\\d\\d)(?![\\p{N}])",
	 fix_roman_date, NULL},	/* #date #roman */
	/* last: a line that is only a date */
	{"^(\\d\\d)\\.(\\d\\d)\\.((?:1\\d|20)\\d\\d)(?=\\.?\\s*$)", fix_date_line, NULL},	/* #date */
};

#define NDATES (sizeof DATE_RULES / sizeof *DATE_RULES)
static rn_re DRE[NDATES];
