/*
 * ru-g2p - Russian text to IPA for the Russian Kokoro, see ru-g2p.h
 *
 * Reference: ru_g2p.py of zaakirio/kokoro-ru (Apache-2.0), misaki's
 * EspeakG2P and phonemizer 3.6 (punctuation preserved, ties), whose
 * output this reproduces character for character.
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ru-g2p.h"
#include "espeak-g2p.h"

#include <string.h>

#define ACUTE 0x0301

struct RuG2p
{
  int unused;
};



/* ------------------------------------------------------------- helpers */

/* replaces every occurrence of old in s (in place: frees s) */
static gchar *
replace_all (gchar *s, const gchar *old, const gchar *new)
{
  gchar **parts;
  gchar *r;

  if (strstr (s, old) == NULL)
    return s;
  parts = g_strsplit (s, old, -1);
  r = g_strjoinv (new, parts);
  g_strfreev (parts);
  g_free (s);
  return r;
}

/* UCS-4 string builder */
typedef GArray UStr;

static UStr *
ustr_new (void)
{
  return g_array_new (TRUE, TRUE, sizeof (gunichar));
}

static void
ustr_add (UStr *u, gunichar c)
{
  g_array_append_val (u, c);
}

static gchar *
ustr_free_utf8 (UStr *u)
{
  gchar *s = g_ucs4_to_utf8 ((gunichar *) u->data, u->len, NULL, NULL, NULL);
  g_array_free (u, TRUE);
  return s;
}



/* ------------------------------------------------------------ espeak */

/* the voice with our stress-aware dictionary, next to the system's "ru" */
#define RU_VOICE "ru-kokoro"

RuG2p *
ru_g2p_new (const gchar *espeak_path, GError **error)
{
  if (!espeak_g2p_init (espeak_path, error) || !espeak_g2p_check_voice (RU_VOICE, error))
    return NULL;
  return g_new0 (RuG2p, 1);
}

void
ru_g2p_free (RuG2p *g)
{
  g_free (g);
}

/* ------------------------------------------------------ vowel reduction */

static gboolean
uin (gunichar c, const gchar *set)
{
  return g_utf8_strchr (set, -1, c) != NULL;
}

static void
reduce_token (const gunichar *t, glong n, UStr *out)
{
  gunichar *c = g_memdup2 (t, n * sizeof (gunichar));
  GArray *vowels = g_array_new (FALSE, FALSE, sizeof (glong));
  gboolean *stressed = g_new0 (gboolean, n + 1);
  GArray *sord = g_array_new (FALSE, FALSE, sizeof (int));
  glong primary = -1;

  for (glong i = 0; i < n; i++)
    if (uin (c[i], "aɑoeiuyʌəɪɐɛɨ"))
      g_array_append_val (vowels, i);
  if (vowels->len == 0)
    {
      g_array_append_vals (out, c, n);
      goto done;
    }
  for (glong i = 0; i < n; i++)
    if (c[i] == 0x02C8)
      {
        primary = i;
        break;
      }
  for (glong i = 0; i < n; i++)
    {
      if (c[i] != 0x02C8 && c[i] != 0x02CC)
        continue;
      if (c[i] == 0x02CC && primary != -1 && i > primary)
        continue;
      for (guint k = 0; k < vowels->len; k++)
        if (g_array_index (vowels, glong, k) > i)
          {
            stressed[g_array_index (vowels, glong, k)] = TRUE;
            break;
          }
    }
  for (guint k = 0; k < vowels->len; k++)
    if (stressed[g_array_index (vowels, glong, k)])
      {
        int o = k;
        g_array_append_val (sord, o);
      }
  for (guint ord = 0; ord < vowels->len; ord++)
    {
      glong i = g_array_index (vowels, glong, ord);
      int next = -1;
      if (stressed[i] || !uin (c[i], "aɑoʌə"))
        continue;
      if (i > 0 && (c[i - 1] == 0x02B2 || c[i - 1] == 'j'))
        {
          c[i] = 0x026A;  /* ɪ */
          continue;
        }
      for (guint s = 0; s < sord->len; s++)
        if (g_array_index (sord, int, s) > (int) ord)
          {
            next = g_array_index (sord, int, s);
            break;
          }
      c[i] = next == (int) ord + 1 || i == 0 ? 0x0250 /* ɐ */ : 0x0259 /* ə */;
    }
  for (glong k = 0; k < n; k++)
    if (!(primary != -1 && c[k] == 0x02CC && k > primary))
      ustr_add (out, c[k]);
done:
  g_array_free (sord, TRUE);
  g_free (stressed);
  g_array_free (vowels, TRUE);
  g_free (c);
}

