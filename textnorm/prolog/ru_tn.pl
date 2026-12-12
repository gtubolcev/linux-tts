%% BEGIN SWI HEADER
:- encoding(utf8).
:- module(ru_tn, [ ru_normalize/3, ru_opt/3, ru_noun_case/4 ]).
:- use_module(lib/ru_chars).
:- use_module(lib/ru_numbers).
:- use_module(lib/ru_lexicon).
:- use_module(ru_tokens).
:- set_prolog_flag(double_quotes, chars).
%% END SWI HEADER
/*  Russian text normalization: written text -> spoken words.

    ru_normalize(+Options, +Chars, -Chars)
    Options (Key=Value, defaults first):
      range_style     = compact | from_to   "5-7 кг" -> "пять-семь килограммов" / "от пяти до семи килограммов"
      date_case       = gen | nom           "15 марта" -> "пятнадцатого марта" / "пятнадцатое марта"
      yo              = true | false        write ё ("четвёртый") or е
      spell_acronyms  = true | false        "ФСБ" -> "эф эс бэ"
      expand_abbreviations = true | false   "т.е." -> "то есть"
      foreign_words   = true | false        "Google" -> "гугл"
      vocabulary      = [Word-Reading, ...] the caller's readings, checked first

    Numbers take their case from the preposition before them ("до 5 км" ->
    "до пяти километров", "с 5 друзьями" -> "с пятью друзьями", "с 1 по 5
    мая" -> "с первого по пятое мая"), or from the noun after them for
    ordinals ("в 2024 году" -> "в две тысячи двадцать четвёртом году"); 1 and 2
    take the gender of the noun after them ("1 неделя" -> "одна неделя").
*/

ru_opt(O, K, V) :- memberchk(K=V0, O), !, V = V0.
ru_opt(_, K, V) :- opt_default(K, V).
opt_default(range_style, compact).
opt_default(date_case, gen).
opt_default(yo, true).
opt_default(spell_acronyms, true).
opt_default(expand_abbreviations, true).
opt_default(foreign_words, true).
opt_default(vocabulary, []).

ru_normalize(O, In0, Out) :-
    ru_clean_input(In0, In),
    ru_tokens(In, Toks),
    tn_go(O, ctx(start, true, []), Toks, Chunks),
    tn_join(Chunks, Out0),
    ( ru_opt(O, yo, false) -> no_yo(Out0, Out) ; Out = Out0 ).

no_yo([], []).
no_yo([C|Cs], [D|Ds]) :- ( C == 'ё' -> D = 'е' ; C == 'Ё' -> D = 'Е' ; D = C ), no_yo(Cs, Ds).

%  ctx(PrevToken, SpaceBefore, PrevWordFolded)
tn_go(_, _, [], []).
tn_go(O, Ctx, Toks, Chunks) :-
    Toks = [_|_],
    (   tn_rule(O, Ctx, Toks, Cs0, Rest) -> true
    ;   Toks = [T|Rest], T = t(Ty, Chars),
        ( Ty == s -> Cs0 = [c(Chars, space)] ; Cs0 = [c(Chars, raw)] )
    ),
    ( select(pw(PW), Cs0, Cs) -> true ; Cs = Cs0, PW = none ),
    append(Cs, Chunks1, Chunks),
    append(Used, Rest, Toks), !,
    tn_ctx(Ctx, Used, Ctx0),
    ( PW == none -> Ctx1 = Ctx0 ; Ctx0 = ctx(P, S, _), Ctx1 = ctx(P, S, PW) ),
    tn_go(O, Ctx1, Rest, Chunks1).

tn_ctx(Ctx, Used, Ctx1) :-
    (   append(_, [t(s, _)], Used) -> Ctx = ctx(P, _, W), Ctx1 = ctx(P, true, W)
    ;   last(Used, T),
        ( T = t(w, C) -> ru_fold(C, W) ; Ctx = ctx(_, _, W0), ( T = t(p, _) -> W = W0 ; W = [] ) ),
        Ctx1 = ctx(T, false, W)
    ).

tn_join(Chunks, Out) :- tn_join_(Chunks, none, Parts), append(Parts, Out).
tn_join_([], _, []).
tn_join_([c(Cs, K)|Rest], Prev, Parts) :-
    (   Prev = c(PCs, PK), PK \== space, K \== space, Cs \== [], PCs \== [],
        ( PK == conv ; K == conv ),
        last(PCs, A), alnum(A), Cs = [B|_], alnum(B)
    ->  Parts = [" ", Cs|Parts1]
    ;   Parts = [Cs|Parts1]
    ),
    tn_join_(Rest, c(Cs, K), Parts1).
alnum(C) :- ( ru_letter(C) -> true ; ru_digit(C) ).

conv(Words, [c(Cs, conv)]) :- ru_join(" ", Words, Cs).

% ---- token helpers --------------------------------------------------------------------

p(C, [t(p, [C])|R], R).
sp([t(s, _)|R], R).
num(D, [t(n, D)|R], R).
word(W, [t(w, W)|R], R).
osp(T, R) :- ( sp(T, R) -> true ; R = T ).
next_tok(T, Toks) :- ( Toks = [t(s, _), T|_] -> true ; Toks = [T|_] ).
%  The word after the optional space, folded.
next_word(Toks, W) :- next_tok(t(w, W0), Toks), ru_fold(W0, W).

num_start(ctx(P, Sp, _)) :-
    ( Sp == true -> true ; P == start -> true ; P = t(w, _) -> true ; P = t(p, [C]), \+ memberchk(C, ".,") ).

% ---- written numbers: int(Digits) | dec(IntDigits, FracDigits) --------------------------

%  "1 250 000" (thin or plain spaces between groups of three), "1.250.000", "3,5"
w_number(V, T0, R) :-
    num(D1, T0, T1),
    (   length(D1, L1), L1 =< 3, w_groups(T1, G, T2), G \== [] -> append([D1|G], ID), T4 = T2
    ;   ID = D1, T4 = T1
    ),
    (   p((','), T4, T5), num(F, T5, R) -> V = dec(ID, F)
    ;   V = int(ID), R = T4
    ).
