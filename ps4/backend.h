#pragma once

#include "app.h"
#include "storage.h"
#include "video.h"
#include "audio.h"

#include <chiaki/log.h>
#include <chiaki/session.h>
#include <chiaki/regist.h>
#include <chiaki/controller.h>
#include <chiaki/opusdecoder.h>
#include <chiaki/base64.h>
#include <chiaki/common.h>
#include <chiaki/remote/holepunch.h>

#include <pthread.h>

/*
 * Eine laufende Remote-Play-Sitzung.
 *
 * libchiaki besitzt den Netzwerk-Thread. Decoder und Audio haben eigene
 * Threads; die UI ruft nur start/stop, Controller-Updates und Statusabfragen
 * auf. Alle Callbacks bleiben waehrend stop() gueltig, weil zuerst die
 * Session beendet und erst danach Decoder und Audio abgebaut werden.
 */
class RpBackend
{
public:
    RpBackend();
    ~RpBackend();

    bool start(const RpHost &host, const RpSettings &settings,
               RpAudio *audio, char *error, size_t error_size);
    void stop();

    void set_controller(const OrbisPadData &pad);
    /* Controller getrennt: den virtuellen Controller auf neutral stellen,
     * damit auf der PS5 keine Taste gedrueckt bleibt. */
    void release_controller();
    void set_login_pin(const char *digits);

    bool login_pin_required() const { return login_pin_needed; }
    bool quit_pending() const { return quit_flag; }
    bool start_failed() const { return start_failed_flag; }
    void get_start_error(char *out, size_t size);
    const char *quit_reason();
    void get_status(char *out, size_t size);
    bool copy_frame(uint8_t *destination, size_t size) { return decoder.copy_latest(destination, size); }
    const char *host_name() const { return host_label; }
    const char *host_address() const { return host_addr; }

    void set_rumble_target(int pad_handle) { rumble_pad = pad_handle; }

private:
    static void event_callback(ChiakiEvent *event, void *user);
    static bool video_callback(uint8_t *buf, size_t buf_size, int32_t frames_lost,
                               bool frame_recovered, void *user);
    static void audio_settings_callback(uint32_t channels, uint32_t rate, void *user);
    static void audio_frame_callback(int16_t *buf, size_t samples_count, void *user);
    static void idr_callback(void *user);
    static void log_callback(ChiakiLogLevel level, const char *msg, void *user);
    static void *remote_thread_entry(void *arg);

    void remote_thread();
    void fill_connect_info(ChiakiConnectInfo *connect_info) const;
    bool setup_holepunch(ChiakiConnectInfo *connect_info, char *error, size_t error_size);
    bool begin_session(ChiakiConnectInfo *connect_info, char *error, size_t error_size);
    void set_start_error(const char *text);
    void set_status(const char *text);
    void request_idr();
    void clear_login_pin_request();
    void on_event(ChiakiEvent *event);
    void on_rumble(uint8_t left, uint8_t right);
    void on_light(const uint8_t *rgb);
    void on_player_index(uint8_t index);

    ChiakiLog log;
    ChiakiSession session;
    ChiakiOpusDecoder opus;
    bool session_initialized;
    std::atomic<bool> session_started;
    bool opus_ready;

    pthread_t remote_thread_handle;
    std::atomic<bool> remote_thread_running;
    std::atomic<bool> start_failed_flag;
    std::atomic<ChiakiHolepunchSession> holepunch;
    std::mutex start_error_mutex;
    char start_error_text[192];

    RpAudio *audio;
    RpHost host;
    RpSettings settings;

    std::atomic<bool> login_pin_needed;
    std::atomic<bool> quit_flag;

    std::mutex status_mutex;
    char status_text[256];
    char quit_reason_text[128];
    char host_label[64];
    char host_addr[64];

    int rumble_pad;
    int last_left;
    int last_right;
    bool led_from_game;
    int audio_channels;

    RpH264Decoder decoder;
};

/* Registrierung eines neuen Hosts. Die callback-basierte libchiaki-API wird
 * fuer die UI auf einen kleinen Zustand abgebildet. */
class RpPairing
{
public:
    enum { IDLE = 0, RUNNING, SUCCESS, FAILED };

    RpPairing();
    ~RpPairing();

    bool begin(const char *address, const char *pin, const char *account_b64,
               char *error, size_t error_size);
    void poll();
    void cancel();
    int state() const { return state_value; }
    const RpHost &result() const { return host; }
    void get_message(char *out, size_t size);

private:
    static void regist_callback(ChiakiRegistEvent *event, void *user);
    static void log_callback(ChiakiLogLevel level, const char *msg, void *user);

    ChiakiLog log;
    ChiakiRegist regist;
    bool started;
    std::atomic<int> state_value;
    RpHost host;
    std::mutex message_mutex;
    char message[192];
};
