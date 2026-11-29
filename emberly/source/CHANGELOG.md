# Changelog

## emby_ps4 2.4.4 (2026-11-29)

- The in-game music plugin is removed, with everything in the app that served it: no game music sign-in, and
  its files in /data/Emberly are deleted at start. Signing out still ends an old game music sign-in.
- Pictures: a song, album, season or anything else without a picture of its own now shows the one Emby's own
  apps show (its album's, the borrowed one, its parent's or series', else its backdrop).
- The app is called emby_ps4 on the PS4 home screen, with an Emby-style icon. Same title id and data folder,
  so it installs over Emberly and keeps your servers and settings.

## Emberly 2.4.3 (2026-11-29)

- Emberly is the remote for music in games: pick a song, album, playlist or place in Emberly, go back to the game,
  and the game plays exactly that (plugin 1.09). Back in Emberly, it goes on where the game music was: the same
  track, place, pause and volume.

## Emberly 2.4.2 (2026-11-29)

- Music in games: Emberly now tells the server which file of each song the game music plugin plays (Emby
  refused it otherwise: "Value cannot be null (Parameter 'mediaSource')"). Plugin 1.06 plays MP3, FLAC and WAV.

## 2.3.1 (2026-11-20)

- Added HDMI-CEC support: you can now use your TV's remote in Playfin without even touching the controller, if
  "Enable HDMI Device Link" is on in the PS4's settings and your TV is compatible.

## 2.3.0 (2026-11-16)

- A whole season marked watched or unwatched in one press: the "Season watched" button on a series.
- Added a light mode, Plein jour, for true psychopaths.
- Fixed: once the update was downloaded, the text of the banner at the top of the settings went past it.

## 2.2.1 (2026-11-11)

- Downloads can be paused and resumed from the Downloads tab (✕ on a download on its way, the hint says which); a
  paused download, or one stopped by closing Playfin, goes on from where it was instead of starting over, on the
  console or a USB drive.
- The order of the downloads waiting can be changed (L1 / R1 in the Downloads tab).
- A message says when a download is finished.
- Subtitles: their size (small to larger) and a dark background behind them, in Settings › Lecture.
- ElegantFin's and Finimalism's cards cast a soft shadow, as in the originals.
- The update packages of versions already installed are removed from /data/pkg at start.

## 2.2.0 (2026-11-11)

- Themes: Settings › Affichage › Thème offers Projecteur and five themes in the style of the Jellyfin community's
  best-known ones (ElegantFin, Ultrachromic, Abyss, Zesty, Finimalism): colours, background, cards, focus, tabs and
  font. The accent colour still goes on top of any theme. The themes' authors are credited in the licences page.
- Seeking shows the picture at the target time above the bar, from the server's trickplay pictures (Jellyfin 10.9
  and later, when the library has them).
- Playback speed in the player's menu, from 0.5× to 2×, kept for the next episode.
- Downloads show the time left (on the film's button and in the Downloads tab) and, in the tab, the speed.
- Fixed: pressing a film's download button while it downloads closed Playfin with an error.

## 2.1.0 (2026-11-10)

- Software update: Settings › Mise à jour finds a newer Playfin, downloads its package to /data/pkg and checks it;
  a dot on the settings tab when one is out, and a banner at the top of the settings (focused first: ✕
  downloads it, then tells how to install it).
- USB drives: a "USB drive" card among the libraries opens the drive; its folders, videos and music play without
  the server (subtitle files beside a video are offered in its track menu). Reached through GoldHEN's FTP server,
  which must be on.
- Downloads tab: everything downloaded and on its way in the navigation bar; "Save to" chooses the PS4 or a USB
  drive (its Playfin folder).
- Intro and credits skipping for videos the server has no markers for: chapters named as an intro or credits.
- Files played without the server (downloads, USB drives): their own audio and subtitle tracks in the menu.
- Live TV: channels with an https stream play straight from it on the console too (2.0 sent them through the
  server after a test made without Internet access).

## 2.0.1 (2026-11-09)

- A new look on the PS4 home screen: two play triangles in Jellyfin's purple-to-blue gradient, with "Playfin."
  and "Jellyfin client for PS4".

## 2.0.0 (2026-11-09)

Playfin 2.0 brings Playfin close to the Jellyfin experience on a PS4: a home laid out as in Jellyfin, a
smoother interface, downloads, a much richer player, and Live TV that works with M3U lists and XMLTV guides.

#### Highlights
- **Home as in Jellyfin:** your libraries first (in the order you choose), then Resume, Next up, what is on TV,
  your downloads and the latest additions, on larger cards. The date and time in the header.
- **Smoother:** the interface runs at a steady 30 frames a second on the console (12 to 15 before on the home
  screen and the details pages).
- **Downloads:** films, episodes and whole seasons kept on the console and played without the server.
- **Next episode:** a card at the end of an episode plays the next one, across seasons. L2 / R2 held 3 s play
  the previous or next episode.
- **Button hints:** what each button does on the current screen, at the bottom left.

#### Player
- Seeking with ← → or L1 / R1: 10 s, faster while held.
- Volume, picture size and fit (whole, fill, stretch, smaller for TVs that cut the edges), the time it ends.
- □ hides the bar, even when paused.
- Play method in the settings: automatic, always direct play, or always the server's transcode.

#### Browsing
- Details: the version's quality (4K, HDR10, Dolby Vision, 5.1…), the cast and crew, each person's films and
  series, the version to play.
- Libraries: an A–Z jump (← in the first column) and a quick look at any title (△).
- Search: an on-screen keyboard that searches while you type; people, music and channels too; L2 / R2 narrow
  the results to one kind.

#### Music
- Genres and songs, a genre's albums, the volume.
- A visualizer behind Now Playing: bars, mirrored bars or a wave (□ changes it).

#### Live TV
- M3U channels play straight from their source, through the server when their source cannot be reached; a
  channel that stops is reopened by itself.
- An XMLTV guide read on the console (Settings › TV guide) for servers without one.
- Favourite channels, filters (favourites, recently watched, films, sport, news, kids, radios), a channel
  search.

#### Also
- Each PS4 account starts on its own Jellyfin user; a sign-in can be shared with the accounts that have none.
- A screensaver after five idle minutes, with your films and series and the time.

#### Fixes
- Live TV channels and transcoded videos did not play since 1.0.0 ("This video cannot be played").
- Host names are resolved at once on the console (they took 5 s behind some routers).
- A long title no longer pushes a duration out of its row.

## 1.0.1 (2026-10-17)

- Home screen icon: the halo above "Playfin." in Jellyfin's purple-to-blue gradient.

## 1.0.0 (2026-10-17)

- Servers: several servers and several users per server, found on the network or added by address; sign-in with
  a password or Quick Connect; HTTPS with certificate pinning for self-signed servers.
- Home with Resume, Next up, what is on TV and the latest additions; libraries with sorting and filters,
  collections and playlists; details with seasons, favourites and watched marks; search with recent searches.
- Video: direct play or the server's transcode, audio and subtitle tracks (styled subtitles, every script
  including Japanese, Korean and Chinese), resume, intro and credits skipping, next episode.
- Music: albums, artists and playlists, a queue that keeps playing while browsing, Now playing, shuffle and
  repeat.
- Live TV: channels on now, a programme guide, recordings, watching a channel with channel change.
- Interface: made for the controller and the TV, 14 languages, an accent colour of your choice, a maximum
  playback quality, the third-party licences and copyright notices in the settings.
- Security: verified TLS, hardened player and picture decoding, logs without secrets.
