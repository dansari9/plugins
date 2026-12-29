#pragma once
#include <vector>

// arsonist's factory presets: drive %, tone %, output dB, feedback %, fuel %, mix %, type, trash % (the engine's parameter order).
// The site's public/dsp/arsonist-presets.js is the same table. The loudness match holds every one of them at the level
// of the input, so output stays at 0 dB. The first nine are 0.1.0's, unchanged (feedback 0, fuel 0, mix 100); 0.2.0
// added 9..11; 0.3.0 added type (first twelve stay type 0 soft); 0.4.0 adds trash (first twelve stay trash 0) and
// appends presets 12..14 (group wreck) showcasing Trash and non-soft Types for 15 presets total (5 groups of 3).
// FROZEN order: hosts recall them by index as programs. Append only.
namespace arsonist
{
struct Preset
{
    const char* name;
    float v[8];
};
inline constexpr int numPresets = 15;
inline constexpr Preset presets[numPresets] {
    { "lit match", { 25, 50, 0, 0, 0, 100, 0, 0 } }, // the default sound
    { "slow fuse", { 14, 36, 0, 0, 0, 100, 0, 0 } },
    { "flint spark", { 34, 62, 0, 0, 0, 100, 0, 0 } },
    { "accelerant", { 48, 52, 0, 0, 0, 100, 0, 0 } },
    { "gasoline", { 58, 72, 0, 0, 0, 100, 0, 0 } },
    { "black smoke", { 62, 28, 0, 0, 0, 100, 0, 0 } },
    { "flashover", { 78, 58, 0, 0, 0, 100, 0, 0 } },
    { "backdraft", { 90, 38, 0, 0, 0, 100, 0, 0 } },
    { "engulfed", { 100, 55, 0, 0, 0, 100, 0, 0 } },
    { "kerosene", { 30, 42, 0, 0, 70, 100, 0, 0 } }, // 0.2.0: fuel
    { "blowtorch", { 55, 55, 0, 70, 20, 100, 0, 0 } }, // feedback
    { "firebomb", { 85, 50, 0, 50, 60, 85, 0, 0 } }, // both, a little of the input under it
    { "charred tape", { 28, 44, 0, 0, 45, 100, 1, 32 } }, // 0.4.0: worn tube + tape wear
    { "short circuit", { 72, 58, 0, 20, 60, 100, 3, 74 } }, // starved velcro fuzz sputter & sag
    { "ash & wire", { 82, 52, 0, 80, 90, 95, 3, 100 } }, // full analog wreckage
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
// The preset list's: every factory preset once, by what it does (5 groups of 3 -> 5 crisp columns).
inline const std::vector<PresetGroup>& presetGroups()
{
    static const std::vector<PresetGroup> groups {
        { "warm", { 0, 1, 2 } },
        { "crunch", { 3, 4, 5 } },
        { "burn", { 6, 7, 8 } },
        { "thick", { 9, 10, 11 } },
        { "wreck", { 12, 13, 14 } },
    };
    return groups;
}
} // namespace arsonist
