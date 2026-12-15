// v6 editor checks that testEditor() does not make (PLAN 4.1, gui/v6): every control on whole cells inside the window
// and hit where it is drawn at 50/100/200%, with no overlap across groups; Tab in signal flow; the keyboard; the hint
// line; dimmed-but-editable controls; saved 0.1.0 sizes; repaint regions and allocation of a timer tick; the
// screenshot size. Public behaviour only: component IDs, the processor's state and feed, and painted pixels.
static void testEditorV6()
{
    const auto time=juce::Time::getCurrentTime();
    const auto mouse=[&](juce::Component* c,juce::Point<float> at,int clicks=1)
    {
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),at,juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier),
            1,0,0,0,0,c,c,time,at,time,clicks,false);
    };
    const auto key=[](juce::Component* c,int code,juce::juce_wchar text=0){return c->keyPressed(juce::KeyPress(code,{},text));};
    const auto field=[](juce::Component* dial){juce::TextEditor* f=nullptr;for(auto* c:dial->getChildren())if(auto* t=dynamic_cast<juce::TextEditor*>(c))f=t;return f;};
    const double cw=1024.0/120,ch=2*cw; // 0.1.0's cell, in the layer's 905 x 836 px
    const auto onGrid=[](int v,double size){return std::abs(v-size*std::round(v/size))<=.51;};
    for(int percent:{50,100,200})
    {
        Proc p;prepare(p);
        std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());auto& e=*editor;
        dynamic_cast<juce::Timer&>(e).stopTimer();
        e.setSize(juce::roundToInt(905*percent/100.0),836*percent/100),e.setVisible(true);
        auto* layer=find(e,"group:header")->getParentComponent();
        std::vector<juce::Component*> controls;
        std::function<void(juce::Component&)> collect=[&](juce::Component& c)
        {
            for(auto* k:c.getChildren())
                if(k->getComponentID().isNotEmpty() && !k->getComponentID().startsWith("group:"))controls.push_back(k);
                else collect(*k);
        };
        collect(e);
        const auto has=[&](const juce::String& id){return std::any_of(controls.begin(),controls.end(),[&](auto* c){return c->getComponentID()==id;});};
        for(const auto& spec:contract)
            if(spec.choices && *spec.choices)for(int k=0;k<=(int)spec.hi;++k)CHECK(has(juce::String(spec.id)+":"+juce::String(k)));
            else CHECK(has(spec.id));
        // Hit areas are whole cells inside the window, the control under its own centre, and never overlap (any group).
        for(size_t i=0;i<controls.size();++i)
        {
            auto* c=controls[i];const auto r=layer->getLocalArea(c,c->getLocalBounds());
            const bool ok=c->isVisible() && layer->getLocalBounds().contains(r) && e.getLocalBounds().contains(e.getLocalArea(c,c->getLocalBounds()))
                && onGrid(r.getX(),cw) && onGrid(r.getRight(),cw) && onGrid(r.getY(),ch) && onGrid(r.getBottom(),ch)
                && e.getComponentAt(e.getLocalPoint(c,c->getLocalBounds().getCentre()))==c;
            CHECK(ok);if(!ok)std::cout<<"  "<<c->getComponentID()<<" at "<<percent<<"%: "<<r.toString()<<"\n";
            for(size_t j=0;j<i;++j)
                if(r.intersects(layer->getLocalArea(controls[j],controls[j]->getLocalBounds())))
                    CHECK(!"overlap"),std::cout<<"  "<<c->getComponentID()<<" overlaps "<<controls[j]->getComponentID()<<"\n";
        }
    }
    Proc p;prepare(p);run(p,48000);
    std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());auto& e=*editor;
    auto& timer=dynamic_cast<juce::Timer&>(e);timer.stopTimer();
    e.setVisible(true),timer.timerCallback();
    Gestures gestures;p.addListener(&gestures);
    const auto pairs=[&](int n){const bool ok=gestures.begun==n && gestures.ended==n;CHECK(ok);if(!ok)std::cout<<"  gestures "<<gestures.begun<<"/"<<gestures.ended<<" want "<<n<<"\n";gestures={};};
    const auto settle=[&]{pumpUntil([&]{return gestures.ended>=gestures.begun;});};
    // Tab follows the signal: macros, then input/grain, window, voices, colour, space, out; ⇧Tab back; both wrap.
    // (Codex WIP 21:10 sorts every dial by position, so reverb, one row lower for its toggle, follows mix; see p5lane-review.)
    const char* flow[]{"motion","texture","bloom","chaos","size","density","position","scan","scatter","shape","tilt","reverse","drop","repeat",
        "pitch","detune","band","centre","spectra","filter","width","reverb","feedback","mix","output"};
    for(const auto& spec:contract)if(!spec.choices)CHECK(std::count_if(std::begin(flow),std::end(flow),[&](auto* id){return juce::String(id)==spec.id;})==1);
    auto* first=find(e,flow[0]);first->mouseDoubleClick(mouse(first,{5,5},2));
    for(size_t k=0;k<std::size(flow);++k)
    {
        auto* next=find(e,flow[(k+1)%std::size(flow)]);
        key(field(find(e,flow[k])),juce::KeyPress::tabKey);
        const bool ok=field(next)->isVisible() && !field(find(e,flow[k]))->isVisible();
        CHECK(ok);if(!ok){std::cout<<"  tab from "<<flow[k]<<" missed "<<flow[(k+1)%std::size(flow)]<<"\n";key(field(find(e,flow[k])),juce::KeyPress::escapeKey);next->mouseDoubleClick(mouse(next,{5,5},2));}
    }
    field(first)->keyPressed(juce::KeyPress(juce::KeyPress::tabKey,juce::ModifierKeys::shiftModifier,0));
    CHECK(field(find(e,"output"))->isVisible());key(field(find(e,"output")),juce::KeyPress::escapeKey);pairs(0);
    // Keyboard on a focused dial: Return types, Esc cancels with nothing sent, a digit opens the field holding it,
    // Delete resets, an arrow burst is one gesture; Esc drops focus; Space passes to the host.
    auto* mix=find(e,"mix");set(p,"mix",50);gestures={};
    CHECK(key(mix,juce::KeyPress::returnKey) && field(mix)->isVisible());key(field(mix),juce::KeyPress::escapeKey);CHECK(!field(mix)->isVisible());pairs(0);
    CHECK(key(mix,'7','7') && field(mix)->isVisible() && field(mix)->getText()=="7");key(field(mix),juce::KeyPress::returnKey);CHECK(get(p,"mix")==7);pairs(1);
    key(mix,juce::KeyPress::deleteKey);CHECK(get(p,"mix")==100);pairs(1);
    for(int i=0;i<3;++i)key(mix,juce::KeyPress::downKey);CHECK(std::abs(get(p,"mix")-97)<.01f);settle();pairs(1);
    CHECK(key(mix,juce::KeyPress::escapeKey) && !key(mix,juce::KeyPress::spaceKey));
    // Toggles: Return flips in one gesture. Choices: arrows and Home/End step, a burst is one gesture, ends stop.
    auto* freeze=find(e,"freeze");CHECK(key(freeze,juce::KeyPress::returnKey) && get(p,"freeze")==1);pairs(1);
    key(freeze,juce::KeyPress::returnKey);CHECK(get(p,"freeze")==0);pairs(1);CHECK(!key(freeze,juce::KeyPress::spaceKey));
    auto* trigger=find(e,"trigger:0");set(p,"trigger",0);gestures={};
    key(trigger,juce::KeyPress::rightKey),key(trigger,juce::KeyPress::rightKey),key(trigger,juce::KeyPress::rightKey);CHECK(get(p,"trigger")==2);settle();pairs(1);
    key(trigger,juce::KeyPress::homeKey);CHECK(get(p,"trigger")==0);settle();pairs(1);
    key(trigger,juce::KeyPress::endKey);CHECK(get(p,"trigger")==2);settle();pairs(1);
    // The cloud: a double-click above the timeline freezes, one gesture; a timeline drag scrubs position, one gesture.
    auto* cloud=find(e,"group:cloud");cloud->mouseDoubleClick(mouse(cloud,{50,50},2));CHECK(get(p,"freeze")==1);pairs(1);
    set(p,"freeze",0);set(p,"sizeSync",1);set(p,"position",0);gestures={};
    const float timeline=(float)(ch*11.5);
    cloud->mouseDown(mouse(cloud,{(float)(cw*40),timeline}));cloud->mouseDrag(mouse(cloud,{(float)(cw*60),timeline}));cloud->mouseUp(mouse(cloud,{(float)(cw*60),timeline}));
    CHECK(get(p,"position")>0);pairs(1);
    p.removeListener(&gestures);
    // The hint line: hovering fills it with the name and live value (and why a dimmed control is idle); it reverts
    // 1.5 s after the pointer leaves. Dimmed controls look dimmed and still take edits.
    const auto shot=[&](juce::Component* c){timer.timerCallback();return pixels(e.createComponentSnapshot(e.getLocalArea(c,c->getLocalBounds()),true,1));};
    auto* header=find(e,"group:header");
    const auto top=[&]{timer.timerCallback();return pixels(e.createComponentSnapshot(header->getBounds().withHeight(juce::roundToInt(ch*5)),true,1));};
    struct Idle { const char* dial; Settings idle, active; };
    for(const Idle& d:{Idle{"density",{{"trigger",1}},{{"trigger",0}}},Idle{"reverb",{{"reverbOn",0}},{{"reverbOn",1}}},
                       Idle{"centre",{{"band",0},{"spectra",0}},{{"band",40},{"spectra",30}}}})
    {
        auto* dial=find(e,d.dial);set(p,d.active);
        const auto plain=top(),lit=shot(dial);set(p,d.idle);
        const auto dimmed=shot(dial);CHECK(dimmed!=lit && top()==plain);
        const float before=get(p,d.dial);key(dial,juce::KeyPress::upKey);CHECK(get(p,d.dial)!=before);
        pumpUntil([&]{return !dynamic_cast<juce::Timer*>(dial)->isTimerRunning();});
        e.mouseEnter(mouse(dial,{5,5}));const auto idleHint=top();CHECK(idleHint!=plain);
        set(p,d.active);const auto activeHint=top();CHECK(activeHint!=idleHint && activeHint!=plain);
        key(dial,juce::KeyPress::upKey);CHECK(top()!=activeHint); // the value in the hint is live
        pumpUntil([&]{return !dynamic_cast<juce::Timer*>(dial)->isTimerRunning();});
        e.mouseExit(mouse(dial,{5,5}));CHECK(top()!=plain);
        juce::Thread::sleep(1600);set(p,d.idle);CHECK(top()==plain);set(p,d.active);
    }
    // Repaints: an idle tick invalidates nothing; a meter, the held note and a cloud frame each invalidate only their
    // own cells; none of these ticks allocates.
    auto* capture=new RepaintCapture(e);e.setCachedComponentImage(capture);
    juce::Image image(juce::Image::RGB,e.getWidth(),e.getHeight(),true);capture->consume(image,1);
    const auto tick=[&]{const int before=audioAllocations;onAudioThread=true;timer.timerCallback();onAudioThread=false;
        const int n=audioAllocations-before;audioAllocations=before;return n;};
    const auto area=e.getWidth()*e.getHeight();
    CHECK(tick()==0 && capture->pending.isEmpty());
    for(int c:{0,2})
    {
        p.feed.meter[(size_t)c]=p.feed.meter[(size_t)c]>.1f?0.0f:.2f;const int n=tick();
        CHECK(n==0 && !capture->pending.isEmpty() && capture->pending.getWidth()*capture->pending.getHeight()<area/200);
        if(n)std::cout<<"  meter tick allocated "<<n<<"\n";
        capture->consume(image,1);
    }
    p.feed.note=p.feed.note==67?60:67;CHECK(tick()==0 && !capture->pending.isEmpty() && capture->pending.getWidth()*capture->pending.getHeight()<area/200);
    capture->consume(image,1);
    std::array<float,3> meters;for(int c=0;c<3;++c)meters[(size_t)c]=p.feed.meter[(size_t)c];
    const int note=p.feed.note;
    {Run r;r.offset=48000;run(p,4800,512,r);}
    for(int c=0;c<3;++c)p.feed.meter[(size_t)c]=meters[(size_t)c];
    p.feed.note=note;
    const int n=tick();if(n)std::cout<<"  cloud tick allocated "<<n<<"\n";
    CHECK(n==0 && !capture->pending.isEmpty() && e.getLocalArea(cloud,cloud->getLocalBounds()).expanded(2).contains(capture->pending));
    capture->consume(image,1);
    // Sizes saved by 0.1.0 (1024-px units, any showMacros) reopen at the same zoom of the v6 window, clamped to 50–200%.
    for(auto [stored,width]:std::initializer_list<std::pair<int,int>>{{0,905},{512,453},{1024,905},{1536,1358},{2048,1810},{4000,1810}})
        for(const char* macros:{"0","1","banana"})
        {
            Proc fresh,old;
            load(old,blob("<SILT stateVersion=\"1\" showMacros=\""+juce::String(macros)+"\" editorWidth=\""+juce::String(stored)+"\"/>"));
            std::unique_ptr<juce::AudioProcessorEditor> reopened(old.createEditor());
            CHECK(params(old)==params(fresh) && reopened->getWidth()==width && reopened->getHeight()==juce::roundToInt(width*836.0/905));
            CHECK(find(*reopened,"motion")->isVisible() && find(*reopened,"chaos")->isVisible());
        }
    e.setSize(1810,1672);CHECK(p.editorWidth==2048);
    // --screenshot-v6 draws the mockup's own size: 905 x 836 at 1x, 1809 x 1673 at 2x.
    for(float scale:{1.0f,2.0f})
    {
        const auto image=snapshot(100,false,scale,true);
        CHECK(image.getWidth()==(scale==1?905:1809) && image.getHeight()==(scale==1?836:1673));
    }
}
