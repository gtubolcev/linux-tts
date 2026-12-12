%% BEGIN SWI HEADER
:- encoding(utf8).
:- module(ru_itn, [ ru_itn/3 ]).
:- use_module(lib/ru_chars).
:- use_module(lib/ru_numbers).
:- use_module(lib/ru_lexicon).
:- use_module(ru_tn).
:- set_prolog_flag(double_quotes, chars).
%% END SWI HEADER
/*  Russian inverse normalization: spoken words -> written text.

    ru_itn(+Options, +Chars, -Chars). Options: asr, fillers(drop),
    punctuate(true), asr_vocabulary(Words), currency_symbols(true).

    Generators propose written forms for the next words, longest first; a
    proposal is taken when TN reads it back as the same words, compared
    leniently: number words by value (any case or gender), other words by
    their stem ("пяти километров" = "пять километров"). ASR proposals
    ("полтора часа", "в половине третьего", "без пятнадцати три", digit by
    digit phone numbers) are taken as they are.

    Number words that are also other words, and single numbers below ten,
    stay words unless a counted noun or unit follows: "он один", "три
    сильнее", "три книги" -> "3 книги".
*/

ru_itn(Opts, In0, Out) :-
    ru_clean_input(In0, In),
    ( memberchk(asr, Opts) -> Mode = m(asr, Opts) ; Mode = m(strict, Opts) ),
    itn_items(In, Items0),
    ( memberchk(fillers(drop), Opts) -> drop_fillers(Items0, Items1) ; Items1 = Items0 ),
    ( Mode = m(asr, _), memberchk(asr_vocabulary(V), Opts) -> vocab_keys(V, VK), repair(Items1, VK, Items) ; Items = Items1 ),
    itn_go(Mode, [], Items, Parts),
    append(Parts, Out1), dedot(Out1, Out0),
    ( memberchk(punctuate(true), Opts) -> punctuate(Out0, Out) ; Out = Out0 ).

%  "100 руб." before the sentence's own full stop: one dot.
dedot([], []).
dedot([('.'), ('.'), ('.')|Cs], [('.'), ('.'), ('.')|Os]) :- !, dedot(Cs, Os).
dedot([('.'), ('.')|Cs], Os) :- !, dedot([('.')|Cs], Os).
dedot([C|Cs], [C|Os]) :- dedot(Cs, Os).

% ---- items -----------------------------------------------------------------------------

itn_items([], []).
itn_items([C|Cs], [I|Is]) :-
    (   word_char(C, Cs)
    ->  itn_word([C|Cs], W, Rest), ru_fold(W, K), I = w(W, K)
    ;   itn_sep([C|Cs], S, Rest), I = sep(S)
    ),
    itn_items(Rest, Is).
word_char(C, _) :- ru_letter(C), !.
word_char(C, _) :- ru_digit(C), !.
word_char(C, [N|_]) :- memberchk(C, "$€₽-−+"), ( ru_digit(N) ; ru_letter(N) ), !.
itn_word([C|Cs], [C|W], Rest) :- ( ru_letter(C) ; ru_digit(C) ; memberchk(C, "$€₽-−+%°²³") ), !, itn_word_more(Cs, W, Rest).
itn_word_more([C|Cs], [C|W], Rest) :- ( ru_letter(C) ; ru_digit(C) ; memberchk(C, "%°²³") ), !, itn_word_more(Cs, W, Rest).
itn_word_more([S, C|Cs], [S, C|W], Rest) :-
    memberchk(S, ".,:/-'’"), ( ru_letter(C) ; ru_digit(C) ), !, itn_word_more(Cs, W, Rest).
itn_word_more(Cs, [], Cs).
itn_sep([C|Cs], [C|S], Rest) :- ( Cs = [N|R1], \+ word_char(N, R1) -> itn_sep(Cs, S, Rest) ; S = [], Rest = Cs ).
spaces([C]) :- ru_space(C).
spaces([C|Cs]) :- ru_space(C), spaces(Cs).

drop_fillers([], []).
drop_fillers([w(_, K)|Is], Out) :- ru_filler(K), !,
    ( Is = [sep(S)|Is1], spaces(S) -> drop_fillers(Is1, Out) ; drop_fillers(Is, Out) ).
drop_fillers([I|Is], [I|Os]) :- drop_fillers(Is, Os).

