# PS4-/PS4-Pro-Client: PS5 über PSN / Internet

**Stand:** 19. November 2026  
**App:** `PS4RemotePlay-BREW00091.pkg` (nativer Client unter `ps4/`)  
**Status:** Der PSN-/Holepunch-Pfad ist gebaut und linkt; auf PS4/PS5-Hardware
mit echtem PSN-Token ist er **noch nicht getestet**. Der LAN-Pfad bleibt
unverändert nutzbar.

## Was neu ist

Die App kann einen bereits im LAN gepairten PS5-Host über das PlayStation
Network erreichen:

1. **PSN-Geräteliste** im Menü `PSN-GERAETE / INTERNET` (HTTPS, JSON).
2. **PSN-Markierung** eines Hosts: Die Console-UID (DUID) wird gespeichert.
3. **Holepunch-Session** über libchiaki:
   `upnp_discover` → `session_create` → Control-Offer →
   `session_start` → Control-Holepunch → `chiaki_session_init` →
   Stream.
4. **Automatische Token-Erneuerung**, wenn in der Token-Datei ein
   Refresh-Token steht.

Der Host bleibt derselbe Eintrag wie beim LAN-Pairing. Die Registrierungs-Keys
(`regist_key`, `morning`) werden für die PSN-Session weiterverwendet; deshalb
ist **einmal Pairing im LAN Pflicht**.

## Voraussetzungen

### PS5

- mit dem PSN-Konto angemeldet, aus dem Token und Account-ID stammen,
- **Einstellungen → System → Remote Play** aktiviert,
- für Start aus dem Restmodus: „Mit Internet verbunden bleiben“ aktiv,
- nicht bereits von einem anderen Remote-Play-Client belegt.

### PS4 / PS4 Pro

- Jailbreak (GoldHEN/HEN) und eine Firmware, auf der die OpenOrbis-PKG läuft,
- Internetzugang,
- die App `PS4RemotePlay-BREW00091.pkg`,
- ein DS4.

### PSN-Token

Die App führt **keinen PSN-Login** durch. Sie kann keinen Browser und keinen
Sony-Login-Dialog auf der PS4 anzeigen. Den Token erzeugt chiaki-ng auf
Linux/Android; danach wird er auf die PS4 kopiert.

Die Datei liegt unter:

```text
/data/ps4remoteplay/psn_token.txt
```

Format (zwei Zeilen, die zweite ist optional):

```text
<access_token>
<refresh_token>
```

- **Nur access_token:** funktioniert, bis der Token abläuft; danach neu
  kopieren.
- **access_token + refresh_token:** die App erneuert den access_token vor der
  PSN-Abfrage und vor dem Session-Start und schreibt beide neuen Tokens zurück.

Der Token braucht mindestens die Scopes, die chiaki-ng für Remote Play
verwendet (`psn:clientapp`, `referenceDataService:countryConfig.read`,
`pushNotification:webSocket.desktop.connect`,
`sessionManager:remotePlaySession.system.update`). Ein mit chiaki-ng erzeugter
Token erfüllt das.

Auf Linux/Desktop legt chiaki-ng die Werte über Qt in
`~/.config/Chiaki/Chiaki.conf` ab (Flatpak: unter
`~/.var/app/<chiaki-ng-id>/config/Chiaki/Chiaki.conf`). Dort stehen in der
Sektion `[settings]` die Schlüssel `psn_auth_token`, `psn_refresh_token` und
`psn_account_id`. Die ersten beiden Zeilen in `psn_token.txt` sind
dementsprechend:

```text
psn_auth_token
psn_refresh_token
```

`psn_account_id` ist die Account-ID für die App-Einstellungen. Auf Android
liegen die Werte in den App-Daten von chiaki-ng; ohne Root kommt man je nach
Version nicht direkt an die Datei. Dann den Token auf einem Desktop-chiaki-ng
erzeugen und übertragen.

**Token ist ein Zugangsgeheimnis.** Nicht in Logs, Screenshots oder Issues
posten. Die App legt die Datei mit Modus `0600` an und gibt sie nicht aus.
Refresh-Tokens rotieren: nicht gleichzeitig chiaki-ng und diese App mit
derselben Token-Datei betreiben, sonst kann eine Seite den Token der anderen
ungültig machen.

### PSN-Account-ID

In den Einstellungen der App:

```text
PSN-ACCOUNT-ID  = Base64-ID aus chiaki-ng
```

Das ist die Base64-Darstellung der 8-Byte-PSN-Account-ID (typisch 12 Zeichen),
nicht der Online-Name. Ohne sie kann die PSN-Registrierung nicht laufen.

## Sichtbare Vorprüfung

