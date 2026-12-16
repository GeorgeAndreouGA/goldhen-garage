# Handset

A homebrew app for a jailbroken PS4 (GoldHEN) that turns your **phone into a remote**. Open Handset on the console, scan the QR code on the TV, and your phone gets a page where you can start an installed game, send files to the PS4 (or pull screenshots and clips off it), install a PKG you just sent, and pass notes to the TV.

The two screens look different on purpose.

- **The TV is teletext**, the 1970s broadcast text service: a grid of chunky characters on black, eight pure colours, double-height headlines, picture blocks made of little 2x3 mosaic cells, page numbers (100 is the front page, 200 games, 300 files, 400 notes), a coloured Fastext bar and a clock in the corner. Game icons are redrawn in eight colours with the same two-colours-per-cell limit the real chip had. The font is Bedstead, a free copy of that chip's character set.
- **The phone is the paper programme guide** that used to sit next to that TV: newsprint, double rules, one ink per section the way listings magazines colour their channels (games red, files blue, notes green), League Gothic headlines, Newsreader text, a contents list on the front page, a drop cap, dotted leaders, tick-boxes and a ruled notepad. Game icons and screenshots are printed as halftone dots. Text and buttons are sized for a thumb.

**Tested on a PS4: not yet.** It builds, links and packages with the OpenOrbis toolchain, and the TV and phone sides were driven end to end in a desktop test build (uploads checked byte for byte, a phone dropping off mid-download survived, wrong codes locked out). Nobody has run it on a console. The parts that talk to the system (starting a title, the package installer, the on-screen keyboard, the pad) follow how other homebrew does them but have not been tried on real hardware. If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml).

![The TV in teletext, the phone as a printed guide](screenshots/together.jpg)
*(Desktop test build with a made-up game list, not a console capture.)*

![TV front page](screenshots/tv-home.jpg)

## What changed in 1.01

The phone page was redrawn from scratch. In 1.00 it was teletext too, which was hard going on a phone (small text on black, a 40-column grid); 1.01 keeps every feature and makes it a light, printed page with phone-sized text and buttons, tabs along the bottom, and real game icons and screenshots instead of mosaic blocks. The TV side is unchanged.

## Install

1. Copy `IV0000-HNDS00001_00-HANDSETPS4000000.pkg` to a USB stick (exFAT or FAT32).
2. With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it.
3. Start **Handset** from the home screen. The console must be on your Wi-Fi or LAN.

It only uses standard system libraries, so it should run on any firmware GoldHEN supports.

## Using it

1. Start Handset. The TV shows a QR code, the address (for example `192.168.1.24:7410`) and a 6-digit code.
2. On your phone, on the same Wi-Fi, scan the QR code, or open the address and type the code into the six boxes. The code in the QR lets the page sign itself in; it is never sent anywhere but your console.
3. Pick **Games**, **Files** or **Notes** from the tabs along the bottom of the phone page. The TV follows along: new files show a progress bar, notes appear on page 400.

On the TV: **L1/R1** change page, **D-pad** moves, **X** picks, **O** goes home or backs out, **square** writes a note, **triangle** deletes. Press the PS button to leave.

### Games

Lists every installed game and homebrew app (not system apps, and not Handset itself) with its icon. The list is sorted A to Z with a find box. Tap one on the phone, then **Start it**, or move to it on the TV and press X. The TV asks "START IT?" first so a stray tap does nothing.

![phone games](screenshots/phone-games.jpg)
![TV games](screenshots/tv-games.jpg)

### Files

- **Send:** choose files on the phone. They go up in 2 MB pieces, so a flaky connection resumes instead of starting again, and several files can be queued. Pick where they land: the Handset inbox (`/data/handset/inbox`), the Package Installer folder (`/data/pkg`), a USB drive, or `/data`. A `.pkg` that arrives gets an **Install** button on the phone and an X on the TV.
- **Pictures & clips:** your screenshots and video clips, newest first, as a contact sheet of halftone prints. **Save** downloads one to the phone, **View** opens it.
- **Browse:** walk the folders Handset is allowed to reach, download, delete (with a "for good?" question first) and install.

![phone send](screenshots/phone-send.jpg)
![phone pictures](screenshots/phone-pictures.jpg)
![phone browse](screenshots/phone-browse.jpg)
![TV files](screenshots/tv-files.jpg)

### Notes

Type on the phone, press **Send to the TV**, and it shows in big letters on the TV. It is also a quick way to get a long string such as a password onto the screen. Press square on the TV and the system keyboard opens, so you can write a note from the controller and read it on your phone (with a **Copy** button).

![phone notes](screenshots/phone-notes.jpg)
![TV notes](screenshots/tv-notes.jpg)

### Console

The console's address, firmware, free space, which phones are connected, a log of what happened, **New code** (locks out every phone but this one) and **Sign out**.

![phone console](screenshots/phone-console.jpg)

## What it can't do

Please read this before you install it.

