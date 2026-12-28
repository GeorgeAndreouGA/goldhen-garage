# Loupe

**Tested on a PS4: partly.** An earlier version was started on a console and a proof was begun there and cancelled. Nothing else has been confirmed, and 1.05 has not been run on one.

A homebrew app for a jailbroken PS4 (GoldHEN) that **checks your installed games for damage**. It reads the package files the console keeps for each game, update and add-on, compares them with the fingerprints every PS4 package carries about itself, and says which ones no longer match, were cut short, or are gone. It also looks over `.pkg` files you have lying on a USB drive before you install them. **It never connects to the internet**: no Sony servers, no network code at all.

It looks like a **light table in a darkroom**: every game is a frame on a strip of film. A game nobody has looked at is an orange negative; as Loupe checks it, it develops into a picture. A sound game gets a chalk tick, a damaged one a red grease-pencil cross, a doubtful one a yellow question mark.

![the contact sheet](screenshots/table.jpg)
*Every picture on this page is from the desktop test build, with a made-up console: the games, their versions and the damage are invented. Nothing here is a console capture.*

## Where it stands

It builds, links and runs in a desktop test build, where every page was clicked through, and the part that does the checking was tested hard: against [OpenOrbis' `pkg_validate`](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) on real packages with bytes flipped on purpose (204 checks, no disagreement), and the pages against themselves (every screenshot with and without the page cache is identical, see Testing). The package this repo ships passes its own checker. **On a real console it has only been started, with a proof begun and cancelled.** What that leaves open, plainly:

- **The layout of a real console's game folders.** The game list in `app.db` follows what other homebrew (Apollo) writes, one table per user, and is tested against a made-up database with that layout, not a real one. Loupe expects `/user/app/<TITLEID>/app.pkg`, `/user/patch/<TITLEID>/patch.pkg` and `/user/addcont/<TITLEID>/<label>/ac.pkg`, with `param.sfo` and `icon0.png` in `/user/appmeta/<TITLEID>`. For games on an extended storage drive it looks for the same three folders under `/mnt/ext0/user` and `/mnt/ext1/user`, with their title info under `appmeta/external`. That is what the homebrew community documents, but it has not been checked on a console. Whatever else is in a game's folder is checked too (it must at least read cleanly), and the **Notes** page has a slip, "what the console said", that lists what Loupe found. If your games show up with nothing to check, pasting that slip into an issue is the most useful thing you can do.
- **Whether an installed `app.pkg` still matches its own header.** Some firmware may rewrite the installed copy. Loupe notices when *every* package on the console disagrees with its header in the same way and then says "unsure, this points at the console" instead of calling every game damaged.
- **How fast a PS4's drive reads**, and so how long a full proof takes. On a desktop it reads about 240 MB a second. The darkroom measures the real speed and shows the time left.
- **How quick the buttons feel.** Loupe 1.00 needed several presses on a console, because it read the controller once per painted page and a page took longer to paint than a tap lasts. 1.01 reads the controller on its own thread and keeps every press, and paints a page's still parts once so that moving the cursor only repaints what moved. On a desktop moving the cursor takes 6 ms (it took 25); the console is slower than a desktop, and how much quicker it feels there is not known until someone tries it.

## What it checks

Two depths:

- **A quick look** reads a few kilobytes: the package header, its table of contents and the end of the file. It catches a copy that stopped half way, a file that is not a package at all, one that is only zeros, a missing or empty game folder, and a missing `param.sfo`. It does not read the game data, so it can say **LOOKS FINE** but never **SOUND**.
- **A proof** reads everything the package has a fingerprint for (all of it, for a game: allow minutes for a big one) and compares each SHA-256 with the one stored in the package header: the header, every entry, the digest table, the body, and the whole game file-system image. One flipped bit anywhere shows up. A proof gives **SOUND** or **FLAWED**.

| Word | Meaning |
| --- | --- |
| **SOUND** | Every fingerprint the package keeps of itself matches the bytes on disk |
| **LOOKS FINE** | A quick look found nothing wrong |
| **FLAWED** | A fingerprint does not match, the file is cut short or not a package, a folder is missing or empty, or the drive could not read it |
| **UNSURE** | The signs point at the console rather than the file (see below), the folder is not in the console's own list, or the game is listed on an external drive where it cannot be found (is it plugged in?) |
| **NOT CHECKED** | Nothing has been looked at yet |

**Unsure is not a way of hedging.** There is one situation where a mismatch is probably not damage: if **every** proved package on the console (of two different games or more) disagrees with its header the same way, with none sound, the console is rewriting installed copies, and Loupe says that instead of marking every game as damaged. Loupe also keeps a fingerprint of every proof (the "seal"), so a later proof of a damaged file tells you whether it is the same bytes as last time or has changed since. That is information only: a damaged file stays **FLAWED** however often it is proved.

**What it cannot do.** It does not check a package's digital signature. That takes keys Loupe does not have, and a signature cannot tell damage from tampering anyway. It cannot repair anything, and it never writes to a game's folders. It does not look inside saves or trophies.

## The pages

**Table.** A contact sheet: strips of eight frames, with the number and name of each game printed on the film's edge. **L2 / R2** change the filter (all, needs attention, not checked). **X** opens a game under the loupe.

![a game under the loupe](screenshots/loupe.jpg)

**A game under the loupe.** A brass magnifier over the game's picture with a rubber stamp for the verdict, and a proof sheet beside it: one tab per file (the game, each update, each add-on, and the console's own records of the title), the checks that were run with a tick or a cross each, what is wrong in plain words and what to do about it in felt-pen. At the foot, the version installed and the system software the game asks for, read from the game's own files. **Square** proofs the whole game, **Triangle** takes a quick look.

