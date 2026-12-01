/*
 * Play Together Host-Client: Spielebibliothek, Starten und Schliessen.
 *
 * Die PS4 spricht die Spiele-API des Play Together Hosts direkt an
 * (Standardport 9180). Dafuer muss im Play Together Host der LAN-Zugriff
 * aktiviert sein. Der Token kommt von GET /api/token und wird nur im Speicher
 * gehalten.
 *
 * Netzwerk und JSON laufen in einem eigenen Thread, damit die Oberflaeche
 * waehrend des Ladens, Startens und Schliessens bedienbar bleibt.
 */

#pragma once

#include "app.h"

#include <pthread.h>

#define RP_MINION_PORT 9180
#define RP_MINION_GAMES_MAX 512
#define RP_MINION_NAME_MAX 128

struct RpMinionGame
{
    char title_id[16];
    uint32_t app_id;
    char name[RP_MINION_NAME_MAX];
};

class RpMinion
{
public:
    enum State
    {
        IDLE = 0,
        LISTING,
        READY,
        LAUNCHING,
        LAUNCHED,
        CLOSING,
        CLOSED,
        FAILED
    };

    RpMinion();

    bool begin_list(const char *host);
    bool begin_launch(const char *title_id, uint32_t app_id);
    bool begin_close(uint32_t app_id);

    int state() const { return state_.load(); }
    bool busy() const;
    bool has_list() const { return listed_.load(); }

    const char *error() const { return error_; }
    const char *version() const { return version_; }
    const char *host() const { return host_; }

    int game_count() const { return game_count_; }
    const RpMinionGame &game(int index) const { return games_[index]; }

    bool running(char *title_id, size_t title_size, uint32_t *app_id) const;

private:
    enum Op
    {
        OP_NONE = 0,
        OP_LIST,
        OP_LAUNCH,
        OP_CLOSE
    };

    static void *thread_entry(void *arg);
    void run();

    bool run_list();
    bool run_launch();
    bool run_close();

    bool start_thread();
    void set_error_text(const char *text);
    void set_running(const char *title_id, uint32_t app_id);
    void clear_running();

    std::atomic<int> state_;
    std::atomic<int> op_;
    std::atomic<bool> listed_;

    char host_[192];
    char launch_title_[16];
    uint32_t launched_app_id_;
    uint32_t close_app_id_;

    char error_[224];
    char version_[96];

    RpMinionGame games_[RP_MINION_GAMES_MAX];
    int game_count_;

    char running_title_[16];
    uint32_t running_app_id_;
};
