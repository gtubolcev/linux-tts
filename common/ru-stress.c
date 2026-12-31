/*
 * ru-stress - see ru-stress.h
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "ru-stress.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define ACUTE 0x0301
#define YE 0x0435               /* е */
#define YE_UPPER 0x0415         /* Е */
#define YO 0x0451               /* ё */
#define YO_UPPER 0x0401         /* Ё */
#define MAX_DICTS 8
#define MAX_VARIANTS 16

typedef struct
{
  const char *map;
  gsize size;
  gboolean phonemes;    /* the Vosk format */
} Dict;

struct RuStress
{
  Dict dict[MAX_DICTS];
  int n_dicts;
};

/* what the text around a word says about it */
typedef enum
{
  WANT_ANY,             /* sentence start, all capitals: cannot tell */
  WANT_PROPER,          /* capital letter inside a sentence */
  WANT_COMMON,          /* small letter */
} Want;

static gboolean
is_ru_letter (gunichar c)
{
  return (c >= 0x0410 && c <= 0x044F) || c == YO || c == YO_UPPER;
}

static gboolean
is_ru_vowel (gunichar c)
{
  return c != 0 && g_utf8_strchr ("аеёиоуыэюяАЕЁИОУЫЭЮЯ", -1, c) != NULL;
}

static gboolean
dict_open (Dict *d, const gchar *path, GError **error)
{
  struct stat st;
  int fd;
  void *p;

  errno = 0;
  fd = open (path, O_RDONLY | O_CLOEXEC);

  if (fd < 0 || fstat (fd, &st) != 0 || st.st_size == 0)
    {
      int e = fd >= 0 && errno == 0 ? ENODATA : errno;
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (e),
                   "%s: %s", path, g_strerror (e));
      if (fd >= 0)
        close (fd);
      return FALSE;
    }
  p = mmap (NULL, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
  close (fd);
  if (p == MAP_FAILED)
    {
      g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno),
                   "%s: %s", path, g_strerror (errno));
      return FALSE;
    }
  d->map = p;
  d->size = st.st_size;
  /* the stress format has Cyrillic after the tabs, Vosk only ASCII */
  d->phonemes = TRUE;
  for (gsize k = 0, n = MIN (d->size, 65536); k < n && d->phonemes; k++)
    if (d->map[k] == '\t')
      for (gsize m = k + 1; m < n && d->map[m] != '\n'; m++)
        if ((unsigned char) d->map[m] >= 0x80)
          {
            d->phonemes = FALSE;
            break;
          }
  return TRUE;
}

RuStress *
ru_stress_new (const gchar *dicts, GError **error)
{
  RuStress *s = g_new0 (RuStress, 1);
  gchar **paths = g_strsplit (dicts != NULL ? dicts : "", ":", -1);
  GString *why = g_string_new (NULL);

  for (int i = 0; paths[i] != NULL && s->n_dicts < MAX_DICTS; i++)
    {
      GError *e = NULL;

      if (*paths[i] == '\0')
        continue;
      if (dict_open (&s->dict[s->n_dicts], paths[i], &e))
        s->n_dicts++;
      else
        {
          g_string_append_printf (why, "%s%s", why->len > 0 ? "; " : "", e->message);
          g_error_free (e);
        }
    }
  g_strfreev (paths);
  if (s->n_dicts == 0)
    {
      g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT, "no stress dictionary: %s",
                   why->len > 0 ? why->str : "none given");
      g_string_free (why, TRUE);
      g_free (s);
      return NULL;
    }
  g_string_free (why, TRUE);
  return s;
}

void
ru_stress_free (RuStress *s)
{
  if (s == NULL)
    return;
  for (int i = 0; i < s->n_dicts; i++)
    munmap ((void *) s->dict[i].map, s->dict[i].size);
  g_free (s);
}

