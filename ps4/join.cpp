/*
 * Play Together: Gast-Verbindung zum Play Together Host im LAN.
 *
 * Der Ablauf ist derselbe wie in der Android-/Windows-/Linux-App:
 *   WebSocket /api/join/ws  ->  {"hello":{...}}  ->  Host fragt nach
 *   Freigabe  ->  {"stage":"joined"}  ->  Bild (Art 0/1), Ton (Art 3/4),
 *   eigener virtueller Controller (Binaer-Padframes).
 *
 * Kein WebRTC, keine Cloud: die PS4 spricht die Engine direkt ueber die
 * LAN-Adresse an. Das ist der belastbare Weg und der, den der Host ohnehin
 * fuer Handy und PC anbietet.
 */

#include "join.h"
#include "hwdec.h"
#include "log.h"

#include <unistd.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

extern "C"
{
#include <opus/opus.h>
#include <mbedtls/ssl.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
}

#define JOIN_DEFAULT_PORT 19113
#define JOIN_RX_CAPACITY (4 * 1024 * 1024)
#define JOIN_CONNECT_TIMEOUT_MS 5000
#define JOIN_HANDSHAKE_TIMEOUT_MS 5000
#define JOIN_FRAME_TIMEOUT_MS 15000
#define JOIN_SEND_TIMEOUT_MS 3000
#define JOIN_RECV_POLL_MS 200
#define JOIN_SILENCE_MS 3500
#define JOIN_ASK_TIMEOUT_MS 120000
#define JOIN_HOST_WAIT_MS 60000
#define JOIN_HOST_WAIT_SLACK_MS 5000
#define JOIN_RESUME_WINDOW_MS 60000
#define JOIN_RETRY_MIN_MS 250
#define JOIN_RETRY_MAX_MS 4000
#define JOIN_PCM_SAMPLES 5760
#define JOIN_WS_KEY "dGhlIHNhbXBsZSBub25jZQ=="

/* Die Engine 13.x zeigt dem Host, welches Geraet beitritt, und warnt, wenn
 * dessen App den laufenden Codec nicht kann. Die PS4 meldet HEVC nur, wenn
 * der Hardwaredecoder (libSceVideodec2 + HEVC-Modul) wirklich initialisiert
 * werden konnte. Aeltere Engines ignorieren das Feld. */
#define JOIN_CLIENT_INFO_FMT \
    ",\"client\":{\"kind\":\"ps4\",\"app\":\"playtogether\",\"v\":\"" RP_VERSION \
    "\",\"caps\":{\"hevc\":%s,\"main10\":false,\"raw_pad\":false,\"timing\":false}}"

/* ------------------------------------------------------------------------- */
/* Kleine Helfer                                                             */
/* ------------------------------------------------------------------------- */

static uint32_t join_random_state = 0x9E3779B9u;

static void join_random_seed()
{
    join_random_state ^= rp_now_ms() * 2654435761u;
    if (join_random_state == 0)
        join_random_state = 0x1234567u;
}

static uint32_t join_random()
{
    uint32_t x = join_random_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    join_random_state = x ? x : 0x1234567u;
    return join_random_state;
}

static void join_random_bytes(uint8_t *out, size_t size)
{
    for (size_t index = 0; index < size; index++)
        out[index] = (uint8_t)(join_random() >> ((index & 3) * 8));
}

static void join_sleep_ms(uint32_t ms)
{
    sceKernelUsleep((unsigned int)ms * 1000u);
}

static bool join_before(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) < 0;
}

