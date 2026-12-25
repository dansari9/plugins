#include "Liven.h"
#include "Lanes.h"
#include "Presets.h"
#include "Reeds.h"
#include "ReedsGolden.h"
#include <juce_cryptography/juce_cryptography.h>
#include <cstdlib>
#include <chrono>
#include <complex>
#include <cstring>
#include <limits>
#include <numeric>
#include <iostream>
#include <random>
#include <sstream>

static void applyFixture(LivenProcessor& processor, int index)
{
    if (!juce::isPositiveAndBelow(index, liven::numPresets))
        return;
    const auto& values = liven::presets[index].values;
    for (size_t i = 0; i < values.size(); ++i)
        processor.apvts.getParameter(liven::ids[i])->setValueNotifyingHost(static_cast<float>(values[i]));
}

// Real processor, interleaved stereo f32, 128 samples per block as on the site.
static int renderFile(const juce::StringArray& args)
{
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(args[1]);
    juce::MemoryBlock input;
    if (!file.loadFileAsData(input) || input.getSize() == 0 || input.getSize() % (2 * sizeof(float)) != 0)
        return 1;
    const bool frames = args[0] == "--frames", plots = args[0] == "--plots";
    liven::Lanes lanes;
    juce::MemoryInputStream in(input, false);
    juce::MemoryOutputStream out;
    LivenProcessor processor;
    double rate = 48000.0;
    juce::RangedAudioParameter* sweep = nullptr;
    for (int i = 3; i < args.size(); ++i)
    {
        const auto id = args[i].upToFirstOccurrenceOf("=", false, false);
        const auto value = args[i].fromFirstOccurrenceOf("=", false, false);
        if (id == "rate_hz")
            rate = value.getDoubleValue();
        else if (id == "preset")
            applyFixture(processor, value.getIntValue());
        else if (id == "sweep")
        {
            sweep = processor.apvts.getParameter(value);
            if (sweep == nullptr || value == "bypass") return 1;
        }
        else if (auto* param = processor.apvts.getParameter(id))
            param->setValueNotifyingHost(param->convertTo0to1(value.getFloatValue()));
        else
        {
            std::cerr << "Unknown render option " << id << '\n';
            return 1;
        }
    }
    if (!std::isfinite(rate) || rate < 44100.0 || rate > 192000.0)
        return 1;
    processor.prepareToPlay(rate, 128);
    juce::AudioBuffer<float> buffer(2, 128);
    juce::MidiBuffer midi;
    int remaining = static_cast<int>(input.getSize() / (2 * sizeof(float)));
    std::ostringstream frameText;
    frameText.imbue(std::locale::classic());
    frameText.precision(17);
    for (int b = 0; remaining > 0; ++b)
    {
        if (sweep != nullptr && b > 0 && b % 12 == 0)
        {
            const int step = (b / 12 - 1) % 20;
            sweep->setValueNotifyingHost(static_cast<float>(step <= 10 ? step : 20 - step) / 10.0f);
        }
        const int count = std::min(128, remaining);
        juce::AudioBuffer<float> block(buffer.getArrayOfWritePointers(), 2, count);
        for (int i = 0; i < count; ++i)
            for (int channel = 0; channel < 2; ++channel)
                block.setSample(channel, i, in.readFloat());
        processor.processBlock(block, midi);
        if (plots)
        {
            // Every 300 blocks, each lane's cells as drawn: dots, ink, back dots, back ink.
            liven::Frame frame;
            while (processor.feed.pop(frame))
                lanes.add(frame);
            if ((b + 1) % 300 == 0)
            {
                const char* separator = "[";
                for (std::size_t lane = 0; lane < liven::numControls; ++lane)
                    for (const auto& cell : lanes.plot(lane))
                    {
                        frameText << separator << int(cell.dots) << ',' << cell.ink << ',' << int(cell.back) << ',' << cell.backInk;
                        separator = ",";
                    }
                frameText << "]\n";
            }
        }
        else if (frames)
        {
            liven::Frame frame;
            while (processor.feed.pop(frame))
            {
                frameText << '[' << frame.sequence << ',' << frame.enabled;
                for (auto x : frame.pitchStep) frameText << ',' << x;
                for (auto x : frame.phaseHz) frameText << ',' << x;
                frameText << ',' << frame.panGain << ',' << frame.gapSeconds;
                for (auto x : frame.energy) frameText << ',' << x;
                frameText << ',' << frame.midEnergy << ',' << frame.leftEnergy << ',' << frame.rightEnergy << ',' << frame.cross
                          << ',' << frame.feedEnergy << ',' << frame.midLow << ',' << frame.midHigh << ',' << frame.mixGain << "]\n";
            }
        }
        else
            for (int i = 0; i < count; ++i)
                for (int channel = 0; channel < 2; ++channel)
                    out.writeFloat(block.getSample(channel, i));
        remaining -= count;
    }
    const auto output = juce::File::getCurrentWorkingDirectory().getChildFile(args[2]);
    if (frames || plots)
    {
        const auto data = frameText.str();
        return output.replaceWithData(data.data(), data.size()) ? 0 : 1;
    }
    return output.replaceWithData(out.getData(), out.getDataSize()) ? 0 : 1;
}

namespace
{
using liven::Controls;
using liven::Engine;
using liven::Stereo;

constexpr std::array<double, 5> sampleRates { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 };
constexpr Controls full { 1, 1, 1, 1, 1, 1 };
int failures = 0;

void check(bool pass, const char* name)
{
    std::cout << (pass ? "PASS " : "FAIL ") << name << '\n';
    failures += pass ? 0 : 1;
}

bool same(float a, float b) { return std::memcmp(&a, &b, sizeof(a)) == 0; }
bool same(Stereo a, Stereo b) { return same(a.left, b.left) && same(a.right, b.right); }

void set(LivenProcessor& processor, std::size_t index, double normal)
{
    auto* param = processor.apvts.getParameter(liven::ids[index]);
    param->setValueNotifyingHost(static_cast<float>(normal));
}

std::vector<Stereo> noise(int count)
{
    std::mt19937 rng(0x91de7u);
    auto sample = [&] { return static_cast<float>(static_cast<double>(rng()) * (2.0 / 4294967296.0) - 1.0); };
    std::vector<Stereo> audio(static_cast<std::size_t>(count));
    for (auto& x : audio) x = { sample(), sample() };
    audio[0] = { -0.0f, -0.0f };
    audio[1] = { 0.0f, -0.0f };
    return audio;
}

std::vector<Stereo> runProcessor(const std::vector<Stereo>& input, const Controls& controls,
                                 double rate, int channels, int blockSize, bool reset = false)
{
    LivenProcessor p;
    p.setChannelLayoutOfBus(true, 0, channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo());
    for (std::size_t i = 0; i < controls.size(); ++i) set(p, i, controls[i]);
    p.prepareToPlay(rate, 4096);
    juce::AudioBuffer<float> storage(2, 4096);
    juce::MidiBuffer midi;
    std::vector<Stereo> output;
    output.reserve(input.size());
    std::mt19937 rng(325u);
    auto render = [&] {
        output.clear();
        for (std::size_t offset = 0; offset < input.size();)
        {
            const int size = blockSize == 0 ? 1 + static_cast<int>(rng() % 4096u) : blockSize;
            const auto count = std::min(static_cast<std::size_t>(size), input.size() - offset);
            juce::AudioBuffer<float> block(storage.getArrayOfWritePointers(), 2, static_cast<int>(count));
            for (std::size_t i = 0; i < count; ++i)
            {
                block.setSample(0, static_cast<int>(i), input[offset + i].left);
                block.setSample(1, static_cast<int>(i), input[offset + i].right);
            }
            p.processBlock(block, midi);
            for (std::size_t i = 0; i < count; ++i)
                output.push_back({ block.getSample(0, static_cast<int>(i)), block.getSample(1, static_cast<int>(i)) });
            offset += count;
        }
    };
    render();
    if (reset)
    {
        p.reset();
        render();
    }
    return output;
}

void testNull()
{
    const auto in = noise(12517);
    bool ok = true;
    for (double rate : sampleRates)
        for (int channels : { 1, 2 })
            for (auto controls : { Controls { 0, 0, 0, 0, 0, 0.73 }, Controls { 1, 1, 1, 1, 1, 0 } })
            {
                const auto out = runProcessor(in, controls, rate, channels, 0);
                for (std::size_t i = 0; i < in.size(); ++i)
                    ok &= same(out[i], { in[i].left, channels == 1 ? in[i].left : in[i].right });
            }
    check(ok, "all-zero depths and zero mix null bit-exactly including signed zero, mono and stereo, five rates");
}

template <unsigned lane>
bool testMask(const std::vector<Stereo>& input)
{
    Engine zero, masked;
    std::mt19937 rng(7515u);
    bool ok = true;
    for (int setting = 0; setting < 50; ++setting)
    {
        Controls controls;
        for (auto& c : controls) c = static_cast<double>(rng() % 1001u) / 1000.0;
        masked.prepare(48000, controls);
        controls[lane] = 0.0;
        zero.prepare(48000, controls);
        for (const auto& x : input)
            ok &= same(zero.process(x.left, x.right), masked.process<Engine::allLanes ^ (1u << lane)>(x.left, x.right));
    }
    return ok;
}

void testMonoAndDeterminism()
{
    const auto in = noise(16384);
    const auto ref = runProcessor(in, full, 48000, 2, 512);
    bool exact = true;
    for (int size : { 1, 64, 512, 4096, 0 })
    {
        const auto out = runProcessor(in, full, 48000, 2, size, size == 0);
        for (std::size_t i = 0; i < in.size(); ++i)
            exact &= same(out[i], ref[i]);
    }
    double energy = 0, residual = 0;
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        const double dry = static_cast<double>(in[i].left) + in[i].right;
        const double difference = static_cast<double>(ref[i].left) + ref[i].right - dry;
        energy += dry * dry;
        residual += difference * difference;
    }
    check(exact, "deterministic across processor instances, reset and block partition");
    check(residual < energy * 1e-13, "mono sum null below -130 dB");
}
void testLaneAndMix()
{
    const auto in = noise(32768);
    Engine alone, reference;
    bool lanes = true;
    for (std::size_t i = 0; i < liven::mix; ++i)
    {
        Controls parameters {};
        parameters[i] = parameters[liven::mix] = 1.0;
        alone.prepare(48000, parameters);
        reference.prepare(48000, full);
        double residual = 0, energy = 0;
        for (const auto& x : in)
        {
            // The lane arrives Engine::intensity (1.5625) times as strong, with the background detune and chorus beside it.
            double own = 0, background = 0;
            const auto output = alone.process(x.left, x.right, [&](const liven::Sample& sample) {
                own = sample.terms[i];
                background = sample.detune + sample.chorus;
            });
            double term = 0;
            const auto capture = [&](const liven::Sample& sample) { term = sample.terms[i]; };
            switch (i)
            {
                case 0: reference.process<1u << 0>(x.left, x.right, capture); break;
                case 1: reference.process<1u << 1>(x.left, x.right, capture); break;
                case 2: reference.process<1u << 2>(x.left, x.right, capture); break;
                case 3: reference.process<1u << 3>(x.left, x.right, capture); break;
                case 4: reference.process<1u << 4>(x.left, x.right, capture); break;
                default: break;
            }
            const double wet = Engine::intensity * term + background;
            const double dl = static_cast<double>(output.left) - x.left - wet;
            const double dr = static_cast<double>(output.right) - x.right + wet;
            residual += dl * dl + dr * dr + (own - term) * (own - term);
            energy += static_cast<double>(x.left) * x.left + static_cast<double>(x.right) * x.right;
        }
        lanes &= residual <= energy * 1e-13;
    }
    check(lanes, "all five isolated wet lanes add equal and opposite terms and match the masked reference");

    bool mixLinear = true;
    for (double m : { .1, .5, .9 })
    {
        auto values = full;
        values[liven::mix] = m;
        alone.prepare(48000, values);
        reference.prepare(48000, full);
        double residual = 0, energy = 0;
        for (const auto& x : in)
        {
            const auto a = alone.process(x.left, x.right);
            const auto b = reference.process(x.left, x.right);
            const double dl = static_cast<double>(a.left) - x.left - m * (static_cast<double>(b.left) - x.left);
            const double dr = static_cast<double>(a.right) - x.right - m * (static_cast<double>(b.right) - x.right);
            residual += dl * dl + dr * dr;
            energy += static_cast<double>(x.left) * x.left + static_cast<double>(x.right) * x.right;
        }
        mixLinear &= residual <= energy * 1e-12;
    }
    alone.prepare(48000, full);
    for (const auto& x : in) alone.process(x.left, x.right);
    auto zeroMix = full;
    zeroMix[liven::mix] = 0;
    alone.setControls(zeroMix);
    bool landed = true;
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        const auto x = in[i];
        const auto result = alone.process(x.left, x.right);
        if (i >= 1439) landed &= same(result, x);
    }
    check(mixLinear && landed, "mix is linear and reaches a bit-exact null within 30 ms");
}

