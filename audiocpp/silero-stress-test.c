/*
 * silero-stress-test - the stress stage with TextStressHomographs silero
 *
 *   silero-stress-test DICT.tsv MODEL.gguf plus|acute|none < lines > out
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "silero-stress.h"
#include "tts-stress.h"

int
main (int argc, char **argv)
{
  TtsStressConfig c;
  TtsStress *s;
  audiocpp_registry *reg = NULL;
  SileroStress *ss;
  RuStressMark mark = RU_STRESS_PLUS;
  char *line = NULL;
  size_t cap = 0;
  ssize_t n;

  if (argc < 4)
    return 2;
  if (strcmp (argv[3], "acute") == 0)
    mark = RU_STRESS_ACUTE;
  else if (strcmp (argv[3], "none") == 0)
    mark = RU_STRESS_NONE;
  if (audiocpp_registry_create (NULL, &reg) != AUDIOCPP_OK)
    return 1;
  ss = silero_stress_new (reg, argv[2], 2);
  tts_stress_set_silero (silero_stress_resolve, ss);
  tts_stress_config_init (&c, TRUE, mark);
  tts_stress_config_parse (&c, "TextStressDictionary", argv[1]);
  tts_stress_config_parse (&c, "TextStressHomographs", "silero");
  s = tts_stress_new (&c);
  while ((n = getline (&line, &cap, stdin)) > 0)
    {
      gchar *r;

      if (line[n - 1] == '\n')
        line[--n] = '\0';
      r = tts_stress_apply (s, line, "ru");
      puts (r);
      g_free (r);
    }
  tts_stress_free (s);
  silero_stress_free (ss);
  return 0;
}
