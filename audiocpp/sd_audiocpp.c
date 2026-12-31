/*
 * sd_audiocpp - speech-dispatcher output module for the TTS models of
 * audio.cpp (ggml: CPU, Vulkan and the other ggml back ends)
 *
 * The models are the directories in AudiocppModelsDir (and
 * ~/.local/share/audiocpp-tts) with a file audiocpp.ini that tells what the
 * model is and which voices it has:
 *
 *   [model]
 *   family=pocket_tts                  audio.cpp's family of the model
 *   file=shtorm-ru-fast-q8_0.gguf      the model, relative to the directory
 *   name=pocket                        first part of the voice names
 *                                      (default: the family without "_tts")
 *   language=ru                        language of the voices
 *   text-language=                     passed with the text; default none
 *   languages=en;ru                    the model speaks all of them: every
 *                                      voice is listed once per language,
 *                                      which is passed with the text
 *                                      (Supertonic)
 *   pitch=true                         the model takes the option "pitch",
 *                                      0.75 to 1.25 (Silero)
 *   speed=false                        the model takes no "speed" option:
 *                                      the audio is sped up instead
 *   warmup=Привет.                     the text of the first run (load)
 *   phonemizer=kokoro                  the module turns the text into
 *                                      Kokoro's phonemes itself (the front
 *                                      end of sd_kokoro: Russian with stress
 *                                      marks, misaki's English) and passes
 *                                      them as the option "phonemes"
 *   phonemizer=teratts                 TeraTTS's text front end (language
 *                                      tags, numbers spelt out, Russian
 *                                      stress marks from the dictionaries)
 *                                      with config/unicode_indexer.json;
 *                                      the model gets the text as is
 *                                      (request option raw_text)
 *   model-spec=model_spec.json         audio.cpp's model spec for a model
 *                                      of a known family with other voices
 *                                      or vocabulary (TeraTTS: supertonic)
 *   speed-base=1.05                    the model's own speed: the request
 *                                      option "speed" is this times the rate
 *   stress=plus                        the model reads Russian stress marks:
 *                                      the text gets them from the stress
 *                                      dictionaries (TextStress), "+" before
 *                                      the vowel ("plus") or U+0301 after it
 *                                      ("acute"); default none, only ё
 *                                      (tiny-voca-ru: plus; Piper and Kokoro: acute)
 *
 *   [load-options]       key=value     audiocpp's --load-option
 *   [session-options]    key=value     --session-option
 *   [request-options]    key=value     options of every request
 *
 *   [voice sup1]                       the voice pocket-ru-sup1
 *   gender=female
 *   reference=voices/sup1.wav          a speaker reference (16-bit or
 *                                      float WAV), for cloning families
 *   voice-id=                          or a voice the model has itself
 *   speaker=                           a speaker of a multi-speaker voice
 *   gain=14                            dB added to a quiet voice (-30..30), its
 *                                      peaks compressed softly; a
 *                                      manifest without it takes it from the
 *                                      package's <AUDIOCPP_MANIFESTS>/<dir>.ini
 *                                      of the same model file
 *                                      (Piper), a name or a number
 *   language=                          another language than the model's
 *   phoneme-language=                  the phonemizer's language (default
 *                                      the voice's: ru, en-US, en-GB, ...)
 *
 * A model without [voice ...] sections has one voice, <name>-<language>.
 * A voice of the user's directory hides a system one of the same name.
 *
 * Models that can stream (Pocket TTS, Supertonic) are run in a streaming
 * session: the audio goes out chunk by chunk, and STOP ends the synthesis
 * between two chunks.  The others are run in one go per piece.
 *
 * AudiocppBackend "vulkan" (the link sd_audiocpp-vulkan-rs and its
 * audiocpp-vulkan-rs.conf) runs the models on the graphics card; the name
 * matches the graphics card variants of the other modules.
 *
 * One model is kept at a time.  The protocol, the threads, the text and the
 * audio are tts-module's.
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <audiocpp.h>

#include "tts-module.h"
#include "tts-stress.h"

/* libaudiocpp phonemizes with espeak-ng, which is one global engine in the
 * process (voice, data, output buffer); our own Kokoro front end uses it too,
 * on the same data directory.  Every call into the library that can phonemize
 * runs under our lock, or the two collide (SIGSEGV in espeak_TextToPhonemes, 2026-11-24 and -25). */
#ifdef AUDIOCPP_KOKORO
#define ESPEAK_BEGIN() espeak_g2p_foreign_begin (!m->kokoro)
#define ESPEAK_END() espeak_g2p_foreign_end ()
#else
#define ESPEAK_BEGIN() ((void) 0)
#define ESPEAK_END() ((void) 0)
#endif

#ifdef AUDIOCPP_KOKORO
#include "espeak-g2p.h"
#include "ru-g2p.h"
#include "ru-stress.h"

/* Kokoro takes at most this many phonemes in one chunk */
#define KOKORO_MAX_PHONEMES 510
#endif

#ifdef AUDIOCPP_TERATTS
#include "tera-text.h"
#include "ru-stress.h"
#endif

#define DBG(...) TTS_DBG (__VA_ARGS__)
#define ERR(...) TTS_ERR (__VA_ARGS__)

#define MANIFEST "audiocpp.ini"

typedef struct
{
  gchar *dir;
  gchar *path;               /* the model file */
  gchar *family;
  gchar *text_language;      /* NULL: none */
  gboolean multilingual;     /* languages=: the voice's goes with the text */
  gchar *warmup;
  gboolean speed;            /* takes the request option "speed" */
  gboolean pitch;            /* takes the request option "pitch" */
  gboolean kokoro;           /* phonemizer=kokoro */
  gboolean tera;             /* phonemizer=teratts */
  gchar *model_spec;         /* NULL: audio.cpp's */
  double speed_base;
  RuStressMark stress;       /* stress=: RU_STRESS_NONE without */
  const char *onset;         /* goes before every text, or NULL */
  gboolean slow_letters;     /* spelled letters are read slower, "и" long */
  gboolean part_ea;          /* "е а" at the start of a text is read apart */
  gboolean hyphen_anti;      /* "antidepressant" goes to the model with a hyphen */
#ifdef AUDIOCPP_TERATTS
  struct TeraText *tera_text;
#endif
  gchar **load_opts;         /* key, value, key, value, ..., NULL */
  gchar **session_opts;
  gchar **request_opts;

  /* set by the loader */
  audiocpp_model *am;
  audiocpp_session *ses;
  gboolean streaming;
  double sec_per_char;       /* of its speech, learned; 0: not yet */
} Model;

typedef struct
{
  gchar *reference;          /* path; NULL: none */
  gchar *voice_id;           /* NULL: none */
  gchar *speaker;            /* NULL: none */
  gchar *phoneme_lang;       /* with phonemizer=kokoro */
  float gain;                /* the audio is multiplied by it */
  gboolean no_onset;         /* this voice goes without the model's onset */
  /* the reference while the model is loaded */
  float *samples;
  gsize frames;
  int rate, channels;
} Voice;

/* configuration */
static gchar *cfg_models_dir = NULL;
static gchar *cfg_backend = NULL;
static int cfg_device = 0;
static int cfg_threads = 0;
static double cfg_prebuffer = 0.7;         /* seconds of streamed audio held back at the start */
#if defined AUDIOCPP_KOKORO || defined AUDIOCPP_TERATTS
static gchar *cfg_dictionary = NULL;       /* the stress dictionaries */
#endif
#ifdef AUDIOCPP_TERATTS
static RuStress *tera_stress = NULL;       /* "+" marks for TeraTTS */
static int tera_stress_state = 0;          /* 1 ready, -1 failed */
#endif
#ifdef AUDIOCPP_KOKORO
static gchar *espeak_guard_lib = NULL;     /* libespeak-guard, when it loads */
static gchar *cfg_kokoro_data = NULL;      /* espeak-ng-data, misaki */
static int kokoro_state = 0;               /* 1 ready, -1 failed */
static RuG2p *ru_g2p = NULL;
#endif

static GPtrArray *models = NULL;           /* Model */
static audiocpp_registry *registry = NULL;



static void
audiocpp_setup (void)
{
  cfg_models_dir = g_strdup ("/usr/share/audiocpp-tts");
  cfg_backend = g_strdup ("cpu");
#ifdef AUDIOCPP_KOKORO
  cfg_kokoro_data = g_strdup ("/usr/share/speech-dispatcher-kokoro");
#endif
#if defined AUDIOCPP_KOKORO || defined AUDIOCPP_TERATTS
  cfg_dictionary = g_strdup (RU_STRESS_DEFAULT_DICTIONARIES);
#endif
}



static gboolean
audiocpp_config (const gchar *key, const gchar *value)
{
  if (g_ascii_strcasecmp (key, "AudiocppModelsDir") == 0)
    g_free (cfg_models_dir), cfg_models_dir = g_strdup (value);
  else if (g_ascii_strcasecmp (key, "AudiocppBackend") == 0)
    g_free (cfg_backend), cfg_backend = g_ascii_strdown (value, -1);
  else if (g_ascii_strcasecmp (key, "AudiocppDevice") == 0)
    cfg_device = MAX (atoi (value), 0);
  else if (g_ascii_strcasecmp (key, "AudiocppThreads") == 0)
    cfg_threads = atoi (value);
  else if (g_ascii_strcasecmp (key, "AudiocppPrebuffer") == 0)
    cfg_prebuffer = CLAMP (g_ascii_strtod (value, NULL), 0.0, 5.0);
#ifdef AUDIOCPP_KOKORO
  else if (g_ascii_strcasecmp (key, "AudiocppKokoroData") == 0)
    g_free (cfg_kokoro_data), cfg_kokoro_data = g_strdup (value);
#endif
#if defined AUDIOCPP_KOKORO || defined AUDIOCPP_TERATTS
  else if (g_ascii_strcasecmp (key, "AudiocppDictionary") == 0)
    g_free (cfg_dictionary), cfg_dictionary = g_strdup (value);
#endif
  else
    return FALSE;
  return TRUE;
}



/* audio.cpp's and ggml's messages: errors always, the rest with Debug */
static void
log_message (audiocpp_log_level level, const char *text, void *user_data)
{
  gchar *line;

  (void) user_data;
  if (text == NULL || (level < AUDIOCPP_LOG_LEVEL_ERROR && !tts_debug))
    return;
  line = g_strchomp (g_strdup (text));
  if (*line != '\0')
    tts_log ("audio.cpp: %s", line);
  g_free (line);
}



/* ------------------------------------------------------------------- WAV */

static guint32
le32 (const guchar *p)
{
  return p[0] | p[1] << 8 | p[2] << 16 | (guint32) p[3] << 24;
}

static guint16
le16 (const guchar *p)
{
  return p[0] | p[1] << 8;
}

