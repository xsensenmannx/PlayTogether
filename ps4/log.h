#pragma once

#include <stddef.h>

/* Zentrale Logdatei unter /data/ps4remoteplay/rp.log.
 *
 * Jede Zeile geht zusaetzlich an sceKernelDebugOutText. Vor dem Schreiben
 * werden bekannte Tokens und tokenartige Zeichenketten redigiert. Die Datei
 * wird bei rp_log_init() neu angelegt; sie ist fuer einen Testlauf gedacht.
 */
void rp_log_init();
void rp_log_close();
void rp_log_write(const char *tag, const char *format, ...);

/* Access-/Refresh-Token registrieren, damit sie in keiner Logzeile landen. */
void rp_log_add_secret(const char *secret);