% ---- the walk ----------------------------------------------------------------------------

itn_go(_, _, [], []).
itn_go(Mode, Prev, [sep(S)|Is], [S|Ps]) :- !, itn_go(Mode, Prev, Is, Ps).
itn_go(Mode, Prev, Is, [Out|Ps]) :-
    run(Is, Ks),
    cands(Mode, Prev, Ks, Cands),
    (   member(c(Len, W0, Kind), Cands), length(Span, Len), append(Span, _, Ks),
        next_key(Is, Len, Next), accept(Kind, Prev, Span, Next, W0)
    ->  Is = [w(O1, _)|_], keep_case(O1, W0, Out)
    ;   Is = [w(O, _)|_], Len = 1, Out = O
    ),
    drop(Len, Is, Rest),
    length(Used, Len), append(Used, _, Ks), reverse(Used, UR), append(UR, Prev, Prev1),
    itn_go(Mode, Prev1, Rest, Ps).

keep_case([C|_], [L|Ws], [U|Ws]) :- ru_upper_letter(C), ru_lower_letter(L), !, ru_upper_char(L, U).
keep_case(_, W, W).

run([w(_, K)|Is], [K|Ks]) :-
    ( Is = [sep(S), w(_, _)|_], spaces(S) -> Is = [_|Is1], run(Is1, Ks) ; Ks = [] ).
drop(0, Is, Is) :- !.
drop(1, [w(_, _)|Is], Is) :- !.
drop(N, [w(_, _), sep(_)|Is], Rest) :- N1 is N - 1, drop(N1, Is, Rest).
next_key(Is, Len, Next) :-
    drop(Len, Is, Rest), ( Rest = [sep(S), w(_, K)|_], spaces(S) -> Next = K ; Next = none ).

accept(t, _, _, _, _) :- !.
accept(c, Prev, Span, Next, W) :- readback(Prev, Span, Next, W).

%  TN of [previous word] + proposal + [next word] reads like the spoken words.
readback(Prev, Span, Next, W) :-
    ( Prev = [P|_], P \== [], \+ ru_all_digits(P) -> Pre = [P] ; Pre = [] ),
    ( Next == none -> Post = [] ; Post = [Next] ),
    append([Pre, Span, Post], Want),
    ( Pre = [P1] -> append(P1, " ", PS) ; PS = [] ),
    ( Post = [N1] -> append(" ", N1, NS) ; NS = [] ),
    append([PS, W, NS], In),
    member(O, [[], [date_case=nom], [range_style=from_to]]),
    catch(ru_normalize(O, In, Spoken), _, fail),
    words(Spoken, Got), like_all(Got, Want), !.

words(Cs, Ws) :- ru_split_spaces(Cs, Ws0), keys(Ws0, Ws).
keys([], []).
keys([W|Ws], Ks) :- ru_fold(W, K0), strip(K0, K), ( K == [] -> Ks = Ks1 ; Ks = [K|Ks1] ), keys(Ws, Ks1).
strip(K0, K) :- strip_f(K0, K1), reverse(K1, R1), strip_f(R1, R2), reverse(R2, K).
strip_f([C|Cs], K) :- memberchk(C, ".,;:!?\"«»“”()—"), !, strip_f(Cs, K).
strip_f(Cs, Cs).

like_all([], []).
like_all([A|As], [B|Bs]) :- like(A, B), like_all(As, Bs).
like(A, A) :- !.
like(A, B) :- ru_num_word(A, V, K), !, ru_num_word(B, V, K).
like(A, B) :- phrase(ru_ordinal(V, _, _), [A]), !, phrase(ru_ordinal(V, _, _), [B]).
like(A, B) :- \+ ru_num_word(B, _, _), \+ phrase(ru_ordinal(_, _, _), [B]),
    common_prefix(A, B, N), length(A, LA), length(B, LB), M is max(3, min(LA, LB) - 3), N >= M.
common_prefix([X|Xs], [X|Ys], N) :- !, common_prefix(Xs, Ys, N0), N is N0 + 1.
common_prefix(_, _, 0).

cands(Mode, Prev, Ks, Cands) :-
    findall(L-c(L, W, K), ( cand(Mode, Prev, Ks, L, W, K), L >= 1 ), Ps0),
    neg(Ps0, N0), keysort(N0, N1), neg(N1, Ps), findall(C, member(_-C, Ps), Cands).
