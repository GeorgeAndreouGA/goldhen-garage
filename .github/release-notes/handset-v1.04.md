Use your **phone as a remote** for the PS4: scan the QR code on the TV, then start installed games, send files and PKGs to the console, pull screenshots and clips off it, and pass notes to the TV.

## Fixed in 1.04

A round of bug fixes, found by reading the code and running the console side under a memory checker with a deliberately broken game list:

- The TV and phone pages no longer redraw whenever the game list is asked for (it counted as a change every time).
- Sign-in says "Handset was restarted, type the new code" when the remembered code is out of date, and "wait a minute" after too many wrong tries, instead of "That code is wrong" both times.
- Games starting with an accent are filed under the right letter, "Game 2" sorts before "Game 10", and "pokemon" finds "Pokémon". Same on the shelf.
- A long file name keeps its `.pkg` ending (so Install still shows); a folder with more than 500 items says so; half-sent uploads are not listed; a long note in non-Latin text is no longer cut in the middle of a character.
- A `HEAD` request no longer sends the whole file, and the console no longer accepts an empty code in the instant before the real one is made.
- In the apps: changing the console address while a check is running now checks the new one, a port that is not one is refused, Android no longer opens a blank page after the system drops the app, and iPhone gives up on a PS4 that went off after 10 seconds.

## The phone apps for Android and iPhone (new in 1.03)

- A **shelf**: a copy of your game library that stays on the phone, so you can see your games with the PS4 off. Each game shows its icon, **version**, the **firmware** it needs, its size, whether a **patch** is installed, and its **DLC** by name. Games you remove from the PS4 stay on the shelf, greyed.
- **Refresh copy** (Console tab) whenever you like. The first sign-in inside the app copies the library by itself, and the Games tab says when the PS4 has changed since your last copy.
- The app finds the PS4 on your Wi-Fi, remembers it, and goes straight into the live page when Handset is open on the TV. Otherwise you get the shelf and a "PS4 not answering" stamp with the date of the copy.
- Everything else (games, files, pictures, notes) works as before. The page in a phone browser is unchanged.

## Install

- **PS4:** copy `IV0000-HNDS00001_00-HANDSETPS4000000.pkg` to a USB stick (exFAT or FAT32), or send it to `/data/pkg/` with GoldHEN's FTP server (port 2121). With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it. Title ID `HNDS00001`.
- **Android 8 or newer:** open `Handset-1.04.apk` on the phone and allow installing unknown apps when asked.
- **iPhone / iPad, iOS 15 or newer:** `Handset-1.04.ipa` is **not signed** (Apple only runs signed apps), so install it with AltStore, SideStore or Sideloadly using your own Apple ID. With a free Apple ID it has to be signed again every 7 days. Allow "local network" when it asks, or it can't see the console.

## Limits

- The shelf shows what was on the PS4 when you last copied it. Starting games, files and notes still need the PS4 on with Handset open. The app can't turn the PS4 on.
- Versions and DLC are read from where the PS4 is believed to keep them; that has not been checked on a console. If the shelf says "not reported" or "none" for something you have, attach `/data/handset/handset.log` (lines starting `layout:`) to an issue.
- Handset can't type into other apps and games, and it only works while it is the app on screen.

_Not yet tested on a console, and the apps have not been run on a real phone or an emulator. The Android app builds and passes its unit tests, the iPhone app builds in CI (and starts in the iOS simulator), and the phone pages were driven end to end in a desktop browser against the console code._

Controls, settings and what's still untested: [handset/README.md](https://github.com/GeorgeAndreouGA/goldhen-garage/blob/main/handset/README.md). Source: [handset/source](https://github.com/GeorgeAndreouGA/goldhen-garage/tree/main/handset/source) (PKG) and [handset/app](https://github.com/GeorgeAndreouGA/goldhen-garage/tree/main/handset/app) (phone apps).
