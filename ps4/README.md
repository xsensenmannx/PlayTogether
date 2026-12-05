# Play Together (PS4 / PS4 Pro)

**Download:** [latest Play Together release for PS4 / PS4 Pro](https://github.com/xsensenmannx/PlayTogether/releases/latest)
– installable PKG, ELF and SHA-256 sums.

A native homebrew app for the PS4 and PS4 Pro with three modes:

- **Play Together** – join a running round hosted on a PC or phone, in the same
  LAN or at a reachable internet address, and play as guest 2–4 with video,
  sound, controller input and rumble on the PS4.
- **Remote Play** – stream directly from a PS5, over LAN or PSN/internet.
- **Games library** – list the games installed on a LAN PS5 through the
  Play Together Host and start or close them from the PS4.

![Play Together start screen](screenshots/play-together-home.png)

*Start screen preview, rendered from the app's own UI layout. The numbered
version and a German walkthrough are in
[BENUTZERANLEITUNG.md](BENUTZERANLEITUNG.md).*

The PS4 app talks to the **Play Together Host** for Play Together
(`ws://HOST:19113/api/join/ws`), to the PS5 itself for Remote Play and to
the **Play Together Host's games API** (`:9180`) for the games library. The
host app on PC or phone is not needed on the PS4; the PS5-side service is only
needed for the games library.

> **Status:** builds and links, but has not been run on PS4/PS4 Pro hardware.
> LAN join, Remote Play and the games library are all unverified until they
> have been checked on a console. The PKG is the installable artifact; the ELF
> is only for loaders and debugging.

## Play Together: joining a round

1. On the PC or phone, start Play Together and open a round, then start a
   game on the PS5 through the app. The host shows its address, usually
   `192.168.x.x:19113`.
2. On the PS4, install the PKG, start **Play Together** and choose
   **PLAY TOGETHER**.
3. Choose **IN DER NÄHE**: the PS4 asks UDP 19261 for hosts on the same
   network and lists name, address, version and open rounds. The list keeps
   refreshing every five seconds while it is open. Press **X** on a host to
   join; **Square** searches immediately.
4. Without discovery, enter the host address, a guest name and, if the round
   uses one, the invite code. The address may also be the complete join link
   (`http://<host>:19113/join#i=<key>`); the keyboard offers lower and upper
   case and URL characters, and the app sends the link's key as the invite.
   Select **BEITRETEN**.
5. The host confirms the guest on the Play Together screen. The PS4 then
   receives video and audio and its DS4 controls the guest's player slot.
6. Before the first picture, **O** cancels the attempt. In a stream, leave the
   round with `L1 + R1 + Options`; `X` returns to the join screen and `O` to the
   start screen.
If the host announces the picture as a WebRTC video track, the app says so and
points to the host's direct LAN address; the native PS4 client cannot play that
track. The join screen stores the address, name and code, so a rejoin needs one
button press. A lost connection is resumed automatically for 60 seconds with
the resume token from the host; retries start after 250 ms and double up to
4 seconds. If the host stops playing, the PS4 keeps the place too and shows
`HOST STARTET NEU` for up to 60 seconds; when the host starts again, the same
player slot comes back. The RTT shown is measured by the guest's own
ping/pong, and leaving first releases the virtual controller so no button
stays pressed on the host.

Like the other Play Together clients, the PS4 reports its picture numbers to the
host every two seconds (frames drawn, dropped, late, decode time, stalls,
keyframe waits), so the host's guest panel shows how the PS4 side is doing.

The controller path matches the other Play Together clients: all buttons, both
sticks, L2/R2 pressure, up to two touch fingers and the DS4 motion sensors (gyro
in rad/s, acceleration in g) go to the guest's virtual controller. Rumble comes
back to the DS4, and so does the light bar: it first shows the player color
(2 red, 3 green, 4 pink) and then follows whatever color the game sets on
the PS5. Motion-dependent games therefore work without another client.

The guest path uses complete binary WebSocket messages from the host:

- kind `0` video codec header (Annex-B), `1` video access unit;
- kind `3` audio header, `4` Opus frame (2-byte big-endian frame index first).

H.264 and HEVC Main are decoded by the console's hardware decoder
(`libSceVideodec2`) in 1920x1080 BGRA, including 1080p60. The HEVC path uses
codec type 974921, level 4.1, a six-frame DPB and 64-pixel alignment; the
client advertises `caps.hevc` only after a real decoder probe. If the hardware
module or an HEVC setup step is unavailable, the app falls back to FFmpeg
software decoding and asks the host for a keyframe. The guest cannot negotiate
the codec, so the host's choice wins; H.264 remains the safest 1080p60 path.

The hardware path uses four NV12 framebuffers, a cacheable ONION (or
WB_GARLIC) alias, `sceGnmFlushGarlic` and an SSE2 BT.601 converter. A 720p
host picture is scaled to the fixed 1920x1080 UI; 1080p is converted 1:1 and
the decoder's 1088-row macroblock padding is cropped to 1080.

### Nearby hosts (LAN discovery)

**IN DER NÄHE** sends the engine's own discovery probe
(`PS5UPLOAD_PLAY_DISCOVER v1`, padded to 512 bytes) to UDP 19261 on the
limited broadcast address and on every interface's broadcast address. The
answer carries the host name, HTTP port, engine version, a short id and the
number of open rounds. The PS4 accepts only datagrams from the discovery port,
validates the port, deduplicates by id and lists up to 16 hosts. After the
first three-second scan it keeps probing every five seconds, drops a host that
has not answered for 20 seconds, and keeps the selection on the same engine id
when the list changes. A failed search socket is retried every three seconds.
A host with zero open rounds is shown but not joined; the host must open a
round first. Hosts without discovery, hosts in another network and older
engines still work through **HOST-ADRESSE** or **QR-IMPORT**.

### From anywhere

The address field accepts IPv4, IPv6 and DNS names (for example a DDNS name),
plus an optional port. IPv6 literals use brackets: `[2001:db8::1]:19113`. The
client tries every address the resolver returns.

1. **TLS/WSS (recommended).** When the host publishes a public HTTPS endpoint,
   enter `https://host.example.com` or `wss://host.example.com`; port 443 is
   used automatically. The PS4 verifies the certificate against the bundled CA
   store, sends SNI and maps a reverse-proxy prefix to `/api/join/ws`. A
   complete join link can be pasted as well.
2. **Port forwarding.** Forward `19113/TCP` to the PC or phone running the
   Play Together Host and enter the public address. Plain `ws://` is not
   encrypted; use it only on a trusted network.
3. **VPN.** Put the PS4 and the host on the same VPN network. This avoids an
   open port.

The six-character invite code, the 32-character invite key or a full invite
link from the host panel still identify the round; the host confirms the guest.
The address is stored, so the next join only needs **BEITRETEN**.

**QR import:** the join screen can scan the host QR code with a PS4 camera
(CUH-ZEY1/ZEY2) and shows a live preview. Without a camera, put
`playtogether-join.png` (or `.jpg`, `.jpeg`, `.bmp`) on a USB stick and press
**X**.

The guest protocol follows Play Together 13.1.x (reference: release v13.1.4)
and keeps using `/api/join/ws`, so the current host accepts it without a
protocol change. The hello identifies the client as `ps4` / `playtogether` and
advertises HEVC only after the hardware probe succeeded, so the host's guest
panel can warn before a silent stutter. WebRTC (ICE/DTLS/SCTP) is still not
part of the PS4 client.

## Games library (LAN PS5)

The **SPIELE** card lists the games installed on a PS5 that is already paired
for LAN Remote Play and starts or closes them without touching the PC or
phone after the host is running:

1. Start the Play Together Host on the PS5 and enable **LAN access**. Without
   it, port `9180` stays closed.
2. Pair the PS5 once under **REMOTE PLAY → HOSTS → + PS5 IM LAN HINZUFUEGEN**.
   PSN/internet entries are not offered here because the games API is only
   reachable on the LAN.
3. Open **SPIELE**. `X` starts the selected game, `DREIECK` closes the running
   game after a confirmation, `QUADRAT` reloads, `L1/R1` switches between
   saved LAN PS5s and `O` goes back. Up/down repeat when held, so long lists
   stay reachable. The header shows which game is running on the PS5.

The app talks directly to the host's games API with the short-lived token from
`GET /api/token`; the token is never written to disk. This path does not need
the host's loopback-protected allow-list. The library has no game icons; system
apps (`NPXS…`) and invalid title IDs are filtered out. Closing a game is a
kill: unsaved progress in the game can be lost.

Readable errors cover the common cases: PS5 not reachable or host not
started, `403` with LAN access off, `401` with a stale token (restart the
host), `409` when another game is already running, `503` while the host
is still starting, and `404` when the host is too old to know the route.

## Remote Play

The Remote Play mode uses the same controller path as the join client:

- LAN pairing with the eight-digit PIN, wake-on-LAN, H.264 hardware decode
  (software fallback), Opus audio, DS4 input, 720p/1080p at 30/60 fps.
- Both touch fingers are forwarded with their DS4 finger IDs and scaled to the
  PS5 touchpad, and the DS4 gyro/acceleration/orientation values go into the
  controller state.
- Rumble and the game's LED color come back to the DS4; without a game color
  the player color is used, and a motion-reset request resets the DS4
  orientation. Disconnecting the controller sends a neutral state.
- PSN/internet streaming through libchiaki's holepunch transport: PSN device
  list, console DUID storage, token refresh and session start.
- PSN token import from `/data/ps4remoteplay/psn_token.txt` (there is no PSN
  login inside the app).
- Visible PSN preflight screen and an automatic, visible LAN fallback when the
  PSN start fails.

## Scope

**In scope:** joining a running Play Together round as a guest, Remote Play
streaming/Play from the PS4 to a PS5, and listing, starting and closing games
on a LAN PS5 through the Play Together Host.

**Out of scope for this client:** uploads, the file browser, game conversion,
and creating invites/QR codes. Those host functions stay in the Play Together
Host app. The PS4 app must not grow a dependency on them, and it does not use
the PS4 browser.

## Acceptance checks

Tester checklist (expected behavior, report details, log mapping):
[TESTER-CHECKLISTE.md](TESTER-CHECKLISTE.md).

1. **Play Together:** host on a PC/phone is playing, PS4 joins with
   address and name, host approves, video and sound come up, DS4 controls the
   guest slot (including both touch fingers and motion), rumble and the
   light-bar color work, leaving and rejoining works. H.264 **1080p60 is
   required** (the log must say `H.264-Hardwaredecoder aktiv`); then test
   720p60 and, optionally, HEVC (hardware when the probe succeeds, otherwise
   the software fallback). Repeat over a DNS/public address or an `https://`
   host when one is available.
   Then stop and restart the host's game within 60 seconds: the PS4 must show
   `HOST STARTET NEU` and return to the same player slot by itself.
2. **Remote Play LAN:** pair the PS5, start it with `X`, play for 10 minutes:
   video, sound, controller, no crash, no growing decoder backlog.
3. **Remote Play PSN:** copy the PSN token, enter the account ID, mark the PS5
   under `PSN-GERAETE / INTERNET` and start it. The preflight must show all
   required checks as `OK` (a missing refresh token is `OPTIONAL`), then the
   stream must come up over PSN without a LAN route.
4. **PSN failure → LAN fallback:** the `LAN-FALLBACK` screen must name the LAN
   address, start the stream over LAN after two seconds (or immediately with
   `X`) and leave the PSN entry intact.
5. **Reconnect:** after a dropped network the app must return to the host list
   with a readable error instead of hanging.
6. **Games library:** with a LAN-paired PS5 whose Play Together Host has LAN
   access enabled, `SPIELE` must list the installed games, `X` must start the
   selected game, the running banner must name it and `DREIECK` must close it.
   `QUADRAT` must reload and `L1/R1` must switch between LAN PS5s. Disable LAN
   access and confirm a readable `LAN-ZUGRIFF ... AUS` error instead of a
   hang; start a second game while one runs and confirm the `409` message.

If something fails, send `/data/ps4remoteplay/rp.log`. It contains the
`[app]`, `[join]`, `[pair]`, `[psn]` and `[chiaki]` lines and the on-screen
error texts; tokens are redacted before writing. The kernel log is only needed
for a hard crash.

## Layout

```
ps4/
  app.h, main.cpp, ui.h        app state, screens and UI
  join.cpp/.h                  Play Together guest (WebSocket, video/audio, pad)
  minion.cpp/.h                PS5 games library, launch and close over :9180
  backend.cpp/.h               chiaki session, LAN and PSN holepunch
  psn.cpp/.h                   token file, refresh, PSN device list
  log.cpp/.h                   rp.log, timestamps and token redaction
  storage.cpp/.h               host/settings files
  video.cpp/.h                 decoder queue, software fallback, BGRA output
  hwdec.cpp/.h                 libSceVideodec2 H.264 hardware decode (NV12)
  cacert.pem                   CA bundle copied into the PKG
  psn/                         AIA stub and miniupnpc headers
  sce_sys/icon0.png            PS4 home-screen icon
  sce_sys/pic0.png, pic1.png   PS4 start-screen artwork
  tools/build.py               ELF/FSELF/PKG build and verify
```

## Building

The PS4 toolchain and prebuilt dependencies are intentionally not committed.
You need:

- OpenOrbis PS4 toolchain with `link.x`, `create-fself`, `create-gp4`,
  `PkgTool.Core.dll` and the PS4 libraries;
- libchiaki-ng source and a build produced with the PS4 settings used by this
  app, including the PSN/holepunch objects;
- nanopb output for `takion.proto`;
- PacBrew libraries for `avcodec`, `swscale`, `swresample`, `avutil`, `opus`,
  `mbedtls`, `zlib`, `json-c` and a libcurl with the WebSocket API;
- Python 3 with `ziglang` (or `zig` on `PATH`).

The defaults are `<repo>/.tmp/...`, matching the build tree used while this
client was developed. Override them when the dependencies live elsewhere:

| Variable | Meaning |
|---|---|
| `PS4_REMOTE_PLAY_DEPS` | Base directory for the dependencies (default `.tmp`) |
| `PS4_SDK_DIR` | OpenOrbis SDK root (default `<deps>/../ps4sdk`) |
| `PS4_CHIAKI_SRC` | libchiaki-ng source tree |
| `PS4_CHIAKI_BUILD` | libchiaki object/build tree |
| `PS4_CHIAKI_PB` | Generated nanopb files |
| `PS4_PACBREW` | PacBrew `usr` directory |
| `PS4_PSN_BUILD` | Object directory for the PSN helper objects |
| `ZIG` | Path to the Zig executable |

The libcurl must have been built with the CA path compiled in:

```text
-DCURL_CA_BUNDLE=/data/ps4remoteplay/cacert.pem
```

and with `HAVE_STROPTS_H` disabled in its generated `curl_config.h`; the
OpenOrbis `stropts.h` conflicts with the FreeBSD header. See
[PSN.md](PSN.md#build) for the full dependency notes.

Check and build:

```bash
python ps4/tools/build.py check
python ps4/tools/build.py build
python ps4/tools/build.py verify ps4/dist/PlayTogether-BREW00091.pkg
```

or through the repository Makefile:

```bash
make ps4-check
make ps4-build
```

The build creates:

- `ps4/dist/PlayTogether-BREW00091.pkg` – installable package;
- `ps4/dist/PlayTogether-BREW00091.elf` – debug/ELF-loader artifact;

The PKG contains `icon0.png`, `pic0.png` and `pic1.png` from `ps4/sce_sys/`.
`ps4/build/` and `ps4/dist/` are ignored by Git.

## Installing and running

1. Install the PKG on the PS4 (jailbreak/HEN, firmware supported by the
   OpenOrbis build).
2. **Play Together:** start Play Together on a PC/phone in the same LAN, open
   a round, enter the host address on the PS4 and join.
3. **Games library:** start the Play Together Host on the PS5, enable LAN
   access, pair the PS5 once under **REMOTE PLAY → HOSTS**, then use
   **SPIELE** to start and close games.
4. **Remote Play LAN:** put the PS5 in the same LAN and pair it once with the
   PS4 app (PS5 IP and the eight-digit PIN).
5. **Remote Play PSN:** copy the access and refresh token to
   `/data/ps4remoteplay/psn_token.txt` and enter the Base64 PSN account ID in
   the settings. Then choose `PSN-GERAETE / INTERNET`, select the PS5 and
   start it from the host list.
6. Keep the token file private (`0600`); do not run chiaki-ng and this app
   against the same rotating refresh token at the same time.

## Not implemented

No host-side Play Together features (invites, QR codes, uploads or
conversion); the PS4 can start and close games on a LAN-paired PS5 but cannot
create a Play Together round. The games library has no icons and works only
over the LAN. No PSN login inside the app, no HDR, no DualSense haptics or
adaptive triggers, no microphone and no in-app update. Internet join is TLS/WSS
to a host with a public HTTPS endpoint, plain `ws://` with a forwarded port, or
a VPN; peer-to-peer WebRTC (ICE/DTLS/SCTP) is not part of the PS4 client. QR
import exists, while invite and QR creation stay in the Play Together Host.
H.264 and HEVC Main are hardware-decoded when the decoder probe succeeds;
FFmpeg software decoding is the fallback.

## Licence

The native client links libchiaki-ng and is distributed under the GNU Affero
General Public License v3.0; the licence text is in
[`../LICENSES/AGPL-3.0.txt`](../LICENSES/AGPL-3.0.txt). The host components are
GPL-3.0-or-later; the combined distribution keeps the AGPL obligations of the
linked library. The CA bundle is the Mozilla CA certificate bundle shipped with curl.
