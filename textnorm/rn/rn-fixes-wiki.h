/* R83 to R85: readings judged wrong on encyclopedia texts.  A pass of its own
 * before the other fixes, so it sees the text as written.  Included by rn-fixes.c. */

/* ---- R83: designations, abbreviations, single words ---- */

#define WIKI_MONTH "(?:января|февраля|марта|апреля|мая|июня|июля|августа|сентября|октября|" \
		   "ноября|декабря)(?![\\p{L}])"

/* the letters of s[a..b) by their names, sep between them */
static int put_spelled(const rn_match *m, rn_str *o, size_t a, size_t b, const char *sep)
{
	for (size_t i = a; i < b; i++)
		if ((i > a && put(o, sep) < 0) || spell(o, m->s[i]) < 0)
			return -1;
	return 0;
}

/* an abbreviation by its letters' names, stressed on the last one: "эрпэг+э" */
static int put_abbr(const rn_match *m, rn_str *o, size_t a, size_t b)
{
	size_t from = o->n;
	for (size_t i = a; i < b; i++)
		/* "эршэг+э": Ш is "шэ" inside an abbreviation, as elsewhere here */
		if ((m->s[i] == U'Ш' ? put(o, "шэ") : spell(o, m->s[i])) < 0)
			return -1;
	for (size_t i = o->n; b - a > 1 && i-- > from;)
		for (const uint32_t *v = U"аеёиоуыэюя"; *v; v++)
			if (o->s[i] == *v) {
				if (rn_str_putc(o, '+') < 0)
					return -1;
				memmove(o->s + i + 1, o->s + i, (o->n - 1 - i) * sizeof *o->s);
				o->s[i] = U'+';
				return 0;
			}
	return 0;
}

/* a digit string as it is named: every leading zero, then the number */
static int put_digits(const rn_match *m, rn_str *o, size_t a, size_t b, enum n2w_gender g)
{
	size_t i = a;
	long v = 0;
	for (; i < b && rn_py_decimal(m->s[i]) == 0; i++)
		if ((i > a && rn_str_putc(o, ' ') < 0) || put(o, "ноль") < 0)
			return -1;
	if (i == b)
		return 0;
	if (i > a && rn_str_putc(o, ' ') < 0)
		return -1;
	for (; i < b && v < 100000000; i++)
		if (rn_py_decimal(m->s[i]) >= 0)
			v = v * 10 + rn_py_decimal(m->s[i]);
	return cardv(o, v, N2W_NOMN, g);
}

static long value_of(const rn_match *m, int g)
{
	long v = 0;
	for (size_t i = m->start[g]; i < m->end[g] && v < 100000000; i++)
		if (rn_py_decimal(m->s[i]) >= 0)
			v = v * 10 + rn_py_decimal(m->s[i]);
	return v;
}

/* "файл c диска": a Latin "c" typed for the Russian preposition */
static int fix_latin_c(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w;
	if (word_before(m, m->start[0], &w) &&
	    word_is(&w, " сторона стороны стороной сторону угол точка точки точку вершина отрезок "
	                "прямая переменная константа света буква буквы буквой латинская латинскую "
	                "латинской символ класс типа вариант группа группы гепатит меньше больше "
	                "постоянного постоянной постоянную постоянный число числа константа "
	                "константы величина величины величину скорость скорости параметр параметра "
	                "коэффициент коэффициента равно равен равна функция функции множество "))
		return keep(o, m);
	if (nearby(m, 0, 8, " c равн") || nearby(m, 0, 3, " c и ") || nearby(m, 0, 5, " c или "))
		return keep(o, m);
	return put(o, " с");
}

/* "А-047": the zero of a designation is named */
static int fix_zero_hyphen(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put_digits(m, o, m->start[0], m->end[0], N2W_MASC) < 0)
		return -1;
	/* "ТМА-03М": the letters stay apart from the words */
	return m->end[0] < m->n && rn_py_isalpha(m->s[m->end[0]]) ? rn_str_putc(o, '-') : 0;
}

/* "Н001ВП", "SH09": 1: the letters, 2: the digits, 3: the letters after them */
static int fix_zero_glued(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (rn_is_ascii_alpha(m->s[m->start[1]])) {
		if (gput(o, m, 1) < 0)
			return -1;
	} else if (put_spelled(m, o, m->start[1], m->end[1], " ") < 0) {
		return -1;
	}
	if (rn_str_putc(o, ' ') < 0 || put_digits(m, o, m->start[2], m->end[2], N2W_MASC) < 0)
		return -1;
	if (m->end[3] > m->start[3])
		return rn_str_putc(o, ' ') < 0 ? -1
		       : put_spelled(m, o, m->start[3], m->end[3], "");
	return 0;
}

/* "МР-231", "СПС-2К": capitals before a designation's number, by their names when there
 * is no vowel to say them as a word */
static int fix_abbr_number(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int vowel = 0;
	for (size_t i = m->start[0]; i < m->end[0]; i++)
		for (const uint32_t *v = U"АЕЁИОУЫЭЮЯ"; *v; v++)
			vowel |= m->s[i] == *v;
	/* СКБ has its own rule, said letter by letter */
	if ((vowel && !is(m, 0, "СО") && !is(m, 0, "ОЦ")) || is(m, 0, "СКБ"))
		return keep(o, m);
	return put_abbr(m, o, m->start[0], m->end[0]);
}

/* "РКП(б)": 1: the party's letters */
static int fix_bolsheviks(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put_abbr(m, o, m->start[1], m->end[1]) < 0)
		return -1;
	/* "вэкапэб+э": the stress moves to the last letter */
	for (size_t i = o->n; i--;)
		if (o->s[i] == U'+') {
			memmove(o->s + i, o->s + i + 1, (o->n - i - 1) * sizeof *o->s);
			o->n--;
			break;
		}
	return put(o, "б+э");
}

/* "ЗУР", "КАБ": read as words. 1: the word, 2: a case ending */
static int fix_said_word(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	rn_str low = {0};
	int r = rn_py_lower(m->s + m->start[0], m->end[0] - m->start[0], &low);
	if (!r)
		r = rn_str_put(o, low.s, low.n);
	rn_str_free(&low);
	return r ? -1 : 0;
}

/* "группы Ira!": the Brazilian band, the Portuguese word. 1: what stands before */
static int fix_ira(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return gput(o, m, 1) < 0 ? -1 : put(o, "Ира!");
}

/* "St Columb's": a saint, unless it is the street after a Latin name */
static int fix_saint(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	/* 1: "англ. ", which would otherwise agree with the Russian word put here */
	if (has(m, 1) && m->end[1] > m->start[1])
		return put(o, "по-английски сент");
	size_t p = m->start[0];
	while (p && rn_py_isspace(m->s[p - 1]))
		p--;
	if (p && (rn_is_ascii_alpha(m->s[p - 1]) || rn_py_decimal(m->s[p - 1]) >= 0))
		return keep(o, m);
	return put(o, "сент");
}

/* "кит. упр.": 1: which writing */
static int fix_chinese(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put(o, is(m, 1, "упр") ? "упрощённый китайский" : "традиционный китайский") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? put(o, ".") : 0;
}

/* "Родничный Дол.": with a capital it is a place, dollars are "долл." */
static int fix_dol(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	/* the stress mark keeps the abbreviation stage away */
	return put(o, ends_sentence(m, m->end[0]) ? "Д+ол." : "Д+ол");
}

/* "1806/1832/1906": several projects. 1: the list */
static int fix_number_list(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0]; i += 5) {
		if ((i > m->start[0] && put(o, ", ") < 0) || put_digits(m, o, i, i + 4, N2W_MASC) < 0)
			return -1;
	}
	return 0;
}

/* "030/264", "730/1/0530": a slash between numbers one of which starts with a zero */
static int fix_zero_slash(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t a = m->start[0], b = m->end[0], part[5][2];
	int n = 0, zero = 0;
	for (size_t i = a; i <= b && n < 5; i++) {
		size_t k = i;
		while (k < b && m->s[k] != '/')
			k++;
		part[n][0] = i;
		part[n][1] = k;
		zero |= k - i > 1 && rn_py_decimal(m->s[i]) == 0;
		n++;
		i = k;
	}
	size_t last = part[n - 1][0];
	int year3 = n == 3 && part[2][1] - last == 4 && rn_py_decimal(m->s[last]) >= 1 &&
	            rn_py_decimal(m->s[last]) <= 2;
	int year1 = n == 3 && part[0][1] - part[0][0] == 4 && rn_py_decimal(m->s[a]) >= 1 &&
	            rn_py_decimal(m->s[a]) <= 2;
	int season = n == 2 && part[0][1] - part[0][0] == 4 && part[1][1] - part[1][0] == 2;
	/* "05/01/13" is a date, "05/06" may be one; "09/1" is not */
	int brief = 1;
	for (int i = 0; i < n; i++)
		brief &= part[i][1] - part[i][0] == 2 || (n == 3 && part[i][1] - part[i][0] == 1);
	if (!zero || brief || year3 || year1 || season)
		return keep(o, m);
	for (int i = 0; i < n; i++)
		if ((i && put(o, " дробь ") < 0) ||
		    put_digits(m, o, part[i][0], part[i][1], N2W_MASC) < 0)
			return -1;
	return 0;
}

