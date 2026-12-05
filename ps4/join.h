#pragma once

#include "app.h"
#include "audio.h"
#include "video.h"

#include <pthread.h>
#include <atomic>
#include <mutex>

struct OpusDecoder;
struct RpJoinTls;

/*
 * Play Together: ein Gast an einer laufenden Runde auf dem Host-Rechner.
 *
 * Die App verbindet sich direkt mit dem Play Together Host - im LAN ueber
 * ws://<host>:<port>/api/join/ws, ueber das Internet ueber
 * wss://<host>/<basis>/api/join/ws. Der verschluesselte Weg nutzt mbedTLS
 * mit dem mitgelieferten CA-Bundle und SNI, damit auch ein Host hinter
 * einem oeffentlichen Reverse-Proxy erreichbar ist.
 *
 * Der Netzwerk-Thread besitzt den Socket. Decoder und Opus laufen in
 * eigenen Threads; die UI ruft nur start/stop, Controller-Updates und
 * Statusabfragen auf.
 */
class RpJoinClient
{
public:
    enum State
    {
        IDLE = 0,
        CONNECTING,
        ASKING,
        WAITING,
        JOINED,
        RECONNECTING,
        REFUSED,
        ENDED
    };

    RpJoinClient();
    ~RpJoinClient();

    /* Adresse darf "IP", "IP:PORT", "http://IP:PORT", "https://host/basis"
     * oder eine vollstaendige Join-URL sein. Ohne Schema gilt ws://, ohne
     * Port 19113. Bei https/wss gilt Port 443 und TLS mit CA-Pruefung. */
    bool start(const char *address, const char *name, const char *code,
               RpAudio *audio, char *error, size_t error_size);
    void stop();

    int state() const { return state_value.load(); }
    bool active() const { return state_value.load() != IDLE; }
    void get_status(char *out, size_t size);
    void get_reason(char *out, size_t size);
    /* Warum die PS5 das vom Host gewaehlte Profil nicht uebernommen hat,
     * bereits als deutscher Text; leer, wenn kein Hinweis vorliegt. */
    void get_seat_note(char *out, size_t size);
    /* Warnung des Hosts, dass der laufende Codec (HEVC/Main10) auf dieser
     * PS4 nicht dargestellt werden kann; leer, wenn keine Warnung vorliegt. */
    void get_codec_note(char *out, size_t size);
    void get_address(char *out, size_t size);

    bool copy_frame(uint8_t *destination, size_t size)
    {
        bool fresh = decoder.copy_latest(destination, size);
        if (fresh)
        {
            /* Ein Bild nach ueber 100 ms Luecke ist ein Stocker; der Host
             * bekommt die Zahl in seinem Gaestepanel zu sehen. */
            uint32_t now = rp_now_ms();
            uint32_t previous = last_picture_ms.load();
            if (previous && now - previous > 100)
            {
                uint32_t gap = now - previous;
                stats_stalls.fetch_add(1);
                stats_stall_ms.fetch_add(gap);
                if (gap > stats_worst_stall.load())
                    stats_worst_stall.store(gap);
            }
            last_picture_ms.store(now);
            picture_seen.store(true);
            stats_frames.fetch_add(1);
        }
        return fresh;
    }

    int player() const { return player_value.load(); }
    int rtt_ms() const { return rtt_value.load(); }
    int last_width() const { return width_value.load(); }
    int last_height() const { return height_value.load(); }
    bool hevc() const { return hevc_value.load(); }
    bool have_picture() const { return picture_seen.load(); }
    bool have_sound() const { return sound_seen.load(); }
    /* Die PS5 nimmt die Pad-Frames dieses Gasts nicht an: Tasten kommen
     * nicht im Spiel an (der Host meldet es im Status). */
    bool pad_refused() const { return pad_refused_value.load(); }

    void set_controller(const OrbisPadData &pad);
    /* Der Controller ist getrennt: alle Tasten und Sensoren auf neutral. */
    void release_controller();
    void request_leave();
    /* Rumble vom Host (0-255 je Motor). true, wenn sich etwas geaendert hat. */
    bool take_rumble(int *left, int *right);
    /* Lightbar-Farbe vom Host (0-255). true, wenn eine neue Farbe wartet. */
    bool take_light(int *red, int *green, int *blue);

private:
    static void *thread_entry(void *user);
    void run();

