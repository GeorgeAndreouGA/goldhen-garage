# Lumen

**Offline AI chat for a jailbroken PS4, on the console's own GPU, with the model of your choice.**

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
- **More models, added and removed in the app (1.20).** On the model picker, **△** opens *Get models*: Gemma 3 1B
  and 4B (Google), Llama 3.2 3B and Llama 3.1 8B (Meta) and DeepSeek R1 8B, a reasoning model. Each one is a Lumen
  add-on PKG that goes into the PS4's own download queue, so it keeps downloading while you play and installs itself.
  **□** on a picker card removes a model you added. Every model is sized for the PS4's GPU memory and runs on the GPU
  like the Qwen3.5 ones (details below).
- **Automatic web search (1.20).** **→** now cycles *Off*, *Auto* and *Always*. On *Auto*, Lumen searches only when a
  question needs fresh facts (news, prices, weather, "today"...): it checks for those words, then asks the model itself.
- Garlic's voice chat, dictation, Python runner, think mode and OpenAI-compatible API (L3) are all still here.

![Lumen chat](screenshots/chat.png)

| Get models | Remove a model | Saved chats |
| --- | --- | --- |
| ![Get models](screenshots/store.png) | ![Remove](screenshots/picker-remove.png) | ![Chats](screenshots/chats.png) |

| Web search | Voice mode, Airy | |
| --- | --- | --- |
| ![Web search](screenshots/web.png) | ![Airy voice](screenshots/voice-airy.png) | |
*(Rendered by the desktop harness, not a console capture. The speed shown is a placeholder.)*

The full source is in `source/`, with Garlic LLM's original README (`README-GARLIC.md`), `CREDITS.md` and the GPL-3.0 `LICENSE`.

## Install

**Download:** [`Lumen-1.20-full.pkg`](https://huggingface.co/json78347/lumen-ps4/resolve/main/Lumen-1.20-full.pkg) (10.5 GB, the four Qwen3.5 models plus voice; more models come from inside the app). It's on Hugging Face at [json78347/lumen-ps4](https://huggingface.co/json78347/lumen-ps4), because it is too big for GitHub. SHA-256 `06625b2b0a96d1b9f831887cc387dc22d315aa4876011ccf9bcb4d560e87b1f6`.

1. GoldHEN on the console (Garlic tested firmware 9.00 to 14.00).
2. Get the PKG onto the console, one of two ways:
   - **Straight on the PS4:** give the link above to a URL package installer such as Direct Package Installer. It downloads in the PS4's background download queue.
   - **From a PC:** download it, copy it to an **exFAT** USB drive (FAT32 can't hold files over 4 GB), and install it with *Settings → Debug Settings → Game → Package Installer*.
3. Open **Lumen**, pick a model with ← → and press ✕.

## Models you can get (1.20)

| Model | Family | Download | On the GPU | Context | Notes |
|---|---|---|---|---|---|
| Gemma 3 1B | Gemma (Google) | 0.7 GB | 0.5 GB | 8K | Quick; sliding-window attention keeps memory low |
| Llama 3.2 3B | Llama (Meta) | 2.0 GB | 1.7 GB | 8K | Everyday questions |
| Gemma 3 4B | Gemma (Google) | 2.6 GB | 2.1 GB | 8K | From Google's 4-bit-trained (QAT) weights, so 4 bits cost it almost nothing |
| Llama 3.1 8B | Llama (Meta) | 4.1 GB | 3.6 GB | 4K | Writing; gate and up weights at 3 bits to fit |
| DeepSeek R1 8B | Qwen3 (DeepSeek R1-0528 distill) | 4.2 GB | 3.6 GB | 4K | Thinks first (think mode, R3); gate and up at 3 bits |

How they fit the PS4: Lumen has about 4.5 GB of GPU memory. Each model's weights, its attention cache and the
speech models must fit in it together, so the big ones get a 4K context and 3-bit MLP weights, and the token embedding
stays in system memory. Every model was checked on a PC with `tools/gpusim`, which runs the app's real engine and GPU
kernels in software, against the official model: with the same 4-bit weights the kernels match it almost exactly
(KL divergence 0.0001 to 0.003), and each one answered test questions correctly before it was uploaded.

The add-ons, their raw files and `catalog.json` are on Hugging Face in
[json78347/lumen-ps4/models](https://huggingface.co/json78347/lumen-ps4/tree/main/models), with each model's licence.
Llama is licensed under the Llama 3.1 / 3.2 Community License (Built with Llama); Gemma is provided under and
subject to the [Gemma Terms of Use](https://ai.google.dev/gemma/terms); DeepSeek R1 is MIT.

*Get* first hands the add-on to the PS4's download queue. If the console won't take it, Lumen downloads the model's
files itself into `/data/lumen/models/<id>/` instead; that only runs while Lumen is open, and carries on where it
stopped next time. Models added to `catalog.json` show up in the app without an update.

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

On the model picker: ← → choose, ✕ loads, **△** *Get models*, **□** (twice) removes the highlighted model.
Models built into the package can't be removed, and neither can the one that's loaded.

## Files on the console

- `/data/lumen/last_model.txt`: the model loaded last.
- `/data/lumen/chats/<model id>/`: the saved chats, one `.chat` file each.
- `/data/lumen/voice.txt` and `/data/lumen/web.txt`: the voice and the web search setting.
- `/data/lumen/catalog.json`: the last copy of the online model list.
- Add-on models live where the system installs add-ons; Lumen mounts them at start.
- `/data/lumen/models/<id>/`: extra models (a folder there with the same name as one in the package wins).
- `/data/lumen_log.txt`: the log. Attach it to any bug report.
- The other `/data/lumen_*.txt` switches are Garlic's (`garlic_*` there), renamed.

## Build

> In this repo the code lives in `source/`. Run the build commands from there.

Needs the OpenOrbis toolchain (with the `include/orbis` headers from its main branch), clang with the amdgcn target,
Python 3 with NumPy and Pillow. `build.py` calls `zig cc`; any clang works through a small `zig` shim. Then:

```bash
python build_chat.py --models=<dir of model folders> --voice=<dir of voice .bin files> --name=Lumen-1.20.pkg
```

Convert a model:

```bash
python pc/convert_qwen35_any.py <Qwen3.5 checkpoint dir> <out dir>/qwen3.5-2b qwen3.5-2b "Qwen3.5 2B" "Fast all-rounder."
```

A Llama, Gemma 3, Qwen3 or DeepSeek-distill model (1.20), its GPU kernels, its add-on PKG and the catalog:

```bash
python pc/convert_dense.py <checkpoint dir> out/llama-3.1-8b llama-3.1-8b "Llama 3.1 8B" --ctx=4096 --q3gu --params=8030
python pc/build_dense_kernels.py out/llama-3.1-8b
python build_model_pkg.py out/llama-3.1-8b
python pc/make_catalog.py out/catalog out/gemma-3-1b out/llama-3.1-8b ... --pkgs=build/lumen/addons
```

Check a converted model on a PC before shipping it: see `tools/gpusim/README.md`.

## Status

Lumen 1.00 and 1.10 run on a real PS4 (every Qwen3.5 model loads). **1.20 is not yet tested on a console.** Its new
models were checked in the GPU emulator against the official ones. Two parts depend on the console and could only be
written from the system's documented calls: the add-on download through the PS4's queue (the app falls back to its
own download if the console refuses it) and mounting installed add-ons.

## Licence

GPL-3.0, like Garlic LLM. Models and other components keep their own licences: see `CREDITS.md`.
Not affiliated with Sony, Alibaba or the Garlic LLM project.
