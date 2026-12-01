#pragma once

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ChiakiLogLevel
{
    CHIAKI_LOG_DEBUG = 0,
    CHIAKI_LOG_VERBOSE,
    CHIAKI_LOG_INFO,
    CHIAKI_LOG_WARNING,
    CHIAKI_LOG_ERROR,
} ChiakiLogLevel;

typedef void (*ChiakiLogCallback)(ChiakiLogLevel level, const char *msg, void *user);

typedef struct ChiakiLog
{
    void *user;
    ChiakiLogCallback callback;
    unsigned int levels;
} ChiakiLog;

void chiaki_log_init(ChiakiLog *log, unsigned int levels,
                     ChiakiLogCallback callback, void *user);

#ifdef __cplusplus
}
#endif

/* The tests do not exercise the holepunch device path. */
#define CHIAKI_LOGW(log, ...) do { (void)(log); } while (0)