/* "K2/3III", a spectral class: 1: the letter, 2, 3: subclasses, 4: luminosity */
static int fix_spectral(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *r = rn_group(m, 4, &n);
	if (spell(o, m->s[m->start[1]]) < 0 || rn_str_putc(o, ' ') < 0 ||
	    cardv(o, value_of(m, 2), N2W_NOMN, N2W_MASC) < 0 || put(o, " дробь ") < 0 ||
	    cardv(o, value_of(m, 3), N2W_NOMN, N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return cardv(o, rn_roman_value(r, n), N2W_NOMN, N2W_MASC);
}

/* "в/ч 49202": the number of a unit is a cardinal. 1: before it, 2: the number */
static int fix_unit_no(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	return cardv(o, value_of(m, 2), N2W_NOMN, N2W_MASC);
}

/* the channel "2х2" */
static int fix_twice_two(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!nearby(m, 40, 0, "канал"))
		return keep(o, m);
	return put(o, "дважды два");
}

/* "1:3000", a scale or a gradient. 1: the second number */
static int fix_scale(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = value_of(m, 1);
	if (v < 200)
		return keep(o, m);
	if (put(o, "один к ") < 0)
		return -1;
	return cardv(o, v, N2W_DATV, N2W_MASC);
}

/* "В-600-01М": 1: the letter, 2: the number, 3: the number with a zero, 4: a letter */
static int fix_double_index(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (spell(o, m->s[m->start[1]]) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put_digits(m, o, m->start[2], m->end[2], N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put_digits(m, o, m->start[3], m->end[3], N2W_MASC) < 0)
		return -1;
	if (m->end[4] > m->start[4])
		return rn_str_putc(o, ' ') < 0 ? -1 : spell(o, m->s[m->start[4]]);
	return 0;
}

/* "Д4М1": letters, number, letters, number.  1–4 */
static int fix_letter_number(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	/* "ТЭМ7А" is said "тэм семь а" */
	for (size_t i = m->start[1]; m->end[1] - m->start[1] > 1 && i < m->end[1]; i++)
		for (const uint32_t *v = U"АЕЁИОУЫЭЮЯ"; *v; v++)
			if (m->s[i] == *v)
				return keep(o, m);
	if (put_spelled(m, o, m->start[1], m->end[1], "") < 0 || rn_str_putc(o, ' ') < 0 ||
	    put_digits(m, o, m->start[2], m->end[2], N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put_spelled(m, o, m->start[3], m->end[3], "") < 0)
		return -1;
	if (m->end[4] > m->start[4])
		return rn_str_putc(o, ' ') < 0 ? -1
		       : put_digits(m, o, m->start[4], m->end[4], N2W_MASC);
	return 0;
}

/* "мл. л-т": 1: the rank's degree, 2: the ending of "лейтенант" */
static int fix_lieutenant(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const struct {
		const char *end, *junior, *senior;
	} F[] = {
		{"", "младший ", "старший "},       {"а", "младшего ", "старшего "},
		{"у", "младшему ", "старшему "},    {"ом", "младшим ", "старшим "},
		{"ы", "младшие ", "старшие "},      {"ов", "младших ", "старших "},
	};
	size_t i = 0;
	while (i + 1 < sizeof F / sizeof *F && !(F[i].end[0] ? is(m, 2, F[i].end) : m->end[2] <= m->start[2]))
		i++;
	if (has(m, 1) && m->end[1] > m->start[1] &&
	    put(o, is(m, 1, "мл") ? F[i].junior : F[i].senior) < 0)
		return -1;
	return put(o, "лейтенант") < 0 ? -1 : put(o, F[i].end);
}

/* "пом. командира": the case follows what is said before */
static int fix_assistant(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w;
	const char *f = "помощник";
	if (word_before(m, m->start[0], &w)) {
		if (word_is(&w, " сброшенный сброшенная сброшенного назначенный назначенная избранный "
		                "избранная переведённый переведенный поставленный назначен назначена "
		                "избран избрана стал стала был была служил служила "))
			f = "помощником";
		else if (word_is(&w, " у от для без "))
			f = "помощника";
		else if (word_is(&w, " к ко "))
			f = "помощнику";
	}
	return put(o, f);
}

/* "(бывш. 49-й МРАП)": the ending of the numeral that follows. 1: that ending */
static int fix_former(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const F[][2] = {
		{"й", "бывший"}, {"я", "бывшая"}, {"е", "бывшее"},
		{"го", "бывшего"}, {"му", "бывшему"}, {"м", "бывшем"},
	};
	for (size_t i = 0; i < sizeof F / sizeof *F; i++)
		if (is(m, 1, F[i][0]))
			return put(o, F[i][1]);
	return keep(o, m);
}

/* "ЦНИИСК им. В. А.": after an abbreviation "им." is "имени" */
static int fix_named_after(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t p = m->start[0];
	while (p && rn_py_isspace(m->s[p - 1]))
		p--;
	int caps = 0;
	while (p && rn_py_isalpha(m->s[p - 1])) {
		p--;
		caps += rn_py_isupper(m->s[p]) != 0;
	}
	return caps >= 2 ? put(o, "имени") : keep(o, m);
}

/* "5 мин ПОМ-2": mines, not minutes. 1: the number */
static int fix_mines(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return cardv(o, value_of(m, 1), N2W_NOMN, N2W_FEMN) < 0 ? -1 : put(o, " мин");
}

static const struct rule RULES83[] = {
	/* "Люнд[дат.]": the mark of a link to another Wikipedia, not to be read */
	{"(?<=\\p{L})\\[(?:англ|белор|венг|дат|исп|ит|кит|латыш|лит|нем|нидерл|норв|польск|порт|укр|фин|фр|"
	 "чеш|швед|эст|яп)\\.\\]", fix_words, ""},	/* #ref #symbol */
	{"(?<![\\p{L}\\p{N}])([А-ЯЁ])-(\\d{3})-(0\\d)([А-ЯЁ]?)(?![\\p{L}\\p{N}])",
	 fix_double_index, NULL},	/* #code */
	{"(?<![\\p{L}])Бр-(?=\\d)", fix_words, "бэ-эр-"},	/* #code */
	{"(?<=[а-яёА-ЯЁ»”\")]) c(?= [«\"(]?[А-Яа-яЁё])", fix_latin_c, NULL},	/* #symbol */
	{"(?<![\\p{L}\\p{N}])[cC](?= \\d{1,2}(?:-го)?(?:(?: по | ?[—–-] ?)\\d{1,2}(?:-го)?)? "
	 WIKI_MONTH ")", fix_words, "с"},	/* #symbol #date */
	/* zeros that are part of a name */
	{"(?<![\\p{L}\\p{N}])([А-ЯЁ]{1,3}|[A-Z]{1,6})(0\\d{1,5})([А-ЯЁ]{0,3})(?![\\p{L}\\p{N}])",
	 fix_zero_glued, NULL},	/* #code #number */
	/* "22Р-0152", a road, is left as the other rules read it */
	{"(?<=[А-ЯЁ]-)(?<!\\d[А-ЯЁ]-)0\\d{1,5}(?![\\p{N}]|[.,:]\\d)", fix_zero_hyphen, NULL},	/* #code #number */
	/* longer strings are catalogue numbers, left in their groups */
	{"(?<![\\p{L}\\p{N}.,:+—–№/_-])(?<![Nn]o\\. )(?<!млн )(?<!млрд )(?<!тыс )(?<!тыс\\. )(?<!\\+\\d )(?<!\\+\\d\\d )(?<!\\+\\d\\d\\d )(?:(?<!\\d[ \\x{a0}])0\\d{2}|0\\d{3,4})"
	 "(?![\\p{L}\\p{N}/_-]|[.,:]\\d)", fix_zero_hyphen, NULL},	/* #code #number */
	{"(?<=\\d )0\\d(?![\\p{L}\\p{N}/-]|[.,:]\\d)(?! ?(?:" WIKI_MONTH "|час|мин|сек|год|г\\.))",
	 fix_zero_hyphen, NULL},	/* #number */
	/* abbreviations */
	{"(?<![\\p{L}\\p{N}])(РКП|ВКП|РСДРП)\\s?\\(б\\)", fix_bolsheviks, NULL},	/* #acronym */
	{"(?<![\\p{L}\\p{N}-])[А-ЯЁ]{2,4}(?=-\\d)(?!-\\d+ ?[АВ](?![\\p{L}]))", fix_abbr_number, NULL},	/* #acronym #code */
	{"(?<=[а-яё]-\\d)с(?![\\p{L}\\p{N}])", fix_words, " эс"},	/* #code */
	{"(?<=РУС-\\d)с(?![\\p{L}\\p{N}])", fix_words, " эс"},	/* #code */
	{"(?<![\\p{L}])ЗУР(?:а|ы|у|ом|ов|ам|ами|ах|е)?(?![\\p{L}])", fix_said_word, NULL},	/* #acronym #military */
	{"(?<![\\p{L}])(?:КАБ|ДИСС|СНАР|РАХ)(?![\\p{L}])", fix_said_word, NULL},	/* #acronym #military */
	{"(?<![\\p{L}])IRCAM(?![\\p{L}])", fix_words, "иркам"},	/* #latin #acronym */
	{"((?i:групп)\\p{Ll}* [«\"]?)Ira!", fix_ira, NULL},	/* #latin #name */
	/* signs */
	{"(?<=[A-Za-z0-9])\\+(?=[\\s),;:!?»]|\\.(?!\\d)|$)", fix_words, " плюс"},	/* #symbol */
	{"(?<![\\p{L}])X-[Rr]ay(?![\\p{L}])", fix_words, "икс-рэй"},	/* #latin */
	{"(?<![\\p{L}])Z-[Rr]ay(?![\\p{L}])", fix_words, "зэт-рэй"},	/* #latin */
	{"(?<![<\\p{L}/|-])([A-Za-z]{2,})>(?=[»\",.;:)]|\\s*$| [А-Яа-яЁё—–(])", NULL, "\\1"},	/* #symbol #tech */
	{"(?<=[«\"])>>>(?=[»\"])", fix_words, "три знака больше"},	/* #symbol */
	{"(?<=[«\"])>>(?=[»\"])", fix_words, "два знака больше"},	/* #symbol */
	/* short words */
	{"(?<![\\p{L}\\p{N}])((?<=\\()англ\\. )?St\\.?(?= [A-Z][a-z])", fix_saint, NULL},	/* #latin #name #abbr */
	{"(?<![\\p{L}])кит\\.\\s?(упр|трад)\\.", fix_chinese, NULL},	/* #abbr */
	{"(?<![\\p{L}])Дол\\.", fix_dol, NULL},	/* #geo #name */
	{"(?<![\\p{L}])(?:(мл|ст)\\.\\s?)?л-т(а|у|ом|ы|ов)?(?![\\p{L}])", fix_lieutenant, NULL},	/* #military #abbr */
	{"(?<![\\p{L}])пом\\.(?=\\s(?:командира|начальника|машиниста|капитана|директора|прокурора|"
	 "режисс[её]ра|военного|главного|старшего))", fix_assistant, NULL},	/* #abbr */
	{"(?<![\\p{L}])бывш\\.(?= \\d{1,4}-(й|я|е|го|му|м)(?![\\p{L}]))", fix_former, NULL},	/* #abbr */
	{"(?<![\\p{L}])им\\.(?=\\s?[А-ЯЁ](?:\\.|[а-яё]{2}))", fix_named_after, NULL},	/* #abbr #name */
	{"(?<![\\p{L}])и пр\\.(?=[)\\]»])", fix_words, "и прочее"},	/* #abbr */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3}) мин(?= [А-ЯЁ]{2,}-?\\d)", fix_mines, NULL},	/* #military #abbr */
	/* numbers */
	{"(?<![\\p{L}\\p{N}/.,])\\d{4}(?:/\\d{4}){2,}(?![\\p{N}/])", fix_number_list, NULL},	/* #number #ref */
	{"(?<![\\p{L}\\p{N}])([OBAFGKM])(\\d)/(\\d)(IV|V|I{1,3})(?![\\p{L}\\p{N}])", fix_spectral,
	 NULL},	/* #science */
	{"(?<![\\p{L}\\p{N}/.,])\\d{1,4}(?:/\\d{1,4}){1,3}(?![\\p{N}/]|[.,]\\d)", fix_zero_slash,
	 NULL},	/* #number #code */
	{"((?<![\\p{L}])(?:в/ч|[Вв]ойсков\\p{Ll}+ част\\p{Ll}+)\\s?(?:№\\s?)?)(\\d{4,6})"
	 "(?![\\p{L}\\p{N}])", fix_unit_no, NULL},	/* #military #code */
	{"(?<![\\p{L}\\p{N}.,])2[хx]2(?![\\p{L}\\p{N}]|[.,]\\d)", fix_twice_two, NULL},	/* #number */
	{"(?<![\\p{N}:.,])1\\s?:\\s?(\\d{1,3}(?: \\d{3})+|\\d{3,7})(?![\\p{N}:]|[.,]\\d)", fix_scale,
	 NULL},	/* #fraction #number */
	/* "Д4М1": after everything that reads a particular shape */
	{"(?<![\\p{L}\\p{N}])([А-ЯЁ]{1,3})(\\d{1,3})([А-ЯЁ]{1,3})(\\d{0,3})(?![\\p{L}\\p{N}])",
	 fix_letter_number, NULL},	/* #code */
};

/* ---- R84: the case, gender and number of numerals ---- */

static int put_ord(rn_str *o, long v, enum n2w_case c, int gender)
{
	return ordv(o, v, c, gender, 0);
}

/* "IV серии": 1: the numeral, 2: the ending of "серия" */
static int fix_series(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 1);
	if (v < 0)
		return keep(o, m);
	enum n2w_case c = is(m, 2, "я") ? N2W_NOMN : is(m, 2, "ю") ? N2W_ACCS
	                  : is(m, 2, "ей") ? N2W_ABLT : N2W_GENT;
	return put_ord(o, v, c, N2W_FEMN);
}