struct Pink
{
    std::mt19937 rng { 0x8d392fu };
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;

    float next()
    {
        const double white = static_cast<double>(rng()) * (2.0 / 4294967296.0) - 1;
        b0 = .99886 * b0 + .0555179 * white;
        b1 = .99332 * b1 + .0750759 * white;
        b2 = .96900 * b2 + .1538520 * white;
        b3 = .86650 * b3 + .3104856 * white;
        b4 = .55000 * b4 + .5329522 * white;
        b5 = -.7616 * b5 - .0168980 * white;
        const double out = b0 + b1 + b2 + b3 + b4 + b5 + b6 + .5362 * white;
        b6 = .115926 * white;
        return static_cast<float>(out * .11);
    }
};

struct Biquad
{
    double a1, a2, b0, b1, b2, z1 = 0, z2 = 0;

    double process(double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

struct KWeight
{
    Biquad shelf { -1.69065929318241, .73248077421585, 1.53512485958697, -2.69169618940638, 1.19839281085285 };
    Biquad highpass { -1.99004745483398, .99007225036621, 1, -2, 1 };
    double energy = 0;

    void add(double x)
    {
        const double y = highpass.process(shelf.process(x));
        energy += y * y;
    }
};

double db(double ratio) { return 10 * std::log10(ratio); }

void testLevel()
{
    constexpr int length = 48000 * 60;
    std::vector<float> input(static_cast<std::size_t>(length));
    Pink pink;
    KWeight dry;
    double dryPeak = 0;
    for (auto& x : input)
    {
        x = pink.next();
        dry.add(x);
        dryPeak = std::max(dryPeak, std::abs(static_cast<double>(x)));
    }
    bool pass = true;
    for (int preset = 0; preset < liven::numPresets; ++preset)
    {
        Engine engine;
        engine.prepare(48000, liven::presets[preset].values);
        KWeight kLeft, kRight;
        double left = 0, right = 0, cross = 0, peak = 0;
        for (float x : input)
        {
            const auto y = engine.process(x, x);
            const double l = y.left, r = y.right;
            left += l * l;
            right += r * r;
            cross += l * r;
            kLeft.add(l);
            kRight.add(r);
            peak = std::max({ peak, std::abs(l), std::abs(r) });
        }
        const double loudness = db((kLeft.energy + kRight.energy) / (2 * dry.energy));
        const double peakRise = 2 * db(peak / dryPeak);
        const double balance = db(left / right);
        const double corr = cross / std::sqrt(left * right);
        const bool init = preset == 0;
        const bool within = loudness <= (init ? .45 : 2.10) && peakRise <= (init ? 1 : 5)
                         && std::abs(balance) <= .25 && corr >= (init ? .85 : .45);
        if (init || preset == liven::numPresets - 1 || !within)
            std::cout << liven::presets[preset].name << " pink mono: +" << loudness << " dB K, +"
                      << peakRise << " dB peak, " << balance << " dB L/R, correlation " << corr << '\n';
        pass &= within;
    }
    check(pass, "60 s pink mono loudness, peak, balance and correlation for every preset");

    Engine engine;
    engine.prepare(48000, full);
    double worst = -1000;
    for (double hz : { 20.0, 30.0, 40.0, 50.0, 59.0 })
    {
        engine.reset(full);
        double energy = 0, side = 0;
        for (int i = 0; i < 48000 * 3; ++i)
        {
            const auto x = static_cast<float>(.75 * std::sin(2.0 * liven::pi * hz * i / 48000));
            const auto y = engine.process(x, x);
            if (i < 4800) continue;
            const double wet = (static_cast<double>(y.left) - y.right) * .5;
            side += wet * wet;
            energy += static_cast<double>(x) * x;
        }
        worst = std::max(worst, db(side / energy));
    }
    std::cout << "Worst bass added side " << worst << " dB re mid\n";
    check(worst <= -36, "bass stays centred below 60 Hz");
}

void testMonoSettings()
{
    Pink pink;
    constexpr std::size_t size = 4096;
    std::array<std::array<Stereo, size>, 3> input {};
    double sweepPhase = 0;
    for (std::size_t i = 0; i < size; ++i)
    {
        input[0][i] = { pink.next(), pink.next() };
        sweepPhase += 2.0 * liven::pi * 20 * std::pow(1000.0, static_cast<double>(i) / static_cast<double>(size - 1)) / 48000;
        const auto sweep = static_cast<float>(.5 * std::sin(sweepPhase));
        input[1][i] = { sweep, sweep * .83f };
        const double t = static_cast<double>(i % 510u) / 48000;
        const auto drum = static_cast<float>(.55 * std::exp(-150 * t) * std::sin(380 * t)
                        + .16 * std::exp(-620 * t) * pink.next());
        input[2][i] = { drum, drum };
    }
    bool pass = true;
    std::mt19937 rng(0x329374u);
    Engine engine;
    for (int setting = 0; setting < liven::numPresets + 200; ++setting)
    {
        Controls c;
        if (setting < liven::numPresets)
            c = liven::presets[setting].values;
        else
            for (auto& value : c) value = static_cast<double>(rng() % 1001u) / 1000;
        for (const auto& source : input)
        {
            engine.prepare(48000, c);
            double reference = 0, residual = 0;
            for (auto x : source)
            {
                const auto out = engine.process(x.left, x.right);
                const double mono = static_cast<double>(x.left) + x.right;
                const double diff = (static_cast<double>(out.left) + out.right) - mono;
                reference += mono * mono;
                residual += diff * diff;
            }
            pass &= residual <= reference * 1e-13;
        }
    }
    check(pass, "mono sum below -130 dB on pink noise, sweep and drums for presets and 200 random settings");

    // A broadband transfer check with a DFT at each octave and third-octave centre, using the same dry/wet sweep.
    engine.reset(full);
    std::array<double, size> wet {};
    for (std::size_t i = 0; i < size; ++i)
    {
        const auto x = input[1][i];
        const auto y = engine.process(x.left, x.right);
        wet[i] = static_cast<double>(y.left) + y.right;
    }
    bool flat = true;
    for (double hz = 20; hz <= 20000; hz *= std::pow(2.0, 1.0 / 3))
    {
        std::complex<double> dryBin {}, wetBin {};
        for (std::size_t i = 0; i < size; ++i)
        {
            const auto basis = std::polar(1.0, 2.0 * liven::pi * hz * static_cast<double>(i) / 48000);
            const auto x = input[1][i];
            dryBin += basis * (static_cast<double>(x.left) + x.right);
            wetBin += basis * wet[i];
        }
        flat &= std::abs(db(std::norm(wetBin) / std::norm(dryBin))) < .01;
    }
    check(flat, "mono response within ±0.01 dB across 20 Hz–20 kHz");
}

void testBounds()
{
    bool bounded = true, throwBounded = true;
    const auto pitchChange = [](double a, double b) { return std::abs(1200 * std::log2(1 - (a - b))); };
    for (double fs : sampleRates)
    {
        Engine engine;
        for (double value : { .1, .3, .6, 1.0 })
        {
            Controls c;
            c.fill(value);
            engine.prepare(fs, c);
            liven::Sample last {};
            for (int i = 0; i < static_cast<int>(fs * 1.5); ++i)
            {
                if (i == static_cast<int>(fs) && value == 1.0)
                    engine.setControls({ 0, 0, 0, 0, 0, 0 });
                engine.process(.5f, .5f, [&](const liven::Sample& now) {
                    for (double tap : { now.pitch1, now.pitch2, now.delay1, now.delay2 })
                        bounded &= tap == 0.0 || (tap >= 1.0 && tap + 2 < .016 * fs);
                    if (now.pitch1 > 0 && last.pitch1 > 0)
                    {
                        const double p = std::max(pitchChange(now.pitch1, last.pitch1), pitchChange(now.pitch2, last.pitch2));
                        const double d = std::max(pitchChange(now.delay1, last.delay1), pitchChange(now.delay2, last.delay2));
                        if (i < fs)
                        {
                            bounded &= p <= 12.5 * value && d <= 1.75 * value * std::sqrt(value)
                                && std::abs(2 * db((1 + now.panGain) / (1 - now.panGain))) <= 3.75 * value
                                && std::abs(now.delay2 - now.delay1) <= .00375 * fs * value * std::sqrt(value) + 1e-9
                                && (now.phase1 == 0 || std::abs(std::log2(now.phase1 / 800)) <= .75 + .75 * value + 1e-9);
                        }
                        else
                            throwBounded &= p <= 38.75 && d <= 28.0;
                    }
                    last = now;
                });
            }
        }
    }
    check(bounded && throwBounded, "tap, cents and pan bounds at all rates, including a full throw");
}

void testSpline()
{
    constexpr int count = 12000;
    std::array<std::vector<double>, liven::rates.size()> paths;
    bool autocorrelation = true, independent = true, sampleRatesMatch = true;
    for (std::size_t lane = 0; lane < paths.size(); ++lane)
    {
        liven::Spline mod;
        mod.reset(static_cast<int>(lane), 100.0);
        auto& values = paths[lane];
        values.resize(count);
        for (auto& value : values) value = mod.next();
        const double mean = std::accumulate(values.begin(), values.end(), 0.0) / count;
        for (auto& value : values) value -= mean;
        const double norm = std::sqrt(std::inner_product(values.begin(), values.end(), values.begin(), 0.0));
        for (auto& value : values) value /= norm;
        for (int lag = static_cast<int>(400 / liven::rates[lane]) + 1; lag < count; ++lag)
            autocorrelation &= std::abs(std::inner_product(values.begin() + lag, values.end(), values.begin(), 0.0)) <= .30;
        for (std::size_t j = 0; j < lane; ++j)
            independent &= std::abs(std::inner_product(values.begin(), values.end(), paths[j].begin(), 0.0)) < .15;

        liven::Spline a, b, c;
        a.reset(static_cast<int>(lane), 44100.0);
        b.reset(static_cast<int>(lane), 48000.0);
        c.reset(static_cast<int>(lane), 96000.0);
        for (int i = 0; i < 700; ++i)
        {
            const double x = a.next(), y = b.next(), z = c.next();
            sampleRatesMatch &= std::abs(x - y) <= 1e-3 && std::abs(x - z) <= 1e-3;
            for (int k = 1; k < 441; ++k) a.next();
            for (int k = 1; k < 480; ++k) b.next();
            for (int k = 1; k < 960; ++k) c.next();
        }
    }
    check(autocorrelation && independent, "120 s splines meet autocorrelation and pairwise correlation bounds");
    check(sampleRatesMatch, "sample-rate invariant paths at equal times");
}

void testRateStatistics()
{
    struct Stats { double cents = 0, gap = 0, side = 0; };
    auto render = [](int fs) {
        Stats result;
        Engine e;
        e.prepare(fs, full);
        double lastP = 0, lastQ = 0, count = 0;
        for (int i = 0; i < 10 * fs; ++i)
        {
            const auto x = static_cast<float>(.5 * std::sin(2.0 * liven::pi * 731.0 * i / fs));
            e.process(x, x, [&](const liven::Sample& sample) {
                if (i > fs / 10)
                {
                    const double p = 1200 * std::log2(1 - (sample.pitch1 - lastP));
                    const double q = 1200 * std::log2(1 - (sample.pitch2 - lastQ));
                    const double gap = (sample.delay2 - sample.delay1) / fs;
                    result.cents += p * p + q * q;
                    result.gap += gap * gap;
                    result.side += sample.terms[liven::side] * sample.terms[liven::side];
                    ++count;
                }
                lastP = sample.pitch1;
                lastQ = sample.pitch2;
            });
        }
        return Stats { std::sqrt(result.cents / count), std::sqrt(result.gap / count), std::sqrt(result.side / count) };
    };
    const auto ref = render(48000);
    bool match = true;
    for (int fs : { 44100, 96000 })
    {
        const auto stats = render(fs);
        match &= std::abs(stats.cents / ref.cents - 1) < .05 && std::abs(stats.gap / ref.gap - 1) < .05
              && std::abs(stats.side / ref.side - 1) < .05;
    }
    check(match, "cents, gap and side RMS within 5% across 44.1, 48 and 96 kHz");

    Engine e;
    e.prepare(48000, full);
    double sum = 0, max = 0;
    for (int i = 0; i < 120 * 48000; ++i)
        e.process(0, 0, [&](const liven::Sample& sample) {
            const double gap = sample.delay2 - sample.delay1;
            sum += gap;
            max = std::max(max, std::abs(gap));
        });
    check(std::abs(sum / (120 * 48000)) <= .1 * max, "120 s mean delay gap under 10% of peak");
}

void testSmoothnessAndSilence()
{
    LivenProcessor processor;
    applyFixture(processor, 0);
    processor.prepareToPlay(48000, 64);
    juce::AudioBuffer<float> b(2, 64);
    juce::MidiBuffer midi;
    bool smooth = true;
    double previous = 0, difference = 0, maximum = 0;
    for (int block = 0; block < 4200; ++block)
    {
        if (block >= 150 && block <= 3600 && block % 150 == 0)
        {
            const auto i = static_cast<std::size_t>((block / 150 - 1) / 2);
            if (i < liven::numControls)
                set(processor, i, block % 300 != 0 ? 1.0 : 0.0);
            else if (i < 8)
                applyFixture(processor, block % 300 != 0 ? 15 : 1);
            else if (i < 10)
                applyFixture(processor, block % 300 != 0 ? 15 : 1);
            else
                set(processor, liven::numControls, block % 300 != 0 ? 1.0 : 0.0);
        }
        for (int i = 0; i < 64; ++i)
        {
            const auto x = static_cast<float>(.5 * std::sin(2.0 * liven::pi * 257 * (64 * block + i) / 48000));
            b.setSample(0, i, x);
            b.setSample(1, i, x);
        }
        processor.processBlock(b, midi);
        for (int i = 0; i < 64; ++i)
        {
            const double wet = (static_cast<double>(b.getSample(0, i)) - b.getSample(1, i)) * .5;
            const double delta = wet - previous;
            if (block >= 12 && std::abs(delta - difference) > maximum) // after every tap's onset (16 ms)
            {
                maximum = std::abs(delta - difference);
                if (std::getenv("LIVEN_DEBUG")) std::cout << "  max at block " << block << " sample " << i << ": " << maximum << '\n';
            }
            previous = wet;
            difference = delta;
        }
    }
    smooth &= maximum < .0015;
    std::cout << "Maximum wet second difference across automation " << maximum << '\n';
    check(smooth, "single and simultaneous depth changes and bypass introduce no clicks");

    Engine engine;
    engine.prepare(48000, full);
    bool silence = true;
    for (int i = 0; i < 24000; ++i) engine.process(.1f, .1f);
    for (int i = 0; i < 14400; ++i)
    {
        const auto y = engine.process(0, 0);
        if (i >= 7200) silence &= same(y, { 0, 0 });
    }
    check(silence, "tail reaches exact zero in 150 ms");

    bool finite = true;
    engine.process(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity());
    for (int i = 0; i < 24000; ++i)
    {
        const auto y = engine.process(.25f, .25f, [&](const liven::Sample& sample) {
            finite &= std::all_of(sample.terms.begin(), sample.terms.end(), [](double x) { return std::isfinite(x); });
        });
        finite &= std::isfinite(y.left) && std::isfinite(y.right);
    }
    check(finite, "NaN and infinity do not enter the wet state");
}

void testState()
{
    LivenProcessor a, b;
    applyFixture(a, 14);
    a.editorWidth = 1180;
    set(a, liven::numControls, 1);
    juce::MemoryBlock state;
    a.getStateInformation(state);
    auto xml = LivenProcessor::getXmlFromBinary(state.getData(), int(state.getSize()));
    bool ok = xml && xml->getNumAttributes() == 2 && xml->getIntAttribute("stateVersion") == 1
                  && xml->getNumChildElements() == int(liven::ids.size());
    b.setStateInformation(state.getData(), int(state.getSize()));
    ok &= b.editorWidth == 1180;
    for (auto id : liven::ids)
        ok &= same(a.apvts.getParameter(id)->getValue(), b.apvts.getParameter(id)->getValue());
    check(ok, "state v1 round trips all six depths, bypass and editor width");

    const auto fixture = juce::XmlDocument::parse(R"xml(
<VIBRATE stateVersion="1" preset="-1" presetName="kept" ab="1" slotA="9;0.55,0.15,0.5,0.4,0.5,1" slotNameA="" editorWidth="1290">
  <PARAM id="pitch" value="169"/><PARAM id="delay" value="11.5"/><PARAM id="side" value="-1"/>
  <PARAM id="pan" value="35"/><PARAM id="phase" value="25"/><PARAM id="mix" value="75"/><PARAM id="bypass" value="1"/>
  <PARAM id="unknown" value="45"/><UNKNOWN id="pan" value="0"/>
</VIBRATE>)xml");
    LivenProcessor::copyXmlToBinary(*fixture, state);
    b.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    ok = b.editorWidth == 1290;
    ok &= same(b.apvts.getParameter("pitch")->getValue(), 1) && same(b.apvts.getParameter("delay")->getValue(), .115f)
        && same(b.apvts.getParameter("pan")->getValue(), .35f) && same(b.apvts.getParameter("side")->getValue(), 0)
        && same(b.apvts.getParameter("phase")->getValue(), .25f) && same(b.apvts.getParameter("mix")->getValue(), .75f)
        && same(b.getBypassParameter()->getValue(), 1);
    juce::MemoryBlock before, after;
    b.getStateInformation(before);
    b.setStateInformation(state.getData(), static_cast<int>(state.getSize()) - 15);
    b.setStateInformation("invalid", 7);
    b.getStateInformation(after);
    check(ok && before == after, "legacy state restores depths, bypass and width, clamps bounds and ignores bad input");
}

double benchmark(bool silent)
{
    LivenProcessor p;
    applyFixture(p, 15);
    p.prepareToPlay(48000, 512);
    juce::AudioBuffer<float> block(2, 512);
    juce::MidiBuffer midi;
    std::array<float, 512> signal {};
    if (!silent)
        for (std::size_t i = 0; i < signal.size(); ++i)
            signal[i] = static_cast<float>(.35 * std::sin(.17 * static_cast<double>(i))
                                         + .12 * std::sin(.75 * static_cast<double>(i)));
    auto process = [&] {
        for (int c = 0; c < 2; ++c)
            block.copyFrom(c, 0, signal.data(), static_cast<int>(signal.size()));
        p.processBlock(block, midi);
    };
    for (int i = 0; i < 512; ++i) process();
    double best = std::numeric_limits<double>::max();
    // Short trials: the fastest one is the code's own cost, without the machine's other work.
    for (int trial = 0; trial < 48; ++trial)
    {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 64; ++i) process();
        const auto stop = std::chrono::steady_clock::now();
        best = std::min(best, std::chrono::duration<double, std::nano>(stop - start).count() / (64 * 512));
    }
    return best;
}

int bench()
{
    const double loud = benchmark(false), quiet = benchmark(true);
    std::cout << "48 kHz / 512 samples / all 100: " << loud << " ns/frame (" << loud * .0048
              << "% of one core), silence " << quiet << " ns/frame\n";
    check(loud <= 100.0, "DSP benchmark gate ≤100 ns/frame");
    check(quiet <= loud * 1.05, "no denormal slowdown in silence");
    return failures == 0 ? 0 : 1;
}

double testMs = 0;
double testClock() { return testMs; }

juce::Component* find(juce::Component& parent, const juce::String& id)
{
    if (parent.getComponentID() == id)
        return &parent;
    for (auto* child : parent.getChildren())
        if (auto* match = find(*child, id))
            return match;
    return nullptr;
}

void testFeed()
{
    LivenProcessor p;
    applyFixture(p, 15);
    p.prepareToPlay(48000, 240);
    juce::AudioBuffer<float> block(2, 240);
    juce::MidiBuffer midi;
    block.clear();
    p.processBlock(block, midi);
    liven::Frame frame;
    const bool gotSilence = p.feed.pop(frame);
    bool ok = gotSilence && frame.midEnergy == 0 && frame.leftEnergy == 0 && frame.rightEnergy == 0
        && std::all_of(frame.energy.begin(), frame.energy.end(), [](double energy) { return energy == 0; });
    check(ok, "silent frame has zero dry, output and lane energies");

    p.reset();
    Engine engine;
    engine.prepare(48000, full);
    liven::Sample first {}, last {};
    double gap = 0;
    for (int i = 0; i < 240; ++i)
    {
        const float x = static_cast<float>(.5 * std::sin(2.0 * liven::pi * 731.0 * i / 48000));
        block.setSample(0, i, x);
        block.setSample(1, i, x);
        engine.process(x, x, [&](const liven::Sample& sample) {
            if (i == 0) first = sample;
            last = sample;
            gap += sample.delay2 - sample.delay1;
        });
    }
    p.processBlock(block, midi);
    const bool gotSound = p.feed.pop(frame);
    ok = gotSound && std::abs(frame.pitchStep[0] - (last.pitch1 - first.pitch1) / 239) < 1e-14
       && std::abs(frame.pitchStep[1] - (last.pitch2 - first.pitch2) / 239) < 1e-14
       && std::abs(frame.gapSeconds - gap / (240 * 48000)) < 1e-14;
    check(ok, "feed reports actual pitch read-pointer motion and actual delay gap");

    for (unsigned k = 0; k < liven::Feed::capacity + 20; ++k)
    {
        block.clear();
        p.processBlock(block, midi);
    }
    uint32_t lastSequence = 0;
    unsigned count = 0;
    while (p.feed.pop(frame))
    {
        lastSequence = frame.sequence;
        ++count;
    }
    block.clear();
    p.processBlock(block, midi);
    const bool resumed = p.feed.pop(frame);
    check(count == liven::Feed::capacity && resumed && frame.sequence - lastSequence == 21,
          "full FIFO drops frames and resumes on the measured frame sequence");

    liven::Lanes lanes;
    p.reset();
    applyFixture(p, 15);
    set(p, liven::phase, 0);
    set(p, liven::mix, 0);
    for (int b = 0; b < 20; ++b)
    {
        for (int i = 0; i < block.getNumSamples(); ++i)
        {
            const auto x = static_cast<float>(.7 * std::sin(.177 * (b * 240 + i)));
            block.setSample(0, i, x);
            block.setSample(1, i, x);
        }
        p.processBlock(block, midi);
        if (p.feed.pop(frame)) lanes.add(frame);
    }
    const unsigned active = lanes.readout().active;
    const auto mixPlot = lanes.plot(liven::mix);
    const bool grey = std::all_of(mixPlot.begin(), mixPlot.end(), [](const liven::Lanes::Cell& c) { return c.dots == 0; })
                   && std::any_of(mixPlot.begin(), mixPlot.end(), [](const liven::Lanes::Cell& c) { return c.backInk != 0 && c.backInk != liven::baselineInk; });
    check(active != 0 && (active & (1u << liven::phase)) == 0 && (active & (1u << liven::mix)) != 0 && grey,
          "zero phase is blank; at zero mix the other lanes still move and the mix lane shows the signal all grey");
}

// The lanes' sum is 1.5625 times as strong (1.25 * 1.25), and a detune pair and a chorus (also 1.25x stronger than 0.4.4) ride on the master with no controls.
void testBackground()
{
    // The host sees what it saw before: six depths and bypass, nothing for detune or chorus.
    LivenProcessor processor;
    const auto& parameters = processor.getParameters();
    bool layout = parameters.size() == int(liven::ids.size()) && liven::ids.size() == 7 && liven::numControls == 6;
    for (int i = 0; layout && i < parameters.size(); ++i)
    {
        const auto* parameter = dynamic_cast<juce::AudioProcessorParameterWithID*>(parameters[i]);
        layout = parameter != nullptr && parameter->paramID == liven::ids[static_cast<std::size_t>(i)];
    }
    layout &= processor.apvts.getParameter("detune") == nullptr && processor.apvts.getParameter("chorus") == nullptr
           && processor.getLatencySamples() == 0;
    check(layout, "the host parameters are still pitch, pan, delay, phase, side, mix and bypass, with zero latency");

    const auto in = noise(48000 * 3);
    struct Run { double lanes = 0, total = 0, detune = 0, chorus = 0, mono = 0, dry = 0; bool formed = true, null = true, idle = true; };
    const auto run = [&](const Controls& controls, bool bypass, double rate = 48000) {
        Run r;
        Engine engine;
        engine.prepare(rate, controls, bypass);
        for (const auto& x : in)
        {
            const auto y = engine.process(x.left, x.right, [&](const liven::Sample& s) {
                const double lanes = s.terms[0] + s.terms[1] + s.terms[2] + s.terms[3] + s.terms[4];
                const double q = s.terms[liven::mix];
                r.lanes += lanes * lanes;
                r.total += q * q;
                r.detune += s.detune * s.detune;
                r.chorus += s.chorus * s.chorus;
                r.idle &= s.detune == 0.0 && s.chorus == 0.0;
                // The whole wet signal is one number, added to the left and taken from the right.
                r.formed &= q == s.mixGain * (Engine::intensity * lanes + (s.detune + s.chorus))
                         && (q == 0.0 ? same(s.out, x) : same(s.out, { static_cast<float>(x.left + q), static_cast<float>(x.right - q) }));
            });
            r.null &= same(y, x);
            const double dry = static_cast<double>(x.left) + x.right;
            const double change = static_cast<double>(y.left) + y.right - dry;
            r.mono += change * change;
            r.dry += dry * dry;
        }
        return r;
    };
    const auto rms = [&](double sum) { return std::sqrt(sum / static_cast<double>(in.size())); };

    // The master dial's six values, as the engine takes them.
    const auto master = [](double percent) {
        Controls c = liven::face::bloom(percent);
        for (auto& value : c) value /= 100.0;
        return c;
    };
    const auto zero = run(master(0), false);
    const auto closed = run({ 0, 0, 0, 0, 0, 1 }, false);
    const auto unmixed = run({ 1, 1, 1, 1, 1, 0 }, false);
    const auto bypassed = run(master(100), true);
    check(master(0) == Controls {} && zero.null && zero.idle && closed.null && closed.idle && unmixed.null && unmixed.idle
          && bypassed.null && bypassed.idle,
          "master 0 %, every lane at 0, mix 0 % and bypass leave the input bit-exact, with detune and chorus at exactly zero");

    bool active = true, mono = true, formed = true;
    double last = 0;
    for (double percent : { 25.0, 50.0, 100.0 })
    {
        const auto r = run(master(percent), false);
        const double detune = rms(r.detune), chorus = rms(r.chorus), together = detune + chorus;
        std::cout << "Master " << percent << " %: lanes " << rms(r.lanes) << ", detune " << detune << ", chorus " << chorus
                  << ", side " << rms(r.total) << " RMS on full-scale noise\n";
        active &= detune > 1e-4 && chorus > 1e-4 && together > last && together < Engine::intensity * rms(r.lanes);
        mono &= r.mono <= r.dry * 1e-13;
        formed &= r.formed;
        last = together;
    }
    check(active, "detune and chorus both sound at master 25, 50 and 100 %, grow with it and stay under the lanes");
    check(mono && formed, "left takes +q and right takes -q, so the mono sum stays the dry input (below -130 dB as floats)");

    // The same voices at every sample rate, and every read inside the line.
    const auto reference = run(full, false);
    bool rates = true;
    for (double rate : { 44100.0, 96000.0 })
    {
        Engine a, b;
        a.prepare(48000, full);
        b.prepare(rate, full);
        const auto measure = [](Engine& engine, double fs) {
            std::array<double, 2> sums {};
            const int count = static_cast<int>(fs * 3);
            for (int i = 0; i < count; ++i)
            {
                const auto x = static_cast<float>(.5 * std::sin(2.0 * liven::pi * 731.0 * i / fs) + .3 * std::sin(2.0 * liven::pi * 2917.0 * i / fs));
                engine.process(x, x, [&](const liven::Sample& s) { sums[0] += s.detune * s.detune; sums[1] += s.chorus * s.chorus; });
            }
            return std::array<double, 2> { std::sqrt(sums[0] / count), std::sqrt(sums[1] / count) };
        };
        const auto at48 = measure(a, 48000), atRate = measure(b, rate);
        rates &= std::abs(atRate[0] / at48[0] - 1) < .05 && std::abs(atRate[1] / at48[1] - 1) < .05;
    }
    bool fits = reference.formed && Engine::intensity == 1.5625
             && Engine::detuneLevel == 0.125 && Engine::chorusLevel == 0.1125;
    for (double rate : sampleRates)
    {
        int size = 4;
        while (size < 0.064 * rate) size *= 2;
        const double deepest = std::max(1.0 + Engine::detuneWindow * rate,
                                        1.0 + rate * (Engine::chorusCentre[1] + Engine::chorusDepth[1]));
        fits &= deepest + 3 < size && 1.0 + rate * (Engine::chorusCentre[0] - Engine::chorusDepth[0]) >= 1.0;
    }
    check(rates && fits, "detune and chorus levels within 5% across 44.1, 48 and 96 kHz; every read fits the 64 ms line");

    // Two detune grains hand over every 4.76 s per voice. A click would show as a jump in the second difference.
    Engine engine;
    engine.prepare(48000, full);
    double before = 0, slope = 0, steady = 0, worst = 0, peak = 0;
    const double w = 2.0 * liven::pi * 257.0 / 48000;
    for (int i = 0; i < 48000 * 21; ++i)
    {
        const auto x = static_cast<float>(.5 * std::sin(w * i));
        engine.process(x, x, [&](const liven::Sample& s) {
            const double delta = s.detune - before, bend = std::abs(delta - slope);
            if (i >= 4800) worst = std::max(worst, bend);
            if (i >= 4800 && i < 48000) steady = std::max(steady, bend);
            peak = std::max(peak, std::abs(s.detune));
            before = s.detune;
            slope = delta;
        });
    }
    std::cout << "Detune on a 257 Hz sine: peak " << peak << ", largest second difference " << worst << " (first second " << steady << ")\n";
    check(peak > 1e-3 && worst <= 1.5 * peak * w * w, "detune grains cross over 21 s (four handovers per voice) without a click");
}

bool colored(juce::Colour c);

// 0.2.0: every lane's depth at 100 % is 1.25 times 0.1.0's.
void testDepths()
{
    const auto g = Engine::gains(full, false);
    const auto d = Engine::depths(full);
    const double pitchCents = Engine::wanderCents + Engine::flutterCents;
    const double panDb = 20 * std::log10((1 + g[liven::pan]) / (1 - g[liven::pan]));
    const double gapMs = 2 * d[1] * 1000, octaves = d[2], side = g[liven::side];
    std::cout << "Depths at 100 %: pitch " << pitchCents << " c, pan " << panDb << " dB, delay gap " << gapMs << " ms, phase "
              << octaves << " oct, side " << side * 100 << " %\n";
    const bool scaled = pitchCents == 1.25 * 10 && Engine::wanderCents == 1.25 * 9 && Engine::flutterCents == 1.25 * 1
                     && std::abs(panDb - 1.25 * 3.0) < 1e-3 && std::abs(gapMs - 1.25 * 3.0) < 1e-12
                     && std::abs(octaves - 1.25 * 1.2) < 1e-12 && std::abs(Engine::depths({})[2] - 1.25 * .6) < 1e-12
                     && std::abs(side - 1.25 * .28) < 1e-12;
    check(scaled, "depths at 100 % are 1.25 times 0.1.0's: 12.5 c, 3.75 dB, 3.75 ms, 1.5 oct, 35 %");

    // The deepest pitch read stays in the past, and the measured extremes over ten minutes stay inside the new figures.
    const double nearest = Engine::pitchCentre - (Engine::wanderCents / (3462.0 * liven::rates[0]) + Engine::flutterCents / (3462.0 * liven::rates[2]));
    Engine engine;
    engine.prepare(48000, full);
    double cents = 0, pan = 0, gap = 0, octave = 0, previous1 = 0, previous2 = 0;
    for (int i = 0; i < 48000 * 600; ++i)
        engine.process(.25f, .25f, [&](const liven::Sample& s) {
            if (previous1 > 0)
                cents = std::max({ cents, std::abs(1200 * std::log2(1 - (s.pitch1 - previous1))), std::abs(1200 * std::log2(1 - (s.pitch2 - previous2))) });
            previous1 = s.pitch1, previous2 = s.pitch2;
            pan = std::max(pan, std::abs(20 * std::log10((1 + s.panGain) / (1 - s.panGain))));
            gap = std::max(gap, std::abs(s.delay2 - s.delay1) / 48);
            octave = std::max({ octave, std::abs(std::log2(s.phase1 / 800)), std::abs(std::log2(s.phase2 / 800)) });
        });
    std::cout << "Ten minutes at 100 %: peak " << cents << " c, " << pan << " dB, " << gap << " ms, " << octave << " oct; nearest pitch read "
              << nearest * 1000 << " ms\n";
    check(nearest > .00025 && cents <= 12.5 && pan <= 3.75 && gap <= 3.75 && octave <= 1.5,
          "pitch reads stay in the past; ten minutes at 100 % stay inside the 1.25x figures");
}

// The mix lane: the signal's lit dots per column, the lowest mix x of them in the rainbow, the rest grey.
void testMixColours()
{
    bool exact = true, grey = true, rainbow = true;
    for (float mix : { 0.0f, 50.0f, 100.0f })
    {
        LivenProcessor p;
        applyFixture(p, 0);
        set(p, liven::mix, mix / 100);
        p.prepareToPlay(48000, 240);
        juce::AudioBuffer<float> block(2, 240);
        juce::MidiBuffer midi;
        liven::Lanes lanes;
        liven::Frame frame;
        for (int b = 0; b < 1200; ++b)
        {
            for (int i = 0; i < block.getNumSamples(); ++i)
            {
                const int t = b * 240 + i;
                const auto x = static_cast<float>((.15 + .6 * std::abs(std::sin(t * 2e-5))) * std::sin(.0731 * t));
                block.setSample(0, i, x);
                block.setSample(1, i, x);
            }
            p.processBlock(block, midi);
            while (p.feed.pop(frame)) lanes.add(frame);
        }
        exact &= lanes.mixShown() == mix / 100;
        const auto plot = lanes.plot(liven::mix);
        int columnsLit = 0, rainbowDots = 0, litDots = 0;
        for (int x = 0; x < liven::Lanes::columns; ++x)
        {
            int top = -1, bottom = -1, lit = 0, coloured = 0, firstRainbow = -1;
            for (int y = 0; y < liven::Lanes::dotsHigh; ++y)
            {
                const auto& c = plot[static_cast<std::size_t>(y / 4 * liven::plotWidth + x / 2)];
                const auto bit = liven::brailleBit(x % 2, y % 4);
                const bool over = (c.dots & bit) != 0, under = (c.back & bit) != 0;
                if (!over && !under) continue;
                if (top < 0) top = y;
                bottom = y;
                ++lit;
                if (over)
                {
                    ++coloured;
                    rainbow &= colored(juce::Colour(0xff000000u | c.ink));
                    firstRainbow = firstRainbow < 0 ? y : firstRainbow;
                }
                else
                {
                    exact &= firstRainbow < 0; // no grey dot under a rainbow one
                    grey &= !colored(juce::Colour(0xff000000u | c.backInk));
                }
            }
            if (lit <= 1) continue; // an empty column keeps only its centre-line dot
            exact &= lit == bottom - top + 1 && coloured == liven::Lanes::rainbowDots(lit, mix / 100);
            ++columnsLit;
            rainbowDots += coloured;
            litDots += lit;
        }
        std::cout << "Mix " << mix << " %: " << columnsLit << " columns, " << rainbowDots << " of " << litDots << " dots in the rainbow\n";
        exact &= columnsLit > 150 && (mix == 0 ? rainbowDots == 0 : mix == 100 ? rainbowDots == litDots
                                     : std::abs(rainbowDots - .5 * litDots) <= .5 * columnsLit);
    }
    check(exact && grey && rainbow, "mix lane: 0 % all grey, 50 % the lower half of each column rainbow, 100 % all rainbow");
}

using Image = juce::Image;

Image picture(juce::Component& editor, float scale = 1.0f)
{
    return editor.createComponentSnapshot(editor.getLocalBounds(), true, scale);
}

juce::String pixels(const Image& image)
{
    juce::MemoryOutputStream bytes;
    const Image::BitmapData bitmap(image, Image::BitmapData::readOnly);
    for (int y = 0; y < bitmap.height; ++y)
        bytes.write(bitmap.getLinePointer(y), static_cast<std::size_t>(bitmap.width * bitmap.pixelStride));
    return juce::SHA256(bytes.getData(), bytes.getDataSize()).toHexString();
}

std::unique_ptr<juce::AudioProcessorEditor> makeEditor(LivenProcessor& p)
{
    p.clockMs = testClock;
    testMs = 0;
    std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
    dynamic_cast<juce::Timer&>(*editor).stopTimer();
    return editor;
}

void feedEditor(LivenProcessor& p, juce::Component& e, const std::vector<Stereo>& in, int blocks, double fs, bool quiet = false)
{
    juce::AudioBuffer<float> block(2, 128);
    juce::MidiBuffer midi;
    auto& timer = dynamic_cast<juce::Timer&>(e);
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 128; ++i)
        {
            const auto x = quiet ? Stereo { 0, 0 } : in[static_cast<std::size_t>(b * 128 + i) % in.size()];
            block.setSample(0, i, x.left);
            block.setSample(1, i, x.right);
        }
        testMs += 128000.0 / fs;
        p.processBlock(block, midi);
        if (b % 6 == 5) timer.timerCallback();
    }
    timer.timerCallback();
}

