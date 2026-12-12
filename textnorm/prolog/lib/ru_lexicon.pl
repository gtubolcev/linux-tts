%% BEGIN SWI HEADER
:- encoding(utf8).
:- module(ru_lexicon, [ ru_unit/2, ru_currency/3, ru_paradigm/3, ru_adj_form/4, ru_per/2,
                        ru_abbreviation/3, ru_letter_name/2, ru_latin_letter_name/2,
                        ru_word_acronym/2, ru_known_acronym/1, ru_month/3, ru_counter/1,
                        ru_prep_case/2, ru_filler/1, ru_symbol_word/2, ru_foreign/2,
                        ru_ordinal_noun/3, ru_compound_root/1, ru_scale_abbr/2 ]).
:- use_module(ru_chars).
:- set_prolog_flag(double_quotes, chars).
%% END SWI HEADER
/*  Russian lexicons.

    Nouns are given by declension class; ru_paradigm(Class, Stem, p(Sg, Pl))
    gives the six singular and six plural forms (nom gen dat acc ins prep).
    ru_unit(Written, u(Adjective, NounClass, Gender, After)): Adjective is
    none | adj(Stem, Type) ("квадратный"); After: fixed words ("Цельсия").
*/

% ---- declension ------------------------------------------------------------------

ru_paradigm(mh(S), _, p([S, G, D, S, I, P], [NP, GP, DP, NP, IP, PP])) :-
    a(S, "а", G), a(S, "у", D), a(S, "ом", I), a(S, "е", P),
    y(S, NP), a(S, "ов", GP), a(S, "ам", DP), a(S, "ами", IP), a(S, "ах", PP).
ru_paradigm(mh(S, GP), _, p(Sg, [NP, GP, DP, NP, IP, PP])) :-
    ru_paradigm(mh(S), _, p(Sg, [NP, _, DP, _, IP, PP])).
ru_paradigm(ms(S), _, p([N, G, D, N, I, P], [NP, GP, DP, NP, IP, PP])) :-
    a(S, "ь", N), a(S, "я", G), a(S, "ю", D), a(S, "ём", I), a(S, "е", P),
    a(S, "и", NP), a(S, "ей", GP), a(S, "ям", DP), a(S, "ями", IP), a(S, "ях", PP).
ru_paradigm(fa(S, GP), _, p([N, G, D, Ac, I, D], [G, GP, DP, G, IP, PP])) :-
    a(S, "а", N), y(S, G), a(S, "е", D), a(S, "у", Ac), ( hush(S) -> a(S, "ей", I) ; a(S, "ой", I) ),
    a(S, "ам", DP), a(S, "ами", IP), a(S, "ах", PP).
ru_paradigm(fy(S, GP), _, p([N, G, D, Ac, I, D], [G, GP, DP, G, IP, PP])) :-
    a(S, "я", N), a(S, "и", G), a(S, "е", D), a(S, "ю", Ac), a(S, "ей", I),
    a(S, "ям", DP), a(S, "ями", IP), a(S, "ях", PP).
ru_paradigm(fi(S), _, p([N, G, G, Ac, I, G], [G, GP, DP, G, IP, PP])) :-      % "калория"
    a(S, "я", N), a(S, "и", G), a(S, "ю", Ac), a(S, "ей", I),
    a(S, "й", GP), a(S, "ям", DP), a(S, "ями", IP), a(S, "ях", PP).
ru_paradigm(ind(W), _, p([W, W, W, W, W, W], [W, W, W, W, W, W])).
ru_paradigm(compound(C1, Sep, C2), G, p(Sg, Pl)) :-                       % "киловатт-час"
    ru_paradigm(C1, G, p(Sg1, Pl1)), ru_paradigm(C2, G, p(Sg2, Pl2)),
    nth1(1, Sg1, A), maplist(glue(A, Sep), Sg2, Sg), nth1(1, Sg1, A2), maplist(glue(A2, Sep), Pl2, Pl),
    Pl1 = Pl1.

glue(A, Sep, B, W) :- append([A, Sep, B], W).
a(S, E, W) :- append(S, E, W).
y(S, W) :- ( hush(S) ; velar(S) ), !, a(S, "и", W).
y(S, W) :- a(S, "ы", W).
velar(S) :- last(S, C), memberchk(C, "гкх").
hush(S) :- last(S, C), memberchk(C, "жшчщц").

