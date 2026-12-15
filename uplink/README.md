# Uplink

A homebrew app for a jailbroken PS4 (GoldHEN) that sends files from the console to **Google Drive, Dropbox, OneDrive or MEGA**: your screenshots and video clips, zipped save folders, anything on a USB drive, or any folder you pick.

Uplink looks like a piece of airmail (cream paper, a red and blue border, tickets and rubber stamps) and plays a calm tune while it is open. Triangle on the main screen switches the music off, and it stays off ([more below](#music)).

**Tested on a PS4: not yet.** It builds, links and runs in a desktop test build, where every screen was clicked through and the uploads were checked byte for byte. MEGA was also tried against the real MEGA servers with a throwaway account. Nobody has run it on a console, and Google Drive, Dropbox and OneDrive have only been tried against a local stand-in for their servers, because each of them needs its own registration first (see [SETUP.md](SETUP.md)). If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml).

![home](screenshots/home.jpg)
*(Desktop test build with a fake file tree, not a console capture.)*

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

Ticked folders are zipped on the console first (stored without compression, with ZIP64, so a large folder works), which briefly needs as much free space as the folder. If you have more than one account signed in, it asks which one gets the files.

![sending](screenshots/sending.jpg)

![done](screenshots/sent.jpg)

Uploads pick up where they stopped after a dropped connection, and a transient error is retried. For MEGA, the file is encrypted on the console before it leaves. That is slower than the others, and MEGA's sign-in makes the PS4 work out a small puzzle first, which takes a few seconds on a PC and has not been timed on a console yet.

### Where files land

| Service | Folder |
| --- | --- |
| Google Drive | `PS4 Uplink` in My Drive |
| MEGA | `PS4 Uplink` in the Cloud Drive |
| Dropbox | `Apps/<your Dropbox app's name>` |
| OneDrive | `Apps/<your Microsoft app's name>` |

Google Drive, Dropbox and OneDrive only let Uplink see what it uploaded itself. MEGA has no such limit, so a MEGA sign-in can in principle reach the whole account. Uplink only creates its own folder and uploads into it.

### About save data

The saves are zipped as they sit on the console: the raw, encrypted save files. They restore only to the same console and the same user, and there is no restore in Uplink. They are a safety copy, or a way to carry them off the console. For saves you can move between consoles, use [Apollo Save Tool](https://github.com/bucanero/apollo-ps4).

## Music

A calm tune plays on the console's sound output while Uplink is open: a soft pad, a slow bass, a music-box melody with echoes and a hint of shaker, 72 beats a minute, sixteen bars long, then round again. There are no audio files in the package: Uplink makes the sound itself, 48,000 samples a second.

- **Triangle** on the main screen switches it off or on. The choice is kept in `/data/uplink/accounts.json` (`settings.music`).
- It fades in and out instead of cutting.
- While it plays, MEGA's sign-in puzzle uses four of the PS4's processor cores instead of six, so the sound can't be starved. The puzzle takes a little longer.
- If the console won't give Uplink a sound output, the main screen says "no sound output" and the music stays silent. Nothing else changes.

Hear it first: [music-preview.mp3](music-preview.mp3) (one pass of the tune, rendered on a PC by the same code; the console plays it live).

**Not tested on a console yet.** The tune was checked by rendering it on a PC and measuring it (no clipping, no clicks, a soft top end, quiet enough to sit under a TV), but nobody has listened to it through a console, and the console's audio output has not been tried. The way Uplink opens the sound port is the one Lumen uses, and Lumen's sound is known to work on a PS4.

## What it can't do

- It only uploads. It doesn't download, list or delete anything in your cloud account.
- No local or network shares (SMB, FTP, WebDAV, S3): the four cloud services only.
- It isn't a background sync. The console has to stay on and in the app while it sends.

## Files on the console

| Path | What |
| --- | --- |
| `/data/uplink/accounts.json` | Sign-in sessions. Delete it to sign out of everything |
| `/data/uplink/clients.json` | The IDs from [SETUP.md](SETUP.md), if you typed or copied them in |
| `/data/uplink/log.txt` | Log. Attach it to a bug report |
| `/data/uplink/tmp/` | Where folders are zipped before upload. Cleaned up afterwards |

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

`UPLINK_SCRIPT` takes `U D L R X O S T` (buttons; **O** on the main screen leaves the program, on the desktop build only), `1 2` (L1, R1), `W<n>` (wait n frames), `@name` (save `name.ppm`) and `'text` (answer the next keyboard prompt). `UPLINK_PROFILE=1` prints how long drawing a frame takes. `UPLINK_ROOT` is a stand-in for the console's file system. `UPLINK_MOCK=http://127.0.0.1:PORT` sends Google, Microsoft and Dropbox traffic to `tests/mock_cloud.py`.

Tools, in `tools/`:

- `render_music.cpp` renders the background tune to a WAV file: `g++ -O2 -std=c++17 tools/render_music.cpp src/music.cpp -o render_music && ./render_music tune.wav 1`
- `art_gallery.cpp` draws every little picture, stamp and typeface once and saves `gallery.ppm`: `g++ -O2 -std=c++17 tools/art_gallery.cpp src/ui.cpp src/art.cpp src/common.cpp -o art_gallery && ./art_gallery assets/fonts`

Tests, all in `tests/`:

- `run_cloud_test.sh <cacert.pem>` runs Drive, OneDrive and Dropbox uploads (including injected failures) against the mock server and compares every received file with its source.
- `mega_crypto_test.cpp` checks MEGA's key derivation and RSA maths against vectors made with independent libraries.
- `mega_live.cpp` creates a throwaway anonymous MEGA account, uploads files of many sizes (one cut off halfway and resumed), and prints what to check.

If you build your own copy, you can bake your IDs in by creating `source/src/clients.local.h` (it is in `.gitignore`):

```cpp
static const char* kBuiltinClients = R"({"google.client_id":"...","google.client_secret":"...","microsoft.client_id":"...","dropbox.app_key":"..."})";
```

## How MEGA works here

There is no official MEGA client for consoles, and MEGA's own SDK is a large C++ project with many dependencies, so Uplink carries a small one of its own: login (including the proof-of-work puzzle MEGA added in 2025, and two-factor), the folder lookup, and chunked uploads with MEGA's end-to-end encryption (AES-CTR with a chunk MAC). It builds on mbedTLS. The protocol follows the open-source [MEGA SDK](https://github.com/meganz/sdk) (BSD-2-Clause) and was checked against the Python `mega.py` library by decrypting what Uplink uploaded.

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