**Darkroom.** While a proof runs, the room switches to a safelight: the frame in the tray develops as its file is read, a red seven-segment timer counts down, and a strip shows what is next. You can leave the darkroom with **Circle** and the work goes on in the background (the header shows how far it has got); **Triangle** stops it. Whatever was finished stays finished.

![the darkroom](screenshots/darkroom.jpg)

**Loose prints.** `.pkg` files on a USB drive (up to two folders deep), in `/data/pkg` and in Handset's inbox, each as a print: its picture, name, version and the firmware it needs. A download that stopped half way, or a file that is only zeros, shows up here *before* you try to install it. **X** proves one, **Square** proves them all.

![loose prints](screenshots/loose.jpg)

**Notes.** The settings, and a slip with what the console said.

![notes](screenshots/notes.jpg)

A game nobody has looked at yet:

![before checking](screenshots/unchecked.jpg)

## No network

Loupe 1.00 asked Sony's patch server which games had a newer version. **1.01 removed that, and everything else that touched a server**: the Editions page, the "behind on updates" tape and filter, the TLS code and the certificate it pinned. The console build does not even start the console's network library, so Loupe cannot send anything anywhere. A jailbroken console has no reason to ask Sony, and the console's own update screen answers that question better.

## Install

1. Copy `IV0000-LOUP00001_00-LOUPEPS400000000.pkg` to a USB stick (exFAT or FAT32).
2. With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it.
3. Start **Loupe** from the home screen. Leave with the PS button, or **OPTIONS > Leave Loupe**.

It uses only standard system libraries, so it should run on any firmware GoldHEN supports. It needs no network.

## Controls

| Where | Buttons |
| --- | --- |
| Everywhere | **L1 / R1** change page. **OPTIONS** opens the menu (proof everything, quick look at everything, save a report, look the console over again, leave) |
| Table | **D-pad** move, **X** open under the loupe, **Square** proof, **Triangle** quick look, **L2 / R2** change filter |
| Under the loupe | **Left / Right** another file of the game, **Up / Down** another game, **Square** proof, **Triangle** quick look, **Circle** back |
| Darkroom | **Circle** keep working in the background, **Triangle** stop |
| Loose prints | **D-pad** move, **X** proof one, **Square** proof all, **Triangle** look for new files |
| Notes | **Up / Down** move, **X** switch or run |

