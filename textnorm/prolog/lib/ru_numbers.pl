%% BEGIN SWI HEADER
:- encoding(utf8).
:- module(ru_numbers, [ ru_card_words/4, ru_ord_words/4, ru_counted/4, ru_case_index/2,
                        ru_num_word/3, ru_cardinal//1, ru_ordinal_word/4, ru_ordinal//3,
                        ru_ord_suffix/2, ru_ord_forms_suffix/3, ru_decimal_words/4,
                        ru_digits_reading/2, ru_digit_words/2, ru_compound_prefix/2,
                        ru_roman/2, ru_group_digits/2, ru_scale_word/1, ru_frac_words/4 ]).
:- use_module(ru_chars).
:- set_prolog_flag(double_quotes, chars).
%% END SWI HEADER
/*  Russian numerals.

    Cases: nom gen dat acc ins prep (acc = nom for inanimate nouns, except
    "одну" and "тысячу"). Genders: m f n; ordinals also pl.
    Forms lists are always in the order [nom, gen, dat, acc, ins, prep].
*/

ru_case_index(nom, 1). ru_case_index(gen, 2). ru_case_index(dat, 3).
ru_case_index(acc, 4). ru_case_index(ins, 5). ru_case_index(prep, 6).

nf(Forms, Case, W) :- ru_case_index(Case, I), nth1(I, Forms, W).

%  num_forms(Value, Gender, Forms): 0..19, tens, hundreds. Gender m|f|n|_.
num_forms(0, _, ["ноль", "нуля", "нулю", "ноль", "нулём", "нуле"]).
num_forms(1, m, ["один", "одного", "одному", "один", "одним", "одном"]).
num_forms(1, f, ["одна", "одной", "одной", "одну", "одной", "одной"]).
num_forms(1, n, ["одно", "одного", "одному", "одно", "одним", "одном"]).
num_forms(2, m, ["два", "двух", "двум", "два", "двумя", "двух"]).
num_forms(2, n, ["два", "двух", "двум", "два", "двумя", "двух"]).
num_forms(2, f, ["две", "двух", "двум", "две", "двумя", "двух"]).
num_forms(3, _, ["три", "трёх", "трём", "три", "тремя", "трёх"]).
num_forms(4, _, ["четыре", "четырёх", "четырём", "четыре", "четырьмя", "четырёх"]).
num_forms(5, _, F) :- soft("пят", F).
num_forms(6, _, F) :- soft("шест", F).
num_forms(7, _, F) :- soft("сем", F).
num_forms(8, _, ["восемь", "восьми", "восьми", "восемь", "восемью", "восьми"]).
num_forms(9, _, F) :- soft("девят", F).
num_forms(10, _, F) :- soft("десят", F).
num_forms(11, _, F) :- soft("одиннадцат", F).
num_forms(12, _, F) :- soft("двенадцат", F).
num_forms(13, _, F) :- soft("тринадцат", F).
num_forms(14, _, F) :- soft("четырнадцат", F).
num_forms(15, _, F) :- soft("пятнадцат", F).
num_forms(16, _, F) :- soft("шестнадцат", F).
num_forms(17, _, F) :- soft("семнадцат", F).
num_forms(18, _, F) :- soft("восемнадцат", F).
num_forms(19, _, F) :- soft("девятнадцат", F).
num_forms(20, _, F) :- soft("двадцат", F).
num_forms(30, _, F) :- soft("тридцат", F).
num_forms(40, _, ["сорок", "сорока", "сорока", "сорок", "сорока", "сорока"]).
num_forms(50, _, ["пятьдесят", "пятидесяти", "пятидесяти", "пятьдесят", "пятьюдесятью", "пятидесяти"]).
num_forms(60, _, ["шестьдесят", "шестидесяти", "шестидесяти", "шестьдесят", "шестьюдесятью", "шестидесяти"]).
num_forms(70, _, ["семьдесят", "семидесяти", "семидесяти", "семьдесят", "семьюдесятью", "семидесяти"]).
num_forms(80, _, ["восемьдесят", "восьмидесяти", "восьмидесяти", "восемьдесят", "восемьюдесятью", "восьмидесяти"]).
num_forms(90, _, ["девяносто", "девяноста", "девяноста", "девяносто", "девяноста", "девяноста"]).
num_forms(100, _, ["сто", "ста", "ста", "сто", "ста", "ста"]).
num_forms(200, _, ["двести", "двухсот", "двумстам", "двести", "двумястами", "двухстах"]).
num_forms(300, _, ["триста", "трёхсот", "трёмстам", "триста", "тремястами", "трёхстах"]).
num_forms(400, _, ["четыреста", "четырёхсот", "четырёмстам", "четыреста", "четырьмястами", "четырёхстах"]).
num_forms(500, _, F) :- hundreds("пят", "пятью", F).
num_forms(600, _, F) :- hundreds("шест", "шестью", F).
num_forms(700, _, F) :- hundreds("сем", "семью", F).
num_forms(800, _, ["восемьсот", "восьмисот", "восьмистам", "восемьсот", "восемьюстами", "восьмистах"]).
num_forms(900, _, F) :- hundreds("девят", "девятью", F).