neg([], []).
neg([K-V|T], [K1-V|T1]) :- K1 is -K, neg(T, T1).

len(Ks, Rest, L) :- length(Ks, A), length(Rest, B), L is A - B.

% ---- quantities --------------------------------------------------------------------------

%  qty(Ks, Written, Kind, Rest): Kind = int(N) | dec | scaled(N)
qty(Ks, Q, dec, Rest) :-                                  % "две целых пять десятых"
    card(Ks, I, R1), R1 = [CW|R2], memberchk(CW, ["целая", "целых", "целой", "целую", "целыми", "целым"]),
    card(R2, F, [DW|Rest]), denom_word(DW, P),
    number_chars(F, FC0), length(FC0, FL), FL =< P, pad(FC0, P, FC),
    number_chars(I, IC), append(IC, [(',')|FC], Q).
qty(Ks, Q, dec, Rest) :-                                  % "три запятая один четыре"
    card(Ks, I, ["запятая"|R1]), digit_words(R1, Ds, Rest), Ds \== [],
    number_chars(I, IC), append(IC, [(',')|Ds], Q).
qty(Ks, Q, Kind, Rest) :-
    card(Ks, N, Rest), \+ Rest = ["целая"|_], \+ Rest = ["целых"|_], \+ Rest = ["запятая"|_],
    int_written(Ks, Rest, N, Q, Kind).
qty([D|Rest], D, int(N), Rest) :- ru_all_digits(D), number_chars(N, D).
qty([D|Rest], D, dec, Rest) :- append(A, [(',')|B], D), ru_all_digits(A), ru_all_digits(B).

denom_word(W, P) :- member(P-V, [1-10, 2-100, 3-1000]), ru_num_word_ord(V, W), !.
ru_num_word_ord(V, W) :- phrase(ru_ordinal(V, _, _), [W]).
pad(Cs, N, Out) :- length(Cs, L), ( L >= N -> Out = Cs ; pad(['0'|Cs], N, Out) ).

%  A cardinal at the front, longest first (all prefixes that parse).
card(Ks, N, Rest) :-
    findall(RL-s(N0, R0), ( prefix(Ks, 12, Pre, R0), phrase(ru_cardinal(N0), Pre), length(R0, RL) ), L0),
    keysort(L0, L1), member(_-s(N, Rest), L1).
card([D|Rest], N, Rest) :- ru_all_digits(D), number_chars(N, D).
card([D, S|Rest], N, Rest) :-                             % ASR: "5 тысяч"
    ru_all_digits(D), number_chars(K, D), K < 1000, ru_num_word(S, Sc, scale), N is K * Sc.
prefix(Ks, Max, [W|Pre], Rest) :-
    Max > 0, Ks = [W|Ks1], ru_num_word(W, _, _),
    M1 is Max - 1, ( Pre = [], Rest = Ks1 ; prefix(Ks1, M1, Pre, Rest) ).

digit_words([K|Ks], [D|Ds], Rest) :-
    ru_num_word(K, V, Kind), memberchk(Kind, [unit, zero]), number_chars(V, [D]),
    ( digit_words(Ks, Ds, Rest) -> true ; Ds = [], Rest = Ks ).

%  "два миллиона" -> "2 млн"; 10 000 and more with spaces.
int_written(Ks, Rest, N, Q, Kind) :-
    append(Span, Rest, Ks), last(Span, LastW),
    (   ru_num_word(LastW, S, scale), S >= 1000000, N mod S =:= 0, K is N // S, K < 1000
    ->  number_chars(K, KC), scale_abbr(S, SA), append([KC, " ", SA], Q), Kind = scaled(N)
    ;   number_chars(N, NC), ( N >= 10000 -> ru_group_digits(NC, Q) ; Q = NC ), Kind = int(N)
    ).
scale_abbr(1000000, "млн"). scale_abbr(1000000000, "млрд"). scale_abbr(1000000000000, "трлн").

% ---- generators ------------------------------------------------------------------------------

