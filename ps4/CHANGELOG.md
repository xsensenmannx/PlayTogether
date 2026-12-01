# Play Together (PS4) changelog

The native PS4/PS4 Pro client. Host and desktop/phone app versions are in the
top-level [CHANGELOG.md](../CHANGELOG.md).

## 0.4.4

- Clearer host wording in the join screen, the games-library checks and the
  error messages: the app now says **Play Together Host** instead of payload.
- The home-screen subtitle names Play Together, Remote Play and the games
  library.
- Version 0.4.4, package version 01.07.

## 0.4.3

- Complete Play Together branding on the console: the home screen, join screen,
  games library and every error message now talk about the Play Together Host
  instead of a separate upload app.
- The PS4 app now presents itself as a standalone product. The release no longer
  ships an extra upload-branded ELF alias; the only ELF is
  `PlayTogether-BREW00091.elf`.
- Expanded German user guide with a five-minute quick start, host preparation,
  numbered home-screen cards and a larger troubleshooting section.
- Version 0.4.3, package version 01.06.

## 0.4.2

- New Play Together app icon and matching 1920x1080 start-screen artwork.
- Added a start-screen preview and a detailed German
  [user guide](BENUTZERANLEITUNG.md) with numbered cards, step-by-step
  instructions and troubleshooting.
- The repository and local project directory are now named `PlayTogether`.

## 0.4.1

- The games library now reports a failed `app.db` reply instead of showing an
  empty list, and clears the previous host's "running" marker before a reload.
- The Play Together hello identifies the client as `ps4` / `playtogether`
  (version, no HEVC/Main10/raw pad/timed video), so a 13.x host can warn about
  the codec; the host's `codec_warning` is logged.
- Makefile and README fixes: the correct PKG name, the release download link
  and the PS4 client description.

## 0.4.0

- Games library: paged app database, running status, launch and close over the
  Play Together games API on port 9180, host switching, held-key scrolling and a
  close confirmation.
- Hardware H.264 1080p60, invite links, DNS/public addresses, reconnect and
  resume, controller/touch/motion/rumble/lightbar parity, Remote Play LAN/PSN.
