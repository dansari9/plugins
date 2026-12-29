// snap's family editor (140 x 44 cells at 8 x 16 = 1120 x 704 design px, scaled 75-200 % fixed aspect):
// bare row-1 header (Inter Medium lowercase "snap", fixed-width < preset > with grouped PresetMenu, "more", daveydidit;
// no divider line under the header, no level meter or dB readout), calm full-stage Drum Resonance Field visualizer
// (rows 3..30), and one symmetric row of 7 big family halftone dials (Magnitude + six modules in chain order, each with
// on/off and 1-click detail trigger). Module detail controls, master strip, chain drag-reorder, locks, snapshots and
// session utilities open cleanly inside the stage in one click with zero sliders anywhere.
#include "../PluginProcessor.h"
#include "../dsp/modules/DriveConstants.h"
#include "../dsp/modules/Press.h"
#include "../dsp/modules/ShiftConstants.h"
#include "GridSheet.h"
#include "Layout.h"
#include "PresetBrowser.h"
#include "PresetMenu.h"
#include "Visualizers.h"
#include "Widgets.h"
#include "../../../../shared/HummingbirdLogo.h"

using namespace juce;

namespace snap::ui
{
namespace
{
using namespace colours;
using namespace layout;

constexpr int W = layout::width, H = layout::height;
constexpr int COLS = layout::cols, ROWS = layout::rows;
constexpr int CW = layout::cellW, CH = layout::cellH;

Rectangle<int> cells(int x, int y, int w, int h) { return { x * CW, y * CH, w * CW, h * CH }; }
String aboutText() { return u("snap " JucePlugin_VersionString " \xc2\xb7 drum multi-fx \xc2\xb7 daveydidit"); }
String targetText(float v) { return std::abs(v) < 0.005f ? String("both") : (v < 0 ? "trans " : "sust ") + String(roundToInt(std::abs(v) * 100)) + "%"; }

const StringArray pressNames { "punch", "glue", "slam", "warm", "smooth", "multi" };
const StringArray driveNames { "desk", "cassette", "tape", "tube", "bits", "ring" };
const StringArray pushNames { "1x", "2x", "4x" };
const StringArray lcNames { "gentle", "steep" };
const StringArray hcNames { "soft", "steep" };
const StringArray shapeNames { "tilt", "bump", "mid", "focus" };

enum class View { none = -1, subHiss = 0, shift = 1, space = 2, press = 3, drive = 4, push = 5, master = 6 };

struct DetailDial
{
    Control* control = nullptr;
    const char* id = nullptr;
    String label;
    int xc = 0, row = 0;
    bool centred = false;
    Colour ink {};
    std::function<String()> customValue;
};

struct DetailStepper
{
    const char* id = nullptr;
    String label; // optional prefix label left of < ... >
    int labelCol = -1;
    int x = 0, y = 0, w = 24;
    Key *prev = nullptr, *next = nullptr;
    const StringArray* names = nullptr; // nullptr -> use spec choice text
};

struct DetailToggle
{
    const char* id = nullptr;
    String label;
    int x = 0, y = 0;
    Key* key = nullptr;
    Colour onInk {};
};

// Draggable chain chip inside the Master / More drawer for reordering the 4 middle modules.
struct ChainChip : Component
{
    Module module = Module::shift;
    std::function<void(float)> onDrag;
    std::function<void()> onDrop;
    std::function<void(int)> onNudge;
    std::function<void()> onActivity;

    explicit ChainChip(Module m) : module(m)
    {
        setTitle("reorder " + String(modules[(size_t) m].name.data()));
        setComponentID("chain:" + String((int) m));
        setWantsKeyboardFocus(true);
        setMouseCursor(MouseCursor::DraggingHandCursor);
    }
    void mouseEnter(const MouseEvent&) override { if (onActivity) onActivity(); }
    void mouseExit(const MouseEvent&) override { if (onActivity) onActivity(); }
    void focusGained(FocusChangeType) override { if (onActivity) onActivity(); }
    void focusLost(FocusChangeType) override { if (onActivity) onActivity(); }
    void mouseDrag(const MouseEvent& e) override { if (onDrag) onDrag((float) e.getDistanceFromDragStartX()); }
    void mouseUp(const MouseEvent&) override { if (onDrop) onDrop(); }
    bool keyPressed(const KeyPress& k) override
    {
        if (k.getKeyCode() == KeyPress::leftKey && onNudge) return onNudge(-1), true;
        if (k.getKeyCode() == KeyPress::rightKey && onNudge) return onNudge(1), true;
        return false;
    }
};

struct Editor : AudioProcessorEditor, Timer
{
    SnapProcessor& proc;
    PresetStore store;
    GridSheet sheet { COLS, ROWS, { 0, 0, W, H } };
    maxout::HummingbirdLogo hummingbird;
    Component layer; // 1120 x 704 logical coordinates, holds transparent hit widgets & overlays
    UnifiedVisualizer unifiedViz;
    std::array<std::unique_ptr<Visualizer>, 6> moduleVizs;
    PresetBrowser browser;
    PresetMenu presetMenu;
    StringArray listed;

    OwnedArray<Component> owned;
    std::vector<Component*> viewParts[8]; // 0..5 module details, 6 master, 7 sub/hiss tab-0 / tab-1 handled via subTabParts
    std::array<std::vector<Component*>, 2> subTabParts;
    std::vector<DetailDial> detailDials[7];       // 0..5 module details, 6 master
    std::array<std::vector<DetailDial>, 2> subTabDials;
    std::vector<DetailStepper> detailSteppers[7]; // 0..5 module details, 6 master
    std::vector<DetailToggle> detailToggles[7];   // 0..5 module details, 6 master

    // Header widgets
    Key *titleKey = nullptr, *prevKey = nullptr, *nameKey = nullptr, *nextKey = nullptr, *moreKey = nullptr;

    // Shared detail top bar widgets
    std::array<Key*, 7> tabKeys {}; // 6 modules + master
    Key *detailLockKey = nullptr, *detailCloseKey = nullptr;
    std::array<Key*, 2> subLayerKeys {}; // sub / hiss tabs inside sub/hiss detail

    // Bottom main deck widgets (always visible & live)
    Control* magControl = nullptr;
    std::array<Control*, 6> amtControls {};
    std::array<Key*, 6> powerKeys {};
    std::array<Key*, 6> nameKeys {};

    // Master drawer session & reorder widgets
    std::array<ChainChip*, 4> chainChips {};
    std::array<Key*, 7> masterLockKeys {};
    std::array<Key*, 2> snapKeys {};
    Key *randomKey = nullptr, *matchKey = nullptr, *saveKey = nullptr, *undoKey = nullptr, *redoKey = nullptr, *browseKey = nullptr;
    Key *lowLatKey = nullptr, *osKey = nullptr, *bypassKey = nullptr;
    Key *scalePrevKey = nullptr, *scaleNextKey = nullptr;

    View openView = View::none;
    int subTab = 0;       // 0 = sub, 1 = hiss
    int snapshot = 0;
    int draggingChip = -1;
    std::array<int, 6> shownOrder { 0, 1, 2, 3, 4, 5 }; // module -> slot (0..5)
    unsigned lastBlocks = ~0u;
    bool sheetDirty = true;
    std::vector<float> drawnParams;
    String drawnState;
    std::unique_ptr<AlertWindow> saveDialog;

    static constexpr int browseId = 1 << 20;
    static constexpr int scaleSteps[5] { 75, 100, 125, 150, 200 };

