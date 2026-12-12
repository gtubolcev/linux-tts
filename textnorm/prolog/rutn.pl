:- encoding(utf8).
/*  SWI-Prolog front end: strings in, strings out.

    normalize(+Text, -Spoken), normalize(+Options, +Text, -Spoken)
    denormalize(+Spoken, -Text), denormalize(+Options, +Spoken, -Text)
    denormalize_asr(+Spoken, -Text), denormalize_asr(+Options, +Spoken, -Text)
        Options: fillers(drop), punctuate(true), asr_vocabulary(Words), currency_symbols(true)
    flag_uncertain(+Text, -Spans)     span(Start, Stop, Text, Reason, Category, Severity)
    tokenize(+Text, -Subs), split_sentences(+Text, -Subs)   sub(ByteStart, ByteStop, Text)
    normalize_batch/3, denormalize_batch/2, denormalize_asr_batch/3 (concurrent_maplist)

    The same .pl files run on Scryer Prolog inside Rust (see rust/).
*/
:- module(rutn, [ normalize/2, normalize/3, denormalize/2, denormalize/3, denormalize_asr/2,
                  denormalize_asr/3, tokenize/2, split_sentences/2, normalize_batch/3,
                  denormalize_batch/2, denormalize_asr_batch/3, warm_up/0, flag_uncertain/2 ]).
:- use_module(ru_tn).
:- use_module(ru_itn).
:- use_module(ru_tokens).
:- use_module(ru_flag).
:- use_module(lib/ru_chars).

normalize(In, Out) :- normalize([], In, Out).
normalize(Opts0, In, Out) :-
    maplist(opt_chars, Opts0, Opts),
    string_chars(In, Cs), ( once(ru_normalize(Opts, Cs, Os)) -> true ; Os = Cs ), string_chars(Out, Os).

denormalize(In, Out) :- denormalize([], In, Out).
denormalize(Opts0, In, Out) :-
    maplist(opt_chars, Opts0, Opts), string_chars(In, Cs), ( once(ru_itn(Opts, Cs, Os)) -> true ; Os = Cs ), string_chars(Out, Os).
denormalize_asr(In, Out) :- denormalize_asr([], In, Out).
denormalize_asr(Opts, In, Out) :- denormalize([asr|Opts], In, Out).

opt_chars(asr_vocabulary(Ws0), asr_vocabulary(Ws)) :- !, maplist(text_chars, Ws0, Ws).
opt_chars(vocabulary=Ps0, vocabulary=Ps) :- !, maplist(pair_chars, Ps0, Ps).
opt_chars(O, O).
pair_chars(K0-V0, K-V) :- text_chars(K0, K), text_chars(V0, V).
text_chars(T, Cs) :- ( is_list(T) -> Cs = T ; atom_string(A, T), atom_chars(A, Cs) ).

flag_uncertain(In, Spans) :-
    string_chars(In, Cs0), ru_clean_input(Cs0, Cs), once(ru_flag(Cs, S0)), maplist(span_strings, S0, Spans).
span_strings(span(A, B, T, R, C, V), span(A, B, TS, RS, C, V)) :- string_chars(TS, T), string_chars(RS, R).

tokenize(In, Subs) :- string_chars(In, Cs), ru_tokenize_subs(Cs, S0), maplist(sub_string_, S0, Subs).
split_sentences(In, Subs) :- string_chars(In, Cs), ru_sentence_subs(Cs, S0), maplist(sub_string_, S0, Subs).
sub_string_(sub(A, B, Cs), sub(A, B, S)) :- string_chars(S, Cs).

normalize_batch(Opts, Ins, Outs) :- concurrent_maplist(normalize(Opts), Ins, Outs).
denormalize_batch(Ins, Outs) :- concurrent_maplist(denormalize, Ins, Outs).
denormalize_asr_batch(Opts, Ins, Outs) :- concurrent_maplist(denormalize_asr(Opts), Ins, Outs).

warm_up :- normalize("1", _), denormalize("один", _).
