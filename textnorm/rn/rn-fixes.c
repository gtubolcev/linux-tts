/* rn-fixes: RN_FIX_TEXTS (QUIRKS.md R55…), readings found wrong in real texts
 * (encyclopedia and news articles). A pre-pass in front of the ru_normalizr passes: it
 * rewrites what they would misread into words, or into a form they read right. Not in the
 * oracle. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "rn-lat.h"
#include "rn-morph.h"
#include "rn-mx.h"
#include "rn-num.h"
#include "rn-pass.h"
#include "rn-pystr.h"
#include "rn-util.h"
#include "rn.h"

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
	{"ассамблея", 0},   {"Дума", 0},        {"дума", 0},        {"династия", 0},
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
	{"Ирод", 'c'},     {"Иеровоам", 'c'}, {"Адеодат", 'c'},  {"Каликст", 'c'},  {"Каллист", 'c'},  {"Келестин", 'c'},
	{"Целестин", 'c'}, {"Марцелл", 'c'},  {"Маркелл", 'c'},  {"Сикст", 'c'},
	{"Феодор", 'c'},   {"Луци", 'y'},     {"Пасхали", 'y'},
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
	struct word head;
	int worded = word_before(m, m->start[0], &head);
	/* "с. 55–58 изд. 1979 г.": the number is a page; "выдержал 7 изд.": how many */
	if (has(m, 1)) {
		size_t p = m->start[1];
		uint32_t d = p ? m->s[p - 1] : 0;
		int page = p > 1 && (d == 0x2013 || d == 0x2014 || d == '-') &&
		           rn_py_isdecimal(m->s[p - 2]);
		while (p && m->s[p - 1] == ' ')
			p--;
		page |= p > 1 && m->s[p - 1] == '.' && m->s[p - 2] == U'с' &&
		        (p < 3 || !rn_py_isalpha(m->s[p - 3]));
		if (page)
			return gput(o, m, 1) < 0 ? -1 : put(o, " издания");
		struct word verb;
		if (word_before(m, m->start[1], &verb) &&
		    word_is(&verb, " выдержал выдержала выдержало выдержали содержит насчитывает имеет "
		                   "издал выпустил ")) {
			long v = number(m, 1, num, sizeof num);
			if (cardv(o, v, N2W_ACCS, N2W_NEUT) < 0 || rn_str_putc(o, ' ') < 0 ||
			    put(o, counted(v, "издание", "издания", "изданий")) < 0)
				return -1;
			return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
		}
	}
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
	const char *word = "издание";
	if (!has(m, 1) && worded && word_is(&head, " к "))
		word = "изданию";
	/* "второго изд.", "в московском изд." */
	if (!has(m, 1) && worded && head.n > 3) {
		const uint32_t *t = head.s + head.n - 3;
		if ((t[0] == U'о' || t[0] == U'е') && t[1] == U'г' && t[2] == U'о')
			word = "издания";
		else if (t[1] == U'о' && t[2] == U'м')
			word = "издании";
	}
	if (put(o, word) < 0)
		return -1;
	if (has(m, 3) &&
	    (rn_str_putc(o, ' ') < 0 || ordv(o, number(m, 3, num, sizeof num), N2W_NOMN, N2W_NEUT, 0) < 0))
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
		int edited = p + 3 < m->n && m->s[p] == U'п' && m->s[p + 1] == U'о' &&
		             m->s[p + 2] == U'д' && m->s[p + 3] == ' ';
		int lower = cyr && c >= U'а' && !edited && !(p + 1 < m->n && m->s[p + 1] == '.') &&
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
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	long v[2];
	int k = 0;
	for (size_t i = m->start[2]; i < m->end[2];) {
		long x = 0;
		size_t j = i;
		for (; j < m->end[2] && rn_py_isdecimal(m->s[j]) && j - i < 9; j++)
			x = x * 10 + rn_py_decimal(m->s[j]);
		if (j == i) {
			/* what stands between the ranges stays, the dash inside one goes */
			if (!k && rn_str_putc(o, m->s[i]) < 0)
				return -1;
			i++;
			continue;
		}
		v[k++] = x;
		i = j;
		if (k < 2)
			continue;
		k = 0;
		if (put(o, "с ") < 0 || ordv(o, v[0], N2W_GENT, N2W_MASC, 0) < 0 || put(o, " по ") < 0 ||
		    ordv(o, v[1], N2W_NOMN, N2W_MASC, 0) < 0)
			return -1;
	}
	return 0;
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

/* R70: "210 Н м", "Н⋅м", "Н*м", "Н-м" as the "Нм" the units know; 1: the space, 2: kilo */
static int fix_newton(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!(rn_fixes & RN_FIX_NEWTON_METRE))
		return keep(o, m);
	return gput(o, m, 1) < 0 || gput(o, m, 2) < 0 || put(o, "Нм") < 0 ? -1 : 0;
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
			"глава книга таблица тип серия класс категория степень группа стадия фаза "
			"акт действие сцена картина явление ";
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

/* "M. Moynet и I. Löbl", "J. S. Bach": initials before a Latin name run into it, "I" is
 * "и". 1: the initials, 2: the name */
static int fix_latin_initials(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const STARTERS = " The This That It In A An He She They We You I For "
		"But And So Then There These Those As At On If ";
	static const char *const CLASSES = " vitamin type class part plan grade hepatitis group "
		"series appendix annex section model phase point blood level category ";
	size_t a = m->start[1], p = a, n;
	const uint32_t *s = rn_group(m, 2, &n);
	struct word w;
	w.n = n < 47 ? n : 47;
	memcpy(w.s, s, w.n * 4);
	if (word_is(&w, STARTERS))
		return keep(o, m);
	/* "vitamin C. The", "Brown K. Title": the letter belongs to the words before it */
	while (p && m->s[p - 1] == ' ')
		p--;
	if (p && m->s[p - 1] < 0x250 && rn_py_isalpha(m->s[p - 1])) {
		if (word_before(m, a, &w) && (word_is(&w, CLASSES) || rn_py_isupper(m->s[w.start])))
			return keep(o, m);
	}
	/* a numbered list at the start of a line: fix_initial */
	if (m->end[1] - a <= 3 && (m->s[a] == 'I' || m->s[a] == 'V' || m->s[a] == 'X') &&
	    (!p || m->s[p - 1] == '\n'))
		return keep(o, m);
	/* "англ. O. G. S. Crawford": the letters stay Latin, so that the language label sees a
	 * Latin name after it */
	int label = p && m->s[p - 1] == '.' && word_before(m, p - 1, &w) &&
	            word_is(&w, " англ нем фр франц исп лат укр греч яп кит рум итал болг польск "
	                        "чеш кор швед араб эст белор норв венг ");
	for (size_t i = a; i < m->end[1]; i++) {
		if (!rn_py_isalpha(m->s[i]))
			continue;
		if ((label ? rn_str_putc(o, m->s[i]) :
		     m->s[i] == 'I' ? put(o, "и") : spell(o, m->s[i])) < 0 || rn_str_putc(o, ' ') < 0)
			return -1;
	}
	return 0;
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

/* "д. 32/34" is a house, but in an archive reference "оп. 2, д. 3/5" a file */
static int fix_house_d(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (nearby(m, 30, 0, "оп.") || nearby(m, 40, 0, "фонд") || nearby(m, 30, 0, " ф."))
		return keep(o, m);
	return put(o, "дом ");
}

/* "Полигонная ул.": 1: the adjective */
static int fix_street_after(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t e = m->end[1];
	uint32_t a = m->s[e - 2], b = m->s[e - 1];
	const char *noun = "улица";
	if (a == U'у' && b == U'ю')
		noun = "улицу";
	else if (b == U'й') {
		struct word w;
		noun = word_before(m, m->start[1], &w) && word_is(&w, " на по к в при ") ? "улице"
		                                                                        : "улицы";
	}
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 || put(o, noun) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "входят 17 ампхе": the subject of such a verb is nominative; 1: before, 2: the number.
 * 1 and 2 need the gender of the noun and are left to the number rules */
static int fix_nom_count(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if ((v % 10 == 1 || v % 10 == 2) && v % 100 != 11 && v % 100 != 12)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_NOMN, N2W_MASC) < 0)
		return -1;
	return rn_str_putc(o, ' ');
}

/* "11 человек были": nominative unless a preposition asks for another case; 1: number */
static int fix_nom_people(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	struct word w;
	if (word_before(m, m->start[1], &w) &&
	    word_is(&w, " из у для с со без около от до к по о об в на среди более менее свыше не "))
		return keep(o, m);
	if (cardv(o, v, N2W_NOMN, N2W_MASC) < 0)
		return -1;
	return put(o, " человек");
}

/* "оценки 5, 3 и 1": the marks are named, not declined; 1: before, 2: the list */
static int fix_nom_list(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	for (size_t i = m->start[2]; i < m->end[2];) {
		long v = 0;
		size_t j = i;
		for (; j < m->end[2] && rn_py_isdecimal(m->s[j]) && j - i < 9; j++)
			v = v * 10 + rn_py_decimal(m->s[j]);
		if (j == i) {
			if (rn_str_putc(o, m->s[i++]) < 0)
				return -1;
			continue;
		}
		if (cardv(o, v, N2W_NOMN, N2W_MASC) < 0)
			return -1;
		i = j;
	}
	return 0;
}

/* "Приз 10 000 долларов": the sum is named, not the prize "of" it; 1: before, 2: number */
static int fix_nom_sum(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = 0;
	for (size_t i = m->start[2]; i < m->end[2] && v < 100000000; i++)
		if (rn_py_isdecimal(m->s[i]))
			v = v * 10 + rn_py_decimal(m->s[i]);
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_NOMN, N2W_MASC) < 0)
		return -1;
	return rn_str_putc(o, ' ');
}

/* "из которых 96,6 км²": nominative decimal with its unit; 1: before, 2, 3: the number,
 * 4: the unit */
static int fix_nom_decimal(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num), f = number(m, 3, num, sizeof num);
	size_t n;
	rn_group(m, 3, &n);
	int one = f % 10 == 1 && f % 100 != 11;
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_NOMN, N2W_FEMN) < 0 ||
	    put(o, v % 10 == 1 && v % 100 != 11 ? " целая " : " целых ") < 0 ||
	    cardv(o, f, N2W_NOMN, N2W_FEMN) < 0 ||
	    put(o, n == 1 ? (one ? " десятая " : " десятых ") : (one ? " сотая " : " сотых ")) < 0)
		return -1;
	return put(o, is(m, 4, "км²")  ? "квадратного километра"
	              : is(m, 4, "км") ? "километра"
	              : is(m, 4, "м²") ? "квадратного метра"
	              : is(m, 4, "га") ? "гектара"
	                               : "процента");
}

/* "с 1966 по 1973 годы": 1, 3: the words between, 2, 4: the years */
static int fix_from_to_years(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 4, num, sizeof num);
	if (gput(o, m, 1) < 0 || ordv(o, a, N2W_GENT, N2W_MASC, 0) < 0 || gput(o, m, 3) < 0 ||
	    ordv(o, b, N2W_NOMN, N2W_MASC, 0) < 0)
		return -1;
	return put(o, " годы");
}