/* «Бобр II», a name that is all there is: 1: the name, 2: the numeral */
static int fix_name_number(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = roman_of(m, 2);
	uint32_t last = m->s[m->end[1] - 1];
	if (v < 0 || gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return put_ord(o, v, N2W_NOMN, last == U'а' || last == U'я' ? N2W_FEMN : N2W_MASC);
}

/* a ruler in the case the words before ask for. 1: what stands before, 2: the numeral;
 * ctx: "a" instrumental, "g" genitive */
static int fix_ruler_case(const rn_match *m, rn_str *o, void *ctx)
{
	long v = roman_of(m, 2);
	if (v < 0 || gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
		return keep(o, m);
	return put_ord(o, v, *(const char *)ctx == 'a' ? N2W_ABLT : N2W_GENT, N2W_MASC);
}

/* "Историки XIX—XXI": 1: the word, 2, 3: the centuries */
static int fix_century_people(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = roman_of(m, 2), b = roman_of(m, 3);
	if (a < 0 || b < 0)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || put_ord(o, a, N2W_GENT, N2W_MASC) < 0 || put(o, " — ") < 0)
		return -1;
	return put_ord(o, b, N2W_GENT, N2W_MASC);
}

/* "XXII—XXVIII съезды": 1, 2: the numerals */
static int fix_congresses(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = roman_of(m, 1), b = roman_of(m, 2);
	if (a < 0 || b < 0)
		return keep(o, m);
	if (put(o, "с ") < 0 || put_ord(o, a, N2W_GENT, N2W_MASC) < 0 || put(o, " по ") < 0)
		return -1;
	return put_ord(o, b, N2W_NOMN, N2W_MASC);
}

/* "В 6549 (1041)": 1: the preposition, 2, 3: the years */
static int fix_two_calendars(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put_ord(o, value_of(m, 2), N2W_LOCT, N2W_MASC) < 0 ||
	    put(o, " (") < 0 || put_ord(o, value_of(m, 3), N2W_LOCT, N2W_MASC) < 0)
		return -1;
	return put(o, ")");
}

/* 1: what stands before, 2: the year; ctx: the case, "n", "g" */
static int fix_year_as(const rn_match *m, rn_str *o, void *ctx)
{
	if (gput(o, m, 1) < 0)
		return -1;
	return put_ord(o, value_of(m, 2), *(const char *)ctx == 'g' ? N2W_GENT : N2W_NOMN, N2W_MASC);
}

/* "от 1306 (или 1309) года": 1, 3: words, 2, 4: years */
static int fix_year_or(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put_ord(o, value_of(m, 2), N2W_GENT, N2W_MASC) < 0 ||
	    gput(o, m, 3) < 0 || put_ord(o, value_of(m, 4), N2W_GENT, N2W_MASC) < 0)
		return -1;
	return put(o, ")");
}

/* "1038/1039 год": two years in a row. 1, 2: the years, 3: "год" or "года" */
static int fix_double_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = value_of(m, 1), b = value_of(m, 2);
	if (b != a + 1)
		return keep(o, m);
	enum n2w_case c = is(m, 3, "года") ? N2W_GENT : N2W_NOMN;
	if (put_ord(o, a, c, N2W_MASC) < 0 || put(o, " — ") < 0)
		return -1;
	return put_ord(o, b, c, N2W_MASC);
}

/* "в 1926 – 40 хозяйств": a year and a count. 1: "в ", 2: the year, 3: the count */
static int fix_year_count(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put_ord(o, value_of(m, 2), N2W_LOCT, N2W_MASC) < 0 ||
	    put(o, " — ") < 0)
		return -1;
	return cardv(o, value_of(m, 3), N2W_NOMN, N2W_MASC);
}

/* "сезона 2008/09": 1: the first year, 2: the end of the second */
static int fix_season_pair(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = value_of(m, 1), b = value_of(m, 2);
	if (b != (a + 1) % 100)
		return keep(o, m);
	static const char *const GEN[] = {"сезона ", "сезоне ", "сезону ", "сезоном ", "сезонов ",
	                                  "чемпионата ", "кубка ", "кубке ", "первенства ", "зимой "};
	enum n2w_case c = N2W_NOMN;
	size_t back = 0;
	for (; back < 40 && back < m->start[0]; back++) {
		uint32_t x = m->s[m->start[0] - 1 - back];
		if (x == ':' || x == '(' || x == ';' || x == '\n')
			break;
	}
	for (size_t i = 0; i < sizeof GEN / sizeof *GEN; i++)
		if (nearby(m, back, 0, GEN[i]))
			c = N2W_GENT;
	if (put_ord(o, a, c, N2W_MASC) < 0 || put(o, b < 10 && c == N2W_NOMN ? " — ноль " : " — ") < 0)
		return -1;
	return put_ord(o, b, c, N2W_MASC);
}

/* "по ч. 2 ст. 96": 1: the preposition, 2: the part, 3: the article */
static int fix_part_article(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int bare = m->end[1] <= m->start[1];
	if (!bare && gput(o, m, 1) < 0)
		return -1;
	if (put(o, bare ? "часть " : "части ") < 0 ||
	    put_ord(o, value_of(m, 2), bare ? N2W_NOMN : N2W_GENT, N2W_FEMN) < 0 ||
	    put(o, " статьи ") < 0)
		return -1;
	return put_ord(o, value_of(m, 3), N2W_GENT, N2W_FEMN);
}

/* a unit's number: 1: the number; ctx: "m" a regiment, "f" a division or an army */
static int fix_unit_gender(const rn_match *m, rn_str *o, void *ctx)
{
	int fem = *(const char *)ctx == 'f';
	return put_ord(o, value_of(m, 1), fem ? N2W_GENT : N2W_NOMN, fem ? N2W_FEMN : N2W_MASC);
}

/* "32-й ИАД 54 ВА": an air army, elsewhere "ВА" are volt-amperes. 1: before, 2: number */
static int fix_air_army(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	return put_ord(o, value_of(m, 2), N2W_GENT, N2W_FEMN);
}

/* "с 8 готовыми": 1: "с ", 2: the number, 3: the end of a range */
static int fix_with_count(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = value_of(m, 2);
	/* "с 1-5 … щетинками": "одной" when such a noun follows */
	enum n2w_gender g = v == 1 && nearby(m, 0, 80, "ками") ? N2W_FEMN : N2W_MASC;
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_ABLT, g) < 0)
		return -1;
	if (!has(m, 3) || m->end[3] <= m->start[3])
		return 0;
	return put(o, " — ") < 0 ? -1 : cardv(o, value_of(m, 3), N2W_ABLT, N2W_MASC);
}

/* "запуск 4 ЗУР" — of what: the genitive. 1: the noun, 2: the number */
static int fix_launch_count(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = value_of(m, 2);
	/* "одного" or "одной": the abbreviation does not say */
	if (v % 10 == 1 && v % 100 != 11)
		return keep(o, m);
	return gput(o, m, 1) < 0 ? -1 : cardv(o, v, N2W_GENT, N2W_MASC);
}

/* "в списке 10 лучших", "в объёме 1000 экземпляров": 1: before, 2: the number */
static int fix_of_count(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	return cardv(o, value_of(m, 2), N2W_GENT, N2W_MASC);
}

/* "3-4 вида": 1, 2: the numbers */
static int fix_few_range(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = value_of(m, 1), b = value_of(m, 2);
	if (a >= b)
		return keep(o, m);
	if (cardv(o, a, N2W_NOMN, N2W_MASC) < 0 || put(o, " — ") < 0)
		return -1;
	return cardv(o, b, N2W_NOMN, N2W_MASC);
}

