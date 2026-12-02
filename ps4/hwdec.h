#pragma once

#include <stdint.h>
#include <stddef.h>

/*
 * H.264-Hardwaredecoder auf Basis von libSceVideodec2.
 *
 * Der Decoder wird dynamisch geladen (kein Link gegen libSceVideodec2), weil
 * das Modul je nach Firmware unterschiedlich heisst und weil ein fehlendes
 * Modul die App nicht am Start hindern soll. Der Aufrufer faellt bei einem
 * Fehlschlag auf den FFmpeg-Softwarepfad zurueck.
 *
 * Die Ausgabe ist immer BGRA in 1920x1080. NV12-Bilder werden per SSE2
 * konvertiert; bei abweichender Host-Aufloesung (z. B. 720p) wird auf
 * 1920x1080 hochskaliert.
 */
class RpHwH264Decoder
{
public:
    RpHwH264Decoder();
    ~RpHwH264Decoder();

    bool start(char *error, size_t error_size);
    bool start(bool hevc, char *error, size_t error_size);
    void stop();
    bool running() const;

    /* Ein vollstaendiges Annex-B-Access-Unit (SPS/PPS + Slice) decodieren.
     * Rueckgabe: 1 = Bild nach destination geschrieben, 0 = noch kein Bild
     * (Pipeline), -1 = Decoderfehler (Aufrufer soll ein IDR anfordern). */
    int decode(const uint8_t *data, size_t size, uint8_t *destination);

private:
    struct Impl;
    Impl *impl;
};

/* Prueft einmalig, ob libSceVideodec2 auf dieser Konsole einen HEVC-
 * Decoder anlegen kann. Nur dann darf die Join-Anfrage caps.hevc=true
 * melden; ein reines Software-HEVC bleibt davon getrennt. */
bool rp_hw_hevc_supported();
