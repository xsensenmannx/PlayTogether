# Changelog

Play Together for PS4 and PS4 Pro. The detailed console changelog is in
[ps4/CHANGELOG.md](ps4/CHANGELOG.md).

## 0.6.4

- **A waiting join can be cancelled.** Before the first picture, **O** now ends
  the attempt with a visible hint, instead of leaving the player in a two-minute
  wait when the host does not answer.
- **WebRTC video tracks are explained.** If the host announces the picture as a
  WebRTC track, the app ends the attempt with a plain German message and points
  to the host's direct LAN address, instead of spinning forever.
- **The latency figure shows its quality.** The stream's RTT is green up to
  40 ms, yellow up to 90 ms and red above that, so a poor link is visible at a
  glance.
- **Codec warnings stay visible.** If the host reports that its stream uses
  HEVC or HEVC Main10/HDR, which the PS4 cannot show, a red note names the
  problem and asks the host to switch to H.264; the note disappears when the
  host clears the warning.
- **Host components synchronised with upstream v13.1.4 (engine 13.1.3).**
  This brings the upstream game-library fixes, website statistics and bug-report
  improvements, without changing the PS4 join protocol.
- Version 0.6.4, package version 01.13.

## 0.6.3

- **Long join links stay readable.** The address row and the keypad now show
  the end of a long link, so the host path and invite key remain visible; the
  home-screen reminder is clipped to the screen instead of running past it.
  Long host names, paths and the displayed endpoint no longer stop at 64, 80 or
  160 characters.
- **Path spelling no longer matters.** `/JOIN`, `/API/JOIN/WS` and mixed case
  are normalised to the route the host serves, and a link ending in
  `/api/join` now becomes `/api/join/ws` instead of the wrong double path.
- **Profile notes from the PS5 are in German.** If the PS5 cannot use the
  profile the host chose, the stream shows a clear German status
  (`signed_out`, `owner`, `old_helper`, `starting`, `unavailable`, `unknown`,
  `failed`) instead of the host's internal word. Watching and paused states
  are translated too, and a Play Rooms removal (`removed`) has its own
  message.
- Version 0.6.3, package version 01.12.

## 0.6.2

- **The host list stays live.** While the join screen is open, the nearby
  search keeps asking every five seconds instead of stopping after the first
  scan. Hosts that stop answering disappear after 20 seconds, the count on
  **IN DER NAEHE** follows along, and the selection stays on the same host when
  the list changes. A failed search socket is retried every three seconds.
- **Complete join links can be typed.** The address keyboard now offers lower
  and upper case plus the URL characters, and long links are no longer cut off
  at 95 characters. The field shows the end of a long link, so the host path and
  invite key stay visible.
- **The several-rounds notice points to the right field.** It asks for the code
  or a full invite link under **HOST-ADRESSE**, instead of suggesting a link in
  the short-code field.
- Version 0.6.2, package version 01.11.

## 0.6.1

- Host components synchronised with upstream v13.1.2 (engine 13.1.1): the
  Play Together controller-refusal notice, passing the controller to a friend
  while the host watches, the rooms status line, DualShock 4 light-bar colours
  and the current Tailscale and USB-adapter fixes. The `/api/join/ws` guest
  path is unchanged, so the PS4 joins current hosts without a protocol change.
- The join setup now searches nearby hosts while it is open and shows their
  number on the **IN DER NAEHE** row, including how many have an open round.
  Opening the list keeps fresh answers instead of starting over.
- A discovered host with several open rounds now opens the code field with a
  note, instead of sending a join that the host has to refuse.
- When the PS5 keeps refusing the guest's virtual controller, the stream shows
  a red warning that the presses do not reach the game.
- Wrong short codes and unknown friend passes have their own plain-German
  messages.
- Version 0.6.1, package version 01.10.

## 0.6.0

- **Nearby hosts on the console:** the PS4 join screen now discovers Play
  Together hosts on the local network over UDP 19261, using the engine's own
  probe and answer format. It lists the host name, address, version, open
  rounds and whether the host knows this PS4; one press joins the selected
  host. This is the same discovery path the Play app uses on PS5, PC and
  phone.
- The join setup grows to six rows (address, nearby, guest name, code, QR,
  join) and clips long addresses cleanly. Host names are transliterated to the
  PS4 font, and the home screen points to the nearby search.
- The `key` refusal now tells the guest that the host needs a valid invite
  link or code.
- Version 0.6.0, package version 01.09. Host components remain at upstream
  version 13.0.21.

## 0.5.0

- Host components synchronised with upstream v13.0.22 (engine 13.0.21): the
  join signal, relay and bridge routes, the rooms page with private-room cards,
  the controller, DualSense light-bar and mouse fixes, the Tailscale failover,
  the faster USB-adapter uploads with read-back checks, the screenshot/clip
  downloads and the PS5 Play package handling are included. The existing
  `/api/join/ws` path stays available, so the PS4 client joins the current host
  without a protocol change.
- Internet join over TLS: `https://` and `wss://` addresses, port 443,
  certificate verification against the bundled CA store, SNI and prefixed
  reverse-proxy paths are supported. The client derives `/api/join/ws` from a
  host or join link automatically.
- Join addresses may be IPv4, IPv6 or DNS names. IPv6 literals use the usual
  bracket form, for example `[2001:db8::1]:19113`, and the client tries every
  address the resolver returns.
- Hardware HEVC: libSceVideodec2 is initialised for HEVC Main with the required
  extra configuration, 64-pixel alignment and a six-frame DPB. The hello
  advertises `caps.hevc` only after a real decoder probe succeeds; FFmpeg
  software decoding remains the fallback.
- QR import on the console: the join screen scans a host QR code with the PS4
  camera and shows a live preview. Without a camera, `playtogether-join.png`
  (or `.jpg`/`.bmp`) on a USB stick is decoded instead.
- New join setup with five rows, QR status and clearer internet guidance.
- Licence and credits are now consistent: the host components are
  GPL-3.0-or-later, and the native PS4 client is AGPL-3.0 because it links
  libchiaki-ng. The legal notice, licence overview and source links use the
  Play Together name and the current repository.
- Version 0.5.0, package version 01.08. Host components remain at upstream
  version 13.0.21.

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
