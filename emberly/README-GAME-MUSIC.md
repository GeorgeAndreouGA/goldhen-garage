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
   /data/GoldHEN/plugins/emberly_bgm.prx
   ```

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
- The plugin waits 8 seconds after the game starts, so the game can set up its own sound and network first. It
  then plays on if the music was playing when you left Emberly; otherwise press L3 + R3.
- It plays on the console's background-music audio port (or a main one if the game has taken that).
- Where it stopped goes to `/data/Emberly/game-music-state.txt`, so the next game goes on from there. When you play
  something new in Emberly, that wins.
- It does nothing inside Emberly itself.

### Things to know

- The plugin's HTTPS does not check the server's certificate. The console's certificate list is old and can't be
  updated, so it would refuse many valid certificates. Emberly itself still checks the certificate.
- `game-music.txt` holds your server address and access token, readable by other homebrew on the console (the same
  as Emberly's own saved sign-in).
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