%  Adjectives in units: hard ("квадратный") or velar ("кубический"); GN = m|f|pl.
ru_adj_form(adj(S, T), GN, C, W) :- adj_end(T, GN, Es), ru_case_ix(C, I), nth1(I, Es, E), a(S, E, W).
adj_end(hard, m, ["ый", "ого", "ому", "ый", "ым", "ом"]).
adj_end(hard, f, ["ая", "ой", "ой", "ую", "ой", "ой"]).
adj_end(hard, pl, ["ых", "ых", "ым", "ых", "ыми", "ых"]).
adj_end(velar, m, ["ий", "ого", "ому", "ий", "им", "ом"]).
adj_end(velar, f, ["ая", "ой", "ой", "ую", "ой", "ой"]).
adj_end(velar, pl, ["их", "их", "им", "их", "ими", "их"]).
ru_case_ix(nom, 1). ru_case_ix(gen, 2). ru_case_ix(dat, 3). ru_case_ix(acc, 4). ru_case_ix(ins, 5). ru_case_ix(prep, 6).

% ---- units ---------------------------------------------------------------------------

ru_unit("км", u(none, mh("километр"), m, [])).
ru_unit("м", u(none, mh("метр"), m, [])).
ru_unit("см", u(none, mh("сантиметр"), m, [])).
ru_unit("мм", u(none, mh("миллиметр"), m, [])).
ru_unit("мкм", u(none, mh("микрометр"), m, [])).
ru_unit("нм", u(none, mh("нанометр"), m, [])).
ru_unit("км²", u(adj("квадратн", hard), mh("километр"), m, [])).
ru_unit("м²", u(adj("квадратн", hard), mh("метр"), m, [])).
ru_unit("см²", u(adj("квадратн", hard), mh("сантиметр"), m, [])).
ru_unit("кв. м", u(adj("квадратн", hard), mh("метр"), m, [])).
ru_unit("кв.м", u(adj("квадратн", hard), mh("метр"), m, [])).
ru_unit("кв. км", u(adj("квадратн", hard), mh("километр"), m, [])).
ru_unit("м³", u(adj("кубическ", velar), mh("метр"), m, [])).
ru_unit("куб. м", u(adj("кубическ", velar), mh("метр"), m, [])).
ru_unit("см³", u(adj("кубическ", velar), mh("сантиметр"), m, [])).
ru_unit("га", u(none, mh("гектар"), m, [])).
ru_unit("кг", u(none, mh("килограмм"), m, [])).
ru_unit("г", u(none, mh("грамм"), m, [])).
ru_unit("гр", u(none, mh("грамм"), m, [])).
ru_unit("мг", u(none, mh("миллиграмм"), m, [])).
ru_unit("мкг", u(none, mh("микрограмм"), m, [])).
ru_unit("т", u(none, fa("тонн", "тонн"), f, [])).
ru_unit("ц", u(none, mh("центнер"), m, [])).
ru_unit("л", u(none, mh("литр"), m, [])).
ru_unit("мл", u(none, mh("миллилитр"), m, [])).
ru_unit("°C", u(none, mh("градус"), m, ["Цельсия"])).
ru_unit("℃", u(none, mh("градус"), m, ["Цельсия"])).
ru_unit("°F", u(none, mh("градус"), m, ["Фаренгейта"])).
ru_unit("°", u(none, mh("градус"), m, [])).
ru_unit("%", u(none, mh("процент"), m, [])).
ru_unit("‰", u(none, ind("промилле"), n, [])).
ru_unit("ч", u(none, mh("час"), m, [])).
ru_unit("мин", u(none, fa("минут", "минут"), f, [])).
ru_unit("сек", u(none, fa("секунд", "секунд"), f, [])).
ru_unit("мс", u(none, fa("миллисекунд", "миллисекунд"), f, [])).
ru_unit("Б", u(none, mh("байт"), m, [])).
ru_unit("КБ", u(none, mh("килобайт"), m, [])).
ru_unit("Кб", u(none, mh("килобайт"), m, [])).
ru_unit("МБ", u(none, mh("мегабайт"), m, [])).
ru_unit("Мб", u(none, mh("мегабайт"), m, [])).
ru_unit("ГБ", u(none, mh("гигабайт"), m, [])).
ru_unit("Гб", u(none, mh("гигабайт"), m, [])).
ru_unit("ТБ", u(none, mh("терабайт"), m, [])).
ru_unit("Тб", u(none, mh("терабайт"), m, [])).
ru_unit("Вт", u(none, mh("ватт", "ватт"), m, [])).
ru_unit("кВт", u(none, mh("киловатт", "киловатт"), m, [])).
ru_unit("МВт", u(none, mh("мегаватт", "мегаватт"), m, [])).
ru_unit("ГВт", u(none, mh("гигаватт", "гигаватт"), m, [])).
ru_unit("кВт·ч", u(none, compound(mh("киловатт", "киловатт"), "-", mh("час")), m, [])).
ru_unit("кВтч", u(none, compound(mh("киловатт", "киловатт"), "-", mh("час")), m, [])).
ru_unit("В", u(none, mh("вольт", "вольт"), m, [])).
ru_unit("кВ", u(none, mh("киловольт", "киловольт"), m, [])).
ru_unit("А", u(none, mh("ампер", "ампер"), m, [])).
ru_unit("мА", u(none, mh("миллиампер", "миллиампер"), m, [])).
ru_unit("мАч", u(none, compound(mh("миллиампер", "миллиампер"), "-", mh("час")), m, [])).
ru_unit("Гц", u(none, mh("герц", "герц"), m, [])).
ru_unit("кГц", u(none, mh("килогерц", "килогерц"), m, [])).
ru_unit("МГц", u(none, mh("мегагерц", "мегагерц"), m, [])).
ru_unit("ГГц", u(none, mh("гигагерц", "гигагерц"), m, [])).
ru_unit("дБ", u(none, mh("децибел"), m, [])).
ru_unit("ккал", u(none, fi("килокалори"), f, [])).
ru_unit("кал", u(none, fi("калори"), f, [])).
ru_unit("л.с.", u(adj("лошадин", hard), fa("сил", "сил"), f, [])).
ru_unit("атм", u(none, fa("атмосфер", "атмосфер"), f, [])).
ru_unit("бар", u(none, mh("бар"), m, [])).
ru_unit("шт", u(none, fa("штук", "штук"), f, [])).
ru_unit("шт.", u(none, fa("штук", "штук"), f, [])).
ru_unit("чел.", u(none, mh("человек", "человек"), m, [])).
ru_unit("км/ч", u(none, mh("километр"), m, ["в", "час"])).
ru_unit("м/с", u(none, mh("метр"), m, ["в", "секунду"])).
ru_unit("Мбит/с", u(none, mh("мегабит"), m, ["в", "секунду"])).
ru_unit("Гбит/с", u(none, mh("гигабит"), m, ["в", "секунду"])).
ru_unit("об/мин", u(none, mh("оборот"), m, ["в", "минуту"])).
ru_unit("ppm", u(none, ind("пи-пи-эм"), n, [])).
%  Latin unit symbols (code-switched text, the mix library): the same units.
ru_unit(L, U) :- ru_latin_unit(L, C), ru_unit(C, U).

