// A pattern as one line of text, for the project: "repeat 12 4 2 2 0 0 100;verb 12 2 75 60 70 100", which is a lane by name, a first
// step from 0, a length, then its knobs in order. Reading takes nothing on trust: a value out of range is brought into it, one
// that is missing is the lane's own start, and a block that is not one, or lies on another, is left out.
#pragma once
#include "Engine.h"
#include <string_view>

namespace mince
{
inline std::string write(const Pattern& pattern)
{
    std::string out;
    for (const auto& b : pattern)
    {
        if (!out.empty()) out += ';';
        out += lanes()[static_cast<std::size_t>(b.l)].id;
        out += ' ' + std::to_string(b.at) + ' ' + std::to_string(b.len);
        for (int i = 0; i < knobsOf[b.l]; ++i) out += ' ' + std::to_string(b.v[static_cast<std::size_t>(i)]);
    }
    return out;
}
inline bool isFree(const Pattern& p, int l, int at, int len, int but = -1)
{
    if (at < 0 || at + len > steps) return false;
    for (int i = 0; i < p.count; ++i)
        if (i != but && p[i].l == l && at < p[i].at + p[i].len && p[i].at < at + len) return false;
    return true;
}
inline Pattern read(std::string_view text)
{
    Pattern out;
    while (!text.empty())
    {
        auto one = text.substr(0, text.find(';'));
        text.remove_prefix(std::min(text.size(), one.size() + 1));
        const auto word = [&] {
            const auto w = one.substr(0, one.find(' '));
            one.remove_prefix(std::min(one.size(), w.size() + 1));
            return w;
        };
        const auto number = [&](int& to) { // a whole number of at most four digits
            auto w = word();
            const bool minus = !w.empty() && w[0] == '-';
            if (minus) w.remove_prefix(1);
            if (w.empty() || w.size() > 4) return false;
            to = 0;
            for (const char c : w)
            {
                if (c < '0' || c > '9') return false;
                to = 10 * to + (c - '0');
            }
            if (minus) to = -to;
            return true;
        };
        const auto name = word();
        int l = 0, at = 0, len = 0;
        while (l < numLanes && name != lanes()[static_cast<std::size_t>(l)].id) ++l;
        if (l == numLanes || !number(at) || !number(len) || at < 0 || at >= steps || len < 1 || len > steps || !isFree(out, l, at, len)) continue;
        Block b;
        b.l = static_cast<std::int8_t>(l), b.at = static_cast<std::int8_t>(at), b.len = static_cast<std::int8_t>(len), b.v = startsOf(l);
        const auto& knobs = lanes()[static_cast<std::size_t>(l)].knobs;
        for (std::size_t i = 0; i < knobs.size(); ++i)
            if (int v = 0; number(v)) b.v[i] = static_cast<std::int8_t>(std::clamp(v, knobs[i].min, knobs[i].max));
        out.push(b);
    }
    return out;
}
} // namespace mince
