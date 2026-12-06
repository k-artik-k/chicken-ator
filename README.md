# The Chicken-ator (Clean Native EXE & Offline Web Reconstruction)

A clean, dependency-free reconstruction of the 2000 Flash arcade game **The Chicken-ator**, built natively for Windows (`ChickenAtor.exe`) and standalone offline browsers (`ChickenAtor.html`) **without Electron, Ruffle, Flash Player, or WebView2**.

Every vector shape, morph, embedded font, timeline animation, JPEG effect, and audio clip was extracted directly from the original Flash Projector ([chicken_ator.EXE](chicken_ator.EXE)) and paired with reconstructed game logic, high-DPI rendering, and an offline **Top 50 Warriors** leaderboard.

---

## Play Immediately

| Deliverable | Tech Stack | How to Run |
| --- | --- | --- |
| **`ChickenAtor.exe`** | C++14, Win32, GDI+, WinMM (`waveOut`) | Double-click `ChickenAtor.exe` on Windows (no extra DLLs required) |
| **`ChickenAtor.html`** | Single-file HTML5 Canvas2D + WebAudio | Open `ChickenAtor.html` in any modern browser (`file://` offline) |

> Opens directly onto the arcade **Title Menu** (`PLAY THE GAME`, `VIEW high scores`, `credits`, `READ instructions`) without waiting through opening preloader/intro cutscenes.

---

## Controls

- **Move Bob (the Chicken):** Mouse cursor, Arrow keys, or `W A S D`
- **Shoot Flaming Eggs:** Left Click, `F`, or `Space` (up to 3 active eggs on screen)
- **Pause / Resume:** `P`
- **Mute / Unmute Sound:** `M`
- **Back to Menu (from Credits / High Scores):** `Esc` (or **Menu** button in the web version)
- **Fullscreen:** `F11` / `Alt+Enter` (native EXE) or **Fullscreen** button (web)

### Leaderboard Storage
The defunct 2000 CGI server (`score_keeper.cgi`) is replaced by a local offline **Top 50 Warriors** Hall of Fame:
- **Native EXE:** `%LOCALAPPDATA%\ChickenAtor\scores.txt`
- **Offline Web:** Browser `localStorage` (`chicken_ator_top50_v1`)

---

## Project Structure

```text
.
├── ChickenAtor.exe        # Standalone native Windows executable (~6.2 MB)
├── ChickenAtor.html       # Standalone offline HTML5 game (~2.7 MB)
├── chicken_ator.EXE       # Original untouched Flash Projector executable
├── src/
│   ├── main.cpp           # Win32 window, DPI handling, 12fps logic / 60fps render loop
│   ├── game.h / game.cpp  # Timeline engine, gameplay loop, boss fight, Top 50 UI
│   ├── renderer.h / .cpp  # GDI+ vector, morph, bitmap-fill, gradient & SWF glyph renderer
│   ├── audio.h / .cpp     # Multi-channel PCM mixer over WinMM waveOut with stereo pan envelopes
│   ├── assets.h / .cpp    # Binary CHKA v1 resource loader & cached GDI+ paths
│   ├── assets.bin         # Packed lossless audio + parsed vector/morph/font/timeline data
│   ├── chicken.ico        # Multi-resolution application icon
│   └── resource.rc        # Win32 resource script embedding icon + assets.bin
└── tools/
    ├── build_assets.py    # SWF extractor -> web_bundle.json & src/assets.bin
    ├── build_web.py       # Generates standalone ChickenAtor.html
    └── make_icon.py       # Generates multi-resolution src/chicken.ico from vector assets
```

---

## Building from Source (Windows)

**Prerequisites:** Python 3.x and MinGW `g++` / `windres` (tested with MinGW GCC 6.3.0).

```powershell
# 1. Regenerate web bundle & binary pack (requires cached WAVs or msacm32 MP3 decoding)
python tools\build_assets.py

# 2. Regenerate standalone offline ChickenAtor.html
python tools\build_web.py

# 3. Compile resources & native ChickenAtor.exe (zero non-system DLL dependencies)
windres "src\resource.rc" -O coff -o "src\resource.o"
g++ -std=c++14 -O2 -Wall -mwindows -static "src\main.cpp" "src\assets.cpp" "src\audio.cpp" "src\renderer.cpp" "src\game.cpp" "src\resource.o" -o "ChickenAtor.exe" -lgdi32 -lgdiplus -lwinmm -lole32
```

---