    explicit Editor(SnapProcessor& p)
        : AudioProcessorEditor(p),
          proc(p),
          unifiedViz(p),
          browser(p, store, [this](const Preset& preset) { load(preset); })
    {
        setOpaque(true);
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        setTitle("snap");

        addAndMakeVisible(layer);
        layer.setBounds(0, 0, W, H);
        layer.setInterceptsMouseClicks(false, true);

        for (int m = 0; m < 6; ++m)
        {
            moduleVizs[(size_t) m] = std::make_unique<Visualizer>(proc, (Module) m);
            moduleVizs[(size_t) m]->setTitle("viz:" + String(modules[(size_t) m].name.data()));
            moduleVizs[(size_t) m]->setBounds(0, 0, 217, 104);
            layer.addChildComponent(*moduleVizs[(size_t) m]); // off-screen child for focused rendering & test inspection
        }

        shownOrder = slotsFromProc();
        buildHeader();
        buildDeck();
        buildDetailChrome();
        buildSubHissDetail();
        buildShiftDetail();
        buildSpaceDetail();
        buildPressDetail();
        buildDriveDetail();
        buildPushDetail();
        buildMasterDetail();

        // PresetBrowser scales neatly into the stage area when opened via "browse"
        layer.addChildComponent(browser);
        browser.setBounds(0, 0, 1392, 442);
        browser.setTransform(AffineTransform::scale((float) (stageCols * CW) / 1392.0f, (float) (stageRows * CH) / 442.0f)
                                 .translated((float) (stageCol * CW), (float) (stageTopRow * CH)));
        browser.onClose = [this] { browser.setVisible(false), markDirty(); };

        // Family PresetMenu overlay
        layer.addChildComponent(presetMenu);
        presetMenu.cw = (float) CW;
        presetMenu.ch = (float) CH;
        presetMenu.drop = 0.5f;
        presetMenu.font = [](float size, bool bold) { return mono(size, bold); };
        presetMenu.onChoose = [this](int id) {
            if (id == browseId)
                toggleBrowser();
            else if (const auto* preset = store.find(listed[id]))
                load(*preset);
            markDirty();
        };

        placeDeck();
        placeChainChips();
        syncViewVisibility();
        refreshSheet();

        const double scale = jlimit(0.75, 2.0, (double) proc.stateProperty("ui_scale", 1.0));
        setResizable(true, true);
        setResizeLimits(W * 3 / 4, H * 3 / 4, W * 2, H * 2);
        getConstrainer()->setFixedAspectRatio((double) W / (double) H);
        setSize(roundToInt(W * scale), roundToInt(H * scale));
        startTimerHz(30);
    }

    ~Editor() override { stopTimer(); }

    // ---- helpers -------------------------------------------------------------------------------------------
    float raw(const char* id) const { return proc.apvts.getRawParameterValue(id)->load(std::memory_order_relaxed); }
    bool on(const char* id) const { return raw(id) > 0.5f; }
    String show(const char* id) const { return format(spec(id), raw(id)); }
    float defaultOf(const char* id) const { return spec(id).def; }
    static bool resetting(const ModifierKeys& m) { return m.isAltDown() || m.isCommandDown(); }
    void markDirty() { sheetDirty = true; }

    void setParam(const char* id, float hostValue)
    {
        auto* q = proc.apvts.getParameter(id);
        proc.beginUndoStep();
        q->beginChangeGesture(), q->setValueNotifyingHost(q->convertTo0to1(hostValue)), q->endChangeGesture();
        markDirty();
    }

    void stepChoice(const char* id, int d, bool wrap)
    {
        const auto& s = spec(id);
        const int n = roundToInt(s.hi - s.lo) + 1;
        const int now = roundToInt(raw(id) - s.lo);
        const int next = wrap ? ((now + d) % n + n) % n : jlimit(0, n - 1, now + d);
        if (next != now)
            setParam(id, s.lo + (float) next);
    }

    bool hot(const Component* c) const
    {
        if (c == nullptr || !c->isVisible())
            return false;
        if (auto* ctrl = dynamic_cast<const Control*>(c))
            return ctrl->isMouseOver() || ctrl->isDragging() || ctrl->hasKeyboardFocus(true);
        return c->isMouseOver() || c->hasKeyboardFocus(true);
    }

    template <typename T>
    T& addWidget(T* c, int viewIdx = -1, int subLayer = -1)
    {
        owned.add(c);
        layer.addAndMakeVisible(c);
        if (viewIdx >= 0 && viewIdx < 7)
            viewParts[viewIdx].push_back(c);
        if (subLayer == 0 || subLayer == 1)
            subTabParts[(size_t) subLayer].push_back(c);
        return *c;
    }

    Key& addKey(const String& title, Rectangle<int> r, std::function<void(const ModifierKeys&)> click, Key::Role role = Key::Role::button,
                int viewIdx = -1, int subLayer = -1)
    {
        auto& k = addWidget(new Key(title, role), viewIdx, subLayer);
        k.setBounds(r);
        k.onClick = [this, fn = std::move(click)](const ModifierKeys& m) {
            fn(m);
            markDirty();
            refreshSheet();
        };
        k.onActivity = [this] { markDirty(), refreshSheet(); };
        return k;
    }

    Control& addDialControl(const char* id, Rectangle<int> r, bool centredValue, Colour ink, Control::Kind kind = Control::Kind::dial,
                            const char* secondId = nullptr, int viewIdx = -1, int subLayer = -1)
    {
        auto& c = addWidget(new Control(proc, kind, id, secondId), viewIdx, subLayer);
        c.transparentPaint = true;
        c.centred = centredValue;
        c.arcInk = ink;
        c.setBounds(r);
        c.onActivity = [this] { markDirty(), refreshSheet(); };
        return c;
    }

    void addDetailDial(int viewIdx, const char* id, const char* label, int xc, int row, bool centredValue, Colour ink,
                       int subLayer = -1, std::function<String()> customVal = nullptr)
    {
        auto& ctrl = addDialControl(id, cells(xc - 6, row, 12, 6), centredValue, ink, Control::Kind::dial, nullptr, viewIdx, subLayer);
        ctrl.label = label;
        DetailDial d { &ctrl, id, label, xc, row, centredValue, ink, std::move(customVal) };
        if (subLayer == 0 || subLayer == 1)
            subTabDials[(size_t) subLayer].push_back(std::move(d));
        else
            detailDials[viewIdx].push_back(std::move(d));
    }

    void addDetailStepper(int viewIdx, const char* id, const String& what, int x, int y, int w, const StringArray* names = nullptr,
                          const String& prefixLabel = {}, int labelCol = -1, int subLayer = -1)
    {
        auto& prev = addKey("previous " + what, cells(x, y, 3, 1), [this, id](const ModifierKeys&) { stepChoice(id, -1, true); },
                            Key::Role::button, viewIdx, subLayer);
        auto& next = addKey("next " + what, cells(x + w - 3, y, 3, 1), [this, id](const ModifierKeys&) { stepChoice(id, 1, true); },
                            Key::Role::button, viewIdx, subLayer);
        prev.setComponentID(String(id) + ":-1");
        next.setComponentID(String(id) + ":+1");
        prev.onStep = [this, id](int s) { stepChoice(id, s, true), refreshSheet(); };
        next.onStep = [this, id](int s) { stepChoice(id, s, true), refreshSheet(); };
        detailSteppers[viewIdx].push_back({ id, prefixLabel, labelCol, x, y, w, &prev, &next, names });
    }

    void addDetailToggle(int viewIdx, const char* id, const char* label, int x, int y, Colour ink, int subLayer = -1)
    {
        const int w = 2 + (int) std::strlen(label) + 1;
        auto& k = addKey(String(label), cells(x, y, w, 1),
                         [this, id](const ModifierKeys& m) { setParam(id, resetting(m) ? defaultOf(id) : on(id) ? 0.0f : 1.0f); },
                         Key::Role::toggle, viewIdx, subLayer);
        k.setComponentID(id);
        k.on = [this, id] { return on(id); };
        detailToggles[viewIdx].push_back({ id, label, x, y, &k, ink });
    }

