// mince's presets, and what a roll of the dice makes: the site's public/dsp/mince-presets.js. A preset is everything: patterns,
// step, swing, mix. The table is written by Tests/tools/presets.mjs. Once the plug-in is out, new ones only ever go at the end of it
// (and of the site's): a host remembers a program by its number. The menu groups them by `group`, wherever they stand.
#pragma once
#include "Engine.h"

namespace mince
{
struct Preset
{
    const char *name, *group;
    int rate, swing, mix;
    std::vector<std::vector<Block>> patterns;
};
// A block: lane, first step (0 to 15), length, then its knobs in order; one left out is the lane's own start.
template <class... V> Block block(int l, int at, int len, V... values)
{
    Block b;
    b.l = static_cast<std::int8_t>(l), b.at = static_cast<std::int8_t>(at), b.len = static_cast<std::int8_t>(len), b.v = startsOf(l);
    std::size_t i = 0;
    ((b.v[i++] = static_cast<std::int8_t>(values)), ...);
    return b;
}
inline const std::vector<Preset>& presets()
{
    static const std::vector<Preset> all {
        { "snare thrower", "grooves", 1, 50, 100, {
            { block(Echo, 4, 1, 3, 55, 60, 75), block(Repeat, 6, 2), block(Reverse, 10, 2), block(Verb, 12, 1, 62, 60, 60), block(Repeat, 14, 2, 3, 1) },
            { block(Echo, 4, 1, 3, 55, 60, 75), block(Half, 8, 4), block(Verb, 12, 1, 62, 60, 60), block(Reverse, 14, 2) },
            { block(Repeat, 2, 2), block(Echo, 4, 1, 3, 60, 60), block(Repeat, 7, 1, 4), block(Duck, 8, 4, 2, 75, 80), block(Reverse, 10, 2),
              block(Verb, 12, 1, 62, 60, 60), block(Repeat, 12, 4, 2, 2) },
            { block(Echo, 4, 1, 3, 55, 60, 75), block(Repeat, 8, 4, 2), block(Filter, 8, 8, 5, 54, 20, 2), block(Repeat, 12, 4, 3, 1), block(Verb, 15, 1, 72, 60, 50) },
        } },
        { "dusty fingers", "grooves", 1, 58, 100, {
            { block(Crush, 0, 16, 8, 11, 30), block(Filter, 0, 16, 84, 84, 12), block(Repeat, 7, 1), block(Reverse, 15, 1) },
            { block(Crush, 0, 16, 8, 11, 30), block(Filter, 0, 16, 84, 84, 12), block(Repeat, 10, 2), block(Echo, 12, 1, 2, 35, 45, 60) },
            { block(Crush, 0, 16, 8, 11, 30), block(Filter, 0, 16, 84, 84, 12), block(Repeat, 3, 1), block(Half, 8, 4), block(Reverse, 15, 1) },
            { block(Crush, 0, 16, 8, 11, 30), block(Filter, 0, 16, 84, 84, 12), block(Repeat, 7, 1), block(Stop, 12, 4) },
        } },
        { "garage skip", "grooves", 1, 62, 100, {
            { block(Repeat, 3, 1), block(Repeat, 7, 1), block(Reverse, 9, 1), block(Echo, 12, 1, 2, 45, 65, 60), block(Repeat, 15, 1, 3, 0, 5) },
            { block(Repeat, 1, 1), block(Repeat, 6, 2, 3, 0, 7), block(Gate, 10, 1, 2, 0, 0), block(Echo, 12, 1, 2, 45, 65, 60), block(Reverse, 15, 1) },
            { block(Repeat, 3, 1, 4, 0, 12), block(Repeat, 7, 1), block(Gate, 9, 1, 2, 0, 0), block(Repeat, 10, 2, 3, 0, 3), block(Echo, 12, 1, 2, 45, 65, 60),
              block(Reverse, 15, 1) },
            { block(Repeat, 8, 2, 2), block(Repeat, 10, 2), block(Repeat, 12, 3, 3, 1, 7), block(Echo, 14, 1, 1, 55, 65, 70), block(Gate, 15, 1, 2, 0, 0) },
        } },
        { "jungle cuts", "grooves", 1, 50, 100, {
            { block(Repeat, 4, 3, 1), block(Repeat, 10, 2), block(Reverse, 14, 2) },
            { block(Repeat, 2, 2, 2), block(Repeat, 4, 4, 1), block(Repeat, 9, 1, 4), block(Repeat, 12, 3, 1) },
            { block(Repeat, 4, 4, 1), block(Reverse, 8, 2), block(Repeat, 10, 2, 2), block(Echo, 12, 1, 1, 40, 70, 55), block(Repeat, 12, 4, 2, 1) },
            { block(Repeat, 4, 4, 1), block(Repeat, 8, 4, 2), block(Repeat, 12, 4, 3, 1, -7) },
        } },
        { "never twice", "grooves", 1, 50, 100, {
            { block(Repeat, 3, 1, 4, 0, 0, 0, 45), block(Repeat, 6, 2, 3, 0, 0, 0, 60), block(Reverse, 10, 2, 0, 0, 0, 0, 50), block(Echo, 12, 1, 3, 55, 60, 80, 60),
              block(Repeat, 14, 2, 3, 1, 0, 0, 65) },
            { block(Repeat, 2, 2, 3, 0, 0, 0, 35), block(Echo, 4, 1, 3, 55, 60, 75, 50), block(Half, 8, 4, 2, 2, 0, 45), block(Verb, 12, 1, 68, 60, 65, 50),
              block(Reverse, 14, 2, 0, 0, 0, 0, 60) },
            { block(Repeat, 2, 1, 4, 0, 7, 0, 35), block(Reverse, 6, 2, 0, 0, 0, 0, 45), block(Repeat, 7, 1, 4, 0, 12, 0, 40), block(Half, 8, 2, 3, 2, 0, 35),
              block(Repeat, 10, 2, 3, 0, 0, 0, 60), block(Crush, 12, 1, 65, 6, 25, 40), block(Echo, 12, 1, 3, 55, 60, 80, 50), block(Repeat, 13, 3, 3, 1, 0, 0, 70) },
            { block(Repeat, 8, 4, 2, 0, 0, 0, 70), block(Stop, 12, 4, 3, 100, 0, 0, 40), block(Repeat, 12, 4, 2, 2, 0, 0, 80), block(Verb, 15, 1, 72, 60, 75, 60),
              block(Filter, 8, 8, 5, 52, 25, 2, 50) },
        } },

        { "last beat", "fills", 1, 50, 100, {
            { block(Repeat, 12, 4, 2) },
            { block(Verb, 12, 1, 55, 60, 45), block(Repeat, 12, 4, 2, 1) },
            { block(Reverse, 10, 2), block(Repeat, 12, 4, 2, 2) },
            { block(Repeat, 8, 4, 1), block(Filter, 8, 8, 3, 52, 25, 2), block(Repeat, 12, 4, 2, 2, 5) },
        } },
        { "pitch climb", "fills", 1, 50, 100, {
            { block(Repeat, 14, 2, 3, 0, 12) },
            { block(Repeat, 12, 4, 3, 0, 12) },
            { block(Repeat, 8, 8, 2, 1, 12, 35), block(Verb, 15, 1, 62, 65, 50) },
            { block(Echo, 15, 1, 1, 50, 65, 70), block(Repeat, 12, 4, 2, 2, -12) },
        } },
        { "reverse in", "fills", 1, 50, 100, {
            { block(Reverse, 14, 2) },
            { block(Verb, 12, 2, 72, 60, 60), block(Reverse, 14, 2) },
            { block(Reverse, 6, 2), block(Echo, 12, 1, 2, 40, 60, 65), block(Reverse, 14, 2) },
            { block(Verb, 8, 8, 70, 55, 45), block(Reverse, 8, 8) },
        } },
        { "the gap", "fills", 1, 50, 100, {
            { block(Echo, 12, 1, 3, 45, 60, 85), block(Gate, 13, 3, 2, 0, 0) },
            { block(Verb, 12, 1, 68, 65, 85), block(Gate, 13, 3, 2, 0, 0) },
            { block(Repeat, 8, 4, 2), block(Echo, 11, 1, 1, 60, 60), block(Gate, 12, 4, 2, 0, 0) },
            { block(Repeat, 8, 2, 2), block(Repeat, 10, 2), block(Repeat, 12, 2, 4), block(Verb, 13, 1, 72, 60, 62), block(Gate, 14, 2, 2, 0, 0) },
        } },
        { "spin back", "fills", 1, 50, 100, {
            { block(Reverse, 12, 4, 0, 0, 12) },
            { block(Verb, 14, 2, 68, 60, 60), block(Reverse, 8, 8, 0, 0, 7) },
            { block(Stop, 8, 4), block(Reverse, 12, 4, 0, 0, 12) },
            { block(Reverse, 8, 4, 0, 0, 12), block(Echo, 11, 1, 2, 55, 60, 85), block(Gate, 12, 4, 2, 0, 0) },
        } },

        { "dub chamber", "throws", 1, 50, 100, {
            { block(Echo, 4, 1, 3, 66, 42, 90), block(Echo, 10, 1, 3, 66, 42, 90) },
            { block(Echo, 6, 1, 5, 58, 40, 78), block(Verb, 12, 1, 72, 45, 62) },
            { block(Echo, 2, 1, 3, 70, 45, 90), block(Filter, 8, 8, 88, 48, 25), block(Echo, 10, 1, 3, 70, 45, 90), block(Reverse, 14, 2) },
            { block(Echo, 0, 4, 3, 82, 42, 100), block(Gate, 4, 12, 2, 0, 0) },
        } },
        { "last word", "throws", 1, 50, 100, {
            { block(Echo, 14, 2, 4, 42, 48) },
            { block(Echo, 12, 1, 2, 50, 50, 75), block(Echo, 15, 1, 2, 50, 50, 85) },
            { block(Verb, 14, 2, 78, 60, 75) },
            { block(Echo, 12, 4, 4, 62, 45, 85), block(Verb, 12, 4, 72, 50, 55), block(Gate, 15, 1, 2, 0, 0) },
        } },
        { "snare to space", "throws", 1, 50, 100, {
            { block(Verb, 12, 1, 74, 62, 78) },
            { block(Verb, 4, 1, 52, 62, 60), block(Verb, 12, 1, 80, 62, 80) },
            { block(Echo, 4, 1, 3, 50, 60, 75), block(Verb, 4, 1, 62, 60, 60), block(Verb, 12, 1, 84, 65, 85) },
            { block(Verb, 12, 1, 90, 62, 95), block(Gate, 13, 3, 2, 0, 0) },
        } },
        { "frozen", "throws", 1, 50, 100, {
            { block(Verb, 8, 8, 100, 65, 45) },
            { block(Verb, 4, 4, 100, 65, 50), block(Verb, 12, 4, 100, 65, 50) },
            { block(Verb, 8, 8, 100, 65, 62), block(Gate, 9, 7, 2, 0, 0) },
            { block(Gate, 2, 14, 2, 0, 0), block(Mod, 0, 16, 2, 50, 80, 0), block(Verb, 0, 16, 100, 60, 50) },
        } },
        { "ping pong", "throws", 1, 50, 100, {
            { block(Echo, 6, 1, 1, 65, 75), block(Echo, 14, 1, 1, 65, 75) },
            { block(Echo, 4, 1, 0, 80, 70, 70), block(Echo, 11, 1, 1, 70) },
            { block(Echo, 2, 1, 1, 60, 75, 75), block(Echo, 7, 1, 2, 55, 70, 75), block(Echo, 12, 1, 3, 60, 60, 85) },
            { block(Echo, 8, 2, 2, 55, 65, 62), block(Repeat, 12, 2), block(Echo, 13, 1, 1, 72, 65, 75), block(Gate, 14, 2, 2, 0, 0) },
        } },

        { "half time", "slowed", 1, 50, 100, {
            { block(Half, 0, 16, 0) },
            { block(Half, 0, 16, 1) },
            { block(Half, 0, 8, 1), block(Repeat, 14, 2, 3, 1) },
            { block(Half, 0, 12, 1), block(Repeat, 12, 4, 2, 2) },
        } },
        { "octave drop", "slowed", 1, 50, 100, {
            { block(Half, 8, 4) },
            { block(Half, 8, 8, 1) },
            { block(Half, 4, 4), block(Half, 12, 4) },
            { block(Half, 8, 8, 1, 0), block(Verb, 12, 4, 72, 45, 55) },
        } },
        { "syrup", "slowed", 1, 50, 100, {
            { block(Half, 0, 16, 0, 4), block(Filter, 0, 16, 82, 82, 10) },
            { block(Half, 0, 8, 1, 4), block(Filter, 0, 16, 82, 82, 10), block(Half, 8, 8, 1, 3) },
            { block(Repeat, 0, 4, 1), block(Half, 0, 12, 1, 4), block(Filter, 0, 16, 82, 82, 10), block(Mod, 0, 16, 2, 50, 78, 0), block(Stop, 12, 4) },
            { block(Half, 0, 8, 1, 3), block(Filter, 0, 16, 82, 60, 10), block(Stop, 8, 8, 3, 100, 20) },
        } },
        { "tape stop", "slowed", 1, 50, 100, {
            { block(Stop, 12, 4) },
            { block(Stop, 8, 8) },
            { block(Stop, 6, 2), block(Stop, 14, 2) },
            { block(Verb, 8, 1, 78, 55, 80), block(Stop, 8, 8, 2, 100, 25) },
        } },
        { "stop and go", "slowed", 1, 50, 100, {
            { block(Stop, 12, 4), block(Stop, 0, 2, 3, 100, 0, 1) },
            { block(Stop, 4, 4), block(Stop, 8, 2, 3, 100, 0, 1) },
            { block(Stop, 2, 2), block(Stop, 6, 2), block(Stop, 10, 2), block(Stop, 14, 2) },
            { block(Stop, 0, 8, 3, 70, 0, 2), block(Stop, 8, 8, 3, 100, 0, 2) },
        } },
        { "warped record", "slowed", 1, 50, 100, {
            { block(Stop, 0, 8, 3, 10, 0, 2), block(Filter, 0, 16, 84, 84, 8), block(Mod, 0, 16, 2, 45, 74, 0), block(Stop, 8, 8, 3, 14, 0, 2) },
            { block(Stop, 0, 4, 3, 12, 0, 2), block(Crush, 0, 16, 10, 11, 25), block(Filter, 0, 16, 84, 84, 8), block(Mod, 0, 16, 2, 55, 78, 0),
              block(Stop, 6, 6, 3, 20, 0, 2) },
            { block(Stop, 0, 4, 3, 14, 0, 2), block(Stop, 4, 4, 3, 24, 0, 2), block(Filter, 0, 16, 80, 80, 8), block(Mod, 0, 16, 3, 60, 80, 0),
              block(Stop, 8, 4, 3, 14, 0, 2), block(Stop, 12, 4, 3, 40, 0, 2) },
            { block(Stop, 0, 8, 3, 14, 0, 2), block(Filter, 0, 16, 84, 60, 8), block(Mod, 0, 16, 2, 55, 78, 0), block(Stop, 8, 8, 3, 100, 20) },
        } },

        { "four to the floor", "pumps", 1, 50, 100, {
            { block(Duck, 0, 16, 1, 78, 62) },
            { block(Duck, 0, 16, 1, 100, 85) },
            { block(Duck, 0, 12, 1, 90, 75), block(Duck, 12, 4, 2, 90, 80) },
            { block(Duck, 0, 12, 1, 90, 75), block(Filter, 8, 8, 3, 48, 25, 2), block(Repeat, 12, 4, 2, 1), block(Duck, 12, 4, 3, 75, 80) },
        } },
        { "three three two", "pumps", 1, 50, 100, {
            { block(Duck, 0, 3, 0, 92, 34), block(Duck, 3, 3, 0, 92, 34), block(Duck, 6, 2, 0, 92, 23), block(Duck, 8, 3, 0, 92, 34), block(Duck, 11, 3, 0, 92, 34),
              block(Duck, 14, 2, 0, 92, 23) },
            { block(Gate, 1, 2, 2, 0, 0), block(Gate, 4, 2, 2, 0, 0), block(Gate, 7, 1, 2, 0, 0), block(Gate, 9, 2, 2, 0, 0), block(Gate, 12, 2, 2, 0, 0),
              block(Gate, 15, 1, 2, 0, 0) },
            { block(Gate, 1, 2, 2, 0, 0), block(Gate, 4, 2, 2, 0, 0), block(Echo, 6, 1, 3, 50, 60, 70), block(Gate, 7, 1, 2, 0, 0), block(Gate, 9, 2, 2, 0, 0),
              block(Gate, 12, 2, 2, 0, 0), block(Echo, 14, 1, 3, 50, 60, 70), block(Gate, 15, 1, 2, 0, 0) },
            { block(Gate, 0, 3), block(Gate, 3, 3), block(Gate, 6, 2, 2), block(Gate, 8, 3), block(Gate, 11, 3), block(Gate, 14, 2, 4) },
        } },
        { "trance gate", "pumps", 1, 50, 100, {
            { block(Gate, 0, 2, 2, 0, 70, 15), block(Gate, 2, 1, 2, 0, 0), block(Gate, 3, 3, 2, 0, 70, 15), block(Gate, 6, 1, 2, 0, 0), block(Gate, 7, 3, 2, 0, 70, 15),
              block(Gate, 10, 1, 2, 0, 0), block(Gate, 11, 3, 2, 0, 70, 15), block(Gate, 14, 1, 2, 0, 0), block(Gate, 15, 1, 2, 0, 70, 15) },
            { block(Gate, 0, 6, 2, 0, 70, 15), block(Gate, 6, 1, 2, 0, 0), block(Gate, 7, 7, 2, 0, 70, 15), block(Echo, 12, 1, 3, 45, 60, 55),
              block(Gate, 14, 1, 2, 0, 0), block(Gate, 15, 1, 2, 0, 70, 15) },
            { block(Gate, 0, 1, 2, 0, 70, 15), block(Gate, 1, 1, 2, 0, 0), block(Gate, 2, 2, 2, 0, 70, 15), block(Gate, 4, 1, 2, 0, 0), block(Gate, 5, 2, 2, 0, 70, 15),
              block(Gate, 7, 1, 2, 0, 0), block(Gate, 8, 1, 2, 0, 70, 15), block(Gate, 9, 1, 2, 0, 0), block(Gate, 10, 2, 2, 0, 70, 15),
              block(Echo, 11, 1, 3, 45, 60, 60), block(Gate, 12, 1, 2, 0, 0), block(Gate, 13, 2, 2, 0, 70, 15), block(Gate, 15, 1, 2, 0, 0) },
            { block(Gate, 0, 8, 2, 0, 60, 15), block(Filter, 0, 16, 62, 95), block(Gate, 8, 4, 3, 0, 60), block(Gate, 12, 4, 3, 1, 55) },
        } },
        { "offbeat", "pumps", 1, 50, 100, {
            { block(Gate, 0, 2, 2, 0, 0), block(Gate, 3, 3, 2, 0, 0), block(Gate, 7, 3, 2, 0, 0), block(Gate, 11, 3, 2, 0, 0), block(Gate, 15, 1, 2, 0, 0) },
            { block(Gate, 0, 2, 2, 0, 0), block(Gate, 4, 2, 2, 0, 0), block(Gate, 8, 2, 2, 0, 0), block(Gate, 12, 2, 2, 0, 0) },
            { block(Gate, 0, 2, 2, 0, 0), block(Gate, 3, 3, 2, 0, 0), block(Echo, 6, 1, 3, 55, 55, 75), block(Gate, 7, 3, 2, 0, 0), block(Gate, 11, 3, 2, 0, 0),
              block(Echo, 14, 1, 3, 55, 55, 75), block(Gate, 15, 1, 2, 0, 0) },
            { block(Gate, 0, 2, 2, 0, 0), block(Gate, 3, 3, 2, 0, 0), block(Gate, 6, 2), block(Gate, 8, 2, 2, 0, 0), block(Gate, 10, 6, 3, 1) },
        } },
        { "chopper", "pumps", 1, 50, 100, {
            { block(Gate, 8, 8, 2) },
            { block(Gate, 4, 4, 2), block(Gate, 12, 4) },
            { block(Gate, 0, 8, 2), block(Gate, 8, 4), block(Gate, 12, 4, 3, 1) },
            { block(Gate, 0, 16, 1, 2), block(Filter, 8, 8, 5, 50, 30, 2), block(Verb, 15, 1, 70, 60, 75) },
        } },

        { "french touch", "movement", 0, 50, 100, {
            { block(Duck, 0, 16, 1, 45, 58), block(Phaser, 0, 16, 1, 65, 50, 60), block(Filter, 0, 16, 54, 92, 30) },
            { block(Duck, 0, 16, 1, 45, 58), block(Phaser, 0, 16, 1, 65, 50, 60), block(Filter, 0, 16, 92, 54, 30) },
            { block(Duck, 0, 16, 1, 55, 60), block(Phaser, 0, 16, 2, 75, 55, 70) },
            { block(Duck, 0, 12, 1, 45, 58), block(Phaser, 0, 16, 1, 65, 50, 60), block(Filter, 0, 12, 56, 94, 32), block(Repeat, 12, 4, 1, 1),
              block(Filter, 12, 4, 5, 50, 20, 2) },
        } },
        { "open up", "movement", 0, 50, 100, {
            { block(Filter, 0, 16, 32, 92, 30) },
            { block(Filter, 0, 16, 92, 32, 30) },
            { block(Filter, 0, 8, 38, 90, 40), block(Filter, 8, 8, 90, 38, 40) },
            { block(Filter, 0, 16, 5, 56, 25, 2), block(Verb, 15, 1, 72) },
        } },
        { "phase drift", "movement", 1, 50, 100, {
            { block(Phaser, 0, 16, 0, 75) },
            { block(Phaser, 0, 16, 1, 85, 45, 78) },
            { block(Phaser, 0, 8, 2, 75, 52, 60), block(Phaser, 8, 8, 4, 70, 58, 70) },
            { block(Phaser, 0, 16, 5, 65, 60, 70), block(Echo, 12, 1, 3, 50, 60, 70) },
        } },
        { "jet wash", "movement", 1, 50, 100, {
            { block(Mod, 0, 16, 0, 100, 30, 70) },
            { block(Mod, 0, 16, 1, 100, 26, -75) },
            { block(Mod, 0, 8, 2, 90, 30, 60), block(Mod, 8, 8, 4, 80, 24, -70) },
            { block(Mod, 0, 16, 2, 100, 28, 85), block(Filter, 8, 8, 5, 58, 30, 2), block(Verb, 15, 1, 72, 60, 75) },
        } },
        { "wide and slow", "movement", 1, 50, 100, {
            { block(Mod, 0, 16, 2, 55, 82, 0) },
            { block(Mod, 0, 16, 3, 50, 78, 20), block(Verb, 0, 16, 58, 50, 28) },
            { block(Duck, 0, 16, 1, 50, 55), block(Mod, 0, 16, 2, 65, 86, 25), block(Echo, 14, 1, 3, 50, 55, 70) },
            { block(Mod, 0, 16, 2, 60, 84, 10), block(Verb, 8, 8, 78, 55, 50), block(Filter, 8, 8, 90, 45, 20) },
        } },
        { "plucked", "movement", 1, 50, 100, {
            { block(Filter, 0, 3, 82, 32, 55), block(Filter, 3, 3, 82, 32, 55), block(Filter, 6, 2, 82, 32, 55), block(Filter, 8, 3, 82, 32, 55),
              block(Filter, 11, 3, 82, 32, 55), block(Filter, 14, 2, 82, 32, 55) },
            { block(Filter, 0, 2, 78, 30, 55), block(Filter, 2, 2, 78, 30, 55), block(Filter, 4, 2, 78, 30, 55), block(Filter, 6, 2, 92, 30, 55),
              block(Filter, 8, 2, 78, 30, 55), block(Filter, 10, 2, 78, 30, 55), block(Filter, 12, 2, 78, 30, 55), block(Filter, 14, 2, 92, 30, 55) },
            { block(Filter, 0, 3, 70, 34, 58), block(Filter, 3, 3, 74, 34, 58), block(Filter, 6, 2, 78, 34, 58), block(Filter, 8, 3, 82, 34, 58),
              block(Filter, 11, 3, 86, 34, 58), block(Filter, 14, 2, 90, 34, 58), block(Echo, 11, 1, 3, 55, 60, 60) },
            { block(Filter, 0, 1, 55, 28, 50), block(Filter, 1, 1, 58, 29, 50), block(Filter, 2, 1, 60, 30, 50), block(Filter, 3, 1, 63, 31, 50),
              block(Filter, 4, 1, 65, 32, 50), block(Filter, 5, 1, 68, 33, 50), block(Filter, 6, 1, 71, 34, 50), block(Filter, 7, 1, 73, 35, 50),
              block(Filter, 8, 1, 76, 36, 50), block(Filter, 9, 1, 78, 37, 50), block(Filter, 10, 1, 81, 38, 50), block(Filter, 11, 1, 84, 39, 50),
              block(Filter, 12, 1, 86, 40, 50), block(Filter, 13, 1, 89, 41, 50), block(Filter, 14, 1, 91, 42, 50), block(Filter, 15, 1, 94, 43, 50) },
        } },

        { "eight bar build", "builds", 0, 50, 100, {
            { block(Repeat, 0, 16, 0), block(Filter, 0, 16, 0, 12, 10, 2) },
            { block(Repeat, 0, 16, 1), block(Filter, 0, 16, 12, 22, 15, 2) },
            { block(Repeat, 0, 16, 2), block(Filter, 0, 16, 22, 33, 25, 2), block(Verb, 8, 8, 55, 65, 30) },
            { block(Repeat, 0, 14, 3, 1, 7), block(Filter, 0, 14, 33, 50, 15, 2), block(Verb, 10, 4, 66, 65, 22), block(Gate, 14, 2, 2, 0, 0) },
        } },
        { "one bar rush", "builds", 1, 50, 100, {
            { block(Filter, 0, 16, 0, 50, 20, 2), block(Repeat, 8, 4, 2), block(Repeat, 12, 4) },
            { block(Repeat, 0, 8, 1), block(Filter, 0, 16, 0, 54, 22, 2), block(Repeat, 8, 4, 2), block(Repeat, 12, 4, 3, 1) },
            { block(Repeat, 0, 16, 1, 2, 12), block(Filter, 0, 16, 0, 58, 25, 2) },
            { block(Repeat, 0, 8, 1), block(Filter, 0, 14, 0, 50, 20, 2), block(Repeat, 8, 4, 2, 0, 5), block(Repeat, 12, 2, 3, 1, 12), block(Verb, 13, 1, 72, 65, 42),
              block(Gate, 14, 2, 2, 0, 0) },
        } },
        { "trapdoor", "builds", 1, 50, 100, {
            { block(Repeat, 12, 2), block(Verb, 13, 1, 65, 60, 75), block(Gate, 14, 2, 2, 0, 0) },
            { block(Repeat, 8, 4, 2), block(Filter, 8, 6, 5, 46, 20, 2), block(Repeat, 12, 2), block(Verb, 13, 1, 68, 60, 45), block(Gate, 14, 2, 2, 0, 0) },
            { block(Repeat, 8, 4, 1, 2), block(Filter, 8, 4, 5, 46, 20, 2), block(Echo, 11, 1, 2, 50, 60, 85), block(Gate, 12, 4, 2, 0, 0) },
            { block(Gate, 8, 4), block(Stop, 8, 4), block(Verb, 8, 1, 75, 60, 85), block(Gate, 12, 4, 2, 0, 0) },
        } },
        { "siren", "builds", 1, 50, 100, {
            { block(Ring, 8, 8, 57, 81, 35) },
            { block(Repeat, 8, 8, 2), block(Ring, 8, 8, 57, 93, 45) },
            { block(Repeat, 8, 8, 2, 1), block(Filter, 0, 16, 0, 30, 20, 2), block(Ring, 0, 16, 45, 93, 40) },
            { block(Repeat, 0, 14, 2, 1), block(Filter, 0, 14, 5, 36, 25, 2), block(Ring, 0, 14, 45, 100, 50), block(Echo, 13, 1, 2, 55, 65, 85),
              block(Gate, 14, 2, 2, 0, 0) },
        } },
        { "wash out", "builds", 1, 50, 100, {
            { block(Filter, 8, 8, 5, 52, 15, 2), block(Verb, 8, 8, 70, 60, 55) },
            { block(Filter, 0, 16, 0, 50, 15, 2), block(Verb, 4, 12, 74, 60, 45) },
            { block(Filter, 0, 16, 5, 54, 20, 2), block(Mod, 0, 16, 1, 90, 30, 60), block(Verb, 0, 16, 72, 60, 30) },
            { block(Repeat, 8, 6, 2, 1), block(Filter, 0, 14, 10, 54, 22, 2), block(Verb, 0, 14, 78, 62, 42), block(Gate, 14, 2, 2, 0, 0) },
        } },

        { "cut up", "wrecked", 1, 50, 100, {
            { block(Repeat, 2, 1, 4), block(Repeat, 5, 1), block(Repeat, 9, 1, 4, 0, 7), block(Repeat, 13, 3, 3, 1) },
            { block(Repeat, 1, 1, 4), block(Reverse, 3, 1), block(Repeat, 6, 2, 4, -1), block(Repeat, 10, 2, 3, 1, -12), block(Reverse, 14, 2, 3) },
            { block(Repeat, 2, 2, 4, 0, 12), block(Repeat, 5, 1, 4, 0, -12), block(Half, 8, 2, 3), block(Repeat, 10, 1, 4), block(Reverse, 11, 1),
              block(Crush, 12, 1, 65, 6, 25), block(Repeat, 13, 3, 4, -2, 5) },
            { block(Repeat, 4, 4, 2, 2, 7, 25), block(Repeat, 8, 4, 4, -2, -5, 25), block(Repeat, 12, 4, 2, 2, 12, 25), block(Echo, 15, 1, 0, 78, 70, 45) },
        } },
        { "modem", "wrecked", 1, 50, 100, {
            { block(Repeat, 2, 2, 4), block(Crush, 2, 2, 72, 5), block(Repeat, 10, 2, 4, 0, 12), block(Crush, 10, 2, 76, 5), block(Repeat, 14, 2, 4, 0, -12),
              block(Crush, 14, 2, 70, 5) },
            { block(Crush, 0, 16, 66, 6), block(Repeat, 3, 1, 4, 0, 12), block(Repeat, 7, 1, 4, 0, -5), block(Repeat, 13, 3, 4, 0, 7) },
            { block(Crush, 0, 16, 74, 5, 25), block(Repeat, 2, 2, 4, 0, 12), block(Gate, 4, 4, 4), block(Ring, 8, 4, 81, 93, 60), block(Repeat, 10, 2, 4, 0, -12),
              block(Repeat, 13, 3, 4, 0, 7) },
            { block(Crush, 0, 16, 50, 6, 25), block(Repeat, 8, 8, 4, 0, 12), block(Ring, 8, 8, 69, 100, 60), block(Filter, 8, 8, 40, 85, 55, 1) },
        } },
        { "robot", "wrecked", 1, 50, 100, {
            { block(Ring, 0, 16, 31, 31, 100) },
            { block(Ring, 0, 4, 33, 33, 100), block(Ring, 4, 4, 33, 33, 100), block(Ring, 8, 4, 36, 36, 100), block(Ring, 12, 4, 29, 29, 100) },
            { block(Crush, 0, 16, 30), block(Ring, 0, 12, 31, 31, 100), block(Echo, 11, 1, 1, 60, 60, 60), block(Repeat, 12, 4), block(Ring, 12, 4, 31, 55, 100) },
            { block(Ring, 0, 8, 31, 31, 100), block(Stop, 8, 8), block(Ring, 8, 8, 31, 12, 100) },
        } },
        { "bell tower", "wrecked", 1, 50, 100, {
            { block(Ring, 2, 1, 81, 81, 75), block(Ring, 7, 1, 88, 88, 75), block(Echo, 7, 1, 3, 55, 65, 65), block(Ring, 10, 1, 76, 76, 75),
              block(Ring, 14, 2, 93, 93, 75), block(Verb, 14, 2, 65, 65, 45) },
            { block(Ring, 0, 2, 69, 69, 70), block(Ring, 4, 1, 81, 81), block(Verb, 4, 1, 72, 65, 60), block(Ring, 8, 2, 72, 72, 70), block(Ring, 12, 1, 88, 88),
              block(Echo, 12, 1, 3, 60, 65, 70) },
            { block(Ring, 0, 16, 81, 81, 40), block(Repeat, 6, 2), block(Repeat, 14, 2, 4, 0, 12), block(Echo, 14, 2, 1, 65, 70, 65) },
            { block(Repeat, 8, 8, 2, 1, 0, 30), block(Ring, 8, 8, 93, 57, 65), block(Verb, 12, 4, 74, 62, 40) },
        } },
        { "broken radio", "wrecked", 1, 50, 100, {
            { block(Crush, 0, 16, 28, 9, 30), block(Filter, 0, 16, 52, 52, 0, 1), block(Stop, 5, 2, 3, 30, 0, 2), block(Gate, 11, 1, 2, 0, 0) },
            { block(Crush, 0, 16, 28, 9, 30), block(Filter, 0, 16, 52, 52, 0, 1), block(Gate, 3, 1, 2, 0, 0), block(Repeat, 6, 2, 4), block(Gate, 10, 1, 2, 0, 0),
              block(Stop, 12, 4, 3, 45, 0, 2) },
            { block(Crush, 0, 16, 40, 7, 35), block(Filter, 0, 8, 46, 62, 15, 1), block(Gate, 4, 1, 2, 0, 0), block(Ring, 6, 2, 81, 57, 70),
              block(Filter, 8, 8, 62, 42, 15, 1), block(Gate, 12, 2, 4), block(Gate, 15, 1, 2, 0, 0) },
            { block(Crush, 0, 12, 28, 9, 30), block(Filter, 0, 16, 52, 74, 5, 1), block(Stop, 8, 4), block(Gate, 12, 3, 2, 0, 0) },
        } },
        { "landfill", "wrecked", 1, 50, 100, {
            { block(Crush, 0, 4, 42, 6, 35), block(Repeat, 3, 1, 4), block(Crush, 6, 2, 72, 4, 40), block(Reverse, 11, 1), block(Crush, 12, 4, 60, 5, 45) },
            { block(Crush, 0, 16, 50, 5, 40), block(Half, 8, 4, 3), block(Repeat, 14, 2, 4, -1) },
            { block(Crush, 0, 8, 55, 5, 50), block(Repeat, 2, 1, 4, 0, -12), block(Stop, 6, 2), block(Crush, 8, 8, 72, 4, 50), block(Gate, 8, 4, 4, 0, 60),
              block(Repeat, 12, 4, 2, 2, -7), block(Ring, 12, 4, 57, 45, 50) },
            { block(Crush, 0, 16, 62, 4, 60), block(Half, 4, 4, 2, 0), block(Stop, 8, 8), block(Verb, 8, 1, 76, 50, 75) },
        } },

        { "empty", "start", 1, 50, 100, {
            { },
        } },
    };
    return all;
}
inline Bank bankOf(const Preset& preset)
{
    Bank bank {};
    for (std::size_t p = 0; p < preset.patterns.size() && p < bank.size(); ++p)
        for (const auto& b : preset.patterns[p]) bank[p].push(b);
    return bank;
}

// A new pattern, by the rules people play by: time bends late in the bar and never on the one, a throw lands on a hit, tone
// and level move on whole beats. Two that bend time never share a step. on: the lanes it may use; rand: 0 to 1.
template <class Rand> Pattern roll(unsigned on, Rand&& rand)
{
    using List = std::initializer_list<int>;
    const auto pick = [&](List a) { return a.begin()[static_cast<std::size_t>(std::floor(rand() * static_cast<double>(a.size())))]; };
    const auto odds = [&](double p) { return rand() < p; };
    int lanesOn = 0;
    for (int l = 0; l < numLanes; ++l) lanesOn += static_cast<int>(on >> l & 1);
    for (int go = 0;; ++go)
    {
        Pattern out;
        const auto add = [&](List a) {
            const int* v = a.begin();
            if ((on >> v[0] & 1) == 0) return;
            auto b = block(v[0], v[1], v[2]);
            for (std::size_t i = 3; i < a.size(); ++i) b.v[i - 3] = static_cast<std::int8_t>(v[i]);
            out.push(b);
        };
        const auto one = [&](std::initializer_list<List> a) { add(a.begin()[static_cast<std::size_t>(std::floor(rand() * static_cast<double>(a.size())))]); };
        {
            const int bend = pick({ 0, 5, 7, 12, -12 }), size = pick({ 3, 4 });
            one({ { Repeat, 12, 4, 2, 2 }, { Repeat, 12, 4, 1, 2 }, { Repeat, 12, 4, 2, 1, bend }, { Repeat, 14, 2, size }, { Repeat, 14, 2, 3, 1 }, { Stop, 12, 4, 3 }, { Stop, 14, 2, 3 }, { Reverse, 14, 2, 0 }, { Reverse, 12, 4, 2 } });
        }
        if (odds(0.75))
        {
            const int bend = pick({ 0, 7, 12 });
            one({ { Repeat, 6, 2, 3 }, { Repeat, 6, 2, 4 }, { Repeat, 7, 1, 4 }, { Reverse, 6, 2, 0 }, { Half, 8, 4, 2 }, { Reverse, 10, 2, 0 }, { Repeat, 10, 2, 3 }, { Repeat, 10, 1, 4, 0, bend }, { Stop, 6, 2, 3 } });
        }
        if (odds(0.35)) one({ { Repeat, 3, 1, 4 }, { Repeat, 2, 1, 3 }, { Reverse, 2, 2, 0 }, { Repeat, 3, 1, 3, 0, 12 } });
        if (odds(0.45)) one({ { Filter, 0, 8, 34, 89 }, { Filter, 0, 16, 25, 92 }, { Filter, 8, 8, 88, 45 }, { Filter, 12, 4, 10, 65, 35, 2 }, { Filter, 4, 4, 55, 75, 60, 1 } });
        if (odds(0.35)) add({ Crush, pick({ 4, 12, 8, 10 }), pick({ 1, 1, 2 }), pick({ 50, 60, 75 }), pick({ 4, 6, 8 }) });
        if (odds(0.25)) one({ { Ring, 10, 2, 81, 81, 60 }, { Ring, 8, 4, 57, 81, 40 }, { Ring, 6, 1, 88, 88, 70 }, { Ring, 12, 4, 69, 45, 50 } });
        if (odds(0.3)) one({ { Phaser, 0, 16, 2, 75, 52, 60 }, { Phaser, 8, 8, 4, 70, 55, 70 }, { Phaser, 0, 16, 1, 80, 48, 70 } });
        else if (odds(0.3)) one({ { Mod, 0, 16, 2, 60, 82, 0 }, { Mod, 0, 16, 1, 100, 28, 70 }, { Mod, 8, 8, 3, 90, 30, -65 } });
        if (odds(0.55)) add({ Echo, pick({ 4, 7, 11, 12 }), 1, pick({ 2, 3, 3, 4 }), pick({ 45, 55, 70 }) });
        if (odds(0.4)) add({ Verb, pick({ 4, 12, 12 }), pick({ 1, 2 }), pick({ 40, 55, 75 }) });
        if (odds(0.35)) add({ Gate, pick({ 4, 8 }), 4, pick({ 2, 3, 3 }), pick({ 0, 0, 1 }) });
        if (odds(0.3)) add({ Duck, pick({ 0, 8 }), 8, 1, pick({ 70, 90 }) });
        if (out.count >= std::min(4, lanesOn) || go > 40) return out;
    }
}
} // namespace mince