%  Not read as units unless a number comes right before.
ru_per("ч", "час").

%  ru_currency(Written, u(...), SubunitClass)
ru_currency("₽", u(none, ms("рубл"), m, []), fa("копейк", "копеек")).
ru_currency("руб.", u(none, ms("рубл"), m, []), fa("копейк", "копеек")).
ru_currency("руб", u(none, ms("рубл"), m, []), fa("копейк", "копеек")).
ru_currency("р.", u(none, ms("рубл"), m, []), fa("копейк", "копеек")).
ru_currency("RUB", u(none, ms("рубл"), m, []), fa("копейк", "копеек")).
ru_currency("коп.", u(none, fa("копейк", "копеек"), f, []), none).
ru_currency("$", u(none, mh("доллар"), m, []), mh("цент")).
ru_currency("USD", u(none, mh("доллар"), m, []), mh("цент")).
ru_currency("долл.", u(none, mh("доллар"), m, []), mh("цент")).
ru_currency("€", u(none, ind("евро"), n, []), mh("цент")).
ru_currency("EUR", u(none, ind("евро"), n, []), mh("цент")).
ru_currency("£", u(none, mh("фунт"), m, ["стерлингов"]), mh("пенс")).
ru_currency("GBP", u(none, mh("фунт"), m, ["стерлингов"]), mh("пенс")).
ru_currency("¥", u(none, fa("иен", "иен"), f, []), none).
ru_currency("JPY", u(none, fa("иен", "иен"), f, []), none).
ru_currency("CNY", u(none, ms("юан"), m, []), none).
ru_currency("₴", u(none, fa("гривн", "гривен"), f, []), fa("копейк", "копеек")).
ru_currency("грн", u(none, fa("гривн", "гривен"), f, []), fa("копейк", "копеек")).
ru_currency("UAH", u(none, fa("гривн", "гривен"), f, []), fa("копейк", "копеек")).
ru_currency("₸", u(none, ind("тенге"), n, []), none).
ru_currency("тг", u(none, ind("тенге"), n, []), none).
ru_currency("KZT", u(none, ind("тенге"), n, []), none).
ru_currency("BYN", u(adj("белорусск", velar), ms("рубл"), m, []), fa("копейк", "копеек")).
ru_currency("CHF", u(none, mh("франк"), m, []), none).
ru_currency("₿", u(none, mh("биткоин"), m, []), none).
ru_currency("BTC", u(none, mh("биткоин"), m, []), none).

