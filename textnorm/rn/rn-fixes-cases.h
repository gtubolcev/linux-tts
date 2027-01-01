/* Readings the user asked for on the "what to fix" page (2026-12-29). Included by rn-fixes.c
 * once, after its helpers; these rules run first, on the text as written.
 *
 * Most of them are a pattern and a template:
 *   $N              group N as written
 *   {c:XY:N}        the number of group N (arabic or roman) as a cardinal; X the case
 *                   (n g d a i l), Y the gender (m f n)
 *   {o:XY:N}        the same as an ordinal, {p:XY:N} a plural one
 *   {w:N:one|few|many}  the noun form that goes with the number of group N
 *   {s:N}           group N spelled letter by letter
 *   {m:N}           a Latin letter as named in mathematics: b → "бэ"
 *   {d:N}           group N digit by digit
 *   {.}             a full stop if the sentence ends here */

static const char *const MATH_LETTERS[] = {
	"а", "бэ", "цэ", "дэ", "е", "эф", "жэ", "аш", "и", "йот", "ка", "эль", "эм", "эн", "о",
	"пэ", "ку", "эр", "эс", "тэ", "у", "вэ", "дубль-вэ", "икс", "игрек", "зет",
};

static const char *const DIGIT_WORDS[] = {
	"ноль", "один", "два", "три", "четыре", "пять", "шесть", "семь", "восемь", "девять",
};

static int roman_letter(uint32_t c)
{
	return c == 'I' || c == 'V' || c == 'X' || c == 'L' || c == 'i' || c == 'v' || c == 'x' ||
	       c == 'l';
}

/* the number of group g as ASCII digits: spaces dropped, a roman numeral converted */
static long case_number(const rn_match *m, int g, char *num, size_t cap)
{
	size_t n, k = 0;
	const uint32_t *s = rn_group(m, g, &n);
	long v = 0;
	if (n && roman_letter(s[0])) {
		v = rn_roman_value(s, n);
		snprintf(num, cap, "%ld", v);
		return v;
	}
	for (size_t i = 0; i < n && k + 1 < cap; i++) {
		int d = rn_py_decimal(s[i]);
		if (d < 0)
			continue;
		if (!k && !d && i + 1 < n)
			continue;
		num[k++] = (char)('0' + d);
		if (v < 100000000)
			v = v * 10 + d;
	}
	num[k] = 0;
	return v;
}

static enum n2w_case case_letter(char c)
{
	return c == 'g' ? N2W_GENT : c == 'd' ? N2W_DATV : c == 'a' ? N2W_ACCS :
	       c == 'i' ? N2W_ABLT : c == 'l' ? N2W_LOCT : N2W_NOMN;
}

static enum n2w_gender gender_letter(char c)
{
	return c == 'f' ? N2W_FEMN : c == 'n' ? N2W_NEUT : N2W_MASC;
}

static int spell_digits(rn_str *o, const rn_match *m, int g)
{
	size_t n, k = 0;
	const uint32_t *s = rn_group(m, g, &n);
	for (size_t i = 0; i < n; i++) {
		int d = rn_py_decimal(s[i]);
		if (d < 0)
			continue;
		if (k && rn_str_putc(o, ' ') < 0)
			return -1;
		if (put(o, DIGIT_WORDS[d]) < 0)
			return -1;
		k++;
	}
	return 0;
}

/* group g letter by letter, a space between; math: Latin letters as in formulas */
static int spell_group(rn_str *o, const rn_match *m, int g, int math)
{
	size_t n;
	const uint32_t *s = rn_group(m, g, &n);
	for (size_t i = 0; i < n; i++) {
		uint32_t c = s[i];
		if (i && rn_str_putc(o, ' ') < 0)
			return -1;
		if (math && rn_is_ascii_alpha(c)) {
			if (put(o, MATH_LETTERS[(c | 0x20) - 'a']) < 0)
				return -1;
		} else if (spell(o, c) < 0) {
			return -1;
		}
	}
	return 0;
}

static int put_template(const rn_match *m, rn_str *o, const char *t)
{
	char lit[256];
	size_t k = 0;
	while (*t) {
		int token = (*t == '$' && t[1] >= '0' && t[1] <= '9') || *t == '{';
		if (!token) {
			lit[k++] = *t++;
			/* cut only between UTF-8 characters */
			if (k >= sizeof lit - 8 && (*t & 0xC0) != 0x80) {
				lit[k] = 0;
				if (put(o, lit) < 0)
					return -1;
				k = 0;
			}
			continue;
		}
		lit[k] = 0;
		if (k && put(o, lit) < 0)
			return -1;
		k = 0;
		if (*t == '$') {
			if (gput(o, m, t[1] - '0') < 0)
				return -1;
			t += 2;
			continue;
		}
		char kind = t[1];
		int r = 0;
		if (kind == '.') {
			if (ends_sentence(m, m->end[0]))
				r = rn_str_putc(o, '.');
			t += 3;
		} else if (kind == 'c' || kind == 'o' || kind == 'p') {
			char num[64];
			long v = case_number(m, t[6] - '0', num, sizeof num);
			enum n2w_case c = case_letter(t[3]);
			enum n2w_gender g = gender_letter(t[4]);
			r = kind == 'c' ? card(o, num, c, g) : ordv(o, v, c, g, kind == 'p');
			t += 8;
		} else if (kind == 'w') {
			char num[64];
			long v = case_number(m, t[3] - '0', num, sizeof num);
			char forms[3][48] = {"", "", ""};
			const char *p = t + 5;
			for (int f = 0; f < 3; f++) {
				size_t i = 0;
				for (; *p && *p != '|' && *p != '}' && i < 47; p++)
					forms[f][i++] = *p;
				forms[f][i] = 0;
				if (*p == '|')
					p++;
			}
			r = put(o, counted(v, forms[0], forms[1], forms[2]));
			t = p + 1;
		} else {
			int g = t[3] - '0';
			r = kind == 'd' ? spell_digits(o, m, g) : spell_group(o, m, g, kind == 'm');
			t += 5;
		}
		if (r < 0)
			return -1;
	}
	lit[k] = 0;
	return k ? put(o, lit) : 0;
}

static int fix_template(const rn_match *m, rn_str *o, void *ctx)
{
	return put_template(m, o, ctx);
}

/* "(2003,2005,2006,2007)", "1765,1766": years, not a decimal fraction */
static int fix_year_commas(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	long prev = 0;
	int count = 0, rising = 1;
	for (size_t i = m->start[0]; i < m->end[0]; i += 5) {
		long y = 0;
		for (size_t j = i; j < i + 4 && j < m->end[0]; j++)
			y = y * 10 + rn_py_decimal(m->s[j]);
		if (count && (y <= prev || y - prev > 20))
			rising = 0;
		prev = y;
		count++;
	}
	if (count < 3 && !rising)
		return keep(o, m);
	for (size_t i = m->start[0]; i < m->end[0]; i++) {
		if (rn_str_putc(o, m->s[i]) < 0 || (m->s[i] == ',' && rn_str_putc(o, ' ') < 0))
			return -1;
	}
	return 0;
}

/* "Прошло 3 суток" is "трое", "в течение 3 суток" "трёх"; 1: the number */
static int fix_days(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const N[3][2] = {{"двое", "двух"}, {"трое", "трёх"}, {"четверо", "четырёх"}};
	char num[16];
	long v = number(m, 1, num, sizeof num);
	struct word w;
	int of = word_before(m, m->start[0], &w) &&
	         word_is(&w, " с со до от около после из без более менее свыше порядка кроме течение "
	                     "период протяжении истечении для ");
	size_t at = o->n;
	if (put(o, N[v - 2][of]) < 0)
		return -1;
	if (!m->start[0] || m->s[m->start[0] - 1] == '\n') {
		uint32_t *c = &o->s[at];
		*c -= *c >= U'а' && *c <= U'я' ? 32 : 0;
	}
	return put(o, " суток");
}

/* one side of a ratio, "1936,27" or "1 500 000": 1 is the group, c its case */
static int put_side(const rn_match *m, rn_str *o, int g, enum n2w_case c)
{
	size_t n;
	const uint32_t *s = rn_group(m, g, &n);
	char whole[48], frac[16];
	size_t w = 0, f = 0;
	int comma = 0;
	for (size_t i = 0; i < n; i++) {
		if (s[i] == ',')
			comma = 1;
		else if (rn_py_decimal(s[i]) >= 0 && !comma && w + 1 < sizeof whole)
			whole[w++] = (char)('0' + rn_py_decimal(s[i]));
		else if (rn_py_decimal(s[i]) >= 0 && comma && f + 1 < sizeof frac)
			frac[f++] = (char)('0' + rn_py_decimal(s[i]));
	}
	whole[w] = 0;
	frac[f] = 0;
	if (!f) {
		rn_str t = {0};
		int r = card(&t, whole, c, N2W_MASC);
		/* "к миллиону пятистам тысячам", not "к одному миллиону" */
		static const uint32_t ONE[] = {U'о', U'д', U'н', U'о', U'м', U'у', U' '};
		size_t skip = c == N2W_DATV && t.n > 7 && !memcmp(t.s, ONE, sizeof ONE) ? 7 : 0;
		if (!r)
			r = rn_str_put(o, t.s + skip, t.n - skip);
		rn_str_free(&t);
		return r;
	}
	if (f > 3 || c != N2W_DATV) {
		/* the later stages read the decimal */
		return gput(o, m, g);
	}
	long num = atol(frac);
	int one = num % 10 == 1 && num % 100 != 11;
	static const char *const ONE_OF[] = {"десятой", "сотой", "тысячной"};
	static const char *const MANY_OF[] = {"десятым", "сотым", "тысячным"};
	char digits[16];
	snprintf(digits, sizeof digits, "%ld", num);
	if (card(o, whole, c, N2W_MASC) < 0 || put(o, " и ") < 0 ||
	    card(o, digits, c, N2W_FEMN) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return put(o, one ? ONE_OF[f - 1] : MANY_OF[f - 1]);
}

/* "Масштаб 1:1 500 000", "Отношение составило 6,56:1"; 1: the words, 2, 3: the sides */
static int fix_ratio(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	size_t n;
	const uint32_t *s = rn_group(m, 2, &n);
	int decimal = 0;
	for (size_t i = 0; i < n; i++)
		decimal |= s[i] == ',';
	if ((decimal ? gput(o, m, 2) : put_side(m, o, 2, N2W_NOMN)) < 0 || put(o, " к ") < 0)
		return -1;
	return put_side(m, o, 3, N2W_DATV);
}

/* a code too long for a number: digit by digit, in threes */
static int fix_long_code(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t len = m->end[0] - m->start[0];
	for (size_t i = 0; i < len; i++) {
		if (i && put(o, i % 3 ? " " : ", ") < 0)
			return -1;
		if (put(o, DIGIT_WORDS[rn_py_decimal(m->s[m->start[0] + i])]) < 0)
			return -1;
	}
	return 0;
}

/* "Серия 0 200 100 300 400": a number does not begin with a lone zero */
static int fix_zero_groups(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[0]; i < m->end[0]; i++)
		if (m->s[i] == ' ' ? put(o, ", ") < 0 : rn_str_putc(o, m->s[i]) < 0)
			return -1;
	return 0;
}

