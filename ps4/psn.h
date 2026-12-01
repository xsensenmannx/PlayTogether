#pragma once

#include "app.h"

#include <netinet/in.h>
#include <chiaki/remote/holepunch.h>

#include <pthread.h>

/* PSN-Hilfen fuer den Internet-Modus.
 *
 * Der Token wird nicht in der App erzeugt: PS4-Systemsoftware und PSN-Login
 * sind dafuer zu unterschiedlich. Er kommt als Textdatei von chiaki-ng:
 *   /data/ps4remoteplay/psn_token.txt
 */
void rp_psn_curl_init();
bool rp_psn_read_token(char *out, size_t size, char *error, size_t error_size);
bool rp_psn_read_refresh_token(char *out, size_t size);
bool rp_psn_refresh_access_token(char *access, size_t access_size,
                                 char *refresh, size_t refresh_size,
                                 char *error, size_t error_size);
bool rp_psn_token_present();
bool rp_psn_prepare_ca(char *error, size_t error_size);
void rp_psn_duid_to_hex(const uint8_t uid[32], char out[RP_PSN_DUID_MAX]);
bool rp_psn_duid_from_hex(const char *text, uint8_t out[32]);
bool rp_psn_account_id_valid(const char *b64, char *detail, size_t detail_size);

/* Sichtbare Vorpruefung vor dem PSN/Holepunch-Start. Sie prueft nur lokale
 * Voraussetzungen (CA, Token-Datei, Account-ID, DUID); Token-Ablauf und
 * PSN-Erreichbarkeit werden erst beim Verbindungsaufbau geprueft. */
struct RpPsnPreflight
{
    bool ca_ok;
    char ca_detail[160];
    bool token_ok;
    char token_detail[160];
    bool refresh_ok;
    char refresh_detail[160];
    bool account_ok;
    char account_detail[160];
    bool duid_ok;
    char duid_detail[160];

    bool ready() const { return ca_ok && token_ok && account_ok && duid_ok; }
};

void rp_psn_preflight(const char *account_b64, const char *duid, RpPsnPreflight *out);

/* Asynchrone PSN-Geraeteliste. chiaki_holepunch_list_devices blockiert
 * (HTTPS + JSON), deshalb laeuft sie in einem eigenen Thread und die
 * Oberflaeche bleibt bedienbar. */
class RpPsnBrowser
{
public:
    enum State
    {
        IDLE = 0,
        RUNNING,
        DONE,
        FAILED
    };

    struct Device
    {
        char name[64];
        uint8_t uid[32];
    };

    RpPsnBrowser();
    ~RpPsnBrowser();

    bool begin(const char *token);
    void poll();

    int state() const { return state_; }
    int count() const { return count_; }
    const Device &device(int index) const { return devices_[index]; }
    const char *message() const { return message_; }

private:
    static void *thread_entry(void *arg);
    void run();

    std::atomic<int> state_;
    pthread_t thread_;
    std::atomic<bool> thread_started_;
    char token_[RP_PSN_TOKEN_MAX];
    Device devices_[8];
    std::atomic<int> count_;
    char message_[192];
};
