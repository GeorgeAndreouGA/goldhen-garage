# Trophy Book

A homebrew app for a jailbroken PS4 (GoldHEN) that shows **every trophy on the console** in a printed stock book, like a stamp collector's album: a perforated stamp for each trophy, the ones you have earned postmarked with the day you got them, empty printed spaces for the ones you have not. It also keeps a **want list** with your own notes for the trophies you are after, ranks the games you are **nearly done with**, and saves any page as a **picture you can post**.

**Tested on a PS4: not yet.** It builds, links and runs in a desktop test build, where every page was clicked through, and the part that reads the console's trophy files was checked against a real database and against Python's `sqlite3` (see [Testing](#testing)). Nobody has run it on a console. Whether a real console's rarity numbers can be read, whether the trophy pictures load from real trophy packs and how fast the pages draw are all unverified. If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml). The **Notes** page has a slip called "what the console said" that lists what Trophy Book found; attaching `/data/trophybook/log.txt`, which holds all of it, to an issue helps a lot.

**1.02** fixes a fault in how the app was built. A small block of start-up data was left out of the package, including the flag that tells the C library to protect memory when two parts of the app work at once. So the screen, the controller reader, the music and the picture page could damage each other's memory, which can close the app at any moment. The build now keeps that data, and stops with an error if any of it is missing again. Nothing else changed.

**1.01** was a bug-fix release: dates and times are the console's local time (1.00 showed UTC), Greek names and notes are printed, the newest pictures are no longer thrown away when the folder is full, buttons pressed while a page is drawing are no longer lost, "Close the book" asks the system to close the app instead of ending in an error, and more.

![the open book](screenshots/contents.jpg)
*Every picture on this page is from the desktop test build, with a made-up console: the games, the trophies and the dates are invented. Nothing here is a console capture.*

## What it shows

Names written in Greek are set in a second typeface, since the book's own have no Greek letters. Letters none of the fonts have (Japanese, Chinese, Korean) are left out, and a name made only of them reads "Untitled".

**The cover.** A closed book in oxblood cloth with the name of the console profile on a label. **X** opens it.

**Contents.** The left page adds it all up: trophies earned, a perforated meter, the four metals as seals (platinum, gold, silver, bronze) and the latest four additions, with a note of how many are new since the last time you opened the book. The right page lists every game with its cover, how many you have, when you last earned one and a meter. **Triangle** changes the order (last earned, most complete, A to Z, most left to get). **X** opens a game.

![cover](screenshots/cover.jpg)

**A game.** Its trophies on clear strips, twelve to a page, the extra packs (DLC) on pages of their own. An earned trophy is a stamp with its picture, its points and a postmark with the day you earned it. A missing one is an empty printed space with a ghost of its picture, numbered the way an album numbers its spaces. A secret one is a space with a question mark; the book does not print its name unless you ask (**R2** peeks at one, the Notes page changes the habit). The plate on the left page shows the selected trophy big, with what the game says about it, the date and time you earned it, what it is worth and how rare it is.

![a game](screenshots/game.jpg)

**Triangle** filters the game: all, still to get, on my want list, earned.

![still to get](screenshots/still-to-get.jpg)

## Finding out how to get one

This is the part that needs plain words. **The console holds no guides.** The only "how" on the PS4 is the one-line description Sony prints with the trophy, and the book shows it. So instead of pretending to have walkthrough text, it gives you three ways to work:

- **The want list.** Press **X** on a trophy you are after: it gets a gold flag on its stamp and goes on the **Want list** page. **Square** writes yourself a note about how you mean to get it (the system keyboard opens; the note is shown in pen on a slip of paper, and in the want list).
- **Nearly there.** The right page of the want list ranks every game you have started by how few trophies are left, with what is left in each metal, so you can see what to finish first. **X** on one opens the game with only the missing trophies showing.
- **A guide, on your phone.** Every trophy has a small code on its page. Point the phone's camera at it and it opens a web search for "*game* *trophy* trophy guide" (long names are shortened so the code stays easy to read). The console never goes online for this; the code is just a link.

## The want list

![the want list](screenshots/want-list.jpg)

**X** opens the game at that trophy, **Square** edits the note, **Triangle** takes it off the list, **Right** moves to *Nearly there* and **Left** back.

## Pictures to share

Press **OPTIONS** on any page and choose **Save this page as a picture**. It writes a 1920x1080 JPEG without the cursor, the button hints, the flags or the notes, with a credit line, to `/data/trophybook/share/` and to a `Trophy Book` folder on a plugged-in USB stick.

![a saved picture](screenshots/saved-picture.jpg)

**Send my pictures to a phone** (also in the menu and on the Notes page) opens a small web page on the console and shows its QR code. Scan it with a phone on the same network and the pictures are there, ready to hold and save. The page exists only while that card is on the screen, only answers with the random code in its address, and shuts when you close the card.

![send to phone](screenshots/send-to-phone.jpg)

## Notes

The left page is the slip "what the console said": what Trophy Book found in the trophy files (how many games, how many trophy packs, whether it could read rarity numbers and from which table). The slip holds the start of a long report; all of it is in the log. The right page holds the settings: whose book (when more than one profile has trophies), music, whether secret trophy names are printed, saving and sending pictures, forgetting the want list and notes, and an about card.

![notes](screenshots/notes.jpg)

## Rarity

Sony's rarity (what share of players earned a trophy) is not on the console as a normal feature, but the console caches a copy of some PlayStation Network trophy data in `trophy_net.db`. Trophy Book looks in that file for a column that looks like a percentage per trophy (kept as a number or as text; a column that only holds grades is left alone) and, when it finds one, shows the tier Sony uses (ultra rare under 5%, very rare under 15%, rare under 30%, uncommon under 50%, common) in colour next to the number. **This has not been checked against a real console**: the layout of that file is not documented, so the reader is a careful guess, tested only against a made-up `trophy_net.db`. When it finds nothing, the book says "not known on this console" and shows the grade and its points instead; the slip on the Notes page says what it saw. Nothing else depends on it.

## Install

1. Copy `IV0000-TRBK00001_00-TROPHYBOOK000000.pkg` to a USB stick (exFAT or FAT32).
2. With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it.
3. Start **Trophy Book** from the home screen. Press the PS button to leave, or choose **Close the book** from the OPTIONS menu.

It only uses standard system libraries, so it should run on any firmware GoldHEN supports. It needs a network only for the picture page.

## Controls

| Where | Buttons |
| --- | --- |
| Everywhere | **L1 / R1** switch between Contents, Want list and Notes (in a game they turn the page). **OPTIONS** opens the menu. **Circle** goes back; on a section page it closes the book. |
| Cover | **X** opens the book |
| Contents | **Up / Down** a game, **Left / Right** a page, **X** open, **Triangle** change the order |
| A game | **D-pad** move, **L1 / R1** turn the page, **X** want it, **Square** note, **Triangle** change the filter, **R2** peek at a secret one |
| Want list | **Up / Down** move, **Right / Left** the two lists, **X** open, **Square** note, **Triangle** drop from the list |
| Notes | **Up / Down** move, **X** choose |

(If the console is set to use Circle as the confirm button, the confirm and back buttons swap, as everywhere else on it.)

## Music

A quiet loop plays while the book is open: a slightly wobbly electric piano, a kalimba, a soft bass, a muffled kick, brushes and a thin layer of vinyl crackle, sixteen bars in G major at 72 beats a minute. It is made up in code (no audio files in the package), with the same sound design as Tally's but a tune of its own, and [`music-preview.mp3`](music-preview.mp3) is one loop of it as rendered on a desktop. The Notes page switches it off, and the choice is remembered. It has only been heard on a computer, never on a console.

## Where the trophies are, and what it keeps

Trophy Book reads three things the console already has, and never writes to any of them:

| File | What it holds |
| --- | --- |
| `/user/home/<user id>/trophy/db/trophy_local.db` | An SQLite database: every game that has trophies, every trophy of it (name, text, grade, secret or not, earned or not and when, in UTC) in the console's language |
| `/user/home/<user id>/trophy/db/trophy_net.db` | Sony's numbers cached when the console was online (maybe rarity, see above) |
| `/user/trophy/conf/<NPWR id>/TROPHY.TRP` | The game's trophy pack: the cover and a picture for each trophy (the pictures in it are not encrypted; the texts are, and the database has them anyway) |

It reads the database with its own small SQLite reader (including a write-ahead log, if there is one), so there is no library to carry. All of it is read after the app has stepped out of its sandbox, the way other GoldHEN apps do.

What the app itself writes lives in `/data/trophybook/`:

| File | What it holds |
| --- | --- |
| `hunt.tsv` | Your want flags and notes: game, trophy number, flag, note, one line each |
| `settings.ini` | The Notes switches, which profile, and when you last opened the book |
| `share/` | The pictures you saved (the newest forty are kept) |
| `log.txt` | A short log in the console's local time, with what was found in the trophy files, for bug reports |

## Testing

On a Linux desktop, from `source/`:

```
make host          # bin/trophybook-host, the whole app with a software screen
make tests         # the tests below (needs python3 with Pillow the first time, to make the fake console)
```

- `tests/input_test.cpp` feeds the button logic short taps, held directions and buttons held at start-up; `tests/unit_test.cpp` checks that long names are cut between letters, that the guide code stays drawable for Latin, Greek and Japanese names, and that long words wrap.
- `tests/rarity_test.py` builds several shapes a `trophy_net.db` could have (numbers, text, grades only, a second table with misleading ids) and checks what is shown for each.
- `tests/trophy_test.py` loads a made-up console through the app's own reader (`tests/trophy_dump.cpp`) and compares every trophy, grade, date and total with what Python's `sqlite3` says about the same database, and checks that every game with a trophy pack finds its pictures. The reader was also run on a real console database from the [TrophyForge](https://github.com/CharonXXI/trophyforge-ps4) project's examples (not included here).
- `tests/ui_test.sh` walks the desktop build through every page, puts a want flag and a note on a trophy and checks that they survive a restart, saves a picture, checks local time and which pictures are kept when there are more than forty, and talks to the picture page with `curl`: the right code gives the page and the pictures, a wrong code, a made-up picture number, path tricks and a POST are refused, and nothing is listening once the card is closed.
- `tools/gen_fake_console.py <folder>` builds the made-up console the screenshots come from (ten invented games, two profiles, extra packs, secret trophies, Greek and Japanese titles, one game without its trophy pack). Run the host build against it with `TROPHYBOOK_ROOT=<folder>`; `TROPHYBOOK_NOW` sets the clock, `TROPHYBOOK_FAKE_TEXT` answers the keyboard, `TROPHYBOOK_FAKE_NET` the network, `TROPHYBOOK_BENCH=1` times a frame of each page, and `TROPHYBOOK_SCRIPT="X X D T @name"` presses buttons (U D L R X O S T, 1 = L1, 2 = R1, 3 = L2, 4 = R2, P = options) and saves a screenshot.

What the tests cannot tell is whether a real console's `trophy_net.db` has the rarity numbers where the reader looks, whether real trophy packs load as the fake ones do, how a real console behaves when two profiles have trophies, and how fast a PS4 draws these pages. On the desktop one page takes 2 to 20 ms; a console is several times slower, and the book only redraws when something changes.

## Build

Needs the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2 (`OO_PS4_TOOLCHAIN` set). On newer Linux distros PkgTool also needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and OpenSSL 1.1 on `LD_LIBRARY_PATH`.

```
cd trophybook/source
make            # IV0000-TRBK00001_00-TROPHYBOOK000000.pkg
```

`tools/make_icon.py` draws the icon and `tools/render_music.cpp` renders the music to a WAV file.

## Licences and credits

Trophy Book's own code has no licence file yet, like Pad Tester, Ambient Frame, Uplink and Tally. It bundles:

- [stb_truetype, stb_image and stb_image_write](https://github.com/nothings/stb) (public domain)
- [QR Code generator](https://github.com/nayuki/QR-Code-generator) by Project Nayuki (MIT)
- libjbc, the sandbox escape that GoldHEN apps use
- the IM Fell English SC, Old Standard TT, Courier Prime, Reenie Beanie and GFS Didot (Greek Font Society) fonts (SIL Open Font License); the licence texts are in `source/assets/fonts/`
- `source/sce_module/` and `source/sce_sys/about/right.sprx`, from the OpenOrbis toolchain samples

Where the console keeps its trophies was worked out by the [Apollo Save Tool](https://github.com/bucanero/apollo-ps4) and TrophyForge projects. PlayStation, PS4 and the trophy designs are trademarks of Sony Interactive Entertainment; this project is not affiliated with or endorsed by Sony.
