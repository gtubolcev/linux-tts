/* SPDX-License-Identifier: GPL-3.0-or-later */
/* rn-fixes-checked: R90, RN_FIX_CHECKED: chemical formulas and readings found by later
 * checks against other normalizers' test sets. Included by rn-fixes-wiki.h. */

/* ---- chemical formulas and ions: "C2H5OH", "Ca(OH)2", "SO4²⁻" ---- */

/* the name said inside a formula; ion: the name of a lone ion where it differs */
static const struct element {
	const char *sym, *name, *ion;
} ELEMENTS[] = {
	{"H", "аш", NULL},        {"He", "гелий", NULL},     {"Li", "литий", NULL},
	{"Be", "бериллий", NULL}, {"B", "бэ", NULL},         {"C", "цэ", NULL},
	{"N", "эн", NULL},        {"O", "о", NULL},          {"F", "эф", NULL},
	{"Ne", "неон", NULL},     {"Na", "натрий", NULL},    {"Mg", "магний", NULL},
	{"Al", "алюминий", NULL}, {"Si", "силициум", "кремний"}, {"P", "пэ", NULL},
	{"S", "эс", NULL},        {"Cl", "хлор", NULL},      {"Ar", "аргон", NULL},
	{"K", "калий", NULL},     {"Ca", "кальций", NULL},   {"Sc", "скандий", NULL},
	{"Ti", "титан", NULL},    {"V", "ванадий", NULL},    {"Cr", "хром", NULL},
	{"Mn", "марганец", NULL}, {"Fe", "феррум", "железо"}, {"Co", "кобальт", NULL},
	{"Ni", "никель", NULL},   {"Cu", "купрум", "медь"},  {"Zn", "цинк", NULL},
	{"Ga", "галлий", NULL},   {"Ge", "германий", NULL},  {"As", "арсеникум", "мышьяк"},
	{"Se", "селен", NULL},    {"Br", "бром", NULL},      {"Kr", "криптон", NULL},
	{"Rb", "рубидий", NULL},  {"Sr", "стронций", NULL},  {"Y", "иттрий", NULL},
	{"Zr", "цирконий", NULL}, {"Mo", "молибден", NULL},  {"Ru", "рутений", NULL},
	{"Rh", "родий", NULL},    {"Pd", "палладий", NULL},  {"Ag", "аргентум", "серебро"},
	{"Cd", "кадмий", NULL},   {"In", "индий", NULL},     {"Sn", "станнум", "олово"},
	{"Sb", "стибиум", "сурьма"}, {"Te", "теллур", NULL}, {"I", "йод", NULL},
	{"Xe", "ксенон", NULL},   {"Cs", "цезий", NULL},     {"Ba", "барий", NULL},
	{"La", "лантан", NULL},   {"Ce", "церий", NULL},     {"Nd", "неодим", NULL},
	{"W", "вольфрам", NULL},  {"Re", "рений", NULL},     {"Os", "осмий", NULL},
	{"Ir", "иридий", NULL},   {"Pt", "платина", NULL},   {"Au", "аурум", "золото"},
	{"Hg", "гидраргирум", "ртуть"}, {"Tl", "таллий", NULL}, {"Pb", "плюмбум", "свинец"},
	{"Bi", "висмут", NULL},   {"Po", "полоний", NULL},   {"Rn", "радон", NULL},
	{"Ra", "радий", NULL},    {"Th", "торий", NULL},     {"U", "уран", NULL},
	{"Pu", "плутоний", NULL}, {"Am", "америций", NULL},
};
#define NELEMENTS (int)(sizeof ELEMENTS / sizeof *ELEMENTS)

static int sub_digit(uint32_t c)
{
	return c >= 0x2080 && c <= 0x2089 ? (int)(c - 0x2080) : -1;
}

static int sup_digit(uint32_t c)
{
	static const uint32_t D[10] = {0x2070, 0xB9, 0xB2, 0xB3, 0x2074,
	                               0x2075, 0x2076, 0x2077, 0x2078, 0x2079};
	for (int i = 0; i < 10; i++)
		if (c == D[i])
			return i;
	return -1;
}