/* a 16-bit PCM or 32-bit float WAV, interleaved floats */
static gboolean
read_wav (const gchar *path, float **samples, gsize *frames, int *rate,
          int *channels, GError **error)
{
  guchar *data;
  gsize len, pos = 12;
  int format = 0, bits = 0;
  gboolean ok = FALSE;

  if (!g_file_get_contents (path, (gchar **) &data, &len, error))
    return FALSE;
  if (len < 12 || memcmp (data, "RIFF", 4) != 0 || memcmp (data + 8, "WAVE", 4) != 0)
    goto bad;
  *channels = 0;
  while (pos + 8 <= len)
    {
      guint32 size = le32 (data + pos + 4);
      const guchar *body = data + pos + 8;

      if (size > len - pos - 8)
        size = (guint32) (len - pos - 8);
      if (memcmp (data + pos, "fmt ", 4) == 0 && size >= 16)
        {
          format = le16 (body);
          *channels = le16 (body + 2);
          *rate = (int) le32 (body + 4);
          bits = le16 (body + 14);
          /* WAVE_FORMAT_EXTENSIBLE: the format is the subformat's */
          if (format == 0xFFFE && size >= 26)
            format = le16 (body + 24);
        }
      else if (memcmp (data + pos, "data", 4) == 0 && *channels > 0)
        {
          gsize n;

          if (*channels > 8 || *rate < 4000 || *rate > 384000)
            goto bad;
          if (format == 1 && bits == 16)
            {
              n = size / 2;
              *samples = g_new (float, n);
              for (gsize i = 0; i < n; i++)
                (*samples)[i] = (gint16) le16 (body + 2 * i) / 32768.0f;
            }
          else if (format == 3 && bits == 32)
            {
              n = size / 4;
              *samples = g_new (float, n);
              memcpy (*samples, body, n * 4);
            }
          else
            goto bad;
          *frames = n / *channels;
          ok = *frames > 0;
          if (!ok)
            g_clear_pointer (samples, g_free);
          break;
        }
      pos += 8 + size + (size & 1);
    }

bad:
  if (!ok)
    g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                 "%s: not a 16-bit or float WAV file", path);
  g_free (data);
  return ok;
}



/* ------------------------------------------------------------------ models */

static gboolean
voice_exists (const gchar *name)
{
  GPtrArray *voices = tts_voices ();

  for (guint i = 0; i < voices->len; i++)
    if (strcmp (((TtsVoice *) g_ptr_array_index (voices, i))->name, name) == 0)
      return TRUE;
  return FALSE;
}

/* the keys of a group as key, value, ..., NULL; NULL without the group */
static gchar **
read_options (GKeyFile *kf, const gchar *group)
{
  gchar **keys = g_key_file_get_keys (kf, group, NULL, NULL);
  GPtrArray *kv;

  if (keys == NULL)
    return NULL;
  kv = g_ptr_array_new ();
  for (gchar **k = keys; *k != NULL; k++)
    {
      gchar *v = g_key_file_get_string (kf, group, *k, NULL);
      if (v == NULL)
        continue;
      g_ptr_array_add (kv, g_strdup (*k));
      g_ptr_array_add (kv, v);
    }
  g_ptr_array_add (kv, NULL);
  g_strfreev (keys);
  return (gchar **) g_ptr_array_free (kv, FALSE);
}

static gchar *
key_string (GKeyFile *kf, const gchar *group, const gchar *key)
{
  gchar *v = g_key_file_get_string (kf, group, key, NULL);

  if (v != NULL && *g_strstrip (v) == '\0')
    g_clear_pointer (&v, g_free);
  return v;
}

/* a file named in the manifest: relative to the model's directory */
static gchar *
model_file (const gchar *dir, const gchar *name)
{
  return g_path_is_absolute (name) ? g_strdup (name) : g_build_filename (dir, name, NULL);
}

#ifdef AUDIOCPP_KOKORO
/* starts sd_kokoro's front end for a voice of @lang: espeak-ng once, the
 * stress dictionaries with the first Russian voice */
static gboolean
kokoro_ready (const gchar *dir, const gchar *lang)
{
  GError *error = NULL;

  if (kokoro_state == 0)
    {
      if (espeak_g2p_init (cfg_kokoro_data, &error))
        {
          gchar *misaki = g_build_filename (cfg_kokoro_data, "misaki", NULL);
          kokoro_g2p_set_lexicon_dir (misaki);
          g_free (misaki);
          kokoro_state = 1;
        }
      else
        {
          ERR ("%s: Kokoro's phonemes: %s", dir, error->message);
          g_clear_error (&error);
          kokoro_state = -1;
        }
    }
  if (kokoro_state < 0)
    return FALSE;
  if (strcmp (lang, "ru") == 0)
    {
      if (ru_g2p == NULL)
        /* the stress stage of the module (the dictionaries, the
         * homographs) has marked the text already */
        ru_g2p = ru_g2p_new (cfg_kokoro_data, &error);
      if (ru_g2p == NULL)
        {
          ERR ("%s: Russian phonemes: %s", dir, error->message);
          g_clear_error (&error);
          return FALSE;
        }
      return TRUE;
    }
  if (!kokoro_g2p_speaks (lang))
    {
      ERR ("%s: no Kokoro phonemes for %s", dir, lang);
      return FALSE;
    }
  return TRUE;
}
#endif

/* the package's manifest of the model installed in @dir, NULL: none, or of
 * another model file */
static GKeyFile *
packaged_manifest (const gchar *dir, const gchar *file)
{
#ifdef AUDIOCPP_MANIFESTS
  g_autofree gchar *id = g_path_get_basename (dir);
  g_autofree gchar *name = g_strconcat (id, ".ini", NULL);
  g_autofree gchar *path = g_build_filename (AUDIOCPP_MANIFESTS, name, NULL);
  GKeyFile *kf = g_key_file_new ();

  if (g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, NULL))
    {
      g_autofree gchar *its = key_string (kf, "model", "file");

      if (g_strcmp0 (its, file) == 0)
        return kf;
    }
  g_key_file_free (kf);
#endif
  return NULL;
}

/* gain= of a voice section in dB: the manifest's, else the package's */
static double
voice_gain (GKeyFile *kf, GKeyFile *packaged, const gchar *group)
{
  GKeyFile *from = g_key_file_has_key (kf, group, "gain", NULL) ? kf : packaged;
  double db = from != NULL ? g_key_file_get_double (from, group, "gain", NULL) : 0.0;

  return db >= -30.0 && db <= 30.0 ? db : 0.0;
}

static void
add_voice (Model *m, const gchar *synth, const gchar *lang, const gchar *id,
           const gchar *gender, const gchar *reference, const gchar *voice_id,
           const gchar *phoneme_lang, const gchar *speaker, double gain_db)
{
  gchar *full = id != NULL ? g_strdup_printf ("%s-%s-%s", synth, lang, id)
                           : g_strdup_printf ("%s-%s", synth, lang);
  gchar *name = g_ascii_strdown (full, -1);
  Voice *v;

  g_free (full);
  if (voice_exists (name))
    {
      DBG ("%s: %s is there already", m->dir, name);
      g_free (name);
      return;
    }
  if (reference != NULL && !g_file_test (reference, G_FILE_TEST_IS_REGULAR))
    {
      ERR ("%s: the reference %s of %s is missing", m->dir, reference, name);
      g_free (name);
      return;
    }
  if (phoneme_lang == NULL)
    phoneme_lang = lang;
  if (m->kokoro)
    {
#ifdef AUDIOCPP_KOKORO
      if (!kokoro_ready (m->dir, phoneme_lang))
#endif
        {
          DBG ("%s: %s left out: no phonemizer", m->dir, name);
          g_free (name);
          return;
        }
    }
  v = g_new0 (Voice, 1);
  v->reference = g_strdup (reference);
  v->voice_id = g_strdup (voice_id);
  v->speaker = g_strdup (speaker);
  v->gain = (float) pow (10.0, gain_db / 20.0);
  /* with a comma in front javert often makes a sound, waits a second and starts again */
  v->no_onset = strcmp (m->family, "pocket_tts") == 0 && g_strcmp0 (voice_id, "javert") == 0;
  v->phoneme_lang = m->kokoro ? g_strdup (phoneme_lang) : NULL;
  if (gender != NULL && strcmp (gender, "male") != 0 && strcmp (gender, "female") != 0)
    gender = NULL;
  tts_voice_add (name, lang, gender, m, v);
  DBG ("voice %s (%s)", name, m->path);
  g_free (name);
}