/* "Чемпион Норвегии 2009 и 2010 гг.": 1: before, 2, 3: the years */
static int fix_champion_years(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if (gput(o, m, 1) < 0 || ordv(o, a, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " и ") < 0 ||
	    ordv(o, b, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " годов") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "в сезоне 1998/99 и 2016/17": after the word the years are only named; 1: the word,
 * 2: the seasons */
static int fix_season_named(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	for (size_t i = m->start[2]; i < m->end[2];) {
		long y = 0, z = 0;
		size_t j = i, k;
		for (; j < m->end[2] && rn_py_isdecimal(m->s[j]) && j - i < 9; j++)
			y = y * 10 + rn_py_decimal(m->s[j]);
		if (j == i) {
			if (rn_str_putc(o, m->s[i++]) < 0)
				return -1;
			continue;
		}
		for (k = j + 1; k < m->end[2] && rn_py_isdecimal(m->s[k]) && k - j < 9; k++)
			z = z * 10 + rn_py_decimal(m->s[k]);
		int two = k - j - 1 == 2;
		/* not a season: the digits stay for the other rules */
		if (two ? (y + 1) % 100 != z && (y + 2) % 100 != z : z != y + 1) {
			if (rn_str_put(o, m->s + i, k - i) < 0)
				return -1;
		} else if (cardv(o, y, N2W_NOMN, N2W_MASC) < 0 || put(o, " — ") < 0 ||
		           (two && z < 10 && put(o, "ноль ") < 0) ||
		           cardv(o, z, N2W_NOMN, N2W_MASC) < 0)
			return -1;
		i = k;
	}
	return 0;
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

/* "достигла #2": a place in a chart, neuter; ctx: the case */
static int fix_chart_place(const rn_match *m, rn_str *o, void *ctx)
{
	const char *how = ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	enum n2w_case c = *how == 'g' ? N2W_GENT : *how == 'l' ? N2W_LOCT : N2W_ACCS;
	if (gput(o, m, 1) < 0 || ordv(o, v, c, N2W_NEUT, 0) < 0)
		return -1;
	return put(o, *how == 'g' ? " места" : *how == 'l' ? " месте" : " место");
}

/* "B2ab(iii)", "C2a(i)": IUCN criteria are named letter by letter; 1: the letter,
 * 2: the digit, 3: the subcriteria */
static int fix_iucn(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const BIG[] = {"эй", "би", "си", "ди", "и"};
	static const char *const SMALL[] = {"а", "бэ", "цэ", "дэ", "е"};
	size_t a = m->start[3], b = m->end[3], lower = 0;
	int roman = 0;
	for (size_t i = a; i < b; i++) {
		if (m->s[i] == '(')
			roman = 1;
		while (roman && i < b && m->s[i] != ')')
			i++;
		if (i < b && m->s[i] >= 'a' && m->s[i] <= 'e')
			lower++;
	}
	if (lower < 2 && !roman)
		return keep(o, m);
	if (put(o, BIG[m->s[m->start[1]] - 'A']) < 0 || rn_str_putc(o, ' ') < 0 ||
	    cardv(o, m->s[m->start[2]] - '0', N2W_NOMN, N2W_MASC) < 0)
		return -1;
	for (size_t i = a; i < b; i++) {
		uint32_t c = m->s[i];
		if (c >= 'a' && c <= 'e') {
			if (rn_str_putc(o, ' ') < 0 || put(o, SMALL[c - 'a']) < 0)
				return -1;
			continue;
		}
		if (c != '(')
			continue;
		long v = 0;
		for (i++; i < b; i++) {
			c = m->s[i];
			if (c == 'i' || c == 'v' || c == 'x') {
				long d = c == 'i' ? 1 : c == 'v' ? 5 : 10;
				uint32_t next = i + 1 < b ? m->s[i + 1] : 0;
				v += d == 1 && (next == 'v' || next == 'x') ? -d : d;
				continue;
			}
			if (v && (rn_str_putc(o, ' ') < 0 || cardv(o, v, N2W_NOMN, N2W_MASC) < 0 ||
			          (c == ',' && rn_str_putc(o, ',') < 0)))
				return -1;
			v = 0;
			if (c == ')')
				break;
		}
	}
	return 0;
}

/* "SELECT a FROM t WHERE": the two words no dictionary reads right */
static int fix_sql(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!nearby(m, 80, 80, "select ") && !nearby(m, 80, 80, "delete ") &&
	    !nearby(m, 80, 80, "update ") && !nearby(m, 80, 80, "insert "))
		return keep(o, m);
	return put(o, m->s[m->start[0]] == 'F' ? "фром" : "веа");
}

/* a number below a million in English words */
static int english_count(rn_str *o, long v)
{
	static const char *const ONES[] = {"zero", "one", "two", "three", "four", "five", "six",
		"seven", "eight", "nine", "ten", "eleven", "twelve", "thirteen", "fourteen",
		"fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
	static const char *const TENS[] = {"twenty", "thirty", "forty", "fifty", "sixty",
		"seventy", "eighty", "ninety"};
	if (v >= 1000) {
		if (english_count(o, v / 1000) < 0 || put(o, " thousand") < 0)
			return -1;
		if (!(v %= 1000))
			return 0;
		if (rn_str_putc(o, ' ') < 0)
			return -1;
	}
	if (v >= 100) {
		if (put(o, ONES[v / 100]) < 0 || put(o, " hundred") < 0)
			return -1;
		if (!(v %= 100))
			return 0;
		if (rn_str_putc(o, ' ') < 0)
			return -1;
	}
	if (v < 20)
		return put(o, ONES[v]);
	if (put(o, TENS[v / 10 - 2]) < 0)
		return -1;
	return v % 10 ? (rn_str_putc(o, ' ') < 0 ? -1 : put(o, ONES[v % 10])) : 0;
}

/* "a 2,000-Year-Old computer": read in English as a whole; 1: the number */
static int fix_year_old(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = 0;
	for (size_t i = m->start[1]; i < m->end[1] && v < 1000000; i++)
		if (rn_py_isdecimal(m->s[i]))
			v = v * 10 + rn_py_decimal(m->s[i]);
	if (v >= 1000000)
		return keep(o, m);
	if (english_count(o, v) < 0)
		return -1;
	return put(o, " year old");
}

/* "ОКАТО 09 7 79 228": the groups of a code are read one by one; 1: before, 2: groups */
static int fix_code_groups(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	for (size_t i = m->start[2]; i < m->end[2]; i++)
		if (m->s[i] == ' ' ? put(o, ", ") < 0 : rn_str_putc(o, m->s[i]) < 0)
			return -1;
	return 0;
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
	/* " 3.0": a version number, "три точка ноль" */
	size_t v = m->start[3];
	if (m->end[3] == v)
		return 0;
	if (rn_str_putc(o, ' ') < 0 || cardv(o, m->s[v + 1] - '0', N2W_NOMN, N2W_MASC) < 0 ||
	    put(o, " точка ") < 0)
		return -1;
	return cardv(o, m->s[v + 3] - '0', N2W_NOMN, N2W_MASC);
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
	/* "до 4 утра", "с 3 часа": the preposition gives the case */
	struct word what = {0};
	size_t nw;
	const uint32_t *noun = rn_group(m, 2, &nw);
	if (nw < 8) {
		memcpy(what.s, noun, nw * 4);
		what.n = nw;
	}
	if (word_is(&what, " утра ночи дня вечера часа ") && word_before(m, m->start[1], &w) &&
	    word_is(&w, " с со до от из у без для после около кроме вместо среди свыше порядка более "
	                "менее "))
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
	if (!nearby(m, 40, 40, "кн.") && !(in && (nearby(m, 60, 40, "см.") || nearby(m, 60, 40, " с. "))) && !nearby(m, 40, 40, "доп.") &&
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
	/* the number is long and says nothing by ear; read only when asked for */
	if (rn_fixes & RN_FIX_DOI_SKIP)
		return put(o, "ди о ай");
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
	char num[16];
	long d1 = number(m, 2, num, sizeof num), mo1 = number(m, 3, num, sizeof num),
	     d2 = number(m, 5, num, sizeof num), mo2 = number(m, 6, num, sizeof num);
	size_t n;
	const uint32_t *between = rn_group(m, 4, &n);
	static const char *const MONTHS[12] = {"января", "февраля", "марта",    "апреля",
	                                       "мая",    "июня",    "июля",     "августа",
	                                       "сентября", "октября", "ноября", "декабря"};
	for (size_t i = 0; i + 1 < n; i++)
		if (between[i] == U'п' && between[i + 1] == U'о' && d1 >= 1 && d1 <= 31 && d2 >= 1 &&
		    d2 <= 31 && mo1 >= 1 && mo1 <= 12 && mo2 >= 1 && mo2 <= 12) {
			/* "с 2.12 по 8.12": "со второго декабря по восьмое декабря" */
			size_t k = 0;
			const uint32_t *s = rn_group(m, 1, &k);
			if (rn_str_put(o, s, 1) < 0 || put(o, d1 == 2 ? "о " : " ") < 0 ||
			    ordv(o, d1, N2W_GENT, N2W_NEUT, 0) < 0 || rn_str_putc(o, ' ') < 0 ||
			    put(o, MONTHS[mo1 - 1]) < 0 || put(o, " по ") < 0 ||
			    ordv(o, d2, N2W_ACCS, N2W_NEUT, 0) < 0 || rn_str_putc(o, ' ') < 0)
				return -1;
			return put(o, MONTHS[mo2 - 1]);
		}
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
	if (z > 99 ? z != y + 1 : (y + 1) % 100 != z && (y + 2) % 100 != z)
		return keep(o, m);
	int c = N2W_NOMN;
	struct word w;
	if (word_before(m, m->start[1], &w)) {
		if (word_is(&w, " в во сезоне сезонах "))
			c = N2W_LOCT;
		else if (word_is(&w, " с со сезона сезонов до после года "))
			c = N2W_GENT;
	}
	size_t q = m->end[0];
	if (q + 6 <= m->n && m->s[q] == ' ' && m->s[q + 1] == U'г' && m->s[q + 2] == U'о' &&
	    m->s[q + 3] == U'д' && m->s[q + 4] == U'о' && m->s[q + 5] == U'в')
		c = N2W_GENT;
	/* "2021/2022 и 2026/2027 годов": the first one too */
	if (q + 3 < m->n && m->s[q] == ' ' && m->s[q + 1] == U'и' && m->s[q + 2] == ' ') {
		size_t r = q + 3;
		while (r < m->n && (rn_py_isdecimal(m->s[r]) || m->s[r] == '/'))
			r++;
		if (r > q + 3 && r + 6 <= m->n && m->s[r] == ' ' && m->s[r + 1] == U'г' &&
		    m->s[r + 2] == U'о' && m->s[r + 3] == U'д' && m->s[r + 4] == U'о' &&
		    m->s[r + 5] == U'в')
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

/* ---- readings of the wiki findings: symbols, units, abbreviations, Latin ---- */

/* the ending of an adjective; velar: "ий, ого", else "ый, ого" */
static const char *adj_end(int velar, int c, int gender, int plural)
{
	static const char *const E[4][6] = {
		{"ый", "ого", "ому", "ый", "ым", "ом"},
		{"ая", "ой", "ой", "ую", "ой", "ой"},
		{"ое", "ого", "ому", "ое", "ым", "ом"},
		{"ые", "ых", "ым", "ые", "ыми", "ых"},
	};
	static const char *const K[4][6] = {
		{"ий", "ого", "ому", "ий", "им", "ом"},
		{"ая", "ой", "ой", "ую", "ой", "ой"},
		{"ое", "ого", "ому", "ое", "им", "ом"},
		{"ие", "их", "им", "ие", "ими", "их"},
	};
	int row = plural ? 3 : gender == N2W_FEMN ? 1 : gender == N2W_NEUT ? 2 : 0;
	return (velar ? K : E)[row][c];
}

static int cyr(uint32_t c)
{
	return (c >= 0x430 && c <= 0x44F) || (c >= 0x410 && c <= 0x42F) || c == 0x451 || c == 0x401;
}

/* the noun at or after position p (adjectives skipped), in a case the preposition
 * allows; else nominative, or genitive if asked */
static int noun_after(const rn_match *m, size_t p, int prep, int genitive, struct agree *a)
{
	for (int step = 0; step < 3; step++) {
		while (p < m->n && (m->s[p] == ' ' || m->s[p] == 0xA0))
			p++;
		size_t q = p;
		while (q < m->n && (cyr(m->s[q]) || m->s[q] == '-'))
			q++;
		if (q == p)
			return 0;
		const cmorphy3_form *f;
		int k = rn_mparse(m->s + p, q - p, &f), best = 0, adj = 0;
		for (int i = 0; i < k; i++) {
			if (rn_pos(f[i].tag) != rn_g.NOUN) {
				adj |= i == 0;
				continue;
			}
			int c = rn_n2w_case(rn_case(f[i].tag)), score;
			if (prep)
				score = prep >> c & 1 ? (c == N2W_LOCT ? 9 : 8) : 0;
			else if (genitive)
				score = c == N2W_GENT ? 9 : c == N2W_NOMN ? 5 : 1;
			else
				score = c == N2W_NOMN ? 9 : c == N2W_ACCS ? 5 : c == N2W_GENT ? 2 : 1;
			if (score <= best)
				continue;
			best = score;
			a->c = c;
			a->plural = rn_number(f[i].tag) != rn_g.sing;
			a->gender = rn_gender(f[i].tag) == rn_g.femn   ? N2W_FEMN
			            : rn_gender(f[i].tag) == rn_g.neut ? N2W_NEUT
			                                               : N2W_MASC;
		}
		if (best && !adj)
			return 1;
		p = q;
	}
	return 0;
}

/* "20-мм пушка": the unit's adjective, agreeing with the noun; 1: number, 2: unit,
 * 3: further numbers of the same kind */
static int fix_unit_adjective(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w;
	struct agree a;
	int hp = word_before(m, m->start[1], &w);
	int prep = hp ? prep_cases(&w) : 0;
	size_t p = m->start[1];
	while (p && rn_py_isspace(m->s[p - 1]))
		p--;
	/* "два 20-мм пулемёта": the adjective is genitive plural after 2, 3, 4 */
	int paucal = (hp && word_is(&w, " два две три четыре оба обе ")) ||
	             (p && m->s[p - 1] >= '2' && m->s[p - 1] <= '4' && p < m->start[1] &&
	              (p < 2 || rn_py_decimal(m->s[p - 2]) != 1));
	if (!noun_after(m, m->end[3], paucal ? 0 : prep, paucal, &a))
		return keep(o, m);
	const char *stem = is(m, 2, "мм")   ? "миллиметров"
	                   : is(m, 2, "см") ? "сантиметров"
	                   : is(m, 2, "км") ? "километров"
	                   : is(m, 2, "кг") ? "килограммов"
	                                    : "фунтов";
	if (paucal && a.c == N2W_GENT)
		a.plural = 1;
	return gput(o, m, 1) < 0 || put(o, "-") < 0 || put(o, stem) < 0
	               ? -1
	               : put(o, adj_end(0, a.c, a.gender, a.plural));
}

/* "10⁻¹²", "10^{9}": the power in words before the case of the ten is guessed */
static int fix_power(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int g = has(m, 1) ? 1 : has(m, 2) ? 2 : 3, minus = 0;
	long v = 0;
	static const uint32_t SUP[] = {0x2070, 0xB9, 0xB2, 0xB3, 0x2074,
	                               0x2075, 0x2076, 0x2077, 0x2078, 0x2079};
	for (size_t i = m->start[g]; i < m->end[g]; i++) {
		uint32_t c = m->s[i];
		int d = c >= '0' && c <= '9' ? (int)(c - '0') : -1;
		for (int k = 0; d < 0 && k < 10; k++)
			if (c == SUP[k])
				d = k;
		if (d < 0)
			minus = 1;
		else if (v < 1000)
			v = v * 10 + d;
	}
	/* "в квадрате", "в кубе" stay as they are */
	if (!minus && v <= 3)
		return keep(o, m);
	if (put(o, minus ? "10 в минус " : "10 в ") < 0 || ordv(o, v, N2W_LOCT, N2W_FEMN, 0) < 0)
		return -1;
	if (put(o, " степени") < 0)
		return -1;
	if (!has(m, 4))
		return 0;
	static const char *const UNIT[][3] = {
		{"м", " метра", " метров"}, {"км", " километра", " километров"},
		{"кг", " килограмма", " килограммов"}, {"секунд", " секунды", " секунд"}, {"с", " секунды", " секунд"},
		{"К", " кельвина", " кельвинов"},
	};
	for (size_t i = 0; i < sizeof UNIT / sizeof UNIT[0]; i++)
		if (is(m, 4, UNIT[i][0]))
			return put(o, UNIT[i][minus ? 1 : 2]);
	return 0;
}

/* "$4,1 миллиона": the currency goes behind the words; 1: sign, 2: number, 3: word */
static int fix_money_words(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	uint32_t c = m->s[m->start[1]];
	if (gput(o, m, 2) < 0 || put(o, " ") < 0 || gput(o, m, 3) < 0)
		return -1;
	return put(o, c == '$' ? " долларов" : c == 0x20AC ? " евро" : " фунтов стерлингов");
}

/* "1,488,347", "120,000": the English grouping of thousands */
static int fix_uncomma(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0]; i++)
		if (m->s[i] != ',' && rn_str_putc(o, m->s[i]) < 0)
			return -1;
	return 0;
}

/* a number (group 1, maybe a fraction) and the noun's forms after it */
static int counted_noun(const rn_match *m, rn_str *o, const char *one, const char *few,
                        const char *many)
{
	char num[16];
	long v = number(m, 1, num, sizeof num);
	int frac = 0;
	for (size_t i = m->start[1]; i < m->end[1]; i++)
		frac |= m->s[i] == ',' || m->s[i] == '.';
	if (gput(o, m, 1) < 0 || put(o, " ") < 0)
		return -1;
	return put(o, frac ? few : counted(v, one, few, many));
}

/* "4 × 18-фн": "4 по 18 фунтов" */
static int fix_pounders(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if (gput(o, m, 1) < 0 || put(o, " по ") < 0 || gput(o, m, 2) < 0 || put(o, " ") < 0)
		return -1;
	return put(o, counted(v, "фунту", "фунта", "фунтов"));
}

/* "Gliese 777 A": a component of a star */
static int fix_component(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	uint32_t c = m->s[m->start[2]];
	if (gput(o, m, 1) < 0)
		return -1;
	return put(o, c == 'A' ? " а" : c == 'B' ? " бэ" : " цэ");
}

/* "0,96 M⊙", "2,35 R⊙" */
static int fix_solar(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	uint32_t c = m->s[m->start[2]];
	int r = c == 'M'   ? counted_noun(m, o, "масса", "массы", "масс")
	        : c == 'R' ? counted_noun(m, o, "радиус", "радиуса", "радиусов")
	                   : counted_noun(m, o, "светимость", "светимости", "светимостей");
	return r < 0 ? -1 : put(o, " Солнца");
}

static int fix_kelvin(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!nearby(m, 80, 0, "температур"))
		return keep(o, m);
	return counted_noun(m, o, "кельвин", "кельвина", "кельвинов");
}

static int fix_mg_percent(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return counted_noun(m, o, "миллиграмм-процент", "миллиграмм-процента",
	                    "миллиграмм-процентов");
}

/* "10 км ЮВ села": 1: the word before, 2: the side */
static int fix_compass(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int north = is(m, 2, "СВ") || is(m, 2, "СЗ"), east = is(m, 2, "СВ") || is(m, 2, "ЮВ");
	if (gput(o, m, 1) < 0 || put(o, north ? " северо-" : " юго-") < 0 ||
	    put(o, east ? "восто" : "запад") < 0)
		return -1;
	if (is(m, 1, "к"))
		return put(o, east ? "ку" : "у");
	if (is(m, 1, "на"))
		return put(o, east ? "к" : "");
	return put(o, east ? "чнее" : "нее");
}

/* "орденом … 3 ст." */
static int fix_degree(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || gput(o, m, 2) < 0 || put(o, "-й степени") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* 1: what stays, 2: the letters to spell */
static int fix_spell_tail(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, " ") < 0)
		return -1;
	for (size_t i = m->start[2]; i < m->end[2]; i++)
		if ((i > m->start[2] && put(o, " ") < 0) || spell(o, m->s[i]) < 0)
			return -1;
	return 0;
}

/* "группы 4А": a letter, no amperes */
static int fix_class_letter(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (!nearby(m, 60, 0, "групп") && !nearby(m, 60, 0, " класс"))
		return keep(o, m);
	if (cardv(o, v, N2W_NOMN, N2W_MASC) < 0 || put(o, " ") < 0)
		return -1;
	return spell(o, m->s[m->start[2]]);
}

/* "480 с." in a reference: pages; 1: what stands before, 2: the number */
static int fix_reference_size(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	/* "2006. — 152 с.": the year before keeps its "год" */
	for (size_t i = m->start[1]; has(m, 1) && i < m->end[1]; i++) {
		if (rn_str_putc(o, m->s[i]) < 0)
			return -1;
		if (i >= m->start[1] + 3 && i + 1 < m->end[1] && m->s[i + 1] == '.' &&
		    rn_py_decimal(m->s[i]) >= 0 && rn_py_decimal(m->s[i - 3]) >= 0 &&
		    put(o, " год") < 0)
			return -1;
	}
	/* "—239 с.": not a minus */
	uint32_t before = m->start[2] ? m->s[m->start[2] - 1] : 0;
	if ((before == 0x2014 || before == 0x2013 || before == '-') && put(o, " ") < 0)
		return -1;
	if (gput(o, m, 2) < 0 || put(o, " ") < 0 || put(o, counted(v, "страница", "страницы", "страниц")) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

static int fix_leaves(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (cardv(o, v, N2W_NOMN, N2W_MASC) < 0 || put(o, " ") < 0 ||
	    put(o, counted(v, "лист", "листа", "листов")) < 0)
		return -1;
	return put(o, " ");
}

/* "авт. область", "гл. роли": 1: capital or small first letter, 2: the rest of the stem */
static int fix_short_adjective(const rn_match *m, rn_str *o, void *ctx)
{
	struct word w;
	struct agree a;
	int hp = word_before(m, m->start[0], &w);
	int prep = hp ? prep_cases(&w) : 0, genitive = 0;
	if (hp && !prep) {
		const cmorphy3_form *f;
		genitive = rn_mparse(w.s, w.n, &f) > 0 && rn_pos(f[0].tag) == rn_g.NOUN;
	}
	if (!noun_after(m, m->end[0], prep, genitive, &a))
		return keep(o, m);
	const char *stem = ctx;
	int upper = rn_py_isupper(m->s[m->start[0]]);
	rn_str s = {0};
	int r = rn_str_utf8(&s, stem);
	if (!r && upper && s.n)
		s.s[0] -= s.s[0] == 0x451 ? 0x50 : 0x20;
	if (!r)
		r = rn_str_put(o, s.s, s.n);
	rn_str_free(&s);
	if (r < 0 || put(o, adj_end(0, a.c, a.gender, a.plural)) < 0)
		return -1;
	return put(o, " ");
}

/* "гос. педагогич. ун-та": 1: г/Г, 2: the second adjective, 3: ун/ин, 4: the ending */
static int fix_institute(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int c = is(m, 4, "а") ? N2W_GENT : is(m, 4, "у") ? N2W_DATV
	        : is(m, 4, "ом") ? N2W_ABLT : is(m, 4, "е") ? N2W_LOCT : N2W_NOMN;
	if (put(o, is(m, 1, "Г") ? "Государственн" : "государственн") < 0 ||
	    put(o, adj_end(0, c, N2W_MASC, 0)) < 0 || put(o, " ") < 0)
		return -1;
	if (has(m, 2)) {
		uint32_t s = m->s[m->start[2]];
		if (put(o, s == U'п' ? "педагогическ" : s == U'т' ? "техническ" : "медицинск") < 0 ||
		    put(o, adj_end(1, c, N2W_MASC, 0)) < 0 || put(o, " ") < 0)
			return -1;
	}
	if (put(o, is(m, 3, "ун") ? "университет" : "институт") < 0)
		return -1;
	return has(m, 4) ? gput(o, m, 4) : 0;
}

/* a key-value list in ctx, "|key=value|"; group 1 is the key */
static int fix_mapped(const rn_match *m, rn_str *o, void *ctx)
{
	rn_str l = {0}, k = {0};
	int found = 0;
	if (rn_str_utf8(&l, ctx) == 0 && rn_str_putc(&k, '|') == 0 &&
	    rn_str_put(&k, m->s + m->start[1], m->end[1] - m->start[1]) == 0 &&
	    rn_str_putc(&k, '=') == 0)
		for (size_t i = 0; !found && i + k.n <= l.n; i++)
			if (!memcmp(l.s + i, k.s, k.n * 4)) {
				found = 1;
				for (i += k.n; i < l.n && l.s[i] != '|'; i++)
					if (rn_str_putc(o, l.s[i]) < 0) {
						rn_str_free(&l);
						rn_str_free(&k);
						return -1;
					}
			}
	rn_str_free(&l);
	rn_str_free(&k);
	return found ? 0 : keep(o, m);
}

static int fix_acting(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w;
	const char *form = "исполняющий";
	if (word_before(m, m->start[0], &w)) {
		if (word_is(&w, " назначен назначил назначили стал был являлся работал "))
			form = "исполняющим";
		else if (word_is(&w, " назначена стала была являлась работала "))
			form = "исполняющей";
		else if (word_is(&w, " у от для без после "))
			form = "исполняющего";
		else if (word_is(&w, " к ко по "))
			form = "исполняющему";
		else if (word_is(&w, " с со "))
			form = "исполняющим";
	}
	return put(o, form) < 0 ? -1 : put(o, " обязанности");
}

/* "в 4 тт." */
static int fix_volumes(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	struct word w;
	int r;
	if (word_before(m, m->start[1], &w) && word_is(&w, " в во о "))
		r = gput(o, m, 1) < 0 || put(o, v % 10 == 1 && v % 100 != 11 ? " томе" : " томах") < 0;
	else
		r = counted_noun(m, o, "том", "тома", "томов") < 0;
	if (r)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "UTC+3:00": 1: the zone, 2: the sign, 3: hours */
static int fix_utc(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, m->s[m->start[2]] == '+' ? " плюс " : " минус ") < 0)
		return -1;
	return gput(o, m, 3);
}

/* shouted English: "THE BEST SONGS" is no row of acronyms */
/* "MINIX 1.0": "один точка ноль" */
static int fix_version(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	if (put(o, "миникс ") < 0 || cardv(o, number(m, 1, num, sizeof num), N2W_NOMN, N2W_MASC) < 0 ||
	    put(o, " точка ") < 0)
		return -1;
	return cardv(o, number(m, 2, num, sizeof num), N2W_NOMN, N2W_MASC);
}

static int fix_lower(const rn_match *m, rn_str *o, void *ctx)
{
	const char *near = ctx;
	if (near && !nearby(m, 80, 80, near))
		return keep(o, m);
	if (!near) {
		/* a run of English words, not of codes: "CDS ID II" stays */
		int words = 0;
		size_t i = m->start[0], end = m->end[0];
		while (i < end) {
			size_t j = i;
			int vowel = 0;
			for (; j < end && m->s[j] >= 'A' && m->s[j] <= 'Z'; j++)
				vowel |= strchr("AEIOUY", (int)m->s[j]) != NULL;
			words += vowel && j - i >= 4;
			i = j > i ? j : i + 1;
		}
		if (words < 2)
			return keep(o, m);
		for (i = m->start[0]; i < end;) {
			size_t j = i;
			int vowel = 0, roman = 1;
			for (; j < end && m->s[j] >= 'A' && m->s[j] <= 'Z'; j++) {
				vowel |= strchr("AEIOUY", (int)m->s[j]) != NULL;
				roman &= strchr("IVX", (int)m->s[j]) != NULL;
			}
			if (j == i) {
				if (rn_str_putc(o, m->s[i++]) < 0)
					return -1;
				continue;
			}
			int low = vowel && !(roman && j - i > 1);
			for (; i < j; i++)
				if (rn_str_putc(o, low ? m->s[i] + 32 : m->s[i]) < 0)
					return -1;
		}
		return 0;
	}
	rn_str low = {0};
	int r = rn_py_lower(m->s + m->start[0], m->end[0] - m->start[0], &low);
	if (!r)
		r = rn_str_put(o, low.s, low.n);
	rn_str_free(&low);
	return r < 0 ? -1 : 0;
}

/* "*grьkъ": Latin letters in a word with yers are read as Cyrillic */
static int fix_yer_word(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const TO[26] = {
		"а", "б", "ц", "д", "е", "ф", "г", "х", "и", "й", "к", "л", "м",
		"н", "о", "п", "к", "р", "с", "т", "у", "в", "в", "кс", "ы", "з",
	};
	for (size_t i = m->start[1]; i < m->end[1]; i++) {
		uint32_t c = m->s[i];
		int r = c >= 'a' && c <= 'z' ? put(o, TO[c - 'a'])
		        : c == 0x17E ? put(o, "ж") : c == 0x161 ? put(o, "ш")
		        : c == 0x10D ? put(o, "ч") : rn_str_putc(o, c);
		if (r < 0)
			return -1;
	}
	return 0;
}

/* "2,2′ × 0,5′": 1, 2: the sizes */
static int fix_arc_minutes(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	int frac = 0;
	for (size_t i = m->start[2]; i < m->end[2]; i++)
		frac |= m->s[i] == ',' || m->s[i] == '.';
	if (gput(o, m, 1) < 0 || put(o, " на ") < 0 || gput(o, m, 2) < 0)
		return -1;
	return put(o, frac ? " угловой минуты"
	                   : counted(v, " угловая минута", " угловые минуты", " угловых минут"));
}

/* "20th Century Fox" in English words */
static int fix_ordinal_english_words(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const O[] = {
		"zeroth", "first", "second", "third", "fourth", "fifth", "sixth", "seventh",
		"eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth", "fourteenth",
		"fifteenth", "sixteenth", "seventeenth", "eighteenth", "nineteenth",
		"twentieth", "twenty first", "twenty second", "twenty third", "twenty fourth",
		"twenty fifth", "twenty sixth", "twenty seventh", "twenty eighth",
		"twenty ninth", "thirtieth", "thirty first",
	};
	char num[16];
	long v = number(m, 1, num, sizeof num);
	return v > 31 ? keep(o, m) : put(o, O[v]);
}

/* "+14,1m" of a star */
static int fix_magnitude(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!nearby(m, 80, 40, "звёздн") && !nearby(m, 80, 40, "величин") &&
	    !nearby(m, 80, 40, "блеск"))
		return keep(o, m);
	return gput(o, m, 1) < 0 ? -1 : put(o, " звёздной величины");
}

static int fix_house_word(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!nearby(m, 60, 0, "ул.") && !nearby(m, 60, 0, "улиц") && !nearby(m, 60, 0, "пер.") &&
	    !nearby(m, 60, 0, "просп"))
		return keep(o, m);
	if (gput(o, m, 1) < 0 || put(o, "дом") < 0 || (has(m, 2) && gput(o, m, 2) < 0))
		return -1;
	return has(m, 3) ? put(o, "строение") : 0;
}

/* ---- readings of the wiki findings: numbers and codes ---- */

/* "10.01.03.002": a code, read by its parts */
static int fix_dotted(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0]; i++)
		if ((m->s[i] == '.' ? put(o, ", ") : rn_str_putc(o, m->s[i])) < 0)
			return -1;
	return 0;
}

/* digits as a number, masculine, the leading zeros said */
static int zeros_number(rn_str *o, const rn_match *m, size_t i, size_t end)
{
	long v = 0;
	for (; i + 1 < end && m->s[i] == '0'; i++)
		if (put(o, "ноль ") < 0)
			return -1;
	for (; i < end && v < 100000000; i++)
		v = v * 10 + (long)(m->s[i] - '0');
	return cardv(o, v, N2W_NOMN, N2W_MASC);
}

/* "Закон 3852/2010", "№ 130/1/00157": "дробь"; 1: the words before, 2: the number */
static int fix_doc_number(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t k = m->start[1];
	while (k < m->end[1] && m->s[k] != U'№')
		k++;
	/* "(№ 5/6)": the sign is said here, or a space appears after the bracket */
	if (k < m->end[1] ? rn_str_put(o, m->s + m->start[1], k - m->start[1]) < 0 ||
	                        put(o, "номер ") < 0
	                  : gput(o, m, 1) < 0)
		return -1;
	for (size_t i = m->start[2], j; i < m->end[2]; i = j + 1) {
		for (j = i; j < m->end[2] && m->s[j] != '/'; j++)
			;
		if ((i > m->start[2] && put(o, " дробь ") < 0) || zeros_number(o, m, i, j) < 0)
			return -1;
	}
	return 0;
}

/* "в 1/32 финала": "в одну тридцать вторую финала"; 1: preposition, 2: N, 3: ending */
static int fix_final(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	enum n2w_case c = N2W_NOMN;
	const char *one = "одна ";
	if (has(m, 3) && is(m, 3, "е")) {
		c = N2W_LOCT;
		one = "одной ";
	} else if (has(m, 1) || nearby(m, 30, 0, " в ") || nearby(m, 30, 0, "выход")) {
		c = N2W_ACCS;
		one = "одну ";
	}
	if (has(m, 1) && (gput(o, m, 1) < 0 || put(o, " ") < 0))
		return -1;
	if (put(o, one) < 0 || ordv(o, v, c, N2W_FEMN, 0) < 0)
		return -1;
	return put(o, " ");
}

/* "1,1/2 копейки": "полторы"; 1: the whole part, 2: the word after */
static int fix_one_and_half(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (v == 1) {
		uint32_t last = m->s[m->end[2] - 1];
		return put(o, last == U'ы' || last == U'и' ? "полторы" : "полтора");
	}
	return gput(o, m, 1) < 0 ? -1 : put(o, " с половиной");
}

/* "47,XXX": a karyotype */
static int fix_karyotype(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, ",") < 0)
		return -1;
	for (size_t i = m->start[2]; i < m->end[2]; i++)
		if (put(o, m->s[i] == 'X' ? " икс" : " игрек") < 0)
			return -1;
	return 0;
}

/* ---- readings of the wiki findings: cases, ordinals, dates ---- */

/* a noun or adjective of the group has a parse with one of the cases (bits of N2W_*);
 * number: 0 any, 1 singular, 2 plural; gender: -1 any, else N2W_MASC/FEMN/NEUT */
static int form_is(const rn_match *m, int g, unsigned cases, int number, int gender)
{
	size_t n;
	const uint32_t *s = rn_group(m, g, &n);
	rn_str low = {0};
	if (!s || rn_py_lower(s, n, &low) < 0)
		return 0;
	const cmorphy3_form *f;
	int k = rn_mparse(low.s, low.n, &f), found = 0;
	rn_str_free(&low);
	for (int i = 0; i < k && !found; i++) {
		int pos = rn_pos(f[i].tag);
		if (pos != rn_g.NOUN && pos != rn_g.ADJF && pos != rn_g.PRTF)
			continue;
		int c = rn_n2w_case(rn_case(f[i].tag));
		if (c < 0 || !(cases >> c & 1))
			continue;
		if (number && (rn_number(f[i].tag) == rn_g.plur) != (number == 2))
			continue;
		if (gender >= 0) {
			int fg = rn_gender(f[i].tag);
			int w = fg == rn_g.femn ? N2W_FEMN : fg == rn_g.neut ? N2W_NEUT : N2W_MASC;
			if (rn_number(f[i].tag) == rn_g.plur || w != gender)
				continue;
		}
		found = 1;
	}
	return found;
}

static int is_verb(const rn_match *m, int g)
{
	size_t n;
	const uint32_t *s = rn_group(m, g, &n);
	rn_str low = {0};
	if (!s || rn_py_lower(s, n, &low) < 0)
		return 0;
	const cmorphy3_form *f;
	int k = rn_mparse(low.s, low.n, &f);
	rn_str_free(&low);
	return k > 0 && (rn_pos(f[0].tag) == rn_g.VERB || rn_pos(f[0].tag) == rn_g.INFN);
}

