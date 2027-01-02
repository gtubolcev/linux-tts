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

/* ---- old and new style: "2 (14) сентября" ---- */

/* the case the word before a day asks for: "к" dative, "по", "на" accusative, else genitive */
static enum n2w_case day_case_after(const rn_match *m, size_t p)
{
	struct word w;
	if (!word_before(m, p, &w))
		return N2W_GENT;
	return word_is(&w, " к ко ") ? N2W_DATV : word_is(&w, " по на ") ? N2W_ACCS : N2W_GENT;
}

/* "второго (четырнадцатого": day g1, its other calendar g2 */
static int put_day_pair(rn_str *o, const rn_match *m, int g1, int g2, enum n2w_case c)
{
	char num[16];
	long a = number(m, g1, num, sizeof num), b = number(m, g2, num, sizeof num);
	if (ordv(o, a, c, N2W_NEUT, 0) < 0 || put(o, " (") < 0)
		return -1;
	return ordv(o, b, c, N2W_NEUT, 0);
}

static int days_ok(const rn_match *m, int g)
{
	char num[16];
	long v = number(m, g, num, sizeof num);
	return v >= 1 && v <= 31;
}

/* the month of a double date and its year, which gets "года" as a plain one does */
static int put_month_year(rn_str *o, const rn_match *m, int month, int year)
{
	if (gput(o, m, month) < 0)
		return -1;
	if (!has(m, year))
		return 0;
	return rn_str_putc(o, ' ') < 0 || gput(o, m, year) < 0 ? -1 : put(o, " года");
}

/* 1: no preposition of its own, so the range gets "с … по"; "на 10—15 мая" keeps the dash */
static int own_range(const rn_match *m)
{
	struct word w;
	return m->end[1] > m->start[1] || !word_before(m, m->start[0], &w) ||
	       !word_is(&w, " на от до в во за к ко по после для ");
}

/* a range of double days. 1: "с ", 2, 3: the first day, 4: its month, 5, 6: the second day,
 * 7: its month, 8: the year; "с 10 (22) по 15 (27) апреля" */
static int fix_old_style_range(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!days_ok(m, 2) || !days_ok(m, 3) || !days_ok(m, 5) || !days_ok(m, 6))
		return keep(o, m);
	int own = own_range(m);
	enum n2w_case c = own ? N2W_GENT : day_case_after(m, m->start[2]);
	if ((m->end[1] > m->start[1] ? gput(o, m, 1) : own ? put(o, "с ") : 0) < 0 ||
	    put_day_pair(o, m, 2, 3, c) < 0 || rn_str_putc(o, ')') < 0 ||
	    (has(m, 4) && (rn_str_putc(o, ' ') < 0 || gput(o, m, 4) < 0)) ||
	    put(o, own ? " по " : " — ") < 0 ||
	    put_day_pair(o, m, 5, 6, own ? N2W_ACCS : c) < 0 || put(o, ") ") < 0)
		return -1;
	return put_month_year(o, m, 7, 8);
}

/* "10—15 (22—27) апреля"; 1: "с ", 2, 3: the days, 4, 5: in the other calendar, 6: the month,
 * 7: the year */
static int fix_old_style_days(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!days_ok(m, 2) || !days_ok(m, 3) || !days_ok(m, 4) || !days_ok(m, 5))
		return keep(o, m);
	int own = own_range(m);
	enum n2w_case c = own ? N2W_GENT : day_case_after(m, m->start[2]);
	if ((m->end[1] > m->start[1] ? gput(o, m, 1) : own ? put(o, "с ") : 0) < 0 ||
	    put_day_pair(o, m, 2, 4, c) < 0 || put(o, own ? ") по " : ") — ") < 0 ||
	    put_day_pair(o, m, 3, 5, own ? N2W_ACCS : c) < 0 || put(o, ") ") < 0)
		return -1;
	return put_month_year(o, m, 6, 7);
}

/* one double day. 1: the day, 2: in the other calendar, 3: the month inside its brackets
 * ("1 (14 февраля)"), 4: the month after them, 5, 6: ".03.1877", 7: the year */
static int fix_old_style(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num);
	/* "2/14 сентября": only days that are a calendar apart */
	if (!days_ok(m, 1) || !days_ok(m, 2) ||
	    (m->s[m->start[2] - 1] == '/' && b - a != 11 && b - a != 12 && b - a != 13))
		return keep(o, m);
	if (put_day_pair(o, m, 1, 2, day_case_after(m, m->start[1])) < 0)
		return -1;
	if (has(m, 3)) {
		if (rn_str_putc(o, ' ') < 0 || gput(o, m, 3) < 0 || rn_str_putc(o, ')') < 0)
			return -1;
	} else if (put(o, ") ") < 0) {
		return -1;
	}
	if (has(m, 5)) {
		long mo = number(m, 5, num, sizeof num);
		if (put(o, MONTH_GEN[mo - 1]) < 0 || rn_str_putc(o, ' ') < 0 || gput(o, m, 6) < 0)
			return -1;
		return put(o, " года");
	}
	if (has(m, 4) && gput(o, m, 4) < 0)
		return -1;
	/* the year of a double date gets its "года" as a plain one does */
	if (has(m, 7))
		return rn_str_putc(o, ' ') < 0 || gput(o, m, 7) < 0 ? -1 : put(o, " года");
	return 0;
}

