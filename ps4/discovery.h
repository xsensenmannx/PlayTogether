#pragma once

#include <stdint.h>

/*
 * Play Together: Hosts im eigenen Netzwerk finden.
 *
 * Die Engine antwortet auf UDP 19261 auf eine kurze Probe mit Name, Port,
 * Version, Kennung und der Zahl der offenen Runden. Das ist derselbe Weg,
 * den die Play-App auf PS5, PC und Handy geht; die PS4 braucht damit keine
 * abgetippte Adresse mehr.
 *
 * Die Suche laeuft im UI-Thread: poll() sendet die Probe in kurzen Abstaenden
 * und liest alle Antworten ohne Blockieren. Nach der ersten Suche fragt sie
 * im ruhigeren Takt weiter, damit Liste und Trefferzahl aktuell bleiben.
 * So gibt es keinen zusätzlichen Thread und keinen Zustand, der beim
 * Verlassen des Bildschirms stehen bleibt.
 */

struct RpDiscoveryHost
{
    char name[65];
    char address[72];   /* "192.168.1.10:19113" */
    char version[24];
    char id[72];
    int port;
    int together;       /* offene Play-Together-Runden mit spielendem Host */
    bool you_known;     /* die Engine kennt diese PS4 */
    bool you_streaming; /* die Engine streamt diese PS4 gerade */
    bool you_paired;    /* die Play-App dieser PS4 ist dort gepaart */
    char you_name[65];  /* Name dieser PS4 in der Engine */
    uint32_t seen_ms;
};

class RpDiscovery
{
public:
    RpDiscovery();

    bool start();
    void refresh();
    void stop();
    void poll();
    /* Optional: die zuletzt gespeicherte Host-Adresse. Ist sie eine
     * IPv4-Adresse, wird sie zusaetzlich direkt angefunkt. */
    void set_hint(const char *address);

    bool active() const { return fd >= 0; }
    bool scanning() const;
    int count() const { return host_count; }
    /* Hosts, die gerade eine Runde offen haben. */
    int open_count() const;
    const RpDiscoveryHost *host(int index) const;
    const char *error() const { return error_text; }

private:
    void close_socket();
    void send_probe(uint32_t now);
    void receive_all(uint32_t now);
    void add_host(const RpDiscoveryHost &found, uint32_t now);

    int fd;
    uint32_t hint_ip;
    uint32_t started_ms;
    uint32_t last_probe_ms;
    uint32_t last_poll_ms;
    int host_count;
    bool announced;
    RpDiscoveryHost hosts[16];
    char error_text[128];
};
