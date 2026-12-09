#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// arsonist's editor from the outside: its size, and a way to hold the picture still (the tests and the parity shots
// against the site, which has the same hold).
namespace arsonist
{
inline constexpr int editorWidth = 1120, editorHeight = 854, cabinHeight = 742; // design pixels, at 100 %

// What the cabin is drawn from: drive and tone 0..1, the output in dB, the input's breathing and flare-ups 0..1, and
// the running time in seconds.
struct Picture
{
    double drive = 0.25, tone = 0.5, outputDb = 0, env = 0, hit = 0, seconds = 0;
};
// Hold the editor's picture at one state (the dials go on showing the parameters); nullptr lets it run again.
void holdPicture(juce::AudioProcessorEditor&, const Picture*);
} // namespace arsonist
