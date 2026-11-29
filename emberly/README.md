# emby_ps4 / Emberly (PS4 client for Emby)

Emberly 2.4.1 is a fork of [Playfin](https://github.com/LowganDev/PlayfinPS4) 2.3.1, a native GoldHEN client for Jellyfin (GPL-3.0). It has been ported so it also talks to **Emby 4.x** servers. Jellyfin servers still work.

The fork keeps all of Playfin's features: movies, TV, and music with a queue that keeps playing while you browse; search; direct play of H.264, HEVC, VP9 and AV1 up to 1080p, with a server transcode as the fallback; resume and played status; subtitles and audio tracks; and downloads.

![Emberly home screen](screenshots/1-home.jpg)
*(Rendered by the Linux test build against a fake server, not a console capture.)*

In this folder: `IV0001-EMBR00001_00-EMBERLYPS4000000.pkg` is the app, `emberly_bgm.prx` is the optional in-game music plugin ([README-GAME-MUSIC.md](README-GAME-MUSIC.md)), and `source/` is the full source of the fork, with Playfin's own README, changelog and licences. `emberly-changes.patch` shows every code change made to Playfin 2.3.1, as six commits. It is text only: changed fonts and images are listed but left out, and the files themselves are in `source/`.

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

## New in 2.4.4

- Pictures: a song, album, season or anything else without a picture of its own now shows the one Emby's own apps
  show (its album's, the borrowed one, its parent's or series', else its backdrop). The first pictures that fail are
  written in `/data/Emberly/playfin.log` with the reason.
- On the PS4 home screen the app is now called **emby_ps4**, with an Emby-style icon. The title ID and data folder
  are unchanged, so it installs over Emberly and keeps your servers, settings and game music.

## New in 2.4.3

- Emberly is the remote for music in games. Pick a song, album, playlist or place in Emberly, go back to the
  game, and the game plays exactly that (plugin 1.09). Back in Emberly, the music goes on where the game had it.
- The server's certificate is read again each time Emberly starts, so a renewed one works with game music too.

## New in 2.4.2

- Music in games now works with Emby: Emberly tells the server which file of each song to play (Emby refused the
  plugin before). The plugin (1.06) plays MP3, FLAC and WAV. Update both the PKG and `emberly_bgm.prx`.

## New in 2.4.1

- **Music sort and filters.** Albums, Songs, Artists and Playlists each have Sort (Name, Artist, Album, Date added, Year, Rating, Most played, as fits the tab), Ascending/Descending and Filter (All, Unplayed, Favorites). Each tab keeps its own choice.
- **Game music certificates.** Emberly reads the server's certificates for the plugin over a new connection every time (a reused one reports none), so `game-music-ca.pem` is written on the first try.

## Look

The default theme, **Emby**, follows Emby's own apps:
- near-black grey with a soft gradient
- Emby green as the accent, with a green ring on the focused card and a green underline on the current tab
- Noto Sans, and a lowercase "emberly" wordmark with a green "e"
- Home starts with **My Media** (your libraries), then Continue watching, Next up and Latest

**Ember** (warm charcoal and orange, with a spotlight of the focused item) and Playfin's own themes are still in
Settings › Theme.

## Music while you play games

Emberly comes with a GoldHEN plugin, `emberly_bgm.prx`. Leave Emberly with music playing, start a game, and the same
queue plays on from the same spot. Hold **L3 + R3** in the game to control it:
- let go to play or pause
- D-pad right or left for the next or previous track
- D-pad up or down for the volume

To install it, copy `emberly_bgm.prx` to `/data/GoldHEN/plugins/` and add this to `/data/GoldHEN/plugins.ini`:

```ini
[default]
/data/GoldHEN/plugins/emberly_bgm.prx
```

The plugin checks your server's HTTPS certificate and uses a sign-in of its own, which shows up in Emby's
dashboard under Devices as **Emberly game music**. You can revoke it there without signing Emberly out. Details,
limits and how it works are in [README-GAME-MUSIC.md](README-GAME-MUSIC.md).

## Music extras

- **Play next** and **Add to queue** on albums and playlists, and Play next on a single track (the Options button).
- Search finds artists on Emby too (Emby keeps them out of its item search, so Emberly also asks `/Artists`).

## Install on the PS4

1. Copy `IV0001-EMBR00001_00-EMBERLYPS4000000.pkg` to the console, either to a USB drive or by GoldHEN FTP (port 2121) into `/data/pkg/`.
2. Go to **Settings › Debug Settings › Game › Package Installer** and install it.
3. Optional: install the in-game music plugin (above).
4. Start **Emberly**, choose to add a server, and enter your proxy address, for example `https://emby.example.com`. Then sign in with your Emby username and password.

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
