// MinceTests: the engine and the face against the site's own, then the real processor and its window without a host.
// Exit code 1 on failure.
//   MinceTests [engine face plugin state forecast window threads speed]   the parts named, or all of them
//   MinceTests --shots <dir> [scale]                        pictures of the window, stopped, playing and with its menu open
#include "EngineGolden.h"
#include "FaceGolden.h"
#include "Mince.h"
#include "Probe.h"
#include "Script.h"
#include "Text.h"
#include <chrono>
#include <iostream>
#include <new>
#include <thread>

// Counts what the audio thread allocates.
static thread_local bool onAudioThread = false;
static std::atomic<int> audioAllocations { 0 };
static void countAllocation() { audioAllocations += onAudioThread ? 1 : 0; }
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
extern "C" void* __libc_malloc(size_t);
extern "C" void* __libc_calloc(size_t, size_t);
extern "C" void* __libc_realloc(void*, size_t);
extern "C" void* malloc(size_t n) noexcept { return countAllocation(), __libc_malloc(n); }
extern "C" void* calloc(size_t n, size_t s) noexcept { return countAllocation(), __libc_calloc(n, s); }
extern "C" void* realloc(void* p, size_t n) noexcept { return countAllocation(), __libc_realloc(p, n); }
#endif
void* operator new(std::size_t n)
{
    countAllocation();
    if (void* p = std::malloc(n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t n, std::align_val_t a)
{
    countAllocation();
    void* p = nullptr;
    if (posix_memalign(&p, std::max(sizeof(void*), static_cast<std::size_t>(a)), n == 0 ? 1 : n) == 0) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return countAllocation(), std::malloc(n == 0 ? 1 : n); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

static int failures = 0;
#define CHECK(c) ((c) ? (void) 0 : (void) (++failures, std::cerr << "FAIL " << __LINE__ << ": " #c "\n"))
template <class A, class B> static void checkIs(const A& got, const B& want, const char* what, int line)
{
    if (!(got == want)) ++failures, std::cerr << "FAIL " << line << ": " << what << " is " << got << ", not " << want << "\n";
}
#define CHECK_IS(a, b) checkIs((a), (b), #a, __LINE__)

using namespace mince;
using Proc = MinceProcessor;
static std::atomic<double> testMs { 1000 };
static double testClock() { return testMs; }
static std::size_t z(int i) { return static_cast<std::size_t>(i); }

// ================================ The engine and the face, against the site's ================================
static void testEngine()
{
    int n = 0;
    double worst = 0;
    for (const auto& run : golden::runs) // every preset, then random patterns, positions, tempos, edits and holds
    {
        const auto got = run.preset < 0 ? script::abuse(run.pattern) : script::presetRun(presets()[z(run.preset)], run.pattern);
        double off = 0;
        for (std::size_t i = 0; i < got.size(); ++i)
            if (const double d = std::abs(got[i] - golden::sums[z(run.from) + i]); !(d <= off)) off = d;
        if (!(off < 1e-8)) ++failures, std::cerr << "FAIL engine run " << n << " is not the site's: off by " << off << "\n";
        worst = std::max(worst, off);
        ++n;
    }
    std::cout << n << " engine runs, worst difference " << worst << "\n";
    for (int l = 0; l < numLanes; ++l)
    {
        const auto& knobs = lanes()[z(l)].knobs;
        for (std::size_t k = 0; k < knobs.size(); ++k)
        {
            const auto& q = knobs[k];
            script::Hash h;
            h.text(q.id), h.text(q.label);
            for (const int v : { q.min, q.max, q.start, q.centred ? 1 : 0 }) h.word(static_cast<std::uint32_t>(v));
            for (int v = q.min; v <= q.max; ++v) h.text(q.say(v));
            CHECK_IS(h.h, golden::words[l][k]);
        }
        script::Hash h;
        const auto by = [](const Knob& k) { return k.max - k.min > 10 ? 9 : 1; };
        struct Long // as long as it has been held, which is no number of steps
        {
            int l;
            double len;
            Values v;
        };
        for (int rate = 0; rate < 3; ++rate)
            for (int len = 1; len <= 16 + 3; ++len)
                for (int a = knobs[0].min; a <= knobs[0].max; a += by(knobs[0]))
                    for (int b = knobs[1].min; b <= knobs[1].max; b += by(knobs[1]))
                        for (int d = 0; d < (l == Stop ? 3 : l == Gate ? 2 : 1); ++d)
                            for (const int room : { -1, 3, 4, 5, 8, 99 })
                            {
                                auto x = block(l, 0, std::min(16, len), a, b);
                                if (l == Stop) x.v[3] = static_cast<std::int8_t>(d);
                                if (l == Gate && d == 1) x.v[2] = 0;
                                constexpr double lengths[] { 0.37, 1.8, 5.27 };
                                h.text(len > 16 ? label(Long { l, lengths[len - 17], x.v }, rate, room, true) : label(x, rate, room));
                            }
        CHECK_IS(h.h, golden::labels[l]);
        script::Hash t; // dragged up or down
        for (int rate = 0; rate < 3; ++rate)
            for (int len = 1; len <= 16; ++len)
                for (const int room : { len, (len + 16) / 2, 16 })
                    for (int a = knobs[0].min; a <= knobs[0].max; a += by(knobs[0]))
                        for (int b = knobs[1].min; b <= knobs[1].max; b += by(knobs[1]))
                            for (const int up : { -101, -50, -3, -2, -1, 0, 1, 2, 3, 50, 101 })
                            {
                                const auto x = turned(block(l, 0, len, a, b), rate, room, up);
                                for (const int v : { +x.len, +x.v[0], +x.v[1] }) t.word(static_cast<std::uint32_t>(v));
                            }
        CHECK_IS(t.h, golden::turns[l]);
    }
    for (std::uint32_t k = 0; k < 4; ++k)
    {
        script::Hash h;
        script::Rand r { k };
        for (int i = 0; i < 500; ++i)
        {
            unsigned on = 0;
            for (int l = 0; l < numLanes; ++l) on |= (k == 0 || r.below(4) != 0 ? 1u : 0u) << l;
            if (on == 0) on = 1;
            for (const auto& b : roll(on, [&] { return r.unit(); }))
            {
                for (const int v : { +b.l, +b.at, +b.len }) h.word(static_cast<std::uint32_t>(v));
                for (int q = 0; q < knobsOf[b.l]; ++q) h.word(static_cast<std::uint32_t>(static_cast<int>(b.v[z(q)])));
            }
            h.word(0xffffffff);
        }
        CHECK_IS(h.h, golden::rolls[k]);
    }
}
static void testFace()
{
    int n = 0;
    for (const auto& want : golden::screens)
    {
        const auto s = script::screen(n);
        face::Sheet g;
        face::draw(g, s);
        for (int j = 0; j < face::fineRows; ++j)
            if (script::lineHash(g, j) != want[j]) ++failures, std::cerr << "FAIL screen " << n << ", line " << j << " is not the site's\n";
        if (script::wordsHash(g) != golden::tops[n][0]) ++failures, std::cerr << "FAIL screen " << n << ", its words are not the site's\n";
        if (script::dialsHash(g) != golden::tops[n][1]) ++failures, std::cerr << "FAIL screen " << n << ", its dials are not the site's\n";
        for (std::size_t i = 0; i < g.code.size(); ++i) CHECK(face::Sheet::typed(g.code[i]));
        ++n;
    }
    std::cout << n << " screens\n";
}

// ================================ The plug-in without a host ================================
struct Head final : juce::AudioPlayHead
{
    bool playing = true, known = true, looping = false;
    double ppq = 0, bpm = 100, from = 0, to = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        if (!known) return {};
        PositionInfo p;
        p.setIsPlaying(playing), p.setBpm(bpm), p.setPpqPosition(ppq), p.setIsLooping(looping), p.setLoopPoints(LoopPoints { from, to });
        return p;
    }
};
using Sound = std::array<std::vector<float>, 2>;
struct Rig // a processor, its host and, when asked for, its window
{
    Proc p;
    Head head;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    Probe* probe = nullptr;
    double fs;
    int ins, outs;
    std::vector<int> sizes { 256 };
    std::size_t block_ = 0;

    explicit Rig(double rate = 48000, int in = 2, int out = 2) : fs(rate), ins(in), outs(out)
    {
        p.clockMs = testClock, p.setPlayHead(&head);
        juce::AudioProcessor::BusesLayout l;
        l.inputBuses.add(juce::AudioChannelSet::canonicalChannelSet(in)), l.outputBuses.add(juce::AudioChannelSet::canonicalChannelSet(out));
        CHECK(p.setBusesLayout(l));
        prepare(rate);
    }
    ~Rig() { editor.reset(), p.setPlayHead(nullptr); }
    void prepare(double rate) { fs = rate, p.setRateAndBufferSizeDetails(rate, 4096), p.prepareToPlay(rate, 4096); }
    void open() { editor.reset(p.createEditor()), editor->setVisible(true), probe = dynamic_cast<Probe*>(editor.get()), CHECK(probe != nullptr); }
    const face::State& s() const { return probe->state(); }
    void clear(int pattern = 0) // nothing drawn
    {
        auto shot = Proc::shotOf(0);
        shot.patterns = {}, shot.pattern = pattern, p.recall(shot);
    }
    void draw(std::initializer_list<Block> blocks, int pattern = 0)
    {
        auto bank = p.patterns();
        bank[z(pattern)] = {};
        for (const auto& b : blocks) bank[z(pattern)].push(b);
        p.write(bank);
    }
    template <class In> Sound run(int count, In&& in, bool hostBypass = false) // in(channel, sample of this run)
    {
        Sound out;
        for (int at = 0; at < count;)
        {
            const int n = std::min(count - at, sizes[block_++ % sizes.size()]);
            juce::AudioBuffer<float> b(std::max(ins, outs), n);
            juce::MidiBuffer midi;
            b.clear();
            for (int c = 0; c < ins; ++c)
                for (int i = 0; i < n; ++i) b.setSample(c, i, in(c, at + i));
            onAudioThread = true;
            hostBypass ? p.processBlockBypassed(b, midi) : p.processBlock(b, midi);
            onAudioThread = false;
            for (int c = 0; c < 2; ++c) out[z(c)].insert(out[z(c)].end(), b.getReadPointer(std::min(c, outs - 1)), b.getReadPointer(std::min(c, outs - 1)) + n);
            if (head.playing) head.ppq += n * head.bpm / 60 / fs;
            if (head.looping && head.ppq >= head.to - 1e-9) head.ppq = head.from + std::fmod(std::max(0.0, head.ppq - head.to), head.to - head.from);
            testMs = testMs + 1000.0 * n / fs, at += n;
            if (probe != nullptr) probe->tick();
        }
        return out;
    }
};
static float noise(int c, int i) // the same at every place, whatever the block
{
    auto h = (static_cast<std::uint32_t>(i) * 2u + static_cast<std::uint32_t>(c) + 1u) * 2654435761u;
    h ^= h >> 15, h *= 2246822519u, h ^= h >> 13;
    return static_cast<float>(h / 4294967296.0 - 0.5);
}
static double apart(const Sound& a, const Sound& b, std::size_t from = 0, std::size_t to = SIZE_MAX)
{
    double worst = a[0].size() == b[0].size() ? 0 : 1e9;
    for (std::size_t c = 0; c < 2; ++c)
        for (std::size_t i = from; i < std::min({ to, a[c].size(), b[c].size() }); ++i) worst = std::max(worst, static_cast<double>(std::abs(a[c][i] - b[c][i])));
    return worst;
}
static Sound dry(int count, int channels = 2)
{
    Sound s;
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < count; ++i) s[z(c)].push_back(noise(std::min(c, channels - 1), i));
    return s;
}
static const int programs = static_cast<int>(presets().size());
constexpr int barLength = 115200; // at 100 bpm and 48 kHz: sixteen steps of 7200 samples

static void testPlugin()
{
    { // who it is
        Proc p;
        CHECK_IS(p.getName(), juce::String("Mince"));
        CHECK(!p.acceptsMidi() && !p.producesMidi() && !p.isMidiEffect() && p.hasEditor());
        CHECK_IS(p.getLatencySamples(), 0);
        CHECK_IS(p.getNumPrograms(), 44);
        juce::StringArray ids;
        for (auto* q : p.getParameters()) ids.add(dynamic_cast<juce::AudioProcessorParameterWithID*>(q)->paramID), CHECK_IS(q->getValue(), q->getDefaultValue());
        CHECK_IS(ids.joinIntoString(" "), juce::String("mix swing rate pattern repeat reverse stop half gate duck filter crush echo verb bypass ring phaser mod")); // FROZEN
        for (int l = 0; l < numLanes; ++l) CHECK_IS(juce::String(Proc::ids[z(Proc::switchOf(l))]), juce::String(lanes()[z(l)].id));
        CHECK(p.getBypassParameter() == p.apvts.getParameter("bypass"));
        const auto layout = [&](int in, int out) {
            juce::AudioProcessor::BusesLayout l;
            l.inputBuses.add(juce::AudioChannelSet::canonicalChannelSet(in)), l.outputBuses.add(juce::AudioChannelSet::canonicalChannelSet(out));
            return p.isBusesLayoutSupported(l);
        };
        CHECK(layout(1, 1) && layout(1, 2) && layout(2, 2) && !layout(2, 1) && !layout(6, 6));
    }
    const auto n = 2 * barLength;
    { // the engine's own sound, whatever the size of the host's buffers
        for (const int preset : { 0, 4, 9 })
        {
            Engine e(48000);
            const auto shot = Proc::shotOf(preset);
            e.setState(shot.patterns, shot.rate, shot.swing, shot.mix / 100.0, shot.on, 1);
            const auto in = dry(n);
            Sound want { std::vector<float>(z(n)), std::vector<float>(z(n)) };
            e.process(in[0].data(), in[1].data(), want[0].data(), want[1].data(), n, { 100, 0, true });
            for (const auto& sizes : { std::vector<int> { 256 }, std::vector<int> { 1, 17, 480, 1024, 3, 4096, 64 } })
            {
                Rig r;
                r.sizes = sizes, r.p.setCurrentProgram(preset);
                CHECK(apart(r.run(n, noise), want) < 1e-6);
            }
        }
    }
    { // nothing drawn, every lane off, or bypassed: what came in, bit for bit
        Rig r;
        r.clear(), CHECK_IS(apart(r.run(48000, noise), dry(48000)), 0.0);
        r.p.setCurrentProgram(3);
        for (int l = 0; l < numLanes; ++l) r.p.set(Proc::switchOf(l), 0);
        r.head.ppq = 0, r.p.reset(), CHECK_IS(apart(r.run(n, noise), dry(n)), 0.0);
        Rig b;
        b.p.set(Proc::Bypass, 1), CHECK_IS(apart(b.run(n, noise), dry(n)), 0.0);
        Rig h;
        CHECK_IS(apart(h.run(n, noise, true), dry(n)), 0.0);
    }
    { // bypass and mix cross over in 20 ms, and jump nowhere
        const auto one = [](int, int) { return 0.5f; };
        for (const int what : { static_cast<int>(Proc::Bypass), static_cast<int>(Proc::Mix) })
        {
            Rig r;
            r.clear(), r.draw({ block(Duck, 0, 16, 0, 100, 100) });
            const auto a = r.run(14336, one);
            r.p.set(what, what == Proc::Bypass ? 1 : 0);
            const auto b = r.run(4096, one);
            float before = a[0].back(), jump = 0;
            CHECK(before < 0.2f);
            for (const float v : b[0]) jump = std::max(jump, std::abs(v - before)), before = v;
            CHECK(jump <= 0.5f / 960 + 1e-5f), CHECK(std::abs(b[0][1100] - 0.5f) < 1e-6f);
        }
    }
    { // one channel in, one or two out
        for (const int out : { 1, 2 })
        {
            Rig r(48000, 1, out), two;
            r.clear(), two.clear();
            for (auto* q : { &r, &two }) q->draw({ block(Repeat, 4, 4, 2), block(Crush, 9, 2) });
            const auto a = r.run(n, noise), b = two.run(n, [](int, int i) { return noise(0, i); });
            CHECK_IS(apart(a, b), 0.0);
        }
    }
    { // the host's loop comes round in the middle of a buffer: the same as if the buffer had been cut there
        for (const double length : { 1.0, 3.0, 0.3 })
        {
            Rig cut, whole;
            for (auto* q : { &cut, &whole })
                q->clear(), q->draw({ block(Repeat, 2, 2, 3), block(Reverse, 8, 3), block(Gate, 0, 2, 3), block(Filter, 0, 1, 0, 0) }), q->head.looping = true, q->head.from = 2, q->head.to = 2 + length, q->head.ppq = 2;
            const int samples = juce::roundToInt(length * 28800);
            cut.sizes = { samples }, whole.sizes = { 1000 };
            CHECK(apart(cut.run(5 * samples, noise), whole.run(5 * samples, noise)) < 1e-6);
        }
        Rig r; // a loop that is not on, or that lies behind the playhead, is nothing
        r.clear(), r.draw({ block(Gate, 0, 16, 3) }), r.head.from = 0, r.head.to = 1, r.head.looping = true, r.head.ppq = 8;
        Head& h = r.head;
        const double per = h.bpm / 60 / 48000;
        juce::AudioBuffer<float> b(2, 4096);
        juce::MidiBuffer m;
        for (int k = 0; k < 20; ++k) b.clear(), r.p.processBlock(b, m), h.ppq += 4096 * per;
        r.p.frames.fetch(), CHECK(std::abs(r.p.frames.front().end - h.ppq) < 1e-6);
    }
    { // the pattern parameter: at the next bar, or at once when nothing moves
        const auto one = [](int, int) { return 1.0f; };
        const auto rig = [](Rig& r) { r.clear(), r.draw({ block(Gate, 0, 16, 0, 0, 50) }, 1); };
        Rig r;
        rig(r), r.run(12800, one), r.p.set(Proc::PatternParam, 1);
        const auto a = r.run(n, one);
        CHECK_IS(a[0][z(barLength - 12800 - 1)], 1.0f), CHECK_IS(a[0][z(barLength - 12800 + 20000)], 0.0f);
        Rig late; // a buffer after the bar line, as a host's automation comes
        rig(late), late.run(barLength + 256, one), late.p.set(Proc::PatternParam, 1), CHECK_IS(late.run(30000, one)[0][20000], 0.0f);
        Rig still;
        rig(still), still.head.playing = false, still.run(48000, [](int, int) { return 0.0f; }), still.p.set(Proc::PatternParam, 1), still.run(256, one);
        still.p.frames.fetch(), CHECK_IS(still.p.frames.front().pattern, 1);
        Rig stops; // asked for while it played, and then it stopped: no bar is coming
        rig(stops), stops.run(12800, one), stops.p.set(Proc::PatternParam, 1), stops.run(256, one), stops.head.playing = false, stops.run(96000, [](int, int) { return 0.0f; });
        stops.p.frames.fetch(), CHECK_IS(stops.p.frames.front().pattern, 1), CHECK(!stops.p.frames.front().active);
    }
    { // a held lane plays from the grid, and tells where it was
        Rig r;
        r.clear();
        const Values v { 2, 0, 0, 0, 100 };
        r.run(16000, noise), r.p.holds[Repeat] = packed(&v);
        const auto a = r.run(28800, noise);
        CHECK(apart(a, dry(28800)) > 0.1), r.p.frames.fetch(), CHECK(std::abs(r.p.frames.front().held[Repeat] - 2) < 1e-6);
        r.p.holds[Repeat] = 0, r.run(2048, noise);
        Take t;
        CHECK(r.p.takes.pop(t) && t.lane == Repeat && t.v == v && std::abs(t.from - 2) < 1e-6 && std::abs(t.to - 44800 / 7200.0) < 0.1), CHECK(!r.p.takes.pop(t));
        const auto b = r.run(9600, noise);
        CHECK_IS(apart(b, dry(9600)), 0.0);
    }
    { // a host with no position, and one that sends rubbish; sound that is none
        Rig r;
        r.head.known = false, CHECK(apart(r.run(n, noise), dry(n)) > 0.1); // it runs on at 120
        const double nan = std::nan(""), inf = std::numeric_limits<double>::infinity();
        Rig bad;
        juce::Random random(3);
        for (int k = 0; k < 400; ++k)
        {
            const double odd[] { nan, inf, -inf, 1e300, -1e300, 0, -1, 1e-300, 123.4, -7.7, 1e7 };
            bad.head.ppq = odd[random.nextInt(11)], bad.head.bpm = odd[random.nextInt(11)], bad.head.playing = random.nextBool(), bad.head.looping = random.nextBool(), bad.head.from = odd[random.nextInt(11)], bad.head.to = odd[random.nextInt(11)];
            juce::AudioBuffer<float> b(2, 1 + random.nextInt(900));
            juce::MidiBuffer m;
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < b.getNumSamples(); ++i) b.setSample(c, i, random.nextInt(50) == 0 ? static_cast<float>(odd[random.nextInt(5)]) : random.nextFloat() - 0.5f);
            bad.p.processBlock(b, m);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < b.getNumSamples(); ++i)
                    if (!std::isfinite(b.getSample(c, i))) return CHECK(!"it let a number out that is none");
        }
    }
    { // a restart, a new sample rate, and no buffer at all
        Rig r;
        r.p.setCurrentProgram(5);
        const auto a = r.run(n, noise);
        r.head.ppq = 0, r.p.reset(), CHECK_IS(apart(r.run(n, noise), a), 0.0);
        r.p.set(Proc::PatternParam, 1), r.draw({ block(Gate, 0, 16, 0, 0, 50) }, 1), r.prepare(96000), r.head.ppq = 0;
        CHECK_IS(r.run(barLength, [](int, int) { return 1.0f; })[0][40000], 0.0f);
        juce::AudioBuffer<float> none(2, 0);
        juce::MidiBuffer m;
        r.p.processBlock(none, m);
        Proc raw; // never prepared
        juce::AudioBuffer<float> b(2, 64);
        b.clear(), raw.processBlock(b, m);
    }
    { // the audio thread allocates nothing, whatever is thrown at it
        Rig r;
        juce::Random random(5);
        r.run(4096, noise), audioAllocations = 0;
        for (int k = 0; k < 200; ++k)
        {
            if (k % 7 == 0) r.p.setCurrentProgram(random.nextInt(programs));
            if (k % 5 == 0) r.p.set(random.nextInt(Proc::numParams), random.nextInt(100));
            const auto v = startsOf(k % numLanes);
            r.p.holds[z(k % numLanes)] = random.nextBool() ? packed(&v) : 0;
            if (k % 11 == 0) r.p.reset();
            r.sizes = { 1 + random.nextInt(3000) }, r.run(3000, noise);
        }
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
        CHECK_IS(audioAllocations.load(), 0);
#endif
    }
    { // how much of a processor it takes
        Rig r;
        r.clear(), r.draw({ block(Repeat, 0, 16, 2, 2, 5), block(Reverse, 0, 16, 2, 0, 5), block(Stop, 0, 16), block(Half, 0, 16), block(Gate, 0, 16), block(Duck, 0, 16), block(Filter, 0, 16), block(Crush, 0, 16), block(Ring, 0, 16), block(Phaser, 0, 16), block(Mod, 0, 16), block(Echo, 0, 16), block(Verb, 0, 16) });
        const auto from = std::chrono::steady_clock::now();
        r.run(480000, noise);
        std::cout << "all thirteen lanes at once: " << 100 * std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count() / 10 << " % of real time at 48 kHz\n";
    }
}

