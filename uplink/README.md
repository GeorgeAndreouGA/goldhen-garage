# Uplink

A homebrew app for a jailbroken PS4 (GoldHEN) that sends files from the console to **Google Drive, Dropbox, OneDrive or MEGA**: your screenshots and video clips, zipped save folders, anything on a USB drive, or any folder you pick. **Receive** goes the other way: look through your cloud on the console and bring files or whole folders back down, to the console or a USB drive. **Files** manages your MEGA from the console, much as a phone or PC would.

Uplink looks like a piece of airmail (cream paper, a red and blue border, tickets and rubber stamps) and plays a calm tune while it is open. Triangle on the main screen switches the music off, and it stays off ([more below](#music)).

**Tested on a PS4: partly.** On a real console, signing in to MEGA and sending a 3 MB file worked, and sending anything over about 12 MB crashed (fixed in 1.06, which has not been run on a console yet). The Files screen and the bulk handling added in 1.07 have not been run on a console either. The rest runs in a desktop test build, where every screen was clicked through and the uploads and downloads were checked byte for byte. MEGA was also tried against the real MEGA servers from a PC with a throwaway account, both ways. Google Drive, Dropbox and OneDrive have only been tried against a local stand-in for their servers, because each of them needs its own registration first (see [SETUP.md](SETUP.md)). If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml).

**1.08 makes save backups go back in.** Up to 1.07 a save zip held the files under the names the console's drive uses (`sdimg_<name>`), while [Apollo Save Tool](https://github.com/bucanero/apollo-ps4) looks for them on a USB stick without the `sdimg_` prefix. Apollo could not find their keys and showed "Encrypted save requires firmware ???". Now the zip is laid out the way Apollo reads it, and **Receive** to a USB drive unpacks it for you, including zips made by 1.07 and earlier ([more below](#about-save-data)). Reported from a real console; the fix has been checked against Apollo's source code and on a PC, not yet on a console.

**1.07 adds Files, for managing your MEGA from the console** ([more below](#managing-mega-files)): new folders, rename, move and copy, the Rubbish Bin, put back and delete for ever, and sending into any folder. It is also better at many files at once:

- A ticked folder can go to MEGA as a folder, with its layout, not only as a zip.
- Files that are already there are skipped, both ways, so running the same Send or Receive again only moves what is new or changed.
- Three failures in a row that point to the connection or the account (or one that needs you to sign in again) stop the batch and say how many files were not tried, instead of failing them one by one.
- Receive now follows folders 24 levels down (it was eight).

**1.06 fixes the crash on larger uploads.** The app closed when a file or save of more than about 12 MB was sent to MEGA. The cause was in how the app was built: a small block of start-up data was left out of the package, including the flag that tells the C library to protect memory when two parts of the app work at once. So the screen and the upload could damage each other's memory, and downloads and browsing were exposed to the same fault. The build now keeps that data, and stops with an error if any of it is missing again.

Also in 1.06: a half-sent MEGA upload that has closed the app twice is started afresh instead of being carried on a third time (and one left over from 1.05 is never carried on), and the "Asking MEGA for an upload slot" note no longer stays on screen for the whole transfer.

**1.05:** Greek file and folder names showed as rows of question marks in the lists, and so did Cyrillic in the italic lines. Those letters are now drawn. Japanese and Chinese names still show as question marks (the files themselves are unaffected).

**1.04 was a round of bug fixes**, found by testing Uplink's own code against awkward cases. The ones that could lose or damage files:

- MEGA: an upload resumed after a failure could pick up *another* file's progress and arrive corrupted, and files could go into a "PS4 Uplink" folder you had already deleted.
- Google Drive: the same thing with a folder in the trash, where uploads would be emptied with it.
- Receive: a file of yours whose name ended in `.part` could be deleted.
- A ticked folder that could not be read in full was sent as if it were whole, and zipping `/data` also sent Uplink's own saved sign-ins.

Also fixed:

- On a console, the free-space check read memory that was never filled in, so it could refuse transfers for no reason.
- Cancel could freeze for up to two minutes on a stalled connection.
- A wrong console clock signed you out of MEGA.
- A Dropbox app without write permission looped for ever.
- MEGA shared folders were invisible, and a shared "PS4 Uplink" folder was made a second time.
- Smaller screen and browsing faults, and closing after a start-up error (it could end in a PS4 crash message).

These are covered by tests on a PC, and MEGA was run again against the real servers. None of it has been checked on a console.

**1.03 fixed the first console report:** on a real PS4 version 1.02 could not reach MEGA at all. The cause was the console's name lookup, which the toolchain's C library cannot do (details [below](#network-on-the-console)), so no server name could be turned into an address. 1.03 does its own lookup. That has been checked against a stand-in DNS server and the real MEGA servers from a PC, but not yet on a console.

![home](screenshots/home.jpg)
*(Desktop test build with a fake file tree, not a console capture. The same goes for every picture on this page.)*

## Install

1. Copy `IV0000-UPLK00001_00-UPLINKPS40000000.pkg` to a USB stick (exFAT or FAT32).
2. With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it.
3. Start **Uplink** from the home screen. Press the PS button to leave.

It only uses standard system libraries, so it should run on any firmware GoldHEN supports. It needs the console to be online.

## Signing in

Open **Accounts** and pick a service.

| Service | How you sign in | Works out of the box? |
| --- | --- | --- |
| **MEGA** | Type your e-mail and password (and the 6-digit code if you use two-factor). | **Yes** |
| **Google Drive** | A code and a QR code appear. Scan it with your phone, type the code, approve. | Needs [SETUP.md](SETUP.md) first |
| **OneDrive** | Same as Google Drive. | Needs [SETUP.md](SETUP.md) first |
| **Dropbox** | A QR code opens Dropbox's approval page on your phone, which then shows a code to type on the console. Dropbox has no approve-by-code option for apps like this. | Needs [SETUP.md](SETUP.md) first |

![accounts](screenshots/accounts.jpg)

![sign in with a code](screenshots/sign-in-device.jpg)

![sign in with Dropbox](screenshots/sign-in-dropbox.jpg)

**Why three of the four need setup.** Google, Microsoft and Dropbox only let an app sign people in once the person who made the app has registered it with them, and that registration carries an ID that identifies the app. Uplink doesn't ship with one, because Google's registration includes a secret that doesn't belong in a public repository. [SETUP.md](SETUP.md) walks through registering your own, about five minutes per service, and then you can either type the IDs into the console or drop them in a file. MEGA has no such step.

What Uplink keeps: only the session or refresh token the service hands back, in `/data/uplink/accounts.json`. Your MEGA password is never written down. Google, Dropbox and OneDrive never see or hand over your password at all.

## Sending files

**Send** lists where files can come from. Move with the D-pad, press **X** to open a folder, **square** to tick a file or folder, **OPTIONS** to tick every file in the folder, **triangle** to send.

| Source | What it is |
| --- | --- |
| Screenshots, Video clips | `/user/av_contents/photo` and `/video`, newest first |
| Save data | Your games' saves, named after the game. Each is zipped into one file |
| USB drive 0 to 7 | Anything plugged in |
| Anywhere on the console | `/data`, `/user` and the rest of what the app can reach |

![send menu](screenshots/send-menu.jpg)

![pick files](screenshots/pick.jpg)

When you send a folder to MEGA, Uplink asks how it should go: **as folders**, keeping the layout, or **as one zip each**. For the other services, and always for save data, a ticked folder is zipped on the console first (stored without compression, with ZIP64, so a large folder works), which briefly needs as much free space as the folder. Empty folders are not recreated when a folder goes up as folders. Uplink's own `accounts.json` and `clients.json` are left out of any zip. If something in a folder cannot be read, the folder is not sent and the summary says what it was. If you have more than one account signed in, it asks which one gets the files.

![how folders go](screenshots/send-folders.jpg)

![sending](screenshots/sending.jpg)

![done](screenshots/sent.jpg)

Uploads pick up where they stopped after a dropped connection, and a transient error is retried. For MEGA, the file is encrypted on the console before it leaves. That is slower than the others, and MEGA's sign-in makes the PS4 work out a small puzzle first, which takes a few seconds on a PC and has not been timed on a console yet.

### Where files land

| Service | Folder |
| --- | --- |
| Google Drive | `PS4 Uplink` in My Drive |
| MEGA | `PS4 Uplink` in the Cloud Drive, or the folder you were in when you chose **Send files here** |
| Dropbox | `Apps/<your Dropbox app's name>` |
| OneDrive | `Apps/<your Microsoft app's name>` |

Google Drive, Dropbox and OneDrive only let Uplink see what it uploaded itself (Dropbox and OneDrive: the whole Uplink app folder). MEGA has no such limit, so a MEGA sign-in reaches the whole account. **Files** and **Receive** show all of it, and **Files** changes it only when you ask.

### About save data

The saves are the raw, encrypted save files, so they **restore only to the same console and the same user**. For saves you can move between consoles, use [Apollo Save Tool](https://github.com/bucanero/apollo-ps4) itself.

To put a backup back:

1. In Uplink, **Receive** the save zip and pick a **USB drive** as the destination. Uplink keeps the zip in `Uplink/` and also unpacks it into `PS4/SAVEDATA/` on the stick.
2. Open Apollo Save Tool, **USB Saves**, **Bulk Save Management**, **Copy all Saves to HDD**. This copies every save on the stick and replaces saves of the same name on the console without asking. To copy one only, open it in the list instead.

Uplink itself never writes into the console's save folders; Apollo does, because the console also needs its save database updated. Nothing already on the stick is replaced: if it holds a different copy of the same saves, Uplink says where and leaves it alone. If you receive several backups of one game at once, the newest gets the stick.

You can also unzip a backup made by 1.08 or later yourself, at the root of the stick. A zip from 1.07 or earlier needs the `sdimg_` taken off the front of its file names (leave the `.bin` files as they are), and the files must sit two folders below `PS4/SAVEDATA`, such as `PS4/SAVEDATA/0000000000000001/CUSA05571/`.

## Managing MEGA files

**Files** on the main screen opens your whole Cloud Drive. It needs a MEGA sign-in; the other three services have no Files screen.

| Button | Does |
| --- | --- |
| **X** | open a folder, or see what can be done with a file |
| **Square** | tick or untick, to act on several things at once |
| **Triangle** | Move to, Copy to, Rename, Get to the console, Move to the Rubbish Bin, Details |
| **OPTIONS** | New folder, Send files here, Tick everything, Sort (name, newest, largest), Rubbish Bin, Look again |
| **Circle** | up one folder, or leave from the top |

![files](screenshots/files.jpg)

![actions](screenshots/files-actions.jpg)

![move to](screenshots/files-move.jpg)

- **Move to** and **Copy to** ask for a folder: **X** opens it, **triangle** puts the items there, **square** makes a new folder. A copy is made on MEGA's side, so nothing is downloaded or uploaded again.
- **Rubbish Bin** is the same one MEGA's own apps use. **Put back** returns things to the folder they came from.
- **Delete for ever** and **Empty the Rubbish Bin** work only inside the Rubbish Bin, ask first, and need **triangle** rather than the usual button. They cannot be undone.
- **Send files here** sends from the console or a USB drive into the folder you are looking at.
- **Look again** picks up changes made on your phone or computer.

![rubbish bin](screenshots/files-bin.jpg)

Moving things into a folder that someone else shared with you has not been tried.

## Receiving files

**Receive** is Send in reverse. Pick an account (if you have several), then walk through its folders:

| Button | Does |
| --- | --- |
| **X** | open a folder, or tick a file |
| **Square** | tick or untick the highlighted file or folder |
| **OPTIONS** | tick every file in this folder |
| **Triangle** | get what is ticked |
| **Circle** | up one folder, or leave from the top |

![pick an account](screenshots/receive-from.jpg)

![pick files](screenshots/receive-pick.jpg)

A ticked folder comes down with everything inside it (up to 24 levels and 20,000 files in one go). Then, if a USB drive is plugged in, Uplink asks where the files should go; otherwise they go to `/data/uplink/downloads`. On a USB drive they go into a folder called `Uplink`. The choice is remembered.

![save to](screenshots/receive-save-to.jpg)

![confirm](screenshots/receive-confirm.jpg)

![receiving](screenshots/receive-progress.jpg)

![received](screenshots/receive-done.jpg)

What to expect:

- Folders keep their layout. A file that is already on the console is **never replaced**. If it is identical it is skipped; if it differs, the new copy gets a number, like `photo (2).jpg`.
- Every file is checked as it arrives: against the service's checksum where it gives one (Google Drive, Dropbox, OneDrive for personal accounts), and against MEGA's own integrity check for MEGA. A file that fails is deleted rather than kept. A file arrives under a temporary `.uplink-part` name and is renamed once it is complete, so a half-finished download never looks like a finished one.
- A dropped connection is carried on from where it stopped, up to six times per file, and a stale sign-in is refreshed on the way.
- It stops quietly rather than fill the console's disk: a file that will not fit is skipped and listed at the end.
- On MEGA the whole Cloud Drive is shown. Uplink reads the folder tree once when you open it (a large account takes a moment), decrypts the names and files on the console, and checks MEGA's integrity code at the end of each file.
- Google Drive's code sign-in only allows the `drive.file` permission, so Receive shows **only the files Uplink itself uploaded** into `PS4 Uplink` (Docs, Sheets and shortcuts are left out: there is no file to copy). Dropbox and OneDrive show their Uplink app folder. Dropbox also needs read permission switched on for your app, see [SETUP.md](SETUP.md).
- A save backup received to a USB drive is also unpacked into `PS4/SAVEDATA/`, ready for Apollo Save Tool ([see above](#about-save-data)). Received to the console it stays a zip.

## Music

A calm tune plays on the console's sound output while Uplink is open: a soft pad, a slow bass, a music-box melody with echoes and a hint of shaker, 72 beats a minute, sixteen bars long, then round again. There are no audio files in the package: Uplink makes the sound itself, 48,000 samples a second.

- **Triangle** on the main screen switches it off or on. The choice is kept in `/data/uplink/accounts.json` (`settings.music`).
- It fades in and out instead of cutting.
- While it plays, MEGA's sign-in puzzle uses four of the PS4's processor cores instead of six, so the sound can't be starved. The puzzle takes a little longer.
- If the console won't give Uplink a sound output, the main screen says "no sound output" and the music stays silent. Nothing else changes.

Hear it first: [music-preview.mp3](music-preview.mp3) (one pass of the tune, rendered on a PC by the same code; the console plays it live).

**Not tested on a console yet.** The tune was checked by rendering it on a PC and measuring it (no clipping, no clicks, a soft top end, quiet enough to sit under a TV), but nobody has listened to it through a console, and the console's audio output has not been tried. The way Uplink opens the sound port is the one Lumen uses, and Lumen's sound is known to work on a PS4.

## What it can't do

- Files manages MEGA only. Google Drive, Dropbox and OneDrive can be sent to and received from, but not rearranged; Uplink never deletes or changes anything there.
- Receive can't see all of Google Drive (see above), and it doesn't put saves into a game by itself: that last step is Apollo Save Tool's.
- Receive copies files down; it isn't a sync. Nothing is watched or kept up to date.
- No local or network shares (SMB, FTP, WebDAV, S3): the four cloud services only.
- It isn't a background sync. The console has to stay on and in the app while it sends.

## Files on the console

| Path | What |
| --- | --- |
| `/data/uplink/accounts.json` | Sign-in sessions. Delete it to sign out of everything |
| `/data/uplink/clients.json` | The IDs from [SETUP.md](SETUP.md), if you typed or copied them in |
| `/data/uplink/log.txt` | Log. Attach it to a bug report |
| `/data/uplink/tmp/` | Where folders are zipped before upload. Cleaned up afterwards |
| `/data/uplink/downloads/` | Where Receive puts files unless you pick a USB drive. Yours to keep or delete |
| `<USB drive>/Uplink/` | Where Receive puts files when you pick a USB drive |

## Build

You need the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2, `clang`, `lld`, `cmake`, `git` and `python3`. All paths are relative to `source/`.

```sh
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
# on newer Linux: export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 and put OpenSSL 1.1 on LD_LIBRARY_PATH
./deps/build-deps.sh      # once: builds mbedTLS 3.6.4 for the PS4 (and the host)
make                      # writes IV0000-UPLK00001_00-UPLINKPS40000000.pkg
make host                 # desktop test build: bin/uplink-host
```

The desktop build draws into memory instead of the screen, so it can be driven by script:

```sh
UPLINK_ROOT=/tmp/fake UPLINK_ASSETS=assets UPLINK_SCRIPT="W3 D X W3 @accounts" bin/uplink-host
```

`UPLINK_SCRIPT` takes `U D L R X O S T` (buttons; **O** on the main screen leaves the program, on the desktop build only), `1 2` (L1, R1), `P` (OPTIONS), `W<n>` (wait n frames), `@name` (save `name.ppm`) and `'text` (answer the next keyboard prompt). `UPLINK_PROFILE=1` prints how long drawing a frame takes. `UPLINK_ROOT` is a stand-in for the console's file system. `UPLINK_MOCK=http://127.0.0.1:PORT` sends Google, Microsoft and Dropbox traffic to `tests/mock_cloud.py`; start that with `MOCK_LIB=<folder with gdrive/, onedrive/ and dropbox/ trees>` to give Receive something to browse.

Tools, in `tools/`:

- `render_music.cpp` renders the background tune to a WAV file: `g++ -O2 -std=c++17 tools/render_music.cpp src/music.cpp -o render_music && ./render_music tune.wav 1`
- `art_gallery.cpp` draws every little picture, stamp and typeface once and saves `gallery.ppm`: `g++ -O2 -std=c++17 tools/art_gallery.cpp src/ui.cpp src/art.cpp src/common.cpp -o art_gallery && ./art_gallery assets/fonts`

Tests, all in `tests/`:

- `run_cloud_test.sh <cacert.pem>` runs Drive, OneDrive and Dropbox uploads (including injected failures) against the mock server and compares every received file with its source. It then browses and downloads a folder tree from the same mock, paged and in the wrong order, with an expired token, a 503, a connection cut halfway through a download, a redirect to another host (OneDrive, which must not receive the token), a wrong checksum and a Dropbox app without read permission (and, for uploads, without write permission, and with the Drive folder in the trash), and checks that the received tree is identical to the one served.
- `run_upload_test.sh` and `run_download_test.sh` drive the upload and download runners with a scripted fake provider: retries, skipped items, no overwriting, no room left, cancelling, no leftover half-finished files, the user's own `.part` files left alone, a destination that disappears, and what a zip must not contain.
- `run_savepack_test.sh` sends a save folder through the upload runner and receives it onto a stand-in USB stick, checking it lands as Apollo reads it; also zips from 1.07, a stick that already has a different copy, damaged zips and zips that are not saves.
- `run_mega_test.sh` drives the MEGA provider against a local stand-in for MEGA: a deleted or moved upload folder, shared folders, resuming the right file, a full account, a wrong clock and a dead session.
- `run_text_test.sh` draws Greek, Cyrillic and accented letters in every face and checks that none comes out as "?".
- `run_net_test.sh` uploads to a server that stops reading half way, and checks that cancelling and timing out take effect at once.
- `mega_crypto_test.cpp` checks MEGA's key derivation and RSA maths against vectors made with independent libraries.
- `mega_live.cpp` creates a throwaway anonymous MEGA account, uploads files of many sizes (one cut off halfway and resumed), then reads them all back, once through the MEGA client and once through the provider and download runner the app uses, and compares every byte.
- `mega_manage_live.cpp` makes, renames, moves, copies, bins, puts back and deletes on a throwaway account, and checks the result after reading the account again.
- `mega_bulk_live.cpp` sends a folder of 150 files, sends it again (all skipped), receives it, compares every file and receives it again (all skipped).

If you build your own copy, you can bake your IDs in by creating `source/src/clients.local.h` (it is in `.gitignore`):

```cpp
static const char* kBuiltinClients = R"({"google.client_id":"...","google.client_secret":"...","microsoft.client_id":"...","dropbox.app_key":"..."})";
```

## Network on the console

The C library that the PS4 toolchain provides cannot look up a server name on a real console: it opens its DNS socket with Linux's flag values and the console's FreeBSD-based system refuses them, so every lookup fails with "System error". Uplink 1.02 used that library and could not reach any service. Since 1.03 `src/dns.cpp` does the lookup itself: it asks the DNS servers the console is set to (read from the console's network settings) over a plain UDP socket, then tries Sony's own resolver, then your router (most routers answer DNS questions), and only if none of those answers asks public DNS (1.1.1.1, then 8.8.8.8). The sockets themselves use the console's own option numbers and wait with `poll()`, because the console ignores socket timeouts.

If something cannot connect, `/data/uplink/log.txt` says which step failed. At start-up it lists the console's network state and DNS servers, and every new connection logs lines like these:

```
net: libSceNet load 0x0, sceNetInit 0x0; console address 192.168.1.20 mask 255.255.255.0
DNS: servers [192.168.1.1] (sceNetGetDnsInfo rc=0x0 192.168.1.1 0.0.0.0; NetCtl primary rc=0x0 '192.168.1.1' secondary rc=0x0 '')
DNS: g.api.mega.co.nz -> 66.203.125.13 via 192.168.1.1
net: connected to g.api.mega.co.nz (66.203.125.13):443 in 31 ms
net: TLS to g.api.mega.co.nz ready in 212 ms (TLSv1.2, TLS-ECDHE-RSA-WITH-CHACHA20-POLY1305-SHA256)
```

A failed step is logged instead (`DNS: server ... could not resolve ...`, `net: POST g.api.mega.co.nz/cs failed: ...`, `MEGA: the API answered HTTP ...`). Passwords and sign-in tokens are never written to the log (file names can appear when a transfer is retried).

## How MEGA works here

There is no official MEGA client for consoles, and MEGA's own SDK is a large C++ project with many dependencies, so Uplink carries a small one of its own: login (including the proof-of-work puzzle MEGA added in 2025, and two-factor), the folder lookup, chunked uploads with MEGA's end-to-end encryption (AES-CTR with a chunk MAC), and the way back: reading the file tree, decrypting names, and downloading with the chunk MACs checked. It builds on mbedTLS. The protocol follows the open-source [MEGA SDK](https://github.com/meganz/sdk) (BSD-2-Clause) and was checked against the Python `mega.py` library by decrypting what Uplink uploaded.

## Licences and credits

Uplink's own code has no licence file yet, like Pad Tester and Ambient Frame. It bundles:

- [mbedTLS](https://github.com/Mbed-TLS/mbedtls) 3.6.4 (Apache-2.0) for TLS and the cryptography
- [cJSON](https://github.com/DaveGamble/cJSON) (MIT)
- [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) by Project Nayuki (MIT)
- [stb_truetype](https://github.com/nothings/stb) (public domain)
- libjbc, the sandbox escape that GoldHEN apps use
- Source Serif Pro (Adobe), Jost (Owen Earl) and IBM Plex Mono fonts (SIL Open Font License; the licence texts are in `source/assets/fonts/`)
- `sce_module/` and `sce_sys/about/right.sprx` from the OpenOrbis toolchain samples
- The Mozilla CA list as `cacert.pem` (MPL-2.0), copied from emby_ps4 at build time

Google Drive, Dropbox, OneDrive and MEGA are trademarks of their owners. This project isn't affiliated with or endorsed by any of them, or by Sony.
