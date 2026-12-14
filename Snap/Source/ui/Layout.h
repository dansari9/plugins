#pragma once

// The family cell grid: 140 x 44 cells at 8 x 16 design px = 1120 x 704 (matching Rust; scaled 75-200 % fixed aspect).
// Header on row 1 (no divider line underneath), stage on rows 3..30 (unified drum visualizer, or 1-click module detail /
// master drawer), main 7-dial deck on rows 33..41 (Magnitude + six modules in chain order), bottom hairline on row 43.
namespace snap::ui::layout
{
constexpr int cols = 140, rows = 44;
constexpr int cellW = 8, cellH = 16;
constexpr int width = cols * cellW;   // 1120
constexpr int height = rows * cellH;  // 704

// Row 1 bare header (exact centre = col 70).
constexpr int headerRow = 1;
constexpr int titleCol = 3;
constexpr int prevCol = 55;
constexpr int nameCol = 57, nameW = 26; // fits longest factory preset ("breath between syllables", 24 chars)
constexpr int nextCol = 84;
constexpr int moreCol = 88, moreW = 6;
constexpr int brandRightCol = 136;

// Stage (rows 3..30, cols 3..136).
constexpr int stageCol = 3, stageCols = 134;
constexpr int stageTopRow = 3, stageRows = 28;
constexpr int detailTabRow = 3, detailOptionRow = 6, detailVizRow = 8;

// Bottom 7-dial main deck (rows 33..41): Magnitude at xc 14 | divider col 25 | 6 modules at xc 36..126 (pitch 18).
constexpr int deckLabelRow = 33;
constexpr int deckCy = 4 * deckLabelRow + 18; // 150 dots (bigKnob scale 0.68)
constexpr int deckValRow = 40;
constexpr int deckSubRow = 41;
constexpr int bottomRuleRow = 43;

constexpr int magXc = 14;
constexpr int dividerCol = 25;
constexpr int slotXc[6] { 36, 54, 72, 90, 108, 126 };
constexpr int knobSpan = 16;
} // namespace snap::ui::layout