cand(m(asr, _), Prev, Ks, L, W, t) :- asr_cand(Prev, Ks, L, W).
cand(_, _, Ks, L, W, c) :- g_phone(Ks, L, W).
cand(_, _, Ks, L, W, c) :- g_date(Ks, L, W).
cand(_, Prev, Ks, L, W, c) :- g_time(Prev, Ks, L, W).
cand(_, Prev, Ks, L, W, c) :- g_score(Prev, Ks, L, W).
cand(m(_, O), _, Ks, L, W, c) :- g_money(O, Ks, L, W).
cand(_, _, Ks, L, W, c) :- g_unit(Ks, L, W).
cand(_, _, Ks, L, W, c) :- g_year(Ks, L, W).
cand(_, _, Ks, L, W, c) :- g_ordinal(Ks, L, W).
cand(_, _, Ks, L, W, c) :- g_fraction(Ks, L, W).
cand(_, _, Ks, L, W, c) :- g_math(Ks, L, W).
cand(_, Prev, Ks, L, W, c) :- g_signed(Prev, Ks, L, W).
cand(_, Prev, Ks, L, W, c) :- g_plain(Prev, Ks, L, W).
cand(_, _, Ks, L, W, c) :- g_acronym(Ks, L, W).

%  Plain numbers, with the ambiguity policy.
g_plain(Prev, Ks, L, W) :-
    qty(Ks, W, Kind, Rest), len(Ks, Rest, L),
    \+ ( L =:= 1, Ks = [K|_], ru_all_digits(K) ),
    ( Kind == dec -> true ; plain_ok(Prev, Ks, L, Rest) ).
plain_ok(_, _, L, _) :- L >= 2, !.
plain_ok(Prev, [W|_], 1, Rest) :-
    ru_num_word(W, V, _),
    (   V =:= 1 -> fail
    ;   ( V < 10 ; memberchk(W, ["три", "сорок", "сто"]) ) -> ( counted(Rest) -> true ; context(Prev) )
    ;   true
    ).
counted([N|_]) :- ( ru_counter(N) -> true ; unit_word(N, _, _) -> true ; month_gen(N) ).
context([P|_]) :- memberchk(P, ["номер", "страница", "страницу", "странице", "дом", "квартира", "квартиру",
    "глава", "пункт", "статья", "статьи", "класс", "автобус", "маршрут", "минус", "плюс", "около"]).
month_gen(W) :- ru_month(_, _, G), ru_fold(G, W), !.

% ---- phones: "плюс семь четыреста девяносто пять сто двадцать три сорок пять шестьдесят семь" -----

g_phone(Ks, L, W) :-
    (   Ks = ["плюс", CW|K1], ru_num_word(CW, C, unit) -> number_chars(C, CC), append(["+", CC, " "], Pre)
    ;   Ks = ["восемь"|K1], Pre = "8 "
    ),
    groups([3, 3, 2, 2], K1, Gs, Rest),
    Gs = [A, B, C2, D], append([Pre, A, " ", B, "-", C2, "-", D], W),
    len(Ks, Rest, L).
groups([], Rest, [], Rest).
groups([N|Ns], Ks, [G|Gs], Rest) :- group(N, Ks, G, R1), groups(Ns, R1, Gs, Rest).
group(N, ["ноль"|Ks], ['0'|G], Rest) :- N > 1, N1 is N - 1, group(N1, Ks, G, Rest).
group(N, Ks, G, Rest) :- card(Ks, V, Rest), number_chars(V, G), length(G, N).

% ---- dates: "пятнадцатого марта две тысячи двадцать четвёртого года" -> "15 марта 2024 года" ------

g_date(Ks, L, W) :-
    phrase(ru_ordinal(D, n, _), Ks, [MW|R1]), D >= 1, D =< 31, month_gen(MW),
    number_chars(D, DC), month_written(MW, MC),
    (   phrase(ru_ordinal(Y, m, _), R1, [GW|Rest]), Y >= 1000, append("год", _, GW)
    ->  number_chars(Y, YC), append([DC, " ", MC, " ", YC, " ", GW], W)
    ;   Rest = R1, append([DC, " ", MC], W)
    ),
    len(Ks, Rest, L).
g_date(Ks, L, W) :-                                        % "с первого по пятнадцатое мая"
    phrase(ru_ordinal(D, n, _), Ks, [P|R1]), memberchk(P, ["по", "до"]), D >= 1, D =< 31,
    phrase(ru_ordinal(D2, n, _), R1, [MW|Rest]), D2 >= 1, D2 =< 31, month_gen(MW),
    number_chars(D, DC), number_chars(D2, D2C), month_written(MW, MC),
    append([DC, " ", P, " ", D2C, " ", MC], W), len(Ks, Rest, L).
