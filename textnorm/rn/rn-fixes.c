/* rn-fixes: RN_FIX_TEXTS (QUIRKS.md R55…), readings found wrong in real texts
 * (encyclopedia and news articles). A pre-pass in front of the ru_normalizr passes: it
 * rewrites what they would misread into words, or into a form they read right. Not in the
 * oracle. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rn-morph.h"
#include "rn-mx.h"
#include "rn-num.h"
#include "rn-pass.h"
#include "rn-pystr.h"
#include "rn-util.h"

#define W RN_U

/* ---- output helpers ---- */

static int put(rn_str *o, const char *utf8)
{
	return rn_str_utf8(o, utf8);
}

static int gput(rn_str *o, const rn_match *m, int g)
{
	size_t n;
	const uint32_t *s = rn_group(m, g, &n);
	return s ? rn_str_put(o, s, n) : 0;
}

static int keep(rn_str *o, const rn_match *m)
{
	return gput(o, m, 0);
}

static int has(const rn_match *m, int g)
{
	return (uint32_t)g <= m->ngroups && m->start[g] != RN_UNSET;
}

/* group g equals the UTF-8 string */
static int is(const rn_match *m, int g, const char *utf8)
{
	size_t n, i = 0;
	const uint32_t *s = rn_group(m, g, &n);
	rn_str w = {0};
	if (rn_str_utf8(&w, utf8) < 0)
		return 0;
	int eq = s && w.n == n;
	for (; eq && i < n; i++)
		eq = s[i] == w.s[i];
	rn_str_free(&w);
	return eq;
}

/* the digits of group g as an ASCII string, leading zeros dropped; the value */
static long number(const rn_match *m, int g, char *num, size_t cap)
{
	size_t n, k = 0;
	const uint32_t *s = rn_group(m, g, &n);
	long v = 0;
	for (size_t i = 0; i < n && k + 1 < cap; i++) {
		int d = rn_py_decimal(s[i]);
		if (d < 0 || (!k && !d && i + 1 < n))
			continue;
		num[k++] = (char)('0' + d);
		if (v < 100000000)
			v = v * 10 + d;
	}
	num[k] = 0;
	return v;
}

static int card(rn_str *o, const char *num, enum n2w_case c, enum n2w_gender g)
{
	n2w_opts opt = N2W_DEFAULTS;
	char buf[1024];
	opt.gcase = c;
	opt.gender = g;
	opt.animate = 0;
	opt.fixes = rn_n2w_fixes;
	int r = n2w_ru_cardinal(num, opt, buf, sizeof buf);
	return r < 0 || (size_t)r >= sizeof buf ? put(o, num) : put(o, buf);
}

static int cardv(rn_str *o, long v, enum n2w_case c, enum n2w_gender g)
{
	char num[24];
	snprintf(num, sizeof num, "%ld", v);
	return card(o, num, c, g);
}

static int ordv(rn_str *o, long v, enum n2w_case c, int gender, int plural)
{
	char num[24];
	snprintf(num, sizeof num, "%ld", v);
	return rn_put_ordinal(o, num, c, gender, plural, 1);
}

/* the form of a noun after a number: 1 метр, 2 метра, 5 метров */
static const char *counted(long v, const char *one, const char *few, const char *many)
{
	long d = v % 10, h = v % 100;
	if (h >= 11 && h <= 14)
		return many;
	return d == 1 ? one : d >= 2 && d <= 4 ? few : many;
}

/* nothing but a new sentence after position p: an abbreviation's dot there ends one */
static int ends_sentence(const rn_match *m, size_t p)
{
	size_t q = p;
	while (q < m->n && (m->s[q] == ' ' || m->s[q] == '\t' || m->s[q] == 0xA0))
		q++;
	if (q >= m->n || m->s[q] == '\n')
		return 1;
	return q > p && rn_py_isupper(m->s[q]);
}

/* ---- words around a match ---- */

struct word {
	uint32_t s[48];
	size_t n, start;
};

/* the word that ends before position p, blanks skipped; 0 if punctuation is in between */
static int word_before(const rn_match *m, size_t p, struct word *w)
{
	while (p && rn_py_isspace(m->s[p - 1]))
		p--;
	size_t e = p;
	while (p && (rn_py_isalpha(m->s[p - 1]) || m->s[p - 1] == '-'))
		p--;
	w->n = 0;
	w->start = p;
	if (e == p || e - p >= 48)
		return 0;
	rn_str low = {0};
	if (rn_py_lower(m->s + p, e - p, &low) < 0)
		return 0;
	memcpy(w->s, low.s, (low.n < 47 ? low.n : 47) * 4);
	w->n = low.n < 47 ? low.n : 47;
	rn_str_free(&low);
	return 1;
}

static int word_is(const struct word *w, const char *list)
{
	/* list: " a b c " */
	rn_str l = {0}, k = {0};
	int found = 0;
	if (rn_str_utf8(&l, list) == 0 && rn_str_putc(&k, ' ') == 0 &&
	    rn_str_put(&k, w->s, w->n) == 0 && rn_str_putc(&k, ' ') == 0)
		for (size_t i = 0; !found && i + k.n <= l.n; i++)
			found = !memcmp(l.s + i, k.s, k.n * 4);
	rn_str_free(&l);
	rn_str_free(&k);
	return found;
}

/* the text near the match contains the UTF-8 string (lower case, the text is lowered) */
static int nearby(const rn_match *m, size_t back, size_t forth, const char *what)
{
	size_t a = m->start[0] > back ? m->start[0] - back : 0;
	size_t b = m->end[0] + forth < m->n ? m->end[0] + forth : m->n;
	rn_str low = {0}, k = {0};
	int found = 0;
	/* at a text's start a blank is put in front, so that " word" matches there too */
	if ((a || rn_str_putc(&low, ' ') == 0) && rn_py_lower(m->s + a, b - a, &low) == 0 &&
	    rn_str_utf8(&k, what) == 0)
		for (size_t i = 0; !found && i + k.n <= low.n; i++)
			found = !memcmp(low.s + i, k.s, k.n * 4);
	rn_str_free(&low);
	rn_str_free(&k);
	return found;
}

/* ---- Roman numerals before a noun: "Владимира III степени" ---- */

/* normal forms; 1: a degree or rank, genitive unless a preposition says otherwise */
static const struct {
	const char *lemma;
	int degree;
} ROMAN_NOUNS[] = {
	{"степень", 1},     {"класс", 1},       {"разряд", 1},     {"ранг", 1},
	{"гильдия", 1},     {"созыв", 1},       {"категория", 1},  {"фестиваль", 0},
	{"кинофестиваль", 0}, {"отделение", 0}, {"игра", 0},       {"премия", 0},
	{"конгресс", 0},    {"съезд", 0},       {"конференция", 0}, {"сессия", 0},
	{"симпозиум", 0},   {"конкурс", 0},     {"олимпиада", 0},  {"пятилетка", 0},
	{"дивизион", 0},    {"лига", 0},        {"группа", 1},     {"курс", 0},
	{"этап", 0},        {"тур", 0},         {"раунд", 0},      {"сезон", 0},
	{"форум", 0},       {"чтение", 0},      {"биеннале", 0},   {"салон", 0},
	{"чемпионат", 0},   {"кубок", 0},       {"мемориал", 0},   {"фаза", 0},
	{"стадия", 0},      {"пленум", 0},      {"интернационал", 0}, {"триместр", 0},
	{"ассамблея", 0},   {"Дума", 0},        {"дума", 0},
	{"округ", 0},          {"место", 0},     {"война", 0},
};

struct agree {
	int c, gender, plural, degree;
};

/* the case a preposition asks of what follows, as a mask of n2w cases; 0: not one */
static int prep_cases(const struct word *w)
{
	if (word_is(w, " в во на "))
		return 1 << N2W_LOCT | 1 << N2W_ACCS;
	if (word_is(w, " с со "))
		return 1 << N2W_ABLT | 1 << N2W_GENT;
	if (word_is(w, " к ко по "))
		return 1 << N2W_DATV;
	if (word_is(w, " о об обо при "))
		return 1 << N2W_LOCT;
	if (word_is(w, " за через про "))
		return 1 << N2W_ACCS;
	if (word_is(w, " у из от до для после без около кроме "))
		return 1 << N2W_GENT;
	return 0;
}

/* how a numeral before noun agrees with it; prev: the word in front of the numeral */
static int agreement(const uint32_t *noun, size_t nn, const struct word *prev, struct agree *a)
{
	const cmorphy3_form *f;
	int k = rn_mparse(noun, nn, &f), list = -1, have = 0;
	if (k <= 0)
		return 0;
	int prep = prev && prev->n ? prep_cases(prev) : 0;
	int prev_noun = 0, prev_verb = 0;
	if (prev && prev->n && !prep) {
		const cmorphy3_form *p;
		struct word copy = *prev;
		int pk = rn_mparse(copy.s, copy.n, &p);
		if (pk > 0) {
			prev_noun = rn_pos(p[0].tag) == rn_g.NOUN;
			prev_verb = rn_pos(p[0].tag) == rn_g.VERB;
		}
		k = rn_mparse(noun, nn, &f);
	}
	int best = -1;
	for (int i = 0; i < k; i++) {
		if (rn_pos(f[i].tag) != rn_g.NOUN)
			continue;
		int li = -1;
		for (size_t j = 0; j < sizeof ROMAN_NOUNS / sizeof *ROMAN_NOUNS; j++)
			if (!strcmp(f[i].normal_form, ROMAN_NOUNS[j].lemma))
				li = (int)j;
		if (li < 0)
			continue;
		list = li;
		int c = rn_n2w_case(rn_case(f[i].tag)), sing = rn_number(f[i].tag) == rn_g.sing;
		int score;
		if (prep)
			score = prep >> c & 1 ? (c == N2W_LOCT ? 9 : 8) : 0;
		else if ((ROMAN_NOUNS[li].degree && !prev_verb) || prev_noun)
			score = c == N2W_GENT ? (sing ? 9 : 8) : c == N2W_NOMN ? 4 : 1;
		else if (prev_verb)
			score = c == N2W_ACCS ? 9 : c == N2W_NOMN ? 4 : 1;
		else
			score = c == N2W_NOMN ? 9 : c == N2W_ACCS ? 5 : 1;
		if (score > best) {
			best = score;
			have = 1;
			a->c = c;
			a->plural = !sing;
			a->gender = rn_gender(f[i].tag) == rn_g.femn   ? N2W_FEMN
			            : rn_gender(f[i].tag) == rn_g.neut ? N2W_NEUT
			                                               : N2W_MASC;
			a->degree = ROMAN_NOUNS[list].degree;
		}
	}
	return have;
}

static long roman_of(const rn_match *m, int g)
{
	size_t n;
	const uint32_t *s = rn_group(m, g, &n);
	long v = s ? rn_roman_value(s, n) : -1;
	return v > 0 && v < 4000 ? v : -1;
}

/* 1: the list of numerals, 2: a numeral of it, 3: adjectives, 4: the noun */
static int fix_roman_noun(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word prev, noun;
	struct agree a;
	size_t ls = m->start[1], le = m->end[1];
	size_t ns = m->start[4], ne = m->end[4];
	noun.n = ne - ns < 47 ? ne - ns : 47;
	memcpy(noun.s, m->s + ns, noun.n * 4);
	int hp = word_before(m, ls, &prev);
	if (!agreement(noun.s, noun.n, hp ? &prev : NULL, &a))
		return keep(o, m);
	for (size_t i = ls; i < le;) {
		size_t j = i;
		while (j < le && (m->s[j] == 'I' || m->s[j] == 'V' || m->s[j] == 'X' || m->s[j] == 'L'))
			j++;
		if (j == i) {
			if (rn_str_putc(o, m->s[i++]) < 0)
				return -1;
			continue;
		}
		long v = rn_roman_value(m->s + i, j - i);
		if (v <= 0) {
			if (rn_str_put(o, m->s + i, j - i) < 0)
				return -1;
		} else if (ordv(o, v, (enum n2w_case)a.c, a.gender, a.plural) < 0) {
			return -1;
		}
		i = j;
	}
	return rn_str_put(o, m->s + le, m->end[0] - le);
}

/* the same for Arabic digits: "капитана 1 ранга", "купец 3 гильдии" */
static int fix_rank_digit(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	struct word prev;
	int hp = word_before(m, m->start[1], &prev);
	if (is(m, 2, "степени") || is(m, 2, "степенью") || is(m, 2, "степень")) {
		/* not "3 степени свободы", "в 2 степени" */
		if (!hp || v > 4 ||
		    !(nearby(m, 60, 0, "орден") || nearby(m, 60, 0, "диплом") ||
		      nearby(m, 60, 0, "медал") || nearby(m, 60, 0, "ожог") ||
		      nearby(m, 60, 0, "преми")))
			return keep(o, m);
	}
	if (is(m, 2, "класса") && !(hp && (nearby(m, 30, 0, "капитан") || nearby(m, 30, 0, "орден") ||
	                                   nearby(m, 30, 0, "советник") || nearby(m, 30, 0, "кавалер"))))
		return keep(o, m);
	if (v < 1 || v > 100 || (hp && prep_cases(&prev) == (1 << N2W_DATV)))
		return keep(o, m);
	struct agree a;
	size_t ns = m->start[2], ne = m->end[2];
	if (!agreement(m->s + ns, ne - ns, hp ? &prev : NULL, &a))
		return keep(o, m);
	if (ordv(o, v, (enum n2w_case)a.c, a.gender, a.plural) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return gput(o, m, 2);
}

/* ---- centuries ---- */

/* "в XVIII — начале XIX веков" */
static int fix_century_span(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = roman_of(m, 2), b = roman_of(m, 5);
	if (a < 0 || b < 0)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || ordv(o, a, N2W_LOCT, N2W_MASC, 0) < 0 || gput(o, m, 3) < 0 ||
	    gput(o, m, 4) < 0 || rn_str_putc(o, ' ') < 0 || ordv(o, b, N2W_GENT, N2W_MASC, 0) < 0)
		return -1;
	return put(o, " веков");
}

/* "с конца XV и особенно в XVI веке": group 1 stays, group 2 is the numeral */
static int fix_century_first(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = roman_of(m, 2);
	if (a < 0 || !nearby(m, 0, 60, "век"))
		return keep(o, m);
	return gput(o, m, 1) < 0 ? -1 : ordv(o, a, N2W_GENT, N2W_MASC, 0);
}

