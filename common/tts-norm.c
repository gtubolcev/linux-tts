/*
 * tts-norm - text normalization for the speech-dispatcher modules
 *
 * One helper per user serves all modules: it listens on
 * $XDG_RUNTIME_DIR/tts-normalize-<hash of python and helper>.sock, and the
 * first module that finds nobody there starts it (detached; it exits by
 * itself when no module has been connected for TextNormalizationIdleTimeout
 * seconds).  It talks lines over that socket (a socket, not a pipe: a write
 * to a dead helper must not kill the module with SIGPIPE):
 *   helper -> module   "READY" once loaded, or "ERROR<TAB>message" and exit
 *   module -> helper   "<id><TAB><lang><TAB><text>"
 *   helper -> module   "<id><TAB><text>"
 * The text has no tabs or line breaks; the module replaces them with
 * spaces.  An answer with another id is the late answer to a request that
 * timed out, and is skipped.
 *
 * Other languages go to zyphra-textnorm, dlopened in the module (no helper
 * either); its absence only leaves them unnormalized.
 *
 * The c engine (rn) needs none of this: it runs in the module, and a text
 * it cannot handle comes back NULL and passes through unnormalized.
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "tts-norm.h"
#include "user-stress.h"

#include <dlfcn.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#ifdef HAVE_RN
#include "rn.h"
#endif

#ifndef TTS_NORM_HELPER
#define TTS_NORM_HELPER "/usr/libexec/speech-dispatcher-modules/tts-normalize"
#endif
#ifndef TTS_NORM_ZT_LIB
#define TTS_NORM_ZT_LIB "libzyphra_textnorm.so.0"
#endif
#ifndef TTS_NORM_NORMNORM
#define TTS_NORM_NORMNORM "/usr/lib/speech-dispatcher-modules/normnorm-filter"
#endif
#ifndef TTS_NORM_DATA
#define TTS_NORM_DATA "/usr/share/speech-dispatcher-modules/textnorm"
#endif

/* after a second failure in a row, a helper that did not start, ... */
#define RETRY_AFTER_US (60 * G_TIME_SPAN_SECOND)
/* after ERROR from the helper (ru_normalizr missing or broken): each try
 * costs a Python start and seconds of CPU */
#define RETRY_BROKEN_US (10 * 60 * G_TIME_SPAN_SECOND)
#define MAX_TEXT 16384          /* bytes per request; longer passes through */
/* the answer may take timeout_ms plus this per byte (ru_normalizr does
 * ~100 bytes/ms; a long sentence must not look like a hung helper) */
#define US_PER_BYTE 100

struct TtsNorm
{
  TtsNormConfig cfg;
  gboolean active;              /* connecting or connected */
  int fd;                       /* -1 until connected */
  gboolean spawned;             /* we started the helper for this connection */
  gboolean ready;
  gint64 started;               /* monotonic, when we began to connect */
  gint64 retry_after;           /* monotonic; 0: may start */
  guint64 next_id;
  GString *in;                  /* bytes read, not yet a whole line */
  TtsNormCancel cancel;
  gchar *sock;                  /* the helper's socket */
  guint requests, timeouts;     /* for the log: how often the text went unnormalized */
  guint strikes;                /* requests failed in a row */
  int c_state;                  /* the c engine: 0 not tried yet, 1 in use, -1 not available */
};

void
tts_norm_set_cancel (TtsNorm *n, TtsNormCancel cancel)
{
  if (n != NULL)
    n->cancel = cancel;
}

void
tts_norm_config_init (TtsNormConfig *c)
{
  c->enabled = TRUE;
  c->engine = TTS_NORM_ENGINE_C;
  c->latin = TRUE;
  c->read_doi = FALSE;
  c->prolog = g_strdup ("swipl");
  c->command = g_strdup ("");
  c->data = g_strdup (TTS_NORM_DATA);
  c->python = g_strdup ("python3");
  c->helper = g_strdup (TTS_NORM_HELPER);
  c->zt_lib = g_strdup (TTS_NORM_ZT_LIB);
  c->timeout_ms = 1500;
  c->start_ms = 8000;
  c->idle_s = 60;
}

void
tts_norm_config_clear (TtsNormConfig *c)
{
  g_clear_pointer (&c->python, g_free);
  g_clear_pointer (&c->prolog, g_free);
  g_clear_pointer (&c->command, g_free);
  g_clear_pointer (&c->helper, g_free);
  g_clear_pointer (&c->data, g_free);
  g_clear_pointer (&c->zt_lib, g_free);
}

static gboolean
parse_bool (const gchar *v)
{
  return g_ascii_strcasecmp (v, "1") == 0 || g_ascii_strcasecmp (v, "yes") == 0
         || g_ascii_strcasecmp (v, "true") == 0 || g_ascii_strcasecmp (v, "on") == 0;
}

