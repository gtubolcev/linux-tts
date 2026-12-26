/*
 * ru-respell - orthoepic respelling of marked Russian text, see ru-respell.c
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef RU_RESPELL_H
#define RU_RESPELL_H

#include <glib.h>

/* a new string: the words of text (stress marks U+0301 after the vowel)
 * written the way they are said; every other character and every word the
 * rules do not touch stays as it is */
gchar *ru_respell (const gchar *text);

/* the same for one voice: a spelling the voice reads badly (a weak spot found
 * by listening) is written the safe way; voice NULL: as ru_respell() */
gchar *ru_respell_voice (const gchar *text, const gchar *voice);

/* for espeak-ng, after the respelling: "-то", "-ка", "-нибудь" and "-либо"
 * are joined to their word ("како́й-то" -> "како́йто"), which keeps them
 * unstressed */
gchar *ru_join_particles (const gchar *text);

/* only the loanwords with a hard consonant before е (ru-hard-e.tsv), е -> э,
 * for a voice that does its own pronunciation otherwise (RHVoice); stress
 * marks of either form (U+0301 after the vowel, "+" before it) stay */
gchar *ru_hard_e (const gchar *text);

/* pauses for any Russian voice: a spaced dash becomes a comma; lists: a run of
 * four or more single words between commas gets " — " instead (Piper Denis runs
 * such lists together) */
/* glue: a lone "и" is joined to the next word with a hyphen
 * (Piper voices pause before it) */
gchar *ru_pauses (const gchar *text, gboolean lists, gboolean glue);

#endif