#define CASE(c) (1u << N2W_##c)

/* "332 муж. пола": the number stays nominative */
static int fix_sex(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (cardv(o, v, N2W_NOMN, N2W_MASC) < 0)
		return -1;
	return put(o, is(m, 2, "муж") ? " мужского" : " женского");
}

/* "С 1980 выступает": a year, as a verb follows; 1: the preposition, 2: the year */
static int fix_year_verb(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if (!is_verb(m, 3))
		return keep(o, m);
	if (gput(o, m, 1) < 0 || ordv(o, v, N2W_GENT, N2W_MASC, 0) < 0)
		return -1;
	return put(o, " года");
}

/* "N-й дивизии": feminine oblique; 1: the number, 2: the next word */
static int fix_femn_ordinal(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (!form_is(m, 2, CASE(GENT) | CASE(DATV) | CASE(ABLT) | CASE(LOCT), 1, N2W_FEMN) ||
	    form_is(m, 2, CASE(NOMN) | CASE(ACCS), 1, N2W_MASC))
		return keep(o, m);
	if (ordv(o, v, N2W_GENT, N2W_FEMN, 0) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return gput(o, m, 2);
}

/* 1: before, 2: the number, 3: after; the ordinal with the case and gender of ctx */
static int fix_ordinal_as(const rn_match *m, rn_str *o, void *ctx)
{
	const char *how = ctx; /* case, gender */
	char num[16];
	long v = number(m, 2, num, sizeof num);
	enum n2w_case c = how[0] == 'g' ? N2W_GENT : how[0] == 'a' ? N2W_ACCS :
	                  how[0] == 'i' ? N2W_ABLT : how[0] == 'l' ? N2W_LOCT : N2W_NOMN;
	int g = how[1] == 'f' ? N2W_FEMN : how[1] == 'n' ? N2W_NEUT : N2W_MASC;
	if (gput(o, m, 1) < 0 || ordv(o, v, c, g, how[1] == 'p') < 0)
		return -1;
	if (how[1] && how[2] == 'y' && put(o, " года") < 0)
		return -1;
	if (!has(m, 3))
		return 0;
	if (m->s[m->start[3]] == '-')
		return rn_str_putc(o, ' ') < 0 ? -1
		       : rn_str_put(o, m->s + m->start[3] + 1, m->end[3] - m->start[3] - 1);
	return gput(o, m, 3);
}

/* "1966—69", "(1689—1711)": both years ordinal; 1: before, 2, 3: the years */
static int fix_year_pair(const rn_match *m, rn_str *o, void *ctx)
{
	enum n2w_case c = ctx ? N2W_LOCT : N2W_NOMN;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if (b < 100 ? b <= a % 100 : b <= a)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || ordv(o, a, c, N2W_MASC, 0) < 0 || put(o, " — ") < 0 ||
	    ordv(o, b, c, N2W_MASC, 0) < 0)
		return -1;
	if (!has(m, 4))
		return 0;
	if (put(o, ctx ? " годах" : " годов") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "(1689—1711, 1712—1714)": every year nominative */
static int fix_year_list(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0];) {
		long v = 0;
		size_t j = i;
		for (; j < m->end[0] && rn_py_isdecimal(m->s[j]) && j - i < 9; j++)
			v = v * 10 + (long)(m->s[j] - '0');
		if (j == i) {
			uint32_t ch = m->s[i];
			if (ch == U'—' || ch == U'–' || ch == '-') {
				while (o->n && o->s[o->n - 1] == ' ')
					o->n--;
				if (put(o, " — ") < 0)
					return -1;
				while (i + 1 < m->end[0] && m->s[i + 1] == ' ')
					i++;
			} else if (rn_str_putc(o, ch) < 0) {
				return -1;
			}
			i++;
			continue;
		}
		if (ordv(o, v, N2W_NOMN, N2W_MASC, 0) < 0)
			return -1;
		i = j;
	}
	return 0;
}

/* "с 9 по 12" места: "с девятого по двенадцатое"; 1: before, 2, 3: numbers, 4: after */
static int fix_places(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if (m->s[m->start[1]] == U'з' || m->s[m->start[1]] == U'З') {
		if (gput(o, m, 1) < 0 || ordv(o, a, N2W_NOMN, N2W_NEUT, 0) < 0 || put(o, " — ") < 0 ||
		    ordv(o, b, N2W_NOMN, N2W_NEUT, 0) < 0)
			return -1;
		return has(m, 4) ? gput(o, m, 4) : 0;
	}
	if (gput(o, m, 1) < 0 || put(o, "с ") < 0 || ordv(o, a, N2W_GENT, N2W_NEUT, 0) < 0 ||
	    put(o, " по ") < 0 || ordv(o, b, N2W_ACCS, N2W_NEUT, 0) < 0)
		return -1;
	return has(m, 4) ? gput(o, m, 4) : 0;
}

/* "во главе 11 танков", "автор 35 альбомов": genitive; 1: before, 2: number, 3: the word */
static int fix_count_genitive(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if ((v % 10 == 1 && v % 100 != 11) || !form_is(m, 3, CASE(GENT), 2, -1))
		return keep(o, m);
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_GENT, N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return gput(o, m, 3);
}

/* "441 спортсмен", "51 минуту": "один", "одну"; 1: the number, 2: the word */
static int fix_ends_in_one(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	enum n2w_case c = N2W_NOMN;
	int g = N2W_MASC;
	if (form_is(m, 2, CASE(NOMN), 1, N2W_MASC) && !form_is(m, 2, CASE(ACCS) | CASE(GENT), 1, -1))
		;
	else if (form_is(m, 2, CASE(ACCS), 1, N2W_FEMN) && !form_is(m, 2, CASE(NOMN) | CASE(GENT), 1, -1))
		c = N2W_ACCS, g = N2W_FEMN;
	else
		return keep(o, m);
	if (cardv(o, v, c, g) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return gput(o, m, 2);
}

/* "равном 1 %": dative; "с 15 % ... до": genitive; 1: before, 2: integer, 3: fraction, 4: after */
static int fix_percent_case(const rn_match *m, rn_str *o, void *ctx)
{
	enum n2w_case c = ctx ? N2W_DATV : N2W_GENT;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if (gput(o, m, 1) < 0)
		return -1;
	if (has(m, 3)) {
		long f = number(m, 3, num, sizeof num);
		size_t n;
		rn_group(m, 3, &n);
		if (n > 2)
			return -1;
		if (card(o, "0", c, N2W_FEMN) < 0)
			return -1;
		o->n -= 4; /* "ноля" or "нолю" */
		if (cardv(o, v, c, N2W_FEMN) < 0 ||
		    put(o, v % 10 == 1 && v % 100 != 11 ? " целой " : " целых ") < 0 ||
		    cardv(o, f, c, N2W_FEMN) < 0 ||
		    put(o, n == 1 ? (f % 10 == 1 && f % 100 != 11 ? " десятой" : " десятых")
		                  : (f % 10 == 1 && f % 100 != 11 ? " сотой" : " сотых")) < 0 ||
		    put(o, " процента") < 0)
			return -1;
	} else {
		int one = v % 10 == 1 && v % 100 != 11;
		if (cardv(o, v, c, N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0 ||
		    put(o, c == N2W_DATV ? (one ? "проценту" : "процентам")
		                         : (one ? "процента" : "процентов")) < 0)
			return -1;
	}
	return has(m, 4) ? gput(o, m, 4) : 0;
}

/* "по 72,47 центнера": nominative; 1: before, 2: integer, 3: fraction */
static int fix_po_decimal(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num), f = number(m, 3, num, sizeof num);
	size_t n;
	rn_group(m, 3, &n);
	int one = f % 10 == 1 && f % 100 != 11;
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_NOMN, N2W_FEMN) < 0 ||
	    put(o, v % 10 == 1 && v % 100 != 11 ? " целая " : " целых ") < 0 ||
	    cardv(o, f, N2W_NOMN, N2W_FEMN) < 0 ||
	    put(o, n == 1 ? (one ? " десятая" : " десятых") : (one ? " сотая" : " сотых")) < 0)
		return -1;
	static const char *const UNITS[][2] = {
		{"кг", "килограмма"}, {"мг", "миллиграмма"}, {"мл", "миллилитра"}, {"км", "километра"},
		{"см", "сантиметра"}, {"мм", "миллиметра"},  {"га", "гектара"},    {"г", "грамма"},
		{"т", "тонны"},       {"м", "метра"},        {"л", "литра"},       {"ц", "центнера"},
	};
	for (size_t u = 0; has(m, 4) && u < sizeof UNITS / sizeof *UNITS; u++)
		if (is(m, 4, UNITS[u][0]))
			return rn_str_putc(o, ' ') < 0 ? -1 : put(o, UNITS[u][1]);
	return 0;
}

/* "63 авиаотряда": "шестьдесят третьего"; 1: before, 2: number, 3: the unit */
static int fix_unit_number(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	int femn = form_is(m, 3, CASE(GENT), 1, N2W_FEMN);
	if (gput(o, m, 1) < 0 || ordv(o, v, N2W_GENT, femn ? N2W_FEMN : N2W_MASC, 0) < 0 ||
	    rn_str_putc(o, ' ') < 0)
		return -1;
	return gput(o, m, 3);
}

/* "700—750 мм" after "выпадает": nominative; 1: before, 2, 3: numbers */
static int fix_nominative_range(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if (gput(o, m, 1) < 0 || cardv(o, a, N2W_NOMN, N2W_MASC) < 0 || put(o, " — ") < 0 ||
	    cardv(o, b, N2W_NOMN, N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return put(o, counted(b, "миллиметр", "миллиметра", "миллиметров"));
}

/* "87(12): 1777—1817": pages, not years; 1: before, 2, 3: numbers */
static int fix_pages(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if (gput(o, m, 1) < 0 || put(o, "страницы ") < 0 ||
	    cardv(o, a, N2W_NOMN, N2W_MASC) < 0 || put(o, " — ") < 0)
		return -1;
	return cardv(o, b, N2W_NOMN, N2W_MASC);
}

/* "номер 6, 25 ноября": the number of an issue stays nominative */
static int fix_issue_number(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (put(o, "номер ") < 0 || cardv(o, v, N2W_NOMN, N2W_MASC) < 0)
		return -1;
	return put(o, ", ");
}

/* "08:30, 22 августа": the time stays nominative */
static int fix_time_before_date(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long h = number(m, 1, num, sizeof num), mi = number(m, 2, num, sizeof num);
	if (cardv(o, h, N2W_NOMN, N2W_MASC) < 0 || put(o, mi < 10 ? " ноль " : " ") < 0)
		return -1;
	return cardv(o, mi, N2W_NOMN, mi ? N2W_FEMN : N2W_MASC);
}

/* "2:35,81": minutes, seconds, hundredths */
static int fix_race_time(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num),
	     c = number(m, 3, num, sizeof num);
	if (cardv(o, a, N2W_NOMN, N2W_FEMN) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(a, "минута", "минуты", "минут")) < 0 || rn_str_putc(o, ' ') < 0 ||
	    cardv(o, b, N2W_NOMN, N2W_FEMN) < 0 || put(o, " и ") < 0)
		return -1;
	return cardv(o, c, N2W_NOMN, N2W_FEMN);
}

static const char *const MONTH_NOM[] = {"январь", "февраль", "март", "апрель", "май", "июнь",
	"июль", "август", "сентябрь", "октябрь", "ноябрь", "декабрь"};
static const char *const MONTH_GEN[] = {"января", "февраля", "марта", "апреля", "мая", "июня",
	"июля", "августа", "сентября", "октября", "ноября", "декабря"};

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

/* "5. IX.1840": "5 сентября 1840 года"; 1: day, 2: the month, 3: year */
static int fix_roman_month(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long mo = roman_of(m, 2);
	if (mo < 1 || mo > 12)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 || put(o, MONTH_GEN[mo - 1]) < 0 ||
	    rn_str_putc(o, ' ') < 0 || gput(o, m, 3) < 0)
		return -1;
	return put(o, " года");
}

/* "с 21-23.11.2003": "с двадцать первого по двадцать третье ноября" */
static int fix_day_range(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 1, num, sizeof num), b = number(m, 2, num, sizeof num),
	     mo = number(m, 3, num, sizeof num);
	if (mo < 1 || mo > 12 || a < 1 || b <= a || b > 31)
		return keep(o, m);
	if (put(o, "с ") < 0 || ordv(o, a, N2W_GENT, N2W_NEUT, 0) < 0 || put(o, " по ") < 0 ||
	    ordv(o, b, N2W_NOMN, N2W_NEUT, 0) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, MONTH_GEN[mo - 1]) < 0 || rn_str_putc(o, ' ') < 0 || gput(o, m, 4) < 0)
		return -1;
	return put(o, " года");
}

/* "III летняя Универсиада": "третья"; 1: the numeral, 2: the space, 3: the ending */
static int fix_games_roman(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 1);
	if (v < 1)
		return keep(o, m);
	enum n2w_case c = is(m, 3, "яя") ? N2W_NOMN : is(m, 3, "юю") ? N2W_ACCS : N2W_GENT;
	if (ordv(o, v, c, N2W_FEMN, 0) < 0)
		return -1;
	return gput(o, m, 2);
}

/* "середины XVII", "конца XIX вв.": genitive; 1: before, 2: numeral, 3: " вв.", its dot */
static int fix_part_of_century(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 2);
	if (v < 1 || gput(o, m, 1) < 0 || ordv(o, v, N2W_GENT, N2W_MASC, 0) < 0)
		return v < 1 ? keep(o, m) : -1;
	if (!has(m, 3))
		return 0;
	if (put(o, m->s[m->start[3] + 2] == U'в' ? " веков" : " века") < 0)
		return -1;
	return m->s[m->end[3] - 1] == '.' && ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* the lower-case word starts with one of the space separated stems */
static int starts_with_one(const rn_match *m, size_t a, size_t b, const char *list)
{
	rn_str low = {0}, l = {0};
	int found = 0;
	if (rn_py_lower(m->s + a, b - a, &low) == 0 && rn_str_utf8(&l, list) == 0)
		for (size_t i = 0, j; !found && i < l.n; i = j + 1) {
			for (j = i; j < l.n && l.s[j] != ' '; j++)
				;
			found = j > i && j - i <= low.n && !memcmp(low.s, l.s + i, (j - i) * 4);
		}
	rn_str_free(&low);
	rn_str_free(&l);
	return found;
}

/* a ruler's number. 1: the title if any, 2: the names, 3: the numeral */
/* ", Санда Визайя I" follows at p: a list of rulers */
static int ruler_follows(const rn_match *m, size_t p)
{
	if (p >= m->n || m->s[p] != ',')
		return 0;
	p++;
	for (int words = 0; words < 4; words++) {
		while (p < m->n && m->s[p] == ' ')
			p++;
		size_t q = p;
		while (q < m->n && (m->s[q] == 'I' || m->s[q] == 'V' || m->s[q] == 'X'))
			q++;
		if (q > p && (q == m->n || !rn_py_isalpha(m->s[q])))
			return words > 0;
		if (p >= m->n || m->s[p] < U'А' || m->s[p] > U'Я')
			return 0;
		while (p < m->n && (rn_py_isalpha(m->s[p]) || m->s[p] == '-'))
			p++;
	}
	return 0;
}
/* the word at a..b: a preposition, or an adjective without a nominative form */
static int not_a_ruler(const rn_match *m, size_t a, size_t b, int adjective)
{
	rn_str low = {0};
	if (b <= a || rn_py_lower(m->s + a, b - a, &low) < 0)
		return 0;
	const cmorphy3_form *f;
	int n = rn_mparse(low.s, low.n, &f), adj = 0, nomn = 0;
	rn_str_free(&low);
	for (int i = 0; i < n; i++) {
		int pos = rn_pos(f[i].tag);
		if (!adjective && pos == rn_g.PREP)
			return 1;
		adj |= pos == rn_g.ADJF || pos == rn_g.PRTF;
		nomn |= rn_n2w_case(rn_case(f[i].tag)) == N2W_NOMN;
	}
	return adjective && adj && !nomn;
}

static int fix_regnal(const rn_match *m, rn_str *o, void *ctx)
{
	long v = roman_of(m, 3);
	if (v < 1 || v > 40)
		return keep(o, m);
	/* the last name before the numeral */
	size_t a = m->start[2], e = m->end[2];
	while (e > a && rn_py_isspace(m->s[e - 1]))
		e--;
	size_t b = e;
	while (b > a && !rn_py_isspace(m->s[b - 1]))
		b--;
	/* "Часть II", "Зона II", "XXIV Олимпиады" are not rulers */
	size_t q = m->end[3];
	while (q < m->n && rn_py_isspace(m->s[q]))
		q++;
	size_t r = q;
	while (r < m->n && rn_py_isalpha(m->s[r]))
		r++;
	if (starts_with_one(m, q, r, "век тысячелет квартал олимпиад универсиад степен класс разряд "
	                             "ранг групп категор тур созыв съезд"))
		return keep(o, m);
	if (starts_with_one(m, b, e, "част глав раздел том книг войн класс групп зон тип стади "
	                             "степен фаз уров этап акт картин действ мир рейх интернационал "
	                             "отдел корпус квартал созыв век тысячелет съезд конгресс собор игр олимпиад "
	                             "универсиад кубк чемпионат всемирн международ"))
		return keep(o, m);
	int title = has(m, 1) && !starts_with_one(m, m->start[1], m->end[1], "престол мвами");
	enum n2w_case c = ctx ? N2W_GENT : N2W_NOMN;
	int g = N2W_MASC;
	if (title) {
		size_t te = m->start[1];
		while (te < m->end[1] && !rn_py_isspace(m->s[te]))
			te++;
		uint32_t last = m->s[te - 1], name = m->s[e - 1];
		if (starts_with_one(m, m->start[1], te, "королев цариц императриц княгин")) {
			g = N2W_FEMN;
			if (last == U'ы' || last == U'и')
				c = N2W_GENT;
			else if (last == U'е')
				c = N2W_DATV;
			else if (last == U'у')
				c = N2W_ACCS;
		} else if (starts_with_one(m, m->start[1], te, "пап")) {
			c = last == U'ы' || last == U'у' ? N2W_GENT
			    : last != U'е' ? N2W_NOMN
			    : name == U'у' || name == U'ю' ? N2W_DATV : N2W_LOCT;
		} else if (last == U'м') {
			/* "королём Максимилиана I": the name has its own case */
			c = name == U'а' || name == U'я' ? N2W_GENT
			    : name == U'к' || name == U'х' || name == U'п' ? N2W_NOMN
			                                                   : N2W_ABLT;
		} else if (last == U'я' || last == U'а') {
			c = N2W_GENT;
		} else if (last == U'ю' || last == U'у') {
			c = N2W_DATV;
		} else if (last == U'е') {
			c = name == U'у' || name == U'ю' ? N2W_DATV : N2W_LOCT;
		} else if (name == U'ы') {
			/* "Король Белы IV": the name is in the genitive */
			c = N2W_GENT;
		}
	} else if (!ctx) {
		/* "На XXIX Олимпийских играх", "Участник II Всероссийского съезда": the
		 * numeral belongs to what follows */
		if (not_a_ruler(m, b, e, 0) ||
		    (q < m->n && m->s[q] >= U'А' && m->s[q] <= U'Я' && not_a_ruler(m, q, r, 1)))
			return keep(o, m);
		/* a name in an oblique case is left to the roman stage */
		rn_str low = {0};
		if (rn_py_lower(m->s + b, e - b, &low) < 0)
			return -1;
		const cmorphy3_form *f;
		int n = rn_mparse(low.s, low.n, &f), obl = 0, nomn = 0;
		rn_str_free(&low);
		for (int i = 0; i < n; i++)
			if (rn_pos(f[i].tag) == rn_g.NOUN) {
				if (rn_n2w_case(rn_case(f[i].tag)) == N2W_NOMN)
					nomn = 1;
				else
					obl = 1;
			}
		/* unknown names ("Сингх") get any forms: trust the endings only */
		if (obl && !nomn && starts_with_one(m, e - 1, e, "а у я ю е ы м и"))
			return keep(o, m);
		size_t x = a;
		while (x < e && !rn_py_isspace(m->s[x]))
			x++;
		/* "Санда Визайя", "Рама Варма" against "Зал Улафа" */
		int pair = x < e && (m->s[x - 1] == U'а' || m->s[x - 1] == U'я') &&
		           ruler_follows(m, m->end[3]);
		if (!pair && starts_with_one(m, e - 1, e, "а у я ю е ы") && (x < e || obl))
			return keep(o, m);
	}
	if (rn_str_put(o, m->s + m->start[0], m->start[3] - m->start[0]) < 0)
		return -1;
	return ordv(o, v, c, g, 0);
}

/* "09 7 79", "DV-001": the leading zeros are said */
static int fix_zeros(const rn_match *m, rn_str *o, void *ctx)
{
	size_t i = m->start[2];
	int sign = has(m, 1) && m->s[m->start[1]] == U'№';
	if ((sign ? put(o, "номер ") : gput(o, m, 1)) < 0 || (ctx && !sign && put(o, " — ") < 0))
		return -1;
	if (m->end[2] - i <= 8)
		return zeros_number(o, m, i, m->end[2]);
	for (; i + 1 < m->end[2] && m->s[i] == '0'; i++)
		if (put(o, "ноль ") < 0)
			return -1;
	return rn_str_put(o, m->s + i, m->end[2] - i);
}

/* "большинство в 18 из 20": genitive */
static int fix_majority(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if (gput(o, m, 1) < 0 || cardv(o, a, N2W_GENT, N2W_MASC) < 0 || put(o, " из ") < 0)
		return -1;
	return cardv(o, b, N2W_GENT, N2W_MASC);
}

/* "по 10 видам": dative; 1: before, 2: number, 3: the noun */
static int fix_po_dative(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 2, num, sizeof num);
	if ((v % 10 == 1 && v % 100 != 11) || !form_is(m, 3, CASE(DATV), 2, -1))
		return keep(o, m);
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_DATV, N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return gput(o, m, 3);
}

/* "имени XVIII партсъезда" */
static int fix_name_of(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 2);
	if (v < 1)
		return keep(o, m);
	if (gput(o, m, 1) < 0)
		return -1;
	return ordv(o, v, N2W_GENT, N2W_MASC, 0);
}

/* ---- "пер.": a translation, a lane, or neither ---- */

#define PER_NAME "(?:\\p{Lu}[\\p{Ll}-]*\\.?\\s?){1,4}"

/* the signs of a translation before "пер.": "/", a quoted title, a kind of work */
#define PER_WORK "(?:/\\s?|[»\"”]\\s?[,.]?\\s?)$|(?<!\\p{L})(?i:роман(?:а|е|у|ом|ы)?|" \
	"рассказ\\p{Ll}{0,3}|повест\\p{Ll}{0,3}|стихи|стихов|стихах|стихотворени\\p{Ll}{1,3}|" \
	"поэм\\p{Ll}{0,2}|пьес\\p{Ll}{0,2})(?!\\p{L})"
/* the signs of a lane: a preposition just before, an address around, a house number after */
#define PER_AT "(?<!\\p{L})(?i:на|по|угол|угла|углу|через|около|возле|вдоль)\\s$"
#define PER_AROUND "(?<!\\p{L})(?:(?i:ул\\.|улиц\\p{Ll}*|дом[ауе]?|адрес\\p{Ll}{0,2}|жил[аи]?)(?!\\p{L})|" \
	"(?i:д\\.)\\s?\\d)"
