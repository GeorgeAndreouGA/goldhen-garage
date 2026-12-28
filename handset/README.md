# Handset

A homebrew app for a jailbroken PS4 (GoldHEN) that turns your **phone into a remote**. Open Handset on the console, scan the QR code on the TV, and your phone gets a page where you can start an installed game, send files to the PS4 (or pull screenshots and clips off it), install a PKG you just sent, and pass notes to the TV. An **Android and iPhone app** (new in 1.03, fixed up since) does the same and also keeps a copy of your game library on the phone, with versions and DLC, so you can see your games with the PS4 off.

Both screens are drawn as one **printed programme guide**, the kind that used to come with the TV listings: newsprint with a bit of grain, double rules, League Gothic headlines, Newsreader text, one ink per section the way listings magazines colour their channels (games red, files blue, notes green), a yellow highlighter for what you have chosen, dotted leaders and hatched progress bars. Game icons and screenshots are printed as halftone dots. The phone page is sized for a thumb (tabs along the bottom, a contents list on the front page, a drop cap, tick-boxes, a ruled notepad); the TV page is the same paper at sofa distance (big type, a tab bar for L1 and R1, and keycaps that show which button does what).

**Tested on a PS4: not yet.** It builds, links and packages with the OpenOrbis toolchain, and the TV and phone sides were driven end to end in a desktop test build (uploads checked byte for byte, a phone dropping off mid-download survived, wrong codes locked out). Nobody has run it on a console. The parts that talk to the system (starting a title, the package installer, the on-screen keyboard, the pad) follow how other homebrew does them but have not been tried on real hardware. If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml).

![The TV and the phone, both as a printed guide](screenshots/together.jpg)
*(Desktop test build with a made-up game list, not a console capture.)*

![TV front page](screenshots/tv-home.jpg)

## The phone app: Android and iPhone (new in 1.03)

Handset 1.03 brought an **app for your phone**. It is the same phone page you already had, in its own window, plus a **shelf**: a copy of your game library that the app keeps on the phone. With the PS4 off you can still open the app and see your games, with their icons, **versions**, the **firmware** each one needs, its **size**, whether a **patch** is installed and the **DLC** by name.

- **The copy updates when you say so.** The first time you sign in inside the app it copies the library by itself. After that, the **Console** tab has **Refresh copy**, and the Games tab tells you when the PS4 has changed since your last copy (a game added, updated or removed, or new DLC). A game you remove from the PS4 stays on the shelf, greyed, as "No longer on the PS4".
- **Opening the app does the right thing.** If the PS4 is on with Handset open, the app goes straight into the live page. If not, you get the shelf and a stamp that says **PS4 not answering** and when the copy was made. When the PS4 comes back, a button appears.
- **No typing of addresses unless you want to.** The first time, **Look on this Wi-Fi** finds the console (it asks every address on your network for a Handset on port 7410). Or type the address the TV shows.
- Everything else works as before: games, files, pictures, notes, console. Without the app, the page in a browser is unchanged.

