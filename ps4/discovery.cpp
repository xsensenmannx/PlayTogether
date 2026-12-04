#include "discovery.h"
#include "app.h"
#include "log.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>

#include <json-c/json.h>

#define DISCOVERY_PORT 19261
#define DISCOVERY_SCAN_MS 3000
#define DISCOVERY_PROBE_GAP_MS 500
/* Nach der ersten Suche bleibt die Liste aktuell: alle fuenf Sekunden eine
 * Probe, und Hosts, die 20 s nicht mehr antworten, verschwinden wieder. */
#define DISCOVERY_IDLE_PROBE_MS 5000
#define DISCOVERY_STALE_MS 20000
#define DISCOVERY_MAX_HOSTS 16
#define DISCOVERY_PROBE_SIZE 512

static const char DISCOVERY_PROBE[] = "PS5UPLOAD_PLAY_DISCOVER v1";

static uint32_t discovery_utf8(const unsigned char **cursor)
{
    unsigned char lead = **cursor;
    if (lead < 0x80)
    {
        (*cursor)++;
        return lead;
    }

    int extra = 0;
    uint32_t code = 0;
    if ((lead & 0xe0) == 0xc0)
    {
        extra = 1;
        code = lead & 0x1f;
    }
    else if ((lead & 0xf0) == 0xe0)
    {
        extra = 2;
        code = lead & 0x0f;
    }
    else if ((lead & 0xf8) == 0xf0)
    {
        extra = 3;
        code = lead & 0x07;
    }
    else
    {
        (*cursor)++;
        return 0xfffd;
    }

    for (int index = 1; index <= extra; index++)
    {
        unsigned char next = (*cursor)[index];
        if (!next)
        {
            *cursor += index;
            return 0xfffd;
        }
        if ((next & 0xc0) != 0x80)
        {
            (*cursor)++;
            return 0xfffd;
        }
        code = (code << 6) | (next & 0x3f);
    }
    *cursor += extra + 1;
    return code;
}

/* Der PS4-Zeichensatz ist ASCII. Umlaute und die wichtigsten latinischen
 * Buchstaben werden lesbar ersetzt, alles andere als Fragezeichen. */
static const char *discovery_latin(uint32_t code)
{
    switch (code)
    {
    case 0x00c0: case 0x00c1: case 0x00c2: case 0x00c3: case 0x00c5: return "A";
    case 0x00e0: case 0x00e1: case 0x00e2: case 0x00e3: case 0x00e5: return "a";
    case 0x00c4: return "Ae";
    case 0x00e4: return "ae";
    case 0x00c6: return "AE";
    case 0x00e6: return "ae";
    case 0x00c7: return "C";
    case 0x00e7: return "c";
    case 0x00c8: case 0x00c9: case 0x00ca: case 0x00cb: return "E";
    case 0x00e8: case 0x00e9: case 0x00ea: case 0x00eb: return "e";
    case 0x00cc: case 0x00cd: case 0x00ce: case 0x00cf: return "I";
    case 0x00ec: case 0x00ed: case 0x00ee: case 0x00ef: return "i";
    case 0x00d0: return "D";
    case 0x00f0: return "d";
    case 0x00d1: return "N";
    case 0x00f1: return "n";
    case 0x00d2: case 0x00d3: case 0x00d4: case 0x00d5: case 0x00d8: return "O";
    case 0x00f2: case 0x00f3: case 0x00f4: case 0x00f5: case 0x00f8: return "o";
    case 0x00d6: return "Oe";
    case 0x00f6: return "oe";
    case 0x00d9: case 0x00da: case 0x00db: return "U";
    case 0x00f9: case 0x00fa: case 0x00fb: return "u";
    case 0x00dc: return "Ue";
    case 0x00fc: return "ue";
    case 0x00dd: return "Y";
    case 0x00fd: case 0x00ff: return "y";
    case 0x00de: return "TH";
    case 0x00fe: return "th";
    case 0x00df: return "ss";
    case 0x2013: case 0x2014: return "-";
    case 0x2018: case 0x2019: return "'";
    case 0x201c: case 0x201d: return "\"";
    case 0x2026: return "...";
    case 0x20ac: return "EUR";
    default: return "?";
    }
}

