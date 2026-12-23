---
name: build-and-test
description: Build and test the JUCE audio plugins in this repo (Silt, Gulp, Spring Tank) on Linux, mirroring .github/workflows/ci.yml. Use when compiling, running unit tests, sanitizer runs, or pluginval.
---
# Build and test (Linux)

All commands run from the repository root. `.agents/install.sh` installs the
apt dependencies and configures `Silt/build`, `Gulp/build` and
`SpringReverb/build` (Ninja, Release). JUCE 8.0.15 is fetched by CMake
FetchContent into each `build/_deps`.

Linux builds VST3 + Standalone only (AU is macOS, AAX needs the Avid SDK).
A full build of one plugin takes about 5 minutes on 4 cores; run long builds
in the background.

## Silt (warnings are errors)

```bash
cmake --build Silt/build --parallel --target Silt_VST3 Silt_Standalone SiltTests
xvfb-run -a Silt/build/SiltTests   # long: includes a 500-seed loudness sweep
```

## Gulp

```bash
cmake --build Gulp/build --parallel --target Gulp_VST3 Gulp_Standalone GulpTests
xvfb-run -a Gulp/build/GulpTests
```

## Spring Tank

```bash
cmake --build SpringReverb/build --parallel --target SpringTank_VST3 SpringTank_Standalone SpringTankIRTest
(cd SpringReverb && ./build/SpringTankIRTest artifacts/spring_tank_impulse.wav)
```

## ASan + UBSan (Silt or Gulp; replace `Silt` with `Gulp`)

```bash
S="-fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all -fno-omit-frame-pointer"
cmake -S Silt -B Silt/build-asan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  "-DCMAKE_C_FLAGS=$S" "-DCMAKE_CXX_FLAGS=$S" "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined"
cmake --build Silt/build-asan --parallel 2 --target SiltTests
xvfb-run -a Silt/build-asan/SiltTests
```

## pluginval

```bash
curl -sL -o /tmp/pluginval.zip https://github.com/Tracktion/pluginval/releases/download/v1.0.4/pluginval_Linux.zip
unzip -o -q /tmp/pluginval.zip -d /tmp
xvfb-run -a /tmp/pluginval --strictness-level 10 --validate-in-process \
  --validate Silt/build/Silt_artefacts/Release/VST3/silt.vst3
```

Keep `.github/workflows/ci.yml` and `ci/github-actions-ci.yml` identical when
changing CI.
