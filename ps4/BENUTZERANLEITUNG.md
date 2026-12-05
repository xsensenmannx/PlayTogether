# Play Together – Benutzeranleitung für PS4 und PS4 Pro

Play Together ist eine eigenständige App für PS4, PS4 Pro, PC und Handy. Auf
der Konsole startest du eine laufende Runde als Gast 2–4, streamst Remote Play
von einer PS5 oder startest und schließt Spiele auf einer LAN-PS5. Auf PC und
Handy läuft der Play Together Host, der die Runde bereitstellt. Die PS4-App
hostet selbst nichts.

**Stand:** Version 0.6.4, App-Version 01.13.

> Die Bilder in dieser Anleitung sind Vorschauen aus dem echten UI-Layout, am
> PC gerendert. Ein Screenshot von echter PS4-Hardware folgt nach dem
> Konsolentest. Bedienung und Texte entsprechen der App.

![Startseite mit nummerierten Karten](screenshots/play-together-home-annotated.png)

## 1. Die Startseite

| Nummer | Karte | Wofür? |
|---|---|---|
| **1** | **PLAY TOGETHER** | Als Gast 2–4 einer Runde auf einem PC oder Handy beitreten. |
| **2** | **REMOTE PLAY** | Eine PS5 direkt steuern, über LAN oder PSN/Internet. |
| **3** | **SPIELE** | Die Spielebibliothek einer LAN-PS5 öffnen, ein Spiel starten oder schließen. |
| **4** | **EINSTELLUNGEN** | Auflösung, Bildrate, Bitrate, Lautstärke und PSN-Konto. |

Unter den Karten steht **LETZTER HOST**. Das ist die zuletzt verwendete Adresse
des Play Together Hosts. Sie wird gespeichert, damit der nächste Beitritt
schnell geht. Darunter zeigt die App einen kurzen Hinweis, was auf dem Host
laufen muss.

Die Fußzeile erklärt die Steuerung:

- **X** – öffnen, bestätigen oder starten
- **LINKS/RECHTS** – Karte auswählen
- **OPTIONEN** – direkt zu den Einstellungen
- **O** – zurück oder App beenden

Der blaue Balken oben und das Dreieck links sind nur das Markenzeichen. Sie
haben keine eigene Funktion. Unten rechts stehen Version und Title-ID.

## 2. Installation

