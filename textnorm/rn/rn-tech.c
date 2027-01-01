#include "rn-units.h"
/* Our own first pass for technical text (QUIRKS.md R27–R30), before the URL stage:
 *
 * R27 RN_FIX_TECH_NUM: a number after a Latin name or after "версия"/"ядро" is a name or
 *     a version, not a counted amount: "с GNOME 50" → "с GNOME пятьдесят" (not
 *     "пятидесяти"), "Python 3.10" → "три точка десять" (not "три целых десять сотых"),
 *     "Ubuntu 26.04" → "двадцать шесть точка ноль четыре", "ядро 7.0" → "семь точка ноль".
 *     The number is read here, in the nominative.
 * R28 RN_FIX_NO_SIGN: "No 5" (speech-dispatcher's NFKC turns "№" into "No") → "№ 5", in a
 *     text with Cyrillic letters; "No. 5" is read by the preprocess stage already.
 * R29 RN_FIX_DIV_SLASH: "10 / 2" with spaces → "10 делить на 2" (without spaces "10/2"
 *     stays a fraction or a reference).
 * R30 RN_FIX_LAT_WORDS: Latin names with an established Russian reading ("Linux" →
 *     "линукс", "GitHub" → "гитхаб", "GNOME" → "гном") from our table, outside URLs, paths
 *     and e-mail addresses; rn_tech_word() serves the same table to the latinization
 *     stage for the words inside URLs.
 * R31 RN_FIX_ACRONYMS: Russian acronyms the abbreviation stage reads wrong: it splits some
 *     into syllables ("ООН" → "оо он", "ГИБДД" → "ги бэ дэ дэ", "НИИ" → "ни ии"); our table
 *     gives the usual reading ("оон", "гэ ии бэ дэ дэ", "нии"; vowel letter names doubled as
 *     the stage does it).
 * R35 RN_FIX_ABBR_READ: the user's reading of acronyms (2026-11-25): one word, stress on the
 *     last syllable, a leading consonant + vowel as one syllable ("ГИБДД" → "гибэдэд+э");
 *     this table holds the exceptions and the ones the stage reads as a word ("РИА" →
 *     "р+иа", "ТиНАО" → "тина+о"); the rule itself is in rn-abbrx.c.
 * R33 RN_FIX_NO_SCHEME: "https://" / "http://" before an address is not read (the user's
 *     choice): rn_run_noscheme, right after the URL stage (which needs the scheme to find
 *     the address), drops its reading: "https://github.com/x" → "гитхаб точка ком слэш икс".
 */
#include <stdio.h>
#include <string.h>

#include "rn-num.h"
#include "rn-nx.h"
#include "rn-pass.h"
#include "rn-pystr.h"
#include "rn-tables.h"
#include "rn-util.h"

/* lower-case ASCII key → reading; names whose IPA reading comes out wrong or that the
 * caps stage would spell letter by letter */
static const struct {
	const char *key;
	const uint32_t *reading;
} WORDS[] = {
	{"admin", RN_U("адм+ин")},
	{"airbnb", RN_U("эйрбиэнб+и")},
	{"amazon", RN_U("амаз+он")},
	{"android", RN_U("андроид")},
	{"anneal", RN_U("энн+ил")},
	{"ansible", RN_U("+ансибл")},
	{"anthropic", RN_U("антр+опик")},
	{"apache", RN_U("ап+ач")},
	{"apk", RN_U("эй пи кей")},
	{"asus", RN_U("+асус")},
	{"audacity", RN_U("од+эсити")},
	{"bash", RN_U("баш")},
	{"blender", RN_U("бл+ендер")},
	{"bluetooth", RN_U("блют+ус")},
	{"bug", RN_U("баг")},
	{"canon", RN_U("к+энон")},
	{"chrome", RN_U("хром")},
	{"chromium", RN_U("хромиум")},
	{"cmax", RN_U("си м+акс")},
	{"cmin", RN_U("си мин")},
	{"com", RN_U("ком")},
	{"commit", RN_U("ком+ит")},
	{"copilot", RN_U("копайл+от")},
	{"debian", RN_U("дебиан")},
	{"docker", RN_U("д+окер")},
	{"dropbox", RN_U("дропб+окс")},
	{"emacs", RN_U("им+акс")},
	{"ethernet", RN_U("эзерн+ет")},
	{"feature", RN_U("ф+ича")},
	{"fedora", RN_U("федора")},
	{"firefox", RN_U("файрфокс")},
	{"flatpak", RN_U("фл+этпак")},
	{"gemini", RN_U("дж+емини")},
	{"gentoo", RN_U("ген+ту")},
	{"gimp", RN_U("гимп")},
	{"git", RN_U("гит")},
	{"github", RN_U("гитхаб")},
	{"gitlab", RN_U("гитлаб")},
	{"gmail", RN_U("джим+ейл")},
	{"gnome", RN_U("гном")},
	{"gnu", RN_U("гну")},
	{"golang", RN_U("гол+анг")},
	{"google", RN_U("гугл")},
	{"grafana", RN_U("граф+ана")},
	{"honor", RN_U("х+онор")},
	{"hotmail", RN_U("хотм+ейл")},
	{"http", RN_U("эйч ти ти пи")},
	{"https", RN_U("эйч ти ти пи эс")},
	{"huawei", RN_U("хуав+эй")},
	{"instagram", RN_U("инстагр+ам")},
	{"ios", RN_U("ай +ос")},
	{"iphone", RN_U("айфон")},
	{"java", RN_U("дж+ава")},
	{"javascript", RN_U("джаваскр+ипт")},
	{"jenkins", RN_U("дж+енкинс")},
	{"json", RN_U("джейсон")},
	{"kingston", RN_U("к+ингстон")},
	{"kotlin", RN_U("к+отлин")},
	{"kubernetes", RN_U("куберн+етес")},
	{"kvm", RN_U("кэвэ+эм")},           /* "QEMU/KVM" as the user says it */
	{"lenovo", RN_U("лен+ово")},
	{"libreoffice", RN_U("либреофис")},
	{"linux", RN_U("линукс")},
	{"llama", RN_U("л+ама")},
	{"login", RN_U("лог+ин")},
	{"logitech", RN_U("лоджит+ек")},
	{"macos", RN_U("мак +ос")},
	{"manjaro", RN_U("мандж+аро")},
	{"microsoft", RN_U("майкрософт")},
	{"mozilla", RN_U("мозилла")},
	{"nikon", RN_U("н+икон")},
	{"nintendo", RN_U("нинт+ендо")},
	{"nokia", RN_U("н+окиа")},
	{"nvidia", RN_U("энвидиа")},
	{"of", RN_U("ов")},
	{"oppo", RN_U("+оппо")},
	{"optimize", RN_U("+оптимайз")},
	{"org", RN_U("орг")},
	{"panasonic", RN_U("панас+оник")},
	{"password", RN_U("пассв+орд")},
	{"patch", RN_U("патч")},
	{"profile", RN_U("проф+айл")},
	{"profiles", RN_U("проф+айлс")},
	{"proton", RN_U("прот+он")},
	{"python", RN_U("пайтон")},
	{"qemu", RN_U("кь+юэму")},
	{"qwen", RN_U("квен")},
	{"qwerty", RN_U("кв+ерти")},
	{"redis", RN_U("р+эдис")},
	{"release", RN_U("рэл+ис")},       /* hard "р" and "с", the user's choice */
	{"releases", RN_U("рэл+исэс")},
	{"ru", RN_U("ру")},
	{"rust", RN_U("раст")},
	{"samsung", RN_U("самсунг")},
	{"siemens", RN_U("с+именс")},
	{"silero", RN_U("сил+еро")},
	{"sony", RN_U("с+они")},
	{"speed", RN_U("сп+иид")},
	{"spotify", RN_U("спотиф+ай")},
	{"sqlite", RN_U("эс кью л+айт")},
	{"systemd", RN_U("сист+ем д+э")},
	{"telegram", RN_U("телеграм")},
	{"thunderbird", RN_U("тандербёрд")},
	{"tiktok", RN_U("тикт+ок")},
	{"tmax", RN_U("ти м+акс")},
	{"to", RN_U("ту")},
	{"toshiba", RN_U("тош+иба")},
	{"ubuntu", RN_U("убунту")},
	{"update", RN_U("апд+ейт")},
	{"upload", RN_U("апл+оуд")},
	{"visa", RN_U("в+иза")},
	{"wikipedia", RN_U("википедия")},
	{"windows", RN_U("в+индоус")},
	{"www", RN_U("вэ вэ вэ")},
	{"xbox", RN_U("иксб+окс")},
	{"xiaomi", RN_U("сяом+и")},
	{"yandex", RN_U("яндекс")},
	{"youtube", RN_U("ютуб")},
};

/* acronym as written → reading: R31, and R35 (NULL: the entry is R35's only, or R35
 * leaves the word to the abbreviation stage). R35 readings are one word with "+" before
 * the stressed vowel, the user's choice (QUIRKS.md R35). */