/* "80-х гг. XX в." */
static int fix_century_of_years(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = roman_of(m, 2);
	if (a < 0)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || ordv(o, a, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " века") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* ---- rulers and popes: "Хокон V", "Белы IV" ---- */

/* c: Карл, Карла; y: Василий, Василия; a: Бела, Белы; f: female */
static const struct {
	const char *stem;
	char type;
} RULERS[] = {
	{"Хокон", 'c'},    {"Сигурд", 'c'},   {"Улаф", 'c'},     {"Олаф", 'c'},
	{"Магнус", 'c'},   {"Кнуд", 'c'},     {"Харальд", 'c'},  {"Эрик", 'c'},
	{"Кристиан", 'c'}, {"Фредерик", 'c'}, {"Густав", 'c'},   {"Оскар", 'c'},
	{"Карл", 'c'},     {"Людовик", 'c'},  {"Генрих", 'c'},   {"Фридрих", 'c'},
	{"Эдуард", 'c'},   {"Георг", 'c'},    {"Вильгельм", 'c'}, {"Филипп", 'c'},
	{"Альфонс", 'c'},  {"Фердинанд", 'c'}, {"Леопольд", 'c'}, {"Франциск", 'c'},
	{"Болеслав", 'c'}, {"Казимир", 'c'},  {"Сигизмунд", 'c'}, {"Владислав", 'c'},
	{"Стефан", 'c'},   {"Иштван", 'c'},   {"Ласло", 'n'},    {"Ричард", 'c'},
	{"Яков", 'c'},     {"Роберт", 'c'},   {"Давид", 'c'},    {"Иоанн", 'c'},
	{"Педр", 'n'},     {"Жуан", 'c'},     {"Афонсу", 'n'},   {"Мануэл", 'c'},
	{"Хуан", 'c'},     {"Санчо", 'n'},    {"Рамиро", 'n'},   {"Ордоньо", 'n'},
	{"Умберто", 'n'},  {"Виктор", 'c'},   {"Климент", 'c'},  {"Урбан", 'c'},
	{"Бенедикт", 'c'}, {"Иннокент", 'y'}, {"Григор", 'y'},   {"Пи", 'y'},
	{"Василь", 'n'},   {"Васили", 'y'},   {"Юли", 'y'},      {"Бонифаци", 'y'},
	{"Алексе", 'y'},   {"Андрон", 'n'},   {"Андроник", 'c'}, {"Константин", 'c'},
	{"Михаил", 'c'},   {"Мануил", 'c'},   {"Пётр", 'n'},     {"Петр", 'c'},
	{"Александр", 'c'}, {"Николай", 'n'}, {"Павел", 'n'},    {"Иван", 'c'},
	{"Педро", 'n'},    {"Педру", 'n'},    {"Фернанду", 'n'}, {"Фернандо", 'n'},
	{"Альфонсо", 'n'}, {"Энрике", 'n'},   {"Дуарте", 'n'},   {"Диниш", 'c'},
	{"Йиндржих", 'c'}, {"Сагиб", 'c'},    {"Сахиб", 'c'},    {"Девлет", 'c'},
	{"Саадет", 'c'},   {"Ислям", 'c'},    {"Арслан", 'c'},   {"Менгли", 'n'},
	{"Гази", 'n'},
	{"Рамсес", 'c'},   {"Тутмос", 'c'},   {"Аменхотеп", 'c'}, {"Птолеме", 'y'},
	{"Дари", 'y'},     {"Селим", 'c'},    {"Мурад", 'c'},    {"Мехмед", 'c'},
	{"Бел", 'a'},      {"Елизавет", 'f'}, {"Екатерин", 'f'}, {"Изабелл", 'f'},
	{"Анн", 'f'},      {"Маргарит", 'f'}, {"Клеопатр", 'f'}, {"Кристин", 'f'},
};

/* the case and gender of a ruler's name; 0: not a name of the list */
static int ruler_form(const uint32_t *s, size_t n, int *c, int *g)
{
	rn_str st = {0};
	int found = 0;
	for (size_t i = 0; !found && i < sizeof RULERS / sizeof *RULERS; i++) {
		st.n = 0;
		if (rn_str_utf8(&st, RULERS[i].stem) < 0)
			break;
		if (st.n > n || memcmp(st.s, s, st.n * 4))
			continue;
		const uint32_t *e = s + st.n;
		size_t en = n - st.n;
		uint32_t a = en ? e[0] : 0, b = en > 1 ? e[1] : 0;
		if (en > 2)
			continue;
		*g = N2W_MASC;
		switch (RULERS[i].type) {
		case 'c':
			if (!en)
				*c = N2W_NOMN;
			else if (en == 1 && (a == U'а'))
				*c = N2W_GENT;
			else if (en == 1 && a == U'у')
				*c = N2W_DATV;
			else if (a == U'о' && b == U'м')
				*c = N2W_ABLT;
			else if (en == 1 && a == U'е')
				*c = N2W_LOCT;
			else
				continue;
			break;
		case 'y':
			if (en == 1 && (a == U'й'))
				*c = N2W_NOMN;
			else if (en == 2 && a == U'и' && b == U'й')
				*c = N2W_NOMN;
			else if (en == 1 && a == U'я')
				*c = N2W_GENT;
			else if (en == 1 && a == U'ю')
				*c = N2W_DATV;
			else if (a == U'е' && b == U'м')
				*c = N2W_ABLT;
			else if (en == 1 && a == U'и')
				*c = N2W_LOCT;
			else
				continue;
			break;
		case 'a':
		case 'f':
			if (RULERS[i].type == 'f')
				*g = N2W_FEMN;
			if (en == 1 && a == U'а')
				*c = N2W_NOMN;
			else if (en == 1 && (a == U'ы' || a == U'и'))
				*c = N2W_GENT;
			else if (en == 1 && a == U'е')
				*c = N2W_DATV;
			else if (en == 1 && a == U'у')
				*c = N2W_ACCS;
			else if (a == U'о' && b == U'й')
				*c = N2W_ABLT;
			else
				continue;
			break;
		default:
			if (en)
				continue;
			*c = N2W_NOMN;
		}
		found = 1;
	}
	rn_str_free(&st);
	return found;
}

/* 1: the name, 2: the numeral, 3: the day and 4: the month of a date right after */
static int fix_ruler(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *s = rn_group(m, 1, &n);
	long v = roman_of(m, 2);
	int c, g;
	if (v < 0 || v > 40 || !ruler_form(s, n, &c, &g))
		return keep(o, m);
	/* the accusative of a man is the genitive form */
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 ||
	    ordv(o, v, (enum n2w_case)c, g, 0) < 0)
		return -1;
	if (has(m, 3)) {   /* "Александром III 20 января": the date is genitive */
		char num[8];
		long d = number(m, 3, num, sizeof num);
		if (rn_str_putc(o, ' ') < 0 || ordv(o, d, N2W_GENT, N2W_NEUT, 0) < 0 ||
		    rn_str_putc(o, ' ') < 0 || gput(o, m, 4) < 0)
			return -1;
	}
	return 0;
}

/* "Т. 2." → "Том второй", "Том 6 — стр. 35" */
static int fix_volume(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if (v < 1)
		return keep(o, m);
	if (is(m, 1, "Т.")) {
		if (put(o, "Том") < 0)
			return -1;
	} else if (gput(o, m, 1) < 0) {
		return -1;
	}
	return rn_str_putc(o, ' ') < 0 ? -1 : ordv(o, v, N2W_NOMN, N2W_MASC, 0);
}

/* "4-е изд.", "2. доп. изд.", "(1 изд.)", "Фр. изд." */
static int fix_edition(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	int first = m->start[0] == 0 || m->s[m->start[0] - 1] == '\n' ||
	            (m->start[0] > 1 && m->s[m->start[0] - 2] == '.');
	if (has(m, 1)) {
		long v = number(m, 1, num, sizeof num);
		size_t at = o->n;
		if (v < 1 || ordv(o, v, N2W_NOMN, N2W_NEUT, 0) < 0)
			return keep(o, m);
		if (first && at < o->n && o->s[at] >= U'а' && o->s[at] <= U'я')
			o->s[at] -= 32;
		if (rn_str_putc(o, ' ') < 0)
			return -1;
	}
	size_t n;
	const uint32_t *q = rn_group(m, 2, &n);
	for (size_t i = 0; i < n; i++) {
		const char *a = q[i] == U'д'   ? "дополненное "
		                : q[i] == U'п' ? "переработанное "
		                : q[i] == U'и' && i + 1 < n && q[i + 1] == U'с' ? "исправленное "
		                                                               : NULL;
		if (!a)
			continue;
		if (put(o, a) < 0)
			return -1;
		while (i < n && q[i] != '.')
			i++;
	}
	struct word w;
	if (put(o, !has(m, 1) && word_before(m, m->start[0], &w) && word_is(&w, " к ") ? "изданию"
	                                                                        : "издание") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "СНиП" is said as a word, not spelt */
static int fix_literal(const rn_match *m, rn_str *o, void *ctx)
{
	(void)m;
	return put(o, ctx);
}

/* "изд., доп. и перераб.": the words after the edition */
static int fix_edition_after(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *q = rn_group(m, 1, &n);
	if (n > 3 && q[3] == U'.' && (n < 5 || q[4] == U',')) { /* "Изд., испр." */
		if (put(o, q[0] == U'И' ? "Издание" : "издание") < 0 ||
		    rn_str_put(o, q + 4, n - 4) < 0)
			return -1;
	} else if (gput(o, m, 1) < 0) {
		return -1;
	}
	q = rn_group(m, 2, &n);
	for (size_t i = 0; i < n; i++) {
		const char *a = q[i] == U'д'   ? "дополненное"
		                : q[i] == U'п' ? "переработанное"
		                : q[i] == U'и' && i + 1 < n && q[i + 1] == U'с' ? "исправленное"
		                                                               : NULL;
		if (!a) {
			if (rn_str_putc(o, q[i]) < 0)
				return -1;
			continue;
		}
		if (put(o, a) < 0)
			return -1;
		while (i < n && q[i] != '.')
			i++;
	}
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "2 издание" */
static int fix_edition_number(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (v < 1 || ordv(o, v, N2W_NOMN, N2W_NEUT, 0) < 0)
		return keep(o, m);
	return gput(o, m, 2);
}

/* language labels: "(англ. Name)", "лат. ovum", "фр. издание" */
static const struct {
	const char *abbr, *adj, *adverb;
} LANGS[] = {
	{"англ", "английский", "по-английски"},     {"нем", "немецкий", "по-немецки"},
	{"фр", "французский", "по-французски"},     {"франц", "французский", "по-французски"},
	{"исп", "испанский", "по-испански"},        {"лат", "латинский", "по-латыни"},
	{"укр", "украинский", "по-украински"},      {"греч", "греческий", "по-гречески"},
	{"др.-греч", "древнегреческий", "по-древнегречески"},
	{"яп", "японский", "по-японски"},           {"кит", "китайский", "по-китайски"},
	{"рум", "румынский", "по-румынски"},        {"итал", "итальянский", "по-итальянски"},
	{"болг", "болгарский", "по-болгарски"},     {"польск", "польский", "по-польски"},
	{"чеш", "чешский", "по-чешски"},            {"кор", "корейский", "по-корейски"},
	{"швед", "шведский", "по-шведски"},         {"араб", "арабский", "по-арабски"},
	{"эст", "эстонский", "по-эстонски"},        {"белор", "белорусский", "по-белорусски"},
	{"норв", "норвежский", "по-норвежски"},     {"венг", "венгерский", "по-венгерски"},
};

/* 1: the abbreviation, 2: the space after it */
static int fix_language(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n, i;
	const uint32_t *a = rn_group(m, 1, &n);
	rn_str low = {0};
	if (rn_py_lower(a, n, &low) < 0)
		return -1;
	int li = -1;
	for (i = 0; li < 0 && i < sizeof LANGS / sizeof *LANGS; i++) {
		rn_str k = {0};
		if (rn_str_utf8(&k, LANGS[i].abbr) == 0 && k.n == low.n && !memcmp(k.s, low.s, k.n * 4))
			li = (int)i;
		rn_str_free(&k);
	}
	rn_str_free(&low);
	if (li < 0)
		return keep(o, m);
	size_t p = m->end[0];
	while (p < m->n && (m->s[p] == ' ' || m->s[p] == 0xA0 || m->s[p] == U'«' || m->s[p] == '"'))
		p++;
	uint32_t c = p < m->n ? m->s[p] : 0;
	int cyr = c >= 0x400 && c < 0x530;
	int letter = c && rn_py_isalpha(c);
	int korean = !strcmp(LANGS[li].abbr, "кор");
	/* "нем." is "немецкий" only when a word follows: "о нем." is the pronoun */
	if (!strcmp(LANGS[li].abbr, "нем") && m->s[m->end[1]] == '.' &&
	    !(m->start[0] && m->s[m->start[0] - 1] == '(')) {
		struct word w;
		if (word_before(m, m->start[1], &w) && word_is(&w, " о об обо на в во при ")) {
			/* after these a Latin or a lower-case word still makes it a label */
			if (!(letter && (!cyr || c >= U'а')))
				return keep(o, m);
		} else if (!c || c == '\n' || c == '.' || c == '!' || c == '?') {
			if (!word_is(&w, " с со от из "))
				return keep(o, m);
		}
	}
	/* "пер. с англ.", "от др.-греч. μόνος": the preposition asks for the genitive */
	struct word before;
	if (word_before(m, m->start[1], &before)) {
		int from = word_is(&before, " с со ");
		int of = word_is(&before, " от из ");
		int lower = cyr && c >= U'а' && !(p + 1 < m->n && m->s[p + 1] == '.') &&
		            !(c == U'и' && p + 1 < m->n && rn_py_isspace(m->s[p + 1]));
		int and_more = c == U'и' && p + 1 < m->n && rn_py_isspace(m->s[p + 1]);
		if ((from && !lower) || (of && ((letter && !cyr) || and_more)) ||
		    (word_is(&before, " и ") && nearby(m, 40, 0, "ер. с "))) {
			size_t at = o->n;
			if (put(o, LANGS[li].adj) < 0)
				return -1;
			o->n -= 2;   /* "-ий" → "-ого" */
			if (put(o, "ого") < 0)
				return -1;
			if (rn_py_isupper(a[0]) && o->s[at] >= U'а' && o->s[at] <= U'я')
				o->s[at] -= 32;
			return rn_str_put(o, m->s + m->end[1] + 1, m->end[0] - m->end[1] - 1);
		}
	}
	int chain = 0;   /* "исп. и лат. ovum" */
	if (cyr && c == U'и' && p + 1 < m->n && m->s[p + 1] == ' ')
		for (size_t q = p + 2; q < m->n && q < p + 14; q++)
			if (m->s[q] == '.') {
				chain = 1;
				break;
			}
	const char *out = NULL;
	if (chain || (letter && !cyr)) {
		out = LANGS[li].adverb;
	} else if (cyr) {
		if (korean)
			return keep(o, m);   /* "кор." is also a building */
		size_t q = p;
		while (q < m->n && (rn_py_isalpha(m->s[q]) || m->s[q] == '-'))
			q++;
		const cmorphy3_form *f, *af;
		out = LANGS[li].adj;
		int k = rn_mparse(m->s + p, q - p, &f);
		int j = 0;
		while (j < k && rn_pos(f[j].tag) != rn_g.NOUN)
			j++;
		if (j < k) {
			cmorphy3_gset g = rn_gset1(rn_case(f[j].tag));
			if (rn_number(f[j].tag) == rn_g.plur)
				g = rn_gset_or(g, rn_gset1(rn_g.plur));
			else
				g = rn_gset_or(g, rn_gset_or(rn_gset1(rn_g.sing),
				                             rn_gset1(rn_gender(f[j].tag))));
			cmorphy3_form in;
			if (rn_mparse8(LANGS[li].adj, &af) > 0 && rn_minflect(&af[0], g, &in))
				out = in.word;
		}
	} else if (korean) {
		return keep(o, m);
	} else if (m->start[0] && m->s[m->start[0] - 1] == '(' && c == ')') {
		out = LANGS[li].adverb;
	} else {
		out = LANGS[li].adj;
	}
	size_t at = o->n;
	if (put(o, out) < 0)
		return -1;
	if (rn_py_isupper(a[0]) && at < o->n && o->s[at] >= U'а' && o->s[at] <= U'я')
		o->s[at] -= 32;
	if (rn_str_put(o, m->s + m->end[1] + 1, m->end[0] - m->end[1] - 1) < 0)
		return -1;
	return 0;
}

/* Chinese or Japanese characters in Russian text: the voices cannot read them, and the
 * number rules take some for digits; a text with no Cyrillic is left alone */
static int fix_drop_cjk(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = 0; i < m->n; i++)
		if (m->s[i] >= 0x400 && m->s[i] < 0x500)
			return 0;
	return keep(o, m);
}

/* "треки 1-21": the first and the last one */
static int fix_tracks(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if (a < 1 || a >= b)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || put(o, " с ") < 0 || ordv(o, a, N2W_GENT, N2W_MASC, 0) < 0 ||
	    put(o, " по ") < 0)
		return -1;
	return ordv(o, b, N2W_NOMN, N2W_MASC, 0);
}

/* "1:0" is a score, "1:5" after "масштаб" or "соотношение" a ratio; times have two digits,
 * and after an abbreviation it is chapter and verse ("Ин. 3:5"), left as it was */
static int fix_score(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num);
	size_t p = m->start[1];
	while (p && m->s[p - 1] == ' ')
		p--;
	if (p && m->s[p - 1] == '.')
		return keep(o, m);
	int ratio = nearby(m, 40, 0, "масштаб") || nearby(m, 40, 0, "соотношен") ||
	            nearby(m, 40, 0, "пропорц");
	if (cardv(o, a, N2W_NOMN, N2W_MASC) < 0 || put(o, ratio ? " к " : " — ") < 0)
		return -1;
	return cardv(o, b, ratio ? N2W_DATV : N2W_NOMN, N2W_MASC);
}