    // ---- presets -------------------------------------------------------------------------------------------
    String currentKey() const { return proc.stateProperty("preset").toString(); }
    String presetName() const
    {
        const auto* p = store.find(currentKey());
        return p != nullptr ? p->name : String("init");
    }
    void load(const Preset& preset)
    {
        if (PresetStore::load(proc, preset))
            proc.setStateProperty("preset", preset.key(), true);
        markDirty();
    }
    void stepPreset(int direction)
    {
        const auto& all = store.presets();
        if (all.empty())
            return;
        const auto at = std::find_if(all.begin(), all.end(), [&](auto& p) { return p.key() == currentKey(); });
        const int i = at == all.end() ? (direction > 0 ? -1 : 0) : (int) (at - all.begin());
        load(all[(size_t) ((i + direction + (int) all.size()) % (int) all.size())]);
    }
    void randomPreset()
    {
        auto list = store.list({});
        std::erase_if(list, [&](auto* p) { return p->key() == currentKey(); });
        if (!list.empty())
            load(*list[(size_t) Random::getSystemRandom().nextInt((int) list.size())]);
    }
    void savePreset()
    {
        saveDialog = std::make_unique<AlertWindow>("save preset", "name", MessageBoxIconType::NoIcon, this);
        const auto* current = store.find(currentKey());
        saveDialog->addTextEditor("name", current != nullptr && !current->factory ? current->name : String());
        saveDialog->addButton("save", 1, KeyPress(KeyPress::returnKey));
        saveDialog->addButton("cancel", 0, KeyPress(KeyPress::escapeKey));
        saveDialog->enterModalState(true, ModalCallbackFunction::create([self = SafePointer<Editor>(this), tags = current ? current->tags : StringArray()](int r) {
                                        if (!self || !self->saveDialog)
                                            return;
                                        const auto name = self->saveDialog->getTextEditorContents("name").trim().removeCharacters("/\\:*?\"<>|");
                                        if (r == 1 && name.isNotEmpty())
                                            if (const auto* saved = self->store.save(self->proc, name, tags))
                                                self->proc.setStateProperty("preset", saved->key(), false), self->markDirty();
                                        MessageManager::callAsync([self] {
                                            if (self)
                                                self->saveDialog.reset();
                                        });
                                    }),
                                    false);
    }
    void about() { AlertWindow::showMessageBoxAsync(MessageBoxIconType::NoIcon, "snap", aboutText(), {}, this); }

    void showPresets()
    {
        if (presetMenu.isVisible())
            return presetMenu.close();
        std::vector<PresetMenu::Group> groups;
        listed.clear();
        int current = -1;
        const auto add = [&](const Preset& p) {
            if (p.key() == currentKey())
                current = listed.size();
            groups.back().items.push_back({ p.name, listed.size() });
            listed.add(p.key());
        };
        for (const auto& g : presetGroups())
        {
            groups.push_back({ g.name, {} });
            for (const auto* name : g.presets)
                if (const auto* p = store.find("factory/" + String(name)))
                    add(*p);
        }
        groups.push_back({ "user", {} });
        for (const auto& p : store.presets())
            if (!p.factory)
                add(p);
        groups.back().items.push_back({ "browse", browseId });
        presetMenu.open(std::move(groups), current, { 3, 2, 134, 40 });
    }
    void toggleBrowser()
    {
        if (browser.isVisible())
            return browser.finish(false);
        presetMenu.close();
        browser.open(currentKey());
        browser.setVisible(true);
        browser.toFront(true);
        markDirty();
    }

    // ---- view switching ------------------------------------------------------------------------------------
    void setView(View v)
    {
        if (openView == v)
            openView = View::none;
        else
            openView = v;
        if (browser.isVisible())
            browser.finish(false);
        presetMenu.close();
        syncViewVisibility();
        markDirty();
        refreshSheet();
    }
    void setSubTab(int t)
    {
        subTab = jlimit(0, 1, t);
        moduleVizs[0]->tab = subTab;
        if (amtControls[0] != nullptr)
            amtControls[0]->active = subTab;
        syncViewVisibility();
        markDirty();
        refreshSheet();
    }
    void syncViewVisibility()
    {
        const bool isOpen = openView != View::none;
        for (auto* k : tabKeys)
            k->setVisible(isOpen);
        detailLockKey->setVisible(isOpen);
        detailCloseKey->setVisible(isOpen);
        for (int v = 0; v < 7; ++v)
        {
            const bool showView = (int) openView == v;
            for (auto* c : viewParts[v])
                c->setVisible(showView);
        }
        if (openView == View::subHiss)
            for (int t = 0; t < 2; ++t)
                for (auto* c : subTabParts[(size_t) t])
                    c->setVisible(t == subTab);
        else
            for (int t = 0; t < 2; ++t)
                for (auto* c : subTabParts[(size_t) t])
                    c->setVisible(false);
    }

    bool keyPressed(const KeyPress& k) override
    {
        if (k.getKeyCode() == KeyPress::escapeKey)
        {
            if (presetMenu.isVisible()) return presetMenu.close(), true;
            if (browser.isVisible()) return browser.finish(true), true;
            if (openView != View::none) return setView(View::none), true;
        }
        return false;
    }

    // ---- header (row 1, bare, no divider line) -------------------------------------------------------------
    void buildHeader()
    {
        titleKey = &addKey("about snap", cells(titleCol, headerRow, 8, 1), [this](const ModifierKeys&) { about(); });
        prevKey = &addKey("previous preset", cells(prevCol - 1, headerRow, 3, 1), [this](const ModifierKeys&) { stepPreset(-1); });
        prevKey->onStep = [this](int d) { stepPreset(d), refreshSheet(); };
        nameKey = &addKey("presets", cells(nameCol, headerRow, nameW, 1),
                          [this](const ModifierKeys&) { browser.isVisible() ? toggleBrowser() : showPresets(); });
        nextKey = &addKey("next preset", cells(nextCol - 1, headerRow, 3, 1), [this](const ModifierKeys&) { stepPreset(1); });
        nextKey->onStep = [this](int d) { stepPreset(d), refreshSheet(); };
        moreKey = &addKey("more", cells(moreCol, headerRow, moreW, 1), [this](const ModifierKeys&) { setView(View::master); }, Key::Role::toggle);
        moreKey->on = [this] { return openView == View::master; };
    }

    // ---- bottom 7-dial main deck (rows 33..41) -------------------------------------------------------------
    void buildDeck()
    {
        magControl = &addDialControl("magnitude", cells(magXc - 7, deckLabelRow, 14, 8), false, cream, Control::Kind::amount);
        magControl->label = "magnitude";

        for (int m = 0; m < 6; ++m)
        {
            const auto& info = modules[(size_t) m];
            const char* onId = info.onId.data();
            const bool two = m == (int) Module::subHiss;

            powerKeys[(size_t) m] = &addKey(String(info.name.data()) + " on", cells(0, deckLabelRow, 3, 1),
                                            [this, onId](const ModifierKeys& mods) { setParam(onId, resetting(mods) ? 1.0f : on(onId) ? 0.0f : 1.0f); },
                                            Key::Role::toggle);
            powerKeys[(size_t) m]->setComponentID(onId);
            powerKeys[(size_t) m]->on = [this, onId] { return on(onId); };

            nameKeys[(size_t) m] = &addKey(String(info.name.data()) + " detail", cells(0, deckLabelRow, 8, 1),
                                           [this, m](const ModifierKeys&) { setView((View) m); }, Key::Role::toggle);
            nameKeys[(size_t) m]->setComponentID("detail:" + String(m));
            nameKeys[(size_t) m]->on = [this, m] { return (int) openView == m; };

            amtControls[(size_t) m] = &addDialControl(info.amountIds[0].data(), cells(0, deckLabelRow + 1, 14, 7),
                                                      m == (int) Module::shift, moduleInks[(size_t) m], Control::Kind::amount,
                                                      two ? info.amountIds[1].data() : nullptr);
            amtControls[(size_t) m]->label = info.name.data();
            if (two)
                amtControls[(size_t) m]->onPick = [this](int ring) { setSubTab(ring); };
        }
    }

