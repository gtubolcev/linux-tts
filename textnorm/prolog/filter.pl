/*  filter.pl - ru-tn-prolog as a line filter for tts-normalize (common/tts-normalize.py)

    Reads one line of text from stdin, writes the spoken form as one line.
    A line it cannot handle comes back as it was; the program ends at EOF.
    Started by the helper as: swipl filter.pl

    Copyright (C) 2026 Grigory Tuboltsev
    SPDX-License-Identifier: GPL-3.0-or-later
    ru-tn-prolog itself (the other files here) is MIT, (c) 2026 Yehor Smoliakov;
    see LICENSE and README-linux-tts.
*/
:- initialization(main, main).
:- use_module(rutn).

main :-
    set_stream(user_input, encoding(utf8)),
    set_stream(user_output, encoding(utf8)),
    catch(warm_up, _, true),
    loop.

loop :-
    read_line_to_string(user_input, Line),
    (   Line == end_of_file
    ->  true
    ;   speak(Line, Out),
        format("~s~n", [Out]),
        flush_output,
        loop
    ).

speak(Line, Out) :-
    (   catch(normalize(Line, S), _, fail)
    ->  true
    ;   S = Line
    ),
    string_codes(S, Cs),
    maplist(one_line, Cs, Out).

one_line(C, D) :- ( memberchk(C, [9, 10, 13]) -> D = 32 ; D = C ).