Beim Start eines PSN-Hosts erscheint vor dem Holepunch die Seite
`PSN-VORPRUEFUNG`. Sie prüft lokal und zeigt für jede Zeile `OK`, `FEHLT`
oder beim Refresh-Token `OPTIONAL`:

- **CA-BUNDLE** — `/data/ps4remoteplay/cacert.pem` vorhanden und lesbar.
- **ACCESS-TOKEN** — `/data/ps4remoteplay/psn_token.txt` enthält einen Token.
- **REFRESH-TOKEN** — vorhanden oder optional; ohne ihn läuft der
  Access-Token ab und muss manuell ersetzt werden.
- **BASE64-ACCOUNT-ID** — die Einstellung dekodiert zu genau 8 Bytes.
- **PS5-DUID** — der markierte Host hat eine gültige, nicht leere 32-Byte-ID.

`X` startet nur, wenn CA, Access-Token, Account-ID und DUID `OK` sind.
`DREIECK` prüft erneut, `O` geht zurück. Die Vorprüfung ersetzt keinen
Online-Test: Token-Ablauf und PSN-Erreichbarkeit werden erst beim
Verbindungsaufbau geprüft.

## LAN-Fallback

Scheitert der PSN-Holepunch beim Start, prüft die App, ob für den Host noch
eine LAN-Adresse aus dem Pairing gespeichert ist. Wenn ja, erscheint die
Seite `LAN-FALLBACK`:

- sie nennt den PSN-Fehler und die verwendete LAN-Adresse,
- nach **2 Sekunden** startet sie den Stream automatisch über LAN,
- `X` startet sofort, `O` bricht ab und kehrt zur Hostliste zurück.

Der PSN-Eintrag bleibt unverändert; der Fallback ändert nur den Transport für
diesen einen Startversuch. Fehlt die LAN-Adresse, erscheint statt des
Fallbacks eine Meldung. Scheitert auch der LAN-Start, wird der LAN-Fehler
zusammen mit dem PSN-Fehler angezeigt.

## Bedienung

1. PS5 einschalten bzw. in den Restmodus versetzen.
2. PS4-App starten.
3. PS5 **einmal im LAN pairen** (Host hinzufügen, IP + 8-stellige PIN).
4. `OPTIONEN` → `EINSTELLUNGEN`:
   - PSN-Account-ID eintragen,
   - Token-Datei per FTP nach `/data/ps4remoteplay/psn_token.txt` kopieren,
   - `PSN-TOKEN` zeigt `VORHANDEN`.
5. In der Hostliste `PSN-GERAETE / INTERNET` wählen.
6. Die PS5 aus der Liste wählen und mit `X` markieren.
7. Zurück zur Hostliste; der Host zeigt jetzt `PSN` statt `LAN`.
8. `X` öffnet die `PSN-VORPRUEFUNG`.
9. Wenn alle Pflichtzeilen `OK` sind, mit `X` die PSN/Holepunch-Verbindung
   starten.
10. Scheitert der Holepunch, erscheint `LAN-FALLBACK`; nach zwei Sekunden
    startet der Stream über die gespeicherte LAN-Adresse. `X` startet sofort,
    `O` bricht ab.

Beim ersten Start kann die PS5 aus dem Restmodus geweckt werden. Der
Holepunch-Aufbau kann 10–40 Sekunden dauern; die App zeigt die einzelnen
Phasen im Stream-Bildschirm.

## Nat / Netzwerk

Holepunch funktioniert am besten, wenn mindestens eine Seite eine öffentlich
erreichbare UDP-Portzuordnung bekommt:

- UPnP auf dem Router: wird versucht, ist aber optional,
- STUN und Port-Guessing sind aktiv,
- symmetrisches NAT / CGNAT auf beiden Seiten kann fehlschlagen,
- die PS4-App öffnet UDP-Ports lokal; eine feste Portweiterleitung ist nicht
  erforderlich.

Die App nutzt kein manuelles Portforwarding als Hauptweg. Wenn der
Holepunch trotz aktivem PSN-Token scheitert, startet der sichtbare
LAN-Fallback automatisch über die gespeicherte LAN-Adresse; der PSN-Eintrag
bleibt für den nächsten Versuch erhalten.

## Was noch nicht geht

Der PS4-Client ist ein Streaming-Client. **Spiel-Konvertierung, Uploads,
Dateibrowser und Gäste-Einladungen (Play Together) gehören nicht zu diesem
Umfang**; sie bleiben im Play Together Host auf PC und Handy.

- **Kein PSN-Login in der App.** Token/Refresh-Token müssen von chiaki-ng
  kommen.
- **Kein automatisches LAN-Pairing über PSN.** Die Registrierungs-Keys fehlen
  ohne vorheriges LAN-Pairing.
- **Kein HEVC/HDR, kein DualSense-Haptik/adaptive Trigger, kein Mikrofon.**
  Der Stream ist H.264 + Opus wie im LAN-Pfad.
