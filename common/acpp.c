/*
 * acpp - libaudiocpp with dlopen (see acpp.h)
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "acpp.h"

#include <dlfcn.h>

#ifndef ACPP_LIBDIR
#define ACPP_LIBDIR "/usr/lib/linux-tts/audiocpp"
#endif

static gboolean
open_library (AcppApi *api)
{
  const gchar *names[] = { ACPP_LIBDIR "/libaudiocpp.so.0", "libaudiocpp.so.0", NULL };
  void *h = NULL;

  for (int i = 0; names[i] != NULL && h == NULL; i++)
    h = dlopen (names[i], RTLD_NOW | RTLD_LOCAL);
  if (h == NULL)
    return FALSE;
#define SYM(n) (api->n = dlsym (h, #n)) != NULL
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
  return TRUE;
}

const AcppApi *
acpp_api (void)
{
  static AcppApi api;
  static gsize state;   /* 1 loaded, 2 not there */

  if (g_once_init_enter (&state))
    g_once_init_leave (&state, open_library (&api) ? 1 : 2);
  return state == 1 ? &api : NULL;
}
