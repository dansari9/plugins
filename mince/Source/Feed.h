// What crosses between the audio thread and the window, none of it with a lock: whole values, newest wins (Latest); where the
// playhead is (Frame); the pictures' columns (Columns); lanes that were held and let go (Take); and the sound that came in,
// filed by where in the bar it was (Capture), which is what the picture of the coming bar is drawn from.
#pragma once
#include "Engine.h"
#include <atomic>
#include <memory>

namespace mince
{
// One writer, one reader, neither ever waits: three copies, and the middle one changes hands.
template <class T> class Latest
{
public:
    T& back() { return slots[write]; } // the writer's: fill it, then publish
    void publish() { write = middle.exchange(write | fresh, std::memory_order_acq_rel) & 3u; }
    bool fetch() // the reader's: is there a newer one? Then front() is it
    {
        if ((middle.load(std::memory_order_relaxed) & fresh) == 0) return false;
        read = middle.exchange(read, std::memory_order_acq_rel) & 3u;
        return true;
    }
    const T& front() const { return slots[read]; }

private:
    static constexpr unsigned fresh = 4;
    std::array<T, 3> slots {};
    unsigned write = 0, read = 1;
    std::atomic<unsigned> middle { 2 };
};

struct Score // what a project keeps beside the parameters, on its way to the engine
{
    Bank patterns {};
    std::int32_t seed = 1;
    int jumps = 0; // counts the times the pattern is to change at once, not at the bar
};

constexpr double nowhere = 1e300;
struct Frame // at the end of every block
{
    double ms = 0, ppq = 0, end = 0, bpm = 120, fs = 48000; // ppq: at `ms`, the processor's clock; end: where the block ended
    double block = 0;                                       // its length in ms
    std::int64_t loop = 0;
    int pattern = 0;
    bool active = false; // the host plays, or sound comes in
    std::array<double, numLanes> held {}; // in steps, where the engine placed each held lane, or nowhere
};

struct Columns // the engine's pictures as they are closed; a column being written while it is read is flagged again
{
    std::array<std::atomic<float>, numStages * wide> pic {};
    std::array<std::atomic<bool>, wide> fresh {};
    unsigned seen = 0;
    void take(Engine& e) // audio thread
    {
        if (e.closed == seen) return;
        seen = e.closed;
        for (std::size_t c = 0; c < wide; ++c)
        {
            if (e.fresh[c] == 0) continue;
            e.fresh[c] = 0;
            for (std::size_t s = 0; s < numStages; ++s) pic[s * wide + c].store(e.pic[s * wide + c], std::memory_order_relaxed);
            fresh[c].store(true, std::memory_order_release);
        }
    }
};

struct Take // a lane was held from here to here, in steps
{
    int lane = 0;
    Values v {};
    double from = 0, to = 0;
};
class Takes
{
public:
    void push(const Take& t)
    {
        const auto w = written.load(std::memory_order_relaxed);
        if (w - read.load(std::memory_order_acquire) >= ring.size()) return;
        ring[w % ring.size()] = t;
        written.store(w + 1, std::memory_order_release);
    }
    bool pop(Take& t)
    {
        const auto r = read.load(std::memory_order_relaxed);
        if (r == written.load(std::memory_order_acquire)) return false;
        t = ring[r % ring.size()];
        read.store(r + 1, std::memory_order_release);
        return true;
    }

private:
    std::array<Take, 32> ring {};
    std::atomic<unsigned> written { 0 }, read { 0 };
};

// A lane's hold, whole in one word: the values, and a bit that says it is on.
inline std::uint64_t packed(const Values* v)
{
    if (v == nullptr) return 0;
    std::uint64_t w = 1;
    for (const auto x : *v) w = w << 8 | static_cast<std::uint8_t>(x);
    return w;
}
inline Values unpacked(std::uint64_t w)
{
    Values v {};
    for (std::size_t i = v.size(); i-- > 0; w >>= 8) v[i] = static_cast<std::int8_t>(static_cast<std::uint8_t>(w & 255));
    return v;
}

// The last ten seconds of sound that came in, and for every 1/32 of a quarter in two bars, where on it that moment was last
// heard. The reader may meet a slot half way through a change: it then draws one picture a little wrong, no more.
class Capture
{
public:
    static constexpr std::int64_t size = 1 << 19;
    static constexpr int slots = 256, perQuarter = 32;