/* "проплыв 1500 м": 1: before, 2: the number */
static int fix_swum(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = value_of(m, 2);
	if (gput(o, m, 1) < 0 || cardv(o, v, N2W_ACCS, N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return put(o, counted(v, "метр", "метра", "метров"));
}

/* "на 2-м Украинском": 1: the number */
static int fix_on_front(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return put_ord(o, value_of(m, 1), N2W_LOCT, N2W_MASC);
}

/* "позднее 28 (1908)": 1: before, 2: the number */
static int fix_later_count(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	return cardv(o, value_of(m, 2), N2W_NOMN, N2W_MASC);
}

/* "40-мм ручной противопехотный": the gun's size before a masculine adjective; "203-мм
 * САУ". The number is left for the other rules. ctx: "m", "f" */
static int fix_mm(const rn_match *m, rn_str *o, void *ctx)
{
	int fem = *(const char *)ctx == 'f';
	if (put(o, "-миллиметров") < 0)
		return -1;
	return put(o, adj_end(0, N2W_NOMN, fem ? N2W_FEMN : N2W_MASC, 0));
}

/* "7,62-мм единый": 1: the whole millimetres, 2: the fraction */
static int fix_mm_decimal(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = value_of(m, 1), t = value_of(m, 2);
	size_t places = m->end[2] - m->start[2];
	int one = t % 10 == 1 && t % 100 != 11;
	if (cardv(o, v, N2W_GENT, N2W_FEMN) < 0 ||
	    put(o, v % 10 == 1 && v % 100 != 11 ? " целой " : " целых ") < 0 ||
	    cardv(o, t, N2W_GENT, N2W_FEMN) < 0 ||
	    put(o, places == 1 ? (one ? " десятой" : " десятых") : (one ? " сотой" : " сотых")) < 0)
		return -1;
	return put(o, " миллиметров") < 0 ? -1 : put(o, adj_end(0, N2W_NOMN, N2W_MASC, 0));
}

/* "(англ. …; род. 3 …) — американский …": the reading of the other rules stays when the
 * definition after the bracket shows the gender, else "дата рождения".  1: before */
static int fix_born_neutral(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t i = m->end[0], lim = m->end[0] + 120 < m->n ? m->end[0] + 120 : m->n;
	while (i < lim && m->s[i] != ')')
		i++;
	for (i++; i < lim && rn_py_isspace(m->s[i]); i++)
		;
	if (i < lim && (m->s[i] == U'—' || m->s[i] == U'–' || m->s[i] == '-')) {
		/* a masculine or feminine adjective among the first six words */
		for (int words = 0; words < 6 && i < m->n && m->s[i] != '.'; words++) {
			while (i < m->n && !rn_py_isalpha(m->s[i]) && m->s[i] != '.')
				i++;
			size_t w = i;
			while (i < m->n && rn_py_isalpha(m->s[i]))
				i++;
			if (i - w < 5)
				continue;
			uint32_t x = m->s[i - 2], y = m->s[i - 1];
			if ((y == U'й' && (x == U'ы' || x == U'и' || x == U'о')) ||
			    (y == U'я' && (x == U'а' || x == U'я')))
				return keep(o, m);
		}
	}
	return gput(o, m, 1) < 0 ? -1 : put(o, "дата рождения");
}

/* a word said otherwise after what stands before (group 1): ctx */
static int wiki_replace(const rn_match *m, rn_str *o, void *ctx)
{
	return gput(o, m, 1) < 0 ? -1 : put(o, ctx);
}

/* "на расстоянии 36 км", "в 34 км по берегу": 1: before, 2: the number, 3: its tenths,
 * 4: the unit; ctx: "g" genitive, "p" prepositional */
static int wiki_distance(const rn_match *m, rn_str *o, void *ctx)
{
	int gent = *(const char *)ctx == 'g';
	enum n2w_case c = gent ? N2W_GENT : N2W_LOCT;
	long v = value_of(m, 2);
	int km = is(m, 4, "км");
	if (gput(o, m, 1) < 0)
		return -1;
	if (has(m, 3) && m->end[3] > m->start[3]) {
		long t = value_of(m, 3);
		if (cardv(o, v, c, N2W_FEMN) < 0 ||
		    put(o, v % 10 == 1 && v % 100 != 11 ? " целой " : " целых ") < 0 ||
		    cardv(o, t, c, N2W_FEMN) < 0 ||
		    put(o, t == 1 ? " десятой " : " десятых ") < 0)
			return -1;
		return put(o, km ? "километра" : "метра");
	}
	int one = v % 10 == 1 && v % 100 != 11;
	const char *noun = gent ? (one ? (km ? " километра" : " метра")
	                               : (km ? " километров" : " метров"))
	                        : (one ? (km ? " километре" : " метре")
	                               : (km ? " километрах" : " метрах"));
	return cardv(o, v, c, N2W_MASC) < 0 ? -1 : put(o, noun);
}

/* "войне 1941-1945 гг.": 1: before, 2, 3: the years */
static int fix_war_years(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put_ord(o, value_of(m, 2), N2W_GENT, N2W_MASC) < 0 ||
	    put(o, " — ") < 0 || put_ord(o, value_of(m, 3), N2W_GENT, N2W_MASC) < 0)
		return -1;
	return put(o, ends_sentence(m, m->end[0]) ? " годов." : " годов");
}

#define WIKI_YEAR "1\\d{3}|20\\d\\d"
#define RULERS_ABLT "Николаем|Александром|Петром|Павлом|Иваном|Фридрихом|Карлом|Людовиком|" \
	"Генрихом|Георгием|Василием|Ф[её]дором|Дмитрием|Вильгельмом|Францем|Эдуардом|Георгом|" \
	"Филиппом|Ричардом|Яковом|Казимиром|Сигизмундом|Болеславом|Владиславом|Стефаном|" \
	"Константином|Михаилом|Юрием|Андреем"
#define DIST "(\\d{1,4})(?:,(\\d))? (км|м)(?![\\p{L}\\p{N}²³/])"

#define SAID_KM "\\p{Ll}+(?: \\p{Ll}+){0,3} километр\\p{Ll}*"

static const struct rule RULES84[] = {
	/* Roman numerals */
	{"(?<![\\p{L}\\p{N}])([IVXL]+)(?= сери(я|и|ю|ей)(?![\\p{L}]))", fix_series, NULL},	/* #roman #ordinal #case */
	{"(?<=«)([А-ЯЁ][а-яё]+) (II|III|IV|VI|VII|VIII)(?=»)", fix_name_number, NULL},	/* #roman #name */
	{"(?m:^)([А-ЯЁ][а-яё]+) (II|III|IV|VI|VII|VIII)(?=[ \\t]*$)", fix_name_number, NULL},	/* #roman #name */
	{"(?<![\\p{L}])(" RULERS_ABLT ") ([IVX]+)(?![\\p{L}\\p{N}])", fix_ruler_case, "a"},	/* #name #roman #case */
	{"((?:смерти(?: в \\d{4} году)?|приближ[её]нного|сына|брата|отца|правления|княжения) Мешко)"
	 " ([IVX]+)(?![\\p{L}\\p{N}])", fix_ruler_case, "g"},	/* #name #roman #case */
	{"((?<![\\p{L}])(?:[Ии]сторики|авторы|исследователи|уч[её]ные|писатели|мыслители) )"
	 "([IVX]+)\\s?[—–-]\\s?([IVX]+)(?![\\p{L}\\p{N}])", fix_century_people, NULL},	/* #century #roman */
	{"(?<![\\p{L}\\p{N}])([IVXL]+)\\s?[—–]\\s?([IVXL]+)(?= (?:съезды|конгрессы|пленумы)"
	 "(?![\\p{L}]))", fix_congresses, NULL},	/* #roman #ordinal #range */
	/* years */
	{"((?<![\\p{L}])[Вв] )(\\d{4}) \\((1\\d{3})\\)", fix_two_calendars, NULL},	/* #year #date */
	{"((?<![\\p{L}])[Пп]осле )(" WIKI_YEAR ")(?=[ \\t]*(?:[.;)\\n]|$))", fix_year_as, "g"},	/* #year #case */
	{"((?<![\\p{L}])(?:[Оо]т|[Сс]) )(" WIKI_YEAR ")( \\(или )(" WIKI_YEAR ")\\)(?= год)", fix_year_or,
	 NULL},	/* #year #case */
	{"(?<![\\p{N}/.,])(" WIKI_YEAR ")/(" WIKI_YEAR ")(?= (года|год)(?![\\p{L}]))", fix_double_year, NULL},	/* #year #case */
	{"((?<![\\p{L}])(?:[Оо]сенью|[Вв]есной|[Лл]етом|[Зз]имой) )(" WIKI_YEAR ")(?![\\p{N}/]|[.,]\\d|-\\p{L})"
	 "(?!\\s?(?:г\\.|год))(?!\\s+\\p{Ll}+(?:ов|ей|ек)(?![\\p{L}]))", fix_year_as, "g"},	/* #year #case */
	{"((?<=\\. ))(1\\d{3})(?= поход(?![\\p{L}]))", fix_year_as, "n"},	/* #year #case */
	{"((?:указывают|называют|датируют) )(1\\d{3})(?![\\p{N}/]|[.,]\\d)"
	 "(?!\\s?(?:г\\.|год))(?!\\s+\\p{Ll}+(?:ов|ей|ек)(?![\\p{L}]))", fix_year_as, "n"},	/* #year #case */
	{"((?<![\\p{L}])[Вв] )(" WIKI_YEAR ")\\s?[–—-]\\s?(\\d{1,2})(?= (?:хозяйств|дворов|домов)"
	 "(?![\\p{L}]))", fix_year_count, NULL},	/* #year #number #case */
	{"(?<![\\p{N}/.,])((?:19|20)\\d\\d)/(\\d\\d)(?![\\p{N}/]|[.,]\\d)"
	 "(?! ?(?:учебн|финансов|бюджетн|год|гг))", fix_season_pair, NULL},	/* #year #range */
	{"((?<![\\p{L}])(?:[Вв]ойн\\p{Ll}+) )(" WIKI_YEAR ")\\s?[-–—]\\s?(" WIKI_YEAR ") гг\\.", fix_war_years,
	 NULL},	/* #year #range #case */
	/* cases after words */
	{"((?<![\\p{L}])(?:[Жж]ил[аи]?|[Жж]ив[её]т|[Пп]роживал[аи]?|[Нн]аходи(?:тся|лся|лась)|"
	 "[Рр]асположен[аы]?) на )ул\\.", wiki_replace, "улице"},	/* #address #abbr #case */
	{"((?<![\\p{L}])(?:[Оо]т|[Дд]о|[Уу]|[Ии]з|центра|около|близ|вблизи) )пос\\.", wiki_replace,
	 "посёлка"},	/* #geo #abbr #case */
	{"(?<![\\p{L}])((?:[Пп]о|[Вв]о?|[Ии]з|[Сс]огласно) )?ч\\.\\s?(\\d{1,2}) ст\\.\\s?(\\d{1,4})"
	 "(?![\\p{N}]|\\.\\d)", fix_part_article, NULL},	/* #abbr #ref #case */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,4})-й(?= [А-ЯЁ]{0,3}АП(?![\\p{L}]))", fix_unit_gender, "m"},	/* #military #ordinal #case */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,4})-й(?= [А-ЯЁ]{0,3}АД(?![\\p{L}]))", fix_unit_gender, "f"},	/* #military #ordinal #case */
	{"((?:(?<![\\p{L}])[А-ЯЁ]{0,3}А[ДП]|составе|армии) )(\\d{1,3})(?= ВА(?![\\p{L}]))",
	 fix_air_army, NULL},	/* #military #ordinal #case */
	{"((?<![\\p{L}])[Сс] )(\\d{1,3})(?:\\s?[-–—]\\s?(\\d{1,3}))?(?= \\p{Cyrillic}+(?:ыми|ими)"
	 "(?![\\p{L}]))", fix_with_count, NULL},	/* #case #range */
	{"((?<![\\p{L}])(?:[Вв] )(?:списке|рейтинге|числе|чарте) )(\\d{1,4})(?= \\p{Ll}+(?:ых|их)"
	 "(?![\\p{L}]))", fix_of_count, NULL},	/* #case */
	{"((?<![\\p{L}])[Вв] (?:объ[её]ме|количестве|размере|сумме|тираже) )(\\d{1,6})"
	 "(?= \\p{Ll}+(?:ов|ей|ек)(?![\\p{L}]))", fix_of_count, NULL},	/* #case */
	{"(?<![\\p{L}\\p{N}.,/-])(\\d{0,1}[2-4])\\s?[-–—]\\s?(\\d{0,1}[2-4])(?= (?:вида|раза|часа|"
	 "года|дня|метра|месяца|слова|человека|листа|сорта|этажа|вагона|цвета)(?![\\p{L}]))",
	 fix_few_range, NULL},	/* #range #case */
	{"((?<![\\p{L}])(?:[Пп]роплыв|[Пп]роплыл[аи]?|[Пп]реодолев|[Пп]реодолел[аи]?|[Пп]робежав|"
	 "[Пп]робежал[аи]?) )(\\d{1,5}) м(?![\\p{L}\\p{N}²³/])", fix_swum, NULL},	/* #sport #case */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})-м(?= \\p{Lu}\\p{Ll}+(?:ском|цком) фронт)", fix_on_front,
	 NULL},	/* #military #ordinal #case */
	{"((?<![\\p{L}])[Пп]озднее )(\\d{1,3})(?= \\(\\d{4}\\))", fix_later_count, NULL},
	/* not "[Вв]о?": the JIT of PCRE2 10.46 misses "в " with it here */
#define IN_PLACES "((?<![\\p{L}])(?:[Вв]|[Вв]о|[Ии]з|[Пп]о) \\p{Lu}[^.!?\\n]{0,200}" \
	"(?<![\\p{L}])\\p{Lu}\\p{Ll}+ии и )др\\."	/* #case */
	{IN_PLACES "(?=\\s+[«\"]?[А-ЯЁ]|\\s*$)", wiki_replace, "других."},	/* #abbr #case */
	{IN_PLACES, wiki_replace, "других"},	/* #abbr #case */
	/* "-мм" */
	{"(?<![\\p{N},.])(\\d{1,3}),(\\d{1,2})-мм(?= \\p{Ll}+(?:ый|ий)(?![\\p{L}]))", fix_mm_decimal,
	 NULL},	/* #unit #case */
	{"(?<=\\d)-мм(?= \\p{Ll}+(?:ый|ий)(?![\\p{L}])| \\p{Ll}+ой \\p{Ll}+(?:ый|ий)(?![\\p{L}])|"
	 " ОФС(?![\\p{L}]))", fix_mm, "m"},	/* #military #unit #case */
	{"(?<=\\d)-мм(?= САУ(?![\\p{L}]))", fix_mm, "f"},	/* #military #unit #case */
	{"(\\((?:англ|фр|нем|исп|итал)\\.[^()]{2,60}; )род\\.(?= \\d)", fix_born_neutral, NULL},	/* #abbr #case */
	{"((?<![\\p{L}])(?:виконт|граф|барон|герцог|маркиз|лорд|сэр)(?![\\p{L}])[^().]{0,40}\\()род\\."
	 "(?= \\d)", wiki_replace, "родился"},	/* #abbr #case */
	/* distances */
	{"((?<![\\p{L}])[Нн]а расстоянии (?:примерно |приблизительно )?)" DIST, wiki_distance, "g"},	/* #geo #case */
	{"((?<![\\p{L}])[Вв] )" DIST "(?=\\s(?:по|к|от|выше|ниже|южнее|севернее|западнее|восточнее|"
	 "на (?:юг|север|запад|восток)|(?:юго|северо)-\\p{Ll}+)(?![\\p{L}]))", wiki_distance, "p"},	/* #geo #case */
	/* "в 41 км на юг от …, 7 км от …": the first one is in words by now */
	{"((?<![\\p{L}])[Вв] " SAID_KM "[^.\\n]{0,80}?, )" DIST "(?= от(?![\\p{L}]))", wiki_distance,
	 "p"},	/* #geo #case */
	{"((?<![\\p{L}])[Вв] " SAID_KM "[^.\\n]{0,80}?, " SAID_KM "[^.\\n]{0,80}?, )" DIST
	 "(?= от(?![\\p{L}]))", wiki_distance, "p"},	/* #geo #case */
	{"((?<![\\p{L}])(?:[Зз]апуск|[Пп]уск|[Зз]алп|[Пп]еревозк|[Тт]ранспортировк)[а-яё]{0,3} )"
	 /* "зур", "каб": R83 has spelled them as said by now */
	 "(\\d{1,3})(?= (?:[А-ЯЁ]{2,5}|зур|каб)(?![\\p{L}\\p{N}-]))", fix_launch_count, NULL},	/* #military #case */
};

/* ---- R85: the night check of the readings ---- */

