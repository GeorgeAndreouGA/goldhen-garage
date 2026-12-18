# Loupe

**Tested on a PS4:** not yet.

A homebrew app for a jailbroken PS4 (GoldHEN) that **checks your installed games for damage** and **tells you which ones are out of date**. It reads the package files the console keeps for each game, update and add-on, compares them with the fingerprints every PS4 package carries about itself, and says which ones no longer match, were cut short, or are gone. It also looks over `.pkg` files you have lying on a USB drive before you install them, and asks Sony's patch server which games have a newer version.

It looks like a **light table in a darkroom**: every game is a frame on a strip of film. A game nobody has looked at is an orange negative; as Loupe checks it, it develops into a picture. A sound game gets a chalk tick, a damaged one a red grease-pencil cross, a doubtful one a yellow question mark. A game that is behind on updates has a piece of tape stuck on it with the new version.

![the contact sheet](screenshots/table.jpg)
*Every picture on this page is from the desktop test build, with a made-up console: the games, their versions and the damage are invented. Nothing here is a console capture.*

## Where it stands

It builds, links and runs in a desktop test build, where every page was clicked through, and the part that does the checking was tested hard: against [OpenOrbis' `pkg_validate`](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) on real packages with bytes flipped on purpose (203 checks, no disagreement), and the update lookup against Sony's real server, through the pinned certificate. The package this repo ships passes its own checker. **Nobody has run it on a console.** What that leaves open, plainly:

- **The layout of a real console's game folders.** Loupe expects `/user/app/<TITLEID>/app.pkg`, `/user/patch/<TITLEID>/patch.pkg` and `/user/addcont/<TITLEID>/<label>/ac.pkg`, with `param.sfo` and `icon0.png` in `/user/appmeta/<TITLEID>`. That is what the homebrew community documents, but it has not been checked on a console. Whatever else is in a game's folder is checked too (it must at least read cleanly), and the **Notes** page has a slip, "what the console said", that lists what Loupe found. If your games show up with nothing to check, pasting that slip into an issue is the most useful thing you can do.
- **Whether an installed `app.pkg` still matches its own header.** Some firmware may rewrite the installed copy. Loupe notices when *every* package on the console disagrees with its header in the same way and then says "unsure, this points at the console" instead of calling every game damaged.
- **How fast a PS4's drive reads**, and so how long a full proof takes. On a desktop it reads about 240 MB a second. The darkroom measures the real speed and shows the time left.

## What it checks

Two depths:

- **A quick look** reads a few kilobytes: the package header, its table of contents and the end of the file. It catches a copy that stopped half way, a file that is not a package at all, one that is only zeros, a missing or empty game folder, and a missing `param.sfo`. It does not read the game data, so it can say **LOOKS FINE** but never **SOUND**.
- **A proof** reads everything the package has a fingerprint for (all of it, for a game: allow minutes for a big one) and compares each SHA-256 with the one stored in the package header: the header, every entry, the digest table, the body, and the whole game file-system image. One flipped bit anywhere shows up. A proof gives **SOUND** or **FLAWED**.

| Word | Meaning |
| --- | --- |
| **SOUND** | Every fingerprint the package keeps of itself matches the bytes on disk |
| **LOOKS FINE** | A quick look found nothing wrong |
| **FLAWED** | A fingerprint does not match, the file is cut short or not a package, a folder is missing or empty, or the drive could not read it |
| **UNSURE** | The signs point at the console rather than the file (see below), or the folder is not in the console's own list |
| **NOT CHECKED** | Nothing has been looked at yet |

**Unsure is not a way of hedging.** There are two situations where a mismatch is probably not damage. If a package's game image disagrees with its header but is **byte for byte what it was when you last proved it**, it has not changed since: Loupe keeps a fingerprint of every proof (the "seal") and says so. And if **every** proved package on the console disagrees with its header the same way, with none sound, the console is rewriting installed copies; Loupe says that instead of marking every game as damaged.

**What it cannot do.** It does not check Sony's RSA signatures on a package. That takes keys Loupe does not have, and a signature cannot tell damage from tampering anyway. It cannot repair anything, and it never writes to a game's folders. It does not look inside saves or trophies.

## The pages

**Table.** A contact sheet: strips of eight frames, with the number and name of each game printed on the film's edge. **L2 / R2** change the filter (all, needs attention, behind on updates, not checked). **X** opens a game under the loupe.

![a game under the loupe](screenshots/loupe.jpg)

**A game under the loupe.** A brass magnifier over the game's picture with a rubber stamp for the verdict, and a proof sheet beside it: one tab per file (the game, each update, each add-on, and the console's own records of the title), the checks that were run with a tick or a cross each, what is wrong in plain words and what to do about it in felt-pen. At the foot, what Sony says about updates. **Square** proofs the whole game, **Triangle** takes a quick look.