/* a map sheet, "R-41-XXV,XXVI"; 1: the letter, 2: the zone, 3: the roman numbers */
static int fix_map_romans(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (put_template(m, o, "{s:1}-{c:nm:2} — ") < 0)
		return -1;
	for (size_t i = m->start[3]; i < m->end[3];) {
		size_t j = i;
		while (j < m->end[3] && roman_letter(m->s[j]))
			j++;
		if (j == i) {
			i++;
			continue;
		}
		long v = rn_roman_value(m->s + i, j - i);
		if (cardv(o, v, N2W_NOMN, N2W_MASC) < 0 || (j < m->end[3] && put(o, ", ") < 0))
			return -1;
		i = j;
	}
	return 0;
}

/* "I, II, III степеней", "1-й, 3-й и 5-й групп", "V и VI династий": each one is of one
 * feminine noun; 1: the list, 2: the noun */
static int fix_ordinal_list(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	for (size_t i = m->start[1]; i < m->end[1];) {
		size_t j = i;
		int roman = m->s[i] == 'I' || m->s[i] == 'V' || m->s[i] == 'X' || m->s[i] == 'L';
		if (roman || rn_py_decimal(m->s[i]) >= 0) {
			long v = 0;
			if (roman) {
				while (j < m->end[1] && roman_letter(m->s[j]))
					j++;
				v = rn_roman_value(m->s + i, j - i);
			} else {
				for (; j < m->end[1] && rn_py_decimal(m->s[j]) >= 0; j++)
					v = v * 10 + rn_py_decimal(m->s[j]);
				j += 2;   /* "-й" */
			}
			if (ordv(o, v, N2W_GENT, N2W_FEMN, 0) < 0)
				return -1;
			i = j;
			continue;
		}
		if (rn_str_putc(o, m->s[i++]) < 0)
			return -1;
	}
	return put_template(m, o, " $2");
}

/* the case of a masculine inanimate noun by its ending: "", "а", "у", "ом", "е" */
static int masc_case(const rn_match *m, int g)
{
	return is(m, g, "а") ? 'g' : is(m, g, "у") ? 'd' : is(m, g, "ом") ? 'i' :
	       is(m, g, "е") ? 'l' : 'n';
}

/* "III Рейха" → "Третьего Рейха"; 1: the number, 2: "Рейх", 3: its ending */
static int fix_reich(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char t[] = "{o:nm:1} $2$3";
	t[3] = (char)masc_case(m, 3);
	return put_template(m, o, t);
}

/* "2 кв. раунда": qualifying, not square; 1: the number, 2: the noun, 3: its ending */
static int fix_qualifying(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	int c = masc_case(m, 3);
	char t[] = "{o:nm:1} квалификационн";
	t[3] = (char)c;
	if (put_template(m, o, t) < 0)
		return -1;
	const char *end = c == 'g' ? "ого $2$3" : c == 'd' ? "ому $2$3" : c == 'i' ? "ым $2$3" :
	                  c == 'l' ? "ом $2$3" : "ый $2$3";
	return put_template(m, o, end);
}

/* "II тыс." is a millennium; 1: the preposition, 2: the number */
static int fix_millennium(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	const char *t = "$1{o:nn:2} тысячелетие{.}";
	if (is(m, 1, "в ") || is(m, 1, "В ") || is(m, 1, "во ") || is(m, 1, "Во "))
		t = "$1{o:ln:2} тысячелетии{.}";
	else if (is(m, 1, "к ") || is(m, 1, "К ") || is(m, 1, "ко ") || is(m, 1, "Ко "))
		t = "$1{o:dn:2} тысячелетию{.}";
	else if (has(m, 1) && m->end[1] > m->start[1])
		t = "$1{o:gn:2} тысячелетия{.}";
	char buf[64];
	size_t i = m->end[0];
	while (i < m->n && m->s[i] == ' ')
		i++;
	if (i + 1 < m->n && (m->s[i] == U'Н' || m->s[i] == U'н') && m->s[i + 1] == '.') {
		/* "II тыс. Н. Э.": the sentence goes on */
		snprintf(buf, sizeof buf, "%.*s", (int)(strlen(t) - 3), t);
		t = buf;
	}
	return put_template(m, o, t);
}

/* "в 4 г. до н. э. — 18 г.": the second one is a year too, not grams; 1: up to the dash,
 * 2: the year */
static int fix_bc_range(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w;
	size_t i = m->start[1];
	/* the preposition before the first year decides the case */
	int loct = 0;
	while (i > 0 && !loct && m->s[i - 1] != '\n') {
		i--;
		if (rn_py_isdecimal(m->s[i]) && (!i || !rn_py_isdecimal(m->s[i - 1])))
			loct = word_before(m, i, &w) && word_is(&w, " в во ");
	}
	return put_template(m, o, loct ? "$1{o:lm:2} году{.}" : "$1{o:nm:2} год{.}");
}

/* month 1..12 in the genitive */
static int put_month(rn_str *o, const rn_match *m, int g, int nominative)
{
	char num[16];
	long v = case_number(m, g, num, sizeof num);
	if (v < 1 || v > 12)
		return gput(o, m, g);
	return put(o, nominative ? MONTH_NOM[v - 1] : MONTH_GEN[v - 1]);
}

/* "с 01.1946 по 03.1947"; 1: the preposition with its space, 2: the month, 3: the year */
static int fix_month_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	if (gput(o, m, 1) < 0)
		return -1;
	size_t p = m->start[1];
	uint32_t c = m->s[p] | 0x20;
	int po = m->end[1] - p == 3 && (c == U'п' || m->s[p] == U'П') && m->s[p + 1] == U'о';
	int in = m->end[1] - p == 2 && (m->s[p] == U'в' || m->s[p] == U'В');
	if (in) {
		/* "в 01.1946" → "в январе" */
		static const char *const LOCT[] = {"январе", "феврале", "марте", "апреле", "мае",
			"июне", "июле", "августе", "сентябре", "октябре", "ноябре", "декабре"};
		char num[16];
		long v = case_number(m, 2, num, sizeof num);
		if (put(o, LOCT[v - 1]) < 0)
			return -1;
	} else if (put_month(o, m, 2, po) < 0) {
		return -1;
	}
	return put_template(m, o, " {o:gm:3} года{.}");
}

/* "05/01/13" (day, month, year); 1: day, 2: month, 3: two digits of the year */
static int fix_short_date(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long d = case_number(m, 1, num, sizeof num), mo = case_number(m, 2, num, sizeof num);
	long y = case_number(m, 3, num, sizeof num);
	if (d < 1 || d > 31 || mo < 1 || mo > 12)
		return keep(o, m);
	if (put_template(m, o, "{o:nn:1} ") < 0 || put_month(o, m, 2, 0) < 0 ||
	    rn_str_putc(o, ' ') < 0)
		return -1;
	if (ordv(o, (y > 30 ? 1900 : 2000) + y, N2W_GENT, N2W_MASC, 0) < 0 || put(o, " года") < 0)
		return -1;
	return ends_sentence(m, m->end[0]) && (m->end[0] == m->n || m->s[m->end[0]] != '.')
	               ? rn_str_putc(o, '.') : 0;
}