/* the value for key, or NULL; binary search over lines */
static gchar *
dict_lookup (const Dict *d, const gchar *key)
{
  gsize lo = 0, hi = d->size, wl = strlen (key);

  if (wl == 0)
    return NULL;
  while (lo < hi)
    {
      gsize mid = lo + (hi - lo) / 2, start = mid, tab;
      int c;

      /* the line that holds mid: [start, tab) is its key */
      while (start > lo && d->map[start - 1] != '\n')
        start--;
      tab = start;
      while (tab < d->size && d->map[tab] != '\t' && d->map[tab] != '\n')
        tab++;
      c = memcmp (d->map + start, key, MIN (tab - start, wl));
      if (c == 0 && tab - start != wl)
        c = tab - start < wl ? -1 : 1;
      if (c == 0)
        {
          const char *p, *nl;

          if (tab >= d->size || d->map[tab] != '\t')
            return NULL;
          p = d->map + tab + 1;
          nl = memchr (p, '\n', d->size - (p - d->map));
          return g_strndup (p, (nl != NULL ? nl : d->map + d->size) - p);
        }
      if (c < 0)
        {
          const char *nl = memchr (d->map + tab, '\n', d->size - tab);
          lo = nl != NULL ? (gsize) (nl - d->map) + 1 : d->size;
        }
      else
        hi = start;
    }
  return NULL;
}

static gchar *
replace_yo (const gchar *lower)
{
  gchar **parts = g_strsplit (lower, "ё", -1);
  gchar *e = g_strjoinv ("е", parts);

  g_strfreev (parts);
  return e;
}

/* Vosk: stress and ё per vowel from the phonemes */
static gboolean
from_phonemes (const gchar *ph, int n_vowels, gboolean *stressed, gboolean *yo)
{
  gchar **tok = g_strsplit (ph, " ", -1);
  int v = 0, last = -1;
  gboolean ok = TRUE;

  for (int k = 0; tok[k] != NULL && ok; k++)
    {
      gsize l = strlen (tok[k]);
      if (l < 2 || (tok[k][l - 1] != '0' && tok[k][l - 1] != '1'))
        continue;               /* a consonant */
      if (v == n_vowels)
        ok = FALSE;
      else
        {
          /* an "o" on a stressed е is ё; checked against the letter later */
          yo[v] = tok[k][0] == 'o';
          if (tok[k][l - 1] == '1')
            last = v;
          v++;
        }
    }
  g_strfreev (tok);
  if (!ok || v != n_vowels || last < 0)
    return FALSE;
  for (int k = 0; k < n_vowels; k++)
    {
      stressed[k] = k == last;
      yo[k] = yo[k] && k == last;
    }
  return TRUE;
}

/* one variant of the stress format, as a sequence of letters */
typedef struct
{
  const gchar *form;    /* into the value; ends at ',' '/' or '\0' */
  gsize len;
  gboolean proper, rare, def;
} Variant;

static int
parse_variants (gchar *value, Variant *v)
{
  int n = 0;

  for (gchar *p = value; *p != '\0' && n < MAX_VARIANTS;)
    {
      gchar *end = p + strcspn (p, ",");

      v[n].form = p;
      v[n].len = strcspn (p, ",/");
      v[n].proper = v[n].rare = v[n].def = FALSE;
      for (gchar *f = p + v[n].len; f < end; f++)
        {
          v[n].proper |= *f == 'n';
          v[n].rare |= *f == 'r';
          v[n].def |= *f == 'd';
        }
      if (v[n].len > 0)
        n++;
      p = *end == ',' ? end + 1 : end;
    }
  return n;
}

static const Variant *
choose (const Variant *v, int n, Want want)
{
  gboolean ok[MAX_VARIANTS];
  int left = 0;

  /* rare readings only when there is nothing else */
  for (int i = 0; i < n; i++)
    left += ok[i] = !v[i].rare;
  if (left == 0)
    for (int i = 0; i < n; i++)
      left += ok[i] = TRUE;
  /* a proper name or a common word, if the dictionary has one */
  if (want != WANT_ANY)
    {
      int match = 0;
      for (int i = 0; i < n; i++)
        match += ok[i] && v[i].proper == (want == WANT_PROPER);
      if (match > 0)
        for (int i = 0; i < n; i++)
          ok[i] = ok[i] && v[i].proper == (want == WANT_PROPER);
    }
  for (int i = 0; i < n; i++)
    if (ok[i] && v[i].def)
      return &v[i];
  for (int i = 0; i < n; i++)
    if (ok[i])
      return &v[i];
  return NULL;
}

