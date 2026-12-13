// Direct line-by-line C++17 port of Option 7 ("Dusk Meadow Estate — ASCII-Riso Halftone Blend",
// /workspace/rust-viz/www/js/options/o7.js) and deriveEffects (/workspace/rust-viz/www/js/crumb-data.js).
// Plain C++, zero JUCE dependency: exact constants, seeds, palette, glyph ramps, timing, and param->decay mappings.
#pragma once
#include "Wagon.Data.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace rust::wagon
{

inline constexpr int designWidth = 1120;
inline constexpr int designHeight = 512;
inline constexpr int BW = 448;
inline constexpr int BH = 205;
inline constexpr int BCELLS = BW * BH;

inline constexpr int COLS = 176;
inline constexpr int ROWS = 44;
inline constexpr int CELLS = COLS * ROWS;
inline constexpr int DOT_STEPS = 12;

inline constexpr double PI = 3.14159265358979323846;
inline constexpr double OMEGA = (PI * 2.0) / 8.0; // Exact 8.0 s seamless loop base frequency

enum Material : std::uint8_t
{
    MAT_SKY = 0,
    MAT_PAINT = 1,
    MAT_CHROME = 2,
    MAT_TIRE = 3,
    MAT_RIM = 4,
    MAT_HUBCAP = 5,
    MAT_GRILLE = 6,
    MAT_HEADLIGHT = 7,
    MAT_TAILLIGHT = 8,
    MAT_TRIM = 9,
    MAT_INTERIOR = 10,
    MAT_ROOFRACK = 11,
    MAT_WELL = 12,
};

enum Panel : std::uint8_t
{
    PAN_NONE = 0,
    PAN_HOOD = 1,
    PAN_FENDER_F = 2,
    PAN_DOOR_F = 3,
    PAN_DOOR_R = 4,
    PAN_QUARTER_R = 5,
    PAN_ROOF = 6,
    PAN_PILLAR = 7,
    PAN_BUMPER = 8,
    PAN_WHEEL_F = 9,
    PAN_WHEEL_R = 10,
    PAN_LIGHT = 11,
    PAN_INTERIOR = 12,
};

// Indices into CHARS = " ·.:-'~=+*ox#%$@/|\\();,\"^_" (26 glyphs)
inline constexpr std::uint8_t CH_SPACE  = 0;
inline constexpr std::uint8_t CH_MIDDOT = 1;
inline constexpr std::uint8_t CH_DOT    = 2;
inline constexpr std::uint8_t CH_COLON  = 3;
inline constexpr std::uint8_t CH_DASH   = 4;
inline constexpr std::uint8_t CH_QUOTE  = 5;
inline constexpr std::uint8_t CH_TILDE  = 6;
inline constexpr std::uint8_t CH_EQ     = 7;
inline constexpr std::uint8_t CH_PLUS   = 8;
inline constexpr std::uint8_t CH_STAR   = 9;
inline constexpr std::uint8_t CH_O      = 10;
inline constexpr std::uint8_t CH_HASH   = 12;
inline constexpr std::uint8_t CH_PCT    = 13;
inline constexpr std::uint8_t CH_DOLLAR = 14;
inline constexpr std::uint8_t CH_AT     = 15;
inline constexpr std::uint8_t CH_SLASH  = 16;
inline constexpr std::uint8_t CH_PIPE   = 17;
inline constexpr std::uint8_t CH_BSLASH = 18;
inline constexpr std::uint8_t CH_LPAR   = 19;
inline constexpr std::uint8_t CH_RPAR   = 20;
inline constexpr std::uint8_t CH_SEMI   = 21;

inline constexpr std::uint8_t SKY_RAMP[11]    = { 0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 13 };
inline constexpr std::uint8_t SUN_RAMP[8]     = { 0, 8, 9, 10, 12, 13, 14, 15 };
inline constexpr std::uint8_t GROUND_RAMP[11] = { 0, 1, 2, 3, 4, 6, 7, 8, 11, 9, 13 };
inline constexpr std::uint8_t BODY_RAMP[15]   = { 0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
inline constexpr std::uint8_t CHROME_RAMP[11] = { 0, 1, 3, 4, 7, 8, 9, 12, 13, 14, 15 };
inline constexpr std::uint8_t GLASS_RAMP[11]  = { 0, 1, 2, 3, 4, 6, 7, 8, 9, 12, 13 };
inline constexpr std::uint8_t RUST_RAMP[11]   = { 0, 1, 3, 21, 8, 7, 11, 9, 12, 13, 15 };
inline constexpr std::uint8_t MOSS_RAMP[12]   = { 0, 1, 2, 3, 22, 21, 8, 9, 11, 12, 13, 15 };
inline constexpr std::uint8_t MIST_RAMP[4]    = { 0, 1, 2, 3 };

inline constexpr float BAYER4[16] = {
    0.5f / 16.0f,  8.5f / 16.0f,  2.5f / 16.0f, 10.5f / 16.0f,
   12.5f / 16.0f,  4.5f / 16.0f, 14.5f / 16.0f,  6.5f / 16.0f,
    3.5f / 16.0f, 11.5f / 16.0f,  1.5f / 16.0f,  9.5f / 16.0f,
   15.5f / 16.0f,  7.5f / 16.0f, 13.5f / 16.0f,  5.5f / 16.0f,
};

struct RawParams
{
    double preamp = 0.0;
    double bits = 12.0;
    double dither = 0.0;
    double rate = 26040.0;
    double jitter = 0.0;
    double approxOn = 1.0;
    double approxDev = 0.0;
    double imagesOn = 0.0;
    double imagesShift = 0.0;
    double fType = 0.0;
    double cutoff = 20000.0;
    double reso = 0.0;
    double mix = 100.0;
    double output = 0.0;
    double loss = 0.0;
    double speed = 100.0;
    double drop = 0.0;
    double fill = 0.0;
    double keep = 0.0;
    double ear = 0.0;
    double stereo = 0.0;
    double lowCut = 20.0;
    double highCut = 20000.0;
    double slope = 3.0;
};

struct Fx
{
    double mix = 1.0;
    double drive = 0.0, bits = 0.0, rate = 0.0, jitter = 0.0, dither = 0.0;
    double alias = 0.0, aliasSoft = 0.0, image = 0.0;
    double loss = 0.0, speed = 1.0, smear = 0.0, drop = 0.0;
    double lowCut = 0.0, highCut = 0.0, reso = 0.0;
    double outDb = 0.0, outNorm = 24.0 / 36.0, exposure = 1.0;
    int stereo = 0, ear = 0, fill = 0, keep = 0, slope = 3;
    double totalWear = 0.0;
};

namespace detail
{
inline double clamp(double x, double lo = 0.0, double hi = 1.0) { return x < lo ? lo : x > hi ? hi : x; }
inline int clampi(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
inline double mix(double a, double b, double t) { return a + (b - a) * t; }
inline double smoothstep(double a, double b, double x)
{
    const double u = clamp((x - a) / (b - a));
    return u * u * (3.0 - 2.0 * u);
}
inline int jsRound(double x) { return (int) std::floor(x + 0.5); }
inline std::uint8_t toByteTrunc(double v)
{
    if (!(v > 0.0)) return 0;
    if (v >= 255.0) return 255;
    return (std::uint8_t) (int) v;
}
inline std::uint8_t toByteRound(double v)
{
    const double r = std::floor(v + 0.5);
    if (!(r > 0.0)) return 0;
    if (r >= 255.0) return 255;
    return (std::uint8_t) (int) r;
}

inline double hash2(std::int32_t ix, std::int32_t iy)
{
    std::uint32_t n = (std::uint32_t) ix * 374761393u + (std::uint32_t) iy * 668265263u;
    n ^= (n >> 13);
    n *= 1274126177u;
    n ^= (n >> 16);
    return (double) n / 4294967296.0;
}
inline double hash3(std::int32_t ix, std::int32_t iy, std::int32_t iz)
{
    std::uint32_t n = (std::uint32_t) ix * 374761393u + (std::uint32_t) iy * 668265263u + (std::uint32_t) iz * 2147483647u;
    n ^= (n >> 13);
    n *= 1274126177u;
    n ^= (n >> 16);
    return (double) n / 4294967296.0;
}
inline double noise2(double x, double y)
{
    const std::int32_t ix = (std::int32_t) std::floor(x);
    const std::int32_t iy = (std::int32_t) std::floor(y);
    double fx = x - ix, fy = y - iy;
    fx = fx * fx * (3.0 - 2.0 * fx);
    fy = fy * fy * (3.0 - 2.0 * fy);
    const double a = hash2(ix, iy), b = hash2(ix + 1, iy);
    const double c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
    return (a + (b - a) * fx) * (1.0 - fy) + (c + (d - c) * fx) * fy;
}
inline double fbm2(double x, double y)
{
    return 0.54 * noise2(x, y)
         + 0.30 * noise2(x * 2.13 + 7.4, y * 2.17 - 4.3)
         + 0.16 * noise2(x * 4.31 - 3.7, y * 4.19 + 8.1);
}
inline double noise3(double x, double y, double z)
{
    const std::int32_t ix = (std::int32_t) std::floor(x);
    const std::int32_t iy = (std::int32_t) std::floor(y);
    const std::int32_t iz = (std::int32_t) std::floor(z);
    double fx = x - ix, fy = y - iy, fz = z - iz;
    fx = fx * fx * (3.0 - 2.0 * fx);
    fy = fy * fy * (3.0 - 2.0 * fy);
    fz = fz * fz * (3.0 - 2.0 * fz);
    const double v000 = hash3(ix, iy, iz), v100 = hash3(ix + 1, iy, iz);
    const double v010 = hash3(ix, iy + 1, iz), v110 = hash3(ix + 1, iy + 1, iz);
    const double v001 = hash3(ix, iy, iz + 1), v101 = hash3(ix + 1, iy, iz + 1);
    const double v011 = hash3(ix, iy + 1, iz + 1), v111 = hash3(ix + 1, iy + 1, iz + 1);
    const double x00 = v000 + (v100 - v000) * fx;
    const double x10 = v010 + (v110 - v010) * fx;
    const double x01 = v001 + (v101 - v001) * fx;
    const double x11 = v011 + (v111 - v011) * fx;
    return (x00 + (x10 - x00) * fy) * (1.0 - fz) + (x01 + (x11 - x01) * fy) * fz;
}
inline double fbm3(double x, double y, double z)
{
    return 0.55 * noise3(x, y, z)
         + 0.30 * noise3(x * 2.11 + 5.2, y * 2.13 - 2.9, z * 2.09 + 7.7)
         + 0.15 * noise3(x * 4.37 - 4.8, y * 4.29 + 3.1, z * 4.41 - 1.9);
}

inline double nearRidgeY(double sx)
{
    return 304.0
         + 8.0 * std::sin(sx * 0.0105 - 2.1)
         + 4.5 * std::cos(sx * 0.033 + 0.5)
         + (noise2(sx * 0.075, 2.5) - 0.5) * 9.0;
}

inline double sdBox(double px, double py, double pz, double bx, double by, double bz)
{
    const double dx = std::abs(px) - bx;
    const double dy = std::abs(py) - by;
    const double dz = std::abs(pz) - bz;
    return std::hypot(dx > 0.0 ? dx : 0.0, dy > 0.0 ? dy : 0.0, dz > 0.0 ? dz : 0.0)
         + std::min(std::max({ dx, dy, dz }), 0.0);
}
inline double sdCylZ(double px, double py, double pz, double r, double halfW)
{
    const double dr = std::hypot(px, py) - r;
    const double dz = std::abs(pz) - halfW;
    return std::hypot(dr > 0.0 ? dr : 0.0, dz > 0.0 ? dz : 0.0) + std::min(std::max(dr, dz), 0.0);
}
inline double sdCylX(double px, double py, double pz, double r, double halfL)
{
    const double dr = std::hypot(py, pz) - r;
    const double dx = std::abs(px) - halfL;
    return std::hypot(dr > 0.0 ? dr : 0.0, dx > 0.0 ? dx : 0.0) + std::min(std::max(dr, dx), 0.0);
}
inline double sdCapsule(double px, double py, double pz, double ax, double ay, double az, double bx, double by, double bz, double r)
{
    const double pax = px - ax, pay = py - ay, paz = pz - az;
    const double bax = bx - ax, bay = by - ay, baz = bz - az;
    const double h = clamp((pax * bax + pay * bay + paz * baz) / (bax * bax + bay * bay + baz * baz + 1e-8));
    return std::hypot(pax - bax * h, pay - bay * h, paz - baz * h) - r;
}
inline double smin(double a, double b, double k)
{
    const double h = clamp(0.5 + 0.5 * (b - a) / k);
    return b * (1.0 - h) + a * h - k * h * (1.0 - h);
}
inline double smax(double a, double b, double k) { return -smin(-a, -b, k); }

inline double cabinHalfZ(double y)
{
    return 0.775 - clamp((y - 0.88) / 0.56) * 0.115;
}

inline double evalCarSdf(double x, double y, double z, std::uint8_t* outMat, int mode = 0)
{
    const double az = std::abs(z);
    double d = 1e9;
    std::uint8_t mat = MAT_PAINT;

    if (mode != 1)
    {
        const double tireZ = 0.735;
        const double tireF = sdCylZ(x - 1.38, y - 0.355, az - tireZ, 0.355, 0.125) - 0.020;
        const double tireR = sdCylZ(x + 1.24, y - 0.355, az - tireZ, 0.355, 0.125) - 0.020;
        const double dTires = std::min(tireF, tireR);

        const double rimF = sdCylZ(x - 1.38, y - 0.355, az - (tireZ + 0.115), 0.228, 0.036) - 0.008;
        const double rimR = sdCylZ(x + 1.24, y - 0.355, az - (tireZ + 0.115), 0.228, 0.036) - 0.008;
        const double dRims = std::min(rimF, rimR);

        const double capF = sdCylZ(x - 1.38, y - 0.355, az - (tireZ + 0.148), 0.122, 0.024) - 0.012;
        const double capR = sdCylZ(x + 1.24, y - 0.355, az - (tireZ + 0.148), 0.122, 0.024) - 0.012;
        const double dCaps = std::min(capF, capR);

        if (dTires < d) { d = dTires; mat = MAT_TIRE; }
        if (dRims < d)  { d = dRims;  mat = MAT_RIM; }
        if (dCaps < d)  { d = dCaps;  mat = MAT_HUBCAP; }
        if (mode == 2)
        {
            if (outMat != nullptr) *outMat = mat;
            return d;
        }
    }

    const double hoodDrop = smoothstep(0.92, 2.38, x) * 0.078;
    const double hoodCrown = smoothstep(0.95, 1.35, x) * (1.0 - smoothstep(2.10, 2.38, x))
                           * (1.0 - smoothstep(0.35, 0.72, az)) * 0.032;
    const double beltY = 0.895 - hoodDrop + hoodCrown;

    const double noseTaper = smoothstep(1.70, 2.40, x) * 0.052;
    const double tailTaper = smoothstep(-1.75, -2.32, x) * 0.044;
    const double sillTuck = (1.0 - smoothstep(0.24, 0.44, y)) * 0.072;
    const double shoulderTuck = smoothstep(0.76, 0.91, y) * 0.046;
    const double af1 = (x - 1.38) / 0.43;
    const double af2 = (x + 1.24) / 0.43;
    const double archFlare = (std::exp(-(af1 * af1)) + std::exp(-(af2 * af2)))
                           * smoothstep(0.32, 0.62, y) * (1.0 - smoothstep(0.73, 0.87, y)) * 0.044;
    const double halfW = 0.885 - noseTaper - tailTaper - sillTuck - shoulderTuck + archFlare;

    const double frontPlane = x - (2.36 - (y - 0.58) * 0.09 - az * az * 0.04);
    const double rearPlane = -(x + 2.28 - (y - 0.55) * 0.06);
    const double topPlane = y - beltY;
    const double botPlane = 0.265 - y;
    const double sidePlane = az - halfW;

    double dHull = smax(std::max(frontPlane, rearPlane), smax(std::max(topPlane, botPlane), sidePlane, 0.048), 0.044);
    const double cr = (y - 0.735) / 0.032;
    const double crease = std::exp(-(cr * cr)) * (1.0 - smoothstep(2.05, 2.32, std::abs(x)));
    dHull -= crease * 0.017;

    const double wellF = sdCylZ(x - 1.38, y - 0.365, az - 0.72, 0.445, 0.38);
    const double wellR = sdCylZ(x + 1.24, y - 0.365, az - 0.72, 0.445, 0.38);
    dHull = smax(dHull, -std::min(wellF, wellR), 0.020);

    const double grilleCav = sdBox(x - 2.37, y - 0.645, z, 0.09, 0.115, 0.74);
    dHull = smax(dHull, -grilleCav, 0.010);

    const double roofCrown = (az * az) * 0.045;
    const double dRoof = sdBox(x + 0.82, y - (1.415 - roofCrown), z, 1.26, 0.036, 0.685) - 0.016;

    const double dPillarA = sdCapsule(x, y, az, 0.90, 0.87, 0.77, 0.43, 1.40, 0.67, 0.044);
    const double cabZ = cabinHalfZ(y);
    const double dPillarB = sdBox(x + 0.04, y - 1.14, az - cabZ, 0.046, 0.275, 0.038) - 0.008;
    const double dPillarC = sdBox(x + 0.96, y - 1.14, az - cabZ, 0.056, 0.275, 0.040) - 0.008;
    const double dPillarD = sdCapsule(x, y, az, -2.22, 0.87, 0.76, -2.04, 1.40, 0.67, 0.068);

    const double dHeader = sdBox(x + 0.82, y - 1.375, az - 0.675, 1.24, 0.022, 0.032) - 0.006;
    const double dWindTop = sdBox(x - 0.43, y - 1.39, z, 0.045, 0.030, 0.68) - 0.008;
    const double dRearTop = sdBox(x + 2.04, y - 1.39, z, 0.055, 0.032, 0.68) - 0.008;

    const double dGreen = std::min({ dRoof, dPillarA, dPillarB, dPillarC, dPillarD, dHeader, dWindTop, dRearTop });
    const double dBody = smin(dHull, dGreen, 0.022);

    const double dDash = sdBox(x - 0.70, y - 0.96, z, 0.16, 0.095, 0.64) - 0.018;
    const double dSteer = sdCylX(x - 0.50, y - 1.04, z + 0.34, 0.135, 0.018) - 0.008;
    const double dSeatF = sdBox(x - 0.06, y - 1.03, az - 0.34, 0.062, 0.16, 0.21) - 0.018;
    const double dHeadF = sdBox(x - 0.07, y - 1.235, az - 0.34, 0.036, 0.062, 0.105) - 0.014;
    const double dSeatR = sdBox(x + 0.99, y - 1.01, z, 0.065, 0.15, 0.56) - 0.018;
    const double dHeadR = sdBox(x + 1.01, y - 1.205, az - 0.34, 0.034, 0.052, 0.10) - 0.012;
    const double dInterior = std::min({ dDash, dSteer, dSeatF, dHeadF, dSeatR, dHeadR });

    const double dRackRail = sdBox(x + 0.88, y - 1.505, az - 0.56, 1.04, 0.014, 0.016) - 0.006;
    const double dRackP1 = sdBox(x - 0.10, y - 1.465, az - 0.56, 0.022, 0.042, 0.015) - 0.004;
    const double dRackP2 = sdBox(x + 0.88, y - 1.465, az - 0.56, 0.022, 0.042, 0.015) - 0.004;
    const double dRackP3 = sdBox(x + 1.86, y - 1.465, az - 0.56, 0.022, 0.042, 0.015) - 0.004;
    const double dRackCross1 = sdBox(x + 0.30, y - 1.495, z, 0.018, 0.012, 0.56) - 0.005;
    const double dRackCross2 = sdBox(x + 1.46, y - 1.495, z, 0.018, 0.012, 0.56) - 0.005;
    const double dRoofRack = std::min({ dRackRail, dRackP1, dRackP2, dRackP3, dRackCross1, dRackCross2 });

    const double dFrontBumper = sdBox(x - 2.415, y - 0.415, z, 0.072, 0.054, 0.90) - 0.016;
    const double dRearBumper = sdBox(x + 2.345, y - 0.420, z, 0.070, 0.054, 0.89) - 0.016;
    const double dFrontWrap = sdBox(x - 2.24, y - 0.415, az - 0.875, 0.17, 0.050, 0.036) - 0.012;
    const double dRearWrap = sdBox(x + 2.18, y - 0.420, az - 0.865, 0.16, 0.050, 0.036) - 0.012;
    const double dChrome = std::min({ dFrontBumper, dRearBumper, dFrontWrap, dRearWrap });

    const double dMirror = sdBox(x - 0.62, y - 0.96, az - 0.915, 0.052, 0.042, 0.056) - 0.012;
    const double dMirrorArm = sdBox(x - 0.65, y - 0.92, az - 0.835, 0.020, 0.016, 0.075);
    const double dHandleF = sdBox(x - 0.09, y - 0.785, az - 0.885, 0.058, 0.014, 0.018) - 0.004;
    const double dHandleR = sdBox(x + 0.81, y - 0.785, az - 0.885, 0.058, 0.014, 0.018) - 0.004;
    const double dHardware = std::min({ dMirror, dMirrorArm, dHandleF, dHandleR });

    const double dGrille = sdBox(x - 2.31, y - 0.645, z, 0.042, 0.105, 0.71);
    const double dHeadlamp = std::min(
        sdCylX(x - 2.33, y - 0.655, az - 0.61, 0.088, 0.052),
        sdBox(x - 2.25, y - 0.655, az - 0.84, 0.085, 0.068, 0.036) - 0.008);
    const double dTaillight = sdBox(x + 2.255, y - 0.665, az - 0.81, 0.055, 0.145, 0.072) - 0.012;

    if (dBody < d)      { d = dBody;      mat = MAT_PAINT; }
    if (dInterior < d)  { d = dInterior;  mat = MAT_INTERIOR; }
    if (dRoofRack < d)  { d = dRoofRack;  mat = MAT_ROOFRACK; }
    if (dChrome < d)    { d = dChrome;    mat = MAT_CHROME; }
    if (dHardware < d)  { d = dHardware;  mat = MAT_CHROME; }
    if (dGrille < d)    { d = dGrille;    mat = MAT_GRILLE; }
    if (dHeadlamp < d)  { d = dHeadlamp;  mat = MAT_HEADLIGHT; }
    if (dTaillight < d) { d = dTaillight; mat = MAT_TAILLIGHT; }

    if (mat == MAT_PAINT)
    {
        const bool inWellF = std::hypot(x - 1.38, y - 0.365) < 0.475;
        const bool inWellR = std::hypot(x + 1.24, y - 0.365) < 0.475;
        if ((inWellF || inWellR) && az < 0.76)
            mat = MAT_WELL;
        else if (std::abs(y - 0.565) < 0.017 && x > -2.14 && x < 2.18 && az > 0.74)
            mat = MAT_CHROME;
        else if (y < 0.315 && std::abs(x - 0.07) < 0.82 && az > 0.70)
            mat = MAT_TRIM;
    }

    if (outMat != nullptr) *outMat = mat;
    return d;
}

inline std::uint8_t classifyPanel(double x, double y, double z, std::uint8_t mat)
{
    if (mat == MAT_TIRE || mat == MAT_RIM || mat == MAT_HUBCAP) return x > 0.0 ? PAN_WHEEL_F : PAN_WHEEL_R;
    if (mat == MAT_HEADLIGHT || mat == MAT_TAILLIGHT) return PAN_LIGHT;
    if (mat == MAT_INTERIOR || mat == MAT_WELL) return PAN_INTERIOR;
    if (mat == MAT_CHROME && y < 0.50) return PAN_BUMPER;
    if (mat == MAT_ROOFRACK || y > 1.35) return PAN_ROOF;
    if (y > 0.90) return PAN_PILLAR;
    if (x > 0.92 && std::abs(z) < 0.78 && y > 0.78) return PAN_HOOD;
    if (x > 0.84) return PAN_FENDER_F;
    if (x > -0.04) return PAN_DOOR_F;
    if (x > -0.96) return PAN_DOOR_R;
    return PAN_QUARTER_R;
}

inline std::array<double, 3> calcNormal(double x, double y, double z, int mode = 0)
{
    const double e = 0.0045;
    const double dx = evalCarSdf(x + e, y, z, nullptr, mode) - evalCarSdf(x - e, y, z, nullptr, mode);
    const double dy = evalCarSdf(x, y + e, z, nullptr, mode) - evalCarSdf(x, y - e, z, nullptr, mode);
    const double dz = evalCarSdf(x, y, z + e, nullptr, mode) - evalCarSdf(x, y, z - e, nullptr, mode);
    double l = std::hypot(dx, dy, dz);
    if (l == 0.0) l = 1.0;
    return { dx / l, dy / l, dz / l };
}

struct GlassHit { double t = 0.0; std::uint8_t bay = 0; double u = 0.0; double v = 0.0; };
inline GlassHit intersectNearGlass(double ox, double oy, double oz, double dx, double dy, double dz)
{
    const double kSlope = 0.2054;
    const double denom = dz - kSlope * dy;
    double bestT = 1e9;
    std::uint8_t bestBay = 0;
    double bestU = 0.0, bestV = 0.0;

    if (std::abs(denom) > 1e-5)
    {
        const double t = -(oz - kSlope * oy + 0.9557) / denom;
        if (t > 0.1)
        {
            const double hx = ox + dx * t;
            const double hy = oy + dy * t;
            if (hy > 0.898 && hy < 1.362)
            {
                const double frontEdge = 0.88 - (hy - 0.88) * 0.89;
                const double rearEdge = -2.14 + (hy - 0.88) * 0.34;
                if (hx > 0.01 && hx < frontEdge - 0.025)
                {
                    bestT = t; bestBay = 2;
                    bestU = (hx - 0.01) / (frontEdge - 0.01);
                    bestV = (hy - 0.898) / 0.464;
                }
                else if (hx > -0.90 && hx < -0.09)
                {
                    bestT = t; bestBay = 3;
                    bestU = (hx + 0.90) / 0.81;
                    bestV = (hy - 0.898) / 0.464;
                }
                else if (hx > rearEdge + 0.03 && hx < -1.02)
                {
                    bestT = t; bestBay = 4;
                    bestU = (hx - rearEdge) / (-1.02 - rearEdge);
                    bestV = (hy - 0.898) / 0.464;
                }
            }
        }
    }

    const double wDen = dx * 0.52 + dy * 0.47;
    if (std::abs(wDen) > 1e-5)
    {
        const double tW = -((ox - 0.90) * 0.52 + (oy - 0.88) * 0.47) / wDen;
        if (tW > 0.1 && tW < bestT)
        {
            const double hy = oy + dy * tW;
            const double hz = oz + dz * tW;
            const double hw = cabinHalfZ(hy) - 0.03;
            if (hy > 0.90 && hy < 1.37 && std::abs(hz) < hw)
            {
                bestT = tW; bestBay = 1;
                bestU = (hz + hw) / (2.0 * hw);
                bestV = (hy - 0.90) / 0.47;
            }
        }
    }
    return { bestT, bestBay, bestU, bestV };
}

inline bool rayBox(double ox, double oy, double oz, double dx, double dy, double dz,
                   double minX, double minY, double minZ, double maxX, double maxY, double maxZ,
                   double& outStart, double& outEnd)
{
    double tmin = -1e9, tmax = 1e9;
    const double invX = std::abs(dx) > 1e-7 ? 1.0 / dx : 1e7;
    double t1 = (minX - ox) * invX, t2 = (maxX - ox) * invX;
    if (t1 > t2) std::swap(t1, t2);
    if (t1 > tmin) tmin = t1;
    if (t2 < tmax) tmax = t2;

    const double invY = std::abs(dy) > 1e-7 ? 1.0 / dy : 1e7;
    t1 = (minY - oy) * invY; t2 = (maxY - oy) * invY;
    if (t1 > t2) std::swap(t1, t2);
    if (t1 > tmin) tmin = t1;
    if (t2 < tmax) tmax = t2;

    const double invZ = std::abs(dz) > 1e-7 ? 1.0 / dz : 1e7;
    t1 = (minZ - oz) * invZ; t2 = (maxZ - oz) * invZ;
    if (t1 > t2) std::swap(t1, t2);
    if (t1 > tmin) tmin = t1;
    if (t2 < tmax) tmax = t2;

    const double start = std::max(0.1, tmin);
    if (tmax < start) return false;
    outStart = start;
    outEnd = tmax;
    return true;
}

template <int N>
inline std::uint8_t rampIdx(const std::uint8_t (&ramp)[N], double v)
{
    int idx = (int) std::floor(v * ((double) N - 0.001));
    if (idx < 0) idx = 0;
    if (idx >= N) idx = N - 1;
    return ramp[idx];
}

inline int matPriority(std::uint8_t m, std::uint8_t gBay)
{
    if (m == MAT_HEADLIGHT || m == MAT_TAILLIGHT) return 9;
    if (m == MAT_ROOFRACK) return 8;
    if (m == MAT_CHROME) return 7;
    if (m == MAT_PAINT) return 6;
    if (m == MAT_GRILLE || m == MAT_TRIM) return 5;
    if (m == MAT_INTERIOR) return 4;
    if (gBay > 0) return 3;
    if (m == MAT_WELL) return 2;
    return 0;
}

inline int wheelPriority(std::uint8_t wm)
{
    if (wm == MAT_HUBCAP) return 3;
    if (wm == MAT_RIM) return 2;
    if (wm == MAT_TIRE) return 1;
    return 0;
}
} // namespace detail

// Exact port of deriveEffects() from /workspace/rust-viz/www/js/crumb-data.js
inline Fx deriveEffects(const RawParams& p)
{
    using detail::clamp;
    using detail::jsRound;

    const double mix = clamp(p.mix / 100.0);
    const double driveRaw = clamp(p.preamp / 36.0);
    const int bitsVal = jsRound(p.bits);
    const double bitsRaw = bitsVal == 0 ? 0.0 : clamp(std::pow((24.0 - bitsVal) / 23.0, 0.78));
    const double rateNorm = std::log(std::max(1e-6, p.rate) / 44.0) / std::log(44100.0 / 44.0);
    const double rateRaw = clamp(std::pow(std::max(0.0, 1.0 - rateNorm), 1.05));
    const double jitterRaw = clamp(p.jitter / 100.0);
    const double ditherRaw = clamp(p.dither / 100.0);
    const bool approxOn = p.approxOn > 0.5;
    const double approxDev = p.approxDev / 100.0;
    const double aliasRaw = !approxOn ? 1.0 : clamp(std::max(0.0, approxDev) * 0.85);
    const double aliasSoft = approxOn ? clamp(std::max(0.0, -approxDev)) : 0.0;
    const bool imagesOn = p.imagesOn > 0.5;
    const double imageRaw = imagesOn ? clamp(0.25 + 0.75 * (p.imagesShift / 100.0)) : 0.0;

    const double lossRaw = clamp(p.loss / 100.0);
    const double speedNorm = clamp(p.speed / 100.0);
    const double smearRaw = 1.0 - speedNorm;
    const double dropRaw = clamp(p.drop / 100.0);

    const int ft = jsRound(p.fType);
    const double bandLow = ft == 0 ? p.lowCut : (ft == 1 ? 20.0 : p.cutoff);
    const double bandHigh = ft == 0 ? p.highCut : (ft == 3 ? 20000.0 : p.cutoff);
    const double lowCutRaw = clamp(std::log(std::max(1e-6, bandLow) / 20.0) / std::log(4000.0 / 20.0));
    const double highCutRaw = clamp(std::log(20000.0 / std::max(1e-6, bandHigh)) / std::log(20000.0 / 350.0));
    const double resoRaw = clamp(p.reso / 100.0);

    const double outDb = p.output;
    const double outNorm = clamp((outDb + 24.0) / 36.0);

    Fx fx;
    fx.mix = mix;
    fx.drive = driveRaw * mix;
    fx.bits = bitsRaw * mix;
    fx.rate = rateRaw * mix;
    fx.jitter = jitterRaw * mix;
    fx.dither = ditherRaw * mix;
    fx.alias = aliasRaw * mix;
    fx.aliasSoft = aliasSoft;
    fx.image = imageRaw * mix;
    fx.loss = lossRaw * mix;
    fx.speed = speedNorm;
    fx.smear = smearRaw * mix;
    fx.drop = dropRaw * mix;
    fx.lowCut = lowCutRaw * mix;
    fx.highCut = highCutRaw * mix;
    fx.reso = resoRaw * mix;
    fx.outDb = outDb;
    fx.outNorm = outNorm;
    fx.exposure = 0.42 + 0.87 * outNorm;
    fx.stereo = jsRound(p.stereo);
    fx.ear = jsRound(p.ear);
    fx.fill = jsRound(p.fill);
    fx.keep = jsRound(p.keep);
    fx.slope = jsRound(p.slope);
    fx.totalWear = clamp(
        0.20 * fx.drive + 0.24 * fx.bits + 0.20 * fx.rate + 0.20 * fx.loss
        + 0.22 * fx.drop + 0.14 * fx.highCut + 0.08 * fx.jitter,
        0.0, 1.0);
    return fx;
}

struct Anchors
{
    double headlamp[2] {};
    double taillight[2] {};
    double hoodMid[2] {};
    double antennaBase[2] {};
    double antennaTop[2] {};
    double frontWheel[2] {};
    double rearWheel[2] {};
    double groundY = 0.0;
};

struct Scene
{
    std::vector<std::uint8_t> mat, panel, isEdge, glassBay, wMat;
    std::vector<float> px, py, pz, nx, ny, nz, ao, rustN, mossN, bleachN, seam;
    std::vector<float> glassU, glassV;
    std::vector<float> wPx, wPy, wPz, wNx, wNy, wNz;
    Anchors anchors;

    Scene()
        : mat(BCELLS, 0), panel(BCELLS, 0), isEdge(BCELLS, 0), glassBay(BCELLS, 0), wMat(BCELLS, 0),
          px(BCELLS, 0.0f), py(BCELLS, 0.0f), pz(BCELLS, 0.0f), nx(BCELLS, 0.0f), ny(BCELLS, 0.0f), nz(BCELLS, 0.0f),
          ao(BCELLS, 0.0f), rustN(BCELLS, 0.0f), mossN(BCELLS, 0.0f), bleachN(BCELLS, 0.0f), seam(BCELLS, 0.0f),
          glassU(BCELLS, 0.0f), glassV(BCELLS, 0.0f),
          wPx(BCELLS, 0.0f), wPy(BCELLS, 0.0f), wPz(BCELLS, 0.0f), wNx(BCELLS, 0.0f), wNy(BCELLS, 0.0f), wNz(BCELLS, 0.0f)
    {
        using namespace detail;
        const double cam[3] = { 1.55, 1.06, -7.75 };
        const double target[3] = { -0.22, 0.86, 0.0 };
        double fx = target[0] - cam[0], fy = target[1] - cam[1], fz = target[2] - cam[2];
        const double fl = std::hypot(fx, fy, fz);
        fx /= fl; fy /= fl; fz /= fl;

        double rx = fz, ry = 0.0, rz = -fx;
        const double rl = std::hypot(rx, rz);
        rx /= rl; rz /= rl;
        const double ux = fy * rz - fz * ry;
        const double uy = fz * rx - fx * rz;
        const double uz = fx * ry - fy * rx;

        const double aspect = 1120.0 / 512.0;
        const double fovScale = std::tan((25.5 * PI) / 360.0);

        for (int r = 0, i = 0; r < BH; ++r)
        {
            const double ndcY = 1.0 - ((r + 0.5) / BH) * 2.0;
            for (int c = 0; c < BW; ++c, ++i)
            {
                const double ndcX = ((c + 0.5) / BW) * 2.0 - 1.0;
                double dx = fx + rx * ndcX * aspect * fovScale + ux * ndcY * fovScale;
                double dy = fy + ry * ndcX * aspect * fovScale + uy * ndcY * fovScale;
                double dz = fz + rz * ndcX * aspect * fovScale + uz * ndcY * fovScale;
                const double dl = std::hypot(dx, dy, dz);
                dx /= dl; dy /= dl; dz /= dl;

                double tStart = 0.0, tEnd = 0.0;
                if (!rayBox(cam[0], cam[1], cam[2], dx, dy, dz, -2.55, -0.02, -1.08, 2.60, 1.62, 1.08, tStart, tEnd))
                    continue;

                const GlassHit gHit = intersectNearGlass(cam[0], cam[1], cam[2], dx, dy, dz);

                double t = tStart;
                bool hitBody = false;
                std::uint8_t hitMat = 0;
                for (int step = 0; step < 62 && t < tEnd; ++step)
                {
                    const double hx = cam[0] + dx * t;
                    const double hy = cam[1] + dy * t;
                    const double hz = cam[2] + dz * t;
                    const double d = evalCarSdf(hx, hy, hz, &hitMat, 1);
                    if (d < 0.0036)
                    {
                        hitBody = true;
                        px[(size_t) i] = (float) hx; py[(size_t) i] = (float) hy; pz[(size_t) i] = (float) hz;
                        const auto nrm = calcNormal(hx, hy, hz, 1);
                        nx[(size_t) i] = (float) nrm[0]; ny[(size_t) i] = (float) nrm[1]; nz[(size_t) i] = (float) nrm[2];
                        mat[(size_t) i] = hitMat;
                        panel[(size_t) i] = classifyPanel(hx, hy, hz, hitMat);

                        double occ = 0.0;
                        for (int k = 1; k <= 2; ++k)
                        {
                            const double dist = 0.08 * k;
                            const double sd = evalCarSdf(hx + nrm[0] * dist, hy + nrm[1] * dist, hz + nrm[2] * dist, nullptr, 0);
                            occ += clamp((dist - sd) / dist) * (0.55 / k);
                        }
                        ao[(size_t) i] = (float) clamp(1.0 - occ * 0.85, 0.25, 1.0);

                        rustN[(size_t) i] = (float) fbm3(hx * 2.5 + 1.3, hy * 3.1 - 0.7, hz * 2.5 + 3.4);
                        mossN[(size_t) i] = (float) fbm3(hx * 3.8 - 2.4, hy * 4.4 + 5.1, hz * 3.4 - 1.2);
                        bleachN[(size_t) i] = (float) fbm3(hx * 1.85 + 6.1, hy * 2.3 + 2.3, hz * 2.1 - 4.5);

                        const double s1 = (hx - 0.84) / 0.017;
                        const double s2 = (hx + 0.04) / 0.016;
                        const double s3 = (hx + 0.96) / 0.016;
                        const double s4 = (std::hypot(hx - 1.38, hy - 0.365) - 0.452) / 0.024;
                        const double s5 = (std::hypot(hx + 1.24, hy - 0.365) - 0.452) / 0.024;
                        const double s6 = (hy - 0.89) / 0.018;
                        const double dDoorF = std::exp(-(s1 * s1)) * (hy < 0.90 ? 1.0 : 0.0);
                        const double dDoorM = std::exp(-(s2 * s2)) * (hy < 0.90 ? 1.0 : 0.0);
                        const double dDoorR = std::exp(-(s3 * s3)) * (hy < 0.90 ? 1.0 : 0.0);
                        const double dArchF = std::exp(-(s4 * s4));
                        const double dArchR = std::exp(-(s5 * s5));
                        const double dBelt = std::exp(-(s6 * s6)) * (hx < 0.92 ? 1.0 : 0.0);
                        seam[(size_t) i] = (float) clamp(std::max({ dDoorF, dDoorM, dDoorR, dArchF * 0.9, dArchR * 0.9, dBelt * 0.7 }));
                        break;
                    }
                    t += std::max(0.005, d * 0.85);
                }

                if (gHit.bay > 0 && (!hitBody || gHit.t < t - 0.015))
                {
                    glassBay[(size_t) i] = gHit.bay;
                    glassU[(size_t) i] = (float) gHit.u;
                    glassV[(size_t) i] = (float) gHit.v;
                }

                double tw = 0.0, twEnd = 0.0;
                if (rayBox(cam[0], cam[1], cam[2], dx, dy, dz, -1.72, -0.02, -0.98, 1.86, 0.78, 0.98, tw, twEnd))
                {
                    std::uint8_t wHitMat = 0;
                    for (int step = 0; step < 44 && tw < twEnd; ++step)
                    {
                        const double hx = cam[0] + dx * tw;
                        const double hy = cam[1] + dy * tw;
                        const double hz = cam[2] + dz * tw;
                        const double dw = evalCarSdf(hx, hy, hz, &wHitMat, 2);
                        if (dw < 0.0038)
                        {
                            wMat[(size_t) i] = wHitMat;
                            wPx[(size_t) i] = (float) hx; wPy[(size_t) i] = (float) hy; wPz[(size_t) i] = (float) hz;
                            const auto wnrm = calcNormal(hx, hy, hz, 2);
                            wNx[(size_t) i] = (float) wnrm[0]; wNy[(size_t) i] = (float) wnrm[1]; wNz[(size_t) i] = (float) wnrm[2];
                            break;
                        }
                        tw += std::max(0.005, dw * 0.85);
                    }
                }
            }
        }

        for (int r = 1; r < BH - 1; ++r)
        {
            for (int c = 1; c < BW - 1; ++c)
            {
                const size_t i = (size_t) (r * BW + c);
                const bool present = (mat[i] > 0 && mat[i] != MAT_WELL) || glassBay[i] > 0;
                if (!present) continue;
                const bool emptyNeighbor =
                    (mat[i - 1] == 0 && glassBay[i - 1] == 0)
                    || (mat[i + 1] == 0 && glassBay[i + 1] == 0)
                    || (mat[i - (size_t) BW] == 0 && glassBay[i - (size_t) BW] == 0)
                    || (mat[i + (size_t) BW] == 0 && glassBay[i + (size_t) BW] == 0);
                if (emptyNeighbor) isEdge[i] = 1;
            }
        }

        const auto project = [&](double wx, double wy, double wz, double out[2]) {
            const double vx = wx - cam[0], vy = wy - cam[1], vz = wz - cam[2];
            const double zc = vx * fx + vy * fy + vz * fz;
            const double xc = vx * rx + vy * ry + vz * rz;
            const double yc = vx * ux + vy * uy + vz * uz;
            const double ndcX = xc / (zc * aspect * fovScale);
            const double ndcY = yc / (zc * fovScale);
            out[0] = (ndcX * 0.5 + 0.5) * 1120.0;
            out[1] = (0.5 - ndcY * 0.5) * 512.0;
        };
        project(2.34, 0.655, -0.78, anchors.headlamp);
        project(-2.27, 0.665, -0.82, anchors.taillight);
        project(1.65, 0.87, -0.45, anchors.hoodMid);
        project(1.12, 0.88, -0.82, anchors.antennaBase);
        project(1.04, 1.56, -0.82, anchors.antennaTop);
        project(1.38, 0.355, -0.82, anchors.frontWheel);
        project(-1.24, 0.355, -0.82, anchors.rearWheel);
        double ground[2] {};
        project(0.0, 0.0, -0.82, ground);
        anchors.groundY = ground[1];
    }
};

struct BackBlade
{
    double x, yBase, h, lean, w, phase;
    bool plume;
    int idxInClump;
};
struct FgBlade
{
    double x, yBase, baseH, lean, droop, w, phase, lossExtra;
    int freqMul, band, idxInClump;
    bool plume, isLitBlade;
};
struct Mote
{
    double x0, y0, amp, phase, size;
    bool warm;
};

struct Meadow
{
    std::vector<BackBlade> backBlades;
    std::vector<FgBlade> fgBlades;
    std::vector<Mote> motes;

    Meadow()
    {
        using namespace detail;
        for (int cl = 0; cl < 30; ++cl)
        {
            const double cx = 16.0 + ((cl + 0.3 + (hash2(cl, 11) - 0.5) * 0.7) / 30.0) * 1088.0;
            const double cy = 338.0 + hash2(cl, 23) * 38.0;
            const int count = 4 + (int) std::floor(hash2(cl, 31) * 4.0);
            for (int j = 0; j < count; ++j)
            {
                const int id = cl * 10 + j;
                const double spread = ((double) j / (count - 1 != 0 ? (double) (count - 1) : 1.0) - 0.5) * 2.0;
                const double h = (26.0 + hash2(id, 43) * 48.0) * (1.0 - std::abs(spread) * 0.25);
                const double lean = spread * (16.0 + hash2(id, 59) * 22.0) + (hash2(id, 61) - 0.45) * 14.0;
                const double w = 1.4 + hash2(id, 71) * 1.4;
                const bool plume = (j == (count >> 1)) && hash2(cl, 83) > 0.42;
                const double phase = hash2(cl, 97) * PI * 2.0 + spread * 0.35;
                backBlades.push_back({ cx + spread * 5.0, cy + (hash2(id, 89) - 0.5) * 8.0, h, lean, w, phase, plume, j });
            }
        }

        const int clumpCount = 52;
        for (int cl = 0; cl < clumpCount; ++cl)
        {
            const int band = cl % 3;
            const double cx = 14.0 + ((cl + 0.35 + (hash2(cl, 113) - 0.5) * 0.85) / clumpCount) * 1092.0;
            const double cy = band == 0 ? (402.0 + hash2(cl, 127) * 22.0)
                            : band == 1 ? (438.0 + hash2(cl, 139) * 30.0)
                                        : (476.0 + hash2(cl, 151) * 34.0);

            const double df = (cx - 784.0) / 62.0;
            const double dr = (cx - 392.0) / 62.0;
            const double nearFrontHub = std::exp(-(df * df));
            const double nearRearHub = std::exp(-(dr * dr));
            const double hubWindow = std::max(nearFrontHub, nearRearHub) * (band == 0 ? 0.56 : 0.30);

            const int bladesInClump = 4 + (int) std::floor(hash2(cl, 167) * 5.0);
            const double clumpPhase = hash2(cl, 173) * PI * 2.0;
            const int freqMul = hash2(cl, 181) > 0.55 ? 2 : 1;

            for (int j = 0; j < bladesInClump; ++j)
            {
                const int id = cl * 13 + j;
                const double spread = ((double) j / (bladesInClump - 1 != 0 ? (double) (bladesInClump - 1) : 1.0) - 0.5) * 2.0;
                const double baseH = (32.0 + hash2(id, 193) * 56.0)
                                   * (1.0 - hubWindow)
                                   * (1.0 - std::abs(spread) * 0.24)
                                   * (band == 2 ? 1.10 : band == 1 ? 0.94 : 0.84);
                const double lean = spread * (22.0 + hash2(id, 199) * 28.0) + 8.0 + (hash2(id, 211) - 0.5) * 14.0;
                const double droop = std::abs(lean) * (0.14 + hash2(id, 223) * 0.16);
                const double w = (band == 2 ? 2.1 : 1.55) + hash2(id, 227) * 1.45;
                const bool plume = (j == (bladesInClump >> 1)) && hash2(cl, 229) > 0.45 && baseH > 36.0;
                const double lossExtra = hash2(id, 251);
                const bool isLitBlade = hash2(id, 263) > 0.42;
                fgBlades.push_back({
                    cx + spread * 6.0, cy + (hash2(id, 271) - 0.5) * 8.0,
                    baseH, lean, droop, w,
                    clumpPhase + spread * 0.28, lossExtra,
                    freqMul, band, j, plume, isLitBlade,
                });
            }
        }

        for (int k = 0; k < 68; ++k)
        {
            motes.push_back({
                hash2(k, 307) * 1120.0,
                76.0 + hash2(k, 317) * 390.0,
                6.0 + hash2(k, 359) * 14.0,
                hash2(k, 373) * PI * 2.0,
                1.0 + hash2(k, 389) * 1.25,
                hash2(k, 401) > 0.35,
            });
        }
    }
};

inline const Scene& sharedScene()
{
    static const Scene s;
    return s;
}
inline const Meadow& sharedMeadow()
{
    static const Meadow m;
    return m;
}

struct Grid
{
    std::uint8_t glyph[CELLS] {};
    std::uint8_t ink[CELLS * 3] {};
    std::uint8_t dot[CELLS * 3] {};
    std::uint8_t dotStep[CELLS] {};
    std::uint8_t dotShape[CELLS] {};
};

class Engine
{
public:
    const Grid& frame(const Fx& fx, double t)
    {
        using namespace detail;
        const Scene& scene = sharedScene();
        const Meadow& meadow = sharedMeadow();

        const double drive = fx.drive, bits = fx.bits, rate = fx.rate, jitter = fx.jitter, dither = fx.dither;
        const double alias = fx.alias, aliasSoft = fx.aliasSoft, image = fx.image;
        const double loss = fx.loss, speed = fx.speed, smear = fx.smear, drop = fx.drop;
        const double lowCut = fx.lowCut, highCut = fx.highCut, reso = fx.reso;
        const double exposure = fx.exposure;
        const int stereo = fx.stereo, ear = fx.ear, fill = fx.fill, keep = fx.keep, slope = fx.slope;

        constexpr double cellW = 1120.0 / COLS;
        constexpr double cellH = 512.0 / ROWS;

        std::memset(grid.glyph, 0, sizeof(grid.glyph));
        std::memset(grid.ink, 0, sizeof(grid.ink));
        std::memset(grid.dot, 0, sizeof(grid.dot));
        std::memset(grid.dotStep, 0, sizeof(grid.dotStep));
        std::memset(grid.dotShape, 0, sizeof(grid.dotShape));
        std::memset(gIsCar, 0, sizeof(gIsCar));
        std::memset(gCarProtect, 0, sizeof(gCarProtect));

        const double sunX = 144.0;
        const double sunY = 246.0 + highCut * 34.0;

        double lx = -0.92, ly = 0.22 - highCut * 0.08, lz = -0.32;
        const double ll = std::hypot(lx, ly, lz);
        lx /= ll; ly /= ll; lz /= ll;

        double fLx = 0.42, fLy = 0.84, fLz = -0.34;
        const double fLl = std::hypot(fLx, fLy, fLz);
        fLx /= fLl; fLy /= fLl; fLz /= fLl;

        const double vx0 = 0.19, vy0 = 0.03, vz0 = -0.98;

        // PASS 1: Dusk Sky, Sun & Meadow Floor
        for (int r = 0; r < ROWS; ++r)
        {
            const double sy = (r + 0.5) * cellH;
            if (r < 3) continue;
            const int rowOff = r * COLS;
            const int bRow = (r & 3) << 2;
            const double hdrGate = r == 3 ? 0.45 : 1.0;

            for (int c = 0; c < COLS; ++c)
            {
                const int idx = rowOff + c;
                const double sx = (c + 0.5) * cellW;
                const double ridgeY = nearRidgeY(sx);

                double rC = 13.0, gC = 13.0, bC = 13.0, lum = 0.0, sunCore = 0.0;
                const bool isSky = sy < ridgeY;
                if (isSky)
                    evalSky(sx, sy, sunX, sunY, fx, t, rC, gC, bC, lum, sunCore);
                else
                    evalGround(sx, sy, ridgeY, sunX, scene.anchors, fx, t, rC, gC, bC, lum);

                rC = 13.0 + (rC - 13.0) * exposure * hdrGate;
                gC = 13.0 + (gC - 13.0) * exposure * hdrGate;
                bC = 13.0 + (bC - 13.0) * exposure * hdrGate;
                lum = clamp(lum * exposure * hdrGate);

                const double bayer = (double) BAYER4[bRow + (c & 3)];
                const double ditherSpread = 0.11 + 0.28 * dither;
                const double dotL = clamp(lum + (bayer - 0.5) * ditherSpread);
                if (dotL < 0.042) continue;

                const double inkBoost = 1.12 + 0.24 * (1.0 - dotL);
                double ir = clamp(13.0 + (rC - 13.0) * inkBoost, 0.0, 255.0);
                double ig = clamp(13.0 + (gC - 13.0) * inkBoost, 0.0, 255.0);
                double ib = clamp(13.0 + (bC - 13.0) * inkBoost, 0.0, 255.0);

                if (sunCore > 0.20)
                {
                    ir = mix(ir, 252.0 * exposure, sunCore * 0.65);
                    ig = mix(ig, 238.0 * exposure, sunCore * 0.65);
                    ib = mix(ib, 196.0 * exposure, sunCore * 0.58);
                }

                const double dotGain = sunCore > 0.22 ? 0.56 : (isSky ? 0.39 : 0.30);
                const double dr = 13.0 + (ir - 13.0) * dotGain;
                const double dg = 13.0 + (ig - 13.0) * dotGain;
                const double db = 13.0 + (ib - 13.0) * dotGain;
                const double dotRadNorm = clamp((0.24 + std::pow(dotL, 0.72) * 0.76) * (1.0 - 0.08 * aliasSoft));
                const int dotStep = jsRound(dotRadNorm * (DOT_STEPS - 1));

                std::uint8_t glyph;
                if (sunCore > 0.22)
                    glyph = rampIdx(SUN_RAMP, clamp(0.32 + sunCore * 0.68));
                else if (isSky)
                    glyph = rampIdx(SKY_RAMP, clamp(dotL * 0.88));
                else
                    glyph = rampIdx(GROUND_RAMP, clamp(dotL * 0.88));

                setCell(idx, glyph, ir, ig, ib, dr, dg, db, dotStep, 0);
            }
        }

        // PASS 1.5: Back-Layer Meadow Clumps
        const double windPhase = t * OMEGA;
        const double backDark[3] = { (double) jsRound(20.0 * exposure), (double) jsRound(26.0 * exposure), (double) jsRound(16.0 * exposure) };
        const double backMid[3]  = { (double) jsRound((46.0 + 22.0 * loss) * exposure), (double) jsRound((56.0 + 28.0 * loss) * exposure), (double) jsRound(28.0 * exposure) };
        const double backRim[3]  = { (double) jsRound((168.0 + 48.0 * reso) * exposure), (double) jsRound((122.0 + 36.0 * reso) * exposure), (double) jsRound(46.0 * exposure) };

        for (const auto& bl : meadow.backBlades)
        {
            if ((bl.idxInClump & 1) == 1 && !bl.plume) continue;
            const double sway = std::sin(windPhase + bl.phase + bl.x * 0.014) * (4.0 + 2.8 * speed);
            const double h = bl.h * (1.0 + loss * 0.32);
            const double x1 = bl.x + bl.lean + sway;
            const double y1 = bl.yBase - h;
            const double xc = bl.x + bl.lean * 0.42 + sway * 0.4;
            const double yc = bl.yBase - h * 0.62;
            drawAsciiBlade(bl.x, bl.yBase, xc, yc, x1, y1, backDark, backMid, backRim, true, bl.plume, false, false, dither);
        }

        // PASS 2: Anti-Image Misregistered Risograph Ghost Plate
        if (image > 0.08)
        {
            const double ghostShiftX = -(6.0 + image * 22.0);
            const double ghostShiftY = -2.0 - image * 4.0;
            const int c0 = std::max(0, (int) std::floor(195.0 / cellW));
            const int c1 = std::min(COLS - 1, (int) std::ceil(955.0 / cellW));
            const int r0 = std::max(3, (int) std::floor(130.0 / cellH));
            const int r1 = std::min(ROWS - 1, (int) std::ceil(425.0 / cellH));

            const double gIr = clamp((double) jsRound((224.0 + 30.0 * drive) * exposure), 0.0, 255.0);
            const double gIg = clamp((double) jsRound(86.0 * exposure), 0.0, 255.0);
            const double gIb = clamp((double) jsRound(126.0 * exposure), 0.0, 255.0);
            const double gDr = 13.0 + (gIr - 13.0) * 0.28;
            const double gDg = 13.0 + (gIg - 13.0) * 0.28;
            const double gDb = 13.0 + (gIb - 13.0) * 0.28;

            for (int r = r0; r <= r1; ++r)
            {
                const double sy = (r + 0.5) * cellH;
                const int rowOff = r * COLS;
                for (int c = c0; c <= c1; ++c)
                {
                    const double sx = (c + 0.5) * cellW;
                    const double srcX = sx - ghostShiftX;
                    const double srcY = sy - ghostShiftY;
                    const int bx = (int) std::floor((srcX / 1120.0) * BW);
                    const int by = (int) std::floor((srcY / 512.0) * BH);
                    if (bx < 0 || bx >= BW || by < 0 || by >= BH) continue;
                    const size_t bi = (size_t) (by * BW + bx);
                    if ((scene.mat[bi] == 0 || scene.mat[bi] == MAT_WELL) && scene.glassBay[bi] == 0) continue;

                    const double pulse = 0.68 + 0.32 * std::sin(t * OMEGA * 2.0 + r * 0.45);
                    const bool isEdgeHit = scene.isEdge[bi] == 1;
                    if (!isEdgeHit && ((c + r) & 1)) continue;
                    const double str = clamp(image * (isEdgeHit ? 1.0 : 0.48) * pulse);
                    if (str < 0.16) continue;
                    const std::uint8_t glyph = isEdgeHit ? (str > 0.58 ? CH_PCT : CH_PLUS) : CH_COLON;
                    const int dotStep = jsRound(clamp(0.35 + str * 0.55) * (DOT_STEPS - 1));
                    setCell(rowOff + c, glyph, gIr * str, gIg * str, gIb * str, gDr * str, gDg * str, gDb * str, dotStep, 0);
                }
            }
        }

        // PASS 3: 3D Estate Wagon
        const int blockX = rate > 0.14 ? std::max(1, jsRound(1.0 + std::pow(rate, 1.35) * 1.8)) : 1;
        const int blockY = rate > 0.82 ? 2 : 1;
        const std::uint8_t cShape = alias > 0.45 ? 1 : (rate > 0.64 ? 2 : 0);
        const int quantSteps = bits > 0.04 ? std::max(3, jsRound(18.0 - bits * 14.5)) : 0;

        const double wheelSinkY = jitter * 3.8 + loss * 2.5;
        const double bodySagBase = jitter * 10.0 + loss * 4.5;
        const double bodyTiltSlope = jitter * 0.019;
        const double shudderY = jitter > 0.05 ? std::sin(t * OMEGA * 6.0) * jitter * 1.1 : 0.0;
        const std::int32_t dropTick = (std::int32_t) std::floor(t * (2.0 + speed * 2.0));

        const int cMin = std::max(0, (int) std::floor(210.0 / cellW));
        const int cMax = std::min(COLS - 1, (int) std::ceil(965.0 / cellW));
        const int rMin = std::max(3, (int) std::floor(134.0 / cellH));
        const int rMax = std::min(ROWS - 1, (int) std::ceil(436.0 / cellH));

        const double tapX[5] = { 0.0, -cellW * 0.28, cellW * 0.28, 0.0, 0.0 };
        const double tapY[5] = { 0.0, 0.0, 0.0, -cellH * 0.28, cellH * 0.28 };

        // 3A. Car Body + Interior + Wheel Wells + Glass
        for (int r = rMin; r <= rMax; ++r)
        {
            const int rowOff = r * COLS;
            const int bRow = (r & 3) << 2;

            for (int c = cMin; c <= cMax; ++c)
            {
                const int idx = rowOff + c;
                const double rawSx = (c + 0.5) * cellW;
                const double rawSy = (r + 0.5) * cellH;

                double sx = rawSx;
                double sy = rawSy;
                if (blockX > 1 || blockY > 1)
                {
                    const int qc = (c / blockX) * blockX + (blockX >> 1);
                    const int qr = (r / blockY) * blockY + (blockY >> 1);
                    const double qSx = (qc + 0.5) * cellW;
                    const double qSy = (qr + 0.5) * cellH;
                    const double rawTilt = (580.0 - rawSx) * bodyTiltSlope;
                    const int rbx = (int) std::floor((rawSx / 1120.0) * BW);
                    const int rby = (int) std::floor(((rawSy - (bodySagBase + rawTilt + shudderY)) / 512.0) * BH);
                    const int rbi = (rbx >= 0 && rbx < BW && rby >= 0 && rby < BH) ? (rby * BW + rbx) : -1;
                    const std::uint8_t rawPan = rbi >= 0 ? scene.panel[(size_t) rbi] : 0;
                    const bool protectThin = rawPan == PAN_PILLAR || rawPan == PAN_ROOF || rawPan == PAN_LIGHT;
                    if (!protectThin) { sx = qSx; sy = qSy; }
                }

                const double tiltOff = (580.0 - sx) * bodyTiltSlope;
                double sampleX = sx;
                double sampleY = sy - (bodySagBase + tiltOff + shudderY);

                if (rate > 0.14)
                {
                    const double chunkStep = 2.0 + std::floor(rate * 5.2);
                    const double qx = std::floor(sampleX / chunkStep) * chunkStep;
                    const double qy = std::floor(sampleY / chunkStep) * chunkStep;
                    sampleX = mix(sampleX, qx, clamp(rate * 0.95));
                    sampleY = mix(sampleY, qy, clamp(rate * 0.95));
                }

                int bestBi = -1;
                int bestPri = 0;
                int anyEdge = 0;
                for (int tp = 0; tp < 5; ++tp)
                {
                    const int bx = (int) std::floor(((sampleX + tapX[tp]) / 1120.0) * BW);
                    const int by = (int) std::floor(((sampleY + tapY[tp]) / 512.0) * BH);
                    if (bx < 0 || bx >= BW || by < 0 || by >= BH) continue;
                    const int tbi = by * BW + bx;
                    if (scene.isEdge[(size_t) tbi]) anyEdge = 1;
                    const int pri = matPriority(scene.mat[(size_t) tbi], scene.glassBay[(size_t) tbi]);
                    if (pri > bestPri) { bestPri = pri; bestBi = tbi; }
                }
                if (bestBi < 0) continue;

                int bi = bestBi;
                const int bx0 = bi % BW;
                const int by0 = bi / BW;

                if (jitter > 0.08 && scene.panel[(size_t) bi] > 0 && scene.mat[(size_t) bi] != MAT_WELL && scene.panel[(size_t) bi] != PAN_PILLAR)
                {
                    const std::int32_t pid = scene.panel[(size_t) bi];
                    const double pSlipY = (hash2(pid, 19) - 0.45) * jitter * 3.2;
                    const double pSlipX = (hash2(pid, 37) - 0.5) * jitter * 2.2;
                    const int bx2 = clampi((int) std::floor(((sampleX - pSlipX) / 1120.0) * BW), 0, BW - 1);
                    const int by2 = clampi((int) std::floor(((sampleY - pSlipY) / 512.0) * BH), 0, BH - 1);
                    const int jbi = by2 * BW + bx2;
                    if (scene.mat[(size_t) jbi] > 0 || scene.glassBay[(size_t) jbi] > 0) bi = jbi;
                }

                const std::uint8_t m = scene.mat[(size_t) bi];
                const std::uint8_t gBay = scene.glassBay[(size_t) bi];
                if (m == 0 && gBay == 0) continue;

                const std::uint8_t pan = scene.panel[(size_t) bi];
                gIsCar[idx] = 1;

                if (m == MAT_WELL)
                {
                    setCell(idx, CH_SPACE, 13, 13, 13, 13, 13, 13, 0, cShape);
                    gCarProtect[idx] = 2;
                    continue;
                }

                const double hxRaw = scene.px[(size_t) bi], hyRaw = scene.py[(size_t) bi];
                const bool nearArch = std::hypot(hxRaw - 1.38, hyRaw - 0.365) < 0.55 || std::hypot(hxRaw + 1.24, hyRaw - 0.365) < 0.55;
                const bool isStructFrame = pan == PAN_ROOF || pan == PAN_PILLAR || pan == PAN_BUMPER || pan == PAN_LIGHT
                    || (hyRaw > 0.76 && hyRaw < 0.92)
                    || (hxRaw > 0.90 && hyRaw > 0.65)
                    || nearArch;

                if (rate > 0.35 && anyEdge && !isStructFrame)
                {
                    const double biteHash = hash2((std::int32_t) std::floor(rawSx / 14.0), (std::int32_t) std::floor(rawSy / 14.0));
                    if (biteHash < rate * 0.18) continue;
                }

                bool glassBroken = false;
                bool isRepeatSlice = false;
                bool isVoidHole = false;
                if (drop > 0.06)
                {
                    const std::int32_t blkX = (std::int32_t) std::floor(rawSx / 28.0);
                    const std::int32_t blkY = (std::int32_t) std::floor(rawSy / 20.0);
                    const double staticChunk = hash2(blkX * 7 + 3, blkY * 11 + 5);
                    const double blinkWave = hash2(blkX * 13 + dropTick, blkY * 17 + 9);
                    const bool isStaticDrop = staticChunk < drop * 0.24;
                    const bool isBlinkDrop = blinkWave < drop * 0.14;

                    if (gBay > 0 && (staticChunk < drop * 0.56 || isBlinkDrop))
                    {
                        glassBroken = true;
                        if (m == 0) continue;
                    }
                    else if (m == MAT_PAINT && (isStaticDrop || isBlinkDrop) && !anyEdge && !isStructFrame)
                    {
                        if (fill == 0)
                            isVoidHole = true;
                        else
                        {
                            const int repBi = by0 * BW + clampi(bx0 - 14, 0, BW - 1);
                            if (scene.mat[(size_t) repBi] > 0 && scene.mat[(size_t) repBi] != MAT_WELL)
                            {
                                bi = repBi;
                                isRepeatSlice = true;
                            }
                        }
                    }
                }

                if (isVoidHole)
                {
                    const bool holeRim = ((c + r) % 3 == 0) && scene.seam[(size_t) bi] > 0.10f;
                    if (holeRim)
                        setCell(idx, CH_COLON, (double) jsRound(112.0 * exposure), (double) jsRound(52.0 * exposure), (double) jsRound(28.0 * exposure), 13, 13, 13, 0, cShape);
                    else
                        setCell(idx, CH_SPACE, 13, 13, 13, 13, 13, 13, 0, cShape);
                    continue;
                }

                const std::uint8_t solidM = scene.mat[(size_t) bi];
                const bool showGlass = gBay > 0 && !glassBroken;

                if (solidM == 0 && showGlass)
                {
                    const double gu = scene.glassU[(size_t) bi], gv = scene.glassV[(size_t) bi];
                    const double diag = std::sin(gu * 6.5 - gv * 4.2 + 0.6);
                    const double glint = smoothstep(0.46, 0.92, diag) * (1.0 - highCut * 0.65);
                    const double grime = clamp(highCut * 0.65 + loss * 0.28);
                    double skyR = 13.0, skyG = 13.0, skyB = 13.0, skyLum = 0.0, skySun = 0.0;
                    evalSky(rawSx, rawSy, sunX, sunY, fx, t, skyR, skyG, skyB, skyLum, skySun);

                    double grR = mix(skyR * 0.86 + 24.0, 158.0, grime * 0.56) + glint * 108.0;
                    double grG = mix(skyG * 0.82 + 30.0, 142.0, grime * 0.56) + glint * 98.0;
                    double grB = mix(skyB * 0.78 + 38.0, 110.0, grime * 0.56) + glint * 76.0;

                    const bool crackLine = drop > 0.15 && std::abs(std::sin(gu * 18.0 + gv * 22.0) + std::cos(gu * 11.0 - gv * 19.0)) < 0.16 * drop;
                    if (crackLine) { grR = 250.0; grG = 234.0; grB = 198.0; }

                    const double sillMoss = smoothstep(0.22, 0.0, gv) * loss;
                    if (sillMoss > 0.06)
                    {
                        grR = mix(grR, 108.0, sillMoss * 0.72);
                        grG = mix(grG, 148.0, sillMoss * 0.72);
                        grB = mix(grB, 56.0, sillMoss * 0.72);
                    }

                    if (keep == 1 && grime < 0.22 && !crackLine && sillMoss < 0.15) continue;

                    grR = clamp(grR * exposure, 0.0, 255.0);
                    grG = clamp(grG * exposure, 0.0, 255.0);
                    grB = clamp(grB * exposure, 0.0, 255.0);
                    const double dotL = clamp((0.299 * grR + 0.587 * grG + 0.114 * grB) / 235.0);
                    const std::uint8_t glyph = crackLine
                        ? (((c + r) & 1) ? CH_SLASH : CH_BSLASH)
                        : rampIdx(GLASS_RAMP, clamp(dotL * (0.76 + grime * 0.22)));
                    const double dotGain = 0.34 + grime * 0.10;
                    const int dotStep = jsRound(clamp(0.32 + dotL * 0.60) * (DOT_STEPS - 1));
                    setCell(idx, glyph, grR, grG, grB,
                            13.0 + (grR - 13.0) * dotGain, 13.0 + (grG - 13.0) * dotGain, 13.0 + (grB - 13.0) * dotGain,
                            dotStep, cShape);
                    continue;
                }

                const double hx = scene.px[(size_t) bi], hy = scene.py[(size_t) bi], hz = scene.pz[(size_t) bi];
                (void) hz;
                const double nnx = scene.nx[(size_t) bi], nny = scene.ny[(size_t) bi], nnz = scene.nz[(size_t) bi];
                const double occ = scene.ao[(size_t) bi];
                const double seamVal = scene.seam[(size_t) bi];

                const double ndlRaw = nnx * lx + nny * ly + nnz * lz;
                const double ndl = std::max(0.0, ndlRaw);
                const double rakingWrap = clamp((ndlRaw + 0.22) / 1.22);
                const double fillL = std::max(0.0, nnx * fLx + nny * fLy + nnz * fLz);
                const double hVx = lx + vx0, hVy = ly + vy0, hVz = lz + vz0;
                double hVl = std::hypot(hVx, hVy, hVz);
                if (hVl == 0.0) hVl = 1.0;
                const double spec = std::pow(std::max(0.0, (nnx * hVx + nny * hVy + nnz * hVz) / hVl), 14.0) * (1.0 - loss * 0.65 - bits * 0.35);
                const double fresnel = std::pow(std::max(0.0, 1.0 - std::abs(nnx * vx0 + nny * vy0 + nnz * vz0)), 2.3);

                const double creaseBand = smoothstep(0.66, 0.76, hy) * (1.0 - smoothstep(0.84, 0.96, hy)) * 0.26;
                const double underDark = smoothstep(0.26, 0.54, hy);

                double shade = clamp((0.14 + 0.66 * ndl + 0.14 * rakingWrap + 0.24 * fillL + creaseBand) * (0.64 + 0.36 * underDark) * occ);
                if (quantSteps > 0)
                    shade = (double) jsRound(shade * quantSteps) / (double) quantSteps;

                const double topZone = ear == 1
                    ? 0.88
                    : clamp(std::max(0.0, nny) * 1.05 + smoothstep(0.72, 1.32, hy) * 0.92);
                const double bField = scene.bleachN[(size_t) bi];
                const double bStep = std::floor((bField * 0.74 + topZone * 0.48) * 5.0) / 5.0;
                const double blockyBleach = bits > 0.04
                    ? smoothstep(0.60 - bits * 0.48, 0.68 - bits * 0.44, bStep) * bits * clamp(topZone * 1.28)
                    : 0.0;
                const double smoothBleach = clamp(loss * 0.58 * topZone * (0.45 + 0.72 * bField));
                const double bleachAmt = clamp(std::max(blockyBleach * 1.25, smoothBleach));

                const double streakX = std::floor(hx * 11.0) * 0.1 + hx * 4.5;
                const double rainStreak = smear > 0.06
                    ? smoothstep(0.46, 0.76, noise2(streakX * 2.8, hy * (1.2 - smear * 0.65))) * smear * smoothstep(1.36, 0.34, hy)
                    : 0.0;
                const double rField = (double) scene.rustN[(size_t) bi] + seamVal * 0.42 + rainStreak * 0.34 - smoothstep(1.18, 1.44, hy) * 0.24;
                const double rustThresh = 0.82 - bits * 0.54 - loss * 0.10;
                const double rustAmt = (bits > 0.04 || rainStreak > 0.12)
                    ? smoothstep(rustThresh, rustThresh + 0.13, rField) * clamp(bits * 1.08 + rainStreak * 0.72)
                    : 0.0;

                const double dampZone = ear == 1
                    ? 0.56
                    : clamp(
                        smoothstep(0.68, 0.28, hy) * 1.05
                        + seamVal * 0.38
                        + smoothstep(1.39, 1.50, hy) * 0.48
                        + smoothstep(0.85, 0.91, hy) * smoothstep(0.95, 0.90, hy) * 0.55);
                const double mField = (double) scene.mossN[(size_t) bi] + dampZone * 0.48 + rainStreak * 0.16;
                const double mossAmt = loss > 0.05
                    ? smoothstep(0.88 - loss * 0.56, 0.98 - loss * 0.52, mField) * clamp(loss * 1.18) * clamp(dampZone * 1.25)
                    : 0.0;

                const double hoodDist = std::hypot((hx - 1.66) * 0.92, (hy - 0.80) * 2.1);
                const double scorchZone = std::exp(-(hoodDist * hoodDist) * 1.65) * (hx > 0.85 ? 1.0 : 0.0);
                const double scorch = drive > 0.04
                    ? clamp(scorchZone * drive * (0.65 + 0.55 * (double) scene.rustN[(size_t) bi]) * 1.35)
                    : 0.0;

                double ir = 0.0, ig = 0.0, ib = 0.0;
                std::uint8_t glyph = CH_SPACE;
                double dotGain = 0.28;

                if (solidM == MAT_HEADLIGHT)
                {
                    const double sputter = (drop > 0.18 && std::sin(t * OMEGA * 5.0 + 0.7) > (1.0 - drop * 0.72)) ? 0.22 : 1.0;
                    const double hBright = clamp((1.0 - highCut * 0.40) * sputter * (0.90 + 0.10 * std::sin(t * OMEGA * 2.0)));
                    ir = 255.0 * hBright; ig = 238.0 * hBright; ib = 166.0 * hBright;
                    glyph = hBright > 0.45 ? CH_AT : CH_O;
                    dotGain = 0.62;
                    gCarProtect[idx] = 2;
                }
                else if (solidM == MAT_TAILLIGHT)
                {
                    const double tBright = clamp((0.92 - highCut * 0.30 + drive * 0.22) * (0.92 + 0.08 * std::sin(t * OMEGA * 2.0 + 1.2)));
                    ir = 255.0 * tBright; ig = 72.0 * tBright; ib = 60.0 * tBright;
                    glyph = tBright > 0.5 ? CH_HASH : CH_PLUS;
                    dotGain = 0.42;
                    gCarProtect[idx] = 2;
                }
                else if (solidM == MAT_INTERIOR)
                {
                    const double intLum = clamp(0.20 + 0.42 * shade);
                    ir = 56.0 + 64.0 * intLum; ig = 50.0 + 52.0 * intLum; ib = 46.0 + 44.0 * intLum;
                    if (showGlass)
                    {
                        const double grime = clamp(highCut * 0.62 + loss * 0.28);
                        const double diag = std::sin((double) scene.glassU[(size_t) bi] * 6.5 - (double) scene.glassV[(size_t) bi] * 4.2 + 0.6);
                        const double glint = smoothstep(0.50, 0.92, diag) * (1.0 - highCut * 0.6);
                        ir = mix(ir, 146.0, grime * 0.55) + glint * 92.0;
                        ig = mix(ig, 134.0, grime * 0.55) + glint * 84.0;
                        ib = mix(ib, 108.0, grime * 0.55) + glint * 66.0;
                    }
                    glyph = rampIdx(BODY_RAMP, clamp(0.22 + intLum * 0.55));
                    dotGain = 0.22;
                }
                else if (solidM == MAT_CHROME || solidM == MAT_ROOFRACK)
                {
                    const double cLum = clamp(0.42 + 0.56 * shade + spec * 0.85);
                    const double pit = clamp(rustAmt * 0.8 + bits * 0.32);
                    ir = mix(240.0 * cLum + 22.0, 218.0 * cLum + 22.0, pit);
                    ig = mix(226.0 * cLum + 18.0, 106.0 * cLum + 12.0, pit);
                    ib = mix(196.0 * cLum + 16.0, 50.0 * cLum + 8.0, pit);
                    if (mossAmt > 0.14 && solidM == MAT_ROOFRACK)
                    {
                        ir = mix(ir, 110.0 * (0.5 + 0.6 * shade), mossAmt * 0.68);
                        ig = mix(ig, 152.0 * (0.5 + 0.6 * shade), mossAmt * 0.68);
                        ib = mix(ib, 60.0 * (0.5 + 0.6 * shade), mossAmt * 0.68);
                    }
                    glyph = solidM == MAT_ROOFRACK
                        ? (cLum > 0.6 ? CH_EQ : CH_DASH)
                        : rampIdx(CHROME_RAMP, clamp(0.32 + cLum * 0.68));
                    dotGain = 0.30;
                    if (pan == PAN_BUMPER || solidM == MAT_ROOFRACK) gCarProtect[idx] = 1;
                }
                else if (solidM == MAT_GRILLE || solidM == MAT_TRIM)
                {
                    const double gLum = clamp(0.22 + 0.48 * shade);
                    ir = 74.0 * gLum + 22.0; ig = 70.0 * gLum + 20.0; ib = 66.0 * gLum + 18.0;
                    glyph = solidM == MAT_GRILLE ? (((r & 1) == 0) ? CH_EQ : CH_DASH) : rampIdx(BODY_RAMP, gLum);
                    dotGain = 0.24;
                }
                else
                {
                    const double sunKiss = clamp(ndl * 0.88 + spec * 1.05 + creaseBand * 1.4) * (1.0 - highCut * 0.42);
                    double pr = (52.0 + 126.0 * shade) + 92.0 * sunKiss;
                    double pg = (84.0 + 124.0 * shade) + 58.0 * sunKiss;
                    double pb = (92.0 + 116.0 * shade) - 14.0 * sunKiss;

                    const double seamDark = 1.0 - seamVal * 0.48;
                    pr *= seamDark; pg *= seamDark; pb *= seamDark;

                    if (bleachAmt > 0.01)
                    {
                        const double chalkLum = 0.84 + 0.28 * shade;
                        pr = mix(pr, 252.0 * chalkLum, bleachAmt * 0.94);
                        pg = mix(pg, 242.0 * chalkLum, bleachAmt * 0.94);
                        pb = mix(pb, 214.0 * chalkLum, bleachAmt * 0.94);
                    }
                    if (rustAmt > 0.01)
                    {
                        const double edgeHot = smoothstep(0.0, 0.42, rustAmt) * (1.0 - smoothstep(0.55, 1.0, rustAmt));
                        const double rr = (206.0 + 64.0 * edgeHot) * (0.58 + 0.54 * shade) + 34.0;
                        const double rg = (84.0 + 56.0 * edgeHot) * (0.58 + 0.54 * shade) + 18.0;
                        const double rb = (30.0 + 22.0 * edgeHot) * (0.58 + 0.54 * shade) + 10.0;
                        const double rMix = rustAmt * (0.92 - bleachAmt * 0.34);
                        pr = mix(pr, rr, rMix);
                        pg = mix(pg, rg, rMix);
                        pb = mix(pb, rb, rMix);
                    }
                    if (mossAmt > 0.01)
                    {
                        const double lichen = smoothstep(0.58, 0.88, (double) scene.mossN[(size_t) bi]);
                        const double mr = mix(106.0, 182.0, lichen) * (0.58 + 0.56 * shade) + 22.0;
                        const double mg = mix(168.0, 214.0, lichen) * (0.58 + 0.56 * shade) + 30.0;
                        const double mb = mix(58.0, 90.0, lichen) * (0.58 + 0.56 * shade) + 14.0;
                        pr = mix(pr, mr, mossAmt * 0.90);
                        pg = mix(pg, mg, mossAmt * 0.90);
                        pb = mix(pb, mb, mossAmt * 0.90);
                    }
                    if (scorch > 0.02)
                    {
                        const double blister = smoothstep(0.26, 0.80, scorch);
                        const double pulse = 0.88 + 0.12 * std::sin(t * OMEGA * 2.0 + hx * 4.0);
                        pr = mix(pr * (1.0 - scorch * 0.36), 255.0 * pulse, blister * 0.86);
                        pg = mix(pg * (1.0 - scorch * 0.52), 92.0 * pulse, blister * 0.76);
                        pb = mix(pb * (1.0 - scorch * 0.46), 124.0 * pulse, blister * 0.60);
                    }
                    ir = pr; ig = pg; ib = pb;
                    if (pan == PAN_PILLAR || pan == PAN_ROOF || nearArch) gCarProtect[idx] = 1;
                    dotGain = 0.39 + 0.08 * shade;
                }

                const double bayer = (double) BAYER4[bRow + (c & 3)];
                const double ditherBias = (bayer - 0.5) * (0.08 + 0.20 * dither);
                bool isPit = false;
                if (dither > 0.05)
                {
                    const double pit = hash2(c * 3 + 5, r * 5 + 7);
                    if (pit < dither * 0.22)
                    {
                        ir = mix(ir, 232.0, 0.40 * dither);
                        ig = mix(ig, 214.0, 0.40 * dither);
                        ib = mix(ib, 176.0, 0.40 * dither);
                        isPit = true;
                    }
                }

                if (alias > 0.22 && anyEdge)
                {
                    ir = std::min(255.0, ir + 58.0 * alias);
                    ig = std::min(255.0, ig + 44.0 * alias);
                    ib = std::min(255.0, ib + 26.0 * alias);
                }

                double rimHit = 0.0;
                if (reso > 0.05)
                {
                    const double rim = clamp(fresnel * 1.15 + seamVal * 0.78 + (anyEdge ? 0.96 : 0.0)) * reso;
                    if (rim > 0.16)
                    {
                        rimHit = clamp(rim * 0.88);
                        ir = mix(ir, 255.0, rimHit);
                        ig = mix(ig, 206.0, rimHit * 0.92);
                        ib = mix(ib, 70.0, rimHit * 0.82);
                    }
                }

                if (highCut > 0.06)
                {
                    const double slopeK = clamp(0.65 + slope * 0.16, 0.65, 1.35);
                    const double topDim = smoothstep(0.50, 1.44, hy) * highCut * 0.24 * slopeK;
                    ir = mix(ir, 92.0, topDim);
                    ig = mix(ig, 84.0, topDim);
                    ib = mix(ib, 72.0, topDim);
                }

                if (lowCut > 0.05)
                {
                    const double slopeK = clamp(0.65 + slope * 0.22, 0.65, 1.5);
                    const double lowVeil = clamp((0.32 + lowCut * 0.50 - hy) * 2.1 * slopeK) * lowCut;
                    if (lowVeil > 0.02)
                    {
                        ir = mix(ir, 204.0, lowVeil * 0.56);
                        ig = mix(ig, 196.0, lowVeil * 0.56);
                        ib = mix(ib, 176.0, lowVeil * 0.56);
                    }
                }

                if (isRepeatSlice)
                {
                    ir = mix(ir, 255.0, 0.28); ig = mix(ig, 128.0, 0.28); ib = mix(ib, 74.0, 0.28);
                }

                if (keep == 1)
                {
                    const double wearHere = clamp(rustAmt * 1.15 + mossAmt * 1.05 + bleachAmt * 0.85 + scorch + (isRepeatSlice ? 0.65 : 0.0));
                    if (wearHere < 0.24)
                    {
                        setCell(idx, CH_SPACE, 13, 13, 13, 13, 13, 13, 0, cShape);
                        continue;
                    }
                    ir = 255.0 * wearHere; ig = 132.0 * wearHere; ib = 62.0 * wearHere;
                }

                if (stereo == 2)
                {
                    const double lumM = 0.299 * ir + 0.587 * ig + 0.114 * ib;
                    ir = lumM * 1.03; ig = lumM * 0.99; ib = lumM * 0.91;
                }
                else if (stereo == 1)
                {
                    const double lumM = 0.299 * ir + 0.587 * ig + 0.114 * ib;
                    ir = mix(ir, lumM * 1.14, 0.55); ig = mix(ig, lumM * 0.97, 0.55); ib = mix(ib, lumM * 0.78, 0.55);
                }

                const double carExp = std::max(exposure, 0.76 * exposure + 0.24);
                ir = clamp(ir * carExp, 0.0, 255.0);
                ig = clamp(ig * carExp, 0.0, 255.0);
                ib = clamp(ib * carExp, 0.0, 255.0);

                double dotL = clamp((0.299 * ir + 0.587 * ig + 0.114 * ib) / 230.0 + ditherBias);
                if (quantSteps > 0) dotL = (double) jsRound(dotL * quantSteps) / (double) quantSteps;

                if (solidM == MAT_PAINT)
                {
                    const double gVal = clamp(0.28 + dotL * 0.72);
                    if (alias > 0.35 && anyEdge)
                        glyph = ((c + r) & 1) ? CH_HASH : CH_PCT;
                    else if (isPit && !anyEdge && rimHit < 0.3)
                        glyph = ((c + r) & 1) ? CH_COLON : CH_MIDDOT;
                    else if (rainStreak > 0.44 && rustAmt > 0.25 && hy < 0.86)
                        glyph = ((c + r) & 1) ? CH_PIPE : CH_SEMI;
                    else if (rustAmt > 0.38)
                        glyph = rampIdx(RUST_RAMP, gVal);
                    else if (mossAmt > 0.38)
                        glyph = rampIdx(MOSS_RAMP, gVal);
                    else
                        glyph = rampIdx(BODY_RAMP, gVal);
                }

                const int dotStep = jsRound(clamp(0.42 + std::pow(dotL, 0.62) * 0.56) * (DOT_STEPS - 1));
                setCell(idx, glyph, ir, ig, ib,
                        13.0 + (ir - 13.0) * dotGain, 13.0 + (ig - 13.0) * dotGain, 13.0 + (ib - 13.0) * dotGain,
                        dotStep, cShape);
            }
        }

        // 3B. 3D Wheels
        for (int r = rMin; r <= rMax; ++r)
        {
            const int rowOff = r * COLS;
            const int bRow = (r & 3) << 2;
            const double sy = (r + 0.5) * cellH;

            for (int c = cMin; c <= cMax; ++c)
            {
                const int idx = rowOff + c;
                const double sx = (c + 0.5) * cellW;
                const double srcY = sy - wheelSinkY;

                int bestBi = -1;
                int bestPri = 0;
                for (int tp = 0; tp < 5; ++tp)
                {
                    const int bx = (int) std::floor(((sx + tapX[tp]) / 1120.0) * BW);
                    const int by = (int) std::floor(((srcY + tapY[tp]) / 512.0) * BH);
                    if (bx < 0 || bx >= BW || by < 0 || by >= BH) continue;
                    const int tbi = by * BW + bx;
                    const int pri = wheelPriority(scene.wMat[(size_t) tbi]);
                    if (pri > bestPri) { bestPri = pri; bestBi = tbi; }
                }
                if (bestBi < 0) continue;

                const std::uint8_t wm = scene.wMat[(size_t) bestBi];
                const double tiltOff = (580.0 - sx) * bodyTiltSlope;
                const double bodySrcY = sy - (bodySagBase + tiltOff + shudderY);
                const int bxC = (int) std::floor((sx / 1120.0) * BW);
                const int bby = (int) std::floor((bodySrcY / 512.0) * BH);
                if (bxC >= 0 && bxC < BW && bby >= 0 && bby < BH)
                {
                    const size_t bbi = (size_t) (bby * BW + bxC);
                    if (scene.mat[bbi] > 0 && scene.mat[bbi] != MAT_WELL && scene.pz[bbi] < -0.66f) continue;
                }

                const double hx = scene.wPx[(size_t) bestBi], hy = scene.wPy[(size_t) bestBi], hz = scene.wPz[(size_t) bestBi];
                const double nnx = scene.wNx[(size_t) bestBi], nny = scene.wNy[(size_t) bestBi], nnz = scene.wNz[(size_t) bestBi];
                const double ndl = std::max(0.0, nnx * lx + nny * ly + nnz * lz);
                const double fillL = std::max(0.0, nnx * fLx + nny * fLy + nnz * fLz);
                const double shade = clamp(0.20 + 0.72 * ndl + 0.24 * fillL);

                const double mossClimb = clamp((0.26 + loss * 0.28 - hy) * 4.2) * loss;
                const double dirtMoss = (wm == MAT_HUBCAP ? 0.18 : wm == MAT_RIM ? 0.44 : 0.92)
                    * smoothstep(0.36, 0.74, fbm3(hx * 4.5, hy * 5.0, hz * 4.0) + mossClimb * 0.68) * loss;

                double ir = 0.0, ig = 0.0, ib = 0.0, dotGain = 0.38;
                std::uint8_t glyph = CH_SPACE;
                if (wm == MAT_TIRE)
                {
                    const double wCx = hx > 0.0 ? 1.38 : -1.24;
                    const double tread = 0.84 + 0.16 * std::sin(std::atan2(hy - 0.355, hx - wCx) * 20.0);
                    const double lum = clamp((0.26 + 0.46 * shade) * tread);
                    ir = 52.0 + 74.0 * lum; ig = 50.0 + 70.0 * lum; ib = 48.0 + 64.0 * lum;
                    glyph = rampIdx(BODY_RAMP, clamp(0.28 + lum * 0.46));
                    dotGain = 0.38;
                    gCarProtect[idx] = hy > 0.16 ? 2 : 1;
                }
                else if (wm == MAT_RIM)
                {
                    const double wCx = hx > 0.0 ? 1.38 : -1.24;
                    const double ang = std::atan2(hy - 0.355, hx - wCx);
                    const double rad = std::hypot(hx - wCx, hy - 0.355);
                    const double slots = (std::cos(ang * 5.0) > 0.32 && rad > 0.13 && rad < 0.20) ? 0.28 : 1.0;
                    const double lum = clamp((0.46 + 0.56 * shade) * slots);
                    const double rOx = bits * 0.64;
                    ir = mix(194.0 * lum + 24.0, 222.0 * lum + 24.0, rOx);
                    ig = mix(188.0 * lum + 24.0, 102.0 * lum + 14.0, rOx);
                    ib = mix(176.0 * lum + 22.0, 48.0 * lum + 10.0, rOx);
                    glyph = slots < 0.5 ? CH_COLON : rampIdx(CHROME_RAMP, clamp(0.38 + lum * 0.62));
                    dotGain = 0.42;
                    gCarProtect[idx] = 2;
                }
                else
                {
                    const double spec = std::pow(clamp(nnx * (lx + vx0) * 0.5 + nny * (ly + vy0) * 0.5 + nnz * (lz + vz0) * 0.5), 10.0);
                    const double lum = clamp(0.56 + 0.46 * shade + spec * 0.68);
                    const double rPit = bits * 0.48;
                    ir = mix(250.0 * lum + 16.0, 228.0 * lum + 18.0, rPit);
                    ig = mix(230.0 * lum + 14.0, 124.0 * lum + 14.0, rPit);
                    ib = mix(196.0 * lum + 12.0, 62.0 * lum + 10.0, rPit);
                    glyph = lum > 0.78 ? CH_AT : (lum > 0.55 ? CH_DOLLAR : CH_PCT);
                    dotGain = 0.48;
                    gCarProtect[idx] = 2;
                }

                if (dirtMoss > 0.08)
                {
                    ir = mix(ir, 102.0 * (0.5 + 0.6 * shade), dirtMoss * 0.72);
                    ig = mix(ig, 142.0 * (0.5 + 0.6 * shade), dirtMoss * 0.72);
                    ib = mix(ib, 54.0 * (0.5 + 0.6 * shade), dirtMoss * 0.72);
                }
                if (lowCut > 0.05)
                {
                    const double mAmt = clamp((0.36 + lowCut * 0.36 - hy) * 2.4) * lowCut;
                    ir = mix(ir, 200.0, mAmt * 0.52); ig = mix(ig, 192.0, mAmt * 0.52); ib = mix(ib, 174.0, mAmt * 0.52);
                }
                if (keep == 1 && dirtMoss < 0.25 && bits < 0.3) continue;

                if (stereo == 2)
                {
                    const double lumM = 0.299 * ir + 0.587 * ig + 0.114 * ib;
                    ir = lumM * 1.03; ig = lumM * 0.99; ib = lumM * 0.91;
                }

                const double wExp = std::max(exposure, 0.80 * exposure + 0.16);
                ir = clamp(ir * wExp, 0.0, 255.0);
                ig = clamp(ig * wExp, 0.0, 255.0);
                ib = clamp(ib * wExp, 0.0, 255.0);

                const double bayer = (double) BAYER4[bRow + (c & 3)];
                double dotL = clamp((0.299 * ir + 0.587 * ig + 0.114 * ib) / 235.0 + (bayer - 0.5) * 0.08);
                if (quantSteps > 0) dotL = (double) jsRound(dotL * quantSteps) / (double) quantSteps;

                const int dotStep = jsRound(clamp(0.36 + std::pow(dotL, 0.66) * 0.62) * (DOT_STEPS - 1));
                gIsCar[idx] = 1;
                setCell(idx, glyph, ir, ig, ib,
                        13.0 + (ir - 13.0) * dotGain, 13.0 + (ig - 13.0) * dotGain, 13.0 + (ib - 13.0) * dotGain,
                        dotStep, cShape);
            }
        }

        // PASS 4: Whip Antenna
        {
            const double ax0 = scene.anchors.antennaBase[0];
            const double ay0 = scene.anchors.antennaBase[1] + bodySagBase + (580.0 - ax0) * bodyTiltSlope + shudderY;
            const double bend = jitter * 34.0 + std::sin(windPhase + 1.1) * (2.2 + jitter * 4.0);
            const double ax1 = scene.anchors.antennaTop[0] - bend;
            const double ay1 = scene.anchors.antennaTop[1] + bodySagBase + jitter * 16.0 + (580.0 - ax0) * bodyTiltSlope;
            const double aCol[3]  = { (double) jsRound(228.0 * exposure), (double) jsRound(212.0 * exposure), (double) jsRound(186.0 * exposure) };
            const double aDark[3] = { (double) jsRound(156.0 * exposure), (double) jsRound(142.0 * exposure), (double) jsRound(122.0 * exposure) };
            drawAsciiAntenna(ax0, ay0, (ax0 + ax1) * 0.5 + bend * 0.25, (ay0 + ay1) * 0.5, ax1, ay1, aDark, aCol);
        }

        // PASS 5: Rising Engine-Bay Heat Plumes
        if (drive > 0.08)
        {
            const double hX = scene.anchors.hoodMid[0];
            const double hY = scene.anchors.hoodMid[1] + bodySagBase;
            for (int s = 0; s < 3; ++s)
            {
                const double baseOff = (s - 1) * 32.0;
                const int knots = 10;
                for (int k = 0; k < knots; ++k)
                {
                    double u = std::fmod(((double) k / knots) + (t / 8.0) * 2.0 + s * 0.33, 1.0);
                    if (u < 0.0) u += 1.0;
                    const double wx = hX + baseOff + std::sin(u * PI * 3.0 + s * 2.1) * (6.0 + u * 10.0) + u * 18.0;
                    const double wy = hY - 6.0 - u * (34.0 + drive * 48.0);
                    if (wy < 54.0) continue;
                    const int c = (int) std::floor(wx / cellW);
                    const int r = (int) std::floor(wy / cellH);
                    if (c < 0 || c >= COLS || r < 3 || r >= ROWS) continue;
                    const int idx = r * COLS + c;
                    if (gIsCar[idx]) continue;
                    const double fade = std::sin(u * PI) * drive * (0.82 - 0.14 * std::abs(s - 1));
                    if (fade < 0.16) continue;
                    const double ir = clamp((double) jsRound((234.0 * fade + 46.0) * exposure), 0.0, 255.0);
                    const double ig = clamp((double) jsRound((108.0 * fade + 28.0) * exposure), 0.0, 255.0);
                    const double ib = clamp((double) jsRound((84.0 * fade + 24.0) * exposure), 0.0, 255.0);
                    const std::uint8_t glyph = fade > 0.45 ? CH_TILDE : (fade > 0.28 ? CH_COLON : CH_MIDDOT);
                    const int dotStep = jsRound(clamp(0.20 + fade * 0.45) * (DOT_STEPS - 1));
                    setCell(idx, glyph, ir, ig, ib, 13.0 + (ir - 13.0) * 0.22, 13.0 + (ig - 13.0) * 0.22, 13.0 + (ib - 13.0) * 0.22, dotStep, 0);
                }
            }
        }

        // PASS 6: Foreground Organic Tall Grass Clumps & Seed Plumes
        const double fgDark[3] = { (double) jsRound(26.0 * exposure), (double) jsRound(34.0 * exposure), (double) jsRound(20.0 * exposure) };
        const double fgMid[3] = {
            clamp((double) jsRound((46.0 + 24.0 * loss + 12.0 * lowCut) * exposure), 0.0, 255.0),
            clamp((double) jsRound((62.0 + 34.0 * loss + 12.0 * lowCut) * exposure), 0.0, 255.0),
            clamp((double) jsRound((28.0 + 14.0 * loss + 10.0 * lowCut) * exposure), 0.0, 255.0),
        };
        const double fgRim[3] = {
            clamp((double) jsRound((192.0 + 54.0 * reso) * exposure), 0.0, 255.0),
            clamp((double) jsRound((144.0 + 52.0 * reso) * exposure), 0.0, 255.0),
            clamp((double) jsRound((52.0 + 20.0 * reso) * exposure), 0.0, 255.0),
        };

        for (const auto& bl : meadow.fgBlades)
        {
            if (!bl.plume && (bl.idxInClump % 2) == 1) continue;
            if (bl.lossExtra > 0.58 + loss * 0.34) continue;

            const double swayAmp = (4.5 + 4.2 * speed) * (bl.band == 2 ? 1.15 : 0.85);
            const double sway = std::sin(t * OMEGA * bl.freqMul + bl.phase + bl.x * 0.012) * swayAmp;
            const double h = bl.baseH * (1.0 + loss * 0.36);
            const double x1 = bl.x + bl.lean + sway;
            const double y1 = bl.yBase - h + bl.droop;
            const double xc = bl.x + bl.lean * 0.36 + sway * 0.42;
            const double yc = bl.yBase - h * 0.68;

            double hlRim[3];
            const double* rimCol = fgRim;
            bool isLit = bl.isLitBlade;
            if (bl.x > scene.anchors.headlamp[0] - 12.0 && highCut < 0.85)
            {
                const double hlBoost = 1.0 - highCut * 0.55;
                isLit = true;
                hlRim[0] = clamp((double) jsRound((248.0 * hlBoost + 28.0) * exposure), 0.0, 255.0);
                hlRim[1] = clamp((double) jsRound((202.0 * hlBoost + 22.0) * exposure), 0.0, 255.0);
                hlRim[2] = clamp((double) jsRound((88.0 * hlBoost + 14.0) * exposure), 0.0, 255.0);
                rimCol = hlRim;
            }
            drawAsciiBlade(bl.x, bl.yBase, xc, yc, x1, y1, fgDark, fgMid, rimCol, isLit, bl.plume, true, true, dither);
        }

        // PASS 7: Drifting Backlit Dusk Dust & Spores
        const int moteCount = std::min((int) meadow.motes.size(), jsRound(14.0 + dither * 44.0 + loss * 10.0));
        for (int k = 0; k < moteCount; ++k)
        {
            const auto& mt = meadow.motes[(size_t) k];
            double mx = std::fmod(mt.x0 + (t / 8.0) * 140.0 * (mt.warm ? 1.0 : 2.0), 1120.0);
            mx = std::fmod(mx + 1120.0, 1120.0);
            const double my = mt.y0 + std::sin(t * OMEGA + mt.phase) * mt.amp;
            if (my < 52.0 || my > 496.0) continue;
            const int c = (int) std::floor(mx / cellW);
            const int r = (int) std::floor(my / cellH);
            if (c < 0 || c >= COLS || r < 3 || r >= ROWS) continue;
            const int idx = r * COLS + c;
            if (gIsCar[idx]) continue;
            const double twinkle = 0.54 + 0.46 * std::sin(t * OMEGA * 2.0 + mt.phase);
            const double ir = mt.warm ? clamp((double) jsRound(250.0 * twinkle * exposure), 0.0, 255.0) : clamp((double) jsRound(224.0 * twinkle * exposure), 0.0, 255.0);
            const double ig = mt.warm ? clamp((double) jsRound(200.0 * twinkle * exposure), 0.0, 255.0) : clamp((double) jsRound(216.0 * twinkle * exposure), 0.0, 255.0);
            const double ib = mt.warm ? clamp((double) jsRound(96.0 * twinkle * exposure), 0.0, 255.0)  : clamp((double) jsRound(192.0 * twinkle * exposure), 0.0, 255.0);
            const std::uint8_t glyph = (mt.size > 1.7 && twinkle > 0.78) ? CH_STAR : (k % 2 == 0 ? CH_MIDDOT : CH_DOT);
            const int dotStep = jsRound(clamp(0.18 + twinkle * 0.30) * (DOT_STEPS - 1));
            setCell(idx, glyph, ir, ig, ib, 13.0 + (ir - 13.0) * 0.20, 13.0 + (ig - 13.0) * 0.20, 13.0 + (ib - 13.0) * 0.20, dotStep, 0);
        }

        // PASS 8: Ground-Mist ASCII-Halftone Veil Over Grass Roots
        if (lowCut > 0.08)
        {
            const double slopeSharp = clamp(0.75 + slope * 0.25, 0.75, 1.6);
            const double yTop = std::max(354.0, std::floor(434.0 - lowCut * 74.0));
            const int r0 = std::max(3, (int) std::floor(yTop / cellH));
            const int r1 = std::min(ROWS - 2, (int) std::floor(492.0 / cellH));

            for (int r = r0; r <= r1; ++r)
            {
                const double sy = (r + 0.5) * cellH;
                const double vBand = smoothstep(yTop, yTop + 56.0 / slopeSharp, sy) * (1.0 - smoothstep(454.0, 494.0, sy));
                if (vBand < 0.05) continue;
                const int rowOff = r * COLS;
                const int bRow = (r & 3) << 2;

                for (int c = 0; c < COLS; ++c)
                {
                    const int idx = rowOff + c;
                    if (gCarProtect[idx] >= 2) continue;
                    const double sx = (c + 0.5) * cellW;
                    const double mN = fbm2(sx * 0.0085 - std::sin(t * OMEGA) * 0.25, sy * 0.030 + 2.2);
                    const double mDens = clamp((mN - 0.38) * 1.32) * vBand * lowCut;
                    if (mDens < 0.16) continue;

                    const int o3 = idx * 3;
                    const double blend = clamp(mDens * (gIsCar[idx] ? 0.30 : 0.48));
                    const double mR = 202.0 * exposure;
                    const double mG = 194.0 * exposure;
                    const double mB = 178.0 * exposure;

                    const double ir = mix((double) grid.ink[o3], mR, blend);
                    const double ig = mix((double) grid.ink[o3 + 1], mG, blend);
                    const double ib = mix((double) grid.ink[o3 + 2], mB, blend);
                    const double dr = mix((double) grid.dot[o3], 13.0 + (mR - 13.0) * 0.34, blend);
                    const double dg = mix((double) grid.dot[o3 + 1], 13.0 + (mG - 13.0) * 0.34, blend);
                    const double db = mix((double) grid.dot[o3 + 2], 13.0 + (mB - 13.0) * 0.34, blend);

                    std::uint8_t glyph = grid.glyph[idx];
                    if (glyph == CH_SPACE && (double) BAYER4[bRow + (c & 3)] < mDens * 0.72)
                        glyph = rampIdx(MIST_RAMP, clamp(mDens * 0.80));
                    const int dotStep = std::max((int) grid.dotStep[idx], jsRound(clamp(0.24 + mDens * 0.48) * (DOT_STEPS - 1)));
                    setCell(idx, glyph, ir, ig, ib, dr, dg, db, dotStep, grid.dotShape[idx]);
                }
            }
        }

        return grid;
    }

private:
    static void evalSky(double sx, double sy, double sunX, double sunY, const Fx& fx, double t,
                        double& outR, double& outG, double& outB, double& outLum, double& outSun)
    {
        using namespace detail;
        if (sy < 40.0) { outR = 13.0; outG = 13.0; outB = 13.0; outLum = 0.0; outSun = 0.0; return; }

        const double highCut = fx.highCut, drive = fx.drive, reso = fx.reso, lowCut = fx.lowCut;
        const int stereo = fx.stereo, slope = fx.slope;

        const double horizonY = 308.0;
        const double headerFade = smoothstep(42.0, 106.0, sy);
        const double skyT = clamp((sy - 44.0) / (horizonY - 44.0));

        const double dSun = std::hypot(sx - sunX, sy - sunY);
        const double sunR = 39.0 - highCut * 5.0;
        const double sunCore = 1.0 - smoothstep(sunR - 4.0, sunR + 3.0, dSun);
        const double shDen = dSun / (122.0 - highCut * 22.0);
        const double sunHalo = std::exp(-(shDen * shDen)) * (0.86 + 0.14 * drive + 0.22 * reso);
        const double swX = (sx - sunX) / 560.0;
        const double swY = (sy - (sunY + 18.0)) / 145.0;
        const double sunWide = std::exp(-(swX * swX) - (swY * swY));

        const double ridgeFar = 282.0
            + 11.0 * std::sin(sx * 0.0082 + 0.7)
            + 5.0 * std::sin(sx * 0.023 - 1.1)
            + 3.0 * std::cos(sx * 0.061 + 2.3);
        const double ridgeNear = nearRidgeY(sx);

        const double dimSky = 1.0 - highCut * 0.56;
        const double zenithFade = std::pow(skyT, 1.50) * headerFade;
        double r = 13.0 + (124.0 * zenithFade + 138.0 * sunWide * headerFade) * dimSky;
        double g = 13.0 + (52.0 * std::pow(skyT, 1.88) + 92.0 * sunWide * headerFade) * dimSky;
        double b = 13.0 + (48.0 * std::pow(skyT, 1.32) * (1.0 - 0.42 * skyT) + 36.0 * sunWide * headerFade) * dimSky;

        const double cloudDrift = std::sin(t * OMEGA) * 6.0;
        if (sy > 72.0 && sy < 285.0)
        {
            const double cn = fbm2((sx + cloudDrift) * 0.0095, sy * 0.048);
            const double cloudBand = smoothstep(0.54, 0.76, cn) * smoothstep(72.0, 148.0, sy) * (1.0 - smoothstep(235.0, 285.0, sy));
            const double litCloud = clamp(0.38 + sunWide * 0.92);
            r += cloudBand * (92.0 * litCloud) * dimSky;
            g += cloudBand * (50.0 * litCloud) * dimSky;
            b += cloudBand * (32.0 * litCloud) * dimSky;
        }

        r += (255.0 - r) * clamp(sunHalo * 0.68 + sunCore * 0.96);
        g += (208.0 - g) * clamp(sunHalo * 0.54 + sunCore * 0.94);
        b += (96.0 - b) * clamp(sunHalo * 0.32 + sunCore * 0.82);
        if (sunCore > 0.25)
        {
            r = mix(r, 248.0, sunCore * 0.72);
            g = mix(g, 232.0, sunCore * 0.66);
            b = mix(b, 188.0, sunCore * 0.56);
        }

        bool isHill = false;
        if (sy > ridgeFar)
        {
            isHill = true;
            const bool inNear = sy > ridgeNear;
            const double backRim = std::exp(-std::abs(sy - ridgeFar) * 0.28) * (sunHalo + 0.12);
            const double nearRim = std::exp(-std::abs(sy - ridgeNear) * 0.26) * (0.42 + 0.58 * sunWide + reso * 0.5);
            if (inNear)
            {
                r = 22.0 + 50.0 * nearRim;
                g = 24.0 + 34.0 * nearRim;
                b = 18.0 + 15.0 * nearRim;
            }
            else
            {
                r = mix(30.0, 82.0, sunWide * 0.65) + 84.0 * backRim;
                g = mix(25.0, 48.0, sunWide * 0.65) + 50.0 * backRim;
                b = mix(26.0, 32.0, sunWide * 0.65) + 18.0 * backRim;
            }
        }

        if (sx > sunX - 20.0 && sy > sunY - 50.0 && sy < 370.0)
        {
            const double ang = std::atan2(sy - sunY, sx - sunX);
            const double shaft = std::pow(0.5 + 0.5 * std::sin(ang * 14.0 + std::sin(t * OMEGA) * 0.12), 4.0);
            const double atten = std::exp(-dSun / 460.0) * headerFade * (0.14 + 0.18 * reso) * dimSky;
            r += 245.0 * shaft * atten;
            g += 172.0 * shaft * atten;
            b += 68.0 * shaft * atten;
        }

        if (sx > 880.0 && sy > 248.0 && sy < 375.0 && highCut < 0.92)
        {
            const double dxH = sx - 892.0;
            const double dyH = sy - 294.0;
            if (dxH > 0.0)
            {
                const double halfCone = 14.0 + dxH * 0.25;
                const double across = std::abs(dyH - dxH * 0.16) / halfCone;
                if (across < 1.3)
                {
                    const double sputter = (fx.drop > 0.18 && std::sin(t * OMEGA * 5.0 + 0.7) > (1.0 - fx.drop * 0.72)) ? 0.18 : 1.0;
                    const double atten = std::exp(-dxH / std::max(45.0, 220.0 * (1.0 - highCut * 0.55))) * smoothstep(0.0, 18.0, dxH);
                    const double airBeam = atten * std::exp(-(across * across) * 2.2) * (1.0 - highCut * 0.65) * sputter * 0.42;
                    r += 250.0 * airBeam;
                    g += 198.0 * airBeam;
                    b += 84.0 * airBeam;
                }
            }
        }

        if (lowCut > 0.05 && sy > 278.0)
        {
            const double slopeK = 0.7 + slope * 0.25;
            const double mAmt = smoothstep(282.0, 340.0, sy) * lowCut * 0.42 * clamp(slopeK, 0.7, 1.5);
            r = mix(r, 178.0, mAmt);
            g = mix(g, 168.0, mAmt);
            b = mix(b, 148.0, mAmt);
        }

        if (stereo == 2)
        {
            const double lum = 0.299 * r + 0.587 * g + 0.114 * b;
            r = lum * 1.02; g = lum * 0.99; b = lum * 0.92;
        }
        else if (stereo == 1)
        {
            const double lum = 0.299 * r + 0.587 * g + 0.114 * b;
            r = mix(r, lum * 1.12, 0.55); g = mix(g, lum * 0.96, 0.55); b = mix(b, lum * 0.78, 0.55);
        }

        outR = r; outG = g; outB = b;
        outLum = clamp((0.299 * r + 0.587 * g + 0.114 * b - 13.0) / 225.0);
        outSun = isHill ? 0.0 : sunCore;
    }

    static void evalGround(double sx, double sy, double ridgeY, double sunX, const Anchors& anchors, const Fx& fx, double t,
                           double& outR, double& outG, double& outB, double& outLum)
    {
        using namespace detail;
        const double highCut = fx.highCut, lowCut = fx.lowCut, loss = fx.loss;
        const double drive = fx.drive, drop = fx.drop, reso = fx.reso;
        const int slope = fx.slope, stereo = fx.stereo;

        const double gT = clamp((sy - ridgeY) / std::max(40.0, 512.0 - ridgeY));
        const double botFade = 1.0 - smoothstep(478.0, 510.0, sy);

        const double perspZ = 1.0 / (0.12 + gT * 0.88);
        const double wx = (sx - 560.0) * perspZ * 0.015;
        const double wz = perspZ * 1.15;
        const double tuft = fbm2(wx * 3.8 + std::sin(t * OMEGA) * 0.08, wz * 2.4);

        const double sr = (sx - (sunX + 160.0)) / 520.0;
        const double sunReach = std::exp(-(sr * sr)) * (1.0 - highCut * 0.45);
        const double mossyGround = clamp(0.32 + loss * 0.55);
        double r = mix(28.0, 84.0, sunReach * (0.45 + 0.55 * tuft)) * (1.0 - 0.28 * gT);
        double g = mix(34.0, 72.0, sunReach * (0.4 + 0.6 * tuft)) * (1.0 - 0.20 * gT) + mossyGround * 22.0 * tuft;
        double b = mix(20.0, 32.0, sunReach * tuft) * (1.0 - 0.38 * gT);

        const double cg = (sy - ridgeY) / 14.0;
        const double crestGlow = std::exp(-(cg * cg)) * (0.45 + 0.55 * sunReach) * (1.0 - highCut * 0.4);
        r += 68.0 * crestGlow;
        g += 46.0 * crestGlow;
        b += 18.0 * crestGlow;

        const double shCx = 625.0 + (sy - 385.0) * 1.35;
        const double shRx = 335.0 + (sy - 385.0) * 0.6;
        const double shDx = (sx - shCx) / shRx;
        const double shDy = (sy - 404.0) / 36.0;
        const double shadow = std::exp(-(shDx * shDx) - shDy * shDy) * smoothstep(340.0, 385.0, sy);
        const double sKeep = 1.0 - shadow * 0.76;
        r *= sKeep; g *= sKeep; b *= sKeep;

        const double hx = anchors.headlamp[0];
        const double hy = anchors.headlamp[1];
        const double dx = sx - hx;
        const double dy = sy - (hy + 12.0);
        if (dx > -10.0)
        {
            const double coneHalf = 18.0 + dx * 0.36;
            const double across = std::abs(dy - dx * 0.22) / coneHalf;
            if (across < 1.35)
            {
                const double sputter = drop > 0.18
                    ? (std::sin(t * OMEGA * 5.0 + 0.7) > (1.0 - drop * 0.72) ? 0.18 : 1.0)
                    : 1.0;
                const double beamLen = 295.0 * (1.0 - highCut * 0.55);
                const double beamAtten = std::exp(-dx / std::max(45.0, beamLen)) * smoothstep(-8.0, 16.0, dx);
                const double beamProfile = std::exp(-(across * across) * 2.0);
                const double beamStrength = beamAtten * beamProfile * (1.0 - highCut * 0.58) * sputter * (0.95 + 0.25 * reso);
                const double stripe = 0.80 + 0.20 * tuft;
                r += 252.0 * beamStrength * stripe;
                g += 196.0 * beamStrength * stripe;
                b += 78.0 * beamStrength * stripe;
            }
        }

        const double tx = anchors.taillight[0];
        const double ty = anchors.taillight[1];
        const double dTail = std::hypot((sx - (tx - 16.0)) * 0.7, sy - (ty + 48.0));
        const double dtNorm = dTail / 56.0;
        const double tailSpill = std::exp(-(dtNorm * dtNorm)) * (0.45 + 0.25 * drive) * (1.0 - highCut * 0.45);
        r += 215.0 * tailSpill;
        g += 54.0 * tailSpill;
        b += 46.0 * tailSpill;

        if (lowCut > 0.04)
        {
            const double slopeSharp = 0.65 + slope * 0.28;
            const double mistWave = fbm2(sx * 0.011 - std::sin(t * OMEGA) * 0.25, sy * 0.032 + 4.1);
            const double mistBand = smoothstep(322.0, 422.0 - lowCut * 48.0, sy) * (1.0 - smoothstep(465.0, 512.0, sy));
            const double mistAmt = clamp(mistBand * lowCut * (0.52 + 0.55 * mistWave) * clamp(slopeSharp, 0.65, 1.35));
            r = mix(r, 206.0, mistAmt * 0.68);
            g = mix(g, 198.0, mistAmt * 0.68);
            b = mix(b, 178.0, mistAmt * 0.68);
        }

        r = mix(13.0, r, botFade);
        g = mix(13.0, g, botFade);
        b = mix(13.0, b, botFade);

        if (stereo == 2)
        {
            const double lum = 0.299 * r + 0.587 * g + 0.114 * b;
            r = lum * 1.02; g = lum * 0.99; b = lum * 0.92;
        }
        else if (stereo == 1)
        {
            const double lum = 0.299 * r + 0.587 * g + 0.114 * b;
            r = mix(r, lum * 1.12, 0.55); g = mix(g, lum * 0.96, 0.55); b = mix(b, lum * 0.78, 0.55);
        }

        outR = r; outG = g; outB = b;
        outLum = clamp((0.299 * r + 0.587 * g + 0.114 * b - 13.0) / 210.0);
    }

    void setCell(int idx, std::uint8_t glyph, double ir, double ig, double ib,
                 double dr, double dg, double db, int dotStep, std::uint8_t dotShape)
    {
        const int o3 = idx * 3;
        grid.glyph[idx] = glyph;
        grid.ink[o3]     = detail::toByteTrunc(ir);
        grid.ink[o3 + 1] = detail::toByteTrunc(ig);
        grid.ink[o3 + 2] = detail::toByteTrunc(ib);
        grid.dot[o3]     = detail::toByteTrunc(dr);
        grid.dot[o3 + 1] = detail::toByteTrunc(dg);
        grid.dot[o3 + 2] = detail::toByteTrunc(db);
        grid.dotStep[idx] = (std::uint8_t) (dotStep < 0 ? 0 : dotStep >= DOT_STEPS ? DOT_STEPS - 1 : dotStep);
        grid.dotShape[idx] = dotShape;
    }

    void drawAsciiBlade(double x0, double y0, double xCtrl, double yCtrl, double x1, double y1,
                        const double colDark[3], const double colMid[3], const double colRim[3],
                        bool isLit, bool hasPlume, bool isForeground, bool protectCar, double ditherAmt)
    {
        constexpr double cellW = 1120.0 / COLS;
        constexpr double cellH = 512.0 / ROWS;
        const double dist = std::hypot(x1 - x0, y1 - y0);
        const int steps = std::max(6, (int) std::ceil(dist / 5.5));
        int lastIdx = -1;

        for (int s = 0; s <= steps; ++s)
        {
            const double u = (double) s / (double) steps;
            const double inv = 1.0 - u;
            const double bx = inv * inv * x0 + 2.0 * inv * u * xCtrl + u * u * x1;
            const double by = inv * inv * y0 + 2.0 * inv * u * yCtrl + u * u * y1;
            if (by < 48.0 || by > 498.0 || bx < 0.0 || bx >= 1120.0) continue;

            const int c = (int) std::floor(bx / cellW);
            const int r = (int) std::floor(by / cellH);
            if (c < 0 || c >= COLS || r < 3 || r >= ROWS) continue;
            const int idx = r * COLS + c;
            if (idx == lastIdx) continue;
            lastIdx = idx;

            if (r == ROWS - 1 && ((c + r) & 1)) continue;
            if (protectCar && gCarProtect[idx] >= 2) continue;
            if (protectCar && gCarProtect[idx] == 1 && (u > 0.25 || ((c + r) & 1))) continue;
            if (protectCar && gIsCar[idx] && by < 362.0 && ((c + r) & 1)) continue;

            const double tx = 2.0 * inv * (xCtrl - x0) + 2.0 * u * (x1 - xCtrl);
            const double ty = 2.0 * inv * (yCtrl - y0) + 2.0 * u * (y1 - yCtrl);
            const double slopeX = tx / std::max(1e-3, -ty);

            std::uint8_t glyph;
            if (s == steps && hasPlume)
                glyph = isLit ? CH_STAR : CH_SEMI;
            else if (slopeX > 1.40)
                glyph = u > 0.72 ? CH_QUOTE : CH_SLASH;
            else if (slopeX > 0.30)
                glyph = u > 0.80 ? CH_QUOTE : CH_SLASH;
            else if (slopeX < -1.40)
                glyph = u > 0.72 ? CH_QUOTE : CH_BSLASH;
            else if (slopeX < -0.30)
                glyph = u > 0.80 ? CH_QUOTE : CH_BSLASH;
            else
                glyph = u > 0.82 ? CH_QUOTE : (slopeX > 0.14 ? CH_RPAR : (slopeX < -0.14 ? CH_LPAR : CH_PIPE));

            const double bayer = (double) BAYER4[((r & 3) << 2) + (c & 3)];
            if (ditherAmt > 0.25 && u > 0.60 && bayer > 1.0 - ditherAmt * 0.24) continue;

            const double* rgb;
            if (isLit && u > 0.48 && (u > 0.70 || bayer < 0.62))
                rgb = colRim;
            else if (u > 0.34 && bayer < 0.58)
                rgb = colMid;
            else
                rgb = colDark;

            const double dotR = 13.0 + ((rgb[0] - 13.0) * (isForeground ? 0.24 : 0.18));
            const double dotG = 13.0 + ((rgb[1] - 13.0) * (isForeground ? 0.26 : 0.20));
            const double dotB = 13.0 + ((rgb[2] - 13.0) * (isForeground ? 0.22 : 0.16));
            const int dotStep = isForeground ? (gIsCar[idx] ? 3 : 5) : 3;
            setCell(idx, glyph, rgb[0], rgb[1], rgb[2], dotR, dotG, dotB, dotStep, 0);
        }
    }

    void drawAsciiAntenna(double x0, double y0, double xCtrl, double yCtrl, double x1, double y1,
                          const double colDark[3], const double colLit[3])
    {
        constexpr double cellW = 1120.0 / COLS;
        constexpr double cellH = 512.0 / ROWS;
        const int rStart = detail::clampi((int) std::floor(y0 / cellH), 3, ROWS - 1);
        const int rEnd = detail::clampi((int) std::floor(y1 / cellH), 3, ROWS - 1);
        const int steps = std::max(12, (rStart - rEnd) * 3);
        int lastRow = -1;
        for (int s = 0; s <= steps; ++s)
        {
            const double u = (double) s / (double) steps;
            const double inv = 1.0 - u;
            const double bx = inv * inv * x0 + 2.0 * inv * u * xCtrl + u * u * x1;
            const double by = inv * inv * y0 + 2.0 * inv * u * yCtrl + u * u * y1;
            const int r = (int) std::floor(by / cellH);
            const int c = (int) std::floor(bx / cellW);
            if (r < 3 || r >= ROWS || c < 0 || c >= COLS || r == lastRow) continue;
            lastRow = r;
            const double tx = 2.0 * inv * (xCtrl - x0) + 2.0 * u * (x1 - xCtrl);
            const double ty = 2.0 * inv * (yCtrl - y0) + 2.0 * u * (y1 - yCtrl);
            const double slopeX = tx / std::max(1e-3, -ty);
            const std::uint8_t glyph = slopeX < -0.22 ? CH_BSLASH : (slopeX > 0.22 ? CH_SLASH : CH_PIPE);
            const double* rgb = u > 0.35 ? colLit : colDark;
            setCell(r * COLS + c, glyph, rgb[0], rgb[1], rgb[2],
                    13.0 + (rgb[0] - 13.0) * 0.22, 13.0 + (rgb[1] - 13.0) * 0.22, 13.0 + (rgb[2] - 13.0) * 0.22, 3, 0);
        }
    }

    Grid grid {};
    std::uint8_t gIsCar[CELLS] {};
    std::uint8_t gCarProtect[CELLS] {};
};

// Compositor: 4-level Geist Mono glyph masks + 3-shape x 12-step dual-subdot halftone underlay -> 0xffRRGGBB pixels.
// At 1120x512 (1x) and 2240x1024 (2x) uses the baked o7.js glyph atlas (Wagon.Data.h); at other sizes the host
// rasterizes Geist Mono SemiBold into glyphMask(k) and calls quantise(). Dirty-cell tracking skips unchanged cells.
class Compositor
{
public:
    struct Rect { int x = 0, y = 0, w = 0, h = 0; };

    bool resize(int pixelsWide, int pixelsHigh)
    {
        if (pixelsWide == wide && pixelsHigh == high) return false;
        wide = pixelsWide;
        high = pixelsHigh;
        cw = (double) wide / (double) COLS;
        ch = (double) high / (double) ROWS;
        tw = (int) std::ceil(cw) + 1;
        th = (int) std::ceil(ch) + 1;

        const bool is1x = (wide == designWidth && high == designHeight && tw == data::tw1 && th == data::th1);
        const bool is2x = (wide == designWidth * 2 && high == designHeight * 2 && tw == data::tw2 && th == data::th2);
        if (is1x)
        {
            glyphMasks.assign(data::atlas1, data::atlas1 + (size_t) (tw * th * data::glyphCount));
            hostMasks = false;
        }
        else if (is2x)
        {
            glyphMasks.assign(data::atlas2, data::atlas2 + (size_t) (tw * th * data::glyphCount));
            hostMasks = false;
        }
        else
        {
            glyphMasks.assign((size_t) (tw * th * data::glyphCount), 0);
            hostMasks = true;
        }

        // Build dotMasks (exact o7.js buildAtlas lines 883-915)
        const size_t stride = (size_t) (tw * th);
        dotMasks.assign(3 * (size_t) DOT_STEPS * stride, 0);
        const double cx = cw * 0.5;
        const double cyTop = ch * 0.25;
        const double cyBot = ch * 0.75;
        const double rMax = std::min(cw * 0.49, ch * 0.245);
        const double aaWidth = std::max(0.65, (double) wide / 1120.0);

        for (int shape = 0; shape < 3; ++shape)
        {
            for (int step = 1; step < DOT_STEPS; ++step)
            {
                const double frac = 0.28 + ((double) step / (double) (DOT_STEPS - 1)) * 0.76;
                const double rad = rMax * frac;
                const size_t base = (size_t) (shape * DOT_STEPS + step) * stride;
                for (int y = 0; y < th; ++y)
                {
                    const double py = y + 0.5;
                    const double dyTop = (py - cyTop) / rad;
                    const double dyBot = (py - cyBot) / rad;
                    const double dy = std::abs(dyTop) < std::abs(dyBot) ? dyTop : dyBot;
                    const double ay = std::abs(dy);
                    for (int x = 0; x < tw; ++x)
                    {
                        const double dx = (x + 0.5 - cx) / rad;
                        const double ax = std::abs(dx);
                        double normDist;
                        if (shape == 0)      normDist = std::hypot(dx, dy);
                        else if (shape == 1) normDist = (ax + ay) * 0.76;
                        else                 normDist = std::max(ax, ay) * 0.92;
                        const double edgePx = (1.0 - normDist) * rad;
                        const double cov = detail::clamp(0.5 + edgePx / aaWidth);
                        dotMasks[base + (size_t) (y * tw + x)] = (std::uint8_t) detail::jsRound(cov * 3.0);
                    }
                }
            }
        }

        for (int c = 0; c <= COLS; ++c) x0[c] = detail::jsRound(c * cw);
        for (int r = 0; r <= ROWS; ++r) y0[r] = detail::jsRound(r * ch);
        invalidate();
        return hostMasks;
    }

    void invalidate() { std::memset(seenGlyph, 255, sizeof(seenGlyph)); }
    bool needsMasks() const { return hostMasks; }
    void quantise()
    {
        for (auto& m : glyphMasks) m = (std::uint8_t) ((3 * (int) m + 127) / 255);
    }

    int tileWidth() const { return tw; }
    int tileHeight() const { return th; }
    double cellWidth() const { return cw; }
    double cellHeight() const { return ch; }
    double fontSize() const { return (11.6 / 7.0) * cw; }
    double baseline() const { return ch * 0.81; }
    std::uint8_t* glyphMask(int glyph) { return glyphMasks.data() + (size_t) (glyph * tw * th); }

    Rect composite(const Grid& grid, std::uint8_t* pixels, std::ptrdiff_t lineStride)
    {
        const std::uint32_t paperPx = packPx(13, 13, 13);
        const size_t cellStride = (size_t) (tw * th);
        std::uint32_t cellLut[16];

        int top = ROWS, bottom = -1, left = COLS, right = -1;
        for (int r = 0, i = 0; r < ROWS; ++r)
        {
            const int ya = y0[r], yb = y0[r + 1];
            for (int c = 0; c < COLS; ++c, ++i)
            {
                const std::uint8_t g = grid.glyph[i];
                const std::uint8_t dStep = grid.dotStep[i];
                const std::uint8_t dShape = grid.dotShape[i];
                const int o3 = i * 3;
                const int ir = grid.ink[o3], ig = grid.ink[o3 + 1], ib = grid.ink[o3 + 2];
                const int dr = grid.dot[o3], dg = grid.dot[o3 + 1], db = grid.dot[o3 + 2];
                const std::uint32_t inkKey = packPx(ir, ig, ib);
                const std::uint32_t dotKey = packPx(dr, dg, db);
                const std::uint16_t dotMeta = (std::uint16_t) ((dShape << 8) | dStep);

                if (seenGlyph[i] == g && seenDotMeta[i] == dotMeta
                    && (g == 0 || seenInk[i] == inkKey)
                    && (dStep == 0 || seenDot[i] == dotKey))
                    continue;

                seenGlyph[i] = g;
                seenDotMeta[i] = dotMeta;
                seenInk[i] = inkKey;
                seenDot[i] = dotKey;

                top = std::min(top, r); bottom = std::max(bottom, r);
                left = std::min(left, c); right = std::max(right, c);

                const int xa = x0[c], xb = x0[c + 1];
                if (g == 0 && dStep == 0)
                {
                    for (int y = ya; y < yb; ++y)
                    {
                        auto* row = reinterpret_cast<std::uint32_t*>(pixels + lineStride * y);
                        std::fill(row + xa, row + xb, paperPx);
                    }
                    continue;
                }

                if (dStep == 0)
                {
                    cellLut[0] = paperPx;
                    cellLut[1] = packPx(13 + ((ir - 13) * 2 + 3) / 6, 13 + ((ig - 13) * 2 + 3) / 6, 13 + ((ib - 13) * 2 + 3) / 6);
                    cellLut[2] = packPx(13 + ((ir - 13) * 4 + 3) / 6, 13 + ((ig - 13) * 4 + 3) / 6, 13 + ((ib - 13) * 4 + 3) / 6);
                    cellLut[3] = inkKey;
                    const std::uint8_t* mBase = glyphMasks.data() + (size_t) g * cellStride;
                    for (int y = ya; y < yb; ++y)
                    {
                        const std::uint8_t* m = mBase + (size_t) ((y - ya) * tw);
                        auto* p = reinterpret_cast<std::uint32_t*>(pixels + lineStride * y) + xa;
                        for (int x = xa; x < xb; ++x, ++m, ++p) *p = cellLut[*m & 3];
                    }
                }
                else if (g == 0)
                {
                    cellLut[0] = paperPx;
                    cellLut[1] = packPx(13 + ((dr - 13) + 1) / 3, 13 + ((dg - 13) + 1) / 3, 13 + ((db - 13) + 1) / 3);
                    cellLut[2] = packPx(13 + ((dr - 13) * 2 + 1) / 3, 13 + ((dg - 13) * 2 + 1) / 3, 13 + ((db - 13) * 2 + 1) / 3);
                    cellLut[3] = dotKey;
                    const std::uint8_t* dBase = dotMasks.data() + (size_t) (dShape * DOT_STEPS + dStep) * cellStride;
                    for (int y = ya; y < yb; ++y)
                    {
                        const std::uint8_t* d = dBase + (size_t) ((y - ya) * tw);
                        auto* p = reinterpret_cast<std::uint32_t*>(pixels + lineStride * y) + xa;
                        for (int x = xa; x < xb; ++x, ++d, ++p) *p = cellLut[*d & 3];
                    }
                }
                else
                {
                    const int ddr = dr - 13, ddg = dg - 13, ddb = db - 13;
                    for (int dl = 0; dl < 4; ++dl)
                    {
                        const int bbr = 13 + (ddr * dl + 1) / 3;
                        const int bbg = 13 + (ddg * dl + 1) / 3;
                        const int bbb = 13 + (ddb * dl + 1) / 3;
                        const int off = dl << 2;
                        cellLut[off]     = packPx(bbr, bbg, bbb);
                        cellLut[off + 1] = packPx(bbr + ((ir - bbr) + 1) / 3, bbg + ((ig - bbg) + 1) / 3, bbb + ((ib - bbb) + 1) / 3);
                        cellLut[off + 2] = packPx(bbr + ((ir - bbr) * 2 + 1) / 3, bbg + ((ig - bbg) * 2 + 1) / 3, bbb + ((ib - bbb) * 2 + 1) / 3);
                        cellLut[off + 3] = inkKey;
                    }
                    const std::uint8_t* mBase = glyphMasks.data() + (size_t) g * cellStride;
                    const std::uint8_t* dBase = dotMasks.data() + (size_t) (dShape * DOT_STEPS + dStep) * cellStride;
                    for (int y = ya; y < yb; ++y)
                    {
                        const size_t rowOff = (size_t) ((y - ya) * tw);
                        const std::uint8_t* m = mBase + rowOff;
                        const std::uint8_t* d = dBase + rowOff;
                        auto* p = reinterpret_cast<std::uint32_t*>(pixels + lineStride * y) + xa;
                        for (int x = xa; x < xb; ++x, ++m, ++d, ++p)
                            *p = cellLut[((*d & 3) << 2) | (*m & 3)];
                    }
                }
            }
        }

        if (bottom < 0) return {};
        return { x0[left], y0[top], x0[right + 1] - x0[left], y0[bottom + 1] - y0[top] };
    }

private:
    static inline std::uint32_t packPx(int r, int g, int b)
    {
        const std::uint32_t rr = (std::uint32_t) (r < 0 ? 0 : r > 255 ? 255 : r);
        const std::uint32_t gg = (std::uint32_t) (g < 0 ? 0 : g > 255 ? 255 : g);
        const std::uint32_t bb = (std::uint32_t) (b < 0 ? 0 : b > 255 ? 255 : b);
        return 0xff000000u | (rr << 16) | (gg << 8) | bb;
    }

    int wide = 0, high = 0, tw = 0, th = 0;
    bool hostMasks = true;
    double cw = 0.0, ch = 0.0;
    int x0[COLS + 1] {}, y0[ROWS + 1] {};
    std::vector<std::uint8_t> glyphMasks;
    std::vector<std::uint8_t> dotMasks;
    std::uint8_t seenGlyph[CELLS] {};
    std::uint16_t seenDotMeta[CELLS] {};
    std::uint32_t seenInk[CELLS] {};
    std::uint32_t seenDot[CELLS] {};
};

} // namespace rust::wagon
