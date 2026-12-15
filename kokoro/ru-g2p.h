/*
 * ru-g2p - Russian text to IPA for the Russian Kokoro (zaakirio/kokoro-ru)
 *
 * A port of its ru_g2p.py (Apache-2.0): espeak-ng with an acute-aware ru_dict,
 * IPA normalization, vowel reduction.  The orthoepic respelling is the
 * frame's stage (common/ru-respell.c, TtsTextProfile.respell).  RUAccent is replaced by the common stress stage of the
 * program (TextStress), which gives this file the text already marked.
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef RU_G2P_H
#define RU_G2P_H

#include <glib.h>

typedef struct RuG2p RuG2p;

/* espeak_path: the directory that holds espeak-ng-data with the acute-aware
 * ru_dict.  espeak-ng is global, so only one RuG2p per process. */
RuG2p *ru_g2p_new (const gchar *espeak_path, GError **error);
void ru_g2p_free (RuG2p *g);

/* IPA from text the stress stage has marked (the acute after the stressed
 * vowel, ё restored).  The stress and ё are not this file's work. */
gchar *ru_g2p_phonemize (RuG2p *g, const gchar *marked);

#endif