// ================================ Projects ================================
static juce::MemoryBlock stateOf(Proc& p)
{
    juce::MemoryBlock m;
    p.getStateInformation(m);
    return m;
}
static juce::MemoryBlock binary(const juce::String& xml) // as copyXmlToBinary writes it
{
    juce::MemoryBlock m;
    juce::MemoryOutputStream out(m, false);
    out.writeInt(0x21324356), out.writeInt(static_cast<int>(xml.getNumBytesAsUTF8())), out.write(xml.toRawUTF8(), xml.getNumBytesAsUTF8()), out.writeByte(0);
    return m;
}
static void testState()
{
    { // a pattern as text, and back
        script::Rand r { 77 };
        for (int k = 0; k < 300; ++k)
        {
            Pattern p;
            for (int l = 0; l < numLanes; ++l)
                for (int at = r.below(6); at < 16;)
                {
                    const int len = std::min(16 - at, 1 + r.below(6));
                    auto b = block(l, at, len);
                    const auto& knobs = lanes()[z(l)].knobs;
                    for (std::size_t i = 0; i < knobs.size(); ++i) b.v[i] = static_cast<std::int8_t>(knobs[i].min + r.below(knobs[i].max - knobs[i].min + 1));
                    p.push(b), at += len + r.below(4);
                }
            CHECK(mince::read(write(p)) == p);
        }
        CHECK_IS(write(mince::read("repeat 12 4 2 2 0 0 100")), std::string("repeat 12 4 2 2 0 0 100"));
        CHECK_IS(write(mince::read("repeat 12 4 9 -9 99 -5 300")), std::string("repeat 12 4 4 -2 12 0 100")); // brought into range
        CHECK_IS(write(mince::read("verb 3 2")), std::string("verb 3 2 55 60 70 100"));                       // the lane's own starts
        CHECK_IS(write(mince::read("repeat 0 4;repeat 3 2;repeat 4 1 1;;x 1 1;gate 15 2;gate -1 2;gate 1 0;gate;gate 1e1 1;gate 00001 1;duck 0 16 0 0 10 0")), std::string("repeat 0 4 3 0 0 0 100;repeat 4 1 1 0 0 0 100;duck 0 16 0 0 10 0"));
        const std::string letters = "repat gduck0123456789 -;;  \x01\xff"; // it takes anything
        for (int k = 0; k < 3000; ++k)
        {
            std::string t = write(bankOf(presets()[z(r.below(programs))])[0]);
            for (int j = 0; j < 1 + r.below(8) && !t.empty(); ++j) t[static_cast<std::size_t>(r.below(static_cast<int>(t.size())))] = letters[static_cast<std::size_t>(r.below(static_cast<int>(letters.size())))];
            const auto p = mince::read(t);
            for (int i = 0; i < p.count; ++i)
            {
                const auto& b = p[i];
                const auto& knobs = lanes()[z(b.l)].knobs;
                bool fine = b.l >= 0 && b.l < numLanes && isFree(p, b.l, b.at, b.len, i);
                for (std::size_t q = 0; q < knobs.size(); ++q) fine = fine && b.v[q] >= knobs[q].min && b.v[q] <= knobs[q].max;
                if (!fine) return CHECK(!"a block that cannot be");
            }
        }
    }
    { // everything comes back
        Proc a, b;
        a.setCurrentProgram(6), a.set(Proc::Swing, 61), a.set(Proc::Mix, 43), a.set(Proc::Rate, 2), a.set(Proc::PatternParam, 3), a.set(Proc::switchOf(Echo), 0), a.set(Proc::switchOf(Phaser), 0), a.set(Proc::Bypass, 1), a.editorWidth = 1320;
        auto bank = a.patterns();
        bank[7].push(block(Stop, 3, 5, 1, 40, -30, 2, 60)), a.write(bank);
        const auto m = stateOf(a);
        const int before = b.revision();
        b.setStateInformation(m.getData(), static_cast<int>(m.getSize()));
        CHECK(b.patterns() == bank && b.revision() != before), CHECK_IS(b.getCurrentProgram(), 6), CHECK_IS(b.editorWidth.load(), 1320);
        for (int i = 0; i < Proc::numParams; ++i) CHECK_IS(b.value(i), a.value(i));
        CHECK(stateOf(b) == m);
        for (int i = 0; i < programs; ++i) // and so does every program, by its own name
        {
            a.setCurrentProgram(i);
            const auto s = stateOf(a);
            b.setStateInformation(s.getData(), static_cast<int>(s.getSize()));
            CHECK(b.patterns() == bankOf(presets()[z(i)]) && b.getCurrentProgram() == i && b.getProgramName(i) == presets()[z(i)].name);
            CHECK_IS(b.value(Proc::PatternParam), 0), CHECK_IS(b.lanesOn(), script::everyLane);
        }
    }
    { // what is not a project changes nothing; what is only half of one is filled up
        Proc p;
        p.setCurrentProgram(2), p.set(Proc::Mix, 12);
        const auto was = stateOf(p);
        const auto refuses = [&](const juce::MemoryBlock& m) { p.setStateInformation(m.getData(), static_cast<int>(m.getSize())), CHECK(stateOf(p) == was); };
        refuses({}), refuses(binary({})), refuses(binary("<RUST/>")), refuses(binary("<MINCE")), refuses(binary("<MINCE><A><B/></A></MINCE>")), refuses(binary("<!DOCTYPE x [<!ENTITY a \"b\">]><MINCE/>")), refuses(binary("<MINCE a=\"&#1;\"/>"));
        for (std::size_t cut = 0; cut + 1 < was.getSize(); cut += 97) refuses(juce::MemoryBlock(was.getData(), cut));
        p.setStateInformation(nullptr, 10), p.setStateInformation(was.getData(), -1), CHECK(stateOf(p) == was);
        const auto m = binary("<MINCE preset=\"99\" seed=\"x\" editorWidth=\"-4\" patA=\"gate 0 4\"><PARAM id=\"mix\" value=\"nan\"/><PARAM id=\"swing\" value=\"900\"/><PARAM id=\"rate\" value=\"2\"/></MINCE>");
        p.setStateInformation(m.getData(), static_cast<int>(m.getSize()));
        CHECK_IS(p.value(Proc::Mix), 100), CHECK_IS(p.value(Proc::Swing), 75), CHECK_IS(p.value(Proc::Rate), 2), CHECK_IS(p.getCurrentProgram(), programs - 1), CHECK_IS(p.seed(), 1), CHECK_IS(p.editorWidth.load(), 0);
        CHECK_IS(write(p.patterns()[0]), std::string("gate 0 4 3 0 50 0 100")), CHECK_IS(p.patterns()[1].count, 0);
        // one from before ring, phaser and mod: the switches it knows are its own, the others are on, and every block keeps its lane
        const auto old = binary("<MINCE preset=\"0\" patA=\"echo 4 1 3 55 70 80 100;verb 12 2 75 60 70 100;half 8 4 2 2 0 100;duck 0 4 1 90 70 100;gate 0 2 3 0 10 0 100\"><PARAM id=\"crush\" value=\"0\"/><PARAM id=\"echo\" value=\"1\"/><PARAM id=\"verb\" value=\"0\"/><PARAM id=\"bypass\" value=\"0\"/></MINCE>");
        p.setStateInformation(old.getData(), static_cast<int>(old.getSize()));
        CHECK_IS(p.lanesOn(), script::everyLane & ~(1u << Crush) & ~(1u << Verb)), CHECK_IS(p.value(Proc::Bypass), 0);
        CHECK_IS(write(p.patterns()[0]), std::string("echo 4 1 3 55 70 80 100;verb 12 2 75 60 70 100;half 8 4 2 2 0 100;duck 0 4 1 90 70 100;gate 0 2 3 0 10 0 100"));
        juce::Random r(9); // broken anywhere, it does not fall over
        for (int k = 0; k < 400; ++k)
        {
            auto broken = was;
            for (int j = 0; j < 1 + r.nextInt(6); ++j) broken[static_cast<size_t>(r.nextInt(static_cast<int>(broken.getSize())))] = static_cast<char>(r.nextInt(256));
            p.setStateInformation(broken.getData(), static_cast<int>(broken.getSize()));
        }
    }
    { // a host that saves while a preset is going in, told of the first of its parameters, gets what was there before, whole
        struct Asker final : juce::AudioProcessorParameter::Listener
        {
            Proc& p;
            juce::MemoryBlock got;
            int times = 0;
            explicit Asker(Proc& q) : p(q) {}
            void parameterValueChanged(int, float) override { got = stateOf(p), ++times; }
            void parameterGestureChanged(int, bool) override {}
        };
        Proc p;
        p.set(Proc::Mix, 31), p.set(Proc::Rate, 2), p.set(Proc::PatternParam, 4);
        const auto was = stateOf(p);
        Asker asker(p);
        for (auto* q : p.getParameters()) q->addListener(&asker);
        p.setCurrentProgram(8), CHECK(asker.times >= 3 && asker.got == was), CHECK(stateOf(p) != was);
        const auto now = stateOf(p);
        p.setStateInformation(was.getData(), static_cast<int>(was.getSize())), CHECK(asker.got == now), CHECK(stateOf(p) == was);
        for (auto* q : p.getParameters()) q->removeListener(&asker);
    }
    { // and one that saves from another thread gets the whole of the one or the whole of the other
        Proc p;
        std::array<juce::MemoryBlock, 2> whole;
        for (int i = 0; i < 2; ++i) p.setCurrentProgram(3 + i), whole[z(i)] = stateOf(p);
        std::atomic<bool> stop { false };
        std::atomic<int> odd { 0 };
        std::thread saver([&] {
            while (!stop)
                if (const auto m = stateOf(p); m != whole[0] && m != whole[1]) ++odd;
        });
        for (int k = 0; k < 200; ++k) p.setCurrentProgram(3 + k % 2);
        stop = true, saver.join(), CHECK_IS(odd.load(), 0);
    }
}