/* stress format: stress and ё per vowel from the chosen variant */
static gboolean
from_variant (const Variant *var, int n_vowels, gboolean *stressed, gboolean *yo)
{
  const gchar *p = var->form, *end = var->form + var->len;
  int v = 0, acute = -1, yo_at = -1;

  while (p < end)
    {
      gunichar c = g_utf8_get_char_validated (p, end - p);
      if (c == (gunichar) -1 || c == (gunichar) -2)
        return FALSE;
      p = g_utf8_next_char (p);
      if (c == ACUTE)
        {
          if (v == 0)
            return FALSE;
          acute = v - 1;
        }
      else if (is_ru_vowel (c))
        {
          if (v == n_vowels)
            return FALSE;
          yo[v] = c == YO;
          if (yo[v])
            yo_at = v;
          v++;
        }
    }
  if (v != n_vowels || (acute < 0 && yo_at < 0))
    return FALSE;
  for (int k = 0; k < n_vowels; k++)
    stressed[k] = k == (acute >= 0 ? acute : yo_at);
  return TRUE;
}

/* prepositions that carry no stress of their own (обо мне́); the
 * dictionary knows their rare noun homonyms (обо́, и́зо) */
static const char *const unstressed_words[] = {
  "обо", "ото", "изо", "подо", "передо", "предо", "безо", NULL
};

/* words whose first dictionary variant is the rare one */
static const struct { const char *word, *variant; } preferred[] = {
  { "самое", "са́мое" },        /* not самоё */
  { "таки", "та́ки" },          /* not таки́ */
};

/* Words reported as misread that no dictionary has: the vowel (from 0) that
 * takes the stress.  A noun stem stands for its case forms; "токсич" for any
 * word with it (кардиотокси́чен): the voices read an unmarked long word with
 * a clear "о" and in a hurry. */
static const struct { const char *stem; int vowel; } drugs[] = {
  { "сертралин", 2 }, { "циталопрам", 3 }, { "эсциталопрам", 4 },
};

/* verbs and participles of chemistry, wherever the stem stands in the word */
static const struct { const char *stem; int vowel; } chemistry[] = {
  { "метилир", 2 }, { "гидроксилир", 3 }, { "гликозилир", 3 }, { "токсич", 1 },
};

static gboolean
missing_stress (const gchar *key, int n_vowels, gboolean *stressed)
{
  static const char *const endings[] = { "", "а", "у", "ом", "е", "ы", "ов", "ам",
                                         "ами", "ах", NULL };
  int at = -1;

  for (guint i = 0; i < G_N_ELEMENTS (drugs) && at < 0; i++)
    if (g_str_has_prefix (key, drugs[i].stem)
        && g_strv_contains (endings, key + strlen (drugs[i].stem)))
      at = drugs[i].vowel;
  for (guint i = 0; i < G_N_ELEMENTS (chemistry) && at < 0; i++)
    {
      const gchar *found = strstr (key, chemistry[i].stem);

      if (found == NULL)
        continue;
      at = chemistry[i].vowel;
      for (const gchar *p = key; p < found; p = g_utf8_next_char (p))
        at += is_ru_vowel (g_utf8_get_char (p));
    }
  if (at < 0 || at >= n_vowels)
    return FALSE;
  for (int i = 0; i < n_vowels; i++)
    stressed[i] = i == at;
  return TRUE;
}

/* For the vowels of word, in order: where the stress is and which е is ё.
 * FALSE when no dictionary knows the word. */