static void
add_model_dir (const gchar *dir)
{
  /* here, not where they are set: a "goto out" must not jump over them */
  g_autofree gchar *base_name = NULL, *low_name = NULL;
  g_autoptr (GKeyFile) packaged = NULL;
  gchar *ini = g_build_filename (dir, MANIFEST, NULL);
  GKeyFile *kf = g_key_file_new ();
  GError *error = NULL;
  gchar *family = NULL, *file = NULL, *synth = NULL, *lang = NULL, *phonemizer = NULL;
  gchar *spec = NULL, *base = NULL, *stress = NULL;
#ifdef AUDIOCPP_TERATTS
  struct TeraText *tera_text = NULL;
#endif
  gchar **groups = NULL, **languages = NULL;
  Model *m;
  guint sections = 0;

  if (!g_key_file_load_from_file (kf, ini, G_KEY_FILE_NONE, &error))
    {
      ERR ("%s: %s", ini, error->message);
      g_error_free (error);
      goto out;
    }
  family = key_string (kf, "model", "family");
  file = key_string (kf, "model", "file");
  lang = key_string (kf, "model", "language");
  if (family == NULL || file == NULL || lang == NULL)
    {
      ERR ("%s: family, file and language are needed", ini);
      goto out;
    }
  synth = key_string (kf, "model", "name");
  if (synth == NULL)
    synth = g_str_has_suffix (family, "_tts") ? g_strndup (family, strlen (family) - 4)
                                               : g_strdup (family);
  if (strchr (synth, '-') != NULL)
    {
      /* the first part of a voice name tells the model (the dialog reads it) */
      ERR ("%s: the name %s has a '-'", ini, synth);
      goto out;
    }

  phonemizer = key_string (kf, "model", "phonemizer");
  if (g_strcmp0 (phonemizer, "teratts") == 0)
    {
#ifdef AUDIOCPP_TERATTS
      gchar *indexer = g_build_filename (dir, "config", "unicode_indexer.json", NULL);
      tera_text = tera_text_new (indexer, &error);
      g_free (indexer);
      if (tera_text == NULL)
        {
          ERR ("%s: %s", ini, error->message);
          g_error_free (error);
          goto out;
        }
#else
      ERR ("%s: built without TeraTTS's text front end", ini);
      goto out;
#endif
    }
  else if (phonemizer != NULL && strcmp (phonemizer, "kokoro") != 0)
    ERR ("%s: unknown phonemizer %s, the model reads the text itself", ini, phonemizer);

  m = g_new0 (Model, 1);
  m->dir = g_strdup (dir);
  m->path = model_file (dir, file);
  m->family = g_strdup (family);
  m->text_language = key_string (kf, "model", "text-language");
  m->warmup = key_string (kf, "model", "warmup");
  if (m->warmup == NULL)
    m->warmup = g_strdup (g_str_has_prefix (lang, "ru") ? "Привет." : "Hello.");
  m->speed = !g_key_file_has_key (kf, "model", "speed", NULL)
             || g_key_file_get_boolean (kf, "model", "speed", NULL);
  m->pitch = g_key_file_get_boolean (kf, "model", "pitch", NULL);
  m->load_opts = read_options (kf, "load-options");
  m->session_opts = read_options (kf, "session-options");
  m->request_opts = read_options (kf, "request-options");
  m->kokoro = g_strcmp0 (phonemizer, "kokoro") == 0;
  m->tera = g_strcmp0 (phonemizer, "teratts") == 0;
#ifdef AUDIOCPP_TERATTS
  m->tera_text = g_steal_pointer (&tera_text);
#endif
  spec = key_string (kf, "model", "model-spec");
  m->model_spec = spec != NULL ? model_file (dir, spec) : NULL;
  base = key_string (kf, "model", "speed-base");
  m->speed_base = base != NULL ? g_ascii_strtod (base, NULL) : 1.0;
  if (!(m->speed_base >= 0.25 && m->speed_base <= 4.0))
    {
      ERR ("%s: speed-base %s out of 0.25..4", ini, base);
      m->speed_base = 1.0;
    }
  stress = key_string (kf, "model", "stress");
  if (stress == NULL)
    /* Piper reads espeak-ng's phonemes: the acute accent after the vowel
     * (as in sherpa-onnx's Piper) takes the stress from the dictionaries
     * instead of espeak's own guess; the other families get none unless
     * their ini says so */
    m->stress = m->family != NULL && (strcmp (m->family, "piper_tts") == 0
                                      || strcmp (m->family, "kokoro_tts") == 0)
                ? RU_STRESS_ACUTE : RU_STRESS_NONE;
  else if (g_ascii_strcasecmp (stress, "none") == 0)
    m->stress = RU_STRESS_NONE;
  else if (g_ascii_strcasecmp (stress, "plus") == 0 || strcmp (stress, "+") == 0)
    m->stress = RU_STRESS_PLUS;
  else if (g_ascii_strcasecmp (stress, "acute") == 0)
    m->stress = RU_STRESS_ACUTE;
  else
    {
      ERR ("%s: unknown stress %s, the text gets no stress marks", ini, stress);
      m->stress = RU_STRESS_NONE;
    }

  /* Piper's Russian "ruslan" loses the stop of a sound at the start of the
   * audio ("джи" is heard as "жи", "дом" as "бом"); after a quotation mark,
   * which the model reads as a moment of silence, it is there
   * (2026-12-25) */
  base_name = g_path_get_basename (m->path);
  low_name = g_ascii_strdown (base_name, -1);
  if (strcmp (m->family, "piper_tts") == 0 && g_str_has_prefix (lang, "ru")
      && strstr (low_name, "ruslan") != NULL)
    {
      m->onset = "\"";
      /* his letters are unclear at full speed (chosen by ear 2026-12-26) */
      m->slow_letters = TRUE;
    }
  /* Piper's Russian "irina" reads the initials "Е. А." at the start of a
   * phrase as "йа а"; with a quotation mark between the two it says them
   * apart (chosen by ear 2026-12-31). In the middle of a phrase they are
   * right as they are. */
  else if (strcmp (m->family, "piper_tts") == 0 && g_str_has_prefix (lang, "ru")
           && strstr (low_name, "irina") != NULL)
    m->part_ea = TRUE;
  /* Pocket's German model often leaves out a short first word ("So spricht
   * Ihr Computer." comes out as "spricht Ihr Computer."), in about a third
   * of the runs; after a comma it seldom does (2026-12-26) */
  else if (strcmp (m->family, "pocket_tts") == 0 && g_str_has_prefix (lang, "de"))
    m->onset = ", ";
  /* Pocket's English model says "antidepressant" as "antipresent", with
   * every voice tried; "anti-depressant" it says right (2026-12-31) */
  else if (strcmp (m->family, "pocket_tts") == 0 && g_str_has_prefix (lang, "en"))
    m->hyphen_anti = TRUE;

  languages = g_key_file_get_string_list (kf, "model", "languages", NULL, NULL);
  m->multilingual = languages != NULL;
  groups = g_key_file_get_groups (kf, NULL);
  packaged = packaged_manifest (dir, file);
  for (gchar **g = groups; *g != NULL; g++)
    {
      gchar *gender, *ref, *vid, *vlang, *refpath, *plang, *speaker;

      if (!g_str_has_prefix (*g, "voice "))
        continue;
      sections++;
      gender = key_string (kf, *g, "gender");
      ref = key_string (kf, *g, "reference");
      vid = key_string (kf, *g, "voice-id");
      vlang = key_string (kf, *g, "language");
      plang = key_string (kf, *g, "phoneme-language");
      speaker = key_string (kf, *g, "speaker");
      /* before the name is stripped out of the group's */
      double gain = voice_gain (kf, packaged, *g);
      refpath = ref != NULL ? model_file (dir, ref) : NULL;
      if (vlang == NULL && languages != NULL)
        for (gchar **l = languages; *l != NULL; l++)
          add_voice (m, synth, *l, g_strstrip (*g + 6), gender, refpath, vid, plang,
                     speaker, gain);
      else
        add_voice (m, synth, vlang != NULL ? vlang : lang, g_strstrip (*g + 6), gender, refpath,
                   vid, plang, speaker, gain);
      g_free (speaker);
      g_free (plang);
      g_free (gender);
      g_free (ref);
      g_free (vid);
      g_free (vlang);
      g_free (refpath);
    }
  if (sections == 0)
    add_voice (m, synth, lang, NULL, NULL, NULL, NULL, NULL, NULL, 0.0);
  /* the model stays known even without voices: they point at it */
  g_ptr_array_add (models, m);

out:
  g_strfreev (languages);
  g_strfreev (groups);
  g_free (family);
  g_free (file);
  g_free (synth);
  g_free (lang);
  g_free (phonemizer);
  g_free (spec);
  g_free (base);
  g_free (stress);
#ifdef AUDIOCPP_TERATTS
  tera_text_free (tera_text);
#endif
  g_key_file_free (kf);
  g_free (ini);
}

static void
scan_models (const gchar *parent)
{
  GDir *d = g_dir_open (parent, 0, NULL);
  const gchar *f;
  GPtrArray *names = g_ptr_array_new_with_free_func (g_free);

  if (d == NULL)
    return;
  while ((f = g_dir_read_name (d)) != NULL)
    g_ptr_array_add (names, g_strdup (f));
  g_dir_close (d);
  g_ptr_array_sort (names, (GCompareFunc) g_strcmp0);
  for (guint i = 0; i < names->len; i++)
    {
      gchar *p = g_build_filename (parent, g_ptr_array_index (names, i), NULL);
      gchar *ini = g_build_filename (p, MANIFEST, NULL);
      if (g_file_test (ini, G_FILE_TEST_IS_REGULAR))
        add_model_dir (p);
      g_free (ini);
      g_free (p);
    }
  g_ptr_array_free (names, TRUE);
}



static gboolean
audiocpp_init (gchar **msg)
{
  gchar *user;

  audiocpp_log_set (log_message, NULL);
#ifdef AUDIOCPP_KOKORO
  /* espeak-ng must be started once: libaudiocpp and our front end both go
   * through the guard library */
  {
    void *guard = dlopen (ESPEAK_GUARD_LIB, RTLD_NOW | RTLD_LOCAL);

    if (guard != NULL)
      {
        espeak_guard_lib = g_strdup (ESPEAK_GUARD_LIB);
        espeak_g2p_set_initializer ((int (*) (int, int, const char *, int))
                                    dlsym (guard, "linuxtts_espeak_initialize"));
      }
    else
      ERR ("%s: %s (espeak-ng may start twice)", ESPEAK_GUARD_LIB, dlerror ());
  }
#endif
  /* audio.cpp unpacks the files a GGUF carries (tokenizer, config) into
   * $TMPDIR/audiocpp-gguf/<hash>, a name every user of /tmp shares:
   * another user could own it and change the files.  Ours is private. */
  {
    gchar *tmp = g_build_filename (g_get_user_runtime_dir (), "linux-tts", NULL);
    if (g_mkdir_with_parents (tmp, 0700) == 0)
      g_setenv ("TMPDIR", tmp, TRUE);
    else
      ERR ("%s: %s", tmp, g_strerror (errno));
    g_free (tmp);
  }
#ifdef AUDIOCPP_KOKORO
  /* the Russian Kokoro is phonemized by libaudiocpp as well: same data
   * directory (master rules read U+0301) and the same guard library; the
   * library takes them from the environment */
  if (cfg_kokoro_data != NULL && *cfg_kokoro_data != '\0')
    {
      gchar *d = g_build_filename (cfg_kokoro_data, "espeak-ng-data", NULL);
      if (g_file_test (d, G_FILE_TEST_IS_DIR))
        {
          g_setenv ("AUDIOCPP_ESPEAK_DATA", d, TRUE);
          if (espeak_guard_lib != NULL)
            g_setenv ("AUDIOCPP_ESPEAK_LIBRARY", espeak_guard_lib, TRUE);
        }
      g_free (d);
    }
#endif
  if (audiocpp_registry_create (NULL, &registry) != AUDIOCPP_OK)
    {
      *msg = g_strdup_printf ("audio.cpp: %s", audiocpp_last_error ());
      return FALSE;
    }
  user = g_build_filename (g_get_user_data_dir (), "audiocpp-tts", NULL);
  models = g_ptr_array_new ();
  scan_models (user);
  scan_models (cfg_models_dir);
  g_free (user);
  if (tts_voices ()->len == 0)
    {
      *msg = g_strdup_printf ("no audio.cpp voices in %s", cfg_models_dir);
      return FALSE;
    }
  *msg = g_strdup_printf ("audio.cpp %s ready, %u voices, on %s", audiocpp_build_version (),
                          tts_voices ()->len, cfg_backend);
  return TRUE;
}



static int
wanted_threads (void)
{
  long n = sysconf (_SC_NPROCESSORS_ONLN);

  if (cfg_threads > 0)
    return cfg_threads;
  return n < 1 ? 1 : (n > 4 ? 4 : (int) n);
}

static audiocpp_options *
make_options (gchar **kv)
{
  audiocpp_options *o;

  if (kv == NULL)
    return NULL;
  o = audiocpp_options_create ();
  for (; kv[0] != NULL && kv[1] != NULL; kv += 2)
    audiocpp_options_set (o, kv[0], kv[1]);
  return o;
}

static gboolean
api_failed (audiocpp_status st, const gchar *what, GError **error)
{
  if (st == AUDIOCPP_OK)
    return FALSE;
  g_set_error (error, g_quark_from_static_string ("audiocpp"), st, "%s: %s (%s)", what,
               audiocpp_last_error (), audiocpp_status_string (st));
  return TRUE;
}

static gboolean synthesize (Model *m, TtsVoice *tv, const gchar *text, double speed,
                            double tempo, gboolean send, GError **error);

