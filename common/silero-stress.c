/*
 * silero-stress - the TextStressHomographs=silero resolver (see silero-stress.h)
 * libaudiocpp is loaded with dlopen on first use, so every module can use
 * it and none needs it
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "silero-stress.h"

#include <dlfcn.h>
#include <string.h>

#define ACUTE 0x0301
#define MAX_TEXT 20000

#ifndef ACPP_LIBDIR
#define ACPP_LIBDIR "/usr/lib/linux-tts/audiocpp"
#endif

/* the functions of audiocpp.h used here */
typedef struct
{
  __typeof__ (audiocpp_registry_create) *audiocpp_registry_create;
  __typeof__ (audiocpp_registry_free) *audiocpp_registry_free;
  __typeof__ (audiocpp_model_load) *audiocpp_model_load;
  __typeof__ (audiocpp_model_free) *audiocpp_model_free;
  __typeof__ (audiocpp_options_create) *audiocpp_options_create;
  __typeof__ (audiocpp_options_free) *audiocpp_options_free;
  __typeof__ (audiocpp_session_create) *audiocpp_session_create;
  __typeof__ (audiocpp_session_run) *audiocpp_session_run;
  __typeof__ (audiocpp_session_free) *audiocpp_session_free;
  __typeof__ (audiocpp_request_create) *audiocpp_request_create;
  __typeof__ (audiocpp_request_set_text) *audiocpp_request_set_text;
  __typeof__ (audiocpp_request_set_option) *audiocpp_request_set_option;
  __typeof__ (audiocpp_request_free) *audiocpp_request_free;
  __typeof__ (audiocpp_result_text) *audiocpp_result_text;
  __typeof__ (audiocpp_result_custom_schema) *audiocpp_result_custom_schema;
  __typeof__ (audiocpp_result_free) *audiocpp_result_free;
  __typeof__ (audiocpp_last_error) *audiocpp_last_error;
} Api;

struct SileroStress
{
  GMutex lock;
  Api api;
  audiocpp_registry *registry;
  gchar *path;              /* the GGUF given, or NULL: default places */
  int threads;
  audiocpp_model *model;
  audiocpp_session *session;
  gboolean tried;           /* loaded, or failed once and logged */
};

SileroStress *
silero_stress_new (const gchar *path, int threads)
{
  SileroStress *s = g_new0 (SileroStress, 1);

  g_mutex_init (&s->lock);
  s->path = g_strdup (path);
  s->threads = threads > 0 ? threads : 2;
  return s;
}

void
silero_stress_free (SileroStress *s)
{
  if (s == NULL)
    return;
  if (s->session != NULL)
    s->api.audiocpp_session_free (s->session);
  if (s->model != NULL)
    s->api.audiocpp_model_free (s->model);
  if (s->registry != NULL)
    s->api.audiocpp_registry_free (s->registry);
  g_free (s->path);
  g_mutex_clear (&s->lock);
  g_free (s);
}

/* ---------------------------------------------------------------- words */

typedef struct
{
  gsize begin, end;   /* byte offsets */
} Span;

static gboolean
word_char (gunichar c)
{
  return (c >= 0x410 && c <= 0x44f) || c == 0x401 || c == 0x451 || c == '+' || c == ACUTE;
}

static gboolean
letter (gunichar c)
{
  return (c >= 0x410 && c <= 0x44f) || c == 0x401 || c == 0x451;
}

static gboolean
vowel (gunichar c)
{
  static const gchar *v = "аеёиоуыэюяАЕЁИОУЫЭЮЯ";

  return c != 0 && g_utf8_strchr (v, -1, c) != NULL;
}

/* the words (runs of Russian letters and marks with a letter in them) */
static GArray *
words_of (const gchar *t)
{
  GArray *a = g_array_new (FALSE, FALSE, sizeof (Span));
  const gchar *p = t;

  while (*p != '\0')
    {
      const gchar *q = p;
      gboolean has_letter = FALSE;

      if (!word_char (g_utf8_get_char (p)))
        {
          p = g_utf8_next_char (p);
          continue;
        }
      while (*q != '\0' && word_char (g_utf8_get_char (q)))
        {
          has_letter = has_letter || letter (g_utf8_get_char (q));
          q = g_utf8_next_char (q);
        }
      if (has_letter)
        {
          Span sp = { p - t, q - t };

          g_array_append_val (a, sp);
        }
      p = q;
    }
  return a;
}

static gboolean
marked_by_user (const gchar *w, gsize len)
{
  for (gsize i = 0; i < len; i++)
    if (w[i] == '+')
      return TRUE;
  return g_strstr_len (w, len, "\xcc\x81") != NULL;
}

static int
count_vowels (const gchar *w, gsize len)
{
  int n = 0;
  const gchar *e = w + len;

  for (const gchar *p = w; p < e; p = g_utf8_next_char (p))
    n += vowel (g_utf8_get_char (p));
  return n;
}

