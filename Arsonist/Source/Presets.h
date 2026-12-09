#pragma once
#include <vector>

// arsonist's factory presets: drive %, tone %, output dB. The site's public/dsp/arsonist-presets.js is the same table.
// The loudness match holds every one of them at the level of the input, so output stays at 0 dB.
// FROZEN order: hosts recall them by index as programs. Append only.
namespace arsonist
{
struct Preset
{
    const char* name;
    float v[3];
};
inline constexpr int numPresets = 9;
inline constexpr Preset presets[numPresets] {
    { "lamplight", { 25, 50, 0 } }, // the default sound
    { "embers", { 14, 36, 0 } },
    { "hearth", { 34, 62, 0 } },
    { "kindling", { 48, 52, 0 } },
    { "dry tinder", { 58, 72, 0 } },
    { "smoulder", { 62, 28, 0 } },
    { "flashover", { 78, 58, 0 } },
    { "backdraft", { 90, 38, 0 } },
    { "engulfed", { 100, 55, 0 } },
};
struct PresetGroup
{
    const char* name;
    std::vector<int> presets;
};
// The preset list's: every factory preset once, by what it does.
inline const std::vector<PresetGroup>& presetGroups()
{
    static const std::vector<PresetGroup> groups { { "warm", { 0, 1, 2 } }, { "crunch", { 3, 4, 5 } }, { "burn", { 6, 7, 8 } } };
    return groups;
}
} // namespace arsonist