    std::array<int, 6> slotsFromProc() const
    {
        std::array<int, 6> s { 0, 1, 2, 3, 4, 5 };
        const auto o = proc.order();
        for (int i = 0; i < 4; ++i)
            s[(size_t) o[(size_t) i]] = i + 1;
        return s;
    }

    void placeDeck()
    {
        for (int m = 0; m < 6; ++m)
        {
            const int slot = shownOrder[(size_t) m];
            const int xc = slotXc[slot];
            const int len = (int) modules[(size_t) m].name.size();
            const int start = xc - (len + 2) / 2;
            powerKeys[(size_t) m]->setBounds(cells(start - 1, deckLabelRow, 3, 1));
            nameKeys[(size_t) m]->setBounds(cells(start + 2, deckLabelRow, len + 1, 1));
            amtControls[(size_t) m]->setBounds(cells(xc - 7, deckLabelRow + 1, 14, 7));
        }
    }

    // ---- shared detail top bar (row 3) ---------------------------------------------------------------------
    static constexpr int tabCol[7] { 4, 15, 23, 31, 39, 47, 57 };
    static constexpr const char* tabLabel[7] { "sub/hiss", "shift", "space", "press", "drive", "push", "master" };

    void buildDetailChrome()
    {
        for (int i = 0; i < 7; ++i)
        {
            const int w = (int) std::strlen(tabLabel[i]);
            tabKeys[(size_t) i] = &addKey(String("tab ") + tabLabel[i], cells(tabCol[i], detailTabRow, w, 1),
                                          [this, i](const ModifierKeys&) {
                                              openView = (View) i;
                                              syncViewVisibility();
                                              markDirty();
                                          },
                                          Key::Role::radio);
            tabKeys[(size_t) i]->on = [this, i] { return (int) openView == i; };
        }
        detailLockKey = &addKey("detail lock", cells(121, detailTabRow, 10, 1),
                                [this](const ModifierKeys&) {
                                    if (openView != View::none)
                                        proc.setLocked((int) openView, !proc.locked((int) openView));
                                },
                                Key::Role::toggle);
        detailLockKey->on = [this] { return openView != View::none && proc.locked((int) openView); };

        detailCloseKey = &addKey("close detail", cells(134, detailTabRow, 3, 1), [this](const ModifierKeys&) { setView(View::none); });
    }

    // ---- module detail drawers (zero sliders; all scale 0.50 bigKnob dials + steppers + toggles) -----------
    void buildSubHissDetail()
    {
        constexpr int v = (int) View::subHiss;
        const Colour ink = moduleInks[v];
        subLayerKeys[0] = &addKey("sub tab", cells(4, detailOptionRow, 5, 1), [this](const ModifierKeys&) { setSubTab(0); }, Key::Role::radio, v);
        subLayerKeys[0]->on = [this] { return subTab == 0; };
        subLayerKeys[0]->onStep = [this](int d) { setSubTab(jlimit(0, 1, subTab + d)); };
        subLayerKeys[1] = &addKey("hiss tab", cells(10, detailOptionRow, 6, 1), [this](const ModifierKeys&) { setSubTab(1); }, Key::Role::radio, v);
        subLayerKeys[1]->on = [this] { return subTab == 1; };
        subLayerKeys[1]->onStep = [this](int d) { setSubTab(jlimit(0, 1, subTab + d)); };

        // Sub tab (layer 0): toggles + 9 dials (5 + 4)
        addDetailToggle(v, "sub_acid", "acid", 104, detailOptionRow, ink, 0);
        addDetailToggle(v, "sub_solo", "solo", 114, detailOptionRow, ink, 0);
        addDetailToggle(v, "sub_post", "post", 124, detailOptionRow, ink, 0);
        addDetailDial(v, "sub_amt", "sub", 26, 16, false, ink, 0);
        addDetailDial(v, "sub_pitch", "pitch", 48, 16, false, ink, 0);
        addDetailDial(v, "sub_decay", "decay", 70, 16, false, ink, 0);
        addDetailDial(v, "sub_duck", "duck", 92, 16, false, ink, 0);
        addDetailDial(v, "sub_stereo", "stereo", 114, 16, false, ink, 0);
        addDetailDial(v, "sub_color", "color", 37, 23, false, ink, 0);
        addDetailDial(v, "sub_sens", "sens", 59, 23, false, ink, 0);
        addDetailDial(v, "sub_det_lo", "det lo", 81, 23, false, ink, 0);
        addDetailDial(v, "sub_det_hi", "det hi", 103, 23, false, ink, 0);

        // Hiss tab (layer 1): type stepper + toggles + 10 dials (5 + 5)
        addDetailStepper(v, "hiss_type", "hiss type", 58, detailOptionRow, 24, nullptr, {}, -1, 1);
        addDetailToggle(v, "hiss_solo", "solo", 114, detailOptionRow, hissInk, 1);
        addDetailToggle(v, "hiss_post", "post", 124, detailOptionRow, hissInk, 1);
        addDetailDial(v, "hiss_amt", "hiss", 26, 16, false, hissInk, 1);
        addDetailDial(v, "hiss_pitch", "pitch", 48, 16, true, hissInk, 1);
        addDetailDial(v, "hiss_decay", "decay", 70, 16, false, hissInk, 1);
        addDetailDial(v, "hiss_duck", "duck", 92, 16, false, hissInk, 1);
        addDetailDial(v, "hiss_tone", "tone", 114, 16, true, hissInk, 1);
        addDetailDial(v, "hiss_env", "env", 26, 23, false, hissInk, 1);
        addDetailDial(v, "hiss_res", "res", 48, 23, false, hissInk, 1);
        addDetailDial(v, "hiss_sens", "sens", 70, 23, false, hissInk, 1);
        addDetailDial(v, "hiss_det_lo", "det lo", 92, 23, false, hissInk, 1);
        addDetailDial(v, "hiss_det_hi", "det hi", 114, 23, false, hissInk, 1);
    }

    void buildShiftDetail()
    {
        constexpr int v = (int) View::shift;
        const Colour ink = moduleInks[v];
        addDetailToggle(v, "shift_invert", "invert", 124, detailOptionRow, ink);
        addDetailDial(v, "shift_balance", "balance", 16, 19, true, ink, -1, [this] {
            const float b = raw("shift_balance");
            if (std::abs(b) < 0.01f) return String("both");
            return (b < 0 ? "freq " : "form ") + String(roundToInt(std::abs(b) * 100)) + "%";
        });
        addDetailDial(v, "shift_stereo", "stereo", 34, 19, true, ink);
        addDetailDial(v, "shift_stretch", "stretch", 52, 19, true, ink);
        addDetailDial(v, "shift_fmix", "mix", 70, 19, false, ink);
        addDetailDial(v, "shift_target", "target", 88, 19, true, ink, -1, [this] { return targetText(raw("shift_target")); });
        addDetailDial(v, "shift_focus_lo", "focus lo", 106, 19, false, ink);
        addDetailDial(v, "shift_focus_hi", "focus hi", 124, 19, false, ink);
    }

    void buildSpaceDetail()
    {
        constexpr int v = (int) View::space;
        const Colour ink = moduleInks[v];
        addDetailStepper(v, "space_type", "space type", 58, detailOptionRow, 24);
        addDetailDial(v, "space_decay", "decay", 34, 16, false, ink);
        addDetailDial(v, "space_stretch", "stretch", 58, 16, true, ink);
        addDetailDial(v, "space_predelay", "predelay", 82, 16, false, ink);
        addDetailDial(v, "space_duck", "duck", 106, 16, false, ink);
        addDetailDial(v, "space_width", "width", 34, 23, true, ink);
        addDetailDial(v, "space_pan", "pan", 58, 23, true, ink);
        addDetailDial(v, "space_focus_lo", "focus lo", 82, 23, false, ink);
        addDetailDial(v, "space_focus_hi", "focus hi", 106, 23, false, ink);
    }

