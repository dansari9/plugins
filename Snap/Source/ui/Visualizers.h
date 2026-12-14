#pragma once
#include "GridSheet.h"
#include "Style.h"

class SnapProcessor;

// Visualizers (feedback, not metering):
//   - UnifiedVisualizer: the calm first-screen Drum Resonance Field rendered directly into the family CellGrid.
//   - Visualizer: each module's focused detail visualizer (both as a Component for tests and via paintToGrid for the
//     1-click module detail drawer). Every one of a module's controls shapes its picture.
// Message thread only; reads the audio thread through atomics alone.
namespace snap::ui
{
struct Levels
{
    float in = 0, out = 0; // linear peaks since the previous tick
    float spaceWet = 0, driveIn = 0, driveAdded = 0, pushIn = 0, pushAdded = 0;
    bool flowing = false; // audio arrived since the previous tick
};

class UnifiedVisualizer
{
public:
    explicit UnifiedVisualizer(SnapProcessor&);
    ~UnifiedVisualizer();
    bool update(const Levels&); // returns true if visual state changed
    void paint(CellGrid&, int col0, int row0, int cols, int rows) const;

private:
    struct State;
    SnapProcessor& proc;
    std::unique_ptr<State> state;
};

class Visualizer : public juce::Component
{
public:
    Visualizer(SnapProcessor&, Module);
    ~Visualizer() override;
    bool update(const Levels&); // returns true if frame changed
    void paintToGrid(CellGrid&, int col0, int row0, juce::Colour moduleInk) const;
    bool dim = false; // the module is switched off or the plug-in bypassed: the picture settles and stays still
    int tab = 0;      // sub/hiss: 0 sub, 1 hiss (whose sensitivity and detect range are drawn)
    void paint(juce::Graphics&) override;

private:
    struct State;
    SnapProcessor& proc;
    Module module;
    std::unique_ptr<State> state;
};
} // namespace snap::ui
