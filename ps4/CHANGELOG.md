# Play Together (PS4) changelog

The native PS4/PS4 Pro client. Host and desktop/phone app versions are in the
top-level [CHANGELOG.md](../CHANGELOG.md).

## 0.6.4

- **A waiting join can be cancelled.** Before the first picture, **O** ends the
  attempt and shows **DU VERLAESST DIE RUNDE...**, instead of leaving the player
  in a two-minute wait when the host does not answer. The hint is on the join
  screen.
- **WebRTC video tracks are explained.** If the host announces the picture as a
  WebRTC track, the app ends with a plain German message and points to the
  host's direct LAN address under **HOST-ADRESSE**, instead of spinning forever.
- **The latency figure shows its quality.** The stream's RTT is green up to
  40 ms, yellow up to 90 ms and red above that.
- **Codec warnings stay visible.** If the host reports HEVC or HEVC
  Main10/HDR, which the PS4 cannot show, a red note stays above the controls
  and names the problem; it asks the host to switch to H.264 and disappears
  when the host clears the warning.
- **Host components synchronised with upstream v13.1.4 (engine 13.1.3).**
  The PS4 join protocol is unchanged.
- Version 0.6.4, package version 01.13.

## 0.6.3

- **Long join links stay readable.** The address row and the keypad show the
  end of a long link, keeping the host path and invite key visible. The
  home-screen reminder is clipped to the screen instead of running past it.
  Host names, paths and the displayed endpoint now use the full address field
  instead of stopping at 64, 80 or 160 characters.
- **Path spelling no longer matters.** `/JOIN`, `/API/JOIN/WS` and mixed case
  are normalised to the route the host serves. A link ending in `/api/join`
  now becomes `/api/join/ws` instead of the wrong `/api/api/join/ws`.
- **Profile notes from the PS5 are in German.** A chosen profile that the PS5
  cannot use now shows a plain German status for `signed_out`, `owner`,
  `old_helper`, `starting`, `unavailable`, `unknown` and `failed` instead of
  the host's internal word. Watching and paused states are translated, and a
  Play Rooms removal (`removed`) has its own message.
- Version 0.6.3, package version 01.12.

## 0.6.2

- **The nearby list keeps searching.** After the first three-second scan, the
  PS4 asks every five seconds in the background. The count on **IN DER NAEHE**
  stays current, a host that stops answering disappears after 20 seconds, and
  the selection follows the same host by its engine id instead of jumping when
  the list changes. **Quadrat** still searches immediately.
- **Search failures recover themselves.** If the discovery socket cannot be
  opened, the app retries every three seconds while the join screen is open.
- **Full join links can be entered.** The address keyboard has lower and upper
  case and URL characters (`/`, `:`, `#`, `?`, `=`, `&`, `_`, `%`, `@`), and a
  long link is no longer truncated after 95 characters. The input line shows
  the end of the link, keeping the host path and invite key visible.
- **The several-rounds hint is accurate.** It now says to enter the code or put
  a full invite link under **HOST-ADRESSE**, because the short-code field only
  takes a code or 32-hex key.
- Version 0.6.2, package version 01.11.

## 0.6.1

- **The join setup searches while it opens.** **IN DER NAEHE** now shows how
  many hosts answered and how many have an open round before the list is
  opened; fresh results are kept, so the list appears without a new wait.
  **Quadrat** still searches again.
- **Several open rounds are handled up front.** When a discovered host runs
  more than one round, the PS4 opens the join setup with the address filled in
  and the code field selected, with a clear note. Earlier this join was sent
  without a code and had to be refused.
- **A refused controller is visible.** When the PS5 keeps rejecting this
  guest's virtual controller (the host reports `pad_refused`), the stream shows
  a red warning that the presses do not reach the game, instead of leaving the
  player guessing.
- **More refusals in plain German.** A wrong short code and an unknown friend
  or return pass now say what happened instead of the general refusal.
- Host components synchronised with upstream v13.1.2 (engine 13.1.1),
  including the Play Together controller-refusal notice, passing the controller
  to a friend, the rooms status line and the Tailscale and USB-adapter fixes.
- Version 0.6.1, package version 01.10.

## 0.6.0

- **Hosts in der Nähe:** the join setup now finds Play Together hosts on the
  same network. The PS4 sends the engine's own discovery probe to UDP 19261
  (limited broadcast plus every interface broadcast), reads the JSON answer
  and lists host name, address, engine version, open rounds and whether the
  host already knows this PS4. **X** joins the selected host, **Square**
  searches again, **O** goes back. No address has to be typed.
- Discovery is deliberately conservative: the 512-byte probe is padded, only
  datagrams from UDP 19261 are parsed, the answer port must be valid, and the
  list is capped. Hosts without discovery, hosts in another network and older
  engines remain reachable by address or QR code.
- The join setup now has six rows: address, nearby hosts, guest name, code, QR
  import and join. Long addresses are clipped to the card instead of running
  into the edge. With no saved address the screen focuses **IN DER NÄHE**, and
  the home screen points to it.
- Host names from the engine are transliterated to the PS4 font (UTF-8 umlauts
  and common Latin letters), and a console the host knows is shown by its name
  there.
- The `key` refusal now explains that the host needs a valid invite link or
  code, which is the usual answer when several rounds are open on one host.
- Version 0.6.0, package version 01.09.

## 0.5.0

- **WSS/TLS:** `https://` and `wss://` join addresses now work. TLS 1.2+ with
  CA verification, SNI and port 443; URL paths, reverse-proxy prefixes and
  `/join` links are mapped to the host's `/api/join/ws` endpoint. Plain
  `ws://` stays available for the LAN.
- **HEVC hardware:** the libSceVideodec2 decoder now supports HEVC Main
  (codec type 974921, level 4.1, DPB 6, 64-pixel alignment, required extra
  config). `caps.hevc` is sent only after the decoder probe succeeded; if the
  core or memory setup fails, FFmpeg software decoding remains active.
- **QR import:** new QR row in the join setup. The PS4 camera scans the host
  QR code with a live preview; if no camera is connected, the app reads
  `playtogether-join.png` (or `.jpg`/`.bmp`) from a USB stick.
- Join setup now has five rows with clearer internet and QR hints.
- **IPv6 and latest host:** join addresses may be IPv4, IPv6 or DNS names;
  IPv6 uses `[address]:port`, and every resolved address is tried in order.
  The client was synced against host v13.0.22 and still uses the compatible
  `/api/join/ws` path; the new signal, relay and bridge routes and the rooms
  page are host-side.
- Version 0.5.0, package version 01.08.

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