/* "в Петербурге 1965—2005.": years that no word names, the first and the last */
static int fix_bare_years(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num);
	struct word w;
	if (a >= b || (word_before(m, m->start[1], &w) &&
	               word_is(&w, " в во с со к за на по от до из у между около порядка свыше более "
	                           "менее тираж тиражом цена диапазон номера индекс код годы годах "
	                           "года гг ")))
		return keep(o, m);
	if (ordv(o, a, N2W_NOMN, N2W_MASC, 0) < 0 || put(o, " — ") < 0)
		return -1;
	return ordv(o, b, N2W_NOMN, N2W_MASC, 0);
}

/* "(2017-...)": from that year on */
static int fix_open_years(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	if (rn_str_putc(o, '(') < 0 ||
	    ordv(o, number(m, 1, num, sizeof num), N2W_NOMN, N2W_MASC, 0) < 0)
		return -1;
	return put(o, " — …)");
}

/* "— С. 160—191. — 21—23 с.": the last pages of a reference */
static int fix_last_pages(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num);
	/* a "— С. " earlier in the reference, or the year right before: "2013. — 120—130 с." */
	size_t p = m->start[1];
	int year = p >= 9 && m->s[p - 4] == '.' && m->s[p - 5] >= '0' && m->s[p - 5] <= '9' &&
	           m->s[p - 6] >= '0' && m->s[p - 6] <= '9' && m->s[p - 7] >= '0' && m->s[p - 7] <= '9';
	if (a >= b || (!year && !nearby(m, 120, 0, "— с. ")))
		return keep(o, m);
	if (cardv(o, a, N2W_NOMN, N2W_MASC) < 0 || put(o, " — ") < 0 ||
	    cardv(o, b, N2W_NOMN, N2W_FEMN) < 0)
		return -1;
	if (put(o, b % 10 == 1 && b % 100 != 11 ? " страница"
	           : b % 10 >= 2 && b % 10 <= 4 && (b % 100 < 12 || b % 100 > 14) ? " страницы"
	                                                                        : " страниц") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "f(x)" → "эф от икс" */
static int fix_function(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put(o, is(m, 1, "f") ? "эф от " : "жэ от ") < 0)
		return -1;
	return put(o, is(m, 2, "x") ? "икс" : is(m, 2, "y") ? "игрек" : is(m, 2, "t") ? "тэ" : "эн");
}

/* "August 1, 2017" → "August first, twenty seventeen", which is then read as English */
static int fix_english_date(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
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
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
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

/* "гл. ред. хим. лит." */
static int fix_chief_editorial(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put(o, is(m, 1, "Гл") || is(m, 1, "Г") ? "Главная редакция " : "главная редакция ") < 0)
		return -1;
	if (put(o, is(m, 2, "хим") ? "химической"
	         : is(m, 2, "физ.-мат") ? "физико-математической"
	         : is(m, 2, "мед") ? "медицинской" : "технической") < 0 ||
	    put(o, " литературы") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "СПб.", "с. ш.", "vs.": the words, the dot kept where it ends a sentence */
static int fix_words(const rn_match *m, rn_str *o, void *ctx)
{
	(void)m;
	return put(o, ctx);
}

/* the same, keeping the dot where the abbreviation ends a sentence */
static int fix_words_end(const rn_match *m, rn_str *o, void *ctx)
{
	if (put(o, ctx) < 0)
		return -1;
	if (m->end[0] > m->start[0] && m->s[m->end[0] - 1] == '.' && ends_sentence(m, m->end[0]))
		return rn_str_putc(o, '.');
	return 0;
}

/* "на Минском ш." */
static int fix_highway(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, " шоссе") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "в с. Петрово": 1: the preposition */
static int fix_village(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w = {.n = m->end[1] - m->start[1]};
	rn_str low = {0};
	if (rn_py_lower(m->s + m->start[1], w.n, &low) < 0)
		return -1;
	w.n = low.n < 47 ? low.n : 47;
	memcpy(w.s, low.s, w.n * 4);
	rn_str_free(&low);
	if (gput(o, m, 1) < 0)
		return -1;
	return put(o, word_is(&w, " в во ") ? " селе " : " села ");
}

/* letter names */
static const char *const RU_LETTERS[] = {
	"а", "бэ", "вэ", "гэ", "дэ", "е", "жэ", "зэ", "и", "й", "ка", "эл", "эм", "эн", "о",
	"пэ", "эр", "эс", "тэ", "у", "эф", "ха", "цэ", "чэ", "ша", "ща", "", "ы", "", "э",
	"ю", "я",
};
static const char *const EN_LETTERS[] = {
	"эй", "би", "си", "ди", "и", "эф", "джи", "эйч", "ай", "джей", "кей", "эл", "эм", "эн",
	"оу", "пи", "кью", "ар", "эс", "ти", "ю", "ви", "дабл-ю", "экс", "уай", "зет",
};

static int spell(rn_str *o, uint32_t c)
{
	if (c >= U'А' && c <= U'Я')
		return put(o, RU_LETTERS[c - U'А']);
	if (c >= U'а' && c <= U'я')
		return put(o, RU_LETTERS[c - U'а']);
	if (rn_is_ascii_alpha(c))
		return put(o, EN_LETTERS[(c | 0x20) - 'a']);
	return rn_str_putc(o, c);
}

/* "дом 12/66", "ул. Ленина, 5/2": not a fraction. 1: everything before the numbers,
 * 2, 3: the first number and its letter, 4, 5: the second */
static int fix_house_slash(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	for (int g = 2; g <= 4; g += 2) {
		char num[16];
		long v = number(m, g, num, sizeof num);
		if ((g == 4 && put(o, " дробь ") < 0) || cardv(o, v, N2W_NOMN, N2W_MASC) < 0)
			return -1;
		size_t n;
		const uint32_t *l = rn_group(m, g + 1, &n);
		if (l && n && (rn_str_putc(o, ' ') < 0 || spell(o, l[0]) < 0))
			return -1;
	}
	return 0;
}

/* a map sheet or another designation, "O-54-121-C", "M-36-12-А-б": hyphens make the
 * letters a part of it, never units. 1: the first letter, 2: the numbers, 3: the letters */
static int fix_sheet(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0];) {
		if (rn_py_decimal(m->s[i]) < 0) {
			uint32_t c = m->s[i++];
			if (c == '-' ? rn_str_putc(o, c) < 0 : spell(o, c) < 0)
				return -1;
			continue;
		}
		long v = 0;
		for (; i < m->end[0] && rn_py_decimal(m->s[i]) >= 0; i++)
			v = v * 10 + rn_py_decimal(m->s[i]);
		if (cardv(o, v, N2W_NOMN, N2W_MASC) < 0)
			return -1;
	}
	return 0;
}

/* "приложение I", "таблицу V", "Часть I": a single letter after such a noun is a number.
 * 1: the noun, 2: the space, 3: the numeral */
static int fix_noun_roman(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *s = rn_group(m, 1, &n);
	long v = roman_of(m, 3);
	rn_str low = {0};
	if (v < 0 || rn_py_lower(s, n, &low) < 0)
		return keep(o, m);
	struct word before;
	int prep = word_before(m, m->start[1], &before) ? prep_cases(&before) : 0;
	const cmorphy3_form *f;
	int k = rn_mparse(low.s, low.n, &f), best = -1, score = -1;
	rn_str_free(&low);
	for (int i = 0; i < k; i++) {
		static const char *const DIVISIONS = " часть пункт приложение раздел статья "
			"параграф глава книга ";
		static const char *const NOUNS = " часть пункт приложение раздел статья параграф "
			"глава книга таблица тип серия класс категория степень группа стадия фаза ";
		rn_str lemma = {0};
		struct word w = {.n = 0};
		if (rn_pos(f[i].tag) != rn_g.NOUN || rn_str_utf8(&lemma, f[i].normal_form) < 0)
			continue;
		w.n = lemma.n < 47 ? lemma.n : 47;
		memcpy(w.s, lemma.s, w.n * 4);
		rn_str_free(&lemma);
		/* "группа X", "тип X" are letters more often than tens */
		if (!word_is(&w, m->s[m->start[3]] == 'X' ? DIVISIONS : NOUNS))
			continue;
		int c = rn_n2w_case(rn_case(f[i].tag));
		int here = (rn_animacy(f[i].tag) == rn_g.inan ? 8 : 0) +
		           (rn_number(f[i].tag) == rn_g.sing ? 4 : 0) +
		           (prep ? (prep >> c & 1) * 2 : c == N2W_NOMN);
		if (here > score) {
			score = here;
			best = i;
		}
	}
	if (best < 0)
		return keep(o, m);
	int g = rn_gender(f[best].tag);
	if (gput(o, m, 1) < 0 || gput(o, m, 2) < 0)
		return -1;
	return ordv(o, v, (enum n2w_case)rn_n2w_case(rn_case(f[best].tag)),
	            g == rn_g.femn ? N2W_FEMN : g == rn_g.neut ? N2W_NEUT : N2W_MASC, 0);
}

/* "C. Darwin", "I. Löbl", "V. М. Петров" at the start of a line: an initial, not a list
 * number. 1: the indent, 2: the letter */
static int fix_initial(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	return spell(o, m->s[m->start[2]]);
}

/* "ул. Ленина, 12В": 1: everything before the number, 2: the number, 3: the letter */
static int fix_house(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || gput(o, m, 2) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return spell(o, m->s[m->start[3]]);
}

/* "4DX", "4AD": 1: the digit, 2: the letters */
static int fix_digit_letters(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	/* a name in Latin letters: the digit is English too ("4DX" → "фор ди экс") */
	static const char *const EN[] = {"з+ироу", "уан", "ту", "ср+и", "фор", "файв", "сикс",
		"сэвэн", "эйт", "найн"};
	int one = m->end[1] - m->start[1] == 1 && m->s[m->start[1]] >= '0' && m->s[m->start[1]] <= '9';
	if (one ? put(o, EN[m->s[m->start[1]] - '0']) < 0 : gput(o, m, 1) < 0)
		return -1;
	for (size_t i = m->start[2]; i < m->end[2]; i++)
		if (rn_str_putc(o, ' ') < 0 || spell(o, m->s[i]) < 0)
			return -1;
	return 0;
}

/* letters that read as a unit when not spelled: "CMR, CM" */
static int fix_spelled(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0]; i++)
		if (rn_is_ascii_alpha(m->s[i])) {
			if ((i > m->start[0] && rn_str_putc(o, ' ') < 0) || spell(o, m->s[i]) < 0)
				return -1;
		}
	return 0;
}

/* "CC BY-SA 4.0" */
static int fix_cc(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put(o, "си си бай") < 0)
		return -1;
	if (has(m, 1) && put(o, " эн си") < 0)
		return -1;
	if (has(m, 2) && put(o, is(m, 2, "SA") ? " эс эй" : " эн ди") < 0)
		return -1;
	return gput(o, m, 3);
}

/* "XL в апреле" after a Latin name: the numeral is a number, "в" a preposition */
static int fix_cardinal_roman(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 0);
	return v < 0 ? keep(o, m) : cardv(o, v, N2W_NOMN, N2W_MASC);
}

