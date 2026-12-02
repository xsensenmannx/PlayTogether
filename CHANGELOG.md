# Changelog

Play Together for PS4 and PS4 Pro. The detailed console changelog is in
[ps4/CHANGELOG.md](ps4/CHANGELOG.md).

## Unreleased

- Licence and credits are now consistent: the host components are
  GPL-3.0-or-later, and the native PS4 client is AGPL-3.0 because it links
  libchiaki-ng.
- The legal notice, licence overview and source links use the Play Together
  name and the current repository.

## 0.5.0

- Internet join over TLS: `https://` and `wss://` addresses, port 443,
  certificate verification against the bundled CA store, SNI and prefixed
  reverse-proxy paths are supported. The client derives `/api/join/ws` from a
  host or join link automatically.
- Hardware HEVC: libSceVideodec2 is initialised for HEVC Main with the required
  extra configuration, 64-pixel alignment and a six-frame DPB. The hello
  advertises `caps.hevc` only after a real decoder probe succeeds; FFmpeg
  software decoding remains the fallback.
- QR import on the console: the join screen scans a host QR code with the PS4
  camera and shows a live preview. Without a camera, `playtogether-join.png`
  (or `.jpg`/`.bmp`) on a USB stick is decoded instead.
- New join setup with five rows, QR status and clearer internet guidance.
- Version 0.5.0, package version 01.08.

## 0.4.4

- Clearer host wording in the join screen and games-library errors.
- Home-screen subtitle now names all three modes.
- Version 0.4.4, package version 01.07.

## 0.4.3

- Complete Play Together branding on the console: host labels, join screen,
  games library and error texts.
- Standalone project presentation, new repository home page and icon.
- Expanded German user guide with a five-minute quick start.
- Version 0.4.3, package version 01.06.

## 0.4.2

- New app icon and matching 1920x1080 start-screen artwork.
- Start-screen preview and detailed German user guide.
- Repository and project directory renamed to PlayTogether.

## 0.4.1

- Better games-library errors and a cleaner host handover.
- Client hello identifies the PS4 as playtogether.

## 0.4.0

- First PS4 release: Play Together guest, Remote Play and games library.