bool colored(juce::Colour c) { return std::max({ c.getRed(), c.getGreen(), c.getBlue() }) - std::min({ c.getRed(), c.getGreen(), c.getBlue() }) > 15; }

// The native reed bed against the site's (Tests/ReedsGolden.h, dumped from o11.js by Tests/tools/reeds-golden.mjs).
liven::face::Feel goldenFeel(const golden::Case& c)
{
    liven::face::Feel feel;
    feel.flutter = c.flutter;
    feel.pan = c.pan;
    feel.depth = c.depth;
    feel.twist = c.twist;
    return feel;
}

void testReeds()
{
    namespace face = liven::face;
    const face::Reeds reeds;
    face::Grid grid;
    bool curve = true, tipsMatch = true, dotsMatch = true;
    double worst = 0;
    for (const auto& c : golden::cases)
    {
        const auto values = face::bloom(c.amount);
        for (std::size_t i = 0; i < values.size(); ++i)
            curve &= std::abs(values[i] - c.values[i]) < 1e-9;
        grid.clear();
        std::vector<face::Tip> tips;
        reeds.draw(grid, values, c.time, goldenFeel(c), 1, &tips);
        face::drawDial(grid, c.amount / 100);
        tipsMatch &= int(tips.size()) == c.count;
        for (int k = 0; k < c.count && k < int(tips.size()); ++k)
        {
            const auto& want = golden::tips[c.first + k];
            const auto& got = tips[std::size_t(k)];
            worst = std::max({ worst, std::abs(got.dx - want.dx), std::abs(got.dy - want.dy) });
            tipsMatch &= got.i == want.i;
        }
        int dots = 0;
        long long sum = 0;
        for (int y = 0; y < 4 * face::rows; ++y)
            for (int x = 0; x < 2 * face::cols; ++x)
                if (const auto& d = grid.at(x, y); d.radius != 0)
                {
                    ++dots;
                    sum = (sum + (x * 31 + y * 17 + int(d.ink % 9973) + d.radius) % 65521) % 1000000007;
                }
        // A dot may round the other way on another maths library; the count stays within a handful.
        dotsMatch &= std::abs(dots - c.dots) <= 8;
        std::cout << "Reeds at " << c.amount << " %, " << c.time << " s: " << dots << " dots (site " << c.dots << "), checksum "
                  << (sum == c.sum ? "equal" : "differs") << '\n';
    }
    std::cout << "Reed tips: worst offset from the site " << worst << " dots\n";
    check(curve, "the native bloom curve equals the site's");
    check(tipsMatch && worst < 1e-6, "every reed tip lands where the site's does");
    check(dotsMatch, "the reed bed and dial light the site's dots");

    {
        face::Grid restA, restB, fullDefault, fullOne, asleep;
        const auto high = face::bloom(100);
        reeds.draw(restA, high, 0.0, face::Feel {}, 0);
        reeds.draw(restB, high, 12.34, goldenFeel(golden::cases[2]), 0);
        reeds.draw(fullDefault, high, 12.34, goldenFeel(golden::cases[2]));
        reeds.draw(fullOne, high, 12.34, goldenFeel(golden::cases[2]), 1);
        reeds.draw(asleep, face::bloom(0), 12.34, goldenFeel(golden::cases[2]), 0);
        auto sameDots = [](const face::Grid& a, const face::Grid& b)
        {
            for (std::size_t i = 0; i < a.dots.size(); ++i)
                if (a.dots[i].ink != b.dots[i].ink || a.dots[i].radius != b.dots[i].radius)
                    return false;
            return true;
        };
        auto countInk = [](const face::Grid& g, face::Ink c)
        {
            int n = 0;
            for (const auto& d : g.dots)
                n += d.radius != 0 && d.ink == c;
            return n;
        };
        check(sameDots(restA, restB) && !sameDots(restA, fullOne), "life = 0 holds the exact rest pose across time and feel");
        check(sameDots(fullDefault, fullOne), "life = 1 is identical to default full motion");
        check(countInk(fullOne, face::ink::dial) > 500 && countInk(fullOne, face::ink::red) == 0 && countInk(fullOne, face::ink::rust) == 0
              && countInk(asleep, face::ink::dial) == 0 && countInk(asleep, face::ink::red) == 0 && countInk(asleep, face::ink::rust) == 0
              && countInk(asleep, face::ink::ash) > 500,
              "awake reed heads and accents use ink::dial while sleeping heads keep ink::ash");
    }

    face::Feel feel;
    liven::Frame frame;
    frame.energy[liven::pitch] = .0009;
    frame.midEnergy = frame.leftEnergy = frame.rightEnergy = .01;
    frame.panGain = .05;
    for (int i = 0; i < 200; ++i) feel.update(&frame, .04);
    const bool rises = feel.flutter > .59 && feel.flutter < .61 && std::abs(feel.pan - .455) < .01 && feel.activity > .9;
    for (int i = 0; i < 2000; ++i) feel.update(nullptr, .04);
    check(rises && feel.flutter < 1e-9 && std::abs(feel.pan) < 1e-9 && feel.activity == 0, "the feel follows the meter and comes to rest");
}