static void discovery_copy(char *dst, size_t capacity, const char *src)
{
    if (!capacity)
        return;
    size_t used = 0;
    const unsigned char *cursor = (const unsigned char *)(src ? src : "");
    while (*cursor && used + 1 < capacity)
    {
        uint32_t code = discovery_utf8(&cursor);
        if (code < 0x20 || code == 0x7f)
            code = ' ';
        if (code >= 0x20 && code < 0x7f)
        {
            dst[used++] = (char)code;
            continue;
        }
        const char *replacement = discovery_latin(code);
        for (const char *letter = replacement; *letter && used + 1 < capacity; letter++)
            dst[used++] = *letter;
    }
    dst[used] = 0;
}

static bool discovery_json_string(json_object *object, const char *key,
                                  char *out, size_t capacity)
{
    json_object *value = 0;
    if (!json_object_object_get_ex(object, key, &value) || !value)
        return false;
    if (json_object_get_type(value) != json_type_string)
        return false;
    discovery_copy(out, capacity, json_object_get_string(value));
    return true;
}

static int discovery_json_int(json_object *object, const char *key, int fallback)
{
    json_object *value = 0;
    if (!json_object_object_get_ex(object, key, &value) || !value)
        return fallback;
    if (json_object_get_type(value) == json_type_int)
        return json_object_get_int(value);
    if (json_object_get_type(value) == json_type_string)
        return atoi(json_object_get_string(value));
    return fallback;
}

static bool discovery_json_bool(json_object *object, const char *key)
{
    json_object *value = 0;
    if (!json_object_object_get_ex(object, key, &value) || !value)
        return false;
    if (json_object_get_type(value) == json_type_boolean)
        return json_object_get_boolean(value) != 0;
    if (json_object_get_type(value) == json_type_int)
        return json_object_get_int(value) != 0;
    return false;
}

static bool discovery_parse(const char *text, const sockaddr_in &from,
                            RpDiscoveryHost *found)
{
    json_object *root = json_tokener_parse(text);
    if (!root || json_object_get_type(root) != json_type_object)
    {
        if (root)
            json_object_put(root);
        return false;
    }

    int port = discovery_json_int(root, "port", 19113);
    if (port < 1 || port > 65535)
    {
        json_object_put(root);
        return false;
    }

    memset(found, 0, sizeof(*found));
    found->port = port;
    discovery_json_string(root, "name", found->name, sizeof(found->name));
    if (!found->name[0])
        discovery_copy(found->name, sizeof(found->name), "PLAY TOGETHER HOST");
    discovery_json_string(root, "version", found->version, sizeof(found->version));
    discovery_json_string(root, "id", found->id, sizeof(found->id));
    found->together = discovery_json_int(root, "together", 0);
    if (found->together < 0)
        found->together = 0;
    if (found->together > 99)
        found->together = 99;

    json_object *you = 0;
    if (json_object_object_get_ex(root, "you", &you) && you &&
        json_object_get_type(you) == json_type_object)
    {
        found->you_known = discovery_json_bool(you, "known");
        found->you_streaming = discovery_json_bool(you, "streaming");
        found->you_paired = discovery_json_bool(you, "paired");
        discovery_json_string(you, "name", found->you_name, sizeof(found->you_name));
    }

    char ip[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, (void *)&from.sin_addr, ip, sizeof(ip)))
    {
        json_object_put(root);
        return false;
    }
    snprintf(found->address, sizeof(found->address), "%s:%d", ip, port);
    json_object_put(root);
    return true;
}

RpDiscovery::RpDiscovery()
    : fd(-1), hint_ip(0), started_ms(0), last_probe_ms(0), last_poll_ms(0),
      host_count(0), announced(false)
{
    error_text[0] = 0;
    memset(hosts, 0, sizeof(hosts));
}

void RpDiscovery::close_socket()
{
    if (fd >= 0)
    {
        close(fd);
        fd = -1;
    }
}

