/*
 * Host stubs for offline verification of psn.cpp.
 *
 * Only the local PSN preflight path is exercised. Network, holepunch, logging
 * and Orbis output are deliberately inert here.
 */

#include "log.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <chiaki/base64.h>
#include <chiaki/common.h>
#include <chiaki/log.h>
#include <chiaki/remote/holepunch.h>

#include <curl/curl.h>
#include <json-c/json.h>

extern "C" uint64_t sceKernelGetProcessTime(void)
{
    return 0;
}

extern "C" const char *chiaki_error_string(ChiakiErrorCode code)
{
    (void)code;
    return "host test error";
}

extern "C" void chiaki_log_init(ChiakiLog *log, unsigned int levels,
                                ChiakiLogCallback callback, void *user)
{
    (void)log;
    (void)levels;
    (void)callback;
    (void)user;
}

static int base64_value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

/*
 * This mirrors the part of chiaki_base64_decode() that the account-ID check
 * relies on: whitespace is ignored, '=' ends the payload, and decoded bytes
 * are written only while the caller's buffer has room.
 */
extern "C" ChiakiErrorCode chiaki_base64_decode(const char *in, size_t in_size,
                                                uint8_t *out, size_t *out_size)
{
    if (!in || !out || !out_size)
        return CHIAKI_ERR_INVALID_DATA;

    size_t capacity = *out_size;
    size_t used = 0;
    uint32_t bits = 0;
    int bit_count = 0;

    for (size_t index = 0; index < in_size; index++)
    {
        unsigned char c = (unsigned char)in[index];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            continue;
        if (c == '=')
            break;

        int value = base64_value(c);
        if (value < 0)
            return CHIAKI_ERR_INVALID_DATA;

        bits = (bits << 6) | (uint32_t)value;
        bit_count += 6;
        if (bit_count >= 8)
        {
            bit_count -= 8;
            if (used >= capacity)
                return CHIAKI_ERR_BUF_TOO_SMALL;
            out[used++] = (uint8_t)((bits >> bit_count) & 0xff);
        }
    }

    if (bit_count >= 6)
        return CHIAKI_ERR_INVALID_DATA;

    *out_size = used;
    return CHIAKI_ERR_SUCCESS;
}

extern "C" ChiakiErrorCode chiaki_holepunch_list_devices(
    const char *token, ChiakiHolepunchConsoleType console_type,
    ChiakiHolepunchDeviceInfo **devices, size_t *device_count,
    ChiakiLog *log)
{
    (void)token;
    (void)console_type;
    (void)log;
    if (devices)
        *devices = 0;
    if (device_count)
        *device_count = 0;
    return CHIAKI_ERR_UNINITIALIZED;
}

extern "C" void chiaki_holepunch_free_device_list(
    ChiakiHolepunchDeviceInfo **devices)
{
    if (devices)
        *devices = 0;
}

extern "C" CURL *curl_easy_init(void)
{
    return 0;
}

extern "C" CURLcode curl_easy_setopt(CURL *curl, CURLoption option, ...)
{
    (void)curl;
    (void)option;
    return CURLE_OK;
}

extern "C" CURLcode curl_easy_perform(CURL *curl)
{
    (void)curl;
    return CURLE_COULDNT_CONNECT;
}

extern "C" CURLcode curl_easy_getinfo(CURL *curl, CURLINFO info, ...)
{
    (void)curl;
    (void)info;
    return CURLE_OK;
}

extern "C" void curl_easy_cleanup(CURL *curl)
{
    (void)curl;
}

extern "C" const char *curl_easy_strerror(CURLcode code)
{
    (void)code;
    return "host test curl";
}

extern "C" char *curl_easy_escape(CURL *curl, const char *string, int length)
{
    (void)curl;
    (void)string;
    (void)length;
    return 0;
}

extern "C" void curl_free(void *ptr)
{
    (void)ptr;
}

extern "C" struct curl_slist *curl_slist_append(struct curl_slist *list,
                                                  const char *string)
{
    (void)string;
    return list;
}

extern "C" void curl_slist_free_all(struct curl_slist *list)
{
    (void)list;
}

extern "C" CURLcode curl_global_init(long flags)
{
    (void)flags;
    return CURLE_OK;
}

extern "C" json_object *json_tokener_parse(const char *text)
{
    (void)text;
    return 0;
}

extern "C" int json_object_object_get_ex(const json_object *object,
                                         const char *key, json_object **value)
{
    (void)object;
    (void)key;
    if (value)
        *value = 0;
    return 0;
}

extern "C" enum json_type json_object_get_type(const json_object *object)
{
    (void)object;
    return json_type_null;
}

extern "C" const char *json_object_get_string(json_object *object)
{
    (void)object;
    return "";
}

extern "C" int json_object_put(json_object *object)
{
    (void)object;
    return 0;
}

void rp_log_init()
{
}

void rp_log_close()
{
}

void rp_log_add_secret(const char *secret)
{
    (void)secret;
}

void rp_log_write(const char *tag, const char *format, ...)
{
    (void)tag;
    (void)format;
}
