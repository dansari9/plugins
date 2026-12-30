# daveydidit plugins

All native JUCE plugins live on this branch, one folder per plugin. The old per-plugin branches are kept unchanged.

| Folder | Plugin | Imported from branch @ commit |
|---|---|---|
| `arsonist/` | Arsonist | `arsonist` @ 705b318 |
| `crumb/` | Crumb (Legacy) | `crumb` @ 005a9b2 |
| `gulp/` | gulp (Legacy) | `gulp` @ 25a5f19 |
| `liven/` | Liven | `liven` @ 2d18a84 |
| `mince/` | Mince | begun here |
| `pitch/` | Pitch | `pitch-engine2` @ d2e1d84 |
| `rust/` | Rust | `rust-0.2.1` @ f0c1591 |
| `starling/` | Starling | `starling` @ b4516d9 |
| `legacy/snap/` | Snap (Legacy) | `snap-gauntlet` @ d43a583 |

Each imported folder came in with `git subtree`, so its history is kept (`git log -- pitch/`).
JUCE 8.0.15 is not vendored: every plugin fetches it with CMake FetchContent, and the root build shares one download cache (`.juce-cache/`).

## Build

Linux needs: `build-essential cmake ninja-build libasound2-dev libfreetype6-dev libfontconfig1-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxext-dev libgtk-3-dev`. macOS needs Xcode.

```sh
# one plugin (PLUGIN: arsonist crumb gulp liven mince pitch rust starling snap)
cmake -B build -DCMAKE_BUILD_TYPE=Release -DPLUGIN=starling
cmake --build build --parallel

# every plugin
cmake -B build -DCMAKE_BUILD_TYPE=Release -DPLUGIN=all
cmake --build build --parallel

# tests (Linux: prefix with xvfb-run -a)
./build/starling/StarlingTests
```

Each plugin folder is still a standalone CMake project too:

```sh
cmake -S starling -B starling/build -DCMAKE_BUILD_TYPE=Release && cmake --build starling/build
```

Outputs land in `build/<plugin>/<Name>_artefacts/Release/` (AU, VST3, Standalone).

## CI

`.github/workflows/ci.yml` builds and tests only the plugins whose folder changed. Run it manually with "all" checked to build every plugin.

## Website

The site ports live in `dansari9/plugins-site` (live branch `site-order-3`). Every plugin change goes into both repos.
