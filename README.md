# Play Together

<p align="center">
  <img src="ps4/sce_sys/icon0.png" alt="Play Together icon" width="112" />
</p>

<p align="center">
  <b>Play Together for PS4 and PS4 Pro</b><br />
  Join a round as a guest, stream Remote Play from a PS5, and start or close
  games on a LAN PS5.
</p>

<p align="center">
  <a href="https://github.com/xsensenmannx/PlayTogether/releases/latest"><img alt="release" src="https://img.shields.io/github/v/release/xsensenmannx/PlayTogether?display_name=tag&sort=semver&color=4f8cff" /></a>
  <a href="LICENSE"><img alt="license" src="https://img.shields.io/badge/license-GPL--3.0_--_AGPL--3.0-green" /></a>
  <img alt="platforms" src="https://img.shields.io/badge/platforms-PS4_·_PS4_Pro_·_PC_·_Android_·_iPhone-lightgrey" />
  <img alt="version" src="https://img.shields.io/badge/console-0.6.3_·_01.12-4f8cff" />
</p>

<p align="center">
  <img src="ps4/screenshots/play-together-home.png" alt="Play Together start screen" width="920" />
</p>

<p align="center">
  <i>Start screen preview, rendered from the app's own UI layout. A hardware
  screenshot follows after the console test.</i>
</p>

## Download