/* engines are named after the normalizer, not its language: rn (the C port of
 * ru-normalizr, default), ru_normalizr (the Python original), ru_tn_prolog,
 * normnorm, command. The first names (c, python, prolog) still work. */
static int
parse_engine (const gchar *value)
{
  gchar *v = g_ascii_strdown (value, -1);
  int e = TTS_NORM_ENGINE_C;

  g_strdelimit (v, "-", '_');
  if (strcmp (v, "ru_normalizr") == 0 || strcmp (v, "python") == 0 || strcmp (v, "python_rn") == 0)
    e = TTS_NORM_ENGINE_PYTHON;
  else if (strcmp (v, "ru_tn_prolog") == 0 || strcmp (v, "prolog") == 0)
    e = TTS_NORM_ENGINE_PROLOG;
  else if (strcmp (v, "normnorm") == 0)
    e = TTS_NORM_ENGINE_NORMNORM;
  else if (strcmp (v, "command") == 0)
    e = TTS_NORM_ENGINE_COMMAND;
  g_free (v);
  return e;
}

gboolean
tts_norm_config_parse (TtsNormConfig *c, const gchar *key, const gchar *value)
{
  if (g_ascii_strcasecmp (key, "TextNormalization") == 0)
    c->enabled = parse_bool (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationEngine") == 0)
    c->engine = parse_engine (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationLatin") == 0)
    c->latin = parse_bool (value);
  else if (!g_ascii_strcasecmp (key, "TextNormalizationReadDOI"))
    c->read_doi = parse_bool (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationProlog") == 0 && *value != '\0')
    g_free (c->prolog), c->prolog = g_strdup (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationCommand") == 0)
    g_free (c->command), c->command = g_strdup (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationData") == 0 && *value != '\0')
    g_free (c->data), c->data = g_strdup (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationPython") == 0 && *value != '\0')
    g_free (c->python), c->python = g_strdup (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationHelper") == 0 && *value != '\0')
    g_free (c->helper), c->helper = g_strdup (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationLibrary") == 0)
    g_free (c->zt_lib), c->zt_lib = g_strdup (value);
  else if (g_ascii_strcasecmp (key, "TextNormalizationTimeout") == 0)
    c->timeout_ms = CLAMP (atoi (value), 50, 60000);
  else if (g_ascii_strcasecmp (key, "TextNormalizationStartTimeout") == 0)
    c->start_ms = CLAMP (atoi (value), 100, 120000);
  else if (g_ascii_strcasecmp (key, "TextNormalizationIdleTimeout") == 0)
    c->idle_s = CLAMP (atoi (value), 1, 86400);
  else
    return FALSE;
  return TRUE;
}

TtsNorm *
tts_norm_new (const TtsNormConfig *c)
{
  TtsNorm *n;

  if (c == NULL || !c->enabled)
    return NULL;
  n = g_new0 (TtsNorm, 1);
  n->cfg = *c;
  n->cfg.python = g_strdup (c->python);
  n->cfg.prolog = g_strdup (c->prolog);
  n->cfg.command = g_strdup (c->command);
  n->cfg.helper = g_strdup (c->helper);
  n->cfg.data = g_strdup (c->data);
  n->cfg.zt_lib = g_strdup (c->zt_lib);
  n->fd = -1;
  n->in = g_string_new (NULL);
  {
    /* modules configured with another helper get their own */
    /* the python helper's socket stays as it was; a filter engine has its own */
    gchar *key = c->engine == TTS_NORM_ENGINE_PROLOG
                 ? g_strconcat (c->python, "\n", c->helper, "\nprolog\n", c->prolog, "\n", c->data, NULL)
                 : c->engine == TTS_NORM_ENGINE_NORMNORM
                 ? g_strconcat (c->python, "\n", c->helper, "\nnormnorm\n", c->command, NULL)
                 : c->engine == TTS_NORM_ENGINE_COMMAND
                 ? g_strconcat (c->python, "\n", c->helper, "\ncommand\n", c->command, NULL)
                 : g_strconcat (c->python, "\n", c->helper, NULL);
    gchar *hash = g_compute_checksum_for_string (G_CHECKSUM_SHA256, key, -1);
    hash[12] = '\0';
    n->sock = g_strdup_printf ("%s/tts-normalize-%s.sock", g_get_user_runtime_dir (), hash);
    g_free (hash);
    g_free (key);
  }
  return n;
}

void
tts_norm_free (TtsNorm *n)
{
  if (n == NULL)
    return;
  tts_norm_stop (n);
  tts_norm_config_clear (&n->cfg);
  g_string_free (n->in, TRUE);
  g_free (n->sock);
  g_free (n);
}

void
tts_norm_stop (TtsNorm *n)
{
  if (n == NULL || !n->active)
    return;
  /* the helper stays for the other modules and exits when idle */
  if (n->fd >= 0)
    close (n->fd);
  n->fd = -1;
  n->active = FALSE;
  n->ready = FALSE;
  g_string_truncate (n->in, 0);
}



/* Let go of the helper.  A first failure (a late answer, a helper that
 * went away) only costs this text: the next one tries again.  A second
 * one in a row, or a helper that cannot start (PAUSE_US), and the text
 * goes unnormalized for a while. */
static void
fail_for (TtsNorm *n, const gchar *why, gint64 pause_us)
{
  n->timeouts++;
  n->strikes++;
  tts_norm_stop (n);
  if (pause_us == 0 && n->strikes >= 2)
    pause_us = RETRY_AFTER_US;
  if (pause_us == 0)
    g_printerr ("tts-norm: %s; this text goes unnormalized (failure %u; %u requests so far)\n",
                why, n->timeouts, n->requests);
  else
    g_printerr ("tts-norm: %s; text goes to the engine unnormalized for %d s"
                " (failure %u; %u requests so far)\n",
                why, (int) (pause_us / G_TIME_SPAN_SECOND), n->timeouts, n->requests);
  if (pause_us != 0)
    n->retry_after = g_get_monotonic_time () + pause_us;
}

static void
fail (TtsNorm *n, const gchar *why)
{
  fail_for (n, why, RETRY_AFTER_US);
}

static void
fail_once (TtsNorm *n, const gchar *why)
{
  fail_for (n, why, 0);
}

static int
connect_helper (TtsNorm *n)
{
  struct sockaddr_un addr = { 0 };
  int fd;

  addr.sun_family = AF_UNIX;
  if (g_strlcpy (addr.sun_path, n->sock, sizeof (addr.sun_path)) >= sizeof (addr.sun_path))
    return -1;
  fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    return -1;
  if (connect (fd, (struct sockaddr *) &addr, sizeof (addr)) != 0)
    {
      close (fd);
      return -1;
    }
  return fd;
}



/* starts the helper, detached: it outlives this module and serves the others */
/* the program of the filter engines: NULL for python (the helper's own);
 * an error message in *why when it cannot be built */
static gchar **
filter_argv (TtsNorm *n, gchar **why)
{
  *why = NULL;
  if (n->cfg.engine == TTS_NORM_ENGINE_PROLOG)
    {
      gchar *script = g_build_filename (n->cfg.data, "prolog", "filter.pl", NULL);
      gchar **v;

      if (!g_file_test (script, G_FILE_TEST_EXISTS))
        {
          *why = g_strdup_printf ("no %s (package speech-dispatcher-text-normalizer-prolog)", script);
          g_free (script);
          return NULL;
        }
      v = g_new0 (gchar *, 3);
      v[0] = g_strdup (n->cfg.prolog);
      v[1] = script;
      return v;
    }
  if (n->cfg.engine == TTS_NORM_ENGINE_NORMNORM)
    {
      /* NormNorm's own filter program; TextNormalizationCommand overrides the path */
      const gchar *prog = *n->cfg.command != '\0' ? n->cfg.command : TTS_NORM_NORMNORM;
      gchar **v;

      if (!g_file_test (prog, G_FILE_TEST_IS_EXECUTABLE))
        {
          *why = g_strdup_printf ("no %s (package speech-dispatcher-text-normalizer-normnorm)", prog);
          return NULL;
        }
      v = g_new0 (gchar *, 2);
      v[0] = g_strdup (prog);
      return v;
    }
  if (n->cfg.engine == TTS_NORM_ENGINE_COMMAND)
    {
      gchar **v = NULL;
      GError *error = NULL;

      if (*n->cfg.command == '\0')
        *why = g_strdup ("TextNormalizationCommand is empty");
      else if (!g_shell_parse_argv (n->cfg.command, NULL, &v, &error))
        {
          *why = g_strdup_printf ("TextNormalizationCommand: %s", error->message);
          g_error_free (error);
        }
      return v;
    }
  return NULL;
}

/* starts the helper, detached: it outlives this module and serves the others */
static gboolean
spawn_helper (TtsNorm *n)
{
  GError *error = NULL;
  gchar idle[16];
  gchar *why = NULL;
  gchar **filter = filter_argv (n, &why);
  GPtrArray *argv = g_ptr_array_new ();
  gboolean ok;

  if (why != NULL)
    {
      /* a filter engine that cannot be built: the text goes unnormalized */
      n->retry_after = g_get_monotonic_time () + RETRY_BROKEN_US;
      g_printerr ("tts-norm: %s; text goes to the engine unnormalized\n", why);
      g_free (why);
      g_ptr_array_free (argv, TRUE);
      return FALSE;
    }
  g_snprintf (idle, sizeof (idle), "%d", n->cfg.idle_s);
  g_ptr_array_add (argv, n->cfg.python);
  g_ptr_array_add (argv, (gchar *) "-I");
  g_ptr_array_add (argv, n->cfg.helper);
  g_ptr_array_add (argv, (gchar *) "--socket");
  g_ptr_array_add (argv, n->sock);
  g_ptr_array_add (argv, (gchar *) "--idle");
  g_ptr_array_add (argv, idle);
  if (filter != NULL)
    {
      g_ptr_array_add (argv, (gchar *) "--filter");
      g_ptr_array_add (argv, (gchar *) "--");
      for (gchar **p = filter; *p != NULL; p++)
        g_ptr_array_add (argv, *p);
    }
  g_ptr_array_add (argv, NULL);
  /* without G_SPAWN_DO_NOT_REAP_CHILD glib forks twice: init reaps it */
  /* not this module's stderr: it serves the other modules too, and what
   * it has to say comes as ERROR over the socket */
  ok = g_spawn_async (NULL, (gchar **) argv->pdata, NULL,
                      G_SPAWN_SEARCH_PATH | G_SPAWN_STDIN_FROM_DEV_NULL
                      | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                      NULL, NULL, NULL, &error);
  g_ptr_array_free (argv, TRUE);
  g_strfreev (filter);
  if (!ok)
    {
      fail (n, error->message);
      g_error_free (error);
      return FALSE;
    }
  return TRUE;
}



#ifdef HAVE_RN
/* R47: espeak-ng's pronunciation of an English word, from the distribution's program (a
 * process of its own: the engines may hold espeak's global state).  Cached; no program, no
 * guessing. */
#define G2P_CACHE 4096

static int
espeak_ipa (const char *word, char *ipa, size_t len)
{
  static GMutex lock;
  static GHashTable *cache;
  static gboolean missing;
  const gchar *hit;
  int r = -1;

  g_mutex_lock (&lock);
  if (cache == NULL)
    cache = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
  hit = g_hash_table_lookup (cache, word);
  if (hit == NULL && !missing)
    {
      const gchar *argv[] = { "espeak-ng", "-q", "--ipa", "-v", "en-us", "--", word, NULL };
      /* a module's own espeak data is of another version */
      gchar **env = g_environ_unsetenv (g_get_environ (), "ESPEAK_DATA_PATH");
      gchar *out = NULL;
      gint status = 0;

      if (!g_spawn_sync (NULL, (gchar **) argv, env, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                         NULL, NULL, &out, NULL, &status, NULL))
        missing = TRUE;
      else if (g_spawn_check_wait_status (status, NULL))
        {
          if (g_hash_table_size (cache) >= G2P_CACHE)
            g_hash_table_remove_all (cache);
          g_hash_table_insert (cache, g_strdup (word), g_strdup (g_strstrip (out)));
          hit = g_hash_table_lookup (cache, word);
        }
      g_free (out);
      g_strfreev (env);
    }
  if (hit != NULL && strlen (hit) < len)
    {
      strcpy (ipa, hit);
      r = 0;
    }
  g_mutex_unlock (&lock);
  return r;
}
#endif

#ifdef HAVE_RN
static unsigned long long
rn_fixes_for (const TtsNorm *n)
{
  return n->cfg.read_doi ? RN_FIXES_ALL & ~RN_FIX_DOI_SKIP : RN_FIXES_ALL;
}
#endif

/* the c engine: loads rn once per process (all TtsNorm share it); FALSE
 * leaves the python engine */

static gboolean
c_start (TtsNorm *n)
{
#ifdef HAVE_RN
  static GMutex lock;
  static int opened;            /* 0 not tried, 1 open, -1 failed (for the data it was given) */
  static gchar *opened_data;

  if (n->c_state != 0)
    return n->c_state > 0;
  n->c_state = -1;
  if (n->cfg.engine != TTS_NORM_ENGINE_C)
    return FALSE;
  g_mutex_lock (&lock);
  if (opened == 0 || (opened < 0 && g_strcmp0 (opened_data, n->cfg.data) != 0))
    {
      gchar *morph = g_build_filename (n->cfg.data, "cmorphy3-ru.bin", NULL);
      gchar *ipa = g_build_filename (n->cfg.data, "en-ipa.tsv", NULL);
      char err[512];

      if (!g_file_test (morph, G_FILE_TEST_EXISTS) || !g_file_test (ipa, G_FILE_TEST_EXISTS))
        {
          g_printerr ("tts-norm: no rn data in %s; using ru_normalizr (python)\n", n->cfg.data);
          opened = -1;
        }
      else if (rn_set_g2p (espeak_ipa),
               rn_open (morph, ipa, rn_fixes_for (n), RN_N2W_FIXES_ALL, err, sizeof err) < 0)
        {
          g_printerr ("tts-norm: rn: %s; using ru_normalizr (python)\n", err);
          opened = -1;
        }
      else
        opened = 1;
      g_free (opened_data);
      opened_data = g_strdup (n->cfg.data);
      g_free (morph);
      g_free (ipa);
    }
  if (opened > 0)
    n->c_state = 1;
  g_mutex_unlock (&lock);
  return n->c_state > 0;
#else
  n->c_state = -1;
  return FALSE;
#endif
}

void
tts_norm_start (TtsNorm *n)
{
  if (n == NULL || n->active || c_start (n))
    return;
  if (n->retry_after != 0 && g_get_monotonic_time () < n->retry_after)
    return;
  n->retry_after = 0;
  if (!g_file_test (n->cfg.helper, G_FILE_TEST_EXISTS))
    {
      n->retry_after = g_get_monotonic_time () + RETRY_AFTER_US;
      return;
    }
  if (strlen (n->sock) >= sizeof (((struct sockaddr_un *) 0)->sun_path))
    {
      fail (n, "the path of $XDG_RUNTIME_DIR is too long for a socket");
      return;
    }
  n->fd = connect_helper (n);
  n->spawned = FALSE;
  if (n->fd < 0)
    {
      if (!spawn_helper (n))
        return;
      n->spawned = TRUE;
    }
  n->active = TRUE;
  n->ready = FALSE;
  n->started = g_get_monotonic_time ();
  g_string_truncate (n->in, 0);
}



/* until the helper we started listens; FALSE at the deadline or when the
 * message is stopped (*cancelled) */
static gboolean
wait_connected (TtsNorm *n, gint64 deadline, gboolean *cancelled)
{
  *cancelled = FALSE;
  while (n->fd < 0)
    {
      n->fd = connect_helper (n);
      if (n->fd >= 0)
        break;
      if (g_get_monotonic_time () >= deadline)
        return FALSE;
      if (n->cancel != NULL && n->cancel ())
        {
          *cancelled = TRUE;
          return FALSE;
        }
      g_usleep (50000);
    }
  return TRUE;
}



/* One line without the "\n", or NULL at the deadline, when the message
 * is stopped (*cancelled) or when the helper is gone (*gone). */
static gchar *
read_line (TtsNorm *n, gint64 deadline, gboolean *gone, gboolean *cancelled)
{
  *gone = FALSE;
  *cancelled = FALSE;
  for (;;)
    {
      gchar *nl = memchr (n->in->str, '\n', n->in->len);
      if (nl != NULL)
        {
          gchar *line = g_strndup (n->in->str, nl - n->in->str);
          g_string_erase (n->in, 0, nl - n->in->str + 1);
          return line;
        }
      if (n->in->len > 4 * MAX_TEXT)
        {
          *gone = TRUE;         /* no line end in sight: not our helper */
          return NULL;
        }

      gint64 left = deadline - g_get_monotonic_time ();
      if (left <= 0)
        return NULL;
      struct pollfd p = { n->fd, POLLIN, 0 };
      int r = poll (&p, 1, (int) MIN ((left + 999) / 1000, 100));
      if (r < 0 && errno == EINTR)
        continue;
      if (r == 0)
        {
          if (n->cancel != NULL && n->cancel ())
            {
              *cancelled = TRUE;
              return NULL;
            }
          continue;
        }
      if (r < 0)
        {
          *gone = TRUE;
          return NULL;
        }
      gchar buf[8192];
      ssize_t got = recv (n->fd, buf, sizeof buf, MSG_DONTWAIT);
      if (got < 0 && (errno == EAGAIN || errno == EINTR))
        continue;
      if (got <= 0)
        {
          *gone = TRUE;
          return NULL;
        }
      g_string_append_len (n->in, buf, got);
    }
}

typedef enum { WAIT_OK, WAIT_FAILED, WAIT_GONE } WaitResult;

/* waits for READY up to the start timeout; a stopped message leaves the
 * helper loading for the next one.  WAIT_GONE: a helper we did not start
 * went away as we connected (it was exiting, idle or updated). */
static WaitResult
wait_ready (TtsNorm *n)
{
  gint64 deadline = n->started + (gint64) n->cfg.start_ms * 1000;
  gboolean gone, cancelled;

  if (!wait_connected (n, deadline, &cancelled))
    {
      if (!cancelled)
        fail (n, "the normalizer helper did not start in time");
      return WAIT_FAILED;
    }
  while (!n->ready)
    {
      gchar *line = read_line (n, deadline, &gone, &cancelled);
      if (line == NULL)
        {
          if (gone && !n->spawned)
            {
              tts_norm_stop (n);
              return WAIT_GONE;
            }
          if (gone)
            fail (n, "the normalizer helper exited while loading");
          else if (!cancelled)
            fail (n, "the normalizer helper did not load in time");
          return WAIT_FAILED;
        }
      if (g_str_equal (line, "READY"))
        n->ready = TRUE;
      else if (g_str_has_prefix (line, "ERROR\t"))
        {
          gchar *why = g_strdup_printf ("normalizer: %s", line + 6);
          fail_for (n, why, RETRY_BROKEN_US);
          g_free (why);
          g_free (line);
          return WAIT_FAILED;
        }
      g_free (line);
    }
  return WAIT_OK;
}

static gchar *clean_text (const gchar *text);

static gboolean
is_russian (const gchar *lang)
{
  return lang != NULL && g_ascii_strncasecmp (lang, "ru", 2) == 0
         && (lang[2] == '\0' || lang[2] == '-' || lang[2] == '_');
}



/* zyphra-textnorm, for the languages other than Russian: one normalizer
 * per process, loaded on first use.  The library is thread-safe and its
 * memo is bounded (1024 texts). */
typedef struct zyphra_textnorm ZtNorm;
static struct
{
  GMutex lock;
  int state;                    /* 0 not tried, 1 loaded, -1 failed */
  gchar *path;                  /* the library it was tried with */
  ZtNorm *tn;
  char *(*normalize) (const ZtNorm *, const char *, size_t, const char *, size_t);
  int (*supported) (const char *, size_t);
  void (*free) (char *);
} zt;

static gboolean
zt_load (const gchar *path)
{
  gboolean ok;

  if (path == NULL || *path == '\0' || g_ascii_strcasecmp (path, "none") == 0
      || g_ascii_strcasecmp (path, "no") == 0)
    return FALSE;
  g_mutex_lock (&zt.lock);
  if (zt.state == 0 || (zt.state < 0 && g_strcmp0 (zt.path, path) != 0))
    {
      /* the first library stays: a module has one normalizer */
      void *h = dlopen (path, RTLD_NOW | RTLD_LOCAL);
      ZtNorm *(*new_) (const char *, size_t) = NULL;

      zt.state = -1;
      g_free (zt.path);
      zt.path = g_strdup (path);
      if (h == NULL)
        g_printerr ("tts-norm: %s; other languages than Russian go unnormalized\n", dlerror ());
      else
        {
          new_ = (ZtNorm *(*) (const char *, size_t)) dlsym (h, "zyphra_textnorm_new");
          zt.normalize = (char *(*) (const ZtNorm *, const char *, size_t, const char *, size_t))
                         dlsym (h, "zyphra_textnorm_normalize");
          zt.supported = (int (*) (const char *, size_t)) dlsym (h, "zyphra_textnorm_supported");
          zt.free = (void (*) (char *)) dlsym (h, "zyphra_textnorm_free");
          if (new_ != NULL && zt.normalize != NULL && zt.supported != NULL && zt.free != NULL)
            zt.tn = new_ (NULL, 0);
          if (zt.tn != NULL)
            zt.state = 1;
          else
            {
              g_printerr ("tts-norm: %s is not zyphra-textnorm; other languages than Russian"
                          " go unnormalized\n", path);
              dlclose (h);
            }
        }
    }
  ok = zt.state > 0;
  g_mutex_unlock (&zt.lock);
  return ok;
}

/* the voice's language as zyphra-textnorm names it ("de-AT" -> "de"), or
 * FALSE when it has no grammar for it */
static gboolean
zt_language (const gchar *lang, gchar out[8])
{
  static const struct { const char *from, *to; } alias[] = {
    { "no", "nb" }, { "nn", "nb" }, { "nob", "nb" }, { "fil", "tl" },
    { "cmn", "zh" }, { "iw", "he" }, { "in", "id" },
  };
  gsize len;

  if (lang == NULL)
    return FALSE;
  len = strcspn (lang, "-_.@");
  if (len < 2 || len > 3)
    return FALSE;
  for (gsize i = 0; i < len; i++)
    out[i] = g_ascii_tolower (lang[i]);
  out[len] = '\0';
  for (gsize i = 0; i < G_N_ELEMENTS (alias); i++)
    if (strcmp (out, alias[i].from) == 0)
      g_strlcpy (out, alias[i].to, 8);
  return zt.supported (out, strlen (out)) != 0;
}

typedef enum { BACKEND_NONE, BACKEND_RU, BACKEND_ZT } Backend;

static Backend
backend_for (TtsNorm *n, const gchar *lang, gchar zt_lang[8])
{
  if (is_russian (lang))
    return BACKEND_RU;
  if (lang == NULL || !zt_load (n->cfg.zt_lib))
    return BACKEND_NONE;
  return zt_language (lang, zt_lang) ? BACKEND_ZT : BACKEND_NONE;
}

/* speech-dispatcher's "decimal point"/"decimal comma" symbols put a space
 * in front of the separator ("3.5" arrives as "3 .5", "5,32" as "5 ,32");
 * the Russian normalizer copes, zyphra-textnorm reads "$5 .32" as "five
 * dollars point three two".  Joins "<digit> <.|,><digit>" again, in place. */
static void
join_decimals (gchar *s)
{
  gchar *w = s;

  for (const gchar *r = s; *r != '\0'; r++)
    {
      if (*r == ' ' && w > s && g_ascii_isdigit (w[-1])
          && (r[1] == '.' || r[1] == ',') && g_ascii_isdigit (r[2]))
        continue;
      *w++ = *r;
    }
  *w = '\0';
}

static gchar *
zt_normalize (TtsNorm *n, const gchar *text, const gchar *zt_lang)
{
  gchar *clean = clean_text (text);
  char *out;
  gchar *res;

  join_decimals (clean);
  n->requests++;
  out = zt.normalize (zt.tn, clean, strlen (clean), zt_lang, strlen (zt_lang));
  if (out == NULL || !g_utf8_validate (out, -1, NULL)
      || (*out == '\0' && *g_strstrip (clean) != '\0'))
    {
      /* lost text is worse than unnormalized text */
      n->timeouts++;
      g_printerr ("tts-norm: zyphra-textnorm could not normalize a text; it goes unnormalized"
                  " (failure %u; %u requests so far)\n", n->timeouts, n->requests);
      zt.free (out);
      g_free (clean);
      return g_strdup (text);
    }
  g_free (clean);
  for (char *p = out; *p != '\0'; p++)
    if (*p == '\t' || *p == '\r' || *p == '\n')
      *p = ' ';
  res = g_strdup (out);
  zt.free (out);
  return res;
}

/* the text as one request line: valid UTF-8, no control characters */
static gchar *
clean_text (const gchar *text)
{
  gchar *s = g_utf8_make_valid (text, -1);

  for (gchar *p = s; *p != '\0'; p++)
    if ((guchar) *p < 0x20 || *p == 0x7f)
      *p = ' ';
  return s;
}

static gboolean
send_all (int fd, const gchar *buf, gsize len)
{
  while (len > 0)
    {
      ssize_t w = send (fd, buf, len, MSG_NOSIGNAL);
      if (w < 0 && errno == EINTR)
        continue;
      if (w <= 0)
        return FALSE;
      buf += w;
      len -= w;
    }
  return TRUE;
}

/* the normalized text, or NULL: *gone when the helper went away (the
 * caller may try once more), else the failure is dealt with here */
static gchar *
ask (TtsNorm *n, const gchar *text, const gchar *lang, gboolean *gone_out)
{
  gchar *clean = clean_text (text);
  guint64 id = ++n->next_id;
  gchar *req = g_strdup_printf ("%" G_GUINT64_FORMAT "\t%s\t%s\n", id, lang, clean);
  gchar *prefix = g_strdup_printf ("%" G_GUINT64_FORMAT "\t", id);
  gint64 deadline = g_get_monotonic_time () + (gint64) n->cfg.timeout_ms * 1000
                    + (gint64) strlen (clean) * US_PER_BYTE;
  gchar *result = NULL;
  gboolean gone = FALSE, cancelled = FALSE;

  n->requests++;
  if (!send_all (n->fd, req, strlen (req)))
    gone = TRUE;
  while (!gone && !cancelled && result == NULL)
    {
      gchar *line = read_line (n, deadline, &gone, &cancelled);
      if (line == NULL)
        break;
      if (g_str_has_prefix (line, prefix))
        result = g_strdup (line + strlen (prefix));
      g_free (line);
    }
  /* a stopped message: the late answer is skipped by its id */
  *gone_out = gone && !cancelled;
  if (result == NULL)
    {
      if (!cancelled && !gone)
        fail_once (n, "the normalizer did not answer in time");
    }
  else if (!g_utf8_validate (result, -1, NULL)
           || (*result == '\0' && *g_strstrip (clean) != '\0'))
    {
      /* lost text is worse than unnormalized text */
      g_free (result);
      result = NULL;
    }
  g_free (prefix);
  g_free (req);
  g_free (clean);
  return result;
}

static gchar *
norm_engine (TtsNorm *n, const gchar *text, Backend b, const gchar *zt_lang)
{
  gchar *out = NULL;

  if (n == NULL || text == NULL || b == BACKEND_NONE || strlen (text) > MAX_TEXT)
    return g_strdup (text);
  for (const gchar *p = text; ; p++)
    {
      if (*p == '\0')
        return g_strdup (text);       /* blank */
      if (!g_ascii_isspace (*p))
        break;
    }
  if (b == BACKEND_ZT)
    return zt_normalize (n, text, zt_lang);
#ifdef HAVE_RN
  if (c_start (n))
    {
      gchar *clean = clean_text (text);

      n->requests++;
      out = rn_normalize (clean, strlen (clean));
      if (out != NULL && *out == '\0' && *g_strstrip (clean) != '\0')
        g_clear_pointer (&out, free);   /* lost text is worse than unnormalized text */
      g_free (clean);
      if (out == NULL)
        {
          n->timeouts++;
          g_printerr ("tts-norm: rn could not normalize a text; it goes unnormalized"
                      " (failure %u; %u requests so far)\n", n->timeouts, n->requests);
          return g_strdup (text);
        }
      for (char *p = out; *p != '\0'; p++)
        if (*p == '\t' || *p == '\r' || *p == '\n')
          *p = ' ';
      {
        gchar *res = g_strdup (out);    /* g_free-able for the caller */
        free (out);
        return res;
      }
    }
#endif
  /* a helper that went away (crashed, exiting when idle, updated) is
   * started again at once, once */
  for (int attempt = 0; attempt < 2 && out == NULL; attempt++)
    {
      gboolean gone = FALSE;
      WaitResult r;

      tts_norm_start (n);
      if (!n->active)
        break;
      r = wait_ready (n);
      if (r == WAIT_GONE && attempt == 0)
        continue;
      if (r != WAIT_OK)
        {
          if (r == WAIT_GONE)
            fail_once (n, "the normalizer helper went away twice");
          break;
        }
      out = ask (n, text, "ru", &gone);
      if (out != NULL)
        n->strikes = 0;
      if (!gone)
        break;
      if (attempt == 0)
        tts_norm_stop (n);
      else
        fail_once (n, "the normalizer helper exited");
    }
  return out != NULL ? out : g_strdup (text);
}

/* The common Latin stage: after a Russian normalizer other than rn (which has
 * latinization of its own), Latin words left in the text are read by rn's.
 * Takes text, returns it or its replacement. */
static gchar *
latin_stage (TtsNorm *n, gchar *text)
{
#ifdef HAVE_RN
  static GMutex lock;
  static gboolean failed;
  const gchar *p = text;
  gboolean open;
  char *out;

  if (!n->cfg.latin || n->c_state > 0 || strlen (text) > MAX_TEXT)
    return text;
  while (*p != '\0' && !g_ascii_isalpha (*p))
    p++;
  if (*p == '\0')
    return text;
  g_mutex_lock (&lock);
  open = rn_is_open ();
  if (!open && !failed)
    {
      gchar *morph = g_build_filename (n->cfg.data, "cmorphy3-ru.bin", NULL);
      gchar *ipa = g_build_filename (n->cfg.data, "en-ipa.tsv", NULL);
      char err[512];

      rn_set_g2p (espeak_ipa);
      open = rn_open (morph, ipa, rn_fixes_for (n), RN_N2W_FIXES_ALL, err, sizeof err) == 0;
      if (!open)
        {
          g_printerr ("tts-norm: Latin words stay as they are: %s\n", err);
          failed = TRUE;
        }
      g_free (morph);
      g_free (ipa);
    }
  g_mutex_unlock (&lock);
  if (!open)
    return text;
  out = rn_latinize (text, strlen (text));
  if (out != NULL && *out != '\0')
    {
      g_free (text);
      text = g_strdup (out);
    }
  free (out);
#endif
  return text;
}

static gchar *
norm_plain (TtsNorm *n, const gchar *text, Backend b, const gchar *zt_lang)
{
  gchar *out = norm_engine (n, text, b, zt_lang);

  return b == BACKEND_RU ? latin_stage (n, out) : out;
}

gchar *
tts_norm_text (TtsNorm *n, const gchar *text, const gchar *lang)
{
  gchar *plain, *norm, *out;
  gchar zt_lang[8] = "";
  UserStress *u;
  Backend b;

  if (n == NULL || text == NULL || strlen (text) > MAX_TEXT)
    return g_strdup (text);
  b = backend_for (n, lang, zt_lang);
  if (b == BACKEND_NONE)
    return g_strdup (text);
  /* the user's stress marks break the normalizer's words: out and back */
  u = user_stress_take (text, &plain);
  if (u == NULL)
    return norm_plain (n, text, b, zt_lang);
  norm = norm_plain (n, plain, b, zt_lang);
  out = user_stress_put (u, norm);
  g_free (norm);
  g_free (plain);
  user_stress_free (u);
  return out;
}

gboolean
tts_norm_message (TtsNorm *n, gchar **text, const gchar *lang)
{
  gchar *norm;
  gchar zt_lang[8];

  if (n == NULL || backend_for (n, lang, zt_lang) == BACKEND_NONE)
    return TRUE;                /* nothing to do per sentence either */
  if (strlen (*text) > TTS_NORM_WHOLE_MAX)
    return FALSE;
  norm = tts_norm_text (n, *text, lang);
  g_free (*text);
  *text = norm;
  return TRUE;
}