month_written(MW, MW).

%  Years: "в две тысячи двадцать четвёртом году" -> "в 2024 году"
g_year(Ks, L, W) :-
    phrase(ru_ordinal(Y, m, _), Ks, [GW|Rest]), Y >= 1000, Y =< 2200, append("год", _, GW),
    number_chars(Y, YC), append([YC, " ", GW], W), len(Ks, Rest, L).
g_year(Ks, L, W) :-                                        % "тысяча девятьсот девяностых годах" -> "1990-х годах"
    phrase(ru_ordinal(Y, pl, _), Ks, [GW|Rest]), Y >= 1000, append("год", _, GW),
    len(Ks, [GW|Rest], OL), length(OW, OL), append(OW, _, Ks), last(OW, Ow),
    ru_ord_suffix(Ow, S), number_chars(Y, YC), append([YC, "-", S, " ", GW], W), len(Ks, Rest, L).

% ---- times: "в четырнадцать тридцать" -> "в 14:30" ------------------------------------------------

g_time(Prev, Ks, L, W) :-
    Prev = [P|_], memberchk(P, ["в", "во", "с", "со", "до", "к", "после", "около", "от", "на"]),
    card(Ks, H, R1), H =< 24, R1 \== [],
    minutes(R1, MC, Rest),
    number_chars(H, HC), append([HC, ":", MC], W), len(Ks, Rest, L).
minutes(["ноль-ноль"|R], "00", R).
minutes(["ноль", "ноль"|R], "00", R).
minutes(["ноль"|Ks], ['0', D], R) :- card(Ks, M, R), M >= 1, M =< 9, number_chars(M, [D]).
minutes(Ks, MC, R) :- card(Ks, M, R), M >= 10, M =< 59, number_chars(M, MC).

%  "со счётом три один" -> "со счётом 3:1"
g_score([P|_], Ks, L, W) :-
    memberchk(P, ["счет", "счетом", "счета", "матч"]),
    card(Ks, A, R1), A < 100, card(R1, B, Rest), B < 100, \+ R1 = Ks,
    number_chars(A, AC), number_chars(B, BC), append([AC, ":", BC], W), len(Ks, Rest, L).

% ---- money: "сто рублей" -> "100 руб.", "двенадцать рублей пятьдесят копеек" -> "12,50 руб." -------

g_money(O, Ks, L, W) :-
    qty(Ks, Q, Kind, [CW|R1]), money_word(CW, Cur),
    (   Kind = int(_), card(R1, K, [KW|Rest]), K >= 1, K =< 99,
        ( Cur == rub -> append("копе", _, KW) ; append("цент", _, KW) )
    ->  ( K < 10 -> KC = ['0'|KC0], number_chars(K, KC0) ; number_chars(K, KC) ), append([Q, ",", KC], Q2)
    ;   Rest = R1, Q2 = Q
    ),
    money_written(O, Cur, Q2, W), len(Ks, Rest, L).
money_word(W, rub) :- append("рубл", _, W), !.
money_word(W, usd) :- append("доллар", _, W), !.
money_word("евро", eur).
money_written(_, rub, Q, W) :- append(Q, " руб.", W).
money_written(_, usd, Q, W) :- append("$", Q, W).
money_written(_, eur, Q, W) :- append("€", Q, W).

% ---- units: "пять километров" -> "5 км", "десять процентов" -> "10%" ------------------------------------

g_unit(Ks0, L, W) :-
    ( Ks0 = [S|Ks], memberchk(S-SC, ["минус"-"-", "плюс"-"+"]) -> Sign = SC ; Ks = Ks0, Sign = [] ),
    qty(Ks, Q0, _, R1), unit_spoken(R1, Wr, Rest),
    ( Sign == [] -> true ; Wr = ['°'|_] ),
    append(Sign, Q0, Q),
    (   Wr = ['%'|_] -> append(Q, Wr, W)
    ;   Wr = ['°'] -> append(Q, Wr, W)
    ;   append([Q, " ", Wr], W)
    ),
    len(Ks0, Rest, L).