1. Lade `PlayTogether-BREW00091.pkg` von der
   [Release-Seite](https://github.com/xsensenmannx/PlayTogether/releases/latest).
2. Kopiere die PKG auf einen USB-Stick oder installiere sie direkt auf der
   PS4, zum Beispiel über den Paket-Installer deines HEN/GoldHEN.
3. Starte **Play Together** auf dem PS4-Home-Bildschirm.
4. Beim ersten Start erscheint die Startseite. Es sind noch kein Host und keine
   PS5 gespeichert.

Die PKG ist die normale Installation. Die ELF-Datei ist nur für einen
ELF-Loader oder zum Debuggen gedacht.

## 3. Schnellstart: in fünf Minuten in einer Runde

1. Starte **Play Together** auf dem PC oder Handy und öffne dort eine Runde.
2. Starte das Spiel auf der PS5.
3. Öffne auf der PS4 **1 · PLAY TOGETHER**, wähle **IN DER NÄHE** und drücke
   **X** auf dem Host. **Quadrat** sucht erneut.
4. Ohne Netzwerksuche: Trage unter **HOST-ADRESSE** die angezeigte Adresse und
   deinen Gastnamen ein und wähle **BEITRETEN**.
5. Bestätige den Gast auf dem Host. Bild und Ton starten automatisch.

## 4. Play Together: als Gast beitreten

### Auf dem Host vorbereiten

1. Starte **Play Together** auf dem PC oder Handy.
2. Öffne dort die Runde **Play Together** und starte ein Spiel auf der PS5.
3. Notiere die angezeigte Host-Adresse, zum Beispiel `192.168.1.42:19113`.
4. Falls die Runde einen Code verwendet: Notiere den sechsstelligen Code oder
   den 32-stelligen Invite-Key. Ein kompletter Join-Link funktioniert auch.

### Auf der PS4 beitreten

1. Wähle auf der Startseite **1 · PLAY TOGETHER** und drücke **X**.
2. Wähle **IN DER NÄHE** und drücke **X**. Die PS4 sucht Hosts im eigenen Netz
   und listet Name, Adresse, Version und offene Runden. Details stehen unten
   unter „Hosts in der Nähe“.
3. Ohne Treffer: Wähle **HOST-ADRESSE** und drücke **X**. Gib die IP-Adresse,
   den DNS-Namen oder den kompletten Join-Link ein. Die Tastatur bietet Groß-
   und Kleinschreibung sowie die URL-Zeichen; bei langen Links zeigt das Feld
   das Ende mit Pfad und Invite-Key. Alternativ: **QR-IMPORT**.
4. Wähle **GASTNAME** und trage den Namen ein, den der Host sehen soll.
5. Wähle **CODE** nur, wenn die Runde einen sechsstelligen Code oder einen
   32-stelligen Invite-Key hat. Das Feld kann leer bleiben; ein kompletter
   Join-Link gehört in **HOST-ADRESSE** oder **QR-IMPORT**.
6. Wähle **BEITRETEN** und drücke **X**.
7. Der Host bestätigt den Gast im Play Together-Fenster. Erst danach startet
   der Stream. Solange noch kein Bild da ist, bricht **O** den Versuch ab.
8. Sobald Bild und Ton da sind, steuert dein DS4 den Gastspieler auf der PS5.
   Meldet der Host HEVC oder HDR/Main10, obwohl die PS4 das nicht darstellen
   kann, bleibt ein roter Codec-Hinweis sichtbar; der Host muss auf H.264
   umstellen.

### Während des Spiels

- **L1 + R1 + OPTIONEN** – Stream verlassen
- **X** – nach dem Verlassen zurück zum Beitritt
- **O** – zurück zur Startseite
- Der virtuelle Controller wird beim Verlassen freigegeben, damit keine Taste
  auf der PS5 hängen bleibt.
- Erscheint **PS5 NIMMT DEINEN CONTROLLER NICHT AN**, kommen deine Tasten
  nicht im Spiel an. Verlasse den Stream und tritt neu bei; bleibt es dabei,
  hilft auf dem Host ein Neustart von Play Together.
- Erscheint unten ein gelber **PROFIL**-Hinweis, konnte die PS5 das vom Host
  gewählte Profil nicht übernehmen (z. B. nicht angemeldet oder Host-Profil).
  Das Bild läuft weiter, Eingaben können aber beim falschen Profil landen;
  prüfe das Profil auf der PS5 oder tritt neu bei.
- Erscheint ein roter **CODEC**-Hinweis, streamt der Host HEVC oder
  HDR/Main10, das die PS4 nicht dekodieren kann. Stelle im Play
  Together-Fenster des Hosts **H.264** (und HDR aus) ein.

### Verbindung und Reconnect

- Die PS4 merkt sich Adresse, Name und Code. Beim nächsten Mal reicht
  **BEITRETEN**.
- Bei einem Verbindungsabbruch versucht die App bis zu 60 Sekunden lang, mit
  dem Resume-Token weiterzumachen.
- Wenn der Host das Spiel neu startet, zeigt die PS4 **HOST STARTET NEU** und
  kehrt automatisch auf denselben Spielerplatz zurück.
- Die RTT-Anzeige misst die PS4 selbst über Ping/Pong.

### Aus dem Internet beitreten

Die App akzeptiert eine IPv4- oder IPv6-Adresse, einen DNS-Namen und einen
optionalen Port. IPv6 wird in eckigen Klammern geschrieben, zum Beispiel
`[2001:db8::1]:19113`. Für einen Beitritt außerhalb des LANs gibt es drei Wege:

1. **HTTPS/WSS-Adresse (empfohlen):** Veröffentlicht der Host einen
   TLS-Endpunkt, trage ihn mit `https://` oder `wss://` auf der PS4 ein, zum
   Beispiel `https://host.example.com`. Port 443 gilt automatisch. Die PS4
   prüft das Zertifikat gegen den mitgelieferten CA-Speicher und bildet den
   Host-Pfad auf `/api/join/ws` ab. Ein kompletter Join-Link funktioniert
   ebenfalls.
2. **Portfreigabe:** Leite `19113/TCP` im Router auf den PC oder das Handy
   weiter, auf dem der Play Together Host läuft. Trage dann die öffentliche
   IPv4-Adresse oder den DNS-Namen auf der PS4 ein. Ohne TLS ist diese
   Verbindung unverschlüsselt; nutze sie nur in einem vertrauenswürdigen Netz.
3. **VPN:** Bringe PS4 und Host in dasselbe VPN-Netz. Das ist sicher und
   braucht keine Portfreigabe.

> **Hinweis:** Der native Internet-Weg ist TLS/WSS zu einem Host mit
> öffentlichem HTTPS-Endpunkt. Echtes Peer-to-Peer-WebRTC (ICE/DTLS/SCTP) ist
> im PS4-Client noch nicht enthalten; ein Host ohne öffentlichen Endpunkt
> braucht weiterhin VPN oder Tunnel.

### Hosts in der Nähe: ohne Adresse beitreten

1. Öffne **PLAY TOGETHER**. Die Zeile **IN DER NÄHE** zeigt schon vor dem
   Öffnen, wie viele Hosts geantwortet haben und wie viele eine Runde offen
   haben, denn die Suche läuft beim Beitrittsbildschirm automatisch mit.
2. Die PS4 fragt per UDP 19261 im eigenen Netz nach Play-Together-Hosts. Das
   ist derselbe Weg, den die Play-App auf PS5, PC und Handy nutzt.
3. Nach wenigen Sekunden erscheinen Hostname, Adresse, Version und die Zahl
   der offenen Runden. Danach fragt die PS4 alle fünf Sekunden weiter: Die
   Liste und die Trefferzahl bleiben aktuell, ein Host, der 20 Sekunden nicht
   mehr antwortet, verschwindet, und die Auswahl bleibt beim selben Host.
   **X** tritt dem ausgewählten Host bei, **Quadrat** sucht sofort erneut,
   **O** geht zurück.
4. Sind auf einem Host mehrere Runden offen, öffnet die PS4 gleich das
   Codefeld. Gib den Code dieser Runde ein; einen kompletten Invite-Link
   trägst du unter **HOST-ADRESSE** ein. Ohne diese Angabe weiß der Host nicht,
   welche Runde gemeint ist.
5. Ist keine Runde offen, zeigt die PS4 das an. Sobald du am Host eine Runde
   öffnest, erscheint sie ohne neues Suchen. Alternativ **Quadrat** drücken.
6. Ältere Hosts ohne Netzwerksuche und Hosts in einem anderen Netz erreichst
   du weiterhin über **HOST-ADRESSE** oder **QR-IMPORT**.

> Die Netzwerksuche ist am Host standardmäßig an. In den Play-Together-
> Einstellungen lässt sie sich abschalten; dann bleibt nur die Adresse oder
> der QR-Code.

### QR-Import: Adresse scannen statt tippen

1. Öffne **PLAY TOGETHER** und wähle die Zeile **QR-IMPORT**.
2. Die PS4-Kamera startet und zeigt eine Vorschau. Halte den QR-Code des Hosts
   in den Rahmen. Sobald der Code erkannt ist, wird die Adresse übernommen und
   der Beitrittsbildschirm geöffnet.
3. Ohne Kamera: Speichere das QR-Bild als `playtogether-join.png` (auch
   `.jpg`, `.jpeg` oder `.bmp`) im Wurzelverzeichnis eines USB-Sticks, stecke
   den Stick an und drücke **X**.
4. Das Bild darf auch unter `PlayTogether/` oder `PS4/` auf dem Stick liegen.
   Erkannt werden normale Host-Adressen und komplette Join-Links.
5. **O** bricht den Scan ab. Die zuletzt gespeicherte Adresse bleibt erhalten.

> Der QR-Import braucht die PS4-Kamera (CUH-ZEY1/ZEY2) oder das USB-Bild.
> Kameraaufnahme und QR-Erkennung sind kompiliert, aber noch nicht auf echter
> Konsole getestet.

### Wenn der Beitritt nicht klappt

| Meldung / Problem | Was tun? |
|---|---|
| Keine Verbindung | Host läuft nicht, IP/Port falsch oder Firewall blockt `19113/TCP`. |
| Host bestätigt nicht | Im Play Together-Fenster den Gast freigeben. Prüfen, ob noch ein Platz für Spieler 2–4 frei ist. |
| Code wird abgelehnt | Sechsstelligen Code oder 32-stelligen Invite-Key vollständig eingeben. |
| Bild stockt | Auf dem Host H.264 statt HEVC wählen, 720p testen, Bitrate senken oder LAN statt Internet nutzen. |
| Kein Ton | Lautstärke in den Einstellungen und am TV prüfen; auf dem Host die Audioausgabe kontrollieren. |
| Controller reagiert nicht | DS4 muss verbunden sein. Nach einem Reconnect den Stream einmal verlassen und neu beitreten. |
| `HOST STARTET NEU` | Bis zu 60 Sekunden warten. Die App verbindet sich selbst wieder. |

## 5. Remote Play: PS5 direkt steuern

### PS5 im LAN pairen

1. Auf der PS5: **Einstellungen → System → Remote Play → Gerät verknüpfen**.
   Die PS5 zeigt eine achtstellige PIN.
2. Auf der PS4: Startseite → **2 · REMOTE PLAY** → **X**.
3. Wähle **+ PS5 IM LAN HINZUFUEGEN** und drücke **X**.
4. Trage die LAN-IP der PS5 und die achtstellige PIN ein. Speichere den Host.
5. Wähle den Host und drücke **X**. Der Stream startet.

Die App kann 720p und 1080p mit 30 oder 60 FPS, H.264 und HEVC in Hardware
sowie Opus-Audio. Rumble, Lichtleiste, Touch und Bewegungssensoren des DS4
werden weitergegeben.

### PS5 über PSN / Internet

1. Erzeuge mit chiaki-ng einen PSN-Token und kopiere ihn nach
   `/data/ps4remoteplay/psn_token.txt` auf der PS4.
2. Trage in den **EINSTELLUNGEN** die Base64-PSN-Account-ID ein.
3. Öffne **REMOTE PLAY → PSN-GERAETE / INTERNET** und wähle die PS5.
4. Die App zeigt eine Prüfung (Preflight). Fehlt der Refresh-Token, ist das
   optional; die übrigen Punkte sollten **OK** sein.
5. Starte den Stream. Wenn PSN fehlschlägt, bietet die App nach zwei Sekunden
   den **LAN-FALLBACK** an. Mit **X** startest du ihn sofort.

Die App führt keinen PSN-Login durch. Der Token muss extern erzeugt und per
FTP kopiert werden. Behandle die Datei wie ein Passwort.

## 6. Spielebibliothek: Spiele auf der LAN-PS5 starten

1. Starte den **Play Together Host** auf der PS5.
2. Aktiviere im Host **LAN-Zugriff**. Ohne diese Freigabe bleibt Port `9180`
   geschlossen.
3. Paire die PS5 einmal unter **REMOTE PLAY → HOSTS → + PS5 IM LAN
   HINZUFUEGEN**. Die Spielebibliothek nutzt diese LAN-Verbindung.
4. Auf der PS4: Startseite → **3 · SPIELE** → **X**.
5. Die App lädt die installierten Spiele. Mit **HOCH/RUNTER** auswählen.
6. **X** startet das ausgewählte Spiel.
7. **DREIECK** schließt das laufende Spiel. Die App fragt vorher nach.
8. **QUADRAT** lädt die Liste neu, **L1/R1** wechselt zwischen gespeicherten
   LAN-PS5s, **O** geht zurück.

Die Bibliothek spricht direkt mit der Spiele-API des Hosts auf Port `9180`.
Der Token wird nur im Speicher gehalten und nicht auf die Festplatte
geschrieben. Spiel-Icons gibt es noch nicht; System-Apps und ungültige
Title-IDs werden ausgeblendet.

| Fehler | Bedeutung |
|---|---|
| `401` | Token abgelaufen. Host neu starten und Bibliothek neu laden. |
| `403` | LAN-Zugriff ist im Play Together Host ausgeschaltet. |
| `404` | Der Host ist zu alt und kennt die Route nicht. |
| `409` | Es läuft bereits ein anderes Spiel. Erst schließen, dann starten. |
| `503` | Der Host startet noch. Kurz warten und neu laden. |

> Das Schließen eines Spiels beendet es hart. Ungespeicherter Fortschritt kann
> verloren gehen.

## 7. Einstellungen

Die Einstellungen gelten für **neue** Verbindungen. Eine laufende Verbindung
wird nicht umgestellt.

| Einstellung | Werte |
|---|---|
| **AUFLÖSUNG** | 1280 × 720 oder 1920 × 1080 |
| **BILDRATE** | 30 oder 60 FPS |
| **BITRATE** | 5–50 MBit/s, je nach Netzwerk |
| **LAUTSTÄRKE** | 0–100 % |
| **PSN-ACCOUNT-ID** | Base64-Account-ID aus chiaki-ng |
| **PSN-TOKEN** | Status der Datei `/data/ps4remoteplay/psn_token.txt` |

Mit **LINKS/RECHTS** änderst du den Wert, mit **X** gehst du weiter. **O**
führt zurück.

## 8. Controller und Tastenkürzel

| Taste | Funktion |
|---|---|
| **X** | Öffnen, bestätigen, Spiel starten |
| **O** | Zurück, abbrechen, App beenden |
| **LINKS/RECHTS** | Karte oder Einstellungswert wählen |
| **HOCH/RUNTER** | Liste oder Menüzeile wählen |
| **OPTIONEN** | Einstellungen öffnen |
| **DREIECK** | Host pairen, Host löschen, Spiel schließen |
| **QUADRAT** | Liste aktualisieren, Host löschen |
| **L1/R1** | Host wechseln; im Stream zusammen mit OPTIONEN verlassen |

Der DS4 wird mit allen Tasten, beiden Sticks, L2/R2-Druck, zwei Touch-Fingern,
Gyro, Beschleunigung, Rumble und Lichtleiste unterstützt. Die Player-Farbe
wird gesetzt, solange das Spiel keine eigene Farbe vorgibt.

## 9. Log und Fehlerbericht

Die App schreibt nach `/data/ps4remoteplay/rp.log`. Token werden vor dem
Schreiben redigiert. Für einen Fehlerbericht brauchen wir:

- PS4-Modell (FAT, Slim oder Pro) und Firmware
- GoldHEN-/HEN-Version
- genaue Bildschirmmeldung
- LAN- oder Internetverbindung, IP/DNS und Port
- Version des Play Together Hosts
- `rp.log` und, bei einem harten Absturz, den Kernel-Log

Die vollständige Abnahmeliste steht in
[TESTER-CHECKLISTE.md](TESTER-CHECKLISTE.md).

## 10. Grenzen dieser Version

- Keine Host-Funktionen auf der PS4: keine Uploads, kein Dateibrowser, keine
  Spielkonvertierung, keine Invite- oder QR-Erstellung.
- Kein Peer-to-Peer-WebRTC (ICE/DTLS/SCTP). Der Internet-Weg ist TLS/WSS zu
  einem Host mit öffentlichem HTTPS-Endpunkt; ohne diesen bleiben Portfreigabe
  oder VPN.
- Keine Spiel-Icons in der Bibliothek.
- Hardware-HEVC hängt von Firmware und libSceVideodec2 ab. Scheitert die
  Initialisierung, dekodiert FFmpeg in Software; H.264 bleibt der robusteste
  Hardware-Pfad für 1080p60.
- Kein HDR, keine DualSense-Haptik oder adaptiven Trigger, kein Mikrofon und
  kein PSN-Login in der App.
- Die Spielebibliothek funktioniert nur über LAN, nicht über PSN.
