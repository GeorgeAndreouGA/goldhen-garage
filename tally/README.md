# Tally

A homebrew app for a jailbroken PS4 (GoldHEN) that shows how much you play: **hours per game, a calendar of the days you played, streaks, what is gathering dust, a year-end recap and a monthly time capsule** (play, trophies and screenshots of one month) you can save as pictures and share.

It looks like a risograph-printed zine: pink and blue ink that did not quite line up, halftone dots for the game art, felt-pen circles and tally marks, bits of tape on newsprint.

**Tested on a PS4: not yet for 1.05.** 1.01 was run on a console: it read the trophies and screenshots, but found **no games**, because the console keeps its game list in one table per user (`tbl_appbrowse_<user id>`). 1.02 reads those tables, which is checked against test databases shaped like the real thing but not yet on a console, 1.03 is a round of bug fixes on top ([below](#new-in-103)) and 1.04 adds Greek ([below](#new-in-104)). Still unverified on a console: the time zone setting, the tracker plugin inside a real game and the speed of the drawing. If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml). The **Notes** page has a card called "what the console said" that lists what Tally found; pasting it into an issue helps a lot.

![today](screenshots/today.jpg)
*Every picture on this page is from the desktop test build, with a made-up console: the games, the covers and the play history are invented. Nothing here is a console capture.*

## New in 1.05

A fault in how the app was built is fixed. A small block of start-up data was left out of the package, including the flag that tells the C library to protect memory when two parts of the app work at once. So the screen and the music could damage each other's memory, which can close the app at any moment. The build now keeps that data, and stops with an error if any of it is missing again. Nothing else changed, and the hour counter plugin was not affected, so there is no plugin update to install.

## New in 1.04

**Greek** game and trophy names were left blank, because none of Tally's fonts has Greek letters. They now show (in GFS Didot), sort without minding accents, find their trophies and pictures even when one side is written in capitals, and come out right when a spreadsheet opens the export. Japanese, Chinese, Korean and Cyrillic letters still do not show: a name written only in those appears as the game's code.

## New in 1.03

A hunt through Tally's own bugs. If you had the hour counter installed, Tally 1.03 offers to update it when it starts.

- **Rest mode:** play after waking the console was filed under the day the game had been started. The counter now starts a new session, and no longer loses seconds when a busy game makes it run late.
- **Counter that never counts:** GoldHEN only loads plugins with **Enable Plugin Loader** switched on (GoldHEN menu, Plugin Settings). Tally now says so.
- **Video apps** such as Netflix or YouTube were listed and counted as games. They are now left out with the homebrew, unless you switch them on.
- **Quitting** could end in a PS4 error message instead of the home screen.
- Wrong words: "most hours, last 30 days" over games not played for months, "-29.9 hours fewer", "1 days ago", "the 1th", a new game listed as gathering dust.
- Pages where text or pictures ran over each other: long game names, days with many games, the bar charts, four screenshots in one month.

## The catch: the PS4 does not keep hours

Unlike a PS5 or a phone, the PS4 does not count how long you play a game on the console. It only remembers **when each game was last opened**, how big it is and when it was installed. (Your play time shown in the PlayStation App comes from Sony's servers, not from the console.)

So Tally works in two modes, and it tells you which one you are in:

| | What you get |
| --- | --- |
| **Without the hour counter** | Last played, days idle, size and install date of every game, a calendar of the days a game was opened, "gathering dust", a streak of days you opened something. No hours, because there are none to read. |
| **With the hour counter** (optional, you switch it on) | Everything above, plus real hours per game and day, sessions, busiest days, and the year in review. Counted from the moment the counter is installed; it cannot know what happened before. |

![without the counter](screenshots/today-no-hours.jpg)

If a console does keep a play time column in its database (a PS5 does, and some PS4 firmwares may), Tally looks for one and uses it. The Notes page says whether it found one.

### The hour counter

The counter is a tiny GoldHEN plugin, `tally_tracker.prx`, that ships inside the package. You install it from the **Notes** page of the app (Tally asks first and tells you what it will do), restart the console once, and from then on it times every game you start.

**GoldHEN only loads plugins when "Enable Plugin Loader" is on** (GoldHEN's menu, Plugin Settings). With it off, nothing is ever counted.

What it does: when a game starts, it waits ten seconds (so the game's own start-up is left alone), then every fifteen seconds writes one line to `/data/tally/live.txt` saying which game is running and for how many seconds. When the game ends the line is moved to `/data/tally/sessions.tsv`.

What it does not do: no hooks into the game, no audio, no network, no reading of anything but the game's title ID. It runs on one thread at the lowest priority with a 64 KB stack. Time is counted from the process clock in steps of about a second, so rest mode or a stalled game is not counted as play; if the console slept for more than five minutes, what follows is filed as a new session. Runs shorter than a minute are dropped.

To remove it, press the same row on the Notes page: it deletes the plugin and its line in `/data/GoldHEN/plugins.ini`. What it recorded stays in Tally. Or delete the line yourself.

![install the counter](screenshots/install-counter.jpg)

If you would rather not run any plugin in your games, don't switch it on. The app is complete without it, just with fewer numbers.

## Install

1. Copy `IV0000-TALY00001_00-TALLYPS400000000.pkg` to a USB stick (exFAT or FAT32).
2. With GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** and install it.
3. Start **Tally** from the home screen. Press the PS button to leave.

It only uses standard system libraries, so it should run on any firmware GoldHEN supports. It needs no network.

## The pages

L1 and R1 turn the pages. **OPTIONS** asks whether to quit.

**Today.** The figure of the last seven days (with a small note of how many films that is), the streak as tally marks, the three games on the table (most hours in thirty days), the games gathering dust (idle for two months or more, biggest first, with the space they take) and the last fourteen days as felt-pen bars.

**Shelf.** All your games in a list. **Triangle** changes the order: most hours, played most recently, untouched longest, A to Z, biggest. **X** opens a game: its total time, sessions, longest and average session, best run of days, month by month, the last twelve weeks day by day, and what share of all your play it is. Up and down move to the next game; circle goes back.

![shelf](screenshots/shelf.jpg)

![a game](screenshots/game.jpg)

**Calendar.** A wall calendar. Days you played are circled in pink with the hours inside, runs of three days or more are highlighted in yellow, a cross means "the console shows a launch, no time known". The D-pad moves by day and week, **square** and **triangle** go to earlier and later months, **X** jumps to today. The card on the right lists that day's games.

![calendar](screenshots/calendar.jpg)

**Wrapped.** The year as five posters: the cover, your game of the year, the top five, the shape of the year (hours per month and per weekday) and odds and ends (biggest day, longest sitting, longest run, sessions after midnight, every day of the year as a square). Left and right turn the posters, up and down change the year, **X** saves them as 1920x1080 JPEGs to `/data/tally/wrapped/`, and to a `Tally` folder on a plugged-in USB drive, ready to post. **Triangle** switches to the month-by-month view, the [time capsule](#the-time-capsule).

![wrapped, cover](screenshots/wrapped-cover.jpg)

![wrapped, game of the year](screenshots/wrapped-game-of-the-year.jpg)

![wrapped, the shape of the year](screenshots/wrapped-shape-of-the-year.jpg)

**Notes.** The hour counter switch, decimal hours or hours and minutes, whether the week starts on Monday or Sunday, whether video apps and homebrew count, the music, whether screenshots may appear in the month recap, an export to two CSV files (`tally-sessions.csv` and `tally-games.csv`, to `/data/tally/export/` and a USB drive), and "forget my history". Beside it, a card that says what the console told Tally.

![notes](screenshots/notes.jpg)

## The time capsule

Press **triangle** on the Wrapped page and it turns into a month at a time: a short zine for one month, drawn from three records the console keeps. Up and down change the month, left and right turn the pages, **X** saves them as JPEGs (`tally-capsule-2026-11-1.jpg` and onwards, to the same places as the year). It only shows the pages it has something for.

1. **The cover:** the month in huge type, the hours and days, what you unlocked and took pictures of, and the games it was spent on.
2. **The games of the month:** the top five by hours, and how the month compared with the one before. (Needs the hour counter.)
3. **Trophies:** how many you unlocked, split into platinum, gold, silver and bronze, and the best ones with the game and the day. A platinum gets a highlighter.
4. **What you saw:** up to six of your screenshots from that month, printed as halftone snapshots stuck to the page with tape, spread from the first week to the last. Videos are only counted, because the app cannot play or thumbnail them.
5. **Day by day:** a calendar of the month with the hours of each day circled, a cup on days you unlocked something and a camera on days you took pictures.

![the time capsule, cover](screenshots/capsule-cover.jpg)

![the time capsule, trophies](screenshots/capsule-trophies.jpg)

![the time capsule, pictures](screenshots/capsule-pictures.jpg)

![the time capsule, day by day](screenshots/capsule-days.jpg)

![the time capsule, games](screenshots/capsule-games.jpg)

**Where it reads from.** Neither of these is documented by Sony, so Tally reads them tolerantly, and the Notes page says what it found.

- **Trophies** come from each user's `/user/home/<id>/trophy/db/trophy_local.db`, the same database that other homebrew such as Apollo edits (tables `tbl_trophy_title` and `tbl_trophy_flag`). Only trophies that are unlocked and have a date count, by the day they were unlocked. The icons are inside encrypted images, so the cups are drawn by Tally.
- **Screenshots and clips** come from `/user/av_contents/photo` and `/video`, looked through folder by folder. The picture's date is taken from a stamp like `20261203_211505` in its name when there is one, otherwise from the file's own date.
- **Which game?** Trophy sets and pictures are tied to your games by name (a trophy set called "Lanternfall (PS4)" finds Lanternfall), by a title ID in the folder name, by which game was running at that moment (this needs the hour counter), or by the only game the console shows as opened that day. Anything that cannot be tied is still counted, it just shows the trophy set's name, or no name, instead of a game's.
- **Everybody together.** Like the hours, trophies from every user on the console are added up.
- **Pictures stay private.** Nothing leaves the console. The posters you save do contain the screenshots, so there is a switch on the Notes page ("Pictures in the month recap") that leaves them out.

The test data has every one of these shapes (folders by title ID, by game name, loose files, trophy sets that only match through the sessions or not at all), but it is made up. What a real console's trophy database and capture folders look like is the main thing still to find out; if the Notes page says "none found", paste its card into an issue.

## Music

A quiet loop plays while the app is open: a slightly wobbly electric piano, a kalimba, a soft bass, a muffled kick, brushes and a thin layer of vinyl crackle, sixteen bars at 80 beats a minute. It is made up in code (no audio files in the package), and [`music-preview.mp3`](music-preview.mp3) is one loop of it as rendered on a desktop. The **Notes** page switches it off, and the choice is remembered. It has only been heard on a computer, never on a console.

## What it keeps, and where

Everything is in `/data/tally/` on the console and never leaves it. Tally has no network code at all.

| File | What it holds |
| --- | --- |
| `sessions.tsv` | One line per session the counter recorded: title ID, start (UTC epoch), seconds |
| `live.txt` | The session in progress (the counter rewrites it every 15 seconds) |
| `seen.tsv` | The console's "last played" time for each game, the first time Tally sees a new one |
| `names.tsv` | Game names, so a game you uninstalled keeps its name in your history |
| `settings.ini` | The Notes switches |
| `export/`, `wrapped/` | The CSV files and the recap pictures (year and time capsule) |
| `log.txt` | A short log, for bug reports |

Days are split at **local midnight**, using the console's time zone setting. A session that runs past midnight counts on both days, and a streak is a run of days with any play (or, without the counter, a launch the console showed).

Tally only reads the console's game list (`/system_data/priv/mms/app.db`, read-only, including its write-ahead log; it uses its own small reader, no SQLite library), the game icons, the trophy databases and the screenshot and clip folders. It never writes to the console's own files. The only file outside `/data/tally` it ever changes is GoldHEN's `plugins.ini` plus the plugin file, and only when you ask for the counter.

## Testing

On a Linux desktop, from `source/`:

```
make host          # bin/tally-host, the whole app with a software screen
make tests         # the tests below
```

- `tests/appdb_test.py` checks the database reader against Python's `sqlite3` on 4 KB, 64 KB and 1 KB pages, UTF-8, UTF-16, overflow pages, added columns and an unmerged write-ahead log.
- `tests/logic_test.cpp` checks the ledger (midnight splits, duplicate records, streaks, the year in review), the `plugins.ini` editing, how the counter's live file is picked up, that video apps and homebrew stay out of the figures, when the installed counter needs updating, and the wording of counts.
- `tests/plugin_test.c` runs the counter plugin's real source against a simulated clock: a ten-minute session, an hour and three days of rest mode in the middle (not counted, and filed as two sessions), a game busy enough to make it run late, a game that never said goodbye (recovered by the next one), and things that are not games (left alone).
- `tests/capsule_test.cpp` reads the made-up console with the real code and compares it with what the generator says it put there: which game each trophy set and each picture is tied to (three ways of filing pictures, three ways of matching sets), and the number of trophies, grades, pictures and clips of every month. It also checks the date parsing.
- `tools/gen_fake_console.py <folder>` builds the made-up console the screenshots come from, trophies and screenshots included. Run the host build against it with `TALLY_ROOT=<folder>`; `TALLY_NOW` sets the clock, `TALLY_TZ` the time zone, and `TALLY_SCRIPT="2 D X @name"` presses buttons (U D L R X O S T, 1 = L1, 2 = R1, P = options) and saves a screenshot.

`tests/library_test.py` builds `app.db` files the way a real console does (one `tbl_appbrowse_<user id>` per user, with a second user, hidden titles, patches, add-ons and video apps) and checks that the right games come out, with fallbacks for the title list and the install folders. What the tests cannot tell is whether a real PS4's `app.db` looks exactly like that (the layout comes from other homebrew's source, not from a console of ours), whether its `trophy_local.db` and capture folders look like the ones Tally expects, whether `sys_sdk_proc_info` and the plugin loader behave as they do in other GoldHEN plugins, and how fast a PS4 draws these pages.

## Build

Needs the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2 (`OO_PS4_TOOLCHAIN` set). On newer Linux distros PkgTool also needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and OpenSSL 1.1 on `LD_LIBRARY_PATH`.

```
cd tally/source
make            # IV0000-TALY00001_00-TALLYPS400000000.pkg
```

The package contains `assets/tally_tracker.prx`, which is checked in. To rebuild it you need the [GoldHEN Plugins SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK) built once (plain `make` in it, not `make -j`), then:

```
export GOLDHEN_SDK=/path/to/GoldHEN_Plugins_SDK
make plugin
```

`tools/make_icon.py` draws the icon, and `tools/render_music.cpp` renders the music to a WAV file.

## Licences and credits

Tally's own code has no licence file yet, like Pad Tester, Ambient Frame and Uplink. It bundles:

- [stb_truetype, stb_image and stb_image_write](https://github.com/nothings/stb) (public domain)
- libjbc, the sandbox escape that GoldHEN apps use
- the Anton, DM Serif Display and Courier Prime fonts (SIL Open Font License) and Permanent Marker (Apache 2.0), and GFS Didot by the Greek Font Society for Greek text (SIL Open Font License); the licence texts are in `source/assets/fonts/`
- `source/sce_module/` and `source/sce_sys/about/right.sprx`, from the OpenOrbis toolchain samples

The counter plugin is built against the GoldHEN Plugins SDK. PlayStation and PS4 are trademarks of Sony Interactive Entertainment; this project is not affiliated with or endorsed by Sony.