/* reduce_vowels (split on ' ') then lengthen_sch (ɕ not before ː) */
static gchar *
reduce_vowels (const gchar *ps)
{
  glong n;
  gunichar *t = g_utf8_to_ucs4_fast (ps, -1, &n);
  UStr *r = ustr_new (), *out = ustr_new ();
  glong start = 0;

  for (glong i = 0; i <= n; i++)
    if (i == n || t[i] == ' ')
      {
        reduce_token (t + start, i - start, r);
        if (i < n)
          ustr_add (r, ' ');
        start = i + 1;
      }
  for (guint i = 0; i < r->len; i++)
    {
      gunichar c = g_array_index (r, gunichar, i);
      ustr_add (out, c);
      if (c == 0x0255 && (i + 1 >= r->len || g_array_index (r, gunichar, i + 1) != 0x02D0))
        ustr_add (out, 0x02D0);
    }
  g_array_free (r, TRUE);
  g_free (t);
  return ustr_free_utf8 (out);
}



/* ----------------------------------------------------------- pipeline */

static gchar *
brackets (const gchar *text)
{
  gchar *s = g_strdup (text);
  for (gchar *p = s; *p != '\0'; p++)
    if (*p == '[' || *p == '{')
      *p = '(';
    else if (*p == ']' || *p == '}')
      *p = ')';
  return s;
}

gchar *
ru_g2p_phonemize (RuG2p *g, const gchar *marked)
{
  static const char *const e2m[][2] = {
    /* misaki EspeakG2P, sorted() by key */
    { "a^ɪ", "I" }, { "a^ʊ", "W" }, { "d^z", "ʣ" }, { "d^ʒ", "ʤ" },
    { "e^ɪ", "A" }, { "o^ʊ", "O" }, { "s^s", "S" }, { "t^s", "ʦ" },
    { "t^ʃ", "ʧ" }, { "ɔ^ɪ", "Y" }, { "ə^ʊ", "Q" },
  };
  static const char *const normalize[][2] = {
    { "u\"", "u" }, { "ɭʲ", "lʲ" }, { "ɭ", "l" }, { "ɵ", "o" }, { "ʑ", "ʒ" }, { "ʐ", "ʒ" },
    { "ʧʲ", "ʧ" },
  };
  gchar *b = brackets (marked);
  gchar *low = g_utf8_strdown (b, -1);
  gchar *s = low, *ps, *r;

  (void) g;
  g_free (b);
  /* misaki: angles to curly quotes, parentheses to angles */
  s = replace_all (s, "«", "“");
  s = replace_all (s, "»", "”");
  s = replace_all (s, "(", "«");
  s = replace_all (s, ")", "»");
  ps = espeak_g2p_phonemize (RU_VOICE, s);
  g_free (s);
  g_strstrip (ps);
  for (guint i = 0; i < G_N_ELEMENTS (e2m); i++)
    ps = replace_all (ps, e2m[i][0], e2m[i][1]);
  ps = replace_all (ps, "^", "");
  ps = replace_all (ps, "-", "");
  ps = replace_all (ps, "«", "(");
  ps = replace_all (ps, "»", ")");
  for (guint i = 0; i < G_N_ELEMENTS (normalize); i++)
    ps = replace_all (ps, normalize[i][0], normalize[i][1]);
  r = reduce_vowels (ps);
  g_free (ps);
  return r;
}