/* Silero's word ("з+амок", "+ёж") in the form of mark */
static void
append_converted (GString *out, const gchar *w, gsize len, RuStressMark mark)
{
  const gchar *e = w + len;
  gboolean plus = FALSE;

  for (const gchar *p = w; p < e; p = g_utf8_next_char (p))
    {
      gunichar c = g_utf8_get_char (p);

      if (c == '+')
        {
          plus = TRUE;
          if (mark == RU_STRESS_PLUS)
            g_string_append_c (out, '+');
          continue;
        }
      g_string_append_unichar (out, c);
      if (plus && mark == RU_STRESS_ACUTE && c != 0x451 && c != 0x401)
        g_string_append_unichar (out, ACUTE);
      plus = FALSE;
    }
}

gchar *
silero_stress_merge (const gchar *orig, const gchar *marked, const gchar *silero,
                     const gsize *homographs, gsize n, RuStressMark mark)
{
  GArray *wo = words_of (orig), *wm = words_of (marked), *ws = words_of (silero);
  GString *out = NULL;
  gsize hi = 0, last = 0;

  if (wo->len != wm->len || wo->len != ws->len)
    goto done;
  out = g_string_new (NULL);
  for (guint i = 0; i < wo->len; i++)
    {
      Span o = g_array_index (wo, Span, i), m = g_array_index (wm, Span, i),
           s = g_array_index (ws, Span, i);
      gboolean homograph = FALSE, use = FALSE;

      while (hi < n && homographs[hi] < o.begin)
        hi++;
      homograph = hi < n && homographs[hi] == o.begin;
      if (!marked_by_user (orig + o.begin, o.end - o.begin))
        {
          if (homograph)
            use = TRUE;
          else
            {
              /* the dictionary left the word as it was: it does not know it */
              gsize ml = m.end - m.begin, ol = o.end - o.begin;

              use = ml == ol && memcmp (marked + m.begin, orig + o.begin, ml) == 0
                    && count_vowels (orig + o.begin, ol) >= 2;
            }
        }
      g_string_append_len (out, marked + last, m.begin - last);
      if (use)
        append_converted (out, silero + s.begin, s.end - s.begin, mark);
      else
        g_string_append_len (out, marked + m.begin, m.end - m.begin);
      last = m.end;
    }
  g_string_append (out, marked + last);
done:
  g_array_free (wo, TRUE);
  g_array_free (wm, TRUE);
  g_array_free (ws, TRUE);
  return out != NULL ? g_string_free (out, FALSE) : NULL;
}

/* ---------------------------------------------------------------- model */

static gchar *
find_model (const gchar *given)
{
  gchar *user, *c[3];
  gchar *found = NULL;

  if (given != NULL && *given != '\0')
    return g_file_test (given, G_FILE_TEST_IS_REGULAR) ? g_strdup (given) : NULL;
  user = g_build_filename (g_get_user_data_dir (), "linux-tts", "silero-stress",
                           "silero-stress.gguf", NULL);
  c[0] = user;
  c[1] = g_strdup ("/usr/share/linux-tts/silero-stress/silero-stress.gguf");
  c[2] = NULL;
  for (int i = 0; c[i] != NULL && found == NULL; i++)
    if (g_file_test (c[i], G_FILE_TEST_IS_REGULAR))
      found = g_strdup (c[i]);
  g_free (c[0]);
  g_free (c[1]);
  return found;
}

/* with the lock held: libaudiocpp and the registry */
static gboolean
open_library (SileroStress *s)
{
  const gchar *names[] = { ACPP_LIBDIR "/libaudiocpp.so.0", "libaudiocpp.so.0", NULL };
  void *h = NULL;

  if (s->registry != NULL)
    return TRUE;
  for (int i = 0; names[i] != NULL && h == NULL; i++)
    h = dlopen (names[i], RTLD_NOW | RTLD_LOCAL);
  if (h == NULL)
    return FALSE;
#define SYM(n) (s->api.n = dlsym (h, #n)) != NULL
  if (!(SYM (audiocpp_registry_create) && SYM (audiocpp_registry_free) && SYM (audiocpp_model_load)
        && SYM (audiocpp_model_free) && SYM (audiocpp_options_create) && SYM (audiocpp_options_free)
        && SYM (audiocpp_session_create) && SYM (audiocpp_session_run) && SYM (audiocpp_session_free)
        && SYM (audiocpp_request_create) && SYM (audiocpp_request_set_text)
        && SYM (audiocpp_request_set_option) && SYM (audiocpp_request_free)
        && SYM (audiocpp_result_text) && SYM (audiocpp_result_custom_schema)
        && SYM (audiocpp_result_free) && SYM (audiocpp_last_error)))
#undef SYM
    {
      dlclose (h);
      return FALSE;
    }
  if (s->api.audiocpp_registry_create (NULL, &s->registry) != AUDIOCPP_OK)
    {
      s->registry = NULL;
      return FALSE;
    }
  return TRUE;
}

