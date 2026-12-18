#include "Check.h"
#include "dsp/modules/Push.h"
#include "loops/Loops.h"
#include <bit>
#include <cstdint>

namespace
{
using snap::Push;
using Buffer = juce::AudioBuffer<float>;
constexpr double fs = 48000, twoPi = juce::MathConstants<double>::twoPi;
constexpr int delay = 144, multiples = static_cast<int>(snap::pushConstants::stageCounts.size());

float sine(int i, double hz) { return static_cast<float>(std::sin(twoPi * hz * i / fs)); }

Buffer render(const Buffer& in, Push::Params p, int block = 64, bool lowLatency = false, double rate = fs)
{
    Push push;
    push.setParams(p);
    push.prepare(rate, in.getNumChannels(), block, lowLatency);
    CHECK(push.latency() == (lowLatency ? snap::constants::lowLatencyMaskLookahead : static_cast<int>(std::lround(rate * 0.003))));
    Buffer out(in);
    for (int start = 0; start < out.getNumSamples(); start += block)
    {
        const int n = std::min(block, out.getNumSamples() - start);
        Buffer view(out.getArrayOfWritePointers(), out.getNumChannels(), start, n);
        push.process(view, n);
    }
    return out;
}

double energy(const Buffer& a, int start, int end, const Buffer* dry = nullptr)
{
    double sum = 0;
    for (int i = start; i < end; ++i)
    {
        const double x = a.getSample(0, i) - (dry != nullptr ? dry->getSample(0, i) : 0.0f);
        sum += x * x;
    }
    return sum;
}

double bin(const Buffer& a, double hz, int n, const Buffer* dry = nullptr)
{
    double re = 0, im = 0;
    for (int i = a.getNumSamples() - n; i < a.getNumSamples(); ++i)
    {
        const double x = a.getSample(0, i) - (dry != nullptr ? dry->getSample(0, i) : 0.0f);
        const double phase = twoPi * hz * i / fs;
        re += x * std::cos(phase), im += x * std::sin(phase);
    }
    return 2 * std::hypot(re, im) / n;
}

void testDelayAndMix()
{
    for (int channels : { 1, 2 })
    {
        Buffer in(channels, 4251);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < in.getNumSamples(); ++i)
                in.setSample(c, i, loops::noise(static_cast<juce::uint32>(i + c * in.getNumSamples())));

        for (int mult = 0; mult < multiples; ++mult)
        {
            auto checkDelayed = [&](const Buffer& out, int latency) {
                bool exact = true;
                for (int c = 0; c < channels; ++c)
                    for (int i = 0; i < in.getNumSamples(); ++i)
                    {
                        const float expected = i < latency ? 0.0f : in.getSample(c, i - latency);
                        exact &= std::bit_cast<std::uint32_t>(out.getSample(c, i)) == std::bit_cast<std::uint32_t>(expected);
                    }
                CHECK(exact);
            };
            Push::Params p;
            p.mult = mult;
            for (bool lowLatency : { false, true })
                for (int block : { 1, 64, 4096 })
                    checkDelayed(render(in, p, block, lowLatency), lowLatency ? snap::constants::lowLatencyMaskLookahead : delay);

            p.amount = 1, p.mix = 0;
            const auto dry = render(in, p);
            checkDelayed(dry, delay);
            p.mix = 0.5f;
            const auto half = render(in, p);
            p.mix = 1;
            const auto wet = render(in, p);
            float error = 0;
            for (int c = 0; c < channels; ++c)
                for (int i = 0; i < in.getNumSamples(); ++i)
                    error = std::max(error, std::abs(half.getSample(c, i) - 0.5f * (dry.getSample(c, i) + wet.getSample(c, i))));
            CHECK(error < 2.0e-7f);
        }
    }
}

void testFocusAndTarget()
{
    Buffer in(1, 19200);
    for (int i = 0; i < in.getNumSamples(); ++i)
        in.setSample(0, i, 0.32f * sine(i, 60) + 0.55f * sine(i, 5000));
    Push::Params p;
    p.focusLo = 2000;
    const auto focusedDry = render(in, p);
    p.amount = 1;
    const auto focused = render(in, p);
    const double bass = bin(focused, 60, 9600);
    CHECK(std::abs(20 * std::log10(bass / 0.32)) < 0.2);
    for (double hz : { 0.0, 60.0, 120.0, 180.0 })
        CHECK(bin(focused, hz, 9600, &focusedDry) < bass * 0.001);
    CHECK(bin(focused, 15000, 9600, &focusedDry) > 0.01);

    const int hit = 4800;
    for (int i = 0; i < in.getNumSamples(); ++i)
    {
        const float amp = i < hit ? 0.01f : 0.12f + 0.74f * std::exp(-static_cast<float>(i - hit) / 3400.0f);
        in.setSample(0, i, amp * sine(i - hit, 200));
    }
    p = {};
    const auto dry = render(in, p);
    p.amount = 1;
    const auto wet = render(in, p);
    p.target = -1;
    const auto transient = render(in, p);
    p.target = 1;
    const auto sustain = render(in, p);
    const int onset = hit + delay, headEnd = onset + 320, tailStart = onset + 6700, tailEnd = onset + 11500;
    const double head = energy(wet, onset, headEnd, &dry), tail = energy(wet, tailStart, tailEnd, &dry);
    CHECK(head > 0.01 && tail > 0.001);
    CHECK(energy(transient, onset, headEnd, &dry) > head * 0.50);
    CHECK(energy(sustain, onset, headEnd, &dry) < head * 0.10);
    CHECK(energy(transient, tailStart, tailEnd, &dry) < tail * 0.001);
    CHECK(energy(sustain, tailStart, tailEnd, &dry) > tail * 0.90);
}

