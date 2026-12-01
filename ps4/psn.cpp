#include "psn.h"
#include "log.h"

#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#include <curl/curl.h>
#include <json-c/json.h>
#include <chiaki/base64.h>

static void psn_log_cb(ChiakiLogLevel level, const char *msg, void *user)
{
    (void)user;
    const char *tag = "D";
    if (level == CHIAKI_LOG_ERROR) tag = "E";
    else if (level == CHIAKI_LOG_WARNING) tag = "W";
    else if (level == CHIAKI_LOG_INFO) tag = "I";
    else if (level == CHIAKI_LOG_VERBOSE) tag = "V";
    char prefix[8];
    snprintf(prefix, sizeof(prefix), "psn %s", tag);
    rp_log_write(prefix, "%s", msg ? msg : "");
}

void rp_psn_curl_init()
{
    static std::once_flag curl_once;
    std::call_once(curl_once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

static void set_error(char *error, size_t error_size, const char *text)
{
    if (error && error_size)
        rp_copy(error, error_size, text);
    rp_log_write("psn E", "%s", text ? text : "");
}

static void psn_trim(char *text)
{
    if (!text)
        return;
    char *start = text;
    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')
        start++;
    if (start != text)
        memmove(text, start, strlen(start) + 1);
    size_t length = strlen(text);
    while (length > 0)
    {
        char c = text[length - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
        text[--length] = 0;
    }
}

/* Dateiformat:
 *   Zeile 1: access token (erforderlich)
 *   Zeile 2: refresh token (optional, ermoeglicht automatische Erneuerung)
 */
static bool psn_read_tokens(char *access, size_t access_size,
                            char *refresh, size_t refresh_size,
                            char *error, size_t error_size)
{
    if (!access || access_size < 2)
    {
        set_error(error, error_size, "Interner Fehler: Tokenpuffer zu klein.");
        return false;
    }
    access[0] = 0;
    if (refresh && refresh_size)
        refresh[0] = 0;

    FILE *file = fopen(RP_PSN_TOKEN_FILE, "rb");
    if (!file)
    {
        char text[192];
        snprintf(text, sizeof(text),
                 "PSN-Token fehlt: %s. Token aus chiaki-ng per FTP dorthin kopieren.",
                 RP_PSN_TOKEN_FILE);
        set_error(error, error_size, text);
        return false;
    }

    char raw[RP_PSN_TOKEN_MAX];
    size_t length = fread(raw, 1, sizeof(raw) - 1, file);
    bool read_error = ferror(file) != 0;
    fclose(file);
    if (read_error)
    {
        set_error(error, error_size, "PSN-Token konnte nicht gelesen werden.");
        return false;
    }
    raw[length] = 0;

    char *second = strchr(raw, '\n');
    if (second)
    {
        *second++ = 0;
        if (refresh && refresh_size)
            rp_copy(refresh, refresh_size, second);
    }
    rp_copy(access, access_size, raw);
    psn_trim(access);
    if (refresh && refresh_size)
        psn_trim(refresh);

    if (strlen(access) < 16)
    {
        set_error(error, error_size,
                  "PSN-Token ist leer oder zu kurz. Die Datei muss den OAuth2-Token enthalten.");
        access[0] = 0;
        return false;
    }
    chmod(RP_PSN_TOKEN_FILE, 0600);
    rp_log_add_secret(access);
    if (refresh && refresh[0])
        rp_log_add_secret(refresh);
    rp_log_write("psn", "token file readable: %s", RP_PSN_TOKEN_FILE);
    return true;
}

bool rp_psn_read_token(char *out, size_t size, char *error, size_t error_size)
{
    return psn_read_tokens(out, size, 0, 0, error, error_size);
}

bool rp_psn_read_refresh_token(char *out, size_t size)
{
    if (!out || size < 2)
        return false;
    char access[RP_PSN_TOKEN_MAX];
    char error[64];
    return psn_read_tokens(access, sizeof(access), out, size, error, sizeof(error)) &&
           out[0] != 0;
}

static void psn_save_tokens(const char *access, const char *refresh)
{
    FILE *file = fopen(RP_PSN_TOKEN_FILE, "wb");
    if (!file)
        return;
    fprintf(file, "%s\n", access ? access : "");
    if (refresh && refresh[0])
        fprintf(file, "%s\n", refresh);
    fclose(file);
    chmod(RP_PSN_TOKEN_FILE, 0600);
}

struct PsnHttpBuffer
{
    char *data;
    size_t size;
};

static size_t psn_curl_write(char *ptr, size_t size, size_t count, void *user)
{
    PsnHttpBuffer *buffer = (PsnHttpBuffer *)user;
    size_t bytes = size * count;
    char *grown = (char *)realloc(buffer->data, buffer->size + bytes + 1);
    if (!grown)
        return 0;
    buffer->data = grown;
    memcpy(buffer->data + buffer->size, ptr, bytes);
    buffer->size += bytes;
    buffer->data[buffer->size] = 0;
    return bytes;
}

bool rp_psn_refresh_access_token(char *access, size_t access_size,
                                 char *refresh, size_t refresh_size,
                                 char *error, size_t error_size)
{
    if (!access || !refresh || !refresh[0])
        return true;

    rp_psn_curl_init();

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        set_error(error, error_size, "curl konnte nicht initialisiert werden.");
        return false;
    }

    /* Oeffentliche Client-Kennung aus chiaki-ng. Sie ist kein Nutzergeheimnis;
     * der Refresh-Token allein autorisiert den Zugriff. */
    static const char *CLIENT_ID = "ba495a24-818c-472b-b12d-ff231c1b5745";
    static const char *CLIENT_SECRET = "mvaiZkRsAsI1IBkY";
    static const char *TOKEN_URL =
        "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token";
    static const char *SCOPE =
        "psn:clientapp referenceDataService:countryConfig.read "
        "pushNotification:webSocket.desktop.connect "
        "sessionManager:remotePlaySession.system.update";
    static const char *REDIRECT =
        "https://remoteplay.dl.playstation.net/remoteplay/redirect";

    char *scope_escaped = curl_easy_escape(curl, SCOPE, 0);
    char *redirect_escaped = curl_easy_escape(curl, REDIRECT, 0);
    char *refresh_escaped = curl_easy_escape(curl, refresh, 0);
    if (!scope_escaped || !redirect_escaped || !refresh_escaped)
    {
        if (scope_escaped) curl_free(scope_escaped);
        if (redirect_escaped) curl_free(redirect_escaped);
        if (refresh_escaped) curl_free(refresh_escaped);
        curl_easy_cleanup(curl);
        set_error(error, error_size, "PSN-Token konnte nicht kodiert werden.");
        return false;
    }

    char body[4096];
    snprintf(body, sizeof(body),
             "grant_type=refresh_token&refresh_token=%s&scope=%s&redirect_uri=%s&",
             refresh_escaped, scope_escaped, redirect_escaped);
    curl_free(scope_escaped);
    curl_free(redirect_escaped);
    curl_free(refresh_escaped);

    struct curl_slist *headers = 0;
    headers = curl_slist_append(headers, "Content-Type: application/x-www-form-urlencoded");
    PsnHttpBuffer response;
    memset(&response, 0, sizeof(response));

    curl_easy_setopt(curl, CURLOPT_URL, TOKEN_URL);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_USERNAME, CLIENT_ID);
    curl_easy_setopt(curl, CURLOPT_PASSWORD, CLIENT_SECRET);
    curl_easy_setopt(curl, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
    curl_easy_setopt(curl, CURLOPT_CAINFO, RP_CA_FILE);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, psn_curl_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);

    CURLcode result = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (result != CURLE_OK)
    {
        char text[192];
        snprintf(text, sizeof(text), "PSN-Token-Erneuerung: %s", curl_easy_strerror(result));
        set_error(error, error_size, text);
        free(response.data);
        return false;
    }
    if (http_code != 200)
    {
        char text[192];
        snprintf(text, sizeof(text),
                 "PSN-Token-Erneuerung: HTTP %ld. Refresh-Token abgelaufen?",
                 http_code);
        set_error(error, error_size, text);
        free(response.data);
        return false;
    }

    json_object *root = json_tokener_parse(response.data ? response.data : "");
    free(response.data);
    if (!root)
    {
        set_error(error, error_size, "PSN-Token-Antwort ist kein JSON.");
        return false;
    }

    json_object *new_access = 0;
    json_object *new_refresh = 0;
    bool ok = json_object_object_get_ex(root, "access_token", &new_access) &&
              new_access && json_object_get_type(new_access) == json_type_string &&
              json_object_object_get_ex(root, "refresh_token", &new_refresh) &&
              new_refresh && json_object_get_type(new_refresh) == json_type_string;
    if (ok)
    {
        rp_copy(access, access_size, json_object_get_string(new_access));
        rp_copy(refresh, refresh_size, json_object_get_string(new_refresh));
        rp_log_add_secret(access);
        rp_log_add_secret(refresh);
        psn_save_tokens(access, refresh);
        rp_log_write("psn", "access token refreshed");
    }
    json_object_put(root);
    if (!ok)
    {
        set_error(error, error_size, "PSN-Token-Antwort enthaelt keine Tokens.");
        return false;
    }
    return true;
}

bool rp_psn_token_present()
{
    struct stat info;
    if (stat(RP_PSN_TOKEN_FILE, &info) != 0)
        return false;
    return info.st_size > 16;
}

bool rp_psn_prepare_ca(char *error, size_t error_size)
{
    mkdir(RP_DATA_DIR, 0777);

    /* Das CA-Bundle liegt im PKG unter /app0/sce_sys/cacert.pem. libcurl
     * erwartet einen normalen Dateipfad; /app0 ist zwar lesbar, wird aber
     * nicht von jedem curl-Backend als CA-Pfad akzeptiert. Deshalb einmalig
     * nach /data kopieren. */
    struct stat target_info;
    if (stat(RP_CA_FILE, &target_info) == 0 && target_info.st_size > 1024)
    {
        setenv("CURL_CA_BUNDLE", RP_CA_FILE, 1);
        return true;
    }
    unlink(RP_CA_FILE);

    FILE *source = fopen("/app0/sce_sys/cacert.pem", "rb");
    if (!source)
    {
        set_error(error, error_size,
                  "CA-Bundle fehlt im PKG (/app0/sce_sys/cacert.pem).");
        return false;
    }
    FILE *target = fopen(RP_CA_FILE, "wb");
    if (!target)
    {
        fclose(source);
        set_error(error, error_size,
                  "CA-Bundle konnte nicht nach /data/ps4remoteplay kopiert werden.");
        return false;
    }

    char buffer[4096];
    bool ok = true;
    size_t got;
    while ((got = fread(buffer, 1, sizeof(buffer), source)) > 0)
    {
        if (fwrite(buffer, 1, got, target) != got)
        {
            ok = false;
            break;
        }
    }
    if (ferror(source))
        ok = false;
    fclose(source);
    fclose(target);
    if (!ok)
    {
        unlink(RP_CA_FILE);
        set_error(error, error_size, "CA-Bundle konnte nicht kopiert werden.");
        return false;
    }
    chmod(RP_CA_FILE, 0600);
    setenv("CURL_CA_BUNDLE", RP_CA_FILE, 1);
    return true;
}

void rp_psn_duid_to_hex(const uint8_t uid[32], char out[RP_PSN_DUID_MAX])
{
    out[0] = 0;
    rp_append_hex(out, RP_PSN_DUID_MAX, uid, 32);
}

bool rp_psn_duid_from_hex(const char *text, uint8_t out[32])
{
    if (rp_strlen(text) != 64)
        return false;
    return rp_parse_hex(text, out, 32);
}

bool rp_psn_account_id_valid(const char *b64, char *detail, size_t detail_size)
{
    if (detail && detail_size)
        detail[0] = 0;
    if (!b64 || !b64[0])
    {
        if (detail && detail_size)
            rp_copy(detail, detail_size, "PSN-Account-ID fehlt");
        return false;
    }

    char text[RP_ACCOUNT_B64_MAX];
    rp_copy(text, sizeof(text), b64);
    psn_trim(text);
    if (!text[0])
    {
        if (detail && detail_size)
            rp_copy(detail, detail_size, "PSN-Account-ID ist leer");
        return false;
    }

    uint8_t decoded[8];
    size_t size = sizeof(decoded);
    ChiakiErrorCode rc = chiaki_base64_decode(text, strlen(text), decoded, &size);
    if (rc != CHIAKI_ERR_SUCCESS || size != sizeof(decoded))
    {
        if (detail && detail_size)
            snprintf(detail, detail_size,
                     "Base64 ungueltig (%u Bytes dekodiert, 8 erwartet)", (unsigned)size);
        return false;
    }

    if (detail && detail_size)
        snprintf(detail, detail_size, "Base64 OK (%u Zeichen -> 8 Bytes)", (unsigned)strlen(text));
    return true;
}

void rp_psn_preflight(const char *account_b64, const char *duid, RpPsnPreflight *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof(*out));

    char error[192];
    error[0] = 0;
    if (rp_psn_prepare_ca(error, sizeof(error)))
    {
        struct stat info;
        FILE *ca = fopen(RP_CA_FILE, "rb");
        bool readable = ca != 0 && fgetc(ca) != EOF;
        if (ca)
            fclose(ca);
        if (stat(RP_CA_FILE, &info) == 0 && info.st_size > 1024 && readable)
        {
            out->ca_ok = true;
            snprintf(out->ca_detail, sizeof(out->ca_detail),
                     "CA-Bundle bereit (%ld Bytes)", (long)info.st_size);
        }
        else
        {
            rp_copy(out->ca_detail, sizeof(out->ca_detail),
                    "CA-Bundle ist nicht lesbar");
        }
    }
    else
    {
        rp_copy(out->ca_detail, sizeof(out->ca_detail),
                error[0] ? error : "CA-Bundle fehlt");
    }

    char token[RP_PSN_TOKEN_MAX];
    char token_error[192];
    if (rp_psn_read_token(token, sizeof(token), token_error, sizeof(token_error)))
    {
        out->token_ok = true;
        snprintf(out->token_detail, sizeof(out->token_detail),
                 "Access-Token vorhanden (%u Zeichen)", (unsigned)strlen(token));

        char refresh[RP_PSN_TOKEN_MAX];
        if (rp_psn_read_refresh_token(refresh, sizeof(refresh)))
        {
            out->refresh_ok = true;
            rp_copy(out->refresh_detail, sizeof(out->refresh_detail),
                    "Refresh-Token vorhanden");
        }
        else
        {
            rp_copy(out->refresh_detail, sizeof(out->refresh_detail),
                    "Refresh-Token fehlt (Token laeuft ohne Erneuerung ab)");
        }
    }
    else
    {
        rp_copy(out->token_detail, sizeof(out->token_detail),
                token_error[0] ? token_error : "Access-Token fehlt");
        rp_copy(out->refresh_detail, sizeof(out->refresh_detail),
                "Refresh-Token ohne Access-Token nicht pruefbar");
    }

    out->account_ok = rp_psn_account_id_valid(account_b64, out->account_detail,
                                               sizeof(out->account_detail));

    uint8_t uid[32];
    if (!rp_psn_duid_from_hex(duid, uid))
    {
        rp_copy(out->duid_detail, sizeof(out->duid_detail),
                "PS5-DUID fehlt oder ist kein 64-stelliger Hex-Wert");
    }
    else
    {
        bool nonzero = false;
        for (size_t index = 0; index < sizeof(uid); index++)
            nonzero = nonzero || uid[index] != 0;
        if (!nonzero)
        {
            rp_copy(out->duid_detail, sizeof(out->duid_detail),
                    "PS5-DUID ist leer; PS5 erneut ueber PSN-Geraeteliste waehlen");
        }
        else
        {
            out->duid_ok = true;
            rp_copy(out->duid_detail, sizeof(out->duid_detail),
                    "PS5-DUID vorhanden (64 Hex-Zeichen)");
        }
    }

    rp_log_write("psn", "preflight: ca=%d token=%d refresh=%d account=%d duid=%d",
                 out->ca_ok, out->token_ok, out->refresh_ok,
                 out->account_ok, out->duid_ok);
    rp_log_write("psn", "preflight CA: %s", out->ca_detail);
    rp_log_write("psn", "preflight TOKEN: %s", out->token_detail);
    rp_log_write("psn", "preflight REFRESH: %s", out->refresh_detail);
    rp_log_write("psn", "preflight ACCOUNT: %s", out->account_detail);
    rp_log_write("psn", "preflight DUID: %s", out->duid_detail);
}

