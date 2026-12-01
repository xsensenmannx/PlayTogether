#include "minion.h"
#include "log.h"
#include "psn.h"

#include <curl/curl.h>
#include <json-c/json.h>

#include <ctype.h>
#include <errno.h>
#include <pthread.h>

/* ------------------------------------------------------------------------- */
/* Kleine Helfer                                                             */
/* ------------------------------------------------------------------------- */

struct MinionHttp
{
    long status;
    char *body;
    size_t size;
    CURLcode code;
};

static size_t minion_write(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    size_t bytes = size * nmemb;
    MinionHttp *reply = (MinionHttp *)userdata;
    char *grown = (char *)realloc(reply->body, reply->size + bytes + 1);
    if (!grown)
        return 0;
    reply->body = grown;
    memcpy(reply->body + reply->size, ptr, bytes);
    reply->size += bytes;
    reply->body[reply->size] = 0;
    return bytes;
}

static void minion_upper(char *text)
{
    if (!text)
        return;
    for (; *text; text++)
    {
        if (*text >= 'a' && *text <= 'z')
            *text = (char)(*text - 'a' + 'A');
    }
}

static bool minion_title_ok(const char *title_id)
{
    if (!title_id)
        return false;
    size_t length = strlen(title_id);
    if (length < 4 || length > 15)
        return false;
    if (strncmp(title_id, "NPXS", 4) == 0)
        return false;
    for (size_t index = 0; index < length; index++)
    {
        char c = title_id[index];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
            return false;
    }
    return true;
}

/* stb_easy_font zeichnet nur ASCII. Spielnamen mit Umlauten werden lesbar
 * umgeschrieben, andere Mehrbyte-Zeichen entfallen. */
static void minion_ascii(char *dst, size_t capacity, const char *src)
{
    if (!dst || capacity == 0)
        return;
    const unsigned char *cursor = (const unsigned char *)(src ? src : "");
    size_t used = 0;

    while (*cursor && used + 1 < capacity)
    {
        unsigned char c = *cursor;
        if (c >= 0x20 && c < 0x7f)
        {
            dst[used++] = (char)c;
            cursor++;
            continue;
        }
        if (c == 0xc3 && cursor[1])
        {
            const char *replace = "";
            switch (cursor[1])
            {
                case 0xa4: replace = "ae"; break;
                case 0xb6: replace = "oe"; break;
                case 0xbc: replace = "ue"; break;
                case 0x84: replace = "Ae"; break;
                case 0x96: replace = "Oe"; break;
                case 0x9c: replace = "Ue"; break;
                case 0x9f: replace = "ss"; break;
                case 0xa9:
                case 0xa8: replace = "e"; break;
                case 0xa0: replace = "a"; break;
                case 0xa7: replace = "c"; break;
                case 0xb1: replace = "n"; break;
                default: replace = ""; break;
            }
            size_t length = strlen(replace);
            if (used + length + 1 < capacity)
            {
                memcpy(dst + used, replace, length);
                used += length;
            }
            cursor += 2;
            continue;
        }
        if (c >= 0xc0)
        {
            cursor++;
            while ((*cursor & 0xc0) == 0x80)
                cursor++;
            continue;
        }
        cursor++;
    }
    dst[used] = 0;
}

