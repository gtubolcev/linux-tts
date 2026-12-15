/*
 * espeak-g2p - text to IPA with espeak-ng, as Kokoro's front ends do
 *
 * espeak-ng is one global engine: the calls take a lock and switch its voice
 * when needed.  A program that also loads audio.cpp runs every call into
 * libaudiocpp between espeak_g2p_foreign_begin/end (the lock): the library
 * drives the same engine with its own voice.  Both use one data directory
 * (voice "ru" with the system's dictionary for Piper, "ru-kokoro" with ours).
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ESPEAK_G2P_H
#define ESPEAK_G2P_H

#include <glib.h>

/* a replacement for espeak_Initialize (a program that shares the engine with
 * other code starts it once, see audiocpp/espeak-guard.c); NULL: the library's */
void espeak_g2p_set_initializer (int (*init) (int, int, const char *, int));
/* starts espeak-ng with the espeak-ng-data in @path; later calls keep the
 * first path */
gboolean espeak_g2p_init (const gchar *path, GError **error);
/* around a call into code that uses espeak-ng by itself (libaudiocpp): keeps
 * our own calls out meanwhile and forgets the voice we had set.  @uses_espeak
 * is unused (kept for the callers) */
void espeak_g2p_foreign_begin (gboolean uses_espeak);
void espeak_g2p_foreign_end (void);
/* whether espeak-ng has the voice @voice ("ru", "en-us") */
gboolean espeak_g2p_check_voice (const gchar *voice, GError **error);
/* phonemizer's phonemize([text], preserve_punctuation=True, with_stress=True,
 * tie='^', language_switch='remove-flags', strip=False) with @voice;
 * "" when the voice is missing */
gchar *espeak_g2p_phonemize (const gchar *voice, const gchar *text);

/* Kokoro v1.0 phonemes for @lang ("en-US", "en-GB", "es", "fr", "hi", "it",
 * "pt-BR") as misaki makes them: English with its dictionaries (en-g2p.c)
 * and espeak-ng for the rest; "" for another language */
gchar *kokoro_g2p (const gchar *lang, const gchar *text);
/* where misaki's English dictionaries are (misaki-lexicon.py); without
 * them English goes through espeak-ng alone */
void kokoro_g2p_set_lexicon_dir (const gchar *dir);
/* whether there is a front end for @lang and espeak-ng has its voice */
gboolean kokoro_g2p_speaks (const gchar *lang);

#endif