/* "2009 – 10-е место", "2018 - 11 серия": 1: year, 2: number, 3: suffix, 4: noun */
static int fix_year_place(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long y = number(m, 1, num, sizeof num), v = number(m, 2, num, sizeof num);
	int g = N2W_MASC;
	if (has(m, 4))
		g = is(m, 4, "серия") ? N2W_FEMN : is(m, 4, "место") ? N2W_NEUT : N2W_MASC;
	else if (is(m, 3, "я"))
		g = N2W_FEMN;
	else if (is(m, 3, "е"))
		g = N2W_NEUT;
	struct word w;
	/* "6 апреля 2018 - 1 серия": the year belongs to the date before it */
	int date = word_before(m, m->start[1], &w) &&
	           word_is(&w, " января февраля марта апреля мая июня июля августа сентября "
	                       "октября ноября декабря ");
	if ((date ? gput(o, m, 1) : ordv(o, y, N2W_NOMN, N2W_MASC, 0)) < 0 || put(o, " — ") < 0 ||
	    ordv(o, v, N2W_NOMN, g, 0) < 0)
		return -1;
	if (has(m, 4) && (rn_str_putc(o, ' ') < 0 || gput(o, m, 4) < 0))
		return -1;
	return 0;
}

/* "(1906—1968)", "(2014—2015)": the first and the last year */
static int fix_year_span(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num);
	if (a >= b)
		return keep(o, m);
	if (rn_str_putc(o, '(') < 0 || ordv(o, a, N2W_NOMN, N2W_MASC, 0) < 0 || put(o, " — ") < 0 ||
	    ordv(o, b, N2W_NOMN, N2W_MASC, 0) < 0)
		return -1;
	return rn_str_putc(o, ')');
}

/* "3 место", "4 серия" */
static int fix_place(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	struct word w;
	if (v < 1 || (word_before(m, m->start[1], &w) &&
	              word_is(&w, " осталось всего есть ещё еще было по на в по ")))
		return keep(o, m);
	if (ordv(o, v, N2W_NOMN, is(m, 2, "серия") ? N2W_FEMN : N2W_NEUT, 0) < 0 ||
	    rn_str_putc(o, ' ') < 0)
		return -1;
	return gput(o, m, 2);
}

/* "1-го заместителя", "21-го числа": an ordinal in the genitive */
static int fix_go(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	return ordv(o, v, N2W_GENT, N2W_MASC, 0);
}

/* "1st", "2nd" in Russian text: agrees with the noun after it */
static int fix_english_ordinal(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	size_t p = m->end[0], q;
	while (p < m->n && m->s[p] == ' ')
		p++;
	for (q = p; q < m->n && m->s[q] >= 0x400 && m->s[q] < 0x530;)
		q++;
	if (q == p)
		return keep(o, m);
	const cmorphy3_form *f;
	int c = N2W_NOMN, g = N2W_MASC, pl = 0;
	struct word w;
	int prep = word_before(m, m->start[1], &w) ? prep_cases(&w) : 0;
	int k = rn_mparse(m->s + p, q - p, &f);
	for (int i = 0; i < k; i++) {
		int fc = rn_n2w_case(rn_case(f[i].tag));
		if (rn_pos(f[i].tag) != rn_g.NOUN || (prep && !(prep >> fc & 1)))
			continue;
		c = fc;
		pl = rn_number(f[i].tag) == rn_g.plur;
		g = rn_gender(f[i].tag) == rn_g.femn   ? N2W_FEMN
		    : rn_gender(f[i].tag) == rn_g.neut ? N2W_NEUT
		                                       : N2W_MASC;
		break;
	}
	return ordv(o, v, (enum n2w_case)c, g, pl);
}

/* "требуют 2 правки", "22 матча": the noun is in the form that follows a nominative */
static int fix_paucal(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	long d = v % 10, h = v % 100;
	struct word w;
	size_t colon = m->start[1];
	while (colon && rn_py_isspace(m->s[colon - 1]))
		colon--;
	int listed = colon && m->s[colon - 1] == ':' && h >= 12 && h <= 14;
	int one = d == 1 && h != 11;
	if (!one && !listed && (d < 2 || d > 4 || (h >= 12 && h <= 14)))
		return keep(o, m);
	if (word_before(m, m->start[1], &w) &&
	    word_is(&w, " п пункт пункта пункте ст статья статьи статье статью часть части ч "
	                "глава главы главе раздел раздела разделе стр страница год года "
	                "номер рис таблица таблице "))
		return keep(o, m);
	const cmorphy3_form *f;
	int k;
	/* "глава 2 книги", "матч 2 тура": a number of the noun before it */
	if (word_before(m, m->start[1], &w)) {
		k = rn_mparse(w.s, w.n, &f);
		if (k > 0 && rn_pos(f[0].tag) == rn_g.NOUN && rn_number(f[0].tag) == rn_g.sing &&
		    (rn_case(f[0].tag) == rn_g.nomn || rn_case(f[0].tag) == rn_g.accs))
			return keep(o, m);
	}
	k = rn_mparse(m->s + m->start[2], m->end[2] - m->start[2], &f);
	if (one) {
		/* a feminine noun in the nominative: "одна правка" */
		if (k <= 0 || rn_pos(f[0].tag) != rn_g.NOUN || rn_gender(f[0].tag) != rn_g.femn ||
		    rn_case(f[0].tag) != rn_g.nomn || rn_number(f[0].tag) != rn_g.sing)
			return keep(o, m);
		if (cardv(o, v, N2W_NOMN, N2W_FEMN) < 0 || rn_str_putc(o, ' ') < 0)
			return -1;
		return gput(o, m, 2);
	}
	int gent = 0, plural_gent = 0, femn = 0;
	static const char *const DATES[] = {"январь", "февраль", "март", "апрель", "май", "июнь",
	                                    "июль", "август", "сентябрь", "октябрь", "ноябрь",
	                                    "декабрь"};
	for (int i = 0; i < k; i++) {
		if (rn_pos(f[i].tag) != rn_g.NOUN)
			continue;
		/* dates and years are ordinals: "23 ноября", "1992 года" */
		if (v >= 100 && !strcmp(f[i].normal_form, "год"))
			return keep(o, m);
		for (size_t j = 0; v <= 31 && j < sizeof DATES / sizeof *DATES; j++)
			if (!strcmp(f[i].normal_form, DATES[j]))
				return keep(o, m);
		if (rn_case(f[i].tag) == rn_g.gent && rn_number(f[i].tag) == rn_g.sing && !gent) {
			gent = 1;
			femn = rn_gender(f[i].tag) == rn_g.femn;
		}
		if (rn_case(f[i].tag) == rn_g.gent && rn_number(f[i].tag) == rn_g.plur)
			plural_gent = 1;
	}
	if (!gent || plural_gent)
		return keep(o, m);
	if (cardv(o, v, N2W_NOMN, femn ? N2W_FEMN : N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return gput(o, m, 2);
}

/* a weight "г" after a number: "самки 845—975 г", "Массой 60 г." */
static int fix_grams(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	struct word w;
	/* R61: "масса" of the sentence before says nothing about this "г." */
	rn_match s = *m;
	for (size_t i = m->start[0]; i > 1 && i + 80 > m->start[0]; i--)
		if (i < m->n && rn_py_isupper(m->s[i]) && rn_py_isspace(m->s[i - 1]) &&
		    (m->s[i - 2] == '.' || m->s[i - 2] == '!' || m->s[i - 2] == '?')) {
			s.s += i;
			s.n -= i;
			s.start[0] -= i;
			s.end[0] -= i;
			break;
		}
	/* whole words: "повесть" has "вес" */
	int weight = nearby(&s, 80, 0, " масс") || nearby(&s, 80, 0, " вес ") ||
	             nearby(&s, 80, 0, " веса") || nearby(&s, 80, 0, " весом") ||
	             nearby(&s, 80, 0, " весит") || nearby(&s, 80, 0, " самк") ||
	             nearby(&s, 80, 0, " самц") || nearby(&s, 80, 0, " порци") ||
	             nearby(&s, 80, 0, " унц") || nearby(&s, 60, 40, " кг");
	if (!weight)
		return keep(o, m);
	/* "в 1990 г", "с 1990 г", "до 1990 г": a year */
	if (word_before(m, m->start[1], &w) && word_is(&w, " в с к до после около от ") &&
	    v >= 1000 && v <= 2100 && !nearby(m, 25, 0, "масс") && !nearby(m, 25, 0, " веса"))
		return keep(o, m);
	/* "2016 г. (до 57 кг)": "кг" alone does not make a year a weight */
	if (v >= 1500 && v <= 2100 && !nearby(&s, 60, 0, " масса ") && !nearby(&s, 60, 0, " массой") &&
	    !nearby(&s, 60, 0, " массы ") && !nearby(&s, 60, 0, " весом") &&
	    !nearby(&s, 60, 0, " весит") && !nearby(&s, 60, 0, " вес ") && !nearby(&s, 60, 0, " веса "))
		return keep(o, m);
	if (gput(o, m, 1) < 0 || gput(o, m, 2) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(v, "грамм", "грамма", "граммов")) < 0)
		return -1;
	return m->s[m->end[0] - 1] == '.' && ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "(903 г.)": a year in brackets */
static int fix_year_bracket(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (rn_str_putc(o, '(') < 0 || ordv(o, v, N2W_NOMN, N2W_MASC, 0) < 0)
		return -1;
	return put(o, " год)");
}

/* "7\"": inches, unless it closes a quotation */
static int fix_inches(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int straight = 0, curly = 0;
	for (size_t i = 0; i < m->start[0]; i++) {
		if (m->s[i] == '"' && !(i && rn_py_isdecimal(m->s[i - 1])))
			straight++;
		else if (m->s[i] == U'“' || m->s[i] == U'„')
			curly++;
		else if (m->s[i] == U'”' && curly)
			curly--;
	}
	if ((m->s[m->start[2]] == '"' && (straight & 1)) || (m->s[m->start[2]] != '"' && curly))
		return keep(o, m);
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	/* "58°54′52″": after minutes these are seconds */
	size_t p = m->start[1];
	while (p && rn_py_isspace(m->s[p - 1]))
		p--;
	int degrees = 0;   /* without them "5′7″" is feet and inches */
	for (size_t i = p; i && i + 10 > p; i--)
		degrees |= m->s[i - 1] == U'°';
	if (p && m->s[p - 1] == U'′' && degrees)
		return put(o, counted(v, "секунда", "секунды", "секунд"));
	return put(o, counted(v, "дюйм", "дюйма", "дюймов"));
}

/* "т. 1—4" → "тома", "в 30 т." → "томах", "29 т." → "томов" among books */
static int fix_tonnes_volumes(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	int in = has(m, 1); /* "в 30 т.", "у 4 т." */
	if (!in && !nearby(m, 40, 40, "кн.") && !nearby(m, 40, 40, "доп.") &&
	    !nearby(m, 40, 40, "соч") && !nearby(m, 40, 40, "собр") && !nearby(m, 40, 20, "изд"))
		return keep(o, m);
	if (gput(o, m, 1) < 0 || gput(o, m, 2) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, in ? (v % 10 == 1 && v % 100 != 11 ? "томе" : "томах")
	              : counted(v, "том", "тома", "томов")) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "12 кн.", "4 доп.", "332 муж.", "14 л. илл.", "128 с." */
static const struct {
	const char *abbr, *one, *few, *many;
} COUNTED[] = {
	{"кн", "книга", "книги", "книг"},
	{"доп", "дополнительный", "дополнительных", "дополнительных"},
	{"муж", "мужчина", "мужчины", "мужчин"},
	{"жен", "женщина", "женщины", "женщин"},
	{"л", "лист", "листа", "листов"},
};

static int fix_counted(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	int i = 0;
	while (i < 4 && !is(m, 2, COUNTED[i].abbr))
		i++;
	if (i < 4) {
		int gender = i == 0 || i == 3 ? N2W_FEMN : N2W_MASC;
		if (cardv(o, v, N2W_NOMN, gender) < 0)
			return -1;
	} else if (gput(o, m, 1) < 0) {
		return -1;
	}
	if (rn_str_putc(o, ' ') < 0 || put(o, counted(v, COUNTED[i].one, COUNTED[i].few,
	                                              COUNTED[i].many)) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "в 3 д.": a play in three acts */
static int fix_acts(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_LOCT, N2W_NEUT) < 0 ||
	    put(o, v == 1 ? " действии" : " действиях") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "в VI ч.": a part of the genealogy book */
static int fix_part(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 2);
	if (v < 0)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || ordv(o, v, N2W_ACCS, N2W_FEMN, 0) < 0)
		return -1;
	return put(o, " часть");
}

/* "№ 2352-I" */
static int fix_number_roman(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 2);
	if (v < 0)
		return keep(o, m);
	return gput(o, m, 1) < 0 || put(o, " — ") < 0 ? -1 : cardv(o, v, N2W_NOMN, N2W_MASC);
}

/* digits of a code: leading zeros by name, up to 4 digits as a number, longer ones by
 * threes */
static int code_digits(rn_str *o, const uint32_t *s, size_t n)
{
	for (size_t i = 0; i < n;) {
		size_t rest = n - i, chunk = rest <= 4 && (!i || rest < 4) ? rest : rest == 4 ? 2 : 3;
		if (i && rn_str_putc(o, ' ') < 0)
			return -1;
		while (chunk && s[i] == '0') {
			if (put(o, "ноль") < 0 || (--chunk && rn_str_putc(o, ' ') < 0))
				return -1;
			i++;
		}
		char num[8];
		size_t k = 0;
		for (; k < chunk; k++)
			num[k] = (char)('0' + rn_py_decimal(s[i++]));
		num[k] = 0;
		if (k && card(o, num, N2W_NOMN, N2W_MASC) < 0)
			return -1;
		if (!k && i < n && rn_str_putc(o, ' ') < 0)
			return -1;
	}
	return 0;
}

/* the body of a DOI, a standard's or a book's number: digit groups, letters, separators */
static int code(rn_str *o, const uint32_t *s, size_t n, const char *dot, const char *slash,
                const char *dash)
{
	for (size_t i = 0; i < n;) {
		uint32_t c = s[i];
		size_t j = i;
		if (rn_py_isdecimal(c)) {
			while (j < n && rn_py_isdecimal(s[j]))
				j++;
			if ((o->n && o->s[o->n - 1] != ' ' && rn_str_putc(o, ' ') < 0) ||
			    code_digits(o, s + i, j - i) < 0)
				return -1;
		} else if (rn_py_isalpha(c)) {
			while (j < n && rn_py_isalpha(s[j]))
				j++;
			if (o->n && o->s[o->n - 1] != ' ' && rn_str_putc(o, ' ') < 0)
				return -1;
			if (j - i <= 2) {
				for (size_t k = i; k < j; k++)
					if ((k > i && rn_str_putc(o, ' ') < 0) || spell(o, s[k]) < 0)
						return -1;
			} else if (rn_str_put(o, s + i, j - i) < 0) {
				return -1;
			}
		} else {
			const char *t = c == '.' ? dot : c == '/' ? slash : c == '-' || c == U'–' ? dash : " ";
			if (put(o, t) < 0)
				return -1;
			j = i + 1;
		}
		i = j;
	}
	return 0;
}

static int fix_doi(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (has(m, 1) && put(o, "ди о ай ") < 0)
		return -1;
	return code(o, m->s + m->start[2], m->end[2] - m->start[2], " точка ", " слэш ",
	            " дефис ");
}

/* "ISSN 0042-8736", "ISBN 978-5-02-036254-8" */
static int fix_isbn(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put(o, is(m, 1, "ISSN") ? "ай эс эс эн " : "ай эс би эн ") < 0)
		return -1;
	return code(o, m->s + m->start[2], m->end[2] - m->start[2], ", ", " ", ", ");
}

/* "СНиП 2.05.03-84": numbers of a standard, not a date */
static int fix_standard(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return code(o, m->s + m->start[2], m->end[2] - m->start[2], " ", " дробь ", " — ");
}

/* "RU2162544C2" */
static int fix_patent(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return code(o, m->s + m->start[0], m->end[0] - m->start[0], " ", " ", " ");
}

/* sports times "1.48,51", "4.25.32": minutes, seconds and hundredths */
static int fix_sports_time(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long mi = number(m, 1, num, sizeof num), se = number(m, 2, num, sizeof num),
	     hu = number(m, 3, num, sizeof num);
	if ((m->s[m->end[2]] == '.' && !nearby(m, 40, 0, "рекорд") &&
	                     !nearby(m, 40, 0, "время") && !nearby(m, 40, 0, "результат")))
		return keep(o, m);
	if (cardv(o, mi, N2W_NOMN, N2W_FEMN) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(mi, "минута", "минуты", "минут")) < 0 || rn_str_putc(o, ' ') < 0 ||
	    cardv(o, se, N2W_NOMN, N2W_FEMN) < 0 || put(o, " и ") < 0)
		return -1;
	if (m->s[m->start[3]] == '0' && put(o, "ноль ") < 0)
		return -1;
	return cardv(o, hu, N2W_NOMN, N2W_FEMN);
}