| File | Use |
|---|---|
| [`PlayTogether-BREW00091.pkg`](https://github.com/xsensenmannx/PlayTogether/releases/latest) | Install on the PS4 or PS4 Pro. Title ID `BREW00091`. |
| `PlayTogether-BREW00091.elf` | Debug ELF for an ELF loader. |
| `SHA256SUMS.txt` | Checksums for the download. |

The PKG is the normal installation. The ELF has no home-screen entry, icon or
installer and is only for development.

## What it does

- **Play Together.** Join a round hosted on a PC or phone as guest 2–4, over
  the LAN or through the host's public HTTPS endpoint. Video, Opus audio, DS4
  input, touch, motion, rumble and the light bar run on the PS4. The join
  screen accepts IPv4/IPv6 addresses, DNS names, a full link or a QR code, and
  finds Play Together hosts on the same network over UDP 19261 while keeping
  the list and open-round counts current; H.264 and HEVC use the PS4 hardware
  decoder when available.
- **Remote Play.** Stream directly from a PS5 over LAN or PSN, with 720p or
  1080p at 30 or 60 FPS, hardware H.264 and a visible LAN fallback.
- **Games.** Open the library of a LAN PS5, start a game, close it, and see
  which title is running. The list refreshes on demand.
- **One controller path.** Both sticks, L2/R2 pressure, two touch fingers,
  gyro, acceleration, rumble and the player colour are forwarded. Leaving a
  stream releases the virtual controller so no button stays pressed.

The console app is a client only. Hosting, uploads, file management, game
conversion and invite creation stay on the PC or phone.

## Quick start

1. Install `PlayTogether-BREW00091.pkg` on a jailbroken PS4 or PS4 Pro.
2. Start **Play Together** on the PC or phone and open a round.
3. On the PS4, open **PLAY TOGETHER** and press **X** on a host under
   **IN DER NÄHE**. The list updates by itself; **Quadrat** searches
   immediately.
4. Without discovery, enter the host address under **HOST-ADRESSE** and choose
   **BEITRETEN**. A complete join link works there too.
5. Or choose **QR-IMPORT** and hold the PS4 camera to the host QR code. Without
   a camera, put `playtogether-join.png` on a USB stick and press **X**.
6. Confirm the guest on the host. The stream starts automatically.

For internet rounds the host needs a public HTTPS/WSS endpoint; enter its
`https://…` or `wss://…` address, or scan the host's join QR code. The PS4
verifies the certificate against the bundled CA store.

For Remote Play, pair the PS5 once with its LAN IP and the eight-digit PIN from
**Settings → System → Remote Play → Link Device**. For the games library,
start the PS5-side Play Together service, enable **LAN access**, and pair the
PS5 once for LAN Remote Play.

Leave a stream with **L1 + R1 + Options**. The full German walkthrough is in
[ps4/BENUTZERANLEITUNG.md](ps4/BENUTZERANLEITUNG.md).

## Screens and controls

| Screen | What you do |
|---|---|
| **PLAY TOGETHER** | Find a host nearby, enter its address, guest name and optional code, or scan a QR code; join. |
| **REMOTE PLAY** | Pair and start a LAN or PSN PS5. |
| **SPIELE** | Browse, start and close games on a LAN PS5. |
| **EINSTELLUNGEN** | Resolution, frame rate, bitrate, volume and PSN account. |

- **X** opens, confirms or starts.
- **O** goes back or closes the app.
- **Left/Right** selects a card or changes a setting.
- **Up/Down** moves through lists.
- **Options** opens the settings.
- **Triangle** pairs or removes a host, or closes a game.
- **Square** refreshes a list.
- **L1/R1** switches hosts; with **Options** it leaves a stream.

## Build

The PS4 client needs the OpenOrbis toolchain and the prebuilt media libraries.
The host app and PS5-side service are built from the same repository.

```bash
make ps4-check
make ps4-build
python ps4/tools/build.py verify ps4/dist/PlayTogether-BREW00091.pkg
```

The full dependency list, build variables and layout are in
[ps4/README.md](ps4/README.md). Host builds use the root `Makefile`
(`make help` lists every target).

## Project layout

| Path | Purpose |
|---|---|
| `ps4/` | Native PS4/PS4 Pro client: UI, join client, Remote Play, games library. |
| `client/` | Host app for PC, phone and browser. |
| `engine/` | Host service: sessions, transfers and the local API. |
| `payload/` | PS5-side service used by Remote Play and the games library. |
| `docs/` | Technical reference and the archived upstream notes. |

## Status

The PKG structure, artwork, ELF link, hardware H.264/HEVC path and games client
compile, and the host checks pass. Host and engine code are synced to upstream
v13.1.2 (engine 13.1.1); the PS4 client keeps the compatible `/api/join/ws`
path. The WSS and QR paths are covered by build and
offline decoder checks. **Nothing in this release has been run on real PS4
hardware yet**, so HEVC probe timing, camera capture and TLS handshakes still
need a console test. If something fails, send the PS4 model, firmware, GoldHEN
version, the exact screen text and `/data/ps4remoteplay/rp.log`. Tokens are
redacted before the log is written.

The tester checklist is in
[ps4/TESTER-CHECKLISTE.md](ps4/TESTER-CHECKLISTE.md). Release notes are in
[ps4/CHANGELOG.md](ps4/CHANGELOG.md).

## Known limits

- The native internet path is TLS/WSS to a host that publishes a public HTTPS
  endpoint. Peer-to-peer WebRTC (ICE/DTLS/SCTP) is not part of this client yet;
  a host without a public endpoint still needs a VPN or a tunnel.
- QR import needs the PS4 camera or a USB image. Camera capture and HEVC
  hardware decoding are compiled but not yet verified on console hardware.
- No game icons, uploads, file browser, conversion or invite creation inside
  the PS4 app.
- The games library works over LAN only, not over PSN.
- No HDR, DualSense haptics or adaptive triggers, microphone or PSN login in
  the console app.

## Licence

The host components are free software under the GNU General Public License
v3.0 or later; see [LICENSE](LICENSE). The native PS4 client links
libchiaki-ng and is distributed under the GNU Affero General Public License
v3.0; see [LICENSES/AGPL-3.0.txt](LICENSES/AGPL-3.0.txt). The combined
distribution keeps the AGPL obligations of the linked library. Third-party
notices and licence texts are in [LICENSES/](LICENSES/). The CA bundle is the
Mozilla CA certificate bundle shipped with curl.

## Credits

Play Together builds on open-source work by other people: libchiaki-ng for the
Remote Play streaming code, the OpenOrbis PS4 toolchain, and the libraries and
assets listed in [LICENSES/](LICENSES/). The full source of every release is in
this repository at that release's tag.