static int minion_casecmp(const char *a, const char *b)
{
    while (*a && *b)
    {
        int ca = (unsigned char)*a;
        int cb = (unsigned char)*b;
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca != cb)
            return ca - cb;
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int minion_game_compare(const void *left, const void *right)
{
    const RpMinionGame *a = (const RpMinionGame *)left;
    const RpMinionGame *b = (const RpMinionGame *)right;
    int order = minion_casecmp(a->name, b->name);
    if (order)
        return order;
    return strcmp(a->title_id, b->title_id);
}

static bool minion_json_string_field(json_object *object, const char *key,
                                     char *out, size_t out_size)
{
    if (!object || !out || out_size == 0)
        return false;
    json_object *value = 0;
    if (!json_object_object_get_ex(object, key, &value) || !value)
        return false;
    if (json_object_get_type(value) != json_type_string)
        return false;
    const char *text = json_object_get_string(value);
    if (!text)
        return false;
    rp_copy(out, out_size, text);
    return true;
}

static uint32_t minion_json_u32_field(json_object *object, const char *key)
{
    if (!object)
        return 0;
    json_object *value = 0;
    if (!json_object_object_get_ex(object, key, &value) || !value)
        return 0;
    if (json_object_get_type(value) == json_type_int)
    {
        int64_t number = json_object_get_int64(value);
        if (number < 0 || number > 0xffffffffLL)
            return 0;
        return (uint32_t)number;
    }
    if (json_object_get_type(value) == json_type_string)
    {
        const char *text = json_object_get_string(value);
        if (!text || !text[0])
            return 0;
        char *end = 0;
        unsigned long number = strtoul(text, &end, 0);
        if (end == text || number > 0xffffffffUL)
            return 0;
        return (uint32_t)number;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Netzwerk                                                                  */
/* ------------------------------------------------------------------------- */

static void minion_base(const char *host, char *out, size_t out_size)
{
    if (!out || out_size == 0)
        return;
    out[0] = 0;
    if (!host || !host[0])
        return;

    if (strstr(host, "://"))
        snprintf(out, out_size, "%s", host);
    else if (strchr(host, ':'))
        snprintf(out, out_size, "http://%s", host);
    else
        snprintf(out, out_size, "http://%s:%d", host, RP_MINION_PORT);

    size_t length = strlen(out);
    while (length > 0 && out[length - 1] == '/')
        out[--length] = 0;
}

static void minion_curl_error(CURLcode code, char *error, size_t error_size)
{
    char text[224];
    switch (code)
    {
        case CURLE_COULDNT_RESOLVE_HOST:
            rp_copy(text, sizeof(text),
                    "PS5-NAME NICHT AUFLOESBAR - IP ODER DNS-NAMEN PRUEFEN");
            break;
        case CURLE_COULDNT_CONNECT:
            rp_copy(text, sizeof(text),
                    "PS5 NICHT ERREICHBAR - PS5 AN, PAYLOAD GESTARTET UND LAN-ZUGRIFF AN");
            break;
        case CURLE_OPERATION_TIMEDOUT:
            rp_copy(text, sizeof(text), "ZEITUEBERSCHREITUNG - PS5 ANTWORTET NICHT");
            break;
        default:
            snprintf(text, sizeof(text), "NETZWERKFEHLER %d", (int)code);
            break;
    }
    rp_copy(error, error_size, text);
    rp_log_write("minion E", "%s", text);
}

static bool minion_http(const char *url, const char *token, const char *post_body,
                        long timeout, MinionHttp *reply, char *error, size_t error_size)
{
    memset(reply, 0, sizeof(*reply));
    rp_psn_curl_init();

    CURL *curl = curl_easy_init();
    if (!curl)
    {
        rp_copy(error, error_size, "CURL KONNTE NICHT INITIALISIERT WERDEN");
        return false;
    }

    struct curl_slist *headers = 0;
    headers = curl_slist_append(headers, "Accept: application/json");
    if (post_body)
        headers = curl_slist_append(headers, "Content-Type: application/json");
    char token_header[160];
    if (token && token[0])
    {
        snprintf(token_header, sizeof(token_header), "X-PS5U-Token: %s", token);
        headers = curl_slist_append(headers, token_header);
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, minion_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, reply);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CAINFO, RP_CA_FILE);
    if (post_body)
    {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_body);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(post_body));
    }

    CURLcode result = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &reply->status);
    reply->code = result;

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (result != CURLE_OK)
    {
        minion_curl_error(result, error, error_size);
        free(reply->body);
        reply->body = 0;
        reply->size = 0;
        return false;
    }
    return true;
}

