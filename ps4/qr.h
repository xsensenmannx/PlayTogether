#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * QR-Import fuer den Beitritt.
 *
 * Der Decoder ist quirc (ISC-Lizenz). Zwei Quellen werden unterstuetzt:
 * die PS4-Kamera (YUY2-Y-Ebene) und ein Bild auf einem USB-Stick. Der
 * erkannte Text ist eine normale Host-Adresse oder ein kompletter
 * Join-Link; die Pruefung und das Verbinden macht join.cpp.
 */

bool rp_qr_decode_gray(const uint8_t *gray, int width, int height,
                       char *out, size_t out_size);
bool rp_qr_decode_yuy2(const uint8_t *yuy2, int width, int height,
                       char *out, size_t out_size);
bool rp_qr_scan_usb(char *out, size_t out_size, char *error, size_t error_size);
