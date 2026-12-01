#pragma once

#include "app.h"

#include <pthread.h>

/*
 * Audioausgabe ueber sceAudioOut.
 *
 * Chiaki liefert bereits decodiertes PCM (ueber chiaki_opus_decoder). Der
 * Audio-Thread schiebt immer genau ein Grain (480 Samples, 10 ms) in die
 * Hardware. Bei Unterlauf wird Stille ausgegeben, damit die Wiedergabe nicht
 * dauerhaft versetzt.
 */
class RpAudio
{
public:
    RpAudio();
    ~RpAudio();

    bool start(int volume, char *error, size_t error_size);
    void stop();
    void push(const int16_t *samples, int sample_count, int channels);

private:
    static void *thread_entry(void *user);
    void thread_loop();

    int handle;
    bool running;
    bool stopping;
    int volume;
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t condition;

    int16_t ring[8][480 * 2];
    int ring_head;
    int ring_count;
};