void testStages()
{
    Buffer sineIn(1, 9600);
    for (int i = 0; i < sineIn.getNumSamples(); ++i)
        sineIn.setSample(0, i, 0.65f * sine(i, 1100));
    const auto loop = loops::make(1, fs, 0.25);
    Buffer quiet(loop); // the curve is level-independent: a -30 dB loop keeps its peak too
    quiet.applyGain(0.0316f);
    for (const auto* in : { static_cast<const Buffer*>(&sineIn), static_cast<const Buffer*>(&loop), static_cast<const Buffer*>(&quiet) })
    {
        Push::Params p;
        const auto dry = render(*in, p);
        const int end = in->getNumSamples();
        const auto peak = [end](const Buffer& b) { return b.getMagnitude(0, delay, end - delay); };
        const auto crest = [&](const Buffer& b) { return peak(b) / std::sqrt(energy(b, delay, end) / (end - delay)); };
        const float dryPeak = peak(dry);
        double previous = crest(dry);
        p.amount = 1;
        for (int mult = 0; mult < multiples; ++mult)
        {
            p.mult = mult;
            const auto pushed = render(*in, p);
            const double current = crest(pushed);
            CHECK(current < previous * 0.98);
            CHECK(std::abs(20 * std::log10(peak(pushed) / dryPeak)) <= 1.5);
            previous = current;
        }
        p.amount = 0.02f;
        const auto soft = render(*in, p);
        CHECK(10 * std::log10(energy(soft, delay, end, &dry) / energy(dry, delay, end)) < -45);
    }

    Push::Params p;
    p.amount = 1, p.mult = 2, p.tone = -1;
    const auto dark = render(loop, p);
    p.tone = 1;
    const auto bright = render(loop, p);
    CHECK(energy(bright, delay, loop.getNumSamples(), &dark) > 0.01);
}

void testAutomationAndBounds()
{
    Push push;
    Push::Params p;
    constexpr int block = 64;
    Buffer buf(2, block);
    push.prepare(fs, 2, block, false);
    float lastIn = 0, lastOut = 0, inputStep = 0, outputStep = 0;
    bool returnedToDry = true;
    takeAudioAllocations();
    for (int b = 0; b < 144; ++b)
    {
        for (int i = 0; i < block; ++i)
        {
            const float x = 0.42f * sine(b * block + i, 730);
            inputStep = std::max(inputStep, std::abs(x - lastIn)), lastIn = x;
            buf.setSample(0, i, x), buf.setSample(1, i, -x);
        }
        p.amount = b < 10 || b >= 120 ? 0.0f : static_cast<float>(b % 23) / 22;
        p.tone = b % 3 == 0 ? -1.0f : 1.0f;
        p.mult = (b / 9) % multiples;
        setAudioThread(true);
        push.setParams(p), push.process(buf, block);
        setAudioThread(false);
        for (int i = 0; i < block; ++i)
        {
            const float y = buf.getSample(0, i);
            outputStep = std::max(outputStep, std::abs(y - lastOut)), lastOut = y;
            if (b >= 135)
                returnedToDry &= y == 0.42f * sine(b * block + i - delay, 730);
        }
    }
    setAudioThread(true);
    push.reset();
    setAudioThread(false);
    CHECK(takeAudioAllocations() == 0);
    // Push at full drive (4.5 since 0.5) squares the sine itself, so its own edges are steeper than the input's; a click
    // from a switch would be far larger still.
    CHECK(returnedToDry && outputStep < 6.0f * inputStep);

    Buffer noise(1, 8192);
    for (int i = 0; i < noise.getNumSamples(); ++i)
        noise.setSample(0, i, loops::noise(static_cast<juce::uint32>(i)));
    for (double rate : { 44100.0, 192000.0, 768000.0 })
        for (int mult = 0; mult < multiples; ++mult)
            for (float tone : { -1.0f, 0.0f, 1.0f })
            {
                p = {};
                p.mult = mult, p.amount = 1, p.tone = tone;
                const auto out = render(noise, p, 4096, false, rate);
                // Full-scale noise: the stages stop at the smooth ceiling; tone's post-shelf stays well within bounds.
                CHECK(std::all_of(out.getReadPointer(0), out.getReadPointer(0) + out.getNumSamples(),
                                  [](float v) { return std::isfinite(v) && std::abs(v) < 2.5f; }));
            }
}

