#include "audio.h"

#include <pthread.h>
#include <unistd.h>

#define RP_AUDIO_GRAIN 480
#define RP_AUDIO_RATE 48000
#define RP_AUDIO_ALREADY_INIT 0x8026000Eu

RpAudio::RpAudio()
{
    handle = -1;
    running = false;
    stopping = false;
    volume = 80;
    ring_head = 0;
    ring_count = 0;
    memset(ring, 0, sizeof(ring));
    pthread_mutex_init(&mutex, 0);
    pthread_cond_init(&condition, 0);
}

RpAudio::~RpAudio()
{
    stop();
    pthread_cond_destroy(&condition);
    pthread_mutex_destroy(&mutex);
}

bool RpAudio::start(int requested_volume, char *error, size_t error_size)
{
    if (running)
        stop();

    volume = requested_volume < 0 ? 0 : (requested_volume > 100 ? 100 : requested_volume);

    int rc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_AUDIOOUT);
    (void)rc;

    rc = sceAudioOutInit();
    if (rc != 0 && (uint32_t)rc != RP_AUDIO_ALREADY_INIT)
    {
        snprintf(error, error_size, "sceAudioOutInit: 0x%08x", (unsigned)rc);
        return false;
    }

    int user = ORBIS_USER_SERVICE_USER_ID_SYSTEM;
    int initial = -1;
    if (sceUserServiceGetInitialUser(&initial) == 0 && initial > 0)
        user = initial;

    handle = sceAudioOutOpen(user, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0,
                             RP_AUDIO_GRAIN, RP_AUDIO_RATE,
                             ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (handle <= 0)
    {
        handle = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM,
                                 ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0,
                                 RP_AUDIO_GRAIN, RP_AUDIO_RATE,
                                 ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    }
    if (handle <= 0)
    {
        snprintf(error, error_size, "sceAudioOutOpen: 0x%08x", (unsigned)handle);
        handle = -1;
        return false;
    }

    pthread_mutex_lock(&mutex);
    ring_head = 0;
    ring_count = 0;
    stopping = false;
    running = true;
    pthread_mutex_unlock(&mutex);

    rc = pthread_create(&thread, 0, thread_entry, this);
    if (rc != 0)
    {
        running = false;
        snprintf(error, error_size, "Audio-Thread: %d", rc);
        sceAudioOutClose(handle);
        handle = -1;
        return false;
    }
    return true;
}

void RpAudio::stop()
{
    if (!running)
    {
        if (handle >= 0)
        {
            sceAudioOutClose(handle);
            handle = -1;
        }
        return;
    }

    pthread_mutex_lock(&mutex);
    stopping = true;
    pthread_cond_broadcast(&condition);
    pthread_mutex_unlock(&mutex);
    pthread_join(thread, 0);
    running = false;

    if (handle >= 0)
    {
        sceAudioOutOutput(handle, 0);
        sceAudioOutClose(handle);
        handle = -1;
    }

    pthread_mutex_lock(&mutex);
    ring_count = 0;
    ring_head = 0;
    pthread_mutex_unlock(&mutex);
}

void RpAudio::push(const int16_t *samples, int sample_count, int channels)
{
    if (!running || !samples || sample_count <= 0 || channels <= 0)
        return;

    const int16_t *cursor = samples;
    int remaining = sample_count;

    while (remaining > 0)
    {
        int frames = remaining > RP_AUDIO_GRAIN ? RP_AUDIO_GRAIN : remaining;

        pthread_mutex_lock(&mutex);
        if (ring_count >= 8)
        {
            /* Aeltere Pakete verwerfen: bei Audio ist geringe Latenz wichtiger
             * als Vollstaendigkeit. */
            ring_head = (ring_head + 1) % 8;
            ring_count--;
        }
        int slot = (ring_head + ring_count) % 8;
        for (int index = 0; index < frames; index++)
        {
            int left = cursor[index * channels];
            int right = channels > 1 ? cursor[index * channels + 1] : left;
            left = left * volume / 100;
            right = right * volume / 100;
            ring[slot][index * 2] = (int16_t)left;
            ring[slot][index * 2 + 1] = (int16_t)right;
        }
        for (int index = frames; index < RP_AUDIO_GRAIN; index++)
            ring[slot][index * 2] = ring[slot][index * 2 + 1] = 0;
        ring_count++;
        pthread_mutex_unlock(&mutex);

        cursor += frames * channels;
        remaining -= frames;
    }
}

void *RpAudio::thread_entry(void *user)
{
    ((RpAudio *)user)->thread_loop();
    return 0;
}

void RpAudio::thread_loop()
{
    int16_t silence[RP_AUDIO_GRAIN * 2];
    int16_t output[RP_AUDIO_GRAIN * 2];
    memset(silence, 0, sizeof(silence));

    while (true)
    {
        pthread_mutex_lock(&mutex);
        bool stop_now = stopping;
        bool have_data = ring_count > 0;
        if (have_data)
        {
            memcpy(output, ring[ring_head], sizeof(output));
            ring_head = (ring_head + 1) % 8;
            ring_count--;
        }
        pthread_mutex_unlock(&mutex);

        if (stop_now)
            break;

        sceAudioOutOutput(handle, have_data ? output : silence);
    }
}