static int sym_is(const uint32_t *s, size_t n, const char *a)
{
	size_t i = 0;
	while (i < n && a[i] && s[i] == (unsigned char)a[i])
		i++;
	return i == n && !a[i];
}

/* space-separated ASCII list */
static int in_list(const uint32_t *s, size_t n, const char *list)
{
	while (*list) {
		size_t k = strcspn(list, " ");
		size_t i = 0;
		while (i < n && i < k && s[i] == (unsigned char)list[i])
			i++;
		if (i == n && i == k)
			return 1;
		list += k + (list[k] == ' ');
	}
	return 0;
}

/* the element at s[*i], or -1; a lower-case letter belongs to the symbol */
static int element_at(const uint32_t *s, size_t n, size_t *i)
{
	if (*i >= n || s[*i] < 'A' || s[*i] > 'Z')
		return -1;
	size_t len = *i + 1 < n && s[*i + 1] >= 'a' && s[*i + 1] <= 'z' ? 2 : 1;
	for (int e = 0; e < NELEMENTS; e++)
		if (sym_is(s + *i, len, ELEMENTS[e].sym)) {
			*i += len;
			return e;
		}
	return -1;
}

/* a count after an element or a group: 0 none, -1 not a count */
static int count_at(const uint32_t *s, size_t n, size_t *i, int *sub)
{
	int v = 0, k = 0;
	for (; *i < n; (*i)++, k++) {
		int d = sub_digit(s[*i]);
		if (d >= 0)
			*sub = 1;
		else if (s[*i] >= '0' && s[*i] <= '9')
			d = (int)(s[*i] - '0');
		else
			break;
		if (k == 3 || (!k && !d))
			return -1;
		v = v * 10 + d;
	}
	return v;
}

/* a segment between two bonds: what is in it */
struct formula {
	int atoms, sub, middle, grouped, first, last, before_last, last_count;
	uint64_t kinds[2];
	int organic; /* H, C, N, O or S is there */
};

static int formula_kinds(const struct formula *f)
{
	int k = 0;
	for (int e = 0; e < NELEMENTS; e++)
		k += (int)(f->kinds[e / 64] >> (e % 64) & 1);
	return k;
}

static int group_word(rn_str *o, int k)
{
	if (k == 2)
		return put(o, " дважды");
	if (k == 3)
		return put(o, " трижды");
	if (k == 4)
		return put(o, " четырежды");
	return rn_str_putc(o, ' ') < 0 || cardv(o, k, N2W_NOMN, N2W_MASC) < 0 ? -1 : put(o, " раз");
}

/* elements and groups from s[*i] until the segment ends or a group closes;
 * o == NULL: only look. 0: not a formula, -1: no memory, 1: read */
static int formula_units(const uint32_t *s, size_t n, size_t *i, struct formula *f,
                         rn_str *o, int depth)
{
	int pending = 0, any = 0;
	while (*i < n && s[*i] != ')') {
		if (any && o && rn_str_putc(o, ' ') < 0)
			return -1;
		if (s[*i] == '(') {
			if (depth > 2)
				return 0;
			size_t open = (*i)++, close = open;
			for (int d = 0; close < n; close++) {
				d += s[close] == '(' ? 1 : s[close] == ')' ? -1 : 0;
				if (!d)
					break;
			}
			if (close >= n)
				return 0;
			size_t after = close + 1;
			int sub = 0, k = count_at(s, n, &after, &sub);
			if (k < 0)
				return 0;
			if (o && !k && rn_str_putc(o, '(') < 0)
				return -1;
			int r = formula_units(s, n, i, f, o, depth + 1);
			if (r != 1 || *i != close)
				return r < 0 ? r : 0;
			*i = after;
			f->sub |= sub;
			f->grouped |= k > 1;
			f->last_count = 0;
			if (o && (k > 1 ? group_word(o, k) : !k ? rn_str_putc(o, ')') : 0) < 0)
				return -1;
			pending = 0;
		} else {
			int e = element_at(s, n, i);
			if (e < 0)
				return 0;
			if (pending)
				f->middle = 1;
			int k = count_at(s, n, i, &f->sub);
			if (k < 0)
				return 0;
			if (!f->atoms)
				f->first = e;
			f->before_last = f->atoms ? f->last : -1;
			f->last = e;
			f->last_count = k;
			f->atoms++;
			f->kinds[e / 64] |= 1ull << (e % 64);
			const char *y = ELEMENTS[e].sym;
			if (!y[1] && strchr("HCNOS", y[0]))
				f->organic = 1;
			pending = k > 0;
			if (o && (put(o, ELEMENTS[e].name) < 0 ||
			          (k && (rn_str_putc(o, ' ') < 0 || cardv(o, k, N2W_NOMN, N2W_MASC) < 0))))
				return -1;
		}
		any = 1;
	}
	return any;
}

