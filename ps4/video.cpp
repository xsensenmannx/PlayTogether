#include "video.h"
#include "hwdec.h"
#include "log.h"

#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/time.h>
#include <libswscale/swscale.h>
}

#define RP_OUTPUT_PIXELS (RP_UI_WIDTH * RP_UI_HEIGHT)
#define RP_OUTPUT_BYTES (RP_OUTPUT_PIXELS * 4)
#define RP_AU_CAPACITY (3 * 1024 * 1024)

RpVideoOut::RpVideoOut()
{
    handle = -1;
    current = 0;
    frame_id = 0;
    memory = 0;
    memory_size = 0;
    memory_offset = 0;
    memset(buffers, 0, sizeof(buffers));
    memset(&attribute, 0, sizeof(attribute));
}

RpVideoOut::~RpVideoOut()
{
    shutdown();
}

bool RpVideoOut::map_direct_memory(size_t size)
{
    memory_size = (size + 0x200000 - 1) & ~(size_t)0x1FFFFF;
    int rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(),
                                           memory_size, 0x200000, 3, &memory_offset);
    if (rc < 0)
        return false;

    rc = sceKernelMapDirectMemory(&memory, memory_size, 0x33, 0, memory_offset, 0x200000);
    if (rc < 0)
    {
        sceKernelReleaseDirectMemory(memory_offset, memory_size);
        memory = 0;
        memory_size = 0;
        memory_offset = 0;
        return false;
    }
    return true;
}

bool RpVideoOut::init(char *error, size_t error_size)
{
    handle = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (handle < 0)
    {
        snprintf(error, error_size, "sceVideoOutOpen: 0x%08x", (unsigned)handle);
        return false;
    }

    if (!map_direct_memory(RP_OUTPUT_BYTES * 3 + 0x600000))
    {
        snprintf(error, error_size, "Direktspeicher fuer VideoOut fehlt");
        shutdown();
        return false;
    }

    uintptr_t cursor = (uintptr_t)memory;
    for (int index = 0; index < 3; index++)
    {
        cursor = (cursor + 0x1FFFFF) & ~(uintptr_t)0x1FFFFF;
        buffers[index] = (void *)cursor;
        cursor += RP_OUTPUT_BYTES;
    }

    sceVideoOutSetBufferAttribute(&attribute, 0x80000000, 1, 0,
                                  RP_UI_WIDTH, RP_UI_HEIGHT, RP_UI_WIDTH);
    int rc = sceVideoOutRegisterBuffers(handle, 0, buffers, 3, &attribute);
    if (rc < 0)
    {
        snprintf(error, error_size, "sceVideoOutRegisterBuffers: 0x%08x", (unsigned)rc);
        shutdown();
        return false;
    }

    rc = sceVideoOutSetFlipRate(handle, 0);
    if (rc < 0)
    {
        snprintf(error, error_size, "sceVideoOutSetFlipRate: 0x%08x", (unsigned)rc);
        shutdown();
        return false;
    }

    return true;
}

void RpVideoOut::shutdown()
{
    if (handle >= 0)
    {
        sceVideoOutClose(handle);
        handle = -1;
    }
    if (memory && memory_size)
    {
        sceKernelMunmap(memory, memory_size);
        memory = 0;
    }
    if (memory_size && memory_offset)
    {
        sceKernelReleaseDirectMemory(memory_offset, memory_size);
        memory_offset = 0;
        memory_size = 0;
    }
}

uint32_t *RpVideoOut::pixels() const
{
    if (current < 0 || current > 2 || !buffers[current])
        return 0;
    return (uint32_t *)buffers[current];
}

void RpVideoOut::begin_frame()
{
    /* Kein separates Clear: jede Seite malt zuerst den Hintergrund. */
}

void RpVideoOut::present()
{
    if (handle < 0)
        return;
    int submitted = current;
    sceVideoOutSubmitFlip(handle, submitted, ORBIS_VIDEO_OUT_FLIP_VSYNC, frame_id++);
    for (int waited = 0; waited < 40; waited++)
    {
        OrbisVideoOutFlipStatus status;
        memset(&status, 0, sizeof(status));
        if (sceVideoOutGetFlipStatus(handle, &status) == 0 &&
            status.numFlipPending == 0 && status.currentBuffer == submitted)
            break;
        sceKernelUsleep(1000);
    }
    current = (current + 1) % 3;
}

void RpVideoOut::fill(const RpColor &color)
{
    uint32_t *target = pixels();
    if (!target)
        return;
    uint32_t value = 0x80000000u | ((uint32_t)color.r << 16) |
                     ((uint32_t)color.g << 8) | color.b;
    for (int index = 0; index < RP_OUTPUT_PIXELS; index++)
        target[index] = value;
}

