# Platter (PS4 homebrew) v1.00

Platter checks the health of your PS4's drives on the console itself, so you don't have to take a drive out and plug it into a PC. It reads the drive's SMART data, runs a read-only surface scan that maps slow and unreadable areas, and shows how full each storage volume is. Then it gives a plain verdict: **Healthy**, **Watch it**, or **Failing**.

It is built with the OpenOrbis toolchain as a fake-signed PKG (Title ID `PLTR00001`). It needs **GoldHEN**.

**Status: first version, not yet tested on a real console.** It compiles and links against the OpenOrbis PS4 libraries. The screens, health rules, scan logic and report were tested in a desktop build that uses simulated drives. Everything that talks to real hardware is untested: finding the drives, reading SMART, and raw disk reads. Read the "What might not work yet" section below.

![Health screen](previews/1-health.png)

## Install
1. Copy `Platter_v1.00.pkg` to a USB stick and install it with GoldHEN's Package Installer.
2. Launch **Platter**. It asks GoldHEN for full access (root and outside the app sandbox), because a normal app can't see disk devices.
3. Press ✕ to save a report. It goes to the first USB stick it finds, or to `/data/platter/` if there is none. If anything looks wrong, send that report file: it records every step the app tried and the result of each step.

## Controller
| Button | Action |
|---|---|
| L1 / R1 | Switch screens: Health, Surface, SMART, Storage |
| Left / Right | Switch between drives (internal, extended storage, USB) |
| △ | Quick surface scan: 2 MB from each of 2,400 areas, 1 to 2 minutes |
| □ (press twice) | Full surface scan: reads every byte. It takes about 1.5 hours for a 500 GB hard drive |
| ○ | Stop a running scan |
| ✕ | Save a text report |
| Up / Down | Scroll the SMART and Storage lists |
| OPTIONS | Look for drives again (after plugging in a USB drive) |

## The screens
- **Health:** the verdict, the reasons for it, what to do next, and six vital signs: temperature, power-on hours, power cycles, reallocated sectors, pending sectors (flash life left for SSDs) and unrecoverable reads. It also shows a small version of the surface map.
- **Surface:** the disk is split into 2,400 equal areas, shown as a grid that reads left to right, top to bottom. Areas that read normally are grey, and lighter grey means faster. Slow areas are orange (any 1 MB read over 150 ms), very slow areas are bright orange (over 500 ms), and unreadable areas are red with a cross. A speed graph under the map shows read speed across the whole disk. On a hard drive the speed falls gradually from the outer edge to the inner edge, which is normal. Sudden dips mean trouble.
- **SMART:** the full attribute table. Each row shows the value, the worst value so far, the maker's failure limit and the raw counter. A headroom bar shows how far the value is above the limit. Rows that matter for failure turn amber or red.
- **Storage:** every mounted volume with used and free space.

![Surface scan](previews/2-surface.png)

## How the verdict is decided
| Finding | Verdict |
|---|---|
| The drive's own self-check fails, or a pre-fail attribute reaches the maker's limit | Failing |
| More than 8 pending sectors or unrecoverable reads, or more than 100 reallocated sectors | Failing |
| The surface scan hits an unreadable area | Failing |
| Any pending, reallocated or unrecoverable sectors at all, spin-up retries, or a temperature of 60 °C or more | Watch it |
| Less than 30% flash life left (SSD) | Watch it (Failing under 10%) |
| Slow areas in the surface scan | Watch it |
| Interface CRC errors | Shown as a note only. They usually point to the cable or USB port, not the disk. |

## Safety
Platter never writes to a disk. It opens disk devices read-only. The only commands it sends to a drive are ATA IDENTIFY DEVICE and the three SMART read commands (READ DATA, READ THRESHOLDS, RETURN STATUS). For USB drives these are wrapped in the standard SCSI ATA PASS-THROUGH command. A surface scan is ordinary reading, so it is safe even on a drive that is failing. A full scan does keep a hard drive busy for a long time, so on a drive that is already failing, back up your saves first.

## What might not work yet
This is the part that needs testing on a real console:
- **Access:** the app uses the GoldHEN SDK call (syscall 500) for root and to leave the sandbox. This needs GoldHEN 2.x. With another HEN, the app runs in limited mode and says so at the bottom of the screen.
- **Finding the drives:** it reads the mount table and `/dev`, and treats `da*`/`ada*` devices as disks. The report lists every mount and every `/dev` entry it saw, so if the internal drive has another name on your console, the report will show it.
- **SMART:** the PS4 kernel is based on FreeBSD 9, so Platter uses FreeBSD 9's CAM pass-through interface. The structure layouts were measured from the FreeBSD 9.0 source. If Sony changed them, the kernel rejects the request (it checks the size) and the app shows "SMART not available". A surface scan still works in that case. Many USB enclosures don't pass SMART through at all, the same as on a PC.
- **Surface scan:** this needs read access to the raw disk device, for example `/dev/da0`. If the kernel refuses, the Surface screen shows the error code.

## Building
> In this repo the code lives in `source/`. Run the build commands from there; file paths below are relative to it.

- **PS4:** set `OO_PS4_TOOLCHAIN` to the OpenOrbis v0.5.2 toolchain and run `make`. PkgTool needs `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` and libssl 1.1.
- **Desktop test build:** `make -f Makefile.desktop`, then run `PLT_APP=. PLT_SIM=watch build/platter_desktop`. It is headless. It runs a script of button presses (`PLT_SCRIPT`) and saves screenshots. `PLT_SIM` can be `good`, `watch`, `bad` or `nosmart`.
- `tools/gen_art.py` draws the icon and the launch screen.

## Source layout
| File | What it does |
|---|---|
| `src/main.c` | The four screens and controller input |
| `src/drive_ps4.c` | Finding drives, mount table, SMART through CAM, raw reads (PS4) |
| `src/drive_sim.c` | Simulated drives for the desktop build |
| `src/smart.c` | Attribute names, IDENTIFY parsing and the health rules |
| `src/scan.c` | The read-only surface scan thread |
| `src/report.c` | The text report |
| `src/gfx.c` | Software drawing and text (stb_truetype) |
| `src/platform_*.c` | Video, pad, time and the GoldHEN jailbreak (PS4), or the headless test harness (desktop) |

## Credits
- IBM Plex Mono and IBM Plex Sans Condensed (SIL Open Font License, see `assets/fonts/IBMPlex-OFL.txt`)
- stb_truetype, stb_image_write (public domain / MIT)
- GoldHEN SDK interface (syscall 500, from GoldHEN_Plugins_SDK)
- CCB and statfs layouts from FreeBSD 9.0 (BSD license)