#define PER_NUMBER "^\\s?" PER_NAME "(?:,\\s?)?(?:(?:д\\.|дом)\\s?)?(?!(?:1[5-9]|20)\\d\\d)" \
	"\\d{1,3}[а-яА-Я]?(?![\\p{L}\\p{N}-]|\\s?(?:т|с|кн|ч|изд)\\.)"

/* what only a translation is followed by: a language, "и коммент.", the kind of work */
#define PER_SURE "^\\s?(?:(?:с|со)\\s(?:[\\p{Ll}-]*кого(?!\\p{L})|(?:англ|нем|фр|франц|лат|латин|" \
	"греч|др|итал|исп|кит|яп|япон|пол|польск|чеш|укр|белорус|швед|норв|дат|голл|нидерл|фин|венг|" \
	"араб|перс|евр|португ|рус|болг|серб|лит|латыш|эст|груз|арм|азерб|тур|кор|санскр|старосл)\\.|" \
	"(?:языка|латыни|иврита|идиша?|санскрита|фарси|хинди)(?!\\p{L}))|" \
	"и\\s(?:коммент|примеч|предисл|вступ|послесл|ред|сост|обраб)|(?:авт|автора|мой|наш)(?!\\p{L})|" \
	"(?:романа|книги|повести|рассказа|стихов|поэмы|пьесы|сочинений|произведени\\p{Ll}+)(?!\\p{L}))"
/* "в пер. с 1 по 5 мая" is a period */
#define PER_SPAN "^\\s?с\\s(?:\\d|начала|конца)"

static rn_re PER[6], PER_ABBR;
static pthread_once_t per_once = PTHREAD_ONCE_INIT;
static int per_failed;

static void per_compile(void)
{
	static const char *const re[6] = {PER_WORK,   PER_AT,   PER_AROUND,
	                                  PER_NUMBER, PER_SURE, PER_SPAN};
	char err[320];
	for (int i = 0; i < 6; i++)
		if (rn_re_compile_ucp(&PER[i], re[i], err, sizeof err) < 0) {
			fprintf(stderr, "rn-fixes: пер. rule %d: %s\n", i, err);
			per_failed = 1;
		}
	if (rn_re_compile_ucp(&PER_ABBR, "(?<![\\p{L}\\p{N}])[Пп]ер\\.(?=\\s?[«\"]?\\p{Lu})",
	                      err, sizeof err) < 0)
		per_failed = 1;
}

/* bit 1: the text says translation, bit 2: it says lane */
static int per_kind(const rn_match *m)
{
	size_t at = m->start[0], end = m->end[0];
	size_t a = at > 60 ? at - 60 : 0;
	size_t b = end + 60 < m->n ? end + 60 : m->n;
	rn_match x;
	int kind = 0;
	if (rn_search(&PER[0], m->s + a, at - a, 0, &x) == 1)
		kind |= 1;
	if (rn_search(&PER[1], m->s + a, at - a, 0, &x) == 1 ||
	    rn_search(&PER[2], m->s + a, at - a, 0, &x) == 1 ||
	    rn_search(&PER[2], m->s + end, b - end, 0, &x) == 1 ||
	    rn_search(&PER[3], m->s + end, b - end, 0, &x) == 1)
		kind |= 2;
	/* "от пер. Старого": an adjective after it names a lane, a surname a translator */
	struct word w;
	if (!(kind & 2) && word_before(m, m->start[0], &w) && word_is(&w, " от до из ")) {
		size_t p = end;
		while (p < m->n && rn_py_isspace(m->s[p]))
			p++;
		size_t q = p;
		while (q < m->n && rn_py_isalpha(m->s[q]))
			q++;
		const cmorphy3_form *f;
		int k = q > p ? rn_mparse(m->s + p, q - p, &f) : 0;
		for (int i = 0; i < k; i++)
			if (rn_tag_has(f[i].tag, "ADJF") && !rn_tag_has(f[i].tag, "Surn") &&
			    !rn_tag_has(f[i].tag, "Name")) {
				kind |= 2;
				break;
			}
	}
	return kind;
}

/* "Гранатный пер.", "в Гранатном пер.": the lane in the case of its name, NULL: no name */
static const char *per_lane(const rn_match *m)
{
	struct rule {
		const char32_t *end;
		const char *lane;
	} ENDS[] = {
		{U"ий", "переулок"},  {U"ый", "переулок"},  {U"ой", "переулок"},
		{U"ов", "переулок"},  {U"ев", "переулок"},  {U"ин", "переулок"},
		{U"ом", "переулке"},  {U"ем", "переулке"},  {U"ому", "переулку"},
		{U"ему", "переулку"}, {U"ого", "переулка"}, {U"его", "переулка"},
		{U"ым", "переулком"}, {U"им", "переулком"},
	};
	struct word w;
	if (!word_before(m, m->start[0], &w) || !rn_py_isupper(m->s[w.start]) || w.n < 4 ||
	    word_is(&w, " русский английский немецкий новый полный "))
		return NULL;
	for (size_t i = 0; i < sizeof ENDS / sizeof *ENDS; i++) {
		size_t n = 0;
		while (ENDS[i].end[n])
			n++;
		if (!memcmp(w.s + w.n - n, ENDS[i].end, n * 4))
			return ENDS[i].lane;
	}
	return NULL;
}

/* a name, a house number or "пол." after "пер.": not the plain case of a translation */
static int per_named(const rn_match *m, size_t p)
{
	while (p < m->n && (rn_py_isspace(m->s[p]) || m->s[p] == ','))
		p++;
	if (p >= m->n)
		return 0;
	uint32_t c = m->s[p];
	if (c >= U'0' && c <= U'9')
		return 1;
	size_t e = p;
	while (e < m->n && (rn_py_isalpha(m->s[e]) || m->s[e] == '-'))
		e++;
	if (e == p || e - p >= 48)
		return 0;
	rn_str low = {0};
	if (rn_py_lower(m->s + p, e - p, &low) < 0)
		return 1;
	struct word w = {.n = low.n < 47 ? low.n : 47};
	memcpy(w.s, low.s, w.n * 4);
	rn_str_free(&low);
	int dot = e < m->n && m->s[e] == '.';
	if (!rn_py_isupper(c))
		return dot && word_is(&w, " пол д "); /* "пер. пол. XIX в.", "пер., д. 3" */
	if (e - p == 1 && dot)
		return 1; /* an initial */
	return !word_is(&w, " он она оно они я мы вы это этот эта эти так также там здесь далее "
	                    "но а и в на с если когда как что впрочем однако ");
}

static int fix_per(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	pthread_once(&per_once, per_compile);
	if (per_failed)
		return keep(o, m);
	/* "пер., д. 3": the house number is taken along, the address pass would miss it */
	size_t end = has(m, 2) ? m->start[0] + 4 : m->end[0];
	int cap = m->s[m->start[0]] == U'П';
	if (has(m, 1)) { /* "пер. и доп.": an edition reworked */
		size_t at = o->n;
		if (put(o, "переработанное и дополненное") < 0)
			return -1;
		if (cap)
			o->s[at] = U'П';
		return ends_sentence(m, end) ? rn_str_putc(o, '.') : 0;
	}
	rn_match x;
	struct word w;
	int before = word_before(m, m->start[0], &w);
	int in = before && word_is(&w, " в во о об ");
	int sure = rn_search(&PER[4], m->s + end, m->n - end < 40 ? m->n - end : 40, 0, &x) == 1;
	int span = 0, plain = 0;
	if (!sure) {
		const char *lane = per_lane(m);
		size_t p = end;
		while (p < m->n && rn_py_isspace(m->s[p]))
			p++;
		if (lane && !(p < m->n && (m->s[p] == U'«' || m->s[p] == '"'))) {
			if (put(o, lane) < 0)
				return -1;
			if (has(m, 2))
				return put(o, ", дом");
			return ends_sentence(m, end) && !per_named(m, end) ? rn_str_putc(o, '.') : 0;
		}
		if (has(m, 2) || per_kind(m) & 2)
			return keep(o, m);
		span = in && rn_search(&PER[5], m->s + end, m->n - end < 12 ? m->n - end : 12, 0, &x) == 1;
		plain = !span && !per_named(m, end);
		if (!span && !plain && per_kind(m) != 1)
			return keep(o, m);
	}
	size_t at = o->n;
	size_t next = end;
	while (next < m->n && rn_py_isspace(m->s[next]))
		next++;
	/* "354 с. (В пер.)" of a book's description is the hard cover */
	int bound = in && m->s[w.start] == U'В' && (next >= m->n || m->s[next] == U')');
	int many = before && w.n > 3 && (w.s[w.n - 1] == U'х' || w.s[w.n - 1] == U'е') &&
	           (w.s[w.n - 2] == U'ы' || w.s[w.n - 2] == U'и');
	const char *word = span                                           ? "период"
	                   : bound                                        ? "переплёте"
	                   : in                                           ? "переводе"
	                   : many                                         ? (w.s[w.n - 1] == U'х'
	                                                                     ? "переводов"
	                                                                     : "переводы")
	                   : before && word_is(&w, " по ")                ? "переводу"
	                   : before && word_is(&w, " из от для без после ") ? "перевода"
	                                                                  : "перевод";
	if (put(o, word) < 0)
		return -1;
	if (cap)
		o->s[at] = U'П';
	if (plain && ends_sentence(m, end))
		return rn_str_putc(o, '.');
	if (end < m->n && (rn_py_isalpha(m->s[end]) || m->s[end] == U'«' || m->s[end] == '"'))
		return put(o, " ");
	return 0;
}

static int hide_per(const rn_match *m, rn_str *o, void *ctx)
{
	if (per_kind(m) == 2)
		return keep(o, m);
	long p = rn_ph_alloc(ctx, m->s + m->start[0], m->end[0] - m->start[0]);
	if (p < 0)
		return -1;
	return p ? rn_str_putc(o, (uint32_t)p) : keep(o, m);
}

/* "пер." with no clear sign of a lane stays as written: the address pass would
 * make every one of them "переулок" */
int rn_protect_per(const rn_str *in, rn_str *out, rn_ph *ph)
{
	pthread_once(&per_once, per_compile);
	if (per_failed || rn_ph_init(ph, RN_PH_LANE_ABBR, in->s, in->n) < 0)
		return -1;
	return rn_sub(&PER_ABBR, in->s, in->n, hide_per, ph, 0, out) < 0 ? -1 : 0;
}

#define R "[IVXL]+"
#define ROMAN "(?<![\\p{L}\\p{N}])"
#define MONTH "(?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|" \
	      "ноября|декабря)"
#define ADDR "(?<![\\p{L}\\p{N}])(?:ул\\.|улиц\\p{Ll}*|пр\\.|пр-т|просп\\.|проспект\\p{Ll}*|" \
	     "пер\\.|переул\\p{Ll}*|пл\\.|площад\\p{Ll}*|наб\\.|набережн\\p{Ll}*|ш\\.|шоссе|" \
	     "д\\.|дом\\p{Ll}{0,2}|корп\\.|бульвар\\p{Ll}*|б-р)"

#include "rn-fixes-cases.h"

struct rule {
	const char *re;
	rn_repl_fn fn;
	const char *ctx;
};