%  Scale abbreviations after numbers: "5 млн" -> "пять миллионов".
ru_scale_abbr("тыс.", 1000).
ru_scale_abbr("тыс", 1000).
ru_scale_abbr("млн", 1000000).
ru_scale_abbr("млн.", 1000000).
ru_scale_abbr("млрд", 1000000000).
ru_scale_abbr("млрд.", 1000000000).
ru_scale_abbr("трлн", 1000000000000).
ru_scale_abbr("трлн.", 1000000000000).

% ---- prepositions: the case of a number after them --------------------------------

ru_prep_case(W, C) :- ru_prep_case_(W, C), !.
ru_prep_case_(W, gen) :- memberchk(W, ["без", "для", "до", "из", "от", "у", "около", "после", "кроме",
    "вокруг", "против", "среди", "свыше", "более", "менее", "вместо", "возле", "порядка", "из-за",
    "больше", "меньше", "мимо", "вне", "внутри", "посреди", "ото", "изо", "безо"]).
ru_prep_case_(W, dat) :- memberchk(W, ["к", "ко", "благодаря", "согласно", "навстречу", "вопреки", "равно"]).
ru_prep_case_(W, acc) :- memberchk(W, ["через", "про", "на", "за", "сквозь", "спустя", "по", "во", "в"]).
ru_prep_case_(W, ins) :- memberchk(W, ["над", "под", "перед", "между", "с", "со", "надо", "подо", "передо"]).
ru_prep_case_(W, prep) :- memberchk(W, ["о", "об", "обо", "при"]).

% ---- abbreviations: ru_abbreviation(Written, Spoken, Context) ------------------------
%  Context: any | before_number | after_number | before_capital

