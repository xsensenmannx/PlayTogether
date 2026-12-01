#pragma once

#include "app.h"

/* Hostliste und Einstellungen liegen als einfache Textdateien unter
 * /data/ps4remoteplay. Kein JSON, keine externe Bibliothek: die Dateien
 * bleiben mit FTP oder einem Dateimanager lesbar und reparierbar. */
class RpStorage
{
public:
    std::vector<RpHost> hosts;
    RpSettings settings;

    RpStorage();

    void load();
    bool save_hosts();
    bool save_settings();

    RpHost *find(const char *address);
    RpHost *find_by_name(const char *name);
    void add_or_update(const RpHost &host);
    void remove_at(int index);

private:
    void load_hosts();
    void load_settings();
};
