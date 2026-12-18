#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// arsonist's editor from the outside: its size, and a way to hold the picture still (the tests and the parity shots
// against the site, which has the same hold).
namespace arsonist
{
inline constexpr int editorWidth = 1120, editorHeight = 886, cabinHeight = 742; // design pixels, at 100 %

// What the cabin is drawn from: drive and tone 0..1, the output in dB, the input's breathing and flare-ups 0..1, the
// running time in seconds; then 0.2.0's feedback, fuel and mix 0..1, and how far the engine's feedback tone has come in
// (swell 0..1; below 0 there is none to follow and the chimney breathes on its own); then 0.3.0's input swing
// (level 0..1) for the curve window's riders; then 0.4.0's trash 0..1 and live engine telemetry (fbFreq, dropout,
// crackle, sag; below 0 means idle preview).
struct Picture
{
    double drive = 0.25, tone = 0.5, outputDb = 0, env = 0, hit = 0, seconds = 0;
    double feedback = 0, fuel = 0, mix = 1, swell = -1, level = 0;
    double trash = 0, fbFreq = -1, dropout = -1, crackle = -1, sag = -1;
};
// Hold the editor's picture at one state (the dials go on showing the parameters); nullptr lets it run again.
void holdPicture(juce::AudioProcessorEditor&, const Picture*);
} // namespace arsonist