ru_abbreviation("т.е.", "то есть", any).
ru_abbreviation("т. е.", "то есть", any).
ru_abbreviation("т.д.", "так далее", any).
ru_abbreviation("т. д.", "так далее", any).
ru_abbreviation("т.п.", "тому подобное", any).
ru_abbreviation("т. п.", "тому подобное", any).
ru_abbreviation("т.к.", "так как", any).
ru_abbreviation("т. к.", "так как", any).
ru_abbreviation("т.н.", "так называемый", any).
ru_abbreviation("т. н.", "так называемый", any).
ru_abbreviation("т.о.", "таким образом", any).
ru_abbreviation("т. о.", "таким образом", any).
ru_abbreviation("т.ч.", "том числе", any).
ru_abbreviation("т. ч.", "том числе", any).
ru_abbreviation("н.э.", "нашей эры", any).
ru_abbreviation("н. э.", "нашей эры", any).
ru_abbreviation("др.", "другие", any).
ru_abbreviation("пр.", "прочее", any).
ru_abbreviation("напр.", "например", any).
ru_abbreviation("ок.", "около", any).
ru_abbreviation("см.", "смотри", any).
ru_abbreviation("англ.", "английский", any).
ru_abbreviation("лат.", "латинский", any).
ru_abbreviation("рус.", "русский", any).
ru_abbreviation("проф.", "профессор", any).
ru_abbreviation("акад.", "академик", any).
ru_abbreviation("доц.", "доцент", any).
ru_abbreviation("канд.", "кандидат", any).
ru_abbreviation("д-р", "доктор", any).
ru_abbreviation("г-н", "господин", any).
ru_abbreviation("г-жа", "госпожа", any).
ru_abbreviation("тел.", "телефон", any).
ru_abbreviation("моб.", "мобильный", any).
ru_abbreviation("ред.", "редакция", any).
ru_abbreviation("изд.", "издательство", any).
ru_abbreviation("ж/д", "железнодорожный", any).
ru_abbreviation("им.", "имени", any).
ru_abbreviation("ул.", "улица", any).
ru_abbreviation("пл.", "площадь", any).
ru_abbreviation("просп.", "проспект", any).
ru_abbreviation("пер.", "переулок", any).
ru_abbreviation("обл.", "область", any).
ru_abbreviation("р-н", "район", any).
ru_abbreviation("пос.", "посёлок", any).
ru_abbreviation("дер.", "деревня", any).
ru_abbreviation("корп.", "корпус", any).
ru_abbreviation("стр.", "страница", before_number).
ru_abbreviation("с.", "страница", before_number).
ru_abbreviation("рис.", "рисунок", any).
ru_abbreviation("табл.", "таблица", any).
ru_abbreviation("гл.", "глава", any).
ru_abbreviation("ст.", "статья", before_number).
ru_abbreviation("п.", "пункт", before_number).
ru_abbreviation("ч.", "часть", before_number).
ru_abbreviation("д.", "дом", before_number).
ru_abbreviation("кв.", "квартира", before_number).
ru_abbreviation("т.", "том", before_number).
ru_abbreviation("вып.", "выпуск", any).
ru_abbreviation("№", "номер", any).
ru_abbreviation("г.", "город", before_capital).
ru_abbreviation("с.", "село", before_capital).
ru_abbreviation("мин.", "минут", after_number).
ru_abbreviation("сек.", "секунд", after_number).
ru_abbreviation("чел.", "человек", after_number).

% ---- letters --------------------------------------------------------------------------

ru_letter_name('А', "а"). ru_letter_name('Б', "бэ"). ru_letter_name('В', "вэ"). ru_letter_name('Г', "гэ").
ru_letter_name('Д', "дэ"). ru_letter_name('Е', "е"). ru_letter_name('Ё', "ё"). ru_letter_name('Ж', "жэ").
ru_letter_name('З', "зэ"). ru_letter_name('И', "и"). ru_letter_name('Й', "и краткое"). ru_letter_name('К', "ка").
ru_letter_name('Л', "эль"). ru_letter_name('М', "эм"). ru_letter_name('Н', "эн"). ru_letter_name('О', "о").
ru_letter_name('П', "пэ"). ru_letter_name('Р', "эр"). ru_letter_name('С', "эс"). ru_letter_name('Т', "тэ").
ru_letter_name('У', "у"). ru_letter_name('Ф', "эф"). ru_letter_name('Х', "ха"). ru_letter_name('Ц', "цэ").
ru_letter_name('Ч', "че"). ru_letter_name('Ш', "ша"). ru_letter_name('Щ', "ща"). ru_letter_name('Ъ', "твёрдый знак").
ru_letter_name('Ы', "ы"). ru_letter_name('Ь', "мягкий знак"). ru_letter_name('Э', "э"). ru_letter_name('Ю', "ю").
ru_letter_name('Я', "я").
ru_latin_letter_name('A', "эй"). ru_latin_letter_name('B', "би"). ru_latin_letter_name('C', "си").
ru_latin_letter_name('D', "ди"). ru_latin_letter_name('E', "и"). ru_latin_letter_name('F', "эф").
ru_latin_letter_name('G', "джи"). ru_latin_letter_name('H', "эйч"). ru_latin_letter_name('I', "ай").
ru_latin_letter_name('J', "джей"). ru_latin_letter_name('K', "кей"). ru_latin_letter_name('L', "эл").
ru_latin_letter_name('M', "эм"). ru_latin_letter_name('N', "эн"). ru_latin_letter_name('O', "оу").
ru_latin_letter_name('P', "пи"). ru_latin_letter_name('Q', "кью"). ru_latin_letter_name('R', "ар").
ru_latin_letter_name('S', "эс"). ru_latin_letter_name('T', "ти"). ru_latin_letter_name('U', "ю").
ru_latin_letter_name('V', "ви"). ru_latin_letter_name('W', "дабл-ю"). ru_latin_letter_name('X', "экс").
ru_latin_letter_name('Y', "уай"). ru_latin_letter_name('Z', "зед").