    void buildPressDetail()
    {
        constexpr int v = (int) View::press;
        const Colour ink = moduleInks[v];
        addDetailStepper(v, "press_mode", "press mode", 58, detailOptionRow, 24, &pressNames);
        addDetailDial(v, "press_mix", "mix", 34, 19, false, ink);
        addDetailDial(v, "press_downup", "down/up", 58, 19, true, ink, -1, [this] {
            const float d = raw("press_downup");
            if (std::abs(d) < 0.01f) return String("both");
            return (d < 0 ? "down " : "up ") + String(roundToInt(std::abs(d) * 100)) + "%";
        });
        addDetailDial(v, "press_bands", "bands", 82, 19, false, ink, -1, [this] {
            const float b = raw("press_bands");
            return b < 0.02f ? String("i") : b > 0.98f ? String("iii") : String(roundToInt(b * 100)) + "%";
        });
        addDetailDial(v, "press_attack", "attack", 106, 19, true, ink, -1, [this] {
            const float ms = Press::attackMs(roundToInt(raw("press_mode")), raw("press_attack"));
            return (ms < 10.0f ? String(ms, 1) : String(roundToInt(ms))) + " ms";
        });
    }

    void buildDriveDetail()
    {
        constexpr int v = (int) View::drive;
        const Colour ink = moduleInks[v];
        addDetailStepper(v, "drive_mode", "drive mode", 58, detailOptionRow, 24, &driveNames);
        addDetailDial(v, "drive_flavor", "flavor", 26, 19, true, ink, -1, [this] {
            const float fl = raw("drive_flavor");
            if (std::abs(fl) < 0.01f) return String("0%");
            const auto& words = driveConstants::flavorLabels[(size_t) jlimit(0, 5, roundToInt(raw("drive_mode")))];
            return String(fl < 0 ? words[0] : words[1]) + " " + String(roundToInt(std::abs(fl) * 100)) + "%";
        });
        addDetailDial(v, "drive_mix", "mix", 48, 19, false, ink);
        addDetailDial(v, "drive_target", "target", 70, 19, true, ink, -1, [this] { return targetText(raw("drive_target")); });
        addDetailDial(v, "drive_focus_lo", "focus lo", 92, 19, false, ink);
        addDetailDial(v, "drive_focus_hi", "focus hi", 114, 19, false, ink);
    }

    void buildPushDetail()
    {
        constexpr int v = (int) View::push;
        const Colour ink = moduleInks[v];
        addDetailStepper(v, "push_mult", "push stages", 62, detailOptionRow, 18, &pushNames, "stages", 54);
        addDetailDial(v, "push_tone", "tone", 26, 19, true, ink);
        addDetailDial(v, "push_mix", "mix", 48, 19, false, ink);
        addDetailDial(v, "push_target", "target", 70, 19, true, ink, -1, [this] { return targetText(raw("push_target")); });
        addDetailDial(v, "push_focus_lo", "focus lo", 92, 19, false, ink);
        addDetailDial(v, "push_focus_hi", "focus hi", 114, 19, false, ink);
    }

    // ---- master / more drawer (chain reorder, master dials, locks, snapshots, session) ---------------------
    static constexpr int chainSlotCol[4] { 30, 51, 72, 93 };
    static constexpr int chainChipW = 14;
    static constexpr int lockCol[7] { 14, 28, 40, 52, 64, 76, 87 };

    void buildMasterDetail()
    {
        constexpr int v = (int) View::master;

        // Row 6: draggable middle chain chips (shift, space, press, drive)
        for (int i = 0; i < 4; ++i)
        {
            const auto mod = (Module) (i + 1);
            auto& chip = addWidget(new ChainChip(mod), v);
            chainChips[(size_t) i] = &chip;
            chip.onDrag = [this, mod](float dx) { dragChainChip(mod, dx); };
            chip.onDrop = [this] { dropChainChip(); };
            chip.onNudge = [this, mod](int dir) { nudgeChainModule(mod, dir); };
            chip.onActivity = [this] { markDirty(), refreshSheet(); };
        }

        // Row 9: EQ toggle, LC/HC/Tone shape steppers, Clip toggle
        addDetailToggle(v, "eq_on", "eq", 4, 9, cream);
        addDetailStepper(v, "lc_shape", "low cut shape", 20, 9, 14, &lcNames, "lc", 16);
        addDetailStepper(v, "hc_shape", "high cut shape", 44, 9, 14, &hcNames, "hc", 40);
        addDetailStepper(v, "tone_shape", "tone shape", 72, 9, 16, &shapeNames, "shape", 65);
        addDetailToggle(v, "clip_on", "clip", 122, 9, moduleInks[(size_t) Module::drive]);

        // Rows 11..16 & 18..23: 8 Master bigKnob dials (scale 0.50)
        addDetailDial(v, "in_gain", "in", 28, 11, true, cream);
        addDetailDial(v, "cut_lo", "low cut", 56, 11, false, moduleInks[(size_t) Module::shift]);
        addDetailDial(v, "cut_hi", "high cut", 84, 11, false, moduleInks[(size_t) Module::shift]);
        addDetailDial(v, "tone", "tone", 112, 11, true, moduleInks[(size_t) Module::press]);

        addDetailDial(v, "air", "air", 28, 18, false, moduleInks[(size_t) Module::space]);
        addDetailDial(v, "attack", "attack", 56, 18, true, moduleInks[(size_t) Module::drive]);
        addDetailDial(v, "sustain", "sustain", 84, 18, true, moduleInks[(size_t) Module::drive]);
        addDetailDial(v, "out_gain", "out", 112, 18, true, cream);

        // Row 26: All 7 Locks
        for (int i = 0; i < lockCount; ++i)
        {
            const String nm = i < 6 ? String(modules[(size_t) i].name.data()) : String("master");
            masterLockKeys[(size_t) i] = &addKey(nm + " lock", cells(lockCol[i], 26, nm.length() + 3, 1),
                                                 [this, i](const ModifierKeys&) { proc.setLocked(i, !proc.locked(i)); }, Key::Role::toggle, v);
            masterLockKeys[(size_t) i]->on = [this, i] { return proc.locked(i); };
        }

        // Row 28: Snapshots A/B, randomize, match, save, undo, redo, browse, low lat, os, scale, bypass
        for (int i = 0; i < 2; ++i)
        {
            const String label = String::charToString((juce_wchar) ('A' + i));
            snapKeys[(size_t) i] = &addKey("snapshot " + label, cells(4 + 3 * i, 28, 3, 1),
                                           [this, i](const ModifierKeys& m) {
                                               if (m.isPopupMenu() || !proc.hasSnapshot(i))
                                                   proc.storeSnapshot(i);
                                               else
                                                   proc.recallSnapshot(i);
                                               snapshot = i;
                                           },
                                           Key::Role::radio, v);
            snapKeys[(size_t) i]->on = [this, i] { return snapshot == i; };
        }
        randomKey = &addKey("random preset", cells(12, 28, 9, 1), [this](const ModifierKeys&) { randomPreset(); }, Key::Role::button, v);
        matchKey = &addKey("loudness match", cells(24, 28, 6, 1), [this](const ModifierKeys&) { proc.beginUndoStep(), proc.matchLoudness(); }, Key::Role::button, v);
        saveKey = &addKey("save preset", cells(33, 28, 5, 1), [this](const ModifierKeys&) { savePreset(); }, Key::Role::button, v);
        undoKey = &addKey("undo", cells(40, 28, 5, 1), [this](const ModifierKeys&) { proc.undo(); }, Key::Role::button, v);
        redoKey = &addKey("redo", cells(47, 28, 5, 1), [this](const ModifierKeys&) { proc.redo(); }, Key::Role::button, v);
        browseKey = &addKey("browse presets", cells(54, 28, 7, 1), [this](const ModifierKeys&) { toggleBrowser(); }, Key::Role::button, v);

        lowLatKey = &addKey("low latency", cells(64, 28, 10, 1),
                            [this](const ModifierKeys&) { setParam("low_latency", on("low_latency") ? 0.0f : 1.0f); }, Key::Role::toggle, v);
        lowLatKey->setComponentID("low_latency");
        lowLatKey->on = [this] { return on("low_latency"); };

        osKey = &addKey("oversampling", cells(76, 28, 5, 1),
                        [this](const ModifierKeys&) { setParam("oversampling", on("oversampling") ? 0.0f : 1.0f); }, Key::Role::toggle, v);
        osKey->setComponentID("oversampling");
        osKey->on = [this] { return on("oversampling"); };

        scalePrevKey = &addKey("scale down", cells(90, 28, 3, 1), [this](const ModifierKeys&) { stepScale(-1); }, Key::Role::button, v);
        scaleNextKey = &addKey("scale up", cells(99, 28, 3, 1), [this](const ModifierKeys&) { stepScale(1); }, Key::Role::button, v);

        bypassKey = &addKey("bypass", cells(105, 28, 9, 1),
                            [this](const ModifierKeys&) { setParam("bypass", on("bypass") ? 0.0f : 1.0f); }, Key::Role::toggle, v);
        bypassKey->setComponentID("bypass");
        bypassKey->on = [this] { return on("bypass"); };
    }

