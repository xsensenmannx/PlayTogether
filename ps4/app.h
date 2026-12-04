/*
 * Play Together - gemeinsame Typen und Zustand.
 *
 * Die App ist ein nativer PS4-Client fuer einen PS5-Host. Sie spricht das
 * Remote-Play-Protokoll ueber libchiaki und bringt Decoder, Audio, Eingabe,
 * Oberflaeche und Host-Speicher selbst mit.
 */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include <string>
#include <vector>
#include <atomic>
#include <mutex>

#include <orbis/libkernel.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include <orbis/AudioOut.h>
#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/Net.h>

#define RP_VERSION "0.6.1"
#define RP_TITLE_ID "BREW00091"
#define RP_DATA_DIR "/data/ps4remoteplay"
#define RP_HOSTS_FILE RP_DATA_DIR "/hosts.txt"
#define RP_SETTINGS_FILE RP_DATA_DIR "/settings.ini"
#define RP_PSN_TOKEN_FILE RP_DATA_DIR "/psn_token.txt"
#define RP_LOG_FILE RP_DATA_DIR "/rp.log"
#define RP_CA_FILE RP_DATA_DIR "/cacert.pem"
#define RP_PSN_TOKEN_MAX 4096
#define RP_PSN_DUID_MAX 65

#define RP_UI_WIDTH 1920
#define RP_UI_HEIGHT 1080

/* Grenzen, die auch in der Statuszeile und im Speicher verwendet werden. */
#define RP_MAX_HOSTS 6
#define RP_ACCOUNT_B64_MAX 64

struct RpColor
{
    unsigned char r;
    unsigned char g;
    unsigned char b;
};

struct RpHost
{
    char name[64];
    char address[64];
    uint8_t regist_key[16];
    uint8_t morning[16];
    uint8_t server_mac[6];
    bool remote;                 /* PS5 ueber PSN/Holepunch statt LAN */
    char duid[RP_PSN_DUID_MAX];  /* 32 Byte Console-UID als Hex */
    bool valid;
};

struct RpSettings
{
    int width;
    int height;
    int fps;
    int bitrate_mbps;
    int volume;
    char account_id_b64[RP_ACCOUNT_B64_MAX];
    /* Play Together: letzter Host und Gastname, damit der naechste Beitritt
     * nur noch eine Bestaetigung braucht. */
    char join_address[192];
    char join_name[40];
    char join_code[80];
};

/* Eine kleine, feste Sammlung von Hilfsfunktionen, damit die UI keine
 * C++-Streams oder Locale-Funktionen braucht. */
static inline int rp_strlen(const char *text)
{
    return text ? (int)strlen(text) : 0;
}

static inline void rp_copy(char *dst, size_t capacity, const char *src)
{
    if (capacity == 0)
        return;
    if (!src)
    {
        dst[0] = 0;
        return;
    }
    size_t length = strlen(src);
    if (length >= capacity)
        length = capacity - 1;
    memcpy(dst, src, length);
    dst[length] = 0;
}

static inline void rp_append(char *buffer, size_t capacity, const char *text)
{
    size_t used = strlen(buffer);
    if (used >= capacity - 1)
        return;
    rp_copy(buffer + used, capacity - used, text);
}

static inline void rp_append_hex(char *buffer, size_t capacity, const uint8_t *data, size_t size)
{
    static const char digits[] = "0123456789abcdef";
    for (size_t index = 0; index < size; index++)
    {
        char pair[3];
        pair[0] = digits[data[index] >> 4];
        pair[1] = digits[data[index] & 15];
        pair[2] = 0;
        rp_append(buffer, capacity, pair);
    }
}

static inline int rp_hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static inline bool rp_parse_hex(const char *text, uint8_t *out, size_t size)
{
    if (rp_strlen(text) < (int)(size * 2))
        return false;
    for (size_t index = 0; index < size; index++)
    {
        int high = rp_hex_value(text[index * 2]);
        int low = rp_hex_value(text[index * 2 + 1]);
        if (high < 0 || low < 0)
            return false;
        out[index] = (uint8_t)((high << 4) | low);
    }
    return true;
}

static inline uint32_t rp_now_ms()
{
    return (uint32_t)(sceKernelGetProcessTime() / 1000ULL);
}