/* in the loader thread */
static gboolean
audiocpp_load (gpointer model, GError **error)
{
  Model *m = model;
  audiocpp_model_config mc = { m->family, NULL, NULL, m->model_spec };
  audiocpp_backend_config bc = { cfg_backend, cfg_device, wanted_threads () };
  audiocpp_options *lo = make_options (m->load_opts);
  audiocpp_options *so = make_options (m->session_opts);
  GPtrArray *voices = tts_voices ();
  TtsVoice *first = NULL;
  gint64 t0 = g_get_monotonic_time ();
  audiocpp_status st;

#ifdef AUDIOCPP_TERATTS
  if (m->tera && m->stress == RU_STRESS_NONE && tera_stress_state == 0)
    {
      GError *e = NULL;
      tera_stress = ru_stress_new (*cfg_dictionary != '\0' ? cfg_dictionary : NULL, &e);
      tera_stress_state = tera_stress != NULL ? 1 : -1;
      if (e != NULL)
        {
          /* without stress marks the model guesses them */
          ERR ("stress dictionaries: %s", e->message);
          g_error_free (e);
        }
    }
#endif
#ifdef AUDIOCPP_KOKORO
  gchar *shared_data = NULL;
  /* libaudiocpp's Piper runs espeak-ng on the same data directory as our
   * front end (voices ru and ru-kokoro side by side), so neither restarts the
   * engine for the other */
  if (strcmp (m->family, "piper_tts") == 0 && cfg_kokoro_data != NULL && *cfg_kokoro_data != '\0')
    {
      shared_data = g_build_filename (cfg_kokoro_data, "espeak-ng-data", NULL);
      if (!g_file_test (shared_data, G_FILE_TEST_IS_DIR))
        g_clear_pointer (&shared_data, g_free);
    }
  /* (the Russian Kokoro takes its espeak data and guard library from the
   * environment, set once in audiocpp_init: setenv is not safe while the
   * worker thread reads the environment) */
  if (shared_data != NULL)
    {
      if (so == NULL)
        so = audiocpp_options_create ();
      audiocpp_options_set (so, "piper_tts.espeak_data_path", shared_data);
      if (espeak_guard_lib != NULL)
        audiocpp_options_set (so, "piper_tts.espeak_library_path", espeak_guard_lib);
      g_free (shared_data);
    }
#endif
  ESPEAK_BEGIN ();
  st = audiocpp_model_load (registry, m->path, &mc, lo, &m->am);
  ESPEAK_END ();
  audiocpp_options_free (lo);
  if (api_failed (st, m->path, error))
    {
      audiocpp_options_free (so);
      m->am = NULL;
      return FALSE;
    }
  m->streaming = audiocpp_model_supports (m->am, "tts", "streaming");
  ESPEAK_BEGIN ();
  st = audiocpp_session_create (m->am, "tts", m->streaming ? "streaming" : "offline",
                                &bc, so, &m->ses);
  ESPEAK_END ();
  audiocpp_options_free (so);
  if (api_failed (st, m->path, error))
    goto fail;

  /* the references of the voices, while the model is loaded */
  for (guint i = 0; i < voices->len; i++)
    {
      TtsVoice *tv = g_ptr_array_index (voices, i);
      Voice *v = tv->data;
      if (tv->model != m)
        continue;
      if (v->reference != NULL && v->samples == NULL
          && !read_wav (v->reference, &v->samples, &v->frames, &v->rate, &v->channels, error))
        goto fail;
      if (first == NULL)
        first = tv;
    }

  /* the first run allocates the buffers (and builds the Vulkan pipelines,
   * prepares the first voice); pay it here, not on the first message.  A
   * model the back end accepts but cannot run fails here. */
  if (first != NULL && !synthesize (m, first, m->warmup, 1.0, 1.0, FALSE, error))
    goto fail;
  DBG ("loaded %s (%s, %s, %d threads) in %.2f s", m->path, m->family, cfg_backend,
       wanted_threads (), (g_get_monotonic_time () - t0) / 1e6);
  return TRUE;

fail:
  tts_engine.unload (m);
  return FALSE;
}



static void
audiocpp_unload (gpointer model)
{
  Model *m = model;
  GPtrArray *voices = tts_voices ();

  for (guint i = 0; i < voices->len; i++)
    {
      TtsVoice *tv = g_ptr_array_index (voices, i);
      if (tv->model == m)
        g_clear_pointer (&((Voice *) tv->data)->samples, g_free);
    }
  g_clear_pointer (&m->ses, audiocpp_session_free);
  g_clear_pointer (&m->am, audiocpp_model_free);
}



/* ------------------------------------------------------------------ speech */

#ifdef AUDIOCPP_KOKORO
static gchar *
kokoro_phonemes (const gchar *lang, const gchar *text)
{
  return strcmp (lang, "ru") == 0 ? ru_g2p_phonemize (ru_g2p, text) : kokoro_g2p (lang, text);
}

/* Kokoro's phonemes of @text into @chunks, each at most KOKORO_MAX_PHONEMES:
 * a longer text is split in halves at a word or punctuation boundary */
static void
kokoro_chunks (const gchar *lang, const gchar *text, GPtrArray *chunks)
{
  gchar *ipa = kokoro_phonemes (lang, text);
  glong len = g_utf8_strlen (ipa, -1);
  glong chars = g_utf8_strlen (text, -1);

  if (len > KOKORO_MAX_PHONEMES && chars > 1)
    {
      const gchar *mid = g_utf8_offset_to_pointer (text, tts_cut_point (text, chars / 2));
      gchar *first = g_strndup (text, mid - text);
      gchar *rest = g_strdup (mid);

      g_free (ipa);
      kokoro_chunks (lang, g_strstrip (first), chunks);
      kokoro_chunks (lang, g_strstrip (rest), chunks);
      g_free (first);
      g_free (rest);
      return;
    }
  if (len > KOKORO_MAX_PHONEMES)
    *g_utf8_offset_to_pointer (ipa, KOKORO_MAX_PHONEMES) = '\0';
  /* an empty entry is refused: nothing to say there */
  if (*g_strstrip (ipa) != '\0')
    g_ptr_array_add (chunks, ipa);
  else
    g_free (ipa);
}
#endif

/* FALSE without an error: nothing to say (a text without phonemes) */
static gboolean
set_phonemes (audiocpp_request *rq, Voice *v, const gchar *text, GError **error)
{
#ifdef AUDIOCPP_KOKORO
  GPtrArray *chunks = g_ptr_array_new_with_free_func (g_free);
  gboolean ok = TRUE;

  kokoro_chunks (v->phoneme_lang, text, chunks);
  if (chunks->len == 0)
    ok = FALSE;
  else if (api_failed (audiocpp_request_set_option_array (rq, "phonemes",
                                                          (const char *const *) chunks->pdata,
                                                          chunks->len), "phonemes", error))
    ok = FALSE;
  else if (tts_debug)
    for (guint i = 0; i < chunks->len; i++)
      DBG ("phonemes: %s", (const gchar *) g_ptr_array_index (chunks, i));
  g_ptr_array_free (chunks, TRUE);
  return ok;
#else
  g_set_error (error, g_quark_from_static_string ("audiocpp"), 0, "built without Kokoro's phonemizer");
  return FALSE;
#endif
}

#ifdef AUDIOCPP_TERATTS
static gchar *
tera_stress_cb (const gchar *text, gpointer data)
{
  return ru_stress_apply (data, text, RU_STRESS_PLUS);
}
#endif

/* the text for the model: TeraTTS's prepared text, or as it is; NULL
 * without an error when nothing is left to say */
static gchar *
model_text (Model *m, TtsVoice *tv, const gchar *text, GError **error)
{
  if (!m->tera)
    return g_strdup (text);
#ifdef AUDIOCPP_TERATTS
  {
    gchar *t = tera_text_prepare (m->tera_text, text,
                                  g_str_has_prefix (tv->language, "en") ? "en" : "ru",
                                  m->stress == RU_STRESS_NONE && tera_stress != NULL ? tera_stress_cb : NULL,
                                  tera_stress);
    if (t != NULL && tts_debug)
      DBG ("model text: %s", t);
    return t;
  }
#else
  (void) tv;
  g_set_error (error, g_quark_from_static_string ("audiocpp"), 0, "built without TeraTTS's text front end");
  return NULL;
#endif
}

/* of the piece being spoken, -100..100 */
static int request_pitch = 0;

static audiocpp_request *
make_request (Model *m, TtsVoice *tv, const gchar *text, double speed, GError **error)
{
  audiocpp_request *rq = audiocpp_request_create ();
  Voice *v = tv->data;
  gchar *mt = model_text (m, tv, text, error);

  if (mt == NULL)
    goto fail;
  /* Kokoro takes a voice only with its own language: the model's
   * text-language would give every voice the same one */
  if (api_failed (audiocpp_request_set_text (rq, mt,
                                             m->kokoro || m->multilingual
                                             ? tv->language : m->text_language),
                  "text", error))
    goto fail;
  /* the prepared text has its tags: no preprocessing, no cut inside a tag
   * (the module's pieces are short already) */
  if (m->tera
      && (api_failed (audiocpp_request_set_option (rq, "raw_text", "true"), "raw_text", error)
          || api_failed (audiocpp_request_set_option (rq, "text_chunk_size", "100000"),
                         "text_chunk_size", error)))
    goto fail;
  if (v->phoneme_lang != NULL && !set_phonemes (rq, v, text, error))
    goto fail;
  if (v->voice_id != NULL
      && api_failed (audiocpp_request_set_voice_id (rq, v->voice_id), "voice-id", error))
    goto fail;
  if (v->speaker != NULL
      && api_failed (audiocpp_request_set_option (rq, "speaker", v->speaker), "speaker", error))
    goto fail;
  if (v->samples != NULL
      && api_failed (audiocpp_request_set_voice_audio (rq, v->samples, v->frames, v->rate,
                                                       v->channels), "reference", error))
    goto fail;
  for (gchar **kv = m->request_opts; kv != NULL && kv[0] != NULL && kv[1] != NULL; kv += 2)
    if (api_failed (audiocpp_request_set_option (rq, kv[0], kv[1]), kv[0], error))
      goto fail;
  if (m->speed && (speed < 0.99 || speed > 1.01 || m->speed_base != 1.0))
    {
      gchar buf[G_ASCII_DTOSTR_BUF_SIZE];
      g_ascii_formatd (buf, sizeof buf, "%.3f", speed * m->speed_base);
      if (api_failed (audiocpp_request_set_option (rq, "speed", buf), "speed", error))
        goto fail;
    }
  if (m->pitch && request_pitch != 0)
    {
      gchar buf[G_ASCII_DTOSTR_BUF_SIZE];
      g_ascii_formatd (buf, sizeof buf, "%.3f", 1.0 + request_pitch / 400.0);
      if (api_failed (audiocpp_request_set_option (rq, "pitch", buf), "pitch", error))
        goto fail;
    }
  g_free (mt);
  return rq;

fail:
  g_free (mt);
  audiocpp_request_free (rq);
  return NULL;
}

/* the audio of a result or event: Pocket and Supertonic put their stream
 * chunks into the first named output */