(If the console uses Circle as its confirm button, the confirm and back buttons swap, as everywhere else on it, and the hints at the foot of each page show which is which.)

## What it keeps

Everything is in `/data/loupe/`:

| File | What it holds |
| --- | --- |
| `history.tsv` | The last result for every file it checked: size, date, verdict, the check list and the fingerprint (so it can tell "changed" from "same as before") |
| `settings.ini` | The two switches on the Notes page |
| `report.txt` | The last saved report: flawed and unsure games with what to do, loose packages |
| `log.txt` | A short log, for bug reports |

**Save a report** (OPTIONS menu or Notes) also writes a dated copy to a `Loupe` folder on a plugged-in USB stick. Nothing is ever deleted from your games, and "Forget what Loupe remembers" only clears the history. (An `updates.tsv` left by Loupe 1.00 is deleted when 1.01 starts.)

## Versions

- **1.05**: fixes a fault in how the app was built. A small block of start-up data was left out of the package, including the flag that tells the C library to protect memory when two parts of the app work at once. So the screen, the controller reader and a running check could damage each other's memory, which can close the app at any moment. The build now keeps that data, and stops with an error if any of it is missing again. Nothing else changed.
- **1.04**: **Greek and Cyrillic** game titles and file names are shown. The fonts Loupe uses have no such letters, so it dropped them (a Greek title came out as just its title ID); it now borrows them from Fira Sans Extra Condensed. Names in capitals are now capitalised properly too ("POKÉMON", not "POKéMON", and Greek without accents). Japanese, Chinese and Korean letters are still not drawn: a title written only in those shows as its title ID.
- **1.03**: a bug hunt through Loupe's own code. The ones that mattered:
  - Proving a damaged file a second time turned **FLAWED** into "unsure". It now stays flawed and says whether the bytes changed since last time.
  - A proof that finished very quickly could leave you stuck in the darkroom, and the closing message could say "nothing wrong found" over a damaged loose package.
  - Games on an **external drive** were reported as missing. Loupe now looks there, and a game whose drive is not plugged in is "unsure", not flawed.
  - A file that changed since it was checked still showed its old verdict, "Forget what Loupe remembers" kept loose packages' results, and one result could be dropped when many finished at once.
  - With many results arriving, the loupe page could switch to a different game under your hands.
  - **Leaving Loupe** could end in the console's crash message instead of the home screen, because the app returned from `main()`. It now asks the system to close it. (This is what another app here saw on a real console; it has not been tried with Loupe.)
  - A long name with accents or non-Latin letters could be cut through the middle of a letter.
  - Smaller: a quick look at everything now includes loose packages, a long run saves as it goes, an empty marker file is no longer "flawed", a game with more than 400 files keeps all its packages, the hints show the right confirm button, and pictures use a bounded amount of memory.
- **1.02**: reads the console's game list the way a real PS4 keeps it. The list is one table per user (`tbl_appbrowse_<user id>`), and 1.01 only looked for a table without a user id, so on a real console it found no list at all: every game would have been marked "unsure, the console does not list this title". Loupe now reads every user's table and merges them, falls back to `tbl_appinfo`, and says nothing about leftover folders when the file has no list to compare with. The test consoles now use the real layout (and three others).
- **1.01**: no more Sony. The update lookup and the Editions page are gone (see No network). The buttons no longer need pressing several times (see Where it stands). The game page now shows the installed version instead of Sony's newest.
- **1.00**: first version.

## Testing

On a Linux desktop, from `source/`:

```
make host              # bin/loupe-host, the whole app with a software screen
make tests             # needs the OpenOrbis toolchain for the comparison with its validator
```