static gboolean
lookup_stress (RuStress *s, const gchar *lower, int n_vowels, Want want, gboolean no_yo,
               gboolean *stressed, gboolean *yo)
{
  gchar *key = replace_yo (lower);
  gboolean found = FALSE;

  if (g_strv_contains (unstressed_words, key))
    {
      g_free (key);
      return FALSE;
    }
  for (guint i = 0; i < G_N_ELEMENTS (preferred) && !found; i++)
    if (strcmp (key, preferred[i].word) == 0)
      {
        Variant var = { preferred[i].variant, strlen (preferred[i].variant),
                        FALSE, FALSE, FALSE };

        found = from_variant (&var, n_vowels, stressed, yo);
      }

  for (int i = 0; i < s->n_dicts && !found; i++)
    {
      const Dict *d = &s->dict[i];
      gchar *val;

      if (d->phonemes && n_vowels == 1)
        continue;       /* Vosk says "всё" for все too: ё of one vowel
                           only from the stress dictionary */
      if (d->phonemes)
        {
          /* "ё" is often written "е"; Vosk may know only one spelling */
          val = dict_lookup (d, lower);
          if (val == NULL && strcmp (key, lower) != 0)
            val = dict_lookup (d, key);
          if (val != NULL)
            found = from_phonemes (val, n_vowels, stressed, yo);
          for (int k = 0; found && no_yo && k < n_vowels; k++)
            found = !yo[k];
        }
      else
        {
          Variant var[MAX_VARIANTS];
          const Variant *c;

          int nv = 0;

          val = dict_lookup (d, key);
          if (val != NULL)
            nv = parse_variants (val, var);
          if (no_yo)
            {
              /* only the readings with е */
              int k = 0;
              for (int i = 0; i < nv; i++)
                if (g_strstr_len (var[i].form, var[i].len, "ё") == NULL)
                  var[k++] = var[i];
              nv = k;
            }
          if (nv > 0 && (c = choose (var, nv, want)) != NULL)
            found = from_variant (c, n_vowels, stressed, yo);
        }
      g_free (val);
    }
  if (!found)
    found = missing_stress (key, n_vowels, stressed);
  g_free (key);
  return found;
}

/* "трёхсо́т", "четырёхэта́жный": in a compound with трёх-/четырёх- the ё takes
 * a side stress only, the main one is that of the second part (reported
 * 2026-12-31).  From the dictionary's compound, else from the second part. */
static gboolean
numeral_compound (RuStress *s, const gchar *lower, int nv, gboolean no_yo,
                  gboolean *stressed, gboolean *yo)
{
  static const struct { const char *head; int vowel; gboolean only_hundreds; } heads[] = {
    { "трех", 0, FALSE }, { "четырех", 2, FALSE }, { "трем", 0, TRUE }, { "четырем", 2, TRUE },
  };
  g_auto (GStrv) parts = g_strsplit (lower, "ё", -1);
  g_autofree gchar *plain = g_strjoinv ("е", parts);

  for (guint h = 0; h < G_N_ELEMENTS (heads); h++)
    {
      int at = heads[h].vowel, rest_nv = 0;

      if (!g_str_has_prefix (plain, heads[h].head))
        continue;

      const gchar *rest = plain + strlen (heads[h].head);
      gboolean hundreds = strcmp (rest, "сот") == 0 || strcmp (rest, "стам") == 0
                          || strcmp (rest, "стах") == 0;

      if (!hundreds && heads[h].only_hundreds)
        return FALSE;
      for (const gchar *p = rest; *p != '\0'; p = g_utf8_next_char (p))
        rest_nv += is_ru_vowel (g_utf8_get_char (p));
      if (rest_nv + at + 1 != nv || (rest_nv < 2 && !hundreds))
        return FALSE;

      g_autofree gboolean *st = g_new0 (gboolean, nv);
      g_autofree gboolean *y = g_new0 (gboolean, nv);
      gboolean found = FALSE;

      if (lookup_stress (s, plain, nv, WANT_ANY, no_yo, st, y))
        for (int q = at + 1; q < nv; q++)
          found |= st[q];
      if (!found)
        {
          memset (st, 0, nv * sizeof *st);
          memset (y, 0, nv * sizeof *y);
          if (hundreds)
            found = st[at + 1] = TRUE;
          else
            found = lookup_stress (s, rest, rest_nv, WANT_ANY, no_yo, st + at + 1, y + at + 1);
        }
      if (!found)
        return FALSE;
      for (int q = 0; q < nv; q++)
        {
          stressed[q] = q > at && st[q];
          yo[q] = q > at && y[q];
        }
      yo[at] = TRUE;
      return TRUE;
    }
  return FALSE;
}