/* with the lock held */
static gboolean
load (SileroStress *s)
{
  audiocpp_model_config mc = { "silero_stress", NULL, NULL, NULL };
  audiocpp_backend_config bc = { "cpu", 0, s->threads };
  audiocpp_options *so;
  gchar *path;
  audiocpp_status st;

  if (s->session != NULL)
    return TRUE;
  if (s->tried)
    return FALSE;
  s->tried = TRUE;
  if (!open_library (s))
    {
      g_printerr ("silero-stress: libaudiocpp not found (package libaudiocpp-tts); "
                  "homographs keep the dictionary reading\n");
      return FALSE;
    }
  path = find_model (s->path);
  if (path == NULL)
    {
      g_printerr ("silero-stress: no model (%s); homographs keep the dictionary reading\n",
                  s->path != NULL ? s->path : "silero-stress.gguf in ~/.local/share/linux-tts/"
                  "silero-stress or /usr/share/linux-tts/silero-stress");
      return FALSE;
    }
  st = s->api.audiocpp_model_load (s->registry, path, &mc, NULL, &s->model);
  if (st == AUDIOCPP_OK)
    {
      so = s->api.audiocpp_options_create ();
      st = s->api.audiocpp_session_create (s->model, "stress", "offline", &bc, so, &s->session);
      s->api.audiocpp_options_free (so);
    }
  if (st != AUDIOCPP_OK)
    {
      g_printerr ("silero-stress: %s: %s\n", path, s->api.audiocpp_last_error ());
      if (s->model != NULL)
        s->api.audiocpp_model_free (s->model);
      s->model = NULL;
      s->session = NULL;
      g_free (path);
      return FALSE;
    }
  g_free (path);
  return TRUE;
}

/* the byte offsets of "begin" in the custom output {"words":[{..,"begin":N}]} */
static gsize *
parse_begins (const gchar *json, gsize *n)
{
  GArray *a = g_array_new (FALSE, FALSE, sizeof (gsize));
  const gchar *p = json;

  while (json != NULL && (p = strstr (p, "\"begin\":")) != NULL)
    {
      gchar *end;
      guint64 v;

      p += 8;
      v = g_ascii_strtoull (p, &end, 10);
      if (end != p)
        {
          gsize x = v;

          g_array_append_val (a, x);
        }
    }
  *n = a->len;
  return (gsize *) g_array_free (a, FALSE);
}

static int
cmp_size (gconstpointer a, gconstpointer b)
{
  gsize x = *(const gsize *) a, y = *(const gsize *) b;

  return x < y ? -1 : x > y;
}

gchar *
silero_stress_resolve (const gchar *orig, const gchar *marked, RuStressMark mark, gpointer data)
{
  SileroStress *s = data;
  audiocpp_request *rq;
  audiocpp_result *res = NULL;
  const gchar *txt = NULL, *lang = NULL, *schema = NULL, *json = NULL;
  gchar *silero = NULL, *merged = NULL;
  gsize *begins, n;

  if (s == NULL || orig == NULL || marked == NULL || strlen (orig) > MAX_TEXT
      || (mark != RU_STRESS_PLUS && mark != RU_STRESS_ACUTE))
    return NULL;
  g_mutex_lock (&s->lock);
  if (!load (s))
    {
      g_mutex_unlock (&s->lock);
      return NULL;
    }
  rq = s->api.audiocpp_request_create ();
  if (rq == NULL
      || s->api.audiocpp_request_set_text (rq, orig, "ru") != AUDIOCPP_OK
      || s->api.audiocpp_request_set_option (rq, "stress_single_vowel", "false") != AUDIOCPP_OK
      || s->api.audiocpp_session_run (s->session, rq, &res) != AUDIOCPP_OK)
    {
      g_printerr ("silero-stress: %s\n", s->api.audiocpp_last_error ());
      s->api.audiocpp_request_free (rq);
      g_mutex_unlock (&s->lock);
      return NULL;
    }
  s->api.audiocpp_result_text (res, &txt, &lang);
  s->api.audiocpp_result_custom_schema (res, &schema, &json);
  silero = g_strdup (txt);
  begins = parse_begins (json, &n);
  s->api.audiocpp_result_free (res);
  s->api.audiocpp_request_free (rq);
  g_mutex_unlock (&s->lock);

  if (silero != NULL && g_utf8_validate (silero, -1, NULL))
    {
      qsort (begins, n, sizeof (gsize), cmp_size);
      merged = silero_stress_merge (orig, marked, silero, begins, n, mark);
    }
  g_free (begins);
  g_free (silero);
  return merged;
}
