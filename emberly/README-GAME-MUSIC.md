# Emberly in-game music (GoldHEN plugin)

Keeps Emberly's music playing while you play a game.

Status: built with OpenOrbis 0.5.2 and the GoldHEN Plugin SDK, and tested on Linux. It has not been tried on a console yet.

When you leave Emberly with music playing and start a game, this plugin picks up the same queue at the same spot
and plays it on in the game. The game's own sound plays alongside it.

## Controls (hold L3 + R3, both sticks pressed in)

| While holding L3 + R3 | Does |
|---|---|
| let go without pressing anything else | play / pause |
| D-pad right | next track |
| D-pad left | previous track (restarts the track after its first 3 s) |
| D-pad up / down | volume up / down by 10 % |

The game doesn't see the sticks' clicks or the D-pad while you hold the chord. Each action shows a short
notification, and each new track shows its title.

## Install

1. Copy `emberly_bgm.prx` to `/data/GoldHEN/plugins/` on the console (GoldHEN FTP on port 2121, or a USB drive and
   a file manager).
2. Open `/data/GoldHEN/plugins.ini` (make it if it is missing) and add the plugin under `[default]`, so it loads
   in every game:

   ```ini
   [default]
   /data/GoldHEN/plugins/emberly_bgm.prx=true
   ```

   If your other lines have no `=true`, leave it off this one too.

   To load it only in some games, put the line under that game's title ID instead, for example `[CUSA00001]`.
3. In GoldHEN's settings, make sure **Plugins** are enabled. Then restart the game if it is already running.

## How it works

- Emberly writes its queue to `/data/Emberly/game-music.txt` whenever the music changes (a new track, pause, volume,
  shuffle or repeat) and every 10 seconds. The file holds the current track and those after it in play order (all
  of them, wrapped, when repeat is on), up to 500.
- Each track is a stream that the server converts to 48 kHz stereo MP3
  (`/Audio/{id}/stream.mp3?AudioCodec=mp3&AudioSampleRate=48000…`), so the plugin only needs one small decoder
  ([minimp3](https://github.com/lieff/minimp3), CC0). It works the same through your reverse proxy, with any
  subdomain, subpath or port Emberly uses.
- At launch the plugin only hooks the controller. It waits 8 seconds, on a thread of its own, before it loads the
  network, HTTPS and audio libraries, so the game starts as it always does. It then plays on if the music was playing when you left Emberly; otherwise press L3 + R3.
- It plays on a main audio port of its own, opened only once there is music. It never takes the background-music
  port, which a game may need for its own music.
- Where it stopped goes to `/data/Emberly/game-music-state.txt`, so the next game goes on from there. When you play
  something new in Emberly, that wins.
- It runs only in games (title IDs such as CUSA and PLAS). In Emberly and every other app it does nothing.
- It logs what it does to `/data/Emberly/game-music-log.txt`. Send that file along if something goes wrong.
- Plugin 1.03 (Emberly 2.4.1-r4) fixes the crash at launch in 1.00 to 1.02. GoldHEN calls a plugin with a stack
  that isn't 16-byte aligned, and the compiler's aligned SSE stores then faulted (SIGBUS, shown in the klog). The
  plugin is now built with `-mstackrealign`.
- Plugin 1.04 (Emberly 2.4.1-r5) fixes "the title can't be loaded" and the game stuck on its loading screen in
  1.03. It now starts the system libraries it needs (an unstarted SSL library refused HTTPS), sets up its own
  network and SSL once instead of retrying, never initializes the game's audio, and no longer holds the
  background-music port.
- Plugin 1.05 (Emberly 2.4.1-r6): 1.04 reached the server, which answered 400. 1.05 tells Emby which file to
  convert (MediaSourceId). If the server still refuses, it plays the MP3 files themselves. It also logs the
  server's error text.
- Plugin 1.06 (Emberly 2.4.1-r7) plays FLAC and WAV files as well as MP3, including 24-bit, high sample rates
  and surround (mixed to stereo). It uses dr_flac and dr_wav (public domain / MIT-0).
- Plugin 1.07 (Emberly 2.4.2-r2) runs its threads below the game's priority, so the music never takes CPU time
  the game needs while it loads. For the first three minutes it also logs how often the game reads its
  controller, which shows whether the game is still running.
- Plugin 1.08 (Emberly 2.4.2-r3) fixes games stuck on their loading screen. Earlier versions loaded the
  controller library (libScePad) themselves, before the game did, and left it unstarted, so the game could never
  start its controller. 1.08 never loads it. It hooks the controller once the game has loaded the library itself.
- Plugin 1.09 (Emberly 2.4.3) follows Emberly. While a game runs, switch to Emberly and pick something; when you
  go back to the game, it plays that from Emberly's place. It saves its own place every 2 s, and Emberly goes on
  from there when you come back to it.
- Until a game is confirmed to work with 1.09, add the plugin under one game's title ID rather than `[default]`.

### Security

- **The server's certificate is checked.** The console's own list of certificate authorities is old, so Emberly
  hands the plugin what to trust in `/data/Emberly/game-music-ca.pem`: the certificates your server sent (read over
  a connection Emberly checked itself, or with the certificate you trusted in Emberly), then the same authorities
  Emberly trusts. The plugin loads them into the console's HTTPS library with every check on, including the host
  name. If they can't be loaded, it plays nothing over HTTPS rather than connect unchecked.
- **The plugin has its own sign-in.** When you sign in to Emberly, it also signs in a second device called
  **Emberly game music**. Only that token goes into `game-music.txt`, never Emberly's own. You can revoke it in your
  server's dashboard (Devices) without signing Emberly out. The plugin then stops and says so. Signing out of
  Emberly ends that sign-in too. To get game music back, sign out of Emberly and in again.
- When the music stops in Emberly, `game-music.txt` is emptied: no tracks and no token.
- Homebrew on a jailbroken console can read any file, so the token can't be fully hidden. It only reaches that one
  revocable device.

### Things to know

- If you signed in to Emberly before this version, there's no game music sign-in yet. The plugin tells you to sign
  out and in again.
- USB tracks aren't handed over, because the plugin plays from the server.
- If a track won't load, the plugin tries 3 times and then skips it. If nothing loads, it stops and says so.

## Build

> In this repo the plugin's code is in `source/ps4/emberly_bgm/`. Run these commands from there; the paths below are relative to it.

```sh
# OpenOrbis toolchain 0.5.x and a built GoldHEN_Plugins_SDK (make -C $GOLDHEN_SDK)
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain GOLDHEN_SDK=/path/to/GoldHEN_Plugins_SDK
make            # build/emberly_bgm.prx
make test       # Linux tests: queue file, controls, ring buffer, resampler, and the player over MP3 files
```

`source/bgm_core.c` (queue file, controls, buffer, resampler) and `source/bgm_player.c` (the two threads) are plain C
and are tested on Linux. `source/main.c` is the console side: GoldHEN hooks on `scePadRead`/`scePadReadState`,
`sceHttp`, `sceAudioOut` and notifications. All system functions are looked up at run time.
