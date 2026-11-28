# GoldHEN Garage

Homebrew apps for a jailbroken PS4 running [GoldHEN](https://github.com/GoldHEN/GoldHEN). Each folder holds one app: its full source code and a ready-to-install PKG.

> **Status:** none of these apps has been run on a real console yet. They all build with a PS4 toolchain, and their screens and logic were checked in desktop or Linux test builds. Each app's README says what is still untested and which log or report to send if something goes wrong.

## The apps

| App | What it does | PKG to install | Title ID |
| --- | --- | --- | --- |
| [**Emberly**](emberly/) | A media client for Emby (and Jellyfin) servers: movies, TV and music, with search, a play queue and direct play up to 1080p. Comes with an optional GoldHEN plugin that keeps your music playing in games. A fork of [Playfin](https://github.com/LowganDev/PlayfinPS4). | [`IV0001-EMBR00001_00-EMBERLYPS4000000.pkg`](emberly/IV0001-EMBR00001_00-EMBERLYPS4000000.pkg)<br>plugin: [`emberly_bgm.prx`](emberly/emberly_bgm.prx) | `EMBR00001` |
| [**NetSave**](netsave/) | Finds SMB, FTP, SFTP and NFS shares on your home network, then backs up your game saves to one and restores them. | [`IV0000-NETS00001_00-PS4NETSAVE000000.pkg`](netsave/IV0000-NETS00001_00-PS4NETSAVE000000.pkg) | `NETS00001` |
| [**Pad Tester**](pad-tester/) | Shows everything a controller reports, live: stick drift and range, trigger travel, every button, touchpad, motion, light bar and rumble. | [`IV0000-PADT00001_00-PADTESTER0000000.pkg`](pad-tester/IV0000-PADT00001_00-PADTESTER0000000.pkg) | `PADT00001` |
| [**Ambient Frame**](ambient-frame/) | A clock, photo frame and ambient-music screen for when the PS4 is idle: photos from the web or your own, weather, night mode and eight generated soundscapes. | [`AmbientFrame_v1.02.pkg`](ambient-frame/AmbientFrame_v1.02.pkg) | `AMBF00001` |
| [**Lumen**](lumen/) | Offline AI chat on the console's own GPU, with a choice of Qwen3.5 models (0.8B to 9B), voice chat and a Python runner. A fork of [Garlic LLM](https://github.com/leonardo-alegria/garlic-llm). Get the full PKG with every model (10.5 GB) from Hugging Face; the app-only PKG is here. | full: [`Lumen-1.00-full.pkg`](https://huggingface.co/json78347/lumen-ps4/resolve/main/Lumen-1.00-full.pkg) (Hugging Face)<br>app only: [`Lumen-1.00-app.pkg`](lumen/Lumen-1.00-app.pkg) | `LUMN00001` |
| [**Platter**](platter/) | Checks your drives' health on the console: SMART data, a read-only surface scan and a plain verdict (Healthy, Watch it or Failing). | [`Platter_v1.00.pkg`](platter/Platter_v1.00.pkg) | `PLTR00001` |

## Screens

<table>
  <tr>
    <td width="50%"><a href="emberly/"><img src="emberly/screenshots/1-home.jpg" alt="Emberly home screen"></a><br><b>Emberly</b></td>
    <td width="50%"><a href="netsave/"><img src="netsave/screenshots/08c-home.png" alt="NetSave main menu"></a><br><b>NetSave</b></td>
  </tr>
  <tr>
    <td><a href="pad-tester/"><img src="pad-tester/preview.png" alt="Pad Tester live view"></a><br><b>Pad Tester</b></td>
    <td><a href="ambient-frame/"><img src="ambient-frame/previews/screens/centre.png" alt="Ambient Frame clock over a photo"></a><br><b>Ambient Frame</b></td>
  </tr>
  <tr>
    <td><a href="platter/"><img src="platter/previews/1-health.png" alt="Platter health screen"></a><br><b>Platter</b></td>
    <td><a href="lumen/"><img src="lumen/screenshots/chat.png" alt="Lumen chat screen"></a><br><b>Lumen</b></td>
  </tr>
</table>

These were rendered by each app's desktop test build, not captured on a console.

## Install a PKG

1. Download the app's PKG from [Releases](https://github.com/GeorgeAndreouGA/goldhen-garage/releases). Or open the app's folder above, click the `.pkg` file, then use **Download raw file**.
2. Copy it to a USB stick (exFAT or FAT32; files over 4 GB such as Lumen's full PKG need exFAT), or send it to the console with GoldHEN's FTP server (port 2121) into `/data/pkg/`.
3. With GoldHEN running, go to **Settings › Debug Settings › Game › Package Installer** and install it.

Every app uses its own title ID, so they install side by side and don't replace anything.

## Build from source

Each app's README has a **Build** section. In short:

- **NetSave, Pad Tester, Ambient Frame, Platter:** [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.2. Set `OO_PS4_TOOLCHAIN`, then run `make` inside the app's `source/` folder. On newer Linux distros PkgTool also needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and OpenSSL 1.1 on `LD_LIBRARY_PATH`.
- **Emberly:** `emberly/source/scripts/build-ps4.sh`, which builds inside Docker with the `xfangfang/pacbrew` image.
- **Lumen:** `lumen/source/build_chat.py`, which needs the OpenOrbis toolchain, clang with the amdgcn target, and Python with NumPy and Pillow.

## Making a release

Releases are made by the **Publish releases** workflow: open the **Actions** tab, pick **Publish releases**, then **Run workflow**. It makes one release per app version listed in [`.github/releases.tsv`](.github/releases.tsv), with that app's PKG attached, and skips versions that already have one. For a new version, add a line with a new tag to that file, then run the workflow again.

## Layout

```
<app>/
  README.md     what it does, controls, what's untested, how to build
  *.pkg         the ready-to-install build
  source/       the code, assets and build files
  screenshots/ or previews/
```

## Licences and credits

- **Emberly** is GPL-3.0-or-later, the same as [Playfin](https://github.com/LowganDev/PlayfinPS4) by LowganDev, which it is forked from. Its full source is in [`emberly/source/`](emberly/source/), with the [licence](emberly/LICENSE) and third-party notices.
- **Lumen** is GPL-3.0, the same as [Garlic LLM](https://github.com/leonardo-alegria/garlic-llm) by Leonardo Alegría, which it is forked from. The models and other parts keep their own licences: see [`lumen/source/CREDITS.md`](lumen/source/CREDITS.md).
- **NetSave, Pad Tester, Ambient Frame and Platter** are original code. Each README lists the third-party libraries and fonts it uses and their licences (mostly MIT, public domain, BSD, LGPL-2.1 and the SIL Open Font License).
- `sce_module/` and `sce_sys/about/right.sprx` in each app come from the OpenOrbis toolchain samples.

PlayStation and PS4 are trademarks of Sony Interactive Entertainment. This project is not affiliated with or endorsed by Sony.