static const struct {
	const uint32_t *key, *reading, *r35;
} ACRONYMS[] = {
	{U"ГАИ", NULL, U"га+и"},
	{U"ГИБДД", U"гэ ии бэ дэ дэ", U"гибэдэд+э"},
	{U"ГУМ", U"гум", U"гум"},
	{U"НИИ", U"нии", U"ни+и"},
	{U"ООН", U"оон", U"о+он"},
	{U"РИА", NULL, U"р+иа"},
	{U"РЖД", U"эр жэ дэ", U"эржэд+э"},
	/* the user's choice: the letters one by one, "эс и о зэ эс" */
	{U"СИОЗН", U"эс и о зэ эн", U"эс +и +о зэ +эн"},
	{U"СИОЗС", U"эс и о зэ эс", U"эс +и +о зэ +эс"},
	{U"СИОЗСиН", U"эс и о зэ эс и эн", U"эс +и +о зэ +эс и +эн"},
	{U"СПб", NULL, U"эспэб+э"},
	{U"США", NULL, U"сэшэ+а"},
	{U"ТиНАО", NULL, U"тина+о"},
	{U"ЦСКА", U"цэ эс ка", U"цээск+а"},
};

static const uint32_t *acronym(const uint32_t *w, size_t n)
{
	int r35 = (rn_fixes & RN_FIX_ABBR_READ) != 0;
	if (!r35 && !(rn_fixes & RN_FIX_ACRONYMS))
		return NULL;
	for (size_t i = 0; i < sizeof ACRONYMS / sizeof *ACRONYMS; i++)
		if (rn_u32len(ACRONYMS[i].key) == n && !memcmp(ACRONYMS[i].key, w, n * sizeof *w))
			return r35 ? ACRONYMS[i].r35 : ACRONYMS[i].reading;
	return NULL;
}

/* the reading of a lower-case ASCII word from WORDS, or NULL */
const uint32_t *rn_tech_word(const uint32_t *w, size_t n)
{
	if (!(rn_fixes & RN_FIX_LAT_WORDS) || n == 0 || n > 15)
		return NULL;
	char k[16];
	for (size_t i = 0; i < n; i++) {
		if (w[i] >= 0x80)
			return NULL;
		k[i] = (char)(w[i] | (rn_is_ascii_alpha(w[i]) ? 0x20 : 0));
	}
	k[n] = 0;
	size_t lo = 0, hi = sizeof WORDS / sizeof *WORDS;
	while (lo < hi) {
		size_t mid = (lo + hi) / 2;
		int c = strcmp(k, WORDS[mid].key);
		if (!c)
			return WORDS[mid].reading;
		if (c < 0)
			hi = mid;
		else
			lo = mid + 1;
	}
	return NULL;
}

static int is_cyr(uint32_t c)
{
	return (c >= 0x410 && c <= 0x44F) || c == 0x401 || c == 0x451;
}

static int word_char(uint32_t c)
{
	return rn_py_isalpha(c) || rn_py_isdecimal(c) || c == '_';
}

/* a character that joins the word to a URL, path or address */
static int link_char(uint32_t c)
{
	return c == '/' || c == '@' || c == '\\' || c == ':' || c == '_' || c == '.' || c == '=' ||
	       c == '?' || c == '&' || c == '#' || c == '%' || c == '~';
}

/* s[a:b] is a Latin name: ASCII letters, digits, "-", "+" ("Wi-Fi", "C++"), starting with
 * a letter, two letters at least, not part of a link */
static int latin_name(const uint32_t *s, size_t n, size_t a, size_t b)
{
	size_t letters = 0;
	if (!rn_is_ascii_alpha(s[a]))
		return 0;
	for (size_t i = a; i < b; i++) {
		if (rn_is_ascii_alpha(s[i]))
			letters++;
		else if (!rn_is_ascii_digit(s[i]) && s[i] != '-' && s[i] != '+')
			return 0;
	}
	if (letters < 2)
		return 0;
	if (a && (link_char(s[a - 1]) || word_char(s[a - 1])))
		return 0;
	if (b < n && (link_char(s[b]) && !(s[b] == '.' && (b + 1 == n || !word_char(s[b + 1])))))
		return 0;
	return 1;
}

static const uint32_t *const VERSION_WORDS[] = {
	U"версия", U"версии", U"версию", U"версией", U"версиям", U"версиях",
	U"ядро",   U"ядра",   U"ядру",   U"ядром",   U"ядре",
};

static int version_word(const uint32_t *s, size_t a, size_t b)
{
	rn_str low = {0};
	int r = 0;
	if (rn_py_lower(s + a, b - a, &low) == 0)
		for (size_t i = 0; i < sizeof VERSION_WORDS / sizeof *VERSION_WORDS && !r; i++)
			r = low.n == rn_u32len(VERSION_WORDS[i]) &&
			    !memcmp(low.s, VERSION_WORDS[i], low.n * sizeof *low.s);
	rn_str_free(&low);
	return r;
}

/* the number at s[c:]: digits, then ".digits" groups (speech-dispatcher writes "3 .10");
 * its end, and the number of dots, or 0 when it is not a plain number or version */
static size_t number_at(const uint32_t *s, size_t n, size_t c, int *dots)
{
	size_t e = c;
	*dots = 0;
	while (e < n && rn_is_ascii_digit(s[e]))
		e++;
	if (e == c)
		return 0;
	for (;;) {
		size_t d = e < n && s[e] == ' ' ? e + 1 : e;
		if (d + 1 < n && s[d] == '.' && rn_is_ascii_digit(s[d + 1])) {
			e = d + 1;
			while (e < n && rn_is_ascii_digit(s[e]))
				e++;
			(*dots)++;
			continue;
		}
		break;
	}
	/* "3,5", "14:30", "1/3", "3-й", "5%", "3x": not a bare number */
	if (e < n && (word_char(s[e]) || s[e] == '%' || s[e] == '-' || s[e] == '\'' ||
	              ((s[e] == ',' || s[e] == ':' || s[e] == '/' || s[e] == '.') && e + 1 < n &&
	               rn_is_ascii_digit(s[e + 1]))))
		return 0;
	return e;
}

/* digits as a cardinal; "04" with its zeros digit by digit ("ноль четыре") */
static int put_part(rn_str *out, const uint32_t *s, size_t n)
{
	char buf[32];
	if (n >= sizeof buf)
		return rn_str_put(out, s, n);
	if (n > 1 && s[0] == '0') {
		size_t i = 0;
		for (; i < n - 1 && s[i] == '0'; i++)
			if (rn_puts(out, RN_U("ноль ")) < 0)
				return -1;
		s += i;
		n -= i;
	}
	for (size_t i = 0; i < n; i++)
		buf[i] = (char)s[i];
	buf[n] = 0;
	if (rn_put_cardinal_a(out, buf) == 1)
		return rn_str_put(out, s, n);
	return 0;
}

static int put_version(rn_str *out, const uint32_t *s, size_t c, size_t e)
{
	size_t i = c;
	while (i < e) {
		size_t j = i;
		while (j < e && rn_is_ascii_digit(s[j]))
			j++;
		if (put_part(out, s + i, j - i) < 0)
			return -1;
		while (j < e && !rn_is_ascii_digit(s[j]))
			j++;
		if (j < e && rn_puts(out, RN_U(" точка ")) < 0)
			return -1;
		i = j;
	}
	return 0;
}

/* R37: "142 г/л", "28 нг/мл", "7,8 л/100 км": a ratio of units that the unit table lacks is read
 * "<unit> на <denominator>" (time units "в <unit>"). The denominators are in the accusative. */
static const struct {
	const char32_t *k, *w;
} DEN[] = {
	{U"л", U" на литр"},          {U"мл", U" на миллилитр"},        {U"дл", U" на децилитр"},
	{U"кг", U" на килограмм"},    {U"г", U" на грамм"},             {U"мг", U" на миллиграмм"},
	{U"м", U" на метр"},          {U"см", U" на сантиметр"},        {U"мм", U" на миллиметр"},
	{U"км", U" на километр"},     {U"м²", U" на квадратный метр"},  {U"м2", U" на квадратный метр"},
	{U"м³", U" на кубический метр"}, {U"м3", U" на кубический метр"}, {U"см³", U" на кубический сантиметр"},
	{U"га", U" на гектар"},       {U"с", U" в секунду"},            {U"сек", U" в секунду"},
	{U"мин", U" в минуту"},       {U"ч", U" в час"},                {U"сут", U" в сутки"},
	{U"мес", U" в месяц"},        {U"год", U" в год"},              {U"дн", U" в день"},
};