/* "с 10.00 до 19.00": 1: с, 2: hour, 3: minutes, 4: до, 5: hour, 6: minutes */
static int fix_clock(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || gput(o, m, 2) < 0 || rn_str_putc(o, ':') < 0 ||
	    gput(o, m, 3) < 0 || gput(o, m, 4) < 0 || gput(o, m, 5) < 0 ||
	    rn_str_putc(o, ':') < 0)
		return -1;
	return gput(o, m, 6);
}

/* "к 850-летия": the compound's first part is the genitive of the number */
static int fix_anniversary(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (v < 2 || v > 100000)
		return keep(o, m);
	rn_str t = {0};
	long th = v / 1000, rest = v % 1000;
	int r = 0;
	if (th) {
		if (th > 1)
			r |= cardv(&t, th, N2W_GENT, N2W_FEMN);
		r |= put(&t, rest ? (th == 1 ? "тысяча " : "тысяч ") : "тысяче");
	}
	if (rest == 100)
		r |= put(&t, "сто");
	else if (rest)
		r |= cardv(&t, rest, N2W_GENT, N2W_MASC);
	if (rest != 100 && rest % 100 == 90 && t.n > 1)
		t.s[t.n - 1] = U'о';   /* "девяностолетие" */
	for (size_t i = 0; !r && i < t.n; i++)
		if (t.s[i] != ' ')
			r = rn_str_putc(o, t.s[i]);
	rn_str_free(&t);
	if (r < 0 || put(o, "лети") < 0)
		return -1;
	return gput(o, m, 2);
}

/* "5,5/10": a mark out of ten */
static int fix_mark(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, " из ") < 0)
		return -1;
	return gput(o, m, 2);
}

/* "12/9/2025", "10/31/2014" */
static int fix_slash_date(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16], out[40];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num),
	     y = number(m, 3, num, sizeof num);
	if (b > 12 && a <= 12) {
		long t = a;
		a = b;
		b = t;
	}
	if (a < 1 || a > 31 || b < 1 || b > 12)
		return keep(o, m);
	snprintf(out, sizeof out, "%02ld.%02ld.%ld", a, b, y);
	return put(o, out);
}

/* "1998/99", "2016/17": a season over two years */
static int fix_season(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long y = number(m, 1, num, sizeof num), z = number(m, 2, num, sizeof num);
	if (z > 99 ? z != y + 1 : (y + 1) % 100 != z)
		return keep(o, m);
	int c = N2W_NOMN;
	struct word w;
	if (word_before(m, m->start[1], &w)) {
		if (word_is(&w, " в во сезоне сезонах "))
			c = N2W_LOCT;
		else if (word_is(&w, " с со сезона сезонов до после года "))
			c = N2W_GENT;
	}
	if (ordv(o, y, (enum n2w_case)c, N2W_MASC, 0) < 0 || put(o, " — ") < 0)
		return -1;
	return ordv(o, z, (enum n2w_case)c, N2W_MASC, 0);
}

/* "(90 %)": the nominative in brackets */
static int fix_percent_bracket(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (rn_str_putc(o, '(') < 0 || cardv(o, v, N2W_NOMN, N2W_MASC) < 0 ||
	    rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(v, "процент", "процента", "процентов")) < 0)
		return -1;
	return rn_str_putc(o, ')');
}

/* "купюры в 1, 3, 5 и 10 рублей": 1: the preposition, 2: the list */
static int fix_value_list(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	int femn = m->s[m->start[3]] == U'к';
	for (size_t i = m->start[2]; i < m->end[2];) {
		size_t j = i;
		while (j < m->end[2] && rn_py_isdecimal(m->s[j]))
			j++;
		if (j == i) {
			if (rn_str_putc(o, m->s[i++]) < 0)
				return -1;
			continue;
		}
		char num[16];
		size_t k = 0;
		for (; k < j - i && k < 15; k++)
			num[k] = (char)('0' + rn_py_decimal(m->s[i + k]));
		num[k] = 0;
		if (card(o, num, N2W_NOMN, femn ? N2W_FEMN : N2W_MASC) < 0)
			return -1;
		i = j;
	}
	return rn_str_put(o, m->s + m->end[2], m->end[0] - m->end[2]);
}

/* "каждые 2–3 года" */
static int fix_every(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if (gput(o, m, 1) < 0 || cardv(o, a, N2W_NOMN, N2W_MASC) < 0 || put(o, " — ") < 0)
		return -1;
	return cardv(o, b, N2W_NOMN, N2W_MASC);
}

/* "X год" for the year of a publication: "М.: Наука, 2005." */
/* "48 p." → "48 страниц" */
static int fix_page_count(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(v, "страница", "страницы", "страниц")) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "«Манас» II и III степеней": each of the two in the singular */
static int fix_two_degrees(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int a = roman_of(m, 1), b = roman_of(m, 3);
	if (a <= 0 || b <= 0)
		return keep(o, m);
	if (ordv(o, a, N2W_GENT, N2W_FEMN, 0) < 0 || gput(o, m, 2) < 0 ||
	    ordv(o, b, N2W_GENT, N2W_FEMN, 0) < 0)
		return -1;
	return gput(o, m, 4);
}

static int fix_add_year(const rn_match *m, rn_str *o, void *ctx)
{
	return keep(o, m) < 0 ? -1 : put(o, ctx);
}

/* "1950.968 с.", "2014. — 128 с.": 1: year, 2: between, 3: pages */
static int fix_pages_after_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 3, num, sizeof num);
	if (gput(o, m, 1) < 0 || put(o, " год. ") < 0 || (has(m, 2) && put(o, "— ") < 0) ||
	    gput(o, m, 3) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(v, "страница", "страницы", "страниц")) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "С. 160—191" */
static int fix_pages_range(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put(o, "Страницы ") < 0)
		return -1;
	return gput(o, m, 1);
}

/* "ТЮЗе", "МХАТа": read as a word, not by letters */
static int fix_word_acronym(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (rn_str_putc(o, m->s[m->start[1]]) < 0)
		return -1;
	return rn_py_lower(m->s + m->start[1] + 1, m->end[1] - m->start[1] - 1, o);
}

/* «Рус3»: a digit in a name in quotes is not a footnote mark */
static int fix_name_digit(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 ? -1 : gput(o, m, 2);
}

/* ---- names with diacritics: by the sounds of the language the letters point to ---- */

struct sound {
	const char *from, *to;
};

/* tried in order at each position; a leading ^ only at the start of the word, a trailing
 * $ only at its end */
static const struct sound GERMAN[] = {
	{"tsch", "ч"}, {"sch", "ш"}, {"^sp", "шп"}, {"^st", "шт"}, {"chs", "кс"}, {"ch", "х"},
	{"ck", "к"}, {"ph", "ф"}, {"th", "т"}, {"qu", "кв"}, {"eu", "ой"}, {"äu", "ой"},
	{"ei", "ай"}, {"ie", "и"}, {"ö", "ё"}, {"^ö", "э"}, {"ü", "ю"}, {"ä", "е"}, {"ß", "с"},
	{"w", "в"}, {"v", "ф"}, {"z", "ц"}, {"tz", "ц"}, {"j", "й"}, {"h", "х"}, {"c", "к"},
	{0},
};
static const struct sound SPANISH[] = {
	{"ch", "ч"}, {"ll", "й"}, {"qu", "к"}, {"gue", "ге"}, {"gui", "ги"}, {"ge", "хе"},
	{"gi", "хи"}, {"ce", "се"}, {"ci", "си"}, {"ñ", "нь"}, {"ya", "я"}, {"j", "х"},
	{"z", "с"}, {"h", ""}, {"c", "к"}, {"v", "в"}, {"á", "а"}, {"é", "е"}, {"í", "и"},
	{"ó", "о"}, {"ú", "у"}, {0},
};
static const struct sound CZECH[] = {
	{"ch", "х"}, {"č", "ч"}, {"ř", "рж"}, {"š", "ш"}, {"ž", "ж"}, {"ě", "е"}, {"ů", "у"},
	{"ý", "и"}, {"ď", "дь"}, {"ť", "ть"}, {"ň", "нь"}, {"c", "ц"}, {"h", "х"}, {"j", "й"},
	{"á", "а"}, {"é", "е"}, {"í", "и"}, {0},
};
static const struct sound ROMANIAN[] = {
	{"ș", "ш"}, {"ş", "ш"}, {"ț", "ц"}, {"ţ", "ц"}, {"ă", "э"}, {"â", "ы"}, {"î", "ы"},
	{"ce", "че"}, {"ci", "чи"}, {"ge", "дже"}, {"gi", "джи"}, {"c", "к"}, {"j", "ж"},
	{0},
};
static const struct sound JAPANESE[] = {
	{"shi", "си"}, {"sho", "сё"}, {"shō", "сё"}, {"shu", "сю"}, {"shū", "сю"},
	{"sha", "ся"}, {"chi", "ти"}, {"cho", "тё"}, {"chō", "тё"}, {"ji", "дзи"},
	{"jo", "дзё"}, {"jō", "дзё"}, {"tsu", "цу"}, {"yo", "ё"}, {"yō", "ё"}, {"yu", "ю"},
	{"yū", "ю"}, {"ya", "я"}, {"ō", "о"}, {"ū", "у"}, {"ā", "а"}, {"ē", "э"}, {0},
};
/* the letters no table above has */
static const struct sound LATIN[] = {
	{"a", "а"}, {"b", "б"}, {"c", "к"}, {"d", "д"}, {"e", "е"}, {"f", "ф"}, {"g", "г"},
	{"h", "х"}, {"i", "и"}, {"j", "дж"}, {"k", "к"}, {"l", "л"}, {"m", "м"}, {"n", "н"},
	{"o", "о"}, {"p", "п"}, {"q", "к"}, {"r", "р"}, {"s", "с"}, {"t", "т"}, {"u", "у"},
	{"v", "в"}, {"w", "в"}, {"x", "кс"}, {"y", "и"}, {"z", "з"}, {"é", "е"}, {"è", "е"},
	{"ê", "е"}, {"ë", "е"}, {"à", "а"}, {"á", "а"}, {"â", "а"}, {"ô", "о"}, {"ó", "о"},
	{"ç", "с"}, {"î", "и"}, {"ï", "и"}, {"í", "и"}, {"ú", "у"}, {"ù", "у"}, {"û", "у"},
	{"ø", "ё"}, {"å", "о"}, {"æ", "э"}, {"œ", "э"}, {"ł", "в"}, {"ń", "нь"}, {"ś", "сь"},
	{"ź", "зь"}, {"ż", "ж"}, {"ą", "он"}, {"ę", "эн"}, {"č", "ч"}, {"š", "ш"}, {"ž", "ж"},
	{"ı", "ы"}, {"ş", "ш"}, {"ș", "ш"}, {"ğ", "г"}, {"đ", "дж"}, {"þ", "т"}, {"ð", "д"},
	{0},
};

/* the UTF-8 pattern matches the lowered word at i: the length matched */
static size_t sound_at(const uint32_t *w, size_t n, size_t i, const char *from)
{
	const unsigned char *p = (const unsigned char *)from;
	size_t k = i;
	if (*p == '^') {
		if (i)
			return 0;
		p++;
	}
	while (*p) {
		if (*p == '$')
			return k == n ? k - i : 0;
		uint32_t c = *p++;
		if (c >= 0xC0) {
			int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
			c &= 0x3F >> more;
			while (more--)
				c = c << 6 | (*p++ & 0x3F);
		}
		if (k >= n || w[k] != c)
			return 0;
		k++;
	}
	return k - i;
}

static int has_any(const uint32_t *w, size_t n, const uint32_t *set)
{
	for (size_t i = 0; i < n; i++)
		for (const uint32_t *p = set; *p; p++)
			if (w[i] == *p)
				return 1;
	return 0;
}

/* the Latin letter under the mark; 0: not one of these */
static uint32_t unmarked(uint32_t c)
{
	static const struct {
		uint32_t base;
		const uint32_t *marked;
	} MARKS[] = {
		{'a', U"āăąǎȁȃạảấầẩẫậắằẳẵặãȧäå"}, {'b', U"ḃḅɓ"},  {'c', U"ćĉċ"},   {'d', U"ďḋḍđ"},
		{'e', U"ĕėęȅȇẹẻẽếềểễệēə"},        {'g', U"ĝğġģǧ"}, {'h', U"ĥħḥḫ"},  {'i', U"ĩīĭįǐȉȋịỉ"},
		{'j', U"ĵ"},                      {'k', U"ķǩḳ"},   {'l', U"ĺļľŀḷḹ"}, {'m', U"ṁṃ"},
		{'n', U"ņňṅṇṉŋ"},                 {'o', U"ŏőǒǫȍȏọỏốồổỗộớờởỡợơõ"},
		{'r', U"ŕŗřȑȓṙṛṝ"},               {'s', U"ŝṡṣ"},   {'t', U"ţťŧṫṭṯ"},
		{'u', U"ũŭůűųǔȕȗụủứừửữựưū"},      {'w', U"ŵẃẅ"},   {'y', U"ŷÿỳỵỷỹý"}, {'z', U"ẑẓ"},
	};
	for (size_t i = 0; i < sizeof MARKS / sizeof *MARKS; i++)
		for (const uint32_t *p = MARKS[i].marked; *p; p++)
			if (*p == c)
				return MARKS[i].base;
	return 0;
}

