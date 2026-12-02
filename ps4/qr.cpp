/*
 * QR-Import: quirc-Decoder, Kamera-Y-Ebene und USB-Bild.
 *
 * Auf der PS4 ist die Kamera nicht immer angeschlossen. Deshalb gibt es
 * denselben Import als Bilddatei: playtogether-join.png (oder .jpg/.bmp)
 * im Wurzelverzeichnis eines USB-Sticks. Das ist zugleich der Pfad, der
 * ohne Kamera-Hardware getestet werden kann.
 */

#include "qr.h"

#include "log.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

extern "C"
{
#include "quirc.h"
}

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#include <stb_image.h>

namespace
{

constexpr int kMaxQrPayload = 512;

bool ascii_equal_ignore_case(const char *left, const char *right)
{
    while (*left && *right)
    {
        unsigned char a = (unsigned char)*left++;
        unsigned char b = (unsigned char)*right++;
        if (tolower(a) != tolower(b))
            return false;
    }
    return *left == 0 && *right == 0;
}

bool candidate_name(const char *name)
{
    static const char *names[] = {
        "playtogether-join.png", "playtogether-join.jpg", "playtogether-join.jpeg",
        "playtogether-join.bmp", "playtogether-qr.png", "playtogether-qr.jpg",
        "join.png", "join.jpg", "join.jpeg", "join.bmp", "qr.png", "qr.jpg",
    };
    for (size_t index = 0; index < sizeof(names) / sizeof(names[0]); index++)
    {
        if (ascii_equal_ignore_case(name, names[index]))
            return true;
    }
    return false;
}

bool plausible_target(const char *text)
{
    int visible = 0;
    bool marker = false;
    for (const char *cursor = text; *cursor; cursor++)
    {
        unsigned char ch = (unsigned char)*cursor;
        if (ch < 0x20 || ch > 0x7e)
            return false;
        visible++;
        if (ch == '.' || ch == ':' || ch == '/' || ch == '#' || ch == '?')
            marker = true;
    }
    if (visible < 4 || visible >= 192)
        return false;
    return marker;
}

void trim(char *text)
{
    if (!text)
        return;
    char *start = text;
    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')
        start++;
    if (start != text)
        memmove(text, start, strlen(start) + 1);
    size_t length = strlen(text);
    while (length > 0)
    {
        char ch = text[length - 1];
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n')
            break;
        text[--length] = 0;
    }
}

bool decode_gray(const uint8_t *gray, int width, int height,
                 char *out, size_t out_size)
{
    if (!gray || width < 21 || height < 21 || !out || out_size == 0)
        return false;

    struct quirc *decoder = quirc_new();
    if (!decoder)
        return false;
    if (quirc_resize(decoder, width, height) < 0)
    {
        quirc_destroy(decoder);
        return false;
    }

    int target_width = 0;
    int target_height = 0;
    uint8_t *buffer = quirc_begin(decoder, &target_width, &target_height);
    if (!buffer || target_width != width || target_height != height)
    {
        quirc_destroy(decoder);
        return false;
    }
    memcpy(buffer, gray, (size_t)width * (size_t)height);
    quirc_end(decoder);

    bool found = false;
    int count = quirc_count(decoder);
    for (int index = 0; index < count && !found; index++)
    {
        struct quirc_code code;
        struct quirc_data data;
        quirc_extract(decoder, index, &code);
        if (quirc_decode(&code, &data) != QUIRC_SUCCESS)
            continue;
        if (data.payload_len <= 0 || data.payload_len >= kMaxQrPayload)
            continue;

        char text[kMaxQrPayload];
        memcpy(text, data.payload, (size_t)data.payload_len);
        text[data.payload_len] = 0;
        trim(text);
        if (!plausible_target(text))
            continue;

        snprintf(out, out_size, "%s", text);
        found = true;
    }

    quirc_destroy(decoder);
    return found;
}

bool decode_file(const char *path, char *out, size_t out_size,
                 char *error, size_t error_size)
{
    int width = 0;
    int height = 0;
    int channels = 0;
    unsigned char *pixels = stbi_load(path, &width, &height, &channels, 1);
    if (!pixels)
    {
        snprintf(error, error_size, "Bild %s laesst sich nicht lesen.", path);
        return false;
    }

    bool ok = decode_gray(pixels, width, height, out, out_size);
    stbi_image_free(pixels);
    if (!ok)
    {
        snprintf(error, error_size, "In %s wurde kein QR-Code erkannt.", path);
        return false;
    }
    return true;
}

bool scan_directory(const char *directory, char *out, size_t out_size,
                    char *error, size_t error_size, bool *saw_file)
{
    DIR *dir = opendir(directory);
    if (!dir)
        return false;

    bool found = false;
    struct dirent *entry = nullptr;
    while (!found && (entry = readdir(dir)) != nullptr)
    {
        if (!candidate_name(entry->d_name))
            continue;
        char path[256];
        snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
        struct stat info;
        if (stat(path, &info) != 0 || !S_ISREG(info.st_mode))
            continue;
        *saw_file = true;
        found = decode_file(path, out, out_size, error, error_size);
    }
    closedir(dir);
    return found;
}

} // namespace

bool rp_qr_decode_gray(const uint8_t *gray, int width, int height,
                       char *out, size_t out_size)
{
    return decode_gray(gray, width, height, out, out_size);
}

bool rp_qr_decode_yuy2(const uint8_t *yuy2, int width, int height,
                       char *out, size_t out_size)
{
    if (!yuy2 || width <= 0 || height <= 0)
        return false;

    size_t pixels = (size_t)width * (size_t)height;
    uint8_t *gray = (uint8_t *)malloc(pixels);
    if (!gray)
        return false;
    for (size_t index = 0; index < pixels; index++)
        gray[index] = yuy2[index * 2];
    bool ok = decode_gray(gray, width, height, out, out_size);
    free(gray);
    return ok;
}

bool rp_qr_scan_usb(char *out, size_t out_size, char *error, size_t error_size)
{
    static const char *directories[] = {
        "/mnt/usb0",
        "/mnt/usb1",
        "/mnt/usb0/PlayTogether",
        "/mnt/usb1/PlayTogether",
        "/mnt/usb0/PS4",
        "/mnt/usb1/PS4",
        "/data/ps4remoteplay",
        "/data",
    };

    bool saw_file = false;
    char last_error[192];
    last_error[0] = 0;
    for (size_t index = 0; index < sizeof(directories) / sizeof(directories[0]); index++)
    {
        if (scan_directory(directories[index], out, out_size,
                           last_error, sizeof(last_error), &saw_file))
        {
            rp_log_write("qr", "QR-Code aus %s uebernommen", directories[index]);
            return true;
        }
    }

    if (!saw_file)
        snprintf(error, error_size,
                 "Kein QR-Bild gefunden. Datei playtogether-join.png auf einen "
                 "USB-Stick legen (Wurzelverzeichnis).");
    else if (last_error[0])
        snprintf(error, error_size, "%s", last_error);
    else
        snprintf(error, error_size, "Auf dem USB-Stick wurde kein QR-Code erkannt.");
    return false;
}