    void prepare(double sampleRate)
    {
        every = sampleRate > 100000 ? 4 : sampleRate > 50000 ? 2 : 1, count = 0, next = nowhere;
        rate.store(sampleRate / every, std::memory_order_relaxed);
        for (auto& s : table) s.at.store(-1, std::memory_order_relaxed);
        written.store(0, std::memory_order_release);
    }
    // Audio thread: n samples from `ppq` on.
    void write(const float* L, const float* R, int n, double ppq, double per)
    {
        const auto w0 = written.load(std::memory_order_relaxed);
        const auto file = [&](double k, double sample) {
            auto& s = table[static_cast<std::size_t>(static_cast<std::int64_t>(k) & (slots - 1))];
            s.at.store(std::max<std::int64_t>(0, w0 + static_cast<std::int64_t>(std::floor(sample / every))), std::memory_order_relaxed);
            s.stamp.store(static_cast<std::int64_t>(k), std::memory_order_release);
        };
        double k = std::floor(ppq * perQuarter);
        if (std::abs(ppq - next) > 1 / 64.0) file(k, (k / perQuarter - ppq) / per); // it jumped into the middle of one
        for (k += 1; k / perQuarter < ppq + n * per; k += 1) file(k, (k / perQuarter - ppq) / per);
        next = ppq + n * per;
        auto w = w0;
        for (int i = 0; i < n; ++i)
        {
            if (count == 0 || std::abs(L[i]) > std::abs(l)) l = L[i]; // of every two or four samples, the loudest
            if (count == 0 || std::abs(R[i]) > std::abs(r)) r = R[i];
            if (++count < every) continue;
            count = 0;
            const auto at = static_cast<std::size_t>(w++ & (size - 1));
            left[at].store(l, std::memory_order_relaxed), right[at].store(r, std::memory_order_relaxed);
        }
        written.store(w, std::memory_order_release);
    }
    // The reader: where on the tape the sound for slot k is, one of the bar's `barSlots`: that very moment if it has been heard, or
    // else the same place in the bar that was heard last. -1: never.
    std::int64_t find(std::int64_t k, int barSlots) const
    {
        std::int64_t best = -1;
        const auto oldest = written.load(std::memory_order_acquire) - size + 4096;
        for (int j = 0; j < slots; j += barSlots)
        {
            const auto& s = table[static_cast<std::size_t>((k - j) & (slots - 1))];
            const auto stamp = s.stamp.load(std::memory_order_acquire), at = s.at.load(std::memory_order_relaxed);
            if (at < 0 || at < oldest) continue;
            if (stamp == k) return at;
            best = std::max(best, at);
        }
        return best;
    }
    std::pair<float, float> operator[](std::int64_t i) const
    {
        const auto at = static_cast<std::size_t>(i & (size - 1));
        return { left[at].load(std::memory_order_relaxed), right[at].load(std::memory_order_relaxed) };
    }
    std::int64_t heard() const { return written.load(std::memory_order_acquire); }
    std::atomic<double> rate { 48000 }; // of the tape

private:
    struct Slot
    {
        std::atomic<std::int64_t> stamp { 0 }, at { -1 };
    };
    std::unique_ptr<std::atomic<float>[]> left { new std::atomic<float>[static_cast<std::size_t>(size)]() }, right { new std::atomic<float>[static_cast<std::size_t>(size)]() };
    std::array<Slot, slots> table;
    std::atomic<std::int64_t> written { 0 };
    double next = nowhere;
    int every = 1, count = 0;
    float l = 0, r = 0;
};
} // namespace mince
