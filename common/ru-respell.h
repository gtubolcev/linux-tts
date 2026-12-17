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

#endif
