Use your **phone as a remote** for the PS4: scan the QR code on the TV, then start installed games, send files and PKGs to the console, pull screenshots and clips off it, and pass notes to the TV.

## Fixed in 1.07

**A fault in how the PS4 app was built.** A small block of start-up data was left out of the package, including the flag that tells the C library to protect memory when two parts of the app work at once. So the TV screen and the parts that serve your phone could damage each other's memory, which can close the app at any moment. The build now keeps that data, and stops with an error if any of it is missing again. It may be what was behind the crashes of 1.04 on a real console, but that is not proven. The phone apps have no changes besides the number.

## Fixed in 1.06

Faults found by going back over the code.

- **PS4:** Handset used a clock that stands almost still while the app waits, so the wait after wrong codes did not end, phones stayed listed after leaving and new games were slow to appear. Free space was made up. Crash notes read the wrong numbers. The TV clock was not local until a phone signed in. Games on a USB extended storage drive were not listed.
- **Greek and Cyrillic on the TV:** Greek titles showed as "Untitled" and Greek file names and notes as dots. They print and sort properly now.
- **Sending files:** a second file with the same name replaced the first (iPhones call many pictures `image.jpg`); a file could show **Received** when the PS4 had not finished it; **Drop it** left the half-sent file behind; a refused upload only said "the connection dropped"; an abandoned upload showed as arriving for ever.
- **Phone page:** Pictures or Clips could be empty when there were many newer files of the other kind; a slow answer could replace the view you had moved on to; a PS4 that stopped answering was noticed late.
- **Android app:** choosing several files at once sent none of them.
- **Starting a game:** the one try on a real console was refused because Handset was open. If that happens, the phone now says to press the PS button and start the game from the home screen. **This is not known to be fixed.**

## The phone apps for Android and iPhone

- A **shelf**: a copy of your game library that stays on the phone, so you can see your games with the PS4 off. Each game shows its icon, **version**, the **firmware** it needs, its size, whether a **patch** is installed, and its **DLC** by name. Games you remove from the PS4 stay on the shelf, greyed.
- **Refresh copy** (Console tab) whenever you like. The first sign-in inside the app copies the library by itself.
- The app finds the PS4 on your Wi-Fi, remembers it, and goes straight into the live page when Handset is open on the TV.

## Install

- **PS4:** copy `IV0000-HNDS00001_00-HANDSETPS4000000.pkg` to a USB stick (exFAT or FAT32), or send it to `/data/pkg/` with GoldHEN's FTP server (port 2121). With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it. Title ID `HNDS00001`.
- **Android 8 or newer:** open `Handset-1.07.apk` on the phone and allow installing unknown apps when asked.
- **iPhone / iPad, iOS 15 or newer:** `Handset-1.07.ipa` is **not signed** (Apple only runs signed apps), so install it with AltStore, SideStore or Sideloadly using your own Apple ID. With a free Apple ID it has to be signed again every 7 days. Allow "local network" when it asks, or it can't see the console.

## Limits

- The shelf shows what was on the PS4 when you last copied it. Starting games, files and notes still need the PS4 on with Handset open. The app can't turn the PS4 on.
- Versions and DLC are read from where the PS4 is believed to keep them; that has not been checked on a console.
- Handset can't type into other apps and games, and it only works while it is the app on screen.

_1.07 has not been run on a console or a real phone. The phone pages were driven in a desktop browser against the console code. If Handset misbehaves, attach `/data/handset/handset.log` to an issue._

Controls, settings and what's still untested: [handset/README.md](https://github.com/GeorgeAndreouGA/goldhen-garage/blob/main/handset/README.md). Source: [handset/source](https://github.com/GeorgeAndreouGA/goldhen-garage/tree/main/handset/source) (PKG) and [handset/app](https://github.com/GeorgeAndreouGA/goldhen-garage/tree/main/handset/app) (phone apps).