void testEditor()
{
    const auto open = [](LivenProcessor &p, int amount)
    {
        p.prepareToPlay(48000, 128);
        const auto values = liven::face::bloom(amount);
        for (size_t i = 0; i < values.size(); ++i)
            set(p, i, values[i] / 100);
        return makeEditor(p);
    };
    LivenProcessor p;
    p.prepareToPlay(48000, 128);
    auto e = makeEditor(p);
    auto &timer = dynamic_cast<juce::Timer &>(*e);
    auto *macro = dynamic_cast<juce::Slider *>(find(*e, "bloom"));
    bool layout = e->getWidth() == 1056 && e->getHeight() == 752 && macro
               && macro->getParentComponent()->getNumChildComponents() == 1;
    for (auto id : {"prev", "next", "gear", "preset", "A", "B", "pitch", "pan", "delay", "phase", "side", "mix"})
        layout &= find(*e, id) == nullptr;
    check(layout, "the 132 x 47 cell editor holds only the master dial");
    if (!macro)
        return;
    check(macro->isVisible() && macro->getBounds() == juce::Rectangle<int>(448, 528, 160, 192), "the dial's hit box is the site's knob cells");

    const auto values = [&]
    {
        liven::Controls out;
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = p.apvts.getRawParameterValue(liven::ids[i])->load();
        return out;
    };
    const auto expectValues = [&](const liven::Controls &want)
    {
        auto got = values();
        for (size_t i = 0; i < got.size(); ++i)
            if (std::abs(got[i] - want[i]) > .001)
                return false;
        return true;
    };
    macro->keyPressed(juce::KeyPress(juce::KeyPress::homeKey));
    check(expectValues({}), "Home sets all six values to zero");
    set(p, liven::pitch, .01);
    timer.timerCallback();
    macro->keyPressed(juce::KeyPress(juce::KeyPress::homeKey));
    check(expectValues({}), "Home restores dry after off-curve automation at zero");
    macro->keyPressed(juce::KeyPress(juce::KeyPress::endKey));
    check(expectValues({70, 60, 75, 60, 85, 100}), "End writes the top of the bloom curve");
    macro->keyPressed(juce::KeyPress(juce::KeyPress::homeKey));
    const juce::Point<float> start{50, 150};
    const auto event = [&](float up, bool shift = false)
    {
        auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), start.translated(0, -up),
                                shift ? juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier)
                                      : juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier),
                                1, 0, 0, 0, 0, macro, macro, now, start, now, 1, up != 0);
    };
    macro->mouseDown(event(0));
    macro->mouseDrag(event(100));
    check(expectValues({20, 55.9, 37.5, 1.9, 70.9, 100}), "100 px up is half the travel, along the bloom gates");
    macro->mouseDrag(event(200));
    macro->mouseUp(event(200));
    check(expectValues({70, 60, 75, 60, 85, 100}), "200 px up writes the six peak values");
    macro->mouseDown(event(0, true));
    macro->mouseDrag(event(-100, true));
    macro->mouseUp(event(-100, true));
    check(juce::roundToInt(macro->getValue()) == 95, "shift drags a tenth as far");
    juce::MouseWheelDetails wheel;
    wheel.deltaX = 0;
    wheel.deltaY = .1f;
    wheel.isReversed = wheel.isSmooth = wheel.isInertial = false;
    macro->mouseWheelMove(event(0), wheel);
    wheel.deltaY = -.1f;
    macro->mouseWheelMove(event(0), wheel);
    macro->mouseWheelMove(event(0), wheel);
    check(juce::roundToInt(macro->getValue()) == 94, "the wheel steps by one");
    macro->keyPressed(juce::KeyPress(juce::KeyPress::endKey));
    const auto before = values();
    for (int index : {0, 5})
    {
        p.setCurrentProgram(index);
        check(p.getNumPrograms() == 1 && p.getCurrentProgram() == 0 && before == values(),
              "host program selection preserves parameters");
    }

    // The standard header (row 1): the title is painted in Inter Medium, not set in cells; the maker stands
    // on the right as on the site; no dB readout, no meter, no presets, no A/B, no rule under the header.
    {
        namespace face = liven::face;
        const face::Reeds reeds;
        const face::Feel calm;
        face::Grid g;
        face::compose(g, reeds, 37, 0, calm);
        const auto has = [&](const char *text, double x, face::Ink ink)
        {
            for (const auto &t : g.text)
                if (t.s == text && t.y == 1 && t.x == x && t.ink == ink && !t.bold)
                    return true;
            return false;
        };
        bool header = has("maxout.cc", 120, face::ink::dark) && !g.rules[1] && g.rules[46];
        for (const auto &t : g.text)
            header &= t.y != 0 && t.s != "Liven" && t.s.find("dB") == std::string::npos
                   && (t.y != 1 || (t.s == "maxout.cc" && t.x == 120));
        check(header, "the header row holds only the maker on the right as the site's, with no dB readout or meter");
    }
    {
        LivenProcessor q;
        auto eq = open(q, 0); // no reeds lit near the header
        const auto shot = picture(*eq);
        int left = 1056, right = -1, top = 752, bottom = -1, corner = 0;
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 320; ++x)
            {
                const auto c = shot.getPixelAt(x, y);
                if (y < 16)
                    corner += c != juce::Colour(0xff0d0d0d);
                else if (c.getGreen() > 150)
                {
                    left = std::min(left, x), right = std::max(right, x);
                    top = std::min(top, y), bottom = std::max(bottom, y);
                }
            }
        std::cout << "Title ink: x " << left << ".." << right << ", y " << top << ".." << bottom << '\n';
        // "Liven" in Inter Medium at 18.72 px: ~44 px of ink from x = 25.5, the L's top near y = 17.2, the baseline at 30.8.
        check(corner == 0 && left >= 24 && left <= 27 && right >= 68 && right <= 72 && top >= 16 && top <= 18 && bottom >= 29 && bottom <= 31,
              "the title reads Liven in Inter Medium on the header row, from the third column");
    }

    const auto still = pixels(picture(*e));
    timer.timerCallback();
    testMs += 400;
    timer.timerCallback();
    testMs += 400;
    timer.timerCallback();
    check(pixels(picture(*e)) == still, "the reeds stay completely still while idle");

    // Three fresh editors at full bloom over the same clock: fed noise, fed silence, and fed noise while bypassed.
    const auto signal = noise(8192);
    juce::String fed, silent, silentInitial, bypassed, bypassedInitial, again;
    // The former header dB readout and meter cells (102..116 on row 1) must stay blank on audio, silence and bypass,
    // while the maker mark (hummingbird + maxout.cc, 117..128) remains intact.
    const auto headerGapDots = [](const juce::Image &image)
    {
        int drawn = 0;
        for (int y = 16; y < 32; ++y)
            for (int x = 816; x < 936; ++x)
                drawn += image.getPixelAt(x, y) != juce::Colour(0xff0d0d0d);
        return drawn;
    };
    const auto makerDots = [](const juce::Image &image)
    {
        int drawn = 0;
        for (int y = 16; y < 32; ++y)
            for (int x = 936; x < 1032; ++x)
                drawn += image.getPixelAt(x, y) != juce::Colour(0xff0d0d0d);
        return drawn;
    };
    int fedGap = 0, silentGap = 0, bypassedGap = 0, fedMaker = 0;
    {
        LivenProcessor a;
        auto ea = open(a, 100);
        feedEditor(a, *ea, signal, 300, 48000);
        const auto shot = picture(*ea);
        fed = pixels(shot);
        fedGap = headerGapDots(shot);
        fedMaker = makerDots(shot);
    }
    {
        LivenProcessor a;
        auto ea = open(a, 100);
        feedEditor(a, *ea, signal, 300, 48000);
        again = pixels(picture(*ea));
    }
    {
        LivenProcessor a;
        auto ea = open(a, 100);
        silentInitial = pixels(picture(*ea));
        feedEditor(a, *ea, signal, 300, 48000, true);
        const auto shot = picture(*ea);
        silent = pixels(shot);
        silentGap = headerGapDots(shot);
    }
    {
        LivenProcessor a;
        auto ea = open(a, 100);
        a.getBypassParameter()->setValueNotifyingHost(1);
        bypassedInitial = pixels(picture(*ea));
        feedEditor(a, *ea, signal, 300, 48000);
        const auto shot = picture(*ea);
        bypassed = pixels(shot);
        bypassedGap = headerGapDots(shot);
    }
    std::cout << "Former header readout/meter cells drawn pixels: fed " << fedGap << ", silent " << silentGap << ", bypassed "
              << bypassedGap << "; maker pixels " << fedMaker << '\n';
    check(fedGap == 0 && silentGap == 0 && bypassedGap == 0 && fedMaker > 100,
          "the header has no dB readout or meter on audio, silence or bypass, keeping the maker mark");
    check(fed == again, "the face is deterministic");
    check(silent != silentInitial, "the reeds sway with the clock while active");
    check(fed != silent, "the meter feed moves the reeds");
    check(bypassed == bypassedInitial && bypassed != silent, "bypassed audio holds the reeds completely still");

    // Stillness and motion transitions at 50%, 0%, bypass parameter, processBlockBypassed, and idle timeout.
    {
        auto feedBypassed = [](LivenProcessor &proc, juce::Component &ed, const std::vector<Stereo> &in, int blocks, double fs)
        {
            juce::AudioBuffer<float> block(2, 128);
            juce::MidiBuffer midi;
            auto &t = dynamic_cast<juce::Timer &>(ed);
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < 128; ++i)
                {
                    const auto x = in[static_cast<std::size_t>(b * 128 + i) % in.size()];
                    block.setSample(0, i, x.left);
                    block.setSample(1, i, x.right);
                }
                testMs += 128000.0 / fs;
                proc.processBlockBypassed(block, midi);
                if (b % 6 == 5) t.timerCallback();
            }
            t.timerCallback();
        };

        LivenProcessor m;
        auto em = open(m, 50);
        auto &tm = dynamic_cast<juce::Timer &>(*em);
        auto *dial = dynamic_cast<juce::Slider *>(find(*em, "bloom"));
        const auto rest50 = pixels(picture(*em));

        // Active at 50%: moves continuously.
        feedEditor(m, *em, signal, 300, 48000, true);
        const auto move50a = pixels(picture(*em));
        feedEditor(m, *em, signal, 250, 48000, true);
        const auto move50b = pixels(picture(*em));
        check(move50a != rest50 && move50a != move50b, "active reeds move at 50%");

        // Dial to 0%: settles to complete stillness even while audio keeps arriving.
        dial->keyPressed(juce::KeyPress(juce::KeyPress::homeKey));
        feedEditor(m, *em, signal, 400, 48000);
        const auto zeroA = pixels(picture(*em));
        feedEditor(m, *em, signal, 400, 48000);
        const auto zeroB = pixels(picture(*em));
        check(zeroA == zeroB, "reeds stay completely still at 0% after settling");

        // Raise dial back to 50%: resumes moving.
        const auto half = liven::face::bloom(50);
        for (size_t i = 0; i < half.size(); ++i)
            set(m, i, half[i] / 100);
        feedEditor(m, *em, signal, 400, 48000, true);
        const auto resume50a = pixels(picture(*em));
        feedEditor(m, *em, signal, 250, 48000, true);
        const auto resume50b = pixels(picture(*em));
        check(resume50a != resume50b, "reeds resume moving when dial is raised from 0% to 50%");

        // Bypass parameter ON: settles to the exact 50% rest pose and stays still.
        m.getBypassParameter()->setValueNotifyingHost(1);
        feedEditor(m, *em, signal, 400, 48000);
        const auto bypA = pixels(picture(*em));
        feedEditor(m, *em, signal, 400, 48000);
        const auto bypB = pixels(picture(*em));
        check(bypA == bypB && bypA == rest50, "reeds settle to exact rest pose when bypass parameter is on");

        // Bypass parameter OFF: resumes moving.
        m.getBypassParameter()->setValueNotifyingHost(0);
        feedEditor(m, *em, signal, 400, 48000, true);
        const auto unbypA = pixels(picture(*em));
        feedEditor(m, *em, signal, 250, 48000, true);
        const auto unbypB = pixels(picture(*em));
        check(unbypA != unbypB, "reeds resume moving when bypass is turned off");

        // Host processBlockBypassed: settles to exact 50% rest pose and stays still.
        feedBypassed(m, *em, signal, 400, 48000);
        const auto hostBypA = pixels(picture(*em));
        feedBypassed(m, *em, signal, 400, 48000);
        const auto hostBypB = pixels(picture(*em));
        check(hostBypA == hostBypB && hostBypA == rest50, "reeds settle to exact rest pose on processBlockBypassed");

        // Idle timeout (> 150 ms without processBlock): settles to exact 50% rest pose and stays still.
        feedEditor(m, *em, signal, 400, 48000, true);
        for (int k = 0; k < 30; ++k)
        {
            testMs += 40;
            tm.timerCallback();
        }
        const auto idleA = pixels(picture(*em));
        for (int k = 0; k < 25; ++k)
        {
            testMs += 40;
            tm.timerCallback();
        }
        const auto idleB = pixels(picture(*em));
        check(idleA == idleB && idleA == rest50, "reeds settle to exact rest pose when audio blocks stop");

        // Opening editor while already active at 50% starts moving immediately; at 0% starts still immediately.
        juce::AudioBuffer<float> silence(2, 128);
        juce::MidiBuffer midi;
        silence.clear();
        testMs += 40;
        m.processBlock(silence, midi);
        std::unique_ptr<juce::AudioProcessorEditor> activeOpen(m.createEditor());
        dynamic_cast<juce::Timer &>(*activeOpen).stopTimer();
        check(pixels(picture(*activeOpen)) != rest50, "editor opened while active starts at full life");

        for (size_t i = 0; i < half.size(); ++i)
            set(m, i, 0);
        testMs += 40;
        m.processBlock(silence, midi);
        std::unique_ptr<juce::AudioProcessorEditor> zeroOpen(m.createEditor());
        dynamic_cast<juce::Timer &>(*zeroOpen).stopTimer();
        const auto zeroOpenFirst = pixels(picture(*zeroOpen));
        feedEditor(m, *zeroOpen, signal, 300, 48000);
        check(pixels(picture(*zeroOpen)) == zeroOpenFirst, "editor opened at 0% while active starts at rest immediately");
    }

    const int width = 792, height = juce::roundToInt(width * 752 / 1056.);
    e->setSize(width, height);
    check(p.editorWidth == width && std::abs(e->getLocalArea(macro, macro->getLocalBounds().toFloat()).getWidth() -
                                             160. * width / 1056) < .01,
          "resize scales the dial and persists editorWidth");
    juce::MemoryBlock state;
    p.getStateInformation(state);
    LivenProcessor restored;
    restored.setStateInformation(state.getData(), int(state.getSize()));
    auto reopened = makeEditor(restored);
    check(reopened->getWidth() == width && reopened->getHeight() == height && restored.getCurrentProgram() == 0,
          "reload reopens at the saved size");
    const auto idle = picture(*reopened);
    const auto page = juce::Colour(0xff0d0d0d);
    int lit = 0, dial = 0, oldHead = 0;
    for (int y = 0; y < idle.getHeight(); ++y)
        for (int x = 0; x < idle.getWidth(); ++x)
        {
            const auto c = idle.getPixelAt(x, y);
            lit += c != page;
            dial += c == juce::Colour(0xff000000u | liven::face::ink::dial);
            oldHead += c == juce::Colour(0xff000000u | liven::face::ink::red)
                    || c == juce::Colour(0xff000000u | liven::face::ink::rust);
        }
    check(idle.getPixelAt(2, height - 2) == page && lit > 20000 && dial > 2000 && oldHead == 0,
          "the page is dark and awake reed heads use the dial colour");
    std::cout << "Editor pixels (idle at full bloom): " << pixels(idle) << '\n';
}