static gboolean
result_audio (const audiocpp_result *r, const float **s, gsize *frames, int *rate)
{
  const char *id;
  size_t n = 0;
  int ch = 0;

  if (r == NULL)
    return FALSE;
  if ((audiocpp_result_audio (r, s, &n, rate, &ch) != AUDIOCPP_OK || n == 0)
      && (audiocpp_result_named_audio_count (r) == 0
          || audiocpp_result_named_audio (r, 0, &id, s, &n, rate, &ch) != AUDIOCPP_OK))
    return FALSE;
  /* the models speak mono; take the first channel otherwise */
  if (ch > 1)
    {
      static _Thread_local float *mono = NULL;
      g_free (mono);
      mono = g_new (float, n);
      for (size_t i = 0; i < n; i++)
        mono[i] = (*s)[i * ch];
      *s = mono;
    }
  *frames = n;
  return n > 0;
}

/* when the streamed audio sent for this message will have played */
static gint64 play_end = 0;

/* TRUE once the held-back start of a streamed piece may be sent without the
 * sound server running dry later: what is still to be made has to take no
 * longer than what there is to play.
 *   made: seconds of speech so far, in producing seconds (0.75 of the
 *   measured speed, as margin: a model slows down within a long piece); expected: seconds of the whole piece;
 *   lead: seconds still playing from earlier pieces; tempo: how much faster
 *   than made the audio plays (speech rate done by the frame) */
static gboolean
prebuffer_ready (double made, double producing, double expected,
                 double lead, double tempo)
{
  double speed = 0.75 * made / MAX (producing, 0.001);

  if (cfg_prebuffer <= 0.0)
    return TRUE;
  if (lead <= 0.0 && made < cfg_prebuffer)
    return FALSE;
  expected = MAX (expected, made * 1.25);
  return (expected - made) / MAX (speed, 0.001) <= lead + expected / tempo;
}

/* the gain of the voice being synthesized */
static float request_gain = 1.0f;

/* sends audio unless warming up: FALSE once stopped */
static gboolean
send (Model *m, const float *s, gsize n, int rate, gboolean really)
{
  g_autofree float *scaled = NULL;

  if (!really)
    return TRUE;
  /* before the frame trims quiet samples at joins */
  if (request_gain != 1.0f)
    {
      scaled = g_new (float, n);
      for (gsize i = 0; i < n; i++)
        {
          float v = s[i] * request_gain, a = fabsf (v);

          /* a raised peak is compressed softly, not clipped */
          if (request_gain > 1.0f && a > 0.7f)
            v = copysignf (0.7f + 0.29f * tanhf ((a - 0.7f) / 0.29f), v);
          scaled[i] = v;
        }
      s = scaled;
    }
  /* the frame speeds the audio up by what the model did not do */
  return m->speed ? tts_audio_float (s, n, rate) : tts_audio_float_at (s, n, rate, 1.0);
}

#define LETTER_NAMES "(?:эй|би|си|ди|и|эф|джи|эйч|ай|джей|кей|эл|эм|эн|оу|пи|кью|ар|эс|ти|ю|ви|дабл ю|экс|уай|зэд)"

/* @text without stress marks */
static gchar *
unmarked (const gchar *text)
{
  g_auto (GStrv) parts = g_strsplit (text, "+", -1);
  g_autofree gchar *unplussed = g_strjoinv ("", parts);
  g_auto (GStrv) parts2 = g_strsplit (unplussed, "\xcc\x81", -1);

  return g_strjoinv ("", parts2);
}

/* Piper's pauses at the commas between spelled letters are too long
 * (listening test 2026-12-25): in a text with an address spelled out, every
 * silence inside the audio is cut to PAUSE_CAP_MS */
#define PAUSE_CAP_MS 120

static gboolean
has_spelled_letters (const gchar *text)
{
  static GRegex *re;

  if (g_once_init_enter_pointer (&re))
    {
      /* two letter names with a comma between them; the stress marks may
       * stand anywhere in them */
      g_once_init_leave_pointer (&re, g_regex_new ("(?<![а-яё])" LETTER_NAMES "[,;] "
                                                   LETTER_NAMES "(?![а-яё])",
                                                   G_REGEX_CASELESS, 0, NULL));
    }
  g_autofree gchar *plain = unmarked (text);

  return re != NULL && g_regex_match (re, plain, 0, NULL);
}

/* @s without the middle of every silence longer than PAUSE_CAP_MS */
static GArray *
cap_pauses (const float *s, gsize n, int rate)
{
  GArray *out = g_array_sized_new (FALSE, FALSE, sizeof (float), n);
  gsize hop = rate / 100, cap = (gsize) rate * PAUSE_CAP_MS / 1000, i = 0;
  float peak = 0, quiet;

  for (gsize k = 0; k < n; k++)
    peak = MAX (peak, ABS (s[k]));
  quiet = peak / 40;
  while (i < n)
    {
      gsize e = i;

      /* [i, e): the run of quiet 10 ms frames */
      while (e < n)
        {
          gsize k = e;

          while (k < MIN (e + hop, n) && ABS (s[k]) <= quiet)
            k++;
          if (k < MIN (e + hop, n))
            break;
          e = k;
        }
      if (e == i)
        {
          g_array_append_vals (out, s + i, MIN (hop, n - i));
          i += MIN (hop, n - i);
        }
      else if (e - i > cap && i > 0 && e < n)
        {
          g_array_append_vals (out, s + i, cap / 2);
          g_array_append_vals (out, s + e - cap / 2, cap / 2);
          i = e;
        }
      else
        {
          g_array_append_vals (out, s + i, e - i);
          i = e;
        }
    }
  return out;
}

/* Piper and Silero run spelled letters together ("ю, би" sounds as one
 * word, the last ones are unclear: listening test 2026-12-25), so each letter
 * of a run is synthesized alone, with these silences after it */
#define LETTER_GAP_MS 130
#define SIGN_GAP_MS 300         /* before "собака", "точка" after a letter */
#define EDGE_MS 20              /* silence kept at the ends of a unit */
#define LETTER_SPEED 0.75       /* of a letter, for a voice with slow_letters */

/* The units of a text with a run of three or more letter names between commas
 * or semicolons (the first one may end a longer part, "на кью, дабл ю, зэд"):
 * each letter alone, the rest joined as it was.  @trail gets the silence after
 * each unit in ms, @letter whether the unit is a letter of a run.  NULL: there
 * is no run. */
static GPtrArray *
spelled_units (const gchar *text, GArray *trail, GArray *letter)
{
  static GRegex *whole, *ending;

  if (g_once_init_enter_pointer (&whole))
    {
      ending = g_regex_new ("(?<![а-яё])" LETTER_NAMES "[.!?,:;]*$", G_REGEX_CASELESS, 0, NULL);
      g_once_init_leave_pointer (&whole, g_regex_new ("^" LETTER_NAMES "[.!?,:;]*$",
                                                      G_REGEX_CASELESS, 0, NULL));
    }

  /* parts, and between each two of them the sign they were split at */
  g_auto (GStrv) tok = g_regex_split_simple ("([,;]) ", text, 0, 0);
  guint n = (g_strv_length (tok) + 1) / 2;
  g_autofree gboolean *run = g_new0 (gboolean, n + 1);
  gboolean found = FALSE;

  for (guint i = 0; i < n;)
    {
      g_autofree gchar *plain = unmarked (tok[2 * i]);
      guint j = i + 1;

      if (!g_regex_match (ending, plain, 0, NULL))
        {
          i++;
          continue;
        }
      while (j < n)
        {
          g_autofree gchar *next = unmarked (tok[2 * j]);

          if (!g_regex_match (whole, next, 0, NULL))
            break;
          j++;
        }
      if (j - i >= 3)
        {
          found = TRUE;
          for (guint k = i; k < j; k++)
            run[k] = TRUE;
        }
      i = j;
    }
  if (!found)
    return NULL;

  GPtrArray *units = g_ptr_array_new_with_free_func (g_free);
  GString *cur = g_string_new (tok[0]);

  for (guint k = 1; k <= n; k++)
    {
      int ms;

      if (k < n && !run[k] && !run[k - 1])
        {
          g_string_append_printf (cur, "%s %s", tok[2 * k - 1], tok[2 * k]);
          continue;
        }
      if (k < n)
        ms = run[k - 1] && !run[k] ? SIGN_GAP_MS : LETTER_GAP_MS;
      else
        ms = run[k - 1] ? LETTER_GAP_MS : 0;  /* the run may go on in the next piece */
      if (cur->len > 0 && strchr (".!?,:;", cur->str[cur->len - 1]) == NULL)
        g_string_append_c (cur, '.');
      g_ptr_array_add (units, g_strdup (cur->str));
      g_array_append_val (trail, ms);
      g_array_append_val (letter, run[k - 1]);
      g_string_assign (cur, k < n ? tok[2 * k] : "");
    }
  g_string_free (cur, TRUE);
  return units;
}

/* "ИИ", and "и-и" in brackets, are two letters said apart: each "и" alone,
 * its ends cut by loudness (Silero leaves noise of a few percent after a
 * short word), a tiny gap between them; listening tests 2026-12-28 */
#define AI_GAP_MS 20
#define AI_PAUSE_MS 200          /* at a sign or a bracket next to the word */
#define AI_FLOOR 0.10f           /* of the loudest frame: the ends of an "и" */
#define AI_JOINT_FLOOR 0.06f     /* the end of the words next to it */

typedef struct
{
  int trail_ms;
  float head, tail;              /* floors for unit_audio(), 0: the usual */
  int margin_ms;                 /* kept beyond them, 0: EDGE_MS */
} Cut;

static gboolean
has_words (const gchar *text)
{
  for (; *text != '\0'; text = g_utf8_next_char (text))
    if (g_unichar_isalnum (g_utf8_get_char (text)))
      return TRUE;
  return FALSE;
}