/* "по-моему" and "все-таки" are stressed as one word, not as their parts
 * (моему́, все): the end of such a compound in the dictionary that starts
 * with the word at [i, j); j when there is none */
static glong
compound_end (RuStress *s, const gunichar *t, glong n, glong i, glong j)
{
  glong k = j + 1;
  int nv = 0;
  gboolean po, taki;

  if (j >= n || t[j] != '-')
    return j;
  while (k < n && is_ru_letter (t[k]))
    k++;
  if (k == j + 1 || (k < n && (t[k] == ACUTE || t[k] == '+')))
    return j;
  po = j - i == 2 && g_unichar_tolower (t[i]) == 0x043F /* п */
       && t[i + 1] == 0x043E /* о */;
  taki = k - j - 1 == 4 && t[j + 1] == 0x0442 /* т */ && t[j + 2] == 0x0430 /* а */
         && t[j + 3] == 0x043A /* к */ && t[j + 4] == 0x0438 /* и */;
  if (!po && !taki)
    return j;
  for (glong q = i; q < k; q++)
    nv += is_ru_vowel (t[q]);
  {
    gchar *word = g_ucs4_to_utf8 (t + i, k - i, NULL, NULL, NULL);
    gchar *lower = g_utf8_strdown (word, -1);
    gboolean *stressed = g_new0 (gboolean, nv), *yo = g_new0 (gboolean, nv);
    gboolean found = lookup_stress (s, lower, nv, WANT_ANY, FALSE, stressed, yo);

    g_free (stressed);
    g_free (yo);
    g_free (lower);
    g_free (word);
    return found ? k : j;
  }
}

static Want
want_of (const gunichar *w, glong len, gboolean sentence_start)
{
  gboolean first_upper = g_unichar_isupper (w[0]), rest_upper = len > 1;

  for (glong k = 1; k < len; k++)
    if (g_unichar_islower (w[k]))
      rest_upper = FALSE;
  if (!first_upper)
    return WANT_COMMON;
  if (sentence_start || rest_upper)
    return WANT_ANY;
  return WANT_PROPER;
}

static gboolean
ends_sentence (gunichar c)
{
  return c == '.' || c == '!' || c == '?' || c == 0x2026 /* … */ || c == '\n';
}