// LivenTests --screenshot out.png [width [scale [input.f32|- [blocks]]]] [id=value ...]
int screenshot(const juce::StringArray &args)
{
    const int width = args.size() > 2 ? args[2].getIntValue() : 1056;
    const float scale = args.size() > 3 ? args[3].getFloatValue() : 1.0f;
    if (width < 528 || width > 2112 || scale < .5f || scale > 3.0f)
        return 1;
    LivenProcessor p;
    for (const auto &arg : args)
        if (auto *param =
                arg.contains("=") ? p.apvts.getParameter(arg.upToFirstOccurrenceOf("=", false, false)) : nullptr)
            param->setValueNotifyingHost(
                param->convertTo0to1(arg.fromFirstOccurrenceOf("=", false, false).getFloatValue()));
    p.prepareToPlay(48000, 128);
    auto e = makeEditor(p);
    e->setSize(width, juce::roundToInt(width * 752 / 1056.0));
    if (args.size() > 4 && args[4] != "-")
    {
        juce::MemoryBlock bytes;
        if (!juce::File::getCurrentWorkingDirectory().getChildFile(args[4]).loadFileAsData(bytes) ||
            bytes.isEmpty() || bytes.getSize() % (2 * sizeof(float)) != 0)
            return 1;
        std::vector<Stereo> samples(bytes.getSize() / (2 * sizeof(float)));
        juce::MemoryInputStream source(bytes, false);
        for (auto& x : samples)
            x = { source.readFloat(), source.readFloat() };
        feedEditor(p, *e, samples, args.size() > 5 ? args[5].getIntValue() : 1920, 48000);
    }
    auto file = juce::File::getCurrentWorkingDirectory().getChildFile(args[1]);
    juce::FileOutputStream out(file);
    if (!out.openedOk() || !out.setPosition(0) || out.truncate().failed())
        return 1;
    return juce::PNGImageFormat().writeImageToStream(picture(*e, scale), out) ? 0 : 1;
}