/* i at the "/": the end of the ratio when it is one and the denominator text is in *den */
static size_t unit_ratio(const uint32_t *s, size_t n, size_t i, const char32_t **den, size_t *astart)
{
	size_t a = i;
	while (a && (word_char(s[a - 1]) || s[a - 1] == 0xB2 || s[a - 1] == 0xB3) && i - a < 7)
		a--;
	if (a == i || (a && word_char(s[a - 1])))
		return 0;
	size_t p = a;
	if (p && s[p - 1] == ' ')
		p--;
	if (!p || !rn_is_ascii_digit(s[p - 1]))
		return 0;
	/* "100 км": the per-100 form */
	size_t b = i + 1;
	if (b + 6 < n && s[b] == '1' && s[b + 1] == '0' && s[b + 2] == '0' && s[b + 3] == ' ' &&
	    s[b + 4] == 0x43A && s[b + 5] == 0x43C && (b + 6 == n || !word_char(s[b + 6]))) {
		*den = U" на сто километров";
		*astart = a;
		return b + 6;
	}
	while (b < n && (word_char(s[b]) || s[b] == 0xB2 || s[b] == 0xB3) && b - i <= 4)
		b++;
	if (b == i + 1 || (b < n && (word_char(s[b]) || s[b] == '/')))
		return 0;
	for (size_t k = 0; k < sizeof DEN / sizeof *DEN; k++) {
		size_t l = 0;
		while (DEN[k].k[l] && i + 1 + l < b && s[i + 1 + l] == (uint32_t)DEN[k].k[l])
			l++;
		if (!DEN[k].k[l] && i + 1 + l == b) {
			/* the pair is a unit of its own ("км/ч", "м/с"): the unit stage reads it */
			const rn_unit *u = rn_unit_resolve(s + a, b - a);
			if (u)
				return 0;
			*den = DEN[k].w;
			*astart = a;
			return b;
		}
	}
	return 0;
}


/* a genitive month name starting at s[i]; its length, 0 if none */
static size_t month_at(const uint32_t *s, size_t n, size_t i)
{
	static const char32_t *const M[12] = {U"января", U"февраля", U"марта", U"апреля", U"мая", U"июня",
					      U"июля", U"августа", U"сентября", U"октября", U"ноября", U"декабря"};
	for (size_t m = 0; m < 12; m++) {
		size_t l = 0;
		while (M[m][l] && i + l < n && s[i + l] == (uint32_t)M[m][l])
			l++;
		if (!M[m][l])
			return l;
	}
	return 0;
}

/* R45: is s[i..i+4) a year after "<month> (<day> <month> …) " and not yet followed by "г"? */
static int old_style_year(const uint32_t *s, size_t n, size_t i)
{
	if (i < 8 || i + 4 > n || s[i - 1] != ' ' || s[i - 2] != ')' || (s[i] != '1' && s[i] != '2'))
		return 0;
	for (size_t k = 1; k < 4; k++)
		if (!rn_is_ascii_digit(s[i + k]))
			return 0;
	if (i + 4 < n && (word_char(s[i + 4]) || (s[i + 4] == ' ' && i + 5 < n && s[i + 5] == 0x433)))
		return 0;
	size_t o = i - 2;
	while (o && i - o < 60 && s[o] != '(')
		o--;
	if (s[o] != '(' || o < 4 || s[o - 1] != ' ' || !rn_is_ascii_digit(s[o + 1]))
		return 0;
	int inside = 0, before = 0;
	for (size_t k = o + 1; k < i - 2; k++)
		inside |= month_at(s, n, k) != 0;
	for (size_t k = o >= 10 ? o - 10 : 0; k < o - 1; k++)
		before |= k + month_at(s, n, k) == o - 1;
	return inside && before;
}

/* R43: a Russian phone number written "8 (800) 555-35-35", "8-913-123-45-67", "7 495 123 45 67"
 * (no "+", so the international stage skips it). Returns the end or 0. Needs three separators or
 * brackets, so a plain run of digits stays a number. */
static size_t phone_ru(const uint32_t *s, size_t n, size_t i)
{
	size_t p = i + 1, seps = 0;
	int d;
	if (s[i] != '8' && s[i] != '7')
		return 0;
	if (i && (word_char(s[i - 1]) || s[i - 1] == '+' || s[i - 1] == '-' || s[i - 1] == '('))
		return 0;
	static const int G[4] = {3, 3, 2, 2};
	for (int g = 0; g < 4; g++) {
		if (p < n && (s[p] == ' ' || s[p] == '-' || s[p] == '(')) {
			seps++;
			p++;
			if (p < n && s[p] == '(' && s[p - 1] != '(') {
				p++;
			}
		}
		for (d = 0; d < G[g]; d++, p++)
			if (p >= n || !rn_is_ascii_digit(s[p]))
				return 0;
		if (g == 0 && p < n && s[p] == ')') {
			seps++;
			p++;
		}
	}
	if (seps < 3 || (p < n && (word_char(s[p]) || (s[p] == '-' && p + 1 < n && rn_is_ascii_digit(s[p + 1])))))
		return 0;
	return p;
}

/* the digit groups of phone_ru as words, "восемь, восемьсот, пятьсот пятьдесят пять, ..." */
static int put_phone_ru(rn_str *out, const uint32_t *s, size_t a, size_t b)
{
	uint32_t grp[16];
	size_t k = 0, g = 0;
	if (rn_puts(out, s[a] == '8' ? RN_U("восемь") : RN_U("семь")) < 0)
		return -1;
	for (size_t i = a + 1; i <= b; i++) {
		if (i < b && rn_is_ascii_digit(s[i])) {
			if (k < 16)
				grp[k++] = s[i];
			continue;
		}
		if (k) {
			/* the groups are 3, 3, 2, 2 digits; a group ends at a separator or when full */
			if (rn_puts(out, RN_U(", ")) < 0 || put_part(out, grp, k) < 0)
				return -1;
			k = 0;
			g++;
		}
	}
	return 0;
}

