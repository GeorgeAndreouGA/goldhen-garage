# Longwave

An internet radio for a jailbroken PS4 (GoldHEN). It plays live stations from [radio-browser.info](https://www.radio-browser.info), a free directory with tens of thousands of them: pick by country, genre or name, keep eight on preset keys, and set a sleep timer.

Longwave looks like a 1950s valve table radio: a walnut cabinet with brass trim, a glass dial lit from behind with a red needle, a magic-eye tuning indicator, piano-key presets and two knobs. Everything is painted by code, down to the screws and the dust on the glass.

**Tested on a PS4: partly.** Version 1.00 was started on a console (the screen drew at 60 frames a second), but it could not look up any host name, so it never reached the station directory. The C library on the console opens its DNS socket with flags the PlayStation kernel refuses; 1.01 does the lookup itself (see [Host names](#host-names)). 1.01 to 1.04 are not tested on a console yet. Longwave builds, links and runs in a desktop test build, where every screen was clicked through and real stations were played (MP3 and AAC over HTTP and HTTPS, with song titles). The decoded sound was compared with ffmpeg's. The sound output is opened the way Lumen opens it, which is known to work on a PS4. If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml).

![on air](screenshots/on-air.jpg)
*(Desktop test build playing a real station, not a console capture.)*

## What 1.04 fixes

A fault in how the app was built. A small block of start-up data was left out of the package, including the flag that tells the C library to protect memory when two parts of the app work at once. So the screen, the stream and the sound could damage each other's memory, which can close the app at any moment. The build now keeps that data, and stops with an error if any of it is missing again. Nothing else changed.

## What 1.03 fixes

- Some Greek (and Russian) stations send song titles in the old one-byte Windows encodings, which showed as rows of accented Latin letters. They are now read by the station's country. Curly apostrophes and dashes in such titles are no longer lost, and a long title cut off in the middle of a letter stays readable.
- Greek words were set in two typefaces (Δ, Ω, μ and π came out different from the letters around them). All Greek is now drawn from one.

## What 1.02 fixes

- Some AAC stations stayed silent for ever: ones joined in the middle of the sound, or labelled as MP3. So did short playlists served as plain text, and HLS stations that redirect. A plain stream the directory calls HLS now plays.
- A station far down a long list now plays as chosen, a list page that fails to load is no longer skipped, and L2 / R2 jump exactly ten.
- If the directory cannot be reached at start-up, the glass says why and it keeps trying.
- "Static between stations: off" is silent everywhere, a 49th favourite no longer pushes one off the shelf, "Surprise me" cannot switch the set back on, and a held button no longer races on the console.
- Long station names in Greek, Cyrillic or with accents are cut between letters instead of through one.

## Install

1. Copy `IV0000-LWAV00001_00-LONGWAVEPS400000.pkg` to a USB stick (exFAT or FAT32).
2. With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it.
3. Start **Longwave** from the home screen. Press the PS button to leave.

It only uses standard system libraries, so it should run on any firmware GoldHEN supports. The console has to be online.

## Using it

The main screen is the set itself. Turn the dial with **left and right**: the station under the red needle starts playing once the needle comes to rest, with a burst of tuning static in between. Holding the button speeds the dial up.

| Button | What it does |
| --- | --- |
| **Left / Right** | Tune to the previous / next station on the dial. L2 / R2 jump ten |
| **L1 / R1** | Previous / next preset key |
| **Up / Down** | Volume |
| **X** | Open the Station Book |
| **Square** | Keep the station on the dial as a favourite, or remove it. The first eight sit on the preset keys |
| **Triangle** | Sleep timer: 15, 30, 45, 60, 90 minutes, off. The sound fades during the last minute, then the set switches itself off |
| **Circle** | Power off and on |
| **Options** | Set-up |
| **Touchpad** | Surprise me: a station picked at random |

The two lamps and the tuning eye tell you how it is doing: **on air** when a station is playing, **buffering** while it connects, **preset** when the station on the dial is one of yours, **sleep** while the timer runs. The eye closes as the signal gets stronger and pulses with the music. The brass dial lists the stations in the current list, one tick each, and the line under it shows the station's name, where it is from, its format, bit rate and the song that is playing.

### The Station Book

Press X on the main screen. Up and down move, L1 / R1 turn a page, X opens or plays, circle goes back.

- **Favourites** and **Recently played**
- **Popular** (most voted by listeners) and **Trending now**
- **Countries** (every country in the directory) and **Genres**
- **Search by name**, with the on-screen keyboard
- **Surprise me**
- **Set-up**

Choosing a station in a list puts the whole list on the dial, so you can keep tuning through its neighbours. Press **square** on a station to keep it (up to 48). In the Favourites list, **triangle** moves a station to key 1.

### Set-up

Static between stations (on or off), how much sound is buffered before a station starts (1.5 to 6.5 seconds; longer rides out a flaky connection), and when to darken the screen after you stop pressing buttons (never, 10 minutes, 30 minutes or an hour; the sound carries on. This protects a TV from burn-in). After two minutes switched off the screen goes dark regardless.

## What plays

| | |
| --- | --- |
| MP3 | Yes (minimp3) |
| AAC and HE-AAC (AAC+) | Yes (Fraunhofer FDK AAC), as ADTS or LATM streams |
| HLS (`.m3u8`) | Yes, MPEG-TS segments carrying AAC or MP3. Not encrypted (AES) streams or fMP4 |
| Playlists (`.pls`, `.m3u`, `.asx`) | Yes, followed automatically, along with redirects |
| Song titles | Yes, from the stream's own metadata (ICY) |
| Ogg, Opus, FLAC | No. The directory lists them, so Longwave hides them: they are under 1% of the stations |
| HTTP and HTTPS | Both |

A dropped connection is retried up to six times, with static on the speaker, before the screen says the station went off the air.

**Station names in other scripts.** The typefaces cover Latin, Cyrillic and Greek. Names in Arabic, Chinese, Hebrew, Thai and other scripts can't be drawn, so those letters are left out and a name that is nothing but them is shown as "Radio · Country". The stations still play.

## Privacy and the network

- Longwave asks radio-browser.info's servers for station lists and search results, and tells the directory when you start a station (it asks apps to, so its vote and click counts mean something). Nothing else about you is sent. The requests are the ones a browser would make.
- Host names are looked up with the DNS servers the console is set up with. Only if those stay silent does Longwave ask the router, and then the public servers 1.1.1.1 and 8.8.8.8, which then see the names of the radio hosts it connects to.
- Radio streams are audio only and no password ever goes to them. Many small stations have expired or mismatched certificates, so if a secure connection can't be verified Longwave connects anyway, for the audio and for the directory's public lists. It never does that for anything with a login, and there is none.
- Your presets and settings are in `/data/longwave/settings.json`.

## Host names

The console's C library cannot look up a host name: its resolver opens a socket with the Linux values of `SOCK_CLOEXEC` and `SOCK_NONBLOCK`, the PlayStation kernel (FreeBSD) refuses the call, and the lookup ends in "System error". That is what stopped Longwave 1.00 from finding `nl1.api.radio-browser.info`. Longwave 1.01 does it in `src/dns.cpp`, in steps that do not depend on each other:

1. a dotted address needs no lookup, and a name looked up in the last ten minutes comes from memory;
2. its own DNS question (UDP, port 53) to the DNS servers the console is set up with (`sceNetGetDnsInfo` and the network settings);
3. libSceNet's resolver, the one the system's own apps use;
4. the C library's `getaddrinfo()`, which works now that `src/socketfix.cpp` strips the Linux flags from every `socket()` call (the program is linked with `--wrap=socket`, as Emberly does);
5. only if the console's own DNS servers stay silent: the same question to the router, then to the public servers 1.1.1.1 and 8.8.8.8.

Each lookup and each failed step is written to the log (`dns: nl1.api.radio-browser.info = 1.2.3.4 (dns 192.168.1.1, 23 ms)`), so a bug report shows which step broke.

## Files on the console

| Path | What |
| --- | --- |
| `/data/longwave/settings.json` | Volume, favourites, recent stations, the last station and the set-up choices. Delete it to start over |
| `/data/longwave/log.txt` | Log. Attach it to a bug report |

## Build

You need the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2, `clang`, `lld`, `cmake`, `git`, `curl` and `python3`. All paths are relative to `source/`.

```sh
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
# on newer Linux: export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 and put OpenSSL 1.1 on LD_LIBRARY_PATH
./deps/build-deps.sh      # once: builds mbedTLS 3.6.4 for the PS4 (and the host)
./deps/build-fdk.sh ps4   # once: builds the AAC decoder from third_party/fdk-aac
./deps/build-fdk.sh host
make                      # writes IV0000-LWAV00001_00-LONGWAVEPS400000.pkg
make host                 # desktop test build: bin/longwave
make art                  # repaints assets/tuner.jpg, assets/book.jpg and sce_sys/icon0.png (needs Pillow)
```

`make` copies `cacert.pem` from the Emberly folder if `assets/cacert.pem` is missing.

The desktop build draws into memory instead of the screen, so it can be driven by script:

```sh
LONGWAVE_ROOT=/tmp/lw LONGWAVE_ASSETS=assets LONGWAVE_SCRIPT="!wait-dial W X W12 @book" bin/longwave
```

`LONGWAVE_SCRIPT` takes `U D L R X O S T` (buttons), `1 2` (L1, R1), `3 4` (L2, R2), `P` (Options), `Q` (touchpad), `W<n>` (wait n frames), `@name` (save `name.ppm`), `'text` (answer the next keyboard prompt) and `!wait-dial`, `!wait-list`, `!wait-playing` (hold the script until the directory or a stream answers). `LONGWAVE_ROOT` stands in for the console's file system, `LONGWAVE_CA` names a CA bundle, `LONGWAVE_FAKE_TIME` fixes the clock. The program exits when the script ends.

Tests, in `tests/`:

`make test` runs them all on the desktop (about three minutes; needs `ffmpeg` and `python3`).

- `run_tests.py` plays the mock server's stations through the stream engine and drives the app by script against a stand-in directory (a host-only setting, `LONGWAVE_API=http://127.0.0.1:8099`).
- `ui_test.cpp` checks button auto-repeat, the stick, that long names are cut between letters, and the decoding of song titles.
- `mock_radio.py` is a small station server and stand-in directory: MP3, AAC, HE-AAC, ICY metadata, redirects, playlists, HLS, errors and a flaky station.
- `mock_dns.py` is a small DNS server, and the driver of the host name test: `clang++ -std=c++17 -Isrc tests/dns_test.cpp src/dns.cpp src/common.cpp src/platform.cpp -lpthread -o bin/dns_test`, then `python3 tests/mock_dns.py bin/dns_test` (one and several addresses, a CNAME in front, wrong and garbage answers, no such name, a lost question, a silent server, the cache). `bin/dns_test --fuzz` throws every truncation and some 300,000 damaged answers at the parser. With `LONGWAVE_DNS=127.0.0.1:5353` the whole app resolves through that server, so `stream_test http://radio.test:8099/mp3` plays the mock station by name.
- `stream_test.cpp` plays a URL through the stream engine and prints what it reports once a second: `LONGWAVE_WAV=out.wav` also saves the sound, which was compared with ffmpeg's decode (MP3 matches to within rounding, about 52 dB; AAC-LC and HE-AAC closely, the two decoders differing a little in their output stage).

## How the picture is made

`src/art.cpp` paints the cabinet: walnut veneer from layered noise, brushed brass with a bevel, the glass with grain, dust and scratches, woven speaker cloth, the key wells. That takes a moment, so `tools/gen_art.sh` does it once on a PC and the two pictures ship as JPEGs (`assets/tuner.jpg` for the radio, `assets/book.jpg` for the Station Book); the app paints the same thing itself if they are missing. Everything that moves (the needle, names on the dial, keys, knobs, lamps, the eye) is drawn live on top.

## Licences and credits

Longwave's own code has no licence file yet, like Pad Tester, Ambient Frame and Uplink. It bundles:

- [Radio Browser](https://www.radio-browser.info): the station directory (a free service; be kind to it)
- [minimp3](https://github.com/lieff/minimp3) (CC0, public domain)
- [Fraunhofer FDK AAC](https://sourceforge.net/projects/opencore-amr/files/fdk-aac/) 2.0.3 for AAC and HE-AAC decoding, under its own licence (`source/third_party/fdk-aac/NOTICE`): the source is provided and must stay with any copy; it is free of fees for the software but **grants no patent licence** for AAC, which is your responsibility if you distribute it commercially
- [mbedTLS](https://github.com/Mbed-TLS/mbedtls) 3.6.4 (Apache-2.0) for TLS
- [cJSON](https://github.com/DaveGamble/cJSON) (MIT)
- [stb_truetype and stb_image](https://github.com/nothings/stb) (public domain)
- Limelight (Eduardo Tunni), Barlow Condensed (Jeremy Tribby), Jost (Owen Earl) and Fira Sans Extra Condensed (The Mozilla Foundation and Telefonica S.A.), all SIL Open Font License; the licence texts are in `source/assets/fonts/`
- `sce_module/` and `sce_sys/about/right.sprx` from the OpenOrbis toolchain samples
- The Mozilla CA list as `cacert.pem` (MPL-2.0), copied from emby_ps4 at build time

Not affiliated with Sony, radio-browser.info or any radio station.