static void minion_http_error(MinionHttp *reply, const char *action,
                              char *error, size_t error_size)
{
    char detail[96] = "";
    if (reply->body && reply->body[0])
    {
        json_object *root = json_tokener_parse(reply->body);
        if (root)
        {
            json_object *value = 0;
            if (json_object_object_get_ex(root, "error", &value) && value &&
                json_object_get_type(value) == json_type_string)
            {
                const char *text = json_object_get_string(value);
                if (text)
                    rp_copy(detail, sizeof(detail), text);
            }
            json_object_put(root);
        }
    }

    const char *reason = 0;
    switch (reply->status)
    {
        case 400: reason = "PLAY TOGETHER LEHNT DIE ANFRAGE AB"; break;
        case 401: reason = "TOKEN ABGELEHNT - PLAY TOGETHER-PAYLOAD NEU STARTEN"; break;
        case 403: reason = "LAN-ZUGRIFF IN PLAY TOGETHER IST AUS"; break;
        case 404: reason = "PLAY TOGETHER KENNT DIE ROUTE NICHT (PAYLOAD ZU ALT?)"; break;
        case 409:
            if (strcmp(detail, "other_game_running") == 0)
                reason = "AUF DER PS5 LAEUFT BEREITS EIN ANDERES SPIEL";
            else if (detail[0])
                reason = detail;
            else
                reason = "KONFLIKT AUF DER PS5";
            break;
        case 503: reason = "PLAY TOGETHER STARTET GERADE - KURZ WARTEN"; break;
        default: break;
    }

    char text[256];
    if (reason && detail[0] && strcmp(reason, detail) != 0)
        snprintf(text, sizeof(text), "%s: %s: %s", action, reason, detail);
    else if (reason)
        snprintf(text, sizeof(text), "%s: %s", action, reason);
    else if (detail[0])
        snprintf(text, sizeof(text), "%s: HTTP %ld: %s", action, reply->status, detail);
    else
        snprintf(text, sizeof(text), "%s: PS5 ANTWORTET MIT HTTP %ld", action, reply->status);
    rp_copy(error, error_size, text);
    rp_log_write("minion E", "%s", text);
}

static bool minion_fetch_token(const char *base, char *token, size_t token_size,
                               char *version, size_t version_size,
                               char *error, size_t error_size)
{
    token[0] = 0;
    if (version && version_size)
        version[0] = 0;

    char url[320];
    snprintf(url, sizeof(url), "%s/api/token", base);

    MinionHttp reply;
    if (!minion_http(url, 0, 0, 10, &reply, error, error_size))
        return false;

    bool ok = false;
    if (reply.status == 200 && reply.body)
    {
        json_object *root = json_tokener_parse(reply.body);
        if (root)
        {
            char value[160] = "";
            if (minion_json_string_field(root, "token", value, sizeof(value)))
            {
                size_t length = strlen(value);
                if (length >= 16 && length < token_size)
                {
                    rp_copy(token, token_size, value);
                    ok = true;
                }
            }
            if (version && version_size)
                minion_json_string_field(root, "version", version, version_size);
            json_object_put(root);
        }
    }
    if (!ok)
    {
        if (reply.status == 200)
        {
            rp_copy(error, error_size, "PLAY TOGETHER TOKEN-ANTWORT IST UNGUELTIG");
            rp_log_write("minion E", "%s", error);
        }
        else
        {
            minion_http_error(&reply, "TOKEN", error, error_size);
        }
    }

    free(reply.body);
    return ok;
}

static bool minion_parse_status(const char *body, char *title_id, size_t title_size,
                                uint32_t *app_id, char *version, size_t version_size)
{
    if (title_id && title_size)
        title_id[0] = 0;
    if (app_id)
        *app_id = 0;

    json_object *root = json_tokener_parse(body ? body : "");
    if (!root)
        return false;

    if (version && version_size)
        minion_json_string_field(root, "version", version, version_size);

    json_object *running = 0;
    json_object *source = root;
    if (json_object_object_get_ex(root, "running", &running))
    {
        if (running && json_object_get_type(running) == json_type_object)
            source = running;
        else
            source = 0;
    }

    if (source)
    {
        char value[32] = "";
        if (minion_json_string_field(source, "title_id", value, sizeof(value)))
        {
            minion_upper(value);
            if (minion_title_ok(value))
            {
                if (title_id && title_size)
                    rp_copy(title_id, title_size, value);
                if (app_id)
                    *app_id = minion_json_u32_field(source, "app_id");
            }
        }
    }

    json_object_put(root);
    return true;
}