static int fix_diacritic(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	const uint32_t *s = m->s + m->start[0];
	size_t n = m->end[0] - m->start[0];
	rn_str low = {0};
	int upper = 0, marked = 0;
	for (size_t i = 0; i < n; i++) {
		if (rn_py_isupper(s[i]))
			upper++;
		if (s[i] > 0x7F)
			marked = 1;
	}
	if (!marked || n > 40)
		return keep(o, m);
	if (rn_py_lower(s, n, &low) < 0)
		return -1;
	const struct sound *tab = has_any(low.s, low.n, U"öäüß")  ? GERMAN
	                          : has_any(low.s, low.n, U"čřěůďťň") ? CZECH
	                          : has_any(low.s, low.n, U"ñáíóú") ? SPANISH
	                          : has_any(low.s, low.n, U"șşțţă")   ? ROMANIAN
	                          : has_any(low.s, low.n, U"ōū")      ? JAPANESE
	                                                              : NULL;
	int r = 0;
	if (upper == (int)n && n > 1) {   /* "ČSFD": by letters */
		for (size_t i = 0; !r && i < low.n; i++) {
			uint32_t c = low.s[i];
			if (i)
				r = rn_str_putc(o, ' ');
			if (!r)
				r = rn_is_ascii_alpha(c) ? spell(o, c)
				    : put(o, c == U'č'   ? "чэ"
				             : c == U'š' ? "эш"
				             : c == U'ž' ? "жэ"
				                         : "");
		}
		rn_str_free(&low);
		return r;
	}
	size_t at = o->n;
	for (size_t i = 0; !r && i < low.n;) {
		size_t len = 0;
		const char *to = NULL;
		for (int t = 0; t < 2 && !to; t++) {
			const struct sound *d = t ? LATIN : tab;
			for (; d && d->from; d++)
				if ((len = sound_at(low.s, low.n, i, d->from))) {
					to = d->to;
					break;
				}
		}
		/* an initial "e" is "э" */
		if (!i && low.s[0] == 'e' && len == 1)
			to = "э";
		if (low.s[i] >= 0x300 && low.s[i] < 0x370) {
			i++;
			continue;
		}
		if (!to && low.s[i] > 0x7F) {
			uint32_t base = unmarked(low.s[i]);
			for (const struct sound *d = LATIN; base && !to && d->from; d++)
				if (sound_at(&base, 1, 0, d->from)) {
					to = d->to;
					len = 1;
				}
		}
		if (to) {
			r = put(o, to);
			i += len;
		} else {
			r = rn_str_putc(o, low.s[i++]);
		}
	}
	if (!r && upper && at < o->n && o->s[at] >= U'а' && o->s[at] <= U'я')
		o->s[at] -= 32;
	rn_str_free(&low);
	return r;
}

/* ---- readings of the 100-article check (2026-12-27) ---- */

/* "12 (23) декабря": old and new style */
static int fix_two_styles(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num);
	if (a < 1 || a > 31 || b < 1 || b > 31)
		return keep(o, m);
	int c = N2W_GENT;
	struct word w;
	if (word_before(m, m->start[1], &w)) {
		if (word_is(&w, " к ко "))
			c = N2W_DATV;
		else if (word_is(&w, " по на "))
			c = N2W_ACCS;
	}
	if (ordv(o, a, (enum n2w_case)c, N2W_NEUT, 0) < 0 || put(o, " (") < 0 ||
	    ordv(o, b, (enum n2w_case)c, N2W_NEUT, 0) < 0 || put(o, ") ") < 0)
		return -1;
	return gput(o, m, 3);
}

/* "(с 2019)": years, not counts */
static int fix_since(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long y = number(m, 2, num, sizeof num);
	if (rn_str_putc(o, '(') < 0 || gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 ||
	    ordv(o, y, is(m, 1, "по") ? N2W_ACCS : N2W_GENT, N2W_MASC, 0) < 0)
		return -1;
	return rn_str_putc(o, ')');
}

/* "в 150 км к юго-востоку": at that distance, the prepositional */
static int fix_distance(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	struct word w;
	if (word_before(m, m->start[1], &w) &&
	    word_is(&w, " дистанция дистанцию дистанции разница разницу длиной протяжённостью "
	                "расстояние марафон гонка пробег трасса маршрут участок забег заезд "))
		return keep(o, m);
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_LOCT, N2W_MASC) < 0)
		return -1;
	return put(o, v % 10 == 1 && v % 100 != 11 ? " километре" : " километрах");
}

/* "3,2 V6": the number stays nominative after a fraction */
static int fix_engine(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	return put(o, "ви ") < 0 ? -1 : cardv(o, v, N2W_NOMN, N2W_MASC);
}

/* "51-й пехотный", "51-м пехотным": the adjective after the number says the case */
static int fix_ordinal_adjective(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	const cmorphy3_form *f;
	int k = rn_mparse(m->s + m->start[3], m->end[3] - m->start[3], &f);
	if (k <= 0 || rn_pos(f[0].tag) != rn_g.ADJF || rn_number(f[0].tag) != rn_g.sing)
		return keep(o, m);
	int c;
	struct word w;
	if (is(m, 2, "й")) {
		if (rn_case(f[0].tag) != rn_g.nomn && rn_case(f[0].tag) != rn_g.accs)
			return keep(o, m);
		c = N2W_NOMN;
	} else {
		if (rn_case(f[0].tag) != rn_g.ablt ||
		    (word_before(m, m->start[1], &w) && word_is(&w, " к ко по ")))
			return keep(o, m);
		c = N2W_ABLT;
	}
	/* group 3 is only looked at */
	return ordv(o, v, (enum n2w_case)c, N2W_MASC, 0) < 0 ? -1 : rn_str_putc(o, ' ');
}

/* "в 1-й городской больнице": "городской" is masculine too, the noun decides */
static int fix_ordinal_feminine(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	const cmorphy3_form *f;
	int k = rn_mparse(m->s + m->start[3], m->end[3] - m->start[3], &f);
	if (k <= 0 || rn_pos(f[0].tag) != rn_g.NOUN || rn_gender(f[0].tag) != rn_g.femn ||
	    rn_number(f[0].tag) != rn_g.sing || rn_case(f[0].tag) == rn_g.nomn ||
	    rn_case(f[0].tag) == rn_g.accs)
		return keep(o, m);
	/* the oblique feminine forms are all alike: "первой" */
	return ordv(o, v, N2W_GENT, N2W_FEMN, 0) < 0 ? -1 : rn_str_putc(o, ' ');
}

/* "21-й и 23-й армий", "5-й и 6-й резервные батальоны": each in the singular, in the case
 * of the plural noun and in its gender */
static int fix_ordinal_pair(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 3, num, sizeof num);
	const cmorphy3_form *f;
	int k = rn_mparse(m->s + m->start[5], m->end[5] - m->start[5], &f);
	for (int i = 0; i < k; i++) {
		if (rn_pos(f[i].tag) != rn_g.NOUN || rn_number(f[i].tag) != rn_g.plur)
			continue;
		if (rn_case(f[i].tag) != rn_g.nomn && rn_case(f[i].tag) != rn_g.accs &&
		    rn_case(f[i].tag) != rn_g.gent)
			continue;
		/* "резервные батальоны": the adjective is not genitive */
		int c = rn_case(f[i].tag) == rn_g.gent ? N2W_GENT : N2W_NOMN;
		int g = rn_gender(f[i].tag) == rn_g.femn   ? N2W_FEMN
		        : rn_gender(f[i].tag) == rn_g.neut ? N2W_NEUT
		                                           : N2W_MASC;
		if (ordv(o, a, (enum n2w_case)c, g, 0) < 0 || gput(o, m, 2) < 0 ||
		    ordv(o, b, (enum n2w_case)c, g, 0) < 0 || gput(o, m, 4) < 0)
			return -1;
		return gput(o, m, 5);
	}
	return keep(o, m);
}

/* "Ээл2", "Щэл1": a digit glued to a short word no dictionary has is a model, not a
 * footnote mark */
static int fix_model_digit(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	const uint32_t *w = m->s + m->start[1];
	size_t n = m->end[1] - m->start[1];
	const cmorphy3_form *f;
	/* "Рус" is in the dictionary only as a short adjective */
	if (rn_word_is_known(w, n) && !(rn_mparse(w, n, &f) > 0 && rn_tag_has(f[0].tag, "ADJS")))
		return keep(o, m);
	return gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 ? -1 : gput(o, m, 2);
}

/* "Т. V." */
static int fix_volume_roman(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 2);
	if (v < 0 || v > 60)
		return keep(o, m);
	if (put(o, m->s[m->start[1]] == U'Т' ? "Том " : "том ") < 0)
		return -1;
	return ordv(o, v, N2W_NOMN, N2W_MASC, 0);
}

/* "H1A1B6", "26A5353q": letters and numbers by turns, no units among them */
static int fix_letter_digits(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0]; i++) {
		int digit = rn_py_isdecimal(m->s[i]);
		if (i > m->start[0] && (!digit || !rn_py_isdecimal(m->s[i - 1])) &&
		    rn_str_putc(o, ' ') < 0)
			return -1;
		if (digit ? rn_str_putc(o, m->s[i]) < 0 : spell(o, m->s[i]) < 0)
			return -1;
	}
	return 0;
}

/* "41К-020": a road; a leading zero is read */
static int fix_road(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num);
	uint32_t c = m->s[m->start[2]];
	if (cardv(o, a, N2W_NOMN, N2W_MASC) < 0 ||
	    put(o, c == U'К' ? " ка" : c == U'Н' ? " эн" : c == U'Р' ? " эр" : " а") < 0)
		return -1;
	size_t i = m->start[3];
	for (; i + 1 < m->end[3] && m->s[i] == '0'; i++)
		if (put(o, " ноль") < 0)
			return -1;
	long b = number(m, 3, num, sizeof num);
	return rn_str_putc(o, ' ') < 0 ? -1 : cardv(o, b, N2W_NOMN, N2W_MASC);
}

/* "12ч 29м 46,70с" */
static int fix_hours_minutes(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long h = number(m, 1, num, sizeof num), mi = number(m, 2, num, sizeof num);
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(h, "час", "часа", "часов")) < 0 || rn_str_putc(o, ' ') < 0 ||
	    gput(o, m, 2) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(mi, "минута", "минуты", "минут")) < 0)
		return -1;
	if (!has(m, 3))
		return 0;
	int fraction = 0;
	for (size_t i = m->start[3]; i < m->end[3]; i++)
		fraction |= !rn_py_isdecimal(m->s[i]);
	long s = number(m, 3, num, sizeof num);
	if (rn_str_putc(o, ' ') < 0 || gput(o, m, 3) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return put(o, fraction ? "секунды" : counted(s, "секунда", "секунды", "секунд"));
}

/* "3 ДМ": Deutsche Mark, not decimetres */
static int fix_marks(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return put(o, counted(v, "немецкая марка", "немецкие марки", "немецких марок"));
}

/* "52 000 000 св. лет": light years */
static int fix_light_years(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return put(o, is(m, 1, "год")      ? "световой "
	              : is(m, 1, "годам")  ? "световым "
	              : is(m, 1, "годами") ? "световыми "
	                                   : "световых ");
}