/* "100th", "11-th" outside Russian words: an English ordinal */
static int fix_english_th(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const ONE[] = {
		"", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
		"eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen",
		"eighteen", "nineteen",
	};
	static const char *const ONETH[] = {
		"", "first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth",
		"ninth", "tenth", "eleventh", "twelfth", "thirteenth", "fourteenth", "fifteenth",
		"sixteenth", "seventeenth", "eighteenth", "nineteenth",
	};
	static const char *const TEN[] = {
		"", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety",
	};
	static const char *const TENTH[] = {
		"", "", "twentieth", "thirtieth", "fortieth", "fiftieth", "sixtieth", "seventieth",
		"eightieth", "ninetieth",
	};
	long v = value_of(m, 1);
	if (v < 1 || v > 1000)
		return keep(o, m);
	if (v == 1000)
		return put(o, "thousandth");
	if (v >= 100) {
		if (put(o, ONE[v / 100]) < 0)
			return -1;
		if (!(v %= 100))
			return put(o, " hundredth");
		if (put(o, " hundred ") < 0)
			return -1;
	}
	if (v < 20)
		return put(o, ONETH[v]);
	if (!(v % 10))
		return put(o, TENTH[v / 10]);
	return put(o, TEN[v / 10]) < 0 || put(o, " ") < 0 ? -1 : put(o, ONETH[v % 10]);
}

/* "3:03:38.2", "1:58.3": a result with a part of a second. 1: before (with "за"), 2: the
 * hours, 3: the minutes, 4: the seconds, 5: the fraction */
static int fix_result_time(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	enum n2w_case c = has(m, 1) && m->end[1] > m->start[1] ? N2W_ACCS : N2W_NOMN;
	long min = value_of(m, 3), sec = value_of(m, 4), frac = value_of(m, 5);
	size_t digits = m->end[5] - m->start[5];
	if (sec > 59 || gput(o, m, 1) < 0)
		return sec > 59 ? keep(o, m) : -1;
	if (has(m, 2) && m->end[2] > m->start[2]) {
		long h = value_of(m, 2);
		if (cardv(o, h, c, N2W_MASC) < 0 ||
		    put(o, counted(h, " час ", " часа ", " часов ")) < 0)
			return -1;
	}
	if (cardv(o, min, c, N2W_FEMN) < 0 ||
	    put(o, counted(min, c == N2W_ACCS ? " минуту " : " минута ", " минуты ",
	                   " минут ")) < 0 ||
	    cardv(o, sec, c, N2W_FEMN) < 0 || put(o, " и ") < 0 || cardv(o, frac, c, N2W_FEMN) < 0)
		return -1;
	int one = frac % 10 == 1 && frac % 100 != 11;
	const char *part =
		digits == 1 ? (one ? (c == N2W_ACCS ? " десятую" : " десятая") : " десятых")
		: digits == 2 ? (one ? (c == N2W_ACCS ? " сотую" : " сотая") : " сотых")
		: (one ? (c == N2W_ACCS ? " тысячную" : " тысячная") : " тысячных");
	return put(o, part) < 0 ? -1 : put(o, " секунды");
}

/* "ЧМ 2017": the year of a championship stays as it is. 1: before, 2: the year */
static int fix_cup_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return gput(o, m, 1) < 0 ? -1 : cardv(o, value_of(m, 2), N2W_NOMN, N2W_MASC);
}

/* "проверки требуют 19 правок" */
static int fix_edits(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	return gput(o, m, 1) < 0 ? -1 : cardv(o, value_of(m, 2), N2W_NOMN, N2W_FEMN);
}

/* "номиналом 100-1000 рублей": 1: before, 2, 3: the ends */
static int fix_face_range(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, "от ") < 0 ||
	    cardv(o, value_of(m, 2), N2W_GENT, N2W_MASC) < 0 || put(o, " до ") < 0)
		return -1;
	return cardv(o, value_of(m, 3), N2W_GENT, N2W_MASC);
}

/* "Ми-9, -14 и -17": the hyphens of the further numbers are not minus signs */
static int fix_model_list(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0]; i++)
		if (!(m->s[i] == '-' && i > m->start[0] && m->s[i - 1] == ' ') &&
		    rn_str_putc(o, m->s[i]) < 0)
			return -1;
	return 0;
}

/* "DV", "CX": two letters, not a Roman numeral */
static int fix_roman_pair(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0]; i++) {
		uint32_t c = m->s[i];
		const char *w = c == 'D' ? "ди" : c == 'V' ? "ви" : c == 'L' ? "эл"
		                : c == 'X' ? "икс" : "си";
		if ((i > m->start[0] && put(o, " ") < 0) || put(o, w) < 0)
			return -1;
	}
	return 0;
}

/* "в 1/8 финала" where it is not the accusative. 1: before, 2: the denominator */
static int fix_of_final(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, "одной ") < 0)
		return -1;
	return ordv(o, value_of(m, 2), N2W_GENT, N2W_FEMN, 0);
}

/* "3—4 место": 1, 2: the places, 3: the noun */
static int fix_shared_place(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = value_of(m, 1), b = value_of(m, 2);
	enum n2w_case c = is(m, 3, "месте") ? N2W_LOCT : N2W_NOMN;
	if (a < 1 || b <= a)
		return keep(o, m);
	if (ordv(o, a, c, N2W_NEUT, 0) < 0 || put(o, " — ") < 0)
		return -1;
	return ordv(o, b, c, N2W_NEUT, 0);
}

/* "1663-1680-е": a year and a decade */
static int fix_year_decade(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (ordv(o, value_of(m, 1), N2W_NOMN, N2W_MASC, 0) < 0 || put(o, " — ") < 0)
		return -1;
	return ordv(o, value_of(m, 2), N2W_NOMN, N2W_MASC, 1);
}

/* "серии E2": the number is not "две". 1: before and the letter, 2: the number */
static int fix_model_two(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, " ") < 0)
		return -1;
	return cardv(o, value_of(m, 2), N2W_NOMN, N2W_MASC);
}

/* "P. A112", a page with a letter: 1: the letter */
static int fix_letter_page(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	uint32_t c = m->s[m->start[1]];
	const char *w = c == 'A' ? "а" : c == 'B' ? "бэ" : c == 'C' ? "цэ" : c == 'D' ? "дэ"
	                : c == 'E' ? "е" : "эль";
	return put(o, "страница ") < 0 || put(o, w) < 0 ? -1 : put(o, " ");
}

/* "2× платиновый": 1: the number */
static int fix_times_prize(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long v = value_of(m, 1);
	return put(o, v == 2 ? "дважды " : v == 3 ? "трижды " : "четырежды ");
}

/* "Фамилия 77′, 80′": the minutes of goals. 1: before, 2: the list */
static int fix_goal_minute(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	for (size_t i = m->start[2]; i < m->end[2]; i++) {
		long v = 0;
		size_t j = i;
		while (j < m->end[2] && m->s[j] >= '0' && m->s[j] <= '9')
			v = v * 10 + (long)(m->s[j++] - '0');
		if (j == i) {
			if (rn_str_putc(o, m->s[i]) < 0)
				return -1;
		} else {
			if (ordv(o, v, N2W_NOMN, N2W_FEMN, 0) < 0 || put(o, " минута") < 0)
				return -1;
			i = j; /* the prime */
		}
	}
	return 0;
}

#define ONE_NTH "1/(2|4|8|16|32|64)(?= финала(?![\\p{L}]))"
/* ---- R86: "и др." in the case of the list before it ---- */

/* the cases of a known word as a bit set (noun parses, else adjective ones); 0:
 * unknown; *adj: it can be an adjective */
static unsigned list_cases(const uint32_t *s, size_t n, int *adj)
{
	const cmorphy3_form *f;
	int k = rn_mparse(s, n, &f);
	unsigned noun = 0, other = 0;
	*adj = 0;
	for (int i = 0; i < k; i++) {
		int pos = rn_pos(f[i].tag);
		if (pos == rn_g.ADJF || pos == rn_g.PRTF)
			*adj = 1;
		int c = rn_case(f[i].tag);
		if (c < 0)
			continue;
		unsigned bit = 1u << rn_n2w_case(rn_canon_case(c));
		if (rn_has(f[i].tag, rn_g.NOUN))
			noun |= bit;
		else
			other |= bit;
	}
	if (!rn_word_is_known(s, n))
		return 0;
	return noun ? noun : other;
}

/* "распад серотонина, дофамина и др." → "и других"; 1: the list, one or two words
 * between the commas.  The nominative stays when the words allow it: telling
 * "кто на ком стоял" needs a parser */