int rn_run_tech(const rn_str *in, rn_str *out)
{
	const uint32_t *s = in->s;
	size_t n = in->n, done = 0, i = 0;
	int cyr = 0;
	for (size_t k = 0; k < n && !cyr; k++)
		cyr = is_cyr(s[k]);
	/* R89: a line that is only a phone number has no Cyrillic either */
	int latin = 0;
	for (size_t k = 0; k < n && !latin; k++)
		latin = (s[k] | 32) >= 'a' && (s[k] | 32) <= 'z';
	while (i < n) {
		/* R36: "$2 млн" → "2 млн $", "$105 000" → "105 000 $", "₽890 млрд" → "890 млрд ₽", "¥100" too: the
		 * sign goes after the number and its magnitude word, so the currency agrees with
		 * them ("два миллиона долларов", "сто пять тысяч долларов") */
		if ((rn_fixes & RN_FIX_PAUCAL_NOUN) && cyr &&
		    (s[i] == '$' || s[i] == 0x20AC || s[i] == 0xA3 || s[i] == 0xA5 || s[i] == 0x20BD) &&
		    (!i || !word_char(s[i - 1])) && i + 1 < n && rn_is_ascii_digit(s[i + 1])) {
			size_t d = i + 1, e;
			while (d < n && rn_is_ascii_digit(s[d]))
				d++;
			/* groups of three after a space or a no-break space: "105 000" */
			while (d + 3 < n + 0 && (s[d] == ' ' || s[d] == 0xA0 || s[d] == 0x202F) &&
			       rn_is_ascii_digit(s[d + 1]) && rn_is_ascii_digit(s[d + 2]) &&
			       rn_is_ascii_digit(s[d + 3]) && (d + 4 >= n || !rn_is_ascii_digit(s[d + 4])))
				d += 4;
			if (d + 1 < n && (s[d] == ',' || s[d] == '.') && rn_is_ascii_digit(s[d + 1])) {
				d++;
				while (d < n && rn_is_ascii_digit(s[d]))
					d++;
			}
			/* "$100-200": the sign goes after the whole range */
			if ((rn_fixes & RN_FIX_MONEY_PRICE) && d + 1 < n &&
			    (s[d] == '-' || s[d] == 0x2013 || s[d] == 0x2014) &&
			    rn_is_ascii_digit(s[d + 1])) {
				size_t r = d + 1;
				while (r < n && (rn_is_ascii_digit(s[r]) ||
				                 ((s[r] == ',' || s[r] == '.') && r + 1 < n &&
				                  rn_is_ascii_digit(s[r + 1]))))
					r++;
				if (r == n || !word_char(s[r]))
					d = r;
			}
			size_t w = d;
			if (d + 1 < n && s[d] == ' ') {
				e = d + 1;
				static const char32_t *const MAG[] = {U"тыс", U"млн", U"млрд", U"трлн"};
				size_t m = 0, k;
				for (; m < 4; m++) {
					for (k = 0; MAG[m][k] && e + k < n && s[e + k] == (uint32_t)MAG[m][k]; k++)
						;
					if (!MAG[m][k] && (e + k == n || !word_char(s[e + k])))
						break;
				}
				if (m < 4)
					w = e + k;
			}
			if (w + 0 < n + 1 && (w == n || !word_char(s[w])) && w > i + 1) {
				if (rn_str_put(out, s + done, i - done) < 0 ||
				    rn_str_put(out, s + i + 1, w - i - 1) < 0 || rn_str_putc(out, ' ') < 0 ||
				    rn_str_putc(out, s[i]) < 0)
					return -1;
				done = i = w;
				continue;
			}
		}
		/* R43: Russian phone numbers without "+"; R44: season "2024/25" → "2024–2025" */
		if ((rn_fixes & RN_FIX_TECH_NUM) && (cyr || ((rn_fixes & RN_FIX_NEMO) && !latin)) &&
		    rn_is_ascii_digit(s[i]) && (!i || !word_char(s[i - 1]))) {
			size_t pe = phone_ru(s, n, i);
			if (pe) {
				if (rn_str_put(out, s + done, i - done) < 0 || put_phone_ru(out, s, i, pe) < 0)
					return -1;
				done = i = pe;
				continue;
			}
			if (i + 7 <= n && (s[i] == '1' || s[i] == '2') && rn_is_ascii_digit(s[i + 1]) &&
			    rn_is_ascii_digit(s[i + 2]) && rn_is_ascii_digit(s[i + 3]) && s[i + 4] == '/' &&
			    rn_is_ascii_digit(s[i + 5]) && rn_is_ascii_digit(s[i + 6]) &&
			    (i + 7 == n || !(word_char(s[i + 7]) || s[i + 7] == '/' || s[i + 7] == '.')) &&
			    (!i || !rn_is_ascii_digit(s[i - 1]))) {
				int y = (int)(s[i] - '0') * 1000 + (int)(s[i + 1] - '0') * 100 + (int)(s[i + 2] - '0') * 10 +
				        (int)(s[i + 3] - '0');
				int y2 = (int)(s[i + 5] - '0') * 10 + (int)(s[i + 6] - '0');
				if (y >= 1900 && y2 == (y + 1) % 100) {
					char yy[8];
					snprintf(yy, sizeof yy, "%d", y + 1);
					if (rn_str_put(out, s + done, i + 4 - done) < 0 || rn_str_putc(out, 0x2013) < 0)
						return -1;
					for (int q = 0; yy[q]; q++)
						if (rn_str_putc(out, (uint32_t)yy[q]) < 0)
							return -1;
					done = i += 7;
					continue;
				}
			}
		}
		/* R45: "21 декабря (8 января) 1401" → "… 1401 года" (old and new style) */
		if ((rn_fixes & RN_FIX_TECH_NUM) && old_style_year(s, n, i)) {
			if (rn_str_put(out, s + done, i + 4 - done) < 0 || rn_puts(out, RN_U(" года")) < 0)
				return -1;
			done = i += 4;
			continue;
		}
		/* R42: "ауд. 304", "упр. 113", "2019 г.в." (words the abbreviation table lacks) */
		if ((rn_fixes & RN_FIX_TECH_NUM) && cyr && (!i || !word_char(s[i - 1]))) {
			static const struct {
				const char32_t *a, *w;
				int digit;
			} AB[] = {{U"ауд.", U"аудитории", 1}, {U"упр.", U"упражнение", 1}, {U"г.в.", U"года выпуска", 0}};
			size_t k, l;
			for (k = 0; k < 3; k++) {
				for (l = 0; AB[k].a[l] && i + l < n && s[i + l] == (uint32_t)AB[k].a[l]; l++)
					;
				if (AB[k].a[l])
					continue;
				if (AB[k].digit ? !(i + l + 1 < n && s[i + l] == ' ' && rn_is_ascii_digit(s[i + l + 1]))
						: !(i && s[i - 1] == ' ' && i >= 2 && rn_is_ascii_digit(s[i - 2]) &&
						    (i + l == n || !word_char(s[i + l]))))
					continue;
				if (rn_str_put(out, s + done, i - done) < 0 || rn_puts(out, (const uint32_t *)AB[k].w) < 0)
					return -1;
				done = i += l;
				break;
			}
			if (k < 3)
				continue;
		}
		if (!word_char(s[i]) && s[i] != '/') {
			i++;
			continue;
		}
		/* R29: "10 / 2" */
		if (s[i] == '/') {
			const char32_t *den;
			size_t as, be;
			if ((rn_fixes & RN_FIX_TECH_NUM) && cyr && (be = unit_ratio(s, n, i, &den, &as)) != 0) {
				if (rn_str_put(out, s + done, i - done) < 0 || rn_puts(out, den) < 0)
					return -1;
				done = i = be;
				continue;
			}
			if ((rn_fixes & RN_FIX_DIV_SLASH) && i >= 2 && i + 2 < n && s[i - 1] == ' ' &&
			    s[i + 1] == ' ' && rn_is_ascii_digit(s[i - 2]) && rn_is_ascii_digit(s[i + 2])) {
				if (rn_str_put(out, s + done, i - done) < 0 ||
				    rn_puts(out, RN_U("делить на")) < 0)
					return -1;
				done = i + 1;
			}
			i++;
			continue;
		}
		size_t a = i, b = i;
		while (b < n && (word_char(s[b]) || ((s[b] == '-' || s[b] == '+') && b > a)))
			b++;
		while (b > a + 1 && (s[b - 1] == '-'))
			b--;
		i = b;
		if (a && word_char(s[a - 1]))
			continue;
		/* R31 */
		const uint32_t *acr = acronym(s + a, b - a);
		if (acr && (b == n || !(word_char(s[b]) || s[b] == '-'))) {
			size_t k = a;
			while (k && rn_is_space(s[k - 1]))
				k--;
			/* a sentence start keeps its capital, as the abbreviation stage does */
			int cap = !k || s[k - 1] == '.' || s[k - 1] == '!' || s[k - 1] == '?' || s[k - 1] == 0x2026;
			if (rn_str_put(out, s + done, a - done) < 0 ||
			    (cap ? rn_str_putc(out, acr[0] - 0x20) < 0 || rn_puts(out, acr + 1) < 0
			         : rn_puts(out, acr) < 0))
				return -1;
			done = b;
			continue;
		}
		/* R28: "No 5" */
		if ((rn_fixes & RN_FIX_NO_SIGN) && cyr && b - a == 2 && s[a] == 'N' && s[a + 1] == 'o' &&
		    (!a || !link_char(s[a - 1])) && b + 1 < n && s[b] == ' ' &&
		    rn_is_ascii_digit(s[b + 1])) {
			if (rn_str_put(out, s + done, a - done) < 0 || rn_str_putc(out, 0x2116) < 0)
				return -1;
			done = b;
			continue;
		}
		/* R28: "No5" (the sign glued to its number: "№5" after NFKC) */
		if ((rn_fixes & RN_FIX_NO_SIGN) && cyr && b - a >= 3 && s[a] == 'N' && s[a + 1] == 'o' &&
		    (!a || !link_char(s[a - 1]))) {
			size_t d = a + 2;
			while (d < b && rn_is_ascii_digit(s[d]))
				d++;
			if (d == b) {
				if (rn_str_put(out, s + done, a - done) < 0 || rn_str_putc(out, 0x2116) < 0)
					return -1;
				done = a + 2;
				continue;
			}
		}
		int lat = latin_name(s, n, a, b);
		const uint32_t *reading = lat ? rn_tech_word(s + a, b - a) : NULL;
		/* R27: the number after it */
		size_t e = 0;
		int dots = 0;
		if ((rn_fixes & RN_FIX_TECH_NUM) && b + 1 < n && s[b] == ' ' && rn_is_ascii_digit(s[b + 1]) &&
		    (lat || version_word(s, a, b))) {
			e = number_at(s, n, b + 1, &dots);
			if (e && !lat && !dots)
				e = 0;   /* "версия 5": the numerals stage reads it */
		}
		if (!reading && !e)
			continue;
		if (rn_str_put(out, s + done, a - done) < 0)
			return -1;
		if (reading ? rn_puts(out, reading) : rn_str_put(out, s + a, b - a))
			return -1;
		done = b;
		if (e) {
			if (rn_str_putc(out, ' ') < 0 || put_version(out, s, b + 1, e) < 0)
				return -1;
			done = i = e;
		}
	}
	return rn_str_put(out, s + done, n - done);
}

/* R33: drop "https двоеточие слэш слэш " that the URL stage made of "https://" before an
 * address (the words in it are read by latinization later) */
int rn_run_noscheme(const rn_str *in, rn_str *out)
{
	static const uint32_t TAIL[] = U" двоеточие слэш слэш ";
	const size_t tl = sizeof TAIL / sizeof *TAIL - 1;
	const uint32_t *s = in->s;
	size_t n = in->n, done = 0;
	for (size_t i = 0; i + 4 < n; i++) {
		if ((s[i] | 0x20) != 'h' || (i && (word_char(s[i - 1]) || link_char(s[i - 1]))))
			continue;
		size_t j = i + 1;
		static const char tt[] = "ttp";
		for (int k = 0; k < 3 && j < n && (s[j] | 0x20) == (uint32_t)tt[k]; k++)
			j++;
		if (j != i + 4)
			continue;
		if (j < n && (s[j] | 0x20) == 's')
			j++;
		if (j + tl < n && !memcmp(s + j, TAIL, tl * sizeof *s) && !rn_is_space(s[j + tl])) {
			if (rn_str_put(out, s + done, i - done) < 0)
				return -1;
			done = j + tl;
			i = done - 1;
		}
	}
	return rn_str_put(out, s + done, n - done);
}

/* R72: extensions of file names, codes of locales and "_" between Latin words.  Runs after the
 * addresses are read, so their dots and underscores are words by now */
