// Golden test for the cabin grid port (Source/Cabin.h) against the Python reference: Astra's render.py refactored
// into frame(), goldens dumped by qa/viz/golden.py in the arsonist build. Standalone, no JUCE:
//   c++ -std=c++17 -O2 Tests/CabinTests.cpp -o CabinTests && ./CabinTests [golden dir] [--dump dir]
// Pass: >= 99 % of glyphs equal and >= 99 % of cells within +-5 (ink) / +-2 (backing) per channel, for every state,
// and the compositor only repaints what changed. --dump writes each grid as <name>.grid (glyph, ink rgb, bg rgb bytes).
#include "../Source/Cabin.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace arsonist::cabin;

#ifndef CABIN_GOLDEN_DIR
 #define CABIN_GOLDEN_DIR "Tests/golden"
#endif

static bool readFile(const std::string& path, std::string& out)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return false;
    char buffer[65536];
    for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), f)) > 0;) out.append(buffer, n);
    std::fclose(f);
    return true;
}
static double number(const std::string& json, const char* key)
{
    const auto at = json.find(std::string("\"") + key + "\":");
    return at == std::string::npos ? 0.0 : std::strtod(json.c_str() + at + std::strlen(key) + 3, nullptr);
}
static std::vector<std::uint8_t> bytes(const std::string& json, const char* key)
{
    std::vector<std::uint8_t> out;
    auto at = json.find(std::string("\"") + key + "\":\"");
    if (at == std::string::npos) return out;
    at += std::strlen(key) + 4;
    unsigned acc = 0;
    int bits = 0;
    for (; at < json.size() && json[at] != '"'; ++at)
    {
        const char c = json[at];
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue; // padding
        acc = acc << 6 | (unsigned) v, bits += 6;
        if (bits >= 8) bits -= 8, out.push_back((std::uint8_t) (acc >> bits & 255));
    }
    return out;
}