g_unit(Ks, L, W) :-                                         % "сто километров в час" -> "100 км/ч"
    qty(Ks, Q, _, R1), unit_spoken(R1, Wr, ["в", PW|Rest]),
    memberchk(PW-PS, ["час"-"ч", "секунду"-"с"]),
    append([Q, " ", Wr, "/", PS], W), len(Ks, Rest, L).

%  A unit spoken after a number (any case): written form; time units stay words.
unit_spoken([A, N|Rest], Wr, Rest) :-
    append("квадратн", _, A), unit_word(N, U, _), memberchk(U-Wr, ["м"-"м²", "км"-"км²", "см"-"см²"]), !.
unit_spoken([A, N|Rest], Wr, Rest) :-
    append("кубическ", _, A), unit_word(N, U, _), memberchk(U-Wr, ["м"-"м³", "см"-"см³"]), !.
unit_spoken([N, "цельсия"|Rest], "°C", Rest) :- unit_word(N, "°", _), !.
unit_spoken([N|Rest], Wr, Rest) :- unit_word(N, Wr, _), \+ time_unit(Wr).
time_unit(U) :- memberchk(U, ["ч", "мин", "сек", "мс"]).

%  unit_word(+SpokenForm, -Written, -Unit): every case form of every unit noun.
unit_word(W, Wr, U) :-
    W = [F|_], unit_written(Wr), ru_unit(Wr, U), U = u(none, NC, G, []),
    ru_paradigm(NC, G, p(Sg, Pl)), Sg = [N1|_], N1 = [F|_],
    ( member(X, Sg) ; member(X, Pl) ), ru_fold(X, W), !.
unit_written(W) :- member(W, ["км", "м", "см", "мм", "кг", "г", "мг", "т", "л", "мл", "%", "°", "га",
    "ч", "мин", "сек", "КБ", "МБ", "ГБ", "ТБ", "кВт", "МВт", "Вт", "В", "Гц", "кГц", "МГц", "ГГц", "дБ"]).

% ---- ordinals: "двадцать первом веке" -> "XXI веке", "пятом этаже" -> "5-м этаже" -----------------------

g_ordinal(Ks, L, W) :-
    phrase(ru_ordinal(N, _, _), Ks, Rest), len(Ks, Rest, L),
    length(OW, L), append(OW, _, Ks), last(OW, Ow),
    (   Rest = [NW|_], append("век", _, NW) -> roman(N, RN), W = RN
    ;   ( L >= 2 -> true ; N >= 10 -> true ; Rest = [NW|_], ord_noun(NW) ),
        ru_ord_suffix(Ow, S), number_chars(N, NC), append([NC, "-", S], W)
    ).
ord_noun(W) :- member(S, ["этаж", "класс", "курс", "мест", "номер", "ряд", "пункт", "раунд", "тур",
    "сезон", "период", "квартал", "ден", "день", "линия", "линии", "очеред", "попыт", "сторон"]), append(S, _, W), !.
roman(N, R) :-
    member(V-S, [1000-"M", 900-"CM", 500-"D", 400-"CD", 100-"C", 90-"XC", 50-"L", 40-"XL",
                 10-"X", 9-"IX", 5-"V", 4-"IV", 1-"I"]),
    N >= V, !, N1 is N - V, ( N1 =:= 0 -> R = S ; roman(N1, R1), append(S, R1, R) ).

% ---- fractions and arithmetic -------------------------------------------------------------------------------

g_fraction(Ks, L, W) :-                                    % "три четвёртых" -> "3/4"
    card(Ks, A, [DW|Rest]), A >= 1, phrase(ru_ordinal(B, GN, _), [DW]), memberchk(GN, [f, pl]), B >= 2, B > A,
    B =\= 10, B =\= 100, B =\= 1000,
    number_chars(A, AC), number_chars(B, BC), append([AC, "/", BC], W), len(Ks, Rest, L).
g_math(Ks, L, W) :-
    card(Ks, A, [OpW|R1]), memberchk(OpW-Op, ["плюс"-"+", "минус"-"-", "умножить"-"×", "разделить"-"/"]),
    ( memberchk(OpW, ["умножить", "разделить"]) -> R1 = ["на"|R2] ; R2 = R1 ),
    card(R2, B, R3),
    number_chars(A, AC), number_chars(B, BC), append([AC, " ", Op, " ", BC], W0),
    ( R3 = ["равно"|R4], card(R4, C, Rest) -> number_chars(C, CC), append([W0, " = ", CC], W) ; W = W0, Rest = R3 ),
    len(Ks, Rest, L).