RpPsnBrowser::RpPsnBrowser()
{
    state_ = IDLE;
    thread_started_ = false;
    count_ = 0;
    token_[0] = 0;
    message_[0] = 0;
    memset(devices_, 0, sizeof(devices_));
}

RpPsnBrowser::~RpPsnBrowser()
{
    if (thread_started_)
    {
        pthread_join(thread_, 0);
        thread_started_ = false;
    }
}

bool RpPsnBrowser::begin(const char *token)
{
    if (state_ == RUNNING)
        return false;
    if (thread_started_)
    {
        /* Ein alter, bereits beendeter Thread muss eingesammelt werden. */
        pthread_join(thread_, 0);
        thread_started_ = false;
    }

    rp_copy(token_, sizeof(token_), token ? token : "");
    rp_log_add_secret(token_);
    rp_log_write("psn", "device list: request started");
    count_ = 0;
    memset(devices_, 0, sizeof(devices_));
    message_[0] = 0;
    state_ = RUNNING;

    if (pthread_create(&thread_, 0, thread_entry, this) != 0)
    {
        state_ = FAILED;
        rp_copy(message_, sizeof(message_), "PSN-Thread konnte nicht gestartet werden.");
        return false;
    }
    thread_started_ = true;
    return true;
}

void *RpPsnBrowser::thread_entry(void *arg)
{
    RpPsnBrowser *browser = (RpPsnBrowser *)arg;
    browser->run();
    return 0;
}

