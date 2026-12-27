/*
 * acpp - libaudiocpp for the text stages, loaded with dlopen on the first use:
 * every module can use a text model and none needs the library
 *
 * Copyright (C) 2026 Grigory Tuboltsev
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ACPP_H
#define ACPP_H

#include <audiocpp.h>
#include <glib.h>

/* the functions of audiocpp.h used by the text stages */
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
} AcppApi;

/* NULL when the library is not there (package libaudiocpp-tts): it is looked
 * for in its private directory, then in the library path.  Thread-safe. */
const AcppApi *acpp_api (void);

#endif