static const struct {
	const char *ext;
	const char *reading;
} EXTENSIONS[] = {
	{"7z", "семь зэт"},      {"apk", "эй пи кей"},   {"appimage", "эп имидж"}, {"avi", "ави"},
	{"bin", "бин"},          {"bz2", "би зэт два"},  {"cfg", "си эф джи"},     {"conf", "конф"},
	{"cpp", "си пи пи"},     {"css", "си эс эс"},    {"csv", "си эс ви"},      {"deb", "дэб"},
	{"desktop", "дэсктоп"},  {"djvu", "дежав+ю"},    {"dll", "ди эл эл"},      {"dmg", "ди эм джи"},
	{"doc", "док"},          {"docx", "док икс"},    {"epub", "епаб"},         {"exe", "экз+э"},
	{"fb2", "эф бэ два"},    {"flac", "флак"},       {"flatpak", "флэтпак"},   {"gguf", "джи джи ю эф"},
	{"gif", "гиф"},          {"gz", "джи зэт"},      {"html", "эйч ти эм эл"}, {"img", "ай эм джи"},
	{"ini", "ини"},          {"ipa", "ай пи эй"},    {"iso", "исо"},           {"jar", "джар"},
	{"jpeg", "джейп+эг"},    {"jpg", "джей пи джи"}, {"js", "джей эс"},        {"json", "джейсон"},
	{"log", "лог"},          {"md", "эм ди"},        {"mkv", "эм кей ви"},     {"mp3", "эм пэ три"},
	{"mp4", "эм пэ четыре"}, {"msi", "эм эс ай"},    {"odt", "о ди ти"},       {"ogg", "огг"},
	{"onnx", "оникс"},       {"pdf", "пи ди эф"},    {"png", "пи эн джи"},     {"py", "пи уай"},
	{"rar", "рар"},          {"rpm", "ар пи эм"},    {"rs", "ар эс"},          {"service", "сервис"},
	{"sh", "эс эйч"},        {"snap", "снэп"},       {"so", "эс о"},           {"svg", "эс ви джи"},
	{"sys", "сис"},          {"tar", "тар"},         {"toml", "томл"},         {"ts", "ти эс"},
	{"txt", "ти экс ти"},    {"wav", "вав"},         {"webm", "вэб эм"},       {"webp", "вэб пи"},
	{"xls", "икс эл эс"},    {"xlsx", "икс эл эс икс"}, {"xml", "икс эм эл"},  {"xz", "икс зэт"},
	{"yaml", "ямл"},         {"yml", "ямл"},         {"zip", "зип"},           {"zst", "зэт эс ти"},
};

static int ascii_alnum(uint32_t c)
{
	return rn_is_ascii_alpha(c) || (c >= '0' && c <= '9');
}

static int put_letters(rn_str *out, const uint32_t *s, size_t n)
{
	static const char *const NAMES[26] = {
		"эй", "би", "си", "ди", "и", "эф", "джи", "эйч", "ай", "джей", "кей", "эл", "эм",
		"эн", "о", "пи", "кью", "ар", "эс", "ти", "ю", "ви", "дабл ю", "икс", "уай", "зэт",
	};
	if (n == 2 && (s[0] | 0x20) == 'r' && (s[1] | 0x20) == 'u')
		return rn_str_utf8(out, "ру");   /* said as a word in Russian */
	/* the language of a locale: "en_US" is "эн ю эс", "de_DE" "дэ ди и" */
	if (n == 2 && s[0] == 'e' && s[1] == 'n')
		return rn_str_utf8(out, "эн");
	if (n == 2 && s[0] == 'd' && s[1] == 'e')
		return rn_str_utf8(out, "дэ");
	for (size_t i = 0; i < n; i++)
		if ((i && rn_str_putc(out, ' ') < 0) || rn_str_utf8(out, NAMES[(s[i] | 0x20) - 'a']) < 0)
			return -1;
	return 0;
}

/* "en_US", "de-DE" at i: its length, 0: not one */
static size_t locale_at(const uint32_t *s, size_t n, size_t i)
{
	static const char *const LANG[] = {
		"ar", "be", "cs", "da", "de", "el", "en", "es", "fi", "fr", "he", "hi", "it", "ja",
		"kk", "ko", "nb", "nl", "no", "pl", "pt", "ru", "sv", "tr", "uk", "zh",
	};
	if (n - i < 5 || (s[i + 2] != '_' && s[i + 2] != '-') || (i && ascii_alnum(s[i - 1])) ||
	    s[i + 3] < 'A' || s[i + 3] > 'Z' || s[i + 4] < 'A' || s[i + 4] > 'Z' ||
	    (n - i > 5 && ascii_alnum(s[i + 5])))
		return 0;
	for (size_t k = 0; k < sizeof LANG / sizeof *LANG; k++)
		if (s[i] == (uint32_t)LANG[k][0] && s[i + 1] == (uint32_t)LANG[k][1])
			return 5;
	return 0;
}

/* ".apk" at i: its length with the dot and the reading, 0: not one */
static size_t extension_at(const uint32_t *s, size_t n, size_t i, const char **reading, int *js)
{
	char a[10];
	size_t k = 0;
	int lower = 0, upper = 0;
	while (i + 1 + k < n && ascii_alnum(s[i + 1 + k]) && k < sizeof a - 1) {
		uint32_t c = s[i + 1 + k];
		lower |= c >= 'a' && c <= 'z';
		upper |= c >= 'A' && c <= 'Z';
		a[k++] = (char)(rn_is_ascii_alpha(c) ? c | 0x20 : c);
	}
	a[k] = 0;
	size_t e = i + 1 + k;
	if (!k || (lower && upper) || (e < n && (rn_py_isalpha(s[e]) || rn_py_isdigit(s[e]) || s[e] == '_')))
		return 0;
	for (size_t j = 0; j < sizeof EXTENSIONS / sizeof *EXTENSIONS; j++)
		if (!strcmp(a, EXTENSIONS[j].ext)) {
			*reading = EXTENSIONS[j].reading;
			*js = !strcmp(a, "js");
			return 1 + k;
		}
	return 0;
}

/* R75: the dot at i joins two Latin words, "build.profile".  The word before has two
 * letters or more ("e.g." is not one), the word after begins with two small letters
 * ("end.The" is a sentence with its space lost). */
static int dot_in_name(const uint32_t *s, size_t n, size_t i)
{
	size_t b = i, letters = 0;
	while (b && (ascii_alnum(s[b - 1]) || s[b - 1] == '_'))
		letters += rn_is_ascii_alpha(s[--b]);
	if (letters < 2 || (b && rn_py_isalpha(s[b - 1])) || n - i < 3 || s[i + 1] < 'a' ||
	    s[i + 1] > 'z' || s[i + 2] < 'a' || s[i + 2] > 'z')
		return 0;
	size_t e = i + 3;
	while (e < n && (ascii_alnum(s[e]) || s[e] == '_'))
		e++;
	return e == n || !rn_py_isalpha(s[e]);
}

/* R76: a Rust attribute at i, "#[optimize(size)]" or "#![...]", is read by its words
 * alone: its length, 0: not one, -1: no memory */
static long attribute_at(const uint32_t *s, size_t n, size_t i, rn_str *out)
{
	size_t b = i + 1;
	if (b < n && s[b] == '!')
		b++;
	if (n - b < 3 || s[b] != '[' || !(rn_is_ascii_alpha(s[b + 1]) || s[b + 1] == '_'))
		return 0;
	size_t e = b + 1;
	for (int depth = 1; e < n && e - b < 200 && s[e] != '\n'; e++)
		if (s[e] == '[')
			depth++;
		else if (s[e] == ']' && !--depth)
			break;
	if (e >= n || s[e] != ']')
		return 0;
	int space = 0, any = 0;
	for (size_t k = b + 1; k < e; k++) {
		if (nx_inset(s[k], U"()[]{}=\"': \t")) {
			space = 1;
			continue;
		}
		if (space && any && s[k] != ',' && rn_str_putc(out, ' ') < 0)
			return -1;
		space = 0;
		any = 1;
		if (rn_str_putc(out, s[k] == '_' ? ' ' : s[k]) < 0)
			return -1;
	}
	return (long)(e + 1 - i);
}

/* before the other stages: they turn the square brackets into round ones */
int rn_fix_attrs(const rn_str *in, rn_str *out)
{
	const uint32_t *s = in->s;
	size_t n = in->n;
	for (size_t i = 0; i < n;) {
		if (s[i] == '#') {
			long len = attribute_at(s, n, i, out);
			if (len < 0)
				return -1;
			if (len) {
				i += (size_t)len;
				continue;
			}
		}
		if (rn_str_putc(out, s[i++]) < 0)
			return -1;
	}
	return !out->s && rn_str_put(out, NULL, 0) < 0 ? -1 : 0;
}

/* R78: "OVF/OVA" at i: all the Latin abbreviations joined by slashes; the length, 0 if not.
 * "TCP/IP", "QEMU/KVM" and the like are one name and stay. */