void RpVideoOut::rect(int x, int y, int width, int height, const RpColor &color)
{
    uint32_t *target = pixels();
    if (!target)
        return;
    if (x < 0) { width += x; x = 0; }
    if (y < 0) { height += y; y = 0; }
    if (x + width > RP_UI_WIDTH) width = RP_UI_WIDTH - x;
    if (y + height > RP_UI_HEIGHT) height = RP_UI_HEIGHT - y;
    if (width <= 0 || height <= 0)
        return;

    uint32_t value = 0x80000000u | ((uint32_t)color.r << 16) |
                     ((uint32_t)color.g << 8) | color.b;
    for (int row = 0; row < height; row++)
    {
        uint32_t *line = target + (size_t)(y + row) * RP_UI_WIDTH + x;
        for (int column = 0; column < width; column++)
            line[column] = value;
    }
}

void RpVideoOut::blit_bgra(const uint8_t *source)
{
    uint32_t *target = pixels();
    if (!target || !source)
        return;
    memcpy(target, source, RP_OUTPUT_BYTES);
}

uint8_t *RpVideoOut::surface()
{
    return (uint8_t *)pixels();
}

RpH264Decoder::RpH264Decoder()
{
    active = false;
    stopping = false;
    queue_head = 0;
    queue_count = 0;
    hardware = 0;
    frame_bgra = 0;
    frame_pending = 0;
    decode_buffer = 0;
    frame_sequence = 0;
    last_copied_sequence = 0;
    idr_callback = 0;
    idr_user = 0;
    video_hevc = false;
    stat_dropped.store(0);
    stat_decode_ms.store(0);
    stat_decode_count.store(0);
    pthread_mutex_init(&mutex, 0);
    pthread_cond_init(&condition, 0);
    memset(queue, 0, sizeof(queue));
}

RpH264Decoder::~RpH264Decoder()
{
    stop();
    pthread_cond_destroy(&condition);
    pthread_mutex_destroy(&mutex);
}

bool RpH264Decoder::start(char *error, size_t error_size)
{
    return start_codec(false, error, error_size);
}

bool RpH264Decoder::codec_supported(bool hevc)
{
    return avcodec_find_decoder(hevc ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264) != 0;
}

bool RpH264Decoder::start_codec(bool hevc, char *error, size_t error_size)
{
    if (active)
        stop();

    video_hevc = hevc;

    frame_bgra = (uint8_t *)malloc(RP_OUTPUT_BYTES);
    frame_pending = (uint8_t *)malloc(RP_OUTPUT_BYTES);
    /* libavcodec reads up to AV_INPUT_BUFFER_PADDING_SIZE bytes past a packet. */
    decode_buffer = (uint8_t *)malloc(RP_AU_CAPACITY + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!frame_bgra || !frame_pending || !decode_buffer)
    {
        snprintf(error, error_size, "Kein Speicher fuer Videobild");
        stop();
        return false;
    }

    for (int index = 0; index < 6; index++)
    {
        queue[index].capacity = RP_AU_CAPACITY;
        queue[index].data = (uint8_t *)malloc(queue[index].capacity);
        queue[index].size = 0;
        if (!queue[index].data)
        {
            snprintf(error, error_size, "Kein Speicher fuer Decoder-Queue");
            stop();
            return false;
        }
    }

    /* H.264 und HEVC bevorzugt ueber libSceVideodec2 (1080p60). Schlaegt
     * das Modul, der HEVC-Core oder die Speicherreservierung fehl, decodiert
     * FFmpeg wie bisher. */
    hardware = 0;
    {
        RpHwH264Decoder *candidate = new RpHwH264Decoder();
        char hardware_error[160] = { 0 };
        if (candidate->start(hevc, hardware_error, sizeof(hardware_error)))
        {
            hardware = candidate;
            rp_log_write("video", "%s-Hardwaredecoder aktiv", hevc ? "HEVC" : "H.264");
        }
        else
        {
            rp_log_write("video", "%s-Hardwaredecoder nicht verfuegbar: %s",
                         hevc ? "HEVC" : "H.264",
                         hardware_error[0] ? hardware_error : "unbekannt");
            delete candidate;
        }
    }

    stopping = false;
    pthread_mutex_lock(&mutex);
    frame_sequence = 0;
    last_copied_sequence = 0;
    pthread_mutex_unlock(&mutex);
    stat_dropped.store(0);
    stat_decode_ms.store(0);
    stat_decode_count.store(0);
    active = true;
    int rc = pthread_create(&thread, 0, thread_entry, this);
    if (rc != 0)
    {
        active = false;
        snprintf(error, error_size, "Decoder-Thread: %d", rc);
        stop();
        return false;
    }
    return true;
}