- **Keine Garantie für 1080p60 über Internet.** Die PS4-Pro-CPU und die
  Fernverbindung begrenzen Bitrate und Latenz; 720p60 ist der sichere Start.
- **Nicht auf Hardware verifiziert.** Decoder, Audio, Holepunch und
  PSN-Firmwareverhalten sind ohne PS4/PS5 und ohne echten Token nicht
  testbar.

## Build

```bash
python ps4/tools/build.py check
python ps4/tools/build.py build
python ps4/tools/build.py verify ps4/dist/PS4RemotePlay-BREW00091.pkg
```

Oder über das Repository-Makefile:

```bash
make ps4-check
make ps4-build
```

Die Toolchain und die vorübersetzten Abhängigkeiten liegen bewusst nicht im
Repository. Pfade und Voraussetzungen stehen in
[`README.md`](README.md#building).

Der Build linkt zusätzlich:

- curl 8.11.1 (mbedTLS, statische libcurl mit WebSocket-API),
- json-c,
- `holepunch.c` aus chiaki-ng mit `-D__ANDROID__=1` (libevent-freier
  Select-Pfad),
- `aia_stub.c` (AIA-Kettenreparatur deaktiviert; normale CA-Prüfung bleibt),
- `cacert.pem` im PKG unter `sce_sys/cacert.pem`; die App kopiert es beim
  Start nach `/data/ps4remoteplay/cacert.pem`.

Wichtig für Nachbauer: libcurl liest `CURL_CA_BUNDLE` **nicht** als
Laufzeit-Umgebungsvariable (das macht nur das curl-Kommandozeilenprogramm).
Die statische libcurl wurde deshalb mit
`-DCURL_CA_BUNDLE=/data/ps4remoteplay/cacert.pem` gebaut; der Pfad ist als
Default-CAINFO einkompiliert. Bei einem Neuaufbau von curl muss dieser
CMake-Parameter gesetzt und `HAVE_STROPTS_H` in der generierten
`lib/curl_config.h` deaktiviert werden (OpenOrbis-`stropts.h` kollidiert mit
dem FreeBSD-Header).

UPnP ist für den PS4-Build gestubbt. Das ist beabsichtigt: STUN und
Port-Guessing bleiben aktiv, miniupnpc wird nicht benötigt.

## Fehlerbilder

| Anzeige | Ursache / Prüfung |
|---|---|
| `PSN-VORPRUEFUNG` / `FEHLT` | Die markierte Zeile prüfen: CA-Pfad, Token-Datei, Account-ID oder PSN-Markierung. |
| `PSN-TOKEN FEHLT` | Datei fehlt/leer; Pfad und FTP-Rechte prüfen. |
| `PSN-Abfrage fehlgeschlagen` | Token abgelaufen, falsches Konto, kein Internet, CA-Bundle fehlt oder PS4-Systemzeit falsch. Kernel-Log `[psn E]` ansehen. |
| `PSN-Account-ID fehlt` | Einstellungen → PSN-ACCOUNT-ID. |
| `PS5 NICHT IM LAN GEPAIRT` | Der PSN-Gerätename passt zu keinem Host; zuerst im LAN pairen. |
| `PSN-Kontroll-Holepunch` | NAT/STUN/Port-Guessing; der LAN-Fallback wird angeboten. |
| `PSN-Registrierung fehlgeschlagen` | Account-ID/Token passen nicht zur PS5 oder Remote Play ist aus. |
| `PSN-VERBINDUNG FEHLGESCHLAGEN` | Meldung im Klartext; Token, Account-ID, Internet und PS5-Status prüfen. |
| `LAN-FALLBACK` | PSN-Start fehlgeschlagen; die gespeicherte LAN-Adresse wird verwendet. |
| `LAN-FALLBACK FEHLGESCHLAGEN` | Auch die LAN-Verbindung ist gescheitert; PS5, LAN und Remote Play prüfen. |

## Sicherheit und Dateien

- `/data/ps4remoteplay/psn_token.txt` — Zugangs-/Refresh-Token, Modus `0600`.
- `/data/ps4remoteplay/hosts.txt` — Registrierungs-Keys und DUID, Modus `0600`.
- `/data/ps4remoteplay/settings.ini` — Account-ID (Base64), Video/Audio.
- Logs: `/data/ps4remoteplay/rp.log` (bei jedem Start neu; `[app]`,
  `[pair]`, `[psn]`, `[chiaki]`, inklusive Fehlertexten) und zusätzlich
  `sceKernelDebugOutText`. Tokens werden vor dem Schreiben redigiert.

Die AGPL-3.0-Pflichten von libchiaki/chiaki-ng bleiben bestehen: Wer die App
weitergibt, muss den korrespondierenden Quellcode anbieten.
