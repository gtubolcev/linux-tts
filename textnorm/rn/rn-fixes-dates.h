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

/* "Июнь 2, 2011"; 1: the month, 2: the day, 3: the year */
static int fix_month_first(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (int i = 0; i < 12; i++) {
		rn_str name = {0};
		if (rn_str_utf8(&name, MONTH_NOM[i]) < 0)
			return -1;
		size_t p = m->start[1];
		int same = m->end[1] - p == name.n && (m->s[p] == name.s[0] ||
		           m->s[p] + 32 == name.s[0]) &&
		           !memcmp(m->s + p + 1, name.s + 1, (name.n - 1) * 4);
		rn_str_free(&name);
		if (same) {
			if (put_template(m, o, "{o:nn:2} ") < 0 || put(o, MONTH_GEN[i]) < 0)
				return -1;
			return put_template(m, o, " {o:gm:3} года{.}");
		}
	}
	return keep(o, m);
}

/* the period of "г." was taken with the match: give it back if the sentence ends there */
static int put_end(rn_str *o, const rn_match *m)
{
	return m->s[m->end[0] - 1] == '.' && ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "в марте 1857", "май 2024 г." → "… года"; 1: the month with its space, 2: the year */
static int fix_month_words(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long y = number(m, 2, num, sizeof num);
	if (gput(o, m, 1) < 0 || ordv(o, y, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " года") < 0)
		return -1;
	return put_end(o, m);
}

/* "в 01.1946", "к 05.2024 года", "05.2024"; 1: the preposition with its space, 2: the month,
 * 3: the separator, 4: the year. The preposition gives the case of the month. */
static int fix_month_numeric(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const LOCT[] = {"январе", "феврале", "марте", "апреле", "мае", "июне",
		"июле", "августе", "сентябре", "октябре", "ноябре", "декабре"};
	static const char *const DATV[] = {"январю", "февралю", "марту", "апрелю", "маю", "июню",
		"июлю", "августу", "сентябрю", "октябрю", "ноябрю", "декабрю"};
	struct word w = {0};
	/* the preposition is the word before the month */
	if (has(m, 1) && !word_before(m, m->start[2], &w))
		return keep(o, m);
	/* without a preposition only "05.2024": "12.2024" and "05/2024" may be anything */
	if (!has(m, 1) && (m->s[m->start[2]] != '0' || m->s[m->start[3]] != '.'))
		return keep(o, m);
	char num[16];
	long mo = number(m, 2, num, sizeof num), y = number(m, 4, num, sizeof num);
	const char *month = !has(m, 1) || word_is(&w, " по за на ") ? MONTH_NOM[mo - 1]
	                    : word_is(&w, " в во ")                 ? LOCT[mo - 1]
	                    : word_is(&w, " к ко ")                 ? DATV[mo - 1]
	                                                            : MONTH_GEN[mo - 1];
	if (has(m, 1) && gput(o, m, 1) < 0)
		return -1;
	if (put(o, month) < 0 || rn_str_putc(o, ' ') < 0 ||
	    ordv(o, y, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " года") < 0)
		return -1;
	return put_end(o, m);
}

/* "— 2009-04." in a reference: "апрель две тысячи девятого года"; 1: year, 2: month */
static int fix_issue_month(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long y = number(m, 1, num, sizeof num), mo = number(m, 2, num, sizeof num);
	if (mo < 1 || mo > 12)
		return keep(o, m);
	if (put(o, MONTH_NOM[mo - 1]) < 0 || rn_str_putc(o, ' ') < 0 ||
	    ordv(o, y, N2W_GENT, N2W_MASC, 0) < 0)
		return -1;
	return put(o, " года");
}

/* "(2019-наст. время)": "с ... года по настоящее время"; 1: "с ", 2: the month,
 * 3: the year */
static int fix_until_now(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long y = number(m, 3, num, sizeof num);
	struct word w;
	if (m->end[1] == m->start[1] && word_before(m, m->start[0], &w) && word_is(&w, " в во за по до "))
		return keep(o, m);
	/* "30 апреля 2017 — наст.": a full date, not "с апреля" */
	size_t p = m->start[0];
	while (p && m->s[p - 1] == ' ')
		p--;
	if (has(m, 2) && p && rn_py_isdecimal(m->s[p - 1]))
		return keep(o, m);
	int from = m->end[1] > m->start[1];
	if ((from ? gput(o, m, 1) : put(o, "с ")) < 0 || (has(m, 2) && gput(o, m, 2) < 0) ||
	    ordv(o, y, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " года по настоящее время") < 0)
		return -1;
	return m->s[m->end[0] - 1] == '.' && ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

#define DATE_ROMAN "[IVXІХ]{1,4}"
#define MONTH_ANY "(?i:январ[ьяюе]м?|феврал[ьяюе]м?|марта|марте|марту|март|апрел[ьяюе]м?|" \
	"ма[йяюе]|июн[ьяюе]м?|июл[ьяюе]м?|августа|августе|августу|август|сентябр[ьяюе]м?|" \
	"октябр[ьяюе]м?|ноябр[ьяюе]м?|декабр[ьяюе]м?)"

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
	/* month and year */
	{"((?<![\\p{L}])(?i:с|со|по|до|в|во|к|ко|от|после|за|на|для) )?(?<![\\p{N}.,/:№-])(?<!№ )"
	 "(?<![\\p{L}\\p{N}][./-])(0[1-9]|1[0-2])([./])((?:19|20)\\d\\d)(?: ?(?:года(?![\\p{L}])|"
	 "г(?![\\p{L}])\\.?))?(?![\\p{N}]|[.,/:-]\\p{N}| ?(?:%|°|[$€₽]|раз(?![\\p{L}])|руб|кг|км|"
	 "м(?![\\p{L}])|мм|см|тыс|млн|млрд|долл|евро))", fix_month_numeric, NULL},	/* #date #case */
	{"(?<![\\p{L}])(январь|февраль|март|апрель|май|июнь|июль|август|сентябрь|октябрь|ноябрь|"
	 "декабрь|Январь|Февраль|Март|Апрель|Май|Июнь|Июль|Август|Сентябрь|Октябрь|Ноябрь|"
	 "Декабрь) (\\d{1,2}), (" YEAR ")(?!\\d)", fix_month_first, NULL},	/* #date #year */
	/* a year of three digits only with "г." after it: "май 988 г.", not "в мае 150 человек" */
	{"((?<![\\p{L}])(?<![\\d)\\]] )" MONTH_ANY " )(" YEAR "|\\d{3}(?= ?(?:год|гг?\\.)))"
	 "(?:( ?(?:года(?![\\p{L}])|г(?![\\p{L}])\\.?))|"
	 "(?! ?(?:год|гг?(?![\\p{L}]))| (?:[а-яё]+(?:ов|ев)|человек|тысяч|раз|лет)(?![\\p{L}])))"
	 "(?![\\p{L}\\p{N}]|[.,:/]\\d|[—–]\\d|-)", fix_month_words, NULL},	/* #date #year */
	{"(?<=— )((?:19|20)\\d\\d)-(0\\d|1[0-2])(?=\\.\\s*(?:—|$))", fix_issue_month, NULL},	/* #date #ref */
	{"(?<![\\p{L}\\p{N}.,/:-])((?:[Сс] )?)((?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря) )?((?:19|20)\\d\\d)(?: ?(?:года?|гг?\\.))? ?[-—–] ?(?:наст\\. ?(?:время|вр\\.)|настоящее время|н\\. ?в\\.|н/в(?![\\p{L}]))", fix_until_now, NULL},	/* #date */
	/* "апрель 2017 — наст. время": the year is words by now */
	{"((?<=года )[—–-] ?)(?:наст\\. ?(?:время|вр\\.)|н\\. ?в\\.|н/в(?![\\p{L}]))", NULL,
	 "\\1настоящее время"},	/* #date #abbr */
	/* last: a line that is only a date */
	{"^(\\d\\d)\\.(\\d\\d)\\.((?:1\\d|20)\\d\\d)(?=\\.?\\s*$)", fix_date_line, NULL},	/* #date */
};

#define NDATES (sizeof DATE_RULES / sizeof *DATE_RULES)
static rn_re DRE[NDATES];