g_signed(Prev, [S|Ks], L, W) :-
    memberchk(S-SC, ["минус"-('-'), "плюс"-('+')]),
    \+ ( Prev = [P|_], ( ru_num_word(P, _, _) ; ru_all_digits(P) ) ),
    qty(Ks, Q, _, Rest), W = [SC|Q], len([S|Ks], Rest, L).

% ---- acronyms: "эф эс бэ" -> "ФСБ", "оон" -> "ООН" -------------------------------------------------------------

g_acronym(Ks, L, W) :-
    letters(Ks, W, Rest), W = [_, _|_], ru_known_acronym(W), len(Ks, Rest, L).
g_acronym([K|_], 1, W) :- ru_word_acronym(W, S), ru_fold(S, K), \+ memberchk(' ', S), ru_all_upper(W).
letters([K|Ks], [C|Cs], Rest) :-
    ru_letter_name(C, N), ru_fold(N, K),
    ( Ks = [_|_], letters(Ks, Cs, Rest) ; Cs = [], Rest = Ks ).

% ---------------------------------------------------------------------------------------------------------------
% ASR proposals
% ---------------------------------------------------------------------------------------------------------------

asr_cand(Prev, Ks, L, W) :- clock(Prev, Ks, L, W).
asr_cand(_, Ks, L, W) :- half(Ks, L, W).
asr_cand(_, Ks, L, W) :- digit_run(Ks, L, W).

%  "в половине третьего" -> "в 2:30"; "без пятнадцати три" -> "2:45";
%  "четверть третьего" -> "2:15"; "двадцать минут третьего" -> "2:20"
clock(_, Ks, L, W) :- clock_(Ks, H, M, Rest), hm(H, M, W), len(Ks, Rest, L).
clock_(["половина", OW|Rest], H, 30, Rest) :- hour_ord(OW, H).
clock_(["половине", OW|Rest], H, 30, Rest) :- hour_ord(OW, H).
clock_(["пол", OW|Rest], H, 30, Rest) :- hour_ord(OW, H).
clock_(["четверть", OW|Rest], H, 15, Rest) :- hour_ord(OW, H).
clock_(["без", MW|R1], H, M, Rest) :-
    ( MW = "четверти" -> M1 = 15 ; ru_num_word(MW, M1, _), M1 >= 1, M1 =< 30, \+ MW = "одна" ),
    ( R1 = [MU|R2], append("минут", _, MU) -> true ; R2 = R1 ),
    card(R2, H1, Rest), H1 >= 1, H1 =< 12, M is 60 - M1, ( H1 =:= 1 -> H = 12 ; H is H1 - 1 ).
clock_(Ks, H, M, Rest) :-
    card(Ks, M, [MU, OW|Rest]), M >= 1, M =< 29, append("минут", _, MU), hour_ord(OW, H).
%  "третьего" (the third hour) -> 2
hour_ord(W, H) :- phrase(ru_ordinal(N, m, gen), [W]), N >= 1, N =< 12, ( N =:= 1 -> H = 12 ; H is N - 1 ).
hm(H, M, W) :- number_chars(H, HC), ( M < 10 -> MC = ['0'|MC0], number_chars(M, MC0) ; number_chars(M, MC) ), append([HC, ":", MC], W).

%  "полтора часа" -> "1,5 часа", "полторы тысячи рублей" -> "1500 руб.",
%  "два с половиной миллиона" -> "2,5 млн", "три с половиной километра" -> "3,5 км"
half(Ks, L, W) :-
    (   Ks = [P|R1], memberchk(P, ["полтора", "полторы", "полутора"]) -> Q0 = "1,5", I = 1
    ;   card(Ks, I, ["с", "половиной"|R1]), number_chars(I, IC), append(IC, ",5", Q0)
    ),
    (   R1 = [S|Rest], ru_num_word(S, Sc, scale)
    ->  (   Sc =:= 1000 -> N is I * 1000 + 500, number_chars(N, Q1), money_tail(Rest, Q1, W, Rest2)
        ;   scale_abbr(Sc, SA), append([Q0, " ", SA], Q1), money_tail(Rest, Q1, W, Rest2)
        )
    ;   unit_spoken(R1, Wr, Rest2) -> append([Q0, " ", Wr], W)
    ;   money_tail(R1, Q0, W, Rest2)
    ),
    len(Ks, Rest2, L).