/* "2013/03/30" and "28.10.2015" alone; ctx: "ymd" or "dmy" */
static int fix_full_date(const rn_match *m, rn_str *o, void *ctx)
{
	const char *order = ctx;
	int yg = order[0] == 'y' ? 2 : 4, mg = 3, dg = order[0] == 'y' ? 4 : 2;
	char num[16];
	long d = case_number(m, dg, num, sizeof num), mo = case_number(m, mg, num, sizeof num);
	long y = case_number(m, yg, num, sizeof num);
	if (d < 1 || d > 31 || mo < 1 || mo > 12)
		return keep(o, m);
	struct word w;
	int gent = word_before(m, m->start[0], &w) && word_is(&w, " от с со до после ");
	if (gput(o, m, 1) < 0 || ordv(o, d, gent ? N2W_GENT : N2W_NOMN, N2W_NEUT, 0) < 0 ||
	    rn_str_putc(o, ' ') < 0 || put_month(o, m, mg, 0) < 0 || rn_str_putc(o, ' ') < 0 ||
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

/* "2 апр.", "14 апр. был матч" → "2 апреля"; 1: the day, 2: the short month */
static int fix_short_month(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const SHORT[] = {"янв", "фев", "мар", "апр", "ма", "июн", "июл", "авг",
		"сен", "окт", "ноя", "дек"};
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	for (int i = 0; i < 12; i++) {
		rn_str s = {0};
		if (rn_str_utf8(&s, SHORT[i]) < 0)
			return -1;
		int same = i != 4 && m->end[2] - m->start[2] >= s.n &&
		           !memcmp(m->s + m->start[2], s.s, s.n * 4);
		rn_str_free(&s);
		if (same) {
			if (put(o, MONTH_GEN[i]) < 0)
				return -1;
			return ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
		}
	}
	return keep(o, m);
}

/* ISO 8601: 1 year, 2 month, 3 day, 4 hours, 5 minutes, 6 seconds, 7 zone */
static int fix_iso_time(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long mo = case_number(m, 2, num, sizeof num), s = case_number(m, 6, num, sizeof num);
	if (mo < 1 || mo > 12)
		return keep(o, m);
	if (put_template(m, o, "{o:nn:3} ") < 0 || put_month(o, m, 2, 0) < 0 ||
	    put_template(m, o, " {o:gm:1} года, {c:nm:4} {w:4:час|часа|часов} "
	                 "{c:nf:5} {w:5:минута|минуты|минут}") < 0)
		return -1;
	if (has(m, 6) && s && put_template(m, o, " {c:nf:6} {w:6:секунда|секунды|секунд}") < 0)
		return -1;
	if (!has(m, 7))
		return 0;
	if (is(m, 7, "Z"))
		return put(o, " по UTC");
	const uint32_t *z = m->s + m->start[7];
	long h = 0, min = 0;
	size_t i = 1, n = m->end[7] - m->start[7];
	for (; i < n && i < 3; i++)
		h = h * 10 + rn_py_decimal(z[i]);
	for (; i < n; i++)
		if (rn_py_decimal(z[i]) >= 0)
			min = min * 10 + rn_py_decimal(z[i]);
	if (put(o, z[0] == '+' ? ", плюс " : ", минус ") < 0 || cardv(o, h, N2W_NOMN, N2W_MASC) < 0 ||
	    rn_str_putc(o, ' ') < 0 || put(o, counted(h, "час", "часа", "часов")) < 0)
		return -1;
	if (min && (rn_str_putc(o, ' ') < 0 || cardv(o, min, N2W_NOMN, N2W_FEMN) < 0 ||
	            rn_str_putc(o, ' ') < 0 ||
	            put(o, counted(min, "минута", "минуты", "минут")) < 0))
		return -1;
	return 0;
}

/* "Николай (1728/31—после 1803)": born in one year or the other; 1: the first year,
 * 2: two digits of the second, 3: the dash and "после", 4: the year of death */
static int fix_either_year(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long y = case_number(m, 1, num, sizeof num), z = case_number(m, 2, num, sizeof num);
	if (ordv(o, y, N2W_NOMN, N2W_MASC, 0) < 0 || put(o, " или ") < 0 ||
	    ordv(o, z < y % 100 ? z + 100 : z, N2W_NOMN, N2W_MASC, 0) < 0 || gput(o, m, 3) < 0)
		return -1;
	return has(m, 4) ? put_template(m, o, "{o:gm:4}") : 0;
}

/* "род." and "ум." before a date. Who is meant decides "родился" or "родилась"; when
 * nothing tells, or the signs disagree, it is "год рождения", "дата смерти" */
enum { G_NONE = 0, G_MASC = 1, G_FEMN = 2 };

struct pword {
	uint32_t s[48];   /* lower case, stress marks dropped */
	size_t n;
};

static void pword_set(struct pword *w, const uint32_t *s, size_t n)
{
	w->n = 0;
	for (size_t i = 0; i < n && w->n < 47; i++) {
		if (s[i] == 0x301)
			continue;
		uint32_t c = s[i];
		if (c >= U'А' && c <= U'Я')
			c += 32;
		else if (c == U'Ё')
			c = U'ё';
		w->s[w->n++] = c;
	}
}

static int pword_is(const struct pword *w, const char *list)
{
	struct word t = {.n = w->n};
	memcpy(t.s, w->s, w->n * 4);
	return word_is(&t, list);
}

static int pword_ends(const struct pword *w, const char *suffix)
{
	rn_str s = {0};
	int r = rn_str_utf8(&s, suffix) == 0 && w->n > s.n &&
	        !memcmp(w->s + w->n - s.n, s.s, s.n * 4);
	rn_str_free(&s);
	return r;
}

/* the genders of the nominative parses that carry the grammeme: "Name", "Patr" */
static int tagged_genders(const struct pword *w, const char *grammeme, int nominative)
{
	/* "Мария-Франсуаза", "Жан-Поль": the first half tells */
	if (w->n && !strcmp(grammeme, "Name") && !rn_word_is_known(w->s, w->n))
		for (size_t i = 1; i < w->n; i++)
			if (w->s[i] == '-') {
				struct pword head = *w;
				head.n = i;
				return tagged_genders(&head, grammeme, nominative);
			}
	if (!w->n || !rn_word_is_known(w->s, w->n))
		return 0;   /* a guessed tag says nothing about a surname */
	const cmorphy3_form *f;
	int n = rn_mparse(w->s, w->n, &f), g = 0;
	for (int i = 0; i < n; i++) {
		if (!rn_tag_has(f[i].tag, grammeme) || !rn_tag_has(f[i].tag, "sing") ||
		    (nominative && !rn_tag_case_is(f[i].tag, "nomn")))
			continue;
		if (rn_tag_has(f[i].tag, "ms-f"))
			g |= G_MASC | G_FEMN;
		else if (rn_tag_has(f[i].tag, "femn"))
			g |= G_FEMN;
		else if (rn_tag_has(f[i].tag, "masc"))
			g |= G_MASC;
	}
	return g;
}

static int patronymic(const struct pword *w)
{
	int g = tagged_genders(w, "Patr", 1);
	if (g == G_MASC || g == G_FEMN)
		return g;
	static const char *const F[] = {"овна", "евна", "ёвна", "ична", "ишна"};
	static const char *const M[] = {"ович", "евич", "ёвич"};
	for (size_t i = 0; i < sizeof F / sizeof *F; i++)
		if (pword_ends(w, F[i]))
			return G_FEMN;
	for (size_t i = 0; i < sizeof M / sizeof *M; i++)
		if (pword_ends(w, M[i]))
			return G_MASC;
	return G_NONE;
}

/* 0 for a dictionary word that is no part of anybody's name: "Портрет Петрова" */
static int may_be_name(const struct pword *w)
{
	if (!rn_word_is_known(w->s, w->n))
		return 1;
	const cmorphy3_form *f;
	int n = rn_mparse(w->s, w->n, &f);
	for (int i = 0; i < n; i++)
		if (rn_tag_has(f[i].tag, "Name") || rn_tag_has(f[i].tag, "Surn") ||
		    rn_tag_has(f[i].tag, "Patr"))
			return 1;
	return 0;
}

/* the head of "— грузинская актриса" after the dash; strong: a feminine form */
static int described(const rn_match *m, size_t q)
{
	while (q < m->n && m->s[q] == ' ')
		q++;
	if (q >= m->n || (m->s[q] != U'—' && m->s[q] != U'–' && m->s[q] != '-'))
		return G_NONE;
	q++;
	int adj = G_NONE;
	for (int words = 0; words < 6; words++) {
		while (q < m->n && (m->s[q] == ' ' || (m->s[q] == ',' && adj)))
			q++;
		size_t e = q;
		while (e < m->n && (rn_py_isalpha(m->s[e]) || m->s[e] == '-' || m->s[e] == 0x301))
			e++;
		if (e == q)
			break;
		struct pword w;
		pword_set(&w, m->s + q, e - q);
		q = e;
		if (pword_is(&w, " одна "))
			return G_FEMN;
		if (pword_is(&w, " один "))
			return G_MASC;
		const cmorphy3_form *f;
		int n = rn_mparse(w.s, w.n, &f);
		if (n < 1)
			break;
		if (rn_tag_has(f[0].tag, "NOUN")) {
			if (!rn_tag_has(f[0].tag, "anim") || !rn_tag_has(f[0].tag, "sing") ||
			    !rn_tag_case_is(f[0].tag, "nomn"))
				return G_NONE;
			return adj == G_FEMN || rn_tag_has(f[0].tag, "femn") ? G_FEMN : G_MASC;
		}
		if (rn_tag_has(f[0].tag, "ADJF") || rn_tag_has(f[0].tag, "PRTF")) {
			for (int i = 0; i < n; i++)
				if ((rn_tag_has(f[i].tag, "ADJF") || rn_tag_has(f[i].tag, "PRTF")) &&
				    rn_tag_case_is(f[i].tag, "nomn") && rn_tag_has(f[i].tag, "sing")) {
					if (adj != G_FEMN)
						adj = rn_tag_has(f[i].tag, "femn") ? G_FEMN : G_MASC;
					break;
				}
		} else if (!rn_tag_has(f[0].tag, "ADVB") && !rn_tag_has(f[0].tag, "CONJ") &&
		           !rn_tag_has(f[0].tag, "PRCL")) {
			break;
		}
	}
	/* "— российская телеведущая" */
	return adj == G_FEMN ? G_FEMN : G_NONE;
}

static int person_gender(const rn_match *m)
{
	/* the name stands before the brackets the abbreviation is in */
	size_t p = m->start[0];
	int depth = 0;
	struct word pronoun;
	if (word_before(m, p, &pronoun)) {
		if (word_is(&pronoun, " он "))
			return G_MASC;
		if (word_is(&pronoun, " она "))
			return G_FEMN;
	}
	for (size_t i = p; i > 0 && p - i < 200;) {
		uint32_t c = m->s[--i];
		if (c == '\n')
			break;
		if (c == ')' || c == ']')
			depth++;
		else if (c == '(' || c == '[') {
			if (!depth) {
				p = i;
				break;
			}
			depth--;
		}
	}

	/* the capitalised words before it, the nearest first */
	struct pword w[6];
	int count = 0, comma = -1;
	size_t first = p;
	int line = 0;
	while (count < 6) {
		/* the name may stand on the line above: an entry of a list */
		while (p && (m->s[p - 1] == ' ' || m->s[p - 1] == 0xA0 ||
		             (!count && line < 2 && (m->s[p - 1] == '\n' || m->s[p - 1] == '\r')))) {
			line += m->s[p - 1] == '\n';
			p--;
		}
		if (!p)
			break;
		uint32_t c = m->s[p - 1];
		if (!count && (c == ')' || c == ']')) {
			size_t i = p - 1;
			while (i && m->s[i] != '(' && m->s[i] != '[')
				i--;
			p = i;
			continue;
		}
		if (!count && (c == ',' || c == ';' || c == U'—' || c == U'–')) {
			p--;
			continue;
		}
		if (count && c == ',' && comma < 0) {
			comma = count;
			p--;
			continue;
		}
		size_t e = p;
		if (c == '.') {
			/* an initial */
			if (p >= 2 && rn_py_isupper(m->s[p - 2]) &&
			    (p == 2 || !rn_py_isalpha(m->s[p - 3]))) {
				p -= 2;
				continue;
			}
			break;
		}
		while (p && (rn_py_isalpha(m->s[p - 1]) || m->s[p - 1] == '-' || m->s[p - 1] == 0x301))
			p--;
		if (p == e)
			break;
		struct pword t;
		pword_set(&t, m->s + p, e - p);
		if (!rn_py_isupper(m->s[p])) {
			if (pword_is(&t, " де фон ван дер ди да ла ле эль аль ибн "))
				continue;
			p = e;
			break;
		}
		if (count && !may_be_name(&t)) {
			p = e;
			break;
		}
		w[count++] = t;
		first = p;
	}
	/* "Шарапова, Мария Юрьевна": one word before the comma, the name after it */
	if (comma >= 0 && count > comma + 1)
		count = comma;
	int names_from = comma >= 0 && count == comma + 1 ? 1 : 0;

	/* a lower case word right before the name: "у художника Петрова" */
	struct word before;
	int has_before = count && word_before(m, first, &before);
	int oblique = 0;
	if (has_before) {
		const cmorphy3_form *f;
		int n = rn_mparse(before.s, before.n, &f);
		struct pword b = {.n = before.n};
		memcpy(b.s, before.s, before.n * 4);
		oblique = 1;
		for (int i = 0; i < n; i++)
			if (rn_tag_case_is(f[i].tag, "nomn") &&
			    (rn_tag_has(f[i].tag, "anim") || rn_tag_has(f[i].tag, "ADJF")))
				oblique = 0;
		if (pword_is(&b, " сын дочь жена муж брат сестра внук внучка отец мать вдова "
		                 "племянник племянница ученик ученица "))
			oblique = 1;
	}

	/* reading order: r(0) is the first word of the name */
#define WORD(i) w[count - 1 - (i)]
	for (int i = 1; i < count; i++) {
		int g = patronymic(&WORD(i));
		/* "Марина Абрамович": a surname, not a patronymic */
		if (g == G_MASC && tagged_genders(&WORD(i - 1), "Name", 1) == G_FEMN)
			continue;
		if (g)
			return g;
	}

	int name = G_NONE;
	for (int i = names_from; i < count; i++) {
		int g = tagged_genders(&WORD(i), "Name", 1);
		if (!g)
			continue;
		/* said of both, whatever the dictionary has */
		if (pword_is(&WORD(i), " саша женя валя паша шура мишель ким тони алекс "))
			break;
		/* "жена Петра": the genitive of a man's name */
		if (g == G_FEMN && oblique && (tagged_genders(&WORD(i), "Name", 0) & G_MASC))
			g = G_NONE;
		name = g == G_MASC || g == G_FEMN ? g : G_NONE;   /* "Саша", "Мишель" */
		break;
	}

	/* the description follows the brackets; their opening one may have been in the
	 * piece of text before this one */
	size_t q = m->end[0];
	int d = 0;
	for (size_t i = q; i < m->n && i - q < 200; i++) {
		if (m->s[i] == '(' || m->s[i] == '[') {
			d++;
		} else if (m->s[i] == ')' || m->s[i] == ']') {
			if (!d--) {
				q = i + 1;
				break;
			}
		}
	}
	int desc = described(m, q);
	if (name)
		return name == G_MASC && desc == G_FEMN ? G_NONE : name;

	int surname = G_NONE;
	static const char *const F[] = {"ова", "ева", "ёва", "ская", "цкая"};
	static const char *const M[] = {"ов", "ев", "ёв", "ский", "цкий"};
	for (int i = 0; i < count; i++) {
		if (tagged_genders(&w[i], "Name", 0))
			continue;
		for (size_t k = 0; k < sizeof F / sizeof *F; k++) {
			if (!oblique && pword_ends(&w[i], F[k]))
				surname |= G_FEMN;
			if (pword_ends(&w[i], M[k]))
				surname |= G_MASC;
		}
	}
#undef WORD
	if (desc == G_FEMN)
		return surname & G_MASC ? G_NONE : G_FEMN;
	if (surname)
		return surname == G_MASC || surname == G_FEMN ? surname : G_NONE;
	/* "русский математик" is said of a woman too: the weakest sign */
	return desc;
}

static int month_number(const rn_match *m, int g)
{
	static const char *const STEM[] = {"янв", "фев", "март", "апр", "ма", "июн", "июл", "авг",
		"сен", "окт", "ноя", "дек"};
	size_t n;
	const uint32_t *s = rn_group(m, g, &n);
	struct pword w;
	pword_set(&w, s, n);
	for (int i = 0; i < 12; i++) {
		rn_str t = {0};
		int hit = rn_str_utf8(&t, STEM[i]) == 0 && w.n >= t.n &&
		          !memcmp(w.s, t.s, t.n * 4);
		rn_str_free(&t);
		if (hit)
			return i;
	}
	return 0;
}

/* 1: "род"/"ум"; a date: 2 day, 3 the day in the other calendar, 4 month, 5-10 the whole
 * date in the other calendar, 11 year; 12-14 in digits; 15 month and 16 year; 17 a year
 * alone; 18: "года", "г." */
static int fix_born(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t n;
	const uint32_t *head = rn_group(m, 1, &n);
	int death = head[0] == U'у' || head[0] == U'У';
	int upper = head[0] == U'У' || head[0] == U'Р';
	/* "особый род. 1985…": the end of a sentence */
	struct word before;
	if (!upper && word_before(m, m->start[0], &before)) {
		const cmorphy3_form *f;
		int k = rn_mparse(before.s, before.n, &f);
		if (k > 0 && rn_tag_has(f[0].tag, "ADJF") && rn_tag_has(f[0].tag, "masc"))
			return keep(o, m);
	}
	int g = person_gender(m);
	int year_only = has(m, 17);
	const char *text;
	if (!death)
		text = g == G_MASC ? (upper ? "Родился " : "родился ") :
		       g == G_FEMN ? (upper ? "Родилась " : "родилась ") :
		       year_only ? (upper ? "Год рождения " : "год рождения ") :
		                   (upper ? "Дата рождения " : "дата рождения ");
	else
		text = g == G_MASC ? (upper ? "Умер " : "умер ") :
		       g == G_FEMN ? (upper ? "Умерла " : "умерла ") :
		       year_only ? (upper ? "Год смерти " : "год смерти ") :
		                   (upper ? "Дата смерти " : "дата смерти ");
	if (put(o, text) < 0)
		return -1;

	char num[16];
	enum n2w_case day_case = g ? N2W_GENT : N2W_NOMN;
	if (year_only) {
		long y = case_number(m, 17, num, sizeof num);
		if (g) {
			if (put(o, "в ") < 0 || ordv(o, y, N2W_LOCT, N2W_MASC, 0) < 0 ||
			    put(o, " году") < 0)
				return -1;
		} else if (ordv(o, y, N2W_NOMN, N2W_MASC, 0) < 0) {
			return -1;
		}
	} else if (has(m, 15)) {
		static const char *const LOCT[] = {"январе", "феврале", "марте", "апреле", "мае",
			"июне", "июле", "августе", "сентябре", "октябре", "ноябре", "декабре"};
		int mo = month_number(m, 15);
		if ((g && put(o, "в ") < 0) || put(o, g ? LOCT[mo] : MONTH_NOM[mo]) < 0 ||
		    rn_str_putc(o, ' ') < 0 ||
		    ordv(o, case_number(m, 16, num, sizeof num), N2W_GENT, N2W_MASC, 0) < 0 ||
		    put(o, " года") < 0)
			return -1;
	} else {
		int digits = has(m, 12);
		long d = case_number(m, digits ? 12 : 2, num, sizeof num);
		long mo = digits ? case_number(m, 13, num, sizeof num) : month_number(m, 4) + 1;
		if (ordv(o, d, day_case, N2W_NEUT, 0) < 0)
			return -1;
		/* "11 (23) июня": the day in both calendars */
		if (has(m, 3) &&
		    (rn_str_putc(o, ' ') < 0 || rn_str_putc(o, m->s[m->start[3] - 1]) < 0 ||
		     ordv(o, case_number(m, 3, num, sizeof num), day_case, N2W_NEUT, 0) < 0 ||
		     rn_str_putc(o, m->s[m->end[3]]) < 0))
			return -1;
		if (rn_str_putc(o, ' ') < 0 || put(o, MONTH_GEN[mo - 1]) < 0)
			return -1;
		if (has(m, 7)) {
			long d2 = case_number(m, 7, num, sizeof num);
			if (rn_str_putc(o, ' ') < 0 || gput(o, m, 6) < 0 ||
			    ordv(o, d2, day_case, N2W_NEUT, 0) < 0 ||
			    rn_str_putc(o, ' ') < 0 || gput(o, m, 8) < 0)
				return -1;
			if (has(m, 9) &&
			    (rn_str_putc(o, ' ') < 0 ||
			     ordv(o, case_number(m, 9, num, sizeof num), N2W_GENT, N2W_MASC, 0) < 0 ||
			     put(o, " года") < 0))
				return -1;
			if (gput(o, m, 10) < 0)
				return -1;
		}
		int yg = digits ? 14 : has(m, 11) ? 11 : 0;
		if (yg && (rn_str_putc(o, ' ') < 0 ||
		           ordv(o, case_number(m, yg, num, sizeof num), N2W_GENT, N2W_MASC, 0) < 0 ||
		           put(o, " года") < 0))
			return -1;
	}
	if (has(m, 18) && m->s[m->end[18] - 1] == '.' && ends_sentence(m, m->end[0]))
		return rn_str_putc(o, '.');
	return 0;
}

/* "Указом Николая 1.": a ruler's number written in arabic (a frequent slip). Written back
 * as roman, the later stage reads it in the name's case; 1: the name, 2: the number */
static int fix_ruler_digit(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const struct {
		int v;
		const char *r;
	} ROMANS[] = {{10, "X"}, {9, "IX"}, {5, "V"}, {4, "IV"}, {1, "I"}};
	char num[16];
	long v = case_number(m, 2, num, sizeof num);
	if (v < 1 || v > 30)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	for (size_t i = 0; i < sizeof ROMANS / sizeof *ROMANS; i++)
		for (; v >= ROMANS[i].v; v -= ROMANS[i].v)
			if (put(o, ROMANS[i].r) < 0)
				return -1;
	return 0;
}

/* "длиной 3—3,5 м" → "от трёх до трёх с половиной метров"; 1: the noun, 2, 3: the
 * numbers, 4: the unit */
static int fix_from_to_size(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const struct {
		const char *unit, *one, *many;
		char gender;
	} UNITS[] = {
		{"мм", "миллиметра", "миллиметров", 'm'}, {"см", "сантиметра", "сантиметров", 'm'},
		{"м", "метра", "метров", 'm'},            {"км", "километра", "километров", 'm'},
		{"кг", "килограмма", "килограммов", 'm'}, {"т", "тонны", "тонн", 'f'},
	};
	size_t u = 0;
	while (u < sizeof UNITS / sizeof *UNITS && !is(m, 4, UNITS[u].unit))
		u++;
	if (u == sizeof UNITS / sizeof *UNITS)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || put(o, "от ") < 0)
		return -1;
	const char *noun = UNITS[u].many;
	for (int g = 2; g <= 3; g++) {
		size_t n;
		const uint32_t *s = rn_group(m, g, &n);
		int half = n > 2 && s[n - 2] == ',';
		long v = 0;
		for (size_t i = 0; i < n && rn_py_decimal(s[i]) >= 0; i++)
			v = v * 10 + rn_py_decimal(s[i]);
		if (g == 3 && put(o, " до ") < 0)
			return -1;
		if (cardv(o, v, N2W_GENT, gender_letter(UNITS[u].gender)) < 0 ||
		    (half && put(o, " с половиной") < 0))
			return -1;
		if (g == 3 && !half && v % 10 == 1 && v % 100 != 11)
			noun = UNITS[u].one;
	}
	if (rn_str_putc(o, ' ') < 0 || put(o, noun) < 0)
		return -1;
	return ends_sentence(m, m->end[0]) && m->s[m->end[0] - 1] == '.' ? rn_str_putc(o, '.') : 0;
}

/* "91-92 ккал/см²", "344,93 г/моль"; 1: the number(s) with the space, 2: the last number,
 * 3: its decimals, 4: the unit, 5: per what */
static int fix_per_unit(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const struct {
		const char *unit, *one, *few, *many;
	} UNITS[] = {
		{"ккал", "килокалория", "килокалории", "килокалорий"},
		{"кал", "калория", "калории", "калорий"},
		{"кДж", "килоджоуль", "килоджоуля", "килоджоулей"},
		{"МДж", "мегаджоуль", "мегаджоуля", "мегаджоулей"},
		{"Дж", "джоуль", "джоуля", "джоулей"},
		{"кВт", "киловатт", "киловатта", "киловатт"},
		{"Вт", "ватт", "ватта", "ватт"},
		{"мг", "миллиграмм", "миллиграмма", "миллиграммов"},
		{"кг", "килограмм", "килограмма", "килограммов"},
		{"г", "грамм", "грамма", "граммов"},
		{"т", "тонна", "тонны", "тонн"},
		{"человек", "человек", "человека", "человек"},
		{"чел.", "человек", "человека", "человек"},
	}, PER[] = {
		{"см", " на квадратный сантиметр", " на кубический сантиметр", ""},
		{"км", " на квадратный километр", " на кубический километр", ""},
		{"м", " на квадратный метр", " на кубический метр", ""},
	};
	size_t u = 0;
	while (u < sizeof UNITS / sizeof *UNITS && !is(m, 4, UNITS[u].unit))
		u++;
	if (u == sizeof UNITS / sizeof *UNITS)
		return keep(o, m);
	char num[24];
	long v = case_number(m, 2, num, sizeof num);
	const char *noun = has(m, 3) ? UNITS[u].few
	                             : counted(v, UNITS[u].one, UNITS[u].few, UNITS[u].many);
	if (gput(o, m, 1) < 0 || put(o, noun) < 0)
		return -1;
	if (is(m, 5, "моль"))
		return put(o, " на моль");
	size_t p = m->start[5], e = m->end[5];
	int cube = m->s[e - 1] == U'³' || m->s[e - 1] == '3';
	int i = m->s[p] == U'с' ? 0 : m->s[p] == U'к' ? 1 : 2;
	return put(o, cube ? PER[i].few : PER[i].one);
}

/* "£106.8m" → "106,8 млн фунтов"; 1: the sign, 2: the whole part, 3: the decimals,
 * 4: the letter */
static int fix_money_short(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	uint32_t c = m->s[m->start[1]];
	const char *name = c == U'£' ? "фунтов" : c == U'€' ? "евро" : "долларов";
	char num[24];
	long v = case_number(m, 2, num, sizeof num);
	const char *scale = is(m, 4, "bn")
	        ? has(m, 3) ? " миллиарда " : counted(v, " миллиард ", " миллиарда ", " миллиардов ")
	        : has(m, 3) ? " миллиона " : counted(v, " миллион ", " миллиона ", " миллионов ");
	if (put_template(m, o, has(m, 3) ? "$2,$3" : "$2") < 0 || put(o, scale) < 0)
		return -1;
	return put(o, name);
}

/* "€ 2 500" → "2500 евро"; 1: the sign, 2: the number with spaces */
static int fix_money_groups(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[32];
	long v = case_number(m, 2, num, sizeof num);
	uint32_t c = m->s[m->start[1]];
	const char *name = c == U'£' ? counted(v, "фунт", "фунта", "фунтов")
	                   : c == U'€' ? "евро" : counted(v, "доллар", "доллара", "долларов");
	if (put(o, num) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	return put(o, name);
}

/* "274,5 K" after "температура"; 1: up to the number, 2: the number, 3: the decimals */
static int fix_kelvin_after(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[24];
	long v = case_number(m, 2, num, sizeof num);
	const char *noun = has(m, 3) ? "кельвина" : counted(v, "кельвин", "кельвина", "кельвинов");
	if (put_template(m, o, has(m, 3) ? "$1$2,$3 " : "$1$2 ") < 0 || put(o, noun) < 0)
		return -1;
	return 0;
}

/* "zvuki.ru": a Russian word in Latin letters is read as one, not letter by letter */
static int fix_translit_domain(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const struct {
		const char *lat, *cyr;
	} MAP[] = {
		{"shch", "щ"}, {"sch", "щ"}, {"zh", "ж"}, {"kh", "х"}, {"ch", "ч"}, {"sh", "ш"},
		{"ya", "я"}, {"yu", "ю"}, {"yo", "ё"}, {"ts", "ц"}, {"ck", "к"}, {"ph", "ф"},
		{"a", "а"}, {"b", "б"}, {"c", "к"}, {"d", "д"}, {"e", "е"}, {"f", "ф"}, {"g", "г"},
		{"h", "х"}, {"i", "и"}, {"j", "дж"}, {"k", "к"}, {"l", "л"}, {"m", "м"}, {"n", "н"},
		{"o", "о"}, {"p", "п"}, {"q", "к"}, {"r", "р"}, {"s", "с"}, {"t", "т"}, {"u", "у"},
		{"v", "в"}, {"w", "в"}, {"x", "кс"}, {"y", "и"}, {"z", "з"},
	};
	size_t n;
	const uint32_t *s = rn_group(m, 1, &n);
	uint32_t low[40];
	if (n >= 40)
		return keep(o, m);
	int vowel = 0;
	for (size_t i = 0; i < n; i++) {
		low[i] = s[i] | 0x20;
		vowel |= low[i] == 'a' || low[i] == 'e' || low[i] == 'i' || low[i] == 'o' ||
		         low[i] == 'u' || low[i] == 'y';
	}
	/* English words and brands, two of them written together too ("savetibet"), are read
	 * by the address stage */
	if (!vowel || rn_tech_word(low, n) || rn_lat_known(low, n))
		return keep(o, m);
	for (size_t k = 4; k + 4 <= n; k++)
		if (rn_lat_known(low, k) && rn_lat_known(low + k, n - k))
			return keep(o, m);
	/* "vhlru" cannot be said: four consonants in a row, "sh", "ch" and the like as one */
	for (size_t i = 0, run = 0; i < n; i++) {
		int v = low[i] == 'a' || low[i] == 'e' || low[i] == 'i' || low[i] == 'o' ||
		        low[i] == 'u' || low[i] == 'y';
		int h = i && low[i] == 'h' && (low[i - 1] == 's' || low[i - 1] == 'c' ||
		        low[i - 1] == 'z' || low[i - 1] == 'k' || low[i - 1] == 'p');
		run = v ? 0 : run + !h;
		if (run > 3)
			return keep(o, m);
	}
	for (size_t i = 0; i < n;) {
		size_t k = 0;
		for (; k < sizeof MAP / sizeof *MAP; k++) {
			size_t len = strlen(MAP[k].lat), j = 0;
			while (j < len && i + j < n && low[i + j] == (uint32_t)MAP[k].lat[j])
				j++;
			if (j == len) {
				if (put(o, MAP[k].cyr) < 0)
					return -1;
				i += len;
				break;
			}
		}
		if (k == sizeof MAP / sizeof *MAP)
			i++;
	}
	return put(o, " точка ру");
}

/* "Fe, Ni, Cu, Sn": the Latin names, as chemists read them */
static int fix_elements(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const struct {
		const char *sym, *name;
	} NAMES[] = {
		{"Fe", "феррум"}, {"Ni", "никель"}, {"Cu", "купрум"}, {"Sn", "станнум"},
		{"Zn", "цинк"}, {"Pb", "плюмбум"}, {"Ag", "аргентум"}, {"Au", "аурум"},
		{"Hg", "гидраргирум"}, {"Mn", "марганец"}, {"Cr", "хром"}, {"Co", "кобальт"},
		{"Ti", "титан"}, {"Al", "алюминий"}, {"Mg", "магний"}, {"Ca", "кальций"},
		{"Na", "натрий"}, {"Si", "силициум"}, {"Sb", "стибиум"}, {"As", "арсеникум"},
		{"Ba", "барий"}, {"Pt", "платина"}, {"Cl", "хлор"}, {"Br", "бром"},
		{"Li", "литий"},
	};
	for (size_t i = m->start[0]; i < m->end[0];) {
		if (!rn_is_ascii_alpha(m->s[i])) {
			if (rn_str_putc(o, m->s[i++]) < 0)
				return -1;
			continue;
		}
		for (size_t k = 0; k < sizeof NAMES / sizeof *NAMES; k++)
			if (m->s[i] == (uint32_t)NAMES[k].sym[0] &&
			    m->s[i + 1] == (uint32_t)NAMES[k].sym[1]) {
				if (put(o, NAMES[k].name) < 0)
					return -1;
				break;
			}
		i += 2;
	}
	return 0;
}

/* "5 Ф. Комолонг": an initial, unless the text is about capacitors; 1: the number */
static int fix_letter_f(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const ABOUT[] = {"онденсат", "мкость", "мкости", "арад"};
	for (size_t k = 0; k < sizeof ABOUT / sizeof *ABOUT; k++) {
		rn_str w = {0};
		if (rn_str_utf8(&w, ABOUT[k]) < 0)
			return -1;
		int found = 0;
		for (size_t i = 0; !found && i + w.n <= m->n; i++)
			found = !memcmp(m->s + i, w.s, w.n * 4);
		rn_str_free(&w);
		if (found)
			return keep(o, m);
	}
	return put_template(m, o, "$1 эф ");
}

#define NOT_WORD_BEFORE "(?<![\\p{L}\\p{N}])"
#define NOT_WORD_AFTER "(?![\\p{L}\\p{N}])"
#define YEAR "(?:1\\d|20)\\d\\d"
#define DASH "\\s?[—–-]\\s?"
#define ELEMENT "(?:Fe|Ni|Cu|Sn|Zn|Pb|Ag|Au|Hg|Mn|Cr|Co|Ti|Al|Mg|Ca|Na|Si|Sb|As|Ba|Pt|Cl|Br|Li)"
#define MONTH_ANY "(?i:январ[ьяюе]м?|феврал[ьяюе]м?|марта|марте|марту|март|апрел[ьяюе]м?|" \
	"ма[йяюе]|июн[ьяюе]м?|июл[ьяюе]м?|августа|августе|августу|август|сентябр[ьяюе]м?|" \
	"октябр[ьяюе]м?|ноябр[ьяюе]м?|декабр[ьяюе]м?)"
#define T(pattern, template) {pattern, fix_template, template}
#define BORN_HEAD "(?<![\\p{L}-])([Рр]од|[Уу]м)\\.[  ]?(?:в )?"
#define MONTH_GENITIVE "января|февраля|марта|апреля|мая|июня|июля|августа|сентября|" \
	"октября|ноября|декабря"

static const struct {
	const char *re;
	rn_repl_fn fn;
	const char *ctx;
} CASE_RULES[] = {
	/* codes, numbers, addresses */
	{"(?<![\\d.,])" YEAR "(?:," YEAR ")+(?![\\d]|[.,]\\d)", fix_year_commas, NULL},	/* #year */
	{"((?<![\\p{L}])(?i:масштаб|отношени|соотношени|пропорци)\\p{Ll}*[^.!?:\\n]{0,30}?:? ?)"
	 "(?<![\\d:,])(\\d{1,3}(?:,\\d+)?):(\\d{1,3}(?: \\d{3})+|\\d+(?:,\\d+)?)(?![\\d:]|,\\d)",
	 fix_ratio, NULL},	/* #fraction #number #case */
	{"№\\s?№", fix_template, "№"},	/* #symbol */
	T("№ ?(\\d{1,4}) (?=литер)", "номер {c:nm:1} "),	/* #code */
	T("(UTC|GMT) ?\\+(\\d{1,2}):(\\d\\d):(\\d\\d)(?![\\d:])",
	  "$1 плюс {c:nm:2} {w:2:час|часа|часов} {c:nf:3} {w:3:минута|минуты|минут} "
	  "{c:nf:4} {w:4:секунда|секунды|секунд}"),	/* #time */
	T("(UTC|GMT) ?[−–-](\\d{1,2}):(\\d\\d):(\\d\\d)(?![\\d:])",
	  "$1 минус {c:nm:2} {w:2:час|часа|часов} {c:nf:3} {w:3:минута|минуты|минут} "
	  "{c:nf:4} {w:4:секунда|секунды|секунд}"),	/* #time */
	{NOT_WORD_BEFORE "([A-Z])-(\\d{1,3})-([IVXL]+(?:\\s?,\\s?[IVXL]+)*)(?![\\p{L}\\p{N}-])",
	 fix_map_romans, NULL},	/* #roman #code */
	T(NOT_WORD_BEFORE "((?:Ан|Ил|Ту|Як|Су|МиГ|Ми|Ка|Бе)-)(\\d{1,4})-(\\d{1,4})([А-ЯЁ]{0,4})"
	  NOT_WORD_AFTER, "$1{c:nm:2} — {c:nm:3} {s:4}"),	/* #military #code */
	{"(?<![\\d.,])0(?: \\d{3}){2,}(?![\\d]|[.,]\\d)", fix_zero_groups, NULL},	/* #number */
	{"(?<![\\p{L}\\p{N}.,/_=-])(?:0\\d{7,}|[1-9]\\d{18,})(?![\\p{L}\\p{N}_]|[.,]\\d)",
	 fix_long_code, NULL},	/* #code #number */
	T("arXiv:\\s?(\\d{4})\\.(\\d{4,5})(?!\\d)", "arXiv {d:1} точка {d:2}"),	/* #ref #code */

	/* cases */
	T("(?<![\\p{L}])(на|в|по|На|В|По) ул\\. (\\d{1,3}) (?=лет(?![\\p{L}]))",
	  "$1 улице {c:gm:2} "),	/* #address #case */
	T("(?<![\\p{L}])(с|со|до|от|у|С|Со|До|От|У) ул\\. (\\d{1,3}) (?=лет(?![\\p{L}]))",
	  "$1 улицы {c:gm:2} "),	/* #address #case */
	T("(?<![\\p{L}])ул\\. (\\d{1,3}) (?=лет(?![\\p{L}]))", "улица {c:gm:1} "),	/* #address #case */
	T("((?:улиц|проспект|площад)\\p{Ll}* )(\\d{1,3}) (?=лет(?![\\p{L}]))", "$1{c:gm:2} "),	/* #address #case */
	T("((?i:финиширова|приш[ёе]?л|оказа|стал)\\p{Ll}*(?: лишь| только| всего| тогда| снова)? )"
	  "(\\d{1,3})-м" NOT_WORD_AFTER, "$1{o:im:2}"),	/* #sport #ordinal #case */
	T("(?<![\\d.,\\p{L}/—–-])(?<!\\d[  ])((?:\\d*[02-9])?[2-4]) (?=(?:километров|метров|сантиметров|"
	  "миллиметров|килограммов|часов|дней|лет|процентов|градусов|рублей|долларов|"
	  "месяцев|недель|минут|секунд|тонн|миль|гектаров)(?![\\p{L}]))", "{c:gm:1} "),	/* #unit #case */
	{"(?<![\\d.,\\p{L}/—–-])(?<!\\d[  ])([2-4]) суток(?![\\p{L}])", fix_days, NULL},	/* #time #case #number */
	T("((?i:всего|около|примерно|приблизительно|возрасте|течение|живут) )(\\d)[—–-](\\d) "
	  "(?=года(?![\\p{L}])(?! (?:обучения|службы|войны|жизни)))", "$1{c:nm:2} — {c:nm:3} "),	/* #range #case */
	T("((?i:состоял|насчитывал|проживал|числил|работал|участвовал)\\p{Ll}* )"
	  "((?:\\d*[02-9])?[03-9]|\\d*1\\d) (?=[а-яё]+(?:ев|ов|ей)(?![\\p{L}]))", "$1{c:nm:2} "),	/* #case */
	T("((?<![\\p{L}])(?:[Нн]а|[Вв]|[Оо]|[Пп]ри) )1000 (?=[а-яё]+[ая]х(?![\\p{L}]))",
	  "$1тысяче "),	/* #case */
	T("((?<![\\p{L}])[Вв]о? (?:(?:том|этом|самом)(?: же)? )?)(" YEAR ")-м" NOT_WORD_AFTER,
	  "$1{o:lm:2}"),	/* #year #ordinal #case */
	{"((?<![\\p{L}\\p{N}-])(?:\\d{1,3}-й|[IVXL]+)(?:(?:, | и |—|–)(?:\\d{1,3}-й|[IVXL]+))+) "
	 "(групп|степеней|династий|категорий|армий|дивизий|бригад)(?![\\p{L}])",
	 fix_ordinal_list, NULL},	/* #ordinal #roman #case */
	T("((?i:достига)\\p{Ll}* )1/(\\d{1,2})(?![\\d/])", "$1одной {o:gf:2}"),	/* #fraction #case */
	T("((?i:достига)\\p{Ll}*[^.!?\\n]{0,60}?)(?<![\\d/])1/(\\d{1,2})(?= длин)",
	  "$1одной {o:gf:2}"),	/* #fraction #case */
	{"((?<![\\p{L}])(?i:длиной|высотой|шириной|массой|весом|толщиной|глубиной|диаметром) )"
	 "(\\d{1,4}(?:,5)?)" DASH "(\\d{1,4}(?:,5)?) (мм|см|м|км|кг|т)(?![\\p{L}\\p{N}/²³])\\.?",
	 fix_from_to_size, NULL},	/* #range #unit #case */

	/* ordinals and roman numbers */
	T("((?:Хроник\\p{Ll}*|правлени[еяию]|царствовани[еяию]|сын|сына|дочь|дочери|жена|жены|брат|"
	  "брата|двор|двора|эпоха|эпохи) (?:короля )?(?:Альфонсо|Фернандо|Педро|Энрике|Дуарте) )"
	  "([IVXL]+)" NOT_WORD_AFTER, "$1{o:gm:2}"),	/* #roman #name #case */
	{"(?<![\\p{L}])((?:Никола|Александр|Пётр|Петр|Екатерин|Павел|Павл|Иван|Карл|Людовик|Генрих|"
	 "Фридрих|Георг|Эдуард|Вильгельм|Филипп)\\p{Ll}{0,3}) (\\d{1,2})(?=[.;:!?»\")]|,\\s[а-яё]|$)",
	 fix_ruler_digit, NULL},	/* #roman #name #case */
	T("((?<![\\p{L}])[А-ЯЁ][а-яё]{2,}-)([IVX]{1,4})(?![\\p{L}\\p{N}-])", "$1{c:nm:2}"),	/* #roman #name */
	T("((?i:век)\\p{Ll}*)-((?:1\\d|20)\\d0-(?:е|х)(?![\\p{L}]))", "$1 — $2"),	/* #century #year #symbol */
	T("(?<![\\p{L}])(?:Mark|Mk\\.?) ?([IVXL]+)a" NOT_WORD_AFTER, "марк {c:nm:1} а"),	/* #roman #code #military */
	T("(?<![\\p{L}])(?:Mark|Mk\\.?) ?([IVXL]+)b" NOT_WORD_AFTER, "марк {c:nm:1} бэ"),	/* #roman #code #military */
	T("(?<![\\p{L}])(?:Mark|Mk\\.?) ?([IVXL]+)" NOT_WORD_AFTER, "марк {c:nm:1}"),	/* #roman #code #military */
	{NOT_WORD_BEFORE "((?:[Вв]о?|[Кк]о?|[Сс]о?|[Дд]о) )?([IVX]{1,4}) тыс\\.(?![\\p{L}])",
	 fix_millennium, NULL},	/* #century #roman #case */
	T(NOT_WORD_BEFORE "([IVXL]+)(?= и (?:начала|конца|середины|первой половины|"
	  "второй половины) [IVXL]+ (?:веков|столетий|вв\\.))", "{o:gm:1}"),	/* #century #roman #case */
	{NOT_WORD_BEFORE "(I{1,3}|IV|[1-4]) (Рейх)(а|у|ом|е)?(?![\\p{L}])", fix_reich, NULL},	/* #roman #case */
	T("((?:Civilization|Fantasy|Diablo|Warcraft|Creed|Quake|Doom|Warhammer|Witcher|Souls) )"
	  "([IVXL]{1,5})" NOT_WORD_AFTER, "$1{c:nm:2}"),	/* #roman #name #latin */

	/* dates, years, times */
	T("((?<![\\p{L}])[Вв] )(\\d{3,4})/(\\d{3,4}) (?=год|гг\\.)", "$1{o:lm:2} — {o:lm:3} "),	/* #year #range #case */
	T("((?<![\\p{L}])[Вв]о? )(\\d{3,4}) (или|и|либо) (\\d{3,4}) (?=году|годах|гг?\\.)",
	  "$1{o:lm:2} $3 {o:lm:4} "),	/* #year #case */
	T("(?<![\\p{N}/.,])(" YEAR ")/(" YEAR ")(?= [—–-] \\d{1,2} место)",
	  "{o:nm:1} — {o:nm:2}"),	/* #year #sport */
	T("(?<![\\p{N}/.,])(" YEAR ")/(\\d\\d) (?=учебный(?![\\p{L}]))", "{o:nm:1} — {o:nm:2} "),	/* #year #range #case */
	T("(?<![\\p{N}/.,])(" YEAR ")/(\\d\\d) (?=учебном(?![\\p{L}]))", "{o:lm:1} — {o:lm:2} "),	/* #year #range #case */
	T("(?<![\\p{N}/.,])(" YEAR ")/(\\d\\d) (?=учебного(?![\\p{L}]))", "{o:gm:1} — {o:gm:2} "),	/* #year #range #case */
	T("(?<![\\p{N}\\p{L}])—(?=(?:1[5-9]|20)\\d\\d(?![\\d]|[.,]\\d))", "— "),	/* #symbol */
	T("(:\\s)—(?=\\d)", "$1— "),	/* #symbol */
	{BORN_HEAD "(?:(\\d{1,2})(?: ?[\\[(](\\d{1,2})[\\])])? (" MONTH_GENITIVE ")"
	 "( ?([\\[(])(\\d{1,2}) (" MONTH_GENITIVE ")(?: (" YEAR "))?([\\])]))?(?: (" YEAR "))?"
	 "|(0[1-9]|[12]\\d|3[01])\\.(0[1-9]|1[0-2])\\.(" YEAR ")"
	 "|(январ[ье]|феврал[ье]|марте?|апрел[ье]|ма[йе]|июн[ье]|июл[ье]|августе?|сентябр[ье]|"
	 "октябр[ье]|ноябр[ье]|декабр[ье]) (" YEAR ")"
	 "|(" YEAR "))(?![\\d-]|[.,:/]\\d)(?: ?(года|году|гг?\\.))?"
	 "(?! ?(?:год|км|м|см|мм|кг|шт|руб|чел|экз|тыс|млн)(?![\\p{L}])|\\s?[—–-]\\s?\\d)",
	 fix_born, NULL},	/* #date #name */
	T("((?:Press|Publishing|Publishers|Books), )(" YEAR ")(?=[.;)]|$)", "$1{o:nm:2} год"),	/* #year #ref */
	T("((?<![\\p{L}])[Вв] )(" YEAR ")" DASH "(" YEAR ")(?![\\d]|-\\p{L}| ?(?:гг?\\.|год))",
	  "$1{o:lm:2} — {o:lm:3}"),	/* #year #range #case */
	/* "28 мая [9 июня] 1806": the other calendar in square brackets */
	T("(\\d{1,2} " MONTH " )\\[(\\d{1,2} " MONTH ")\\](?= " YEAR "(?![\\p{L}\\p{N}]))", "$1($2)"),	/* #date */
	/* "16 [28] января 1893": the year of a double date gets its "года" as a plain one does */
	T("(\\d{1,2} )[\\[(](\\d{1,2})[\\])]( " MONTH " " YEAR ")(?![\\p{L}\\p{N}]| ?(?:год|г\\.|гг))",
	  "$1($2)$3 года"),	/* #date */
	T("(\\d{1,2} )\\[(\\d{1,2})\\](?= " MONTH " " YEAR "(?![\\p{L}\\p{N}]))", "$1($2)"),	/* #date */
	/* "СО РАН": the Siberian branch is spelt, not the preposition "со" */
	T("(?<![\\p{L}\\p{N}])СО(?= (?:РАН|РАМН|АМН|РАСХН|АН)(?![\\p{L}]))", "эс+о"),	/* #acronym */
	T("(?<![\\d.,])(\\d{1,2}) \\((\\d{1,2}) (" MONTH ")\\)", "{o:gn:1} ({o:gn:2} $3)"),	/* #date #case */
	T("(?<![\\p{L}\\p{N}])[cCсС] ((?:19|20)\\d\\d)(?=\\))", "с {o:gm:1}"),	/* #year #case */
	T("(?<![\\d.])((?:0[1-9]|[12]\\d|3[01])\\.(?:0[1-9]|1[0-2])\\.)([4-9]\\d)(?![\\d]|\\.\\d)",
	  "$119$2"),	/* #date */
	{"((?<![\\p{L}])(?:[Сс]|[Пп]о|[Дд]о|[Вв]) )(0[1-9]|1[0-2])\\.(" YEAR ")(?![\\d]|\\.\\d)",
	 fix_month_year, NULL},	/* #date #case */
	T("((?<![\\p{L}])[Нн]а )((?:19|20)\\d\\d)" DASH "((?:19|20)\\d\\d) (?:гг\\.|годы(?![\\p{L}]))",
	  "$1{o:nm:2} — {o:nm:3} годы{.}"),	/* #year #range #case */
	{"(?<![\\d./])(\\d\\d)/(\\d\\d)/(\\d\\d)(?![\\d/])", fix_short_date, NULL},	/* #date */
	{"(?<![\\p{L}])(январь|февраль|март|апрель|май|июнь|июль|август|сентябрь|октябрь|ноябрь|"
	 "декабрь|Январь|Февраль|Март|Апрель|Май|Июнь|Июль|Август|Сентябрь|Октябрь|Ноябрь|"
	 "Декабрь) (\\d{1,2}), (" YEAR ")(?!\\d)", fix_month_first, NULL},	/* #date #year */
	T("((?<![\\p{L}])(?<![\\d)\\]] )" MONTH_ANY " )(" YEAR ")(?![\\p{L}\\p{N}]|[.,:/]\\d|[—–]\\d|-|"
	  " ?(?:год|гг?(?![\\p{L}]))| (?:[а-яё]+(?:ов|ев)|человек|тысяч|раз|лет)(?![\\p{L}]))",
	  "$1{o:gm:2} года"),	/* #date #year */
	T("((?i:чемпион|призёр|победител)\\p{Ll}*(?: [\\p{L}]+){0,2} )(19\\d\\d|20\\d\\d)[—–-]"
	  "(\\d\\d)(?![\\p{N}\\p{L}]| гг?\\.| год)", "$1{o:gm:2} и {o:gm:3} годов{.}"),	/* #year #sport #range */
	{"^()(\\d\\d)\\.(\\d\\d)\\.(" YEAR ")(?=\\.?\\s*$)", fix_full_date, "dmy"},	/* #date */
	{"()(?<![\\d./])(" YEAR ")/(\\d\\d)/(\\d\\d)(?![\\d/])", fix_full_date, "ymd"},	/* #date */
	{"(?<![\\d.-])(" YEAR ")-(\\d\\d)-(\\d\\d)T(\\d\\d):(\\d\\d)(?::(\\d\\d)(?:\\.\\d+)?)?"
	 "(Z|[+−-]\\d\\d:?\\d\\d)?", fix_iso_time, NULL},	/* #date #time */
	{"(?<=\\()(1\\d\\d\\d)/(\\d\\d)([—–-](?:после |ок\\. |около )?)(1\\d\\d\\d)?",
	 fix_either_year, NULL},	/* #year */
	T("((?<![\\p{L}])[Вв]о? )(\\d0)[—–-](\\d0)(?:-[ех])? (?=годы|гг\\.)",
	  "$1{p:nm:2} — {p:nm:3} "),	/* #year #range #case */
	{"(\\d г\\. (?:до )?н\\. ?э\\. ?[—–-] ?)(\\d{1,4}) г\\.(?![\\p{L}])", fix_bc_range, NULL},	/* #year #range */
	{"(?<![\\d.,])(\\d{1,2}) ((?:янв|февр?|мар|апр|авг|сент?|окт|нояб?|дек)\\.)",
	 fix_short_month, NULL},	/* #date #abbr */
	T("((?:19|20)\\d\\d)" DASH "((?:19|20)\\d\\d), ((?:19|20)\\d\\d)" DASH "н\\. ?в\\.?"
	  "(?![\\p{L}])", "с {o:gm:1} по {o:nm:2} и с {o:gm:3} по настоящее время{.}"),	/* #year #range #case */
	T("(?<!января |февраля |марта |апреля |мая |июня |июля |августа |сентября |октября |"
	  "ноября |декабря )((?:19|20)\\d\\d)" DASH "н\\. ?в\\.?(?![\\p{L}])",
	  "с {o:gm:1} года по настоящее время{.}"),	/* #year #range #case #abbr */

	/* units and money */
	{"([£€$]) ?(\\d+)(?:[.,](\\d+))? ?(m|M|bn)" NOT_WORD_AFTER, fix_money_short, NULL},	/* #money */
	{"([£€$]) ?(\\d{1,3}(?:[  ]\\d{3})+)(?![\\d]|[.,]\\d| ?(?:тыс|млн|млрд))",
	 fix_money_groups, NULL},	/* #money #number */
	T("((?<![\\p{L}])[Вв] )([2-6]) ч\\.(?= \\((?:двух|тр[её]х|четыр[её]х|\\d)? ?част| [—–] "
	  "\\p{Lu}[\\p{Ll}.]+ ?:)", "$1{c:lf:2} частях"),	/* #ref #case #abbr */
	T("\\((\\d{1,3})[′’']\\)", "({o:nf:1} минута)"),	/* #time #sport */
	T("(\\d) ?[EЕ][−-](\\d{1,3})" NOT_WORD_AFTER, "$1 на десять в минус {o:lf:2}"),	/* #science #number */
	T("(\\d) ?[EЕ]\\+(\\d{1,3})" NOT_WORD_AFTER, "$1 на десять в {o:lf:2}"),	/* #science #number */
	T("(десять в (?:минус )?\\p{L}+ )а\\. ?е\\.", "$1астрономических единиц{.}"),	/* #science #unit */
	T("\\(а\\. ?е\\.\\)", "(астрономические единицы)"),	/* #science #unit */
	T("((?i:часть|участок|отрезок) )(\\d{1,4}) км(?![\\p{L}\\p{N}/²³])\\.?",
	  "$1{c:nm:2} {w:2:километр|километра|километров}{.}"),	/* #unit #case */
	T("((?i:эстафет)\\p{Ll}*(?: на| в)? )(\\d) ?[xхX×] ?(\\d{2,4})(?!\\d| ?м(?![\\p{L}]))",
	  "$1{c:nm:2} по {c:nm:3}"),	/* #sport #symbol */
	T("((?:млн|млрд|тыс\\.) )0+([1-9]\\d*)(?= ?(?:тыс|руб))", "$1$2"),	/* #number */
	{"((?i:температур)\\p{Ll}*[^.!?\\n]{0,40}?)(?<![\\d.,])(\\d+)(?:[.,](\\d+))? ?[KК]"
	 NOT_WORD_AFTER, fix_kelvin_after, NULL},	/* #science #unit */
	T("(\\d*[2-4]) ?°\\s?[CС](?= в )", "$1 градуса Цельсия"),	/* #unit #case */
	T("(\\d) ?°\\s?[CС](?= в )", "$1 градусов Цельсия"),	/* #unit #case */
	T("((?i:осадк)\\p{Ll}* )(\\d+)" DASH "(\\d+) мм\\.?",
	  "$1{c:nm:2} — {c:nm:3} {w:3:миллиметр|миллиметра|миллиметров}"),	/* #range #unit #case */
	{"((?<![\\d.,])(\\d+)(?:[.,](\\d+))? ?)(ккал|кал|кДж|МДж|Дж|кВт|Вт|мг|кг|г|т|человек|чел\\.)"
	 " ?/ ?((?:с|к)?м[²³23]|моль)(?![\\p{L}\\p{N}])", fix_per_unit, NULL},	/* #unit #abbr #supsub */
	T("(, )кг ?/ ?см[²2](?![\\p{L}\\p{N}])", "$1килограммы на квадратный сантиметр"),	/* #unit #supsub */
	T("(, )км/ч(?![\\p{L}\\p{N}])", "$1километров в час"),	/* #unit */

	/* abbreviations */
	T("(\\d{1,7}) экз\\.", "$1 {w:1:экземпляр|экземпляра|экземпляров}{.}"),	/* #abbr #case */
	T("(?<![\\d.,/])(\\d{1,4}) стр\\.(?! ?\\d)", "$1 {w:1:страница|страницы|страниц}{.}"),	/* #abbr #case #ref */
	T(NOT_WORD_BEFORE "([A-Z]) ?\\(([a-z])\\)", "{m:1} ({m:2})"),	/* #latin #symbol */
	T("((?<![\\p{L}])(?i:см)\\. )([A-Z])(?= ?[,;)]| ?\\.(?! ?\\d))", "$1{m:2}"),	/* #ref #latin */
	T("((?i:" ADDR ")[^;.\\n]{0,40}?(?:, | )\\d{1,4}) ?[АA](?=[.,;)»]|$)", "$1 а"),	/* #address */
	T("((?i:" ADDR ")[^;.\\n]{0,40}?(?:, | )\\d{1,4}) ?C(?=[.,;)»]|$)", "$1 цэ"),	/* #address */
	T(NOT_WORD_BEFORE "([IVX]{1,4}) ([A-ZА-Я])(\\d{1,2})" NOT_WORD_AFTER,
	  "{c:nm:1} {m:2} {c:nm:3}"),	/* #roman #code */
	T("(?<![\\p{L}\\p{N}.,])(\\d{1,2})([ab])" DASH "(\\d{1,2})([ab])" NOT_WORD_AFTER,
	  "{c:nm:1} {m:2} — {c:nm:3} {m:4}"),	/* #code #range */
	T(NOT_WORD_BEFORE "DES(?![\\p{L}\\p{N}-])", "ди и эс"),	/* #tech #acronym #latin */
	T(NOT_WORD_BEFORE "AES(?![\\p{L}\\p{N}-])", "эй и эс"),	/* #tech #acronym #latin */
	T(NOT_WORD_BEFORE "RSA(?![\\p{L}\\p{N}-])", "ар эс эй"),	/* #tech #acronym #latin */
	T("(?<![А-ЯЁ]\\. )([А-ЯЁ][а-яё]+, )([А-ЯЁ])\\. (Р)\\.", "$1{s:2} {s:3}."),	/* #name */
	/* "Белоцерковская Г. Независимый…": the initial closes the name */
	T("((?<![\\p{L}])[А-ЯЁ][а-яё]+(?:-[А-ЯЁ][а-яё]+)?"
	  "(?:ов|ев|ёв|ин|ын|ий|ая|ко|ук|юк|ич|ан|ян|дзе|швили) )Г\\. (?=[А-ЯЁ][а-яё])", "$1гэ. "),	/* #name #abbr */
	T("(?<![\\p{L}\\p{N}.])(?<!\\d )(?<![А-ЯЁ]\\. )Г\\. (?=[А-ЯЁ][а-яё])", "гэ "),	/* #name #abbr */
	T("(^|[.!?] )[Аа]/к(?![\\p{L}])", "$1авиакомпания"),	/* #abbr #case */
	T("(?<![\\p{L}])а/к(?![\\p{L}])", "авиакомпании"),	/* #abbr #case */
	T("((?<![\\p{L}])(?i:в|из|при|на|к|по) )в/ч(?![\\p{L}])", "$1войсковой части"),	/* #abbr #case */
	T("(?<![\\p{L}])в/ч(?![\\p{L}])", "войсковая часть"),	/* #abbr #case */
	T("/н\\. ?д\\.", ", нет данных{.}"),	/* #abbr */
	T("(№ ?\\d+)сс(?![\\p{L}])", "$1 эс эс"),	/* #code */
	T("((?<![\\p{L}])[Лл]\\.[^\\n]{0,40}?\\d) ?об\\.(?![\\p{L}])", "$1 оборот{.}"),	/* #ref #abbr */
	T("(?<![\\p{L}])ОКБ-(\\d{1,4})" NOT_WORD_AFTER, "о ка бэ {c:nm:1}"),	/* #acronym #military */
	T("(?<![\\p{L}])ОКБ(?![\\p{L}])", "о ка бэ"),	/* #acronym #military */
	T("(?<![\\p{L}])СКБ-(\\d{1,4})" NOT_WORD_AFTER, "эс ка бэ {c:nm:1}"),	/* #acronym #military */
	T("(?<![\\p{L}])СКБ(?![\\p{L}])", "эс ка бэ"),	/* #acronym #military */
	T("(?<![\\p{L}])БАМ(а|у|ом|е)?(?![\\p{L}])", "Бам$1"),	/* #acronym #geo */
	{"(\\d{1,2}) кв\\. (раунд|заезд|этап|тур)(а|у|ом|е)?(?![\\p{L}])", fix_qualifying, NULL},	/* #sport #abbr */
	T("(?<![\\p{L}])ГН(?![\\p{L}])", "гэ эн"),	/* #acronym */
	{"(?<![\\p{L}])p\\. ?([ivxl]+)(?![\\p{L}\\p{N}])", fix_template, "страница {c:nm:1}{.}"},	/* #ref #roman #latin */
	T("(?<![\\p{L}])НУМ(?![\\p{L}])", "над уровнем моря"),	/* #geo #abbr */
	T("(?<![\\p{L}])естеств\\. фак\\.", "естественного факультета{.}"),	/* #abbr */

	/* Latin letters */
	T("(?<![\\p{L}\\p{N}@./_-])([А-ЯЁа-яё]{2,})\\.(?:ru|RU)(?![\\p{L}\\p{N}/_])",
	  "$1 точка ру"),	/* #tech */
	{"(?<![\\p{L}\\p{N}@./_-])([A-Z]?[a-z]{3,})\\.ru(?![\\p{L}\\p{N}/_]|\\.\\p{L})",
	 fix_translit_domain, NULL},	/* #tech */
	T("(?<![\\p{L}])(?:Liga|Лига) MX(?![\\p{L}])", "Лига эм экс"),	/* #sport #latin */
	T(NOT_WORD_BEFORE "(\\d)X(?=-\\p{L})", "{c:nm:1} икс"),	/* #latin #code */
	{NOT_WORD_BEFORE ELEMENT "(?:, " ELEMENT ")+" NOT_WORD_AFTER, fix_elements, NULL},	/* #chem */
	T(NOT_WORD_BEFORE "C#" NOT_WORD_AFTER, "си шарп"),	/* #tech #latin */
	T(NOT_WORD_BEFORE "F#" NOT_WORD_AFTER, "эф шарп"),	/* #tech #latin */
	T("(?<![\\p{L}])BAFTA(?![\\p{L}])", "бафта"),	/* #latin #acronym */
	T("(?<![\\p{L}])ERTFLIX(?![\\p{L}])", "эртфликс"),	/* #latin #acronym */
	T("((?:ИАТА|IATA|ИКАО|ICAO)(?: код)?:? )([A-Z]{3,4})" NOT_WORD_AFTER, "$1{s:2}"),	/* #code #latin #geo */

	{"(\\d{1,3}) Ф\\. (?=[А-ЯЁ][а-яё]{2,})", fix_letter_f, NULL},	/* #name */

	/* other */
	T("(\\d[—–-]\\d,? )\\[(\\d{1,2})[—–-](\\d{1,2})\\]", "$1$2-$3"),	/* #sport #symbol */
	T(NOT_WORD_BEFORE "([IVX]{1,3}|\\d)\\*(?= категори)", "{c:nm:1} со звёздочкой"),	/* #roman */
	T("(?<![^ \\n])[¹²³⁰⁴⁵⁶⁷⁸⁹]{1,3} (?=\\p{L})", ""),	/* #ref #symbol #supsub */
};

#define NCASES (sizeof CASE_RULES / sizeof *CASE_RULES)