int main(int argc, char** argv)
{
    std::string dir = CABIN_GOLDEN_DIR, dump;
    for (int i = 1; i < argc; ++i)
    {
        if (std::string(argv[i]) == "--dump" && i + 1 < argc) dump = argv[++i];
        else dir = argv[i];
    }
    const char* names[] = { "astra-min", "astra-mid", "astra-max", "tone-dark", "tone-bright", "out-min", "out-max", "hit-late" };
    Cabin cabin;
    int failed = 0;
    for (const char* name : names)
    {
        std::string json;
        if (! readFile(dir + "/cabin-" + name + ".json", json))
        {
            std::printf("FAIL %s: cannot read %s/cabin-%s.json\n", name, dir.c_str(), name);
            ++failed;
            continue;
        }
        const Grid& grid = cabin.frame(number(json, "drive"), number(json, "tone"), number(json, "output_db"), number(json, "env"), number(json, "hit"),
                                       number(json, "t"), number(json, "flicker_gain"));
        const auto glyph = bytes(json, "glyph"), ink = bytes(json, "ink"), bg = bytes(json, "bg");
        if ((int) glyph.size() != cells || (int) ink.size() != cells * 3 || (int) bg.size() != cells * 3)
        {
            std::printf("FAIL %s: malformed golden\n", name);
            ++failed;
            continue;
        }
        int same = 0, inkNear = 0, bgNear = 0, inkWorst = 0, bgWorst = 0;
        for (int i = 0; i < cells; ++i)
        {
            same += glyph[(size_t) i] == grid.glyph[i];
            int a = 0, b = 0;
            for (int ch = 0; ch < 3; ++ch)
            {
                a = std::max(a, std::abs((int) ink[(size_t) (i * 3 + ch)] - grid.ink[i * 3 + ch]));
                b = std::max(b, std::abs((int) bg[(size_t) (i * 3 + ch)] - grid.bg[i * 3 + ch]));
            }
            inkNear += a <= 5, bgNear += b <= 2, inkWorst = std::max(inkWorst, a), bgWorst = std::max(bgWorst, b);
        }
        const bool ok = same * 100 >= cells * 99 && inkNear * 100 >= cells * 99 && bgNear * 100 >= cells * 99;
        failed += ! ok;
        std::printf("%s %-12s glyph %.3f %%  ink within 5: %.3f %% (worst %d)  backing within 2: %.3f %% (worst %d)\n", ok ? "ok  " : "FAIL", name,
                    100.0 * same / cells, 100.0 * inkNear / cells, inkWorst, 100.0 * bgNear / cells, bgWorst);
        if (! dump.empty())
        {
            if (FILE* f = std::fopen((dump + "/" + name + ".grid").c_str(), "wb"))
            {
                std::fwrite(grid.glyph, 1, sizeof(grid.glyph), f), std::fwrite(grid.ink, 1, sizeof(grid.ink), f), std::fwrite(grid.bg, 1, sizeof(grid.bg), f);
                std::fclose(f);
            }
        }
    }

    // the compositor: a full first frame, nothing on a repeat, only the changed cells after that
    {
        Compositor comp;
        const int wide = 1120, high = 742;
        comp.resize(wide, high);
        for (int g = 1; g < arsonist::cabin::data::glyphCount; ++g)
            for (int k = 0; k < comp.tileWidth() * comp.tileHeight(); ++k) comp.mask(g)[k] = (std::uint8_t) ((k * 7 + g * 13) % 256);
        std::vector<std::uint32_t> pixels((size_t) (wide * high), 0u);
        auto* raw = reinterpret_cast<std::uint8_t*>(pixels.data());
        Grid a = cabin.frame(1, 0.6, 0, 0.5, 0.3, 2.0);
        const auto first = comp.composite(a, raw, wide * 4);
        const auto again = comp.composite(a, raw, wide * 4);
        a.glyph[5 * cols + 9] = (std::uint8_t) (a.glyph[5 * cols + 9] == 3 ? 4 : 3);
        a.ink[(5 * cols + 9) * 3] = 200;
        const auto one = comp.composite(a, raw, wide * 4);
        bool opaque = true;
        for (auto p : pixels) opaque = opaque && (p >> 24) == 255u;
        const bool ok = first.w == wide && first.h == high && again.w == 0 && again.h == 0 && one.x == 63 && one.y == 70 && one.w == 7 && one.h == 14 && opaque;
        failed += ! ok;
        std::printf("%s compositor   first %dx%d, repeat %dx%d, one cell %d,%d %dx%d, opaque %d\n", ok ? "ok  " : "FAIL", first.w, first.h, again.w, again.h,
                    one.x, one.y, one.w, one.h, (int) opaque);
    }

    // the follower: silence stays dark, a burst is a hit that decays, a steady tone is level without hits
    {
        Follower f;
        for (int k = 0; k < 100; ++k) f.push(0, 0.01);
        const bool quiet = f.env == 0 && f.hit == 0;
        f.push(0.25, 0.01);
        const double struck = f.hit;
        for (int k = 0; k < 200; ++k) f.push(0.25, 0.01);
        const bool ok = quiet && struck > 0.5 && f.hit < 0.01 && f.env > 0.5 && f.env < 0.6;
        failed += ! ok;
        std::printf("%s follower     quiet %d, hit on a burst %.3f, after 2 s of the same level: hit %.4f env %.3f\n", ok ? "ok  " : "FAIL", (int) quiet, struck, f.hit, f.env);
    }

    // speed of the grid function alone: everything burning, and a calm case
    for (const double drive : { 1.0, 0.3 })
    {
        for (int k = 0; k < 30; ++k) cabin.frame(drive, 0.6, 0, 0.5, 0.3, k / 60.0);
        const int n = 300;
        const auto start = std::chrono::steady_clock::now();
        unsigned sum = 0;
        for (int k = 0; k < n; ++k) sum += cabin.frame(drive, 0.6, 0, 0.5, 0.3, 1 + k / 60.0).glyph[4000];
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / n;
        std::printf("grid drive %.1f: %.3f ms/frame (%u)\n", drive, ms, sum);
    }
    std::printf(failed ? "FAILED (%d)\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
