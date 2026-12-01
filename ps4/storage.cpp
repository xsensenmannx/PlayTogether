#include "storage.h"

#include <sys/stat.h>
#include <unistd.h>

static uint32_t rp_crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; i++)
    {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
    }
    return ~crc;
}

/* Version 1 (nur LAN): Adresse, Registrierdaten, MAC. */
static uint32_t rp_host_checksum_v1(const RpHost &host)
{
    uint8_t buffer[128];
    size_t used = 0;
    memcpy(buffer + used, host.address, strlen(host.address));
    used += strlen(host.address);
    memcpy(buffer + used, host.regist_key, sizeof(host.regist_key));
    used += sizeof(host.regist_key);
    memcpy(buffer + used, host.morning, sizeof(host.morning));
    used += sizeof(host.morning);
    memcpy(buffer + used, host.server_mac, sizeof(host.server_mac));
    used += sizeof(host.server_mac);
    return rp_crc32(buffer, used);
}

/* Version 2: zusaetzlich PSN-Flag und Console-UID. */
static uint32_t rp_host_checksum_v2(const RpHost &host)
{
    uint8_t buffer[256];
    size_t used = 0;
    memcpy(buffer + used, host.address, strlen(host.address));
    used += strlen(host.address);
    memcpy(buffer + used, host.regist_key, sizeof(host.regist_key));
    used += sizeof(host.regist_key);
    memcpy(buffer + used, host.morning, sizeof(host.morning));
    used += sizeof(host.morning);
    memcpy(buffer + used, host.server_mac, sizeof(host.server_mac));
    used += sizeof(host.server_mac);
    buffer[used++] = host.remote ? 1 : 0;
    size_t duid_length = strlen(host.duid);
    if (duid_length > RP_PSN_DUID_MAX - 1)
        duid_length = RP_PSN_DUID_MAX - 1;
    buffer[used++] = (uint8_t)duid_length;
    memcpy(buffer + used, host.duid, duid_length);
    used += duid_length;
    return rp_crc32(buffer, used);
}

RpStorage::RpStorage()
{
    memset(&settings, 0, sizeof(settings));
    settings.width = 1280;
    settings.height = 720;
    settings.fps = 60;
    settings.bitrate_mbps = 20;
    settings.volume = 80;
    settings.account_id_b64[0] = 0;
    rp_copy(settings.join_address, sizeof(settings.join_address), "");
    rp_copy(settings.join_name, sizeof(settings.join_name), "PS4");
    rp_copy(settings.join_code, sizeof(settings.join_code), "");
}

void RpStorage::load()
{
    mkdir(RP_DATA_DIR, 0777);
    load_settings();
    load_hosts();
}

void RpStorage::load_settings()
{
    FILE *file = fopen(RP_SETTINGS_FILE, "r");
    if (!file)
        return;

    char line[256];
    while (fgets(line, sizeof(line), file))
    {
        char *newline = strchr(line, '\n');
        if (newline) *newline = 0;
        /* Windows-FTP/Editor speichert die Datei oft mit CRLF. */
        size_t line_len = strlen(line);
        if (line_len > 0 && line[line_len - 1] == '\r')
            line[line_len - 1] = 0;
        char *equals = strchr(line, '=');
        if (!equals)
            continue;
        *equals = 0;
        const char *key = line;
        const char *value = equals + 1;

        if (strcmp(key, "width") == 0)
            settings.width = atoi(value) == 1920 ? 1920 : 1280;
        else if (strcmp(key, "height") == 0)
            settings.height = atoi(value) == 1080 ? 1080 : 720;
        else if (strcmp(key, "fps") == 0)
            settings.fps = atoi(value) == 30 ? 30 : 60;
        else if (strcmp(key, "bitrate_mbps") == 0)
        {
            int bitrate = atoi(value);
            if (bitrate >= 5 && bitrate <= 50)
                settings.bitrate_mbps = bitrate;
        }
        else if (strcmp(key, "volume") == 0)
        {
            int volume = atoi(value);
            if (volume >= 0 && volume <= 100)
                settings.volume = volume;
        }
        else if (strcmp(key, "account_id_b64") == 0)
            rp_copy(settings.account_id_b64, sizeof(settings.account_id_b64), value);
        else if (strcmp(key, "join_address") == 0)
            rp_copy(settings.join_address, sizeof(settings.join_address), value);
        else if (strcmp(key, "join_name") == 0)
            rp_copy(settings.join_name, sizeof(settings.join_name), value);
        else if (strcmp(key, "join_code") == 0)
            rp_copy(settings.join_code, sizeof(settings.join_code), value);
    }
    fclose(file);
}

bool RpStorage::save_settings()
{
    mkdir(RP_DATA_DIR, 0777);
    FILE *file = fopen(RP_SETTINGS_FILE, "w");
    if (!file)
        return false;
    fprintf(file, "width=%d\n", settings.width);
    fprintf(file, "height=%d\n", settings.height);
    fprintf(file, "fps=%d\n", settings.fps);
    fprintf(file, "bitrate_mbps=%d\n", settings.bitrate_mbps);
    fprintf(file, "volume=%d\n", settings.volume);
    fprintf(file, "account_id_b64=%s\n", settings.account_id_b64);
    fprintf(file, "join_address=%s\n", settings.join_address);
    fprintf(file, "join_name=%s\n", settings.join_name);
    fprintf(file, "join_code=%s\n", settings.join_code);
    fclose(file);
    chmod(RP_SETTINGS_FILE, 0600);
    return true;
}

