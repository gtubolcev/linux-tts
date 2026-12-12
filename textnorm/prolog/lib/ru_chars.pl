%% BEGIN SWI HEADER
:- encoding(utf8).
:- module(ru_chars, [ ru_lower_char/2, ru_upper_char/2, ru_lower/2, ru_cap/2, ru_letter/1,
                      ru_upper_letter/1, ru_lower_letter/1, ru_cyr/1, ru_latin/1, ru_digit/1,
                      ru_vowel/1, ru_space/1, ru_apostrophe/1, ru_all_upper/1, ru_join/3,
                      ru_split_spaces/2, ru_clean_input/2, ru_fold/2, ru_all_digits/1 ]).
:- set_prolog_flag(double_quotes, chars).
%% END SWI HEADER
/*  Russian characters: case, letters, 'ё' folding, input clean-up. */

ru_lower_char(C, L) :- ru_case(L, C), !.
ru_lower_char(C, C).
ru_upper_char(C, U) :- ru_case(C, U), !.
ru_upper_char(C, C).

ru_case('а', 'А'). ru_case('б', 'Б'). ru_case('в', 'В'). ru_case('г', 'Г'). ru_case('д', 'Д').
ru_case('е', 'Е'). ru_case('ё', 'Ё'). ru_case('ж', 'Ж'). ru_case('з', 'З'). ru_case('и', 'И').
ru_case('й', 'Й'). ru_case('к', 'К'). ru_case('л', 'Л'). ru_case('м', 'М'). ru_case('н', 'Н').
ru_case('о', 'О'). ru_case('п', 'П'). ru_case('р', 'Р'). ru_case('с', 'С'). ru_case('т', 'Т').
ru_case('у', 'У'). ru_case('ф', 'Ф'). ru_case('х', 'Х'). ru_case('ц', 'Ц'). ru_case('ч', 'Ч').
ru_case('ш', 'Ш'). ru_case('щ', 'Щ'). ru_case('ъ', 'Ъ'). ru_case('ы', 'Ы'). ru_case('ь', 'Ь').
ru_case('э', 'Э'). ru_case('ю', 'Ю'). ru_case('я', 'Я').
ru_case(a, 'A'). ru_case(b, 'B'). ru_case(c, 'C'). ru_case(d, 'D'). ru_case(e, 'E').
ru_case(f, 'F'). ru_case(g, 'G'). ru_case(h, 'H'). ru_case(i, 'I'). ru_case(j, 'J').
ru_case(k, 'K'). ru_case(l, 'L'). ru_case(m, 'M'). ru_case(n, 'N'). ru_case(o, 'O').
ru_case(p, 'P'). ru_case(q, 'Q'). ru_case(r, 'R'). ru_case(s, 'S'). ru_case(t, 'T').
ru_case(u, 'U'). ru_case(v, 'V'). ru_case(w, 'W'). ru_case(x, 'X'). ru_case(y, 'Y').
ru_case(z, 'Z').

ru_lower([], []).
ru_lower([C|Cs], [L|Ls]) :- ru_lower_char(C, L), ru_lower(Cs, Ls).
ru_cap([], []).
ru_cap([C|Cs], [U|Cs]) :- ru_upper_char(C, U).

ru_letter(C) :- ru_case(C, _), !.
ru_letter(C) :- ru_case(_, C), !.
ru_letter(C) :- memberchk(C, "éèàáóúíñçäöüßÉÄÖÜ").
ru_lower_letter(C) :- ru_case(C, _), !.
ru_upper_letter(C) :- ru_case(_, C).
ru_cyr(C) :- char_code(C, K), ( K >= 0x410, K =< 0x44F -> true ; K =:= 0x401 -> true ; K =:= 0x451 ).
ru_latin(C) :- ru_letter(C), \+ ru_cyr(C).
ru_digit(C) :- memberchk(C, "0123456789").
ru_all_digits([D]) :- ru_digit(D).
ru_all_digits([D|Ds]) :- ru_digit(D), ru_all_digits(Ds).
ru_vowel(C) :- memberchk(C, "аеёиоуыэюяАЕЁИОУЫЭЮЯ").
ru_space(C) :- memberchk(C, " \t\n\r\x00A0\\x202F\\x2009\").
ru_apostrophe(C) :- memberchk(C, "'’").

ru_all_upper([C|Cs]) :- ru_upper_letter(C), ru_all_upper_(Cs).
ru_all_upper_([]).
ru_all_upper_([C|Cs]) :- ru_upper_letter(C), ru_all_upper_(Cs).

%  Lowercase with 'ё' as е: the key words are compared by.
ru_fold([], []).
ru_fold([C|Cs], [F|Fs]) :- ru_lower_char(C, L), ( L == 'ё' -> F = 'е' ; F = L ), ru_fold(Cs, Fs).

ru_join(_, [], []).
ru_join(_, [W], W) :- !.
ru_join(Sep, [W|Ws], Out) :- ru_join(Sep, Ws, Rest), append(W, Sep, W1), append(W1, Rest, Out).

ru_split_spaces(Cs, Ws) :- ru_skip_sp(Cs, Cs1), ru_split_(Cs1, Ws).
ru_split_([], []) :- !.
ru_split_(Cs, [W|Ws]) :- ru_word_(Cs, W, Rest), ru_skip_sp(Rest, Rest1), ru_split_(Rest1, Ws).
ru_word_([], [], []).
ru_word_([C|Cs], W, Rest) :- ( ru_space(C) -> W = [], Rest = [C|Cs] ; W = [C|W1], ru_word_(Cs, W1, Rest) ).
ru_skip_sp([C|Cs], R) :- ru_space(C), !, ru_skip_sp(Cs, R).
ru_skip_sp(Cs, Cs).

%  Latin look-alikes inside Cyrillic words ("Москвa" with a Latin a) -> Cyrillic;
%  the combining acute (stress mark) is dropped.
ru_clean_input(Cs0, Out) :- ru_drop_stress(Cs0, Cs1), ru_homoglyphs(Cs1, none, Out).
ru_drop_stress([], []).
ru_drop_stress(['\x301\'|Cs], Os) :- !, ru_drop_stress(Cs, Os).
ru_drop_stress([C|Cs], [C|Os]) :- ru_drop_stress(Cs, Os).
ru_homoglyphs([], _, []).
ru_homoglyphs([C|Cs], Prev, [O|Os]) :-
    (   ru_homoglyph(C, K), ( ru_cyr_letter(Prev) ; Cs = [N|_], ru_cyr_letter(N) ) -> O = K
    ;   O = C
    ),
    ru_homoglyphs(Cs, O, Os).
ru_cyr_letter(C) :- C \== none, ru_cyr(C).
ru_homoglyph(a, 'а'). ru_homoglyph(e, 'е'). ru_homoglyph(o, 'о'). ru_homoglyph(p, 'р'). ru_homoglyph(c, 'с').
ru_homoglyph(y, 'у'). ru_homoglyph(x, 'х'). ru_homoglyph('A', 'А'). ru_homoglyph('B', 'В').
ru_homoglyph('E', 'Е'). ru_homoglyph('K', 'К'). ru_homoglyph('M', 'М'). ru_homoglyph('H', 'Н').
ru_homoglyph('O', 'О'). ru_homoglyph('P', 'Р'). ru_homoglyph('C', 'С'). ru_homoglyph('T', 'Т').
ru_homoglyph('X', 'Х').