    int currentScalePercent() const { return roundToInt(100.0 * (double) getWidth() / (double) W); }
    void stepScale(int dir)
    {
        const int cur = currentScalePercent();
        int idx = 1;
        for (int i = 0; i < 5; ++i)
            if (std::abs(scaleSteps[i] - cur) < std::abs(scaleSteps[idx] - cur))
                idx = i;
        idx = jlimit(0, 4, idx + dir);
        setSize(W * scaleSteps[idx] / 100, H * scaleSteps[idx] / 100);
    }

    // ---- chain reorder (drag + keyboard in Master drawer) --------------------------------------------------
    void placeChainChips()
    {
        for (int i = 0; i < 4; ++i)
        {
            const int slot = shownOrder[(size_t) (i + 1)] - 1; // 0..3
            chainChips[(size_t) i]->setBounds(cells(chainSlotCol[jlimit(0, 3, slot)], 6, chainChipW, 1));
        }
    }
    void dragChainChip(Module m, float dxPx)
    {
        draggingChip = (int) m;
        const auto s = slotsFromProc();
        const int startSlot = s[(size_t) m] - 1; // 0..3
        const float startX = (float) (chainSlotCol[startSlot] * CW);
        const float x = jlimit((float) (chainSlotCol[0] * CW), (float) (chainSlotCol[3] * CW), startX + dxPx);
        const int target = jlimit(0, 3, roundToInt((x - (float) (chainSlotCol[0] * CW)) / (float) (21 * CW)));
        std::vector<int> others;
        for (auto o : proc.order())
            if (o != m)
                others.push_back((int) o);
        others.insert(others.begin() + target, (int) m);
        for (int i = 0; i < 4; ++i)
            shownOrder[(size_t) others[(size_t) i]] = i + 1;
        placeDeck();
        placeChainChips();
        markDirty();
        refreshSheet();
    }
    void dropChainChip()
    {
        if (draggingChip < 0)
            return;
        draggingChip = -1;
        ChainOrder o {};
        for (int m = 1; m < 5; ++m)
            o[(size_t) (shownOrder[(size_t) m] - 1)] = (Module) m;
        if (o != proc.order())
            proc.setOrder(o);
        shownOrder = slotsFromProc();
        placeDeck();
        placeChainChips();
        markDirty();
        refreshSheet();
    }
    void nudgeChainModule(Module m, int dir)
    {
        auto o = proc.order();
        for (int i = 0; i < 4; ++i)
            if (o[(size_t) i] == m)
            {
                const int to = jlimit(0, 3, i + dir);
                if (to != i)
                    std::swap(o[(size_t) i], o[(size_t) to]), proc.setOrder(o);
                break;
            }
        shownOrder = slotsFromProc();
        placeDeck();
        placeChainChips();
        markDirty();
        refreshSheet();
    }

    // ---- rendering into the family CellGrid ----------------------------------------------------------------
    String amountMainValue(Module m) const
    {
        if (m == Module::subHiss)
            return (subTab == 0 ? "sub " : "hiss ") + show(subTab == 0 ? "sub_amt" : "hiss_amt");
        if (m == Module::shift)
        {
            const float a = raw("shift_amt") * 0.01f, st = shiftConstants::maxSemitones * a * std::abs(a);
            return format(spec("hiss_pitch"), std::abs(st) < 0.05f ? 0.0f : st).replace(".0 st", " st");
        }
        return show(modules[(size_t) m].amountIds[0].data());
    }

    void drawSteppersAndToggles(CellGrid& g, int viewIdx, bool isDim) const
    {
        for (const auto& s : detailSteppers[viewIdx])
        {
            if (!s.prev->isVisible())
                continue;
            if (s.labelCol >= 0 && s.label.isNotEmpty())
                g.put(s.labelCol, s.y, s.label, isDim ? colours::dim : muted);
            g.put(s.x + 1, s.y, "<", isDim ? colours::dim : (hot(s.prev) ? primary : muted));
            g.put(s.x + s.w - 2, s.y, ">", isDim ? colours::dim : (hot(s.next) ? primary : muted));
            const String val = s.names != nullptr ? (*s.names)[jlimit(0, s.names->size() - 1, roundToInt(raw(s.id)))] : show(s.id);
            g.centre(s.x + 3, s.w - 6, s.y, val, isDim ? muted : cream, true);
        }
        for (const auto& t : detailToggles[viewIdx])
        {
            if (!t.key->isVisible())
                continue;
            const bool active = on(t.id);
            const Colour sq = isDim ? colours::dim : (active ? t.onInk : (hot(t.key) ? primary : muted));
            const Colour tx = isDim ? colours::dim : (active ? cream : (hot(t.key) ? primary : muted));
            g.put(t.x, t.y, active ? u("■") : u("□"), sq);
            g.put(t.x + 2, t.y, t.label, tx, active);
        }
    }

    void drawDetailDialList(CellGrid& g, const std::vector<DetailDial>& list, bool isDim) const
    {
        for (const auto& d : list)
        {
            const bool active = hot(d.control);
            const int x0 = d.xc - 6;
            const int cy = 4 * d.row + 13;
            drawBigKnob(g, d.xc, cy, d.control->norm(), 0.50, d.centred, d.ink, isDim);
            g.centre(x0, 12, d.row, d.label, isDim ? colours::dim : (active ? primary : muted), active);
            if (!d.control->isEditing())
            {
                const String val = d.customValue ? d.customValue() : show(d.id);
                g.centre(x0 - 2, 16, d.row + 5, val, isDim ? muted : cream, true);
            }
        }
    }

