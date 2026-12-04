# PS4 Pad Tester

A homebrew app for a jailbroken PS4 (GoldHEN) that shows everything a controller reports, live, at 1080p.

**Tested on a PS4: not yet.** It builds, and the layout was checked on a PC with fake input, but nobody has run it on a console. The controller data layouts come from public SDK notes and haven't been checked against a real pad. If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml).

![preview](preview.png)
*(Rendered on a PC with fake input, to check the layout. Not a console capture.)*

## Install

1. Copy `IV0000-PADT00001_00-PADTESTER0000000.pkg` to a USB stick (exFAT or FAT32).
2. On the PS4 with GoldHEN running, open **Settings > Debug Settings > Game > Package Installer** (or GoldHEN's own installer) and install it.
3. Start **Pad Tester** from the home screen. Press the PS button to leave.

It uses only standard system libraries (no kernel patches or payloads), so it should run on any firmware GoldHEN supports.

## What it shows

| Area | What you see |
|---|---|
| Left / right stick | Live dot, raw 0-255 values, normalised -1..1, a deadzone circle, a trail, and the outer range traced as you rotate the stick. "Off-centre" is the distance from centre: let go of the stick and it shows the drift (green under 4%, amber under 10%, red above). "Roundness error" is the average gap between the traced edge and a perfect circle. |
| L2 / R2 | Analog bar 0-255. The amber line marks the analog value where the digital L2/R2 bit first switched on. A green line on top means the trigger reached full travel. |
| Buttons | All 16 app-visible buttons light up when held. A green ring means it has been pressed at least once, the number is the press count, and "Tested n/16" tracks progress. Raw button bits are shown in hex, and any unexpected bits are flagged. |
| Touchpad | Up to two fingers with id and coordinates, and click state. Every area you touch is shaded in, so dead spots stand out. |
| Motion | Accelerometer (G), gyroscope (rad/s, with the system's gyro deadband turned off so you see real noise), orientation as pitch/yaw/roll, and a bubble level. |
| Controller | User, connection type, device type, touchpad resolution, the system's recommended stick deadzones, and the real report rate in Hz. |
| Light bar and rumble | Hold **OPTIONS** about a second to open the menu. There you can set the light bar (presets or a rainbow cycle), set rumble (follow the triggers: L2 drives the big motor and R2 the small one, either motor at 100%, both at 50%, or a pulse), set each stick's deadzone, recentre the sticks, reset orientation, switch the motion sensors off, and clear the results. If the controller refuses a light bar or rumble command, the panel says "rejected". |

**Music:** a short original synthwave loop (about 40 seconds, in A minor) plays in the background. It's generated live by a small synth in `src/music.cpp`, so there are no audio files and nothing licensed. Hold OPTIONS and switch **Music** off if it gets in the way of feeling the rumble. `music-preview.mp3` is a recording of it.

**Launch art:** `sce_sys/pic0.png` and `pic1.png` are the full-screen background the PS4 shows when the app is selected and while it starts. `icon0.png` is the tile icon. All three are original and drawn by `tools/gen_art.py`. Home-screen preview music (`snd0.at9`) isn't included, because making AT9 files needs Sony's encoder.

With several controllers signed in, the screen follows whichever pad was used last. The top bar lists all four user slots.

## Which controllers work

Apps on PS4 can only read controllers through the system pad library (`libScePad`), and only once the pad is **signed in to a user**. So:

- **DualShock 4 (v1 and v2), USB or Bluetooth:** everything works.
- **Officially licensed third-party pads** (Hori, Nacon, PowerA, Razer and others) look like a DS4 to the system and are read the same way. Features the pad lacks just read as nothing: no fingers on the touchpad, motion stuck at zero, light bar or rumble "rejected" or with no effect. The tester points this out ("not seen yet", "no motion data yet") so you can tell a missing feature from a broken one.
- **Generic or unlicensed USB/Bluetooth pads** can only be tested if the PS4 already accepts them. That means the pad has a DS4 mode, a converter (such as a Brook or Mayflash adapter), or a GoldHEN daemon like OneFamily that presents it as a DS4. The tester then sees what the system sees, which is DS4-style data.
- **Remote Play** controllers show their connection type.
- **Wheels, arcade sticks, guitars and other special devices** report their device type here. They use a separate "special" pad API that this version doesn't read.
- **SHARE and PS buttons** are kept by the system and never reach apps, so no PS4 app can test them.
- **PS Move and PS VR aim controllers** use a different library and aren't covered.

## Build from source

> In this repo the code lives in `source/`. Run the build commands from there; file paths below are relative to it.

You need the OpenOrbis PS4 Toolchain v0.5.2, clang/ld.lld, and make.

```sh
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
make
```

On Linux, `PkgTool.Core` also needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and OpenSSL 1.1 on `LD_LIBRARY_PATH`.

- `src/main.cpp`: app logic, layout and menu
- `src/gfx.cpp`, `src/gfx.h`: software renderer and video output
- `src/music.cpp`: background music synth and audio thread
- `src/pad_api.h`: pad, user and system declarations, with struct layouts checked by `static_assert`
- `src/font_data.h`: built-in bitmap font made from Inter and JetBrains Mono by `tools/gen_font.py`, so the app needs no font module at runtime
- `tools/preview/`: builds the UI on a desktop with fake input and writes a screenshot (`clang++ -DHOST_PREVIEW src/*.cpp tools/preview/host_stubs.cpp`). `tools/preview/render_music.cpp` writes the music to a WAV file

Title ID `PADT00001`, content ID `IV0000-PADT00001_00-PADTESTER0000000`.

## Licences

The app code is yours to use as you like. The fonts are Inter and JetBrains Mono (both SIL Open Font License 1.1, free to embed). `sce_module/` and `sce_sys/about/right.sprx` come from the OpenOrbis toolchain samples.