void testAntialiasingCeilingAndDensity()
{
    // 1. High-frequency sine aliasing check at x4 80%: 9 kHz tone's 3rd harmonic (27 kHz) folds to 21 kHz and
    //    5th harmonic (45 kHz) folds to 3 kHz at 1x SR; with 2x halfband OS + ADAA1, fold-back stays deeply suppressed.
    Buffer hf(1, 16384);
    for (int i = 0; i < hf.getNumSamples(); ++i)
        hf.setSample(0, i, 0.5f * sine(i, 9000));
    Push::Params p;
    p.amount = 0.8f, p.mult = 2;
    const auto hfOut = render(hf, p);
    const double fund = bin(hfOut, 9000, 8192);
    const double fold3 = bin(hfOut, 21000, 8192); // 48k - 27k
    const double fold5 = bin(hfOut, 3000, 8192);  // 48k - 45k
    CHECK(fund > 0.35);
    CHECK(20.0 * std::log10((fold3 + 1e-12) / fund) < -33.0);
    CHECK(20.0 * std::log10((fold5 + 1e-12) / fund) < -60.0);

    // 2. Click-free 20 Hz -> 20 kHz logarithmic sine sweep at x4 80%: zero isolated 2nd-difference click spikes.
    const int sweepLen = 48000;
    Buffer sweep(1, sweepLen);
    const double f0 = 20.0, f1 = 20000.0, dur = sweepLen / fs, k = std::log(f1 / f0) / dur;
    const int fade = 960;
    for (int i = 0; i < sweepLen; ++i)
    {
        const double t = i / fs;
        double w = 1.0;
        if (i < fade)
            w = 0.5 - 0.5 * std::cos(juce::MathConstants<double>::pi * i / fade);
        else if (i >= sweepLen - fade)
            w = 0.5 - 0.5 * std::cos(juce::MathConstants<double>::pi * (sweepLen - 1 - i) / fade);
        sweep.setSample(0, i, static_cast<float>(0.5 * w * std::sin(twoPi * f0 * (std::exp(k * t) - 1.0) / k)));
    }
    const auto sweepOut = render(sweep, p, 256);
    const int d2Len = sweepLen - delay - 2;
    std::vector<float> absD2(static_cast<size_t>(d2Len), 0.0f);
    for (int i = 0; i < d2Len; ++i)
    {
        const int idx = delay + 2 + i;
        const float d2 = std::abs(sweepOut.getSample(0, idx) - 2.0f * sweepOut.getSample(0, idx - 1) + sweepOut.getSample(0, idx - 2));
        CHECK(std::isfinite(d2));
        absD2[static_cast<size_t>(i)] = d2;
    }
    // Check that no sample has an isolated 2nd-difference click (|d2| >= 0.08 and >= 10x its 2 ms neighborhood RMS).
    int sweepClicks = 0;
    const int halfWin = 48;
    for (int i = halfWin; i < d2Len - halfWin; ++i)
    {
        const float v = absD2[static_cast<size_t>(i)];
        if (v < 0.08f)
            continue;
        double bgSq = 0.0;
        int count = 0;
        for (int j = i - halfWin; j <= i + halfWin; ++j)
            if (std::abs(j - i) > 3)
                bgSq += static_cast<double>(absD2[static_cast<size_t>(j)]) * absD2[static_cast<size_t>(j)], ++count;
        const float bgRms = std::max(1.0e-3f, static_cast<float>(std::sqrt(bgSq / count)));
        if (v / bgRms >= 10.0f)
            ++sweepClicks;
    }
    CHECK(sweepClicks == 0);

    // 3. Smooth ceiling and limitDb() meter on hot drum input (> 0 dBFS peaks).
    Push hotPush;
    p = {};
    p.amount = 0.8f, p.mult = 1;
    hotPush.setParams(p);
    hotPush.prepare(fs, 2, 256, false);
    auto hotLoop = loops::make(2, fs, 0.5);
    hotLoop.applyGain(1.8f); // push hot peaks above 0 dBFS into the smooth C2 ceiling
    float maxOut = 0.0f;
    float minLimitDb = 0.0f;
    for (int start = 0; start < hotLoop.getNumSamples(); start += 256)
    {
        const int n = std::min(256, hotLoop.getNumSamples() - start);
        Buffer view(hotLoop.getArrayOfWritePointers(), 2, start, n);
        hotPush.process(view, n);
        maxOut = std::max(maxOut, view.getMagnitude(0, n));
        minLimitDb = std::min(minLimitDb, hotPush.limitDb());
    }
    CHECK(maxOut <= 1.25f);
    CHECK(minLimitDb < -1.0f);

    // Idle push reports 0 dB limiting.
    p.amount = 0.0f;
    hotPush.setParams(p);
    hotPush.reset();
    Buffer idleBuf(2, 256);
    idleBuf.clear();
    hotPush.process(idleBuf, 256);
    CHECK(hotPush.limitDb() == 0.0f);
}
} // namespace

void testPush()
{
    testDelayAndMix();
    testFocusAndTarget();
    testStages();
    testAutomationAndBounds();
    testAntialiasingCeilingAndDensity();
}
