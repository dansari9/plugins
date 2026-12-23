#!/usr/bin/env bash
# Idempotent, non-interactive environment setup for agent VMs (Ubuntu).
# Installs the Linux build dependencies used in .github/workflows/ci.yml and
# configures the three CMake projects (which fetches JUCE) without compiling.
# Run from the repository root.
set -euo pipefail

PKGS=(
  build-essential cmake ninja-build pkg-config xvfb xauth unzip curl
  libasound2-dev libfreetype6-dev libfontconfig1-dev
  libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxext-dev
  libgtk-3-dev
)

missing=()
for p in "${PKGS[@]}"; do
  dpkg-query -W -f='${Status}' "$p" 2>/dev/null | grep -q 'install ok installed' || missing+=("$p")
done
if [ ${#missing[@]} -gt 0 ]; then
  sudo DEBIAN_FRONTEND=noninteractive apt-get update -qq
  sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends "${missing[@]}"
fi

# Configure only; builds take ~15 min on 4 cores, so compile on demand.
[ -f Silt/build/build.ninja ] || \
  cmake -S Silt -B Silt/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
[ -f Gulp/build/build.ninja ] || \
  cmake -S Gulp -B Gulp/build -G Ninja -DCMAKE_BUILD_TYPE=Release
[ -f SpringReverb/build/build.ninja ] || \
  cmake -S SpringReverb -B SpringReverb/build -G Ninja -DCMAKE_BUILD_TYPE=Release

echo "Environment ready. See .agents/skills/build-and-test/SKILL.md for build and test commands."