void RpStorage::load_hosts()
{
    hosts.clear();
    FILE *file = fopen(RP_HOSTS_FILE, "r");
    if (!file)
        return;

    char line[512];
    while (fgets(line, sizeof(line), file) && hosts.size() < RP_MAX_HOSTS)
    {
        char *newline = strchr(line, '\n');
        if (newline) *newline = 0;
        /* Windows-FTP/Editor speichert die Datei oft mit CRLF. */
        size_t line_len = strlen(line);
        if (line_len > 0 && line[line_len - 1] == '\r')
            line[line_len - 1] = 0;
        if (line[0] == '#' || line[0] == 0)
            continue;

        char *fields[8] = { line, 0, 0, 0, 0, 0, 0, 0 };
        int count = 1;
        for (char *cursor = line; *cursor && count < 8; cursor++)
        {
            if (*cursor == '|')
            {
                *cursor = 0;
                fields[count++] = cursor + 1;
            }
        }
        if (count != 6 && count != 8)
            continue;

        RpHost host;
        memset(&host, 0, sizeof(host));
        rp_copy(host.name, sizeof(host.name), fields[0]);
        rp_copy(host.address, sizeof(host.address), fields[1]);
        if (!rp_parse_hex(fields[2], host.regist_key, sizeof(host.regist_key)))
            continue;
        if (!rp_parse_hex(fields[3], host.morning, sizeof(host.morning)))
            continue;
        if (!rp_parse_hex(fields[4], host.server_mac, sizeof(host.server_mac)))
            memset(host.server_mac, 0, sizeof(host.server_mac));

        uint32_t checksum = 0;
        const char *checksum_text = 0;
        if (count == 6)
        {
            /* Alte LAN-Hostdatei: PSN-Felder bleiben leer. */
            checksum = rp_host_checksum_v1(host);
            checksum_text = fields[5];
        }
        else
        {
            host.remote = atoi(fields[5]) != 0;
            rp_copy(host.duid, sizeof(host.duid), fields[6]);
            checksum = rp_host_checksum_v2(host);
            checksum_text = fields[7];
        }

        char expected[16];
        snprintf(expected, sizeof(expected), "%08x", checksum);
        if (strcmp(expected, checksum_text) != 0)
            continue;

        host.valid = true;
        hosts.push_back(host);
    }
    fclose(file);
}

bool RpStorage::save_hosts()
{
    mkdir(RP_DATA_DIR, 0777);
    FILE *file = fopen(RP_HOSTS_FILE, "w");
    if (!file)
        return false;
    fprintf(file, "# Play Together Hosts\n");
    fprintf(file, "# name|adresse|regist_key|morning|mac|remote|duid|crc32\n");
    for (size_t index = 0; index < hosts.size(); index++)
    {
        const RpHost &host = hosts[index];
        char key_hex[40];
        char morning_hex[40];
        char mac_hex[20];
        key_hex[0] = morning_hex[0] = mac_hex[0] = 0;
        rp_append_hex(key_hex, sizeof(key_hex), host.regist_key, sizeof(host.regist_key));
        rp_append_hex(morning_hex, sizeof(morning_hex), host.morning, sizeof(host.morning));
        rp_append_hex(mac_hex, sizeof(mac_hex), host.server_mac, sizeof(host.server_mac));
        uint32_t checksum = rp_host_checksum_v2(host);
        fprintf(file, "%s|%s|%s|%s|%s|%d|%s|%08x\n",
                host.name, host.address, key_hex, morning_hex, mac_hex,
                host.remote ? 1 : 0, host.duid, checksum);
    }
    fclose(file);
    chmod(RP_HOSTS_FILE, 0600);
    return true;
}

RpHost *RpStorage::find(const char *address)
{
    for (size_t index = 0; index < hosts.size(); index++)
    {
        if (strcmp(hosts[index].address, address) == 0)
            return &hosts[index];
    }
    return 0;
}

RpHost *RpStorage::find_by_name(const char *name)
{
    for (size_t index = 0; index < hosts.size(); index++)
    {
        if (strcmp(hosts[index].name, name) == 0)
            return &hosts[index];
    }
    return 0;
}

void RpStorage::add_or_update(const RpHost &host)
{
    RpHost *existing = host.remote ? find_by_name(host.name) : find(host.address);
    if (existing)
    {
        *existing = host;
        existing->valid = true;
        return;
    }
    if (hosts.size() >= RP_MAX_HOSTS)
        hosts.erase(hosts.begin());
    hosts.push_back(host);
    hosts.back().valid = true;
}

void RpStorage::remove_at(int index)
{
    if (index < 0 || index >= (int)hosts.size())
        return;
    hosts.erase(hosts.begin() + index);
}