void RpH264Decoder::stop()
{
    if (active)
    {
        pthread_mutex_lock(&mutex);
        stopping = true;
        pthread_cond_broadcast(&condition);
        pthread_mutex_unlock(&mutex);
        pthread_join(thread, 0);
        active = false;
    }

    if (hardware)
    {
        hardware->stop();
        delete hardware;
        hardware = 0;
    }

    /* Erst nach dem Thread freigeben, und unter dem Mutex: copy_latest darf
     * keinen Puffer mehr sehen, der gerade verschwindet. */
    pthread_mutex_lock(&mutex);
    flush_queue_locked();
    if (frame_bgra)
    {
        free(frame_bgra);
        frame_bgra = 0;
    }
    if (frame_pending)
    {
        free(frame_pending);
        frame_pending = 0;
    }
    if (decode_buffer)
    {
        free(decode_buffer);
        decode_buffer = 0;
    }
    for (int index = 0; index < 6; index++)
    {
        if (queue[index].data)
        {
            free(queue[index].data);
            queue[index].data = 0;
        }
        queue[index].capacity = 0;
        queue[index].size = 0;
    }
    pthread_mutex_unlock(&mutex);
}

void RpH264Decoder::flush_queue_locked()
{
    for (int index = 0; index < 6; index++)
        queue[index].size = 0;
    queue_head = 0;
    queue_count = 0;
}

bool RpH264Decoder::push(const uint8_t *data, size_t size)
{
    return push_prefixed(0, 0, data, size);
}

bool RpH264Decoder::push_prefixed(const uint8_t *prefix, size_t prefix_size,
                                  const uint8_t *data, size_t size)
{
    if (!active || !data || size == 0 || prefix_size + size > RP_AU_CAPACITY)
        return false;

    pthread_mutex_lock(&mutex);
    if (queue_count >= 6)
    {
        /* Der Decoder kommt nicht hinterher. Lieber ein sauberes IDR anfordern
         * als mit kaputten Referenzbildern weiterzurechnen. */
        uint32_t lost = (uint32_t)queue_count + 1;
        flush_queue_locked();
        stat_dropped.fetch_add(lost);
        pthread_mutex_unlock(&mutex);
        if (idr_callback)
            idr_callback(idr_user);
        return false;
    }

    int slot = (queue_head + queue_count) % 6;
    size_t used = 0;
    if (prefix && prefix_size)
    {
        memcpy(queue[slot].data, prefix, prefix_size);
        used = prefix_size;
    }
    memcpy(queue[slot].data + used, data, size);
    queue[slot].size = used + size;
    queue_count++;
    pthread_cond_signal(&condition);
    pthread_mutex_unlock(&mutex);
    return true;
}

bool RpH264Decoder::copy_latest(uint8_t *destination, size_t destination_size)
{
    if (!destination || destination_size < RP_OUTPUT_BYTES)
        return false;
    pthread_mutex_lock(&mutex);
    bool fresh = false;
    if (frame_bgra && frame_sequence != 0 && frame_sequence != last_copied_sequence)
    {
        memcpy(destination, frame_bgra, RP_OUTPUT_BYTES);
        last_copied_sequence = frame_sequence;
        fresh = true;
    }
    pthread_mutex_unlock(&mutex);
    return fresh;
}

void *RpH264Decoder::thread_entry(void *user)
{
    ((RpH264Decoder *)user)->thread_loop();
    return 0;
}

double RpH264Decoder::take_decode_ms()
{
    uint32_t total = stat_decode_ms.exchange(0);
    uint32_t count = stat_decode_count.exchange(0);
    return count ? (double)total / (double)count : 0.0;
}