static int fix_list_others(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (!(rn_fixes & RN_FIX_LIST_CASE))
		return keep(o, m);
	size_t i = m->start[1], end = m->end[1];
	unsigned all = ~0u;
	int known = 0, first = 1;
	while (i < end) {
		size_t w[2], l[2];
		int nw = 0;
		while (i < end && m->s[i] != ',') {
			while (i < end && m->s[i] == ' ')
				i++;
			size_t a = i;
			while (i < end && m->s[i] != ' ' && m->s[i] != ',')
				i++;
			if (nw < 2 && i > a) {
				w[nw] = a;
				l[nw++] = i - a;
			}
		}
		i++;
		if (!nw)
			continue;
		int adj;
		if (nw == 2) {
			list_cases(m->s + w[0], l[0], &adj);
			/* the word before the first item governs the list */
			if (!adj && !first)
				return keep(o, m);
		}
		unsigned c = list_cases(m->s + w[nw - 1], l[nw - 1], &adj);
		if (c) {
			all &= c;
			known = 1;
		}
		first = 0;
	}
	if (!known)
		return keep(o, m);
	struct word w;
	int hp = word_before(m, m->start[1], &w);
	const char *others = NULL;
	if (hp && word_is(&w, " к ко по ") && all >> N2W_DATV & 1)
		others = "другим";
	else if (hp && word_is(&w, " с со между ") && all >> N2W_ABLT & 1)
		others = "другими";
	else if (all >> N2W_NOMN & 1 || (all >> N2W_ACCS & 1 && !(all >> N2W_GENT & 1)))
		return keep(o, m);
	else if (all >> N2W_GENT & 1 || all >> N2W_LOCT & 1)
		others = "других";
	else if (all >> N2W_DATV & 1)
		others = "другим";
	else if (all >> N2W_ABLT & 1)
		others = "другими";
	else
		return keep(o, m);
	if (gput(o, m, 1) < 0 || put(o, " и ") < 0 || put(o, others) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

#define LIST_WORD "[А-ЯЁа-яё][а-яё-]+"

#define IN_TOWNS "((?<![\\p{L}])(?:[Вв]|[Вв]о) (?:\\p{Lu}[\\p{Ll}-]+(?:е|ии), )+" \
	"\\p{Lu}[\\p{Ll}-]+(?:е|ии) и )др\\."

static const struct rule RULES85[] = {
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,4})-?(?:st|nd|rd|th)(?![\\p{L}\\p{N}])(?!\\s*[А-Яа-яЁё])",
	 fix_english_th, NULL},	/* #latin #ordinal */
	/* with hours, or with a dot: "1:10,5" may be a ratio */
	{"(?<![\\p{L}\\p{N}:.,])((?<![\\p{L}])[Зз]а )?(?:(\\d{1,2}):(?=\\d\\d:\\d\\d)|(?=\\d{1,2}:\\d\\d\\.))"
	 "(\\d{1,2}):(\\d\\d)[.,](\\d{1,3})(?![\\p{L}\\p{N}:]|[.,]\\d)", fix_result_time, NULL},	/* #time #sport */
	{"(?<![\\p{L}])((?:ЧМ|ЧЕ|ЧР|ОИ)[ -])(19\\d\\d|20\\d\\d)(?![\\p{N}]|\\s?[-–—/]\\s?\\d|[.,]\\d)"
	 "(?!\\s?(?:год|г\\.))", fix_cup_year, NULL},	/* #sport #year */
	{"((?<![\\p{L}])проверки требу(?:ет|ют) )(\\d{1,4})(?= прав(?:ок|ки|ка)(?![\\p{L}]))",
	 fix_edits, NULL},	/* #case #ref */
	{"((?<![\\p{L}])(?:[Нн]оминалом|[Дд]остоинством) )(\\d{1,6})\\s?[-–—]\\s?(\\d{1,6})"
	 "(?= (?:рубл|доллар|копе|евро))", fix_face_range, NULL},	/* #money #range #case */
	{"(?<![\\p{L}\\p{N}])[А-ЯЁA-Z][А-ЯЁа-яёA-Za-z]{0,5}-\\d{1,4}[А-ЯЁ]{0,3}"
	 "(?:(?:, | и )-\\d{1,4}[А-ЯЁ]{0,3}(?![\\p{L}\\p{N}°]|[.,]\\d))+", fix_model_list, NULL},	/* #military #code */
	/* abbreviations said as words */
	{"(?<![\\p{L}\\p{N}])ВОВ(?![\\p{L}\\p{N}-])", fix_words, "вэ о вэ"},	/* #acronym */
	{"(?<![\\p{L}\\p{N}])СКА(?![\\p{L}\\p{N}])", fix_words, "ска"},	/* #acronym #sport */
	/* no mark on the bare word: "в+ак РФ" would be taken for "АК РФ" further on */
	{"(?<![\\p{L}\\p{N}])ВАК(?![\\p{L}\\p{N}])", fix_words, "вак"},	/* #acronym */
	{"(?<![\\p{L}\\p{N}])ВАК(?=(?:а|у|ом|е)(?![\\p{L}\\p{N}]))", fix_words, "в+ак"},	/* #acronym */
	{"(?<![\\p{L}\\p{N}])ВГИК(?![\\p{L}\\p{N}])", fix_words, "вгик"},	/* #acronym */
	{"(?<![\\p{L}\\p{N}])ВГИК(?=(?:а|у|ом|е)(?![\\p{L}\\p{N}]))", fix_words, "вг+ик"},	/* #acronym */
	{"(?<![\\p{L}\\p{N}])ПОРП(?![\\p{L}\\p{N}])", fix_words, "порп"},	/* #acronym */
	{"(?<![\\p{L}\\p{N}])НовГУ(?![\\p{L}\\p{N}])", fix_words, "новг+у"},	/* #acronym */
	/* letters */
	{"(?<![\\p{L}\\p{N}.-])(?:DV|DL|DX|CX)(?![\\p{L}\\p{N}]|-[IVXLC\\d])"
	 "(?!\\s?(?:вв?\\.|век|столет|съезд))", fix_roman_pair, NULL},	/* #roman #latin #acronym */
	{"(?<![\\p{L}\\p{N}_./-])ln(?![\\p{L}\\p{N}_./])", fix_words, "эл эн"},	/* #science #latin */
	{"(?<![\\p{L}\\p{N}-])X(?=-[а-яё]{2})", fix_words, "икс"},	/* #science #latin */
	{"(?<![\\p{L}\\p{N}-])Y(?=-хромосом)", fix_words, "игрек"},	/* #science #latin */
	{"(?<![\\p{L}\\p{N}.])p(?= в (?:степени|квадрате|кубе))", fix_words, "пэ"},	/* #science #latin */
	{"(?<=равно )p(?![\\p{L}\\p{N}.])", fix_words, "пэ"},	/* #science #latin */
	/* numbers */
	{"((?<![\\p{L}])(?:[Дд]о|[Мм]атч[а-яё]{0,3}|[Сс]тади[а-яё]{1,3}|[Вв]стреч[а-яё]{0,2}) )" ONE_NTH,
	 fix_of_final, NULL},	/* #sport #fraction #case */
	{"((?<![\\p{L}])(?:[Пп]роиграл[аи]?|[Уу]ступил[аи]?|[Вв]ыбыл[аи]?|[Вв]ылетел[аи]?|"
	 "[Сс]ыграл[аи]?|[Ии]грал[аи]?|[Пп]роиграв|[Уу]ступив|[Вв]ыбыв) (?:[\\p{L}«»\"-]+ ){0,4}в )"
	 ONE_NTH, fix_of_final, NULL},	/* #sport #fraction #case */
	{"((?<![\\p{L}])[Вв] )1/(2|4|8|16|32|64)(?= финала, (?:четверть|полу)финал(?:ах|е)(?![\\p{L}]))",
	 fix_of_final, NULL},	/* #sport #fraction #case */
	{"(?<![\\p{L}\\p{N}.,/-])(\\d{1,2})\\s?[-–—]\\s?(\\d{1,2})(?= (место|месте)(?![\\p{L}]))",
	 fix_shared_place, NULL},	/* #sport #range */
	{"(?<![\\p{N}.,])(1\\d\\d[1-9]|20\\d[1-9])\\s?[-–—]\\s?(1\\d\\d0|20\\d0)-е(?![\\p{L}])",
	 fix_year_decade, NULL},	/* #year #range */
	{"((?<![\\p{L}])(?:[Сс]ери[а-яё]{1,2}|[Мм]одел[а-яё]{1,2}|[Мм]арк[а-яё]{1,2}) [A-Z])"
	 "(\\d{0,2}(?<!1)2)(?![\\p{L}\\p{N}]|[.,]\\d)", fix_model_two, NULL},	/* #code #latin */
	{"(?<![\\p{L}])P\\. ([ABCDEL])(?=\\d{1,6}(?![\\p{L}\\p{N}]))", fix_letter_page, NULL},	/* #ref #latin */
	{"(?<![\\p{L}\\p{N}.,])([234])\\s?×\\s?(?=(?:[Пп]латинов|[Зз]олот|[Мм]ультиплатинов|"
	 "[Бб]риллиантов))", fix_times_prize, NULL},	/* #symbol */
	/* "Поштар-064": a zero that is part of a name */
	{"(?<=[а-яё]{2}-)0\\d{1,5}(?![\\p{L}\\p{N}]|[.,:]\\d)", fix_zero_hyphen, NULL},	/* #code */
	{"((?<![\\p{L}])\\p{Lu}\\p{Ll}+ \\p{Lu}\\p{Ll}+ )"
	 "(\\d{1,3}′(?:(?: \\((?:пен\\.|а/г)\\))?, \\d{1,3}′)*)(?![\\p{L}\\p{N}″×-])"
	 "(?! ?(?:конц|→|×))", fix_goal_minute, NULL},	/* #sport #time */
	/* "в Гонконге, Эдинбурге и др." */
	{IN_TOWNS "(?=\\s+[«\"]?[А-ЯЁ]|\\s*$)", wiki_replace, "других."},	/* #abbr #geo */
	{IN_TOWNS, wiki_replace, "других"},	/* #abbr #geo */
	/* "серотонина, дофамина и др." */
	{"(?<![\\p{L}-])((?:(?:" LIST_WORD " )?" LIST_WORD ", )+(?:" LIST_WORD " )?" LIST_WORD ") и др\\.",
	 fix_list_others, NULL},	/* #abbr #geo */
};

/* ---- R87: findings of the trial over 200 articles (2026-12-31) ---- */

/* "(14196 м. — 14116 ж.)", a census: 1, 2: the men and the women.  Without the
 * periods "м" is metres: such a text is wrong, not for us to guess */
static int fix_census(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put(o, " ") < 0 ||
	    put(o, counted(value_of(m, 1), "мужчина", "мужчины", "мужчин")) < 0 ||
	    put(o, " — ") < 0 || gput(o, m, 2) < 0 || put(o, " ") < 0)
		return -1;
	if (put(o, counted(value_of(m, 2), "женщина", "женщины", "женщин")) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) ? put(o, ".") : 0;
}

/* "с 1896 работал", "до 1948 — Койрала": 1: the preposition, 2: the year; ctx:
 * the case, "g" or "n".  What follows must not be a word the number counts */
static int fix_prep_year(const rn_match *m, rn_str *o, void *ctx)
{
	size_t i = m->end[0];
	while (i < m->n && (m->s[i] == ' ' || m->s[i] == 0xA0))
		i++;
	size_t a = i;
	while (i < m->n && (rn_py_isalpha(m->s[i]) || m->s[i] == '-'))
		i++;
	/* "с 1500 до 2000": a round number is a quantity more often than a year,
	 * "с 2000 по 2005" is not; "с 1924 до 1537 человек" counts people */
	int to_year = i - a == 2 && m->s[a] == L'п' && m->s[a + 1] == L'о';
	if (value_of(m, 2) % 500 == 0 && !to_year)
		return keep(o, m);
	if (nearby(m, 0, 30, "человек") || nearby(m, 0, 30, "жител") || nearby(m, 0, 30, "рубл") ||
	    nearby(m, 0, 30, "долл"))
		return keep(o, m);
	if (i == a) {
		if (a < m->n && !wcschr(L".,;:!?()—–\n\"»", (wchar_t)m->s[a]))
			return keep(o, m);
	} else if (i - a <= 2) {
		/* two letters are a unit unless they are one of these */
		struct word w;
		if (!word_before(m, i, &w) ||
		    !word_is(&w, " в во на по и а но у к с со о за из от до же он не "))
			return keep(o, m);
	} else if (!(rn_py_isupper(m->s[a]) && !rn_py_isupper(m->s[a + 1]))) {
		/* not a name: a word the number could count has a case */
		int adj;
		if (!rn_word_is_known(m->s + a, i - a) || list_cases(m->s + a, i - a, &adj))
			return keep(o, m);
	}
	return fix_year_as(m, o, ctx);
}

/* "Долинник 1950 — «Победители ночи» … Фомин 1954 — «…»": a list of works by
 * their years.  1: the word before, 2: the year; only in a text with two or more */
static int fix_work_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int found = 0;
	for (size_t i = 0; i + 8 <= m->n && found < 2; i++) {
		if (!((m->s[i] == '1' && m->s[i + 1] == '9') || (m->s[i] == '2' && m->s[i + 1] == '0')))
			continue;
		if (rn_py_isdigit(m->s[i + 2]) && rn_py_isdigit(m->s[i + 3]) && m->s[i + 4] == ' ' &&
		    m->s[i + 5] == 0x2014 && m->s[i + 6] == ' ' &&
		    (m->s[i + 7] == 0xAB || m->s[i + 7] == '"' || rn_py_isupper(m->s[i + 7])))
			found++;
	}
	struct word w;
	if (found < 2 || (word_before(m, m->start[2], &w) && word_is(&w, " в во к ко с со до по за на у от из ")))
		return keep(o, m);
	return fix_year_as(m, o, (void *)"n");
}

/* "(все 1959)": 1: "(все ", 2: the year */
static int fix_all_year(const rn_match *m, rn_str *o, void *ctx)
{
	if (fix_year_as(m, o, ctx) < 0)
		return -1;
	return put(o, " года");
}

/* "в 1909 и в 1911 годах": 1: "в ", 2: the year, 3: " и в ", 4: the year */
static int fix_in_two_years(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || put_ord(o, value_of(m, 2), N2W_LOCT, N2W_MASC) < 0 ||
	    gput(o, m, 3) < 0)
		return -1;
	return put_ord(o, value_of(m, 4), N2W_LOCT, N2W_MASC);
}

/* "1/16-й финала": 1: the denominator */
static int fix_nth_th(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put(o, "одной ") < 0)
		return -1;
	return ordv(o, value_of(m, 1), N2W_GENT, N2W_FEMN, 0);
}

/* "2-хлорбутановая", a locant: 1: the digit */
static int fix_locant(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (cardv(o, value_of(m, 1), N2W_NOMN, N2W_MASC) < 0)
		return -1;
	return put(o, "-");
}

/* "8-04857": 1: "8-", 2: the code with its zero */
static int fix_dial_zero(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	return put_digits(m, o, m->start[2], m->end[2], N2W_MASC);
}

/* "счёт до 1-1": 1: the words, 2, 3: the score */
static int fix_score_to(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0 || cardv(o, value_of(m, 2), N2W_NOMN, N2W_MASC) < 0 ||
	    put(o, " — ") < 0)
		return -1;
	return cardv(o, value_of(m, 3), N2W_NOMN, N2W_MASC);
}

/* "на Маккабиаде 2017": 1: before, 2: the year, read as a name */
static int fix_games_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	return cardv(o, value_of(m, 2), N2W_NOMN, N2W_MASC);
}

#define A_YEAR "1[5-9]\\d\\d|20[0-3]\\d"
#define NOT_MORE "(?![\\p{L}\\p{N}/×]|-\\p{L}|[.,:]\\d|\\s?[-–—]\\s?\\d)(?!\\s?(?:год|гг?\\.))"
/* "с 1896 по 1898 годы" is left to the rules for a pair of years */
#define NOT_PAIR "(?!\\s?(?:по|до|и)\\s(?:\\d{4}|н\\.)\\s?(?:год|гг))"
#define COUNTED "(?:мужчин|женщин|жител|двор|домохозяйств|человек)"

