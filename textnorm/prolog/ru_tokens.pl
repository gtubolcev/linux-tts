%% BEGIN SWI HEADER
:- encoding(utf8).
:- module(ru_tokens, [ ru_tokens/2, ru_tokenize_subs/2, ru_sentence_subs/2, ru_byte_len/2 ]).
:- use_module(lib/ru_chars).
:- use_module(lib/ru_lexicon).
:- set_prolog_flag(double_quotes, chars).
%% END SWI HEADER
/*  Tokens for the rules (Russian): t(w, Letters), t(n, Digits), t(s, Spaces),
    t(p, [Char]) for anything else.

    Public tokenizer (ru_tokenize_subs/2) and sentence splitter
    (ru_sentence_subs/2): sub(ByteStart, ByteStop, Text) items.
*/

ru_tokens([], []).
ru_tokens([C|Cs], [t(T, [C|W])|Ts]) :-
    (   ru_letter(C) -> T = w, ru_run(ru_letter, Cs, W, Rest)
    ;   ru_digit(C) -> T = n, ru_run(ru_digit, Cs, W, Rest)
    ;   ru_space(C) -> T = s, ru_run(ru_space, Cs, W, Rest)
    ;   T = p, W = [], Rest = Cs
    ),
    ru_tokens(Rest, Ts).

ru_run(P, [C|Cs], [C|W], Rest) :- call(P, C), !, ru_run(P, Cs, W, Rest).
ru_run(_, Cs, [], Cs).

% ---------------------------------------------------------------------------
% Public tokenizer: words (with an apostrophe suffix and inner hyphens),
% numbers (with inner . , : / between digits), and single other characters.
% ---------------------------------------------------------------------------

ru_tokenize_subs(Cs, Subs) :- ru_tok_items(Cs, 0, Subs).

ru_tok_items([], _, []).
ru_tok_items([C|Cs], B, Subs) :-
    (   ru_space(C) -> ru_byte_len([C], L), B1 is B + L, ru_tok_items(Cs, B1, Subs)
    ;   ru_tok_one([C|Cs], Tok, Rest), ru_byte_len(Tok, L), B1 is B + L,
        Subs = [sub(B, B1, Tok)|Subs1], ru_tok_items(Rest, B1, Subs1)
    ).

ru_tok_one([C|Cs], [C|W], Rest) :-
    ru_letter(C), !, ru_word_body(Cs, W, Rest).
ru_tok_one([C|Cs], [C|W], Rest) :-
    ru_digit(C), !, ru_num_body(Cs, W, Rest).
ru_tok_one([C|Cs], [C], Cs).

ru_word_body([C|Cs], [C|W], Rest) :- ru_letter(C), !, ru_word_body(Cs, W, Rest).
ru_word_body([A, C|Cs], [A, C|W], Rest) :-
    ( ru_apostrophe(A) ; A == ('-') ), ru_letter(C), !, ru_word_body(Cs, W, Rest).
ru_word_body(Cs, [], Cs).

ru_num_body([C|Cs], [C|W], Rest) :- ru_digit(C), !, ru_num_body(Cs, W, Rest).
ru_num_body([S, C|Cs], [S, C|W], Rest) :-
    memberchk(S, ".,:/"), ru_digit(C), !, ru_num_body(Cs, W, Rest).
ru_num_body([A, C|Cs], [A, C|W], Rest) :-
    ru_apostrophe(A), ru_letter(C), !, ru_word_body(Cs, W, Rest).
ru_num_body(Cs, [], Cs).

ru_byte_len([], 0).
ru_byte_len([C|Cs], N) :-
    char_code(C, K),
    ( K < 0x80 -> L = 1 ; K < 0x800 -> L = 2 ; K < 0x10000 -> L = 3 ; L = 4 ),
    ru_byte_len(Cs, N0), N is N0 + L.