    bool open_socket(char *error, size_t error_size, int *out_socket);
    bool tls_start(int socket, char *error, size_t error_size);
    void tls_stop();
    bool transport_send(int socket, const void *data, size_t size);
    bool handshake(int socket, char *error, size_t error_size);
    bool recv_all(int socket, void *data, size_t size, uint32_t deadline_ms);
    bool ws_send(int socket, uint8_t opcode, const uint8_t *data, size_t size);
    void retry_pause();
    int session_loop(int socket);
    void send_hello(int socket);
    void send_ping(int socket, uint32_t now);
    void send_stats(int socket);
    void send_pad(int socket, uint32_t now, bool force);
    void send_text(int socket, const char *text);
    void send_leave(int socket);

    void handle_text(const char *text);
    void handle_binary(const uint8_t *data, size_t size);
    void handle_video_header(const uint8_t *data, size_t size);
    void handle_audio_header(const uint8_t *data, size_t size);
    void handle_audio_frame(const uint8_t *data, size_t size);

    void set_state(int state, const char *status);
    void set_reason(const char *reason);
    void set_status(const char *status);
    void set_codec_note(const char *warning);
    void update_joined_info(int player, const char *token, bool hevc, bool track);
    void reset_stats();

    void reset_audio_decoder();
    bool ensure_audio_decoder(char *error, size_t error_size);

    uint32_t now_ms() const;
    bool stopping() const { return stop_flag.load(); }

    std::atomic<int> state_value;
    std::atomic<int> player_value;
    std::atomic<int> rtt_value;
    std::atomic<int> width_value;
    std::atomic<int> height_value;
    std::atomic<bool> hevc_value;
    std::atomic<bool> picture_seen;
    std::atomic<bool> sound_seen;
    std::atomic<bool> pad_refused_value;
    std::atomic<bool> stop_flag;
    std::atomic<bool> leave_flag;
    std::atomic<bool> thread_running;
    std::atomic<bool> thread_created;

    pthread_t thread;
    pthread_mutex_t lock;

    char host[192];
    char name[40];
    char code[80];
    /* Langschluessel aus einem Einladungslink (#i=...). Er hat Vorrang vor
     * dem kurzen Code und wird als "invite" im Hello gesendet. */
    char invite[80];
    char resume_token[160];
    char address_text[256];
    /* Ziel der Verbindung, einmal beim Start geparst. open_socket und
     * handshake lesen nur noch diese Felder. */
    bool secure;
    uint16_t port;
    char ws_path[192];
    bool hevc_hw;
    RpJoinTls *tls;

    RpAudio *audio;
    RpH264Decoder decoder;
    OpusDecoder *opus;
    int16_t *pcm_buffer;
    int audio_channels;
    int audio_frame_size;
    int last_audio_index;

    uint32_t sequence;
    uint32_t last_pad_ms;
    uint32_t last_ping_ms;
    uint32_t last_rx_ms;
    uint32_t resume_until_ms;
    uint32_t waiting_since_ms;
    uint32_t retry_delay_ms;
    uint32_t last_key_ask_ms;
    bool joined_once;
    bool host_away;
    bool reconnect_now;

    uint32_t pad_buttons;
    uint8_t pad_lx, pad_ly, pad_rx, pad_ry, pad_l2, pad_r2;
    uint8_t pad_touch_count;
    uint8_t pad_touch_id[2];
    uint16_t pad_touch_x[2], pad_touch_y[2];
    bool pad_motion_valid;
    float pad_gyro[3];
    float pad_accel[3];
    uint32_t pad_sent_buttons;
    uint8_t pad_sent_lx, pad_sent_ly, pad_sent_rx, pad_sent_ry;
    uint8_t pad_sent_l2, pad_sent_r2, pad_sent_touch_count;
    uint8_t pad_sent_touch_id[2];
    uint16_t pad_sent_touch_x[2], pad_sent_touch_y[2];
    bool pad_sent_motion_valid;
    float pad_sent_gyro[3];
    float pad_sent_accel[3];

    int rumble_left;
    int rumble_right;
    int rumble_seen_left;
    int rumble_seen_right;

    int light_red;
    int light_green;
    int light_blue;
    bool light_pending;

    std::atomic<uint32_t> last_picture_ms;
    std::atomic<uint32_t> last_video_rx_ms;
    bool key_waiting;
    std::atomic<uint32_t> stats_frames;
    std::atomic<uint32_t> stats_late;
    std::atomic<uint32_t> stats_stalls;
    std::atomic<uint32_t> stats_stall_ms;
    std::atomic<uint32_t> stats_worst_stall;
    std::atomic<uint32_t> stats_key_waits;

    std::mutex text_mutex;
    char status_text[192];
    char reason_text[192];
    char seat_note_text[96];
    char codec_note_text[160];

    uint8_t *rx_buffer;
    size_t rx_capacity;
    uint8_t video_header[2048];
    size_t video_header_size;
};