%  Acronyms read as words.
ru_word_acronym(A, S) :- ( nonvar(A) -> ru_wacr(A, S), ! ; ru_wacr_all(L), member(A-S, L) ).
ru_wacr_all(L) :- findall(A-S, ( ru_wacr_list(L0), member(A-S, L0) ), L).
ru_wacr(A, S) :- ru_wacr_list(L), memberchk(A-S, L).
ru_wacr_list(["ООН"-"оон", "НАТО"-"нато", "МИД"-"мид", "ГОСТ"-"гост", "ВУЗ"-"вуз",
    "ЗАГС"-"загс", "ГУМ"-"гум", "ЦУМ"-"цум", "ТАСС"-"тасс", "ОМОН"-"омон", "СПИД"-"спид", "ВАК"-"вак",
    "РАН"-"ран", "МХАТ"-"мхат", "ГЭС"-"гэс", "ТЭЦ"-"тэц", "ЖЭК"-"жэк", "ЮНЕСКО"-"юнеско", "ФИФА"-"фифа",
    "УЕФА"-"уефа", "НАСА"-"наса", "ОПЕК"-"опек", "ВОЗ"-"воз", "СМИ"-"сми", "ИГИЛ"-"игил", "ВИЧ"-"вич",
    "ЮАР"-"юар", "МЧС"-"эм че эс", "МГУ"-"эм гэ у", "СНГ"-"эс эн гэ", "США"-"сэ шэ а", "ЕГЭ"-"е гэ э",
    "ОГЭ"-"о гэ э", "НАТО"-"нато", "РЖД"-"эр жэ дэ", "ДНК"-"дэ эн ка", "АЭС"-"а эс",
    "NASA"-"наса", "NATO"-"нато", "FIFA"-"фифа", "UEFA"-"уефа", "IKEA"-"икеа", "COVID"-"ковид",
    "UNESCO"-"юнеско", "LED"-"лед", "WiFi"-"вай-фай"]).

%  Acronyms the ITN writes from letter names ("эм гэ у" -> "МГУ").
ru_known_acronym(A) :- memberchk(A, ["МГУ", "СНГ", "США", "РФ", "ФСБ", "ДТП", "ВВП", "ЧП", "ТВ", "ЖКХ", "МВД",
    "ГИБДД", "НДС", "ИНН", "СССР", "КПРФ", "ЛДПР", "ЕГЭ", "ОГЭ", "МВФ", "ОАЭ", "КНДР", "ФРГ", "ЕС", "ЦБ",
    "РЖД", "МЧС", "ДНК", "АЭС", "ВТБ", "МКС", "ТЭЦ", "ООО", "ОАО", "ЗАО", "ПАО", "ИП", "НКО", "ВКС",
    "СВО", "МТС", "РБК", "НТВ", "ОРТ", "РЕН", "СПбГУ", "МФЦ", "ЖК", "ТЦ", "ГД", "СФ", "КС", "ФНС"]), !.

% ---- months: ru_month(N, Nominative, Genitive) ------------------------------------------

ru_month(1, "январь", "января"). ru_month(2, "февраль", "февраля"). ru_month(3, "март", "марта").
ru_month(4, "апрель", "апреля"). ru_month(5, "май", "мая"). ru_month(6, "июнь", "июня").
ru_month(7, "июль", "июля"). ru_month(8, "август", "августа"). ru_month(9, "сентябрь", "сентября").
ru_month(10, "октябрь", "октября"). ru_month(11, "ноябрь", "ноября"). ru_month(12, "декабрь", "декабря").