/* 1 = noch eine Seite, 0 = letzte Seite, -1 = Antwort nicht lesbar. */
static int minion_parse_db_page(const char *body, RpMinionGame *games, int *count,
                                int capacity, int *next_offset,
                                char *error, size_t error_size)
{
    *next_offset = 0;
    json_object *root = json_tokener_parse(body ? body : "");
    if (!root || json_object_get_type(root) != json_type_object)
    {
        if (root)
            json_object_put(root);
        return -1;
    }

    json_object *err = 0;
    if (json_object_object_get_ex(root, "err", &err) && err &&
        json_object_get_type(err) == json_type_string)
    {
        const char *text = json_object_get_string(err);
        snprintf(error, error_size, "PLAY TOGETHER SPIELE-DATENBANK: %s",
                 text && text[0] ? text : "UNBEKANNTER FEHLER");
        json_object_put(root);
        return -1;
    }

    json_object *apps = 0;
    if (!json_object_object_get_ex(root, "apps", &apps) || !apps ||
        json_object_get_type(apps) != json_type_array)
    {
        json_object_put(root);
        return -1;
    }

    int page_count = (int)json_object_array_length(apps);
    for (int index = 0; index < page_count && *count < capacity; index++)
    {
        json_object *entry = json_object_array_get_idx(apps, (size_t)index);
        if (!entry || json_object_get_type(entry) != json_type_object)
            continue;

        char title[32] = "";
        if (!minion_json_string_field(entry, "title_id", title, sizeof(title)))
            continue;
        minion_upper(title);
        if (!minion_title_ok(title))
            continue;

        bool seen = false;
        for (int existing = 0; existing < *count; existing++)
        {
            if (strcmp(games[existing].title_id, title) == 0)
            {
                seen = true;
                break;
            }
        }
        if (seen)
            continue;

        char raw_name[256] = "";
        minion_json_string_field(entry, "name", raw_name, sizeof(raw_name));

        RpMinionGame &game = games[*count];
        rp_copy(game.title_id, sizeof(game.title_id), title);
        game.app_id = minion_json_u32_field(entry, "app_id");
        minion_ascii(game.name, sizeof(game.name), raw_name);
        if (!game.name[0])
            rp_copy(game.name, sizeof(game.name), game.title_id);
        (*count)++;
    }

    bool more = false;
    json_object *more_value = 0;
    if (json_object_object_get_ex(root, "more", &more_value) && more_value)
        more = json_object_get_boolean(more_value) != 0;
    else
        more = page_count > 0;

    json_object *next_value = 0;
    if (json_object_object_get_ex(root, "next", &next_value) && next_value &&
        json_object_get_type(next_value) == json_type_int)
    {
        int64_t next = json_object_get_int64(next_value);
        if (next > 0 && next <= 0x7fffffffLL)
            *next_offset = (int)next;
    }

    json_object_put(root);
    return more ? 1 : 0;
}

/* ------------------------------------------------------------------------- */
/* RpMinion                                                                  */
/* ------------------------------------------------------------------------- */

RpMinion::RpMinion()
    : state_(IDLE),
      op_(OP_NONE),
      listed_(false),
      launched_app_id_(0),
      close_app_id_(0),
      game_count_(0),
      running_app_id_(0)
{
    host_[0] = 0;
    launch_title_[0] = 0;
    error_[0] = 0;
    version_[0] = 0;
    running_title_[0] = 0;
}

bool RpMinion::busy() const
{
    int value = state_.load();
    return value == LISTING || value == LAUNCHING || value == CLOSING;
}

bool RpMinion::running(char *title_id, size_t title_size, uint32_t *app_id) const
{
    bool have = running_title_[0] != 0;
    if (title_id && title_size)
        rp_copy(title_id, title_size, have ? running_title_ : "");
    if (app_id)
        *app_id = have ? running_app_id_ : 0;
    return have;
}

void RpMinion::set_error_text(const char *text)
{
    rp_copy(error_, sizeof(error_), text ? text : "UNBEKANNTER FEHLER");
    rp_log_write("minion E", "%s", error_);
}

void RpMinion::set_running(const char *title_id, uint32_t app_id)
{
    rp_copy(running_title_, sizeof(running_title_), title_id ? title_id : "");
    running_app_id_ = running_title_[0] ? app_id : 0;
}

