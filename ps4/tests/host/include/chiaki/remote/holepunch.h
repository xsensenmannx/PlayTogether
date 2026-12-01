#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <chiaki/common.h>
#include <chiaki/log.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ChiakiHolepunchConsoleType
{
    CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS4 = 0,
    CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5,
} ChiakiHolepunchConsoleType;

typedef struct ChiakiHolepunchDeviceInfo
{
    char device_name[32];
    uint8_t device_uid[32];
    bool remoteplay_enabled;
} ChiakiHolepunchDeviceInfo;

ChiakiErrorCode chiaki_holepunch_list_devices(
    const char *token, ChiakiHolepunchConsoleType console_type,
    ChiakiHolepunchDeviceInfo **devices, size_t *device_count,
    ChiakiLog *log);

void chiaki_holepunch_free_device_list(ChiakiHolepunchDeviceInfo **devices);

#ifdef __cplusplus
}
#endif
