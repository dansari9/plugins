#pragma once
#include <array>

namespace snap::pushConstants
{
inline constexpr std::array stageCounts { 1, 2, 4 };

// 23-tap linear-phase halfband FIR (6 unique symmetric even-index taps, center tap 0.5, stopband -53.7 dB).
// Round-trip 2x upsample + downsample latency is exact integer 2 * halfbandHalfTaps - 1 = 11 base-rate samples,
// absorbed inside the module's existing lookahead budget (144 normal / 12 low-latency) so total latency is unchanged.
inline constexpr int halfbandHalfTaps = 6;
inline constexpr int osLatency = 2 * halfbandHalfTaps - 1;
inline constexpr std::array<float, halfbandHalfTaps> halfbandTaps {
    -0.00265975f, 0.00824141f, -0.01990965f, 0.04251879f, -0.09219296f, 0.31400216f
};

// Pre/post emphasis tilt around 1.2 kHz and subtle dynamic low-mid de-mud band.
inline constexpr double tonePivotHz = 1200.0;
inline constexpr float toneOctaves = 1.0f;       // +/- 6 dB pre-emphasis into saturation
inline constexpr float postTiltRatio = 0.62f;    // partial post-de-emphasis leaves a musical residual tilt with amount
inline constexpr double demudLoHz = 220.0, demudHiHz = 620.0;
inline constexpr float demudPerStage = 0.085f;   // gentle low-mid clarity carve scaled by active bus-glue density

// Antialiased algebraic soft saturation + smooth C2 ceiling knee.
inline constexpr float driveMax = 0.92f;
inline constexpr float satDriveBoost = 0.04f;
inline constexpr float referenceFloor = 1.0e-4f; // anchor for near-silence; above it the stage is level-independent
inline constexpr float amountTaperKnee = 0.50f, amountToeKnee = 0.03f;
inline constexpr float stageBlendKnee = 0.07f;
inline constexpr float refCeilBase = 1.04f, refCeilDrop = 0.14f, refCeilWidth = 0.20f;
inline constexpr float ceilIdleKnee = 1.60f, ceilKnee = 0.85f, ceilMax = 1.05f;

// Program-dependent dual-release peak anchor and RMS bus-glue density detector.
inline constexpr double fastAttackMs = 0.04, fastReleaseMs = 26.0;
inline constexpr double slowAttackMs = 4.0, slowReleaseMs = 600.0;
inline constexpr double detAttackMs = 1.8, detFastReleaseMs = 10.0, detSlowReleaseMs = 45.0;
inline constexpr float detFastWeight = 0.75f, detPeakFloor = 0.75f;
inline constexpr float compRatio = 0.38f, compFloor = 0.17f, glueGateFloor = 2.0e-3f;
inline constexpr double glueAttackMs = 0.22, glueReleaseMs = 3.0;
inline constexpr double meterReleaseMs = 32.0;
} // namespace snap::pushConstants