w_groups(T0, [G|Gs], R) :-
    ( T0 = [t(s, [S])|T1], memberchk(S, " \x00A0\\x202F\\x2009\") ; p('.', T0, T1) ),
    num(G, T1, T2), length(G, 3), \+ ( T2 = [t(p, [',']), t(n, _)|_], fail ), !,
    ( w_groups(T2, Gs, R) -> true ; Gs = [], R = T2 ).

value(int(D), N) :- number_chars(N, D).

%  Spoken words of a number in case C and gender G.
number_words(int(D), G, C, Ws) :- !,
    length(D, L),
    (   D = ['0', _|_] -> ru_digits_reading(D, Ws)
    ;   L >= 16 -> ru_digit_words(D, Ws)
    ;   number_chars(N, D), ru_card_words(N, G, C, Ws)
    ).
number_words(dec(I, F), _, C, Ws) :- ru_decimal_words(I, F, C, Ws).

% ---- the case of a number ----------------------------------------------------------------

%  From the preposition before it ("до", "с ... до", "в" + time).
num_case(ctx(_, _, PW), After, C) :-
    (   PW == [] -> C = nom
    ;   memberchk(PW, ["с", "со"]) -> ( lookahead_word(After, 10, ["до", "по"]) -> C = gen ; C = ins )
    ;   memberchk(PW, ["в", "во"]) -> ( time_after(After) -> C = acc ; C = prep )
    ;   ru_prep_case(PW, C0) -> C = C0
    ;   C = nom
    ).

lookahead_word(T, N, Ws) :- N > 0, T = [Tok|Ts],
    ( Tok = t(w, W0), ru_fold(W0, W), memberchk(W, Ws) -> true ; N1 is N - 1, lookahead_word(Ts, N1, Ws) ).

%  "в 5 часов", "в 9:30", "в 2 раза", "в 7 утра": accusative.
time_after(T) :-
    w_number(_, T, T1),
    (   T1 = [t(p, [':'])|_] -> true
    ;   next_word(T1, W), member(P, ["час", "ч", "мин", "сек", "секунд", "раз", "утра", "вечера", "ночи", "дня", "минут"]),
        append(P, _, W)
    ), !.

%  Gender of 1 and 2 from the noun after them.
noun_gender(T, N, G) :-
    (   next_word(T, W), W = [_, _|_]
    ->  last(W, E), ( append(_, [P, E], W) -> true ; P = none ),
        L1 is N mod 10,
        (   L1 =:= 1 -> ( memberchk(E, "ая") -> G = f ; memberchk(E, "ое") -> G = n
                         ; E == 'ь', fem_soft(W) -> G = f
                         ; E == 'у', \+ memberchk(P, "ое") -> G = f ; E == 'ю' -> G = f
                         ; P-E = 'о'-'й' -> G = f ; P-E = 'е'-'й' -> G = f ; G = m )
        ;   L1 =:= 2 -> ( memberchk(E, "ыи") -> G = f ; G = m )
        ;   G = m
        )
    ;   G = m
    ).

%  Feminine nouns in -ь: "дочь", "ночь", "область", "площадь"...
fem_soft(W) :- ( member(S, ["ость", "есть", "чь", "шь", "щь", "жь", "знь", "сть"]), append(_, S, W) ), !.
fem_soft(W) :- memberchk(W, ["дочь", "мать", "дверь", "тетрадь", "лошадь", "кровать", "соль", "боль",
    "роль", "цель", "модель", "сеть", "связь", "жизнь", "мысль", "речь", "печь", "ночь",
    "площадь", "медаль", "запись", "церковь", "степь", "ступень", "тень", "осень", "мебель", "дробь"]).

% ---- rules ---------------------------------------------------------------------------------

tn_rule(O, Ctx, T, Cs, R) :- rule(O, Ctx, T, Cs, R), !.

rule(O, Ctx, T, Cs, R) :- r_vocabulary(O, Ctx, T, Cs, R).
rule(_, Ctx, T, Cs, R) :- r_url(Ctx, T, Cs, R).
rule(_, Ctx, T, Cs, R) :- r_card(Ctx, T, Cs, R).
rule(_, Ctx, T, Cs, R) :- r_phone(Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_date(O, Ctx, T, Cs, R).
rule(_, Ctx, T, Cs, R) :- r_time(Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_currency_before(O, Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_year_range(O, Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_number(O, Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_roman(O, Ctx, T, Cs, R).
rule(_, Ctx, T, Cs, R) :- r_sign(Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_dash(O, Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_abbreviation(O, Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_unit_after_scale(O, Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_foreign(O, Ctx, T, Cs, R).
rule(O, Ctx, T, Cs, R) :- r_acronym(O, Ctx, T, Cs, R).
rule(_, Ctx, T, Cs, R) :- r_symbol(Ctx, T, Cs, R).

% ---- the caller's vocabulary and foreign words -------------------------------------------

r_vocabulary(O, Ctx, T, Cs, R) :-
    ru_opt(O, vocabulary, Voc), Voc \== [],
    \+ Ctx = ctx(t(w, _), false, _),
    word(W, T, R), \+ R = [t(n, _)|_], ru_fold(W, L),
    member(K0-Sp, Voc), ru_fold(K0, L), !, Cs = [c(Sp, conv)].

r_foreign(O, Ctx, T, [c(Sp, conv)], R) :-
    ru_opt(O, foreign_words, true),
    \+ Ctx = ctx(t(w, _), false, _),
    T = [t(w, W0)|_], foreign_take(T, W1, R), ru_lower(W1, L), ru_foreign(L, Sp),
    W0 = [_|_], \+ R = [t(n, _)|_], \+ R = [t(w, _)|_].
%  "Coca-Cola", "Wi-Fi", "McDonald's": a hyphen or apostrophe inside.
foreign_take([t(w, A), t(p, [S]), t(w, B)|R], W, R) :- memberchk(S, "-'’"), append([A, [S], B], W).
foreign_take([t(w, A)|R], A, R).

% ---- web and e-mail addresses ----------------------------------------------------------------

r_url(_, T0, Cs, R) :-
    T0 = [t(w, _)|_],
    (   T0 = [t(w, Pr), t(p, [':']), t(p, ['/']), t(p, ['/'])|T], memberchk(Pr, ["http", "https"]) -> true
    ;   T = T0
    ),
    T = [t(w, _)|_],
    url_parts(T, Parts, R), Parts = [_, _|_], url_ok(Parts),
    url_words(Parts, Ws), conv(Ws, Cs).
url_parts(T, [w(W)|Ps], R) :-
    ( T = [t(w, W)|T1] ; T = [t(n, W)|T1] ), !,
    (   T1 = [t(p, [S]), Nx|T2], url_sep(S, SW), ( Nx = t(w, _) ; Nx = t(n, _) )
    ->  Ps = [sep(SW)|Ps1], url_parts([Nx|T2], Ps1, R)
    ;   Ps = [], R = T1
    ).
url_sep('.', "точка").
url_sep('@', "собака").
url_sep('_', "нижнее подчёркивание").
url_sep('-', "дефис").
url_sep('/', "слэш").
url_ok(Parts) :-
    (   memberchk(sep("собака"), Parts) -> true
    ;   ( append(Host, [sep("слэш")|_], Parts) -> true ; Host = Parts ),
        last(Host, w(Tld0)), ru_lower(Tld0, Tld),
        memberchk(Tld, ["ru", "com", "net", "org", "рф", "su", "io", "info", "by", "kz", "ua", "de", "uk", "ai", "app", "dev", "me", "tv"]),
        Host = [w(First), _|_], \+ ru_all_digits(First)
    ).
url_words([], []).
url_words([w(W)|Ps], Ws) :- !,
    ( ru_all_digits(W) -> number_words(int(W), m, nom, NW), append(NW, Ws1, Ws) ; ru_lower(W, L), Ws = [L|Ws1] ),
    url_words(Ps, Ws1).
url_words([sep(S)|Ps], [S|Ws]) :- url_words(Ps, Ws).

% ---- card numbers and phones --------------------------------------------------------------------

r_card(Ctx, T, Cs, R) :-
    num_start(Ctx),
    num(G1, T, T1), length(G1, 4), digit_groups(T1, Gs, R), length(Gs, 3), maplist(len4, Gs),
    maplist(ru_digit_words, [G1|Gs], Wss), append(Wss, Ws), conv(Ws, Cs).
len4(G) :- length(G, 4).
digit_groups(T, [G|Gs], R) :-
    sp(T, T1), num(G, T1, T2), length(G, L), L >= 2, L =< 4,
    ( digit_groups(T2, Gs, R) -> true ; Gs = [], R = T2 ).

%  "+7 (495) 123-45-67", "8 (800) 555-35-35", "8-800-555-35-35", "+7 912 345 67 89"
r_phone(Ctx, T, Cs, R) :-
    num_start(Ctx),
    (   p('+', T, T1), num(CC, T1, T2) -> Pre = ["плюс"|CW], ru_digits_reading(CC, CW)
    ;   num(['8'], T, T2) -> Pre = ["восемь"]
    ),
    phone_sep(T2, T3), phone_body(T3, Gs, R),
    append(Gs, Ds), length(Ds, 10),
    maplist(ru_digits_reading, Gs, Wss), append(Wss, Ws0), append(Pre, Ws0, Ws), conv(Ws, Cs).
phone_body(T, [G1|Gs], R) :-
    (   p('(', T, T1), num(G1, T1, T2), p(')', T2, T3) -> phone_sep(T3, T4)
    ;   num(G1, T, T2), phone_sep(T2, T4)
    ),
    length(G1, 3), phone_rest(T4, Gs, R).
phone_rest(T, [G|Gs], R) :-
    num(G, T, T1), length(G, L), L >= 2, L =< 3,
    ( phone_sep(T1, T2), T2 = [t(n, _)|_], phone_rest(T2, Gs, R) -> true ; Gs = [], R = T1 ).
phone_sep(T, R) :- ( sp(T, R) -> true ; p('-', T, R) -> true ; R = T ).

% ---- dates ------------------------------------------------------------------------------------

%  "15.03.2024", "2024-03-15"; "15 марта" (in r_number). The day is an
%  ordinal neuter, genitive by default ("пятнадцатого марта"), or in the
%  preposition's case; the year is always genitive ("...года").
r_date(O, Ctx, T, Cs, R) :-
    num_start(Ctx),
    (   num(DD, T, T1), p(S, T1, T2), memberchk(S, "./"), num(MM, T2, T3), p(S, T3, T4), num(YY, T4, R0),
        length(DD, LD), LD =< 2, length(MM, LM), LM =< 2, length(YY, LY), memberchk(LY, [2, 4])
    ;   num(YY, T, T1), length(YY, 4), p('-', T1, T2), num(MM, T2, T3), length(MM, 2), p('-', T3, T4),
        num(DD, T4, R0), length(DD, 2)
    ),
    number_chars(D, DD), number_chars(M, MM), D >= 1, D =< 31, M >= 1, M =< 12,
    \+ ( R0 = [t(p, [_]), t(n, _)|_] ),
    date_case(O, Ctx, T, C),
    ru_ord_words(D, n, C, DW), ru_month(M, _, MG), number_chars(Y, YY), ru_ord_words(Y, m, gen, YW),
    (   next_word(R0, G0), memberchk(G0, ["г", "года", "год"]) -> Tail = [], R = R0
    ;   Tail = ["года"], R = R0
    ),
    append([DW, [MG], YW, Tail], Ws), conv(Ws, Cs).

date_case(O, ctx(_, _, PW), T, C) :-
    (   PW \== [], ru_prep_case(PW, _) -> num_case(ctx(_, _, PW), T, C0), ( C0 == ins -> C = gen ; C = C0 )
    ;   ru_opt(O, date_case, C)
    ).

% ---- times -------------------------------------------------------------------------------------

%  "14:30" -> "четырнадцать тридцать", "до 18:00" -> "до восемнадцати ноль-ноль"
r_time(Ctx, T, Cs, R) :-
    num_start(Ctx),
    num(HH, T, T1), p(':', T1, T2), num(MM, T2, R0),
    length(HH, LH), LH =< 2, length(MM, 2),
    number_chars(H, HH), number_chars(M, MM), H =< 24, M =< 59,
    (   p(':', R0, R1), num(SS, R1, R), length(SS, 2) -> true ; SS = [], R = R0 ),
    num_case(Ctx, T, C0), ( C0 == prep -> C = acc ; C = C0 ),
    ru_card_words(H, m, C, HW),
    ( M =:= 0 -> MW = ["ноль-ноль"] ; MM = ['0', D] -> number_chars(DV, [D]), ru_card_words(DV, f, C, DW), MW = ["ноль"|DW]
    ; ru_card_words(M, f, C, MW) ),
    ( SS == [] -> SW = [] ; ru_digits_reading(SS, SW) ),
    append([HW, MW, SW], Ws), conv(Ws, Cs).

% ---- money with a symbol before -------------------------------------------------------------------

%  "$100" -> "сто долларов", "€5 млн" -> "пять миллионов евро"
r_currency_before(O, Ctx, T, Cs, R) :-
    num_start(Ctx),
    p(Sym, T, T1), ru_currency([Sym], U, Sub),
    w_number(V, T1, T2),
    num_case(Ctx, T2, C),
    (   osp(T2, T3), scale_after(T3, S, R) -> scale_words(V, S, C, SW), counted_after_scale(U, C, UW), append(SW, UW, Ws)
    ;   R = T2, money_words(O, V, C, U, Sub, Ws)
    ),
    conv(Ws, Cs).

%  "5 млн", "5 тыс.", "5 миллионов" (already a word: kept by the number rule)
scale_after(T, S, R) :-
    ( word(W, T, T1), ( T1 = [t(p, ['.'])|R0], append(W, ".", WD), ru_scale_abbr(WD, S) -> R = R0 ; ru_scale_abbr(W, S), R = T1 ) ).

%  N + scale noun in case C: "пять миллионов", "одна целая пять десятых миллиарда"
scale_words(V, S, C, Ws) :-
    scale_paradigm(S, P, G),
    (   V = int(D) -> number_chars(N, D), ru_card_words(N, G, C, NW), ru_counted(N, C, P, SW)
    ;   number_words(V, G, C, NW), P = p(Sg, _), nth1(2, Sg, SW)
    ),
    append(NW, [SW], Ws).
scale_paradigm(1000, p(["тысяча", "тысячи", "тысяче", "тысячу", "тысячей", "тысяче"],
                       ["тысячи", "тысяч", "тысячам", "тысячи", "тысячами", "тысячах"]), f).
scale_paradigm(S, P, m) :- member(S-St, [1000000-"миллион", 1000000000-"миллиард", 1000000000000-"триллион"]),
    ru_paradigm(mh(St), m, P).

%  After a scale noun the unit is genitive plural: "пять миллионов рублей".
counted_after_scale(u(A, NC, G, After), C, Ws) :-
    ru_paradigm(NC, G, p(_, Pl)), nth1(2, Pl, NW),
    ( A == none -> AW = [] ; ru_adj_form(A, pl, gen, AF), AW = [AF] ),
    append([AW, [NW], After], Ws), C = C.

money_words(_, V, C, U, Sub, Ws) :-
    (   V = dec(I, F), Sub \== none, length(F, LF), LF =< 2
    ->  ( LF =:= 1 -> append(F, "0", F2) ; F2 = F ),
        number_chars(IN, I), number_chars(FN, F2),
        unit_words(int(I), IN, C, U, IW),
        (   FN =:= 0 -> Ws = IW
        ;   unit_words(int(F2), FN, C, u(none, Sub, sub_gender, []), FW), append(IW, FW, Ws)
        )
    ;   value_n(V, N), unit_words(V, N, C, U, Ws)
    ).
value_n(int(D), N) :- !, number_chars(N, D).
value_n(dec(_, _), dec).

%  Number + unit in case C, the noun counted: "двадцать один километр",
%  "двух целых пяти десятых километра", "пять квадратных метров".
unit_words(V, N, C, u(A, NC, G0, After), Ws) :-
    ( G0 == sub_gender -> sub_gender(NC, G) ; G = G0 ),
    ru_paradigm(NC, G, P),
    number_words(V, G, C, NW),
    (   N == dec -> P = p(Sg, _), nth1(2, Sg, UW), AGN = sg_gen
    ;   ru_counted(N, C, P, UW), counted_kind(N, C, AGN)
    ),
    adj_words(A, G, AGN, C, AW),
    append([NW, AW, [UW], After], Ws).
sub_gender(fa(_, _), f) :- !.
sub_gender(_, m).

%  Which adjective form goes with the counted noun.
counted_kind(N, C, K) :-
    L2 is N mod 100, L1 is N mod 10,
    (   memberchk(C, [nom, acc])
    ->  ( L2 >= 11, L2 =< 14 -> K = pl_gen ; L1 =:= 1 -> K = sg ; L1 >= 2, L1 =< 4 -> K = few ; K = pl_gen )
    ;   L1 =:= 1, L2 =\= 11 -> K = sg
    ;   K = pl
    ).
adj_words(none, _, _, _, []) :- !.
adj_words(A, G, K, C, [W]) :-
    (   K == sg -> ru_adj_form(A, G, C, W)
    ;   K == sg_gen -> ru_adj_form(A, G, gen, W)
    ;   K == few -> ( G == f -> ru_adj_form(A, pl, nom, W0), W = W0 ; ru_adj_form(A, pl, gen, W) )
    ;   K == pl_gen -> ru_adj_form(A, pl, gen, W)
    ;   ru_adj_form(A, pl, C, W)
    ).

% ---- years and ordinals agreeing with a noun ------------------------------------------------------

%  "1941–1945 гг." -> "тысяча девятьсот сорок первый — тысяча девятьсот сорок пятый годы"
r_year_range(_, Ctx, T, Cs, R) :-
    num_start(Ctx),
    num(A, T, T1), length(A, 4), p(D, T1, T2), memberchk(D, "-–—"), num(B, T2, T3), length(B, 4),
    osp(T3, T4), word("гг", T4, T5), p('.', T5, R),
    num_case(Ctx, T, C0), ( C0 == acc -> C = nom ; C = C0 ),
    number_chars(NA, A), number_chars(NB, B),
    ru_ord_words(NA, m, C, AW), ru_ord_words(NB, m, C, BW),
    ru_paradigm(mh("год"), m, p(_, Pl)), ( C == nom -> GW = "годы" ; ru_case_index(C, I), nth1(I, Pl, GW) ),
    append([AW, ["—"], BW, [GW]], Ws), conv(Ws, Cs).

% ---- numbers with what follows them ---------------------------------------------------------------

r_number(O, Ctx, T, Cs, R) :-
    num_start(Ctx),
    w_number(V, T, T1),
    \+ ( p('.', T1, T2), num(_, T2, _) ),
    num_case(Ctx, T, C),
    (   V = int(D), number_chars(N, D), number_after(O, Ctx, N, D, C, T1, Cs, R) -> true
    ;   V = int(D), number_chars(N, D), C == nom, N mod 10 >= 2, N mod 10 =< 4, N mod 100 // 10 =\= 1,
        next_word(T1, NW), ( append(_, "ов", NW) ; append(_, "ев", NW) ; append(_, "ей", NW) ),
        \+ unit_after(O, V, C, T1, _, _)
    ->  noun_gender(T1, N, G), ru_card_words(N, G, gen, Ws), conv(Ws, Cs), R = T1
    ;   V = dec(_, _), osp(T1, T2), scale_after(T2, S, T3)                % "12,6 млн"
    ->  scale_words(V, S, C, SW),
        (   osp(T3, T4), unit_chars(T4, U, T5), \+ T5 = [t(w, _)|_], ( ru_currency(U, Un, _) ; ru_unit(U, Un) )
        ->  counted_after_scale(Un, C, UW), append(SW, UW, Ws), R = T5
        ;   Ws = SW, R = T3, U = []
        ),
        conv(Ws, Cs0), end_dot(U, R, Cs0, Cs)
    ;   unit_after(O, V, C, T1, Cs, R) -> true
    ;   range_start(O, Ctx, V, T1, Cs, R) -> true
    ;   V = int(D), number_chars(N, D), noun_gender(T1, N, G), number_words(V, G, C, Ws), conv(Ws, Cs), R = T1
    ;   number_words(V, f, C, Ws), conv(Ws, Cs), R = T1
    ).
%  "1.2.3", "192.168.1.1": "один точка два точка три"
r_number(_, Ctx, T, Cs, R) :-
    num_start(Ctx),
    num(D, T, T1), dotted(T1, Ds, R), Ds \== [],
    maplist(int_nom, [D|Ds], Wss), dotted_join(Wss, Ws), conv(Ws, Cs).
int_nom(D, W) :- number_words(int(D), m, nom, W).
dotted(T, [D|Ds], R) :- p('.', T, T1), num(D, T1, T2), !, ( dotted(T2, Ds, R) -> true ; Ds = [], R = T2 ).
dotted_join([W], W).
dotted_join([W|Ws], Out) :- Ws \== [], dotted_join(Ws, Rest), append(W, ["точка"|Rest], Out).

number_after(_, _, A, _, C, T1, Cs, R) :-                     % "3/4" -> "три четвёртых"
    p('/', T1, T2), num(BD, T2, R), \+ ( p('/', R, R1), num(_, R1, _) ),
    number_chars(B, BD), A >= 1, B >= 2, B =< 100, A < B, BD \= ['0'|_],
    ru_frac_words(A, B, C, Ws), conv(Ws, Cs).
number_after(_, _, N, _, _, T1, Cs, R) :-                     % "5-летний", "100-летие", "2-комнатная"
    p('-', T1, T2), word(W, T2, R), ru_fold(W, F), append(Root, _, F), ru_compound_root(Root), !,
    ru_compound_prefix(N, P), append(P, W, Out), Cs = [c(Out, conv)].
number_after(_, Ctx, N, _, C0, T1, Cs, R4) :-                % "21-й", "5-го", "1990-х годов"
    p('-', T1, T2), word(S0, T2, R), ru_fold(S0, S),
    (   ( memberchk(S, ["ти", "ми"]) ; S == "х", N >= 2, N =< 4, \+ year_noun_next(R) ; memberchk(S, ["и", "ех", "ух"]) )
    ->  case_mark(S, C), ru_card_words(N, m, C, Ws), R4 = R
    ;   ord_suffix_norm(S, S1), ru_ord_forms_suffix(N, S1, Forms), Forms \== [],
        ( Ctx = ctx(_, _, PW), memberchk(PW, ["на", "в", "во"]), C0 == acc, \+ member(_-acc, Forms) -> C1 = prep ; C1 = C0 ),
        (   osp(R, R2), unit_chars(R2, U, R3), ru_unit(U, u(A, NC, G, After)), \+ R3 = [t(w, _)|_]
        ->  ( member(G-C1, Forms) -> C = C1 ; member(G-C, Forms) -> true ; Forms = [G-C|_] ),
            ru_ord_words(N, G, C, OW), ru_paradigm(NC, G, p(Sg, _)), ru_case_index(C, I), nth1(I, Sg, UW),
            adj_words(A, G, sg, C, AW), append([OW, AW, [UW], After], Ws), R4 = R3
        ;   choose_form(Ctx, C1, R, Forms, GN-C), ru_ord_words(N, GN, C, Ws), R4 = R
        )
    ),
    conv(Ws, Cs).
number_after(_, Ctx, N, _, C0, T1, Cs, R) :-                 % "в 2024 году", "XXI век" (by r_roman)
    N >= 1, osp(T1, T2), word(W0, T2, _), ru_fold(W0, W),
    ordinal_noun_case(Ctx, W, GN, C0, C), ordinal_not_cardinal(N, W, GN, C0), !,
    ru_ord_words(N, GN, C, Ws), conv(Ws, Cs), R = T1.
number_after(_, Ctx, N, _, C0, T1, Cs, R) :-                 % "2024 г." -> "...четвёртый год"
    osp(T1, T2), word("г", T2, T3), p('.', T3, R),
    \+ ( osp(R, R1), R1 = [t(w, [U|_])|_], ru_upper_letter(U) ),
    (   Ctx = ctx(_, _, PW), ru_month(_, _, MG), ru_fold(MG, PW) -> C = gen
    ;   num_case(Ctx, T1, C1), ( C1 == nom -> C = nom ; C = C1 )
    ), C0 = C0,
    year_noun(C, GW), ru_ord_words(N, m, C, Ws0), append(Ws0, [GW], Ws), conv(Ws, Cs).
number_after(O, Ctx, N, _, C0, T1, Cs, R) :-                 % "15 марта" -> "пятнадцатого марта"
    N >= 1, N =< 31, month_follows(T1), !,
    ( Ctx = ctx(_, _, PW), PW \== [], ru_prep_case(PW, _) -> ( C0 == ins -> C = gen ; C0 == prep -> C = gen ; C = C0 ) ; ru_opt(O, date_case, C) ),
    ru_ord_words(N, n, C, Ws), conv(Ws, Cs), R = T1.
number_after(O, Ctx, N, D, C, T1, Cs, R) :-                  % "5 млн руб."
    osp(T1, T2), scale_after(T2, S, T3), !,
    scale_words(int(D), S, C, SW),
    (   osp(T3, T4), unit_chars(T4, U, T5), \+ T5 = [t(w, _)|_], ( ru_currency(U, Un, _) ; ru_unit(U, Un) )
    ->  counted_after_scale(Un, C, UW), append(SW, UW, Ws), R = T5
    ;   Ws = SW, R = T3, U = []
    ),
    conv(Ws, Cs0), end_dot(U, R, Cs0, Cs), O = O, Ctx = Ctx, N = N.

%  A month name next, or after "по/до/-" and another day: "с 1 по 15 мая".
month_follows(T1) :-
    osp(T1, T2),
    (   word(W0, T2, _), ru_fold(W0, W), ru_month(_, _, MG), ru_fold(MG, W) -> true
    ;   ( word(P0, T2, T3), ru_fold(P0, P), memberchk(P, ["по", "до"]), osp(T3, T4) ; p(D, T2, T4), memberchk(D, "-–—") ),
        num(D2, T4, T5), length(D2, L), L =< 2, month_follows(T5)
    ).

year_noun_next(R) :- next_word(R, W), member(P, ["год", "гг"]), append(P, _, W), !.
year_noun(nom, "год"). year_noun(gen, "года"). year_noun(dat, "году"). year_noun(acc, "год").
year_noun(ins, "годом"). year_noun(prep, "году").

case_mark("ти", gen). case_mark("ми", ins). case_mark("х", gen). case_mark("и", gen).
case_mark("ех", gen). case_mark("ух", gen).

%  "ый", "ой", "ий" written in full are the same as "й"; "ого" as "го".
ord_suffix_norm(S, N) :-
    (   memberchk(S-N, ["ый"-"й", "ий"-"й", "ой"-"й", "ей"-"й", "ья"-"я", "ье"-"е", "ьей"-"й", "ем"-"м", "им"-"м", "ью"-"ю", "ьи"-"е", "ого"-"го", "его"-"го", "ому"-"му", "ему"-"му",
                        "ая"-"я", "ое"-"е", "ые"-"е", "ых"-"х", "ым"-"м", "ом"-"м", "ыми"-"ми", "ую"-"ю"]) -> true
    ;   N = S
    ).

%  Among the forms that fit the suffix: the preposition's case, the gender
%  and number of the noun after it.
choose_form(_, C0, R, Forms, F) :-
    noun_after_gns(R, Gs),
    (   C0 \== nom, member(G-C0, Gs), member(G-C0, Forms) -> F = G-C0
    ;   member(F, Gs), member(F, Forms) -> true
    ;   C0 \== nom, member(G-C0, Forms) -> F = G-C0
    ;   Forms = [F|_]
    ), !.

%  What the noun's ending allows (gender or plural, case), likeliest first.
noun_after_gns(R, Gs) :-
    (   next_word(R, W), W = [_, _|_]
    ->  (   ( append(_, "ами", W) ; append(_, "ями", W) ) -> Gs = [pl-ins]
        ;   ( append(_, "ах", W) ; append(_, "ях", W) ) -> Gs = [pl-prep]
        ;   ( append(_, "ов", W) ; append(_, "ев", W) ) -> Gs = [pl-gen]
        ;   ( append(_, "ам", W) ; append(_, "ям", W) ) -> Gs = [pl-dat]
        ;   append(_, "ой", W) -> Gs = [f-ins, f-gen, f-dat, f-prep, m-nom]
        ;   append(_, "ей", W) -> Gs = [f-ins, pl-gen, m-nom]
        ;   ( append(_, "ом", W) ; append(_, "ем", W) ) -> Gs = [m-ins, n-ins]
        ;   last(W, E),
            (   memberchk(E, "ая") -> Gs = [f-nom, m-gen, n-gen]
            ;   memberchk(E, "ую") -> Gs = [f-acc, m-dat, n-dat]
            ;   memberchk(E, "о") -> Gs = [n-nom, n-acc]
            ;   E == 'е' -> Gs = [m-prep, f-prep, f-dat, n-prep, n-nom]
            ;   memberchk(E, "ыи") -> Gs = [pl-nom, f-gen, f-dat, f-prep, pl-acc]
            ;   E == 'ь' -> ( fem_soft(W) -> Gs = [f-nom, f-acc] ; Gs = [m-nom, m-acc] )
            ;   Gs = [m-nom, m-acc]
            )
        )
    ;   Gs = [m-nom]
    ).
noun_after_gn(R, GN, C) :- noun_after_gns(R, [GN-C|_]).

%  "21 год" is a count, "2021 год" a year; "в 2024 году" cannot be a count
%  ("в 2024 годах"); "век" in the singular is always an ordinal.
ordinal_not_cardinal(N, W, GN, C0) :-
    (   append("век", _, W) -> GN \== pl
    ;   append("год", _, W), N >= 1000 -> true
    ;   ru_ordinal_noun(Stem, G, NC), append(Stem, _, W), ru_paradigm(NC, G, P),
        \+ ( member(Cx, [C0, nom]), ru_counted(N, Cx, P, F), ru_fold(F, W) )
    ), !.

%  Nouns an ordinal without a suffix agrees with: "году" -> m prep (after
%  "в") or dat; "века" -> gen; "годах" -> pl prep.
ordinal_noun_case(ctx(_, _, PW), W, GN, _, C) :-
    ru_ordinal_noun(Stem, G, NC), append(Stem, _, W),
    ru_paradigm(NC, G, p(Sg, Pl)),
    (   nth1(I, Sg, F), ru_fold(F, W) -> GN = G, ru_case_index(C0, I)
    ;   nth1(I, Pl, F), ru_fold(F, W) -> GN = pl, ru_case_index(C0, I)
    ), !,
    (   C0 == dat, memberchk(PW, ["в", "во", "на", "о", "об", "при"]) -> C = prep
    ;   C0 == nom, PW \== [], ru_prep_case(PW, acc) -> C = acc
    ;   C = C0
    ).

%  Number + unit or currency: "5 км", "на 5%", "12,50 руб.", "100 км/ч"
unit_after(O, V, C, T1, Cs, R) :-
    osp(T1, T2), unit_chars(T2, U, T3), U \== [],
    \+ T3 = [t(w, _)|_], \+ T3 = [t(n, _)|_],
    (   ru_currency(U, Un, Sub) -> money_words(O, V, C, Un, Sub, Ws)
    ;   ru_unit(U, Un) -> value_n(V, N), unit_words(V, N, C, Un, Ws)
    ),
    R = T3, conv(Ws, Cs0), end_dot(U, R, Cs0, Cs).

%  "... 100 руб." at the end of a sentence: the abbreviation's dot ends it too.
end_dot(U, R, Cs0, Cs) :-
    ( last(U, ('.')), abbr_sentence_end(R) -> append(Cs0, [c(".", raw)], Cs) ; Cs = Cs0 ).

%  Unit characters: letters, ²³°%‰/·, a dot of an abbreviation ("руб.", "л.с.").
unit_chars(T, U, R) :-
    unit_pieces(T, Ps, R0), Ps \== [], append(Ps, U0),
    (   unit_known(U0) -> U = U0, R = R0
    ;   append(U1, ".", U0), unit_known(U1) -> U = U1, R = [t(p, [('.')])|R0]   % sentence end after the unit
    ;   U = U0, R = R0
    ).
unit_known(U) :- ( ru_unit(U, _) ; ru_currency(U, _, _) ), !.
unit_pieces(T, [P|Ps], R) :-
    unit_piece(T, P, T1), !,
    ( unit_pieces(T1, Ps, R) -> true ; Ps = [], R = T1 ).
unit_piece([t(w, W)|R], W, R).
unit_piece([t(p, [C])|R], [C], R) :- memberchk(C, "²³°%‰/·℃$€£¥₽₴₸₿").
unit_piece([t(p, [('.')])|R], ".", R) :-
    (   R = [t(s, _), t(w, [U|_])|_] -> \+ ru_upper_letter(U) ; true ).
unit_piece([t(n, D)|R], D, R) :- memberchk(D, ["2", "3"]).

%  A dash after a number: compact "пять-семь" / from_to "от пяти до семи"
range_start(O, Ctx, V, T1, Cs, R) :-
    ru_opt(O, range_style, from_to), V = int(D),
    p(Dash, T1, T2), memberchk(Dash, "-–—"), T2 = [t(n, _)|_],
    \+ ( Ctx = ctx(_, _, PW), PW \== [] ),
    number_chars(N, D), ru_card_words(N, m, gen, Ws),
    Cs = [c("от", conv), c(" ", space)|Cs1], conv(Ws, Cs1), R = T1.

% ---- Roman numerals --------------------------------------------------------------------------------

%  "XXI век" / "в XXI веке" (ordinal with the noun), "Пётр I" -> "Пётр Первый",
%  "Екатерина II" -> "Екатерина Вторая", "глава IV" -> "глава четыре"
r_roman(_, Ctx, T, Cs, R) :-
    word(W, T, R), W = [_|_], ru_roman(W, N), \+ R = [t(p, [('-')])|_],
    (   osp(R, R1), word(NW0, R1, _), ru_fold(NW0, NW), ordinal_noun_case(Ctx, NW, GN, nom, C)
    ->  ru_ord_words(N, GN, C, Ws)
    ;   Ctx = ctx(t(w, [P|PR]), true, PWf), ru_upper_letter(P), ru_cyr(P),
        \+ memberchk(PWf, ["глава", "том", "часть", "раздел", "статья", "пункт", "класс", "этап", "фаза", "книга", "серия", "сезон", "акт", "уровень"])
    ->  ( last(PR, E), memberchk(E, "ая") -> G = f ; G = m ), ru_ord_words(N, G, nom, Ws0), cap_all(Ws0, Ws)
    ;   W = [_, _|_], osp(R, R1), R1 = [t(w, [L|_])|_], ru_lower_letter(L), ru_cyr(L)
    ->  noun_after_gn(R, GN, C), ru_ord_words(N, GN, C, Ws)
    ;   Ctx = ctx(t(w, _), true, _), W = [_, _|_] -> ru_card_words(N, m, nom, Ws)
    ),
    conv(Ws, Cs).
cap_all([], []).
cap_all([W|Ws], [C|Cs]) :- ru_cap(W, C), cap_all(Ws, Cs).

% ---- signs, dashes, symbols ----------------------------------------------------------------------------

r_sign(Ctx, T, [c(SW, conv)], R) :-
    num_start(Ctx), \+ Ctx = ctx(t(w, _), false, _), \+ Ctx = ctx(t(n, _), _, _),
    p(S, T, R), memberchk(S-SW, [('-')-"минус", '−'-"минус", ('+')-"плюс", '±'-"плюс-минус"]),
    R = [t(n, _)|_].

r_dash(O, ctx(t(n, _), Sp, _), T, Cs, R) :-
    ( Sp == false -> p(D, T, R) ; p(D, T, R0), memberchk(D, "–—"), sp(R0, R) ),
    memberchk(D, "-–—"), R = [t(n, _)|_],
    (   ru_opt(O, range_style, from_to) -> Cs = [c(" до ", conv), pw("до")]
    ;   Cs = [c("-", raw), pw([])]
    ).
r_dash(_, ctx(t(n, _), false, _), T, [c(" ", space)], R) :- p((':'), T, R), R = [t(n, _)|_].   % "3:1"
r_dash(_, ctx(t(w, W), false, _), T, [c(" ", space)], R) :-                                     % "Су-27", "COVID-19"
    p(('-'), T, R), R = [t(n, _)|_], ( ru_all_upper(W) -> true ; ru_word_acronym(W, _) -> true ; W = [_, _|_] ).
r_dash(_, ctx(t(w, _), false, _), T, [c(" ", space)], R) :- p(('/'), T, R), R = [t(w, _)|_].

r_symbol(ctx(P, Sp, _), T, Cs, R) :-
    p(S, T, R),
    (   ru_symbol_word([S], W) -> true
    ;   Sp == true, P = t(n, _), R = [t(s, _), t(n, _)|_],
        memberchk(S-W, [('-')-"минус", ('/')-"разделить на", ('*')-"умножить на", (':')-"разделить на", '–'-"минус"])
    ),
    ( S == ('@') -> R = [t(s, _)|_] ; true ),
    Cs = [c(W, conv)].
r_symbol(_, T, [c("номер", conv)], R) :- p('№', T, R).
r_symbol(_, T, [c("хештег", conv)], R) :- p(('#'), T, R), R = [t(w, _)|_].
r_symbol(_, T, [], R) :- p(S, T, R), memberchk(S, "™®").
r_symbol(ctx(t(n, _), _, _), T, [c("на", conv)], R) :- word(X, T, R), memberchk(X, ["x", "х"]), R = [t(n, _)|_].

% ---- abbreviations -------------------------------------------------------------------------------------

r_abbreviation(O, Ctx, T, Cs, R) :-
    ru_opt(O, expand_abbreviations, true),
    ( T = [t(w, _)|_] ; T = [t(p, ['№'])|_] ), \+ Ctx = ctx(t(w, _), false, _),
    abbr_take(T, 8, Raw0),
    ( Raw0 = [F|RR], ru_upper_letter(F), ru_lower_char(F, LF), Raw = [LF|RR], Cap = true ; Raw = Raw0, Cap = false ),
    ru_abbreviation(A0, Sp0, Cond), append(A0, After, Raw), \+ ( After = [C|_], ru_letter(C) ),
    ( Cap == true -> A0 = [_|AR], A = [F|AR], ( Cond == before_capital -> fail ; true ), ru_cap(Sp0, Sp1) ; A = A0, Sp1 = Sp0 ),
    abbr_tokens(A, T, R),
    abbr_ok(Cond, Ctx, R),
    (   last(A, ('.')), abbr_sentence_end(R), memberchk(A0, ["т.д.", "т. д.", "т.п.", "т. п.", "др.", "пр.", "н.э.", "н. э."])
    ->  append(Sp1, ".", Sp)
    ;   Sp = Sp1
    ),
    Cs = [c(Sp, conv)].
abbr_sentence_end([]).
abbr_sentence_end([t(s, _)]).
abbr_sentence_end([t(s, _), t(w, [C|_])|_]) :- ru_upper_letter(C).
abbr_take(_, 0, []) :- !.
abbr_take([], _, []).
abbr_take([t(Ty, Cs)|Ts], N, Out) :-
    (   Ty == s -> ( Ts = [t(w, [L|_])|_], ru_lower_letter(L), N > 2 -> N1 is N - 1, abbr_take(Ts, N1, Out1), Out = [' '|Out1] ; Out = [] )
    ;   N1 is N - 1, abbr_take(Ts, N1, Out1), append(Cs, Out1, Out)
    ).
abbr_tokens([], T, T) :- !.
abbr_tokens(A, [t(s, _)|Ts], R) :- !, A = [' '|A1], abbr_tokens(A1, Ts, R).
abbr_tokens(A, [t(_, Cs)|Ts], R) :- append(Cs, A1, A), abbr_tokens(A1, Ts, R).
abbr_ok(any, _, _).
abbr_ok(before_number, _, R) :- next_tok(t(n, _), R).
abbr_ok(after_number, ctx(t(n, _), _, _), _).
abbr_ok(before_capital, _, R) :- next_tok(t(w, [U|_]), R), ru_upper_letter(U).

%  A unit word after "тыс."/"млн" written as a word already: kept.
r_unit_after_scale(_, _, _, _, _) :- fail.

% ---- acronyms ----------------------------------------------------------------------------------------------

r_acronym(O, Ctx, T, Cs, R) :-
    word(W, T, R), ru_all_upper(W),
    \+ Ctx = ctx(t(w, _), false, _),
    (   ru_word_acronym(W, Sp) -> Cs = [c(Sp, conv)]
    ;   ru_opt(O, spell_acronyms, true),
        ( W = [_, _|_] -> true ; R = [t(n, _)|_] ; R = [t(p, [('-')]), t(n, _)|_] ; Ctx = ctx(t(n, _), false, _) ),
        \+ ru_roman(W, _),
        maplist(letter_words, W, LWs), append(LWs, Ws), conv(Ws, Cs)
    ).
letter_words(C, Ws) :-
    (   ru_letter_name(C, N) -> true ; ru_latin_letter_name(C, N) -> true ; ru_lower_char(C, L), N = [L] ),
    ru_split_spaces(N, Ws).

% ---- helpers for ITN --------------------------------------------------------------------------------------

%  ru_noun_case(+Paradigm, +Word, -GN, -Case): exported for the ITN.
ru_noun_case(NC, W, GN, C) :-
    ru_paradigm(NC, m, p(Sg, Pl)),
    ( nth1(I, Sg, F), ru_fold(F, W), GN = sg ; nth1(I, Pl, F), ru_fold(F, W), GN = pl ),
    ru_case_index(C, I).