- `tests/pkg_test.py` takes real packages, flips a bit in each part in turn (header, a table, the body, the game image, the tail), cuts them short and pads them, and compares Loupe's verdict with `PkgTool pkg_validate`'s. 203 checks, no disagreement. (PkgTool gives up on a flip in the header's own length fields and Loupe calls it flawed.)
- `tests/run_library_test.sh` builds a made-up console (`tools/make_fake_console.py`) and checks the library, the worker and the rules (508 checks, most of them one per made-up loose file): a game whose folder is gone, an empty one, a missing `param.sfo`, a flipped bit deep in the game data (missed by a quick look, found by a proof), a damaged update on an otherwise sound game, a folder the console does not list, history surviving a restart, the seal, the "every package disagrees" rule, a file that changed, and cancelling a proof. It then adds an extended storage drive (7 checks) and tries the four ways a game list can look.
- `tests/run_app_test.sh` (20 checks) drives the app itself without a screen: that Greek and Cyrillic names are drawn, how long names are cut, what gets queued, that no result is lost, that results are saved while a long run is still going, and that the cursor and the loupe page stay on their game.
- `bin/input_test` (16 checks) feeds the pad logic (`src/padevents.h`, the same code the console build runs on its input thread) a sample every 4 ms: a 30 ms tap is one press, five quick taps are five, a held direction repeats after 0.38 s and every 85 ms, a held cross does not repeat, and what is held at start-up is not a press.
- `tests/cache_test.sh` walks through every page, menu and dialog twice, with the page cache and without it (`LOUPE_NOCACHE=1`), and checks that all 42 screenshots are the same, pixel for pixel. Moving the cursor repaints only what moved, and this is what keeps that from showing a stale picture.
- `tools/make_fake_console.py <folder> [--clean] [--many=N] [--ext]` builds the made-up console the screenshots come from. Run the host build against it with `LOUPE_ROOT=<folder>`; `LOUPE_NOW` sets the clock, `LOUPE_FW` the console's firmware, `LOUPE_NOCACHE=1` turns the page cache off, `LOUPE_SLOW_MBS=20` slows reading down so a screenshot can catch a proof half way, `LOUPE_CIRCLE=1` makes Circle the confirm button, and `LOUPE_SCRIPT="R R X @name"` presses buttons (U D L R X O S T, 1 = L1, 2 = R1, 3 = L2, 4 = R2, P = options) and saves a screenshot.

What the tests cannot tell is how a real console lays out and keeps its game files (on the internal drive or an external one), how fast a PS4 reads, and how fast it draws these pages. The input thread (the console build only) was not run on a console.

## Build

[OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2. Set `OO_PS4_TOOLCHAIN`, then `make` inside `source/`. There is nothing else to build first. On newer Linux distros PkgTool also needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and OpenSSL 1.1 on `LD_LIBRARY_PATH`. `make icon` repaints `sce_sys/icon0.png` (needs Pillow).

## Credits and licences

Original code. It uses [stb_image and stb_truetype](https://github.com/nothings/stb) (public domain) for pictures and text, and [libjbc](https://github.com/Cryptogenic/PS4-5.05-Kernel-Exploit) for stepping out of the sandbox, the way other GoldHEN apps do. The fonts are open: Barlow and Barlow Condensed (Jeremy Tribby), Covered By Your Grace (Kimberly Geswein) IBM Plex Mono (IBM) and, for Greek and Cyrillic, Fira Sans Extra Condensed (The Mozilla Foundation and Telefonica S.A.), all under the SIL Open Font License; the licence texts are in `source/assets/fonts/`. `sce_module/` and `sce_sys/about/right.sprx` come from the OpenOrbis toolchain samples. No game art is used: the pictures in the screenshots are drawn by a script. PlayStation and PS4 are trademarks of Sony Interactive Entertainment; this is not affiliated with or endorsed by Sony.
