#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ChiakiErrorCode
{
    CHIAKI_ERR_SUCCESS = 0,
    CHIAKI_ERR_INVALID_DATA,
    CHIAKI_ERR_BUF_TOO_SMALL,
    CHIAKI_ERR_UNINITIALIZED,
    CHIAKI_ERR_MEMORY,
    CHIAKI_ERR_THREAD,
} ChiakiErrorCode;

const char *chiaki_error_string(ChiakiErrorCode code);

#ifdef __cplusplus
}
#endif

#define CHIAKI_EXPORT
