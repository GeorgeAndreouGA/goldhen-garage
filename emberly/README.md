# Emberly (PS4 client for Emby)

Emberly is a fork of [Playfin](https://github.com/LowganDev/PlayfinPS4) 2.3.1, a native GoldHEN client for Jellyfin (GPL-3.0). It has been ported so it also talks to **Emby 4.x** servers. Jellyfin servers still work.

The fork keeps all of Playfin's features: movies, TV, and music with a queue that keeps playing while you browse; search; direct play of H.264, HEVC, VP9 and AV1 up to 1080p, with a server transcode as the fallback; resume and played status; subtitles and audio tracks; and downloads.

![Emberly home screen](screenshots/1-home.jpg)
*(Rendered by the Linux test build against a fake server, not a console capture.)*

The full source of the fork is in `source/`, with Playfin's own README, changelog and licences. `emberly-changes.patch` shows every code change made to Playfin 2.3.1, as three commits. It is text only: changed fonts and images are listed but left out, and the files themselves are in `source/`. `IV0001-EMBR00001_00-EMBERLYPS4000000.pkg` in this folder is the ready-to-install build.

## What changed for Emby

- **Server detection.** `/System/Info/Public` without a "Jellyfin" ProductName counts as Emby. Emby 4.0 and later is accepted. Jellyfin still needs 10.10 or later.
- **User paths.** Emby uses `/Users/{id}/Views`, `/Users/{id}/Items`, `/Users/{id}/Items/Latest`, `/Users/{id}/Items/Resume`, `/Users/{id}/Items/{itemId}`, `/Users/{id}/FavoriteItems/{id}`, `/Users/{id}/PlayedItems/{id}` and `/Users/{id}` (it has no `/Users/Me`).
- **Auth headers.** Emby requests also carry `X-Emby-Authorization` and `X-Emby-Token`.
- **Stream URLs.** Direct-play, HLS transcode and external subtitle URLs carry Emby's `api_key`, so HLS segment requests are authorized. Jellyfin URLs are unchanged.
- **Jellyfin-only features.** Quick Connect and the intro/credits skip segments are turned off on Emby, and the app doesn't call those endpoints there.
- **LAN discovery.** The app also sends `who is EmbyServer?` on UDP 7359.
- **Server address.** Anything with a scheme works: a subdomain (`https://emby.example.com`), a subpath (`https://example.com/emby`), both (`https://media.example.com/apps/emby`), and any port (`https://example.com:8443/emby`, `http://host:8096`). An address pasted from the browser, such as `…/emby/web/index.html#!/home`, is trimmed back to the server's base. If no port is given, the default port is tried first and Emby's 8920/8096 after that.
- **Name.** The app is called **Emberly**, with its own icon. The title ID is `EMBR00001`, the content ID is `IV0001-EMBR00001_00-EMBERLYPS4000000`, and data lives in `/data/Emberly/`. It installs next to the original Playfin without replacing it.
- **Self-update.** Playfin's update check is turned off, because it would offer Playfin's own packages.

The main files (in `source/`) are `src/jellyfin/client.{hpp,cpp}`, `src/jellyfin/models.*`, `src/jellyfin/store.*`, `src/player/session.cpp` and `src/app/shell/session.cpp`. The tests are in `tests/unit/emby_client_test.cpp`.

## Look

Emberly has its own default theme, **Ember**:
- warm charcoal with film grain and an ember-orange accent (dark text on it)
- Commissioner typeface (with Greek and Cyrillic) and a lowercase "emberly" wordmark
- the focused item's backdrop behind the screen, with a light frame on the focused card in place of a glow
- on Home, a spotlight with the focused item's title, details and story, and Continue watching first

Playfin's other themes are still in Settings › Theme.

## Install on the PS4

1. Copy `IV0001-EMBR00001_00-EMBERLYPS4000000.pkg` to the console, either to a USB drive or by GoldHEN FTP (port 2121) into `/data/pkg/`.
2. Go to **Settings › Debug Settings › Game › Package Installer** and install it.
3. Start **Emberly**, choose to add a server, and enter your proxy address, for example `https://emby.example.com`. Then sign in with your Emby username and password.

## Build it yourself (Linux with Docker)

```sh
cd source
scripts/build-ps4.sh        # needs Docker; output goes to dist/*.pkg
```

The script uses the `xfangfang/pacbrew` image (OpenOrbis toolchain) and Playfin's prebuilt PS4 libraries from its `deps` release (mpv, FFmpeg, curl, mbedTLS, SDL2…). Those are listed in `scripts/ps4/deps.txt`.

To run the tests on Linux, install the dev packages for SDL2, curl, mpv, FFmpeg, harfbuzz and GLES/EGL, then run:

```sh
cd source
cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
```

## Licence

GPL-3.0-or-later, the same as Playfin. See `LICENSE` and `source/THIRD_PARTY_LICENSES`. Original Playfin code © its authors: https://github.com/LowganDev/PlayfinPS4