static gchar *
apply (RuStress *s, const gchar *text, RuStressMark mark, gboolean no_yo)
{
  glong n;
  gunichar *t = g_utf8_to_ucs4_fast (text, -1, &n);
  GString *out = g_string_sized_new (strlen (text) + 32);
  gboolean sentence_start = TRUE;

  for (glong i = 0; i < n;)
    {
      glong j = i;
      gboolean marked = FALSE;
      int nv = 0;

      if (!is_ru_letter (t[i]) && !(t[i] == '+' && i + 1 < n && is_ru_vowel (t[i + 1])))
        {
          if (ends_sentence (t[i]))
            sentence_start = TRUE;
          else if (g_unichar_isalnum (t[i]))
            sentence_start = FALSE;
          g_string_append_unichar (out, t[i++]);
          continue;
        }
      /* one word: letters with the marks a user may have put in */
      while (j < n && (is_ru_letter (t[j]) || t[j] == ACUTE
                       || (t[j] == '+' && j + 1 < n && is_ru_vowel (t[j + 1]))))
        {
          marked = marked || t[j] == ACUTE || t[j] == '+';
          nv += is_ru_vowel (t[j]);
          j++;
        }
      if (!marked && s != NULL)
        {
          glong k = compound_end (s, t, n, i, j);

          for (; j < k; j++)
            nv += is_ru_vowel (t[j]);
        }
      /* "точка ком", "точка орг" of an address: two words, or the engine says one
       * with the stress on "точка" and reduces the о ("арг") */
      if (!marked && s != NULL && mark != RU_STRESS_NONE && j - i == 3 && i >= 6
          && ((t[i] == 0x043A && t[i + 1] == 0x043E && t[i + 2] == 0x043C)
              || (t[i] == 0x043E && t[i + 1] == 0x0440 && t[i + 2] == 0x0433)))
        {
          gchar *prev = g_ucs4_to_utf8 (t + i - 6, 6, NULL, NULL, NULL);
          gboolean dot = strcmp (prev, "точка ") == 0;

          g_free (prev);
          if (dot)
            {
              if (t[i] == 0x043A)
                g_string_append (out, mark == RU_STRESS_PLUS ? "к+ом" : "ко\xcc\x81м");
              else
                g_string_append (out, mark == RU_STRESS_PLUS ? "+орг" : "о\xcc\x81рг");
              i = j;
              sentence_start = FALSE;
              continue;
            }
        }
      /* a word of one vowel gets no mark, only its ё (шел -> шёл); "-таки"
       * after a hyphen is a particle without stress */
      if (!marked && nv >= 1 && s != NULL
          && !(i > 0 && t[i - 1] == '-' && j - i == 4 && t[i] == 0x0442 && t[i + 1] == 0x0430
               && t[i + 2] == 0x043A && t[i + 3] == 0x0438))
        {
          gchar *word = g_ucs4_to_utf8 (t + i, j - i, NULL, NULL, NULL);
          gchar *lower = g_utf8_strdown (word, -1);
          gboolean *stressed = g_new0 (gboolean, nv), *yo = g_new0 (gboolean, nv);

          gboolean found = lookup_stress (s, lower, nv, want_of (t + i, j - i, sentence_start),
                                          no_yo, stressed, yo);

          /* an ё the text already has is the stress (свёкла, not свекла́),
           * whatever the dictionary prefers for the spelling with е */
          if (nv >= 2)
            {
              int v0 = 0;

              for (glong k = i; k < j; k++)
                {
                  if (!is_ru_vowel (t[k]))
                    continue;
                  if (t[k] == YO || t[k] == YO_UPPER)
                    {
                      for (int q = 0; q < nv; q++)
                        stressed[q] = yo[q] = FALSE;
                      stressed[v0] = yo[v0] = TRUE;
                      found = TRUE;
                      break;
                    }
                  v0++;
                }
            }
          if (nv >= 2 && numeral_compound (s, lower, nv, no_yo, stressed, yo))
            found = TRUE;
          if (found)
            {
              int v = 0;

              if (nv == 1)
                stressed[0] = FALSE;
              for (glong k = i; k < j; k++)
                {
                  gunichar c = t[k];
                  gboolean st;

                  if (!is_ru_vowel (c))
                    {
                      g_string_append_unichar (out, c);
                      continue;
                    }
                  st = stressed[v];
                  if (yo[v] && (c == YE || c == YE_UPPER))
                    c = c == YE ? YO : YO_UPPER;
                  v++;
                  if (st && mark == RU_STRESS_PLUS)
                    g_string_append_c (out, '+');
                  g_string_append_unichar (out, c);
                  /* ё needs no acute: it is always stressed */
                  if (st && mark == RU_STRESS_ACUTE && c != YO && c != YO_UPPER)
                    g_string_append_unichar (out, ACUTE);
                }
              i = j;
            }
          g_free (stressed);
          g_free (yo);
          g_free (lower);
          g_free (word);
        }
      sentence_start = FALSE;
      if (marked)
        {
          /* the user's marks in the form the voice reads */
          gboolean st = FALSE;

          for (; i < j; i++)
            {
              gunichar c = t[i];

              if (c == '+')
                st = TRUE;
              else if (c == ACUTE)
                {
                  if (out->len > 0 && mark == RU_STRESS_PLUS)
                    {
                      /* move it before the vowel just written */
                      const gchar *prev = g_utf8_find_prev_char (out->str, out->str + out->len);

                      if (prev != NULL && is_ru_vowel (g_utf8_get_char (prev)))
                        g_string_insert_c (out, prev - out->str, '+');
                    }
                  else if (mark == RU_STRESS_ACUTE)
                    g_string_append_unichar (out, ACUTE);
                }
              else
                {
                  if (st && is_ru_vowel (c) && mark == RU_STRESS_PLUS)
                    g_string_append_c (out, '+');
                  g_string_append_unichar (out, c);
                  if (st && is_ru_vowel (c) && mark == RU_STRESS_ACUTE
                      && c != YO && c != YO_UPPER)
                    g_string_append_unichar (out, ACUTE);
                  st = st && !is_ru_vowel (c);
                }
            }
        }
      for (; i < j; i++)
        g_string_append_unichar (out, t[i]);
    }
  g_free (t);
  return g_string_free (out, FALSE);
}