/* is the segment s[0..n) a formula by itself, or only a part one may meet in a chain */
static int formula_segment_sure(const uint32_t *s, size_t n, const struct formula *f)
{
	/* spelt like a formula, but something else */
	if (in_list(s, n, "W3C I2C I3C U2F F2P B2C C2B P2B B2P B2B P2P C3PO"))
		return 0;
	if (in_list(s, n, "NaCl NaOH KOH HCl KCl CaO MgO NaF KBr NaBr HBr LiOH NaH ZnO FeO CuO"))
		return 1;
	if (f->sub)
		return 1;
	const char *a = ELEMENTS[f->first].sym;
	int kinds = formula_kinds(f);
	if (f->atoms == 1) /* "O2", "H2"; "C4" and "H225" are something else */
		return (!strcmp(a, "O") && (f->last_count == 2 || f->last_count == 3)) ||
		       ((!strcmp(a, "H") || !strcmp(a, "N") || !strcmp(a, "Cl")) && f->last_count == 2);
	if (kinds < 2)
		return 0;
	if (f->grouped || (f->middle && f->organic))
		return 1;
	if (f->last_count < 2 || f->last_count > 12)
		return 0;
	const char *z = ELEMENTS[f->last].sym;
	if (!strcmp(z, "O") || !strcmp(z, "F") || !strcmp(z, "Cl"))
		return 1;
	/* "NH3", "CH4", "SiH4"; not "CoH2" */
	return !strcmp(z, "H") && f->before_last >= 0 &&
	       strstr(" N C P Si As B ", ELEMENTS[f->before_last].sym) != NULL;
}

static int bond(uint32_t c)
{
	return c == '-' || c == 0x2014 || c == 0x2013 || c == '=' || c == 0x2261;
}

static int hydrate_dot(uint32_t c)
{
	return c == 0xB7 || c == 0x2022 || c == 0x22C5;
}

