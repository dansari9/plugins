#pragma once
#include <vector>

// arsonist's factory presets: drive %, tone %, output dB, feedback %, fuel %, mix % (the engine's parameter order). The
// site's public/dsp/arsonist-presets.js is the same table. The loudness match holds every one of them at the level of
// the input, so output stays at 0 dB. The first nine are 0.1.0's, unchanged (feedback 0, fuel 0, mix 100).
// FROZEN order: hosts recall them by index as programs. Append only.
namespace arsonist
{
struct Preset
{
    const char* name;
    float v[6];
};
inline constexpr int numPresets = 12;
inline constexpr Preset presets[numPresets] {
    { "lamplight", { 25, 50, 0, 0, 0, 100 } }, // the default sound
    { "embers", { 14, 36, 0, 0, 0, 100 } },
    { "hearth", { 34, 62, 0, 0, 0, 100 } },
    { "kindling", { 48, 52, 0, 0, 0, 100 } },
    { "dry tinder", { 58, 72, 0, 0, 0, 100 } },
    { "smoulder", { 62, 28, 0, 0, 0, 100 } },
    { "flashover", { 78, 58, 0, 0, 0, 100 } },
    { "backdraft", { 90, 38, 0, 0, 0, 100 } },
    { "engulfed", { 100, 55, 0, 0, 0, 100 } },
    { "coal bed", { 30, 42, 0, 0, 70, 100 } }, // 0.2.0: fuel
    { "flue howl", { 55, 55, 0, 70, 20, 100 } }, // feedback
    { "wildfire", { 85, 50, 0, 50, 60, 85 } }, // both, a little of the input under it
};
struct PresetGroup
{
    const char* name;
    std::vector<int> presets;
};
// The preset list's: every factory preset once, by what it does.
inline const std::vector<PresetGroup>& presetGroups()
{
    static const std::vector<PresetGroup> groups { { "warm", { 0, 1, 2, 9 } }, { "crunch", { 3, 4, 5, 10 } }, { "burn", { 6, 7, 8, 11 } } };
    return groups;
}
} // namespace arsonist