static size_t slashed_at(const uint32_t *s, size_t n, size_t i)
{
	static const char *const NAMES[] = {"AC/DC", "TCP/IP", "UDP/IP", "QEMU/KVM", "GNU/LINUX"};
	size_t k = i, parts = 0;
	if (s[i] < 'A' || s[i] > 'Z' ||
	    (i && (rn_py_isalpha(s[i - 1]) || rn_py_isdigit(s[i - 1]) || nx_inset(s[i - 1], U"/._-\\"))))
		return 0;
	for (;;) {
		size_t a = k;
		while (k < n && s[k] >= 'A' && s[k] <= 'Z')
			k++;
		if (k - a < 2 || k - a > 6)
			return 0;
		parts++;
		if (k + 1 >= n || s[k] != '/' || s[k + 1] < 'A' || s[k + 1] > 'Z')
			break;
		k++;
	}
	if (parts < 2 || (k < n && (rn_py_isalpha(s[k]) || rn_py_isdigit(s[k]) || nx_inset(s[k], U"/_\\"))) ||
	    (k + 1 < n && s[k] == '.' && rn_py_isalpha(s[k + 1])))
		return 0;
	for (size_t j = 0; j < sizeof NAMES / sizeof *NAMES; j++) {
		size_t m = 0;
		while (i + m < k && NAMES[j][m] && s[i + m] == (uint32_t)NAMES[j][m])
			m++;
		if (i + m == k && !NAMES[j][m])
			return 0;
	}
	return k - i;
}

int rn_fix_files(const rn_str *in, rn_str *out)
{
	const uint32_t *s = in->s;
	size_t n = in->n;
	for (size_t i = 0; i < n;) {
		const char *reading = NULL;
		int js = 0, r = 0;
		size_t k;
		if (s[i] == '.' && (k = extension_at(s, n, i, &reading, &js))) {
			uint32_t prev = i ? s[i - 1] : ' ';
			/* after a number ("71-7.pdf") the dot stays: the numerals would agree
			 * with "точка" */
			int name = rn_py_isalpha(prev);
			if (name || rn_py_isspace(prev) || nx_inset(prev, U"([{«\"'„“—–-/,:;")) {
				/* "setup.exe" keeps its dot as a word, "Node.js" is one name */
				if (name)
					r = rn_str_utf8(out, js ? " " : " точка ");
				if (r >= 0)
					r = rn_str_utf8(out, reading);
				i += k;
				if (r < 0)
					return -1;
				continue;
			}
		}
		if ((rn_fixes & RN_FIX_LAT_CAPS) && (k = slashed_at(s, n, i))) {
			for (size_t j = i; j < i + k; j++)
				if ((s[j] == '/' ? rn_str_utf8(out, ", ") : rn_str_putc(out, s[j])) < 0)
					return -1;
			i += k;
			continue;
		}
		if (s[i] == '.' && (rn_fixes & RN_FIX_DOT_NAMES) && dot_in_name(s, n, i)) {
			if (rn_str_utf8(out, " точка ") < 0)
				return -1;
			i++;
			continue;
		}
		if ((k = locale_at(s, n, i))) {
			if (put_letters(out, s + i, 2) < 0 || rn_str_putc(out, ' ') < 0 ||
			    put_letters(out, s + i + 3, 2) < 0)
				return -1;
			i += k;
			continue;
		}
		/* "ru-voices": two words, the first as "ру" */
		if (n - i > 3 && ((s[i] == 'r' && s[i + 1] == 'u') || (s[i] == 'R' && s[i + 1] == 'U')) &&
		    s[i + 2] == '-' && rn_is_ascii_alpha(s[i + 3]) &&
		    (!i || (!rn_py_isalpha(s[i - 1]) && !rn_py_isdigit(s[i - 1]) && s[i - 1] != '.' &&
		            s[i - 1] != '-'))) {
			if (rn_str_utf8(out, "ру ") < 0)
				return -1;
			i += 3;
			continue;
		}
		if (s[i] == '_') {
			size_t e = i;
			while (e < n && s[e] == '_')
				e++;
			int left = i && ascii_alnum(s[i - 1]), right = e < n && ascii_alnum(s[e]);
			if (left || right) {
				if (left && right && rn_str_putc(out, ' ') < 0)
					return -1;
				i = e;
				continue;
			}
		}
		if (rn_str_putc(out, s[i++]) < 0)
			return -1;
	}
	return !out->s && rn_str_put(out, NULL, 0) < 0 ? -1 : 0;
}

/* ---- R79: designations ---- */

static int cyr_upper(uint32_t c) { return (c >= 0x410 && c <= 0x42f) || c == 0x401; }
static int cyr_lower(uint32_t c) { return (c >= 0x430 && c <= 0x44f) || c == 0x451; }
static int cyr(uint32_t c) { return cyr_upper(c) || cyr_lower(c); }
static uint32_t cyr_fold(uint32_t c)
{
	return c >= 0x410 && c <= 0x42f ? c + 0x20 : c == 0x401 ? 0x451 : c;
}
static int digit(uint32_t c) { return c >= '0' && c <= '9'; }

/* the word s[a..a+n) starts with stem, whatever its case */
static int starts(const uint32_t *s, size_t n, const char32_t *stem)
{
	size_t i = 0;
	while (stem[i] && i < n && cyr_fold(s[i]) == stem[i])
		i++;
	return !stem[i];
}

/* "пр." ends at e (the dot is s[e - 1]) */
static int pr_ends(const uint32_t *s, size_t e)
{
	return e >= 3 && s[e - 1] == '.' && cyr_fold(s[e - 2]) == U'р' &&
	       cyr_fold(s[e - 3]) == U'п' && (e == 3 || !word_char(s[e - 4]));
}

/* a number at i follows "проект…" or "пр.", alone or in a list: "проекта 941, 667Н и" */
static int after_project(const uint32_t *s, size_t i)
{
	for (int items = 0; items < 16;) {
		while (i && (s[i - 1] == ' ' || s[i - 1] == 0xa0 || s[i - 1] == ',' ||
		             s[i - 1] == U'№'))
			i--;
		if (!i)
			return 0;
		if (pr_ends(s, i))
			return 1;
		size_t a = i;
		while (a && word_char(s[a - 1]))
			a--;
		size_t n = i - a;
		if (!n)
			return 0;
		if (starts(s + a, n, U"проект"))
			return 1;
		if (digit(s[a]))
			items++;
		else if (!(n == 1 && cyr_fold(s[a]) == U'и') &&
		         !(n == 3 && starts(s + a, n, U"или")))
			return 0;
		i = a;
	}
	return 0;
}

/* a heading in capitals: "НА 5М ЭТАЖЕ" keeps its ordinal */
static int in_capitals(const uint32_t *s, size_t n, size_t i)
{
	size_t a = i, b = i;
	while (a && s[a - 1] != '\n')
		a--;
	while (b < n && s[b] != '\n')
		b++;
	int caps_word = 0;
	for (size_t j = a, run = 0; j < b; j++) {
		if (cyr_lower(s[j]))
			return 0;
		run = cyr_upper(s[j]) && (run || j == a || !word_char(s[j - 1])) ? run + 1 : 0;
		caps_word |= run >= 2;
	}
	return caps_word;
}

/* a ship or a project is named before i */
static int ships_before(const uint32_t *s, size_t i)
{
	static const char32_t *const stems[] = {
		U"проект",   U"корабл", U"лодк",    U"лодок",  U"подлод",    U"катер",
		U"крейсер",  U"фрегат", U"корвет",  U"эсмин",  U"тральщик",  U"ледокол",
		U"аппарат",  U"апл",    U"пларк",   U"рпксн",  U"мрк",       U"бпк",
	};
	for (size_t a = 0; a < i; a++) {
		if (!cyr(s[a]) || (a && cyr(s[a - 1])))
			continue;
		for (size_t k = 0; k < sizeof stems / sizeof *stems; k++)
			if (starts(s + a, i - a, stems[k]))
				return 1;
	}
	return 0;
}

/* "пр. 445Н", "корабли пр. 1144": the reading of "пр." at i, or NULL */
static const char *project_word(const uint32_t *s, size_t n, size_t i)
{
	if (i + 3 > n || !pr_ends(s, i + 3))
		return NULL;
	size_t j = i + 3, d = 0, c = 0;
	while (j < n && (s[j] == ' ' || s[j] == 0xa0))
		j++;
	while (j + d < n && digit(s[j + d]))
		d++;
	if (!d)
		return NULL;
	while (j + d + c < n && cyr_upper(s[j + d + c]))
		c++;
	size_t k = j + d + c;
	int index = c && c <= 5 && (k == n || !word_char(s[k]));
	if (!index) {
		/* "пр. 100-летия", "пр. 50 лет Октября" are avenues */
		if (d < 3 || (k < n && (s[k] == '-' || word_char(s[k]))))
			return NULL;
		size_t l = k;
		while (l < n && (s[l] == ' ' || s[l] == 0xa0))
			l++;
		if (starts(s + l, n - l, U"лет") || !ships_before(s, i))
			return NULL;
	}
	size_t e = i;
	while (e && (s[e - 1] == ' ' || s[e - 1] == 0xa0))
		e--;
	if (!e || s[e - 1] == '.' || s[e - 1] == '!' || s[e - 1] == '?' || s[e - 1] == '\n')
		return "проект";
	size_t a = e;
	while (a && word_char(s[a - 1]))
		a--;
	static const struct { const char32_t *prep; const char *reading; } forms[] = {
		{U"по", "проекту"}, {U"к", "проекту"},  {U"в", "проекте"},
		{U"во", "проекте"}, {U"на", "проекте"}, {U"о", "проекте"}, {U"об", "проекте"},
	};
	for (size_t f = 0; f < sizeof forms / sizeof *forms; f++) {
		size_t m = 0;
		while (forms[f].prep[m])
			m++;
		if (e - a == m && starts(s + a, m, forms[f].prep))
			return forms[f].reading;
	}
	return "проекта";
}

