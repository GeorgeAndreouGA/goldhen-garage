Use your **phone as a remote** for the PS4: scan the QR code on the TV, then start installed games, send files and PKGs to the console, pull screenshots and clips off it, and pass notes to the TV.

## Fixed in 1.05

A crash fix. 1.04 closed on a real console when a phone browsed Pictures and clips and when the Android app signed in. The log showed only the restarts, so the exact cause is not known and could not be reproduced on a desktop; this release changes everything that is known to behave differently on the console:

- The web server uses 12 reusable workers instead of making a thread for every request, and cuts connections that go quiet.
- Socket settings use the console's own (FreeBSD) numbers. The ones in the toolchain's headers were silently refused: the port could not be reused after a restart (Handset moved from 7410 to 7411) and a silent phone held a connection for ever. A phone dropping a download half way can no longer raise `SIGPIPE`.
- Pictures are decoded one at a time, very large ones are skipped, game icons are not decoded twice, and folder walks and library scans are limited.
- A failed request or one bad screen frame no longer ends the app.
- `/data/handset/handset.log` now says what the phone asked for, and if Handset dies it writes the signal and what each worker was doing (lines starting `!!!!`). If it still closes, attach that file.

## The phone apps for Android and iPhone (new in 1.03)

- A **shelf**: a copy of your game library that stays on the phone, so you can see your games with the PS4 off. Each game shows its icon, **version**, the **firmware** it needs, its size, whether a **patch** is installed, and its **DLC** by name. Games you remove from the PS4 stay on the shelf, greyed.
- **Refresh copy** (Console tab) whenever you like. The first sign-in inside the app copies the library by itself, and the Games tab says when the PS4 has changed since your last copy.
- The app finds the PS4 on your Wi-Fi, remembers it, and goes straight into the live page when Handset is open on the TV. Otherwise you get the shelf and a "PS4 not answering" stamp with the date of the copy.
- Everything else (games, files, pictures, notes) works as before. The page in a phone browser is unchanged.

## Install

- **PS4:** copy `IV0000-HNDS00001_00-HANDSETPS4000000.pkg` to a USB stick (exFAT or FAT32), or send it to `/data/pkg/` with GoldHEN's FTP server (port 2121). With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it. Title ID `HNDS00001`.
- **Android 8 or newer:** open `Handset-1.05.apk` on the phone and allow installing unknown apps when asked.
- **iPhone / iPad, iOS 15 or newer:** `Handset-1.05.ipa` is **not signed** (Apple only runs signed apps), so install it with AltStore, SideStore or Sideloadly using your own Apple ID. With a free Apple ID it has to be signed again every 7 days. Allow "local network" when it asks, or it can't see the console.

## Limits

- The shelf shows what was on the PS4 when you last copied it. Starting games, files and notes still need the PS4 on with Handset open. The app can't turn the PS4 on.
- Versions and DLC are read from where the PS4 is believed to keep them; that has not been checked on a console. If the shelf says "not reported" or "none" for something you have, attach `/data/handset/handset.log` (lines starting `layout:`) to an issue.
- Handset can't type into other apps and games, and it only works while it is the app on screen.

_1.05 has not been run on a console yet, and the apps have not been run on a real phone or an emulator. The Android app builds and passes its unit tests, the iPhone app builds in CI (and starts in the iOS simulator), and the phone pages were driven end to end in a desktop browser against the console code._

Controls, settings and what's still untested: [handset/README.md](https://github.com/GeorgeAndreouGA/goldhen-garage/blob/main/handset/README.md). Source: [handset/source](https://github.com/GeorgeAndreouGA/goldhen-garage/tree/main/handset/source) (PKG) and [handset/app](https://github.com/GeorgeAndreouGA/goldhen-garage/tree/main/handset/app) (phone apps).
