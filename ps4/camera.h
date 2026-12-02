#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * PS4-Kamera fuer den QR-Import.
 *
 * libSceCamera wird wie libSceVideodec2 dynamisch geladen, weil das
 * OpenOrbis-SDK nur leere Prototypen ohne ABI mitbringt. Die hier
 * verwendeten Strukturen entsprechen der auf PS4 und in shadPS4
 * verwendeten Anordnung (OrbisCameraFrameData = 584 Byte).
 *
 * Die Kamera laeuft nur auf dem QR-Bildschirm. Ein Fehler beim Oeffnen
 * ist kein Problem: der Import aus einem USB-Bild bleibt verfuegbar.
 */

struct RpCameraView
{
    const uint8_t *yuy2;
    int width;
    int height;
};

bool rp_camera_open(uint32_t user_id, char *error, size_t error_size);
bool rp_camera_update(RpCameraView *view, char *error, size_t error_size);
void rp_camera_close();
bool rp_camera_active();
