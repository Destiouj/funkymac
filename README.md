# FunkyMac

Native **PowerPC Mac OS 9** Friday Night Funkin' engine built on [PSn00bFunkin](https://github.com/UNSTOP4BLE/PSn00bFunkin) + Retro68, designed for drop-in modding with zero recompiling.

## Features
- **100% Native Mac OS 9 PPC:** 16-bit RGB555 software PS1 VRAM (`1024×512`) + `GWorld` renderer (`320×240` / `512×240` widescreen, 2× scaled to `640×480` window or `Cmd+F` fullscreen).
- **Native Sound Manager Audio:** Interrupt-safe 4-buffer Sound Manager mixer with built-in PS1 SPU-ADPCM decoder for multi-channel interleaved `.VAG` music (`Inst` + `Voices` with mute-on-miss) and `.VAG` SFX — zero QuickTime required.
- **Drop-In Modding (`Mods/` overrides `Data/`):** Place base assets in a `Data` folder beside `FunkyMac`, and drop any mod overrides (`.ARC`, `.CHR`, `.CHT`, `.TIM`, `.VAG`) into a `Mods` folder beside `FunkyMac` — `Mods` is always checked first!
- **PowerPC Big-Endian Safe:** Automatically byte-swaps little-endian `.ARC`, `.TIM`, `.CHT`, and `.CHR` binary assets on load so standard PSn00bFunkin / PSXFunkin mod packs work directly.

## Folder Layout on Mac OS 9
```
FunkyMac Folder/
  FunkyMac           (Mac OS 9 PPC application)
  Data/              (base engine assets: MENU/, CHAR/, WEEK1/, MUSIC/, SOUNDS/, ...)
  Mods/              (optional drop-in overrides — checked before Data/)
```

## Default Controls
- **Notes / Menu:** Arrow Keys, `WASD`, or `A / F / J / K`
- **Confirm:** `Return`, `Enter`, `Space`, or `Z`
- **Back:** `Delete` (Backspace) or `X`
- **Pause:** `Escape` or `P`
- **Fullscreen:** `Cmd+F`
- **Quit:** `Cmd+Q`

## Building
```sh
./build.sh host   # Linux/macOS host unit tests
./build.sh ppc    # Mac OS 9 PPC build (.app.bin and .hqx via Retro68)
```