**Darkroom.** While a proof runs, the room switches to a safelight: the frame in the tray develops as its file is read, a red seven-segment timer counts down, and a strip shows what is next. You can leave the darkroom with **Circle** and the work goes on in the background (the header shows how far it has got); **Triangle** stops it. Whatever was finished stays finished.

![the darkroom](screenshots/darkroom.jpg)

**Editions.** The updates page: every store game as a strip with the version you have, the newest version Sony lists, the size of the update and the firmware it asks for. Games that are behind come first, with a piece of yellow tape. If an update asks for a newer system software than your console has, the row says so.

![editions](screenshots/editions.jpg)

**Loose prints.** `.pkg` files on a USB drive (up to two folders deep), in `/data/pkg` and in Handset's inbox, each as a print: its picture, name, version and the firmware it needs. A download that stopped half way, or a file that is only zeros, shows up here *before* you try to install it. **X** proves one, **Square** proves them all.

![loose prints](screenshots/loose.jpg)

**Notes.** The settings, and a slip with what the console said.

![notes](screenshots/notes.jpg)

A game nobody has looked at yet:

![before checking](screenshots/unchecked.jpg)

## Updates

Loupe asks the same server your console asks, for the newest version of each store game (title ids `CUSA#####`), at
`https://gs-sec.ww.np.dl.playstation.net/plo/np/<TITLEID>/<hash>/<TITLEID>-ver.xml`. **Only the title id goes out**, nothing about you, your account or your console. A game with no update gets a "not found", which Loupe reads as "no update listed".

Sony's server presents a certificate signed (SHA-1, RSA 2048) by Sony's own private authority, "SCEI DNAS Root 05", which is not in any public trust store. So Loupe **pins that one root** (`src/sony_root.h`) and allows SHA-1 for it alone; the connection is encrypted and checked against it, and nothing else is trusted for that host. Homebrew and games without a store id are not asked about. The lookup stops by itself after three failures in a row, with a note, so a console that is offline is not left waiting.

Loupe tells you a newer version **exists**. It does not download or install it. Install it from the console's own update screen or a package you trust.

## Install

1. Copy `IV0000-LOUP00001_00-LOUPEPS400000000.pkg` to a USB stick (exFAT or FAT32).
2. With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it.
3. Start **Loupe** from the home screen. Leave with the PS button, or **OPTIONS > Leave Loupe**.

It uses only standard system libraries, so it should run on any firmware GoldHEN supports. It needs a network only for the update lookup.

## Controls

| Where | Buttons |
| --- | --- |
| Everywhere | **L1 / R1** change page. **OPTIONS** opens the menu (proof everything, quick look at everything, ask Sony about every update, save a report, look the console over again, leave) |
| Table | **D-pad** move, **X** open under the loupe, **Square** proof, **Triangle** quick look, **L2 / R2** change filter |
| Under the loupe | **Left / Right** another file of the game, **Up / Down** another game, **Square** proof, **Triangle** quick look, **R2** ask Sony, **Circle** back |
| Darkroom | **Circle** keep working in the background, **Triangle** stop |
| Editions | **Up / Down** move, **X** ask about this game, **Square** ask about every game |
| Loose prints | **D-pad** move, **X** proof one, **Square** proof all, **Triangle** look for new files |
| Notes | **Up / Down** move, **X** switch or run |

(If the console uses Circle as its confirm button, the confirm and back buttons swap, as everywhere else on it.)

## What it keeps