static bool join_send_all(int fd, const void *data, size_t size)
{
    const uint8_t *cursor = (const uint8_t *)data;
    while (size > 0)
    {
        int written = (int)send(fd, cursor, size, 0);
        if (written < 0)
        {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (written == 0)
            return false;
        cursor += written;
        size -= (size_t)written;
    }
    return true;
}

/* Ein JSON-Feld ohne Bibliothek: die Engine schreibt kompaktes JSON, die
 * Werte sind Zahlen, boolesche Werte oder kurze Zeichenketten. */
static bool join_json_string(const char *json, const char *key, char *out, size_t out_size)
{
    if (!json || !key || !out || out_size == 0)
        return false;
    char pattern[48];
    snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    const char *cursor = strstr(json, pattern);
    if (!cursor)
        return false;
    cursor += strlen(pattern);
    size_t used = 0;
    while (*cursor && *cursor != '"' && used + 1 < out_size)
    {
        char value = *cursor++;
        if (value == '\\' && *cursor)
        {
            char escaped = *cursor++;
            if (escaped == 'n') value = '\n';
            else if (escaped == 't') value = '\t';
            else value = escaped;
        }
        out[used++] = value;
    }
    out[used] = 0;
    return used > 0;
}

static bool join_json_int(const char *json, const char *key, int *out)
{
    if (!json || !key || !out)
        return false;
    char pattern[48];
    snprintf(pattern, sizeof(pattern), "\"%s\":", key);
    const char *cursor = strstr(json, pattern);
    if (!cursor)
        return false;
    cursor += strlen(pattern);
    char *end = 0;
    long value = strtol(cursor, &end, 10);
    if (end == cursor)
        return false;
    *out = (int)value;
    return true;
}

static bool join_json_bool(const char *json, const char *key)
{
    if (!json || !key)
        return false;
    char pattern[48];
    snprintf(pattern, sizeof(pattern), "\"%s\":true", key);
    return strstr(json, pattern) != 0;
}

/* Annex-B: starts a picture a fresh decoder can begin at. */
static bool join_keyframe(const uint8_t *data, size_t size, bool hevc)
{
    for (size_t index = 0; index + 3 < size; index++)
    {
        if (data[index] != 0 || data[index + 1] != 0 || data[index + 2] != 1)
            continue;
        if (hevc)
        {
            unsigned int type = (data[index + 3] >> 1) & 0x3F;
            if (type >= 16 && type <= 21)
                return true;
            if (type < 16)
                return false;
        }
        else
        {
            unsigned int type = data[index + 3] & 0x1F;
            if (type == 5)
                return true;
            if (type == 1)
                return false;
        }
    }
    return false;
}

static const char *join_why_text(const char *why)
{
    if (!why) return "Beitritt abgelehnt.";
    if (strcmp(why, "key") == 0) return "Der Host braucht einen gueltigen Einladungslink oder Code.";
    if (strcmp(why, "code") == 0) return "Der Code stimmt nicht. Bitte Eingabe pruefen.";
    if (strcmp(why, "friend") == 0) return "Der Host kennt diese Wiederkehr nicht mehr.";
    if (strcmp(why, "expired") == 0) return "Der reservierte Platz ist abgelaufen.";
    if (strcmp(why, "full") == 0) return "Die Runde ist voll (hoechstens 3 Gaeste).";
    if (strcmp(why, "denied") == 0) return "Der Host hat den Beitritt abgelehnt.";
    if (strcmp(why, "no_answer") == 0) return "Der Host hat nicht rechtzeitig geantwortet.";
    if (strcmp(why, "closed") == 0) return "Play Together wurde auf dem Host beendet.";
    if (strcmp(why, "old_helper") == 0) return "Der Host ist zu alt. Bitte Play Together auf dem Host aktualisieren.";
    if (strcmp(why, "not_playing") == 0) return "Der Host spielt gerade nicht.";
    if (strcmp(why, "unreachable") == 0) return "Der Host ist nicht erreichbar.";
    if (strcmp(why, "address") == 0) return "Die Adresse des Hosts ist ungueltig.";
    if (strcmp(why, "slow_down") == 0) return "Zu viele falsche Codes. Bitte eine Minute warten.";
    if (strcmp(why, "seat_taken") == 0) return "Der Host braucht seinen Controller zurueck.";
    if (strcmp(why, "hello") == 0) return "Der Host hat die Anmeldung nicht verstanden.";
    if (strcmp(why, "kicked") == 0 || strcmp(why, "removed") == 0)
        return "Du wurdest vom Host entfernt.";
    if (strcmp(why, "host_stopped") == 0) return "Der Host hat das Spiel beendet.";
    if (strcmp(why, "replaced") == 0) return "Dieser Platz wurde auf einem anderen Geraet geoeffnet.";
    if (strcmp(why, "lost") == 0 || strcmp(why, "pad_lost") == 0)
        return "Der virtuelle Controller wurde auf der Konsole getrennt.";
    return "Beitritt abgelehnt.";
}

/* Warum die PS5 das gewaehlte Profil nicht uebernommen hat (seat_note). */
static const char *join_seat_note_text(const char *note)
{
    if (!note) return "";
    if (strcmp(note, "starting") == 0)
        return "PROFIL WIRD AUF DER PS5 VORBEREITET";
    if (strcmp(note, "unavailable") == 0)
        return "PROFILWAHL AUF DER PS5 NICHT VERFUEGBAR";
    if (strcmp(note, "signed_out") == 0)
        return "PROFIL IST AUF DER PS5 NICHT ANGEMELDET";
    if (strcmp(note, "unknown") == 0)
        return "PS5 MELDET KEIN ANGEMELDETES PROFIL";
    if (strcmp(note, "owner") == 0)
        return "HOST-PROFIL KANN NICHT UEBERNOMMEN WERDEN";
    if (strcmp(note, "failed") == 0)
        return "PS5 HAT DAS PROFIL NICHT UEBERNOMMEN";
    if (strcmp(note, "old_helper") == 0)
        return "HOST-HILFE IST ZU ALT FUER DIE PROFILWAHL";
    return "PROFIL KONNTE AUF DER PS5 NICHT GEWAEHLT WERDEN";
}

/* Der Host meldet, dass seine laufende Bildspur nicht zum Gast passt. Die
 * PS4 meldet HEVC nur nach erfolgreicher Hardwarepruefung und Main10 nie;
 * ein solcher Hinweis bleibt sichtbar, bis der Host ihn zuruecknimmt. */
static const char *join_codec_note_text(const char *warning)
{
    if (!warning || !warning[0])
        return "";
    if (strcmp(warning, "hevc") == 0)
        return "HOST STREAMT HEVC - DIE PS4 KANN DAS NICHT ZEIGEN. HOST BITTE AUF H.264 STELLEN.";
    if (strcmp(warning, "main10") == 0)
        return "HOST STREAMT HDR/MAIN10 - DIE PS4 KANN DAS NICHT ZEIGEN. HOST BITTE AUF H.264 OHNE HDR STELLEN.";
    return "";
}

/* Lightbar-Farbe je Spielerplatz, wie sie die Referenzclients setzen. */
static void join_player_color(int player, int *red, int *green, int *blue)
{
    switch (player)
    {
        case 1: *red = 0; *green = 0; *blue = 255; break;
        case 2: *red = 255; *green = 0; *blue = 0; break;
        case 3: *red = 0; *green = 255; *blue = 0; break;
        default: *red = 255; *green = 0; *blue = 255; break;
    }
}

/* Ein Einladungsschluessel der Engine: 32 Hex-Zeichen, Gross-/Kleinschreibung
 * egal. Der Host vergleicht ihn byteweise, deshalb wird er klein gespeichert. */
static bool join_hex_invite(const char *text, char *out, size_t out_size)
{
    if (out && out_size)
        out[0] = 0;
    if (!text || !text[0] || out_size < 33)
        return false;
    size_t used = 0;
    for (const char *cursor = text; *cursor; cursor++)
    {
        unsigned char ch = (unsigned char)*cursor;
        if (!isxdigit(ch) || used + 1 >= out_size)
        {
            out[0] = 0;
            return false;
        }
        out[used++] = (char)tolower(ch);
    }
    if (used != 32)
    {
        out[0] = 0;
        return false;
    }
    out[used] = 0;
    return true;
}

/* Liest "#i=<key>", "?i=<key>" oder "#invite=<key>" aus einem Join-Link.
 * Rueckgabe: 1 = gueltig, 0 = nicht vorhanden, -1 = vorhanden, aber kaputt. */
static int join_link_invite(const char *text, char *invite, size_t invite_size)
{
    for (const char *cursor = text; *cursor; cursor++)
    {
        if (*cursor != '#' && *cursor != '?' && *cursor != '&')
            continue;

        const char *key = cursor + 1;
        const char *value = 0;
        if ((key[0] == 'i' || key[0] == 'I') && key[1] == '=')
        {
            value = key + 2;
        }
        else
        {
            static const char *names[] = { "invite", "INVITE", "Invite" };
            for (size_t i = 0; i < sizeof(names) / sizeof(names[0]) && !value; i++)
            {
                size_t length = strlen(names[i]);
                bool same = true;
                for (size_t n = 0; n < length && same; n++)
                    same = tolower((unsigned char)key[n]) == names[i][n];
                if (same && key[length] == '=')
                    value = key + length + 1;
            }
        }
        if (!value)
            continue;

        char raw[128];
        size_t used = 0;
        while (*value && *value != '&' && *value != '#' && *value != '/' &&
               *value != '?' && used + 1 < sizeof(raw))
            raw[used++] = *value++;
        raw[used] = 0;
        return join_hex_invite(raw, invite, invite_size) ? 1 : -1;
    }
    return 0;
}

static bool join_has_scheme(const char *text, const char *scheme)
{
    while (*scheme)
    {
        if (tolower((unsigned char)*text) != *scheme)
            return false;
        text++;
        scheme++;
    }
    return true;
}

/* Aus einer Join-Seite (â€¦/join#i=â€¦) oder einer Basis-URL wird der
 * WebSocket-Pfad der Engine. Der Host veroeffentlicht seinen Internet-Link
 * bereits als â€¦/<basis>/api/join/ws; beide Formen sind erlaubt. */
/* Host und Port fuer Meldungen und den HTTP-Host-Header. IPv6-Literale
 * muessen in eckigen Klammern stehen, sonst ist der Port nicht eindeutig. */
static void join_endpoint_text(const char *host, int port, char *out, size_t out_size)
{
    if (host && strchr(host, ':'))
        snprintf(out, out_size, "[%s]:%d", host, port);
    else
        snprintf(out, out_size, "%s:%d", host ? host : "", port);
}

static bool join_parse_port(const char *digits, int *out_port,
                            char *error, size_t error_size)
{
    if (!digits || !digits[0])
    {
        snprintf(error, error_size, "Port fehlt nach dem Doppelpunkt.");
        return false;
    }
    for (const char *cursor = digits; *cursor; cursor++)
    {
        if (*cursor < '0' || *cursor > '9')
        {
            snprintf(error, error_size, "Port ist keine Zahl.");
            return false;
        }
    }
    int value = atoi(digits);
    if (value < 1 || value > 65535)
    {
        snprintf(error, error_size, "Port muss zwischen 1 und 65535 liegen.");
        return false;
    }
    *out_port = value;
    return true;
}

/* Pfad-Endungen duerfen getippt werden, wie sie auf der Tastatur stehen:
 * /JOIN oder /API/JOIN/WS sollen dieselbe Route treffen wie die
 * kleingeschriebene Form des Hosts. Die Basis davor bleibt unveraendert,
 * weil sie auf dem Server gross geschrieben sein kann. */
static bool join_suffix_ci(const char *text, size_t length, const char *suffix)
{
    size_t suffix_length = strlen(suffix);
    if (length < suffix_length)
        return false;
    for (size_t index = 0; index < suffix_length; index++)
    {
        unsigned char left = (unsigned char)text[length - suffix_length + index];
        unsigned char right = (unsigned char)suffix[index];
        if (tolower(left) != tolower(right))
            return false;
    }
    return true;
}

static void join_ws_path(const char *raw_path, char *out, size_t out_size){
    char path[192];
    path[0] = 0;
    if (raw_path && raw_path[0] == '/')
        rp_copy(path, sizeof(path), raw_path);

    /* Defensiv: Query und Fragment gehoeren nie in den WebSocket-Pfad. */
    char *mark = strpbrk(path, "?#");
    if (mark)
        *mark = 0;

    size_t length = strlen(path);
    while (length > 0 && path[length - 1] == '/')
        path[--length] = 0;

    static const char endpoint[] = "/api/join/ws";
    size_t endpoint_length = sizeof(endpoint) - 1;
    if (join_suffix_ci(path, length, endpoint))
    {
        rp_copy(out, out_size, path);
        rp_copy(out + length - endpoint_length, out_size - (length - endpoint_length),
                endpoint);
        return;
    }

    /* Erst /api/join pruefen: es endet ebenfalls auf /join und wuerde beim
     * Kuerzen sonst zu /api/api/join/ws. */
    static const char api_join[] = "/api/join";
    size_t api_length = sizeof(api_join) - 1;
    if (join_suffix_ci(path, length, api_join))
    {
        rp_copy(path + length - api_length, sizeof(path) - (length - api_length),
                api_join);
        snprintf(out, out_size, "%s/ws", path);
        return;
    }

    if (join_suffix_ci(path, length, "/join"))
    {
        path[length - 5] = 0;
        length -= 5;
    }

    if (length == 0)
        rp_copy(out, out_size, endpoint);
    else
        snprintf(out, out_size, "%s%s", path, endpoint);
}

static bool join_parse_address(const char *input, char *host, size_t host_size,
                               uint16_t *port, bool *secure, char *ws_path, size_t ws_path_size,
                               char *invite, size_t invite_size,
                               char *error, size_t error_size)
{
    if (invite && invite_size)
        invite[0] = 0;
    if (secure)
        *secure = false;
    if (ws_path && ws_path_size)
        ws_path[0] = 0;

    if (!input)
        input = "";
    char work[256];
    rp_copy(work, sizeof(work), input);

    char *start = work;
    while (*start == ' ' || *start == '\t')
        start++;
    size_t length = strlen(start);
    while (length > 0 && (start[length - 1] == ' ' || start[length - 1] == '\t'))
        start[--length] = 0;

    /* Ein kompletter Einladungslink darf den Langschluessel mitbringen:
     * https://host/basis/join#i=<32 Hex-Zeichen>. */
    int link_invite = join_link_invite(start, invite, invite_size);
    if (link_invite < 0)
    {
        snprintf(error, error_size,
                 "Der Einladungsschluessel im Link ist ungueltig (32 Hex-Zeichen erwartet).");
        return false;
    }

    bool tls = false;
    int port_value = JOIN_DEFAULT_PORT;
    if (join_has_scheme(start, "http://")) start += 7;
    else if (join_has_scheme(start, "ws://")) start += 5;
    else if (join_has_scheme(start, "https://")) { start += 8; tls = true; port_value = 443; }
    else if (join_has_scheme(start, "wss://")) { start += 6; tls = true; port_value = 443; }

    /* Query und Fragment gehoeren nicht zum Pfad. Danach beginnt der Pfad
     * am ersten Schraegstrich; davor steht host[:port]. */
    char *fragment = strpbrk(start, "?#");
    if (fragment)
        *fragment = 0;

    char raw_path[192];
    raw_path[0] = 0;
    char *slash = strchr(start, '/');
    if (slash)
    {
        rp_copy(raw_path, sizeof(raw_path), slash);
        *slash = 0;
    }

    char host_part[192];
    if (start[0] == '[')
    {
        /* IPv6 mit Port: [2001:db8::1]:19113 */
        char *close = strchr(start + 1, ']');
        if (!close)
        {
            snprintf(error, error_size, "IPv6-Adresse ohne schliessende Klammer.");
            return false;
        }
        *close = 0;
        rp_copy(host_part, sizeof(host_part), start + 1);
        const char *rest = close + 1;
        if (rest[0] == ':')
        {
            if (!join_parse_port(rest + 1, &port_value, error, error_size))
                return false;
        }
        else if (rest[0])
        {
            snprintf(error, error_size, "Nach der IPv6-Klammer darf nur :PORT stehen.");
            return false;
        }
    }
    else
    {
        int colons = 0;
        for (const char *cursor = start; *cursor; cursor++)
        {
            if (*cursor == ':')
                colons++;
        }
        if (colons == 1)
        {
            char *colon = strrchr(start, ':');
            *colon = 0;
            rp_copy(host_part, sizeof(host_part), start);
            if (!join_parse_port(colon + 1, &port_value, error, error_size))
                return false;
        }
        else
        {
            /* Kein Doppelpunkt (Name/IPv4) oder mehrere (IPv6 ohne Port). */
            rp_copy(host_part, sizeof(host_part), start);
        }
    }

    if (!host_part[0])
    {
        snprintf(error, error_size, "Adresse fehlt.");
        return false;
    }
    if (strcmp(host_part, "localhost") == 0)
        rp_copy(host_part, sizeof(host_part), "127.0.0.1");

    /* IPv4-Literal, IPv6-Literal oder DNS-Name. Ein Name wird erst beim
     * Verbinden aufgeloest, damit ein DNS-Ausfall nicht schon das Speichern
     * der Adresse verhindert. */
    struct in_addr parsed4;
    struct in6_addr parsed6;
    bool literal4 = inet_aton(host_part, &parsed4) != 0;
    bool literal6 = inet_pton(AF_INET6, host_part, &parsed6) == 1;
    if (!literal4 && !literal6)
    {
        bool valid = host_part[0] != 0;
        size_t host_length = strlen(host_part);
        if (host_length > 0 &&
            (host_part[0] == '-' || host_part[0] == '.' ||
             host_part[host_length - 1] == '-' || host_part[host_length - 1] == '.'))
            valid = false;
        for (size_t i = 0; valid && i < host_length; i++)
        {
            unsigned char ch = (unsigned char)host_part[i];
            if (!(isalnum(ch) || ch == '-' || ch == '.'))
                valid = false;
        }
        if (!valid)
        {
            snprintf(error, error_size,
                     "Nur IPv4-, IPv6-Adressen oder DNS-Namen, z.B. 192.168.1.10:19113, "
                     "[2001:db8::1]:19113 oder mein-pc.duckdns.org:19113 (eingegeben: %s).",
                     host_part);
            return false;
        }
    }

    join_ws_path(raw_path, ws_path, ws_path_size);
    rp_copy(host, host_size, host_part);
    *port = (uint16_t)port_value;
    if (secure)
        *secure = tls;
    return true;
}

/* ------------------------------------------------------------------------- */
/* TLS                                                                       */
/* ------------------------------------------------------------------------- */

struct RpJoinTls
{
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_entropy_context entropy;
    mbedtls_x509_crt ca;
    int fd;
};

static int join_tls_send_cb(void *ctx, const unsigned char *data, size_t size)
{
    RpJoinTls *tls = (RpJoinTls *)ctx;
    int written = (int)send(tls->fd, data, size, 0);
    if (written < 0)
    {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    return written;
}

static int join_tls_recv_cb(void *ctx, unsigned char *data, size_t size)
{
    RpJoinTls *tls = (RpJoinTls *)ctx;
    int got = (int)recv(tls->fd, data, size, 0);
    if (got < 0)
    {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
            return MBEDTLS_ERR_SSL_WANT_READ;
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    return got;
}

bool RpJoinClient::tls_start(int socket, char *error, size_t error_size)
{
    tls_stop();

    RpJoinTls *state = (RpJoinTls *)calloc(1, sizeof(RpJoinTls));
    if (!state)
    {
        snprintf(error, error_size, "Kein Speicher fuer TLS.");
        return false;
    }
    state->fd = socket;
    mbedtls_ssl_init(&state->ssl);
    mbedtls_ssl_config_init(&state->config);
    mbedtls_ctr_drbg_init(&state->drbg);
    mbedtls_entropy_init(&state->entropy);
    mbedtls_x509_crt_init(&state->ca);

    const char *ca_file = 0;
    if (access(RP_CA_FILE, R_OK) == 0)
        ca_file = RP_CA_FILE;
    else if (access("/app0/sce_sys/cacert.pem", R_OK) == 0)
        ca_file = "/app0/sce_sys/cacert.pem";
    if (!ca_file)
    {
        snprintf(error, error_size,
                 "CA-Bundle fehlt. Bitte die App mit installiertem PKG starten.");
        tls = state;
        tls_stop();
        return false;
    }
    int rc = mbedtls_x509_crt_parse_file(&state->ca, ca_file);
    if (rc < 0)
    {
        snprintf(error, error_size, "CA-Bundle ungueltig (%s).", ca_file);
        tls = state;
        tls_stop();
        return false;
    }

    static const char personal[] = "PlayTogether-PS4-TLS";
    rc = mbedtls_ctr_drbg_seed(&state->drbg, mbedtls_entropy_func,
                               &state->entropy,
                               (const unsigned char *)personal, sizeof(personal) - 1);
    if (rc != 0)
    {
        snprintf(error, error_size, "TLS-Zufall: -0x%04x", (unsigned)-rc);
        tls = state;
        tls_stop();
        return false;
    }

    rc = mbedtls_ssl_config_defaults(&state->config, MBEDTLS_SSL_IS_CLIENT,
                                     MBEDTLS_SSL_TRANSPORT_STREAM,
                                     MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc != 0)
    {
        snprintf(error, error_size, "TLS-Konfiguration: -0x%04x", (unsigned)-rc);
        tls = state;
        tls_stop();
        return false;
    }
    mbedtls_ssl_conf_min_version(&state->config, MBEDTLS_SSL_MAJOR_VERSION_3,
                                 MBEDTLS_SSL_MINOR_VERSION_3);
    mbedtls_ssl_conf_authmode(&state->config, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&state->config, &state->ca, 0);
    mbedtls_ssl_conf_rng(&state->config, mbedtls_ctr_drbg_random, &state->drbg);

    rc = mbedtls_ssl_setup(&state->ssl, &state->config);
    if (rc != 0)
    {
        snprintf(error, error_size, "TLS-Setup: -0x%04x", (unsigned)-rc);
        tls = state;
        tls_stop();
        return false;
    }
    rc = mbedtls_ssl_set_hostname(&state->ssl, host);
    if (rc != 0)
    {
        snprintf(error, error_size, "TLS-Hostname: -0x%04x", (unsigned)-rc);
        tls = state;
        tls_stop();
        return false;
    }
    mbedtls_ssl_set_bio(&state->ssl, state, join_tls_send_cb, join_tls_recv_cb, 0);

    uint32_t deadline = rp_now_ms() + JOIN_HANDSHAKE_TIMEOUT_MS;
    while (!stopping())
    {
        rc = mbedtls_ssl_handshake(&state->ssl);
        if (rc == 0)
            break;
        if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE)
        {
            if (!join_before(rp_now_ms(), deadline))
            {
                snprintf(error, error_size,
                         "TLS-Handshake Zeitueberschreitung. Bitte Uhrzeit der PS4 pruefen.");
                tls = state;
                tls_stop();
                return false;
            }
            join_sleep_ms(10);
            continue;
        }

        uint32_t flags = mbedtls_ssl_get_verify_result(&state->ssl);
        if (flags)
        {
            char detail[160];
            detail[0] = 0;
            mbedtls_x509_crt_verify_info(detail, sizeof(detail), "", flags);
            size_t used = strlen(detail);
            while (used > 0 && (detail[used - 1] == '\n' || detail[used - 1] == '\r'))
                detail[--used] = 0;
            snprintf(error, error_size, "TLS-Zertifikat: %s",
                     detail[0] ? detail : "Pruefung fehlgeschlagen");
        }
        else
        {
            char text[96];
            mbedtls_strerror(rc, text, sizeof(text));
            snprintf(error, error_size, "TLS-Handshake: %s%s",
                     text[0] ? text : "Fehler", "");
        }
        tls = state;
        tls_stop();
        return false;
    }

    tls = state;
    rp_log_write("join", "TLS bereit: %s %s, SNI %s",
                 mbedtls_ssl_get_version(&state->ssl),
                 mbedtls_ssl_get_ciphersuite(&state->ssl), host);
    return true;
}

void RpJoinClient::tls_stop()
{
    if (!tls)
        return;
    mbedtls_ssl_free(&tls->ssl);
    mbedtls_ssl_config_free(&tls->config);
    mbedtls_ctr_drbg_free(&tls->drbg);
    mbedtls_entropy_free(&tls->entropy);
    mbedtls_x509_crt_free(&tls->ca);
    free(tls);
    tls = 0;
}

bool RpJoinClient::transport_send(int fd, const void *data, size_t size)
{
    if (!tls)
        return join_send_all(fd, data, size);

    const uint8_t *cursor = (const uint8_t *)data;
    uint32_t deadline = rp_now_ms() + JOIN_SEND_TIMEOUT_MS;
    while (size > 0)
    {
        int written = mbedtls_ssl_write(&tls->ssl, cursor, size);
        if (written > 0)
        {
            cursor += written;
            size -= (size_t)written;
            continue;
        }
        if (written == MBEDTLS_ERR_SSL_WANT_READ || written == MBEDTLS_ERR_SSL_WANT_WRITE)
        {
            if (!join_before(rp_now_ms(), deadline))
                return false;
            join_sleep_ms(5);
            continue;
        }
        return false;
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* WebSocket                                                                 */
/* ------------------------------------------------------------------------- */

bool RpJoinClient::ws_send(int fd, uint8_t opcode, const uint8_t *data, size_t size)
{
    uint8_t header[14];
    size_t used = 0;
    header[used++] = (uint8_t)(0x80 | opcode);
    uint8_t mask[4];
    join_random_bytes(mask, sizeof(mask));

    if (size < 126)
    {
        header[used++] = (uint8_t)(0x80 | size);
    }
    else if (size <= 0xFFFF)
    {
        header[used++] = 0x80 | 126;
        header[used++] = (uint8_t)(size >> 8);
        header[used++] = (uint8_t)(size & 0xFF);
    }
    else
    {
        header[used++] = 0x80 | 127;
        for (int shift = 56; shift >= 0; shift -= 8)
            header[used++] = (uint8_t)((uint64_t)size >> shift);
    }
    memcpy(header + used, mask, 4);
    used += 4;

    if (!transport_send(fd, header, used))
        return false;
    if (size == 0)
        return true;

    uint8_t *masked = (uint8_t *)malloc(size);
    if (!masked)
        return false;
    for (size_t index = 0; index < size; index++)
        masked[index] = data[index] ^ mask[index & 3];
    bool ok = transport_send(fd, masked, size);
    free(masked);
    return ok;
}

static bool join_set_timeouts(int fd)
{
    struct timeval timeout;
    timeout.tv_sec = JOIN_SEND_TIMEOUT_MS / 1000;
    timeout.tv_usec = (JOIN_SEND_TIMEOUT_MS % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout, sizeof(timeout));
    /* recv blockiert hoechstens einen Poll-Schritt; recv_all entscheidet anhand
     * seiner Frist, ob eine begonnene Nachricht noch kommt. */
    timeout.tv_sec = 0;
    timeout.tv_usec = JOIN_RECV_POLL_MS * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout));
    int enabled = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&enabled, sizeof(enabled));
    return true;
}

/* ------------------------------------------------------------------------- */
/* RpJoinClient                                                              */
/* ------------------------------------------------------------------------- */

RpJoinClient::RpJoinClient()
{
    state_value.store(IDLE);
    player_value.store(0);
    rtt_value.store(-1);
    width_value.store(0);
    height_value.store(0);
    hevc_value.store(false);
    picture_seen.store(false);
    sound_seen.store(false);
    pad_refused_value.store(false);
    stop_flag.store(false);
    leave_flag.store(false);
    thread_running.store(false);
    thread_created.store(false);

    pthread_mutex_init(&lock, 0);
    memset(&thread, 0, sizeof(thread));
    memset(host, 0, sizeof(host));
    memset(name, 0, sizeof(name));
    memset(code, 0, sizeof(code));
    memset(invite, 0, sizeof(invite));
    memset(resume_token, 0, sizeof(resume_token));
    memset(address_text, 0, sizeof(address_text));
    secure = false;
    port = JOIN_DEFAULT_PORT;
    memset(ws_path, 0, sizeof(ws_path));
    rp_copy(ws_path, sizeof(ws_path), "/api/join/ws");
    hevc_hw = false;
    tls = 0;

    audio = 0;
    opus = 0;
    pcm_buffer = 0;
    audio_channels = 2;
    audio_frame_size = 480;
    last_audio_index = -1;

    sequence = 1;
    last_pad_ms = 0;
    last_ping_ms = 0;
    last_rx_ms = 0;
    resume_until_ms = 0;
    waiting_since_ms = 0;
    retry_delay_ms = JOIN_RETRY_MIN_MS;
    last_key_ask_ms = 0;
    joined_once = false;
    host_away = false;
    reconnect_now = false;

    pad_buttons = 0;
    pad_lx = pad_ly = pad_rx = pad_ry = 128;
    pad_l2 = pad_r2 = 0;
    pad_touch_count = 0;
    memset(pad_touch_id, 0, sizeof(pad_touch_id));
    memset(pad_touch_x, 0, sizeof(pad_touch_x));
    memset(pad_touch_y, 0, sizeof(pad_touch_y));
    pad_motion_valid = false;
    memset(pad_gyro, 0, sizeof(pad_gyro));
    memset(pad_accel, 0, sizeof(pad_accel));
    pad_sent_buttons = 0;
    pad_sent_lx = pad_sent_ly = pad_sent_rx = pad_sent_ry = 0;
    pad_sent_l2 = pad_sent_r2 = pad_sent_touch_count = 0;
    memset(pad_sent_touch_id, 0, sizeof(pad_sent_touch_id));
    memset(pad_sent_touch_x, 0, sizeof(pad_sent_touch_x));
    memset(pad_sent_touch_y, 0, sizeof(pad_sent_touch_y));
    pad_sent_motion_valid = false;
    memset(pad_sent_gyro, 0, sizeof(pad_sent_gyro));
    memset(pad_sent_accel, 0, sizeof(pad_sent_accel));

    rumble_left = rumble_right = 0;
    rumble_seen_left = rumble_seen_right = 0;
    light_red = 0;
    light_green = 0;
    light_blue = 255;
    light_pending = false;
    reset_stats();

    status_text[0] = 0;
    reason_text[0] = 0;
    seat_note_text[0] = 0;
    codec_note_text[0] = 0;
    rx_buffer = 0;
    rx_capacity = 0;
    memset(video_header, 0, sizeof(video_header));
    video_header_size = 0;
}

RpJoinClient::~RpJoinClient()
{
    stop();
    pthread_mutex_destroy(&lock);
}

bool RpJoinClient::start(const char *address, const char *guest_name, const char *guest_code,
                         RpAudio *target_audio, char *error, size_t error_size)
{
    if (thread_created.load())
        stop();

    if (error && error_size)
        error[0] = 0;

    uint16_t target_port = JOIN_DEFAULT_PORT;
    bool target_secure = false;
    char target_path[192];
    target_path[0] = 0;
    char invite_key[80];
    invite_key[0] = 0;
    if (!join_parse_address(address, host, sizeof(host), &target_port,
                            &target_secure, target_path, sizeof(target_path),
                            invite_key, sizeof(invite_key), error, error_size))
        return false;

    port = target_port;
    secure = target_secure;
    rp_copy(ws_path, sizeof(ws_path), target_path);

    /* HEVC wird nur angeboten, wenn der Hardwarepfad jetzt wirklich
     * initialisierbar ist. Die Softwareentlastung bleibt als Fallback. */
    hevc_hw = rp_hw_hevc_supported();
    if (hevc_hw)
        rp_log_write("join", "HEVC-Hardware verfuegbar");
    else
        rp_log_write("join", "HEVC-Hardware nicht verfuegbar; Host bekommt H.264");

    char endpoint[256];
    join_endpoint_text(host, port, endpoint, sizeof(endpoint));
    rp_copy(address_text, sizeof(address_text), endpoint);
    rp_copy(name, sizeof(name), guest_name && guest_name[0] ? guest_name : "PS4");

    /* Code: Leerzeichen und Bindestriche entfernen, Grossbuchstaben. */
    code[0] = 0;
    if (guest_code)
    {
        size_t used = 0;
        for (const char *cursor = guest_code; *cursor && used + 1 < sizeof(code); cursor++)
        {
            char value = *cursor;
            if (value == ' ' || value == '\t' || value == '-')
                continue;
            if (value >= 'a' && value <= 'z')
                value = (char)(value - 'a' + 'A');
            code[used++] = value;
        }
        code[used] = 0;
    }

    /* Ein 32-stelliger Hex-Schluessel im Code-Feld ist der Langschluessel
     * einer Einladung, kein Kurzcode. Ein Link-Schluessel hat Vorrang. */
    if (!invite_key[0] && join_hex_invite(code, invite_key, sizeof(invite_key)))
        code[0] = 0;
    rp_copy(invite, sizeof(invite), invite_key);

    audio = target_audio;
    audio_channels = 2;
    audio_frame_size = 480;
    last_audio_index = -1;
    memset(resume_token, 0, sizeof(resume_token));
    joined_once = false;
    picture_seen.store(false);
    sound_seen.store(false);
    player_value.store(0);
    rtt_value.store(-1);
    hevc_value.store(false);
    sequence = (uint32_t)rp_now_ms() | 1u;
    last_pad_ms = 0;
    last_ping_ms = 0;
    last_rx_ms = 0;
    resume_until_ms = 0;
    waiting_since_ms = 0;
    retry_delay_ms = JOIN_RETRY_MIN_MS;
    last_key_ask_ms = 0;
    host_away = false;
    reconnect_now = false;
    stop_flag.store(false);
    leave_flag.store(false);
    rumble_left = rumble_right = 0;
    rumble_seen_left = rumble_seen_right = 0;
    light_pending = false;
    reset_stats();
    video_header_size = 0;

    join_random_seed();

    opus = 0;
    pcm_buffer = 0;
    rx_buffer = 0;
    rx_capacity = 0;

    int opus_error = 0;
    opus = opus_decoder_create(48000, 2, &opus_error);
    if (!opus)
    {
        snprintf(error, error_size, "Opus-Decoder: %s", opus_strerror(opus_error));
        return false;
    }
    pcm_buffer = (int16_t *)malloc(JOIN_PCM_SAMPLES * 2 * sizeof(int16_t));
    rx_capacity = JOIN_RX_CAPACITY;
    rx_buffer = (uint8_t *)malloc(rx_capacity);
    if (!pcm_buffer || !rx_buffer)
    {
        snprintf(error, error_size, "Kein Speicher fuer den Play-Together-Empfang.");
        if (pcm_buffer) { free(pcm_buffer); pcm_buffer = 0; }
        if (rx_buffer) { free(rx_buffer); rx_buffer = 0; }
        opus_decoder_destroy(opus);
        opus = 0;
        return false;
    }

    /* Der Socket wird im Thread geoeffnet; die Adresse ist geprueft. */
    char display[160];
    snprintf(display, sizeof(display), "VERBINDE %s MIT %s:%u",
             secure ? "VERSCHLUESSELT" : "MIT", host, (unsigned)port);
    set_state(CONNECTING, display);
    set_reason("");

    thread_running.store(true);
    int rc = pthread_create(&thread, 0, thread_entry, this);
    if (rc != 0)
    {
        thread_running.store(false);
        thread_created.store(false);
        snprintf(error, error_size, "Join-Thread: %d", rc);
        opus_decoder_destroy(opus);
        opus = 0;
        free(pcm_buffer);
        pcm_buffer = 0;
        free(rx_buffer);
        rx_buffer = 0;
        rx_capacity = 0;
        set_state(IDLE, "");
        return false;
    }

    thread_created.store(true);
    rp_log_write("join", "start: %s (%s), %s", display, name,
                 invite[0] ? "invite key" : (code[0] ? "short code" : "nearby"));
    return true;
}

void RpJoinClient::stop()
{
    if (thread_created.load())
    {
        stop_flag.store(true);
        pthread_join(thread, 0);
        thread_created.store(false);
    }
    thread_running.store(false);
    tls_stop();

    decoder.stop();

    if (opus)
    {
        opus_decoder_destroy(opus);
        opus = 0;
    }
    if (pcm_buffer)
    {
        free(pcm_buffer);
        pcm_buffer = 0;
    }
    if (rx_buffer)
    {
        free(rx_buffer);
        rx_buffer = 0;
        rx_capacity = 0;
    }

    audio = 0;
    state_value.store(IDLE);
    stop_flag.store(false);
    leave_flag.store(false);
    joined_once = false;
    host_away = false;
    reconnect_now = false;
    waiting_since_ms = 0;
    retry_delay_ms = JOIN_RETRY_MIN_MS;
}

void *RpJoinClient::thread_entry(void *user)
{
    ((RpJoinClient *)user)->run();
    return 0;
}

bool RpJoinClient::open_socket(char *error, size_t error_size, int *out_socket)
{
    *out_socket = -1;
    tls_stop();

    char host_only[192];
    char service[8];
    int target_port = JOIN_DEFAULT_PORT;
    bool use_tls = false;
    {
        pthread_mutex_lock(&lock);
        rp_copy(host_only, sizeof(host_only), host);
        target_port = port;
        use_tls = secure;
        pthread_mutex_unlock(&lock);
    }
    snprintf(service, sizeof(service), "%d", target_port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *resolved = 0;
    int gai = getaddrinfo(host_only, service, &hints, &resolved);
    if (gai != 0 || !resolved)
    {
        if (resolved)
            freeaddrinfo(resolved);
        snprintf(error, error_size,
                 "Host %s nicht gefunden (DNS-Fehler %d).", host_only, gai);
        return false;
    }

    char endpoint[256];
    join_endpoint_text(host_only, target_port, endpoint, sizeof(endpoint));

    /* IPv4 und IPv6 in der Reihenfolge, die der Resolver liefert. Jede
     * Adresse bekommt denselben kurzen Verbindungsversuch; erst wenn keine
     * antwortet, gilt der Host als nicht erreichbar. */
    int fd = -1;
    bool connected = false;
    int last_error = 0;
    for (struct addrinfo *address = resolved;
         address && !connected && !stopping(); address = address->ai_next)
    {
        if (address->ai_family != AF_INET && address->ai_family != AF_INET6)
            continue;

        uint32_t started = rp_now_ms();
        fd = socket(address->ai_family, SOCK_STREAM, 0);
        if (fd < 0)
        {
            last_error = errno;
            continue;
        }
        join_set_timeouts(fd);

        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0)
            fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        int rc = connect(fd, address->ai_addr, address->ai_addrlen);
        if (rc == 0)
        {
            connected = true;
            break;
        }
        if (rc < 0 && errno != EINPROGRESS)
        {
            last_error = errno;
            close(fd);
            fd = -1;
            continue;
        }

        while (!stopping() && rp_now_ms() - started < JOIN_CONNECT_TIMEOUT_MS)
        {
            fd_set write_set;
            FD_ZERO(&write_set);
            FD_SET(fd, &write_set);
            struct timeval timeout;
            timeout.tv_sec = 0;
            timeout.tv_usec = 100000;
            int ready = select(fd + 1, 0, &write_set, 0, &timeout);
            if (ready > 0)
            {
                int socket_error = 0;
                socklen_t length = sizeof(socket_error);
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&socket_error, &length) == 0 &&
                    socket_error == 0)
                {
                    connected = true;
                }
                else
                {
                    last_error = socket_error ? socket_error : errno;
                }
                break;
            }
            if (ready < 0 && errno != EINTR)
            {
                last_error = errno;
                break;
            }
        }

        if (connected)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(resolved);

    if (!connected || fd < 0)
    {
        if (last_error)
            snprintf(error, error_size, "Verbindung zu %s: %s", endpoint, strerror(last_error));
        else
            snprintf(error, error_size, "Zeitueberschreitung bei %s.", endpoint);
        return false;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    join_set_timeouts(fd);

    if (use_tls)
    {
        if (!tls_start(fd, error, error_size))
        {
            close(fd);
            return false;
        }
    }

    *out_socket = fd;
    return true;
}

bool RpJoinClient::recv_all(int fd, void *data, size_t size, uint32_t deadline_ms)
{
    uint8_t *cursor = (uint8_t *)data;
    if (tls)
    {
        while (size > 0)
        {
            if (stopping())
                return false;
            if (!join_before(rp_now_ms(), deadline_ms))
                return false;

            int got = mbedtls_ssl_read(&tls->ssl, cursor, size);
            if (got > 0)
            {
                cursor += got;
                size -= (size_t)got;
                continue;
            }
            if (got == MBEDTLS_ERR_SSL_WANT_READ || got == MBEDTLS_ERR_SSL_WANT_WRITE)
                continue;
            return false;
        }
        return true;
    }

    while (size > 0)
    {
        if (stopping())
            return false;

        uint32_t now = rp_now_ms();
        if (!join_before(now, deadline_ms))
            return false;

        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(fd, &read_set);
        uint32_t slice = deadline_ms - now;
        if (slice > 100)
            slice = 100;
        struct timeval timeout;
        timeout.tv_sec = 0;
        timeout.tv_usec = (long)slice * 1000;

        int ready = select(fd + 1, &read_set, 0, 0, &timeout);
        if (ready < 0)
        {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (ready == 0)
            continue;

        int got = (int)recv(fd, cursor, size, 0);
        if (got < 0)
        {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            return false;
        }
        if (got == 0)
            return false;
        cursor += got;
        size -= (size_t)got;
    }
    return true;
}

void RpJoinClient::retry_pause()
{
    uint32_t wait = retry_delay_ms;
    retry_delay_ms = retry_delay_ms >= JOIN_RETRY_MAX_MS
                         ? JOIN_RETRY_MAX_MS
                         : retry_delay_ms * 2;
    if (retry_delay_ms > JOIN_RETRY_MAX_MS)
        retry_delay_ms = JOIN_RETRY_MAX_MS;

    while (wait > 0 && !stopping())
    {
        uint32_t step = wait > 100 ? 100 : wait;
        join_sleep_ms(step);
        wait -= step;
    }
}

bool RpJoinClient::handshake(int fd, char *error, size_t error_size)
{
    char host_only[192];
    char path[192];
    int target_port = JOIN_DEFAULT_PORT;
    {
        pthread_mutex_lock(&lock);
        rp_copy(host_only, sizeof(host_only), host);
        rp_copy(path, sizeof(path), ws_path);
        target_port = port;
        pthread_mutex_unlock(&lock);
    }

    char endpoint[256];
    join_endpoint_text(host_only, target_port, endpoint, sizeof(endpoint));

    char request[768];
    int length = snprintf(request, sizeof(request),
                          "GET %s HTTP/1.1\r\n"
                          "Host: %s\r\n"
                          "Upgrade: websocket\r\n"
                          "Connection: Upgrade\r\n"
                          "Sec-WebSocket-Key: %s\r\n"
                          "Sec-WebSocket-Version: 13\r\n"
                          "User-Agent: PlayTogether-PS4\r\n"
                          "\r\n",
                          path, endpoint, JOIN_WS_KEY);
    if (length <= 0 || length >= (int)sizeof(request))
    {
        snprintf(error, error_size, "HTTP-Anfrage zu lang.");
        return false;
    }
    if (!transport_send(fd, request, (size_t)length))
    {
        snprintf(error, error_size, "Host nimmt keine Verbindung an (%s).", strerror(errno));
        return false;
    }

    char response[2048];
    size_t used = 0;
    response[0] = 0;
    uint32_t deadline = rp_now_ms() + JOIN_HANDSHAKE_TIMEOUT_MS;
    while (used + 1 < sizeof(response))
    {
        /* Byteweise lesen: die ersten WebSocket-Frames duerfen nicht im
         * HTTP-Puffer landen. */
        if (!recv_all(fd, response + used, 1, deadline))
        {
            snprintf(error, error_size, "Keine WebSocket-Antwort vom Host.");
            return false;
        }
        used++;
        response[used] = 0;
        if (used >= 4 && strcmp(response + used - 4, "\r\n\r\n") == 0)
            break;
    }

    if (strncmp(response, "HTTP/1.1 101", 12) != 0 &&
        strncmp(response, "HTTP/1.0 101", 12) != 0)
    {
        if (strstr(response, " 429 ") || strstr(response, " 429\r"))
            snprintf(error, error_size, "Der Host blockt zu viele Versuche. Bitte eine Minute warten.");
        else if (strstr(response, " 404 ") || strstr(response, " 404\r"))
            snprintf(error, error_size, "Play Together ist auf diesem Host nicht aktiv.");
        else
            snprintf(error, error_size, "Host antwortet nicht mit WebSocket (Adresse/Port pruefen).");
        return false;
    }

    /* Der Schluessel ist fest, also ist auch die erwartete Antwort fest
     * (RFC 6455). Das verhindert, dass ein beliebiger HTTP-Server als
     * WebSocket durchgeht. */
    if (!strstr(response, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="))
    {
        snprintf(error, error_size, "Der Host hat den WebSocket-Handshake nicht bestaetigt.");
        return false;
    }

    return true;
}

void RpJoinClient::send_hello(int fd)
{
    char hello[512];
    char safe_name[64];
    size_t used = 0;
    for (const char *cursor = name; *cursor && used + 2 < sizeof(safe_name); cursor++)
    {
        char value = *cursor;
        if (value == '"' || value == '\\')
            safe_name[used++] = '\\';
        if (value == '\n' || value == '\r' || value == '\t')
            value = ' ';
        safe_name[used++] = value;
    }
    safe_name[used] = 0;

    char resume[192];
    resume[0] = 0;
    {
        pthread_mutex_lock(&lock);
        if (resume_token[0])
            snprintf(resume, sizeof(resume), ",\"resume\":\"%s\"", resume_token);
        pthread_mutex_unlock(&lock);
    }

    char client[224];
    snprintf(client, sizeof(client), JOIN_CLIENT_INFO_FMT, hevc_hw ? "true" : "false");
    char extra[420];
    snprintf(extra, sizeof(extra), "%s%s", resume, client);

    if (invite[0])
        snprintf(hello, sizeof(hello),
                 "{\"hello\":{\"name\":\"%s\",\"invite\":\"%s\"%s}}",
                 safe_name, invite, extra);
    else if (code[0])
        snprintf(hello, sizeof(hello),
                 "{\"hello\":{\"name\":\"%s\",\"code\":\"%s\"%s}}",
                 safe_name, code, extra);
    else
        snprintf(hello, sizeof(hello),
                 "{\"hello\":{\"name\":\"%s\"%s}}",
                 safe_name, extra);

    ws_send(fd, 0x1, (const uint8_t *)hello, strlen(hello));
    rp_log_write("join", "hello sent (%s, hevc=%d)", resume[0] ? "resume" :
                 (invite[0] ? "invite" : (code[0] ? "code" : "nearby")), hevc_hw ? 1 : 0);
}

void RpJoinClient::send_ping(int fd, uint32_t now)
{
    char ping[48];
    snprintf(ping, sizeof(ping), "{\"ping\":%u}", (unsigned)now);
    ws_send(fd, 0x1, (const uint8_t *)ping, strlen(ping));
}

void RpJoinClient::send_stats(int fd)
{
    /* Die Zahlen, die auch der Browserclient alle zwei Sekunden schickt;
     * das Gaestepanel des Hosts zeigt sie an. Rein additiv: aeltere Engines
     * ignorieren unbekannte Meldungen. */
    char text[320];
    snprintf(text, sizeof(text),
             "{\"stats\":{\"frames\":%u,\"dropped\":%u,\"late\":%u,\"decode_ms\":%.1f,"
             "\"stalls\":%u,\"stall_ms\":%u,\"worst_stall_ms\":%u,\"key_waits\":%u}}",
             (unsigned)stats_frames.load(), (unsigned)decoder.dropped_frames(),
             (unsigned)stats_late.load(), decoder.take_decode_ms(),
             (unsigned)stats_stalls.load(), (unsigned)stats_stall_ms.load(),
             (unsigned)stats_worst_stall.load(), (unsigned)stats_key_waits.load());
    send_text(fd, text);
}

void RpJoinClient::send_text(int fd, const char *text)
{
    ws_send(fd, 0x1, (const uint8_t *)text, strlen(text));
}

void RpJoinClient::send_leave(int fd)
{
    send_text(fd, "{\"leave\":1}");
}

void RpJoinClient::send_pad(int fd, uint32_t now, bool force)
{
    if (state_value.load() != JOINED)
        return;

    uint32_t buttons;
    uint8_t lx, ly, rx, ry, l2, r2, touches;
    uint8_t touch_id[2];
    uint16_t touch_x[2], touch_y[2];
    bool motion_valid;
    float gyro[3];
    float accel[3];

    pthread_mutex_lock(&lock);
    buttons = pad_buttons;
    lx = pad_lx;
    ly = pad_ly;
    rx = pad_rx;
    ry = pad_ry;
    l2 = pad_l2;
    r2 = pad_r2;
    touches = pad_touch_count;
    memcpy(touch_id, pad_touch_id, sizeof(touch_id));
    memcpy(touch_x, pad_touch_x, sizeof(touch_x));
    memcpy(touch_y, pad_touch_y, sizeof(touch_y));
    motion_valid = pad_motion_valid;
    memcpy(gyro, pad_gyro, sizeof(gyro));
    memcpy(accel, pad_accel, sizeof(accel));
    pthread_mutex_unlock(&lock);

    /* Das Protokoll traegt hoechstens zwei Finger; ein unerwarteter Wert
     * wuerde sonst den ganzen Frame ungueltig machen. */
    if (touches > 2)
        touches = 2;

    bool changed = buttons != pad_sent_buttons ||
                   lx != pad_sent_lx || ly != pad_sent_ly ||
                   rx != pad_sent_rx || ry != pad_sent_ry ||
                   l2 != pad_sent_l2 || r2 != pad_sent_r2 ||
                   touches != pad_sent_touch_count ||
                   memcmp(touch_id, pad_sent_touch_id, sizeof(touch_id)) != 0 ||
                   memcmp(touch_x, pad_sent_touch_x, sizeof(touch_x)) != 0 ||
                   memcmp(touch_y, pad_sent_touch_y, sizeof(touch_y)) != 0 ||
                   motion_valid != pad_sent_motion_valid ||
                   (motion_valid && (memcmp(gyro, pad_sent_gyro, sizeof(gyro)) != 0 ||
                                     memcmp(accel, pad_sent_accel, sizeof(accel)) != 0));

    /* Hoechstens 60 Pakete/s, auch wenn die Sensoren staendig leicht
     * schwanken; ohne Aenderung bleibt es beim 100-ms-Takt. */
    if (!force && now - last_pad_ms < 16)
        return;
    if (!force && !changed && now - last_pad_ms < 100)
        return;

    uint8_t frame[64];
    size_t used = 0;
    frame[used++] = 0x01;
    frame[used++] = (uint8_t)(sequence & 0xFF);
    frame[used++] = (uint8_t)((sequence >> 8) & 0xFF);
    frame[used++] = (uint8_t)((sequence >> 16) & 0xFF);
    frame[used++] = (uint8_t)((sequence >> 24) & 0xFF);
    frame[used++] = (uint8_t)(buttons & 0xFF);
    frame[used++] = (uint8_t)((buttons >> 8) & 0xFF);
    frame[used++] = (uint8_t)((buttons >> 16) & 0xFF);
    frame[used++] = (uint8_t)((buttons >> 24) & 0xFF);
    frame[used++] = lx;
    frame[used++] = ly;
    frame[used++] = rx;
    frame[used++] = ry;
    frame[used++] = l2;
    frame[used++] = r2;
    frame[used++] = touches;
    for (uint8_t index = 0; index < touches && index < 2; index++)
    {
        frame[used++] = touch_id[index];
        frame[used++] = (uint8_t)(touch_x[index] & 0xFF);
        frame[used++] = (uint8_t)(touch_x[index] >> 8);
        frame[used++] = (uint8_t)(touch_y[index] & 0xFF);
        frame[used++] = (uint8_t)(touch_y[index] >> 8);
    }

    /* Optionaler Bewegungsblock: 6 x float LE, Gyro (rad/s) dann
     * Beschleunigung (g). Wie beim Referenzclient bleibt er weg, solange
     * kein Controller Daten liefert; 0 g waere sonst ein falscher Messwert. */
    if (motion_valid)
    {
        frame[used++] = 0x02;
        for (int index = 0; index < 6; index++)
        {
            float value = index < 3 ? gyro[index] : accel[index - 3];
            if (value != value || value > 100000.0f || value < -100000.0f)
                value = 0.0f;
            uint32_t bits;
            memcpy(&bits, &value, sizeof(bits));
            frame[used++] = (uint8_t)(bits & 0xFF);
            frame[used++] = (uint8_t)((bits >> 8) & 0xFF);
            frame[used++] = (uint8_t)((bits >> 16) & 0xFF);
            frame[used++] = (uint8_t)((bits >> 24) & 0xFF);
        }
    }

    if (!ws_send(fd, 0x2, frame, used))
        return;

    sequence++;
    last_pad_ms = now;
    pad_sent_buttons = buttons;
    pad_sent_lx = lx;
    pad_sent_ly = ly;
    pad_sent_rx = rx;
    pad_sent_ry = ry;
    pad_sent_l2 = l2;
    pad_sent_r2 = r2;
    pad_sent_touch_count = touches;
    memcpy(pad_sent_touch_id, touch_id, sizeof(touch_id));
    memcpy(pad_sent_touch_x, touch_x, sizeof(touch_x));
    memcpy(pad_sent_touch_y, touch_y, sizeof(touch_y));
    pad_sent_motion_valid = motion_valid;
    memcpy(pad_sent_gyro, gyro, sizeof(gyro));
    memcpy(pad_sent_accel, accel, sizeof(accel));
}

int RpJoinClient::session_loop(int fd)
{
    uint8_t header[8];
    uint8_t control[125];
    uint8_t *fragment = rx_buffer;
    size_t fragment_used = 0;
    int fragment_opcode = 0;

    last_rx_ms = rp_now_ms();
    last_ping_ms = last_rx_ms;
    last_pad_ms = 0;
    last_key_ask_ms = 0;
    uint32_t stats_pings = 0;

    while (!stopping())
    {
        uint32_t now = rp_now_ms();

        if (reconnect_now)
            return 1;

        if (leave_flag.exchange(false))
        {
            /* Wie der Referenzclient: erst den Controller loslassen, dann
             * gehen. Sonst bleibt auf dem Host die letzte Taste haengen. */
            if (state_value.load() == JOINED)
            {
                release_controller();
                send_pad(fd, now, true);
            }
            send_leave(fd);
            set_reason("Du hast die Play-Together-Runde verlassen.");
            set_state(ENDED, "GETRENNT");
            return 2;
        }

        int state = state_value.load();

        if (now - last_ping_ms >= 1000)
        {
            send_ping(fd, now);
            last_ping_ms = now;
            if (state == JOINED && ++stats_pings >= 2)
            {
                stats_pings = 0;
                send_stats(fd);
            }
        }

        if (state == JOINED)
        {
            send_pad(fd, now, false);
            if (picture_seen.load())
                key_waiting = false;
            else if (!key_waiting)
            {
                key_waiting = true;
                stats_key_waits.fetch_add(1);
            }
        }

        if (state == JOINED && !picture_seen.load() && now - last_key_ask_ms >= 1000)
        {
            send_text(fd, "{\"keyframe\":true}");
            last_key_ask_ms = now;
        }

        /* Nur eine laufende Runde hat einen Sekundentakt (Status/Ping). Beim
         * Host-Neustart schweigt die Engine absichtlich bis zu 60 s. */
        if (state == JOINED && now - last_rx_ms > JOIN_SILENCE_MS)
        {
            rp_log_write("join", "silence: no message for %u ms", (unsigned)(now - last_rx_ms));
            return 1;
        }
        if (state == WAITING && waiting_since_ms &&
            now - waiting_since_ms > JOIN_HOST_WAIT_MS + JOIN_HOST_WAIT_SLACK_MS)
        {
            set_reason("Der Host hat das Spiel nicht wieder gestartet.");
            set_state(ENDED, "HOST NICHT ZURUECK");
            return 2;
        }
        if (state == ASKING && now - last_rx_ms > JOIN_ASK_TIMEOUT_MS)
        {
            set_reason("Der Host hat die Anfrage nicht beantwortet.");
            set_state(ENDED, "KEINE ANTWORT");
            return 2;
        }

        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(fd, &read_set);
        struct timeval timeout;
        timeout.tv_sec = 0;
        timeout.tv_usec = 10000;
        int ready = select(fd + 1, &read_set, 0, 0, &timeout);
        if (ready < 0)
        {
            if (errno == EINTR)
                continue;
            return 1;
        }
        if (ready == 0)
            continue;

        uint32_t frame_deadline = rp_now_ms() + JOIN_FRAME_TIMEOUT_MS;
        if (!recv_all(fd, header, 2, frame_deadline))
            return 1;

        bool final = (header[0] & 0x80) != 0;
        int opcode = header[0] & 0x0F;
        bool masked = (header[1] & 0x80) != 0;
        uint64_t length = header[1] & 0x7F;

        if (length == 126)
        {
            uint8_t extended[2];
            if (!recv_all(fd, extended, 2, frame_deadline))
                return 1;
            length = ((uint64_t)extended[0] << 8) | extended[1];
        }
        else if (length == 127)
        {
            uint8_t extended[8];
            if (!recv_all(fd, extended, 8, frame_deadline))
                return 1;
            length = 0;
            for (int index = 0; index < 8; index++)
                length = (length << 8) | extended[index];
        }

        uint8_t mask[4] = { 0, 0, 0, 0 };
        if (masked && !recv_all(fd, mask, 4, frame_deadline))
            return 1;

        bool is_control = (opcode & 0x08) != 0;
        if (is_control)
        {
            if (length > sizeof(control))
                return 1;
            if (!recv_all(fd, control, (size_t)length, frame_deadline))
                return 1;
            if (masked)
            {
                for (uint64_t index = 0; index < length; index++)
                    control[index] ^= mask[index & 3];
            }
            last_rx_ms = now;

            if (opcode == 0x9)
            {
                ws_send(fd, 0xA, control, (size_t)length);
            }
            else if (opcode == 0x8)
            {
                ws_send(fd, 0x8, control, (size_t)length);
                return 1;
            }
            continue;
        }

        if (length > rx_capacity - fragment_used)
        {
            rp_log_write("join", "frame too large: %llu", (unsigned long long)length);
            return 1;
        }

        if (!recv_all(fd, fragment + fragment_used, (size_t)length, frame_deadline))
            return 1;
        if (masked)
        {
            for (uint64_t index = 0; index < length; index++)
                fragment[fragment_used + index] ^= mask[index & 3];
        }

        uint32_t received = rp_now_ms();
        last_rx_ms = received;
        if (resume_until_ms && joined_once)
            resume_until_ms = received + JOIN_RESUME_WINDOW_MS;

        if (opcode == 0x1 || opcode == 0x2)
        {
            if (fragment_opcode != 0)
                return 1;
            fragment_opcode = opcode;
            fragment_used = (size_t)length;
        }
        else if (opcode == 0x0)
        {
            if (fragment_opcode == 0)
                return 1;
            fragment_used += (size_t)length;
        }
        else
        {
            continue;
        }

        if (!final)
            continue;

        if (fragment_opcode == 0x1)
        {
            char text[1024];
            size_t copy = fragment_used < sizeof(text) - 1 ? fragment_used : sizeof(text) - 1;
            memcpy(text, fragment, copy);
            text[copy] = 0;
            handle_text(text);
        }
        else if (fragment_opcode == 0x2)
        {
            handle_binary(fragment, fragment_used);
        }

        fragment_used = 0;
        fragment_opcode = 0;

        if (reconnect_now)
            return 1;

        int state_after = state_value.load();
        if (state_after == REFUSED || state_after == ENDED)
            return 2;
    }

    return 0;
}

void RpJoinClient::update_joined_info(int player, const char *token, bool hevc, bool track)
{
    player_value.store(player);
    hevc_value.store(hevc);

    if (token && token[0])
    {
        pthread_mutex_lock(&lock);
        rp_copy(resume_token, sizeof(resume_token), token);
        pthread_mutex_unlock(&lock);
    }

    joined_once = true;
    resume_until_ms = rp_now_ms() + JOIN_RESUME_WINDOW_MS;

    if (track)
    {
        set_reason("Der Host sendet das Bild als WebRTC-Videospur. Dieser PS4-Client "
                   "kann sie nicht abspielen - bitte die direkte LAN-Adresse des Hosts "
                   "unter HOST-ADRESSE verwenden.");
        rp_log_write("join E", "host announced a WebRTC video track; LAN socket cannot play it");
    }
}

void RpJoinClient::handle_text(const char *text)
{
    if (!text || !text[0])
        return;

    /* Eigener Ping/Pong: die Engine schickt denselben Zeitstempel zurueck.
     * Das ist die Laufzeit, die der Gast wirklich sieht. */
    int pong = 0;
    if (join_json_int(text, "pong", &pong))
    {
        uint32_t now = rp_now_ms();
        uint32_t sent = (uint32_t)pong;
        uint32_t elapsed = now - sent;
        if (elapsed < 60000)
            rtt_value.store((int)elapsed);
        return;
    }

    char stage[32];
    if (join_json_string(text, "stage", stage, sizeof(stage)))
    {
        if (strcmp(stage, "asking") == 0)
        {
            /* Die Engine hat geantwortet: der naechste Abbruch beginnt wieder
             * beim kurzen Retry-Takt, nicht bei vier Sekunden. */
            retry_delay_ms = JOIN_RETRY_MIN_MS;
            set_state(ASKING, "WARTE AUF FREIGABE DURCH DEN HOST");
            return;
        }
        if (strcmp(stage, "waiting") == 0)
        {
            retry_delay_ms = JOIN_RETRY_MIN_MS;
            host_away = true;
            if (!waiting_since_ms)
                waiting_since_ms = rp_now_ms();
            resume_until_ms = waiting_since_ms + JOIN_HOST_WAIT_MS;
            set_state(WAITING, "HOST PAUSIERT - WARTE AUF FORTSETZUNG");
            rp_log_write("join", "host is restarting; place kept for %u s",
                         (unsigned)(JOIN_HOST_WAIT_MS / 1000));
            return;
        }
        if (strcmp(stage, "joined") == 0)
        {
            char token[160];
            token[0] = 0;
            join_json_string(text, "token", token, sizeof(token));
            int player = 0;
            join_json_int(text, "player", &player);
            bool hevc = join_json_bool(text, "hevc");
            bool track = join_json_bool(text, "track");
            char codec_warning[32];
            codec_warning[0] = 0;
            if (join_json_string(text, "codec_warning", codec_warning, sizeof(codec_warning)))
                rp_log_write("join W", "host codec warning: %s", codec_warning);
            set_codec_note(codec_warning);
            update_joined_info(player, token, hevc, track);
            /* Internet-Runden koennen das Bild als WebRTC-Videospur liefern.
             * Der native PS4-Client kann diese Spur nicht abspielen; ohne
             * klare Meldung bliebe er sonst fuer immer im Ladebild. */
            if (track)
            {
                set_state(ENDED, "WEBRTC-BILD NICHT SPIELBAR");
                rp_log_write("join E", "host sends the picture as a WebRTC track");
                return;
            }
            /* Nach einem Wiederverbinden kann der Host mitten in einer GOP
             * stehen: einmal ein Keyframe anfordern. */
            picture_seen.store(false);
            host_away = false;
            waiting_since_ms = 0;
            reconnect_now = false;
            retry_delay_ms = JOIN_RETRY_MIN_MS;
            char status[160];
            snprintf(status, sizeof(status), "SPIELER %d - BILD WIRD AUFGEBAUT", player);
            set_state(JOINED, status);
            rp_log_write("join", "joined as player %d (hevc=%d, track=%d)", player, hevc, track);
            return;
        }
        if (strcmp(stage, "refused") == 0)
        {
            char why[48];
            why[0] = 0;
            join_json_string(text, "why", why, sizeof(why));
            if (host_away && strcmp(why, "seat_taken") != 0)
            {
                set_reason("Der Host hat das Spiel nicht wieder gestartet.");
                set_state(ENDED, "HOST NICHT ZURUECK");
            }
            else
            {
                set_reason(join_why_text(why));
                set_state(REFUSED, "BEITRITT ABGELEHNT");
            }
            rp_log_write("join", "refused: %s", why[0] ? why : "?");
            return;
        }
    }

    char bye[48];
    if (join_json_string(text, "bye", bye, sizeof(bye)))
    {
        if (strcmp(bye, "host_stopped") == 0)
        {
            bool have_token = false;
            pthread_mutex_lock(&lock);
            have_token = resume_token[0] != 0;
            pthread_mutex_unlock(&lock);
            if (have_token)
            {
                /* Der Host startet Play Together neu. Die Engine haelt den
                 * Platz 60 s; wir verbinden uns mit dem Token erneut und
                 * warten dort auf "joined". */
                host_away = true;
                waiting_since_ms = rp_now_ms();
                resume_until_ms = waiting_since_ms + JOIN_HOST_WAIT_MS;
                reconnect_now = true;
                set_reason("Der Host startet das Spiel neu. Der Platz bleibt 60 s reserviert.");
                set_state(RECONNECTING, "HOST STARTET NEU - WARTE AUF FORTSETZUNG");
                rp_log_write("join", "host stopped; reconnecting with resume token");
                return;
            }
        }

        host_away = false;
        set_reason(join_why_text(bye));
        set_state(ENDED, "RUNDE BEENDET");
        rp_log_write("join", "bye: %s", bye);
        return;
    }

    int player = 0;
    int rtt = -1;
    if (join_json_int(text, "player", &player))
        player_value.store(player);
    if (join_json_int(text, "rtt_ms", &rtt) && rtt >= 0 && rtt_value.load() < 0)
        rtt_value.store(rtt);

    char guest_state[32];
    char plays_as[64];
    char seat_note[96];
    guest_state[0] = plays_as[0] = seat_note[0] = 0;
    join_json_string(text, "state", guest_state, sizeof(guest_state));
    join_json_string(text, "plays_as", plays_as, sizeof(plays_as));
    join_json_string(text, "seat_note", seat_note, sizeof(seat_note));
    /* Nur aendern, wenn der Host das Feld mitschickt: Pong- und andere
     * JSON-Nachrichten sollen die Warnung nicht loeschen. */
    if (strstr(text, "\"pad_refused\""))
        pad_refused_value.store(join_json_bool(text, "pad_refused"));

    if (player > 0 || rtt >= 0)
    {
        char status[192];
        int used = snprintf(status, sizeof(status), "SPIELER %d", player > 0 ? player : player_value.load());
        if (rtt >= 0)
            used += snprintf(status + used, sizeof(status) - used, " - %d MS", rtt);
        if (plays_as[0])
            used += snprintf(status + used, sizeof(status) - used, " - PROFIL %s", plays_as);
        if (guest_state[0] && strcmp(guest_state, "playing") != 0)
        {
            const char *word = guest_state;
            if (strcmp(guest_state, "picking_user") == 0)
                word = "PROFIL AUF DER PS5 WAEHLEN";
            else if (strcmp(guest_state, "asking") == 0)
                word = "WARTE AUF HOST";
            else if (strcmp(guest_state, "reconnecting") == 0)
                word = "VERBINDUNG UNTERBROCHEN";
            else if (strcmp(guest_state, "watching") == 0)
                word = "SCHAUT ZU";
            else if (strcmp(guest_state, "paused") == 0)
                word = "PAUSIERT";
            else if (strcmp(guest_state, "left") == 0)
                word = "GETRENNT";
            snprintf(status + used, sizeof(status) - used, " - %s", word);
        }
        set_status(status);
    }
    /* Das Feld kann auch ausdruecklich null sein; nur dann den Hinweis
     * loeschen. Pong- und Statistiknachrichten lassen ihn stehen. */
    if (strstr(text, "\"seat_note\""))
    {
        std::lock_guard<std::mutex> guard(text_mutex);
        if (seat_note[0])
            rp_copy(seat_note_text, sizeof(seat_note_text),
                    join_seat_note_text(seat_note));
        else
            seat_note_text[0] = 0;
    }

    /* Auch der Statustakt nennt die Codec-Warnung; nur bei vorhandenem Feld
     * aendern, damit Pong- und Statistiknachrichten sie stehen lassen. Ein
     * ausdrueckliches null nimmt sie zurueck, etwa nach einem Wechsel auf
     * H.264. */
    if (strstr(text, "\"codec_warning\":"))
    {
        char codec_warning[32];
        codec_warning[0] = 0;
        join_json_string(text, "codec_warning", codec_warning, sizeof(codec_warning));
        set_codec_note(codec_warning);
    }

    const char *rumble = strstr(text, "\"rumble\":[");
    if (rumble)
    {
        rumble += 10;
        int left = atoi(rumble);
        int right = left;
        const char *comma = strchr(rumble, ',');
        if (comma)
            right = atoi(comma + 1);
        pthread_mutex_lock(&lock);
        rumble_left = left < 0 ? 0 : (left > 255 ? 255 : left);
        rumble_right = right < 0 ? 0 : (right > 255 ? 255 : right);
        pthread_mutex_unlock(&lock);
    }

    const char *light = strstr(text, "\"light\":[");
    if (light)
    {
        light += 9;
        int red = atoi(light);
        int green = 0;
        int blue = 0;
        const char *comma = strchr(light, ',');
        if (comma)
        {
            green = atoi(comma + 1);
            comma = strchr(comma + 1, ',');
            if (comma)
                blue = atoi(comma + 1);
        }
        pthread_mutex_lock(&lock);
        light_red = red < 0 ? 0 : (red > 255 ? 255 : red);
        light_green = green < 0 ? 0 : (green > 255 ? 255 : green);
        light_blue = blue < 0 ? 0 : (blue > 255 ? 255 : blue);
        light_pending = true;
        pthread_mutex_unlock(&lock);
    }
}

void RpJoinClient::handle_video_header(const uint8_t *data, size_t size)
{
    if (!data || size == 0)
        return;

    video_header_size = size <= sizeof(video_header) ? size : 0;
    if (video_header_size)
        memcpy(video_header, data, size);

    bool use_hevc = hevc_value.load();
    if (!RpH264Decoder::codec_supported(use_hevc))
    {
        set_status(use_hevc ? "HEVC-DECODER FEHLT - HOST BITTE AUF H.264 STELLEN"
                            : "H.264-DECODER FEHLT");
        rp_log_write("join E", "video codec %s not available", use_hevc ? "HEVC" : "H.264");
        return;
    }

    char error[160];
    error[0] = 0;
    if (!decoder.start_codec(use_hevc, error, sizeof(error)))
    {
        char line[192];
        snprintf(line, sizeof(line), "VIDEO-DECODER: %s", error);
        set_status(line);
        rp_log_write("join E", "decoder start: %s", error);
        return;
    }
    picture_seen.store(false);
    reset_stats();
    /* Die Parameter liegen jetzt im Header. Sie werden an jedes Keyframe
     * vorangestellt, nicht als eigenes Bild in den Decoder geschoben. */
    rp_log_write("join", "video header: %s, %u Bytes",
                 use_hevc ? "HEVC" : "H.264", (unsigned)size);
}

void RpJoinClient::handle_audio_header(const uint8_t *data, size_t size)
{
    if (!data || size < 10)
        return;

    int channels = data[0] >= 1 && data[0] <= 2 ? data[0] : 2;
    uint32_t rate = ((uint32_t)data[2] << 24) | ((uint32_t)data[3] << 16) |
                    ((uint32_t)data[4] << 8) | data[5];
    uint32_t frame_size = ((uint32_t)data[6] << 24) | ((uint32_t)data[7] << 16) |
                          ((uint32_t)data[8] << 8) | data[9];
    if (frame_size >= 120 && frame_size <= 5760)
        audio_frame_size = (int)frame_size;
    last_audio_index = -1;

    if (channels != audio_channels)
        reset_audio_decoder();
    audio_channels = channels;

    char error[192];
    error[0] = 0;
    if (!ensure_audio_decoder(error, sizeof(error)))
    {
        char line[220];
        snprintf(line, sizeof(line), "AUDIO-DECODER: %s", error);
        set_status(line);
        rp_log_write("join E", "opus: %s", error);
        return;
    }

    if (rate != 48000)
        rp_log_write("join", "audio header: %u Hz (Ausgabe bleibt 48 kHz)", (unsigned)rate);
}

void RpJoinClient::reset_audio_decoder()
{
    if (opus)
    {
        opus_decoder_destroy(opus);
        opus = 0;
    }
    last_audio_index = -1;
}

bool RpJoinClient::ensure_audio_decoder(char *error, size_t error_size)
{
    if (opus)
        return true;
    int opus_error = 0;
    opus = opus_decoder_create(48000, audio_channels, &opus_error);
    if (!opus)
    {
        snprintf(error, error_size, "%s", opus_strerror(opus_error));
        return false;
    }
    return true;
}

void RpJoinClient::handle_audio_frame(const uint8_t *data, size_t size)
{
    if (!opus || !pcm_buffer || !audio || size < 3)
        return;

    int index = ((int)data[0] << 8) | data[1];
    if (last_audio_index >= 0)
    {
        int delta = (index - last_audio_index) & 0xFFFF;
        if (delta == 0 || delta >= 0x8000)
            return;
    }
    last_audio_index = index;

    int samples = opus_decode(opus, data + 2, (opus_int32)(size - 2),
                              pcm_buffer, JOIN_PCM_SAMPLES, 0);
    if (samples <= 0)
        return;
    sound_seen.store(true);
    audio->push(pcm_buffer, samples, audio_channels);
}

void RpJoinClient::handle_binary(const uint8_t *data, size_t size)
{
    if (!data || size < 1)
        return;
    uint8_t kind = data[0];
    const uint8_t *payload = data + 1;
    size_t payload_size = size - 1;

    switch (kind)
    {
        case 0: handle_video_header(payload, payload_size); break;
        case 1:
        {
            bool key = join_keyframe(payload, payload_size, hevc_value.load());
            uint32_t received = rp_now_ms();
            uint32_t previous_video = last_video_rx_ms.load();
            if (previous_video && received - previous_video > 50)
                stats_late.fetch_add(1);
            last_video_rx_ms.store(received);
            bool queued = (key && video_header_size)
                ? decoder.push_prefixed(video_header, video_header_size, payload, payload_size)
                : decoder.push(payload, payload_size);
            if (!queued)
            {
                if (rp_now_ms() - last_key_ask_ms >= 1000)
                    last_key_ask_ms = rp_now_ms();
            }
            break;
        }
        case 3: handle_audio_header(payload, payload_size); break;
        case 4: handle_audio_frame(payload, payload_size); break;
        default: break;
    }
}

void RpJoinClient::run()
{
    char error[192];
    error[0] = 0;

    while (!stopping())
    {
        int fd = -1;
        if (!open_socket(error, sizeof(error), &fd))
        {
            bool retry = joined_once && resume_token[0] &&
                         resume_until_ms && join_before(rp_now_ms(), resume_until_ms);
            rp_log_write("join", "connect failed: %s", error);
            if (retry)
            {
                set_state(RECONNECTING, "VERBINDUNG UNTERBROCHEN - VERBINDE NEU");
                retry_pause();
                continue;
            }
            set_reason(error[0] ? error : "Host nicht erreichbar.");
            set_state(ENDED, "NICHT ERREICHBAR");
            break;
        }

        if (!handshake(fd, error, sizeof(error)))
        {
            tls_stop();
            close(fd);
            bool retry = joined_once && resume_token[0] &&
                         resume_until_ms && join_before(rp_now_ms(), resume_until_ms);
            rp_log_write("join", "handshake failed: %s", error);
            if (retry)
            {
                set_state(RECONNECTING, "VERBINDUNG UNTERBROCHEN - VERBINDE NEU");
                retry_pause();
                continue;
            }
            set_reason(error[0] ? error : "WebSocket-Verbindung fehlgeschlagen.");
            set_state(ENDED, "VERBINDUNG FEHLGESCHLAGEN");
            break;
        }

        set_state(joined_once ? RECONNECTING : CONNECTING,
                  joined_once ? "VERBINDE NEU" : "WARTE AUF ANTWORT DES HOSTS");
        send_hello(fd);

        int result = session_loop(fd);
        tls_stop();
        close(fd);

        if (stopping() || result == 2)
            break;

        bool retry = joined_once && resume_token[0] &&
                     resume_until_ms && join_before(rp_now_ms(), resume_until_ms);
        if (retry)
        {
            set_state(RECONNECTING, "VERBINDUNG UNTERBROCHEN - VERBINDE NEU");
            retry_pause();
            continue;
        }

        if (host_away)
        {
            set_reason("Der Host hat das Spiel nicht wieder gestartet.");
            set_state(ENDED, "HOST NICHT ZURUECK");
        }
        else if (joined_once)
        {
            set_reason("Die Verbindung zum Host ist beendet. Platz abgelaufen.");
            set_state(ENDED, "VERBINDUNG BEENDET");
        }
        else
        {
            set_reason("Die Verbindung zum Host wurde unterbrochen.");
            set_state(ENDED, "VERBINDUNG BEENDET");
        }
        break;
    }

    thread_running.store(false);
    rp_log_write("join", "thread ended");
}

void RpJoinClient::set_state(int state, const char *status)
{
    state_value.store(state);
    if (status)
        set_status(status);
}

void RpJoinClient::set_status(const char *status)
{
    if (!status)
        return;
    std::lock_guard<std::mutex> guard(text_mutex);
    rp_copy(status_text, sizeof(status_text), status);
}

void RpJoinClient::set_reason(const char *reason)
{
    std::lock_guard<std::mutex> guard(text_mutex);
    rp_copy(reason_text, sizeof(reason_text), reason ? reason : "");
}

void RpJoinClient::set_codec_note(const char *warning)
{
    std::lock_guard<std::mutex> guard(text_mutex);
    rp_copy(codec_note_text, sizeof(codec_note_text),
            join_codec_note_text(warning));
}

void RpJoinClient::get_status(char *out, size_t size)
{
    std::lock_guard<std::mutex> guard(text_mutex);
    rp_copy(out, size, status_text[0] ? status_text : "PLAY TOGETHER");
}

void RpJoinClient::get_reason(char *out, size_t size)
{
    std::lock_guard<std::mutex> guard(text_mutex);
    rp_copy(out, size, reason_text);
}

void RpJoinClient::get_seat_note(char *out, size_t size)
{
    std::lock_guard<std::mutex> guard(text_mutex);
    rp_copy(out, size, seat_note_text);
}

void RpJoinClient::get_codec_note(char *out, size_t size)
{
    std::lock_guard<std::mutex> guard(text_mutex);
    rp_copy(out, size, codec_note_text);
}

void RpJoinClient::get_address(char *out, size_t size)
{
    pthread_mutex_lock(&lock);
    rp_copy(out, size, address_text);
    pthread_mutex_unlock(&lock);
}

void RpJoinClient::set_controller(const OrbisPadData &pad)
{
    uint32_t buttons = 0;
    if (pad.buttons & ORBIS_PAD_BUTTON_CROSS) buttons |= 1;
    if (pad.buttons & ORBIS_PAD_BUTTON_CIRCLE) buttons |= 2;
    if (pad.buttons & ORBIS_PAD_BUTTON_SQUARE) buttons |= 4;
    if (pad.buttons & ORBIS_PAD_BUTTON_TRIANGLE) buttons |= 8;
    if (pad.buttons & ORBIS_PAD_BUTTON_LEFT) buttons |= 16;
    if (pad.buttons & ORBIS_PAD_BUTTON_RIGHT) buttons |= 32;
    if (pad.buttons & ORBIS_PAD_BUTTON_UP) buttons |= 64;
    if (pad.buttons & ORBIS_PAD_BUTTON_DOWN) buttons |= 128;
    if (pad.buttons & ORBIS_PAD_BUTTON_L1) buttons |= 256;
    if (pad.buttons & ORBIS_PAD_BUTTON_R1) buttons |= 512;
    if (pad.buttons & ORBIS_PAD_BUTTON_L3) buttons |= 1024;
    if (pad.buttons & ORBIS_PAD_BUTTON_R3) buttons |= 2048;
    if (pad.buttons & ORBIS_PAD_BUTTON_OPTIONS) buttons |= 4096;
    if (pad.buttons & ORBIS_PAD_BUTTON_TOUCH_PAD) buttons |= 16384;

    uint8_t l2 = pad.analogButtons.l2;
    uint8_t r2 = pad.analogButtons.r2;
    if ((pad.buttons & ORBIS_PAD_BUTTON_L2) && l2 == 0) l2 = 255;
    if ((pad.buttons & ORBIS_PAD_BUTTON_R2) && r2 == 0) r2 = 255;

    uint8_t touches = 0;
    uint8_t touch_id[2] = { 0, 0 };
    uint16_t touch_x[2] = { 0, 0 };
    uint16_t touch_y[2] = { 0, 0 };
    int fingers = pad.touch.fingers;
    if (fingers > 2)
        fingers = 2;
    for (int index = 0; index < fingers; index++)
    {
        /* Der DS4 meldet 1920x942, der virtuelle Controller erwartet 1920x1080. */
        int scaled_y = (int)pad.touch.touch[index].y * 1079 / 941;
        if (scaled_y < 0) scaled_y = 0;
        if (scaled_y > 1079) scaled_y = 1079;
        uint16_t scaled_x = pad.touch.touch[index].x;
        if (scaled_x > 1919) scaled_x = 1919;
        touch_id[touches] = pad.touch.touch[index].finger;
        touch_x[touches] = scaled_x;
        touch_y[touches] = (uint16_t)scaled_y;
        touches++;
    }

    pthread_mutex_lock(&lock);
    pad_buttons = buttons;
    pad_lx = pad.leftStick.x;
    pad_ly = pad.leftStick.y;
    pad_rx = pad.rightStick.x;
    pad_ry = pad.rightStick.y;
    pad_l2 = l2;
    pad_r2 = r2;
    pad_touch_count = touches;
    memcpy(pad_touch_id, touch_id, sizeof(pad_touch_id));
    memcpy(pad_touch_x, touch_x, sizeof(pad_touch_x));
    memcpy(pad_touch_y, touch_y, sizeof(pad_touch_y));
    /* Der DS4 liefert die Drehrate in rad/s und die Beschleunigung in g. */
    pad_gyro[0] = pad.vel.x;
    pad_gyro[1] = pad.vel.y;
    pad_gyro[2] = pad.vel.z;
    pad_accel[0] = pad.acell.x;
    pad_accel[1] = pad.acell.y;
    pad_accel[2] = pad.acell.z;
    pad_motion_valid = true;
    pthread_mutex_unlock(&lock);
}

void RpJoinClient::release_controller()
{
    /* Getrennter Controller: der Host darf keine gedrueckte Taste behalten.
     * Der naechste send_pad vergleicht mit dem zuletzt gesendeten Frame und
     * schickt deshalb von selbst einen neutralen Frame. */
    pthread_mutex_lock(&lock);
    pad_buttons = 0;
    pad_lx = pad_ly = pad_rx = pad_ry = 128;
    pad_l2 = pad_r2 = 0;
    pad_touch_count = 0;
    memset(pad_touch_id, 0, sizeof(pad_touch_id));
    memset(pad_touch_x, 0, sizeof(pad_touch_x));
    memset(pad_touch_y, 0, sizeof(pad_touch_y));
    pad_motion_valid = false;
    memset(pad_gyro, 0, sizeof(pad_gyro));
    memset(pad_accel, 0, sizeof(pad_accel));
    pthread_mutex_unlock(&lock);
}

void RpJoinClient::request_leave()
{
    leave_flag.store(true);
}

bool RpJoinClient::take_rumble(int *left, int *right)
{
    bool changed = false;
    pthread_mutex_lock(&lock);
    if (rumble_left != rumble_seen_left || rumble_right != rumble_seen_right)
    {
        rumble_seen_left = rumble_left;
        rumble_seen_right = rumble_right;
        if (left) *left = rumble_left;
        if (right) *right = rumble_right;
        changed = true;
    }
    pthread_mutex_unlock(&lock);
    return changed;
}

bool RpJoinClient::take_light(int *red, int *green, int *blue)
{
    bool pending = false;
    pthread_mutex_lock(&lock);
    if (light_pending)
    {
        light_pending = false;
        if (red) *red = light_red;
        if (green) *green = light_green;
        if (blue) *blue = light_blue;
        pending = true;
    }
    pthread_mutex_unlock(&lock);
    return pending;
}

void RpJoinClient::reset_stats()
{
    stats_frames.store(0);
    stats_late.store(0);
    stats_stalls.store(0);
    stats_stall_ms.store(0);
    stats_worst_stall.store(0);
    stats_key_waits.store(0);
    last_picture_ms.store(0);
    last_video_rx_ms.store(0);
    key_waiting = false;
    pad_refused_value.store(false);
}