/* the units of a text with such a word, and how to cut each; NULL: none */
static GPtrArray *
ai_units (const gchar *text, GArray *cuts, gboolean silero)
{
  static GRegex *word;
  const gchar *letter = silero ? "+и" : "и\xcc\x81";   /* each voice's stress mark */

  if (g_once_init_enter_pointer (&word))
    g_once_init_leave_pointer (&word, g_regex_new (
      "(?<![\\p{L}\\p{N}\\x{301}])\\+?И\\x{301}?\\+?И\\x{301}?(?![\\p{L}\\x{301}])"
      "|(?<=\\()\\+?и\\x{301}?-\\+?и\\x{301}?(?=\\))", 0, 0, NULL));

  g_autoptr (GMatchInfo) match = NULL;

  if (!g_regex_match (word, text, 0, &match))
    return NULL;

  GPtrArray *units = g_ptr_array_new_with_free_func (g_free);
  const gchar *pos = text;

  while (g_match_info_matches (match))
    {
      int start, end;

      g_match_info_fetch_pos (match, 0, &start, &end);

      g_autofree gchar *before = g_strndup (pos, MAX (text + start - pos, 0));
      gboolean sign = FALSE;

      /* quotes, brackets and hyphens at the joint are not said */
      for (;;)
        {
          g_strchomp (before);
          gsize len = strlen (before);

          if (len > 0 && strchr ("-\"(", before[len - 1]) != NULL)
            {
              sign |= before[len - 1] == '(';
              before[len - 1] = '\0';
            }
          else if (g_str_has_suffix (before, "«"))
            before[len - strlen ("«")] = '\0';
          else
            break;
        }
      if (has_words (before))
        {
          gboolean closed = strchr (".!?,:;", before[strlen (before) - 1]) != NULL
                            || g_str_has_suffix (before, "—");
          Cut cut = { closed || sign ? AI_PAUSE_MS : AI_GAP_MS,
                      pos == text ? 0 : AI_JOINT_FLOOR, AI_JOINT_FLOOR, 0 };

          g_ptr_array_add (units, g_strconcat (before, closed ? "" : ",", NULL));
          g_array_append_val (cuts, cut);
        }

      Cut first = { AI_GAP_MS, AI_FLOOR, AI_FLOOR, 0 };

      g_ptr_array_add (units, g_strconcat (letter, ".", NULL));
      g_array_append_val (cuts, first);

      const gchar *rest = text + end;
      const gchar *final = ".";

      sign = FALSE;
      while (*rest != '\0')
        {
          gunichar c = g_utf8_get_char (rest);

          if (c == '(')
            {
              sign = TRUE;
              break;
            }
          if (c < 128 && strchr (".!?,:;)", c) != NULL)
            sign = TRUE;
          else if (c == 0x2014 || c == 0x2013)          /* dashes */
            sign = TRUE;
          else if (c != ' ' && c != '\n' && c != '"' && c != '-' && c != 0xbb)
            break;
          if (c == '?')
            final = "?";
          rest = g_utf8_next_char (rest);
        }

      Cut second = { *rest == '\0' ? (sign ? AI_PAUSE_MS : 0)
                                   : sign ? AI_PAUSE_MS : AI_GAP_MS,
                     AI_FLOOR, AI_FLOOR, 0 };

      g_ptr_array_add (units, g_strconcat (letter, final, NULL));
      g_array_append_val (cuts, second);
      pos = rest;
      g_match_info_next (match, NULL);
    }
  if (has_words (pos))
    {
      Cut cut = { 0, AI_JOINT_FLOOR, 0, 0 };

      g_ptr_array_add (units, g_strdup (pos));
      g_array_append_val (cuts, cut);
    }
  return units;
}

/* Silero rattles off a list of vitamins read by letter names, and letters
 * synthesized one by one are clipped: each alone with its vowel doubled
 * ("аа, бээ, цээ"), the ends cut softly (chosen by ear 2026-12-28) */
#define VITAMIN_GAP_MS 70
#define VITAMIN_MARGIN_MS 45
#define VITAMIN_FLOOR 0.025f
#define VOWELS "аеёиоуыэюя"

/* a regex for one of @words, whatever stress marks they carry */
static gchar *
marked_words (const gchar *const *words)
{
  GString *re = g_string_new ("(?:");

  for (; *words != NULL; words++)
    {
      for (const gchar *p = *words; *p != '\0'; p = g_utf8_next_char (p))
        {
          gunichar c = g_utf8_get_char (p);
          gboolean vowel = g_utf8_strchr (VOWELS, -1, c) != NULL;

          if (vowel)
            g_string_append (re, "\\+?");
          g_string_append_unichar (re, c);
          if (vowel)
            g_string_append (re, "\\x{301}?");
        }
      g_string_append_c (re, '|');
    }
  g_string_truncate (re, re->len - 1);
  return g_string_free (g_string_append_c (re, ')'), FALSE);
}

/* the names that are no Russian words: "и бэ полезны" goes on a list, "и у
 * детей" does not */
static const gchar *const sure_letters[] = {
  "пэ пэ", "бэ", "вэ", "гэ", "дэ", "е", "жэ", "зэ", "ка", "эль", "эл", "эм",
  "эн", "пэпэ", "пэ", "эр", "эс", "тэ", "эф", "аш", "ха", "цэ", NULL
};

static const gchar *const vitamin_letters[] = {
  "пэ пэ", "а", "бэ", "вэ", "гэ", "дэ", "е", "жэ", "зэ", "ка", "эль", "эл",
  "эм", "эн", "о", "пэпэ", "пэ", "эр", "эс", "тэ", "у", "эф", "аш", "ха", "цэ", NULL
};

/* @item with the vowel doubled that ends its last letter name */
static gchar *
long_letter (const gchar *item)
{
  static GRegex *re;

  if (g_once_init_enter_pointer (&re))
    {
      g_autofree gchar *name = marked_words (vitamin_letters);
      g_autofree gchar *pattern = g_strdup_printf ("(?<![а-яё])%s(?![а-яё+\\x{301}])", name);

      g_once_init_leave_pointer (&re, g_regex_new (pattern, 0, 0, NULL));
    }

  g_autoptr (GMatchInfo) match = NULL;
  int at = -1;
  gunichar vowel = 0;

  for (g_regex_match (re, item, 0, &match); g_match_info_matches (match);
       g_match_info_next (match, NULL))
    {
      int end;

      g_match_info_fetch_pos (match, 0, NULL, &end);

      const gchar *last = g_utf8_prev_char (item + end);

      if (g_utf8_get_char (last) == 0x301)
        last = g_utf8_prev_char (last);
      if (g_utf8_strchr (VOWELS, -1, g_utf8_get_char (last)) != NULL)
        {
          at = end;
          vowel = g_utf8_get_char (last);
        }
    }

  GString *out = g_string_new (item);

  if (at >= 0)
    g_string_insert_unichar (out, at, vowel);
  return g_string_free (out, FALSE);
}

/* the end of the piece before was inside such a list (the first piece of a
 * message is cut at a comma after some 40 characters) */
static gboolean vitamin_open;

/* the units of a text with a list of vitamins ("витамины а, бэ и цэ"), and
 * how to cut each; NULL: there is none */
static GPtrArray *
vitamin_units (const gchar *text, GArray *cuts)
{
  static GRegex *word, *item, *between;

  if (g_once_init_enter_pointer (&word))
    {
      static const gchar *const numbers[] = {
        "один", "два", "три", "четыре", "пять", "шесть", "семь", "восемь",
        "девять", "двенадцать", NULL
      };
      static const gchar *const vitamin[] = { "витамин", NULL };
      g_autofree gchar *name = marked_words (vitamin_letters);
      g_autofree gchar *number = marked_words (numbers);
      g_autofree gchar *stem = marked_words (vitamin);
      static const gchar *const and_word[] = { "и", NULL };
      g_autofree gchar *and = marked_words (and_word);
      g_autofree gchar *sure = marked_words (sure_letters);
      /* a letter is one only before a sign, the end or "и" (not "а также"),
       * or after "и" when it is no word */
      g_autofree gchar *one = g_strdup_printf (
        "(?:%s )?%s(?: %s)?(?=\\s*(?:[,;.!?:()\"«»—]|$)| %s )"
        "|%s %s(?: %s)?(?![а-яё+\\x{301}])",
        and, name, number, and, and, sure, number);
      g_autofree gchar *sep = g_strdup_printf ("[,;]\\s*| (?=%s )", and);
      g_autofree gchar *any = g_strdup_printf ("%s([а-яё+\\x{301}]*)[:,]?\\s*", stem);

      item = g_regex_new (one, G_REGEX_CASELESS, 0, NULL);
      between = g_regex_new (sep, 0, 0, NULL);
      g_once_init_leave_pointer (&word, g_regex_new (any, G_REGEX_CASELESS, 0, NULL));
    }

  gboolean open = vitamin_open;
  g_autoptr (GPtrArray) found = g_ptr_array_new_with_free_func (g_free);
  g_autoptr (GMatchInfo) match = NULL;
  int start = 0, end = 0;
  gboolean plural = FALSE;

  vitamin_open = FALSE;
  if (!open)
    g_regex_match (word, text, 0, &match);
  while (open || (match != NULL && g_match_info_matches (match)))
    {
      if (!open)
        {
          int from, to;

          g_match_info_fetch_pos (match, 0, NULL, &start);
          g_match_info_fetch_pos (match, 1, &from, &to);
          plural = to > from;
        }

      int at = start;

      for (;;)
        {
          g_autoptr (GMatchInfo) one = NULL;
          g_autoptr (GMatchInfo) sep = NULL;
          int from, to;

          if (!g_regex_match_full (item, text, -1, at, G_REGEX_MATCH_ANCHORED, &one, NULL))
            break;
          g_match_info_fetch_pos (one, 0, &from, &to);
          g_ptr_array_add (found, g_strndup (text + from, to - from));
          end = to;
          if (!g_regex_match_full (between, text, -1, to, G_REGEX_MATCH_ANCHORED, &sep, NULL))
            break;
          g_match_info_fetch_pos (sep, 0, NULL, &at);
        }
      /* one letter is a list only when its beginning or its end is elsewhere:
       * "витамин цэ" alone is read well as it is */
      if (found->len >= 2 || (found->len == 1
                              && (open || (plural && g_str_has_suffix (text, ",")))))
        break;
      if (found->len == 0 && !open && text[start] == '\0'
          && (g_str_has_suffix (text, ":") || (plural && g_str_has_suffix (text, ","))))
        vitamin_open = TRUE;            /* the list is all in the next piece */
      g_ptr_array_set_size (found, 0);
      if (open)
        return NULL;
      g_match_info_next (match, NULL);
    }
  if (found->len == 0)
    return NULL;

  GPtrArray *units = g_ptr_array_new_with_free_func (g_free);
  g_autofree gchar *head = g_strchomp (g_strndup (text, start));
  const gchar *rest = text + end;
  Cut cut = { VITAMIN_GAP_MS, 0, VITAMIN_FLOOR, VITAMIN_MARGIN_MS };

  if (*head != '\0')
    {
      g_ptr_array_add (units, g_strconcat (head, strchr (",:", head[strlen (head) - 1])
                                                 ? "" : ",", NULL));
      g_array_append_val (cuts, cut);
      cut.head = VITAMIN_FLOOR;
    }
  for (guint i = 0; i < found->len; i++)
    {
      GString *item_text = g_string_new (g_ptr_array_index (found, i));

      /* "PP" comes as one word, "пэп+э" */
      g_string_replace (item_text, "пэп+э", "п+э п+э", 0);
      g_string_replace (item_text, "пэпэ", "пэ пэ", 0);

      g_autofree gchar *letters = g_string_free (item_text, FALSE);
      g_autofree gchar *longer = long_letter (letters);

      if (i + 1 < found->len)
        g_ptr_array_add (units, g_strconcat (longer, ",", NULL));
      else if (!has_words (rest) && g_str_has_suffix (rest, ","))
        {
          vitamin_open = TRUE;
          g_ptr_array_add (units, g_strconcat (longer, ",", NULL));
        }
      else
        {
          /* the last one goes on with the rest of the sentence */
          cut.trail_ms = 0;
          cut.tail = 0;
          g_ptr_array_add (units, g_strconcat (longer, *rest != '\0' ? rest : ".", NULL));
        }
      g_array_append_val (cuts, cut);
      cut.head = VITAMIN_FLOOR;
    }
  return units;
}

