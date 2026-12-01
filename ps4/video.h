#pragma once

#include "app.h"
#include "ui.h"

#include <pthread.h>

/*
 * VideoOut-Framebuffer fuer UI und Stream.
 *
 * Die UI zeichnet immer in 1920x1080 BGRA. Der Stream wird vor dem Kopieren
 * auf dieselbe Groesse skaliert, sodass UI und Video denselben Puffer und
 * dieselbe Flip-Logik verwenden.
 */
class RpVideoOut : public RpCanvas
{
public:
    RpVideoOut();
    ~RpVideoOut();

    bool init(char *error, size_t error_size);
    void shutdown();

    void fill(const RpColor &color) override;
    void rect(int x, int y, int width, int height, const RpColor &color) override;

    void begin_frame();
    void present();
    void blit_bgra(const uint8_t *source);
    /* Der Puffer, der in diesem Frame angezeigt wird. Play Together decodiert
     * direkt hinein und zeichnet die Bedienelemente darueber, statt das Bild
     * ein zweites Mal zu kopieren. */
    uint8_t *surface();

private:
    int handle;
    int current;
    int frame_id;
    void *memory;
    size_t memory_size;
    off_t memory_offset;
    void *buffers[3];
    OrbisVideoOutBufferAttribute attribute;

    uint32_t *pixels() const;
    bool map_direct_memory(size_t size);
};

class RpHwH264Decoder;

/* Ein H.264-Decoder mit Hardware- und Software-Fallback. Der Chiaki-Callback
 * schiebt komplette Access Units in eine kurze Warteschlange; ein eigener
 * Thread decodiert und skaliert nach BGRA. So blockiert der Netzwerk-Thread
 * nie im Decoder. */
class RpH264Decoder
{
public:
    RpH264Decoder();
    ~RpH264Decoder();

    bool start(char *error, size_t error_size);
    /* Play Together: the host's stream may be H.264 or HEVC. The header the
     * engine sends is Annex-B, so it can be pushed as the first packet. */
    bool start_codec(bool hevc, char *error, size_t error_size);
    static bool codec_supported(bool hevc);
    void stop();
    bool push(const uint8_t *data, size_t size);
    /* Play Together: the codec header (SPS/PPS) arrives as its own message.
     * It is prepended to every keyframe so the decoder always starts with the
     * parameter sets, without feeding them as a picture of their own. */
    bool push_prefixed(const uint8_t *prefix, size_t prefix_size,
                       const uint8_t *data, size_t size);
    bool copy_latest(uint8_t *destination, size_t destination_size);
    bool frame_available() const { return frame_sequence != 0; }

    /* Play Together: Bilder, die der Decoder nicht mehr aufnehmen konnte
     * (Warteschlange voll oder Decoderfehler), und die mittlere Decode-Zeit
     * seit dem letzten Bericht an den Host. */
    uint32_t dropped_frames() const { return stat_dropped.load(); }
    double take_decode_ms();

    void set_idr_callback(void (*callback)(void *), void *user)
    {
        idr_callback = callback;
        idr_user = user;
    }

private:
    struct AccessUnit
    {
        uint8_t *data;
        size_t capacity;
        size_t size;
    };

    static void *thread_entry(void *user);
    void thread_loop();
    void flush_queue_locked();

    pthread_t thread;
    bool active;
    bool stopping;
    pthread_mutex_t mutex;
    pthread_cond_t condition;

    AccessUnit queue[6];
    int queue_head;
    int queue_count;

    RpHwH264Decoder *hardware;

    uint8_t *frame_bgra;
    uint8_t *frame_pending;
    uint8_t *decode_buffer;
    uint32_t frame_sequence;
    uint32_t last_copied_sequence;
    bool video_hevc;

    std::atomic<uint32_t> stat_dropped;
    std::atomic<uint32_t> stat_decode_ms;
    std::atomic<uint32_t> stat_decode_count;

    void (*idr_callback)(void *);
    void *idr_user;
};
