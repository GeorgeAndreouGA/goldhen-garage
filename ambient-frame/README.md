# Ambient Frame (PS4 homebrew) v1.02

A clock, photo frame and ambient-music screensaver for the PS4, in the style of a Nest Hub or a Xiaomi smart display. It is built with the OpenOrbis toolchain as a fake-signed PKG (Title ID `AMBF00001`) and needs GoldHEN or another HEN to install.

**Tested on a PS4: not yet.** It compiles and links against the OpenOrbis PS4 libraries. The drawing, photo handling and music were tested in a desktop build of the same code. The parts that only run on a PS4 (video output, controller, sound output, HTTPS through `sceHttp`, the console clock) are untested. If you try it, please [say whether it worked](https://github.com/GeorgeAndreouGA/goldhen-garage/issues/new?template=it_works.yml).

## Install
1. Copy `AmbientFrame_v1.02.pkg` to USB and install it with GoldHEN's Package Installer (or Debug Settings > Package Installer).
2. Launch **Ambient Frame**. On first run it creates `/data/photoframe/` with `config.ini`, `cache/`, `photos/` and `music/`, and writes a log to `/data/photoframe/log.txt`. If something goes wrong, send that log file.

## Controller
| Button | Action |
|---|---|
| X / Right | Next photo |
| Left | Previous photo |
| Square | Clock style: corner, centre, clock only, photos only |
| Triangle | Next music style |
| L1 / R1 | Volume down / up |
| R2 | Pause or resume the slideshow |
| OPTIONS / touchpad | Settings menu (Up/Down to choose, Left/Right or X to change, O to close and save) |

## Photo sources
| Source | Key needed? | Notes |
|---|---|---|
| **Best of the web (default)** | No | Takes turns: Wikimedia twice, then NASA, then Picsum (plus Unsplash once you add a key). Change the order with `mix_sources`. |
| Wikimedia Commons Picture of the Day | No | Each day's photo is chosen by Commons voters, so these are the best quality. Picks a random day from 2010 onward. Only large landscape photos are used. Shows the author and the CC license. |
| NASA Astronomy Picture of the Day | `DEMO_KEY` works | Space photos. DEMO_KEY has a small daily quota, so a free key from api.nasa.gov is better. Copyrighted pictures are skipped. |
| Picsum | No | Random free photos from Unsplash. The quality varies. |
| Unsplash | Yes, free | Professional photos matching `unsplash_query` (default "nature,landscape"). This is the best option if you get a free key at unsplash.com/developers. |
| Pexels | Yes, free | Set `pexels_key` and `pexels_query`. |
| My PS4 pictures | No | JPG/PNG files from `/data/photoframe/photos`, your PS4 screenshots in `/user/av_contents/photo` (may be blocked by the PS4 sandbox, not yet tested), and `USB:/photos` or `USB:/PhotoFrame`. |

Internet photos smaller than 1200 pixels wide are skipped, so pictures stay sharp on a TV. Landscape photos fill the screen. Portrait photos are shown whole on a blurred copy of themselves.

**If the internet drops:** in Settings, choose **If the internet drops: Show photos saved earlier** (the last 300 internet photos are kept on the PS4) or **Show my PS4 pictures**. If your choice has nothing to show, the app uses the other one.

## Music
Eight styles are generated live in code: Ambient pads, Soft piano, Rain, Ocean waves, Night forest, Wind chimes, Deep space and Brown noise. No recordings are used, so there is nothing to license, and the music never repeats exactly. You can listen to 45-second samples in `previews/music/`.

The ninth option, **My music**, shuffles your own MP3 and WAV files from `/data/photoframe/music` or `USB:/music`.

## Other features
- **Weather:** set `weather_city = Athens` (or `weather_lat` and `weather_lon`) in config.ini. It uses Open-Meteo, which needs no key, and shows the current temperature with today's high and low. Set `fahrenheit = 1` for °F.
- **Night mode:** from 23:00 to 07:00 by default, the screen shows only a dim clock on black.
- **Screen protection:** the clock moves by a few pixels every 3 minutes to protect TVs from burn-in.
- **Keep awake:** `keep_awake = 1` stops the PS4 from dimming the screen or going to sleep while the app is open.

## Things to know
- **HTTPS certificates:** certificate checks are off by default (`verify_tls = 0`), because older firmwares have outdated root certificates and would reject many sites. Only photos, weather data and your API keys go over these connections.
- **Time zone:** the clock uses the PS4's own time zone. If the time is wrong, set `utc_offset_min` (for example `120` for UTC+2).
- **Speed:** all drawing is done by the CPU. Fades between photos run at about 30 fps, and the screen is only redrawn when something changes.

## Building
> In this repo the code lives in `source/`. Run the build commands from there; file paths below are relative to it.

- **PS4:** set `OO_PS4_TOOLCHAIN` to the OpenOrbis v0.5.2 toolchain, then run `make`. PkgTool needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and libssl 1.1.
- **Desktop test build:** run `make -f Makefile.desktop`. It is headless: it runs a script of button presses and saves screenshots (see `src/platform_desktop.c`). `build/render_music <style> <seconds> out.wav` renders music samples.

## Third-party code and fonts
- stb_image, stb_truetype, stb_image_write (public domain / MIT)
- dr_mp3 and dr_wav (public domain / MIT-0)
- cJSON (MIT)
- Jost by indestructible type* and Instrument Serif by the Instrument Serif Project (both SIL Open Font License; see `assets/fonts/`)
- `sce_module/` and `sce_sys/about/right.sprx` are copied from the OpenOrbis samples.
