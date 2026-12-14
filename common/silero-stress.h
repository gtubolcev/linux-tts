/*
 * silero-stress - the TextStressHomographs=silero resolver
 *
 * Silero Stress (MIT, github.com/snakers4/silero-stress) runs in audio.cpp
 * as the model family silero_stress: its homograph solver chooses the
 * stress of the 2208 homographs from the context, its accentor puts
 * stress and ё in words the dictionary does not know.  The GGUF is made
 * with tools/gguf/silero_stress_convert.py of audio.cpp.
 *
 * Merge, word by word, over the text before the dictionary (orig), the text
 * after it (marked) and Silero's output of orig:
 *   - a word the text already marked: as it is;
 *   - a homograph of Silero: Silero's reading;
 *   - a word of two or more vowels the dictionary left unchanged: Silero's
 *     accentor;
 *   - else what the dictionary wrote.
 * If the three texts do not hold the same number of words the dictionary's
 * text is kept.
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SILERO_STRESS_H
#define SILERO_STRESS_H

#include <audiocpp.h>
#include <glib.h>

#include "ru-stress.h"

typedef struct SileroStress SileroStress;

/* libaudiocpp (libaudiocpp-tts) is loaded with dlopen on the first use, from
 * its private directory or the library path; without it, or without the model,
 * the resolver returns NULL (the dictionary reading stays).
 * path: the GGUF, NULL for the default places (~/.local/share/linux-tts/
 * silero-stress/ then /usr/share/linux-tts/silero-stress/ silero-stress.gguf);
 * nothing is loaded before the first use */
SileroStress *silero_stress_new (const gchar *path, int threads);
void silero_stress_free (SileroStress *s);

/* a TtsStressResolver (tts-stress.h): data is the SileroStress */
gchar *silero_stress_resolve (const gchar *orig, const gchar *marked, RuStressMark mark,
                              gpointer data);

/* the merge alone, for tests: silero is the output of the model for orig
 * and homographs the byte offsets in orig of its homograph words (ascending,
 * n of them); NULL when the words do not match */
gchar *silero_stress_merge (const gchar *orig, const gchar *marked, const gchar *silero,
                            const gsize *homographs, gsize n, RuStressMark mark);

#endif