static const struct rule RULES[] = {
	{"(?<![\\p{L}])((?:[A-Z]\\. ?){1,3})(?=([A-ZÀ-Þ]\\p{Ll}+))", fix_latin_initials, NULL},	/* #name #latin #roman */
	{"(?m:^)([ \\t]*)([IVXCDM])(?=\\.\\s?(?:\\p{Latin}{2}|\\p{Latin}\\.|\\p{Lu}\\.))", fix_initial, NULL},
	/* editorial brackets inside a word, "18 л[ет]", "г[осподи]н": one word; a single letter
	 * may be a footnote, and so are the tags of an editor */
#define BR_TAG "(?!(?:уточнить|уточнение|источник|источники|стиль|прояснить|неясно|термин|" \
	       "обновить|перевести)\\])"	/* #name #latin #roman */
	{"(?<=[а-яёА-ЯЁ́])\\[" BR_TAG "([а-яё]{2,})\\]", NULL, "\\1"},	/* #symbol */
	{"\\[" BR_TAG "([а-яё]{2,})\\](?=[а-яёА-ЯЁ])", NULL, "\\1"},	/* #symbol */
	{"(?<![\\p{L}\\p{N}])[Пп]ер\\.(?:( и доп\\.)|(,\\s?[Дд]\\.(?=\\s?\\d)))?", fix_per, NULL},	/* #ref #abbr */
	/* the wiki findings */
	{"(?<![\\p{N}.,])10(?:\\^\\{(-?\\d{1,3})\\}|\\^(-?\\d{1,3})|(⁻?[⁰¹²³⁴⁵⁶⁷⁸⁹]+))(?:\\s?(м|км|кг|секунд|с|К)(?![\\p{L}\\p{N}²³/]))?", fix_power, NULL},	/* #science #number #symbol #supsub */
	{"(?<=\\d)\\s?[⋅·∙×xх]\\s?10 (?=в )", fix_words, " на десять "},	/* #science #number #symbol */
	{"(?<=\\d)(?:\\s?⋅\\s?|[·∙])(?=\\d)", fix_words, " на "},	/* #science #symbol */
	{"(?<=\\d)(\\s?)(к?)Н(?:\\s?[·⋅∙*×]\\s?|[ -])м(?![\\p{L}\\p{N}²³])", fix_newton, NULL},	/* #unit #science */
	{"(?<![\\p{N}.,])2\\s?[×xх]\\s?(?=(?:мульти)?платин|чемпион)", fix_words, "дважды "},	/* #symbol */
	{"(?<![\\p{N}.,])3\\s?[×xх]\\s?(?=(?:мульти)?платин|чемпион)", fix_words, "трижды "},	/* #symbol */
	{"(?<![\\p{N}.,])4\\s?[×xх]\\s?(?=(?:мульти)?платин|чемпион)", fix_words, "четырежды "},	/* #symbol */
	{"(?<![\\p{N}.,])([348])\\s?[xх×]\\s?(100|200|400|800|1500)(?=\\s?(?:м(?![\\p{L}²³])|метр|вольн|комплексн))", NULL, "\\1 по \\2"},	/* #sport */
	{"(?<![\\p{N}.,])(\\d{1,2})\\s?[xх×]\\s?(\\d{1,3})-фн(?![\\p{L}])", fix_pounders, NULL},	/* #military #unit */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,4})-(мм|см|км|кг|фн)(?![\\p{L}\\p{N}²³/])(?=((?:\\s?(?:и|,|—|–)\\s?\\d{1,4}(?:,\\d+)?-(?:мм|см|км|кг|фн)(?![\\p{L}\\p{N}]))*))", fix_unit_adjective, NULL},	/* #unit #case */
	{"([$€£])\\s?(\\d+(?:[.,]\\d+)?)\\s?M(?![\\p{L}\\p{N}])", NULL, "\\1\\2 млн"},	/* #money */
	{"([$€£])\\s?(\\d+(?:[.,]\\d+)?)\\s?(?:B|bn)(?![\\p{L}\\p{N}])", NULL, "\\1\\2 млрд"},	/* #money */
	{"([$€£])\\s?(\\d+(?:[.,]\\d+)?)\\s((?:миллион|миллиард|триллион|тысяч)(?:а|ов|и)?)(?![\\p{L}])(?!\\s(?:долл|евро|фунт|[СС]ША))", fix_money_words, NULL},	/* #money */
	{"[$€£]\\s?(?=\\d[\\d., \\x{A0}]*\\s(?:долл|евро|фунт))", fix_words, ""},	/* #money #symbol */
	/* "¥100 иен", "50 ₽ руб.": the currency is named already */
	{"¥\\s?(?=\\d[\\d., \\x{A0}]*\\s(?:иен|йен|юан))", fix_words, ""},	/* #money #symbol */
	{"₽\\s?(?=\\d[\\d., \\x{A0}]*\\sруб)", fix_words, ""},	/* #money #symbol */
	{"(?<=\\d)\\s?₽(?=\\s?руб)", fix_words, ""},	/* #money #symbol */
	{"(?<![\\p{N},.])(\\d{1,3}),(\\d{3}) / (\\d{1,3}),(\\d{3})(?![\\p{N}])", NULL, "\\1\\2 из \\3\\4"},	/* #number #latin */
	{"(?<![\\p{N},.])(?:\\d{1,3}(?:,\\d{3}){2,}|\\d{2,3},000)(?![\\p{N}]|[,.]\\d)", fix_uncomma, NULL},	/* #number #latin */
	{"(?<=\\d)⁄(?=\\d)", fix_words, "/"},	/* #fraction #symbol */
	{"(?<![\\p{L}\\p{N}])([OBAFGKM]\\d(?:[.,]\\d)?)\\s?V(?![\\p{L}\\p{N}])", NULL, "\\1 ви"},	/* #science */
	{"(?<![\\p{L}])((?:[A-Z][a-z]+|(?i:звезд|компонент)\\p{Ll}*) \\d{1,6}) ([ABC])(?![\\p{L}\\p{N}])", fix_component, NULL},	/* #science #code */
	{"(?<![\\p{L}\\p{N}.,])(\\d+(?:[.,]\\d+)?)\\s?([MRL])\\s?[⊙☉]", fix_solar, NULL},	/* #science #unit */
	{"(?<![\\p{N}.,])(\\d{3,6}) K(?![\\p{L}\\p{N}])", fix_kelvin, NULL},	/* #science #unit */
	{"(?<![\\p{N}.,])(\\d+(?:[.,]\\d+)?)\\s?мг\\s?%", fix_mg_percent, NULL},	/* #chem #unit */
	{"[▲▼△▽]\\s?", fix_words, ""},	/* #symbol */
	{"(?<![\\p{L}])на км(?:²|2(?!\\d))", fix_words, "на квадратный километр"},	/* #unit #abbr #supsub */
	{"(?<![\\p{L}])на м(?:²|2(?!\\d))", fix_words, "на квадратный метр"},	/* #unit #abbr #supsub */
	{"(?<![\\p{L}])на м(?:³|3(?!\\d))", fix_words, "на кубический метр"},	/* #unit #abbr #supsub */
	{"(?<![\\p{L}])чел(?=\\s?/\\s?км)", fix_words, "чел."},	/* #unit #geo #abbr */
	{"(?<=\\d )м\\s?/\\s?сек\\.(?=\\s+[а-яё]|\\s*[,;)])", fix_words, "м/с"},	/* #unit */
	{"(?<=\\d )м\\s?/\\s?сек(?![\\p{L}])", fix_words, "м/с"},	/* #unit */
	{"(?<![\\p{L}])([Пп])раслав\\.(?=\\s\\*)", NULL, "\\1раславянское"},	/* #abbr */
	{"(?<![\\p{L}])(км|метрах|метров|к|на) (СВ|СЗ|ЮВ|ЮЗ)(?![\\p{L}])", fix_compass, NULL},	/* #geo #abbr */
	{"((?:\\d\\s?м|метр\\p{Ll}*) )с/п(?![\\p{L}])", NULL, "\\1с препятствиями"},	/* #sport #abbr */
	{"((?:\\d\\s?м|метр\\p{Ll}*) )с/б(?![\\p{L}])", NULL, "\\1с барьерами"},	/* #sport #abbr */
	{"((?i:орден|медал|крест)\\p{Ll}*[^.;\\n]{0,60}?\\s)([1-4]) ст\\.", fix_degree, NULL},	/* #military #abbr #ordinal #case */
	{"(?<![\\p{L}])((?:Ту|Ил|Ан|Як|Су|Ми|Ка|Ли|Ла|Бе|МиГ|Пе)-\\d{1,3})([А-ЯЁ]{1,3})(?![\\p{L}])", fix_spell_tail, NULL},	/* #military #code */
	{"(\\d\\s?[—–-]?\\s)([А-ЯЁ])\\.(?=\\s?[А-ЯЁ]\\.\\s?[А-ЯЁ]\\p{Ll})", fix_spell_tail, NULL},	/* #name */
	{"(?<![\\p{L}\\p{N}.])Г\\.\\s?Г\\.(?![\\p{L}])", fix_words, "гэ гэ"},	/* #name */
	{"(?<![\\p{L}\\p{N}])([+−-]?\\d{1,2}[.,]\\d{1,2})\\s?[mᵐ](?![\\p{L}\\p{N}²³/])(?![^.]*метр)", fix_magnitude, NULL},	/* #science #supsub */
	{"(\\d{1,2}[′']\\s?\\d{1,2}[.,]\\d+)\\s?[″\"]", NULL, "\\1 секунды"},	/* #geo #time */
	{"(, )д\\.(?=\\s?\\d{1,4}[а-яА-Я]?(?![\\p{L}\\p{N}]))(\\s?\\d{1,4}[а-яА-Я]?, )?(?:(стр)\\.(?=\\s?\\d))?", fix_house_word, NULL},	/* #address #abbr */
	{"(?<![\\p{L}\\p{N}])(\\d{1,2})([АБВГ])(?![\\p{L}\\p{N}])", fix_class_letter, NULL},	/* #code */
	{"((?:(?:1[5-9]|20)\\d\\d\\.\\s?[—–-]|\\.\\s?—|(?:фронт|ил|портр|табл|карт|схем)\\.,|(?i:объ[её]м)\\p{Ll}*(?:\\s?[—–:-])?)\\s?)(\\d{1,4}) ?[сc]\\.(?![\\p{L}])", fix_reference_size, NULL},	/* #ref #abbr */
	{"(?<![\\p{N}.,])()(\\d{2,4}) c\\.(?![\\p{L}])", fix_reference_size, NULL},	/* #ref #abbr */
	{"(?<![\\p{N}.,])(\\d{1,3}) л\\.\\s?(?=(?:фронт|ил|портр|карт)\\.)", fix_leaves, NULL},	/* #ref #abbr */
	{"(?<=лист |листа |листов )фронт\\.", fix_words_end, "фронтиспис"},	/* #ref #abbr */
	{"(?<![\\p{L}])[Аа]вт\\.\\s?(?=област|округ|республик)", fix_short_adjective, "автономн"},	/* #abbr #geo */
	{"(?<![\\p{L}])([Гг])ос\\.\\s?(?:(пед(?:агогич)?|техн?(?:ич)?|мед(?:иц)?)\\.\\s?)?(ун|ин)-т(а|у|ом|е)?(?![\\p{L}])", fix_institute, NULL},	/* #abbr */
	{"(?<![\\p{L}])([Гг])лав\\.\\s?ред\\.", NULL, "\\1лавный редактор"},	/* #ref #abbr */
	{"(?<![\\p{N}]\\s)(?<![\\p{L}\\p{N}])[Гг]л\\.\\s(?!ред|обр)(?=[а-яё]{3})", fix_short_adjective, "главн"},	/* #ref #abbr */
	{"([Пп]од )общ\\.\\s?ред\\.", NULL, "\\1общей редакцией"},	/* #ref #abbr */
	{"([Пп]од )общ\\.\\s?(?=ред)", NULL, "\\1общей "},	/* #ref #abbr */
	{"((?:редакцией|[Пп]од ред\\.) )акад\\.", NULL, "\\1академика"},	/* #ref #abbr #name */
	{"((?:редакцией|[Пп]од ред\\.) )проф\\.", NULL, "\\1профессора"},	/* #ref #abbr #name */
	{"\\((?=(?:укр|бел|белор|болг|серб|каз|тат|башк)\\.\\s\\p{Lu}\\p{Cyrillic})(укр|бел|белор|болг|серб|каз|тат|башк)\\.", fix_mapped,
	 "|укр=(по-украински|бел=(по-белорусски|белор=(по-белорусски|болг=(по-болгарски|серб=(по-сербски|каз=(по-казахски|тат=(по-татарски|башк=(по-башкирски|"},	/* #abbr */
	{"\\(((?:(?:амер|брит)\\.\\s?англ|серб|хорв|лит|латыш|эст|бел|белор|рус)\\.)\\)", fix_mapped,
	 "|амер. англ.=(американский английский)|амер.англ.=(американский английский)|брит. англ.=(британский английский)|брит.англ.=(британский английский)|серб.=(сербский)|хорв.=(хорватский)|лит.=(литовский)|латыш.=(латышский)|эст.=(эстонский)|бел.=(белорусский)|белор.=(белорусский)|рус.=(русский)|"},	/* #abbr */
	{"(?<=[;,:] )б/г(?![\\p{L}])", fix_words, "без года"},	/* #ref #abbr */
	{"(?<=[;,:] )к/г(?![\\p{L}])", fix_words, "картон, гуашь"},	/* #abbr */
	{"(?<=[;,:] )к/м(?![\\p{L}])", fix_words, "картон, масло"},	/* #abbr */
	{"(?<=[;,:] )х/м(?![\\p{L}])", fix_words, "холст, масло"},	/* #abbr */
	{"(?<![\\p{L}\\p{N}])DB2(?![\\p{L}\\p{N}])", fix_words, "ди би 2"},	/* #tech #latin */
	{"(?<![\\p{L}])([Вв])ып\\.\\s?(?=[\\dIVX№])", NULL, "\\1ыпуск "},	/* #ref #abbr */
	{"(?<![\\p{L}])и\\.\\s?о\\.(?=\\s[а-яё]|\\))", fix_acting, NULL},	/* #abbr */
	{"(?<![\\p{N}.,])(\\d{1,2}) тт\\.(?![\\p{L}])", fix_volumes, NULL},	/* #ref #abbr */
	{"(?<![\\p{L}])тт\\.\\s?(?=[\\dIVX])", fix_words, "тома "},	/* #ref #abbr */
	{"(?<![\\p{L}])([Кк])н\\.\\s?изд-во", NULL, "\\1нижное издательство"},	/* #ref #abbr */
	{"(?<![\\p{L}])Iss\\.\\s?(?=\\d)", fix_words, "выпуск "},	/* #ref #latin */
	{"(\\d)\\.e(\\d{1,3})(?![\\p{L}\\p{N}])", NULL, "\\1, и \\2"},	/* #ref */
	{"(?<![\\p{L}])(?:[Pp]|S)\\.\\s?(?=\\d+\\s?[—–-]\\s?\\d)", fix_words, "страницы "},	/* #ref #latin */
	{"(?<![\\p{L}])([Сс]м\\. ?)S\\. ?(?=\\d)", NULL, "\\1стр. "},	/* #ref #latin */
	{"(?<![\\p{L}.])S\\.\\s?(?=\\d)", fix_words, "страница "},	/* #ref #latin */
	{"(?<![\\p{L}])Bd\\.?\\s?(?=\\d+\\s?[—–-]\\s?\\d)", fix_words, "тома "},	/* #ref #latin */
	{"(?<![\\p{L}])Bd\\.?\\s?(?=\\d)", fix_words, "том "},	/* #ref #latin */
	{"(?<![\\p{L}])Nr\\.\\s?(?=\\d)", fix_words, "номер "},	/* #ref #latin */
	{"(?<![\\p{L}])([Пп])ер\\.(?=\\sс\\s)", NULL, "\\1еревод"},	/* #ref #abbr */
	{"((?<![\\p{L}])[Сс]\\s\\d{1,2}-го\\s(?:\\p{Ll}+\\.?\\s){0,2}?)изд\\.", NULL, "\\1издания"},	/* #ref #abbr */
	{"(?<![\\p{L}])subsp\\.", fix_words, "подвид"},	/* #science #latin */
	{"(?<![\\p{L}])s\\.\\s?l\\.(?![\\p{L}])", fix_words_end, "сенсу лато"},	/* #science #latin */
	{"(?<![\\p{L}])s\\.\\s?str\\.(?![\\p{L}])", fix_words_end, "сенсу стрикто"},	/* #science #latin */
	{"(?<![\\p{L}\\p{N}])LEGO(?![\\p{L}])", fix_words, "Лего"},	/* #latin */
	{"(?<![\\p{L}\\p{N}])CERN(?![\\p{L}])", fix_words, "Церн"},	/* #latin */
	{"(?<![\\p{L}\\p{N}])POSIX(?![\\p{L}])", fix_words, "позикс"},	/* #latin #tech */
	{"(?<![\\p{L}\\p{N}])UNIX(?![\\p{L}])", fix_words, "юникс"},	/* #latin #tech */
	{"(?<![\\p{L}\\p{N}])MINIX (\\d)\\.(\\d)(?![\\p{N}]|\\.\\d)", fix_version, NULL},	/* #tech #latin #number */
	{"(?<![\\p{L}\\p{N}])MINIX(?![\\p{L}])", fix_words, "миникс"},	/* #latin #tech */
	{"(?<![\\p{L}])МКАД(?=(?:а|у|ом|е)?(?![\\p{L}]))", fix_words, "Мкад"},	/* #acronym */
	{"(?<![\\p{L}])ЦИК(?=(?:а|у|ом|е)?(?![\\p{L}]))", fix_words, "Цик"},	/* #acronym */
	{"(?<![\\p{L}\\p{N}])Ö(?=3(?![\\p{N}]))", fix_words, "э "},	/* #latin */
	{"(?<![\\p{L}])(Disney)\\+", NULL, "\\1 плюс"},	/* #latin */
	{"(?<![\\p{L}\\p{N}@./-])Disney(?![\\p{L}\\p{N}’\x27]|\\.\\p{L})", fix_words, "Дисней"},	/* #latin */
	/* chart places, before "#" is read as "номер" */
	{"((?<![\\p{L}])(?i:достиг)\\p{Ll}* )(?:#|№) ?(\\d{1,3})(?![\\p{N}])", fix_chart_place, "g"},	/* #symbol #ordinal #case */
	{"((?<![\\p{L}])(?i:до) )# ?(\\d{1,3})(?![\\p{N}])", fix_chart_place, "g"},	/* #symbol #ordinal #case */
	{"((?<![\\p{L}])(?i:занял)\\p{Ll}* )# ?(\\d{1,3})(?![\\p{N}])", fix_chart_place, "a"},	/* #symbol #ordinal #case */
	{"((?<![\\p{L}])(?i:поднял)\\p{Ll}*(?: \\p{Ll}+){0,2} на )# ?(\\d{1,3})(?![\\p{N}])", fix_chart_place, "a"},	/* #symbol #ordinal #case */
	{"((?<![\\p{L}])(?i:дебютировал|был|находил|оказал|стартовал)\\p{Ll}* на )# ?(\\d{1,3})(?![\\p{N}])", fix_chart_place, "l"},	/* #symbol #ordinal #case */
	{"(?<![\\p{L}\\p{N}&#])#\\s?(?=\\d)", fix_words, "номер "},	/* #symbol */
	{"(?<![\\p{L}])N[°º]\\s?(?=\\d)", fix_words, "номер "},	/* #symbol */
	{"(?<![\\p{L}\\p{N}])×\\s?(?=[a-z]{3})", fix_words, ""},	/* #science #symbol */
	{"(UTC|GMT|МСК)\\s?([+−–-])\\s?(\\d{1,2})(?::00)?(?![\\p{N}:])", fix_utc, NULL},	/* #time */
	{"(?<![\\p{L}])(?:FROM|WHERE)(?![\\p{L}])", fix_sql, NULL},	/* #tech #latin */
	{"(?<![\\p{L}\\p{N}])[A-Z]{2,}(?:'[A-Z]+)?(?:[\\s()-]+[A-Z]+(?:'[A-Z]+)?){2,}(?![\\p{L}])", fix_lower, NULL},	/* #tech #latin */
	{"(?<![\\p{L}])(?:SELECT|FROM|WHERE|INSERT|INTO|UPDATE|DELETE|ORDER BY|GROUP BY|JOIN|VALUES)(?![\\p{L}])", fix_lower, "select "},	/* #tech #latin */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3}(?:,\\d{3})+|\\d{1,6})-[Yy]ear-[Oo]ld(?![\\p{L}])", fix_year_old, NULL},	/* #latin #number */
	{"(?<![\\p{L}\\p{N}])(\\d)n(?=\\s?=\\s?\\d)", NULL, "\\1 эн"},	/* #science */
	{"[ǫǪ]", fix_words, "о"},	/* #symbol */
	{"\\*?(?<![\\p{L}])((?=[a-zžščо]*[ьъ])(?=[ьъо]*[a-zžšč])[a-zžščоьъ]{2,})(?![\\p{L}])", fix_yer_word, NULL},	/* #symbol */
	{"(\\d+(?:[.,]\\d+)?)\\s?[′']\\s?[×x]\\s?(\\d+(?:[.,]\\d+)?)\\s?[′'](?![\\p{L}\\p{N}])", fix_arc_minutes, NULL},	/* #science #geo */
	{"(?<![\\p{L}])Z(?=[а-яё]{2})", fix_words, "З"},	/* #latin #symbol */
	{"(?<![\\p{L}\\p{N}])PS/?(?=[1-5](?![\\p{L}\\p{N}]))", fix_words, "пи эс "},	/* #tech #latin */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,2})(?:st|nd|rd|th)(?=\\s[A-Za-z])", fix_ordinal_english_words, NULL},	/* #latin #ordinal */
	{"(?<=\\d )(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)\\.?(?= (?:19|20)\\d\\d)", fix_mapped,
	 "|Jan=января|Feb=февраля|Mar=марта|Apr=апреля|May=мая|Jun=июня|Jul=июля|Aug=августа|Sep=сентября|Oct=октября|Nov=ноября|Dec=декабря|"},	/* #date #latin */
	{"(?<=[а-яё] )c(?= \\d)", fix_words, "с"},	/* #symbol */
	{"\\{\\s*(\\d[\\d\\s,.…]*?)\\s*\\}", NULL, "\\1"},	/* #symbol */
	{"(№\\s?\\d{1,3}) (?=(?:19|20)\\d\\d(?![\\p{N}]))", NULL, "\\1, "},	/* #ref */
	{"(?:(?<=[:,;] )|(?<=[:,;]))→\\s*(?=[\\p{Lu}\\d])", fix_words, ""},	/* #symbol */
	{"(?<![\\p{L}.])д\\. ?(?=\\d{1,4}[а-я]?/\\d)", fix_house_d, NULL},	/* #address */
	{"(?<![\\p{L}\\p{N}])((?:(?i:дом\\p{Ll}{0,2}|д\\.)\\s?(?:№\\s?)?|(?i:ул\\.|улиц\\p{Ll}*|пер\\.|"
	 "переул\\p{Ll}*|пр\\.|пр-т|просп\\.|проспект\\p{Ll}*|пл\\.|площад\\p{Ll}*|наб\\.|набережн\\p{Ll}*|"
	 "бульвар\\p{Ll}*|б-р|шоссе|ш\\.|проезд\\p{Ll}*)(?:\\s?[«\"]?(?:\\p{Lu}[\\p{L}-]*\\.?\\s?){1,3}[»\"]?\\s?,?|\\s?,)\\s?"
	 "(?:(?:д\\.|дом\\p{Ll}{0,2})\\s?)?))(\\d{1,4})([а-дА-Д]?)\\s?/\\s?(\\d{1,4})([а-дА-Д]?)"
	 "(?![\\p{L}\\p{N}/]|[.,]\\p{N}|\\s(?:дол|част|стоимост|площад|га|км|кв))", fix_house_slash, NULL},	/* #address */
	{"(?<![\\p{L}\\p{N}-])([A-Z])((?:-\\d{1,4}){1,4})((?:-(?:[A-ZА-ЯЁ]|[а-г]))+)(?![\\p{L}\\p{N}-])",
	 fix_sheet, NULL},	/* #code #geo */
	{"(?<![\\p{N}.])(?=[\\d.]*?(?<!\\d)0\\d)\\d{1,3}(?:\\.\\d{1,3}){3,}(?![\\p{N}]|\\.\\d)", fix_dotted, NULL},	/* #code #number */
	{"(\\+\\d{1,4}) (?=\\d{4}(?![\\p{N}]))", NULL, "\\1, "},	/* #code */
	{"((?<![\\p{L}])(?i:закон\\p{Ll}*|постановлени\\p{Ll}*|указ\\p{Ll}*|директив\\p{Ll}*|приказ\\p{Ll}*)\\s(?:№\\s?)?|№\\s?|номер\\s)(\\d+(?:/\\d+)+)(?![\\p{L}\\p{N}])", fix_doc_number, NULL},	/* #code */
	{"(?<![\\p{N}/])(?:(?<![\\p{L}])((?i:в|за))\\s)?1/(2|4|8|16|32|64|128)[\\s-](?=финал(\\p{Ll}*))", fix_final, NULL},	/* #sport #fraction */
	{"(?<![\\p{N}.,/])(\\d+),1/2(?![\\p{N}])(?=\\s(\\p{L}+))", fix_one_and_half, NULL},	/* #number #fraction */
	{"(?<![\\p{L}\\p{N}])([A-E])([1-4])((?:[a-e]+(?:\\([ivx]+(?: ?, ?[ivx]+)*\\))?){1,3})(?![\\p{L}\\p{N}])", fix_iucn, NULL},	/* #science #code */
	{"(\\p{Lu}\\p{Ll}+(?:ая|яя|ой|ей|ую)) ул\\.", fix_street_after, NULL},	/* #address #abbr */
	{"((?<![\\p{L}])(?:ОКАТО|ОКТМО|ОКПО|ОГРН|ОКВЭД|БИК|ИНН|КПП) )(\\d+(?: \\d+)+)(?![\\p{L}\\p{N}])", fix_code_groups, NULL},	/* #code */
	{"((?i:вход(?:ит|ят)|включа(?:ет|ют)|насчитыва(?:ет|ют|ется|ются)|име(?:ется|ются))(?: в себя)? )(\\d{1,4}) (?=(?!человек)[а-яё]{4,}(?![\\p{L}.])|(?!человек)[а-яё]{5,}\\.(?:\\s+\\p{Lu}|\\s*$))", fix_nom_count, NULL},	/* #case */
	{"(?<![\\p{N}.,])(\\d{1,4}) человек(?= (?:был|явля|остал|оказал|состав|работал|прожива|име|получ|погиб|стал))", fix_nom_people, NULL},	/* #case */
	{"((?<![\\p{L}])(?i:приз|гонорар|штраф|взнос) )(\\d{1,3}(?:[ .]\\d{3})+|\\d{1,8}) (?=(?:долларов|рублей|фунтов|евро)(?![\\p{L}]))", fix_nom_sum, NULL},	/* #case #money */
	{"((?<![\\p{L}])(?i:оценк)\\p{Ll}* )(\\d{1,2}(?:, \\d{1,2})+ и \\d{1,2})(?![\\p{N}]|[.,]\\d)", fix_nom_list, NULL},	/* #case */
	{"((?<![\\p{L}])(?i:из которых|из них|из не[её]) )(\\d{1,6}),(\\d{1,2}) ?(км²|км|м²|га|%)(?![\\p{L}\\p{N}²³/])", fix_nom_decimal, NULL},	/* #case #unit #supsub */
	{"((?<![\\p{L}])(?i:площад)\\p{Ll}* ?[:—–-]? ?\\d+(?:,\\d+)?),(?= ?(?:км|м)²)", NULL, "\\1"},	/* #unit #geo #symbol #supsub */
	{"(?<![\\p{L}\\p{N}.])С(\\d{1,2})(?![\\p{L}\\p{N}-]|[.,]\\d)", NULL, "эс \\1"},	/* #chem */
	{"(?<![\\p{N}.,])(\\d{2}),\\s?([XY]{2,4})(?![\\p{L}])", fix_karyotype, NULL},	/* #chem */
	{"(?<![\\p{N}/.,])(?!1\\s?/)(100|\\d{1,2}(?:[.,]\\d)?)\\s?/\\s?100(?![\\p{N}/]|[.,]\\d|\\s?мм)", NULL, "\\1 из 100"},	/* #fraction */
	{"((?i:оценк|балл|рейтинг)\\p{Ll}*[^.\\n]{0,40}?)(?<![\\p{N}.,/])(\\d{1,2}(?:[.,]\\d)?)/10(?![\\p{N}/]|[.,]\\d)", NULL, "\\1\\2 из 10"},	/* #fraction */
	{"(?<![\\p{N}.,/:-])(\\d{1,2})\\s?[—–-]\\s?(\\d{1,2})\\.(\\d{2})\\.((?:19|20)\\d\\d)(?![\\p{N}])(?!\\s?[—–-]\\s?\\d{1,2}\\.\\d\\d\\.)", fix_day_range, NULL},	/* #date #range */
	{"(?<![\\p{N}:])([01]?\\d|2[0-3]):([0-5]\\d)(?=, \\d{1,2} (?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря))", fix_time_before_date, NULL},	/* #time #date */
	{"(?<![\\p{N}.,/:-])(\\d{1,2}):([0-5]\\d),(\\d\\d)(?![\\p{N}:])", fix_race_time, NULL},	/* #time #sport */
	{"(?:номер |№\\s?|#)(\\d{1,3}) [-—–] (?=\\d{1,2} (?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря))", fix_issue_number, NULL},	/* #ref #date #symbol */
	{"(\\d\\(\\d{1,3}(?:[—–-]\\d{1,3})?\\):\\s?)(\\d{1,5})\\s?[—–-]\\s?(\\d{1,5})", fix_pages, NULL},	/* #ref #range */
	{"(?<![\\p{L}])M\\. (?=\\p{Lu}\\p{Ll})", NULL, "эм. "},	/* #name */
	{"(?<![\\p{L}])MII(?![\\p{L}])", NULL, "эм два"},	/* #latin #acronym */
	{"(?<![\\p{L}])MCI(?![\\p{L}])", NULL, "эм си ай"},	/* #latin #acronym */
	{"(?<![\\p{L}])CCIR(?![\\p{L}])", NULL, "си си ай ар"},	/* #latin #acronym */
	{"(?<![\\p{L}])MG FF(?![\\p{L}])", NULL, "эм гэ эф эф"},	/* #latin #acronym */
	{"(\\p{Lu}\\p{Ll}+ )CC(?![\\p{L}\\p{N}]|[ -]BY)", NULL, "\\1си си"},	/* #latin #acronym */
	{"(?<![\\p{L}])DV-(?=\\d)", NULL, "дэ вэ "},	/* #latin #acronym */
	{"((?i:тетрасоми|трисоми|моносоми|дисоми|полисоми|хромосом)\\p{Ll}*\\s)X(?![\\p{L}])", NULL, "\\1икс"},	/* #chem */
	{"(\\p{Ll}) I(?=»|\")", NULL, "\\1 один"},	/* #roman */
	{"(?<![\\p{N}.,/:-])(\\d{1,2})\\.\\s?([IVX]{1,4})\\.\\s?(1\\d{3}|20\\d\\d)(?![\\p{N}])", fix_roman_month, NULL},	/* #date #roman */
	{"(?<=— )((?:19|20)\\d\\d)-(0\\d|1[0-2])(?=\\.\\s*(?:—|$))", fix_issue_month, NULL},	/* #date #ref */
	{"(?<![\\p{N}.,/:-])(\\d{4})г\\.", NULL, "\\1 г."},	/* #year #abbr */
	{"(?<![\\p{L}\\p{N}.,/:-])((?:[Сс] )?)((?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря) )?((?:19|20)\\d\\d)(?: ?(?:года?|гг?\\.))? ?[-—–] ?(?:наст\\. ?(?:время|вр\\.)|настоящее время|н\\. ?в\\.|н/в(?![\\p{L}]))", fix_until_now, NULL},	/* #date */
	{"(?<![\\p{N}.,/:-])(\\d{4})\\s?[-—–]\\s?наст\\.\\s?(?:время|вр\\.)", NULL, "\\1 — настоящее время"},	/* #year #abbr #range */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) янв\\.(?=\\s+[\\p{Ll}\\d]|\\s*[,;)—–])", NULL, "\\1 января"},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) янв\\.(?=\\s+\\p{Lu}|\\s*$)", NULL, "\\1 января."},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) февр\\.(?=\\s+[\\p{Ll}\\d]|\\s*[,;)—–])", NULL, "\\1 февраля"},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) февр\\.(?=\\s+\\p{Lu}|\\s*$)", NULL, "\\1 февраля."},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) авг\\.(?=\\s+[\\p{Ll}\\d]|\\s*[,;)—–])", NULL, "\\1 августа"},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) авг\\.(?=\\s+\\p{Lu}|\\s*$)", NULL, "\\1 августа."},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) сент\\.(?=\\s+[\\p{Ll}\\d]|\\s*[,;)—–])", NULL, "\\1 сентября"},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) сент\\.(?=\\s+\\p{Lu}|\\s*$)", NULL, "\\1 сентября."},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) окт\\.(?=\\s+[\\p{Ll}\\d]|\\s*[,;)—–])", NULL, "\\1 октября"},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) окт\\.(?=\\s+\\p{Lu}|\\s*$)", NULL, "\\1 октября."},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) нояб\\.(?=\\s+[\\p{Ll}\\d]|\\s*[,;)—–])", NULL, "\\1 ноября"},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) нояб\\.(?=\\s+\\p{Lu}|\\s*$)", NULL, "\\1 ноября."},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) дек\\.(?=\\s+[\\p{Ll}\\d]|\\s*[,;)—–])", NULL, "\\1 декабря"},	/* #date #abbr */
	{"(?<![\\p{N}.,/:-])([0-3]?\\d) дек\\.(?=\\s+\\p{Lu}|\\s*$)", NULL, "\\1 декабря."},	/* #date #abbr */
	{"(?<![\\p{L}])((?i:январь|февраль|март|апрель|май|июнь|июль|август|сентябрь|октябрь|ноябрь|декабрь) )(\\d{3,4})(?:\\s?(?:года?|гг?\\.)(?![\\p{L}]))?(?= [—–-] (?i:январь|февраль|март|апрель|май|июнь|июль|август|сентябрь|октябрь|ноябрь|декабрь) \\d)", fix_ordinal_as, "gm"},	/* #date #year */
	{"((?i:январь|февраль|март|апрель|май|июнь|июль|август|сентябрь|октябрь|ноябрь|декабрь) \\d{3,4}(?:\\s?(?:года?|гг?\\.)(?![\\p{L}]))? [—–-] (?i:январь|февраль|март|апрель|май|июнь|июль|август|сентябрь|октябрь|ноябрь|декабрь) )(\\d{3,4})(?:\\s?(?:года?|гг?\\.)(?![\\p{L}]))?", fix_ordinal_as, "gm"},	/* #date #year */
	{"((?<![\\p{L}])(?i:январь|февраль|март|апрель|май|июнь|июль|август|сентябрь|октябрь|ноябрь|декабрь) \\d{3,4}) г\\.(?=\\s+(?:до |[\\p{Ll}])|\\s*[,;)])", NULL, "\\1 года"},	/* #date #year */
	{"((?i:тротил|заряд)\\p{Ll}*[^.\\n]{0,20}?\\d+) г(?=\\.)", NULL, "\\1 грамм"},	/* #unit #military */
	{"(?<![\\p{L}])([Сс] )((?:19|20)\\d\\d)(?= [—–] )", fix_ordinal_as, "gmy"},	/* #year #case */
	{"(?<![\\p{L}])([Сс] )((?:19|20)\\d\\d)(?= по н\\.)", fix_ordinal_as, "gmy"},	/* #year #case */
	{"((?<![\\p{L}])[Вв] [0-2]?\\d\\.[0-5]\\d и )([0-2]?\\d)\\.([0-5]\\d)(?![\\p{N}])", NULL, "\\1\\2:\\3"},	/* #time */
	{"((?i:чемпионат|кубк|кубок|первенств|олимпиад|универсиад)\\p{Ll}*(?: (?:мира|Европы|\\p{Lu}\\p{Ll}+)){0,2} )((?:19|20)\\d\\d)(?![\\p{N}\\p{L}]|\\s?[-—–/.,]\\s?\\d| и \\d| (?:год|гг?\\.))", fix_ordinal_as, "gm"},	/* #sport #year */
	{"((?i:чемпион)\\p{Ll}*(?: (?:мира|Европы|\\p{Lu}\\p{Ll}+)){0,2} )((?:19|20)\\d\\d) и ((?:19|20)\\d\\d) гг?\\.", fix_champion_years, NULL},	/* #sport #year */
	{"((?<![\\p{L}])[Сс] )((?:1\\d|20)\\d\\d)( по )((?:1\\d|20)\\d\\d) годы(?![\\p{L}])", fix_from_to_years, NULL},	/* #year #range #case */
	{"((?<![\\p{L}])[Вв] )((?:19|20)\\d\\d)\\s?[—–-]\\s?(\\d\\d)(?![\\p{N}\\p{L}]|-\\p{L}|\\s?[-—–/.]\\s?\\d)( гг?\\.(?![\\p{L}]))?", fix_year_pair, "l"},	/* #year #range #case */
	{"\\(\\s*(?:1\\d|20)\\d\\d\\s?[—–-]\\s?(?:1\\d|20)\\d\\d(?:\\s*[,;]\\s*(?:1\\d|20)\\d\\d\\s?[—–-]\\s?(?:1\\d|20)\\d\\d)*\\s*\\)", fix_year_list, NULL},	/* #year #range */
	{"(?<![\\p{L}])([IVXL]+)( )(?=(?:летн|зимн)(\\p{Ll}{2}) (?:Универсиад|Олимпиад|Спартакиад))", fix_games_roman, NULL},	/* #sport #roman #ordinal #case */
	{"(?<=[-—–] )нач\\.(?= [IVXL])", NULL, "начала"},	/* #century #abbr */
	{"((?<![\\p{L}])(?i:конца|начала|середины|половины|трети|четверти) )([IVXL]+)(?![\\p{L}])( вв?(?:\\.|(?![\\p{L}])))?", fix_part_of_century, NULL},	/* #century #roman #case */
	{"(?<![\\p{L}])((?i:корол[ьяюе]|королев[аыеу]|королём|цар[ьяюе]|цариц[аыеу]|император[ау]?|императриц[аыеу]|княз[ьяюе]|княгин[яиею]|хан[ау]?|султан[ау]?|шах[ау]?|пап[аыеу]|герцог[ау]?|граф[ау]?|эмир[ау]?|халиф[ау]?|фараон[ау]?)) ((?:[А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? ){1,3})([IVX]+)(?![\\p{L}\\p{N}-]|\\s?[—–]\\s?[IVXL])", fix_regnal, NULL},	/* #name #roman #case */
	{"(?<![\\p{L}])(x\\b)?((?:[А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? ){2})([IVX]+)(?![\\p{L}\\p{N}-]|\\s?[—–]\\s?[IVXL])", fix_regnal, NULL},	/* #name #roman #case */
	{"(?<![\\p{L}])(x\\b)?([А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? )([IVX]+)(?= [А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)?)", fix_regnal, NULL},	/* #name #roman #case */
	{"(?<![\\p{L}])(x\\b)?([А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? )([IVX]+)(?=, (?:[А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? ){1,3}[IVX]+(?![\\p{L}]))", fix_regnal, NULL},	/* #name #roman #case */
	{"((?i:престол|мвами|фараон)\\p{Ll}*[^.\\n]{0,40}? )([А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? )([IVX]+)(?![\\p{L}\\p{N}-]|\\s?[—–]\\s?[IVXL])", fix_regnal, NULL},	/* #name #roman #case */
	{"(?<![\\p{N}.,/:-])(\\d{1,4})-й (\\p{L}+)(?![\\p{L}-])", fix_femn_ordinal, NULL},	/* #ordinal #case */
	{"((?<![\\p{L}])(?i:из|от|для|до|без|около) )(\\d{1,4})-й(?![\\p{L}])", fix_ordinal_as, "gf"},	/* #ordinal #case */
	{"((?i:стал|был|оказал|остал|финиширова|приш)(?:а|ась|ла) (?:лишь |только )?)(\\d{1,4})-й(?![\\p{L}])", fix_ordinal_as, "if"},	/* #ordinal #case */
	{"((?<![\\p{L}])[Оо]на (?:лишь |только )?)(\\d{1,4})-й( (?:была|стала|оказалась))", fix_ordinal_as, "if"},	/* #ordinal #case */
	{"(?<![\\p{N}.,/:-])()(\\d{1,4})-ю(?![\\p{L}])", fix_ordinal_as, "af"},	/* #ordinal #case */
	{"((?<![\\p{L}])(?i:в|во|на|о|об) )(\\d{1,4})-м(?![\\p{L}])", fix_ordinal_as, "lm"},	/* #ordinal #case */
	{"((?i:финиширова|стал|оказал|приш[её]л|был|шёл)\\p{Ll}* )(\\d{1,4})-м(?![\\p{L}])", fix_ordinal_as, "im"},	/* #ordinal #case */
	{"((?<![\\p{L}])(?:на|и|,) )(\\d{1,4})-м(?= \\()", fix_ordinal_as, "lm"},	/* #ordinal #case */
	{"(?<![\\p{N}.,/:-])()(\\d{1,4})-том(?![\\p{L}])", fix_ordinal_as, "lm"},	/* #ordinal #case */
	{"(?<![\\p{N}.,/:-])()(\\d{1,4})-го(?![\\p{L}])", fix_ordinal_as, "gm"},	/* #ordinal #case */
	{"((?i:во главе|автор\\p{Ll}{0,2}|обладател\\p{Ll}+|представител\\p{Ll}+) )(\\d{1,4}) (\\p{L}+)", fix_count_genitive, NULL},	/* #case */
	{"((?i:большинство) в )(\\d{1,4}) из (\\d{1,4})", fix_majority, NULL},	/* #case */
	{"(?<![\\p{N}.,/:-])(?!(?<=\\d[ \\x{a0}\\x{202f}\\x{2009}])\\d\\d1(?!\\d))(\\d*1)(?<!11) (\\p{Ll}+)", fix_ends_in_one, NULL},	/* #case */
	{"((?<![\\p{L}])(?i:равн(?:ом|ый|ая|ое|ым|ого|ой|ую|ому)) )(\\d{1,4})(?:,(\\d{1,2}))?\\s?%", fix_percent_case, "d"},	/* #fraction #case */
	{"((?<![\\p{L}])[Сс] )(\\d{1,4})(?:,(\\d{1,2}))?\\s?%(?=[^.;\\n]{0,40}? до \\d+(?:,\\d+)?\\s?%)", fix_percent_case, NULL},	/* #fraction #case */
	{"((?<![\\p{L}])[Пп]о )(\\d{1,6}),(\\d{1,2})(?:\\s?(кг|мг|мл|км|см|мм|га|г|т|м|л|ц)"
	 "(?![\\p{L}\\p{N}/²³·])(?:\\.(?=\\s+\\p{Ll}))?|(?= \\p{Ll}+(?![\\p{L}])))", fix_po_decimal, NULL},	/* #case #number */
	{"((?<![\\p{L}])[Пп]о )(\\d{1,4}) (\\p{Ll}+(?:ам|ям))(?![\\p{L}])", fix_po_dative, NULL},	/* #case #number */
	{"((?i:самол[её]ты|л[её]тчики|бойцы|солдаты|командир\\p{Ll}*|штаб\\p{Ll}*) )(\\d{1,4}) ((?:авиа)?(?:отряда|полка|дивизии|бригады|корпуса|батальона|эскадрильи|армии|флотилии))(?![\\p{L}])", fix_unit_number, NULL},	/* #military #ordinal #case */
	{"((?<![\\p{L}])(?i:имени|им\\.) )([IVXL]+)(?= \\p{Ll})", fix_name_of, NULL},	/* #roman #name #case #ordinal */
	{"((?i:выпада)\\p{Ll}{0,4} )(\\d{1,5})\\s?[—–-]\\s?(\\d{1,5}) мм(?![\\p{L}])", fix_nominative_range, NULL},	/* #range #case #unit */
	{"([A-Za-z]{2,} )(\\d{1,2})(?= (?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря) (?:19|20)\\d\\d)", fix_ordinal_as, "gn"},	/* #date #latin */
	{"((?i:мест)\\p{Ll}{0,3} )с (\\d{1,3}) по (\\d{1,3})(?![\\p{N}\\p{L}])", fix_places, NULL},	/* #sport #case #ordinal */
	{"((?<![\\p{L}])(?:за|За) )(\\d{1,3})\\s?[—–-]\\s?(\\d{1,3})-е( мест)", fix_places, NULL},	/* #sport #range #ordinal */
	{"(?<![\\p{N}.,/:-])()(\\d{1,3})-е( места)(?![\\p{L}])", fix_ordinal_as, "np"},	/* #sport #range #ordinal */
	{"(?<![\\p{N}.,/:-])()(\\d0)(-годы)(?![\\p{L}])", fix_ordinal_as, "np"},	/* #year #ordinal */
	{"((?i:игры|играх|играми|играм) )(\\d{1,2})(?= Олимпиады)", fix_ordinal_as, "gf"},	/* #sport #ordinal #case */
	{"(?<![\\p{N}.,/:-])2-е офиц\\. изд\\.", NULL, "второе официальное издание"},	/* #ref #ordinal #abbr */
	{"(?<=затем )(x\\b)?([А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? )([IVX]+)(?![\\p{L}\\p{N}-]|\\s?[—–]\\s?[IVXL])", fix_regnal, NULL},	/* #name #roman #case */
	{"(?<=ый, |ий, |ой, )(x\\b)?([А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? )([IVX]+)(?![\\p{L}\\p{N}-]|\\s?[—–]\\s?[IVXL])", fix_regnal, NULL},	/* #name #roman #case */
	{"((?<![\\p{L}])(?i:дел[оауе]?)\\s(?:№\\s?)?\\d{1,4})-(0\\d*)(?![\\p{L}\\p{N}]|[-.,/]\\d)", fix_zeros, "-"},	/* #code */
	{"(?<![^\\s(«\"])(?<!\\d[ \\x{a0}])(?<!ISBN )(?<!ISBN: )(?<![Nn]o\\. )()(0\\d+)(?!\\s?\\(\\d{1,2}\\) \\p{Ll}|[\\p{N}]|[^\\s)»\",.;!?]|[.,;]\\S|\\s?[—–-]\\s?\\d{1,2} \\p{Ll}|\\s(?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря|час|мин|сек|лет|года?)|\\s?%)", fix_zeros, NULL},	/* #code #number */
	{"(№\\s?)(0\\d+)(?![\\p{N}]|[^\\s)»\",.;!?]|[.,;]\\S|\\s?[—–-]\\s?\\d{1,2} \\p{Ll}|\\s(?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря|час|мин|сек|лет|года?)|\\s?%)", fix_zeros, "-"},	/* #code #number */
	{"(?<![\\p{N}.,])(\\d{1,6}) (муж|жен)\\.(?= пола)", fix_sex, NULL},	/* #abbr #case */
	{"(?<![\\p{L}])муж\\.(?= пола)", NULL, "мужского"},	/* #abbr #case */
	{"(?<![\\p{L}])жен\\.(?= пола)", NULL, "женского"},	/* #abbr #case */
	{"((?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|ноября|декабря) )((?:19|20)\\d\\d)( — настоящее время)", fix_ordinal_as, "gmy"},	/* #date #year */
	{"()((?:19|20)\\d\\d)( — настоящее время)", fix_ordinal_as, "nm"},	/* #year */
	{"((?<![\\p{L}])[Сс] )((?:19|20)\\d\\d)(?= (\\p{Ll}+))", fix_year_verb, NULL},	/* #year #case */
	{"(?<=ого и )(x\\b)?([А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)? )([IVX]+)(?![\\p{L}\\p{N}-]|\\s?[—–]\\s?[IVXL])", fix_regnal, "g"},	/* #name #roman #case */
	/* characters that only confuse */
	/* readings of the 100-article check */
	{"(?<=\\d )c\\.(?![\\p{L}])", fix_words, "с."},	/* #symbol #latin */
	{"(?<![\\p{L}\\p{N}])([$€£]) (?=\\d)", NULL, "\\1"},	/* #money */
	{"([,(]\\s?)°[CС](?![\\p{L}])", NULL, "\\1градусы Цельсия"},	/* #unit */
	{"(?<![\\p{N}.,])(\\d{1,2}) ?ч ?(\\d{1,2}) ?м(?![\\p{L}²³])(?: ?(\\d{1,2}(?:[.,]\\d+)?) ?с(?![\\p{L}]))?", fix_hours_minutes, NULL},	/* #time */
	{"(\\d\\s*[—–-]\\s*\\d+(?:[.,]\\d+)?) л\\.\\s?с\\.(?=\\s+[А-ЯЁ]|\\s*$)", NULL, "\\1 лошадиных сил."},	/* #unit #abbr */
	{"(\\d\\s*[—–-]\\s*\\d+(?:[.,]\\d+)?) л\\.\\s?с\\.", NULL, "\\1 лошадиных сил"},	/* #unit #abbr */
	{"(?<![\\p{L}])св\\. (?=(лет|года|годах|годам|годами|год)(?![\\p{L}]))", fix_light_years, NULL},	/* #science #unit #abbr */
	{"(?<![\\p{L}\\p{N}])(\\d{1,4}) ДМ(?![\\p{L}])", fix_marks, NULL},	/* #money */
	{"((?:млн|млрд|тыс)\\.?) ДМ(?![\\p{L}\\p{N}])", NULL, "\\1 немецких марок"},	/* #money */
	{"(\\d)-cm-(?=\\p{L})", NULL, "\\1-сантиметровый "},	/* #unit #latin */
	{"(№\\s?\\d+)-пр(?![\\p{L}])", NULL, "\\1 пэ эр"},	/* #code */
	{"(№\\s?\\d+)-р(?![\\p{L}])", NULL, "\\1 эр"},	/* #code */
	{"(?<![\\p{L}\\p{N}])(\\d{2})([КНРА])-(\\d{3,4})(?![\\p{L}\\p{N}])", fix_road, NULL},	/* #code #address */
	{"(?<![\\p{L}\\p{N}°′″])N (?=\\d{1,6}(?![\\d°]|[.,]\\d))", fix_words, "номер "},	/* #symbol #ref */
	{"(?<![\\p{L}\\p{N}])Opera(?![\\p{L}\\p{N}])", fix_words, "Опера"},	/* #latin #tech */
	{"(?<![\\p{L}\\p{N}])V(\\d{1,2})(?![\\p{L}\\p{N}]|[.,]\\d)", fix_engine, NULL},	/* #code #latin */
	{"(?<![\\p{L}\\p{N}.,])(?:(?:[A-Z]\\d{1,2}){3,}|\\d{1,4}[A-Z]\\d{3,}[a-z]?)(?![\\p{L}\\p{N}])", fix_letter_digits, NULL},	/* #code #latin */
	{"(?:(?<![\\p{L}\\p{N}])|(?<=\\d[xх]))(\\d{1,4})\\s?[xх]\\s?(?=\\d{1,4}(?![\\p{L}\\p{N}])|\\d{1,4}[xх]\\d)", NULL, "\\1 на "},	/* #tech #symbol */
	{"(?<![\\p{L}\\p{N}«-])([А-ЯЁ][а-яё]{1,3})(\\d{1,2})(?![\\p{L}\\p{N}])", fix_model_digit, NULL},	/* #code #supsub */
	{"(?<![\\p{L}])(Т\\.|[Тт]ом) ([IVXL]+)(?![\\p{L}\\p{N}])", fix_volume_roman, NULL},	/* #ref #roman */
	{"(?<![\\p{N}.,/])(\\d{1,2}) \\((\\d{1,2})\\) (" MONTH ")", fix_two_styles, NULL},	/* #date */
	{"\\((с|по|до) (1\\d{3}|20\\d\\d)\\)", fix_since, NULL},	/* #year #case */
	{"(?<![\\p{L}])([Вв] )(\\d{1,4}) км(?= (?:к (?:северу|югу|западу|востоку|северо-|юго-)|на (?:север|юг|запад|восток|северо-|юго-)|южнее|севернее|восточнее|западнее|юго-|северо-))", fix_distance, NULL},	/* #geo #case */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})-й(\\s+и\\s+)(\\d{1,3})-й((?:\\s+\\p{Ll}+(?:ые|ие|ых|их)){0,2}\\s+)(\\p{Ll}+)(?![\\p{L}])", fix_ordinal_pair, NULL},	/* #ordinal #case */
	{"(?<![\\p{L}\\p{N}.,/—–-])(\\d{1,3})-(й|м) (?=([а-яё]+(?:ый|ий|ым|им))(?![\\p{L}]))", fix_ordinal_adjective, NULL},	/* #ordinal #case */
	{"(?<![\\p{L}\\p{N}.,/—–-])(\\d{1,3})-й (?=([а-яё]+(?:ой|ей)) ([а-яё]+)(?![\\p{L}]))", fix_ordinal_feminine, NULL},	/* #ordinal #case */
	{"(?<![\\p{L}])([Уу] \\d{1,2}) ч\\.(?=\\s*[,:;.\\[—)]|$|\\s+(?:словар|энциклопед|сборник))", NULL, "\\1 частях"},	/* #ref #abbr */
	{"([Мм]ежду )(\\d{1,2})\\.([0-5]\\d)(\\s+и\\s+)(\\d{1,2})\\.([0-5]\\d)(?![\\p{N}]|\\.\\d)", fix_clock, NULL},	/* #time #case */
	/* "лит. памятники", "лит. редактор": "литературный", not "литовский" */
	{"(?<![\\p{L}])([Лл])ит\\. (?=(?:памятники)(?![\\p{L}]))", NULL, "\\1итературные "},	/* #abbr #ref */
	{"(?<![\\p{L}])([Лл])ит\\. (?=(?:памятников)(?![\\p{L}]))", NULL, "\\1итературных "},	/* #abbr #ref */
	{"(?<![\\p{L}])([Лл])ит\\. (?=(?:редактор|критик|музей|институт|журнал|процесс|кружок|вечер|конкурс)(?![\\p{L}]))", NULL, "\\1итературный "},	/* #abbr #ref */
	{"(?<![\\p{L}])([Лл])ит\\. (?=(?:редактора|портрета)(?![\\p{L}]))", NULL, "\\1итературного "},	/* #abbr #ref */
	{"(?<![\\p{L}])([Лл])ит\\. (?=(?:редакция|обработка|газета|энциклопедия|премия|критика|деятельность|запись)(?![\\p{L}]))", NULL, "\\1итературная "},	/* #abbr #ref */
	{"(?<![\\p{L}])([Лл])ит\\. (?=(?:редакцией|обработкой|записью)(?![\\p{L}]))", NULL, "\\1итературной "},	/* #abbr #ref */
	{"(?<![\\p{L}])([Лл])ит\\. (?=(?:наследство|общество|объединение|творчество|приложение)(?![\\p{L}]))", NULL, "\\1итературное "},	/* #abbr #ref */
	/* a lower-case "m" after a number is metres ("12 m."); "M" is left alone */
	{"(?<![\\p{L}\\p{N}.,])(\\d+(?:[.,]\\d+)?)[ \\x{A0}]?m(?![\\p{L}\\p{N}²³/’\x27])", NULL, "\\1 м"},	/* #unit #latin */
	/* "в 2-м сезоне", "с II по IV": the numeral starts with "вт", the preposition takes "о" */
	{"(?<![\\p{L}\\p{N}])([ВвКкСс]) (?=2-?(?:м|му|го|й|е|я|ю|ой|ом|ым|ых|ые)(?![\\p{L}\\p{N}])|"
	 "II(?![IVXL\\p{L}\\p{N}])|втор(?:ой|ом|ого|ому|ым|ую|ая|ое|ые|ых)(?![\\p{L}]))", NULL, "\\1о "},	/* #ordinal #case */
	{"[↗↘]\\s*(?=\\d)", fix_words, ""},	/* #symbol */
	{"(?<![\\p{Latin}\\p{N}])c(?= \\d{1,2} " MONTH ")", fix_words, "с"},	/* #symbol #date */
	{"\\s*\\[неопр\\.[^\\]\\n]*\\]", fix_words, ""},	/* #symbol #ref #supsub */
	/* footnote marks "[5]", before "[" becomes "(" and R51 keeps it */
	{"[ \\t]*(?<![A-Za-z0-9_])\\[\\s*\\d{1,3}(?:\\s*[,—–-]\\s*\\d{1,3})*\\s*\\]", fix_words, ""},	/* #ref #symbol #supsub */
	{"(?<=\\S) //(?= \\S)", fix_words, "."},	/* #ref #symbol */
	{"(?<=\\S) / (?=(?i:под|пер|перевод|ред|сост|отв)\\b)", fix_words, ", "},	/* #ref #symbol */
	{"(?<![\\p{L}.])СПб\\.?(?![\\p{L}])", fix_words_end, "Санкт-Петербург"},	/* #geo #abbr */
	/* codes, before anything reads their digits */
	{"(?<![\\p{L}\\p{N}/.])((?i:doi):?\\s*)?(10\\.\\d{4,9}/[^\\s]*[^\\s.,;:)\\]»\"])",
	 fix_doi, NULL},	/* #ref #code */
	{"(?<![\\p{L}])(ISBN|ISSN)(?:-1[03])?:?\\s*((?:\\d[\\d-]{6,}[\\dXХ]))(?![\\p{L}\\p{N}])",
	 fix_isbn, NULL},	/* #ref #code */
	{"(?<![\\p{L}])(СНиП|СанПиН|ГОСТ(?: Р)?|ОСТ|СП|РД)\\s+(\\d+(?:[.-]\\d+)+)(?![\\p{L}\\p{N}])",
	 fix_standard, NULL},	/* #code */
	{"(?<![\\p{L}\\p{N}])(?:RU|US|EP|SU)\\d{5,}[A-CС]\\d?(?![\\p{L}\\p{N}])", fix_patent, NULL},	/* #code #ref */
	/* initials written together: "А.С.Пушкина" */
	{"(?<![\\p{L}.])([А-ЯЁ]|Дж)\\.(?=(?:[А-ЯЁ]|Дж)\\.)", NULL, "\\1. "},	/* #name */
	{"(?<![\\p{L}])([А-ЯЁ]|Дж)\\.(?=[А-ЯЁ]\\p{Ll}+)", NULL, "\\1. "},	/* #name */
	/* "ш." is шоссе only in lower case (rn-address.c); here after its adjective */
	{"([А-ЯЁ]\\p{Ll}+(?:ом|ое|ому|им)) ш\\.", fix_highway, NULL},	/* #address #abbr */
	{"(?<![\\p{L}])(в|во|В|Во|из|Из|близ|у|около|под|Под) с\\. (?=[А-ЯЁ]\\p{Ll})", fix_village,
	 NULL},	/* #geo #abbr */
	{"(?<=[°′″\\d]|секунды)\\s*с\\.\\s*ш\\.", fix_words_end, " северной широты"},	/* #geo #abbr */
	{"(?<=[°′″\\d]|секунды)\\s*ю\\.\\s*ш\\.", fix_words_end, " южной широты"},	/* #geo #abbr */
	{"(?<=[°′″\\d]|секунды)\\s*в\\.\\s*д\\.", fix_words_end, " восточной долготы"},	/* #geo #abbr */
	{"(?<=[°′″\\d])\\s*з\\.\\s*д\\.", fix_words_end, " западной долготы"},	/* #geo #abbr */
	/* editors and editions */
	{"(?<![\\p{L}])([Гг]л?)\\.\\s?ред\\.\\s?(хим|физ\\.-мат|мед|техн)\\.\\s?лит\\.",
	 fix_chief_editorial, NULL},	/* #ref #abbr */
	{"(?<![\\p{L}])Гл\\.\\s?ред\\.", fix_words, "Главный редактор"},	/* #ref #abbr */
	{"(?<![\\p{L}])гл\\.\\s?ред\\.", fix_words, "главный редактор"},	/* #ref #abbr */
	{"(?<![\\p{L}])Отв\\.\\s?ред\\.", fix_words, "Ответственный редактор"},	/* #ref #abbr */
	{"(?<![\\p{L}])отв\\.\\s?ред\\.", fix_words, "ответственный редактор"},	/* #ref #abbr */
	{"(?<![\\p{L}])Под\\s+ред\\.", fix_words, "Под редакцией"},	/* #ref #abbr */
	{"(?<![\\p{L}])под\\s+ред\\.", fix_words, "под редакцией"},	/* #ref #abbr */
	{"(?<![\\p{L}])СНиП(?=(?:а|у|ом|е|ы|ов|ам|ами|ах)?(?![\\p{L}]))", fix_literal, "снип"},	/* #acronym */
	{"(?<![\\p{L}])СанПиН(?=(?:а|у|ом|е|ы|ов|ам|ами|ах)?(?![\\p{L}]))", fix_literal, "санпин"},	/* #acronym */
	{"(?<![\\p{L}])КоАП(?=(?:а|у|ом|е)?(?![\\p{L}])(?!\\s(?:РФ|России)))", fix_literal, "Ко+ап"},	/* #acronym */
	{"(?<![\\p{L}])((?:[Ии]зд\\.(?:\\s*\\d{1,3}-е)?|[Ии]здание),\\s*)"
	 "((?:доп|перераб|испр)\\.(?:(?:\\s*и\\s+|,?\\s*)(?:доп|перераб|испр)\\.)*)",
	 fix_edition_after, NULL},	/* #ref #abbr */
	{"(?<![\\p{L}])(?:(\\d{1,3})(?:-е|-ое|\\.)?\\s*)?((?:(?:доп|перераб|испр)\\.(?:\\s*и)?\\s*)*)"
	 "изд\\.(?![\\p{L}-])(?:\\s*(\\d{1,3})-е(?!\\p{L}))?", fix_edition, NULL},	/* #ref #abbr */
	{"(?<![\\p{L}\\p{N}.,—–-])(\\d{1,3})(\\s+)(?=изд(?:ание|ания)(?![\\p{L}]))", fix_edition_number, NULL},	/* #ref #abbr */
	{"(?<![\\p{L}])Лат\\. +(?=\\p{Latin})", fix_words, "Латинское "},	/* #abbr */
	{"(?<![\\p{L}])((?:[Оо]б?|[Вв]о?|[Нн]а|[Пп]ри)) нем(?![\\p{L}]|\\. *[\\p{Ll}\\p{Latin}])", NULL, "\\1 нём"},	/* #symbol */
	{"(?<![\\p{L}])([Пп]о) сост\\. ?(?=на(?![\\p{L}]))", NULL, "\\1 состоянию "},	/* #abbr */
	{"(?<![\\p{L}-])([Уу])н-(?=(?:т|та|те|ту|том|ты|тов|тах|тами|там)(?![\\p{L}]))", NULL, "\\1ниверсите"},	/* #abbr */
	{"(?<![\\p{L}-])([Ии])н-(?=(?:т|та|те|ту|том|ты|тов|тах|тами|там)(?![\\p{L}]))", NULL, "\\1нститу"},	/* #abbr */
	{"(?<![\\p{L}-])((?i:англ|нем|фр|франц|исп|лат|укр|др\\.-греч|греч|яп|кит|рум|итал|болг|"
	 "польск|чеш|кор|швед|араб|эст|белор|норв|венг))\\.(?![\\p{L}-])\\s*", fix_language, NULL},	/* #abbr */
	{"[ \\t]*\\((?:по-японски|по-китайски|по-корейски)\\s*[\\p{Han}\\p{Hiragana}\\p{Katakana}\\p{Hangul}ー・]+"
	 "(?:\\s+[\\p{Han}\\p{Hiragana}\\p{Katakana}\\p{Hangul}ー・]+)*\\s*\\)", fix_words, ""},	/* #symbol #latin */
	{"[\\p{Han}\\p{Hiragana}\\p{Katakana}\\p{Hangul}ー・]+", fix_drop_cjk, NULL},	/* #symbol #latin */
	{"(?<![\\p{L}])([Тт]реки|[Ээ]пизоды) (\\d{1,2} ?[—–-] ?\\d{1,2}(?:(?:,| и) \\d{1,2} ?[—–-] ?\\d{1,2})*)(?![\\p{N}])", fix_tracks,
	 NULL},	/* #range */
	{"(?<![\\p{L}\\p{N}:.,])(\\d{1,3}):(\\d)(?![\\p{N}:]|[.,]\\p{N})", fix_score, NULL},	/* #sport */
	{"(?<![\\p{L}\\p{N}])([fg])\\(([xytn])\\)", fix_function, NULL},	/* #science */
	{"(?<=\\p{Cyrillic}) ?→ ?(?=\\p{Cyrillic})", fix_words, " — "},	/* #symbol */
	{"(?<![\\p{L}])(January|February|March|April|May|June|July|August|September|October|"
	 "November|December) (\\d{1,2}), (1[6-9]\\d\\d|20\\d\\d)(?![\\p{N}])", fix_english_date, NULL},	/* #date #latin */
	{"(?<![\\p{L}])St\\.(?= \\p{Lu}\\p{Ll})", fix_words, "Saint"},	/* #latin #abbr #name */
	{"((?:[Зз]рител(?:ей|и)|[Пп]осещаемость|[Вв]местимость)\\s*[:—–-]?\\s*\\d{1,3}),(?=\\d{3}(?!\\p{N}))",
	 NULL, "\\1"},	/* #number */
	{"\\((1\\d{3}|20\\d\\d)\\s*[—–-]\\s*(?:\\.\\.\\.|…)\\)", fix_open_years, NULL},	/* #year */
	{"(?<=[—–] )(\\d{1,4})[—–-](\\d{1,4}) с\\.", fix_last_pages, NULL},	/* #ref */
	/* volumes, pages, counts */
	{"(?<![\\p{L}\\p{N}.,—–-])(\\d{1,4}) p\\.(?![\\p{L}])", fix_page_count, NULL},	/* #ref */
	{"(?<![\\p{L}])(Т\\.|[Тт]ом) (\\d{1,3})(?=\\s*(?:\\.(?!\\d)|—|– |,(?!\\d)|\\)|$))", fix_volume, NULL},	/* #ref */
	{"(?<![\\p{L}])т\\.\\s*(?=\\d+\\s*[—–-]\\s*\\d)", fix_words, "тома "},	/* #ref #abbr #unit */
	{"(?<![\\p{L}\\p{N}.,])([ВвУу] )?(\\d{1,3}) т\\.(?![\\p{L}])", fix_tonnes_volumes, NULL},	/* #ref #abbr #unit */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,4}) (кн|доп|муж|жен)\\.(?![\\p{L}])", fix_counted, NULL},	/* #ref #abbr #case */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,4}) (л)\\.(?=\\s*(?:илл|ил\\.|табл|карт|черт|факс|портр))",
	 fix_counted, NULL},	/* #ref #abbr #case */
	{"(?<=листов |лист |листа )(?:илл|ил)\\.", fix_words, "иллюстраций"},	/* #ref #abbr #case */
	{"([Вв] )(\\d{1,2}) д\\.(?![\\p{L}])(?!\\s*\\d)", fix_acts, NULL},	/* #ref #abbr #case */
	{"(?<![\\p{L}])([Вв] )(" R ") ч\\.", fix_part, NULL},	/* #ref #roman #abbr */
	{"(?<![\\p{N}])((?:19|20)\\d\\d)\\.(\\s*—\\s*)?(\\d{2,4})\\s*с\\.(?![\\p{L}])",
	 fix_pages_after_year, NULL},	/* #ref #abbr */
	{"((?:\\. |^)— ?)(\\d{2,4}) с\\.(?![\\p{L}])", fix_reference_pages, NULL},	/* #ref #abbr */
	{"(?<![\\p{L}])[СC]\\.\\s*(?=\\d)(\\d+\\s*[—–-]\\s*\\d+)", fix_pages_range, NULL},	/* #ref */
	{"(?<![\\p{L}])pp\\.\\s*(?=\\d)", fix_words, "страницы "},	/* #ref */
	{"(?<![\\p{L}])p\\.\\s*(?=\\d)", fix_words, "страница "},	/* #ref */
	{"(?<![\\p{L}])vol\\.\\s*(?=[\\dIVX])", fix_words, "том "},	/* #ref #latin */
	{"(?<![\\p{L}])vs\\.?(?![\\p{L}])", fix_words, "против"},	/* #latin #abbr */
	/* eingetragener Verein, "V" is not the Roman five */
	{"(?<![\\p{L}\\p{N}.])e\\. ?V(?:\\.|(?![\\p{L}\\p{N}]))", fix_words_end, "э фау"},	/* #latin #abbr */
	{"(№\\s*\\d+)-(" R ")(?![\\p{L}\\p{N}])", fix_number_roman, NULL},	/* #code #roman */
	{"(?<![\\p{N}])(\\d{1,4}) (?i:чел)\\.\\s*/\\s*км²", NULL,
	 "\\1 человек на квадратный километр"},	/* #unit #geo #abbr #supsub */
	{"(?<![\\p{L}])чел\\.\\s*/\\s*(?:км²|кв\\.\\s*км)", fix_words,
	 "человек на квадратный километр"},	/* #unit #geo #abbr #supsub */
	/* centuries */
	{"(?<![\\p{L}])([Вв]о? )(" R ")(\\s*[—–-]\\s*)(начале|конце|середине|первой половине|"
	 "второй половине) (" R ") (?:веков|вв\\.)", fix_century_span, NULL},	/* #century #roman #case */
	{"((?:начал[аеуо]|конц[аеу]|середин[аеыу]|половин[аеыу]|трет[ьи]|четверт[ьи])\\s+)(" R ")"
	 "(?=\\s+(?:и|—|–)\\s)", fix_century_first, NULL},	/* #century #roman #case */
	{"((?:гг\\.|годы|годах|годов|года)\\s+)(" R ")\\s+в\\.(?!\\s?в\\.)", fix_century_of_years,
	 NULL},	/* #century #roman #case */
	/* numerals before their noun */
	{"(?<![\\p{L}])(" R ")((?:\\s*\\(\\d{4}\\))?\\s*(?:и|,)\\s*)(" R ")(\\s+степеней)",
	 fix_two_degrees, NULL},	/* #roman #ordinal #case */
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
	 "триместр\\p{Ll}{0,3}|округ\\p{Ll}{0,3}|мест\\p{Ll}{0,2}|войн\\p{Ll}{0,2}|ассамбле\\p{Ll}{1,3}|дум\\p{Ll}{1,3}|"
	 "династи\\p{Ll}{1,3}))(?![\\p{L}])",
	 fix_roman_noun, NULL},	/* #roman #ordinal #case */
	{"(?<![\\p{L}\\p{N}.,/-])(?<!\\p{N}[—–])(\\d{1,2}) (ранга|гильдии|созыва|разряда|степени|"
	 "степенью|класса)(?![\\p{L}])", fix_rank_digit, NULL},	/* #roman #ordinal #case */
	{"(?<![\\p{L}])([А-ЯЁ]\\p{Ll}+) (" R ")(?![\\p{L}\\p{N}])(?: (\\d{1,2}) (" MONTH "))?",
	 fix_ruler, NULL},	/* #name #roman */
	{"(?<![\\p{L}-])(\\p{L}{3,12})( )([IVX])(?![\\p{L}\\p{N}]|-\\p{L}|\\.\\s?(?:\\p{Latin}|\\p{Lu}\\.)|"
	 "\\s?[a-z]|\\s+(?:в\\.|вв\\.|век|столет)|\\s?(?:[—–-]|,|и)\\s?[IVXL\\d])", fix_noun_roman, NULL},	/* #name #roman */
	{"(?<=[A-Za-z] )" R "(?= в " MONTH "| в (?:январе|феврале|марте|апреле|мае|июне|июле|"
	 "августе|сентябре|октябре|ноябре|декабре))", fix_cardinal_roman, NULL},	/* #roman #latin #date */
	{"(?<![\\p{L}])Х{2,3}(?= (?:лет|года|раз|дней)(?![\\p{L}]))", fix_words, "тридцать"},	/* #roman */
	/* Latin names and letters */
	{"(?<![\\p{L}\\p{N}.])(\\d{1,2})(DX|AD)(?![\\p{L}\\p{N}])", fix_digit_letters, NULL},	/* #code #latin */
	{"(?<![\\p{L}\\p{N}])F/(?=\\d)", fix_words, "эф "},	/* #latin #code */
	{"(?<![\\p{L}\\p{N}/.])(?<!\\p{N} )(?:CMR|CM|MM|ML|MDI|MD|CD|DC|CV|XC|DI|MI|LI|DVI|MCI|CC(?!-[а-яё]| (?:лет|век|годо|BY)))(?![\\p{L}\\p{N}/²³])", fix_spelled,
	 NULL},	/* #latin #acronym #roman */
	{"(?<![\\p{L}])CC[ -]BY(-NC)?(?:-(SA|ND))?((?: \\d\\.\\d)?)(?![\\p{L}])", fix_cc, NULL},	/* #latin #tech */
	{"(?<![\\p{L}\\p{N}])\\p{Latin}{2,}(?![\\p{L}\\p{N}])", fix_diacritic, NULL},	/* #latin */
	{"(?<![\\p{L}])(ТЮЗ|МХАТ|ГУМ|ЦУМ|ВУЗ|МИД|ЗАГС)(?=[аеуы]\\p{Ll}?(?![\\p{L}]))",
	 fix_word_acronym, NULL},	/* #acronym */
	{"«([А-ЯЁ]\\p{Ll}+)(\\d{1,2})»", fix_name_digit, NULL},	/* #code #name #supsub */
	/* numbers */
	{ADDR "([^;\\n]{0,40}?(?<![\\p{N}]))()", NULL, NULL},   /* placeholder, see HOUSE */	/* #address */
	{"((?:19|20)\\d\\d)\\s*[—–-]\\s*(\\d{1,3})-(е|я|й)(?= (?:место|серия|сезон|эпизод|$))",
	 fix_year_place, NULL},	/* #sport #year */
	{"((?:19|20)\\d\\d)\\s*[—–-]\\s*(\\d{1,3})() (серия|место|сезон|эпизод)(?![\\p{L}])",
	 fix_year_place, NULL},	/* #sport #year */
	{"(?<![\\p{L}\\p{N}.,—–/№-])(\\d{1,3}) (место|серия)(?![\\p{L}])", fix_place, NULL},	/* #ordinal */
	{"(?<![\\p{L}\\p{N}.,—–/№-])(\\d{1,2})-го(?![\\p{L}])", fix_go, NULL},	/* #ordinal #case */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})(?:st|nd|rd|th)(?![\\p{L}\\p{N}])", fix_english_ordinal,
	 NULL},	/* #latin #ordinal */
	{"(?<![\\p{L}\\p{N}.,:/№—–-])(?<!\\p{N} )(\\d{1,4}) "
	 "([а-яё]{3,})(?![\\p{L}-])", fix_paucal, NULL},	/* #case */
	{"\\((\\d{3,4}) г\\.\\)", fix_year_bracket, NULL},	/* #year */
	{"\\((1\\d{3}|20\\d\\d)\\s*[—–-]\\s*(1\\d{3}|20\\d\\d)\\)", fix_year_span, NULL},	/* #year #range */
	{"(?<![\\p{L}\\p{N}.,:/№—–-])(1[5-9]\\d\\d|20\\d\\d)\\s*[—–-]\\s*(1[5-9]\\d\\d|20\\d\\d)"
	 "(?=\\s*(?:[.;)]|$))", fix_bare_years, NULL},	/* #year #range */
	{"(?<![\\p{L}\\p{N}])((?:\\d+\\s*[—–-]\\s*)?)(\\d{1,4}) г(?:\\.(?!\\s?г\\.)|(?=[,;)]))",
	 fix_grams, NULL},	/* #unit */
	{"(?<![\\p{L}\\p{N}])(\\d{1,2}(?:[.,]\\d)?)([\"”″])(?![\\p{L}\\p{N}])", fix_inches, NULL},	/* #unit */
	{"(?<![\\p{N}.:])(\\d{1,2})\\.([0-5]\\d),(\\d\\d)(?![\\p{N}])", fix_sports_time, NULL},	/* #time #sport */
	{"(?<![\\p{N}.:])(\\d{1,2})\\.([0-5]\\d)\\.(\\d\\d)(?![\\p{N}]|\\.\\p{N})", fix_sports_time, NULL},	/* #time #sport */
	{"(?<![\\p{L}])([Сс]о? )(\\d{1,2})\\.([0-5]\\d)(\\s*(?:до|по|—|–|-)\\s*)(\\d{1,2})\\."
	 "([0-5]\\d)(?![\\p{N}]|\\.\\d)", fix_clock, NULL},	/* #time #range #case */
	{"(?<![\\p{L}])[Пп]о н\\.\\s?в\\.", fix_words_end, "по настоящее время"},	/* #abbr #year */
	{"(?<![\\p{L}])(?:н/в|н\\.\\s?в\\.)(?![\\p{L}])", fix_words_end, "настоящее время"},	/* #abbr #year */
	{"(?<![\\p{N}.,])(\\d{1,5})-лети(\\p{Ll}+)", fix_anniversary, NULL},	/* #number #case */
	{"(?<![\\p{N}.,/])(\\d{1,2}[.,]\\d)\\s*/\\s*(10|100|5)(?![\\p{N}/]|[.,]\\p{N})", fix_mark, NULL},	/* #fraction */
	{"(?<![\\p{N}/.])(\\d{1,2})/(\\d{1,2})/((?:19|20)\\d\\d)(?![\\p{N}/])", fix_slash_date,
	 NULL},	/* #date */
	{"((?<![\\p{L}])(?i:сезон)\\p{Ll}* )((?:19|20)\\d\\d/\\d\\d(?:(?:, | и )(?:19|20)\\d\\d/\\d\\d)*)(?![\\p{N}/]|[.,]\\d)(?! ?(?:год|гг?\\.))", fix_season_named, NULL},	/* #sport #year */
	{"(?<![\\p{N}/.,])((?:19|20)\\d\\d)/((?:19|20)?\\d\\d)(?![\\p{N}/.,]\\d)(?![\\p{N}/])", fix_season,
	 NULL},	/* #sport #year */
	{"\\(\\s*(\\d{1,6})\\s*%\\s*\\)", fix_percent_bracket, NULL},	/* #fraction #symbol */
	{"(?<![\\p{L}])([Вв] |[Пп]о )((?:\\d{1,4}, )+\\d{1,4} и \\d{1,4})(?= (руб|копе))",
	 fix_value_list, NULL},	/* #case #money */
	{"([Кк]аждые )(\\d)\\s*[—–-]\\s*(\\d)(?=\\s\\p{L})", fix_every, NULL},	/* #range #case */
	{"(?<![\\p{N}.,])(\\d{1,3})\\.(000)(?![\\p{N}.,])(?= \\p{Cyrillic})", NULL, "\\1\\2"},	/* #number */
	{"(?<![\\p{N}.,])(\\d),(\\d{3})(?=-[A-Za-z])", NULL, "\\1\\2"},	/* #number #latin */
	/* years of publications */
	{"(\\d{1,2} " MONTH "),\\s*(?=(?:19|20)\\d\\d(?!\\p{N}))", NULL, "\\1 "},	/* #date */
	{":\\s*[^:;.\\n]{2,60}, (?:19|20)\\d\\d(?=\\.(?:\\s|$)|\\s*$|\\.\\s*—)", fix_add_year,
	 " год"},	/* #year #ref */
	{"(?<![\\p{L}])[Сс] (?:19|20)\\d\\d(?=\\.(?:\\s+[А-ЯЁ]|\\s*$))", fix_add_year, " года"},	/* #year #ref */
	/* a year after a title, before pages or a colon, between the dashes of a reference */
	{"[»\"]\\s?,\\s*(?:19|20)\\d\\d(?=\\s\\(|[,.](?:\\s|$)|\\s*$)", fix_add_year, " год"},	/* #year #ref */
	{"(?<![\\p{N}])(?:19|20)\\d\\d(?=\\s+с\\.\\s*\\d)", fix_add_year, " год"},	/* #year #ref */
	{"^\\s*(?:19|20)\\d\\d(?=:\\s)", fix_add_year, " год"},	/* #year #ref */
	{"(?<=— )(?:19|20)\\d\\d(?=\\.\\s*(?:—|$))", fix_add_year, " год"},	/* #year #ref */
};