/* "Фармакол. группа", "фармакол. свойства": the adjective agreeing with the noun
 * after it.  1: "клинико-" or nothing, 2: "Ф"/"ф" */
static int fix_pharm(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t a = m->end[0];
	while (a < m->n && (m->s[a] == ' ' || m->s[a] == 0xA0))
		a++;
	size_t b = a;
	while (b < m->n && ((m->s[b] >= U'а' && m->s[b] <= U'я') || m->s[b] == U'ё'))
		b++;
	/* the word in front: "по фармакол. группе", "препарат фармакол. группы" */
	struct word prev;
	int has = word_before(m, m->start[0], &prev);
	int prep = has ? prep_cases(&prev) : 0, prev_noun = 0;
	const cmorphy3_form *f, *af;
	if (has && !prep && rn_mparse(prev.s, prev.n, &f) > 0)
		prev_noun = rn_pos(f[0].tag) == rn_g.NOUN;
	int k = b > a ? rn_mparse(m->s + a, b - a, &f) : 0;
	int best = -1, score = -1, adj = 0;
	for (int i = 0; i < k; i++) {
		int pos = rn_pos(f[i].tag);
		adj |= pos == rn_g.ADJF || pos == rn_g.PRTF;
		if (pos != rn_g.NOUN || rn_case(f[i].tag) < 0)
			continue;
		int c = rn_n2w_case(rn_canon_case(rn_case(f[i].tag)));
		int sc = prep ? (prep >> c & 1 ? (c == N2W_LOCT ? 9 : 8) : 0)
		       : prev_noun ? (c == N2W_GENT ? 9 : c == N2W_NOMN ? 4 : 1)
		       : c == N2W_NOMN ? 9 : c == N2W_ACCS ? 5 : 1;
		if (sc > score) {
			score = sc;
			best = i;
		}
	}
	const char *out = NULL;
	if (best >= 0) {
		int c = rn_case(f[best].tag);
		int plur = rn_number(f[best].tag) == rn_g.plur;
		/* an inanimate accusative, masculine or plural, is the nominative */
		if (rn_n2w_case(rn_canon_case(c)) == N2W_ACCS && rn_has(f[best].tag, rn_g.inan) &&
		    (plur || rn_gender(f[best].tag) == rn_g.masc))
			c = -1;
		cmorphy3_gset g = rn_gset1(plur ? rn_g.plur : rn_g.sing);
		if (!plur)
			g = rn_gset_or(g, rn_gset1(rn_gender(f[best].tag)));
		if (c >= 0)
			g = rn_gset_or(g, rn_gset1(c));
		cmorphy3_form in;
		if (rn_mparse8("фармакологический", &af) > 0 && rn_minflect(&af[0], g, &in))
			out = in.word;
	} else if (adj) {
		out = "фармакологически";   /* "фармакол. активные вещества" */
	}
	if (!out)
		return keep(o, m);
	if (gput(o, m, 1) < 0)
		return -1;
	size_t at = o->n;
	if (put(o, out) < 0)
		return -1;
	if (is(m, 2, "Ф") && at < o->n)
		o->s[at] = U'Ф';
	return 0;
}

/* labels of a drug's info box: "Период полувывед.", "Биодоступн."; ctx: the word */
static int fix_box_label(const rn_match *m, rn_str *o, void *ctx)
{
	size_t at = o->n;
	if (put(o, ctx) < 0)
		return -1;
	if (m->s[m->start[0]] == U'Б' && at < o->n)
		o->s[at] = U'Б';
	/* a colon before the value, or "полувыведения 1-3" reads "одного - трёх" */
	size_t p = m->end[0];
	while (p < m->n && (m->s[p] == ' ' || m->s[p] == 0xA0 || m->s[p] == '\n'))
		p++;
	if (p < m->n && (rn_py_isdigit(m->s[p]) || m->s[p] == '~' || m->s[p] == 0x2248))
		return put(o, ":");
	return ends_sentence(m, m->end[0]) ? put(o, ".") : 0;
}

static const struct rule RULES88[] = {
	{"(?<![\\p{L}])полувывед\\.", fix_box_label, "полувыведения"},	/* #chem #abbr */
	{"(?<![\\p{L}])[Бб]иодоступн\\.", fix_box_label, "биодоступность"},	/* #chem #abbr */
	{"(?<![\\p{L}])((?:[Кк]линико-)?)([Фф])армакол\\.", fix_pharm, NULL},	/* #chem #abbr */
};

static const struct rule RULES87[] = {
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,6}) м\\.\\s?[—–-]\\s?(\\d{1,6}) ж\\.", fix_census, NULL},	/* #abbr #number #geo */
	{"((?<![\\p{L}])[Вв] )(" A_YEAR ")\\s?[—–-]\\s?(\\d{1,6})(?= " COUNTED ")", fix_year_count, NULL},	/* #year #case */
	{"((?:^|[;,.] ))(" A_YEAR ")(?= ?[—–] ?\\d{1,6} " COUNTED ")", fix_year_as, "n"},	/* #year #case */
	{"((?:\\p{L}{3}|[.;]) )(" A_YEAR ")(?=, (?:ул\\.|улиц|пл\\.|площад|просп))", fix_year_as, "n"},	/* #year #case */
	{"((?<![\\p{L}])(?:[Сс]|[Дд]о) )(" A_YEAR ")" NOT_MORE NOT_PAIR
	 "(?! ?[—–-] ?(?:настоящее|наст\\.|н\\. ?в|н/в))", fix_prep_year, "g"},	/* #year #case */
	{"((?<![\\p{L}])[Пп]о )(" A_YEAR ")" NOT_MORE NOT_PAIR, fix_prep_year, "n"},	/* #year #case */
	{"((?<![\\p{L}])[Сс]езон(?:а|у|ом|е) )(" A_YEAR ")" NOT_MORE, fix_year_as, "g"},	/* #year #case */
	{"((?<![\\p{L}])(?:[Мм]аккабиад|[Оо]лимпиад|[Уу]ниверсиад)[а-я]{0,3} )(" A_YEAR ")" NOT_MORE,
	 fix_games_year, NULL},	/* #sport #year */
	{"(\\p{L}+[.»\")]* )(19\\d\\d|20[0-3]\\d)(?= — [«\"\\p{Lu}])", fix_work_year, NULL},	/* #year */
	{"(\\((?:все|обе|оба) )(" A_YEAR ")(?=\\))", fix_all_year, "g"},	/* #year #case */
	{"((?<![\\p{L}])[Вв] )(" A_YEAR ")( и (?:в )?)(" A_YEAR ")(?= годах)", fix_in_two_years, NULL},	/* #year #case */
	{"(?<![\\p{N}/])1/(2|4|8|16|32|64)-й(?![\\p{L}])", fix_nth_th, NULL},	/* #fraction #sport #ordinal */
	{"((?<![\\p{L}])(?:[Жж]еребь[её]вк[а-яё]{1,2}|[Пп]обедител[а-яё]{1,2}) )" ONE_NTH, fix_of_final,
	 NULL},	/* #sport #fraction */
	{"((?:^|[.!?] )В |, в )1/(2|4|8|16|32|64)(?= финала(?![\\p{L}]))", fix_of_final, NULL},	/* #sport #fraction */
	{"(?<![\\p{L}\\p{N}.,-])([1-9])-(?=(?:хлор|бром|фтор|метил|амино|нитро|гидрокси)"
	 "(?:бутан|пропан|пентан|гексан|этан|фенол|бензо|толуол|бутен|пропен))", fix_locant, NULL},	/* #chem */
	{"((?<![\\p{L}\\p{N}.,+-])8\\s?-\\s?)(0\\d{3,5})(?![\\p{N}-])", fix_dial_zero, NULL},	/* #code */
	{"((?<![\\p{L}])(?:[Сс]ч[её]т до|[Пп]ов[её]л[аи]? в (?:матче|серии)) )(\\d{1,3})\\s?[-–—:]\\s?"
	 "(\\d{1,3})(?![\\p{N}])", fix_score_to, NULL},	/* #sport */
	{"((?<![\\p{L}])(?:[Нн]аходится|[Нн]аходящ[а-я]+|[Рр]асположен[аоы]?|[Рр]одил(?:ся|ась)|"
	 "[Жж]ил[аи]?|[Пп]роживает|[Пп]роживал[аи]?|[Рр]аботал[аи]?|[Бб]ыл[аои]?) в )пгт(?![\\p{L}])", wiki_replace,
	 "посёлке городского типа"},	/* #geo #abbr */
};

/* ---- R89: found by comparing with the NeMo tests ---- */

static int word_in(const rn_str *w, const char *list)
{
	/* list: " a b c " */
	rn_str l = {0}, k = {0};
	int r = 0;
	if (w->n && !rn_str_utf8(&l, list) && !rn_str_putc(&k, ' ') && !rn_str_put(&k, w->s, w->n) &&
	    !rn_str_putc(&k, ' '))
		for (size_t i = 0; !r && i + k.n <= l.n; i++)
			r = !memcmp(l.s + i, k.s, k.n * sizeof *k.s);
	rn_str_free(&l);
	rn_str_free(&k);
	return r;
}

/* the word before s[*at], lower-cased; a dot of an abbreviation ("тыс.") is skipped */
static int sq_word_before(const uint32_t *s, size_t *at, rn_str *out)
{
	size_t e = *at;
	while (e && (rn_py_isspace(s[e - 1]) || s[e - 1] == '.'))
		e--;
	size_t a = e;
	while (a && rn_py_isalpha(s[a - 1]))
		a--;
	*at = a;
	out->n = 0;
	return rn_py_lower(s + a, e - a, out);
}

enum { SQ_NOMN, SQ_GENT, SQ_DATV, SQ_ACCS, SQ_LOCT, SQ_PNOMN, SQ_PGENT, SQ_PLOCT };

/* the case of "м²" without a number by the word before it; -1: it has a number */
static int square_case(const uint32_t *s, size_t start)
{
	size_t at = start;
	rn_str w = {0};
	int c = -1;
	while (at && rn_py_isspace(s[at - 1]))
		at--;
	if (at && (rn_py_isdigit(s[at - 1]) || (s[at - 1] >= 0xBC && s[at - 1] <= 0xBE)))
		return -1;
	if (sq_word_before(s, &at, &w) < 0)
		goto out;
	if (word_in(&w, " тыс тысяч тысячи тысяча тысячу млн миллион миллиона миллионов млрд миллиард"
	                " миллиарда миллиардов ")) {
		while (at && rn_py_isspace(s[at - 1]))
			at--;
		c = at && rn_py_isdigit(s[at - 1]) ? -1 : SQ_PGENT;
	} else if (word_in(&w, " два две три четыре пять шесть семь восемь девять десять двадцать"
	                       " тридцать сорок пятьдесят сто двести триста "))
		c = -1;
	else if (word_in(&w, " несколько сотни сотен сотня десятки десятков много мало сколько"
	                     " количество число тысячах тысячами миллионах миллионами миллиардах "))
		c = SQ_PGENT;
	else if (word_in(&w, " в во "))
		c = SQ_PLOCT;
	else if (word_in(&w, " на за через каждый один этот весь целый лишний свободный "))
		c = SQ_ACCS;
	else if (word_in(&w, " с со до от из без для около у вместо цена цену цены ценой цене стоимость"
	                     " стоимостью стоимости одного каждого этого квадрата "))
		c = SQ_GENT;
	else if (word_in(&w, " к по одному каждому "))
		c = SQ_DATV;
	else if (word_in(&w, " одном каждом этом всём всем целом "))
		c = SQ_LOCT;
	else
		c = SQ_PNOMN;
out:
	rn_str_free(&w);
	return c;
}