money_tail([CW|Rest], Q, W, Rest) :- money_word(CW, Cur), !, money_written([], Cur, Q, W).
money_tail(Rest, Q, Q, Rest).

%  Digit by digit (7 or more): "восемь девять один два ..." -> "89123456789"
digit_run(Ks, L, W) :- digit_words(Ks, W, Rest), length(W, N), N >= 7, len(Ks, Rest, L).

% ---- ASR repair and punctuation -------------------------------------------------------------------------------

vocab_keys([], []).
vocab_keys([W|Ws], [K-W|Ks]) :- ru_fold(W, K), vocab_keys(Ws, Ks).
repair([], _, []).
repair([w(O, K)|Is], V, [w(O1, K1)|Os]) :- !,
    ( memberchk(K-O1, V) -> K1 = K ; vocab_fix(K, V, K1-O1) -> true ; O1 = O, K1 = K ), repair(Is, V, Os).
repair([I|Is], V, [I|Os]) :- repair(Is, V, Os).
vocab_fix(K, V, Fixed) :-
    \+ memberchk(K-_, V), length(K, LK), LK >= 4, ( LK >= 8 -> Max = 2 ; Max = 1 ),
    findall(D-(W-O), ( member(W-O, V), length(W, LW), abs(LW - LK) =< Max, dist(K, W, Max, D) ), Ds),
    keysort(Ds, [D1-Fixed|More]), \+ More = [D1-_|_].

%  Damerau-Levenshtein distance, failing above Max.
dist(A, B, Max, D) :- length(B, LB), numlist_(0, LB, Row0), rows(A, 1, B, none, none, Row0, Max, D).
rows([], _, _, _, _, Row, Max, D) :- last(Row, D), D =< Max.
rows([C|Cs], I, B, PC, PP, P, Max, D) :-
    row(B, 1, C, PC, B, PP, P, [I], RR), reverse(RR, Row), min_(Row, Min), Min =< Max,
    I1 is I + 1, rows(Cs, I1, B, C, P, Row, Max, D).
row([], _, _, _, _, _, _, Acc, Acc).
row([X|Xs], J, C, PC, B, PP, P, Acc, Out) :-
    Acc = [Left|_], J1 is J - 1, nth0(J, P, Up), nth0(J1, P, Diag),
    ( X == C -> Cost = 0 ; Cost = 1 ), V0 is min(min(Up + 1, Left + 1), Diag + Cost),
    ( PP \== none, J >= 2, PC == X, J2 is J - 2, nth0(J2, B, BJ), BJ == C -> nth0(J2, PP, T), V is min(V0, T + 1) ; V = V0 ),
    J3 is J + 1, row(Xs, J3, C, PC, B, PP, P, [V|Acc], Out).
numlist_(N, M, []) :- N > M, !.
numlist_(N, M, [N|Ns]) :- N1 is N + 1, numlist_(N1, M, Ns).
min_([X|Xs], M) :- min__(Xs, X, M).
min__([], M, M).
min__([X|Xs], A, M) :- A1 is min(A, X), min__(Xs, A1, M).

punctuate(Out0, Out) :-
    ru_split_spaces(Out0, Ws), ru_join(" ", Ws, O1),
    (   O1 == [] -> Out = []
    ;   O1 = [C|Cs], ( ru_lower_letter(C) -> ru_upper_char(C, U) ; U = C ), last(O1, L),
        ( memberchk(L, ".!?…") -> End = [] ; question(Ws) -> End = "?" ; End = "." ),
        append([U|Cs], End, Out)
    ).
question(Ws0) :-
    keys(Ws0, Ws),
    (   memberchk("ли", Ws) -> true
    ;   Ws = [F|_], ( memberchk(F, ["разве", "неужели", "кто", "что", "где", "когда", "почему", "зачем",
            "как", "сколько", "куда", "откуда", "чей", "чья", "чьё", "чье", "чьи", "отчего", "доколе"]) -> true
        ; member(Q, ["како", "какой", "какая", "каки", "котор", "кого", "кому", "кем", "чем", "чего", "чему"]), append(Q, _, F) )
    ).