bool RpDiscovery::start()
{
    stop();
    host_count = 0;
    announced = false;
    memset(hosts, 0, sizeof(hosts));
    error_text[0] = 0;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
    {
        snprintf(error_text, sizeof(error_text),
                 "Die Netzwerksuche konnte keinen Socket oeffnen.");
        rp_log_write("join E", "discovery: socket: %s", strerror(errno));
        return false;
    }

    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof(one));

    sockaddr_in local;
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = 0;
    if (bind(fd, (const sockaddr *)&local, sizeof(local)) < 0)
    {
        snprintf(error_text, sizeof(error_text),
                 "Die Netzwerksuche konnte sich nicht verbinden.");
        rp_log_write("join E", "discovery: bind: %s", strerror(errno));
        close_socket();
        return false;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    uint32_t now = rp_now_ms();
    started_ms = now;
    last_probe_ms = now;
    last_poll_ms = now;
    send_probe(now);
    rp_log_write("join", "discovery: Suche auf UDP %d", DISCOVERY_PORT);
    return true;
}

void RpDiscovery::refresh()
{
    if (fd < 0)
    {
        start();
        return;
    }
    host_count = 0;
    announced = false;
    memset(hosts, 0, sizeof(hosts));
    uint32_t now = rp_now_ms();
    started_ms = now;
    last_probe_ms = now;
    send_probe(now);
}

void RpDiscovery::stop()
{
    close_socket();
    announced = false;
}

void RpDiscovery::set_hint(const char *address)
{
    hint_ip = 0;
    if (!address || !address[0])
        return;

    const char *text = address;
    const char *scheme = strstr(text, "://");
    if (scheme)
        text = scheme + 3;

    char host[64];
    size_t used = 0;
    for (const char *cursor = text;
         *cursor && *cursor != '/' && *cursor != '?' && *cursor != '#' &&
         used + 1 < sizeof(host);
         cursor++)
        host[used++] = *cursor;
    host[used] = 0;

    char *colon = strrchr(host, ':');
    if (colon && strchr(host, ':') == colon)
        *colon = 0;

    in_addr parsed;
    if (inet_pton(AF_INET, host, &parsed) == 1)
        hint_ip = parsed.s_addr;
}

bool RpDiscovery::scanning() const
{
    if (fd < 0)
        return false;
    return (uint32_t)(rp_now_ms() - started_ms) < DISCOVERY_SCAN_MS;
}

int RpDiscovery::open_count() const
{
    int open = 0;
    for (int index = 0; index < host_count; index++)
    {
        if (hosts[index].together > 0)
            open++;
    }
    return open;
}

const RpDiscoveryHost *RpDiscovery::host(int index) const
{
    if (index < 0 || index >= host_count)
        return 0;
    return &hosts[index];
}

void RpDiscovery::send_probe(uint32_t)
{
    if (fd < 0)
        return;

    unsigned char probe[DISCOVERY_PROBE_SIZE];
    memset(probe, ' ', sizeof(probe));
    memcpy(probe, DISCOVERY_PROBE, sizeof(DISCOVERY_PROBE) - 1);

    struct Sender
    {
        int fd;
        const unsigned char *probe;

        void to(uint32_t address) const
        {
            sockaddr_in target;
            memset(&target, 0, sizeof(target));
            target.sin_family = AF_INET;
            target.sin_port = htons(DISCOVERY_PORT);
            target.sin_addr.s_addr = address;
            sendto(fd, probe, DISCOVERY_PROBE_SIZE, 0,
                   (const sockaddr *)&target, sizeof(target));
        }
    } sender = { fd, probe };

    /* Die begrenzte Broadcast-Adresse und je Schnittstelle die eigene
     * Broadcast-Adresse: so klappt es auch in Netzen, die 255.255.255.255
     * nicht ueber alle Schnittstellen verteilen. */
    sender.to(htonl(INADDR_BROADCAST));

    ifaddrs *interfaces = 0;
    if (getifaddrs(&interfaces) == 0)
    {
        for (ifaddrs *entry = interfaces; entry; entry = entry->ifa_next)
        {
            if (!entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET ||
                !entry->ifa_netmask || (entry->ifa_flags & IFF_LOOPBACK))
                continue;
            uint32_t address =
                ((sockaddr_in *)entry->ifa_addr)->sin_addr.s_addr;
            uint32_t mask =
                ((sockaddr_in *)entry->ifa_netmask)->sin_addr.s_addr;
            if (mask == 0 || mask == 0xffffffffu)
                continue;
            sender.to(address | ~mask);
        }
        freeifaddrs(interfaces);
    }

    if (hint_ip)
        sender.to(hint_ip);
}

