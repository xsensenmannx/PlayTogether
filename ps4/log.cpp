#include "log.h"

#include "app.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define RP_LOG_LINE_MAX 4096
#define RP_LOG_SECRETS 8

static FILE *log_file = 0;
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
static char log_secrets[RP_LOG_SECRETS][RP_PSN_TOKEN_MAX];
static size_t log_secret_lengths[RP_LOG_SECRETS];
static int log_secret_count = 0;

static bool is_base64url(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_';
}

static bool is_opaque_token_char(char c)
{
    return is_base64url(c) || c == '+' || c == '/' || c == '=';
}

/* Erkennt JWTs (eyJ...), damit auch ein noch nicht registrierter Token nicht
 * im Klartext landet. */
static size_t jwt_length(const char *text)
{
    if (strncmp(text, "eyJ", 3) != 0)
        return 0;
    size_t length = 3;
    int dots = 0;
    while (text[length])
    {
        char c = text[length];
        if (is_base64url(c) || c == '.')
        {
            if (c == '.')
                dots++;
            length++;
            continue;
        }
        break;
    }
    return dots >= 2 && length >= 20 ? length : 0;
}

static void append_text(char *dst, size_t size, size_t *used, const char *text)
{
    size_t length = strlen(text);
    if (*used + length >= size)
        length = size - *used - 1;
    memcpy(dst + *used, text, length);
    *used += length;
    dst[*used] = 0;
}

/* Muss mit gehaltenem log_mutex laufen. */
static void redact_locked(const char *src, char *dst, size_t size)
{
    size_t used = 0;
    dst[0] = 0;

    for (size_t index = 0; src[index] && used + 1 < size;)
    {
        bool replaced = false;
        for (int secret = 0; secret < log_secret_count; secret++)
        {
            size_t length = log_secret_lengths[secret];
            if (length == 0)
                continue;
            if (strncmp(src + index, log_secrets[secret], length) == 0)
            {
                append_text(dst, size, &used, "<redacted>");
                index += length;
                replaced = true;
                break;
            }
        }
        if (replaced)
            continue;

        size_t jwt = jwt_length(src + index);
        if (jwt > 0)
        {
            append_text(dst, size, &used, "<redacted-jwt>");
            index += jwt;
            continue;
        }

        size_t run = 0;
        while (src[index + run] && is_opaque_token_char(src[index + run]))
            run++;
        if (run >= 96)
        {
            append_text(dst, size, &used, "<redacted-token>");
            index += run;
            continue;
        }

        dst[used++] = src[index++];
        dst[used] = 0;
    }
}

static void log_timestamp(char *out, size_t size)
{
    time_t now = time(0);
    struct tm local;
    unsigned ms = (unsigned)((sceKernelGetProcessTime() / 1000ULL) % 1000ULL);
    if (now != (time_t)-1 && localtime_r(&now, &local) != 0)
    {
        snprintf(out, size, "%02d:%02d:%02d.%03u",
                 local.tm_hour, local.tm_min, local.tm_sec, ms);
    }
    else
    {
        snprintf(out, size, "--:--:--.%03u", ms);
    }
}

void rp_log_init()
{
    mkdir(RP_DATA_DIR, 0777);

    pthread_mutex_lock(&log_mutex);
    if (!log_file)
    {
        log_file = fopen(RP_LOG_FILE, "w");
        if (log_file)
        {
            chmod(RP_LOG_FILE, 0600);
            fprintf(log_file, "=== Play Together %s ===\n", RP_VERSION);
            time_t now = time(0);
            struct tm local;
            if (now != (time_t)-1 && localtime_r(&now, &local) != 0)
            {
                fprintf(log_file, "Start: %04d-%02d-%02d %02d:%02d:%02d\n",
                        local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                        local.tm_hour, local.tm_min, local.tm_sec);
            }
            fflush(log_file);
        }
    }
    bool opened = log_file != 0;
    pthread_mutex_unlock(&log_mutex);

    if (opened)
        rp_log_write("app", "Logdatei: %s", RP_LOG_FILE);
    else
        sceKernelDebugOutText(0, "[app E] Logdatei konnte nicht geoeffnet werden: %s\n",
                              RP_LOG_FILE);
}

void rp_log_close()
{
    pthread_mutex_lock(&log_mutex);
    if (log_file)
    {
        fflush(log_file);
        fclose(log_file);
        log_file = 0;
    }
    pthread_mutex_unlock(&log_mutex);
}

void rp_log_add_secret(const char *secret)
{
    if (!secret || !secret[0])
        return;
    size_t length = strlen(secret);
    if (length < 8)
        return;

    pthread_mutex_lock(&log_mutex);
    bool known = false;
    for (int index = 0; index < log_secret_count; index++)
    {
        if (log_secret_lengths[index] == length &&
            memcmp(log_secrets[index], secret, length) == 0)
        {
            known = true;
            break;
        }
    }
    if (!known && log_secret_count < RP_LOG_SECRETS)
    {
        size_t copy = length < RP_PSN_TOKEN_MAX - 1 ? length : RP_PSN_TOKEN_MAX - 1;
        memcpy(log_secrets[log_secret_count], secret, copy);
        log_secrets[log_secret_count][copy] = 0;
        log_secret_lengths[log_secret_count] = copy;
        log_secret_count++;
    }
    pthread_mutex_unlock(&log_mutex);
}

void rp_log_write(const char *tag, const char *format, ...)
{
    char raw[RP_LOG_LINE_MAX];
    va_list args;
    va_start(args, format);
    vsnprintf(raw, sizeof(raw), format ? format : "", args);
    va_end(args);

    char clean[RP_LOG_LINE_MAX];
    char stamp[32];
    log_timestamp(stamp, sizeof(stamp));

    pthread_mutex_lock(&log_mutex);
    redact_locked(raw, clean, sizeof(clean));
    if (log_file)
    {
        fprintf(log_file, "%s [%s] %s\n", stamp, tag ? tag : "app", clean);
        fflush(log_file);
    }
    pthread_mutex_unlock(&log_mutex);

    sceKernelDebugOutText(0, "%s [%s] %s\n", stamp, tag ? tag : "app", clean);
}