static int fix_formula(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	const uint32_t *s = m->s + m->start[0];
	size_t n = m->end[0] - m->start[0], lead = 0;
	/* brackets of the text around the formula stay as they are */
	int open = 0;
	for (size_t i = 0; i < n; i++)
		open += s[i] == '(' ? 1 : s[i] == ')' ? -1 : 0;
	while (open > 0 && lead < n && s[lead] == '(') {
		lead++;
		open--;
	}
	size_t end = n;
	while (open < 0 && end > lead && s[end - 1] == ')') {
		end--;
		open++;
	}
	if (open)
		return keep(o, m);
	/* the charge: "Ca²⁺", "SO4²⁻", "Na+", "NO3−" */
	size_t body = end;
	int sign = 0, charge = 0, sup = 0;
	if (body > lead && (s[body - 1] == 0x207A || s[body - 1] == '+'))
		sign = 1;
	else if (body > lead && (s[body - 1] == 0x207B || s[body - 1] == 0x2212))
		sign = -1;
	if (sign) {
		sup = s[body - 1] == 0x207A || s[body - 1] == 0x207B;
		body--;
		if (sup)
			for (int mul = 1; body > lead && sup_digit(s[body - 1]) >= 0 && mul <= 10; mul *= 10)
				charge += mul * sup_digit(s[--body]);
	}
	if (body <= lead)
		return keep(o, m);

	rn_str out = {0};
	int sure = 0, segments = 0, r = rn_str_put(&out, s, lead);
	struct formula only = {0};
	for (size_t p = lead; !r && p < body;) {
		size_t q = p;
		while (q < body && !bond(s[q]) && !hydrate_dot(s[q]))
			q++;
		size_t i = p;
		int coefficient = 0;
		/* "2H2O", "CuSO4·5H2O" */
		if (p == lead || hydrate_dot(s[p - 1]))
			for (; i < q && i - p < 2 && s[i] >= '0' && s[i] <= '9'; i++)
				coefficient = coefficient * 10 + (int)(s[i] - '0');
		struct formula f = {0};
		size_t j = 0;
		int a = formula_units(s + i, q - i, &j, &f, NULL, 0);
		if (a != 1 || j != q - i) {
			rn_str_free(&out);
			return a < 0 ? -1 : keep(o, m);
		}
		if (coefficient &&
		    (cardv(&out, coefficient, N2W_NOMN, N2W_MASC) < 0 || rn_str_putc(&out, ' ') < 0))
			r = -1;
		j = 0;
		struct formula again = {0};
		if (!r && formula_units(s + i, q - i, &j, &again, &out, 0) < 0)
			r = -1;
		sure |= formula_segment_sure(s + i, q - i, &f);
		only = f;
		segments++;
		p = q;
		if (p < body) {
			if (!r && put(&out, hydrate_dot(s[p]) ? " на " : " ") < 0)
				r = -1;
			p++;
		}
	}
	if (r) {
		rn_str_free(&out);
		return -1;
	}
	if (sign) {
		const struct element *e = only.atoms == 1 && segments == 1 ? &ELEMENTS[only.first] : NULL;
		int metal = e && strstr(" Na K Ca Mg Fe Cu Zn Al Li Ba Ag Mn Cl Br H ",
		                        e->sym) != NULL && (e->sym[1] || e->sym[0] == 'K' ||
		                                             e->sym[0] == 'H');
		if (sup) {
			sure = 1;
		} else if (metal && !(e->sym[0] == 'H' && only.last_count) &&
		           !(e->sym[0] == 'K' && only.last_count > 1) && only.last_count <= 4) {
			/* "Fe3+": the digit is the charge */
			sure = 1;
			charge = only.last_count;
		} else {
			/* "NH4+", "NO3−", "OH−" */
			sure = sure || in_list(s + lead, body - lead, "OH CN");
			metal = 0;
		}
		if (e && sure && (sup || metal)) {
			rn_str_free(&out);
			out = (rn_str){0};
			if (rn_str_put(&out, s, lead) < 0 || put(&out, e->ion ? e->ion : e->name) < 0 ||
			    (sup && only.last_count &&
			     (rn_str_putc(&out, ' ') < 0 ||
			      cardv(&out, only.last_count, N2W_NOMN, N2W_MASC) < 0))) {
				rn_str_free(&out);
				return -1;
			}
		}
		if (sure &&
		    ((charge > 1 && (rn_str_putc(&out, ' ') < 0 ||
		                     cardv(&out, charge, N2W_NOMN, N2W_MASC) < 0)) ||
		     put(&out, sign > 0 ? " плюс" : " минус") < 0)) {
			rn_str_free(&out);
			return -1;
		}
	}
	/* "HCl, HBr, HI": the English "HI" only beside the other acids */
	if (!sure && body - lead == 2 && s[lead] == 'H' && s[lead + 1] == 'I' &&
	    (nearby(m, 40, 40, "hbr") || nearby(m, 40, 40, "hcl")))
		sure = 1;
	if (!sure)
		r = keep(o, m);
	else if (rn_str_put(&out, s + end, n - end) < 0)
		r = -1;
	else
		r = rn_str_put(o, out.s, out.n);
	rn_str_free(&out);
	return r;
}

/* the reading is hidden from the passes that follow: they take "о" before a number for the
 * preposition and change "=" or "-" */
static const struct rule FORMULA_RULES90[] = {
	{"(?<![\\p{L}\\p{N}_/\\\\.=+@#$&-])(?:\\d{1,2}(?=[A-Z(]))?[A-Z(]"
	 "(?:[A-Za-z0-9₀-₉()]|[—–=≡-](?=[A-Z(])|[·•⋅](?=\\d{0,2}[A-Z(]))*"
	 "(?:[⁰¹²³⁴⁵⁶⁷⁸⁹]{0,2}[⁺⁻]|[+−](?![\\p{L}\\p{N}]))?(?![\\p{L}\\p{N}_])",
	 fix_formula, NULL},	/* #formula #chem #supsub */
};