/* a letter unit with the name "и" made long: alone it is too short to hear */
static gchar *
long_i (const gchar *unit)
{
  static GRegex *re;

  if (g_once_init_enter_pointer (&re))
    g_once_init_leave_pointer (&re, g_regex_new ("(?<![а-яё\\x{301}])и\\x{301}?(?=[.!?,:;]*$)",
                                                 G_REGEX_CASELESS, 0, NULL));
  return g_regex_replace_literal (re, unit, -1, 0, "ии\xcc\x81", 0, NULL);
}

/* tiny-voca's male voice squeezes a one-syllable word that ends a sentence
 * ("в парк" is heard as "в прк"); with a comma for the period the vowel is
 * long enough (chosen by ear 2026-12-26).  NULL: @text does not end so */
static gchar *
comma_for_period (const gchar *text)
{
#define CONSONANTS "[бвгджзйклмнпрстфхцчшщъь]*"
  static GRegex *re;

  if (g_once_init_enter_pointer (&re))
    g_once_init_leave_pointer (&re, g_regex_new ("(\\s" CONSONANTS "\\+?[аеёиоуыэюя]\\x{301}?"
                                                 CONSONANTS ")\\.\\s*$",
                                                 G_REGEX_CASELESS, 0, NULL));
  if (!g_regex_match (re, text, 0, NULL))
    return NULL;
  return g_regex_replace (re, text, -1, 0, "\\1,", 0, NULL);
#undef CONSONANTS
}

/* how many of the @n samples are left with at most @ms of silence at the end */
static gsize
tail_end (const float *s, gsize n, int rate, int ms)
{
  float peak = 0;
  gsize end = n;

  for (gsize i = 0; i < n; i++)
    peak = MAX (peak, fabsf (s[i]));
  while (end > 0 && fabsf (s[end - 1]) <= peak / 100)
    end--;
  return MIN (n, end + (gsize) rate * ms / 1000);
}

/* >= 0 while a unit of a spelled run is synthesized: its trailing silence */
static int unit_trail_ms = -1;
/* > 0: cut that end of the unit at this part of the loudest 5 ms frame */
static float unit_head_floor, unit_tail_floor;
static int unit_margin_ms;       /* 0: EDGE_MS */

/* the first (or with @last the last) sample of the frames of @s louder than
 * @ratio of the loudest one */
static gsize
loud_edge (const float *s, gsize n, int rate, float ratio, gboolean last)
{
  gsize step = MAX (rate / 200, 1), first = n, end = 0;
  float top = 0;

  for (int pass = 0; pass < 2; pass++)
    for (gsize at = 0; at < n; at += step)
      {
        float sum = 0;
        gsize len = MIN (step, n - at);

        for (gsize k = at; k < at + len; k++)
          sum += s[k] * s[k];
        sum = sqrtf (sum / len);
        if (pass == 0)
          top = MAX (top, sum);
        else if (sum > top * ratio)
          {
            first = MIN (first, at);
            end = at + len;
          }
      }
  return last ? end : first;
}

/* @s without the silence at its ends, and @trail_ms of silence after it */
static GArray *
unit_audio (const float *s, gsize n, int rate, int trail_ms)
{
  GArray *out = g_array_sized_new (FALSE, TRUE, sizeof (float), n);
  gsize margin = (gsize) rate * (unit_margin_ms > 0 ? unit_margin_ms : EDGE_MS) / 1000;
  gsize from = 0, to = n;
  float peak = 0, quiet;

  for (gsize k = 0; k < n; k++)
    peak = MAX (peak, ABS (s[k]));
  quiet = peak / 100;
  while (from < n && ABS (s[from]) <= quiet)
    from++;
  while (to > from && ABS (s[to - 1]) <= quiet)
    to--;
  if (unit_head_floor > 0)
    from = loud_edge (s, n, rate, unit_head_floor, FALSE);
  if (unit_tail_floor > 0)
    to = loud_edge (s, n, rate, unit_tail_floor, TRUE);
  from = from > margin ? from - margin : 0;
  to = MAX (MIN (to + margin, n), from);
  g_array_append_vals (out, s + from, to - from);
  /* a cut through sound clicks */
  gsize fade = MIN ((gsize) rate * 8 / 1000, out->len / 2);
  float *o = (float *) out->data;

  for (gsize k = 0; k < fade; k++)
    {
      if (unit_head_floor > 0)
        o[k] *= (float) k / fade;
      if (unit_tail_floor > 0)
        o[out->len - 1 - k] *= (float) k / fade;
    }
  g_array_set_size (out, out->len + (gsize) rate * trail_ms / 1000);
  return out;
}

static int unit_tail_ms = -1;   /* the most silence left at the end; -1: as it is */

/* @text with a quotation mark between "е" and "а" if it starts with these two
 * letters as words of their own (stressed or not); NULL otherwise */
static gchar *
part_initials (const gchar *text)
{
  const gchar *p = text, *a;

  while (*p != '\0' && !g_unichar_isalpha (g_utf8_get_char (p)))
    p = g_utf8_next_char (p);
  if (!g_str_has_prefix (p, "е") && !g_str_has_prefix (p, "Е"))
    return NULL;
  p = g_utf8_next_char (p);
  if (g_str_has_prefix (p, "\u0301"))
    p = g_utf8_next_char (p);
  if (*p != ' ')
    return NULL;
  a = ++p;
  if (!g_str_has_prefix (p, "а") && !g_str_has_prefix (p, "А"))
    return NULL;
  p = g_utf8_next_char (p);
  if (g_str_has_prefix (p, "\u0301"))
    p = g_utf8_next_char (p);
  if (g_unichar_isalpha (g_utf8_get_char (p)))
    return NULL;
  return g_strdup_printf ("%.*s\"%s", (int) (a - text), text, a);
}

/* @text with "antidepressant" as "anti-depressant"; NULL if it has none */
static gchar *
hyphen_antidepressant (const gchar *text)
{
  static GRegex *word;

  if (word == NULL)
    word = g_regex_new ("(?<![\\p{L}-])(anti)(?=depressant)", G_REGEX_CASELESS, 0, NULL);
  if (!g_regex_match (word, text, 0, NULL))
    return NULL;
  return g_regex_replace (word, text, -1, 0, "\\1-", 0, NULL);
}

static gboolean
synthesize (Model *m, TtsVoice *tv, const gchar *text, double speed, double tempo,
            gboolean really, GError **error)
{
  GError *nothing = NULL;
  g_autofree gchar *led = m->onset != NULL && *text != *m->onset && !((Voice *) tv->data)->no_onset
                          ? g_strconcat (m->onset, text, NULL) : NULL;
  g_autofree gchar *parted = m->part_ea ? part_initials (text) : NULL;
  /* no model has both an onset and this */
  g_autofree gchar *hyphened = m->hyphen_anti ? hyphen_antidepressant (text) : NULL;
  audiocpp_request *rq = make_request (m, tv, hyphened != NULL ? hyphened
                                       : parted != NULL ? parted
                                       : led != NULL ? led : text, speed, &nothing);
  const float *s;
  gsize n = 0, total = 0;
  int rate = 0;
  gboolean ok = TRUE;
  gint64 t0 = g_get_monotonic_time (), first = 0;
  audiocpp_status stream_st;
  gboolean ok_send = TRUE;

  request_gain = ((Voice *) tv->data)->gain;
  if (rq == NULL)
    {
      /* without an error: no phonemes in the text, nothing to say */
      if (nothing == NULL)
        return TRUE;
      g_propagate_error (error, nothing);
      return FALSE;
    }

  if (!m->streaming)
    {
      audiocpp_result *res = NULL;
      audiocpp_status st;

      ESPEAK_BEGIN ();
      st = audiocpp_session_run (m->ses, rq, &res);
      ESPEAK_END ();
      ok = !api_failed (st, "synthesis", error);
      if (ok && result_audio (res, &s, &n, &rate))
        {
          first = g_get_monotonic_time ();

          g_autoptr (GArray) capped = NULL;
          g_autoptr (GArray) unit = NULL;

          if (strcmp (m->family, "piper_tts") == 0
              && (unit_trail_ms >= 0 || has_spelled_letters (text)))
            {
              capped = cap_pauses (s, n, rate);
              s = (const float *) capped->data;
              n = capped->len;
            }
          if (unit_tail_ms >= 0)
            n = tail_end (s, n, rate, unit_tail_ms);
          if (unit_trail_ms >= 0)
            {
              unit = unit_audio (s, n, rate, unit_trail_ms);
              s = (const float *) unit->data;
              n = unit->len;
            }
          total = n;
          send (m, s, n, rate, really);
        }
      if (res != NULL)
        audiocpp_result_free (res);
      goto done;
    }

  ESPEAK_BEGIN ();
  stream_st = audiocpp_stream_start (m->ses, rq);
  ESPEAK_END ();
  if (api_failed (stream_st, "stream", error))
    {
      ok = FALSE;
      goto done;
    }
  /* a streaming model delivers small pieces about as fast as they play;
   * the sound server starts with the first one and any delay is an
   * underrun (crackle all through the phrase, user 2026-12-21, CPU and GPU).
   * The first cfg_prebuffer seconds are collected and sent together, and
   * more when the model is slower than the speech plays (see
   * prebuffer_ready). */
  GArray *held = g_array_new (FALSE, FALSE, sizeof (float));
  int held_rate = 0;
  glong chars = g_utf8_strlen (text, -1);
  /* the speed is measured from the second piece on: the first one waits for
   * the model to read the text */
  gint64 t1 = 0;
  gsize made1 = 0;
  int pieces = 0;
  gboolean complete = FALSE;

  for (;;)
    {
      audiocpp_event *ev = NULL;
      gboolean final;

      if (really && tts_stopped ())
        break;
      ESPEAK_BEGIN ();
      stream_st = audiocpp_stream_next_event (m->ses, &ev);
      ESPEAK_END ();
      if (api_failed (stream_st, "synthesis", error))
        {
          ok = FALSE;
          break;
        }
      if (ev == NULL)
        break;
      if (result_audio (audiocpp_event_as_result (ev), &s, &n, &rate))
        {
          total += n;
          if (held != NULL)
            {
              g_array_append_vals (held, s, n);
              held_rate = rate;
              gint64 now = g_get_monotonic_time ();
              double made = held->len / (double) rate, producing = (now - t0) / 1e6;
              if (++pieces == 1)
                {
                  t1 = now;
                  made1 = held->len;
                }
              double measured = pieces >= 3 ? (held->len - made1) / (double) rate : made;
              if (pieces >= 3)
                producing = (now - t1) / 1e6;
              /* 0.08 s a character until a piece has been heard out */
              double expected = chars * (m->sec_per_char > 0 ? m->sec_per_char : 0.08);
              double lead = really ? MAX (play_end - now, 0) / 1e6 : 0.0;
              if (held->len > 0
                  && prebuffer_ready (made, producing * made / MAX (measured, 0.001),
                                      expected, lead, tempo))
                {
                  if (first == 0)
                    first = now;
                  DBG ("streaming at %.2f of real time, %.2f s held back",
                       measured / MAX (producing, 0.001), made);
                  if (really)
                    play_end = MAX (play_end, now) + made / tempo * 1e6;
                  ok_send = send (m, (float *) held->data, held->len, rate, really);
                  g_array_free (held, TRUE);
                  held = NULL;
                  if (!ok_send)
                    {
                      audiocpp_event_free (ev);
                      break;
                    }
                }
            }
          else
            {
              if (really)
                play_end += n / (double) rate / tempo * 1e6;
              if (!send (m, s, n, rate, really))
                {
                  audiocpp_event_free (ev);
                  break;
                }
            }
        }
      final = audiocpp_event_is_final (ev);
      audiocpp_event_free (ev);
      if (final)
        {
          complete = TRUE;
          break;
        }
    }
  /* a message shorter than the held-back time */
  if (held != NULL)
    {
      /* not after a failed stream: a cut-off fragment would play before the error */
      if (ok && held->len > 0 && !(really && tts_stopped ()))
        {
          if (first == 0)
            first = g_get_monotonic_time ();
          if (really)
            play_end = MAX (play_end, g_get_monotonic_time ())
                       + held->len / (double) held_rate / tempo * 1e6;
          if (!send (m, (float *) held->data, held->len, held_rate, really)
              && !(really && tts_stopped ()))
            ok = FALSE;
        }
      g_array_free (held, TRUE);
    }
  if (ok && complete && rate > 0 && chars >= 20)
    {
      double one = total / (double) rate / chars;
      m->sec_per_char = m->sec_per_char > 0 ? 0.7 * m->sec_per_char + 0.3 * one : one;
    }
  if (ok && total > 0 && !(really && tts_stopped ()))
    {
      audiocpp_result *res = NULL;
      ESPEAK_BEGIN ();
      audiocpp_stream_finish (m->ses, &res);
      ESPEAK_END ();
      if (res != NULL)
        audiocpp_result_free (res);
    }
  else if (ok && total == 0 && !(really && tts_stopped ()))
    {
      /* a family that streams only its final result */
      audiocpp_result *res = NULL;
      ESPEAK_BEGIN ();
      stream_st = audiocpp_stream_finish (m->ses, &res);
      ESPEAK_END ();
      ok = !api_failed (stream_st, "synthesis", error);
      if (ok && result_audio (res, &s, &n, &rate))
        {
          first = g_get_monotonic_time ();
          total = n;
          send (m, s, n, rate, really);
        }
      if (res != NULL)
        audiocpp_result_free (res);
    }
  /* stopped or failed in the middle: drop the rest */
  ESPEAK_BEGIN ();
  audiocpp_stream_reset (m->ses);
  ESPEAK_END ();

done:
  audiocpp_request_free (rq);
  if (ok && rate > 0)
    DBG ("%.2f s of speech in %.2f s (first audio after %.2f s)%s: %s",
         total / (double) rate, (g_get_monotonic_time () - t0) / 1e6,
         first > 0 ? (first - t0) / 1e6 : 0.0, really ? "" : " (warm-up)", text);
  return ok;
}