// ================================ What is coming ================================
static float drums(int c, int i) // the same every bar, each hit different
{
    const int hit = i % barLength / 7200, t = i % 7200;
    return hit % 3 == 1 ? 0.0f : noise(c, i % barLength) * static_cast<float>((1 + hit % 4) * 0.4 * std::exp(-t / 1500.0));
}
static bool settle(Rig& r) // lets the other thread answer
{
    for (int k = 0; k < 5000 && !r.probe->settled(); ++k) std::this_thread::sleep_for(std::chrono::milliseconds(2)), r.probe->tick();
    return r.probe->settled();
}
static double off(const face::State& s, int stage) // how far the guess was from what was then heard
{
    double sum = 0;
    for (std::size_t c = 0; c < wide - 2; ++c) sum += std::abs(static_cast<double>(s.guess[z(stage) * wide + c] - s.heard[z(stage) * wide + c]));
    return sum / wide;
}
static void testForecast()
{
    for (const double fs : { 48000.0, 96000.0 })
    {
        Rig r(fs);
        const int k = fs > 48000 ? 2 : 1, bar = barLength * k;
        const auto in = [k](int c, int i) { return drums(c, i / k); };
        r.clear(), r.draw({ block(Repeat, 12, 4, 2, 2), block(Reverse, 6, 2), block(Gate, 8, 4), block(Duck, 0, 4), block(Echo, 3, 1), block(Crush, 4, 2) }), r.open();
        r.run(bar + 2000 * k, in), CHECK(settle(r)); // a bar heard, and the next one begun
        const auto guess = r.s().guess;
        r.run(bar - 4000 * k, [&](int c, int i) { return in(c, i + 2000 * k); }); // to just before its end
        auto s = r.s();
        s.guess = guess;
        std::cout << "the coming bar at " << fs << ": " << off(s, stageIn) << " in, " << off(s, stageOut) << " out\n";
        CHECK(off(s, stageIn) < 0.012 * k), CHECK(off(s, stageOut) < 0.02 * k);
    }
    { // before anything is heard: a plain beat, and every clip has a picture
        Rig r;
        r.open(), CHECK(settle(r));
        float in = 0;
        for (std::size_t c = 0; c < wide; ++c) in = std::max(in, r.s().guess[c]);
        CHECK(in > 0.5f), CHECK(r.s().now < 0), CHECK(std::abs(r.s().gain * static_cast<double>(in) - 1) < 1e-3);
        r.head.playing = false, r.run(96000, [](int, int) { return 0.0f; }), CHECK(settle(r) && r.s().guess[0] > 0.3f); // silence does not wipe it
    }
    for (const bool live : { false, true }) // what was heard stays on show once the host has stopped, or the player has, though silence follows
    {
        Rig r;
        r.head.playing = !live, r.clear(), r.open(), r.run(2 * barLength, drums), r.head.playing = false, r.run(96000, [](int, int) { return 0.0f; }), CHECK(settle(r));
        double sum = 0;
        for (std::size_t c = 0; c < wide; ++c)
            sum += std::abs(static_cast<double>(r.s().guess[c]) - [&] {
                double top = 0;
                for (int i = static_cast<int>(c) * 7200 / 14; i < static_cast<int>(c + 1) * 7200 / 14; ++i) top = std::max({ top, static_cast<double>(std::abs(drums(0, i))), static_cast<double>(std::abs(drums(1, i))) });
                return top;
            }());
        CHECK(sum / wide < 0.02);
    }
    { // a window that is closed in the middle of it all goes at once
        Rig r;
        for (int k = 0; k < 20; ++k) r.open(), r.run(2000, drums);
        const auto from = std::chrono::steady_clock::now();
        r.editor.reset(), r.probe = nullptr;
        CHECK(std::chrono::steady_clock::now() - from < std::chrono::milliseconds(500));
    }
}

