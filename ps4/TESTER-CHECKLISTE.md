# Tester-Checkliste — Play Together (BREW00091)

Prüft die sechs Abnahmepunkte aus [README.md](README.md#acceptance-checks) auf echter Hardware.

Getestet werden drei Wege: **Play Together** (Gast an einer Runde auf
Play Together), **Remote Play** (PS5 direkt) und die **Spielebibliothek**
(Spiele der PS5 starten/schließen). Alle brauchen eine Jailbreak-PS4 mit
installiertem `PlayTogether-BREW00091.pkg`.

**Build:** ____________________  **SHA-256:** ____________________  **Datum:** __________

## Vor dem Test

- PS4 mit Jailbreak/HEN; PKG installiert; App startet.
- PS5 eingeschaltet, im selben PSN-Konto, **Einstellungen → System → Remote Play** aktiv, nicht von einem anderen Remote-Play-Client belegt.
- Für die **Spielebibliothek**: Play Together Host auf der PS5 gestartet und
  **LAN-Zugriff** im Play Together Host aktiviert; PS5 einmal für LAN gepaart.
- DS4 mit der PS4 verbunden.
- PSN-Account-ID (Base64 aus chiaki-ng) in `EINSTELLUNGEN` eintragen. **Sie wird auch für das LAN-Pairing gebraucht.**
- Für PSN: `psn_token.txt` nach `/data/ps4remoteplay/psn_token.txt` (Zeile 1 Access-Token, Zeile 2 optional Refresh-Token).
- Standards: **1920x1080, 60 FPS**, 20 MBit/s, Lautstärke 80. Zusätzlich einmal
  1280x720/60 als Rückfall prüfen. Abweichungen notieren.
- **Der Tester nutzt seinen eigenen Token.** Keinen Token vom Entwickler anfordern oder weitergeben.

### Logdatei

Die App schreibt `/data/ps4remoteplay/rp.log` bei jedem Start neu. Nach dem Fehlversuch per FTP kopieren und **nur diese Datei** schicken. Sie enthält `[app]`, `[join]`, `[minion]`, `[pair]`, `[psn]` und `[chiaki]`-Zeilen inklusive der Bildschirm-Fehlertexte; Tokens werden vor dem Schreiben redigiert.

Nach einem Absturz die Datei kopieren, **bevor** die App neu gestartet wird. Nur wenn keine `rp.log` existiert, zusätzlich den GoldHEN-Klog (Port 3232) mitschneiden:

```bash
# netcat; unter Windows z. B. PuTTY (Telnet), Port 3232
nc <PS4-IP> 3232 > ps4-klog.txt
```

Nur ein Klog-Client gleichzeitig.

### Nicht weitergeben

- Access-/Refresh-Token, `psn_token.txt`, `hosts.txt`, PSN-Account-ID; trotz Redaktion niemals `psn_token.txt` mitschicken.
- Keine Screenshots von EINSTELLUNGEN mit sichtbarer Account-ID.
- Vor dem Senden in `rp.log` nach `eyJ` und langen zusammenhängenden Zeichenketten suchen und diese Zeilen entfernen.
- Der Entwickler braucht Bildschirmtexte, Zeiten und die Logzeilen (besonders `[pair]`, `[psn]`, `[chiaki]`); Tokenzeilen vorher entfernen.

### Immer melden

PS4-Modell + Firmware + GoldHEN-Version; PS5-Modell + Firmware; Netzaufbau (LAN/WLAN, gleiches Netz/Gastnetz/Hotspot, NAT); Einstellungen; Uhrzeit; exakter Bildschirmtext; letzte Statuszeile; FPS; `rp.log`.

## 1 — Play Together: LAN-Join + 10 Minuten mitspielen

**Vorbereitung**

- PC oder Handy im selben LAN wie die PS4. Play Together starten und eine Runde öffnen; der Host zeigt seine Adresse
  (`192.168.x.x:19113`).
- Die PS5 spielt das Spiel über Play Together. Der Host kann den Beitritt im
  Play Together-Fenster bestätigen.
- Auf der PS4: `PLAY TOGETHER` → `HOST-ADRESSE` und `GASTNAME` eintragen,
  bei geschlossener Runde zusätzlich den `CODE`.
- Im Play Together-Fenster **H.264** und **1080p60** wählen; HEVC als zweiten
  Durchlauf. Der PS4-Hardwaredecoder unterstützt H.264 und HEVC Main; ob HEVC
  aktiv ist, steht im Log.

**Aktion**

1. `BEITRETEN` wählen. Am Host erscheint die Anfrage; Beitritt bestätigen.
2. Vor dem ersten Bild `O` druecken: Die PS4 muss den Versuch abbrechen und
   zurueck zur Join-Auswahl gehen.
3. Warten, bis Bild und Ton erscheinen (bis 30 s einplanen). Status, RTT,
   Spielernummer und FPS beobachten; die RTT-Zeile wird bei schlechter
   Verbindung gelb oder rot.
4. 10 Minuten mitspielen: alle Tasten, Sticks, L2/R2, Touchpad (ein und
   zwei Finger), Rumble und Lightbar. In einem Spiel mit Bewegungssteuerung
   (z. B. Astro's Playroom) zusätzlich Neigen/Drehen des DS4 prüfen.
5. Host beendet das Spiel und startet es innerhalb von 60 s erneut. Die PS4
   muss `HOST STARTET NEU` anzeigen und danach ohne Eingabe mit derselben
   Spielernummer zurückkehren.
6. Mit `L1+R1+Options` verlassen; danach erneut beitreten.
7. Den Durchlauf mit **H.264 1080p60** wiederholen und einmal auf 720p60
   stellen. Falls der Host HEVC anbietet, zusätzlich HEVC testen (Hardware,
   sonst Software-Fallback).
8. Am Host HDR/Main10 oder HEVC erzwingen, obwohl die PS4 es nicht kann: Ein
   roter Codec-Hinweis muss sichtbar bleiben. Danach am Host auf H.264
   umstellen; der Hinweis muss verschwinden.

**Soll**

- `O` vor dem ersten Bild bricht ab und fuehrt zurueck; danach ist ein neuer
  Beitritt ohne App-Neustart moeglich.
- Bei erzwungenem HEVC/Main10 bleibt der rote Codec-Hinweis sichtbar und
  verschwindet nach dem Wechsel auf H.264 wieder.
- Host zeigt die Anfrage; nach der Freigabe erscheint `SPIELER 2` (oder 3/4)
  und das Bild. Ton ist hörbar, der DS4 steuert nur den eigenen Gastplatz.
- FPS nahe der Host-Bildrate (bei 1080p60 nahe 60), RTT plausibel, keine
  wachsende Verzögerung, kein Absturz, Rumble kommt an. In `rp.log` steht
  `[video] H.264-Hardwaredecoder aktiv`; bei 720p skaliert die App auf
  1920x1080, bei 1080p wird 1:1 ausgegeben.
- Die Lightbar zeigt die Farbe des Spielerplatzes (2 rot, 3 grün, 4 pink)
  und folgt danach der Farbe, die das Spiel auf der PS5 setzt. Ein Spiel mit
  Bewegungssteuerung reagiert auf Neigen/Drehen; beide Touch-Finger kommen an.
- Nach Host-Stopp und Neustart innerhalb von 60 s zeigt die PS4
  `HOST STARTET NEU - WARTE AUF FORTSETZUNG`, behält den Platz und kehrt
  ohne Eingabe mit derselben Spielernummer zurück; das Bild baut sich über
  einen neuen Keyframe wieder auf. Ohne Neustart folgt nach 60 s
  `HOST NICHT ZURUECK`.
- Verlassen führt zurück zur Join-Auswahl; ein erneuter Beitritt funktioniert
  ohne App-Neustart (Resume innerhalb von 60 s oder neue Anfrage).
- Bei H.264 steht kein HEVC-Hinweis auf dem Bild. Bei HEVC steht im Log
  `HEVC-Hardwaredecoder aktiv` oder `HEVC - SOFTWARE-DECODER`; ruckelt die
  Software, ist H.264 der richtige Weg.

**Melden**

- Version des Play Together Hosts und Modus (H.264/HEVC), Spielernummer, FPS nach 1/5/10
  Minuten, RTT, Dauer bis zum ersten Bild, Ton-/Controller-/Rumble-Probleme,
  Lightbar-Farbe und -Wechsel, Bewegungssteuerung, zweiter Touch-Finger,
  Host-Stopp/Neustart (Dauer bis zurück, gleiche Spielernummer?), Verlassen
  und Rejoin (gelungen?), exakter Bildschirmtext bei Fehlern.

**Log bei Fehler**

- `[join] hello sent ...`, `[join] joined as player ...`, `[join] bye: ...`
  zeigen den Ablauf.
- Host-Stopp/Neustart: `[join] host stopped; reconnecting with resume token`
  bzw. `[join] host is restarting; place kept for 60 s`, danach erneut
  `[join] joined as player ...`. Fehlt die letzte Zeile, ist der Platz nicht
  zurückgekommen.
- `[join E] ...` und der Bildschirmtext nennen Decoder-, Audio- oder
  Verbindungsfehler. `[video] H.264-Hardwaredecoder nicht verfuegbar: ...`
  bedeutet Software-Fallback; dann 1080p60-FPS und Decoder-Meldung melden.
  `[video] videodec2: ...` nennt den fehlgeschlagenen Videodec2-Schritt.
- `[join] silence: no message for ... ms` oder
  `[join] handshake failed` / `connect failed`: Netz, Host-Adresse und Port
  prüfen; der Host muss auf dem PC/Handy laufen und die Runde geöffnet haben.

### 1c — Join über DNS, IPv6, öffentliche Adresse oder WSS (optional)

**Vorbereitung**

- Für den unverschlüsselten Weg im Router `19113/TCP` auf den PC/Handy mit dem
  Host weiterleiten; oder PS4 und Host über ein VPN in dasselbe Netz bringen.
  Keinen offenen Port ohne Firewall/Freigabe betreiben: `ws://` ist nicht
  verschlüsselt.
- Für den empfohlenen WSS-Weg einen öffentlichen HTTPS-Endpunkt des Hosts
  bereitstellen (Reverse Proxy mit gültigem Zertifikat). Adresse z. B.
  `https://host.example.com` oder `wss://host.example.com`; Port 443 gilt
  automatisch.
- Im Play Together-Panel die öffentliche IPv4/IPv6/DNS-Adresse, den
  sechsstelligen Code und, falls angeboten, den vollständigen Einladungslink
  ablesen.
- Auf der PS4 zuerst `HOST-ADRESSE` z. B. `mein-pc.duckdns.org:19113`,
  `[2001:db8::1]:19113` oder `https://host.example.com`, `CODE` mit den sechs
  Zeichen, `BEITRETEN`.
- Danach den vollständigen Link (`https://…/join#i=…`) in `HOST-ADRESSE`
  einfügen oder den 32-stelligen Hex-Key in `CODE` eintragen und erneut
  beitreten.

**Soll**

- DNS-Name, IPv4 und IPv6 (in Klammern) werden akzeptiert; der Host sieht die
  Anfrage und die PS4 spielt nach der Freigabe wie im LAN.
- Beim WSS-Weg klappt der TLS-Handshake mit CA-Prüfung und SNI; ein falsches
  oder abgelaufenes Zertifikat führt zu einer lesbaren Meldung, nicht zu einem
  Hänger.
- Auch Link-Key und 32-stelliger Key im Code-Feld führen zum Beitritt; im
  Log steht `hello sent (invite)`, ohne dass der Key selbst geloggt wird.
- Bei falschem Port/NAT kommt eine lesbare Meldung (`Host ... nicht
  gefunden` oder `Verbindung zu ...`), kein Hänger.

**Melden**

- NAT-/Port-Setup, DNS-Name oder IPv6, ob TLS aktiv war, ob die Anfrage am
  Host ankam, Dauer bis zum ersten Bild, FPS. Keine Invite-Keys oder Tokens
  mitschicken.

### 1d — QR-Import (optional)

**Vorbereitung**

- Entweder eine PS4-Kamera (CUH-ZEY1/ZEY2) anschließen oder
  `playtogether-join.png` (auch `.jpg`, `.jpeg`, `.bmp`) ins Wurzelverzeichnis
  eines USB-Sticks legen; `PlayTogether/` und `PS4/` werden ebenfalls gelesen.
- Im Play Together-Fenster den Join-QR-Code anzeigen.

**Aktion**

1. `PLAY TOGETHER` → `QR-IMPORT` wählen.
2. Mit Kamera den QR-Code in den Rahmen halten; ohne Kamera den Stick stecken
   und **X** drücken.
3. Prüfen, ob Adresse und Code übernommen werden, dann beitreten.

**Soll**

- Die Kamera zeigt eine Vorschau; ein gültiger Code füllt die Adresse und
  öffnet den Beitrittsbildschirm. Ohne Kamera wird das USB-Bild dekodiert.
- Ein unlesbares Bild oder ein falscher Code zeigt eine verständliche Meldung;
  **O** bricht ab, die gespeicherte Adresse bleibt erhalten.

**Melden**

- Kamera-Modell oder USB-Bild, erkannter Inhalt (Adresse/Join-Link), Dauer bis
  zur Erkennung, ob der Beitritt danach klappte.

### 1e - Hosts in der Naehe (optional)

Vorbereitung:
- Host und PS4 im selben LAN/WLAN, keine Client-Isolation, UDP 19261 nicht
  blockiert.
- Im Host ist die Netzwerksuche an (Standard).
- Am Host ist eine Runde geoeffnet.

Schritte:
1. Auf der PS4 `PLAY TOGETHER` oeffnen. Die Zeile `IN DER NAEHE` muss erst
   `SUCHE LAEUFT...` und nach 1-3 s die Zahl der Hosts zeigen, ohne dass die
   Liste geoeffnet wurde.
2. `IN DER NAEHE` waehlen: Nach 1-3 s muss der Host mit Name, Adresse,
   Version und `RUNDE OFFEN` erscheinen.
3. Host-Runde schliessen. Ohne `Quadrat` muss die Zeile innerhalb von etwa
   5 s auf `KEINE RUNDE` wechseln; `X` zeigt den Hinweis.
4. Host-App beenden. Die Zeile muss nach etwa 20-25 s von selbst
   verschwinden. Danach Host wieder starten: Die Zeile erscheint ohne
   `Quadrat` erneut.
5. Mit zwei Hosts in der Liste den zweiten auswaehlen und am ersten Host eine
   Runde oeffnen/schliessen: Die Auswahl muss beim zweiten Host bleiben.
6. `X` beitreten; Host bestaetigt. `Quadrat` sucht sofort erneut, `O` zurueck.
7. Zwei Runden auf dem Host oeffnen und `X` druecken: Die PS4 springt ins
   Codefeld mit dem Hinweis `MEHRERE RUNDEN OFFEN`. Den Code eingeben und
   beitreten. Danach denselben Host erneut waehlen und statt des Codes den
   kompletten Invite-Link unter `HOST-ADRESSE` eintragen.
8. `HOST-ADRESSE` oeffnen: Klein- und Grossbuchstaben sowie `/ : # ? = & _ % @`
   muessen vorhanden sein. Einen Link mit mehr als 95 Zeichen eingeben; das
   Feld muss das Ende mit Pfad und Key anzeigen, und der Beitritt darf nicht
   an einer abgeschnittenen Adresse scheitern.
9. Denselben Link mit `/JOIN` oder `/API/JOIN/WS` in Grossbuchstaben eingeben:
   Der Beitritt muss ebenfalls klappen. Ein Link, der auf `/api/join` endet,
   darf nicht zu `/api/api/join/ws` werden.
10. Host-Netzwerksuche im Host abschalten: kein neuer Treffer, aber
    Adresse/QR funktionieren weiter.

Erwartet:
- Kein Tippen noetig; die Auswahl bleibt bei neuen Antworten bedienbar.
- Mehrere Hosts werden getrennt aufgelistet; gleiche Antworten erscheinen
  nicht doppelt.
- Nach `O` auf dem Beitrittsbildschirm ist die Suche beendet (kein
  UDP-Verkehr mehr); `O` aus der Hostliste fuehrt zurueck und sucht weiter.
- Ein fehlgeschlagener Such-Socket wird alle drei Sekunden erneut versucht.

Melden:
- Host-Modell/OS, Netzaufbau, Anzahl gefundener Hosts, Dauer bis zur Anzeige,
  exakter Bildschirmtext, ob der Beitritt klappte, `rp.log`-Zeilen
  `discovery:`.

## 2 - LAN: Pairing + 10 Minuten streamen

**Aktion**

1. `HOSTS` → `+ PS5 IM LAN HINZUFUEGEN` → PS5-IP → 8-stellige PIN → auf der PS5 bestätigen.
2. Auf `PAIRING ERFOLGREICH` warten; der Host erscheint mit `LAN`.
3. Host mit `X` starten. Ggf. `WAKE-ON-LAN` (bis 5 s), danach Stream.
4. 10 Minuten spielen: Bild, Ton, alle Tasten/Sticks, Touchpad mit **zwei** Fingern, Rumble und Lightbar. In einem Spiel mit Bewegungssteuerung das DS4 neigen/drehen. Falls `PIN VOM PS5-BILDSCHIRM` erscheint: PIN eingeben und melden.
5. Mit `L1+R1+OPTIONS` beenden.

**Soll**

- Pairing erfolgreich, Host gespeichert.
- Bild und Ton stabil, Controller vollständig, kein Absturz, keine wachsende Verzögerung; FPS nahe der eingestellten Bildrate.
- Beide Touch-Finger kommen an, Bewegung wird erkannt, Rumble kommt an; die Lightbar zeigt zuerst die Spielerfarbe und folgt dann der Farbe, die das Spiel setzt.
- Beenden führt zur Hostliste; nach dem Trennen des Controllers bleibt auf der PS5 keine Taste gedrückt.

**Melden**

- Pairing-Text; FPS nach 1/5/10 Minuten; Aussetzer, Ton-/Controllerprobleme; Absturzzeit; ob `WAKE-ON-LAN` erschien und die PS5 danach erreichbar war.

**Log bei Fehler**

- Pairing: `[pair] ...`; `PAIRING FEHLGESCHLAGEN` („Pairing fehlgeschlagen - PIN und Account-ID pruefen“) oder `PAIRING NICHT GESTARTET` (Account-ID/PIN).
- Start: `[chiaki E] ...`; `STREAM NICHT GESTARTET` oder `VERBINDUNG GESCHLAGEN` mit „Session-Init: ...“ / „Session-Start: ...“.
- Kein Bild: Status `Verbunden, warte auf Videobild`, FPS 0; `[chiaki]`-Zeilen zu Video/FEC.
- Kein Ton: bei Erfolg `Audio: ... Kanal(e), ... Hz` in `rp.log`; bei Startfehler Bildschirm `Audio: sceAudioOut...` / `Audio-Thread...`; `[chiaki]`-Zeilen zu Audio.
- Controller weg: `CONTROLLER GETRENNT - BITTE VERBINDEN` (kein eigener Logeintrag).

## 3 — PSN: Vorprüfung + Stream ohne LAN-Route

**Vorbereitung**

- Host aus Punkt 2 ist im LAN gepaart.
- PS4 in ein Netz ohne Route zur PS5 bringen (Gast-WLAN oder Hotspot); Internet muss funktionieren. PS5 bleibt im Heimnetz.
- Token-Datei und Account-ID sind gesetzt.

**Aktion**

1. `HOSTS` → `PSN-GERAETE / INTERNET`; Liste laden lassen.
2. PS5 mit `X` markieren → `PSN-VERBINDUNG AKTIV`; zurück; Host zeigt `PSN`.
3. Host mit `X` → `PSN-VORPRUEFUNG`.
4. Zeilen prüfen: `CA-BUNDLE`, `ACCESS-TOKEN`, `REFRESH-TOKEN`, `BASE64-ACCOUNT-ID`, `PS5-DUID`. Pflichtzeilen müssen `OK` sein; `REFRESH-TOKEN` darf `OPTIONAL` sein.
5. `X` startet PSN. 10–40 s einplanen; Statuszeilen beobachten.
6. Kurz spielen.

**Soll**

- Liste zeigt die PS5 (nur Geräte mit aktivem Remote Play).
- Vorprüfung: alle Pflichtzeilen `OK`; Startfreigabe `VORPRUEFUNG OK - X STARTET DIE PSN-VERBINDUNG` (mit Refresh) bzw. `START BEREIT - OHNE REFRESH-TOKEN ...`.
- Stream kommt über PSN zustande, kein gelbes `LAN-FALLBACK AKTIV`-Band.

**Melden**

- Status jeder Vorprüfungszeile; letzte Statuszeile vor dem Bild; Dauer bis zum ersten Bild; NAT-Typ; ob chiaki-ng aus demselben Netz als Referenz funktioniert.
- Bei leerer Liste: `KEINE PS5 IM PSN-KONTO GEFUNDEN` oder `PS5 NICHT IM LAN GEPAIRT` (Name/Anzahl der Hosts).

**Log bei Fehler**

- Liste/Refresh: Bildschirm `PSN-Abfrage fehlgeschlagen: ...`; in `rp.log` `[psn E] ...`, ggf. `[psn W] PSN-Token-Erneuerung: HTTP 401. Refresh-Token abgelaufen?`.
- Holepunch/Session: `[chiaki E] ...` / `[chiaki W] ...`; auf dem Bildschirm `PSN-Session-Erzeugung: ...`, `PSN-Offer (Kontrolle): ...`, `PSN-Session-Start: ...`, `PSN-Kontroll-Holepunch: ...`.
- Vorprüfung `FEHLT` loggt nicht: CA-Pfad, Token-Datei, Account-ID und DUID auf der Konsole prüfen.

## 4 — PSN-Fehler → LAN-Fallback

**Vorbereitung**

- PS4 wieder im Heimnetz der PS5; der Host hat eine gespeicherte LAN-Adresse und ist weiter als `PSN` markiert.
- PSN-Start absichtlich scheitern lassen. Am saubersten:
  1. echten Token auf der Konsole umbenennen: `psn_token.txt` → `psn_token.real` (per FTP, nicht herunterladen),
  2. neue `psn_token.txt` mit **einer** Zeile und mindestens 16 Zeichen anlegen (z. B. 40× `x`),
  3. nach dem Test Dummy löschen und `psn_token.real` zurückbenennen.
- Alternativ: Internet/WAN der PS4 blockieren, LAN zur PS5 bleibt bestehen (Fehler kann bis 60 s dauern).
- Keinen echten Token für diesen Test kopieren oder versenden.

**Aktion**

1. PSN-Host starten.
2. `LAN-FALLBACK` abwarten: `PSN-HOLEPUNCH FEHLGESCHLAGEN`, `PSN: ...`, `LAN-ADRESSE: ...`, Countdown.
3. Einmal automatisch nach 2 s starten lassen; optional erneut mit `X` sofort und mit `O` abbrechen.
4. Nach dem Beenden Hostliste prüfen.

**Soll**

- Fallback-Seite nennt PSN-Fehler und LAN-Adresse.
- Automatischer LAN-Start nach 2 s; `X` sofort; `O` zurück.
- LAN-Stream läuft; gelbes Band `LAN-FALLBACK AKTIV: PSN FEHLGESCHLAGEN - <IP>` (10 s).
- Der Host bleibt danach `PSN`.

**Melden**

- Auto/X/O jeweils funktioniert? Exakter PSN-Fehlertext; LAN-Stream ja/nein; Host danach noch `PSN`?
- Wenn LAN auch scheitert: `LAN-FALLBACK FEHLGESCHLAGEN` mit beiden Fehlern.

**Log bei Fehler**

- PSN: `[chiaki E] ...` und ggf. `[psn E] ...`; der Grund steht zusätzlich als `PSN: ...` auf der Fallback-Seite.
- LAN danach: `[chiaki E] ...`; auf dem Bildschirm `LAN-FALLBACK FEHLGESCHLAGEN`.
- Der Dummy-Token erzeugt ggf. `PSN-Session-Init fehlgeschlagen.` — das ist für diesen Test erwartet.

## 5 — Netzabbruch + erneutes Verbinden

**Aktion**

1. LAN-Stream starten.
2. PS5 vom Netz nehmen (LAN-Kabel der PS5 ziehen oder PS5-WLAN trennen; PS5 darf nicht automatisch auf WLAN ausweichen). PS4 am Netz lassen, damit `rp.log` weiterläuft.
3. Bis zu 60 s beobachten.
4. PS5 wieder verbinden, `X` auf der Meldung → Hostliste.
5. Ohne App-Neustart erneut starten.

**Soll**

- Stream endet; `VERBINDUNG BEENDET` mit lesbarem Grund (z. B. „Die PS5 hat die Streamverbindung getrennt“).
- `X` führt zur Hostliste; keine hängende App, Eingaben reagieren.
- Nach Wiederherstellung startet ein neuer Stream ohne App-Neustart.

**Melden**

- Zeit bis zur Meldung; exakter Grund; reagiert `X`? App-Neustart nötig? Absturz?
- Wenn nach 60 s keine Meldung: als Hänger melden, mit letzter Zeile aus `rp.log`.

**Log bei Fehler**

- `[chiaki E] ...` / `[chiaki I] ...` vor dem Abbruch; der Grund steht auf dem Bildschirm.
- Bei Absturz: letzte Zeilen aus `rp.log` und Uhrzeit; bei Startproblemen `VideoOut: ...` / `chiaki_lib_init fehlgeschlagen` prüfen.

## 6 — Spielebibliothek: Liste, Starten, Schließen

**Vorbereitung**

- PS5 im LAN gepaart (Punkt 2 oder ältere LAN-Paarung), PS5 eingeschaltet.
- Play Together Host auf der PS5 gestartet und **LAN-Zugriff** aktiviert.
- Mindestens zwei Spiele auf der PS5 installiert; keines läuft, bevor der
  Test beginnt.
- Optional: eine zweite LAN-PS5 speichern, um `L1/R1` zu prüfen.

**Aktion**

1. Auf der PS4 `SPIELE` öffnen. Liste laden lassen; Anzahl und erste Namen
   notieren. Mit `QUADRAT` erneut laden.
2. `L1`/`R1` drücken, falls eine zweite LAN-PS5 gespeichert ist: Die Liste
   muss zur anderen Konsole wechseln (Adresse im Kopf).
3. Ein Spiel mit `X` starten. Auf der PS5 muss es starten; auf der PS4
   erscheint oben `LAEUFT: <Name> (<TITLE-ID>)` und in der Zeile `LAEUFT`.
4. `DREIECK` drücken, im Dialog mit `O` abbrechen; danach erneut `DREIECK`
   und mit `X` bestätigen. Das Spiel muss auf der PS5 beendet werden.
5. Fehlerfälle prüfen:
   - LAN-Zugriff im Play Together Host ausschalten, `QUADRAT`: lesbare Meldung
     `LAN-ZUGRIFF IN PLAY TOGETHER IST AUS` (HTTP 403), kein Hänger.
   - Ein anderes Spiel auf der PS5 starten und in der PS4-App ein zweites
     starten: Meldung `AUF DER PS5 LAEUFT BEREITS EIN ANDERES SPIEL` (409).
   - Play Together Host beenden, `QUADRAT`: `PS5 NICHT ERREICHBAR ...` oder
     `ZEITUEBERSCHREITUNG ...`.
   - Danach Host und LAN-Zugriff wieder starten; `QUADRAT` lädt erneut.

**Soll**

- Liste ist alphabetisch, ohne System-Apps (`NPXS…`), und bleibt während des
  Ladens bedienbar (`O` führt zurück, die App hängt nicht).
- `X` startet genau das markierte Spiel; das laufende Spiel wird oben und in
  seiner Zeile grün markiert. Erneutes `X` auf dasselbe Spiel ist erlaubt.
- `DREIECK` schließt nur nach Bestätigung und nur das laufende Spiel;
  `O` bricht den Dialog ab. Schließen ist ein Kill: ungespeicherter
  Spielfortschritt kann verloren gehen (im Test nicht als Fehler werten).
- Alle Fehler erscheinen als lesbarer deutscher Text; die App bleibt bedienbar
  und `QUADRAT` erlaubt einen neuen Versuch.

**Melden**

- Anzahl der Titel, Dauer bis zur Liste, hostname/Adresse, ob sortiert und
  ohne System-Apps; Start-/Schließdauer; Fehlertexte der vier Fälle;
  Besonderheiten bei mehreren LAN-PS5s. Keine Tokens mitschicken.

**Log bei Fehler**

- `[minion] spiele: N titel auf <IP>` nach erfolgreichem Laden.
- `[minion] spiel gestartet: <TITLE-ID> auf <IP>` bzw.
  `[minion] spiel geschlossen: app_id N auf <IP>`.
- `[minion E] ...` mit dem Bildschirmtext (Token, HTTP-Status, `other_game_running`).
  Bei `403` LAN-Zugriff prüfen, bei `401` Host neu starten, bei `404` ist
  der Host zu alt für die Route.

## Ergebnis

- [ ] 1 Play Together LAN-Join + 10 Minuten (H.264 1080p60): PASS / FAIL
- [ ] 1b Play Together 720p60 und HEVC (optional): PASS / FAIL
- [ ] 1c Play Together über DNS/öffentliche Adresse (Port 19113): PASS / FAIL
- [ ] 2 LAN-Pairing + 10 Minuten: PASS / FAIL
- [ ] 3 PSN-Vorprüfung + Stream ohne LAN-Route: PASS / FAIL
- [ ] 4 PSN-Fehler → LAN-Fallback: PASS / FAIL
- [ ] 5 Netzabbruch + Reconnect: PASS / FAIL
- [ ] 6 Spielebibliothek: Liste, Start, Schließen, Fehlerfälle: PASS / FAIL

**Anhang:** nur `rp.log` (tokenredigiert). Screenshots nur ohne Account-ID; Abweichungen kurz im Text.
