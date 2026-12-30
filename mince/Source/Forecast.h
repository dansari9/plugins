// What the pattern is about to do to the sound: the engine itself, run on its own thread over the last bar that was heard, after
// every edit and at every bar line (the site's public/dsp/mince-forecast.js). Before anything has been heard it has a plain beat.
// It exists while the window is open, and only the newest question ever waits.
#pragma once
#include "Feed.h"
#include <juce_core/juce_core.h>

namespace mince
{
class Forecast final : private juce::Thread
{
public:
    struct Question
    {
        Pattern blocks;
        int rate = 1, swing = 50, mix = 100;
        unsigned on = (1u << numLanes) - 1;
        std::int32_t seed = 1;
        std::int64_t bar = 0, loop = 0;
        double bpm = 120;
        bool live = false;
    };
    using Pictures = std::array<float, numStages * wide>;

    explicit Forecast(const Capture& heard) : Thread("mince forecast"), capture(heard) { startThread(Priority::low); }
    ~Forecast() override { signalThreadShouldExit(), notify(), stopThread(4000); }

    void ask(const Question& q)
    {
        {
            const juce::ScopedLock lock(guard);
            question = q, waiting = true, ++asked;
        }
        notify();
    }
    bool answer(Pictures& to, double& gain) // if there is a new one
    {
        const juce::ScopedLock lock(guard);
        if (!ready) return false;
        ready = false, to = picture, gain = scale;
        return true;
    }
    bool settled() const // nothing asked that has not been answered
    {
        const juce::ScopedLock lock(guard);
        return answered == asked && !ready;
    }

private:
    void run() override
    {
        while (!threadShouldExit())
        {
            Question q;
            int number = 0;
            {
                const juce::ScopedLock lock(guard);
                if (std::exchange(waiting, false)) q = question, number = asked;
            }
            if (number == 0)
            {
                wait(-1);
                continue;
            }
            if (!work(q)) return;
            const juce::ScopedLock lock(guard);
            picture = engine->pic, answered = number, ready = true;
            float loudest = 0;
            for (std::size_t c = 0; c < wide; ++c) loudest = std::max(loudest, picture[c]);
            scale = 1 / std::max(0.1, static_cast<double>(loudest)); // the loudest of the bar fills a clip
        }
    }
    bool work(const Question& q)
    {
        const double fs = capture.rate.load(), bar = unitsInStep[q.rate], per = q.bpm / 60 / fs; // the bar in quarters: 16 steps
        if (engine == nullptr || engine->fs < fs || engine->fs > fs) engine = std::make_unique<Engine>(fs);
        const int n = static_cast<int>(nearest(bar / per)), slots = static_cast<int>(bar) * Capture::perQuarter;
        for (auto& c : sound) c.assign(static_cast<std::size_t>(n), 0.0f);
        bool any = false;
        const auto first = q.bar * slots;
        for (int k = 0; k < slots; ++k) // the bar as it was last heard, a 1/32 of a quarter at a time
        {
            const int from = static_cast<int>(std::ceil(static_cast<double>(k) / slots * n)), to = std::min(n, static_cast<int>(std::ceil(static_cast<double>(k + 1) / slots * n)));
            const auto at = capture.find(first + k, slots), most = capture.heard();
            if (at < 0) continue;
            for (int i = from; i < to && at + i - from < most; ++i)
            {
                const auto [l, r] = capture[at + i - from];
                sound[0][static_cast<std::size_t>(i)] = l, sound[1][static_cast<std::size_t>(i)] = r;
                any = any || std::abs(l) > 0.001f || std::abs(r) > 0.001f;
            }
        }
        if (!any && !q.live) sound[0] = beat(fs, n, 0.25 / per), sound[1] = sound[0];

        auto bank = std::make_unique<Bank>();
        (*bank)[0] = q.blocks;
        auto& e = *engine;
        e.reset(), e.setState(*bank, q.rate, q.swing, q.mix / 100.0, q.on, q.seed);
        e.playing = 0, e.queued = -1, e.rolling = true, e.loop = q.loop;
        std::array<float, 512> a {}, b {};
        for (int pass = 0; pass < 2; ++pass) // the bar before, for what rings on from it, then the bar
            for (int at = 0; at < n; at += static_cast<int>(a.size()))
            {
                if (threadShouldExit()) return false;
                e.process(sound[0].data() + at, sound[1].data() + at, a.data(), b.data(), std::min(static_cast<int>(a.size()), n - at), { q.bpm, static_cast<double>(q.bar - 1 + pass) * bar + at * per, true });
            }
        e.close();
        return true;
    }

    const Capture& capture;
    std::unique_ptr<Engine> engine;
    std::array<std::vector<float>, 2> sound;
    juce::CriticalSection guard;
    Question question;
    Pictures picture {};
    double scale = 1;
    int asked = 0, answered = 0;
    bool waiting = false, ready = false;
};
} // namespace mince