/* "— 363 с." closing a reference: pages */
static int fix_reference_pages(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if (gput(o, m, 1) < 0 || gput(o, m, 2) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(v, "страница", "страницы", "страниц")) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* ---- the rules, in order ---- */

#define R "[IVXL]+"
#define ROMAN "(?<![\\p{L}\\p{N}])"
#define MONTH "(?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|" \
	      "ноября|декабря)"
#define ADDR "(?<![\\p{L}\\p{N}])(?:ул\\.|улиц\\p{Ll}*|пр\\.|пр-т|просп\\.|проспект\\p{Ll}*|" \
	     "пер\\.|переул\\p{Ll}*|пл\\.|площад\\p{Ll}*|наб\\.|набережн\\p{Ll}*|ш\\.|шоссе|" \
	     "д\\.|дом\\p{Ll}{0,2}|корп\\.|бульвар\\p{Ll}*|б-р)"

static const struct rule {
	const char *re;
	rn_repl_fn fn;
	const char *ctx;
} RULES[] = {
	{"(?m:^)([ \\t]*)([IVXCDM])(?=\\.\\s?(?:\\p{Latin}{2}|\\p{Latin}\\.|\\p{Lu}\\.))", fix_initial, NULL},
	{"(?<![\\p{L}\\p{N}])((?:(?i:дом\\p{Ll}{0,2}|д\\.)\\s?(?:№\\s?)?|(?i:ул\\.|улиц\\p{Ll}*|пер\\.|"
	 "переул\\p{Ll}*|пр\\.|пр-т|просп\\.|проспект\\p{Ll}*|пл\\.|площад\\p{Ll}*|наб\\.|набережн\\p{Ll}*|"
	 "бульвар\\p{Ll}*|б-р|шоссе|ш\\.|проезд\\p{Ll}*)(?:\\s?[«\"]?(?:\\p{Lu}[\\p{L}-]*\\.?\\s?){1,3}[»\"]?\\s?,?|\\s?,)\\s?"
	 "(?:(?:д\\.|дом\\p{Ll}{0,2})\\s?)?))(\\d{1,4})([а-дА-Д]?)\\s?/\\s?(\\d{1,4})([а-дА-Д]?)"
	 "(?![\\p{L}\\p{N}/]|[.,]\\p{N}|\\s(?:дол|част|стоимост|площад|га|км|кв))", fix_house_slash, NULL},
	{"(?<![\\p{L}\\p{N}-])([A-Z])((?:-\\d{1,4}){1,4})((?:-(?:[A-ZА-ЯЁ]|[а-г]))+)(?![\\p{L}\\p{N}-])",
	 fix_sheet, NULL},
	/* characters that only confuse */
	/* readings of the 100-article check */
	{"(?<=\\d )c\\.(?![\\p{L}])", fix_words, "с."},
	{"(?<![\\p{L}\\p{N}])([$€£]) (?=\\d)", NULL, "\\1"},
	{"([,(]\\s?)°[CС](?![\\p{L}])", NULL, "\\1градусы Цельсия"},
	{"(?<![\\p{N}.,])(\\d{1,2}) ?ч ?(\\d{1,2}) ?м(?![\\p{L}²³])(?: ?(\\d{1,2}(?:[.,]\\d+)?) ?с(?![\\p{L}]))?", fix_hours_minutes, NULL},
	{"(\\d\\s*[—–-]\\s*\\d+(?:[.,]\\d+)?) л\\.\\s?с\\.(?=\\s+[А-ЯЁ]|\\s*$)", NULL, "\\1 лошадиных сил."},
	{"(\\d\\s*[—–-]\\s*\\d+(?:[.,]\\d+)?) л\\.\\s?с\\.", NULL, "\\1 лошадиных сил"},
	{"(?<![\\p{L}])св\\. (?=(лет|года|годах|годам|годами|год)(?![\\p{L}]))", fix_light_years, NULL},
	{"(?<![\\p{L}\\p{N}])(\\d{1,4}) ДМ(?![\\p{L}])", fix_marks, NULL},
	{"((?:млн|млрд|тыс)\\.?) ДМ(?![\\p{L}\\p{N}])", NULL, "\\1 немецких марок"},
	{"(\\d)-cm-(?=\\p{L})", NULL, "\\1-сантиметровый "},
	{"(№\\s?\\d+)-пр(?![\\p{L}])", NULL, "\\1 пэ эр"},
	{"(№\\s?\\d+)-р(?![\\p{L}])", NULL, "\\1 эр"},
	{"(?<![\\p{L}\\p{N}])(\\d{2})([КНРА])-(\\d{3})(?![\\p{L}\\p{N}])", fix_road, NULL},
	{"(?<![\\p{L}\\p{N}°′″])N (?=\\d{1,6}(?![\\d°]|[.,]\\d))", fix_words, "номер "},
	{"(?<![\\p{L}\\p{N}])Opera(?![\\p{L}\\p{N}])", fix_words, "Опера"},
	{"(?<![\\p{L}\\p{N}])V(\\d{1,2})(?![\\p{L}\\p{N}]|[.,]\\d)", fix_engine, NULL},
	{"(?<![\\p{L}\\p{N}.,])(?:(?:[A-Z]\\d{1,2}){3,}|\\d{1,4}[A-Z]\\d{3,}[a-z]?)(?![\\p{L}\\p{N}])", fix_letter_digits, NULL},
	{"(?<![\\p{L}\\p{N}])(\\d{1,4})\\s?[xх]\\s?(?=\\d{1,4}(?![\\p{L}\\p{N}]))", NULL, "\\1 на "},
	{"(?<![\\p{L}\\p{N}«-])([А-ЯЁ][а-яё]{1,3})(\\d{1,2})(?![\\p{L}\\p{N}])", fix_model_digit, NULL},
	{"(?<![\\p{L}])(Т\\.|[Тт]ом) ([IVXL]+)(?![\\p{L}\\p{N}])", fix_volume_roman, NULL},
	{"(?<![\\p{N}.,/])(\\d{1,2}) \\((\\d{1,2})\\) (" MONTH ")", fix_two_styles, NULL},
	{"\\((с|по|до) (1\\d{3}|20\\d\\d)\\)", fix_since, NULL},
	{"(?<![\\p{L}])([Вв] )(\\d{1,4}) км(?= (?:к (?:северу|югу|западу|востоку|северо-|юго-)|на (?:север|юг|запад|восток|северо-|юго-)|южнее|севернее|восточнее|западнее|юго-|северо-))", fix_distance, NULL},
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})-й(\\s+и\\s+)(\\d{1,3})-й((?:\\s+\\p{Ll}+(?:ые|ие|ых|их)){0,2}\\s+)(\\p{Ll}+)(?![\\p{L}])", fix_ordinal_pair, NULL},
	{"(?<![\\p{L}\\p{N}.,/—–-])(\\d{1,3})-(й|м) (?=([а-яё]+(?:ый|ий|ым|им))(?![\\p{L}]))", fix_ordinal_adjective, NULL},
	{"(?<![\\p{L}\\p{N}.,/—–-])(\\d{1,3})-й (?=([а-яё]+(?:ой|ей)) ([а-яё]+)(?![\\p{L}]))", fix_ordinal_feminine, NULL},
	{"(?<![\\p{L}])([Уу] \\d{1,2}) ч\\.(?=\\s*[,:;.\\[—)]|$)", NULL, "\\1 частях"},
	{"([Мм]ежду )(\\d{1,2})\\.([0-5]\\d)(\\s+и\\s+)(\\d{1,2})\\.([0-5]\\d)(?![\\p{N}]|\\.\\d)", fix_clock, NULL},
	{"[↗↘]\\s*(?=\\d)", fix_words, ""},
	{"(?<![\\p{Latin}\\p{N}])c(?= \\d{1,2} " MONTH ")", fix_words, "с"},
	{"\\s*\\[неопр\\.[^\\]\\n]*\\]", fix_words, ""},
	/* footnote marks "[5]", before "[" becomes "(" and R51 keeps it */
	{"[ \\t]*(?<![A-Za-z0-9_])\\[\\s*\\d{1,3}(?:\\s*[,—–-]\\s*\\d{1,3})*\\s*\\]", fix_words, ""},
	{"(?<=\\S) //(?= \\S)", fix_words, "."},
	{"(?<=\\S) / (?=(?i:под|пер|ред|сост|отв)\\b)", fix_words, ", "},
	{"(?<![\\p{L}.])СПб\\.?(?![\\p{L}])", fix_words_end, "Санкт-Петербург"},
	/* codes, before anything reads their digits */
	{"(?<![\\p{L}\\p{N}/.])((?i:doi):?\\s*)?(10\\.\\d{4,9}/[^\\s]*[^\\s.,;:)\\]»\"])",
	 fix_doi, NULL},
	{"(?<![\\p{L}])(ISBN|ISSN)(?:-1[03])?:?\\s*((?:\\d[\\d-]{6,}[\\dXХ]))(?![\\p{L}\\p{N}])",
	 fix_isbn, NULL},
	{"(?<![\\p{L}])(СНиП|СанПиН|ГОСТ(?: Р)?|ОСТ|СП|РД)\\s+(\\d+(?:[.-]\\d+)+)(?![\\p{L}\\p{N}])",
	 fix_standard, NULL},
	{"(?<![\\p{L}\\p{N}])(?:RU|US|EP|SU)\\d{5,}[A-CС]\\d?(?![\\p{L}\\p{N}])", fix_patent, NULL},
	/* initials written together: "А.С.Пушкина" */
	{"(?<![\\p{L}.])([А-ЯЁ]|Дж)\\.(?=(?:[А-ЯЁ]|Дж)\\.)", NULL, "\\1. "},
	{"(?<![\\p{L}])([А-ЯЁ]|Дж)\\.(?=[А-ЯЁ]\\p{Ll}+)", NULL, "\\1. "},
	/* "ш." is шоссе only in lower case (rn-address.c); here after its adjective */
	{"([А-ЯЁ]\\p{Ll}+(?:ом|ое|ому|им)) ш\\.", fix_highway, NULL},
	{"(?<![\\p{L}])(в|во|В|Во|из|Из|близ|у|около|под|Под) с\\. (?=[А-ЯЁ]\\p{Ll})", fix_village,
	 NULL},
	{"(?<=[°′″\\d])\\s*с\\.\\s*ш\\.", fix_words_end, " северной широты"},
	{"(?<=[°′″\\d])\\s*ю\\.\\s*ш\\.", fix_words_end, " южной широты"},
	{"(?<=[°′″\\d])\\s*в\\.\\s*д\\.", fix_words_end, " восточной долготы"},
	{"(?<=[°′″\\d])\\s*з\\.\\s*д\\.", fix_words_end, " западной долготы"},
	/* editors and editions */
	{"(?<![\\p{L}])([Гг]л?)\\.\\s?ред\\.\\s?(хим|физ\\.-мат|мед|техн)\\.\\s?лит\\.",
	 fix_chief_editorial, NULL},
	{"(?<![\\p{L}])Гл\\.\\s?ред\\.", fix_words, "Главный редактор"},
	{"(?<![\\p{L}])гл\\.\\s?ред\\.", fix_words, "главный редактор"},
	{"(?<![\\p{L}])Отв\\.\\s?ред\\.", fix_words, "Ответственный редактор"},
	{"(?<![\\p{L}])отв\\.\\s?ред\\.", fix_words, "ответственный редактор"},
	{"(?<![\\p{L}])Под\\s+ред\\.", fix_words, "Под редакцией"},
	{"(?<![\\p{L}])под\\s+ред\\.", fix_words, "под редакцией"},
	{"(?<![\\p{L}])СНиП(?=(?:а|у|ом|е|ы|ов|ам|ами|ах)?(?![\\p{L}]))", fix_literal, "снип"},
	{"(?<![\\p{L}])СанПиН(?=(?:а|у|ом|е|ы|ов|ам|ами|ах)?(?![\\p{L}]))", fix_literal, "санпин"},
	{"(?<![\\p{L}])((?:[Ии]зд\\.(?:\\s*\\d{1,3}-е)?|[Ии]здание),\\s*)"
	 "((?:доп|перераб|испр)\\.(?:(?:\\s*и\\s+|,?\\s*)(?:доп|перераб|испр)\\.)*)",
	 fix_edition_after, NULL},
	{"(?<![\\p{L}])(?:(\\d{1,3})(?:-е|-ое|\\.)?\\s*)?((?:(?:доп|перераб|испр)\\.(?:\\s*и)?\\s*)*)"
	 "изд\\.(?![\\p{L}-])", fix_edition, NULL},
	{"(?<![\\p{L}\\p{N}.,-])(\\d{1,3})(\\s+)(?=изд(?:ание|ания)(?![\\p{L}]))", fix_edition_number, NULL},
	{"(?<![\\p{L}-])((?i:англ|нем|фр|франц|исп|лат|укр|др\\.-греч|греч|яп|кит|рум|итал|болг|"
	 "польск|чеш|кор|швед|араб|эст|белор|норв|венг))\\.(?![\\p{L}-])\\s*", fix_language, NULL},
	{"[ \\t]*\\((?:по-японски|по-китайски|по-корейски)\\s*[\\p{Han}\\p{Hiragana}\\p{Katakana}\\p{Hangul}ー・]+"
	 "(?:\\s+[\\p{Han}\\p{Hiragana}\\p{Katakana}\\p{Hangul}ー・]+)*\\s*\\)", fix_words, ""},
	{"[\\p{Han}\\p{Hiragana}\\p{Katakana}\\p{Hangul}ー・]+", fix_drop_cjk, NULL},
	{"(?<![\\p{L}])([Тт]реки|[Ээ]пизоды) (\\d{1,2})\\s*[—–-]\\s*(\\d{1,2})(?![\\p{N}])", fix_tracks,
	 NULL},
	{"(?<![\\p{L}\\p{N}:.,])(\\d{1,3}):(\\d)(?![\\p{N}:]|[.,]\\p{N})", fix_score, NULL},
	{"(?<![\\p{L}\\p{N}])([fg])\\(([xytn])\\)", fix_function, NULL},
	{"(?<=\\p{Cyrillic}) ?→ ?(?=\\p{Cyrillic})", fix_words, " — "},
	{"(?<![\\p{L}])(January|February|March|April|May|June|July|August|September|October|"
	 "November|December) (\\d{1,2}), (1[6-9]\\d\\d|20\\d\\d)(?![\\p{N}])", fix_english_date, NULL},
	{"(?<![\\p{L}])St\\.(?= \\p{Lu}\\p{Ll})", fix_words, "Saint"},
	{"((?:[Зз]рител(?:ей|и)|[Пп]осещаемость|[Вв]местимость)\\s*[:—–-]?\\s*\\d{1,3}),(?=\\d{3}(?!\\p{N}))",
	 NULL, "\\1"},
	{"\\((1\\d{3}|20\\d\\d)\\s*[—–-]\\s*(?:\\.\\.\\.|…)\\)", fix_open_years, NULL},
	{"(?<=[—–] )(\\d{1,4})[—–-](\\d{1,4}) с\\.", fix_last_pages, NULL},
	/* volumes, pages, counts */
	{"(?<![\\p{L}\\p{N}.,—–-])(\\d{1,4}) p\\.(?![\\p{L}])", fix_page_count, NULL},
	{"(?<![\\p{L}])(Т\\.|[Тт]ом) (\\d{1,3})(?=\\s*(?:[.—]|– |,|\\)|$))", fix_volume, NULL},
	{"(?<![\\p{L}])т\\.\\s*(?=\\d+\\s*[—–-]\\s*\\d)", fix_words, "тома "},
	{"(?<![\\p{L}\\p{N}.,])([ВвУу] )?(\\d{1,3}) т\\.(?![\\p{L}])", fix_tonnes_volumes, NULL},
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,4}) (кн|доп|муж|жен)\\.(?![\\p{L}])", fix_counted, NULL},
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,4}) (л)\\.(?=\\s*(?:илл|ил\\.|табл|карт|черт|факс|портр))",
	 fix_counted, NULL},
	{"(?<=листов |лист |листа )(?:илл|ил)\\.", fix_words, "иллюстраций"},
	{"([Вв] )(\\d{1,2}) д\\.(?![\\p{L}])(?!\\s*\\d)", fix_acts, NULL},
	{"(?<![\\p{L}])([Вв] )(" R ") ч\\.", fix_part, NULL},
	{"(?<![\\p{N}])((?:19|20)\\d\\d)\\.(\\s*—\\s*)?(\\d{2,4})\\s*с\\.(?![\\p{L}])",
	 fix_pages_after_year, NULL},
	{"((?:\\. |^)— ?)(\\d{2,4}) с\\.(?![\\p{L}])", fix_reference_pages, NULL},
	{"(?<![\\p{L}])[СC]\\.\\s*(?=\\d)(\\d+\\s*[—–-]\\s*\\d+)", fix_pages_range, NULL},
	{"(?<![\\p{L}])pp\\.\\s*(?=\\d)", fix_words, "страницы "},
	{"(?<![\\p{L}])p\\.\\s*(?=\\d)", fix_words, "страница "},
	{"(?<![\\p{L}])vol\\.\\s*(?=[\\dIVX])", fix_words, "том "},
	{"(?<![\\p{L}])vs\\.?(?![\\p{L}])", fix_words, "против"},
	/* eingetragener Verein, "V" is not the Roman five */
	{"(?<![\\p{L}\\p{N}.])e\\. ?V(?:\\.|(?![\\p{L}\\p{N}]))", fix_words_end, "э фау"},
	{"(№\\s*\\d+)-(" R ")(?![\\p{L}\\p{N}])", fix_number_roman, NULL},
	{"(?<![\\p{N}])(\\d{1,4}) (?i:чел)\\.\\s*/\\s*км²", NULL,
	 "\\1 человек на квадратный километр"},
	{"(?<![\\p{L}])чел\\.\\s*/\\s*(?:км²|кв\\.\\s*км)", fix_words,
	 "человек на квадратный километр"},
	/* centuries */
	{"(?<![\\p{L}])([Вв]о? )(" R ")(\\s*[—–-]\\s*)(начале|конце|середине|первой половине|"
	 "второй половине) (" R ") (?:веков|вв\\.)", fix_century_span, NULL},
	{"((?:начал[аеуо]|конц[аеу]|середин[аеыу]|половин[аеыу]|трет[ьи]|четверт[ьи])\\s+)(" R ")"
	 "(?=\\s+(?:и|—|–)\\s)", fix_century_first, NULL},
	{"((?:гг\\.|годы|годах|годов|года)\\s+)(" R ")\\s+в\\.(?!\\s?в\\.)", fix_century_of_years,
	 NULL},
	/* numerals before their noun */
	{"(?<![\\p{L}])(" R ")((?:\\s*\\(\\d{4}\\))?\\s*(?:и|,)\\s*)(" R ")(\\s+степеней)",
	 fix_two_degrees, NULL},
	{ROMAN "((" R ")(?:\\s*(?:,|и|—|–|-)\\s*" R ")*)\\s+"
	 "((?:\\p{L}+(?:ой|ый|ий|ая|яя|ое|ее|ые|ие|ого|его|ом|ем|ых|их|ому|ему|ым|им|ую|юю|ыми|ими)"
	 "\\s+){0,3}?)((?i:степен\\p{Ll}*|класс\\p{Ll}{0,3}|разряд\\p{Ll}{0,3}|ранг\\p{Ll}{0,3}|"
	 "гильди\\p{Ll}{1,3}|созыв\\p{Ll}{0,3}|категори\\p{Ll}{1,3}|(?:кино)?фестивал\\p{Ll}{1,3}|"
	 "отделени\\p{Ll}{1,3}|игр\\p{Ll}{0,3}|преми\\p{Ll}{1,3}|конгресс\\p{Ll}{0,3}|"
	 "съезд\\p{Ll}{0,3}|конференци\\p{Ll}{1,3}|сесси\\p{Ll}{1,3}|симпозиум\\p{Ll}{0,3}|"
	 "конкурс\\p{Ll}{0,3}|олимпиад\\p{Ll}{0,3}|пятилет\\p{Ll}{1,3}|дивизион\\p{Ll}{0,3}|"
	 "лиг\\p{Ll}{1,3}|групп\\p{Ll}{0,3}|курс\\p{Ll}{0,3}|этап\\p{Ll}{0,3}|тур\\p{Ll}{0,3}|"
	 "раунд\\p{Ll}{0,3}|сезон\\p{Ll}{0,3}|форум\\p{Ll}{0,3}|чтени\\p{Ll}{1,3}|биеннале|"
	 "салон\\p{Ll}{0,3}|чемпионат\\p{Ll}{0,3}|куб[ко]\\p{Ll}{0,3}|мемориал\\p{Ll}{0,3}|"
	 "фаз\\p{Ll}{0,3}|стади\\p{Ll}{1,3}|пленум\\p{Ll}{0,3}|интернационал\\p{Ll}{0,3}|"
	 "триместр\\p{Ll}{0,3}|округ\\p{Ll}{0,3}|мест\\p{Ll}{0,2}|войн\\p{Ll}{0,2}|ассамбле\\p{Ll}{1,3}|дум\\p{Ll}{1,3}))(?![\\p{L}])",
	 fix_roman_noun, NULL},
	{"(?<![\\p{L}\\p{N}.,/-])(?<!\\p{N}[—–])(\\d{1,2}) (ранга|гильдии|созыва|разряда|степени|"
	 "степенью|класса)(?![\\p{L}])", fix_rank_digit, NULL},
	{"(?<![\\p{L}])([А-ЯЁ]\\p{Ll}+) (" R ")(?![\\p{L}\\p{N}])(?: (\\d{1,2}) (" MONTH "))?",
	 fix_ruler, NULL},
	{"(?<![\\p{L}-])(\\p{L}{3,12})( )([IVX])(?![\\p{L}\\p{N}]|-\\p{L}|\\.\\s?(?:\\p{Latin}|\\p{Lu}\\.)|"
	 "\\s?[a-z]|\\s+(?:в\\.|вв\\.|век|столет)|\\s?(?:[—–-]|,|и)\\s?[IVXL\\d])", fix_noun_roman, NULL},
	{"(?<=[A-Za-z] )" R "(?= в " MONTH "| в (?:январе|феврале|марте|апреле|мае|июне|июле|"
	 "августе|сентябре|октябре|ноябре|декабре))", fix_cardinal_roman, NULL},
	{"(?<![\\p{L}])Х{2,3}(?= (?:лет|года|раз|дней)(?![\\p{L}]))", fix_words, "тридцать"},
	/* Latin names and letters */
	{"(?<![\\p{L}\\p{N}.])(\\d{1,2})(DX|AD)(?![\\p{L}\\p{N}])", fix_digit_letters, NULL},
	{"(?<![\\p{L}\\p{N}])F/(?=\\d)", fix_words, "эф "},
	{"(?<![\\p{L}\\p{N}/.])(?<!\\p{N} )(?:CMR|CM|MM|ML|MDI|MD|CD|DC|CV|XC|DI|MI|LI|DVI|MCI|CC(?!-[а-яё]| (?:лет|век|годо|BY)))(?![\\p{L}\\p{N}/²³])", fix_spelled,
	 NULL},
	{"(?<![\\p{L}])CC[ -]BY(-NC)?(?:-(SA|ND))?((?: \\d\\.\\d)?)(?![\\p{L}])", fix_cc, NULL},
	{"(?<![\\p{L}\\p{N}])\\p{Latin}{2,}(?![\\p{L}\\p{N}])", fix_diacritic, NULL},
	{"(?<![\\p{L}])(ТЮЗ|МХАТ|ГУМ|ЦУМ|ВУЗ|МИД|ЗАГС)(?=[аеуы]\\p{Ll}?(?![\\p{L}]))",
	 fix_word_acronym, NULL},
	{"«([А-ЯЁ]\\p{Ll}+)(\\d{1,2})»", fix_name_digit, NULL},
	/* numbers */
	{ADDR "([^;\\n]{0,40}?(?<![\\p{N}]))()", NULL, NULL},   /* placeholder, see HOUSE */
	{"((?:19|20)\\d\\d)\\s*[—–-]\\s*(\\d{1,3})-(е|я|й)(?= (?:место|серия|сезон|эпизод|$))",
	 fix_year_place, NULL},
	{"((?:19|20)\\d\\d)\\s*[—–-]\\s*(\\d{1,3})() (серия|место|сезон|эпизод)(?![\\p{L}])",
	 fix_year_place, NULL},
	{"(?<![\\p{L}\\p{N}.,—–/№-])(\\d{1,3}) (место|серия)(?![\\p{L}])", fix_place, NULL},
	{"(?<![\\p{L}\\p{N}.,—–/№-])(\\d{1,2})-го(?![\\p{L}])", fix_go, NULL},
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})(?:st|nd|rd|th)(?![\\p{L}\\p{N}])", fix_english_ordinal,
	 NULL},
	{"(?<![\\p{L}\\p{N}.,:/№—–-])(?<!\\p{N} )(\\d{1,4}) "
	 "([а-яё]{3,})(?![\\p{L}-])", fix_paucal, NULL},
	{"\\((\\d{3,4}) г\\.\\)", fix_year_bracket, NULL},
	{"\\((1\\d{3}|20\\d\\d)\\s*[—–-]\\s*(1\\d{3}|20\\d\\d)\\)", fix_year_span, NULL},
	{"(?<![\\p{L}\\p{N}.,:/№—–-])(1[5-9]\\d\\d|20\\d\\d)\\s*[—–-]\\s*(1[5-9]\\d\\d|20\\d\\d)"
	 "(?=\\s*(?:[.;)]|$))", fix_bare_years, NULL},
	{"(?<![\\p{L}\\p{N}])((?:\\d+\\s*[—–-]\\s*)?)(\\d{1,4}) г(?:\\.(?!\\s?г\\.)|(?=[,;)]))",
	 fix_grams, NULL},
	{"(?<![\\p{L}\\p{N}])(\\d{1,2}(?:[.,]\\d)?)([\"”″])(?![\\p{L}\\p{N}])", fix_inches, NULL},
	{"(?<![\\p{N}.:])(\\d{1,2})\\.([0-5]\\d),(\\d\\d)(?![\\p{N}])", fix_sports_time, NULL},
	{"(?<![\\p{N}.:])(\\d{1,2})\\.([0-5]\\d)\\.(\\d\\d)(?![\\p{N}]|\\.\\p{N})", fix_sports_time, NULL},
	{"(?<![\\p{L}])([Сс]о? )(\\d{1,2})\\.([0-5]\\d)(\\s*(?:до|по|—|–|-)\\s*)(\\d{1,2})\\."
	 "([0-5]\\d)(?![\\p{N}]|\\.\\d)", fix_clock, NULL},
	{"(?<![\\p{L}])[Пп]о н\\.\\s?в\\.", fix_words_end, "по настоящее время"},
	{"(?<![\\p{L}])(?:н/в|н\\.\\s?в\\.)(?![\\p{L}])", fix_words_end, "настоящее время"},
	{"(?<![\\p{N}.,])(\\d{1,5})-лети(\\p{Ll}+)", fix_anniversary, NULL},
	{"(?<![\\p{N}.,/])(\\d{1,2}[.,]\\d)\\s*/\\s*(10|100|5)(?![\\p{N}/]|[.,]\\p{N})", fix_mark, NULL},
	{"(?<![\\p{N}/.])(\\d{1,2})/(\\d{1,2})/((?:19|20)\\d\\d)(?![\\p{N}/])", fix_slash_date,
	 NULL},
	{"(?<![\\p{N}/.,])((?:19|20)\\d\\d)/((?:19|20)?\\d\\d)(?![\\p{N}/.,]\\d)(?![\\p{N}/])", fix_season,
	 NULL},
	{"\\(\\s*(\\d{1,6})\\s*%\\s*\\)", fix_percent_bracket, NULL},
	{"(?<![\\p{L}])([Вв] |[Пп]о )((?:\\d{1,4}, )+\\d{1,4} и \\d{1,4})(?= (руб|копе))",
	 fix_value_list, NULL},
	{"([Кк]аждые )(\\d)\\s*[—–-]\\s*(\\d)(?=\\s\\p{L})", fix_every, NULL},
	{"(?<![\\p{N}.,])(\\d{1,3})\\.(000)(?![\\p{N}.,])(?= \\p{Cyrillic})", NULL, "\\1\\2"},
	{"(?<![\\p{N}.,])(\\d),(\\d{3})(?=-[A-Za-z])", NULL, "\\1\\2"},
	/* years of publications */
	{"(\\d{1,2} " MONTH "),\\s*(?=(?:19|20)\\d\\d(?!\\p{N}))", NULL, "\\1 "},
	{":\\s*[^:;.\\n]{2,60}, (?:19|20)\\d\\d(?=\\.(?:\\s|$)|\\s*$|\\.\\s*—)", fix_add_year,
	 " год"},
	{"(?<![\\p{L}])[Сс] (?:19|20)\\d\\d(?=\\.(?:\\s+[А-ЯЁ]|\\s*$))", fix_add_year, " года"},
	/* a year after a title, before pages or a colon, between the dashes of a reference */
	{"[»\"]\\s?,\\s*(?:19|20)\\d\\d(?=\\s\\(|[,.](?:\\s|$)|\\s*$)", fix_add_year, " год"},
	{"(?<![\\p{N}])(?:19|20)\\d\\d(?=\\s+с\\.\\s*\\d)", fix_add_year, " год"},
	{"^\\s*(?:19|20)\\d\\d(?=:\\s)", fix_add_year, " год"},
	{"(?<=— )(?:19|20)\\d\\d(?=\\.\\s*(?:—|$))", fix_add_year, " год"},
};