gchar *
ru_stress_apply (RuStress *s, const gchar *text, RuStressMark mark)
{
  return apply (s, text, mark, FALSE);
}

gchar *
ru_stress_apply_e (RuStress *s, const gchar *text, RuStressMark mark)
{
  return apply (s, text, mark, TRUE);
}

gchar *
ru_stress_marks (const gchar *text, RuStressMark mark)
{
  return apply (NULL, text, mark, FALSE);
}

gchar *
ru_stress_mono_o (const gchar *text, RuStressMark mark)
{
  /* said with [а] before the next word */
  static const char *const clitics[] = { "во", "до", "ко", "об", "от", "по", "под", "со", NULL };
  GString *out = g_string_new (NULL);

  if (mark == RU_STRESS_NONE)
    {
      g_string_free (out, TRUE);
      return g_strdup (text);
    }
  for (const gchar *p = text; *p != '\0';)
    {
      const gchar *q = p;
      int vowels = 0;
      gboolean marked = FALSE, o = FALSE;

      while (*q != '\0')
        {
          gunichar c = g_utf8_get_char (q), l = g_unichar_tolower (c);

          if (c == '+' || c == 0x0301)
            marked = TRUE;
          else if (!((l >= 0x0430 && l <= 0x044F) || l == 0x0451))
            break;
          else if (l == 0x0451 || g_utf8_strchr ("аеиоуыэюя", -1, l) != NULL)
            {
              vowels++;
              o = l == 0x043E;
            }
          q = g_utf8_next_char (q);
        }
      if (q == p)
        {
          q = g_utf8_next_char (p);
          g_string_append_len (out, p, q - p);
          p = q;
          continue;
        }
      if (vowels == 1 && o && !marked)
        {
          g_autofree gchar *low = g_utf8_strdown (p, q - p);

          /* "-то" of кто-то, что-то is unstressed too */
          marked = g_strv_contains (clitics, low)
                   || (strcmp (low, "то") == 0 && p > text && p[-1] == '-');
        }
      for (const gchar *k = p; k < q; k = g_utf8_next_char (k))
        {
          gunichar c = g_utf8_get_char (k), l = g_unichar_tolower (c);
          gboolean st = vowels == 1 && !marked
                        && (l == 0x0451 || g_utf8_strchr ("аеиоуыэюя", -1, l) != NULL);

          if (st && mark == RU_STRESS_PLUS)
            g_string_append_c (out, '+');
          g_string_append_unichar (out, c);
          if (st && mark == RU_STRESS_ACUTE)
            g_string_append_unichar (out, 0x0301);
        }
      p = q;
    }
  return g_string_free (out, FALSE);
}

static gboolean
is_ru_word_char (gunichar c)
{
  gunichar l = g_unichar_tolower (c);

  return c == '+' || c == 0x0301 || (l >= 0x0430 && l <= 0x044F) || l == 0x0451;
}

/* what follows a word ends a phrase: a punctuation mark, a dash or the end
 * of the text.  *comma: the phrase goes on after it */
static gboolean
phrase_ends (const gchar *p, gboolean *comma)
{
  gboolean space = FALSE;
  gunichar c;

  for (;; p = g_utf8_next_char (p))
    {
      c = g_utf8_get_char (p);
      if (g_unichar_isspace (c))
        space = TRUE;
      else if (c == 0 || g_utf8_strchr ("\"'»”“’)]", -1, c) == NULL)
        break;
    }
  *comma = c != 0 && (g_utf8_strchr (",;:—–", -1, c) != NULL || (c == '-' && space));
  return c == 0 || *comma || g_utf8_strchr (".!?…", -1, c) != NULL;
}