void RpMinion::clear_running()
{
    running_title_[0] = 0;
    running_app_id_ = 0;
}

bool RpMinion::start_thread()
{
    pthread_t thread;
    if (pthread_create(&thread, 0, thread_entry, this) != 0)
    {
        set_error_text("HINTERGRUND-THREAD KONNTE NICHT GESTARTET WERDEN");
        return false;
    }
    pthread_detach(thread);
    return true;
}

bool RpMinion::begin_list(const char *host)
{
    if (busy())
        return false;
    if (!host || !host[0])
    {
        set_error_text("KEINE PS5-ADRESSE VORHANDEN");
        state_ = FAILED;
        return false;
    }

    rp_copy(host_, sizeof(host_), host);
    error_[0] = 0;
    op_ = OP_LIST;
    state_ = LISTING;
    if (!start_thread())
    {
        state_ = FAILED;
        return false;
    }
    return true;
}

bool RpMinion::begin_launch(const char *title_id, uint32_t app_id)
{
    if (busy())
        return false;
    if (!host_[0] || !title_id || !title_id[0])
    {
        set_error_text("KEIN SPIEL AUSGEWAEHLT");
        state_ = FAILED;
        return false;
    }

    rp_copy(launch_title_, sizeof(launch_title_), title_id);
    launched_app_id_ = app_id;
    error_[0] = 0;
    op_ = OP_LAUNCH;
    state_ = LAUNCHING;
    if (!start_thread())
    {
        state_ = FAILED;
        return false;
    }
    return true;
}

bool RpMinion::begin_close(uint32_t app_id)
{
    if (busy())
        return false;
    if (!host_[0] || app_id == 0)
    {
        set_error_text("KEINE APP-ID FUER DAS LAUFENDE SPIEL");
        state_ = FAILED;
        return false;
    }

    close_app_id_ = app_id;
    error_[0] = 0;
    op_ = OP_CLOSE;
    state_ = CLOSING;
    if (!start_thread())
    {
        state_ = FAILED;
        return false;
    }
    return true;
}

void *RpMinion::thread_entry(void *arg)
{
    static_cast<RpMinion *>(arg)->run();
    return 0;
}

void RpMinion::run()
{
    int operation = op_.load();
    bool ok = false;
    if (operation == OP_LIST)
        ok = run_list();
    else if (operation == OP_LAUNCH)
        ok = run_launch();
    else if (operation == OP_CLOSE)
        ok = run_close();

    if (operation == OP_LIST)
        state_ = ok ? READY : FAILED;
    else if (operation == OP_LAUNCH)
        state_ = ok ? LAUNCHED : FAILED;
    else if (operation == OP_CLOSE)
        state_ = ok ? CLOSED : FAILED;
    else
        state_ = FAILED;
}