## How to Reconstruct Other Old Flash Games (`.EXE` / `.SWF`) Like This

If you have other old Flash `.EXE` projectors or `.SWF` files you want converted into clean native `.exe` + offline HTML5 builds without Ruffle or Electron, use this 5-step pipeline:

### 1. Extract the Raw `.SWF` from the Projector `.EXE`
Flash Projector executables wrap the original SWF at the end of the file:
- Check the last 8 bytes (`[-8:]`) for footer magic `0xFA123456` (`little-endian`) followed by a `uint32` SWF byte length, OR scan for the `FWS` (uncompressed) / `CWS` (zlib-compressed) / `ZWS` (LZMA-compressed) signature.
- If the header starts with `CWS`, keep bytes `0..8` (changing `C` -> `F`) and `zlib.decompress(data[8:])` to get a clean uncompressed SWF stream.

### 2. Parse Vector Graphics, Fonts, Timelines & Audio
Use a Python tag walker (like the parser in `tools/build_assets.py`) to dump every SWF tag:
- **Shapes & Morphs:** `DefineShape` / `DefineShape2` / `DefineShape3` (`Tag 2, 22, 32`) and `DefineMorphShape` (`Tag 46`) -> quadratic Bezier edges grouped by fill/line style.
- **Typography:** `DefineFont` / `DefineFont2` (`Tag 10, 48`), `DefineText` (`Tag 11, 33`), `DefineEditText` (`Tag 37`).
- **Bitmaps:** `JPEGTables` (`Tag 8`), `DefineBits` (`Tag 6`), `DefineBitsJPEG2/3`, `DefineBitsLossless`.
- **Display Lists & Sprites:** `DefineSprite` (`Tag 39`), `DefineButton2` (`Tag 34`), `PlaceObject2` (`Tag 26`), `RemoveObject2` (`Tag 28`), `ShowFrame` (`Tag 1`).
- **Audio:** Decode `DefineSound` (`Tag 14`) and `SoundStreamHead`/`SoundStreamBlock` (`Tag 18, 19`) — ADPCM or MP3 -> lossless 16-bit PCM WAV (`ffmpeg`, `pydub`, or Windows ACM `msacm32`). Embedding decoded WAV/PCM guarantees 100% playback reliability in C++ WinMM and avoids Chromium sample-rate edge cases.

### 3. Disassemble & Map the ActionScript Logic
- Inspect `DoAction` (`Tag 12`), `DoInitAction` (`Tag 59`), and `DefineButton2` (`Tag 34`) action records (or use JPEXS Free Flash Decompiler for complex AS2/AS3 scripts).
- Map out frame labels, `GotoFrame`/`Play`/`Stop`, hit-testing / coordinate checks, score/health variables, external CGI high-score URLs (replace with local JSON/`localStorage`), and original SWF bugs (e.g., broken frame jumps or duplicate depths).
- *Tip:* Simpler **SWF 3–5** (ActionScript 1 `tellTarget` / frame jumps) maps cleanly in ~500 lines of C++/JS; larger **AS2/AS3** games work great using a tiny stack-VM or porting class-by-class.

### 4. Generate the Two Clean Targets from One Asset Pack
- **Offline HTML5 Build:** Emit the JSON bundle directly into a self-contained HTML template rendering vectors onto `<canvas>` (`quadraticCurveTo` + `"evenodd"` fills, canvas gradients) and playing sounds via WebAudio (`AudioContext.decodeAudioData` unlocked on first user click/keypress).
- **Native Windows `.EXE`:** Pack the assets into a compact binary `CHKA` file embedded via `RCDATA` in `.rc`, render paths cleanly with **GDI+** (`GraphicsPath`, `LinearGradientBrush`, `PathGradientBrush` clamped to `[-819.2, 819.2]`), mix audio on a background thread via **WinMM `waveOut`**, and compile statically with MinGW (`-mwindows -static`).

### 5. Reusing This Workflow with AI Assistance
For your next game folder containing `my_game.EXE` (or `.swf`):
1. Put `tools/build_assets.py` as a reference and ask the assistant to first **unpack and inspect** the SWF header, tag summary, audio codecs, and ActionScript version (SWF 3–5 vs AS2 vs AS3).
2. Decide whether the game fits a direct **timeline + state-machine reconstruction** (best for SWF 3–6 games like *The Chicken-ator*) or a **lightweight AS bytecode VM** (for larger ActionScript-heavy games).
3. Build from one shared asset extraction pass so both the native `.exe` and offline `.html` stay behaviorally identical.