Everything is in `/data/loupe/`:

| File | What it holds |
| --- | --- |
| `history.tsv` | The last result for every file it checked: size, date, verdict, the check list and the fingerprint (so it can tell "changed" from "same as before") |
| `updates.tsv` | The last answer from Sony for every game |
| `settings.ini` | The three switches on the Notes page |
| `report.txt` | The last saved report: flawed and unsure games with what to do, games behind on updates, loose packages |
| `log.txt` | A short log, for bug reports |

**Save a report** (OPTIONS menu or Notes) also writes a dated copy to a `Loupe` folder on a plugged-in USB stick. Nothing is ever deleted from your games, and "Forget what Loupe remembers" only clears the two history files.

## Testing

On a Linux desktop, from `source/`:

```
./deps/build-deps.sh   # once: mbedTLS for the update lookup (host and PS4)
make host              # bin/loupe-host, the whole app with a software screen
make tests             # needs the OpenOrbis toolchain for the comparison with its validator
```

- `tests/pkg_test.py` takes real packages, flips a bit in each part in turn (header, a table, the body, the game image, the tail), cuts them short and pads them, and compares Loupe's verdict with `PkgTool pkg_validate`'s. 203 checks, no disagreement. (PkgTool gives up on a flip in the header's own length fields and Loupe calls it flawed.)
- `bin/updates_test` checks the update address against an independent calculation, reads two real answers from Sony's server, takes the highest of several packages, and checks that the pinned certificate accepts the real server's certificate and rejects a damaged copy and the wrong host. With `LOUPE_LIVE=1` it also asks Sony.
- `tests/run_library_test.sh` builds a made-up console (`tools/make_fake_console.py`), starts a stand-in for Sony's server (`tests/mock_updates.py`) and checks the library, the worker and the rules: a game whose folder is gone, an empty one, a missing `param.sfo`, a flipped bit deep in the game data (missed by a quick look, found by a proof), a damaged update on an otherwise sound game, a folder the console does not list, history surviving a restart, the seal, the "every package disagrees" rule, three failed lookups stopping the rest, and cancelling a proof.
- `tools/make_fake_console.py <folder> [--clean] [--many=N]` builds the made-up console the screenshots come from. Run the host build against it with `LOUPE_ROOT=<folder>`; `LOUPE_NOW` sets the clock, `LOUPE_FW` the console's firmware, `LOUPE_UPDATE_BASE` points the update lookup at the stand-in server, `LOUPE_SLOW_MBS=20` slows reading down so a screenshot can catch a proof half way, and `LOUPE_SCRIPT="R R X @name"` presses buttons (U D L R X O S T, 1 = L1, 2 = R1, 3 = L2, 4 = R2, P = options) and saves a screenshot.

What the tests cannot tell is how a real console lays out and keeps its game files, how fast a PS4 reads, and how fast it draws these pages.

## Build

[OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2. Set `OO_PS4_TOOLCHAIN`, run `./deps/build-deps.sh` once (it builds mbedTLS for the console), then `make` inside `source/`. On newer Linux distros PkgTool also needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and OpenSSL 1.1 on `LD_LIBRARY_PATH`. `make icon` repaints `sce_sys/icon0.png` (needs Pillow).

## Credits and licences

Original code. It uses [mbedTLS](https://github.com/Mbed-TLS/mbedtls) (Apache-2.0) for the update lookup, [stb_image and stb_truetype](https://github.com/nothings/stb) (public domain) for pictures and text, and [libjbc](https://github.com/Cryptogenic/PS4-5.05-Kernel-Exploit) for stepping out of the sandbox, the way other GoldHEN apps do. The fonts are open: Barlow and Barlow Condensed (Jeremy Tribby), Covered By Your Grace (Kimberly Geswein) and IBM Plex Mono (IBM), all under the SIL Open Font License; the licence texts are in `source/assets/fonts/`. `sce_module/` and `sce_sys/about/right.sprx` come from the OpenOrbis toolchain samples. No game art is used: the pictures in the screenshots are drawn by a script. PlayStation and PS4 are trademarks of Sony Interactive Entertainment; this is not affiliated with or endorsed by Sony.