%  Nouns an ordinal agrees with when it has no written suffix ("в 2024 году",
%  "XXI век"): ru_ordinal_noun(Stem, Gender, Paradigm).
ru_ordinal_noun("год", m, mh("год")).
ru_ordinal_noun("век", m, mh("век")).
ru_ordinal_noun("съезд", m, mh("съезд")).
ru_ordinal_noun("созыв", m, mh("созыв")).
ru_ordinal_noun("класс", m, mh("класс")).
ru_ordinal_noun("курс", m, mh("курс")).
ru_ordinal_noun("этаж", m, mh("этаж")).
ru_ordinal_noun("тысячелетие", n, ind("тысячелетие")).

%  Counted nouns (folded stems): a single number word before one is a quantity.
ru_counter(W) :- ru_counter_f(F, S), W = [F|_], append(S, _, W), !.
ru_counter_f(F, S) :- member(S, ["человек", "раз", "лет", "год", "месяц", "дн", "день", "недел", "час",
    "минут", "секунд", "штук", "страниц", "этаж", "мест", "балл", "очк", "гол", "участник", "студент",
    "дет", "ребен", "рубл", "копе", "доллар", "евро", "процент", "километр", "метр", "килограмм",
    "грамм", "литр", "тонн", "градус", "тысяч", "миллион", "миллиард", "сутк", "квартир", "дом",
    "книг", "школ", "город", "стран", "сотрудник", "работник", "жител", "случа", "вариант", "пункт",
    "шаг", "этап", "уровн", "вопрос", "задач", "попыт", "серии", "сери", "сезон", "матч", "игр",
    "побед", "поражени", "очков", "ход", "круг", "тур", "партий", "голос", "ден", "утр", "вечер", "ноч"]), S = [F|_].

ru_filler(W) :- memberchk(W, ["э", "ээ", "эээ", "э-э", "эм", "эмм", "мм", "ммм", "хм", "хмм", "а-а", "ааа", "м-м"]), !.

ru_symbol_word("&", "и").
ru_symbol_word("+", "плюс").
ru_symbol_word("=", "равно").
ru_symbol_word("×", "умножить на").
ru_symbol_word("÷", "разделить на").
ru_symbol_word("±", "плюс-минус").
ru_symbol_word("≈", "примерно").
ru_symbol_word("~", "около").
ru_symbol_word("§", "параграф").
ru_symbol_word("@", "собака").
ru_symbol_word("<", "меньше").
ru_symbol_word(">", "больше").
ru_symbol_word("≤", "меньше или равно").
ru_symbol_word("≥", "больше или равно").
ru_symbol_word("≠", "не равно").

%  Roots of compound adjectives after "N-" ("5-летний" -> "пятилетний").
ru_compound_root(R) :- memberchk(R, ["летн", "лети", "процентн", "этажн", "кратн", "комнатн", "тонн",
    "часов", "дневн", "месячн", "минутн", "граммов", "литров", "метров", "километров", "миллиметров",
    "местн", "серийн", "томн", "градусн", "сантиметров", "кратно", "летие", "тысячн", "дюймов",
    "ядерн", "битн", "мегапиксельн", "секундн", "недельн", "разов", "балльн", "уровнев", "ступенчат"]), !.

