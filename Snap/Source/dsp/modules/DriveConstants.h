#pragma once
#include <array>

namespace snap::driveConstants
{
inline constexpr std::array<std::array<const char*, 2>, 6> flavorLabels {{
    { "thick", "bite" }, { "squeeze", "spark" }, { "dark", "open" },
    { "warm", "edge" }, { "alias", "grain" }, { "bell", "bend" }
}};

// 23-tap equiripple linear-phase halfband FIR (6 non-zero odd pairs, passband flat to 0.38 fs, >46 dB stopband).
// Upsample + downsample latency is exactly 11 samples at 1x, absorbed inside TargetFocusMix's lookahead budget.
inline constexpr std::array<float, 6> halfbandTaps {
    0.3156867641f, -0.0946483811f, 0.0456059213f, -0.0229423132f, 0.0106137156f, -0.0043157067f
};
inline constexpr int oversampleLatency = 2 * static_cast<int>(halfbandTaps.size()) - 1;
inline constexpr double adaaEpsilon = 1.0e-5;

// Parallel antialiased upper-harmonic sheen path so full-range saturation preserves drum presence and air.
inline constexpr double sheenHz = 3000.0;
inline constexpr float sheenDrive = 3.5f, sheenBias = 0.18f;

struct CrunchVoice { float bass, treble, bias, inputDrive, outputDrive, sheen; };
inline constexpr CrunchVoice crunch[] { { 2.0f, 0.0f, 0.22f, 2.2f, 1.45f, 0.18f },
                                        { 0.20f, 1.5f, 0.10f, 2.7f, 1.25f, 0.38f } };
inline constexpr double crunchBassHz = 420;

struct PocketVoice { float compand, drive, bias; double rolloffHz; float sheen; };
inline constexpr PocketVoice pocket[] { { 3.0f, 4.0f, 0.13f, 11500, 0.45f }, { 1.15f, 3.1f, 0.07f, 19500, 0.88f } };
inline constexpr double pocketAttackMs = 0.65, pocketReleaseMs = 24;

struct ReelVoice { float emphasis, drive, memory, bump; double rolloffHz; float sheen; };
inline constexpr ReelVoice reel[] { { 0.45f, 2.8f, 0.38f, 2.6f, 12500, 0.45f }, { 0.8f, 2.1f, 0.26f, 1.8f, 19800, 0.90f } };
inline constexpr double reelEmphasisHz = 2700, reelMemoryHz = 1300, reelBumpLoHz = 52, reelBumpHiHz = 116;
inline constexpr float reelDeEmphasisRelax = 0.35f;

struct GlowVoice { float bias, drive, gridKnee, gridCompression; double rolloffHz; float sheen; };
inline constexpr GlowVoice glow[] { { 1.20f, 1.9f, 0.19f, 1.6f, 12000, 0.55f }, { 0.70f, 3.05f, 0.10f, 2.5f, 20000, 1.05f } };

struct CrumbleVoice { double rateHz; float levels; };
inline constexpr CrumbleVoice crumble[] { { 11000, 511 }, { 39000, 11 } };

inline constexpr double wobbleCarrierHz = 820, wobbleModHz = 4800, wobbleDelaySeconds = 0.00019, wobbleSwingSeconds = 0.00012;
inline constexpr float wobbleRingDepth = 0.52f, wobblePhaseDepth = 0.68f, wobbleCarrierDrive = 3.4f, wobbleDelayDrive = 2.6f, wobbleCeiling = 1.25f;

inline constexpr float driveScale = 2.5f; // every mode's drive at amount 100 %, over its voice table's value
inline constexpr double dcBlockHz = 14, levelMatchMs = 25;
inline constexpr float levelFloor = 0.0001f, minMakeup = 0.60f, maxMakeup = 2.4f;
} // namespace snap::driveConstants