/* R79: "12М" is "12 эм", not the ordinal "12-м"; after "проект" or "пр." a capital after a
 * number is a letter ("445Н" is no newtons), and "пр." is "проект" there */
int rn_fix_designations(const rn_str *in, rn_str *out)
{
	const uint32_t *s = in->s;
	size_t n = in->n;
	for (size_t i = 0; i < n; i++) {
		if (cyr_fold(s[i]) == U'п' && (!i || !word_char(s[i - 1]))) {
			const char *word = project_word(s, n, i);
			if (word) {
				if (rn_str_utf8(out, word) < 0)
					return -1;
				i += 2; /* "пр." */
				continue;
			}
		}
		if (rn_str_putc(out, s[i]) < 0)
			return -1;
		if (!digit(s[i]) || i + 1 >= n || !cyr_upper(s[i + 1]) ||
		    (i + 2 < n && (word_char(s[i + 2]) || s[i + 2] == '-' || s[i + 2] == '\'')))
			continue;
		size_t a = i;
		while (a && digit(s[a - 1]))
			a--;
		if (a && (word_char(s[a - 1]) || s[a - 1] == '-' || s[a - 1] == '.' ||
		          s[a - 1] == ','))
			continue;
		uint32_t c = s[i + 1];
		/* these five are also the endings of ordinals */
		int ending = c == U'М' || c == U'Е' || c == U'Х' || c == U'Й' || c == U'Я';
		if (!(ending && !in_capitals(s, n, i)) && !after_project(s, a))
			continue;
		const char *name = rn_letter_name(c, 0);
		if (!name)
			continue;
		if (rn_str_putc(out, ' ') < 0 || rn_str_utf8(out, name) < 0)
			return -1;
		i++;
	}
	return !out->s && rn_str_put(out, NULL, 0) < 0 ? -1 : 0;
}

/* ---- R80: a range before a unit is "от … до …" ---- */

static int range_space(uint32_t c)
{
	return c == ' ' || c == 0xa0 || c == 0x2009 || c == 0x202f;
}

/* digits with an optional fraction at i: the end, i if there is no number */
static size_t number_end(const uint32_t *s, size_t n, size_t i)
{
	size_t j = i;
	while (j < n && digit(s[j]))
		j++;
	if (j > i && j + 1 < n && (s[j] == ',' || s[j] == '.') && digit(s[j + 1]))
		for (j++; j < n && digit(s[j]); j++)
			;
	return j;
}

static double number_value(const uint32_t *s, size_t a, size_t b)
{
	double v = 0, scale = 0;
	for (size_t i = a; i < b; i++)
		if (!digit(s[i]))
			scale = 1;
		else if (!scale)
			v = v * 10 + (s[i] - '0');
		else
			v += (s[i] - '0') / (scale *= 10);
	return v;
}

static int whole_number(const uint32_t *s, size_t a, size_t b)
{
	for (size_t i = a; i < b; i++)
		if (!digit(s[i]))
			return 0;
	return 1;
}

/* the units after which a range is read "от … до …": the index, -1 if none */
static const char32_t *const range_units[] = {
	U"сут", U"суток", U"кг", U"г",    U"мл",  U"мкл", U"л",   U"мг",  U"мкг", U"нг",  U"пг",
	U"ммоль", U"мкмоль", U"нмоль", U"моль", U"мм", U"см",  U"км",  U"нм",  U"мкм", U"м",
	U"мс",  U"мин", U"ч",   U"мес",  U"%",   U"°C",  U"°С",  U"Гц",  U"кГц", U"МГц", U"ГГц",
	U"Вт",  U"кВт", U"МВт", U"кВ",   U"дБ",  U"мА",  U"МЕ",  U"ЕД",
};

static int unit_at(const uint32_t *s, size_t n, size_t i, size_t *len)
{
	for (size_t u = 0; u < sizeof range_units / sizeof *range_units; u++) {
		const char32_t *w = range_units[u];
		size_t m = 0;
		while (w[m] && i + m < n && s[i + m] == w[m])
			m++;
		if (w[m] || (w[0] != '%' && i + m < n && word_char(s[i + m])))
			continue;
		/* "5-10 м. Пушкинская", "1998-99 г." */
		if (m == 1 && (w[0] == U'м' || w[0] == U'г') && i + m < n && s[i + m] == '.')
			continue;
		*len = m;
		return (int)u;
	}
	return -1;
}

/* the word before position i, lower case, is one of the space-separated list */
static int word_before_in(const uint32_t *s, size_t i, const char32_t *list)
{
	size_t e = i;
	while (e && (range_space(s[e - 1]) || s[e - 1] == '.'))
		e--;
	size_t a = e;
	while (a && word_char(s[a - 1]))
		a--;
	if (a == e)
		return e && s[e - 1] == 0x2116; /* "№ 3-5" */
	for (const char32_t *w = list; *w;) {
		size_t m = 0;
		while (w[m] && w[m] != ' ')
			m++;
		if (m == e - a) {
			size_t k = 0;
			while (k < m && cyr_fold(s[a + k]) == w[k])
				k++;
			if (k == m)
				return 1;
		}
		w += m + !!w[m];
	}
	return 0;
}

static int put_cardinal(rn_str *out, long v, enum n2w_case c, enum n2w_gender g)
{
	n2w_opts opt = N2W_DEFAULTS;
	char num[24], buf[512];
	opt.gcase = c;
	opt.gender = g;
	opt.fixes = rn_n2w_fixes;
	snprintf(num, sizeof num, "%ld", v);
	int r = n2w_ru_cardinal(num, opt, buf, sizeof buf);
	return rn_str_utf8(out, r < 0 || (size_t)r >= sizeof buf ? num : buf);
}

/* "сутки" has no singular: "одних суток", "двадцати одних", "трёх" (not "троих") */
static int put_days_gent(rn_str *out, long v)
{
	size_t from = out->n;
	if (put_cardinal(out, v, N2W_GENT, N2W_FEMN) < 0)
		return -1;
	size_t n = out->n - from;
	const uint32_t *w = out->s + from;
	if (n >= 5 && starts(w + n - 5, 5, U"одной")) {
		out->n -= 2;
		return rn_str_utf8(out, "их");
	}
	return 0;
}

/* "от A до B суток" at i, or with the dash as given: 0 nothing, else the end */
static size_t days_from_to(const uint32_t *s, size_t n, size_t i, long *a, long *b)
{
	if (i + 3 >= n || !starts(s + i, 3, U"от ") || (i && word_char(s[i - 1])))
		return 0;
	size_t l = i + 3, le = number_end(s, n, l);
	if (le == l || !whole_number(s, l, le) || le + 4 >= n || !starts(s + le, 4, U" до "))
		return 0;
	size_t r = le + 4, re = number_end(s, n, r);
	if (re == r || !whole_number(s, r, re) || re >= n || !range_space(s[re]))
		return 0;
	size_t len;
	int u = unit_at(s, n, re + 1, &len);
	if (u != 0 && u != 1)
		return 0;
	*a = (long)number_value(s, l, le);
	*b = (long)number_value(s, r, re);
	return re + 1 + len;
}