void RpH264Decoder::thread_loop()
{
    AVCodecContext *context = 0;
    AVFrame *frame = 0;
    SwsContext *sws = 0;
    int sws_width = 0;
    int sws_height = 0;
    int sws_format = -1;

    auto init_software = [&]() -> bool
    {
        const AVCodec *codec = avcodec_find_decoder(video_hevc ? AV_CODEC_ID_HEVC
                                                               : AV_CODEC_ID_H264);
        if (!codec)
            return false;
        context = avcodec_alloc_context3(codec);
        if (!context)
            return false;
        /* Slice-Threading haelt die Latenz niedrig; Frame-Threading wuerde
         * das Bild um mehrere Frames verzoegern. */
        context->thread_count = 4;
        context->thread_type = FF_THREAD_SLICE;
        context->flags |= AV_CODEC_FLAG_LOW_DELAY;
        context->flags2 |= AV_CODEC_FLAG2_FAST;
        context->err_recognition = 0;
        if (avcodec_open2(context, codec, 0) < 0)
        {
            avcodec_free_context(&context);
            return false;
        }
        frame = av_frame_alloc();
        if (!frame)
        {
            avcodec_free_context(&context);
            return false;
        }
        return true;
    };

    bool hardware_active = hardware && hardware->running();
    int hardware_failures = 0;

    if (!hardware_active && !init_software())
    {
        rp_log_write("video", "Software-Decoder nicht verfuegbar");
        if (idr_callback)
            idr_callback(idr_user);
    }

    while (true)
    {
        pthread_mutex_lock(&mutex);
        while (queue_count == 0 && !stopping)
            pthread_cond_wait(&condition, &mutex);
        if (stopping)
        {
            pthread_mutex_unlock(&mutex);
            break;
        }
        AccessUnit unit = queue[queue_head];
        queue_head = (queue_head + 1) % 6;
        queue_count--;
        bool copied = unit.size <= RP_AU_CAPACITY;
        if (copied)
        {
            memcpy(decode_buffer, unit.data, unit.size);
            memset(decode_buffer + unit.size, 0, AV_INPUT_BUFFER_PADDING_SIZE);
        }
        pthread_mutex_unlock(&mutex);

        if (!copied)
        {
            stat_dropped.fetch_add(1);
            continue;
        }

        if (hardware_active)
        {
            int64_t started = av_gettime_relative();
            int result = hardware->decode(decode_buffer, unit.size, frame_pending);
            int64_t elapsed_us = av_gettime_relative() - started;
            if (elapsed_us > 0)
            {
                stat_decode_ms.fetch_add((uint32_t)(elapsed_us / 1000));
                stat_decode_count.fetch_add(1);
            }

            if (result > 0)
            {
                /* Tauschen statt waehrend des Kopierens schreiben. */
                pthread_mutex_lock(&mutex);
                uint8_t *published = frame_bgra;
                frame_bgra = frame_pending;
                frame_pending = published;
                frame_sequence++;
                pthread_mutex_unlock(&mutex);
                hardware_failures = 0;
            }
            else if (result < 0)
            {
                stat_dropped.fetch_add(1);
                if (idr_callback)
                    idr_callback(idr_user);
                hardware_failures++;
                if (hardware_failures >= 10)
                {
                    hardware->stop();
                    delete hardware;
                    hardware = 0;
                    hardware_active = false;
                    rp_log_write("video",
                                 "Hardwaredecoder ausgefallen; Software-Fallback");
                    if (!init_software() && idr_callback)
                        idr_callback(idr_user);
                }
            }
            else
            {
                hardware_failures = 0;
            }
            continue;
        }

        if (!context || !frame)
        {
            stat_dropped.fetch_add(1);
            continue;
        }

        AVPacket packet;
        memset(&packet, 0, sizeof(packet));
        packet.data = decode_buffer;
        packet.size = (int)unit.size;
        int64_t decode_started = av_gettime_relative();
        int rc = avcodec_send_packet(context, &packet);
        if (rc < 0 && rc != AVERROR(EAGAIN))
        {
            avcodec_flush_buffers(context);
            stat_dropped.fetch_add(1);
            if (idr_callback)
                idr_callback(idr_user);
            continue;
        }

        while (true)
        {
            rc = avcodec_receive_frame(context, frame);
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF)
                break;
            if (rc < 0)
            {
                avcodec_flush_buffers(context);
                if (idr_callback)
                    idr_callback(idr_user);
                break;
            }

            if (!sws || sws_width != frame->width || sws_height != frame->height ||
                sws_format != frame->format)
            {
                if (sws)
                    sws_freeContext(sws);
                sws = sws_getContext(frame->width, frame->height,
                                     (AVPixelFormat)frame->format,
                                     RP_UI_WIDTH, RP_UI_HEIGHT, AV_PIX_FMT_BGRA,
                                     SWS_FAST_BILINEAR, 0, 0, 0);
                sws_width = frame->width;
                sws_height = frame->height;
                sws_format = frame->format;
            }
            if (!sws)
                break;

            uint8_t *dst_data[4] = { frame_pending, 0, 0, 0 };
            int dst_linesize[4] = { RP_UI_WIDTH * 4, 0, 0, 0 };
            sws_scale(sws, frame->data, frame->linesize, 0, frame->height,
                      dst_data, dst_linesize);

            /* Tauschen statt waehrend des Kopierens schreiben: die UI sieht
             * immer ein vollstaendiges Bild. */
            pthread_mutex_lock(&mutex);
            uint8_t *published = frame_bgra;
            frame_bgra = frame_pending;
            frame_pending = published;
            frame_sequence++;
            pthread_mutex_unlock(&mutex);
            av_frame_unref(frame);
        }

        int64_t elapsed_us = av_gettime_relative() - decode_started;
        if (elapsed_us > 0)
        {
            stat_decode_ms.fetch_add((uint32_t)(elapsed_us / 1000));
            stat_decode_count.fetch_add(1);
        }
    }

    if (sws)
        sws_freeContext(sws);
    if (frame)
        av_frame_free(&frame);
    if (context)
        avcodec_free_context(&context);
}