// LivenTests --shot out.png [amount [seconds [scale]]]: the editor as a PNG with the master at amount (0..100),
// after that many seconds of wind on a silent feed.
int shot(const juce::StringArray &args)
{
    const int amount = args.size() > 2 ? juce::jlimit(0, 100, args[2].getIntValue()) : 100;
    const double seconds = args.size() > 3 ? args[3].getDoubleValue() : 0;
    const float scale = args.size() > 4 ? juce::jlimit(.5f, 3.0f, args[4].getFloatValue()) : 1.0f;
    LivenProcessor p;
    p.prepareToPlay(48000, 128);
    const auto values = liven::face::bloom(amount);
    for (size_t i = 0; i < values.size(); ++i)
        set(p, i, values[i] / 100);
    auto e = makeEditor(p);
    auto &timer = dynamic_cast<juce::Timer &>(*e);
    juce::AudioBuffer<float> silence(2, 128);
    juce::MidiBuffer midi;
    silence.clear();
    if (seconds > 0)
        p.processBlock(silence, midi);
    timer.timerCallback();
    for (int tick = 0; tick < juce::roundToInt(seconds * 25); ++tick)
    {
        testMs += 40;
        p.processBlock(silence, midi);
        timer.timerCallback();
    }
    auto file = juce::File::getCurrentWorkingDirectory().getChildFile(args[1]);
    juce::FileOutputStream out(file);
    if (!out.openedOk() || !out.setPosition(0) || out.truncate().failed())
        return 1;
    return juce::PNGImageFormat().writeImageToStream(picture(*e, scale), out) ? 0 : 1;
}

