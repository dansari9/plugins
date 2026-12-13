# Rust

Bitcrusher with packet loss and filters by **daveydidit** (version `0.1.2`).

Identical DSP, parameters (15 exposed knobs + 5 selectors, 31 total state parameters), and 41 factory presets to Crumb `0.7.0`, paired with the Rust face: PB-31 standard header, Murmur big-knob control deck in Crumb's 5-section riso ink palette, and a C++17 port (`Source/Wagon.h`, `Source/Wagon.Paint.h`, `Source/Wagon.Data.h`) of Option 8 (*Dusk Meadow Estate — Pure ASCII-Only*, 176×44 Geist Mono glyphs directly on `#0d0d0d` with zero halftone underlay or cell fills).

## Frozen Host Identifiers

| Field | Value |
|---|---|
| AU Type / Subtype / Manufacturer | `aufx` / `Rust` / `Dwks` |
| Bundle ID | `com.dripworks.rust` |
| Bundle File Names | `rust.component`, `rust.vst3` |
| VST3 Audio Module CID | `ABCDEF019182FAEB44776B7352757374` |
| State XML Root Tag | `<RUST stateVersion="1">` (isolated from `<CRUMB>`) |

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