void RpPsnBrowser::run()
{
    ChiakiLog log;
    chiaki_log_init(&log, CHIAKI_LOG_ERROR | CHIAKI_LOG_WARNING | CHIAKI_LOG_INFO,
                    psn_log_cb, 0);

    char refresh[RP_PSN_TOKEN_MAX];
    char refresh_error[192];
    if (rp_psn_read_refresh_token(refresh, sizeof(refresh)))
    {
        if (!rp_psn_refresh_access_token(token_, sizeof(token_), refresh, sizeof(refresh),
                                         refresh_error, sizeof(refresh_error)))
            CHIAKI_LOGW(&log, "%s", refresh_error);
    }

    ChiakiHolepunchDeviceInfo *devices = 0;
    size_t device_count = 0;
    ChiakiErrorCode result = chiaki_holepunch_list_devices(
        token_, CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5, &devices, &device_count, &log);

    if (result != CHIAKI_ERR_SUCCESS)
    {
        char text[192];
        snprintf(text, sizeof(text), "PSN-Abfrage fehlgeschlagen: %s",
                 chiaki_error_string(result));
        rp_copy(message_, sizeof(message_), text);
        rp_log_write("psn E", "%s", text);
        if (devices)
            chiaki_holepunch_free_device_list(&devices);
        state_ = FAILED;
        return;
    }

    int found = 0;
    for (size_t index = 0; index < device_count && found < 8; index++)
    {
        if (!devices[index].remoteplay_enabled)
            continue;
        Device &slot = devices_[found++];
        /* device_name ist im chiaki-ng-Struct ein char[32] und kann bei
         * maximaler Laenge ohne NUL enden. %.*s liest nie darueber hinaus. */
        snprintf(slot.name, sizeof(slot.name), "%.*s",
                 (int)sizeof(devices[index].device_name),
                 devices[index].device_name);
        memcpy(slot.uid, devices[index].device_uid, sizeof(slot.uid));
    }
    count_ = found;
    rp_log_write("psn", "device list: %d total, %d with remote play enabled",
                 (int)device_count, found);
    if (found == 0)
    {
        rp_copy(message_, sizeof(message_),
                "Keine PS5 mit aktiviertem Remote Play im PSN-Konto gefunden.");
        rp_log_write("psn W", "no PS5 with remote play enabled in the PSN account");
    }
    else
        rp_copy(message_, sizeof(message_),
                "PS5 auswaehlen. Die Konsole muss im PSN-Konto fuer Remote Play registriert sein.");

    if (devices)
        chiaki_holepunch_free_device_list(&devices);
    state_ = DONE;
}

void RpPsnBrowser::poll()
{
    if (state_ != DONE && state_ != FAILED)
        return;
    if (!thread_started_)
        return;
    pthread_join(thread_, 0);
    thread_started_ = false;
}