    void refreshSheet()
    {
        sheetDirty = false;
        CellGrid g(COLS, ROWS);
        const bool bypassed = on("bypass");

        // ---- Row 1: Bare family header (NO divider line underneath, NO meters, NO dB readout) ----
        // ("snap" title is drawn in Inter Medium in paint() at col 3, row 1.)
        g.put(prevCol, headerRow, "<", hot(prevKey) ? primary : muted);
        auto pname = presetName();
        if (pname.length() > nameW)
            pname = pname.substring(0, nameW - 2) + "..";
        g.centre(nameCol, nameW, headerRow, pname, hot(nameKey) ? cream : primary, true);
        g.put(nextCol, headerRow, ">", hot(nextKey) ? primary : muted);

        const bool moreOpen = openView == View::master;
        g.put(moreCol + 1, headerRow, "more", moreOpen ? cream : (hot(moreKey) ? primary : muted), moreOpen);
        g.right(brandRightCol, headerRow, "maxout.cc", colours::dim);

        // ---- Rows 3..30: Stage (Unified Drum Visualizer OR 1-click Detail / Master drawer) ----
        if (openView == View::none)
        {
            unifiedViz.paint(g, stageCol, stageTopRow, stageCols, stageRows);
        }
        else
        {
            // Shared detail tab bar on row 3
            for (int i = 0; i < 7; ++i)
            {
                const bool active = (int) openView == i;
                const Colour ink = i < 6 ? moduleInks[(size_t) i] : cream;
                g.put(tabCol[i], detailTabRow, tabLabel[i], active ? ink : (hot(tabKeys[(size_t) i]) ? primary : muted), active);
                if (active)
                    g.underlineBar(tabCol[i], (int) std::strlen(tabLabel[i]), detailTabRow + 1, ink);
            }
            g.put(54, detailTabRow, u("·"), colours::dim);

            const bool lockedNow = proc.locked((int) openView);
            const Colour lockInk = (int) openView < 6 ? moduleInks[(size_t) openView] : cream;
            g.put(122, detailTabRow, lockedNow ? u("■") : u("□"), lockedNow ? lockInk : (hot(detailLockKey) ? primary : muted));
            g.put(124, detailTabRow, lockedNow ? "locked" : "lock", lockedNow ? lockInk : (hot(detailLockKey) ? primary : muted), lockedNow);
            g.put(135, detailTabRow, u("×"), hot(detailCloseKey) ? primary : muted);

            if (openView != View::master)
            {
                const int m = (int) openView;
                const bool mDim = !on(modules[(size_t) m].onId.data()) || bypassed;
                const Colour mInk = moduleInks[(size_t) m];

                // Focused per-module braille visualizer centered on rows 8..14 (cols 56..84)
                moduleVizs[(size_t) m]->paintToGrid(g, 56, detailVizRow, mInk);

                if (openView == View::subHiss)
                {
                    for (int t = 0; t < 2; ++t)
                    {
                        const int tx = t == 0 ? 4 : 10;
                        const String lbl = t == 0 ? "sub" : "hiss";
                        const bool act = subTab == t;
                        const Colour tInk = t == 0 ? mInk : hissInk;
                        g.put(tx, detailOptionRow, lbl, mDim ? colours::dim : (act ? tInk : (hot(subLayerKeys[(size_t) t]) ? primary : muted)), act);
                        if (act)
                            g.underlineBar(tx, lbl.length(), detailOptionRow + 1, mDim ? colours::dim : tInk);
                    }
                    drawSteppersAndToggles(g, m, mDim);
                    drawDetailDialList(g, subTabDials[(size_t) subTab], mDim);
                }
                else
                {
                    if (openView == View::shift)
                    {
                        const float a = raw("shift_amt") * raw("magnitude") * 1.0e-4f, b = raw("shift_balance");
                        const float semis = shiftConstants::maxSemitones * a * std::abs(a), sign = on("shift_invert") ? -1.0f : 1.0f;
                        const float freq = semis * sign * (1.0f - jmax(0.0f, b)), form = semis * (1.0f + jmin(0.0f, b));
                        const auto st = [](float v) { return format(spec("hiss_pitch"), std::abs(v) < 0.05f ? 0.0f : v); };
                        g.put(4, detailOptionRow, "freq " + st(freq) + u(" · form ") + st(form), mDim ? colours::dim : muted);
                    }
                    else if (openView == View::press)
                    {
                        const float down = proc.display.pressDownDb.load(std::memory_order_relaxed);
                        const float up = proc.display.pressUpDb.load(std::memory_order_relaxed);
                        g.right(135, detailOptionRow, "down " + format(spec("in_gain"), down) + u(" · up ") + format(spec("in_gain"), up),
                                mDim ? colours::dim : muted);
                    }
                    else if (openView == View::push)
                    {
                        const float lim = proc.display.pushLimitDb.load(std::memory_order_relaxed);
                        g.right(135, detailOptionRow, "limit " + format(spec("in_gain"), lim), mDim ? colours::dim : muted);
                    }
                    drawSteppersAndToggles(g, m, mDim);
                    drawDetailDialList(g, detailDials[m], mDim);
                }
            }
            else
            {
                // Master / More drawer
                // Row 6: Signal chain order (draggable chips)
                g.put(4, 6, "chain", muted);
                g.put(13, 6, "sub/hiss", on("subhiss_on") ? moduleInks[0] : colours::dim);
                g.put(24, 6, u("→"), colours::dim);
                for (int slot = 0; slot < 4; ++slot)
                {
                    // Find which middle module occupies slot+1
                    int mod = 1;
                    for (int m = 1; m < 5; ++m)
                        if (shownOrder[(size_t) m] == slot + 1)
                            mod = m;
                    auto* chip = chainChips[(size_t) (mod - 1)];
                    const bool active = hot(chip) || draggingChip == mod;
                    const bool mOn = on(modules[(size_t) mod].onId.data());
                    const int x = chainSlotCol[slot];
                    const Colour ink = mOn ? moduleInks[(size_t) mod] : colours::dim;
                    if (active)
                        for (int k = 0; k < chainChipW; ++k)
                            g.put(x + k, 6, " ", primary, false, tag);
                    g.put(x + 1, 6, u("⠿"), active ? primary : colours::dim, false, active ? tag : Colour {});
                    g.centre(x + 2, chainChipW - 4, 6, String(modules[(size_t) mod].name.data()), active ? primary : ink, active || mOn);
                    g.put(x + chainChipW + 3, 6, u("→"), colours::dim);
                }
                g.put(114, 6, "push", on("push_on") ? moduleInks[5] : colours::dim);

                // Row 9: EQ, steppers, clip
                drawSteppersAndToggles(g, (int) View::master, bypassed);
                if (proc.clipping() && on("clip_on") && !bypassed)
                    g.put(130, 9, u("●"), moduleInks[(size_t) Module::drive]);

                // Rows 11..23: 8 Master dials
                drawDetailDialList(g, detailDials[(int) View::master], bypassed);

                // Row 26: All 7 locks
                g.put(4, 26, "locks", muted);
                for (int i = 0; i < lockCount; ++i)
                {
                    const bool lk = proc.locked(i);
                    const String nm = i < 6 ? String(modules[(size_t) i].name.data()) : String("master");
                    const Colour ink = i < 6 ? moduleInks[(size_t) i] : cream;
                    const bool h = hot(masterLockKeys[(size_t) i]);
                    g.put(lockCol[i], 26, lk ? u("■") : u("□"), lk ? ink : (h ? primary : muted));
                    g.put(lockCol[i] + 2, 26, nm, lk ? ink : (h ? primary : muted), lk);
                }

                // Row 28: Session controls
                for (int i = 0; i < 2; ++i)
                {
                    const bool cur = snapshot == i;
                    const String lbl = String::charToString((juce_wchar) ('A' + i));
                    if (cur)
                        g.put(5 + 3 * i, 28, lbl, bg, true, cream);
                    else
                        g.put(5 + 3 * i, 28, lbl, hot(snapKeys[(size_t) i]) ? primary : (proc.hasSnapshot(i) ? muted : colours::dim));
                }
                g.put(12, 28, "randomize", hot(randomKey) ? primary : muted);
                g.put(24, 28, "match", hot(matchKey) ? primary : muted);
                g.put(33, 28, "save", hot(saveKey) ? primary : muted);
                g.put(40, 28, "undo", proc.canUndo() ? (hot(undoKey) ? primary : secondary) : colours::dim);
                g.put(47, 28, "redo", proc.canRedo() ? (hot(redoKey) ? primary : secondary) : colours::dim);
                g.put(54, 28, "browse", hot(browseKey) ? primary : muted);

                const bool ll = on("low_latency");
                g.put(64, 28, ll ? u("■") : u("□"), ll ? cream : (hot(lowLatKey) ? primary : muted));
                g.put(66, 28, "low lat", ll ? cream : (hot(lowLatKey) ? primary : muted), ll);

                const bool ov = on("oversampling");
                g.put(76, 28, ov ? u("■") : u("□"), ov ? cream : (hot(osKey) ? primary : muted));
                g.put(78, 28, "os", ov ? cream : (hot(osKey) ? primary : muted), ov);

                g.put(84, 28, "scale", muted);
                g.put(91, 28, "<", hot(scalePrevKey) ? primary : muted);
                g.centre(93, 6, 28, String(currentScalePercent()) + "%", cream, true);
                g.put(100, 28, ">", hot(scaleNextKey) ? primary : muted);

                g.put(105, 28, bypassed ? u("■") : u("□"), bypassed ? moduleInks[(size_t) Module::drive] : (hot(bypassKey) ? primary : muted));
                g.put(107, 28, "bypass", bypassed ? moduleInks[(size_t) Module::drive] : (hot(bypassKey) ? primary : muted), bypassed);
            }
        }

        // ---- Rows 33..41: Bottom 7-dial main deck (always visible & live) ----
        // Magnitude macro (xc = 14)
        const bool magHot = hot(magControl);
        g.centre(magXc - 7, 14, deckLabelRow, "magnitude", bypassed ? colours::dim : (magHot ? primary : muted), magHot);
        drawBigKnob(g, magXc, deckCy, magControl->norm(), 0.68, false, cream, bypassed);
        if (!magControl->isEditing())
            g.centre(magXc - 7, 14, deckValRow, show("magnitude"), bypassed ? muted : cream, true);

        // Quiet vertical hairline between Magnitude and the 6-module chain
        g.vRule(dividerCol, deckLabelRow, deckValRow + 1);

        // Six modules in live chain order
        for (int m = 0; m < 6; ++m)
        {
            const int slot = shownOrder[(size_t) m];
            const int xc = slotXc[slot];
            const auto& info = modules[(size_t) m];
            const bool isOn = on(info.onId.data());
            const bool isDim = !isOn || bypassed;
            const bool isOpen = (int) openView == m;
            const Colour ink = moduleInks[(size_t) m];
            const String nm(info.name.data());
            const int start = xc - (nm.length() + 2) / 2;

            const bool pHot = hot(powerKeys[(size_t) m]);
            const bool nHot = hot(nameKeys[(size_t) m]);
            const bool dHot = hot(amtControls[(size_t) m]);

            g.put(start, deckLabelRow, isOn ? u("■") : u("□"), isOn ? (bypassed ? colours::dim : ink) : (pHot ? primary : colours::dim));
            g.put(start + 2, deckLabelRow, nm, isOpen ? ink : (isDim ? colours::dim : (nHot || dHot ? primary : muted)), isOpen || nHot);

            const bool two = m == (int) Module::subHiss;
            const double innerNorm = two ? (double) amtControls[(size_t) m]->norm(1) : -1.0;
            drawBigKnob(g, xc, deckCy, amtControls[(size_t) m]->norm(0), 0.68, m == (int) Module::shift, ink, isDim, innerNorm, hissInk,
                        two && subTab == 1);

            if (!amtControls[(size_t) m]->isEditing())
                g.centre(xc - 8, 16, deckValRow, amountMainValue((Module) m), isDim ? muted : cream, true);

            if (!isOn)
                g.centre(xc - 8, 16, deckSubRow, "off", colours::dim);
            else if (two)
                g.centre(xc - 8, 16, deckSubRow, (subTab == 0 ? "hiss " : "sub ") + show(subTab == 0 ? "hiss_amt" : "sub_amt"),
                         isDim ? colours::dim : muted);
            else if (proc.locked(m))
                g.centre(xc - 8, 16, deckSubRow, "locked", isDim ? colours::dim : ink);
        }

        // Bottom family hairline (row 43, cols 3..137)
        g.hRule(3, 137, bottomRuleRow);

        sheet.show(g, *this, getLocalBounds());
    }