%  Foreign words read the Russian way (lowercase keys).
ru_foreign(W, R) :- ru_foreign_(W, R), !.
ru_foreign_("google", "гугл"). ru_foreign_("youtube", "ютуб"). ru_foreign_("facebook", "фейсбук").
ru_foreign_("instagram", "инстаграм"). ru_foreign_("whatsapp", "вотсап"). ru_foreign_("telegram", "телеграм").
ru_foreign_("twitter", "твиттер"). ru_foreign_("iphone", "айфон"). ru_foreign_("ipad", "айпад").
ru_foreign_("apple", "эппл"). ru_foreign_("microsoft", "майкрософт"). ru_foreign_("windows", "виндоус").
ru_foreign_("netflix", "нетфликс"). ru_foreign_("android", "андроид"). ru_foreign_("chatgpt", "чат джи пи ти").
ru_foreign_("openai", "опен эй ай"). ru_foreign_("linkedin", "линкедин"). ru_foreign_("spotify", "спотифай").
ru_foreign_("zoom", "зум"). ru_foreign_("skype", "скайп"). ru_foreign_("excel", "эксель").
ru_foreign_("powerpoint", "пауэрпойнт"). ru_foreign_("wi-fi", "вай-фай"). ru_foreign_("wifi", "вай-фай").
ru_foreign_("bluetooth", "блютус"). ru_foreign_("email", "имейл"). ru_foreign_("e-mail", "имейл").
ru_foreign_("online", "онлайн"). ru_foreign_("offline", "офлайн"). ru_foreign_("samsung", "самсунг").
ru_foreign_("xiaomi", "сяоми"). ru_foreign_("huawei", "хуавэй"). ru_foreign_("tesla", "тесла").
ru_foreign_("amazon", "амазон"). ru_foreign_("intel", "интел"). ru_foreign_("nvidia", "нвидиа").
ru_foreign_("mercedes", "мерседес"). ru_foreign_("volkswagen", "фольксваген"). ru_foreign_("toyota", "тойота").
ru_foreign_("coca-cola", "кока-кола"). ru_foreign_("mcdonald's", "макдоналдс"). ru_foreign_("starbucks", "старбакс").
ru_foreign_("playstation", "плейстейшн"). ru_foreign_("xbox", "иксбокс"). ru_foreign_("linux", "линукс").
ru_foreign_("macbook", "макбук"). ru_foreign_("tiktok", "тикток"). ru_foreign_("uber", "убер").
ru_foreign_("paypal", "пэйпал"). ru_foreign_("bitcoin", "биткоин"). ru_foreign_("blockchain", "блокчейн").
ru_foreign_("gmail", "джимейл"). ru_foreign_("outlook", "аутлук"). ru_foreign_("chrome", "хром").
ru_foreign_("firefox", "файрфокс"). ru_foreign_("python", "пайтон"). ru_foreign_("java", "джава").
ru_foreign_("javascript", "джаваскрипт"). ru_foreign_("github", "гитхаб"). ru_foreign_("startup", "стартап").
ru_foreign_("deadline", "дедлайн"). ru_foreign_("feedback", "фидбэк"). ru_foreign_("meeting", "митинг").
ru_foreign_("ok", "окей"). ru_foreign_("okay", "окей"). ru_foreign_("ikea", "икеа"). ru_foreign_("nike", "найк").
ru_foreign_("adidas", "адидас"). ru_foreign_("airbnb", "эйрбиэнби"). ru_foreign_("booking", "букинг").

%  Latin unit symbols (code-switched text, the mix library): the same units.
ru_latin_unit("km", "км"). ru_latin_unit("m", "м"). ru_latin_unit("cm", "см"). ru_latin_unit("mm", "мм").
ru_latin_unit("kg", "кг"). ru_latin_unit("g", "г"). ru_latin_unit("mg", "мг"). ru_latin_unit("t", "т").
ru_latin_unit("l", "л"). ru_latin_unit("ml", "мл"). ru_latin_unit("ha", "га"). ru_latin_unit("h", "ч").
ru_latin_unit("KB", "КБ"). ru_latin_unit("kB", "КБ"). ru_latin_unit("MB", "МБ"). ru_latin_unit("GB", "ГБ").
ru_latin_unit("TB", "ТБ"). ru_latin_unit("W", "Вт"). ru_latin_unit("kW", "кВт"). ru_latin_unit("MW", "МВт").
ru_latin_unit("V", "В"). ru_latin_unit("Hz", "Гц"). ru_latin_unit("kHz", "кГц"). ru_latin_unit("MHz", "МГц").
ru_latin_unit("GHz", "ГГц"). ru_latin_unit("dB", "дБ"). ru_latin_unit("km/h", "км/ч"). ru_latin_unit("m/s", "м/с").
ru_latin_unit("kWh", "кВтч"). ru_latin_unit("mAh", "мАч"). ru_latin_unit("kcal", "ккал").
