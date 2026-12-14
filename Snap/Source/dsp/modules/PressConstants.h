#pragma once
#include <array>

namespace snap::pressConstants
{
struct Mode
{
    double attackMs, releaseMs, slowAttackMs, slowReleaseMs;
    float slowShare, ratioStart, ratioEnd, upRatio, kneeDb;
    float downStartDb, downEndDb, upStartDb, upEndDb, makeupDb;
    float feedback, preDrive, evenDrive, bandMakeup, scHpfHz;
};

inline constexpr std::array<Mode, 6> modes {{
    // Attack and release, slow timings and share, ratios and knee, relative thresholds and makeup, feedback, colour, and sidechain HPF (Hz).
    { 30,  60, 0,   0,    0,    4,    4,  2.0f,  3,  9, -13, -19, -16, 3.5f, 0,    0,     0,   0,  90.0f }, // tight
    { 24, 110, 100, 380,  0.85f, 2.5f, 3,  2.0f,  6,  9, -14, -20, -18, 3.5f, 0,    0,     0,   0, 105.0f }, // glue
    { 0.3, 72, 0,   0,    0,    8,    16, 2.5f,  3, 10, -18, -19, -20, 4.5f, 0.72f, 0.55f, 0,   0, 110.0f }, // crush
    { 6,  220, 0,   0,    0,    1.5f, 6,  2.0f, 12, 12, -15, -21, -20, 4.0f, 0,    0,     1.8f, 0, 105.0f }, // silk
    { 10,  60, 45,  1700, 0.35f, 3,    3,  2.0f,  9,  9, -14, -20, -18, 3.0f, 0,    0,     2.4f, 0, 100.0f }, // lull
    { 4,  125, 0,   0,    0,    6,    12, 5.0f,  5,  9, -17, -21, -20, 4.5f, 0,    0,     0,   1,  90.0f }  // stack
}};

inline constexpr float attackOctaves = 3; // press_attack at -1 / +1: the mode's attack time x8 (slow) / x1/8 (fast)
inline constexpr std::array crossoverHz { 120.0f, 1000.0f, 6000.0f };
inline constexpr std::array stackMakeupDb { 0.75f, 0.25f, -0.25f, -0.75f };
inline constexpr double peakAttackMs = 0.0, peakReleaseMs = 12;
inline constexpr double referenceAttackMs = 500, referenceReleaseMs = 750;
inline constexpr float minLevel = 1.0e-6f, gateLowDb = -70, gateHighDb = -57;
inline constexpr float maxDownDb = 26, maxUpDb = 12, evenAsymmetry = 0.20f;
inline constexpr double evenDcBlockHz = 10; // removes the offset the even-harmonic term adds

// Program-dependent auto-makeup: perceptual K-weighted energy ratio around an analytical curve prior.
inline constexpr double autoWeightHpfHz = 45.0;     // low-end rolloff matching BS.1770 loudness weighting
inline constexpr double autoWeightShelfHz = 1500.0; // high-shelf corner (+4 dB presence weighting)
inline constexpr float autoWeightShelfGain = 0.58f; // +4.0 dB shelf boost above 1.5 kHz
inline constexpr double autoMeasureMs = 700.0;      // energy integration window (~half-bar)
inline constexpr double autoConfMs = 250.0;         // startup confidence blend from prior to measured residual
inline constexpr double autoTrimMs = 400.0;         // slow trim smoother (prevents per-hit pumping)
inline constexpr double autoAvgMs = 2000.0;         // slow power baseline for relative silence/tail gating
inline constexpr float autoAbsGate = 1.0e-7f;       // -70 dBFS absolute power gate
inline constexpr float autoRelGate = 0.01f;         // -20 dB relative gate (holds through tails & breaks)
inline constexpr float autoEnergyFloor = 1.0e-12f;  // minimum accumulated energy before computing ratio
inline constexpr float autoPriorNomDb = 2.0f;       // nominal crest above reference for instant curve prior
inline constexpr float autoPriorScale = 0.68f;      // conservative curve prior weight
inline constexpr float autoPriorPreDb = 1.5f;       // nominal pre-saturation loss at full drive
inline constexpr float autoPriorEvenDb = 0.5f;      // nominal even-harmonic loss at full drive
inline constexpr float autoMinTrimDb = -12.0f;      // lower clamp on measured residual trim
inline constexpr float autoMaxTrimDb = 18.0f;       // upper clamp on measured residual trim
inline constexpr float autoTrimRampSlope = 4.0f;    // smoothly ramps residual trim to 0 as downAmount -> 0
} // namespace snap::pressConstants
