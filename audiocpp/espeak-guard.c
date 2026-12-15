/*
 * espeak-guard - starts espeak-ng once for a whole process
 *
 * libaudiocpp (Piper) calls espeak_Initialize() every time it creates its
 * phonemizer, and sd_audiocpp's Kokoro front end calls it too.  espeak-ng
 * does not survive a second initialisation: translators created before it
 * keep pointers into the phoneme tables it has just replaced, and later
 * calls run into garbage ("Invalid instruction ... for phoneme", SIGSEGV in
 * espeak_TextToPhonemes), as soon as other threads reuse the freed memory.
 *
 * This library stands between: libaudiocpp is pointed at it
 * (piper_tts.espeak_library_path), sd_audiocpp starts its own front end
 * through linuxtts_espeak_initialize().  The first call initialises the real
 * engine, the later ones return its sample rate.  Terminate does nothing: the
 * engine lives as long as the process.  The other calls pass through.
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stddef.h>

#define EXPORT __attribute__ ((visibility ("default")))

static pthread_mutex_t guard_lock = PTHREAD_MUTEX_INITIALIZER;
static void *engine;
static int sample_rate;

static void *
real (const char *name)
{
  if (engine == NULL)
    engine = dlopen ("libespeak-ng.so.1", RTLD_NOW | RTLD_NODELETE);
  return engine != NULL ? dlsym (engine, name) : NULL;
}

EXPORT int
linuxtts_espeak_initialize (int output, int buflength, const char *path, int options)
{
  int (*init) (int, int, const char *, int);
  int rate;

  pthread_mutex_lock (&guard_lock);
  rate = sample_rate;
  if (rate <= 0)
    {
      init = (int (*) (int, int, const char *, int)) real ("espeak_Initialize");
      rate = init != NULL ? init (output, buflength, path, options) : -1;
      if (rate > 0)
        sample_rate = rate;
    }
  pthread_mutex_unlock (&guard_lock);
  return rate;
}

EXPORT int
espeak_Initialize (int output, int buflength, const char *path, int options)
{
  return linuxtts_espeak_initialize (output, buflength, path, options);
}

EXPORT int
espeak_Terminate (void)
{
  return 0;
}

EXPORT int
espeak_SetVoiceByName (const char *name)
{
  int (*f) (const char *) = (int (*) (const char *)) real ("espeak_SetVoiceByName");

  return f != NULL ? f (name) : -1;
}

EXPORT const char *
espeak_TextToPhonemes (const void **textptr, int textmode, int phonememode)
{
  const char *(*f) (const void **, int, int)
    = (const char *(*) (const void **, int, int)) real ("espeak_TextToPhonemes");

  return f != NULL ? f (textptr, textmode, phonememode) : NULL;
}