// LivenTests --dots: every dot of the golden cases as "case x y ink radius", to diff against
// node Tests/tools/reeds-golden.mjs <harness> --dots.
int dumpDots()
{
    namespace face = liven::face;
    const face::Reeds reeds;
    face::Grid grid;
    int n = 0;
    for (const auto& c : golden::cases)
    {
        grid.clear();
        reeds.draw(grid, face::bloom(c.amount), c.time, goldenFeel(c));
        face::drawDial(grid, c.amount / 100);
        for (int cell = 0; cell < face::cols * face::rows; ++cell)
            for (int q = 0; q < 8; ++q)
            {
                const int x = 2 * (cell % face::cols) + (q & 1), y = 4 * (cell / face::cols) + (q >> 1);
                if (const auto& d = grid.at(x, y); d.radius != 0)
                    std::cout << n << ' ' << x << ' ' << y << ' ' << d.ink << ' ' << int(d.radius) << '\n';
            }
        ++n;
    }
    return 0;
}

int benchEditor()
{
    for (const int width : { 1056, 2112 })
    {
        LivenProcessor p;
        applyFixture(p, 15);
        p.prepareToPlay(48000, 128);
        auto e = makeEditor(p);
        e->setSize(width, juce::roundToInt(width * 752 / 1056.0));
        auto& timer = dynamic_cast<juce::Timer&>(*e);
        auto surface = picture(*e);
        const auto input = noise(128);
        juce::AudioBuffer<float> block(2, 128);
        juce::MidiBuffer midi;
        double spent = 0, max = 0;
        for (int frame = 0; frame < 200; ++frame)
        {
            for (int n = 0; n < 6; ++n)
            {
                for (int i = 0; i < 128; ++i)
                {
                    block.setSample(0, i, input[static_cast<std::size_t>(i)].left);
                    block.setSample(1, i, input[static_cast<std::size_t>(i)].right);
                }
                p.processBlock(block, midi);
                testMs += 128000.0 / 48000;
            }
            const auto start = std::chrono::steady_clock::now();
            timer.timerCallback();
            juce::Graphics graphics(surface);
            e->paintEntireComponent(graphics, false);
            const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            spent += elapsed;
            max = std::max(max, elapsed);
        }
        std::cout << width << " px editor, timer + paint " << spent / 200 << " ms mean, " << max << " ms max\n";
    }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI juce;
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add(argv[i]);
    if (args.size() >= 3 && (args[0] == "--render" || args[0] == "--frames" || args[0] == "--plots"))
        return renderFile(args);
    if (args.size() == 1 && args[0] == "--bench")
        return bench();
    if (args.size() == 1 && args[0] == "--bench-editor")
        return benchEditor();
    if (args.size() >= 2 && args[0] == "--screenshot")
        return screenshot(args);
    if (args.size() >= 2 && args[0] == "--shot")
        return shot(args);
    if (args.size() == 1 && args[0] == "--dots")
        return dumpDots();
    testNull();
    const auto input = noise(1536);
    check(testMask<liven::pitch>(input) && testMask<liven::pan>(input) && testMask<liven::delay>(input)
          && testMask<liven::phase>(input) && testMask<liven::side>(input),
          "all five knobs null identically to the compile-time lane mask");
    testMonoAndDeterminism();
    testLaneAndMix();
    testMonoSettings();
    testLevel();
    testBounds();
    testSpline();
    testRateStatistics();
    testSmoothnessAndSilence();
    testState();
    testFeed();
    testBackground();
    testDepths();
    testMixColours();
    testReeds();
    testEditor();
    return failures == 0 ? 0 : 1;
}
