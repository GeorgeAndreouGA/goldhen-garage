# PS4 NetSave

PS4 NetSave is a GoldHEN homebrew app. It finds file servers on your home network (SMB/Samba, FTP, SFTP and NFS), and it backs up your PS4 game saves to one of them. It can also put a backup back onto the PS4.

Version 0.1.6. **Do not use 0.1.4 or 0.1.5**: 0.1.4 opened the live save database directly, and both crashed during backup and restore (the worker thread had too small a stack). 0.1.6 restores saves the way [Apollo Save Tool](https://github.com/bucanero/apollo-ps4) does: the save files are copied back, the restored image is mounted to read its title and icon, and the save list entry is added to `/system_data/savedata/<user>/db/user/savedata.db` by loading it into memory and writing it back in place (with a safety copy in `/data/netsave/undo`). **This has not yet run all the way through on a PS4**.

![Browse screen](screenshots/01-browse.png)
*(Rendered by the Linux test build, not a console capture.)*

## Install

1. Copy `IV0000-NETS00001_00-PS4NETSAVE000000.pkg` (in this folder) to a USB stick, or send it with GoldHEN's Package Installer or Remote Package Installer.
2. Enable GoldHEN, then install the package from Debug Settings → Game → Package Installer.
3. Start **PS4 NetSave** from the home screen. GoldHEN has to be active, because the app uses it to leave the sandbox and read `/user/home`.

## Use

- **Servers → Scan the network.** This checks every address on your subnet for ports 445 (SMB), 21 and 2121 (FTP), 22 and 2222 (SFTP), and 2049 (NFS). Pick a server and a protocol, then sign in:
  - SMB: guest, or a user name and password. Pick a share from the list or type its name. `DOMAIN\user` works.
  - NFS: pick an export.
  - FTP / SFTP: user name and password. FTP also allows an anonymous login.
  - The app only connects and reads the folder list. It writes nothing. Then the browse screen opens.
- **Servers → Add a server by IP address.** Use this if the scan misses your server, or if the server uses another port.
- **Browse** (from the home screen, or ✕ on a server in Servers). Your PS4 saves are on the left, and the server's folders are on the right. Use ← → to switch sides.
  - Right side: ✕ opens a folder, ○ goes up, △ makes a new folder. You start in the login's home folder. The app remembers the last folder you used.
  - Left side: ✕ ticks games, and □ backs up the ticked games (or the highlighted one) into the folder that is open on the right. △ switches PS4 user. The app checks the size of every uploaded file.
  - Restore: on the right, highlight a game folder (`CUSA12345 - Game`) or a dated folder inside it, then press □. The current save is copied to `/data/netsave/undo/...` first. New files are downloaded completely before any old file is replaced.

Close the game before you back up or restore it.

Folder layout on the server:

```
<the folder you opened>/
  CUSA00419 - The Last of Us Remastered/
    2026-11-27_221500/                 one folder per backup; older backups are kept
      sdimg_SAVEDATA00                 encrypted save image
      SAVEDATA00.bin                   sealed key for that image
      netsave.txt                      what this backup is (title id, PS4 user id)
      savedata-db.txt                  this game's rows from the PS4 save database
```

## About encryption (read this)

Each PS4 save is a pair of files:

- `sdimg_<name>`: an encrypted image of the save.
- `<name>.bin`: the key for that image. The key is itself sealed, and only this console's security chip can unseal it.

PS4 NetSave copies both files byte for byte. As a result:

- ✅ A backup restores on the **same PS4**, for the **same user**. That covers a reinstall, a deleted save, or a save you broke.
- ❌ A backup **cannot** be opened on a PC. It also can't be moved to another PS4, or to a different user or PSN account.

Moving saves between consoles or accounts means decrypting the save (mounting it through the system's save-data service) and re-signing it with the new account ID. That's what Apollo Save Tool does. It needs firmware-specific patches, so it's a candidate for a later version and isn't in this one. Raw copying works the same way on every firmware.

## What has and hasn't been tested

Tested in the cloud build environment (`source/tests/hosttest.cpp`, 92 checks, all passing). This used the same backup and restore code, compiled for Linux, against real servers:

| Server | Backup | List backups | Restore (byte-identical) | Wrong password rejected |
|---|---|---|---|---|
| Samba 4.19, SMB3 with login | ✅ | ✅ | ✅ | ✅ |
| Samba guest share, in a subfolder | ✅ | ✅ | ✅ | — |
| vsftpd (FTP) | ✅ | ✅ | ✅ | — |
| OpenSSH (SFTP) | ✅ | ✅ | ✅ | ✅ |
| nfs-ganesha (NFSv3) | ✅ | ✅ | ✅ | — |

These also pass: the SMB share list, the NFS export list, the network scan (it found all four services), and reading game names from `param.sfo`. The UI screens were checked as screenshots from the Linux build.

**Not tested yet. These need a real PS4:**

- The sandbox escape (libjbc through GoldHEN's kexec syscall), and reading `/user/home/*/savedata`.
- Drawing the screen (SDL2), the controller, and the on-screen keyboard. The keyboard is the system IME dialog.
- PS4 user names (`sceUserServiceGetUserName` for users who aren't signed in), and the PS4 network info.
- Whether a restored save loads in the game. Same console and user *should* work. This is the main thing to confirm.

**Guesses and known limits:**

- The PS4 save layout (`/user/home/<id>/savedata/<TITLEID>/sdimg_* + *.bin`) comes from the homebrew community, not from Sony. The app copies every file in the title folder, so small differences shouldn't matter.
- The save list step (0.1.5) is tested only against a made-up copy of the database. It follows Apollo's method: an existing entry is kept, otherwise the entry stored in the backup (0.1.4 and later) is added, otherwise a fresh one is made.
- The scan covers the PS4's own /24 (up to 254 addresses, about 15 seconds). Bigger networks need Add by IP.
- NFS: many servers only accept clients from ports below 1024. If the mount is refused, add `insecure` to the export.
- SFTP accepts any host key. A fingerprint check is a to-do.
- Passwords are stored in plain text in `/data/netsave/servers.ini`.
- When the scan finds Windows/Samba machines, it asks for their names using NetBIOS. Servers that don't answer show by IP.

Log file: `/data/netsave/log.txt`. GoldHEN's klog shows the same lines.

## Build it yourself

> In this repo the code lives in `source/`. Run the build commands from there; file paths below are relative to it.

You need Linux with clang, ld.lld, cmake and git, plus [OpenOrbis PS4 Toolchain v0.5.2](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/tag/v0.5.2).

```bash
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
# PkgTool.Core needs these on newer distros:
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
export LD_LIBRARY_PATH=/path/to/libssl1.1        # libssl.so.1.1 + libcrypto.so.1.1

./deps/build-deps.sh     # optional: deps/ps4 already has the prebuilt PS4 libraries
make                     # -> IV0000-NETS00001_00-PS4NETSAVE000000.pkg
make host                # Linux test builds: bin/netsave-host and bin/hosttest
```

`bin/netsave-host` runs the whole UI on Linux, driven by a script, and saves screenshots. See the `NETSAVE_SCRIPT` comment in `src/ui.cpp`. To run the integration tests, start `tests/run-servers.sh` as root, then run `NETSAVE_FAKE_NET=127.0.0.1/255.255.255.248 bin/hosttest`.

## Code map

All paths are inside `source/`.

| File | What it does |
|---|---|
| `src/main.cpp` | Screens and flow: menus, scan, server setup, the two-pane browser (backup, restore, new folder), help |
| `src/ui.*` | 1080p software framebuffer (SDL2), TrueType text (stb_truetype, IBM Plex Mono + Archivo Black), DualShock input, IME keyboard |
| `src/scan.*` | Non-blocking TCP port scan of the subnet, plus NetBIOS name lookup |
| `src/remote*.cpp` | One backend per protocol behind a common `Remote` interface |
| `src/saves.*` | Finds saves, reads game names from `param.sfo`, backs up, verifies, restores (with an undo copy) |
| `src/platform.*` | PS4 specifics: jailbreak, users, network info, notifications, entropy for SSH |
| `src/config.*` | Saved servers |
| `deps/` | Library build script, a CMake toolchain file, and two small patches (see below) |

Patches to the libraries:

- `libsmb2-guest.patch`: don't sign guest/anonymous SMB sessions. Without it, Samba refuses guest shares with ACCESS_DENIED.
- `libnfs-ps4.patch`: the OpenOrbis headers have no `sin6_len`.

## Licenses

SQLite (public domain) is in `source/third_party/sqlite`.


- [libsmb2](https://github.com/sahlberg/libsmb2) and [libnfs](https://github.com/sahlberg/libnfs): LGPL-2.1. `source/deps/build-deps.sh` fetches the exact source commits used, and the patches are in `deps/`.
- [libssh2](https://github.com/libssh2/libssh2): BSD-3-Clause.
- [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 3.6.4: Apache-2.0.
- [stb_truetype](https://github.com/nothings/stb): public domain / MIT.
- [ps4-libjbc](https://github.com/sleirsgoevy/ps4-libjbc): sandbox escape (no license file in the repo).
- IBM Plex Mono and Archivo Black fonts: SIL Open Font License (copies in `source/assets/fonts/`).
