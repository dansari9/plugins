#pragma once
#include <vector>

// arsonist's factory presets: drive %, tone %, output dB, feedback %, fuel %, mix %, type (the engine's parameter order).
// The site's public/dsp/arsonist-presets.js is the same table. The loudness match holds every one of them at the level
// of the input, so output stays at 0 dB. The first nine are 0.1.0's, unchanged (feedback 0, fuel 0, mix 100). 0.3.0 adds
// the type as a seventh value: every one of the twelve is type 0 (soft), the sound it always had.
// FROZEN order: hosts recall them by index as programs. Append only.
namespace arsonist
{
struct Preset
{
    const char* name;
    float v[8];
};
inline constexpr int numPresets = 12;
inline constexpr Preset presets[numPresets] {
    { "lamplight", { 25, 50, 0, 0, 0, 100, 0, 0 } }, // the default sound
    { "embers", { 14, 36, 0, 0, 0, 100, 0, 0 } },
    { "hearth", { 34, 62, 0, 0, 0, 100, 0, 0 } },
    { "kindling", { 48, 52, 0, 0, 0, 100, 0, 0 } },
    { "dry tinder", { 58, 72, 0, 0, 0, 100, 0, 0 } },
    { "smoulder", { 62, 28, 0, 0, 0, 100, 0, 0 } },
    { "flashover", { 78, 58, 0, 0, 0, 100, 0, 0 } },
    { "backdraft", { 90, 38, 0, 0, 0, 100, 0, 0 } },
    { "engulfed", { 100, 55, 0, 0, 0, 100, 0, 0 } },
    { "coal bed", { 30, 42, 0, 0, 70, 100, 0, 0 } }, // 0.2.0: fuel
    { "flue howl", { 55, 55, 0, 70, 20, 100, 0, 0 } }, // feedback
    { "wildfire", { 85, 50, 0, 50, 60, 85, 0, 0 } }, // both, a little of the input under it
};
// The types' list: every type once, by what it does (the site's typeGroups).
struct TypeGroup
{
    const char* name;
    std::vector<int> types;
};
inline const std::vector<TypeGroup>& typeGroups()
{
    static const std::vector<TypeGroup> groups { { "smooth", { 0, 1 } }, { "sharp", { 2, 3 } }, { "strange", { 4, 5, 6 } } };
    return groups;
}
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