/* Silero misreads the last word of a text without a mark at its end ("два
 * гла́за" sounds as "глаза́", listening test 2026-12-25). NULL: there is one */
static gchar *
close_sentence (const gchar *text)
{
  const gchar *end = text + strlen (text);
  gunichar c = 0;

  while (end > text)
    {
      const gchar *prev = g_utf8_prev_char (end);

      c = g_utf8_get_char (prev);
      if (!g_unichar_isspace (c))
        break;
      end = prev;
    }
  if (end == text || !(g_unichar_isalnum (c) || c == '+' || c == 0x301))
    return NULL;
  return g_strdup_printf ("%.*s.", (int) (end - text), text);
}



/* in the worker */
/* @units one by one, each cut and followed by silence as @cuts say */
static gboolean
synthesize_cut (Model *m, TtsVoice *tv, GPtrArray *units, GArray *cuts, double speed,
                double tempo, GError **error)
{
  gboolean ok = TRUE;

  for (guint i = 0; ok && i < units->len && !tts_stopped (); i++)
    {
      Cut *cut = &g_array_index (cuts, Cut, i);

      unit_trail_ms = cut->trail_ms / speed;
      unit_head_floor = cut->head;
      unit_tail_floor = cut->tail;
      unit_margin_ms = cut->margin_ms;
      ok = synthesize (m, tv, g_ptr_array_index (units, i), speed, tempo, TRUE, error);
    }
  unit_trail_ms = -1;
  unit_head_floor = unit_tail_floor = 0;
  unit_margin_ms = 0;
  return ok;
}

static gboolean
audiocpp_speak (const TtsPiece *p, GError **error)
{
  Model *m = p->voice->model;

  if (*p->text == '\0')
    return TRUE;
  request_pitch = p->settings->pitch;
  if (p->first)
    play_end = 0;
  gboolean silero = g_strcmp0 (m->family, "silero_tts") == 0;
  double speed = m->speed ? tts_model_speed (p->settings) : 1.0;
  double tempo = tts_playback_speed (p->settings) / speed;

  if (p->first)
    vitamin_open = FALSE;
  if (!m->streaming && silero)
    {
      g_autoptr (GArray) cuts = g_array_new (FALSE, FALSE, sizeof (Cut));
      g_autoptr (GPtrArray) list = vitamin_units (p->text, cuts);

      if (list != NULL)
        return synthesize_cut (m, p->voice, list, cuts, speed, tempo, error);
    }
  if (!m->streaming && (silero || g_strcmp0 (m->family, "piper_tts") == 0))
    {
      g_autoptr (GArray) trail = g_array_new (FALSE, FALSE, sizeof (int));
      g_autoptr (GArray) letter = g_array_new (FALSE, FALSE, sizeof (gboolean));
      g_autoptr (GPtrArray) units = spelled_units (p->text, trail, letter);

      if (units != NULL)
        {
          gboolean ok = TRUE;

          for (guint i = 0; ok && i < units->len && !tts_stopped (); i++)
            {
              gboolean slow = m->slow_letters && g_array_index (letter, gboolean, i);
              double unit_speed = slow ? speed * LETTER_SPEED : speed;
              g_autofree gchar *unit = slow ? long_i (g_ptr_array_index (units, i))
                                            : g_strdup (g_ptr_array_index (units, i));

              unit_trail_ms = g_array_index (trail, int, i) / unit_speed;
              ok = synthesize (m, p->voice, unit, unit_speed, tempo, TRUE, error);
            }
          unit_trail_ms = -1;
          return ok;
        }

      g_autoptr (GArray) cuts = g_array_new (FALSE, FALSE, sizeof (Cut));
      g_autoptr (GPtrArray) apart = ai_units (p->text, cuts, silero);

      if (apart != NULL)
        return synthesize_cut (m, p->voice, apart, cuts, speed, tempo, error);
    }

  g_autofree gchar *closed = NULL;
  if (silero)
    closed = close_sentence (p->text);
  else if (g_strcmp0 (m->family, "tiny_voca_ru") == 0 && g_strcmp0 (p->voice->gender, "male") == 0)
    closed = comma_for_period (p->text);
  /* the comma brings 0.3 s of silence after it, the period 0.06 s */
  unit_tail_ms = !silero && closed != NULL ? 60 : -1;
  gboolean ok = synthesize (m, p->voice, closed != NULL ? closed : p->text, speed, tempo,
                            TRUE, error);
  unit_tail_ms = -1;
  return ok;
}



static void
audiocpp_close (void)
{
  if (registry != NULL)
    audiocpp_registry_free (registry);
  registry = NULL;
  audiocpp_log_set (NULL, NULL);
}



/* the back end and the library, for the verdict of the test load */
static gchar *
audiocpp_probe_salt (void)
{
  return g_strdup_printf ("%s %d %s abi %u", cfg_backend, cfg_device,
                          audiocpp_build_version (), audiocpp_abi_version ());
}

/* the model file, for the test load in a child process */
static const gchar *
audiocpp_model_path (gpointer model)
{
  return ((Model *) model)->path;
}



/* in the worker, the model loaded: a model with stress=... gets the
 * stress marks of the dictionaries (tiny-voca-ru reads "+"); the others
 * the defaults */
static void
audiocpp_text_profile (const TtsVoice *voice, TtsTextProfile *p)
{
  const Model *m = voice->model;

  /* many voices read "синтез" soft; those with the respelling below have the
   * same dictionary there */
  p->hard_e = TRUE;
  if (m->stress != RU_STRESS_NONE)
    {
      p->stress = TRUE;
      p->mark = m->stress;
      /* espeak-ng reads the acute: its word exceptions need the respelling.
       * So does Supertonic 3, which reads a marked word letter by letter
       * (listening test 2026-12-23); TeraTTS has a phonemizer of its own.
       * Decided here, not in the ini: a downloaded model keeps its old copy */
      p->respell = m->stress == RU_STRESS_ACUTE && m->family != NULL
                   && (strcmp (m->family, "piper_tts") == 0 || strcmp (m->family, "kokoro_tts") == 0
                       || (strcmp (m->family, "supertonic") == 0 && !m->tera));
      /* "како́й-то" from espeak-ng has a stressed "то" (listening test 2026-12-26) */
      p->join_particles = p->respell && strcmp (m->family, "supertonic") != 0;
      /* Supertonic says "откро́йте" as "аткрайте" (listening test 2026-12-24) */
      p->unmark_oj = p->respell && strcmp (m->family, "supertonic") == 0;
      /* Silero reads an unmarked "он" as "ан" (listening test 2026-12-23) */
      p->mono_o = m->family != NULL && strcmp (m->family, "silero_tts") == 0;
      /* tiny-voca says "в парк" as "в прк": unmarked, the vowel is shorter by a
       * third to a half (measured 2026-12-25; "прк" heard by ear) */
      p->mono = m->family != NULL && strcmp (m->family, "tiny_voca_ru") == 0;
      /* and runs the words together across a comma (listening test 2026-12-26) */
      p->comma_pause = p->mono;
      /* the Russian Kokoro was trained on lower-case text (misaki) */
      p->lowercase = m->family != NULL && strcmp (m->family, "kokoro_tts") == 0 && !m->kokoro;
    }
}

const TtsEngine tts_engine = {
  .name = "sd_audiocpp",
  .prefix = "Audiocpp",
  .max_models = 1,
  .idle_timeout = 300,
  .first_chunk = 40,
  .setup = audiocpp_setup,
  .config = audiocpp_config,
  .init = audiocpp_init,
  .load = audiocpp_load,
  .unload = audiocpp_unload,
  .model_path = audiocpp_model_path,
  .probe_salt = audiocpp_probe_salt,
  .speak = audiocpp_speak,
  .text_profile = audiocpp_text_profile,
  .close = audiocpp_close,
};