% ---------------------------------------------------------------------------
% Sentences: end at . ! ? … (and runs of them, closing quotes/brackets)
% followed by space and a capital letter, a digit, a quote or the end;
% not after a known abbreviation, a single capital initial, or an
% ordinal number ("5. sınıf" goes on in lowercase anyway).
% ---------------------------------------------------------------------------

ru_sentence_subs(Cs, Subs) :- ru_skip_spaces(Cs, Cs1, B), ru_sent(Cs1, B, [], Subs).

%  ru_sent(+Rest, +ByteStartOfCurrent, +CurrentReversed, -Subs)
ru_sent([], B, Cur, Subs) :- ru_flush(B, Cur, Subs, []).
ru_sent([C|Cs], B, Cur, Subs) :-
    (   memberchk(C, ".!?…"), ru_take_end(Cs, End, Rest), ru_sentence_break(Cur, C, Rest)
    ->  append([C|End], [], E), reverse(E, ER), append(ER, Cur, Cur1),
        ru_flush(B, Cur1, Subs, Subs1),
        reverse(Cur1, CurF), ru_byte_len(CurF, L), B1 is B + L,
        ru_skip_spaces(Rest, Rest1, SpB), B2 is B1 + SpB,
        ru_sent(Rest1, B2, [], Subs1)
    ;   ru_sent(Cs, B, [C|Cur], Subs)
    ).

ru_take_end([C|Cs], [C|E], Rest) :- memberchk(C, ".!?…\"”»)’'"), !, ru_take_end(Cs, E, Rest).
ru_take_end(Cs, [], Cs).

ru_skip_spaces([C|Cs], Rest, N) :- ru_space(C), !, ru_skip_spaces(Cs, Rest, N0), ru_byte_len([C], L), N is N0 + L.
ru_skip_spaces(Cs, Cs, 0).

ru_sentence_break(CurRev, C, Rest) :-
    (   Rest = [] -> true
    ;   Rest = [S|R1], ru_space(S), ru_skip_spaces(R1, [N|_], _),
        ( ru_upper_letter(N) ; ru_digit(N) ; memberchk(N, "\"“«(-–—") )
    ),
    \+ ( C == ('.'), ru_no_break_before(CurRev) ).

%  The word before the dot: an abbreviation, an initial, a number.
ru_no_break_before(CurRev) :-
    ru_last_word(CurRev, W), W \== [],
    (   append(W, ".", WD), ru_abbreviation(WD, _, _), \+ memberchk(WD, ["др.", "пр."])
    ;   memberchk(W, ["т", "н", "г", "в", "д", "п", "ч", "ст", "им", "ул", "пл", "кв", "т.е", "т.д", "т.п", "н.э"])
    ;   W = [U], ru_upper_letter(U)
    ;   ru_all_digits_(W), ru_last_word_follows(CurRev)
    ).
ru_last_word(CurRev, W) :- ru_word_rev(CurRev, WR), reverse(WR, W).
ru_word_rev([C|Cs], [C|W]) :- \+ ru_space(C), \+ memberchk(C, "(\"“«"), !, ru_word_rev(Cs, W).
ru_word_rev(_, []).
ru_all_digits_([D]) :- ru_digit(D).
ru_all_digits_([D|Ds]) :- ru_digit(D), ru_all_digits_(Ds).
%  A number alone at the sentence start ("1. Madde ..."): a list item.
ru_last_word_follows(CurRev) :- ru_word_rev(CurRev, WR), length(WR, L), length(CurRev, L).

ru_flush(_, [], S, S) :- !.
ru_flush(B, CurRev, [sub(B, E, Cur)|S], S) :-
    reverse(CurRev, Cur0), ru_trim_end(Cur0, Cur), ru_byte_len(Cur, L), E is B + L.
ru_trim_end(Cs, T) :- reverse(Cs, R), ru_drop_sp(R, R1), reverse(R1, T).
ru_drop_sp([C|Cs], R) :- ru_space(C), !, ru_drop_sp(Cs, R).
ru_drop_sp(Cs, Cs).