/* the house letters: matched apart, the letter may stand far behind the street */
static const char *const HOUSE[] = {
	"(" ADDR "(?:\\s[^;\\n]{0,40}?)??[\\s,№])(\\d{1,4})([А-Е])(?![\\p{L}\\p{N}])",	/* #address */
	"((?<![\\p{L}])(?:а|бэ|вэ|гэ|дэ|е)(?:, | и ))(\\d{1,4})([А-Е])(?![\\p{L}\\p{N}])",	/* #address #code */
};

/* ---- R74 ---- */

/* several capitals are left for the reading of abbreviations ("2ТЭ10"), unless they are a
 * unit: "9А39МБ" */
static int abbreviation(const uint32_t *s, size_t n)
{
	static const char32_t *const UNITS[] = {
		U"ГБ", U"ГВ", U"ГЦ", U"ДМ", U"КА", U"КБ", U"КВ", U"КГ", U"КМ", U"МА", U"МБ",
		U"МВ", U"МГ", U"МК", U"МЛ", U"ММ", U"МН", U"НМ", U"ПА", U"СМ", U"ТБ",
	};
	if (n < 2)
		return 0;
	for (size_t u = 0; u < sizeof UNITS / sizeof *UNITS; u++)
		if (n == 2 && s[0] == UNITS[u][0] && s[1] == UNITS[u][1])
			return 0;
	return 1;
}