static int put_square(rn_str *o, const uint32_t *unit, size_t n, int cube, int c)
{
	static const char *const ADJ[2][8] = {
		{"квадратный", "квадратного", "квадратному", "квадратный", "квадратном", "квадратные",
		 "квадратных", "квадратных"},
		{"кубический", "кубического", "кубическому", "кубический", "кубическом", "кубические",
		 "кубических", "кубических"}};
	static const char *const END[8] = {"", "а", "у", "", "е", "ы", "ов", "ах"};
	const char *noun = "метр";
	if (n == 2)
		noun = unit[0] == 0x441 ? "сантиметр" : unit[0] == 0x43A ? "километр" :
		       unit[0] == 0x434 ? "дециметр" : "миллиметр";
	return put(o, ADJ[cube][c]) < 0 || rn_str_putc(o, ' ') < 0 || put(o, noun) < 0 ? -1 :
	       put(o, END[c]);
}

/* "цена за м²", "в м³/ч", "Площадь, кв. м": 1 numerator, 2 кв|куб, 3 unit, 4 unit, 5 ²|³, 6 per */
static int fix_square(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int c = square_case(m->s, m->start[0]);
	if (c < 0)
		return keep(o, m);
	/* a plain digit is a power only after "на" or a mass: "на см2", "кг/м3" */
	size_t at = m->start[0];
	if (has(m, 5) && (is(m, 5, "2") || is(m, 5, "3")) && !has(m, 1) &&
	    !(at >= 3 && (m->s[at - 3] == U'н' || m->s[at - 3] == U'Н') &&
	      m->s[at - 2] == U'а' && m->s[at - 1] == U' '))
		return keep(o, m);
	int cube = has(m, 2) ? is(m, 2, "куб") : is(m, 5, "³") || is(m, 5, "3");
	size_t n;
	const uint32_t *unit = rn_group(m, has(m, 3) ? 3 : 4, &n);
	if (has(m, 1)) {
		/* "кг/м³": the numerator is counted, the area follows "на" */
		const char *num = is(m, 1, "кг") ? "килограмм" : is(m, 1, "мг") ? "миллиграмм" :
		                  is(m, 1, "т") ? "тонн" : is(m, 1, "л") ? "литр" : "грамм";
		const char *end = c == SQ_PLOCT ? "ах" : "ы";
		if (put(o, num) < 0 || put(o, end) < 0 || put(o, " на ") < 0 ||
		    put_square(o, unit, n, cube, SQ_ACCS) < 0)
			return -1;
	} else if (put_square(o, unit, n, cube, c) < 0) {
		return -1;
	}
	if (!has(m, 6))
		return 0;
	return put(o, is(m, 6, "ч") ? " в час" : is(m, 6, "с") ? " в секунду" :
	              is(m, 6, "мин") ? " в минуту" : is(m, 6, "сут") ? " в сутки" : " в год");
}

/* "руб./м²" → "руб. за квадратный метр" */
static int fix_per_square(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *unit = rn_group(m, has(m, 2) ? 2 : 3, &n);
	return gput(o, m, 1) < 0 || put(o, " за ") < 0 ? -1 : put_square(o, unit, n, 0, SQ_ACCS);
}

/* "XIX — нач. XX вв." → "девятнадцатого — начала двадцатого веков":
 * 1 preposition, 2 first numeral, 3 dash, 4 part, 5 second numeral, 6 "вв."|"веков"… */
static int fix_century_part(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long a = roman_of(m, 2), b = roman_of(m, 5);
	if (a < 0 || b < 0 || a > 30 || b > 30)
		return keep(o, m);
	rn_str prep = {0}, part = {0};
	size_t n;
	const uint32_t *s = rn_group(m, 1, &n);
	int r = -1;
	if ((n && rn_py_lower(s, n, &prep) < 0) || !(s = rn_group(m, 4, &n)) ||
	    rn_py_lower(s, n, &part) < 0)
		goto out;
	while (prep.n && rn_py_isspace(prep.s[prep.n - 1]))
		prep.n--;
	/* 0 gent, 1 loct, 2 datv */
	int c = word_in(&prep, " в во ") ? 1 : word_in(&prep, " к ко ") ? 2 : 0;
	static const char *const PART[5][3] = {
		{"начала", "начале", "началу"},
		{"середины", "середине", "середине"},
		{"конца", "конце", "концу"},
		{"первой половины", "первой половине", "первой половине"},
		{"второй половины", "второй половине", "второй половине"}};
	static const enum n2w_case CASE[3] = {N2W_GENT, N2W_LOCT, N2W_DATV};
	int p = -1;
	if (part.n && part.s[part.n - 1] == '.') {
		if (part.s[0] == 0x43D)        /* нач. */
			p = 0;
		else if (part.s[0] == 0x441)   /* сер. */
			p = 1;
		else if (part.s[0] == 0x43A)   /* кон. */
			p = 2;
		else if (part.s[0] == '2' || (part.n > 1 && part.s[0] == 0x432 && part.s[1] == 0x442))
			p = 4;                 /* вт. пол., втор. пол. */
		else
			p = 3;                 /* перв. пол. */
	}
	if (gput(o, m, 1) < 0 || ordv(o, a, CASE[c], N2W_MASC, 0) < 0 || put(o, " — ") < 0)
		goto out;
	if ((p < 0 ? gput(o, m, 4) : put(o, PART[p][c])) < 0 || rn_str_putc(o, ' ') < 0 ||
	    ordv(o, b, N2W_GENT, N2W_MASC, 0) < 0)
		goto out;
	s = rn_group(m, 6, &n);
	int dot = n && s[n - 1] == '.';
	int two = n > 1 && s[0] == 0x432 && s[1] == 0x432;   /* вв. */
	if (put(o, " ") < 0)
		goto out;
	if ((two ? put(o, "веков") : dot ? put(o, "века") : rn_str_put(o, s, n)) < 0)
		goto out;
	r = 0;
	if (dot) {
		/* the dot of the abbreviation also ends the sentence */
		size_t e = m->end[0];
		size_t k = e;
		while (k < m->n && rn_py_isspace(m->s[k]))
			k++;
		if (k == m->n || (k > e && rn_py_isupper(m->s[k])))
			r = rn_str_putc(o, '.');
	}
out:
	rn_str_free(&prep);
	rn_str_free(&part);
	return r;
}

/* adjectives that make one word with the number before them: "4-х тактный" */
#define COMPOUND "тактн|этажн|комнатн|цилиндров|литров|тонн|метров|километров|сантиметров|миллиметров|"\
	"килограммов|кратн|разрядн|значн|струнн|фазн"
#define COMPOUND_SG COMPOUND "|дверн|кол[её]сн|местн|летн|дневн|разов|ступенчат|полосн|уровнев|"\
	"секционн|ядерн|сторонн|мерн|осн|часов|минутн|месячн|недельн|градусн|палубн|моторн|ярусн|камерн"

static const struct rule RULES89[] = {
	{"(?<![\\p{L}])((?:(?i:в|во|к|ко|с|со|от|до) )?)(?<![\\p{N}])([IVXL]+)(?![\\p{L}\\p{N}])"
	 "( ?[—–-] ?)((?i:нач\\.|сер\\.|кон\\.|(?:перв|пер|1-й)\\. ?пол\\.|(?:втор|вт|2-й)\\. ?пол\\.)|"
	 "начала|середины|конца|начале|середине|конце) ?([IVXL]+)(?![\\p{L}\\p{N}]) ?"
	 "(вв\\.|веков|века|в\\.)", fix_century_part, NULL},	/* #century #roman #case */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})-(?:х|ех|ёх|мя|ми|ти|но)[ -](?=(?:" COMPOUND_SG ")"
	 "(?:ый|ий|ой|ая|яя|ое|ее|ого|его|ому|ему|ым|им|ом|ем|ую|юю|ые|ие|ыми|ими)(?![\\p{L}]))", NULL,
	 "\\1-"},	/* #ordinal #number */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})-(?:х|ех|ёх|мя|ми|ти)[ -](?=(?:" COMPOUND ")(?:ых|их)"
	 "(?![\\p{L}]))", NULL, "\\1-"},	/* #ordinal #number */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})-(?:ми|ти)[ -](?=(?:летн|дневн|разов|часов|минутн|месячн|недельн)"
	 "(?:ых|их)(?![\\p{L}]))", NULL, "\\1-"},	/* #ordinal #number */
	{"(?<![\\p{L}])(руб\\.|р\\.|₽|\\$|€|рублей|рубля|рубль|долларов|доллара|евро|[$€₽] ?\\d{1,9}(?:[.,]\\d{1,3})?) ?/ ?"
	 "(?:кв\\. ?(мм|см|дм|км|м)(?![\\p{L}])|(мм|см|дм|км|м)²)(?![\\p{L}\\p{N}])", fix_per_square,
	 NULL},	/* #money #unit #supsub */
	{"(?<![\\p{L}\\p{N}_/·⋅*^\\\\])(?:(кг|мг|г|т|л)/)?"
	 "(?:(кв|куб)\\. ?(мм|см|дм|км|м)(?![\\p{L}])|(мм|см|дм|км|м)([²³23])(?![\\p{L}\\p{N}²³]|[.,]\\p{N}))"
	 "(?: ?/ ?(ч|с|мин|сут|год)(?![\\p{L}²³]))?", fix_square, NULL},	/* #unit #case #abbr #supsub */
};

#define NRULES83 (sizeof RULES83 / sizeof *RULES83)
#define NRULES84 (sizeof RULES84 / sizeof *RULES84)
#define NRULES85 (sizeof RULES85 / sizeof *RULES85)
#define NRULES87 (sizeof RULES87 / sizeof *RULES87)
#include "rn-fixes-checked.h"

#define NRULES88 (sizeof RULES88 / sizeof *RULES88)
#define NRULES89 (sizeof RULES89 / sizeof *RULES89)
#define NRULES90 (sizeof RULES90 / sizeof *RULES90)
static rn_re RE83[NRULES83], RE84[NRULES84], RE85[NRULES85], RE87[NRULES87], RE88[NRULES88], RE89[NRULES89], RE90[NRULES90];
static int failed_wiki;
static pthread_once_t once_wiki = PTHREAD_ONCE_INIT;

static void compile_wiki(void)
{
	static const struct {
		const struct rule *rules;
		rn_re *re;
		size_t n;
	} SET[] = {{RULES83, RE83, NRULES83}, {RULES84, RE84, NRULES84}, {RULES85, RE85, NRULES85},
	           {RULES87, RE87, NRULES87}, {RULES88, RE88, NRULES88}, {RULES89, RE89, NRULES89},
	           {RULES90, RE90, NRULES90}};
	char err[320];
	for (size_t k = 0; k < sizeof SET / sizeof *SET; k++)
		for (size_t i = 0; i < SET[k].n; i++)
			if (rn_re_compile_ucp(&SET[k].re[i], SET[k].rules[i].re, err, sizeof err) < 0) {
				fprintf(stderr, "rn-fixes: wiki rule %zu.%zu: %s\n", k, i, err);
				failed_wiki = 1;
			}
}

int rn_fix_wiki(const rn_str *in, rn_str *out)
{
	pthread_once(&once_wiki, compile_wiki);
	if (failed_wiki)
		return -1;
	rn_mx_trim();
	rn_str cur = {0};
	int r = rn_str_put(&cur, in->s, in->n);
	/* first: the rules below read the "+" of "Na+" and the "/" of "2024/25" */
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_CHECKED) && i < NRULES90; i++)
		r = apply(&RULES90[i], &RE90[i], &cur);
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_WIKI_NAMES) && i < NRULES83; i++)
		r = apply(&RULES83[i], &RE83[i], &cur);
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_WIKI_GRAMMAR) && i < NRULES84; i++)
		r = apply(&RULES84[i], &RE84[i], &cur);
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_NIGHT) && i < NRULES85; i++)
		r = apply(&RULES85[i], &RE85[i], &cur);
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_PILOT) && i < NRULES87; i++)
		r = apply(&RULES87[i], &RE87[i], &cur);
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_PHARM) && i < NRULES88; i++)
		r = apply(&RULES88[i], &RE88[i], &cur);
	for (size_t i = 0; !r && (rn_fixes & RN_FIX_NEMO) && i < NRULES89; i++)
		r = apply(&RULES89[i], &RE89[i], &cur);
	if (!r)
		r = rn_str_put(out, cur.s, cur.n);
	rn_str_free(&cur);
	return r ? -1 : 0;
}
