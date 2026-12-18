// Golden test for the cabin grid port (Source/Cabin.h) against the Python reference: Astra's render.py refactored
// into frame(), goldens dumped by qa/viz/golden.py in the arsonist build. Standalone, no JUCE:
//   c++ -std=c++17 -O2 Tests/CabinTests.cpp -o CabinTests && ./CabinTests [golden dir] [--dump dir]
// Pass: >= 99 % of glyphs equal and >= 99 % of cells within +-5 (ink) / +-2 (backing) per channel, for every state;
// the compositor at Astra's raster (1120 x 742) and at twice it gives his compositor's pixels exactly (cabin-pixels.json:
// checksums of the RGB bytes of Astra's compose() over the three still states) and only repaints what changed. --dump writes each grid as <name>.grid (glyph, ink rgb, bg rgb bytes).
// 0.2.0, the fx knobs (feedback, fuel, mix, swell): the grids of the site's renderer in <golden dir>-fx (written by its
// make.mjs) to the same measure; at the neutral values the grid is the plain cabin's byte for byte, mix 0 is the cabin
// at drive 0, and each knob moves the picture.
//   CabinTests --wide file.bin [count]     compare `count` random fx states byte for byte with make.mjs --wide's dump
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
static double number(const std::string& json, const char* key, double fallback = 0.0)
{
    const auto at = json.find(std::string("\"") + key + "\":");
    return at == std::string::npos ? fallback : std::strtod(json.c_str() + at + std::strlen(key) + 3, nullptr);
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

static bool sameGrid(const Grid& a, const Grid& b)
{
    return std::memcmp(a.glyph, b.glyph, sizeof(a.glyph)) == 0 && std::memcmp(a.ink, b.ink, sizeof(a.ink)) == 0 && std::memcmp(a.bg, b.bg, sizeof(a.bg)) == 0;
}
static int cellsChanged(const Grid& a, const Grid& b)
{
    int n = 0;
    for (int i = 0; i < cells; ++i) n += a.glyph[i] != b.glyph[i] || std::memcmp(a.ink + i * 3, b.ink + i * 3, 3) != 0 || std::memcmp(a.bg + i * 3, b.bg + i * 3, 3) != 0;
    return n;
}

// make.mjs --wide's states, through this port, against its dump
static int wide(const std::string& file, int count)
{
    std::string want;
    if (! readFile(file, want) || want.size() != (size_t) count * (size_t) cells * 7)
    {
        std::printf("FAIL cannot read %d grids from %s\n", count, file.c_str());
        return 1;
    }
    std::uint32_t seed = 20261210u;
    const auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return seed / 4294967296.0; };
    auto cabin = std::make_unique<FxCabin>();
    int grids = 0;
    long glyphs = 0, inks = 0, backs = 0;
    for (int k = 0; k < count; ++k)
    {
        const double drive = rnd(), tone = rnd(), out = -24 + 36 * rnd(), env = rnd(), hit = rnd(), t = 40 * rnd();
        Fx fx;
        fx.feedback = rnd(), fx.fuel = rnd(), fx.mix = rnd(), fx.swell = rnd();
        fx.trash = rnd(), fx.fbFreq = rnd(), fx.dropout = rnd(), fx.crackle = rnd(), fx.sag = rnd();
        const int kind = k % 6;
        if (kind == 0) fx.swell = -1, fx.fbFreq = -1, fx.dropout = -1, fx.crackle = -1, fx.sag = -1;
        if (kind == 1) fx.mix = 1;
        if (kind == 2) fx.feedback = 0, fx.mix = 1;
        if (kind == 3) fx.fuel = 0, fx.mix = 1;
        if (kind == 4) fx.trash = 0, fx.dropout = 0, fx.crackle = 0, fx.sag = 0, fx.mix = 1;
        const Grid& g = cabin->frame(drive, tone, out, env, hit, t, fx);
        const auto* w = reinterpret_cast<const std::uint8_t*>(want.data()) + (size_t) k * (size_t) cells * 7;
        int a = 0, b = 0, c = 0;
        for (int i = 0; i < cells; ++i)
        {
            a += g.glyph[i] != w[i];
            b += std::memcmp(g.ink + i * 3, w + cells + i * 3, 3) != 0;
            c += std::memcmp(g.bg + i * 3, w + cells * 4 + i * 3, 3) != 0;
        }
        grids += a + b + c > 0, glyphs += a, inks += b, backs += c;
    }
    std::printf("wide: %d fx states against the site's grids: %d grids differ (cells: %ld glyph, %ld ink, %ld backing of %ld)\n", count, grids, glyphs, inks, backs,
                (long) count * cells);
    return grids > 0;
}