/* "11Ф627": a designation, its letters are named and never units */
static int fix_designation(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *x = rn_group(m, 2, &n);
	/* "50Х50" is a size */
	if (n == 1 && x[0] == U'Х' && has(m, 3) && (!has(m, 4) || m->start[4] == m->end[4]))
		return keep(o, m);
	int first = 1;
	for (size_t i = m->start[0]; i < m->end[0];) {
		if (rn_py_decimal(m->s[i]) < 0) {
			size_t e = i;
			while (e < m->end[0] && rn_py_decimal(m->s[e]) < 0)
				e++;
			int whole = abbreviation(m->s + i, e - i);
			if (whole && !first && rn_str_putc(o, ' ') < 0)
				return -1;
			for (; i < e; i++, first = 0)
				if (whole ? rn_str_putc(o, m->s[i]) < 0
				          : (!first && rn_str_putc(o, ' ') < 0) || spell(o, m->s[i]) < 0)
					return -1;
			continue;
		}
		long v = 0;
		while (i < m->end[0] && rn_py_decimal(m->s[i]) == 0) {
			if ((!first && rn_str_putc(o, ' ') < 0) || put(o, "ноль") < 0)
				return -1;
			first = 0;
			i++;
		}
		int digits = 0;
		for (; i < m->end[0] && rn_py_decimal(m->s[i]) >= 0; i++, digits++)
			v = v * 10 + rn_py_decimal(m->s[i]);
		if (digits && ((!first && rn_str_putc(o, ' ') < 0) || cardv(o, v, N2W_NOMN, N2W_MASC) < 0))
			return -1;
		first = 0;
	}
	return 0;
}