/* the house letters: matched apart, the letter may stand far behind the street */
static const char *const HOUSE[] = {
	"(" ADDR "(?:\\s[^;\\n]{0,40}?)??[\\s,№])(\\d{1,4})([А-Е])(?![\\p{L}\\p{N}])",
	"((?<![\\p{L}])(?:а|бэ|вэ|гэ|дэ|е)(?:, | и ))(\\d{1,4})([А-Е])(?![\\p{L}\\p{N}])",
};

#define NRULES (sizeof RULES / sizeof *RULES)
#define NHOUSE (sizeof HOUSE / sizeof *HOUSE)

static rn_re RE[NRULES], HRE[NHOUSE];
static int failed;
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void compile(void)
{
	char err[320];
	for (size_t i = 0; i < NRULES; i++) {
		if (!RULES[i].fn && !RULES[i].ctx)
			continue;
		if (rn_re_compile_ucp(&RE[i], RULES[i].re, err, sizeof err) < 0) {
			fprintf(stderr, "rn-fixes: rule %zu: %s\n", i, err);
			failed = 1;
		}
	}
	for (size_t i = 0; i < NHOUSE; i++)
		if (rn_re_compile_ucp(&HRE[i], HOUSE[i], err, sizeof err) < 0) {
			fprintf(stderr, "rn-fixes: house rule %zu: %s\n", i, err);
			failed = 1;
		}
}

int rn_fix_texts(const rn_str *in, rn_str *out)
{
	pthread_once(&once, compile);
	if (failed)
		return -1;
	rn_mx_trim();
	rn_str cur = {0};
	int r = rn_str_put(&cur, in->s, in->n);
	for (size_t i = 0; !r && i < NRULES; i++) {
		if (!RULES[i].fn && !RULES[i].ctx) {
			for (size_t k = 0; !r && k < NHOUSE; k++)
				r = rn_resub(&HRE[k], &cur, fix_house, NULL) < 0;
		} else if (RULES[i].fn) {
			r = rn_resub(&RE[i], &cur, RULES[i].fn, (void *)RULES[i].ctx) < 0;
		} else {
			rn_str t = {0};
			r = rn_str_utf8(&t, RULES[i].ctx) < 0 || rn_str_putc(&t, 0) < 0;
			/* "\1" in the template is the code point 1 */
			size_t j = 0, k = 0;
			for (; !r && k + 1 < t.n; k++)
				t.s[j++] = t.s[k] == '\\' ? t.s[++k] - '0' : t.s[k];
			if (!r) {
				t.s[j] = 0;
				r = rn_resub_tmpl(&RE[i], &cur, t.s) < 0;
			}
			rn_str_free(&t);
		}
	}
	if (!r)
		r = rn_str_put(out, cur.s, cur.n);
	rn_str_free(&cur);
	return r ? -1 : 0;
}