void RpDiscovery::receive_all(uint32_t now)
{
    if (fd < 0)
        return;

    for (;;)
    {
        char text[1600];
        sockaddr_in from;
        socklen_t from_size = sizeof(from);
        ssize_t size = recvfrom(fd, text, sizeof(text) - 1, 0,
                                (sockaddr *)&from, &from_size);
        if (size < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        if (size == 0)
            break;
        if (size > 1500)
            continue;
        if (from_size < (socklen_t)sizeof(from) ||
            from.sin_family != AF_INET ||
            ntohs(from.sin_port) != DISCOVERY_PORT)
            continue;
        text[size] = 0;

        RpDiscoveryHost found;
        if (!discovery_parse(text, from, &found))
            continue;
        add_host(found, now);
    }
}

void RpDiscovery::add_host(const RpDiscoveryHost &found, uint32_t now)
{
    int match = -1;
    for (int index = 0; index < host_count; index++)
    {
        bool same = false;
        if (found.id[0] && hosts[index].id[0])
            same = strcmp(hosts[index].id, found.id) == 0;
        else
            same = strcmp(hosts[index].address, found.address) == 0;
        if (same)
        {
            match = index;
            break;
        }
    }

    if (match < 0)
    {
        if (host_count >= DISCOVERY_MAX_HOSTS)
            return;
        match = host_count++;
        memset(&hosts[match], 0, sizeof(hosts[match]));
        rp_log_write("join", "discovery: %s (%s, %d Runde(n))",
                     found.name, found.address, found.together);
    }

    RpDiscoveryHost previous = hosts[match];
    hosts[match] = found;
    hosts[match].seen_ms = now;

    if (match >= 0 && previous.address[0] &&
        (previous.together != hosts[match].together ||
         previous.port != hosts[match].port))
    {
        rp_log_write("join", "discovery: %s jetzt %s (%d Runde(n))",
                     hosts[match].name, hosts[match].address,
                     hosts[match].together);
    }
}

void RpDiscovery::poll()
{
    if (fd < 0)
        return;

    uint32_t now = rp_now_ms();
    last_poll_ms = now;

    uint32_t age = (uint32_t)(now - started_ms);
    uint32_t gap = age < DISCOVERY_SCAN_MS ? DISCOVERY_PROBE_GAP_MS
                                            : DISCOVERY_IDLE_PROBE_MS;
    if ((uint32_t)(now - last_probe_ms) >= gap)
    {
        last_probe_ms = now;
        send_probe(now);
    }

    receive_all(now);

    /* Abgelaufene Antworten entfernen, damit ein beendeter Host nicht als
     * Geist in der Liste bleibt. Die Auswahl wird beim Zeichnen geklemmt. */
    for (int index = 0; index < host_count;)
    {
        if ((uint32_t)(now - hosts[index].seen_ms) <= DISCOVERY_STALE_MS)
        {
            index++;
            continue;
        }
        rp_log_write("join", "discovery: %s nicht mehr erreichbar", hosts[index].name);
        for (int next = index + 1; next < host_count; next++)
            hosts[next - 1] = hosts[next];
        host_count--;
        memset(&hosts[host_count], 0, sizeof(hosts[host_count]));
    }

    if (!announced && age >= DISCOVERY_SCAN_MS)
    {
        announced = true;
        rp_log_write("join", "discovery: %d Host(s) gefunden", host_count);
    }
}