/* "SS-B-3A": 1: up to the number, 2: the letters after it */
static int fix_suffix_letters(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *l = rn_group(m, 2, &n);
	if (gput(o, m, 1) < 0)
		return -1;
	for (size_t i = 0; i < n; i++)
		if (rn_str_putc(o, ' ') < 0 || spell(o, l[i]) < 0)
			return -1;
	return 0;
}

/* "1 редакции", "44 номер": the ordinal. 1: the number, 2: the noun, 3: its ending */
static int fix_noun_ordinal(const rn_match *m, rn_str *o, void *ctx)
{
	int number_noun = ctx != NULL;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	size_t n;
	const uint32_t *e = rn_group(m, 3, &n);
	uint32_t last = n ? e[n - 1] : 0;
	int teen = v % 100 >= 11 && v % 100 <= 14;
	struct word w;
	int before = word_before(m, m->start[0], &w);
	const char *suffix;
	if (number_noun) {
		suffix = !n ? "-й" : last == U'у' ? "-му" : "-м";
		/* "в отеле 21 номер" counts rooms; "под 21 номером" does not */
		if (v % 10 == 1 && !teen && (!n || (last == U'м' && !(before && word_is(&w, " под ")))))
			return keep(o, m);
	} else {
		suffix = last == U'я' ? "-я" : last == U'ю' ? "-ю" : "-й";
		/* "2 редакции газеты" are two */
		if (last == U'и' && v >= 2 && v <= 4 &&
		    !(before && word_is(&w, " в во из по энциклопедия энциклопедии издания издание словарь словаря ")))
			return keep(o, m);
	}
	if (gput(o, m, 1) < 0 || put(o, suffix) < 0 || rn_str_putc(o, ' ') < 0 || gput(o, m, 2) < 0)
		return -1;
	return gput(o, m, 3);
}

/* every year of group 1 as an ordinal, the rest of the match as it is. Words and not "-й":
 * the reading of a suffix guesses the gender from the word after it */
static int put_years(const rn_match *m, rn_str *o, size_t from, size_t to)
{
	for (size_t i = from; i < to;) {
		size_t k = i;
		while (k < to && rn_py_decimal(m->s[k]) >= 0)
			k++;
		if (k == i) {
			if (rn_str_putc(o, m->s[i++]) < 0)
				return -1;
			continue;
		}
		if (k - i == 4 && i >= m->start[1] && k <= m->end[1]) {
			long v = 0;
			for (size_t d = i; d < k; d++)
				v = v * 10 + rn_py_decimal(m->s[d]);
			if (ordv(o, v, N2W_NOMN, N2W_MASC, 0) < 0)
				return -1;
		} else if (rn_str_put(o, m->s + i, k - i) < 0) {
			return -1;
		}
		i = k;
	}
	return 0;
}

static int fix_year_suffix(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return put_years(m, o, m->start[0], m->end[0]);
}

/* "(2003, 2004)", "Чемпион: 2014, 2015": a list of years, rising and close. A list with no
 * comma is a range, read by the older rules. 1: the list */
static int fix_year_run(const rn_match *m, rn_str *o, void *ctx)
{
	int comma = 0;
	long prev = 0, v = 0;
	for (size_t i = m->start[1]; i <= m->end[1]; i++) {
		int d = i < m->end[1] ? rn_py_decimal(m->s[i]) : -1;
		if (i < m->end[1] && m->s[i] == ',')
			comma = 1;
		if (d >= 0) {
			v = v * 10 + d;
			continue;
		}
		if (v) {
			if (prev && (v <= prev || v - prev > 40))
				return keep(o, m);
			prev = v;
			v = 0;
		}
	}
	struct word w;
	if (!comma || (ctx && word_before(m, m->start[0], &w) &&
	               word_is(&w, " тираж тиражи цена цены высота мощность количество объём номера ")))
		return keep(o, m);
	return put_years(m, o, m->start[0], m->end[0]);
}

/* the year at [i, i + 4) of the match as an ordinal, what is before it from "from" as it is */
static int put_year(const rn_match *m, rn_str *o, size_t from, size_t i, enum n2w_case c)
{
	long v = 0;
	for (size_t d = i; d < i + 4; d++)
		v = v * 10 + rn_py_decimal(m->s[d]);
	return rn_str_put(o, m->s + from, i - from) < 0 || ordv(o, v, c, N2W_MASC, 0) < 0 ? -1 : 0;
}

/* "на играх 1998", "Кубка ЕКВ 2002": the year of an event, in the genitive. 1: the year */
static int fix_event_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w;
	if (word_before(m, m->start[1], &w) &&
	    word_is(&w, " в во на с со по до к ко из за от у о об около более менее свыше почти всего "
	                "набрал набрала набрали получил получила получили собрал собрала собрали "
	                "заработал составил составила составили достиг превысил "))
		return keep(o, m);
	return put_year(m, o, m->start[0], m->start[1], N2W_GENT);
}

/* a year of a list: at least two of the same shape in the text.
 * "d": "2008 — Live", "c": ", 1911 Панамский канал" */
static int fix_year_listed(const rn_match *m, rn_str *o, void *ctx)
{
	int dash = *(const char *)ctx == 'd', count = 0;
	for (size_t i = 0; i + 7 <= m->n; i++) {
		if ((m->s[i] != '1' && m->s[i] != '2') || rn_py_decimal(m->s[i + 1]) < 0 ||
		    rn_py_decimal(m->s[i + 2]) < 0 || rn_py_decimal(m->s[i + 3]) < 0 || m->s[i + 4] != ' ')
			continue;
		uint32_t c = m->s[i + 5], d = m->s[i + 6];
		if (dash ? (c == U'—' || c == U'–') && d == ' ' && i + 7 < m->n && m->s[i + 7] >= 'A' &&
		           m->s[i + 7] <= 'Z'
		         : i >= 2 && m->s[i - 2] == ',' && c >= U'А' && c <= U'Я')
			count++;
	}
	if (count < 2)
		return keep(o, m);
	return put_year(m, o, m->start[0], m->start[0], N2W_NOMN);
}

/* "Городские имена, 1997." at the end of a text that does not speak of quantities */
static int fix_year_last(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w;
	/* "7 марта, 2014" is a date, read by the older rules */
	if (word_before(m, m->start[0] - 2, &w) &&
	    word_is(&w, " января февраля марта апреля мая июня июля августа сентября октября ноября декабря "
	                "january february march april may june july august september october november december "))
		return keep(o, m);
	for (size_t p = m->start[0]; p;) {
		if (!word_before(m, p, &w)) {
			p--;
			continue;
		}
		if (word_is(&w, " тираж тиражи тиражом население населения цена цены цене количество "
		                "количестве число числе всего около сумма суммы сумме стоимость стоимостью "
		                "площадь высота длина вес "))
			return keep(o, m);
		p = w.start;
	}
	return put_year(m, o, m->start[0], m->start[0], N2W_NOMN);
}

/* "1956 II выставка", "1975 V Всесоюзная выставка", "Москва 1960 Выставка": 1: the year,
 * 2: the Roman number, 3: the noun */
static int fix_exhibition(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *noun = rn_group(m, 3, &n);
	int fem = n && noun[n - 1] == U'а';
	if (has(m, 1) && m->start[1] != m->end[1]) {
		struct word w;
		/* "В 1960 ...", "Всего 2000 ...": a capital word that is not a place */
		if (word_before(m, m->start[1], &w) &&
		    (!rn_py_isupper(m->s[w.start]) || w.n < 3 ||
		     word_is(&w, " для после около всего начиная более менее свыше эти ещё еще ")))
			return keep(o, m);
		if (gput(o, m, 1) < 0 || put(o, has(m, 2) ? "-й, " : "-й ") < 0)
			return -1;
	}
	if (has(m, 2) && m->start[2] != m->end[2]) {
		long roman = 0, next = 0;
		for (size_t i = m->end[2]; i-- > m->start[2];) {
			long v = m->s[i] == U'I' ? 1 : m->s[i] == U'V' ? 5 : m->s[i] == U'X' ? 10 : 0;
			roman += v < next ? -v : v;
			if (v)
				next = v;
		}
		if (ordv(o, roman, N2W_NOMN, fem ? N2W_FEMN : N2W_MASC, 0) < 0 || put(o, " ") < 0)
			return -1;
	}
	return 0;
}

#define YEAR4 "(?:19|20)\\d\\d"
#define YEARS YEAR4 "(?:\\s*[,—–-]\\s*" YEAR4 ")+"
#define NOT_IN_NAME "(?<![\\p{L}\\p{N}./_-])"

/* before the older rules */
static const struct rule RULES74[] = {
	/* years without "год" */
	{"[;—–] ((?:1[5-9]|20)\\d\\d)(?=, \\p{Lu}[\\p{L}-]+(?:, \\p{Lu}[\\p{L} -]+?)?(?:\\)| [—–] \\d))",
	 fix_year_suffix, NULL},	/* #year */
	{"(?i:(?<![\\p{L}])(?:играх|игр|кубка|кубке|кубок|чемпионата|чемпионате|чемпионат|первенства|первенстве|"
	 "универсиады|универсиаде|олимпиады|олимпиаде|турнира|турнире))(?:\\s+\\(?[\\p{L}«»\"-]+\\)?){0,7}?"
	 "\\s+(" YEAR4 ")(?=\\s*$|\\s*[;)(]|\\s*\\.(?!\\d)|\\s+и(?![\\p{L}])(?!\\s?\\d)|\\s+[А-ЯЁ])",
	 fix_event_year, NULL},	/* #year #sport */
	{"(?<![\\p{L}-])(?:Москва|Санкт-Петербург|Петербург|Ленинград|Киев|Минск|Рига|Таллин|Тбилиси|Ереван|"
	 "Казань|Екатеринбург|Свердловск|Новосибирск|Нижний Новгород|Горький|Самара|Пермь|Омск|Красноярск|"
	 "Иркутск|Владивосток|Саратов|Воронеж|Ярославль|Одесса|Харьков|Львов|Париж|Лондон|Берлин|Мюнхен|"
	 "Гамбург|Дрезден|Лейпциг|Рим|Милан|Венеция|Флоренция|Вена|Прага|Варшава|Будапешт|София|Белград|"
	 "Амстердам|Брюссель|Мадрид|Барселона|Женева|Цюрих|Стокгольм|Хельсинки|Нью-Йорк|Чикаго|"
	 "Токио|Пекин) (" YEAR4 ")(?= [«\"„]?[А-ЯЁ])", fix_year_suffix, NULL},	/* #year #ref #geo */
	{"\\((" YEAR4 "(?:\\s?[—–-]\\s?" YEAR4 ")?)(?=, (?:посвящ|премьер|мировая премьер|заказ|новая ред|"
	 "первая ред|вторая ред|окончат|запис|переработ|не окончен|не заверш|поставлен))",
	 fix_year_suffix, NULL},	/* #year */
	{"\\((" YEAR4 "\\s?[—–-]\\s?" YEAR4 "(?:(?:,| и) " YEAR4 "\\s?[—–-]\\s?" YEAR4 ")+)(?=\\))",
	 fix_year_suffix, NULL},	/* #year */
	{"^\\s*(" YEAR4 ")(?=\\)\\.?\\s*$)", fix_year_suffix, NULL},	/* #year */
	{"\\((?:фильм|мультфильм|альбом|мини-альбом|сингл|песня|сериал|телесериал|роман|повесть|игра|саундтрек|"
	 "опера|балет|спектакль), (" YEAR4 ")(?=\\))", fix_year_suffix, NULL},	/* #year */
	{"[A-Za-z], (" YEAR4 ")(?=,? (?:концертн|макси|сингл|запись|альбом|мини-альбом|ремастер|переиздан|"
	 "саундтрек|демо|EP(?![\\p{L}])))", fix_year_suffix, NULL},	/* #year */
	{"(?:\\.\\s?[—–-]|,)\\s*((?:1[5-9]|20)\\d\\d)(?=\\.\\s?[—–-]\\s?(?:№|Vol|Bd|Band|"
	 "[СPS]\\.\\s?\\d|\\d+\\s?pp?(?![\\p{L}])))", fix_year_suffix, NULL},	/* #year */
	{"[A-Za-z\\]] (1\\d{3}\\s?[—–-]\\s?1\\d{3})(?=\\s*\\((?:англ|нем|фр|пол)\\.\\))", fix_year_suffix, NULL},	/* #year #ref */
	{"(?i:чемпион|победител|призёр|призер|обладател|финалист|лауреат)[^:.;\\d\\n]{0,60}:\\s*"
	 "(" YEAR4 "(?:\\s*,\\s*" YEAR4 ")*)(?=\\s*$|\\s*[.;)(]|\\s+[А-ЯЁ]|\\s+победител|\\s+с сайта)",
	 fix_year_suffix, NULL},	/* #year #sport */
	{"(?<![\\p{N}.,])(?<!\\p{N} [—–-] )(?:19|20)\\d\\d(?= [—–] [A-Z])", fix_year_listed, "d"},	/* #year */
	{"(?m:^)\\s*(" YEAR4 ")(?= [—–] [А-ЯЁA-Z«])", fix_year_suffix, NULL},	/* #year */
	{"(?<=, )(?:19|20)\\d\\d(?= [А-ЯЁ]\\p{Ll})", fix_year_listed, "c"},	/* #year */
	{"(?<=\\), )((?:19|20)\\d\\d)(?= [А-ЯЁ]\\p{Ll})", fix_year_suffix, NULL},	/* #year */
	{"(?<=\\p{L}, )(?:1[5-9]\\d\\d|20[0-2]\\d)(?=\\.?\\s*$)", fix_year_last, NULL},	/* #year */
	{"(№\\s?\\d{1,4}) г\\.(?=\\s+[А-ЯЁ]\\p{Ll})", NULL, "\\1 города"},	/* #abbr #geo */
	{"(№\\s?\\d{1,4}) г\\.(?=[А-ЯЁ]\\p{Ll})", NULL, "\\1 города "},	/* #abbr #geo */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})([А-ЯЁ]{1,3})(\\d{1,4})((?:[А-ЯЁ]{1,3}\\d{0,3})*)(?![\\p{L}\\p{N}])",
	 fix_designation, NULL},	/* #code #military */
	{"(?<![\\p{L}\\p{N}])([A-ZА-ЯЁ]{1,4}(?:-[A-ZА-ЯЁ]{1,3})*-\\d{1,4})([A-Z])(?![\\p{L}\\p{N}])",
	 fix_suffix_letters, NULL},	/* #code */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})(Х)(?![\\p{L}\\p{N}])(?!\\s?(?i:год))", fix_designation, NULL},	/* #code */
	{"(?<![\\p{L}\\p{N}.,])221[BbБб](?![\\p{L}\\p{N}])", fix_words, "221 бэ"},	/* #code #address */
	{"(?<![\\p{L}])([Нн]а )(\\d{1,3}) месте(?![\\p{L}])", NULL, "\\1\\2-м месте"},	/* #sport #ordinal */
	{"(?<![\\p{L}])((?:[Вв]ышел|[Вв]ышла|[Вв]ышли|[Пп]однял(?:ся|ась|ись)|[Оо]пустил(?:ся|ась|ись)) на )"
	 "(\\d{1,3}) место(?![\\p{L}])(?!\\s(?:больше|меньше|выше|ниже))", NULL,
	 "\\1\\2-е место"},	/* #sport #ordinal #case */
	{"(?<![\\p{L}\\p{N}.,—–/№-])(\\d{1,2}) (редакци)(я|и|ю|ей)(?![\\p{L}])",
	 fix_noun_ordinal, NULL},	/* #ordinal #ref */
	{"(?<![\\p{L}\\p{N}.,—–/№-])(\\d{1,3}) (номер)(ом|е|у|)(?![\\p{L}])(?!\\s?\\d)",
	 fix_noun_ordinal, "n"},	/* #ordinal */
	{NOT_IN_NAME "Jr(?![\\p{L}\\p{N}])\\.?", fix_words_end, "джуниор"},	/* #latin #name #abbr */
	{NOT_IN_NAME "(?<![%°] )[Vv]ol\\.", fix_words_end, "том"},	/* #latin #ref */
	{NOT_IN_NAME "[Oo]p\\.\\s?(?=\\d)", fix_words, "опус "},	/* #latin #abbr */
	{NOT_IN_NAME "(?:aka|a\\.k\\.a\\.)(?=\\s+[\\p{Lu}«\"“])", fix_words, "также известный как"},	/* #latin #abbr */
	{"(?<=[A-Za-z!?»)\\]]\\s|,\\s|\\()Pt\\.\\s?(?=\\d|[IVX]+(?![\\p{L}]))", fix_words, "парт "},	/* #latin #abbr */
	{NOT_IN_NAME "KISS(?![\\p{L}\\p{N}]|\\.\\p{L})", fix_words, "кис"},	/* #latin #acronym */
	{":\\s*(" YEARS ")(?=\\s*(?:[.;)]|$))", fix_year_run, "w"},	/* #year */
};

/* after them: what they have not read as a year */
static const struct rule YEARS74[] = {
	{"(?:(?<![\\p{N}.,])(" YEAR4 "),? )?(?<![\\p{L}])(?:([IVX]{1,6}) )?"
	 "(?=(?:\\p{Lu}[\\p{Ll}-]+(?:ая|ый|ий|ой) )?([Вв]ыставка|[Сс]ъезд|[Кк]онкурс|[Фф]естиваль)(?![\\p{L}]))"
	 "(?<=\\d |[IVX] )", fix_exhibition, NULL},	/* #year */
	{"\\((" YEARS ")(?=\\s*[);])", fix_year_run, NULL},	/* #year */
	{"(?m:^|; )\\s*(" YEAR4 "\\s*[—–-]\\s*" YEAR4 ")(?=:\\s+[\\p{Lu}«\"])", fix_year_suffix, NULL},	/* #year #ref */
	{"\\((" YEAR4 ")(?=, (?:в соавт|в содруж|совместно|реж\\.|режисс|переизд|впервые|посмертно|концертн|ремейк))",
	 fix_year_suffix, NULL},	/* #year #ref */
	{"(?<![\\p{L}])[Гг]од (?:выпуска|основания|рождения|смерти|создания|выхода|постройки|издания|открытия)"
	 "\\s?[—–:-]\\s?((?:1[5-9]|20)\\d\\d)(?![\\p{L}\\p{N}]|[.,]\\d| (?!год)\\p{Ll})", fix_year_suffix, NULL},	/* #year */
	{"/\\s[^/\\n]{0,60}?[A-Za-z] (" YEAR4 ")(?= [—–] [A-Z«])", fix_year_suffix, NULL},	/* #year #ref */
	{"\\[[^\\[\\]\\n]{0,80}?, (" YEAR4 ")(?=[,\\]])", fix_year_suffix, NULL},	/* #year #ref */
	{"\\([\\p{Lu}«][^()\\d\\n]{0,60}?, (" YEAR4 ")(?=\\))", fix_year_suffix, NULL},	/* #year #ref */
};

#define NRULES74 (sizeof RULES74 / sizeof *RULES74)
#define NYEARS74 (sizeof YEARS74 / sizeof *YEARS74)
#define NRULES (sizeof RULES / sizeof *RULES)
#define NHOUSE (sizeof HOUSE / sizeof *HOUSE)

static rn_re RE[NRULES], HRE[NHOUSE], CRE[NCASES], RE74[NRULES74], YRE74[NYEARS74];
static int failed;
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void compile(void)
{
	char err[320];
	for (size_t i = 0; i < NCASES; i++)
		if (rn_re_compile_ucp(&CRE[i], CASE_RULES[i].re, err, sizeof err) < 0) {
			fprintf(stderr, "rn-fixes: case rule %zu: %s\n", i, err);
			failed = 1;
		}
	for (size_t i = 0; i < NRULES; i++) {
		if (!RULES[i].fn && !RULES[i].ctx)
			continue;
		if (rn_re_compile_ucp(&RE[i], RULES[i].re, err, sizeof err) < 0) {
			fprintf(stderr, "rn-fixes: rule %zu: %s\n", i, err);
			failed = 1;
		}
	}
	for (size_t i = 0; i < NRULES74 + NYEARS74; i++)
		if (rn_re_compile_ucp(i < NRULES74 ? &RE74[i] : &YRE74[i - NRULES74],
		                      i < NRULES74 ? RULES74[i].re : YEARS74[i - NRULES74].re, err,
		                      sizeof err) < 0) {
			fprintf(stderr, "rn-fixes: R74 rule %zu: %s\n", i, err);
			failed = 1;
		}
	for (size_t i = 0; i < NHOUSE; i++)
		if (rn_re_compile_ucp(&HRE[i], HOUSE[i], err, sizeof err) < 0) {
			fprintf(stderr, "rn-fixes: house rule %zu: %s\n", i, err);
			failed = 1;
		}
}

static int apply(const struct rule *rule, const rn_re *re, rn_str *cur)
{
	if (rule->fn)
		return rn_resub(re, cur, rule->fn, (void *)rule->ctx) < 0;
	rn_str t = {0};
	int r = rn_str_utf8(&t, rule->ctx) < 0 || rn_str_putc(&t, 0) < 0;
	/* "\1" in the template is the code point 1 */
	size_t j = 0, k = 0;
	for (; !r && k + 1 < t.n; k++)
		t.s[j++] = t.s[k] == '\\' ? t.s[++k] - '0' : t.s[k];
	if (!r) {
		t.s[j] = 0;
		r = rn_resub_tmpl(re, cur, t.s) < 0;
	}
	rn_str_free(&t);
	return r;
}

int rn_fix_texts(const rn_str *in, rn_str *out)
{
	pthread_once(&once, compile);
	if (failed)
		return -1;
	rn_mx_trim();
	rn_str cur = {0};
	int r = rn_str_put(&cur, in->s, in->n);
	for (size_t i = 0; !r && i < NCASES; i++)
		r = rn_resub(&CRE[i], &cur, CASE_RULES[i].fn, (void *)CASE_RULES[i].ctx) < 0;
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_TEXTS74) && i < NRULES74; i++)
		r = apply(&RULES74[i], &RE74[i], &cur);
	for (size_t i = 0; !r && i < NRULES; i++) {
		if (!RULES[i].fn && !RULES[i].ctx) {
			for (size_t k = 0; !r && k < NHOUSE; k++)
				r = rn_resub(&HRE[k], &cur, fix_house, NULL) < 0;
		} else {
			r = apply(&RULES[i], &RE[i], &cur);
		}
	}
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_TEXTS74) && i < NYEARS74; i++)
		r = apply(&YEARS74[i], &YRE74[i], &cur);
	if (!r)
		r = rn_str_put(out, cur.s, cur.n);
	rn_str_free(&cur);
	return r ? -1 : 0;
}

#include "rn-fixes-wiki.h"
