/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The functions for paths of the Ability Kit of OpenHarmony that SDL uses. */
#ifndef fake_application_context_h_
#define fake_application_context_h_

#include <stdint.h>

typedef enum
{
    ABILITY_RUNTIME_ERROR_CODE_NO_ERROR = 0,
    ABILITY_RUNTIME_ERROR_CODE_PARAM_INVALID = 401
} AbilityRuntime_ErrorCode;

/* These fail with ABILITY_RUNTIME_ERROR_CODE_PARAM_INVALID if the buffer is too small */
AbilityRuntime_ErrorCode OH_AbilityRuntime_ApplicationContextGetFilesDir(char *buffer, int32_t bufferSize, int32_t *writeLength);
AbilityRuntime_ErrorCode OH_AbilityRuntime_ApplicationContextGetCacheDir(char *buffer, int32_t bufferSize, int32_t *writeLength);
AbilityRuntime_ErrorCode OH_AbilityRuntime_ApplicationContextGetBundleName(char *buffer, int32_t bufferSize, int32_t *writeLength);

#endif /* fake_application_context_h_ */