// ================================ The window, with a mouse ================================
struct Mouse // presses what is there, as the site's tools/qa/mince.mjs does
{
    Rig& r;
    int clicks = 1;
    juce::Component& find(const juce::String& id) const
    {
        const std::function<juce::Component*(juce::Component&)> in = [&](juce::Component& c) -> juce::Component* {
            if (c.getComponentID() == id) return &c;
            for (auto* q : c.getChildren())
                if (auto* const f = in(*q)) return f;
            return nullptr;
        };
        auto* const c = in(*r.editor);
        if (c == nullptr) std::cerr << "no " << id << "\n", std::exit(1);
        return *c;
    }
    void reach(juce::Component& c, juce::Point<float> at) const // is it what lies under the pointer there?
    {
        const auto place = r.editor->getLocalPoint(&c, at);
        auto* const under = r.editor->getComponentAt(place);
        if (under != &c) ++failures, std::cerr << "FAIL at " << place.toString() << " lies " << (under == nullptr ? juce::String("nothing") : under->getComponentID().isEmpty() ? juce::String(typeid(*under).name()) : under->getComponentID()) << ", not " << c.getComponentID() << "\n";
    }
    static juce::MouseEvent event(juce::Component& c, juce::Point<float> at, juce::Point<float> from, int count = 1, int keys = juce::ModifierKeys::leftButtonModifier)
    {
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(keys), 1, 0, 0, 0, 0, &c, &c, now, from, now, count, at != from };
    }
    void tap(const juce::String& id) const
    {
        auto& c = find(id);
        CHECK(c.isVisible()), reach(c, c.getLocalBounds().toFloat().getCentre());
        if (auto* const b = dynamic_cast<juce::Button*>(&c)) b->onClick();
        else press(id), release(id);
        r.probe->tick();
    }
    void press(const juce::String& id) const { auto& c = find(id); reach(c, { 9, 9 }), c.mouseDown(event(c, { 9, 9 }, { 9, 9 })), r.probe->tick(); }
    void release(const juce::String& id) const { auto& c = find(id); c.mouseUp(event(c, { 9, 9 }, { 9, 9 })), r.probe->tick(); }
    void turn(const juce::String& id, float up, bool shift = false) const // in px on the screen
    {
        auto& c = find(id);
        const juce::Point<float> at { 20, 8 };
        const int keys = juce::ModifierKeys::leftButtonModifier | (shift ? juce::ModifierKeys::shiftModifier : 0);
        const float zoom = static_cast<float>(r.editor->getWidth()) / 1056;
        reach(c, at), c.mouseDown(event(c, at, at, 1, keys));
        for (int i = 1; i <= 5; ++i) c.mouseDrag(event(c, at.translated(0, -up * static_cast<float>(i) / 5 / zoom), at, 1, keys));
        c.mouseUp(event(c, at, at, 1, keys)), r.probe->tick();
    }
    static juce::Point<float> at(int l, int step, double f = 0.5) { return { static_cast<float>((step + f) * 56 + 0.6), static_cast<float>((l + 0.5) * 32) }; } // the steps begin at 117.6 px, their component at 117
    void drag(int l, int from, int to, double f = 0.5) const
    {
        auto& c = find("grid");
        const auto a = at(l, from, f), b = at(l, to, f);
        reach(c, a), c.mouseDown(event(c, a, a));
        for (int i = 1; i <= 5; ++i) c.mouseDrag(event(c, a + (b - a) * (static_cast<float>(i) / 5), a));
        c.mouseUp(event(c, b, a)), r.probe->tick();
    }
    void lift(int l, int step, float up, float aside = 0, double f = 0.5, bool shift = false) const // in px on the screen
    {
        auto& c = find("grid");
        const int keys = juce::ModifierKeys::leftButtonModifier | (shift ? juce::ModifierKeys::shiftModifier : 0);
        const float zoom = static_cast<float>(r.editor->getWidth()) / 1056;
        const auto a = at(l, step, f), by = juce::Point<float>(aside, -up) / zoom;
        reach(c, a), c.mouseDown(event(c, a, a, 1, keys));
        for (int i = 1; i <= 10; ++i) c.mouseDrag(event(c, a + by * (static_cast<float>(i) / 10), a, 1, keys));
        c.mouseUp(event(c, a + by, a, 1, keys)), r.probe->tick();
    }
    void click(int l, int step) const
    {
        auto& c = find("grid");
        reach(c, at(l, step)), c.mouseDown(event(c, at(l, step), at(l, step))), c.mouseUp(event(c, at(l, step), at(l, step))), r.probe->tick();
    }
    void hover(int l, int step) const
    {
        auto& c = find("grid");
        reach(c, at(l, step)), c.mouseMove(event(c, at(l, step), at(l, step), 0, 0)), r.probe->tick();
    }
    bool key(const juce::String& id, int code, int keys = 0) const
    {
        const juce::KeyPress k(code, keys, 0);
        for (auto* c = &find(id); c != nullptr; c = c->getParentComponent())
            if (c->keyPressed(k)) return r.probe->tick(), true;
        return false;
    }
    std::string clips(int l) const // "2+1 5+4": first step and length
    {
        std::vector<std::pair<int, int>> all;
        for (const auto& b : r.s().blocks())
            if (b.l == l) all.push_back({ b.at, b.len });
        std::sort(all.begin(), all.end());
        std::string out;
        for (const auto& [a, n] : all) out += (out.empty() ? "" : " ") + std::to_string(a) + "+" + std::to_string(n);
        return out;
    }
    std::vector<int> knob(int l, int k) const
    {
        std::vector<std::pair<int, int>> all;
        for (const auto& b : r.s().blocks())
            if (b.l == l) all.push_back({ b.at, b.v[z(k)] });
        std::sort(all.begin(), all.end());
        std::vector<int> out;
        for (const auto& q : all) out.push_back(q.second);
        return out;
    }
    void redo() const { CHECK(key("grid", 'Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier)); }
    void lane(int l, bool on) const { r.p.set(Proc::switchOf(l), on ? 1 : 0), r.probe->tick(); } // as the host does
    int count() const { return r.s().blocks().count; }
    void wait(double ms) const { testMs = testMs + ms, r.probe->tick(); }
};
struct Bench : Rig, Mouse // a window over an empty pattern, the host stopped
{
    explicit Bench(bool empty = true) : Mouse { *static_cast<Rig*>(this) }
    {
        head.playing = false, open();
        if (empty) tap("clear");
    }
    using Mouse::find;
    void play(double steps) { head.playing = true, run(juce::roundToInt(steps * 7200), drums); }
    void stop() { head.playing = false, run(9600, [](int, int) { return 0.0f; }); }
    bool sent() const { return p.patterns() == probe->state().patterns; } // what is seen is what is played
};
static void testWindow()
{
    {
        Bench t; // a click paints one step, a drag as far as it goes, either way
        t.click(Gate, 2), t.drag(Filter, 5, 8), t.drag(Filter, 14, 11);
        CHECK_IS(t.clips(Gate), "2+1"), CHECK_IS(t.clips(Filter), "5+4 11+4"), CHECK_IS(t.s().lane, static_cast<int>(Filter)), CHECK(t.sent());
        CHECK_IS(t.find("grid").getBounds().toString(), juce::String("117 60 897 416"));
    }
    {
        Bench t; // painting stops at the next clip in its lane, and other lanes are not in the way
        t.click(Repeat, 6), t.drag(Reverse, 3, 9), t.drag(Repeat, 3, 9), CHECK_IS(t.clips(Repeat), "3+3 6+1"), CHECK_IS(t.clips(Reverse), "3+7");
        Bench m; // a drag on a clip moves it, and it lands only where there is room
        m.drag(Stop, 2, 4), m.click(Stop, 9), m.drag(Stop, 3, 5), CHECK_IS(m.clips(Stop), "4+3 9+1"), m.drag(Stop, 5, 8), CHECK_IS(m.clips(Stop), "6+3 9+1");
        Bench e; // either end resizes it
        e.drag(Half, 4, 7), e.drag(Half, 7, 9, 0.9), CHECK_IS(e.clips(Half), "4+6"), e.drag(Half, 4, 6, 0.1), CHECK_IS(e.clips(Half), "6+4"), e.drag(Half, 9, 2, 0.9), CHECK_IS(e.clips(Half), "6+1");
    }
    {
        Bench t; // two quick clicks remove a clip that was there, never one just painted
        t.click(Duck, 5), t.click(Duck, 5), CHECK_IS(t.count(), 1), t.wait(450), t.click(Duck, 5), t.click(Duck, 5), CHECK_IS(t.count(), 0), t.tap("undo"), CHECK_IS(t.count(), 1), CHECK(t.sent());
        t.wait(450), t.click(Duck, 5), t.wait(400), t.click(Duck, 5), CHECK_IS(t.count(), 1); // slowly: only chosen
        CHECK(t.key("grid", juce::KeyPress::rightKey)), CHECK_IS(t.clips(Duck), "6+1"), CHECK(t.key("grid", juce::KeyPress::deleteKey)), CHECK_IS(t.count(), 0), CHECK(!t.key("grid", juce::KeyPress::spaceKey)); // the space bar is the host's
        CHECK(t.key("grid", 'Z', juce::ModifierKeys::commandModifier)), CHECK_IS(t.clips(Duck), "6+1"), CHECK(t.key("grid", 'Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier)), CHECK_IS(t.count(), 0);
    }
    {
        Bench t; // dragged up or down, a clip says another value, from the very press that paints it
        t.lift(Repeat, 0, 20), CHECK_IS(t.clips(Repeat), "0+1"), CHECK_IS(t.knob(Repeat, 0)[0], 4), CHECK(t.sent()), CHECK(!t.s().turning), t.tap("undo"), CHECK_IS(t.count(), 0);
        t.click(Repeat, 0), t.lift(Repeat, 0, -40), CHECK_IS(t.clips(Repeat), "0+2"), CHECK_IS(t.knob(Repeat, 0)[0], 2); // 1/16, and the room to repeat it
        t.lift(Repeat, 0, -20), CHECK_IS(t.clips(Repeat), "0+4"), CHECK_IS(t.knob(Repeat, 0)[0], 1), t.tap("undo"), CHECK_IS(t.clips(Repeat), "0+2");
        t.click(Repeat, 3), t.lift(Repeat, 0, -300), CHECK_IS(t.clips(Repeat), "0+3 3+1"), t.lift(Repeat, 0, 40, 0, 0.1), CHECK_IS(t.clips(Repeat), "0+3 3+1"), CHECK_IS(t.knob(Repeat, 0)[0], 3); // up to the next clip; by its end too
        auto& c = t.find("grid"); // away and back: what it was
        const auto a = Mouse::at(Repeat, 8), low = a.translated(0, 45);
        t.click(Repeat, 8), t.wait(500), c.mouseDown(Mouse::event(c, a, a)), c.mouseDrag(Mouse::event(c, low, a)), CHECK_IS(t.clips(Repeat), "0+3 3+1 8+4"), CHECK(t.s().turning);
        c.mouseDrag(Mouse::event(c, a, a)), c.mouseUp(Mouse::event(c, a, a)), CHECK_IS(t.clips(Repeat), "0+3 3+1 8+1"), CHECK(t.sent());
    }
    {
        Bench t; // in every lane, what the clip says
        const auto is = [&](int l, float up, int k, int want) { t.lift(l, 8, up), CHECK_IS(t.knob(l, k)[0], want); };
        is(Duck, 20, 0, 2), is(Echo, 20, 0, 2), is(Stop, 20, 0, 2), is(Phaser, 20, 0, 4), is(Mod, -20, 0, 3), is(Crush, 20, 0, 70), is(Verb, -20, 0, 45), is(Half, -20, 0, 3), CHECK_IS(t.clips(Half), "8+2");
        is(Filter, -40, 0, 10), CHECK_IS(t.knob(Filter, 1)[0], 68), is(Ring, 24, 0, 81), CHECK_IS(t.knob(Ring, 1)[0], 81); // both ends
        t.lift(Crush, 8, 40, 0, 0.5, true), CHECK_IS(t.knob(Crush, 0)[0], 72), t.click(Crush, 12), CHECK_IS(t.knob(Crush, 0)[1], 72);
        CHECK(t.key("grid", juce::KeyPress::upKey)), CHECK_IS(t.knob(Crush, 0)[1], 73), CHECK(t.sent());
        t.click(Gate, 4), t.lift(Gate, 4, 20, 12), CHECK_IS(t.clips(Gate), "4+1"), CHECK_IS(t.knob(Gate, 0)[0], 4), t.lift(Gate, 4, 60, 168), CHECK_IS(t.clips(Gate), "7+1"), CHECK_IS(t.knob(Gate, 0)[0], 4); // it keeps the way it set off
        t.editor->setSize(528, 376), t.lift(Crush, 8, -40), CHECK_IS(t.knob(Crush, 0)[0], 52); // px as they are seen, at any size
    }
    {
        Bench t; // the knobs turn the clip that is outlined; after a click on the name, the whole lane
        t.drag(Gate, 0, 3), t.drag(Gate, 8, 11), CHECK(t.knob(Gate, 2) == (std::vector<int> { 50, 50 })), t.turn("knob1", 60);
        const auto one = t.knob(Gate, 2);
        CHECK(one[0] == 50 && one[1] == 77), t.tap("lane4"), CHECK_IS(t.s().sel, -1), t.turn("knob1", -40);
        const auto all = t.knob(Gate, 2);
        CHECK(all[0] == all[1] && all[0] < one[1]), t.tap("undo"), CHECK(t.knob(Gate, 2) == one), t.click(Gate, 14), CHECK_IS(t.knob(Gate, 2)[2], all[0]), CHECK(t.sent());
        t.turn("knob1", 60, true), CHECK_IS(t.knob(Gate, 2)[2], all[0] + 3); // shift: ten times finer
        auto& k = t.find("knob1");
        const auto e = Mouse::event(k, { 20, 8 }, { 20, 8 }, 2);
        k.mouseDown(e), k.mouseDoubleClick(e), k.mouseUp(e), CHECK_IS(t.knob(Gate, 2)[2], 50);
        CHECK(t.key("knob1", juce::KeyPress::upKey)), CHECK_IS(t.knob(Gate, 2)[2], 51), CHECK(t.key("knob1", juce::KeyPress::endKey)), CHECK_IS(t.knob(Gate, 2)[2], 90), t.tap("undo"), CHECK_IS(t.knob(Gate, 2)[2], 51);
        t.click(Gate, 14);
        const auto reader = k.createAccessibilityHandler(); // and a screen reader
        CHECK_IS(reader->getValueInterface()->getCurrentValueAsString(), juce::String("51%")), reader->getValueInterface()->setValue(100), CHECK_IS(t.knob(Gate, 2)[2], 90);
    }
    {
        Bench t; // what a block says has no dial, every other knob has one
        for (int l = 0; l < numLanes; ++l)
        {
            t.tap("lane" + juce::String(l)), t.click(l, l);
            std::vector<int> dials;
            for (int i = 0; i < face::numDials; ++i)
            {
                const auto id = "knob" + juce::String(i);
                const int n = face::placeOf(l, i);
                CHECK_IS(t.find(id).isVisible(), n >= 0);
                if (n < 0) continue;
                const auto& knob = lanes()[z(l)].knobs[z(n)];
                CHECK_IS(t.find(id).getTitle(), juce::String(lanes()[z(l)].id) + " " + knob.label);
                CHECK(t.key(id, juce::KeyPress::homeKey)), CHECK_IS(t.knob(l, n)[0], knob.min), CHECK(t.key(id, juce::KeyPress::endKey)), CHECK_IS(t.knob(l, n)[0], knob.max);
                dials.push_back(n);
            }
            CHECK_IS(static_cast<int>(dials.size()), knobsOf[l] - 1), CHECK(std::find(dials.begin(), dials.end(), 0) == dials.end());
        }
        CHECK(t.sent());
    }
    {
        Bench t; // the pointer on a clip outlines it and says what a drag does; on an empty step it shows what a click would add
        const auto says = [&](const std::string& what) { // is it on the sheet, letter after letter?
            std::string all;
            for (const auto& w : t.probe->sheetSeen().words) all += w.c;
            return all.find(what) != std::string::npos;
        };
        auto& c = t.find("grid");
        t.drag(Gate, 2, 5), t.click(Duck, 9), t.hover(Gate, 3), CHECK(t.s().over == 0 && t.s().sel == 1 && !t.s().ghosted), CHECK(says("dragupordowntochangeit"));
        t.hover(Gate, 9), CHECK(t.s().over == -1 && t.s().ghosted && t.s().ghost.at == 9), CHECK(says("clicktoaddit"));
        t.hover(Gate, 3), c.mouseExit(Mouse::event(c, { -5, 9 }, { -5, 9 }, 0, 0)), t.probe->tick(), CHECK(t.s().over == -1 && !t.s().ghosted), CHECK(!says("click") && !says("drag"));
        t.hover(Gate, 3), t.wait(500), t.click(Gate, 3), t.click(Gate, 3), CHECK_IS(t.count(), 1), CHECK_IS(t.s().over, -1); // gone, and no other is outlined for it
        t.hover(Duck, 9), CHECK_IS(t.s().over, 0), t.p.setCurrentProgram(4), t.probe->tick(), CHECK_IS(t.s().over, -1);
    }
    {
        Bench t; // undo and redo walk every step
        const int before = presets()[0].patterns[0].empty() ? 0 : static_cast<int>(presets()[0].patterns[0].size());
        t.click(Repeat, 1), t.click(Gate, 4), t.wait(500), t.drag(Gate, 4, 6), t.tap("rate-");
        std::vector<int> seen;
        for (int i = 0; i < 5; ++i) t.tap("undo"), seen.push_back(t.count());
        CHECK(seen == (std::vector<int> { 2, 2, 1, 0, before })), CHECK(!t.s().canUndo && t.p.forward.size() == 5);
        for (int i = 0; i < 5; ++i) t.redo();
        CHECK_IS(t.count(), 2), CHECK_IS(t.clips(Gate), "6+1"), CHECK_IS(t.s().rate, 0), CHECK_IS(t.p.value(Proc::Rate), 0), CHECK(t.sent());
        t.editor.reset(), t.open(), CHECK_IS(t.clips(Gate), "6+1"), t.tap("undo"), CHECK_IS(t.s().rate, 1); // closing the window forgets nothing
        for (int i = 0; i < 90; ++i) t.tap(i % 2 == 0 ? "rate-" : "rate+");
        CHECK_IS(t.p.back.size(), std::size_t { 64 });
    }
    {
        Bench t; // a held lane plays at once and in time, and stops when let go
        t.press("lane0"), CHECK_IS(t.s().holds, 0u), t.release("lane0"); // nothing plays: it only opens
        t.play(3.4), t.press("lane0"), t.play(1), CHECK(t.s().since[0] >= 3 && t.s().since[0] <= 4), CHECK_IS(t.s().holds, 1u), t.play(3), t.release("lane0"), t.play(0.5);
        CHECK_IS(t.s().holds, 0u), CHECK_IS(t.count(), 0), t.press("lane2"), t.play(1), t.stop(), CHECK_IS(t.s().holds, 0u); // and when the host stops
        t.play(1), t.press("lane5"), t.play(1), t.editor.reset(), t.probe = nullptr, CHECK_IS(t.p.holds[5].load(), std::uint64_t { 0 }); // or the window goes
    }
    {
        Bench t; // the dot beside a name switches its lane, for the host too, and undo takes it back
        for (const int l : { static_cast<int>(Gate), static_cast<int>(Ring), static_cast<int>(Verb) })
        {
            const auto dot = "on" + juce::String(l);
            t.tap(dot), CHECK_IS(t.s().on, script::everyLane & ~(1u << l)), CHECK_IS(t.p.value(Proc::switchOf(l)), 0), CHECK_IS(t.p.lanesOn(), t.s().on);
            t.tap(dot), CHECK_IS(t.s().on, script::everyLane), t.tap("undo"), CHECK_IS(t.s().on, script::everyLane & ~(1u << l)), t.tap("undo"), CHECK_IS(t.p.lanesOn(), script::everyLane);
        }
    }
    {
        Bench t; // a lane that the host switches off leaves the sound alone
        t.drag(Gate, 0, 15), CHECK(settle(t));
        const auto differs = [&] {
            float d = 0;
            for (std::size_t c = 0; c < wide; ++c) d = std::max(d, std::abs(t.s().guess[c] - t.s().guess[stageOut * wide + c]));
            return d;
        };
        CHECK(differs() > 0.05f), t.lane(Gate, false), CHECK(settle(t)), CHECK_IS(differs(), 0.0f);
    }
    {
        Bench t(false); // patterns: at once when it does not play, at the next bar while it does; an empty one starts as a copy
        const int a = t.count();
        t.tap("pattern+"), CHECK_IS(t.s().playing, 1), CHECK(t.count() != a), t.tap("pattern-"), CHECK_IS(t.s().playing, 0), t.play(5);
        for (int i = 0; i < 3; ++i) t.tap("pattern+"), CHECK_IS(t.s().playing, 0), CHECK_IS(t.s().queued, i + 1); // further with every press, before any of it is heard
        t.play(10), CHECK_IS(t.s().playing, 0), t.play(1.5), CHECK_IS(t.s().playing, 3), CHECK_IS(t.s().queued, -1), CHECK_IS(t.count(), a), CHECK(t.sent());
        t.tap("pattern-"), CHECK_IS(t.s().queued, 2), t.tap("pattern+"), CHECK_IS(t.s().queued, -1), t.tap("pattern-"), t.tap("pattern-"), t.stop(), CHECK_IS(t.s().playing, 1), CHECK_IS(t.s().queued, -1); // changed its mind; stopped while one waits
        t.tap("pattern-"), t.tap("pattern-"), CHECK_IS(t.s().playing, 7), t.tap("pattern+"), t.tap("pattern+"), CHECK_IS(t.s().playing, 1); // round the end and back
        t.play(3), CHECK_IS(t.s().playing, 1), t.tap("next"), CHECK_IS(t.s().playing, 0), t.play(0.1), CHECK_IS(t.s().playing, 0), CHECK_IS(t.s().queued, -1); // a preset: at once
    }
    {
        Bench t(false); // the engine goes over within a buffer that has not been heard yet: the picture waits for the bar line
        t.play(3), t.tap("pattern+"), t.play(12.8), CHECK_IS(t.s().playing, 0);
        juce::AudioBuffer<float> b(2, 4800);
        juce::MidiBuffer m;
        b.clear(), t.p.processBlock(b, m), t.head.ppq += 4800 / 28800.0, t.probe->tick(), CHECK_IS(t.p.frames.front().pattern, 1), CHECK_IS(t.s().playing, 0), t.wait(100), CHECK_IS(t.s().playing, 1);
    }
    {
        Bench t; // roll makes a new pattern, leaves lanes that are off, and can be undone
        t.click(Gate, 1), t.lane(Gate, false);
        std::vector<std::string> seen;
        for (int i = 0; i < 6; ++i)
        {
            t.tap("roll"), CHECK_IS(t.clips(Gate), "1+1"), CHECK(t.count() >= 5);
            if (const auto w = write(t.s().blocks()); std::find(seen.begin(), seen.end(), w) == seen.end()) seen.push_back(w);
        }
        CHECK(seen.size() > 3);
        for (int i = 0; i < 6; ++i) t.tap("undo");
        CHECK_IS(t.count(), 1);
    }
    {
        Bench t(false); // presets, steps, swing and mix
        t.tap("next"), CHECK_IS(t.s().preset, std::string(presets()[1].name)), CHECK_IS(t.p.getCurrentProgram(), 1), t.tap("prev"), t.tap("prev"), CHECK_IS(t.p.getCurrentProgram(), programs - 1);
        t.tap("preset"), CHECK(t.find("presetMenu").isVisible()), t.press("presetMenu"), CHECK(!t.find("presetMenu").isVisible()); // a click beside it closes it
        t.tap("preset"), CHECK(t.find("presetMenu").isVisible());
        int there = 0;
        while (presets()[z(there)].name != std::string("warped record")) ++there;
        t.tap("preset" + juce::String(there)), CHECK_IS(t.s().preset, "warped record"), CHECK(!t.find("presetMenu").isVisible());
        CHECK(t.s().patterns == bankOf(presets()[z(there)]) && t.sent());
        t.tap("rate-"), CHECK_IS(t.s().rate, 0), t.tap("rate-"), CHECK_IS(t.p.value(Proc::Rate), 0), t.turn("swing", 60), CHECK_IS(t.s().swing, 58), t.turn("mix", -80), CHECK_IS(t.p.value(Proc::Mix), 60), t.tap("undo"), CHECK_IS(t.s().mix, 100), CHECK_IS(t.p.value(Proc::Mix), 100), CHECK_IS(t.s().swing, 58);
        t.play(3), t.tap("next"), t.play(0.1), CHECK_IS(t.s().playing, 0), t.play(20), CHECK_IS(t.s().playing, 0), CHECK_IS(t.s().queued, -1); // while it plays: at once, and it stays
    }
    { // a dial that is a parameter: one gesture from press to release, however far it went, and one step of undo
        struct Count final : juce::AudioProcessorParameter::Listener
        {
            int begun = 0, ended = 0, moved = 0;
            void parameterValueChanged(int, float) override { ++moved; }
            void parameterGestureChanged(int, bool on) override { ++(on ? begun : ended); }
        } mix, swing;
        Bench t;
        const auto steps = t.p.back.size();
        t.p.apvts.getParameter("mix")->addListener(&mix), t.p.apvts.getParameter("swing")->addListener(&swing);
        t.turn("mix", -100), CHECK(mix.begun == 1 && mix.ended == 1 && mix.moved == 5), CHECK_IS(t.p.back.size(), steps + 1);
        t.turn("mix", 0), CHECK_IS(mix.begun, 1), CHECK_IS(t.p.back.size(), steps + 1); // a press that turns nothing is nothing
        t.key("swing", juce::KeyPress::upKey), CHECK(swing.begun == 1 && swing.ended == 1 && t.s().swing == 51), CHECK_IS(swing.moved, 1);
        t.p.apvts.getParameter("mix")->removeListener(&mix), t.p.apvts.getParameter("swing")->removeListener(&swing);
    }
    { // what the host moves is seen: parameters, a program, a project
        Bench t;
        t.p.set(Proc::Mix, 30), t.p.set(Proc::Rate, 2), t.p.set(Proc::switchOf(Verb), 0), t.p.set(Proc::PatternParam, 2), t.probe->tick();
        CHECK(t.s().mix == 30 && t.s().rate == 2 && t.s().on == (script::everyLane & ~(1u << Verb)) && t.s().playing == 2);
        t.p.setCurrentProgram(7), t.probe->tick(), CHECK(t.s().patterns == bankOf(presets()[7]) && t.s().preset == presets()[7].name && t.s().playing == 0 && t.s().sel == -1);
        Proc other;
        other.setCurrentProgram(11), other.set(Proc::PatternParam, 1);
        const auto m = stateOf(other);
        auto& c = t.find("grid");
        c.mouseDown(Mouse::event(c, Mouse::at(Verb, 15), Mouse::at(Verb, 15))); // with a finger down
        t.p.setStateInformation(m.getData(), static_cast<int>(m.getSize())), t.probe->tick(), c.mouseDrag(Mouse::event(c, Mouse::at(Verb, 9), Mouse::at(Verb, 15))), c.mouseUp(Mouse::event(c, Mouse::at(Verb, 9), Mouse::at(Verb, 15)));
        CHECK(t.s().patterns == other.patterns() && t.s().playing == 1 && t.sent());
    }
    { // everything there is to press can be pressed, over all of it
        Bench t;
        for (const char* id : { "prev", "preset", "next", "pattern-", "pattern+", "rate-", "rate+", "roll", "clear", "undo", "mix", "swing", "grid", "knob0", "knob1", "knob2", "knob3", "lane0", "lane4", "lane12", "on0", "on8", "on12" })
        {
            auto& c = t.find(id);
            for (const int x : { 0, c.getWidth() / 2, c.getWidth() - 1 })
                for (const int y : { 0, c.getHeight() / 2, c.getHeight() - 1 }) t.reach(c, juce::Point<int>(x, y).toFloat());
        }
    }
    { // the playhead: where the sound is, and gone when nothing moves
        Bench t;
        t.play(4), t.run(1, drums), CHECK(std::abs(t.s().now * 16 - 4) < 0.2);
        testMs = testMs + 75, t.probe->tick(), CHECK(std::abs(t.s().now * 16 - 4.5) < 0.2); // between buffers it moves on
        testMs = testMs + 1000, t.probe->tick(), CHECK(t.s().now < 0);                     // no more buffers
        t.head.playing = false, t.run(120000, drums), CHECK(t.s().now >= 0);                // stopped, but someone plays into it
        t.run(96000, [](int, int) { return 0.0f; }), CHECK(t.s().now < 0);
    }
    { // only what changed is painted again, and it comes out as if all of it had been
        Bench t(false);
        juce::Random random(11);
        for (const float scale : { 1.0f, 2.0f })
            for (int k = 0; k < 25; ++k)
            {
                const auto shot = [&](float at) { return t.editor->createComponentSnapshot(t.editor->getLocalBounds(), true, at); };
                const int l = random.nextInt(numLanes), step = random.nextInt(16);
                switch (k % 8)
                {
                    case 0: t.hover(l, step); break;
                    case 1: t.drag(l, step, random.nextInt(16)); break;
                    case 2: t.turn("knob" + juce::String(random.nextInt(3)), 50); break;
                    case 3: t.tap(k % 3 == 0 ? "next" : "roll"); break;
                    case 4: t.turn("mix", k % 2 == 0 ? -40.0f : 40.0f); break;
                    case 5: t.play(0.4 + random.nextInt(6)); break;
                    case 6: t.tap("pattern+"); break;
                    default: t.tap("rate-"), t.tap("lane" + juce::String(l));
                }
                const auto some = shot(scale);
                shot(1.5f); // another size: all of it
                const auto all = shot(scale);
                int off = 0;
                for (int y = 0; y < some.getHeight(); ++y)
                    for (int x = 0; x < some.getWidth(); ++x) off += some.getPixelAt(x, y) != all.getPixelAt(x, y) ? 1 : 0;
                CHECK_IS(off, 0);
            }
    }
    { // sizes: the window comes back as it was left, in its own shape
        Bench t;
        t.editor->setSize(1320, 940), CHECK_IS(t.p.editorWidth.load(), 1320), t.editor.reset(), t.open(), CHECK_IS(t.editor->getWidth(), 1320), CHECK_IS(t.editor->getHeight(), 940);
        for (const int w : { 660, 1056, 2112 })
        {
            t.editor->setSize(w, juce::roundToInt(w * 752.0 / 1056)), t.click(Gate, 3), CHECK(t.count() > 0), t.wait(500), t.click(Gate, 3), t.click(Gate, 3), CHECK_IS(t.count(), 0);
            const auto shot = t.editor->createComponentSnapshot(t.editor->getLocalBounds());
            CHECK_IS(shot.getPixelAt(1, 1).toString(), juce::String("ff0d0d0d"));
        }
    }
}
// As in a host: the sound on its own thread, somebody at the window, and a host that saves and restores from a third.
// (What goes wrong here is mostly for the thread checker to see: -fsanitize=thread.)
static void testThreads()
{
    Bench t(false);
    std::atomic<bool> stop { false }, sound { true };
    std::atomic<int> blocks { 0 };
    t.head.playing = true;
    const auto was = stateOf(t.p);
    std::thread audio([&] {
        juce::Random random(4);
        int at = 0;
        for (; !stop; ++blocks)
        {
            juce::AudioBuffer<float> b(2, 64 + random.nextInt(900));
            juce::MidiBuffer m;
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < b.getNumSamples(); ++i) b.setSample(c, i, drums(c, at + i));
            if (blocks % 97 == 0) t.head.playing = !t.head.playing;
            onAudioThread = true, t.p.processBlock(b, m), onAudioThread = false;
            at += b.getNumSamples(), testMs = testMs + b.getNumSamples() / 48.0;
            if (t.head.playing) t.head.ppq += b.getNumSamples() / 28800.0;
            for (int i = 0; i < b.getNumSamples(); ++i) sound = sound && std::isfinite(b.getSample(0, i));
        }
    });
    std::thread host([&] {
        for (int k = 0; !stop; ++k)
        {
            const auto m = stateOf(t.p);
            if (k % 40 == 39) t.p.setStateInformation(was.getData(), static_cast<int>(was.getSize()));
            if (k % 60 == 59) t.p.reset();
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
            if (m.getSize() < 100) sound = false;
        }
    });
    audioAllocations = 0;
    juce::Random random(6);
    const juce::StringArray words { "next", "prev", "pattern+", "pattern-", "roll", "clear", "undo", "rate+", "rate-" };
    for (const auto from = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - from < std::chrono::milliseconds(2500);)
    {
        const int what = random.nextInt(8), l = random.nextInt(numLanes);
        if (what == 0) random.nextBool() ? t.redo() : t.lane(l, random.nextInt(3) != 0);
        else if (what < 3) t.tap(words[random.nextInt(words.size())]);
        else if (what == 3) t.press("lane" + juce::String(l)), std::this_thread::sleep_for(std::chrono::milliseconds(random.nextInt(20))), t.probe->tick(), t.release("lane" + juce::String(l));
        else if (what == 4) t.turn("mix", static_cast<float>(random.nextInt(200) - 100));
        else if (what == 5) t.turn("knob0", static_cast<float>(random.nextInt(200) - 100));
        else t.drag(l, random.nextInt(16), random.nextInt(16));
        if (random.nextInt(60) == 0) t.editor.reset(), t.open();
        std::this_thread::sleep_for(std::chrono::milliseconds(random.nextInt(4)));
    }
    stop = true, audio.join(), host.join();
    CHECK(sound), CHECK(blocks > 50);
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    CHECK_IS(audioAllocations.load(), 0);
#endif
    t.sizes = { 256 }, t.head.playing = false, t.run(48000, [](int, int) { return 0.0f; });
    CHECK(t.sent()), CHECK_IS(t.s().mix, t.p.value(Proc::Mix)), CHECK_IS(t.s().on, t.p.lanesOn()), CHECK_IS(t.s().playing, t.p.value(Proc::PatternParam)); // and what is seen is what is so
}
static void testSpeed() // what the window asks of the message thread while it plays, at twice the pixels
{
    Rig r;
    r.sizes = { 800 }, r.open(), r.run(barLength, drums);
    juce::Image screen(juce::Image::ARGB, 2112, 1504, true, juce::SoftwareImageType());
    std::vector<double> ms;
    for (int k = 0; k < 150; ++k)
    {
        r.run(800, drums);
        const auto from = std::chrono::steady_clock::now();
        r.probe->tick();
        juce::Graphics g(screen);
        g.addTransform(juce::AffineTransform::scale(2)), r.editor->paintEntireComponent(g, false);
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    }
    std::sort(ms.begin(), ms.end());
    std::cout << "a frame of the whole window: " << ms[75] << " ms, " << ms[148] << " at worst\n";
}
static void shots(const juce::File& dir, float scale)
{
    dir.createDirectory();
    const auto save = [&](Rig& r, const juce::String& name) {
        CHECK(settle(r)), r.probe->tick();
        const auto file = dir.getChildFile(name + ".png");
        file.deleteFile();
        juce::FileOutputStream out(file);
        juce::PNGImageFormat().writeImageToStream(r.editor->createComponentSnapshot(r.editor->getLocalBounds(), true, scale), out);
    };
    Rig r;
    r.head.playing = false, r.open(), save(r, "stopped");
    Mouse m { r };
    m.tap("preset"), save(r, "menu"), m.press("presetMenu");
    r.head.playing = true, r.run(barLength + 60000, drums), m.press("lane1"), r.run(16000, drums), save(r, "playing");
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::StringArray args(argv + 1, argc - 1);
    if (args[0] == "--shots") return shots(juce::File::getCurrentWorkingDirectory().getChildFile(args[1]), args.size() > 2 ? args[2].getFloatValue() : 2.0f), failures != 0 ? 1 : 0;
    const std::pair<const char*, void (*)()> parts[] { { "engine", testEngine }, { "face", testFace }, { "plugin", testPlugin }, { "state", testState }, { "forecast", testForecast }, { "window", testWindow }, { "threads", testThreads }, { "speed", testSpeed } };
    for (const auto& [name, test] : parts)
    {
        if (!args.isEmpty() && !args.contains(name)) continue;
        const auto from = std::chrono::steady_clock::now();
        const int before = failures;
        test();
        std::cout << (failures == before ? "ok   " : "FAIL ") << name << ", " << juce::String(std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(), 1) << " s\n";
    }
    std::cout << (failures == 0 ? "all pass" : juce::String(failures) + " failed") << std::endl;
    return failures == 0 ? 0 : 1;
}