/* "25 октября (7 ноября)", "[9 июня]": round brackets, and after a preposition both days in
 * its case. 1: the preposition with its space, 2, 3: day and month, 4, 5: the other pair */
static int fix_old_style_months(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!days_ok(m, 2) || !days_ok(m, 4))
		return keep(o, m);
	char num[16];
	if (!has(m, 1)) {
		if (gput(o, m, 2) < 0 || rn_str_putc(o, ' ') < 0 || gput(o, m, 3) < 0 ||
		    put(o, " (") < 0 || gput(o, m, 4) < 0)
			return -1;
	} else {
		enum n2w_case c = day_case_after(m, m->start[2]);
		if (gput(o, m, 1) < 0 ||
		    ordv(o, number(m, 2, num, sizeof num), c, N2W_NEUT, 0) < 0 ||
		    rn_str_putc(o, ' ') < 0 || gput(o, m, 3) < 0 || put(o, " (") < 0 ||
		    ordv(o, number(m, 4, num, sizeof num), c, N2W_NEUT, 0) < 0)
			return -1;
	}
	return rn_str_putc(o, ' ') < 0 || gput(o, m, 5) < 0 ? -1 : rn_str_putc(o, ')');
}

/* ---- English month names ---- */

#define EN_FULL "January|February|March|April|May|June|July|August|September|October|" \
	"November|December"
#define EN_SHORT "(?:Jan|Feb|Mar|Apr|Jun|Jul|Aug|Sept|Sep|Oct|Nov|Dec)\\.?"

/* "August 1, 2017", "Aug. 1 2017" → "August first, twenty seventeen", which is then read
 * as English; 1: the month, 2: the day, 3: the year */