static rn_re FORMULA_RE;
static int formula_failed;
static pthread_once_t formula_once = PTHREAD_ONCE_INIT;

static void formula_compile(void)
{
	char err[200];
	formula_failed = rn_re_compile_ucp(&FORMULA_RE, FORMULA_RULES90[0].re, err, sizeof err) < 0;
}

static int hide_formula(const rn_match *m, rn_str *o, void *ctx)
{
	rn_str t = {0};
	size_t n = m->end[0] - m->start[0];
	long p = 0;
	if (FORMULA_RULES90[0].fn(m, &t, NULL) < 0) {
		rn_str_free(&t);
		return -1;
	}
	if (t.n != n || memcmp(t.s, m->s + m->start[0], n * sizeof *t.s))
		p = rn_ph_alloc(ctx, t.s, t.n);
	rn_str_free(&t);
	if (p < 0)
		return -1;
	return p ? rn_str_putc(o, (uint32_t)p) : keep(o, m);
}

int rn_protect_formulas(const rn_str *in, rn_str *out, rn_ph *ph)
{
	pthread_once(&formula_once, formula_compile);
	if (formula_failed || rn_ph_init(ph, RN_PH_FORMULAS, in->s, in->n) < 0)
		return -1;
	return rn_sub(&FORMULA_RE, in->s, in->n, hide_formula, ph, 0, out) < 0 ? -1 : 0;
}

/* ---- other readings ---- */

/* "1ˢᵗ место": the ordinal in the form of the noun after it */
static int fix_sup_ordinal(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long v = number(m, 1, num, sizeof num);
	struct agree a = {N2W_NOMN, N2W_MASC, 0, 0};
	struct word w;
	int prep = word_before(m, m->start[0], &w) ? prep_cases(&w) : 0;
	size_t p = m->end[0];
	while (p < m->n && m->s[p] == ' ')
		p++;
	if (p < m->n && cyr(m->s[p]))
		noun_after(m, m->end[0], prep, 0, &a);
	return ordv(o, v, a.c, a.gender, a.plural);
}

