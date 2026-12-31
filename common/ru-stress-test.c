/*
 * ru-stress-test - words the dictionary alone would stress wrong: compounds
 * stressed as one word, unstressed prepositions, rare first variants
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <unistd.h>

#include "ru-respell.h"
#include "ru-stress.h"

/* sorted by key, as ru_stress_new () expects */
static const char dictionary[] =
  "все\tвсе́,всё\n"
  "все-таки\tвсё-таки\n"
  "летний\tле́тний\n"
  "мерный\tме́рный\n"
  "моему\tмоему́\n"
  "обо\tобо́\n"
  "по-моему\tпо-мо́ему\n"
  "рублевый\tрублёвый\n"
  "самое\tсамоё,са́мое\n"
  "таки\tтаки́,та́ки\n"
  "юго\tю́го\n";

static const char *const cases[][2] = {
  { "по-моему", "по-мо́ему" },
  { "По-моему, по моему.", "По-мо́ему, по моему́." },
  { "все-таки и всё-таки", "всё-таки и всё-таки" },
  { "он-таки", "он-таки" },
  { "он таки", "он та́ки" },
  { "обо мне", "обо мне" },
  { "самое", "са́мое" },
  { "самоё", "самоё" },
  { "юго-моему", "ю́го-моему́" },
  { "по-юго", "по-ю́го" },
  { "кардиотоксичен", "кардиотокси́чен" },
  { "гепатотоксический", "гепатотокси́ческий" },
  { "сертралина и циталопрама", "сертрали́на и циталопра́ма" },
  { "деметилируются", "деметили́руются" },
  { "трёхсот и четырёхсот", "трёхсо́т и четырёхсо́т" },
  { "трёмстам, о четырёхстах", "трёмста́м, о четырёхста́х" },
  { "трёхлетний, трехлетний", "трёхле́тний, трёхле́тний" },
  { "четырёхмерный", "четырёхме́рный" },
  { "трёхрублёвый", "трёхрублёвый" },
  { "тремя, трёхгранник", "тремя, трёхгранник" },
};

static const char *const mono_cases[][2] = {
  { "Мы пошли в парк и в лес.", "М+ы пошли в п+арк и в л+ес." },
  { "Мы пошли в парк.", "М+ы пошли в п+арк." },
  { "Парк, лес и луг", "П+арк, л+ес и л+уг" },
  { "Он врач, а она нет!", "+Он вр+ач, а она н+ет!" },
  { "Он не был на дне, а на мне нет ни дня.", "+Он не б+ыл на дн+е, а на мн+е н+ет ни дн+я." },
  { "Вот наш «дом»: тут.", "В+от н+аш «д+ом»: т+ут." },
  { "Кот — зверь", "К+от — зв+ерь" },
  { "кот - зверь", "к+от - зв+ерь" },
  { "Ну что же? Да ты что ли…", "Н+у чт+о же? Да т+ы чт+о ли…" },
  { "кто-то, из-за, 2-я.", "кто-то, из-за, 2-я." },
  { "и, но, а. Это буква А.", "и, но, +а. Это буква +А." },
  { "в п+арк. в па\xcc\x81рк.", "в п+арк. в па\xcc\x81рк." },
  { "Я за, всё.", "+Я з+а, вс+ё." },
  { "в парк у дома", "в п+арк у дома" },
};

/* ru_join_particles() */
static const char *const particle_cases[][2] = {
  { "из-за ме\xcc\x81" "лочи", "иззаме\xcc\x81" "лочи" },
  { "Из-за гор и из-за них", "Иззаго\xcc\x81" "р и иззани\xcc\x81" "х" },
  { "из-за 5 минут, из-за, из-за угла", "из-за 5 минут, из-за, из-за угла" },
  { "како\xcc\x81" "й-то", "како\xcc\x81" "йто" },
  { "Кто-то что-то", "Кто\xcc\x81" "то что\xcc\x81" "то" },
  { "дава\xcc\x81" "й-ка", "дава\xcc\x81" "йка" },
  { "кто\xcc\x81" "-нибу\xcc\x81" "дь", "кто\xcc\x81" "нибудь" },
  { "когда\xcc\x81" "-либо", "когда\xcc\x81" "либо" },
  { "гвоздь-то, по\xcc\x81" "езд-то", "гво\xcc\x81" "стьто, по\xcc\x81" "естто" },
  { "ещё-то", "ещёто" },
  { "из-за угла, то-то, Ивано-Франковск, кое-кто", "из-за угла, то\xcc\x81" "то, Ивано-Франковск, кое-кто" },
  { "ко\xcc\x81" "е-како\xcc\x81" "й-то-с", "ко\xcc\x81" "е-како\xcc\x81" "йто-с" },
  { "Петрова-то, MP3-то, что-тогда", "Петрова-то, MP3-то, что-тогда" },
};

int
main (void)
{
  gchar *path = NULL;
  GError *error = NULL;
  int fd = g_file_open_tmp ("ru-stress-XXXXXX.tsv", &path, &error), failed = 0;
  RuStress *s;

  g_assert_no_error (error);
  close (fd);
  g_file_set_contents (path, dictionary, -1, &error);
  g_assert_no_error (error);
  s = ru_stress_new (path, &error);
  g_assert_no_error (error);
  for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
    {
      gchar *got = ru_stress_apply (s, cases[i][0], RU_STRESS_ACUTE);

      if (g_strcmp0 (got, cases[i][1]) != 0)
        g_printerr ("%s: %s, expected %s\n", cases[i][0], got, cases[i][1]), failed++;
      g_free (got);
    }
  {
    gchar *got = ru_pauses ("Кот (рыжий) — зверь, а пёс — друг", FALSE, FALSE);

    if (g_strcmp0 (got, "Кот (рыжий); зверь, а пёс, друг") != 0)
      g_printerr ("ru_pauses: %s\n", got), failed++;
    g_free (got);
  }
  for (guint i = 0; i < G_N_ELEMENTS (mono_cases); i++)
    {
      gchar *got = ru_stress_mono (mono_cases[i][0], RU_STRESS_PLUS);

      if (g_strcmp0 (got, mono_cases[i][1]) != 0)
        g_printerr ("%s: %s, expected %s\n", mono_cases[i][0], got, mono_cases[i][1]), failed++;
      g_free (got);
    }
  for (guint i = 0; i < G_N_ELEMENTS (particle_cases); i++)
    {
      gchar *got = ru_join_particles (particle_cases[i][0]);

      if (g_strcmp0 (got, particle_cases[i][1]) != 0)
        g_printerr ("%s: %s, expected %s\n", particle_cases[i][0], got, particle_cases[i][1]), failed++;
      g_free (got);
    }
  ru_stress_free (s);
  g_unlink (path);
  g_free (path);
  return failed != 0;
}
