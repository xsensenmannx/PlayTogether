#pragma once

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

ChiakiErrorCode chiaki_base64_decode(const char *in, size_t in_size,
                                     uint8_t *out, size_t *out_size);

#ifdef __cplusplus
}
#endif