bool RpMinion::run_list()
{
    char base[256];
    minion_base(host_, base, sizeof(base));

    char token[160] = "";
    char version[96] = "";
    char error[224] = "";
    if (!minion_fetch_token(base, token, sizeof(token), version, sizeof(version),
                            error, sizeof(error)))
    {
        set_error_text(error);
        return false;
    }
    if (version[0])
        rp_copy(version_, sizeof(version_), version);

    /* Status zuerst leeren: bleibt die Abfrage aus, darf der vorige Host
     * nicht als "laeuft" auf der neuen PS5 erscheinen. */
    clear_running();

    /* Der Status ist nur eine Zusatzinformation: schlaegt er fehl, wird die
     * Spieleliste trotzdem geladen, nur ohne "laeuft"-Anzeige. */
    {
        char url[320];
        snprintf(url, sizeof(url), "%s/api/status", base);
        MinionHttp reply;
        char status_error[224] = "";
        if (minion_http(url, token, 0, 10, &reply, status_error, sizeof(status_error)))
        {
            if (reply.status == 200 && reply.body)
            {
                char title[16] = "";
                uint32_t app_id = 0;
                char status_version[96] = "";
                if (minion_parse_status(reply.body, title, sizeof(title), &app_id,
                                        status_version, sizeof(status_version)))
                {
                    if (title[0])
                        set_running(title, app_id);
                    else
                        clear_running();
                    if (status_version[0])
                        rp_copy(version_, sizeof(version_), status_version);
                }
            }
            free(reply.body);
        }
    }

    game_count_ = 0;
    int offset = 0;
    int pages_read = 0;

    for (int page = 0; page < 8 && game_count_ < RP_MINION_GAMES_MAX; page++)
    {
        char url[320];
        char body[96];
        snprintf(url, sizeof(url), "%s/api/apps/db", base);
        snprintf(body, sizeof(body), "{\"offset\":%d,\"limit\":500}", offset);

        MinionHttp reply;
        if (!minion_http(url, token, body, 15, &reply, error, sizeof(error)))
        {
            set_error_text(error);
            return false;
        }
        if (reply.status != 200 || !reply.body)
        {
            minion_http_error(&reply, "SPIELE", error, sizeof(error));
            free(reply.body);
            set_error_text(error);
            return false;
        }

        int next = 0;
        error[0] = 0;
        int page_state = minion_parse_db_page(reply.body, games_, &game_count_,
                                              RP_MINION_GAMES_MAX, &next,
                                              error, sizeof(error));
        free(reply.body);

        if (page_state < 0)
        {
            set_error_text(error[0] ? error : "PLAY TOGETHER SPIELE-ANTWORT IST UNGUELTIG");
            return false;
        }
        pages_read++;

        if (page_state == 0 || game_count_ >= RP_MINION_GAMES_MAX)
            break;
        if (next > offset)
            offset = next;
        else
            offset += 500;
    }

    if (pages_read == 0)
    {
        set_error_text("PLAY TOGETHER HAT KEINE SPIELE-DATEN GELIEFERT");
        return false;
    }

    if (game_count_ > 1)
        qsort(games_, (size_t)game_count_, sizeof(RpMinionGame), minion_game_compare);

    listed_ = true;
    rp_log_write("minion", "spiele: %d titel auf %s", game_count_, host_);
    return true;
}

bool RpMinion::run_launch()
{
    char base[256];
    minion_base(host_, base, sizeof(base));

    char token[160] = "";
    char error[224] = "";
    if (!minion_fetch_token(base, token, sizeof(token), 0, 0, error, sizeof(error)))
    {
        set_error_text(error);
        return false;
    }

    char url[320];
    char body[64];
    snprintf(url, sizeof(url), "%s/api/apps/launch", base);
    snprintf(body, sizeof(body), "{\"title_id\":\"%s\"}", launch_title_);

    MinionHttp reply;
    if (!minion_http(url, token, body, 30, &reply, error, sizeof(error)))
    {
        set_error_text(error);
        return false;
    }

    bool ok = false;
    if (reply.status == 200)
    {
        set_running(launch_title_, launched_app_id_);
        rp_log_write("minion", "spiel gestartet: %s auf %s", launch_title_, host_);
        ok = true;
    }
    else
    {
        minion_http_error(&reply, "START", error, sizeof(error));
        set_error_text(error);
    }
    free(reply.body);
    return ok;
}

bool RpMinion::run_close()
{
    char base[256];
    minion_base(host_, base, sizeof(base));

    char token[160] = "";
    char error[224] = "";
    if (!minion_fetch_token(base, token, sizeof(token), 0, 0, error, sizeof(error)))
    {
        set_error_text(error);
        return false;
    }

    char url[320];
    char body[64];
    snprintf(url, sizeof(url), "%s/api/app/close", base);
    snprintf(body, sizeof(body), "{\"app_id\":%lu}", (unsigned long)close_app_id_);

    MinionHttp reply;
    if (!minion_http(url, token, body, 30, &reply, error, sizeof(error)))
    {
        set_error_text(error);
        return false;
    }

    bool ok = false;
    if (reply.status == 200)
    {
        clear_running();
        rp_log_write("minion", "spiel geschlossen: app_id %lu auf %s",
                     (unsigned long)close_app_id_, host_);
        ok = true;
    }
    else
    {
        minion_http_error(&reply, "SCHLIESSEN", error, sizeof(error));
        set_error_text(error);
    }
    free(reply.body);
    return ok;
}