soft(S, [N, G, G, N, I, G]) :- append(S, "ь", N), append(S, "и", G), append(S, "ью", I).
hundreds(S, SI, [N, G, D, N, I, P]) :-
    append(S, "ьсот", N), append(S, "исот", G), append(S, "истам", D), append(SI, "стами", I), append(S, "истах", P).

%  Scale nouns: tысяча (f), миллион, миллиард, триллион (m): [Sg forms, Pl forms]
scale(1000, f, ["тысяча", "тысячи", "тысяче", "тысячу", "тысячей", "тысяче"],
               ["тысячи", "тысяч", "тысячам", "тысячи", "тысячами", "тысячах"]).
scale(1000000, m, Sg, Pl) :- hard_m("миллион", Sg, Pl).
scale(1000000000, m, Sg, Pl) :- hard_m("миллиард", Sg, Pl).
scale(1000000000000, m, Sg, Pl) :- hard_m("триллион", Sg, Pl).
hard_m(S, [S, G, D, S, I, P], [NP, GP, DP, NP, IP, PP]) :-
    append(S, "а", G), append(S, "у", D), append(S, "ом", I), append(S, "е", P),
    append(S, "ы", NP), append(S, "ов", GP), append(S, "ам", DP), append(S, "ами", IP), append(S, "ах", PP).
ru_scale_word(W) :- scale(_, _, Sg, Pl), ( member(W, Sg) ; member(W, Pl) ), !.

%  ru_counted(+N, +Case, +Paradigm(Sg, Pl), -Form): the noun after a number.
%  nom/acc: 1 -> Sg case, 2-4 -> gen sg, 5-20 -> gen pl; other cases: 1 -> Sg, else Pl.
ru_counted(N, C, p(Sg, Pl), W) :-
    L2 is N mod 100, L1 is N mod 10,
    (   memberchk(C, [nom, acc])
    ->  (   L2 >= 11, L2 =< 14 -> nf(Pl, gen, W)
        ;   L1 =:= 1 -> nf(Sg, C, W)
        ;   L1 >= 2, L1 =< 4 -> nf(Sg, gen, W)
        ;   nf(Pl, gen, W)
        )
    ;   L1 =:= 1, L2 =\= 11 -> nf(Sg, C, W)
    ;   nf(Pl, C, W)
    ).

% ---------------------------------------------------------------------------
% Cardinals: ru_card_words(+N, +Gender, +Case, -Words)
% ---------------------------------------------------------------------------

ru_card_words(0, _, C, [W]) :- !, num_forms(0, _, F), nf(F, C, W).
ru_card_words(N, G, C, Ws) :- card_scales([1000000000000, 1000000000, 1000000, 1000], N, G, C, Ws).

card_scales([], N, G, C, Ws) :- triple(N, G, C, Ws).
card_scales([S|Ss], N, G, C, Ws) :-
    K is N // S, R is N mod S,
    (   K =:= 0 -> W1 = []
    ;   scale(S, SG, Sg, Pl),
        (   S =:= 1000, K =:= 1 -> nf(Sg, C, SW), W1 = [SW]
        ;   triple(K, SG, C, KW), ru_counted(K, C, p(Sg, Pl), SW), append(KW, [SW], W1)
        )
    ),
    card_scales(Ss, R, G, C, W2), append(W1, W2, Ws).

