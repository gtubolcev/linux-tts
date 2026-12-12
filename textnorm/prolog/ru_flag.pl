%% BEGIN SWI HEADER
:- encoding(utf8).
:- module(ru_flag, [ ru_flag/2 ]).
:- use_module(lib/ru_chars).
:- use_module(lib/ru_numbers).
:- use_module(lib/ru_lexicon).
:- use_module(ru_tokens).
:- set_prolog_flag(double_quotes, chars).
%% END SWI HEADER
/*  The judgement calls Russian normalization makes.

    ru_flag(+Chars, -Spans): span(Start, Stop, Text, Reason, Category, Severity),
    UTF-8 byte offsets. Categories:
      case_by_preposition   "в 5 ...", "с 5 ...", "на 5 ...": a case chosen for a preposition
                            that takes more than one
      case_default          a number with no preposition: nominative assumed
                            (a verb may want another case: "достиг 5 км")
      gender_guess          1 or 2 before a noun whose gender was guessed
      ordinal_or_cardinal   "21 год", "в 2024 году": count or year
      date_case             "15 марта" without a preposition: genitive assumed
      date_order            "05.06.2024": day first assumed
      roman_numeral         "Пётр I", "XXI век", "Глава IV"
      abbreviation          "г." (год or город), "с." (страница or село), "см." (смотри)
      unknown_acronym       spelled letter by letter
      range_or_score        "3-1", "5–7"
      foreign_word          read from the lexicon
    Severity: warning | info.
*/

ru_flag(In, Spans) :- ru_tokens(In, Toks), offsets(Toks, 0, OT), scan(OT, [], Spans).

offsets([], _, []).
offsets([t(T, C)|Ts], B, [o(T, C, B, E)|Os]) :- ru_byte_len(C, L), E is B + L, offsets(Ts, E, Os).

%  scan(Tokens, PrevWordFolded, Spans)
scan([], _, []).
scan(Ts, PW, Spans) :-
    Ts = [T|Rest],
    (   rule(PW, Ts, Len, Reason, Cat, Sev)
    ->  length(Span, Len), append(Span, After, Ts), Span = [o(_, _, S, _)|_], last(Span, o(_, _, _, E)),
        text(Span, Text), Spans = [span(S, E, Text, Reason, Cat, Sev)|Spans1],
        scan(After, PW, Spans1)
    ;   ( T = o(w, W, _, _) -> ru_fold(W, PW1) ; T = o(s, _, _, _) -> PW1 = PW ; PW1 = [] ),
        scan(Rest, PW1, Spans)
    ).
text([], []).
text([o(_, C, _, _)|Os], T) :- text(Os, T1), append(C, T1, T).

nw(T, W) :- ( T = [o(s, _, _, _), o(w, W0, _, _)|_] -> true ; T = [o(w, W0, _, _)|_] ), ru_fold(W0, W).

rule(_, [o(n, DD, _, _), o(p, [S], _, _), o(n, MM, _, _), o(p, [S], _, _), o(n, YY, _, _)|_], 5,
     "day and month could be swapped; day first assumed", date_order, warning) :-
    memberchk(S, "./"), length(YY, LY), memberchk(LY, [2, 4]),
    number_chars(D, DD), number_chars(M, MM), D =< 12, M =< 12, D =\= M.
rule(PW, [o(n, D, _, _)|R], 1, "day of month read in the genitive (\"пятнадцатого\")", date_case, info) :-
    \+ ( PW \== [], ru_prep_case(PW, _) ), number_chars(N, D), N =< 31,
    nw(R, W), ru_month(_, _, G), ru_fold(G, W).
rule(_, [o(n, D, _, _)|R], 1, R0, ordinal_or_cardinal, info) :-
    nw(R, W), ( append("год", _, W) ; append("век", _, W) ), number_chars(N, D),
    ( N >= 1000 -> R0 = "read as a year (ordinal)" ; R0 = "read as a count unless the noun cannot follow one" ).
rule(PW, [o(n, D, _, _)|R], 1, Reason, case_by_preposition, warning) :-
    memberchk(PW, ["в", "во", "с", "со", "на", "за", "по"]),
    D = [_|_], \+ ( nw(R, W), ru_month(_, _, G), ru_fold(G, W) ),
    append(["case chosen for \"", PW, "\" (it takes more than one)"], Reason).
rule(PW, [o(n, D, _, _)|R], 1, "1 or 2: gender guessed from the noun", gender_guess, info) :-
    PW = PW, number_chars(N, D), L1 is N mod 10, memberchk(L1, [1, 2]), N mod 100 =\= 11, N mod 100 =\= 12,
    nw(R, W), \+ unit_like(R), last(W, E), memberchk(E, "ьеи").
rule(_, [o(w, W, _, _)|R], 1, Reason, roman_numeral, info) :-
    W = [_|_], ru_roman(W, N), N > 0, \+ R = [o(p, [('-')], _, _)|_],
    ( nw(R, NW), ( append("век", _, NW) ; append("год", _, NW) ) -> Reason = "Roman numeral read as an ordinal with the noun"
    ; Reason = "Roman numeral: ordinal after a name, number after a common noun" ).
rule(_, [o(w, "г", _, _), o(p, [('.')], _, _)|_], 2, "\"г.\": год after a number, город before a name", abbreviation, info).
rule(_, [o(w, "с", _, _), o(p, [('.')], _, _)|_], 2, "\"с.\": страница before a number, село before a name", abbreviation, info).
rule(_, [o(n, A, _, _), o(p, [D], _, _), o(n, B, _, _)|_], 3, "read as a range or a score", range_or_score, info) :-
    memberchk(D, "-–:"), length(A, LA), LA =< 4, length(B, LB), LB =< 4.
rule(_, [o(w, W, _, _)|_], 1, "all capitals: spelled letter by letter", unknown_acronym, info) :-
    W = [_, _|_], ru_all_upper(W), \+ ru_word_acronym(W, _), \+ ru_known_acronym(W), \+ ru_roman(W, _),
    \+ ru_unit(W, _), \+ ru_currency(W, _, _).
rule(_, [o(w, W, _, _)|_], 1, "foreign word read from the lexicon", foreign_word, info) :-
    ru_lower(W, L), ru_foreign(L, _).

unit_like(R) :- ( R = [o(s, _, _, _), o(w, W, _, _)|_] ; R = [o(w, W, _, _)|_] ), ( ru_unit(W, _) ; ru_currency(W, _, _) ), !.
