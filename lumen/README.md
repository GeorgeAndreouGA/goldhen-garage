# Lumen

**Offline AI chat for a jailbroken PS4, on the console's own GPU, with the model of your choice.**

**Tested on a PS4: yes, it works.** 1.21 was run on a real console on 29 November 2026, and every Qwen3.5 model loads and runs.

Lumen is a fork of [Garlic LLM](https://github.com/leonardo-alegria/garlic-llm) (GPL-3.0). Garlic did the hard part:
GPU kernels for the PS4 and a hand-written command path, so a 9-billion-parameter model runs at 31–39 tokens/s.
Lumen keeps that engine and adds:

- **A model picker.** Qwen3.5 0.8B, 2B, 4B and 9B, all with speculative decoding (MTP turbo). Small models answer
  much faster; big ones know more. The picker opens at start (it loads your last model by itself after 6 s) and from
  the chat with the **touch pad**. Switching restarts the app.
- **A converter for any Qwen3.5 size** (`pc/convert_qwen35_any.py`), on an ordinary PC: no cloud machine, no GPU. Its
  output for the 9B matches Garlic's shipped file bit for bit, tensor by tensor.
- **A new look.** Aurora background, light-orb avatar, gradient bubbles, a model chip and live speed.
- **Saved chats (1.10).** Every chat saves itself, in a list per model. **△** opens it: start a new chat, or open an
  old one and keep going (the model reads the old turns first). **□** deletes one.
- **Web search (1.10).** **→** on the d-pad turns it on: each question is searched on DuckDuckGo and Wikipedia
  first, the model answers with the results and the sources show above the answer. Off, Lumen is fully offline.
- **Two voices (1.10).** The built-in voice and **Airy**, a soft female voice. **R1** in voice mode switches; Lumen
  remembers the choice. Speech now works with every model (the 0.8B and 2B had no room for it in 1.00).
- **Automatic web search (1.21).** **→** now cycles *Off*, *Auto* and *Always*. On *Auto*, Lumen searches only when a
  question needs fresh facts (news, prices, weather, "today"...): it checks for those words, then asks the model itself.
- Garlic's voice chat, dictation, Python runner, think mode and OpenAI-compatible API (L3) are all still here.

![Lumen chat](screenshots/chat.png)

| Saved chats | Web search | Voice mode, Airy |
| --- | --- | --- |
| ![Chats](screenshots/chats.png) | ![Web search](screenshots/web.png) | ![Airy voice](screenshots/voice-airy.png) |
*(Rendered by the desktop harness, not a console capture. The speed shown is a placeholder.)*

The full source is in `source/`, with Garlic LLM's original README (`README-GARLIC.md`), `CREDITS.md` and the GPL-3.0 `LICENSE`.

## Install

**Download:** [`Lumen-1.21-full.pkg`](https://huggingface.co/json78347/lumen-ps4/resolve/main/Lumen-1.21-full.pkg) (10.5 GB, every model plus voice). It's on Hugging Face at [json78347/lumen-ps4](https://huggingface.co/json78347/lumen-ps4), because it is too big for GitHub. SHA-256 `4cba6fdf34dae2c2a4b28cff5281ca9aee21433187bd94f7523fad9928d6acbe`.

1. GoldHEN on the console (Garlic tested firmware 9.00 to 14.00).
2. Get the PKG onto the console, one of two ways:
   - **Straight on the PS4:** give the link above to a URL package installer such as Direct Package Installer. It downloads in the PS4's background download queue.
   - **From a PC:** download it, copy it to an **exFAT** USB drive (FAT32 can't hold files over 4 GB), and install it with *Settings → Debug Settings → Game → Package Installer*.
3. Open **Lumen**, pick a model with ← → and press ✕.

## Adding models by hand

Lumen looks for model folders in `/data/lumen/models/<id>/`. Each one holds `model.idx`, `mtp.idx`, `model.json`
and the `.bin` weights. Copy them over FTP (GoldHEN's FTP server, port 2121). There are two ways to get them:

- **Convert an official checkpoint** on any PC with Python 3 and NumPy, about 2x the model's size in free RAM:
  1. Download `Qwen/Qwen3.5-0.8B`, `-2B`, `-4B` or `-9B` from Hugging Face. You need `config.json`,
     `model.safetensors.index.json` and the `.safetensors` files.
  2. Run `python pc/convert_qwen35_any.py <checkpoint dir> out/qwen3.5-2b qwen3.5-2b "Qwen3.5 2B" "Fast all-rounder."`
  3. Copy `out/qwen3.5-2b/` to `/data/lumen/models/qwen3.5-2b/`.
- **Use Garlic LLM's 9B.** Extract `qwen3.5-9b-q4s.bin` and `qwen3.5-9b-mtp.bin` from Garlic's all-in-one PKG
  (huggingface.co/garlic-llm/garlic-llm-ps4). Put them in `/data/lumen/models/qwen3.5-9b/` together with Garlic's
  `chat/assets_9b/model.idx` and `mtp.idx` and a `model.json` such as `{"name": "Qwen3.5 9B", "params": 9000}`.

Voice chat and dictation need `parakeet-v3-q4i.bin`, `chatterbox-t3.bin` and `chatterbox-s3gen-mf.bin` in `/data`.
They are also inside Garlic's PKG. Without them, Lumen works as a text chat.

## Controls

| Button | Chat |
|---|---|
| ✕ | Type |
| □ (hold) | Dictate |
| ○ | Stop the answer |
| △ | Chats (new chat, open or delete a saved one) |
| → | Web search: off, auto, always |
| L1 | Voice mode |
| R1 | Run the Python in the last answer |
| R3 | Think mode on / off |
| Touch pad | Models |
| L3 | API on / off |
| L2 / R2 | Temperature |

## Files on the console

- `/data/lumen/last_model.txt`: the model loaded last.
- `/data/lumen/chats/<model id>/`: the saved chats, one `.chat` file each.
- `/data/lumen/voice.txt` and `/data/lumen/web.txt`: the voice and the web search setting.
- `/data/lumen/models/<id>/`: extra models (a folder there with the same name as one in the package wins).
- `/data/lumen_log.txt`: the log. Attach it to any bug report.
- The other `/data/lumen_*.txt` switches are Garlic's (`garlic_*` there), renamed.

## Build

> In this repo the code lives in `source/`. Run the build commands from there.

Needs the OpenOrbis toolchain (with the `include/orbis` headers from its main branch), clang with the amdgcn target,
Python 3 with NumPy and Pillow. `build.py` calls `zig cc`; any clang works through a small `zig` shim. Then:

```bash
python build_chat.py --models=<dir of model folders> --voice=<dir of voice .bin files> --name=Lumen-1.21.pkg
```

Convert a model:

```bash
python pc/convert_qwen35_any.py <Qwen3.5 checkpoint dir> <out dir>/qwen3.5-2b qwen3.5-2b "Qwen3.5 2B" "Fast all-rounder."
```

The engine also runs dense Llama 3, Gemma 3, Qwen3 and DeepSeek-R1-distill models (not shipped; for your own
experiments, copied to `/data/lumen/models/<id>/` over FTP):

```bash
python pc/convert_dense.py <checkpoint dir> out/llama-3.2-3b llama-3.2-3b "Llama 3.2 3B" --ctx=8192 --params=3210
python pc/build_dense_kernels.py out/llama-3.2-3b
```

Check a converted model on a PC first: see `tools/gpusim/README.md`.

## Licence

GPL-3.0, like Garlic LLM. Models and other components keep their own licences: see `CREDITS.md`.
Not affiliated with Sony, Alibaba or the Garlic LLM project.