    // ---- JUCE overrides & 30 Hz timer ----------------------------------------------------------------------
    void paint(Graphics& g) override
    {
        sheet.paint(g, getLocalBounds());
        // Lowercase "snap" title in Inter Medium at col 3, row 1 (18.72 px at 100%, matching family header size)
        const float sx = (float) getWidth() / (float) COLS;
        const float sy = (float) getHeight() / (float) ROWS;
        const float em = 18.72f * ((float) getWidth() / (float) W);
        const Rectangle<float> titleArea((float) titleCol * sx, (float) headerRow * sy, 14.0f * sx, sy);
        g.setColour(hot(titleKey) ? cream : primary);
        g.setFont(Font(FontOptions(titleFace()).withPointHeight(em)));
        g.drawText("snap", titleArea, Justification::centredLeft, false);
        hummingbird.paint(g, brandRightCol, headerRow, (double) CW, (double) CH, (double) getWidth() / (double) W, (double) getHeight() / (double) H);
    }

    void resized() override
    {
        const float sx = (float) getWidth() / (float) W;
        const float sy = (float) getHeight() / (float) H;
        layer.setTransform(AffineTransform::scale(sx, sy));
        proc.setStateProperty("ui_scale", sx, false);
        markDirty();
    }

    void timerCallback() override
    {
        auto& d = proc.display;
        const unsigned blocks = d.blocks.load(std::memory_order_relaxed);
        const bool flowing = blocks != lastBlocks;
        lastBlocks = blocks;
        Levels levels { d.inPeak.exchange(0), d.outPeak.exchange(0), d.spaceWet.exchange(0), d.driveIn.exchange(0), d.driveAdded.exchange(0),
                        d.pushIn.exchange(0), d.pushAdded.exchange(0), flowing };
        if (!flowing)
            levels = { .flowing = false };

        const bool bypassed = on("bypass");
        bool vizChanged = false;
        if (unifiedViz.update(levels))
            vizChanged = true;
        for (int m = 0; m < 6; ++m)
        {
            const bool mDim = !on(modules[(size_t) m].onId.data()) || bypassed;
            moduleVizs[(size_t) m]->dim = mDim;
            moduleVizs[(size_t) m]->tab = subTab;
            if (moduleVizs[(size_t) m]->update(levels))
                if ((int) openView == m)
                    vizChanged = true;
        }

        String state;
        state << proc.stateProperty("order").toString() << currentKey() << (int) proc.clipping() << (int) browser.isVisible()
              << (int) openView << subTab << snapshot << (proc.canUndo() ? "u" : "") << (proc.canRedo() ? "r" : "");
        for (int i = 0; i < lockCount; ++i)
            state << (int) proc.locked(i);
        for (int i = 0; i < 2; ++i)
            state << (int) proc.hasSnapshot(i);
        state << roundToInt(d.pressDownDb.load(std::memory_order_relaxed) * 10)
              << roundToInt(d.pressUpDb.load(std::memory_order_relaxed) * 10)
              << roundToInt(d.pushLimitDb.load(std::memory_order_relaxed) * 10);

        bool changed = sheetDirty || vizChanged || state != drawnState;
        const auto& params = proc.getParameters();
        drawnParams.resize((size_t) params.size(), -1.0f);
        for (int i = 0; i < params.size(); ++i)
            if (const float v = params[i]->getValue(); v != drawnParams[(size_t) i])
                drawnParams[(size_t) i] = v, changed = true;

        if (!changed)
            return;

        drawnState = state;
        if (draggingChip < 0 && shownOrder != slotsFromProc())
        {
            shownOrder = slotsFromProc();
            placeDeck();
            placeChainChips();
        }
        for (int m = 0; m < 6; ++m)
        {
            const bool mDim = !on(modules[(size_t) m].onId.data()) || bypassed;
            amtControls[(size_t) m]->dim = mDim;
            for (auto& dd : detailDials[m])
                dd.control->dim = mDim;
        }
        for (int t = 0; t < 2; ++t)
            for (auto& dd : subTabDials[(size_t) t])
                dd.control->dim = !on("subhiss_on") || bypassed;
        for (auto& dd : detailDials[(int) View::master])
            dd.control->dim = bypassed;
        magControl->dim = bypassed;

        refreshSheet();
    }
};
} // namespace
} // namespace snap::ui

AudioProcessorEditor* SnapProcessor::createEditor() { return new snap::ui::Editor(*this); }
