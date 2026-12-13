# Rust

Bitcrusher with packet loss and filters by **daveydidit** (version `0.2.0`).

Identical DSP to Crumb `0.7.0`, driven via 6 collapsed macro controls (`drive`, `crush`, `loss`, `filter`, `mix`, `output`) + 2 steppers (`stereo`, `lossStyle`) through the shared curve mapping (`Source/Macros.h`, mirrored in `site/public/js/rust-macros.js` and `MAPPING.md`), with all 31 frozen legacy parameter IDs preserved (inert for sound, best-effort migration on old `stateVersion="1"` sessions, 4 new macro IDs appended with ParameterID version hint `4`, 35 total state parameters) and 41 fitted factory presets. Paired with the Rust face: PB-31 standard header, single-row Murmur big-knob deck (`scale 0.68`, no section headers or dividers), and a C++17 port (`Source/Wagon.h`, `Source/Wagon.Paint.h`, `Source/Wagon.Data.h`) of Option 8 (*Dusk Meadow Estate — Pure ASCII-Only*, 176×44 Geist Mono glyphs directly on `#0d0d0d` with zero halftone underlay or cell fills).

## Frozen Host Identifiers

| Field | Value |
|---|---|
| AU Type / Subtype / Manufacturer | `aufx` / `Rust` / `Dwks` |
| Bundle ID | `com.dripworks.rust` |
| Bundle File Names | `rust.component`, `rust.vst3` |
| VST3 Audio Module CID | `ABCDEF019182FAEB44776B7352757374` |
| State XML Root Tag | `<RUST stateVersion="2">` (loads `stateVersion="1"` via migration; isolated from `<CRUMB>`) |

## Build & Test

```bash
cmake -S Rust -B Rust/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build Rust/build --parallel --target Rust_VST3 Rust_Standalone RustTests
xvfb-run -a Rust/build/RustTests
```

Offscreen editor screenshots:

```bash
xvfb-run -a Rust/build/RustTests --shots shots 2.0
```
