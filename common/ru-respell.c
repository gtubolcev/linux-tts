/*
 * ru-respell - orthoepic respelling for engines that read espeak-ng phonemes
 *
 * The stress stage marks words with U+0301 inside the word; espeak-ng's
 * dictionary lookups (word exceptions such as его, чего) do not see through
 * the mark, so those words come out wrong (г instead of в in -ого, "чувств"
 * with the cluster pronounced).  The words are rewritten the way they are
 * said (ого -> ово, солнц -> сонц ...) with the mark kept on the same vowel.
 * Ported from _respell_word() of ru_g2p.py of zaakirio/kokoro-ru
 * (Apache-2.0).
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ru-respell.h"

#include <string.h>

#include "ru-hard-e.inc"

#define ACUTE 0x0301

/* ------------------------------------------------------------- helpers */

static gboolean
is_ru_letter (gunichar c)
{
  return (c >= 0x0430 && c <= 0x044F) || c == 0x0451
         || (c >= 0x0410 && c <= 0x042F) || c == 0x0401;
}

static gboolean
is_ru_vowel (gunichar c)
{
  return c != 0 && g_utf8_strchr ("аеёиоуыэюя", -1, c) != NULL;
}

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

static gboolean
in_list (const gchar *s, const char *const *list)
{
  for (; *list != NULL; list++)
    if (strcmp (s, *list) == 0)
      return TRUE;
  return FALSE;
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

/* the word without the stress marks */
static gchar *
strip_acute (const gunichar *w, glong n)
{
  UStr *u = ustr_new ();
  for (glong i = 0; i < n; i++)
    if (w[i] != ACUTE)
      ustr_add (u, w[i]);
  return ustr_free_utf8 (u);
}

/* bare (utf-8) with ACUTE after its vowel_n-th vowel */
static UStr *
seat_acute (const gchar *bare, int vowel_n)
{
  UStr *u = ustr_new ();
  int n = 0;
  for (const gchar *p = bare; *p != '\0'; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      ustr_add (u, c);
      if (is_ru_vowel (c) && ++n == vowel_n)
        ustr_add (u, ACUTE);
    }
  return u;
}



/* ------------------------------------------------------------ espeak */

/* the voice with our stress-aware dictionary, next to the system's "ru" */
#define RU_VOICE "ru-kokoro"




/* ---------------------------------------------------------- respelling */

static const char *const ogo_blacklist[] = {
  "много", "немного", "намного", "ненамного", "строго", "нестрого",
  "настрого", "дорого", "недорого", "полого", "убого", "лего", "диего",
  "ого", "огого", NULL
};

static const char *const respell_substr[][2] = {
  { "солнц", "сонц" },
  { "чувств", "чуств" },
  { "здравств", "здраств" },
  { "счастлив", "счаслив" },
  /* сегодня, сегодняшний: г читается [в] (orthoepy.tsv of NormNorm, MIT/Apache-2.0; user 2026-12-21) */
  { "сегодн", "севодн" },
  { "завистлив", "завислив" },
  { "участлив", "учаслив" },
  { "совестлив", "совеслив" },
  /* words whose rules espeak-ng's ru does not apply with the stress mark in
   * the word (measured on the stress dictionary: _tmp/ru-acute-cmp/skel_*.py):
   * the consonant before e is read soft, "пожалуйста" gets its й */
  { "интернет", "интернэт" },
  { "компьютер", "компьютэр" },
  { "синтез", "синтэз" },
  { "плеер", "плэер" },
  { "модел", "модэл" },
  { "пожалуйста", "пожалуста" },
};

static const char *const respell_word_tab[][2] = {
  { "дорого", "дорога" },
  { "недорого", "недорога" },
  { "настрого", "настрога" },
  { "конечно", "конешно" },
  { "скучно", "скушно" },
  { "скучный", "скушный" },
  { "нарочно", "нарошно" },
  { "яичница", "яишница" },
  { "скворечник", "скворешник" },
  { "девичник", "девишник" },
  { "двоечник", "двоешник" },
  { "троечник", "троешник" },
  { "прачечная", "прашечная" },
  { "горчичник", "горчишник" },
  { "пустячный", "пустяшный" },
};

static glong
find_acute (const gunichar *w, glong n)
{
  for (glong i = 0; i < n; i++)
    if (w[i] == ACUTE)
      return i;
  return -1;
}

static int
vowels_before (const gunichar *w, glong idx)
{
  int n = 0;
  for (glong i = 0; i < idx; i++)
    if (is_ru_vowel (w[i]))
      n++;
  return n;
}


/* loanword stems with a hard consonant before е (ru-hard-e.tsv): w is the
 * word (marks inside), bare the same without marks.  Rewrites е -> э in w
 * (same length, marks stay) and returns TRUE when the word is stem + an
 * ending of the stem's class. */
static gboolean
hard_e_word (gunichar *w, glong n, const gchar *bare)
{
  glong blen = g_utf8_strlen (bare, -1);

  /* no real word is this long; a run of letters would cost quadratic time */
  if (blen > 64)
    return FALSE;

  for (glong k = 3; k <= blen; k++)
    {
      gchar *stem = g_utf8_substring (bare, 0, k);
      const gchar *rest = g_utf8_offset_to_pointer (bare, k);

      for (guint i = 0; i < G_N_ELEMENTS (hard_e_tab); i++)
        {
          if (strcmp (hard_e_tab[i].stem, stem) != 0)
            continue;
          for (guint c = 0; c < G_N_ELEMENTS (hard_e_endings); c++)
            {
              if (!(hard_e_tab[i].classes & (1u << c)))
                continue;
              for (const char *const *e = hard_e_endings[c]; *e != NULL; e++)
                if (strcmp (*e, rest) == 0)
                  {
                    const gchar *sp = hard_e_tab[i].spelling;
                    glong pos = 0;

                    for (glong j = 0; j < n && pos < k; j++)
                      {
                        if (w[j] == ACUTE || w[j] == '+')
                          continue;
                        if (g_utf8_get_char (g_utf8_offset_to_pointer (sp, pos)) == 0x044D)
                          w[j] = 0x044D;
                        pos++;
                      }
                    g_free (stem);
                    return TRUE;
                  }
            }
        }
      g_free (stem);
    }
  return FALSE;
}

gchar *
ru_hard_e (const gchar *text)
{
  glong n;
  gunichar *t = g_utf8_to_ucs4_fast (text, -1, &n);

  for (glong i = 0; i < n;)
    {
      glong j = i, len = 0;
      gunichar *low, *bare;

      while (j < n && (is_ru_letter (t[j]) || t[j] == ACUTE || t[j] == '+'))
        j++;
      if (j == i)
        {
          i++;
          continue;
        }
      low = g_new (gunichar, j - i);
      bare = g_new (gunichar, j - i);
      for (glong k = 0; k < j - i; k++)
        {
          low[k] = g_unichar_tolower (t[i + k]);
          if (low[k] != ACUTE && low[k] != '+')
            bare[len++] = low[k];
        }
      gchar *word = g_ucs4_to_utf8 (bare, len, NULL, NULL, NULL);

      if (hard_e_word (low, j - i, word))
        for (glong k = 0; k < j - i; k++)
          if (low[k] != g_unichar_tolower (t[i + k]))
            t[i + k] = g_unichar_isupper (t[i + k]) ? g_unichar_toupper (low[k]) : low[k];
      g_free (word);
      g_free (bare);
      g_free (low);
      i = j;
    }
  gchar *r = g_ucs4_to_utf8 (t, n, NULL, NULL, NULL);

  g_free (t);
  return r;
}

/* _respell_word(); appends the result to out */
static void
respell_word (const gunichar *w0, glong n, UStr *out)
{
  gunichar *w = g_memdup2 (w0, n * sizeof (gunichar));
  gchar *bare = strip_acute (w, n);
  gboolean any = FALSE;

  for (guint i = 0; i < G_N_ELEMENTS (respell_word_tab); i++)
    if (strcmp (bare, respell_word_tab[i][0]) == 0)
      {
        glong idx = find_acute (w, n);
        UStr *u;
        if (idx > 0)
          u = seat_acute (respell_word_tab[i][1], vowels_before (w, idx));
        else
          u = seat_acute (respell_word_tab[i][1], 0);
        g_array_append_vals (out, u->data, u->len);
        g_array_free (u, TRUE);
        goto done;
      }
  if (hard_e_word (w, n, bare))
    {
      g_array_append_vals (out, w, n);
      goto done;
    }
  if (!in_list (bare, ogo_blacklist))
    {
      /* ([а-яё́]*?[ое]́?)го(́?)$ -> \1во\2 */
      glong e = n;
      if (e > 0 && w[e - 1] == ACUTE)
        e--;
      if (e >= 3 && w[e - 1] == 0x043E && w[e - 2] == 0x0433)
        {
          glong b = e - 3;
          if (b >= 0 && w[b] == ACUTE)
            b--;
          if (b >= 0 && (w[b] == 0x043E || w[b] == 0x0435))
            {
              w[e - 2] = 0x0432;
              g_free (bare);
              bare = strip_acute (w, n);
            }
        }
    }
  for (guint i = 0; i < G_N_ELEMENTS (respell_substr); i++)
    any = any || strstr (bare, respell_substr[i][0]) != NULL;
  if (any)
    {
      glong idx = find_acute (w, n);
      int vowel_n = idx > 0 ? vowels_before (w, idx) : 0;
      UStr *u;
      for (guint i = 0; i < G_N_ELEMENTS (respell_substr); i++)
        bare = replace_all (bare, respell_substr[i][0], respell_substr[i][1]);
      u = seat_acute (bare, vowel_n);
      g_array_append_vals (out, u->data, u->len);
      g_array_free (u, TRUE);
      goto done;
    }
  g_array_append_vals (out, w, n);
done:
  g_free (bare);
  g_free (w);
}

/* Weak spots of single voices: a spelling the voice reads badly is replaced by
 * a safe one of the same length (marks stay).  The voices that read the
 * spelling well are listed in `keep` (parts of the voice name, lower case).
 * Found by listening, see _tmp/hard-e notes: the Piper voices irina and dmitri
 * lose the soft l after a stressed hard e at the end of a word (модэль ->
 * "модей"), ruslan reads it right.  irina is kept since the espeak-ng master
 * phoneme tables (linux-tts-espeak) give the soft l itself (listened
 * 2026-12-18), and so do the other Piper ru voices run on audio.cpp.  The
 * entry stays for engines with the old phoneme tables. */
static const struct
{
  const char *from, *to;      /* word ending, as written after the rules */
  const char *keep;           /* voice name parts, '|' between; may be "" */
} weak_spots[] = {
  { "эль", "ель", "ruslan|irina|denis|dmitri|kokoro" },
};

static gboolean
voice_kept (const gchar *voice, const char *keep)
{
  gboolean found = FALSE;
  gchar *low = g_ascii_strdown (voice, -1);
  gchar **parts = g_strsplit (keep, "|", -1);

  for (gchar **p = parts; *p != NULL; p++)
    if (**p != '\0' && strstr (low, *p) != NULL)
      found = TRUE;
  g_strfreev (parts);
  g_free (low);
  return found;
}

/* w: a respelled word, changed in place */
static void
weak_spot_word (gunichar *w, glong n, const gchar *voice)
{
  for (guint i = 0; i < G_N_ELEMENTS (weak_spots); i++)
    {
      glong flen = g_utf8_strlen (weak_spots[i].from, -1);
      glong pos = n, k = flen;

      if (voice_kept (voice, weak_spots[i].keep))
        continue;
      /* compare from the end, skipping stress marks */
      while (k > 0 && pos > 0)
        {
          pos--;
          if (w[pos] == ACUTE)
            continue;
          if (w[pos] != g_utf8_get_char (g_utf8_offset_to_pointer (weak_spots[i].from, k - 1)))
            break;
          k--;
        }
      if (k != 0)
        continue;
      /* the word ends with `from`: write `to` over the same letters */
      k = 0;
      for (glong j = pos; j < n; j++)
        if (w[j] != ACUTE)
          w[j] = g_utf8_get_char (g_utf8_offset_to_pointer (weak_spots[i].to, k++));
    }
}

/* the runs of [а-яё́] of the text, in any case: a word the rules change is
 * written in lower case (with its capital first letter kept), the others stay
 * as they are */
gchar *
ru_respell (const gchar *text)
{
  return ru_respell_voice (text, NULL);
}

/* two letter names in a row, "джи, ти": the normalizer spelling a word */
static gboolean
spelled (const gunichar *t, glong n)
{
  static const gchar *const names[] = {
    "эй", "би", "си", "ди", "и", "эф", "джи", "эйч", "ай", "джей", "кей", "эл", "эм", "эн", "оу",
    "пи", "кью", "ар", "эс", "ти", "ю", "ви", "экс", "уай", "зэд", "дабл ю", NULL };
  GString *word = g_string_new (NULL);
  gboolean letter = FALSE, found = FALSE;

  for (glong k = 0; k <= n && !found; k++)
    if (k == n || t[k] == ',')
      {
        gboolean this = g_strv_contains (names, g_strstrip (word->str));

        found = this && letter;
        letter = this;
        g_string_truncate (word, 0);
      }
    else if (t[k] != '+' && t[k] != 0x301)
      g_string_append_unichar (word, g_unichar_tolower (t[k]));
  g_string_free (word, TRUE);
  return found;
}



/* Pauses of the written text, for every Russian voice and engine: a dash with
 * spaces around it is a pause that the engines drop ("мол — ряд", listened
 * 2026-12-19), so it becomes a comma.  Piper Denis runs a comma-separated list of single words together ("соль,
 * даль, жаль, ель": one fast block, the words hardly tell apart; found by
 * listening 2026-12-19, irina does not).  A run of four or more single words
 * between commas gets " — " in place of the commas, which he pauses at
 * (about 25% slower than commas).  The Piper voices read a dash without any
 * pause ("мол — ряд"; listened 2026-12-19, irina too), so it becomes a comma. */
#define ORIG_DASH 0xE000
static gboolean
is_list_word (gunichar c)
{
  return is_ru_letter (c) || c == ACUTE || c == '+' || c == '-' || g_unichar_isalpha (c);
}

gchar *
ru_pauses (const gchar *text, gboolean lists, gboolean glue)
{
  glong n;
  gunichar *t = g_utf8_to_ucs4_fast (text, -1, &n);
  UStr *out = ustr_new ();
  glong i = 0;

  /* 1. a dash with spaces around it: marked, as the later pass makes its own */
  for (glong k = 0; k < n; k++)
    if (k > 0 && k + 1 < n && t[k] == 0x2014 && t[k - 1] == ' ' && t[k + 1] == ' ')
      t[k] = ORIG_DASH;
  /* 2. runs of single words "a, b, c, d" */
  while (i < n)
    {
      glong start = i, pos = i, items = 0;

      if (!is_list_word (t[i]) || (i > 0 && is_list_word (t[i - 1])))
        {
          ustr_add (out, t[i++]);
          continue;
        }
      for (;;)
        {
          glong e = pos;

          while (e < n && is_list_word (t[e]))
            e++;
          items++;
          if (e + 2 < n && t[e] == ',' && t[e + 1] == ' ' && is_list_word (t[e + 2]))
            pos = e + 2;
          else
            {
              pos = e;
              break;
            }
        }
      if (lists && items >= 4 && spelled (t + start, pos - start))
        {
          /* letters of a spelled address: Denis hardly pauses at a comma,
           * a semicolon gives a short pause */
          for (glong k = start; k < pos; k++)
            ustr_add (out, t[k] == ',' ? ';' : t[k]);
        }
      else if (lists && items >= 4)
        {
          for (glong k = start; k < pos; k++)
            {
              if (t[k] == ',' && t[k + 1] == ' ')
                {
                  ustr_add (out, ' ');
                  ustr_add (out, 0x2014);
                  k++;
                  ustr_add (out, ' ');
                }
              else
                ustr_add (out, t[k]);
            }
        }
      else
        g_array_append_vals (out, t + start, pos - start);
      i = pos;
    }
  /* 3. the marked dashes: ", " */
  gchar *r = ustr_free_utf8 (out), *q;
  GString *g = g_string_new (NULL);
  const gchar *u = r;

  while (*u != '\0')
    {
      gunichar c = g_utf8_get_char (u);

      if (c == ORIG_DASH)
        {
          if (g->len > 0 && g->str[g->len - 1] == ' ')
            g_string_truncate (g, g->len - 1);
          g_string_append (g, ",");
        }
      else
        g_string_append_unichar (g, c);
      u = g_utf8_next_char (u);
    }
  q = g_string_free (g, FALSE);
  g_free (r);
  g_free (t);
  if (glue)
    {
      /* the lone conjunction "и" is a phoneme of its own for
       * espeak, and Piper Irina stops before it for half a second ("из мягких
       * и твёрдых"; measured 2026-12-19); "и-твёрдых" has the same phonemes as
       * one word and no pause */
      glong n2;
      gunichar *u2 = g_utf8_to_ucs4_fast (q, -1, &n2);
      GString *o = g_string_new (NULL);

      for (glong k = 0; k < n2; k++)
        {
          g_string_append_unichar (o, u2[k]);
          if (k + 2 < n2 && u2[k + 1] == ' ' && is_ru_letter (u2[k + 2])
              && k > 0 && u2[k - 1] == ' ')
            {
              gunichar l = g_unichar_tolower (u2[k]);

              if (l == 0x438)
                {
                  g_string_append_c (o, '-');
                  k++;
                }
            }
        }
      g_free (u2);
      g_free (q);
      q = g_string_free (o, FALSE);
    }
  return q;
}

/* voice: the name of the voice that reads the text; NULL: no voice-specific
 * rules */
gchar *
ru_respell_voice (const gchar *text, const gchar *voice)
{
  glong n;
  gunichar *t = g_utf8_to_ucs4_fast (text, -1, &n);
  UStr *out = ustr_new ();

  for (glong i = 0; i < n;)
    {
      if (is_ru_letter (t[i]) || t[i] == ACUTE)
        {
          glong j = i;
          while (j < n && (is_ru_letter (t[j]) || t[j] == ACUTE))
            j++;
          glong len = j - i;
          gunichar *low = g_memdup2 (t + i, len * sizeof (gunichar));
          UStr *w = ustr_new ();

          for (glong k = 0; k < len; k++)
            low[k] = g_unichar_tolower (low[k]);
          respell_word (low, len, w);
          if (voice != NULL)
            weak_spot_word ((gunichar *) w->data, w->len, voice);
          if (w->len == (guint) len && memcmp (w->data, low, len * sizeof (gunichar)) == 0)
            g_array_append_vals (out, t + i, len);      /* unchanged: as written */
          else
            {
              gunichar *r = (gunichar *) w->data;

              if (g_unichar_isupper (t[i]))
                r[0] = g_unichar_toupper (r[0]);
              g_array_append_vals (out, r, w->len);
            }
          g_array_free (w, TRUE);
          g_free (low);
          i = j;
        }
      else
        ustr_add (out, t[i++]);
    }
  g_free (t);
  return ustr_free_utf8 (out);
}

/* espeak-ng gives "-то" and "-ка" a full vowel and "-нибудь", "-либо" a second
 * stress, after a marked word nearly always ("како́й-то" was heard with a
 * clear "о", 2026-12-26).  Written as one word the particle stays unstressed.
 * The word needs a stress for that: it has a mark or ё, or one vowel, which
 * then gets the mark; else it is left as written.  Before "то" and "ка" the
 * voiced consonants at its end are written voiceless, as they are said
 * ("гвоздь-то" -> "гвостьто"), or espeak-ng keeps some of them voiced.
 * The bookish "как-то:" (namely), which opens a list, is another word, said
 * with a stressed "то́": it follows a comma, a dash or a bracket and has a
 * colon after it. */
static glong
particle_at (const gunichar *t, glong n, glong i, gchar **particle)
{
  static const char *const particles[] = { "то", "ка", "нибудь", "либо" };

  for (guint p = 0; p < G_N_ELEMENTS (particles); p++)
    {
      const gchar *want = particles[p];
      glong j = i;

      for (; j < n && (t[j] == ACUTE || (*want != '\0' && t[j] == g_utf8_get_char (want))); j++)
        if (t[j] != ACUTE)
          want = g_utf8_next_char (want);
      if (*want == '\0' && (j == n || !g_unichar_isalpha (t[j])))
        {
          *particle = (gchar *) particles[p];
          return j;
        }
    }
  return 0;
}

static void
devoice_end (gunichar *w, glong n)
{
  static const gunichar voiced[] = { 0x0431, 0x0432, 0x0433, 0x0434, 0x0436, 0x0437 };
  static const gunichar voiceless[] = { 0x043F, 0x0444, 0x043A, 0x0442, 0x0448, 0x0441 };

  for (glong k = n - 1; k >= 0; k--)
    {
      gunichar c = g_unichar_tolower (w[k]);
      guint v = 0;

      if (c == 0x044C) /* ь */
        continue;
      while (v < G_N_ELEMENTS (voiced) && voiced[v] != c)
        v++;
      if (v == G_N_ELEMENTS (voiced))
        return;
      w[k] = c == w[k] ? voiceless[v] : g_unichar_toupper (voiceless[v]);
    }
}

/* is w[0..n) "как" after a comma, a dash or a bracket, and t[end] a colon? */
static gboolean
namely (const gunichar *out, glong start, glong len, const gunichar *t, glong n, glong end)
{
  static const gunichar kak[] = { 0x043A, 0x0430, 0x043A };
  glong k = 0, before = start - 1;

  for (glong i = start; i < start + len; i++)
    if (out[i] != ACUTE && (k == 3 || g_unichar_tolower (out[i]) != kak[k++]))
      return FALSE;
  while (before >= 0 && g_unichar_isspace (out[before]))
    before--;
  while (end < n && g_unichar_isspace (t[end]))
    end++;
  return k == 3 && before >= 0 && end < n && t[end] == ':'
    && (out[before] == ',' || out[before] == '(' || out[before] == '-'
        || out[before] == 0x2013 || out[before] == 0x2014);
}

/*
 * The preposition "из-за" at i, before a word that has its stress or gets the
 * only one it can have: the two are written as one, "изза" and the word, so
 * that eSpeak says a long з and leaves the preposition unstressed.  On its own
 * it puts the stress on "за".  The number of characters to skip in text, or 0.
 */
static glong
join_iz_za (UStr *out, const gunichar *t, glong n, glong i)
{
  static const gunichar iz_za[] = { 0x0438, 0x0437, '-', 0x0437, 0x0430 };
  glong next, end, vowels = 0, last = -1;
  gboolean stressed = FALSE;

  if (i + 6 >= n || (i > 0 && (is_ru_letter (t[i - 1]) || t[i - 1] == '-')) || t[i + 5] != ' ')
    return 0;
  for (guint k = 0; k < G_N_ELEMENTS (iz_za); k++)
    if (g_unichar_tolower (t[i + k]) != iz_za[k])
      return 0;
  for (next = i + 5; next < n && t[next] == ' '; next++)
    ;
  for (end = next; end < n && (is_ru_letter (t[end]) || t[end] == ACUTE); end++)
    {
      gunichar c = g_unichar_tolower (t[end]);

      if (is_ru_vowel (c))
        vowels++, last = end;
      stressed = stressed || c == ACUTE || c == 0x0451;
    }
  if (vowels == 0 || (!stressed && vowels != 1))
    return 0;
  ustr_add (out, t[i]);
  ustr_add (out, t[i + 1]);
  ustr_add (out, t[i + 3]);
  ustr_add (out, t[i + 4]);
  if (!stressed)
    {
      for (glong k = next; k <= last; k++)
        ustr_add (out, t[k]);
      ustr_add (out, ACUTE);
      next = last + 1;
    }
  return next - i;
}

gchar *
ru_join_particles (const gchar *text)
{
  glong n;
  gunichar *t = g_utf8_to_ucs4_fast (text, -1, &n);
  UStr *out = ustr_new ();
  glong start = 0;              /* in out: where the word before begins */

  for (glong i = 0; i < n;)
    {
      gunichar *w = (gunichar *) out->data;
      glong len = out->len - start, end, vowels = 0, last = -1;
      gboolean stressed = FALSE;
      gchar *particle = NULL;
      glong skip = join_iz_za (out, t, n, i);

      if (skip > 0)
        {
          i += skip;
          continue;
        }
      if (t[i] != '-' || len == 0 || (end = particle_at (t, n, i + 1, &particle)) == 0)
        {
          ustr_add (out, t[i]);
          if (!is_ru_letter (t[i]) && t[i] != ACUTE)
            start = out->len;
          i++;
          continue;
        }
      if (strcmp (particle, "то") == 0 && namely (w, start, len, t, n, end))
        {
          static const gunichar to[] = { ' ', 0x0442, 0x043E, ACUTE };

          for (glong k = (glong) out->len - 1; k >= start; k--)
            if (((gunichar *) out->data)[k] == ACUTE)
              g_array_remove_index (out, k);
          for (guint k = 0; k < G_N_ELEMENTS (to); k++)
            ustr_add (out, to[k]);
          i = end;
          continue;
        }
      for (glong k = start; k < (glong) out->len; k++)
        {
          gunichar c = g_unichar_tolower (w[k]);

          if (is_ru_vowel (c))
            vowels++, last = k;
          stressed = stressed || c == ACUTE || c == 0x0451;
        }
      if (!stressed && vowels != 1)
        {
          ustr_add (out, t[i++]);
          start = out->len;
          continue;
        }
      if (!stressed)
        {
          gunichar acute = ACUTE;

          g_array_insert_val (out, last + 1, acute);
        }
      if (strcmp (particle, "то") == 0 || strcmp (particle, "ка") == 0)
        devoice_end ((gunichar *) out->data + start, out->len - start);
      for (const gchar *p = particle; *p != '\0'; p = g_utf8_next_char (p))
        ustr_add (out, g_utf8_get_char (p));
      i = end;
    }
  g_free (t);
  return ustr_free_utf8 (out);
}
