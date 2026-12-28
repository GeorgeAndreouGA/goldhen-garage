# GoldHEN Garage

![emby_ps4, Lumen, Pad Tester, Ambient Frame, Uplink, Handset, Tally, Longwave, Trophy Book and Loupe](.github/banner.png)

Homebrew apps for a jailbroken PS4 running [GoldHEN](https://github.com/GoldHEN/GoldHEN). Every app comes with its full source and a fake-signed PKG you can install straight away. Each one has its own title ID, so they sit next to each other and don't replace anything.

| App | What it is | Version | Tested on a PS4? | Download |
| --- | --- | --- | --- | --- |
| [**emby_ps4**](emberly/) | Native Emby client: movies, TV and music, direct play up to 1080p | 2.4.4 | Yes, works | [PKG, 53 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/emberly/IV0001-EMBR00001_00-EMBERLYPS4000000.pkg) |
| [**Lumen**](lumen/) | Offline AI chat on the PS4's own GPU, Qwen3.5 0.8B to 9B | 1.21 | Yes, every model works | [PKG, 10.5 GB](https://huggingface.co/json78347/lumen-ps4/resolve/main/Lumen-1.21-full.pkg) (Hugging Face) |
| [**Pad Tester**](pad-tester/) | Everything your controller reports, live: drift, triggers, touchpad, motion | 1.00 | Not yet | [PKG, 6.8 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/pad-tester/IV0000-PADT00001_00-PADTESTER0000000.pkg) |
| [**Ambient Frame**](ambient-frame/) | Clock, photo frame and ambient music for when the PS4 sits idle | 1.02 | Not yet | [PKG, 6.3 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/ambient-frame/AmbientFrame_v1.02.pkg) |
| [**Uplink**](uplink/) | Send screenshots, clips, saves and files to Google Drive, Dropbox, OneDrive or MEGA, bring files back, and manage your MEGA from the console | 1.07 | Partly: MEGA sign-in and a small upload worked; the large-upload fix and Files are not yet tested | [PKG, 9.4 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/uplink/IV0000-UPLK00001_00-UPLINKPS40000000.pkg) |
| [**Handset**](handset/) | Use your phone as a remote: start games, send files and PKGs to the PS4, pass notes to the TV. Android and iPhone apps keep a copy of your games, so you can see them with the PS4 off | 1.06 | Not yet (PKG and apps) | [PKG, 7.9 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/handset/IV0000-HNDS00001_00-HANDSETPS4000000.pkg), [Android APK](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/handset/Handset-1.06.apk), [iPhone IPA](https://github.com/GeorgeAndreouGA/goldhen-garage/releases/download/handset-v1.06/Handset-1.06.ipa) (unsigned, needs sideloading) |
| [**Tally**](tally/) | Hours per game, a calendar of the days you played, streaks, a year-end recap and a monthly time capsule with your trophies and screenshots | 1.04 | Not yet | [PKG, 7.1 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/tally/IV0000-TALY00001_00-TALLYPS400000000.pkg) |
| [**Longwave**](longwave/) | Internet radio: thousands of live stations by country and genre, presets and a sleep timer, in a 1950s valve-radio look | 1.03 | Partly: 1.00 started but could not look up host names; fixed since 1.01, not yet tested | [PKG, 8.3 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/longwave/IV0000-LWAV00001_00-LONGWAVEPS400000.pkg) |
| [**Trophy Book**](trophybook/) | Every trophy on the console in a printed stock book: stamps with postmarks, a want list with your notes, the games you are nearly done with, and pages saved as pictures | 1.01 | Not yet | [PKG, 8.3 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/trophybook/IV0000-TRBK00001_00-TROPHYBOOK000000.pkg) |
| [**Loupe**](loupe/) | Checks your installed games and packages for damage and missing files, laid out as a photographer's light table with film strips. Never goes online | 1.04 | Not yet | [PKG, 7.5 MB](https://github.com/GeorgeAndreouGA/goldhen-garage/raw/main/loupe/IV0000-LOUP00001_00-LOUPEPS400000000.pkg) |

The same PKGs are on the [Releases](https://github.com/GeorgeAndreouGA/goldhen-garage/releases) page.

emby_ps4 and Lumen have been installed and used on a real PS4, and they work. Pad Tester, Ambient Frame, Uplink, Handset, Tally, Longwave, Trophy Book and Loupe build and run in desktop test builds, but apart from a first try of Uplink (MEGA sign-in and a small upload) and of Longwave, nobody has run them on a console yet (and the Handset phone apps have not been run on a phone). If you try one, [an issue saying whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml) helps a lot.

## emby_ps4

A native client for **Emby 4.x** servers. Jellyfin 10.10+ works too. It's a fork of [Playfin](https://github.com/LowganDev/PlayfinPS4) 2.3.1 by LowganDev, ported to Emby's API.

- Movies, TV and music, with a play queue that keeps going while you browse
- Direct play of H.264, HEVC, VP9 and AV1 up to 1080p. Anything else gets transcoded by the server
- Resume points, played status, subtitles, audio track choice and downloads
- Search, including artists
- Works behind a reverse proxy: subdomain, subpath or custom port, HTTP or HTTPS
- Finds Emby servers on your LAN by itself

This is an unofficial app. It isn't made by, or affiliated with, Emby.

<img src="emberly/screenshots/3-movie-library.jpg" alt="emby_ps4 movie library" width="720">

## Lumen

AI chat that runs on the PS4's GPU, with no internet needed. It's a fork of [Garlic LLM](https://github.com/leonardo-alegria/garlic-llm) by Leonardo Alegría, whose GPU kernels run a 9-billion-parameter model at 31 to 39 tokens a second. Lumen keeps that engine and adds:

- A model picker: Qwen3.5 0.8B, 2B, 4B and 9B, all in one PKG
- Saved chats, a list per model
- Web search (DuckDuckGo and Wikipedia) that can switch itself on when a question needs fresh facts. Off by default
- A second voice for voice chat

Garlic's voice chat, dictation, Python runner, think mode and OpenAI-compatible API are all still there. The PKG is 10.5 GB, so use an exFAT USB drive or give the link to a URL installer such as Direct Package Installer.

<img src="lumen/screenshots/chat.png" alt="Lumen chat" width="720">

## Pad Tester

A controller diagnostic screen. Stick drift and roundness, trigger travel and where the digital click kicks in, every button with press counts, touchpad coverage, gyro and accelerometer, light bar and rumble tests. It's made for the DS4 (v1 and v2, USB or Bluetooth) and licensed third-party pads, and tells you when a pad simply lacks a feature.

<img src="pad-tester/preview.png" alt="Pad Tester live view" width="720">

## Ambient Frame

Turns the PS4 into a smart display: a big clock, photos (Wikimedia picture of the day, NASA, Unsplash, Pexels or your own), local weather, night mode, and eight soundscapes generated in code. It can also shuffle your own MP3s.

<img src="ambient-frame/previews/screens/centre.png" alt="Ambient Frame clock over a photo" width="720">

## Uplink

Sends things off the console to **Google Drive, Dropbox, OneDrive or MEGA**: your screenshots and video clips, your saves (zipped), anything on a USB drive, or any folder. **Receive** goes the other way: browse the cloud on the console and bring files or whole folders back, to the console or a USB drive. **Files** manages your MEGA from the console: new folders, rename, move, copy, the Rubbish Bin and delete for ever. You sign in by scanning a QR code and typing a short code on your phone, so your password never goes near the console. MEGA, which has no phone option, takes your e-mail and password (and two-factor code) typed on the console, and encrypts everything on the console before it leaves. Uploads and downloads resume after a dropped connection, and every downloaded file is checked before it is kept. It looks like a piece of airmail and plays a calm tune you can switch off with triangle.

MEGA works as soon as you install it. Google Drive, Dropbox and OneDrive need a five-minute registration first, because those services only let a registered app sign people in; [SETUP.md](uplink/SETUP.md) has the steps. Only MEGA has been tried against the real service so far. Receive on Google Drive only shows files Uplink itself uploaded (a limit of Google's code sign-in), and on Dropbox it needs read permission switched on for your app.

<img src="uplink/screenshots/home.jpg" alt="Uplink main screen: four tickets on airmail paper" width="720">

<img src="uplink/screenshots/receive-pick.jpg" alt="Uplink Receive: ticking a folder and a video in the cloud to bring down to the console" width="720">

<img src="uplink/screenshots/sign-in-device.jpg" alt="Uplink sign-in screen with a QR code and a code to type" width="720">

## Handset

Your phone as a remote for the PS4. Scan the QR code on the TV and your phone gets a page to **start an installed game**, **send files to the console** (or pull screenshots and clips off it), **install a PKG** you just sent, and **pass notes** to the TV. Both the TV and the phone page are drawn as a printed programme guide: newsprint, double rules, League Gothic and Newsreader type, an ink colour per section (games red, files blue, notes green), a yellow highlighter, and game icons printed as halftone dots.

**New in 1.03: phone apps for Android and iPhone.** The same page in its own window, plus a **shelf**: a copy of your game library, with versions, the firmware each game needs, patches and DLC, that stays on the phone, so you can look through your games when the PS4 is off. You refresh the copy whenever you like. The iPhone app isn't signed (Apple only runs signed apps), so it needs a sideloading tool such as AltStore; the README has the steps. The apps have not been run on a real phone yet. **1.05 was a crash fix** after the first run on a real console, and **1.06 fixes faults found by going back over the code**: the PS4 app read the wrong clock and made-up free space, same-named files replaced each other, and the Android app sent nothing when you picked several files (the list is in the [Handset README](handset/README.md#what-changed-in-106)).

It does less than the name might suggest, and the README says so plainly: it can't type into other apps or games (the PS4 gives homebrew no way to), and it only works while it is the app on screen, because the PS4 suspends an app that loses focus. A game started from the phone closes Handset; on the one console it has been tried on, the PS4 refused to start it while Handset was open, so you may have to start it from the home screen.

<img src="handset/screenshots/together.jpg" alt="Handset: the TV as a printed programme guide on the left, the phone page on the right" width="720">

<img src="handset/screenshots/phone-front.jpg" alt="Handset on a phone: the front page with a contents list" width="260"> <img src="handset/screenshots/phone-send.jpg" alt="Handset on a phone: choosing where files should go" width="260">

<img src="handset/screenshots/app-together.jpg" alt="The Handset phone app: first-run setup, the shelf with a PS4 not answering stamp, a game card with version and DLC, and the Console page with Refresh copy" width="720">

## Tally

How much you play, as a risograph-printed zine: **hours per game**, a **calendar** of the days you played, streaks, the games **gathering dust** (with the space they take) and a **year-end recap** as five posters you can save as pictures. New in 1.01 is a **monthly time capsule**: press triangle on the recap page and Tally turns any month into a five-page story, with the hours, the trophies you unlocked (platinum, gold, silver, bronze) and your screenshots as halftone prints. It looks like a pink-and-blue two-ink print on newsprint, with halftone dots for the game art, felt-pen circles and bits of tape.

The catch, which the README explains plainly: the PS4 does not count hours on the console (only Sony's servers do), just when each game was last opened. So Tally works without hours (last played, days idle, a calendar of launches) and gets real hours from a small **opt-in counter plugin** that you switch on from inside the app. It counts time only, hooks nothing in your games and can be removed from the same page. The trophy and screenshot parts read the console's own files and have not been checked on a real PS4 yet; the Notes page shows what Tally found, and a switch there keeps your screenshots out of the recap.

<img src="tally/screenshots/today.jpg" alt="Tally's Today page: hours this week, a streak as tally marks and the games on the table, on newsprint with pink and blue ink" width="720">

<img src="tally/screenshots/capsule-cover.jpg" alt="Tally's time capsule for one month: the month name, hours, days, trophies and pictures, with ticket stubs and taped game art" width="720">

<img src="tally/screenshots/capsule-trophies.jpg" alt="Tally's time capsule: the trophies of the month as four cups and a list, with the platinum highlighted" width="720">

<img src="tally/screenshots/wrapped-game-of-the-year.jpg" alt="Tally's year-end recap: a game of the year poster" width="720">

The screenshots come from each app's desktop test build, not from a console capture. (Tally's use a made-up console, so the games, hours, trophies and pictures are invented.)

## Longwave

An **internet radio** that looks like a 1950s valve table radio: walnut and brass, a lit glass dial with a red needle, a magic-eye tuning indicator, piano-key presets and two knobs. It plays live stations from the free [radio-browser.info](https://www.radio-browser.info) directory, tens of thousands of them: browse by country, genre or name, tune with the dial (static in between, like the real thing), keep eight favourites on the preset keys, see the song that is playing, and set a sleep timer that fades the sound out. MP3, AAC, HE-AAC and HLS streams over HTTP and HTTPS.

<img src="longwave/screenshots/on-air.jpg" alt="Longwave playing a station: the dial, the eye and the preset keys" width="720">

<img src="longwave/screenshots/stations.jpg" alt="Longwave's Station Book: a printed list of stations" width="720">

The screenshots come from the desktop test build, playing real stations, not from a console capture.

## Trophy Book

Every trophy on the console, in a **stock book** like a stamp collector's: each trophy is a perforated stamp in a clear strip, earned ones postmarked with the day you got them, missing ones an empty printed space with a ghost of the picture, secret ones a space with a question mark. It adds up your four metals, lists every game, and lets you **flag the trophies you are after**, write yourself a note on how to get each one, and see which games are **nearly done**. A small code on every trophy opens a guide search on your phone. Any page can be saved as a picture and sent to a phone.

The console holds no guides, only Sony's one-line description, so that is what the book shows; the README says so plainly. Rarity percentages are shown only if the console's cached `trophy_net.db` turns out to hold them, which is a guess that has not been checked on a console.

<img src="trophybook/screenshots/game.jpg" alt="Trophy Book: a game's trophies as stamps in clear strips, with the selected trophy, a note and a guide code on the left page" width="720">

<img src="trophybook/screenshots/want-list.jpg" alt="Trophy Book's want list with notes, and the games nearly done" width="720">

The screenshots come from the desktop test build with a made-up console, not from a console capture.

## Loupe

Checks every game on the console and every package on your drives for **damage and missing files**, and never touches the network. The look is a photographer's light table: each game is a frame on a strip of film, a game that checks out gets a chalk tick, a damaged or missing one gets a red grease-pencil cross, and the loupe page shows exactly which part is wrong and what to do about it.

A **quick look** reads only the package header, its table of contents and the end of the file, so it takes seconds and catches a copy that stopped half way. A **proof** reads the whole package and checks its SHA-256 fingerprints against the ones stored inside it, which is slow (about as fast as the drive reads) but catches a flipped bit anywhere. It does not check a package's digital signature, and it says so on the page. Loupe 1.00 also asked Sony's update server which games were behind; 1.01 dropped that along with all network code. Loose packages on USB and in `/data/pkg` get their own page.

The real folder layout of installed games on a console, and how quick the buttons feel there (1.00 needed several presses; 1.01 reads the pad on its own thread), have not been checked on a real PS4; the app writes what it finds to its log and the Notes page, and the README lists what is unverified.

<img src="loupe/screenshots/table.jpg" alt="Loupe: installed games as developed frames on strips of film, with ticks and a red cross on a damaged game" width="720">

<img src="loupe/screenshots/loupe.jpg" alt="Loupe's magnifier page for a damaged game: the stamp, the proof sheet and the advice" width="720">

The screenshots come from the desktop test build with a made-up console, not from a console capture.

## Install

1. Download the PKG from the table above.
2. Copy it to a USB stick (exFAT or FAT32; Lumen's 10.5 GB PKG needs exFAT), or send it to `/data/pkg/` with GoldHEN's FTP server (port 2121). The direct links also work in URL installers such as Direct Package Installer.
3. With GoldHEN running, go to **Settings › Debug Settings › Game › Package Installer** and install it.

Lumen needs firmware 9.00 to 14.00 (Garlic LLM's tested range). The other apps only use standard system libraries and should run on any firmware GoldHEN supports.

## Bugs and requests

[Open an issue](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new/choose). Say which app and version, your firmware and GoldHEN version, and your console (base, Slim or Pro). Attach the app's log if it has one:

| App | Log |
| --- | --- |
| emby_ps4 | `/data/Emberly/playfin.log` |
| Lumen | `/data/lumen_log.txt` |
| Ambient Frame | `/data/photoframe/log.txt` |
| Uplink | `/data/uplink/log.txt` |
| Handset | `/data/handset/handset.log` |
| Tally | `/data/tally/log.txt` |
| Longwave | `/data/longwave/log.txt` |
| Trophy Book | `/data/trophybook/log.txt` |
| Loupe | `/data/loupe/log.txt` |

You can pull them off the console with GoldHEN's FTP server.

## Build from source

Each app's README has a **Build** section. In short:

- **Pad Tester, Ambient Frame, Uplink, Handset, Tally, Longwave, Trophy Book and Loupe:** [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2. Set `OO_PS4_TOOLCHAIN`, then run `make` inside the app's `source/` folder. Uplink and Longwave need `./deps/build-deps.sh` once first, to build mbedTLS (Longwave also `./deps/build-fdk.sh ps4`). On newer Linux distros PkgTool also needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and OpenSSL 1.1 on `LD_LIBRARY_PATH`.
- **emby_ps4:** `emberly/source/scripts/build-ps4.sh`, which builds inside Docker with the `xfangfang/pacbrew` image.
- **Lumen:** `lumen/source/build_chat.py`, which needs the OpenOrbis toolchain, clang with the amdgcn target, and Python with NumPy and Pillow.

```
<app>/
  README.md     what it does, controls, what's untested, how to build
  *.pkg         the ready-to-install build (Lumen's is on Hugging Face)
  source/       the code, assets and build files
  screenshots/ or previews/
```

Releases are published by a workflow; see [`.github/RELEASING.md`](.github/RELEASING.md).

## Licences and credits

- **emby_ps4** (folder `emberly/`, its working name) is GPL-3.0-or-later, the same as [Playfin](https://github.com/LowganDev/PlayfinPS4) by LowganDev, which it is forked from. Its full source is in [`emberly/source/`](emberly/source/), with the [licence](emberly/LICENSE) and third-party notices.
- **Lumen** is GPL-3.0, the same as [Garlic LLM](https://github.com/leonardo-alegria/garlic-llm) by Leonardo Alegría, which it is forked from. The models and voices keep their own licences: see [`lumen/source/CREDITS.md`](lumen/source/CREDITS.md).
- **Pad Tester, Ambient Frame, Uplink, Handset, Tally, Longwave, Trophy Book and Loupe** are original code. Each README lists the third-party libraries and fonts it uses and their licences (MIT, public domain, CC0, the SIL Open Font License and, for Longwave's AAC decoder, Fraunhofer's FDK licence, which grants no patent rights).
- `sce_module/` and `sce_sys/about/right.sprx` in each app come from the OpenOrbis toolchain samples.

PlayStation and PS4 are trademarks of Sony Interactive Entertainment. Emby is a trademark of its owners. This project is not affiliated with or endorsed by Sony or Emby.