/* "2 р/сут", "1–2 р/д": times a day, not roubles; 1: the range's start, 2, 3: what */
static int fix_times_a_day(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	if (has(m, 1)) {
		long a = number(m, 1, num, sizeof num);
		if (cardv(o, a, N2W_NOMN, N2W_MASC) < 0 || put(o, "—") < 0)
			return -1;
	}
	long v = number(m, 2, num, sizeof num);
	if (cardv(o, v, N2W_NOMN, N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, counted(v, "раз", "раза", "раз")) < 0 ||
	    put(o, is(m, 3, "сут") ? " в сутки" : " в день") < 0)
		return -1;
	return m->s[m->end[0] - 1] == '.' && ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "график 6/1", "этаж 6/14": the numbers are spelled here, or the words around would decline
 * them; 1: what is before, 2, 3: the numbers; ctx: the word between */
static int fix_pair(const rn_match *m, rn_str *o, void *ctx)
{
	char num[16];
	long a = number(m, 2, num, sizeof num);
	if (gput(o, m, 1) < 0 || cardv(o, a, N2W_NOMN, N2W_MASC) < 0 || rn_str_putc(o, ' ') < 0 ||
	    put(o, ctx) < 0 || rn_str_putc(o, ' ') < 0)
		return -1;
	long b = number(m, 3, num, sizeof num);
	return cardv(o, b, strcmp(ctx, "из") ? N2W_NOMN : N2W_GENT, N2W_MASC);
}

/* "5 См/м", "5 МОм": the units keep their case apart; 1: number, 2: unit, 3: per */
static int fix_siemens(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const struct {
		const char *u, *one, *few;
	} U[] = {
		{"См", "сименс", "сименса"},         {"мСм", "миллисименс", "миллисименса"},
		{"мкСм", "микросименс", "микросименса"}, {"МОм", "мегаом", "мегаома"},
		{"мОм", "миллиом", "миллиома"},       {"МА", "мегаампер", "мегаампера"},
	};
	char num[16];
	long v = number(m, 1, num, sizeof num);
	size_t n;
	const uint32_t *d = rn_group(m, 1, &n);
	int decimal = 0;
	for (size_t i = 0; i < n; i++)
		decimal |= d[i] == ',' || d[i] == '.';
	for (size_t i = 0; i < sizeof U / sizeof *U; i++) {
		if (!is(m, 2, U[i].u))
			continue;
		if (gput(o, m, 1) < 0 || rn_str_putc(o, ' ') < 0 ||
		    put(o, decimal ? U[i].few : counted(v, U[i].one, U[i].few, U[i].one)) < 0)
			return -1;
		if (has(m, 3) && put(o, is(m, 3, "м") ? " на метр" : " на сантиметр") < 0)
			return -1;
		return 0;
	}
	return keep(o, m);
}

/* "М.: Наука, 2007", "— Л., 1985": the place of an imprint */
static int fix_imprint(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	size_t p = m->start[0];
	while (p && (m->s[p - 1] == ' ' || m->s[p - 1] == 0xA0))
		p--;
	if (p) {
		uint32_t c = m->s[p - 1];
		if (c == '.') {
			/* after a title, not after an initial */
			size_t q = --p;
			while (q && (rn_py_isalpha(m->s[q - 1]) || rn_py_isdecimal(m->s[q - 1])))
				q--;
			if (p - q < 3)
				return keep(o, m);
		} else if (c != '\n' && c != 0x2014 && c != 0x2013 && c != ';' && c != '/') {
			return keep(o, m);
		}
	}
	return put(o, is(m, 1, "М") ? "Москва" : is(m, 1, "Л") ? "Ленинград" : "Киев");
}

/* "в 5 в. до н. э.": the century is a Roman number for the passes after this one */
static int fix_century_digits(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	static const char *const T[4] = {"", "X", "XX", "XXX"};
	static const char *const U[10] = {"",  "I",  "II",  "III",  "IV",
	                                  "V", "VI", "VII", "VIII", "IX"};
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (v < 1 || v > 39)
		return keep(o, m);
	return put(o, T[v / 10]) < 0 ? -1 : put(o, U[v % 10]);
}

/* "в 2024/25 сезоне"; 1: before, 2: the year, 3: the next one */
static int fix_season_in(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	char num[16];
	long a = number(m, 2, num, sizeof num), b = number(m, 3, num, sizeof num);
	if ((a + 1) % 100 != b)
		return keep(o, m);
	if (gput(o, m, 1) < 0 || ordv(o, a, N2W_LOCT, N2W_MASC, 0) < 0 || put(o, " — ") < 0)
		return -1;
	return ordv(o, a + 1, N2W_LOCT, N2W_MASC, 0);
}

/* "на ж/д", "по ж/д": no noun to agree with */
static int fix_railway(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	struct word w;
	const char *out = "железная дорога";
	if (word_before(m, m->start[0], &w)) {
		if (word_is(&w, " на в во о об при по к ко "))
			out = "железной дороге";
		else if (word_is(&w, " с со от из до у без для возле около вдоль "))
			out = "железной дороги";
	}
	size_t at = o->n;
	if (put(o, out) < 0)
		return -1;
	if (rn_py_isupper(m->s[m->start[0]]))
		o->s[at] = U'Ж';
	return m->s[m->end[0] - 1] == '.' && ends_sentence(m, m->end[0]) ? rn_str_putc(o, '.') : 0;
}

/* "в 0,2%." at the end of a phrase: accusative, like "в 5%"; 1: whole, 2: fraction */
static int fix_percent_to(const rn_match *m, rn_str *o, void *ctx)
{
	/* ctx != NULL: "шансом 0,1%" names the share, nominative */
	int c = ctx ? N2W_NOMN : N2W_ACCS;
	char num[16];
	long v = number(m, 2, num, sizeof num), f = number(m, 3, num, sizeof num);
	size_t n;
	rn_group(m, 3, &n);
	int one = v % 10 == 1 && v % 100 != 11, fone = f % 10 == 1 && f % 100 != 11;
	if (gput(o, m, 1) < 0 || cardv(o, v, c, N2W_FEMN) < 0 ||
	    put(o, !one ? " целых " : ctx ? " целая " : " целую ") < 0 ||
	    cardv(o, f, c, N2W_FEMN) < 0)
		return -1;
	const char *part = n == 1 ? (!fone ? " десятых" : ctx ? " десятая" : " десятую")
	                          : (!fone ? " сотых" : ctx ? " сотая" : " сотую");
	return put(o, part) < 0 ? -1 : put(o, " процента");
}

/* "Цит. по с. 44", "См. т. 4, с. 55–58": 1: "т. N, ", 2: N, 3: more than one page */
static int fix_volume_pages(const rn_match *m, rn_str *o, void *ctx)
{
	(void)ctx;
	/* "из т. 2" is "из тома": only after "См." or at a sentence's start */
	size_t p = m->start[0];
	while (p && m->s[p - 1] == ' ')
		p--;
	struct word w;
	if (p && !strchr("\n.([;", m->s[p - 1] < 128 ? (int)m->s[p - 1] : 'x') &&
	    !(word_before(m, m->start[0], &w) && word_is(&w, " смотри ")))
		return keep(o, m);
	char num[16];
	long v = number(m, 1, num, sizeof num);
	if (put(o, m->s[m->start[0]] == U'Т' ? "Том " : "том ") < 0 ||
	    ordv(o, v, N2W_NOMN, N2W_MASC, 0) < 0)
		return -1;
	return put(o, has(m, 2) ? ", страницы " : ", страница ");
}

static const struct rule RULES90[] = {
	/* fractions: the division slash, the minus before one (it was lost), "24/7" */
	{"(?<=\\d)∕(?=\\d)", NULL, "/"},	/* #fraction #symbol */
	{"(?<![\\p{L}\\p{N}\\p{Pd}−/.,])(?<!\\d )[-−](?=(?:\\d+ )?\\d{1,3}/\\d{1,3}(?![\\d/])|[½⅓⅔¼¾⅕⅖⅗⅘⅙⅚⅐⅑⅒⅛⅜⅝⅞])",
	 NULL, "минус "},	/* #fraction #symbol */
	{"(?<![\\p{N}.,/])24/7(?![\\p{N}/]|[.,]\\d)", NULL, "двадцать четыре на семь"},	/* #fraction #number */
	/* not fractions: a work schedule "5/2", a floor "6/14", a number in a path "RES/60/252" */
	{"((?<![\\p{L}])(?:[Гг]рафик(?:а|у|ом|е|и|ов)?|[Вв]ахт(?:а|ы|е|у|ой)?|[Сс]мен(?:а|ы|е|у|ой)?|"
	 "[Рр]асписани(?:е|я|ю|ем|и))(?![\\p{L}])(?: работы)?(?:(?: [а-яё]+){0,2}:)? )"
	 "(\\d{1,2})/(\\d{1,2})(?![\\p{N}/]|[.,]\\d)", fix_pair, "на"},	/* #fraction #number */
	{"((?<![\\p{L}])[Ээ]таж(?:а|е)?:? )(\\d{1,3})/(\\d{1,3})(?![\\p{N}/]|[.,]\\d)",
	 fix_pair, "из"},	/* #fraction #address */
	{"((?<![\\p{L}])[A-Z]{1,8}/ ?)(\\d{1,4})/(\\d{1,4})(?![\\p{N}/])", fix_pair, "дробь"},	/* #fraction #code */
	/* "USD 100", "₸100": the code or the sign before the number, not after "курс" */
	{"(?<![\\p{L}\\p{N}/])(?<!\\d )(?<!урс )(?<!урса )(?<!урсу )(?<!урсе )(?<!урсом )(?<!од )"
	 "(USD|EUR|RUB|RUR|GBP|CNY|JPY|CHF|BYN|UAH|KZT|AED|PLN|TRY|INR|"
	 "HKD|AUD|NZD|SEK|NOK|DKK|CZK|KRW|BRL|ILS|AZN) ?(\\d+(?:[ \\x{A0}]\\d{3})*(?:[.,]\\d+)?(?:\\s?[—–-]\\s?\\d+(?:[.,]\\d+)?)?(?:\\s(?:тыс\\.|млн|млрд|трлн))?)(?![\\p{L}\\p{N}%/])(?!\\s?(?:гг?\\.|год|[A-Za-z]))",
	 NULL, "\\2 \\1"},	/* #money */
	/* "2 злотых": the noun declines as an adjective */
	{"(?<![\\p{N}.,])((?:\\d*[02-9])?[2-4]) PLN(?![\\p{L}\\p{N}])", NULL, "\\1 злотых"},	/* #money */
	{"([₸₴₺₹])\\s?(\\d+(?:[ \\x{A0}]\\d{3})*(?:[.,]\\d+)?(?:\\s?[—–-]\\s?\\d+(?:[.,]\\d+)?)?(?:\\s(?:тыс\\.|млн|млрд|трлн))?)(?![\\p{L}\\p{N}])", NULL, "\\2 \\1"},	/* #money #symbol */
	{"(\\()[-–—]\\s?OH(?=\\))", NULL, "\\1о аш"},	/* #formula #chem */
	{"(?<![\\p{L}\\p{N}.,])(\\d{1,3})(?:ˢᵗ|ⁿᵈ|ʳᵈ|ᵗʰ)(?![\\p{L}\\p{N}])", fix_sup_ordinal, NULL},	/* #ordinal #supsub #latin */
	{"(?<![\\p{L}\\p{N}.,])(?:(\\d{1,2})\\s?[—–-]\\s?)?(1[0-2]|[1-9])\\s?р\\.?/(сут|день|д)(?![\\p{L}])\\.?",
	 fix_times_a_day, NULL},	/* #chem #abbr */
	{"(?<![\\p{L}\\p{N}.,])(\\d+(?:[.,]\\d+)?)\\s?(мкСм|мСм|См|МОм|мОм|МА)(?:/(м|см))?(?![\\p{L}\\p{N}])"
	 "(?!\\.\\s?(?:рис|табл|стр|также|с\\.|\\d))", fix_siemens, NULL},	/* #unit */
	{"(?<![\\p{L}\\p{N}])(М|Л|К)\\.(?=:\\s?[\\p{Lu}«\"]|,\\s?(?:1[6-9]|20)\\d\\d(?![\\p{N}]))",
	 fix_imprint, NULL},	/* #ref #abbr #geo */
	{"(?<![\\p{N}.,])(\\d{1,2})(?=\\s?в\\.\\s?(?:до\\s)?н\\.\\s?э)", fix_century_digits, NULL},	/* #century #roman */
	{"((?<![\\p{L}])[Вв]о? )((?:19|20)\\d\\d)/(\\d\\d)(?= сезоне(?![\\p{L}]))", fix_season_in, NULL},	/* #sport #year #case */
	{"(?<![\\p{L}\\p{N}/])[Жж]/[Дд]\\.?\\s(?=[а-яё]{3})", fix_short_adjective, "железнодорожн"},	/* #abbr #case */
	{"(?<![\\p{L}\\p{N}/])[Жж]/[Дд](?![\\p{L}\\p{N}/])\\.?", fix_railway, NULL},	/* #abbr #case */
	{"((?<![\\p{L}])[Вв] )(\\d{1,3}),(\\d{1,2})\\s?%(?=\\s?(?:[.!?;)](?![\\p{N}])|$))",
	 fix_percent_to, NULL},	/* #fraction #case */
	{"((?<![\\p{L}])(?:[Шш]анс|[Вв]ероятност)\\p{Ll}{0,3} )(0),(\\d{1,2})\\s?%(?=\\s?(?:[.,!?;)](?![\\p{N}])|$))",
	 fix_percent_to, "n"},	/* #fraction #case */
	{"(?<![\\p{L}])Цит\\. по(?= с\\.\\s?\\d)", NULL, "Цитируется по"},	/* #ref #abbr */
	{"((?<![\\p{L}])Цитируется по )с\\.(?=\\s?\\d)", NULL, "\\1странице"},	/* #ref #abbr */
	{"(?<![\\p{L}])[Тт]\\.\\s?(\\d{1,3}),\\s?[сС]\\.(?=\\s?\\d{1,4}(\\s?[—–-]\\s?\\d)?)",
	 fix_volume_pages, NULL},	/* #ref #abbr #ordinal */
};