- **It can't type into other apps or games.** There is no way for a homebrew app on the PS4 to put text into another title's keyboard. The system's keyboard belongs to the app that opened it, and the official PlayStation App only manages it through a private protocol. What Handset does instead is the notes page: phone to TV, and TV to phone.
- **It stops when you leave it.** The PS4 suspends an app that loses focus, and the network stops with it. So Handset only works while it is the app on screen. Starting a game from your phone closes Handset (the system runs one title at a time), and you cannot use the phone as a remote *during* a game. Reopen Handset from the home screen afterwards. Running in the background would need a system-level daemon or a GoldHEN plugin; both are possible in principle, neither is in this version, and a plugin from a sibling project here (a game-time music plugin) was dropped after it froze a game.
- **Installing a PKG uses the system installer, which has not been tried on a console.** It follows how other homebrew store apps do it. If it refuses, the file is still in `/data/pkg` and Settings > Debug Settings > Game > Package Installer installs it by hand. Handset reports the system's error code in its notice.
- **It is not a controller.** It can't press buttons, move the cursor or stream the screen.
- **Anyone on your network with the code can use it.** See below.

## Security

The page and the API are plain HTTP on your local network, protected by the 6-digit code on the TV. A new code is made every time Handset starts. Every request needs it. Eight wrong tries lock that address out for a minute, and **New code** (Console tab) replaces it at any time. Someone who can watch your Wi-Fi traffic could read the code, so use Handset on a network you trust, and close it when you are done.

Someone who has the code can read and write these places, and only these: the Handset inbox, `/data/pkg`, USB drives 0 to 7, `/data`, and (read only) your screenshots and clips. Paths with `..` are refused. Deleting is only allowed inside the inbox and `/data/pkg`. It can start any installed game and install any PKG sent to it, so treat the code as a key.

## Files on the console

| Path | What |
| --- | --- |
| `/data/handset/inbox/` | Where uploads land by default. Not cleaned automatically |
| `/data/handset/notes.json` | Notes (both directions) |
| `/data/handset/handset.log` | Log. Attach it to a bug report |

When the console stops answering, a black strip across the top of the phone page says **No signal** until it is back.

## Build

You need the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2 and `clang`/`lld`. All paths are relative to `source/`.

```sh
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
# on newer Linux: export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 and put OpenSSL 1.1 on LD_LIBRARY_PATH
make              # writes IV0000-HNDS00001_00-HANDSETPS4000000.pkg
make host         # desktop test build: bin/handset-host
```

Nothing else needs building: the only libraries are the toolchain's own, and the phone page is plain files in `assets/misc/` (HTML, CSS, one script, two fonts and a paper-grain tile) that the app serves from memory. They sit in `assets/misc` only because the toolchain's PKG tool accepts that folder name.

The desktop build serves on `127.0.0.1:7410`, prints the address with the code, and draws the TV into memory so it can be scripted:

```sh
python3 tests/make_fake_root.py /tmp/hroot ..          # a pretend console: games, captures, a PKG
HANDSET_ROOT=/tmp/hroot HANDSET_FAKE_NET=192.168.1.24/255.255.255.0 \
HANDSET_SCRIPT="W60 @home 2 W20 D R @games Q" bin/handset-host
```

`HANDSET_SCRIPT` takes `U D L R X O S T` (buttons), `1 2` (L1, R1), `W<n>` (wait n frames), `@name` (save `name.ppm`) and `Q` (quit). `HANDSET_ROOT` is a stand-in for the console's file system, `HANDSET_ASSETS` points at the web files, `HANDSET_FAKE_TEXT` answers the keyboard prompt.

Source map: `src/server.cpp` the HTTP server and API, `src/app.cpp` shared state (games, notes, transfers), `src/tv.cpp` the TV pages, `src/tele.cpp` the teletext screen (cells, mosaics, QR, rendering), `src/platform.cpp` the console calls (launching, installing, keyboard) and their desktop stand-ins, `assets/misc/` the phone page. Tools in `tools/`: `gen_font.py` rebuilds the TV font `src/font_data.h` from Bedstead's 20-pixel BDF, `gen_icon.py` draws the PS4 icon, `gen_webicon.py` the phone's home-screen icon, `gen_paper.py` the paper grain, `subset_fonts.py` cuts League Gothic and Newsreader down to the woff2 files in `assets/misc`.

## Licences and credits

Handset's own code has no licence file yet, like Pad Tester, Ambient Frame and Uplink. It bundles:

- [Bedstead](https://bjh21.me.uk/bedstead/) 3.261 by Ben Harris (CC0): the teletext typeface on the TV
- [League Gothic](https://github.com/theleagueof/league-gothic) (The League of Moveable Type) and [Newsreader](https://github.com/productiontype/Newsreader) (Production Type), SIL Open Font License: the phone page's headlines and text, cut down to Latin
- Licence texts for all three are in `source/assets/licences/`
- [cJSON](https://github.com/DaveGamble/cJSON) (MIT)
- [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) by Project Nayuki (MIT)
- [stb_image](https://github.com/nothings/stb) (public domain), to read game icons
- libjbc, the sandbox escape that GoldHEN apps use
- `sce_module/` and `sce_sys/about/right.sprx` from the OpenOrbis toolchain samples

Teletext is the name of a broadcast service; "Ceefax" was the BBC's. Handset is not affiliated with or endorsed by the BBC or Sony. PlayStation and PS4 are trademarks of Sony Interactive Entertainment.