![The Handset phone app: first run, the shelf with the PS4 off, a game's card with its version and DLC, and the Console page with Refresh copy](screenshots/app-together.jpg)
*(Desktop test with a made-up game list, not a phone capture.)*

### Install the app

| Phone | File | How |
| --- | --- | --- |
| Android 8 or newer | `Handset-1.07.apk` | Download it from the [release](https://github.com/GeorgeAndreouGA/goldhen-garage/releases/tag/handset-v1.07), open it, and allow your browser or Files app to install unknown apps when Android asks. A newer APK installs over an older one. |
| iPhone / iPad, iOS 15 or newer | `Handset-1.07.ipa` | The IPA is **not signed**: Apple only runs signed apps, and this one is not on the App Store or TestFlight. Install it with a sideloading tool that signs it with your own Apple ID: [AltStore](https://altstore.io), [SideStore](https://sidestore.io) or [Sideloadly](https://sideloadly.io). With a free Apple ID the app stops opening after 7 days until it is signed again (AltStore and SideStore do that for you while they can reach your computer or a VPN); a paid developer account makes it last a year. |

iPhone: the first time the app looks for the PS4 it asks to **find devices on your local network**. Say yes, or it can not see the console. Android: the APK is signed with a key whose password is in this repository ([`app/android/app/build.gradle`](app/android/app/build.gradle)). That key only makes updates install over each other; it protects nothing, so only install an APK you downloaded from this repository's releases.

### What the app does not do

- **It can't start a game or reach the PS4 when it is off.** The PS4 has to be on with Handset open for anything live (starting games, files, notes). The shelf only *shows* what was on the console when you last copied it.
- **It can't turn the PS4 on.** Waking a console from rest mode needs a Remote Play registration with your PSN account, which this does not do. Use the PlayStation App, or the controller, for now.
- **Versions and DLC are read from where the PS4 is believed to keep them, and nobody has checked that on a console.** The app reads each game's own metadata for its version and firmware, and looks in `/user/patch/<title>` and `/user/addcont/<title>/` for patches and DLC (a DLC's name comes from its metadata, or is its label if there is none). If your console keeps them somewhere else, the shelf shows "not reported" or "none" instead of guessing. When Handset reads the library it writes what it really found in those folders to `/data/handset/handset.log` (lines starting `layout:`), so a bug report can fix it.
- **The copy is only as fresh as your last refresh.** It does not update itself in the background.

### Tested, and not

The phone pages were driven in a desktop browser against the desktop test build of Handset, with a stand-in for the app: first-run setup, the Wi-Fi search, the jump into the live page, the first copy, the shelf with the PS4 on and off (the pictures are printed from the copy), and a game removed and a DLC added on the console and then refreshed (`app/tests/e2e.js`). The Android app builds from a clean machine in CI, and its address check, Wi-Fi scan and file store have unit tests. The iPhone app builds on a GitHub Mac runner and starts in the iOS simulator, where CI takes a screenshot.

**Not tested: on a real phone or in an emulator.** The bridge between the page and the phone (saving the copy, the Wi-Fi search, picking files to send, saving a picture), the Android and iOS web views, and sideloading itself have never run on a device. If something fails, please say which phone and what you saw.

## What changed in 1.07

**A fault in how the PS4 app was built.** A small block of start-up data was left out of the package, including the flag that tells the C library to protect memory when two parts of the app work at once. So the TV screen and the parts that serve your phone could damage each other's memory, which can close the app at any moment. The build now keeps that data, and stops with an error if any of it is missing again. It may be what was behind the crashes of 1.04 on a real console, but that is not proven. The phone apps have no changes besides the number. **1.07 has not been run on a console.**

## What changed in 1.06

Faults found by going back over the code, most of them ones only a real console or a real phone would show.

On the PS4:

- **The wrong clock.** Handset timed things with a clock that, on this console, only counts while the app is busy. So the "wait a minute" after eight wrong codes did not end, phones stayed listed after they had left, quiet connections were not cut, newly installed games took a long time to appear and finished notices stayed on the TV.
- **Free space was made up.** The toolchain's `statvfs` returns "fine" without filling in the answer, so the free space on the TV and the phone was whatever happened to be in memory.
- **Starting a game.** The one try on a real console was refused (`0x80940010`, the system wants Handset closed first). One field of the request could also hold rubbish; it is cleared now, and if the PS4 still refuses, the phone says to press the PS button and start the game from the home screen. **This is not known to be fixed.**
- **Greek and Cyrillic.** The TV's fonts were cut down to Latin, so a title in Greek showed as "Untitled", Greek file names and notes showed as dots, and Greek titles were in no order. The TV prints and sorts them now.
- **Crash notes** read the wrong numbers for the fault address, and watched the wrong signal for a bus error.
- The TV now shows local time before any phone has signed in. Games on a USB extended storage drive are listed. The press that closes the TV keyboard no longer also leaves the page, and cut-off text ends in one "…" instead of two.

On the phone:

- A second file with the same name no longer replaces the first: it is kept as `name (2)`. iPhones call many pictures `image.jpg`. Sending the same file again (same name and size) still replaces it.
- A file is only marked **Received** once the PS4 has finished it. Files picked in the first moment of the Send page are no longer dropped. **Drop it** also removes the half that arrived.
- A refused upload (wrong folder, disk full) says why, instead of "the connection dropped".
- An upload the phone gave up on no longer shows as arriving for ever: after a minute without a byte it says so.
- **Pictures** and **Clips** are no longer empty when there are hundreds of newer files of the other kind.
- A PS4 that has stopped answering is noticed within a few seconds, and a slow answer no longer replaces the view you have moved on to.
- **Android app:** choosing several files at once sent none of them.

Checked on a desktop with new tests that failed on 1.05 and pass now. The PS4-only changes (clock, free space, game start, crash notes, time zone) and the Android file picker **have not been run on a console or a phone**.

## What changed in 1.05

A crash fix. The first run of Handset on a real console (1.04) closed the app when a phone browsed **Pictures and clips** and when the **Android app** signed in. The log showed only the restarts, so the exact instruction that failed is **not known**, and nothing could be made to fail on a desktop. This release removes everything that is known to behave differently on the console and adds notes so the next log says what happened.

- **The web server no longer makes a thread for every request.** The phone page asks every 1.5 seconds and a picture list asks sixty times, so the console was creating and throwing away hundreds of threads a minute, with nothing limiting how many ran at once. Twelve workers are made at start and reused; a connection that sends nothing for 8 seconds, or goes quiet in the middle of a transfer for 60, is cut.
- **Socket settings were silently refused.** The toolchain's headers use Linux numbers for `SO_REUSEADDR`, `SO_RCVTIMEO` and `SO_SNDTIMEO`; the console's kernel is FreeBSD, where those numbers mean something else. So the port could not be reused after a restart (your log shows Handset moving from port 7410 to 7411 after a restart), and a phone that went quiet kept a connection for ever. Handset now uses FreeBSD's own numbers and writes the answer to the log. Sends also ask the kernel not to raise `SIGPIPE`, which ends a PS4 app, when a phone drops a download half way (Chrome does that when it plays or resumes a clip).
- **Pictures are decoded one at a time**, a picture bigger than about 9 million pixels or 16 MB is skipped instead of decoded, and the decoder no longer uses the SSE code that needs a 16-byte aligned stack. Game icons are not decoded a second time: the phone gets the one the TV already made. The first sign-in of the Android app asks for every game's icon, which used to start several decoders together.
- **Folders are walked with a limit.** A console with thousands of captures could keep one request walking for a long time; it now stops after 30,000 entries. The game library (versions, DLC) is scanned once every 8 seconds however many pages ask.
- **A failed request cannot end the app.** An out-of-memory or other C++ error in a request now answers "the console hit an error" and is logged, and one bad screen frame is skipped instead of stopping Handset.
- **Crash notes.** `/data/handset/handset.log` now has a line for every request except the once-a-second poll (`web 3 (192.168.1.40): GET /api/pic?p=...`, the code is not written), and a line when one takes more than four seconds or fails. If Handset dies from a signal or an uncaught error, the log gets lines starting `!!!!` with the signal and what each worker was doing at that moment. If it still closes, send that file.

Checked on a desktop: a stress test of 12 phone-like clients (picture lists and icons in parallel, downloads dropped half way, spare and half-sent connections, odd requests) under a memory checker and a thread checker, with nothing found, and the phone-page test (`app/tests/e2e.js`) gained six checks for the same things (a burst of picture requests, an oversized picture, idle connections, dropped downloads, the log). **Not checked: on a console.** If 1.05 still closes, the `!!!!` lines are the thing to send.

## What changed in 1.04

A bug-fix release. Nothing new to learn: these are things that were wrong in 1.03, found by reading all the code, running the console side under a memory checker against a deliberately hostile game list (1,100 titles with broken metadata, emoji, invalid text, 300-character names), and adding checks to the desktop test. The redraw, `HEAD`, cut-note and stray `.part` bugs were reproduced on a 1.03 build before they were fixed; the others come from reading the code and were checked by the new tests after the fix.

- **Pages redrew for nothing.** Every request for the game list counted as "something changed", so the TV and every open phone page redrew each time a phone opened the Games or Console tab, and about every half minute besides. Now only a real change counts.
- **Sign-in told you the wrong thing.** Opening the page after Handset was restarted said "That code is wrong", when the code you had remembered was simply out of date. It now says Handset was restarted and asks for the new code. After eight wrong tries it said "wrong" again instead of telling you to wait; now it says to wait.
- **Titles.** Games starting with an accent (an "Ü" or "É") were filed under the wrong letter, numbers sorted as "Game 10, Game 2", and "Pokémon" could not be found by typing "pokemon". Fixed on the phone page and on the shelf, which now share the same code for it.
- **Files.** A file name longer than 200 characters lost its ending, so a long-named `.pkg` lost its Install button; the ending is kept now, and the phone uses the name the file was really saved under. Browse showed only the first 500 items of a folder without saying so; it says how many more there are. Half-sent uploads (`.part`) no longer count towards that 500. A resumed upload aimed at a file that was not there left an empty `.part` behind.
- **Notes.** A long note in Japanese or any other non-Latin text was cut in the middle of a character at the 4,000-byte limit, which left broken text in the saved notes. It is cut between characters now.
- **Downloads.** A `HEAD` request for a file sent the whole file as well. It sends only the headers now.
- **The code window.** The web server starts a moment before the 6-digit code is made, and during that moment an empty code would have been accepted. It never is now.
- **A busy console.** When 24 connections were open, the "busy" reply to a 25th had no protection against that phone dropping off, which on the PS4 can end the app. It has it now.
- **The phone apps.** Changing the console address while a check of the old one was still out left the screen saying "PS4 not answering" for the new one; it checks the new one at once. A port such as `:99999` is refused. The app stops asking in the background. If the jump into Handset fails, the reason is shown. Android starts at the shelf, not on a blank page, when the system had dropped the app and has nothing to restore. iPhone gives up opening the live page after 10 seconds and goes back to the shelf, instead of leaving a blank page for a minute.
- **A stale line.** The Console page said "Teletext on the TV" long after the TV was redrawn.

Still not tested on a console or on a phone. The Android app's own build and unit tests pass here, and so does a desktop run of the phone pages against the console code with a stand-in for the app; the iPhone changes (one line) are only built in CI.

## What changed in 1.03

The phone app (above), and a new call on the console, `/api/library`, that lists every title with its version, patch and DLC (the app uses it for the copy). The phone page also gained **Refresh copy** and the stale-copy notice, but only inside the app. The TV is unchanged.

## What changed in 1.02

The TV was redrawn to match the phone: the same printed guide, with real fonts, halftone game icons and a QR code you can scan from the sofa. The games grid went from two across to three, and the PS4 tile got the new look. 1.01 had redrawn the phone page; before that, both screens were teletext.

## Install

1. Copy `IV0000-HNDS00001_00-HANDSETPS4000000.pkg` to a USB stick (exFAT or FAT32).
2. With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it.
3. Start **Handset** from the home screen. The console must be on your Wi-Fi or LAN.

It only uses standard system libraries, so it should run on any firmware GoldHEN supports.

## Using it

1. Start Handset. The TV shows a QR code, the address (for example `192.168.1.24:7410`) and a 6-digit code.
2. On your phone, on the same Wi-Fi, scan the QR code, or open the address and type the code into the six boxes. The code in the QR lets the page sign itself in; it is never sent anywhere but your console.
3. Pick **Games**, **Files** or **Notes** from the tabs along the bottom of the phone page. The TV follows along: new files show a progress bar and notes appear under Notes.

On the TV: **L1/R1** change section, **D-pad** moves, **X** picks, **O** goes home or backs out, **square** writes a note, **triangle** deletes. Press the PS button to leave.

### Games

Lists every installed game and homebrew app (not system apps, and not Handset itself) with its icon. The list is sorted A to Z with a find box. Tap one on the phone, then **Start it**, or move to it on the TV and press X. The TV asks "START IT?" first so a stray tap does nothing. The TV prints Latin, Greek and Cyrillic letters: a title that is wholly in, say, Japanese is shown as "Untitled" there (with its number beneath), and an emoji or CJK character in a note becomes a small dot. The phone shows both in full.

![phone games](screenshots/phone-games.jpg)
![TV games](screenshots/tv-games.jpg)

### Files

- **Send:** choose files on the phone. They go up in 2 MB pieces, so a flaky connection resumes instead of starting again, and several files can be queued. A different file with a name already there is kept beside it as `name (2)`. Pick where they land: the Handset inbox (`/data/handset/inbox`), the Package Installer folder (`/data/pkg`), a USB drive, or `/data`. A `.pkg` that arrives gets an **Install** button on the phone and an X on the TV.
- **Pictures & clips:** your screenshots and video clips, newest first, as a contact sheet of halftone prints. **Save** downloads one to the phone, **View** opens it.
- **Browse:** walk the folders Handset is allowed to reach, download, delete (with a "for good?" question first) and install.

![phone send](screenshots/phone-send.jpg)
![phone pictures](screenshots/phone-pictures.jpg)
![phone browse](screenshots/phone-browse.jpg)
![TV files](screenshots/tv-files.jpg)

### Notes

Type on the phone, press **Send to the TV**, and it shows in large type on the TV. It is also a quick way to get a long string such as a password onto the screen. Press square on the TV and the system keyboard opens, so you can write a note from the controller and read it on your phone (with a **Copy** button).

![phone notes](screenshots/phone-notes.jpg)
![TV notes](screenshots/tv-notes.jpg)

### Console

The console's address, firmware, free space, which phones are connected, a log of what happened, **New code** (locks out every phone but this one) and **Sign out**.

![phone console](screenshots/phone-console.jpg)

## What it can't do

Please read this before you install it.

- **It can't type into other apps or games.** There is no way for a homebrew app on the PS4 to put text into another title's keyboard. The system's keyboard belongs to the app that opened it, and the official PlayStation App only manages it through a private protocol. What Handset does instead is the notes page: phone to TV, and TV to phone.
- **It stops when you leave it.** The PS4 suspends an app that loses focus, and the network stops with it. So Handset only works while it is the app on screen. The system runs one title at a time, so a game started from your phone closes Handset; on the one console it has been tried on, the PS4 refused to start it while Handset was open, and you have to press the PS button and start it from the home screen, and you cannot use the phone as a remote *during* a game. Reopen Handset from the home screen afterwards. Running in the background would need a system-level daemon or a GoldHEN plugin; both are possible in principle, neither is in this version, and a plugin from a sibling project here (a game-time music plugin) was dropped after it froze a game.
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
| `/data/handset/handset.log` | Log. Attach it to a bug report. Lines starting `layout:` show what the PS4 keeps in the patch and DLC folders; lines starting `web` list what the phone asked for; lines starting `!!!!` are written if Handset dies |

When the console stops answering, a black strip across the top of the phone page says **No signal** until it is back.

## Build

You need the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2 and `clang`/`lld`. All paths are relative to `source/`.

```sh
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
# on newer Linux: export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 and put OpenSSL 1.1 on LD_LIBRARY_PATH
make              # writes IV0000-HNDS00001_00-HANDSETPS4000000.pkg
make host         # desktop test build: bin/handset-host
```

Nothing else needs building: the only libraries are the toolchain's own, and the phone page is plain files in `assets/misc/` (HTML, CSS, one script, two fonts and a paper-grain tile) that the app serves from memory. They sit in `assets/misc` only because the toolchain's PKG tool accepts that folder name. The TV draws itself with the same fonts as plain TrueType files in `assets/fonts/` and the same paper tile.

The desktop build serves on `127.0.0.1:7410`, prints the address with the code, and draws the TV into memory so it can be scripted:

```sh
python3 tests/make_fake_root.py /tmp/hroot ..          # a pretend console: games, captures, a PKG
HANDSET_ROOT=/tmp/hroot HANDSET_FAKE_NET=192.168.1.24/255.255.255.0 \
HANDSET_SCRIPT="W60 @home 2 W20 D R @games Q" bin/handset-host
```

`HANDSET_SCRIPT` takes `U D L R X O S T` (buttons), `1 2` (L1, R1), `W<n>` (wait n frames), `@name` (save `name.ppm`) and `Q` (quit). `HANDSET_ROOT` is a stand-in for the console's file system, `HANDSET_ASSETS` points at the web files (the fonts are read from `../fonts` next to it), `HANDSET_FAKE_TEXT` answers the keyboard prompt.

Source map: `src/server.cpp` the HTTP server and API (`/api/library` for the phone app's copy, `/ping` for finding the console), `src/app.cpp` shared state (games, notes, transfers), `src/tv.cpp` the TV pages and the controller, `src/print.cpp` the TV's drawing layer (paper, text, shapes, halftone pictures, QR code), `src/platform.cpp` the console calls (launching, installing, keyboard) and their desktop stand-ins, `assets/misc/` the phone page, `assets/fonts/` the TV's fonts (Source Serif stands in for Greek and Cyrillic). Tools in `tools/`: `gen_webicon.py` draws the PS4 tile and the phone's home-screen icon, `gen_paper.py` the paper grain, `subset_fonts.py` cuts League Gothic and Newsreader down to Latin (woff2 for the phone, static TrueType for the TV).

### The phone apps

The apps live in `app/`. Both carry the same web pages: the shelf (`app/www/`) and the pieces it shares with the live page (`source/assets/misc/`: the stylesheet, fonts, paper tile, `halftone.js` and `native.js`). `app/build-www.sh` puts them together into `app/build/assets/www`. The apps only add a thin native layer: a web view, a small bridge (the list of calls is at the top of `native.js`), the console's address, a few files for the copy, and the Wi-Fi search.

```sh
# Android: JDK 17 and the Android SDK (platform 34). Writes app/android/app/build/outputs/apk/release/app-release.apk
cd app/android && ./gradlew assembleRelease testDebugUnitTest

# iPhone: macOS with Xcode and XcodeGen (brew install xcodegen)
./app/build-www.sh && cd app/ios && xcodegen generate
xcodebuild -project Handset.xcodeproj -scheme Handset -configuration Release -sdk iphoneos \
  -destination 'generic/platform=iOS' CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO CODE_SIGN_IDENTITY="" build
# then zip the .app inside a folder called Payload to make the .ipa (the "Handset apps" workflow does this)

# the page tests: needs the desktop build (make host in source/) and Playwright for Node
node app/tests/e2e.js <repo-root> <fake-console-root> <screenshots-folder>
```

The `Handset apps` workflow (`.github/workflows/handset-apps.yml`) builds both apps on every change, and from the Actions tab it can attach the IPA to a release.

## Licences and credits

Handset's own code has no licence file yet, like Pad Tester, Ambient Frame and Uplink. It bundles:

- [League Gothic](https://github.com/theleagueof/league-gothic) (The League of Moveable Type) and [Newsreader](https://github.com/productiontype/Newsreader) (Production Type), SIL Open Font License: the headlines and text on both screens, cut down to Latin
- [Source Serif Pro](https://github.com/adobe-fonts/source-serif) (Adobe), SIL Open Font License: Greek and Cyrillic letters on the TV
- Licence texts for all three are in `source/assets/licences/`
- [cJSON](https://github.com/DaveGamble/cJSON) (MIT)
- [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) by Project Nayuki (MIT)
- [stb_image and stb_truetype](https://github.com/nothings/stb) (public domain), to read game icons and draw the TV's text
- libjbc, the sandbox escape that GoldHEN apps use
- `sce_module/` and `sce_sys/about/right.sprx` from the OpenOrbis toolchain samples

Handset is not affiliated with or endorsed by Sony. PlayStation and PS4 are trademarks of Sony Interactive Entertainment.