triple(N, G, C, Ws) :-
    H is (N // 100) * 100, T is N mod 100,
    ( H =:= 0 -> HW = [] ; num_forms(H, _, HF), nf(HF, C, H1), HW = [H1] ),
    (   T =:= 0 -> TW = []
    ;   T < 20 -> gform(T, G, F), nf(F, C, T1), TW = [T1]
    ;   T10 is (T // 10) * 10, U is T mod 10, num_forms(T10, _, TF), nf(TF, C, T1),
        ( U =:= 0 -> TW = [T1] ; gform(U, G, UF), nf(UF, C, U1), TW = [T1, U1] )
    ),
    append(HW, TW, Ws).
gform(N, G, F) :- ( num_forms(N, G, F) -> true ; num_forms(N, m, F) ).

% ---------------------------------------------------------------------------
% Ordinals: ru_ord_words(+N, +GN, +Case, -Words), GN = m|f|n|pl
% ---------------------------------------------------------------------------

ord_stem(1, "перв", hard). ord_stem(2, "втор", stressed). ord_stem(3, "трет", tret).
ord_stem(4, "четвёрт", hard). ord_stem(5, "пят", hard). ord_stem(6, "шест", stressed).
ord_stem(7, "седьм", stressed). ord_stem(8, "восьм", stressed). ord_stem(9, "девят", hard).
ord_stem(10, "десят", hard). ord_stem(11, "одиннадцат", hard). ord_stem(12, "двенадцат", hard).
ord_stem(13, "тринадцат", hard). ord_stem(14, "четырнадцат", hard). ord_stem(15, "пятнадцат", hard).
ord_stem(16, "шестнадцат", hard). ord_stem(17, "семнадцат", hard). ord_stem(18, "восемнадцат", hard).
ord_stem(19, "девятнадцат", hard). ord_stem(20, "двадцат", hard). ord_stem(30, "тридцат", hard).
ord_stem(40, "сороков", stressed). ord_stem(50, "пятидесят", hard). ord_stem(60, "шестидесят", hard).
ord_stem(70, "семидесят", hard). ord_stem(80, "восьмидесят", hard). ord_stem(90, "девяност", hard).
ord_stem(100, "сот", hard). ord_stem(200, "двухсот", hard). ord_stem(300, "трёхсот", hard).
ord_stem(400, "четырёхсот", hard). ord_stem(500, "пятисот", hard). ord_stem(600, "шестисот", hard).
ord_stem(700, "семисот", hard). ord_stem(800, "восьмисот", hard). ord_stem(900, "девятисот", hard).
ord_stem(0, "нулев", stressed).

ord_end(hard, m, ["ый", "ого", "ому", "ый", "ым", "ом"]).
ord_end(hard, f, ["ая", "ой", "ой", "ую", "ой", "ой"]).
ord_end(hard, n, ["ое", "ого", "ому", "ое", "ым", "ом"]).
ord_end(hard, pl, ["ые", "ых", "ым", "ые", "ыми", "ых"]).
ord_end(stressed, m, ["ой", "ого", "ому", "ой", "ым", "ом"]).
ord_end(stressed, G, E) :- G \== m, ord_end(hard, G, E).
ord_end(tret, m, ["ий", "ьего", "ьему", "ий", "ьим", "ьем"]).
ord_end(tret, f, ["ья", "ьей", "ьей", "ью", "ьей", "ьей"]).
ord_end(tret, n, ["ье", "ьего", "ьему", "ье", "ьим", "ьем"]).
ord_end(tret, pl, ["ьи", "ьих", "ьим", "ьи", "ьими", "ьих"]).

ru_ordinal_word(Stem, Type, GN, C, W) :- ord_end(Type, GN, E), nf(E, C, End), append(Stem, End, W).
ru_ordinal_word(V, GN, C, W) :- ord_stem(V, S, T), ru_ordinal_word(S, T, GN, C, W).

ru_ord_words(0, GN, C, [W]) :- !, ru_ordinal_word(0, GN, C, W).
ru_ord_words(N, GN, C, Ws) :-
    (   N >= 1000, scale_round(N, S, K)
    ->  scale_ord_stem(S, SS), ( K =:= 1 -> Pre = [] ; ru_compound_prefix(K, Pre) ),
        append(Pre, SS, Stem), ru_ordinal_word(Stem, hard, GN, C, W),
        Hi is N - (N mod (S * 1000)), ( Hi =:= 0 -> Ws = [W] ; ru_card_words(Hi, m, nom, HW), append(HW, [W], Ws) ),
        true
    ;   R is N mod 1000, Hi is N - R,
        last_part(R, Rest, LastV),
        Pref is Hi + Rest,
        ( Pref =:= 0 -> PW = [] ; ru_card_words(Pref, m, nom, PW) ),
        ru_ordinal_word(LastV, GN, C, W), append(PW, [W], Ws)
    ).

%  N ends in a whole scale: 2000 -> (1000, 2), 3000000 -> (1000000, 3)
scale_round(N, S, K) :-
    member(S, [1000000000, 1000000, 1000]), N mod S =:= 0,
    K0 is N // S, K is K0 mod 1000, K > 0, !.
scale_ord_stem(1000, "тысячн"). scale_ord_stem(1000000, "миллионн"). scale_ord_stem(1000000000, "миллиардн").

%  The part of R (< 1000) read as the ordinal: the last nonzero word.
last_part(R, Rest, V) :-
    T is R mod 100, H is R - T,
    (   T =:= 0 -> V = H, Rest = 0
    ;   T < 20 -> V = T, Rest = H
    ;   U is T mod 10, ( U =:= 0 -> V = T, Rest = H ; V = U, Rest is R - U )
    ).

%  Genitive-like first parts of compounds: 2 -> "двух", 25 -> "двадцатипяти",
%  1 -> "одно", 100 -> "сто" ("двухтысячный", "пятилетний", "столетний").
ru_compound_prefix(1, "одно") :- !.
ru_compound_prefix(N, P) :-
    H is (N // 100) * 100, T is N mod 100,
    ( H =:= 0 -> HP = [] ; H =:= 100 -> HP = "сто" ; num_forms(H, _, HF), nf(HF, gen, HP) ),
    (   T =:= 0 -> TP = []
    ;   T =:= 1 -> TP = "одно"
    ;   T < 20 -> gform(T, m, F), nf(F, gen, TP)
    ;   T10 is (T // 10) * 10, U is T mod 10, num_forms(T10, _, TF), nf(TF, gen, TP1),
        ( U =:= 0 -> TP = TP1 ; U =:= 1 -> append(TP1, "одно", TP) ; gform(U, m, UF), nf(UF, gen, UP), append(TP1, UP, TP) )
    ),
    append(HP, TP, P).

% ---------------------------------------------------------------------------
% Written ordinal suffixes ("21-й", "5-го", "3-я")
% ---------------------------------------------------------------------------

%  The suffix written after the digits for an ordinal word.
ru_ord_suffix(W, S) :-
    member(E-S, ["ого"-"го", "его"-"го", "ому"-"му", "ему"-"му", "ыми"-"ми", "ими"-"ми",
                 "ый"-"й", "ий"-"й", "ой"-"й", "ей"-"й", "ым"-"м", "им"-"м", "ом"-"м", "ем"-"м",
                 "ая"-"я", "ья"-"я", "яя"-"я", "ую"-"ю", "ью"-"ю", "юю"-"ю", "ое"-"е", "ье"-"е", "ее"-"е",
                 "ые"-"е", "ьи"-"е", "ие"-"е", "ых"-"х", "их"-"х"]),
    append(_, E, W), !.

%  The (GN, Case) forms of N whose written suffix is S, in preference order.
ru_ord_forms_suffix(N, S, Forms) :-
    findall(GN-C, ( member(GN, [m, f, n, pl]), member(C, [nom, gen, dat, acc, ins, prep]),
                    ru_ord_words(N, GN, C, Ws), last(Ws, W), ru_ord_suffix(W, S) ), Forms0),
    dedup(Forms0, Forms).
dedup([], []).
dedup([X|Xs], [X|Ys]) :- exclude_eq(Xs, X, Zs), dedup(Zs, Ys).
exclude_eq([], _, []).
exclude_eq([Y|Ys], X, Zs) :- ( Y == X -> Zs = Zs1 ; Zs = [Y|Zs1] ), exclude_eq(Ys, X, Zs1).

% ---------------------------------------------------------------------------
% Decimals and fractions
% ---------------------------------------------------------------------------

%  "2,5" -> "две целых пять десятых" (case C); longer fractions digit by digit.
ru_decimal_words(IntDs, FracDs, C, Ws) :-
    number_chars(I, IntDs), length(FracDs, L), L >= 1, L =< 3, !,
    ru_card_words(I, f, C, IW), whole(I, C, WW),
    number_chars(F, FracDs),
    ( F =:= 0 -> FW = ["ноль"], DW = [] ; ru_card_words(F, f, C, FW), denom(L, F, C, DW) ),
    append([IW, [WW], FW, DW], Ws).
ru_decimal_words(IntDs, FracDs, C, Ws) :-
    number_chars(I, IntDs), ru_card_words(I, m, C, IW),
    ru_digit_words(FracDs, FW), append(IW, ["запятая"|FW], Ws).

whole(I, C, W) :-
    ru_counted(I, C, p(["целая", "целой", "целой", "целую", "целой", "целой"],
                       ["целые", "целых", "целым", "целые", "целыми", "целых"]), W0),
    ( memberchk(C, [nom, acc]), I mod 10 >= 2 -> W = "целых" ; W = W0 ).
denom(L, F, C, [W]) :-
    nth1(L, [10, 100, 1000], V), ru_ord_words(V, f, C, [Sg]),
    ru_ord_words(V, pl, C, [Pl]), ru_ord_words(V, pl, gen, [GPl]),
    (   F mod 10 =:= 1, F mod 100 =\= 11 -> W = Sg
    ;   memberchk(C, [nom, acc]) -> W = GPl
    ;   W = Pl
    ).

%  "3/4" -> "три четвёртых", "1/2" -> "одна вторая"
ru_frac_words(A, B, C, Ws) :-
    ru_card_words(A, f, C, AW), ru_ord_words(B, f, C, BSg), ru_ord_words(B, pl, C, BPl), ru_ord_words(B, pl, gen, BG),
    (   A mod 10 =:= 1, A mod 100 =\= 11 -> BW = BSg
    ;   memberchk(C, [nom, acc]) -> BW = BG
    ;   BW = BPl
    ),
    append(AW, BW, Ws).

%  Digits one by one; with leading zeros "05" -> "ноль пять".
ru_digit_words([], []).
ru_digit_words([D|Ds], [W|Ws]) :- number_chars(N, [D]), num_forms(N, m, F), nf(F, nom, W), ru_digit_words(Ds, Ws).
ru_digits_reading(Ds, Ws) :-
    (   Ds = ['0'|Rest], Rest \== [] -> ru_digits_reading(Rest, W1), Ws = ["ноль"|W1]
    ;   number_chars(N, Ds), ru_card_words(N, m, nom, Ws)
    ).

ru_group_digits(Ds, Out) :- reverse(Ds, R), group3(R, G), reverse(G, Out).
group3([A, B, C, D|Rest], [A, B, C, ' '|Out]) :- !, group3([D|Rest], Out).
group3(Ds, Ds).

% ---------------------------------------------------------------------------
% Parsing words: ru_num_word(Word, Value, Kind), Kind = unit|teen|ten|hundred|scale|zero
% ---------------------------------------------------------------------------

:- dynamic(nw_built/0).
:- dynamic(nw/4).                 % nw(FirstChar, Word, Value, Kind)

ru_num_word(W, V, K) :-
    nw_ensure, W = [F|_], nw(F, W, V, K).
nw_ensure :- nw_built, !.
nw_ensure :-
    forall(( num_forms(V, _, Fs), member(W0, Fs), nw_kind(V, K) ), nw_add(W0, V, K)),
    forall(( scale(V, _, Sg, Pl), ( member(W0, Sg) ; member(W0, Pl) ) ), nw_add(W0, V, scale)),
    assertz(nw_built).
nw_add(W0, V, K) :- ru_fold(W0, W), W = [F|_], ( nw(F, W, V, K) -> true ; assertz(nw(F, W, V, K)) ).
nw_kind(0, zero) :- !.
nw_kind(V, unit) :- V < 10, !.
nw_kind(V, teen) :- V < 20, !.
nw_kind(V, ten) :- V < 100, !.
nw_kind(_, hundred).

%  ru_cardinal(-N)//: words (folded: lowercase, ё as е) in any case.
ru_cardinal(0) --> [W], { ru_num_word(W, 0, zero) }.
ru_cardinal(N) --> rc_scaled(N, 1000000000000000), { N > 0 }.
rc_scaled(N, Max) --> rc_part(V, S, Max), rc_rest(R, S), { N is V + R }.
rc_rest(R, S) --> rc_scaled(R, S), !.
rc_rest(0, _) --> [].
rc_part(V, S, Max) --> rc_triple(K), [W], { ru_num_word(W, S, scale), S < Max, V is K * S }.
rc_part(V, S, Max) --> [W], { ru_num_word(W, S, scale), S < Max, V = S }.      % "тысяча", "миллион"
rc_part(V, 1, Max) --> { 1 < Max }, rc_triple(V).
rc_triple(N) --> rc_h(H), rc_t(T), { N is H + T, N > 0 }.
rc_h(H) --> [W], { ru_num_word(W, H, hundred) }, !.
rc_h(0) --> [].
rc_t(T) --> [W], { ru_num_word(W, T, teen) }, !.
rc_t(T) --> [W], { ru_num_word(W, T10, ten) }, !, ( [U], { ru_num_word(U, U1, unit) } -> { T is T10 + U1 } ; { T = T10 } ).
rc_t(U) --> [W], { ru_num_word(W, U, unit) }, !.
rc_t(0) --> [].

%  ru_ordinal(-N, -GN, -Case)//: "две тысячи двадцать четвёртом" -> 2024, m|n, prep
ru_ordinal(N, GN, C) --> rc_prefix_card(P), [W], { ord_parse(W, V, GN, C), N is P + V }.
rc_prefix_card(P) --> ru_cardinal(P), !.
rc_prefix_card(0) --> [].

:- dynamic(ow_built/0).
:- dynamic(ow/5).                 % ow(FirstChar, Word, Value, GN, Case)
ord_parse(W, V, GN, C) :- ow_ensure, W = [F|_], ow(F, W, V, GN, C).
ord_parse(W, V, GN, C) :-                                  % "двухтысячного", "тысячный"
    member(S-SS, [1000-"тысячн", 1000000-"миллионн", 1000000000-"миллиардн"]),
    append(Pre, Rest, W), append(SS0, End, Rest), ru_fold(SS, SS0),
    ord_end(hard, GN, Es), nth1(I, Es, End), ru_case_index(C, I),
    ( Pre == [] -> K = 1 ; between(2, 999, K), ru_compound_prefix(K, P0), ru_fold(P0, Pre) ), !,
    V is K * S.
ow_ensure :- ow_built, !.
ow_ensure :-
    forall(( ord_stem(V, _, _), member(GN, [m, f, n, pl]), member(C, [nom, gen, dat, acc, ins, prep]),
             ru_ordinal_word(V, GN, C, W0), ru_fold(W0, W), W = [F|_] ),
           ( ow(F, W, V, GN, C) -> true ; assertz(ow(F, W, V, GN, C)) )),
    assertz(ow_built).

% ---------------------------------------------------------------------------
% Roman numerals
% ---------------------------------------------------------------------------

ru_roman(Cs, N) :-
    Cs = [_|_], rvals(Cs, Vs), rsum(Vs, N), N > 0, N < 4000, rwrite(N, W), W == Cs.
rvals([], []).
rvals([C|Cs], [V|Vs]) :- rval(C, V), rvals(Cs, Vs).
rval('I', 1). rval('V', 5). rval('X', 10). rval('L', 50). rval('C', 100). rval('D', 500). rval('M', 1000).
rsum([], 0).
rsum([V], V) :- !.
rsum([V, W|Vs], N) :- rsum([W|Vs], N0), ( V < W -> N is N0 - V ; N is N0 + V ).
rwrite(0, []) :- !.
rwrite(N, Cs) :-
    member(V-S, [1000-"M", 900-"CM", 500-"D", 400-"CD", 100-"C", 90-"XC", 50-"L", 40-"XL",
                 10-"X", 9-"IX", 5-"V", 4-"IV", 1-"I"]),
    N >= V, !, N1 is N - V, rwrite(N1, Rest), append(S, Rest, Cs).