static int fix_english_date(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const MONTH_EN[] = {"January", "February", "March", "April", "May",
		"June", "July", "August", "September", "October", "November", "December"};
	static const char *const DAY[] = {"first", "second", "third", "fourth", "fifth", "sixth",
		"seventh", "eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth",
		"fourteenth", "fifteenth", "sixteenth", "seventeenth", "eighteenth", "nineteenth",
		"twentieth"};
	static const char *const ONE[] = {"", "one", "two", "three", "four", "five", "six",
		"seven", "eight", "nine", "ten", "eleven", "twelve", "thirteen", "fourteen",
		"fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
	static const char *const TEN[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty",
		"seventy", "eighty", "ninety"};
	char num[16];
	long d = number(m, 2, num, sizeof num), y = number(m, 3, num, sizeof num);
	if (d < 1 || d > 31)
		return keep(o, m);
	/* the month in full, whatever was written */
	int mo = 0;
	for (; mo < 11; mo++) {
		const uint32_t *s = m->s + m->start[1];
		if (s[0] == (uint32_t)MONTH_EN[mo][0] && s[1] == (uint32_t)MONTH_EN[mo][1] &&
		    s[2] == (uint32_t)MONTH_EN[mo][2])
			break;
	}
	if (put(o, MONTH_EN[mo]) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	const char *tens = d == 30 ? "thirtieth" : d > 30 ? "thirty " : d > 20 ? "twenty " : "";
	if (put(o, tens) < 0 || (d != 30 && put(o, DAY[(d <= 20 ? d : d % 10) - 1]) < 0))
		return -1;
	long hi = y / 100, lo = y % 100;
	if (put(o, ", ") < 0)
		return -1;
	if (y >= 2000 && y < 2010) {
		if (put(o, "two thousand ") < 0 || put(o, ONE[lo]) < 0)
			return -1;
		return 0;
	}
	if (put(o, hi < 20 ? ONE[hi] : "twenty") < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	if (!lo)
		return put(o, "hundred");
	if (lo < 20)
		return (lo < 10 && put(o, "oh ") < 0) ? -1 : put(o, ONE[lo]);
	if (put(o, TEN[lo / 10]) < 0 || (lo % 10 && (rn_str_putc(o, ' ') < 0 || put(o, ONE[lo % 10]) < 0)))
		return -1;
	return 0;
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

/* "Retrieved 3 May 2019" once the month is Russian: after an English word nothing else gives
 * the day its case or the year its "года"; 1: the word, 2: day, 3: month, 4: year */
static int fix_date_after_latin(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long d = number(m, 2, num, sizeof num), y = number(m, 4, num, sizeof num);
	if (d < 1 || d > 31)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || ordv(o, d, N2W_GENT, N2W_NEUT, 0) < 0 || rn_str_putc(o, ' ') < 0 ||
	    gput(o, m, 3) < 0 || rn_str_putc(o, ' ') < 0 ||
	    ordv(o, y, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " года") < 0)
		return -1;
	return put_end(o, m);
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

/* the month in the case its preposition asks for; mo from 0. No preposition, "по", "за",
 * "на": nominative */
static const char *month_after(const struct word *w, int mo)
{
	static const char *const LOCT[] = {"январе", "феврале", "марте", "апреле", "мае", "июне",
		"июле", "августе", "сентябре", "октябре", "ноябре", "декабре"};
	static const char *const DATV[] = {"январю", "февралю", "марту", "апрелю", "маю", "июню",
		"июлю", "августу", "сентябрю", "октябрю", "ноябрю", "декабрю"};
	if (!w || word_is(w, " по за на "))
		return MONTH_NOM[mo];
	if (word_is(w, " в во "))
		return LOCT[mo];
	return word_is(w, " к ко ") ? DATV[mo] : MONTH_GEN[mo];
}

#define SHORT_MONTH "янв|февр|фев|мар|апр|июн|июл|авг|сент|сен|окт|нояб|ноя|дек"

/* the month a short name stands for, from 0; -1 for none */
static int short_month(const rn_match *m, int g)
{
	static const char *const STEM[] = {"янв", "фев", "мар", "апр", "май", "июн", "июл", "авг",
		"сен", "окт", "ноя", "дек"};
	if (m->end[g] - m->start[g] < 3)
		return -1;
	uint32_t w[3];
	for (int k = 0; k < 3; k++) {
		w[k] = m->s[m->start[g] + k];
		if (w[k] >= U'А' && w[k] <= U'Я')
			w[k] += 32;
	}
	for (int i = 0; i < 12; i++) {
		rn_str s = {0};
		if (rn_str_utf8(&s, STEM[i]) < 0)
			return -1;
		int same = !memcmp(w, s.s, sizeof w);
		rn_str_free(&s);
		if (same)
			return i;
	}
	return -1;
}

/* "2 апр.", "14 июл. был матч" → "2 апреля"; 1: the day, 2: the short month */
static int fix_short_month(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int mo = short_month(m, 2);
	if (mo < 0)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 || put(o, MONTH_GEN[mo]) < 0)
		return -1;
	return put_end(o, m);
}

/* "в янв. 2024 года", "Сент. 2024", "янв.—март 2024": the word in full, in the case the
 * preposition asks for; the rule for "month year" goes on from there. 1: the preposition with
 * its space, 2: the short month */
static int fix_short_month_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int mo = short_month(m, 2);
	struct word w;
	if (mo < 0 || (has(m, 1) && !word_before(m, m->start[2], &w)))
		return keep(o, m);
	if (has(m, 1) && gput(o, m, 1) < 0)
		return -1;
	size_t at = o->n;
	if (put(o, month_after(has(m, 1) ? &w : NULL, mo)) < 0)
		return -1;
	if (m->s[m->start[2]] >= U'А' && m->s[m->start[2]] <= U'Я')
		o->s[at] -= 32;
	return m->end[0] < m->n && rn_py_isdecimal(m->s[m->end[0]]) ? rn_str_putc(o, ' ') : 0;
}

/* "в 01.1946", "к 05.2024 года", "05.2024"; 1: the preposition with its space, 2: the month,
 * 3: the separator, 4: the year. The preposition gives the case of the month. */
static int fix_month_numeric(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w = {0};
	/* the preposition is the word before the month */
	if (has(m, 1) && !word_before(m, m->start[2], &w))
		return keep(o, m);
	/* without a preposition only "05.2024": "12.2024" and "05/2024" may be anything */
	if (!has(m, 1) && (m->s[m->start[2]] != '0' || m->s[m->start[3]] != '.'))
		return keep(o, m);
	char num[16];
	long mo = number(m, 2, num, sizeof num), y = number(m, 4, num, sizeof num);
	const char *month = month_after(has(m, 1) ? &w : NULL, (int)mo - 1);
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

/* an optional year after the month, without its "года" */
#define DATE_YEAR "(?: (" YEAR ")(?![\\p{L}\\p{N}]| ?(?:год|г\\.|гг)))?"

static const struct rule DATE_RULES[] = {
	/* a short month: after a day, and before a year or in a range that ends with one;
	 * first, so that every rule below sees the month in full */
	{"(?<![\\d.,])(\\d{1,2}) ((?:" SHORT_MONTH ")\\.)", fix_short_month, NULL},	/* #date #abbr */
	{"((?<![\\p{L}])(?i:с|со|по|до|в|во|к|ко|от|после|за|на|для) )?(?<![\\p{L}\\p{N}])(?<!\\d )"
	 "((?i:" SHORT_MONTH "))(?![\\p{L}])\\.?(?= ?(?:19|20)\\d\\d(?![\\p{N}])| ?\\d{3} ?г"
	 "|(?: ?[—–-] ?| по )(?:(?i:" SHORT_MONTH ")\\.?|" MONTH_ANY ") (?:19|20)\\d\\d)",
	 fix_short_month_year, NULL},	/* #date #abbr #case */
	/* old and new style: "с 10 (22) по 15 (27) апреля", "10—15 (22—27) апреля",
	 * "2 [14] сентября 1917", "2/14 сентября", "1 (14 февраля)", "12 (24).03.1877",
	 * "25 октября (7 ноября)" */
	{"(?<![\\p{N}.,/:])((?:[Сс] )?)(\\d{1,2}) ?[\\[(](\\d{1,2})[\\])](?: (" MONTH "))?"
	 "(?: ?[—–-] ?| по )(\\d{1,2}) ?[\\[(](\\d{1,2})[\\])] (" MONTH ")" DATE_YEAR,
	 fix_old_style_range, NULL},	/* #date #range #case */
	{"(?<![\\p{N}.,/:])((?:[Сс] )?)(\\d{1,2}) ?[—–-] ?(\\d{1,2}) ?[\\[(](\\d{1,2}) ?[—–-] ?"
	 "(\\d{1,2})[\\])] (" MONTH ")" DATE_YEAR, fix_old_style_days, NULL},	/* #date #range #case */
	{"(?<![\\p{N}.,/:])(?<!№)(?<!№ )(\\d{1,2})(?: ?[\\[(](?=\\d{1,2}[\\]) ])|/(?=\\d{1,2} ))(\\d{1,2})"
	 "(?:(?<=[\\[(]\\d|[\\[(]\\d\\d) (" MONTH ")[\\])]"
	 "|(?:(?<=[\\[(]\\d|[\\[(]\\d\\d)[\\])]|(?<=/\\d|/\\d\\d)) (" MONTH ")"
	 "|(?<=[\\[(]\\d|[\\[(]\\d\\d)[\\])]\\.(0[1-9]|1[0-2])\\.((?:1\\d|20)\\d\\d)(?![\\p{N}]))"
	 DATE_YEAR,
	 fix_old_style, NULL},	/* #date #case */
	/* the years of both written: one "года" too many after the brackets */
	{"(\\d{1,2} (?:" MONTH ") " YEAR " ?[\\[(]\\d{1,2} (?:" MONTH ") " YEAR "[\\])])"
	 " (?:года(?![\\p{L}])|г\\.(?! [А-ЯЁ]|\\s*$))", NULL, "\\1"},	/* #date */
	{"((?<![\\p{L}])(?i:с|со|по|до|от|после|к|ко|на) )?(?<![\\p{N}.,/:])(\\d{1,2}) (" MONTH ")"
	 " [\\[(](\\d{1,2}) (" MONTH ")[\\])]", fix_old_style_months, NULL},	/* #date #case */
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
	/* English month names. Day first, "15 Jun. 2006", "1 August 2017": the month in Russian.
	 * Month first, "Aug 1, 2017": all of it in English */
	{"(?<=\\d )(" EN_FULL "|" EN_SHORT ")(?= (?:19|20)\\d\\d)", fix_mapped,
	 "|January=января|February=февраля|March=марта|April=апреля|May=мая|June=июня|July=июля|"
	 "August=августа|September=сентября|October=октября|November=ноября|December=декабря|"
	 "Jan=января|Feb=февраля|Mar=марта|Apr=апреля|Jun=июня|Jul=июля|Aug=августа|Sept=сентября|"
	 "Sep=сентября|Oct=октября|Nov=ноября|Dec=декабря|Jan.=января|Feb.=февраля|Mar.=марта|"
	 "Apr.=апреля|Jun.=июня|Jul.=июля|Aug.=августа|Sept.=сентября|Sep.=сентября|"
	 "Oct.=октября|Nov.=ноября|Dec.=декабря|"},	/* #date #latin */
	{"(?<![\\p{L}])(" EN_FULL "|" EN_SHORT ") (\\d{1,2}),? (1[6-9]\\d\\d|20\\d\\d)(?![\\p{N}])",
	 fix_english_date, NULL},	/* #date #latin */
	{"([A-Za-z]{2,}:? )(\\d{1,2}) (" MONTH ") ((?:19|20)\\d\\d)(?: ?(?:года(?![\\p{L}])|"
	 "г(?![\\p{L}])\\.?))?(?![\\p{N}])", fix_date_after_latin, NULL},	/* #date #latin */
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