gchar *
ru_stress_mono (const gchar *text, RuStressMark mark)
{
  /* unstressed before the next word: prepositions, "не", "ни" and the like */
  static const char *const clitics[] = { "без", "ведь", "во", "да", "для", "до", "за", "из", "ко",
                                         "на", "над", "не", "ни", "о", "об", "от", "по", "под",
                                         "при", "про", "со", "у", "уж", NULL };
  /* unstressed at the end of a phrase too */
  static const char *const particles[] = { "б", "бы", "де", "ж", "же", "ка", "ли", "ль",
                                           "мол", "то", NULL };
  /* unstressed before the next word and before a comma ("и, как всегда"),
   * stressed as a letter's name at the end of a sentence */
  static const char *const conjunctions[] = { "а", "и", "но", NULL };
  GString *out = g_string_new (NULL);
  gunichar before = 0;          /* the character before the word */

  if (mark == RU_STRESS_NONE)
    {
      g_string_free (out, TRUE);
      return g_strdup (text);
    }
  for (const gchar *p = text; *p != '\0';)
    {
      const gchar *q = p;
      int vowels = 0;
      gboolean marked = FALSE, comma = FALSE;

      /* a word, the hyphenated parts with it: "кто-то" has two vowels */
      while (*q != '\0')
        {
          gunichar c = g_utf8_get_char (q), l = g_unichar_tolower (c);

          if (c == '-' && q > p && is_ru_word_char (g_utf8_get_char (q + 1)))
            {
              q++;
              continue;
            }
          if (!is_ru_word_char (c))
            break;
          if (c == '+' || c == 0x0301)
            marked = TRUE;
          else if (l == 0x0451 || g_utf8_strchr ("аеиоуыэюя", -1, l) != NULL)
            vowels++;
          q = g_utf8_next_char (q);
        }
      if (q == p)
        {
          q = g_utf8_next_char (p);
          g_string_append_len (out, p, q - p);
          before = g_utf8_get_char (p);
          p = q;
          continue;
        }
      /* not an ending written after a hyphen or a number: "2-я" */
      gboolean mark_it = vowels == 1 && !marked && before != '-' && !g_unichar_isdigit (before);
      if (mark_it)
        {
          g_autofree gchar *low = g_utf8_strdown (p, q - p);
          gboolean end = phrase_ends (q, &comma);

          mark_it = !g_strv_contains (particles, low)
                    && !((comma || !end) && g_strv_contains (conjunctions, low))
                    && (end || !g_strv_contains (clitics, low));
        }
      for (const gchar *k = p; k < q; k = g_utf8_next_char (k))
        {
          gunichar c = g_utf8_get_char (k), l = g_unichar_tolower (c);
          gboolean st = mark_it && (l == 0x0451 || g_utf8_strchr ("аеиоуыэюя", -1, l) != NULL);

          if (st && mark == RU_STRESS_PLUS)
            g_string_append_c (out, '+');
          g_string_append_unichar (out, c);
          if (st && mark == RU_STRESS_ACUTE)
            g_string_append_unichar (out, 0x0301);
          before = c;
        }
      p = q;
    }
  return g_string_free (out, FALSE);
}

gchar *
ru_stress_unmark_oj (const gchar *text)
{
  GString *out = g_string_new (NULL);

  for (const gchar *p = text; *p != '\0'; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);
      const gchar *q = g_utf8_next_char (p);

      g_string_append_len (out, p, q - p);
      /* о, its acute, й and a consonant: the acute is left out */
      if (g_unichar_tolower (c) == 0x043E && g_utf8_get_char (q) == 0x0301)
        {
          const gchar *j = g_utf8_next_char (q);
          gunichar next = 0;

          if (g_utf8_get_char (j) == 0x0439)
            next = g_utf8_get_char (g_utf8_next_char (j));
          if (next >= 0x0431 && next <= 0x0449
              && g_utf8_strchr ("еиоуы", -1, next) == NULL)
            p = q;
        }
    }
  return g_string_free (out, FALSE);
}