int main(int argc, char** argv)
{
    std::string dir = CABIN_GOLDEN_DIR, dump;
    for (int i = 1; i < argc; ++i)
    {
        if (std::string(argv[i]) == "--dump" && i + 1 < argc) dump = argv[++i];
        else if (std::string(argv[i]) == "--wide" && i + 1 < argc) return wide(argv[i + 1], i + 2 < argc ? std::atoi(argv[i + 2]) : 300);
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

    // 0.2.0 / 0.4.0: the fx knobs (feedback, fuel, mix, trash + live telemetry) against the site's grids
    {
        auto fxCabin = std::make_unique<FxCabin>();
        for (const char* name : { "feedback", "fuel", "mix-half", "combined", "swell", "late", "trash-idle", "trash-live" })
        {
            std::string json;
            if (! readFile(dir + "-fx/cabin-fx-" + name + ".json", json))
            {
                std::printf("FAIL fx-%s: cannot read %s-fx/cabin-fx-%s.json\n", name, dir.c_str(), name);
                ++failed;
                continue;
            }
            Fx fx;
            fx.feedback = number(json, "feedback"), fx.fuel = number(json, "fuel"), fx.mix = number(json, "mix", 1.0), fx.swell = number(json, "swell", -1.0);
            fx.trash = number(json, "trash", 0.0), fx.fbFreq = number(json, "fbFreq", -1.0);
            fx.dropout = number(json, "dropout", -1.0), fx.crackle = number(json, "crackle", -1.0), fx.sag = number(json, "sag", -1.0);
            const Grid& grid = fxCabin->frame(number(json, "drive"), number(json, "tone"), number(json, "output_db"), number(json, "env"), number(json, "hit"), number(json, "t"), fx);
            const auto glyph = bytes(json, "glyph"), ink = bytes(json, "ink"), bg = bytes(json, "bg");
            if ((int) glyph.size() != cells || (int) ink.size() != cells * 3 || (int) bg.size() != cells * 3)
            {
                std::printf("FAIL fx-%s: malformed golden\n", name);
                ++failed;
                continue;
            }
            int same = 0, inkNear = 0, bgNear = 0, inkWorst = 0, bgWorst = 0, exact = 0;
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
                exact += glyph[(size_t) i] == grid.glyph[i] && a == 0 && b == 0;
            }
            const bool ok = same * 100 >= cells * 99 && inkNear * 100 >= cells * 99 && bgNear * 100 >= cells * 99;
            failed += ! ok;
            std::printf("%s fx-%-9s glyph %.3f %%  ink within 5: %.3f %% (worst %d)  backing within 2: %.3f %% (worst %d)  cells exact: %d of %d\n", ok ? "ok  " : "FAIL", name,
                        100.0 * same / cells, 100.0 * inkNear / cells, inkWorst, 100.0 * bgNear / cells, bgWorst, exact, cells);
        }
        // identity: at feedback 0, fuel 0, mix 1 (with or without a swell) the grid is the plain cabin's, byte for byte
        std::uint32_t seed = 12345u;
        const auto rnd = [&seed] { seed = seed * 1103515245u + 12345u; return seed / 4294967296.0; };
        int compared = 0, differ = 0;
        for (int k = 0; k < 125; ++k)
        {
            const double st[6] = { k == 0 ? 0 : rnd(), rnd(), -24 + 36 * rnd(), rnd(), rnd(), 16 * rnd() };
            const Grid ref = cabin.frame(st[0], st[1], st[2], st[3], st[4], st[5]);
            Fx none, swelled;
            swelled.swell = 0.7;
            for (const Grid* got : { &cabin.frame(st[0], st[1], st[2], st[3], st[4], st[5], flickerGain, &none), &fxCabin->frame(st[0], st[1], st[2], st[3], st[4], st[5]),
                                     &fxCabin->frame(st[0], st[1], st[2], st[3], st[4], st[5], swelled) })
                ++compared, differ += ! sameGrid(ref, *got);
        }
        failed += differ != 0;
        std::printf("%s fx neutral   %d grids at feedback 0, fuel 0, mix 1 against the plain cabin: %d differ\n", differ == 0 ? "ok  " : "FAIL", compared, differ);
        // each knob, swell, and trash telemetry move the picture (0.4.1: except dropout, which no longer draws anything);
        // mix 0 is the cabin at drive 0; header rows 0..1 stay clear
        const auto shot = [&](double feedback, double fuel, double mix, double swell, double trash = 0, double drop = -1, double crack = -1, double sag = -1, double fbFreq = -1) {
            Fx fx;
            fx.feedback = feedback, fx.fuel = fuel, fx.mix = mix, fx.swell = swell;
            fx.trash = trash, fx.dropout = drop, fx.crackle = crack, fx.sag = sag, fx.fbFreq = fbFreq;
            return fxCabin->frame(0.6, 0.5, 0, 0.35, 0.2, 3.75, fx);
        };
        const Grid base = shot(0, 0, 1, -1), fb = shot(1, 0, 1, -1), fuel = shot(0, 1, 1, -1), mix = shot(0, 0, 0, -1), lo = shot(1, 0, 1, 0), hi = shot(1, 0, 1, 1);
        const Grid trIdle = shot(0, 0, 1, -1, 0.8), trDrop = shot(0, 0, 1, 0, 0.6, 0.8, 0, 0), trCrack = shot(0, 0, 1, 0, 0.6, 0, 0.9, 0), trSag = shot(0, 0, 1, 0, 0.6, 0, 0, 0.8);
        const Grid trBase = shot(0, 0, 1, 0, 0.6, 0, 0, 0);
        const int a = cellsChanged(base, fb), b = cellsChanged(base, fuel), c = cellsChanged(base, mix), d = cellsChanged(lo, hi);
        const int eTr = cellsChanged(base, trIdle), eDr = cellsChanged(trBase, trDrop), eCr = cellsChanged(trBase, trCrack), eSg = cellsChanged(trBase, trSag);
        // Check chimney plume spreads well beyond col 102 (curling/billowing) and leaves header rows 0..1 clear
        int plumeSpread = 0, headerHit = 0;
        for (int r = 2; r <= 10; ++r)
            for (int col = 108; col < 155; ++col)
                plumeSpread += fb.glyph[r * cols + col] != base.glyph[r * cols + col];
        for (int r = 0; r <= 1; ++r)
            for (int col = 0; col < cols; ++col)
                headerHit += fb.glyph[r * cols + col] != base.glyph[r * cols + col] || trIdle.glyph[r * cols + col] != base.glyph[r * cols + col];
        const bool dry = sameGrid(mix, cabin.frame(0, 0.5, 0, 0.35, 0.2, 3.75));
        const double own = 0.50 + 0.34 * std::sin(3.75 * 2.3 - 1.1) + 0.16 * std::sin(3.75 * 5.7 + 0.6);
        const Grid free = shot(0.7, 0.3, 1, -1);
        const bool stands = sameGrid(free, shot(0.7, 0.3, 1, own));
        const bool ok = a > 120 && b > 300 && c > 300 && d > 50 && eTr > 500 && eDr == 0 && eCr > 20 && eSg > 1000 && plumeSpread > 60 && headerHit == 0 && dry && stands;
        failed += ! ok;
        std::printf("%s fx knobs     changed: fb %d (spread %d), fuel %d, mix %d, swell %d, trash %d, drop %d, crack %d, sag %d; headClear %d; dry %d; swell-standin %d\n",
                    ok ? "ok  " : "FAIL", a, plumeSpread, b, c, d, eTr, eDr, eCr, eSg, (int) (headerHit == 0), (int) dry, (int) stands);
    }

    // the drawing: at 1x and 2x of Astra's raster the masks are his atlas, so the pixels must be his to the last one
    {
        std::string wanted;
        const bool have = readFile(dir + "/cabin-pixels.json", wanted);
        failed += ! have;
        if (! have) std::printf("FAIL cannot read %s/cabin-pixels.json\n", dir.c_str());
        for (const char* name : { "astra-min", "astra-mid", "astra-max" })
        {
            std::string json;
            if (! have || ! readFile(dir + "/cabin-" + name + ".json", json)) continue;
            const Grid& grid = cabin.frame(number(json, "drive"), number(json, "tone"), number(json, "output_db"), number(json, "env"), number(json, "hit"),
                                           number(json, "t"), number(json, "flicker_gain"));
            const auto entry = wanted.find(std::string("\"") + name + "\"");
            for (const int scale : { 1, 2 })
            {
                const std::string key = std::string("\"") + (scale == 1 ? "1x" : "2x") + "\":";
                const auto at = entry == std::string::npos ? entry : wanted.find(key, entry);
                const std::uint32_t want = at == std::string::npos ? 0u : (std::uint32_t) std::strtoull(wanted.c_str() + at + key.size(), nullptr, 10);
                Compositor comp;
                const int wide = width * scale, high = height * scale;
                const bool baked = ! comp.resize(wide, high) && ! comp.needsMasks();
                std::vector<std::uint32_t> pixels((size_t) (wide * high), 0u);
                comp.composite(grid, reinterpret_cast<std::uint8_t*>(pixels.data()), wide * 4);
                std::uint32_t h = 0, i = 0;
                for (const auto p : pixels)
                    for (const int shift : { 16, 8, 0 }) h += ((p >> shift & 255u) + 1u) * ((i++ * 2654435761u) | 1u);
                const bool ok = baked && at != std::string::npos && h == want;
                failed += ! ok;
                if (ok) std::printf("ok   %-12s compositor %d x %d: pixels equal Astra's compositor\n", name, wide, high);
                else std::printf("FAIL %-12s compositor %d x %d: atlas %d, checksum %u, want %u\n", name, wide, high, (int) baked, h, want);
            }
        }
    }

    // any other size: the host's masks, cut to Astra's four coverage levels
    {
        Compositor comp;
        const int wide = 1000, high = 663;
        const bool host = comp.resize(wide, high) && comp.needsMasks();
        for (int g = 1; g < arsonist::cabin::data::glyphCount; ++g)
            for (int k = 0; k < comp.tileWidth() * comp.tileHeight(); ++k) comp.mask(g)[k] = (std::uint8_t) ((k * 7 + g * 13) % 256);
        comp.mask(1)[0] = 42, comp.mask(1)[1] = 43, comp.mask(1)[2] = 127, comp.mask(1)[3] = 128, comp.mask(1)[4] = 212, comp.mask(1)[5] = 213;
        comp.quantise();
        bool levels = true;
        for (int g = 0; g < arsonist::cabin::data::glyphCount; ++g)
            for (int k = 0; k < comp.tileWidth() * comp.tileHeight(); ++k) levels = levels && comp.mask(g)[k] <= 3;
        const std::uint8_t* m = comp.mask(1);
        const bool steps = m[0] == 0 && m[1] == 1 && m[2] == 1 && m[3] == 2 && m[4] == 2 && m[5] == 3;
        std::vector<std::uint32_t> pixels((size_t) (wide * high), 0u);
        const auto first = comp.composite(cabin.frame(1, 0.6, 0, 0.5, 0.3, 2.0), reinterpret_cast<std::uint8_t*>(pixels.data()), wide * 4);
        bool opaque = true;
        for (auto p : pixels) opaque = opaque && (p >> 24) == 255u;
        const bool ok = host && levels && steps && first.w == wide && first.h == high && opaque;
        failed += ! ok;
        std::printf("%s compositor   1000 x 663: host masks %d, four levels %d, thresholds 43/128/213 %d, opaque %d\n", ok ? "ok  " : "FAIL", (int) host, (int) levels, (int) steps, (int) opaque);
    }

    // the compositor: a full first frame, nothing on a repeat, only the changed cells after that
    {
        Compositor comp;
        const int wide = 1120, high = 742;
        comp.resize(wide, high);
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