/* "94-704 мл/мин" at i: 0 if there is no such range, else the end of what was read */
static size_t unit_range(rn_str *out, const uint32_t *s, size_t n, size_t i, int *err)
{
	if (!digit(s[i]) ||
	    (i && (word_char(s[i - 1]) || s[i - 1] == '-' || s[i - 1] == 0x2013 ||
	           s[i - 1] == 0x2212 || s[i - 1] == '.' || s[i - 1] == ',' || s[i - 1] == '/' ||
	           s[i - 1] == '+' || s[i - 1] == 0xd7 || s[i - 1] == ':')))
		return 0;
	size_t le = number_end(s, n, i), d = le;
	int before = d < n && range_space(s[d]);
	d += before;
	if (d >= n || !(s[d] == '-' || s[d] == 0x2013 || s[d] == 0x2014 || s[d] == 0x2212))
		return 0;
	size_t r = d + 1;
	int after = r < n && range_space(s[r]);
	r += after;
	/* with spaces only a dash: "10 - 3" may be a difference */
	if (before != after || (before && s[d] != 0x2013 && s[d] != 0x2014))
		return 0;
	size_t re = number_end(s, n, r);
	if (re == r)
		return 0;
	if ((s[i] == '0' && le > i + 1 && digit(s[i + 1])) ||
	    (s[r] == '0' && re > r + 1 && digit(s[r + 1])))
		return 0;
	double x = number_value(s, i, le), y = number_value(s, r, re);
	size_t u_at = re + (re < n && range_space(s[re])), len;
	int u = u_at < n ? unit_at(s, n, u_at, &len) : -1;
	if (u < 0 || y <= x || (u == 3 && x >= 1800 && y <= 2100))
		return 0;
	int days = u < 2 && whole_number(s, i, le) && whole_number(s, r, re);
	int prep = word_before_in(s, i,
		U"в во на за через по до от с со к ко из у о об обо при около для без после свыше "
		U"более менее чем под над между перед стр с п пп ст гл ч рис табл номер страницы "
		U"пункты главы статьи счёт счетом");
	int during = word_before_in(s, i, U"течение протяжении порядка");
	if (days && (prep || during)) {
		/* "через одни — трое суток", "в течение одних — трёх суток" */
		long a = (long)x, b = (long)y;
		if (during) {
			*err = put_days_gent(out, a) < 0 || rn_str_utf8(out, " — ") < 0 ||
			       put_days_gent(out, b) < 0 || rn_str_utf8(out, " суток") < 0;
			return u_at + len;
		}
		if (a % 10 != 1 || a % 100 == 11 || !word_before_in(s, i, U"на за через по в"))
			return 0;
		*err = rn_str_utf8(out, "одни — ") < 0;
		if (!*err) {
			if (b >= 2 && b <= 4)
				*err = rn_str_utf8(out, b == 2 ? "двое" : b == 3 ? "трое" : "четверо") < 0;
			else
				*err = put_cardinal(out, b, N2W_ACCS, N2W_FEMN) < 0;
			*err = *err || rn_str_utf8(out, " суток") < 0;
		}
		return u_at + len;
	}
	if (prep || during)
		return 0;
	if (days) {
		*err = rn_str_utf8(out, "от ") < 0 || put_days_gent(out, (long)x) < 0 ||
		       rn_str_utf8(out, " до ") < 0 || put_days_gent(out, (long)y) < 0 ||
		       rn_str_utf8(out, " суток") < 0;
		return u_at + len;
	}
	int bad = rn_str_utf8(out, "от ") < 0;
	for (size_t k = i; !bad && k < le; k++)
		bad = rn_str_putc(out, s[k]) < 0;
	bad = bad || rn_str_utf8(out, " до ") < 0;
	for (size_t k = r; !bad && k < re; k++)
		bad = rn_str_putc(out, s[k]) < 0;
	bad = bad || rn_str_putc(out, ' ') < 0;
	/* "двух килограммов", not "килограмм" */
	if (!bad && (u == 2 || u == 3)) {
		long b = (long)y;
		int one = !whole_number(s, r, re) || (b % 10 == 1 && b % 100 != 11);
		bad = rn_str_utf8(out, u == 2 ? (one ? "килограмма" : "килограммов")
		                              : (one ? "грамма" : "граммов")) < 0;
	} else {
		for (size_t k = u_at; !bad && k < u_at + len; k++)
			bad = rn_str_putc(out, s[k]) < 0;
	}
	*err = bad;
	return u_at + len;
}

int rn_fix_ranges(const rn_str *in, rn_str *out)
{
	const uint32_t *s = in->s;
	size_t n = in->n;
	for (size_t i = 0; i < n;) {
		long a, b;
		int err = 0;
		size_t e = days_from_to(s, n, i, &a, &b);
		if (e) {
			if (rn_str_utf8(out, "от ") < 0 || put_days_gent(out, a) < 0 ||
			    rn_str_utf8(out, " до ") < 0 || put_days_gent(out, b) < 0 ||
			    rn_str_utf8(out, " суток") < 0)
				return -1;
			i = e;
			continue;
		}
		e = unit_range(out, s, n, i, &err);
		if (err)
			return -1;
		if (e) {
			i = e;
			continue;
		}
		if (rn_str_putc(out, s[i++]) < 0)
			return -1;
	}
	return !out->s && rn_str_put(out, NULL, 0) < 0 ? -1 : 0;
}

/* ---- R81: names of the sciences ---- */

static int has_word(const uint32_t *s, size_t n, const char32_t *stem)
{
	for (size_t i = 0; i < n; i++)
		if (starts(s + i, n - i, stem))
			return 1;
	return 0;
}

static int latin_upper(uint32_t c) { return c >= 'A' && c <= 'Z'; }

static const char *const latin_names[26] = {
	"эй", "би", "си", "ди", "и",  "эф", "джи", "эйч",     "ай", "джей", "кей", "эл", "эм",
	"эн", "о",  "пи", "кью", "ар", "эс", "ти",  "ю",       "ви", "дабл ю", "экс", "уай", "зет",
};

/* "2D6", "2C19" at i: the end, 0 if there is none */
static size_t isoform_end(const uint32_t *s, size_t n, size_t i)
{
	size_t j = i;
	while (j < n && j < i + 2 && digit(s[j]))
		j++;
	if (j == i || j >= n || !latin_upper(s[j]))
		return 0;
	size_t k = ++j;
	while (k < n && k < j + 2 && digit(s[k]))
		k++;
	return k == j || (k < n && word_char(s[k])) ? 0 : k;
}

static int put_isoform(rn_str *out, const uint32_t *s, size_t i, size_t e)
{
	size_t j = i;
	long a = 0, b = 0;
	while (digit(s[j]))
		a = a * 10 + (s[j++] - '0');
	const char *letter = latin_names[s[j++] - 'A'];
	while (j < e)
		b = b * 10 + (s[j++] - '0');
	return put_cardinal(out, a, N2W_NOMN, N2W_MASC) < 0 || rn_str_putc(out, ' ') < 0 ||
	               rn_str_utf8(out, letter) < 0 || rn_str_putc(out, ' ') < 0 ||
	               put_cardinal(out, b, N2W_NOMN, N2W_MASC) < 0
	           ? -1
	           : 0;
}

/* "S-флуоксетин": the word after the hyphen at i names a substance */
static int substance(const uint32_t *s, size_t n, size_t i)
{
	static const char32_t *const suffixes[] = {U"ин", U"ол", U"ид", U"ам", U"ен", U"он",
	                                           U"ил", U"мер"};
	static const char32_t *const endings[] = {U"",   U"а",  U"у",   U"ом", U"е",
	                                          U"ы",  U"ов", U"ами", U"ах"};
	size_t len = 0;
	while (i + len < n && cyr_lower(s[i + len]))
		len++;
	if (len < 7 || (i + len < n && word_char(s[i + len])) || starts(s + i, len, U"образ"))
		return 0;
	for (size_t x = 0; x < sizeof suffixes / sizeof *suffixes; x++)
		for (size_t y = 0; y < sizeof endings / sizeof *endings; y++) {
			size_t a = 0, b = 0;
			while (suffixes[x][a])
				a++;
			while (endings[y][b])
				b++;
			if (a + b < len && starts(s + i + len - a - b, a, suffixes[x]) &&
			    starts(s + i + len - b, b, endings[y]))
				return 1;
		}
	return 0;
}

/* R81: "цитохрома Р450" is "пэ четыреста пятьдесят"; "CYP2D6" has no amperes or coulombs;
 * "S-флуоксетин" has a pause after the letter; "t1/2" as "T1/2" */
int rn_fix_sciences(const rn_str *in, rn_str *out)
{
	const uint32_t *s = in->s;
	size_t n = in->n;
	int enzyme = has_word(s, n, U"цитохром") || has_word(s, n, U"фермент") ||
	             has_word(s, n, U"изофермент");
	int cyp = 0;
	for (size_t i = 0; !cyp && i + 3 <= n; i++)
		cyp = s[i] == 'C' && s[i + 1] == 'Y' && s[i + 2] == 'P';
	for (size_t i = 0; i < n;) {
		int start = !i || !word_char(s[i - 1]);
		if (start && (s[i] == 'P' || (s[i] == U'Р' && enzyme))) {
			size_t j = i + 1;
			j += j < n && (s[j] == '-' || range_space(s[j]));
			if (j + 3 <= n && s[j] == '4' && s[j + 1] == '5' && s[j + 2] == '0' &&
			    (j + 3 == n || !word_char(s[j + 3]))) {
				if (rn_str_utf8(out, "пэ четыреста пятьдесят") < 0)
					return -1;
				i = j + 3;
				continue;
			}
		}
		if (start && i + 3 < n && s[i] == 'C' && s[i + 1] == 'Y' && s[i + 2] == 'P') {
			size_t j = i + 3;
			j += j < n && (s[j] == '-' || range_space(s[j]));
			size_t e = isoform_end(s, n, j);
			if (e) {
				if (rn_str_utf8(out, "си уай пи ") < 0 || put_isoform(out, s, j, e) < 0)
					return -1;
				i = e;
				continue;
			}
		}
		if (start && (cyp || enzyme) && digit(s[i]) && (!i || s[i - 1] != '-')) {
			size_t e = isoform_end(s, n, i);
			if (e) {
				if (put_isoform(out, s, i, e) < 0)
					return -1;
				i = e;
				continue;
			}
		}
		if (start && (s[i] == 'R' || s[i] == 'S') && i + 2 < n && s[i + 1] == '-' &&
		    substance(s, n, i + 2)) {
			if (rn_str_utf8(out, s[i] == 'R' ? "ар, " : "эс, ") < 0)
				return -1;
			i += 2;
			continue;
		}
		if (start && s[i] == 't' && i + 3 < n && s[i + 1] == '1' && s[i + 2] == '/' &&
		    s[i + 3] == '2') {
			if (rn_str_putc(out, 'T') < 0)
				return -1;
			i++;
			continue;
		}
		if (rn_str_putc(out, s[i++]) < 0)
			return -1;
	}
	return !out->s && rn_str_put(out, NULL, 0) < 0 ? -1 : 0;
}
