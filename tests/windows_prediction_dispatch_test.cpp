// Phase-one prediction dispatch protocol 171, D/E timer and F notification paths.
// Run each mode in its own empty working directory with the six writable roots
// below redirected there. Keep the fixture executable next to data/.
// --sample, --smoke, --aba, --fallback, --lifecycle, --paired, --populated,
// --settings-change, --settings-final, --settings-boundary (synthetic files only).
// Isolated QPC observations. Adapted from windows/phrase_association_tsf_test.cpp.
// No desktop UI, native TSF registration, system clipboard, observer or physical keys.
// Production timer delivery only. No manual WM_TIMER, due edits or timer tuning.
#ifndef WANGSHU_ISOLATED_TSF_HOST
#error Require the isolated synthetic TSF host
#endif
#ifdef WANGSHU_NEXT_WORD_DEV
#error This measurement must not load a real prediction model
#endif
#define main unused_generic_fixture_main
#include "tsf_edit_test.cpp"
#undef main
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <iostream>
#include <vector>
#include <stdexcept>

struct WindowsPersonalTestAccess {
    using Enhance = wangshu::PredictionTask::Enhance;
    using Calls = std::shared_ptr<std::atomic<unsigned>>;
    static Enhance synthetic(Calls calls = {}) {
        return [calls](const auto& base, const auto&, const auto&, auto&) {
            if (calls) ++*calls;
            auto enhanced = base;
            enhanced.insert(enhanced.begin()+1, {"市场", "模型下一词", 0});
            return enhanced;
        };
    }
    static void install(TextService* s, const std::wstring& path, bool en) {
        s->personalStore = std::make_unique<wangshu::WindowsPersonalStore>(path);
        s->chinese = !en;
        if (!en) provider(s, synthetic());
    }
    struct Copy {
        std::function<void()> deliver;
        std::weak_ptr<PredictionMailbox> mailbox;
        WPARAM id = 0;
    };
    static Copy copyForTest(TextService* s) {
        // Use the real factory on an independent request. The live generation,
        // wake ID, deadline and callback are untouched. No OS hook or pointer payload.
        if (!s->predictionMailbox || !s->predictionRequest) return {};
        const auto live = s->predictionRequest->wakeId;
        TextService::PredictionRequest probe{};
        auto notify = s->predictionWakeup(probe);
        if (!live || !notify || !probe.wakeId || probe.wakeId == live ||
            live != s->predictionRequest->wakeId) return {};
        return {std::move(notify), s->predictionMailbox, probe.wakeId};
    }
    static std::wstring storePath(TextService* s){return s->personalStore->path();}
    static bool inTime(TextService* s){
        return s->predictionRequest && GetTickCount64()<=s->predictionRequest->expires;
    }
    static HWND window(TextService* s){return s->predictionWindow;}
    static bool pending(TextService* s){return !!s->predictionRequest;}
    static void provider(TextService* s,wangshu::PredictionTask::Enhance fn){
        s->predictionProvider={std::move(fn),{}};
    }
    static auto identity(TextService* s){return std::shared_ptr<const void>(s->predictionRequest);}
    static bool obsolete(TextService* s){
        for(const auto& row:s->builtinCandidates)if(row.text=="旧标记")return true;
        return false;
    }
    static bool work(TextService* s){return !!s->predictionWork;}
    static bool belongs(TextService* s,Context* c){
        return s->calculationTarget==c && s->calculationPosition &&
            s->calculationPosition->text==c->doc.value &&
            static_cast<LONG>(s->calculationPosition->caret)==c->doc.cursor;
    }
    static bool enhanced(TextService* s){
        const auto& v=s->builtinCandidates;
        return v.size()>1 && v[1].text=="市场" && v[1].annotation=="模型下一词";
    }
};
namespace timer_fixture {
using A=WindowsPersonalTestAccess;
using T=long long;
static T hz=0;
static T stamp(){
    LARGE_INTEGER x{};
    if(!QueryPerformanceCounter(&x))throw std::runtime_error("QPC");
    return x.QuadPart;
}
static T us(T ticks){return ticks*1000000/hz;}
static T interval(T ms){return ms*hz/1000;}
static void require(bool yes,const char* reason){if(!yes)throw std::runtime_error(reason);}
static void isolated(){
    namespace fs=std::filesystem;
    auto here=fs::canonical(fs::current_path());
    require(here!=here.root_path() && fs::is_empty(here), "empty private working directory required");
    for(const wchar_t* key:{L"LOCALAPPDATA",L"APPDATA",L"HOME",L"USERPROFILE",L"TMP",L"TEMP"}){
        wchar_t value[32768]{};
        DWORD n=GetEnvironmentVariableW(key,value,32768);
        require(n&&n<32768&&fs::canonical(value)==here,"redirected data required");
    }
}
struct Event {
    const char* language;
    const char* series;
    int index;
    int gap;
    T started=0,elapsed=0,first=-1,work=-1,base=-1,extra=-1,dispatch=0;
    int polls=0,reads=0,seen=0,done=0,timeout=0,writes=0;
    int ready=0,dropped=0;
    WPARAM savedW=0;
    LPARAM savedL=0;
    void print(T previous)const{
        std::cout<<language<<','<<series<<','<<index<<','<<gap<<','<<(previous?us(started-previous):-1)
                 <<','<<elapsed<<','<<first<<','<<work<<','<<base<<','<<extra<<','<<dispatch
                 <<','<<polls<<','<<reads<<','<<seen<<','<<done<<','<<timeout<<','<<writes<<','<<ready<<','<<dropped<<"\n";
    }
};
// 16 x 16 distinct two-syllable terms. Explicit boundaries exercise v8.
// Seed before the measured part. Keep automatic learning off in all arms.
static void fillWeights(wangshu::LearningData& data) {
    static_assert(wangshu::LearningData::MaxEntries==256, "re-register the capacity protocol");
    struct Syllable { const char* key; const char* text; };
    const Syllable terms[] = {
        {"ba","八"},{"bi","比"},{"bo","波"},{"bu","布"},{"da","大"},{"di","地"},
        {"du","度"},{"fa","法"},{"fu","夫"},{"ga","嘎"},{"gu","古"},{"ha","哈"},
        {"hu","湖"},{"ji","机"},{"ju","句"},{"ka","卡"}
    };
    const auto now=wangshu::WindowsPersonalStore::learningNow();
    for (auto left : terms) for (auto right : terms)
        require(data.record(std::string(left.key)+"'"+right.key,
                            std::string(left.text)+right.text,now), "synthetic record");
}
struct Fixture {
    bool en;
    bool dropNotifications=false;
    TextService* s=new TextService;
    Manager* m=new Manager;
    Context* c=new Context;
    explicit Fixture(bool english, const wchar_t* suite=nullptr, bool local=true, bool populated=false):en(english){
        namespace fs=std::filesystem;
        auto room=fs::current_path()/(suite?suite:(en?L"timer-en":L"timer-zh"));
        require(fs::create_directory(room)&&fs::canonical(room)==room,"exclusive fixture path");
        wangshu::WindowsPersonalStore store((room/L"personal.json").wstring());
        wangshu::PersonalData seed;
        seed.phrases={{"","synthetic phrase"}};
        store.merge(seed);
        auto old=store.readLearningFresh();
        require(!old.fromBackup && !old.data.enabled && old.data.entries.empty(),"fresh store");
        store.modifyLearning(old.revision,[local,populated](wangshu::LearningData& x){
            x.builtinPredictions=local;
            x.cursorPredictions=true;
            x.phraseAssociations=false;
            if (populated) fillWeights(x);
        });
        const auto active=store.readLearningFresh();
        require(!active.fromBackup && active.data.builtinPredictions==local &&
                !active.data.phraseAssociations && active.data.cursorPredictions, "fixture settings");
        moduleHandle=GetModuleHandleW(nullptr);
        m->supportsUI=true;
        m->document=new DocumentManager(c);
        c->documentManager=m->document;
        c->supportsEditSink=false;
        require(SUCCEEDED(s->ActivateEx(m,409,TF_TMAE_UIELEMENTENABLEDONLY)),"fixture activation");
        A::install(s,store.path(),en);
        require(!c->editSink,"observer must be disabled");
    }
    ~Fixture(){s->Deactivate();s->Release();c->Release();m->Release();}
    void text(bool alternate){
        c->doc.value=en?(alternate?L"THE WEA":L"THE WEATH"):L"竞争对手的价格远低于";
        c->doc.cursor=static_cast<LONG>(c->doc.value.size());
        c->doc.selectionEnd=-1;
    }
    bool appears(UINT index,const wchar_t* expected){
        if(!m->element)return false;
        ITfCandidateListUIElementBehavior* view=nullptr;
        auto status=m->element->QueryInterface(IID_ITfCandidateListUIElementBehavior,
                                               reinterpret_cast<void**>(&view));
        if(FAILED(status)||!view)return false;
        BSTR value=nullptr;
        auto result=view->GetString(index,&value);
        view->Release();
        const bool ok=SUCCEEDED(result)&&value&&std::wstring_view(value,SysStringLen(value))==expected;
        SysFreeString(value);
        return ok;
    }
    void dispatch(Event& e,HWND window){
        MSG msg{};
        const bool signal=!!PeekMessageW(&msg,window,PredictionReady,PredictionReady,PM_REMOVE);
        if(!signal && !PeekMessageW(&msg,window,WM_TIMER,WM_TIMER,PM_REMOVE))return;
        require(msg.hwnd==window && (signal?msg.message==PredictionReady:
            (msg.message==WM_TIMER && msg.wParam==PredictionTimer)),"foreign signal");
        auto arrived=stamp();
        if(signal){
            ++e.ready;
            if(!e.savedW&&!e.savedL){e.savedW=msg.wParam;e.savedL=msg.lParam;}
            if(dropNotifications){++e.dropped;return;}
        }else{
            if(e.first<0)e.first=us(arrived-e.started);
            ++e.polls;
        }
        DispatchMessageW(&msg);
        auto end=stamp();
        e.dispatch+=us(end-arrived);
        if(e.work<0&&A::work(s))e.work=us(end-e.started);
        require(!A::obsolete(s),"retired generation became available");
        if(m->element){
            require(A::belongs(s,c),"wrong snapshot");
            if(e.base<0)e.base=us(end-e.started);
            if(e.extra<0&&A::enhanced(s))e.extra=us(end-e.started);
        }
    }
    void pump(Event& e,T stop,bool continuous,bool untilBase=false,bool untilWork=false){
        auto window=A::window(s);
        require(window&&GetWindowThreadProcessId(window,nullptr)==GetCurrentThreadId(),"private message window");
        for(;;){
            auto remaining=stop-stamp();
            if(remaining<=0 || (!continuous&&!A::pending(s)) || (untilBase&&e.base>=0)||(untilWork&&e.work>=0))break;
            DWORD budget=static_cast<DWORD>(us(remaining)/1000);
            // No spin wait or resolution request. Record actual inter-key delays,
            // including late wakes instead of silently assigning the target gaps.
            auto result=MsgWaitForMultipleObjectsEx(0,nullptr,budget?budget:1,QS_TIMER|QS_POSTMESSAGE,MWMO_INPUTAVAILABLE);
            require(result!=WAIT_FAILED,"message wait");
            if(stamp()>=stop)break;
            if(result==WAIT_OBJECT_0)dispatch(e,window);
        }
    }
    void request(Event& e,bool mid,bool local=true){
        text(mid && e.index%2==0);
        auto before=c->fullReads;
        ScriptedKeyboardState keys;
        BOOL eaten=TRUE;
        e.started=stamp();
        auto hr=s->OnTestKeyUp(c,en?'H':VK_END,0,&eaten);
        e.elapsed=us(stamp()-e.started);
        require(SUCCEEDED(hr)&&!eaten&&A::pending(s)==local&&!m->element,"release or stale list");
        if(local)pump(e,e.started+interval(mid?e.gap:1350),mid);
        e.reads=c->fullReads-before;
        e.done=!A::pending(s);
        e.seen=m->element!=nullptr;
        e.timeout=!mid&&!e.done;
        e.writes=c->doc.textWrites;
        require(!e.writes&&!c->doc.textAttempts&&c->queued.empty(),"unexpected edit");
        if(e.seen){
            require(A::belongs(s,c),"stale delivery");
            if(!mid)require(appears(0,en?L"ER":L"是"),"unexpected candidate");
            if(!en&&e.extra>=0)require(appears(1,L"市场"),"enhancement missing");
        }
    }
};
// Safety-only paths. All posted messages target our own message-only HWND.
struct Gate {
    std::atomic<int> started{0},ended{0},cancelled{0};
    std::atomic<bool> armed{false},release{false},expired{false};
};
static void submit(Fixture& f,Event& e){
    f.text(false);
    ScriptedKeyboardState keys;
    BOOL eaten=TRUE;
    e.started=stamp();
    require(SUCCEEDED(f.s->OnTestKeyUp(f.c,VK_END,0,&eaten))&&!eaten&&
            A::pending(f.s)&&!f.m->element,"same-text request");
}
static void stale(Fixture& f,Event& current,WPARAM w,LPARAM l){
    auto window=A::window(f.s);
    auto claim=A::identity(f.s);
    auto reads=f.c->fullReads;
    auto receipts=current.ready;
    auto updates=f.m->begins+f.m->ends+f.m->updates;
    require(window && GetWindowThreadProcessId(window,nullptr)==GetCurrentThreadId(),"signal destination");
    require(PostMessageW(window,PredictionReady,w,l),"post private synthetic notification");
    f.dispatch(current,window);
    require(current.ready==receipts+1 && A::identity(f.s)==claim && f.c->fullReads==reads &&
            f.m->begins+f.m->ends+f.m->updates==updates && !f.c->doc.textAttempts &&
            !A::obsolete(f.s),"obsolete signal affected current request");
}
static std::shared_ptr<Gate> blockFirst(Fixture& f) {
    auto state=std::make_shared<Gate>();
    A::provider(f.s,[state](const auto& base,const auto&,const auto&,wangshu::PredictionTask::Cancellation& token){
        auto generation=++state->started;
        auto result=base;
        if(generation==1){
            if(!token.attach(state.get(),[](void* opaque){++static_cast<Gate*>(opaque)->cancelled;})){
                state->expired=true;
                return result;
            }
            state->armed=true;
            auto stop=GetTickCount64()+3000;
            while(!state->release.load() && GetTickCount64()<stop)Sleep(1);
            if(!state->release.load() || !token.cancelled())state->expired=true;
            token.detach();
        }
        result.insert(result.begin()+1,{generation==1?"旧标记":"市场","模型下一词",0});
        ++state->ended;
        return result;
    });
    return state;
}
static void replay(){
    Fixture f(false);
    auto state=blockFirst(f);
    Event old{"zh","old",0,0},fresh{"zh","new",1,0};
    submit(f,old);
    auto retired=A::identity(f.s);
    f.pump(old,old.started+interval(1200),false,true);
    auto timeout=stamp()+interval(130);
    while(!state->armed.load()&&stamp()<timeout)Sleep(1);
    require(old.base>=0&&f.appears(0,L"是")&&state->armed.load()&&A::pending(f.s),
            "first model did not enter");
    require(old.ready>0 && (old.savedW || old.savedL),"no nonzero completion id to replay");
    submit(f,fresh);
    require(state->cancelled==1&&retired!=A::identity(f.s),"missing replacement cancellation");
    stale(f,fresh,0,0);
    stale(f,fresh,old.savedW,old.savedL);
    f.pump(fresh,fresh.started+interval(1200),false,true);
    require(fresh.base>=0&&A::pending(f.s)&&f.appears(0,L"是")&&!A::enhanced(f.s)&&
            !A::obsolete(f.s)&&state->started==1,"old generation escaped before release");
    // First query deliberately returns an obsolete choice AFTER newer base.
    // Cancellation must retire it and allow generation two to acquire the slot.
    state->release=true;
    f.pump(fresh,stamp()+interval(1200),false);
    require(state->started==2&&state->ended==2&&state->cancelled==1&&!state->expired.load(),
            "timed-out or duplicated enhancement");
    require(!A::pending(f.s)&&fresh.extra>=0&&f.appears(1,L"市场")&&A::belongs(f.s,f.c),
            "fresh enhancement missing");
    // Drain any notification that was still in transit at the fallback tick.
    f.pump(fresh,stamp()+interval(40),true);
    stale(f,fresh,old.savedW,old.savedL);
    stale(f,fresh,0,0);
    require(f.appears(1,L"市场")&&!f.c->doc.textAttempts&&!A::obsolete(f.s),"late replacement");
    std::cout<<"PASS ABA same-text/caret starts=2 returns=2 cancelled=1 empty=2 obsolete=2 writes=0\n";
}
static void fallback(){
    Fixture f(false);
    f.dropNotifications=true;
    Event e{"zh","fallback",0,0};
    f.request(e,false);
    require(e.dropped>=2&&e.ready==e.dropped&&e.polls>=3&&e.done&&e.seen&&e.base>=0&&
            e.extra>=0&&f.appears(1,L"市场")&&!e.writes,"timer fallback not established");
    std::cout<<"PASS fallback dropped="<<e.dropped<<" polls="<<e.polls<<" baseUs="<<e.base
             <<" extraUs="<<e.extra<<" writes="<<e.writes<<"\n";
}

// A callback may already be copied when cancellation is observed. Force that
// ordering without retaining a TSF object, changing the clock or relying on
// Windows to recycle a numeric handle in this test.
static void lifecycle() {
    A::Copy late;
    HWND retired = nullptr;
    std::shared_ptr<Gate> held;
    MSG msg{};
    {
        Fixture f(false, L"timer-retired");
        held = blockFirst(f);
        Event first{"zh","retired",0,0};
        submit(f, first);
        f.pump(first, first.started+interval(1200), false, true);
        const auto limit = stamp()+interval(130);
        while (!held->armed.load() && stamp()<limit) Sleep(1);
        require(first.base>=0 && A::pending(f.s) && held->armed.load(), "first job did not start");
        retired = A::window(f.s);
        late = A::copyForTest(f.s);
        require(late.deliver && !late.mailbox.expired(), "missing notification copy");
        late.deliver();
        require(PeekMessageW(&msg,retired,PredictionReady,PredictionReady,PM_REMOVE) &&
                msg.wParam==late.id && !msg.lParam, "live copy positive control");
        require(!f.c->doc.textAttempts, "old edit");
    }
    require(held->cancelled==1 && !held->ended && objectCount==0 && !predictionWindowCount &&
            !IsWindow(retired), "old service or dispatch window still alive");

    Fixture current(false, L"timer-replacement");
    Event next{"zh","new",1,0};
    submit(current, next);
    auto target = A::window(current.s);
    require(target && GetWindowThreadProcessId(target,nullptr)==GetCurrentThreadId(), "new window");
    const auto owner = A::identity(current.s);
    const auto reads = current.c->fullReads;
    // Positive and negative controls on a live HWND, so a dead handle alone
    // cannot explain why telling a revoked mailbox to notify is ineffectual.
    PredictionMailbox testMailbox(target);
    testMailbox.notify(late.id);
    require(PeekMessageW(&msg,target,PredictionReady,PredictionReady,PM_REMOVE) &&
            msg.wParam==late.id && !msg.lParam, "mailbox positive control");
    testMailbox.revoke();
    testMailbox.notify(late.id);
    late.deliver();
    late.deliver = {};
    held->release = true;
    const auto limit = stamp()+interval(500);
    while ((!held->ended || !late.mailbox.expired()) && stamp()<limit) Sleep(1);
    require(held->started==1 && held->ended==1 && held->cancelled==1 && !held->expired &&
            late.mailbox.expired(), "retired task did not finish and release its mailbox");
    require(!PeekMessageW(&msg,target,PredictionReady,PredictionReady,PM_REMOVE) &&
            A::identity(current.s)==owner && current.c->fullReads==reads &&
            !current.m->element && !current.c->doc.textAttempts, "retired callback reached replacement");
    stale(current, next, late.id, 0);
    current.pump(next, next.started+interval(1350), false);
    require(!A::pending(current.s) && next.base>=0 && next.extra>=0 &&
            current.appears(1,L"市场") && !current.c->doc.textAttempts, "replacement did not deliver");
    std::cout << "PASS lifecycle revoked=1 late=1 new=1 writes=0 handleReused=" << (target==retired) << "\n";
}

static void csvHeader() {
    std::cout << "language,series,index,targetGapMs,actualGapUs,keyUs,firstTimerUs,baseWorkObservedUs,"
                 "baseUs,mockEnhancementUs,dispatchUs,timers,getStartCalls,seen,done,timeout,writes,"
                 "readySignals,suppressed\n";
}

// Protocol 171. One initial ABBA block excluded from 40 warm ABBA blocks
// per language. Both arms keep local predictions on. Only the optional
// synthetic provider varies. English is an ineligible negative control.
// C runs separately with both switches off. Compare B to A, never to C.
// Timing gates describe these observations, not deterministic unit tests.
// Extra columns are exclusive to --populated. Reopen before and after each
// measured series, not inside the latency loop. Compare the full revision.
struct Population {
    std::string revision;
    size_t entries=0;
    bool version8=false;
    explicit Population(Fixture& f, bool enabled) {
        if (!enabled) return;
        auto snap=wangshu::WindowsPersonalStore(A::storePath(f.s)).readLearningFresh();
        entries=snap.data.entries.size();
        version8=snap.version8;
        require(entries==256 && version8 && !snap.usesRollback && !snap.fromBackup &&
                !snap.data.enabled, "full weights not loaded");
        revision=std::move(snap.revision);
    }
    void prefix() const {
        if (!revision.empty()) std::cout << entries << ',' << version8 << ',';
    }
    void verify(Fixture& f) const {
        if (!revision.empty())
            require(wangshu::WindowsPersonalStore(A::storePath(f.s)).readLearningFresh().revision==revision,
                    "weights changed during measurement");
    }
};
static int paired(bool populated) {
    constexpr int blocks=40;
    if (populated) std::cout << "entries,v8,";
    std::cout << "block,slot,arm,localEnabled,syntheticConfigured,eligible,syntheticCalls,";
    csvHeader();
    int misses=0, violations=0;
    for (bool en : {true,false}) {
        const char* lang=en?"en":"zh";
        std::vector<T> keys[2],handoffs[2];
        {
            Fixture f(en,nullptr,true,populated);
            Population weights(f,populated);
            auto calls=std::make_shared<std::atomic<unsigned>>(0);
            T previous=0;
            for (int block=0; block<=blocks; ++block) {
                for (int slot=0; slot<4; ++slot) {
                    const bool enabled=slot==1 || slot==2;
                    const bool eligible=enabled && !en;
                    A::provider(f.s, enabled?A::synthetic(calls):A::Enhance{});
                    calls->store(0);
                    Event e{lang,block?"warm":"initial",block*4+slot,0};
                    f.request(e,false);
                    const unsigned count=calls->load();
                    const bool missing=count!=static_cast<unsigned>(eligible) || !e.done || !e.seen || e.base<0 || (eligible && e.extra<0);
                    if (missing) ++misses;
                    weights.prefix();
                    std::cout << block << ',' << slot << ',' << (enabled?'B':'A') << ",1,"
                              << enabled << ',' << eligible << ',' << count << ',';
                    e.print(previous);
                    previous=e.started;
                    require(count<=1 && (eligible || (!count && e.extra<0)), "unexpected synthetic callback");
                    require(misses<3, "paired delivery failure");
                    if (block) {
                        keys[enabled].push_back(e.elapsed);
                        handoffs[enabled].push_back(e.base<0?1350000:e.base);
                    }
                }
            }
            weights.verify(f);
        }
        const auto p95=[](std::vector<T> values) {
            require(values.size()==80, "paired denominator");
            std::sort(values.begin(),values.end());
            return values[75];
        };
        const T a=p95(keys[0]), b=p95(keys[1]), x=p95(handoffs[0]), y=p95(handoffs[1]);
        const bool keyOk=b*10<=a*11, deliveryOk=x<=80000 && y<=80000;
        if (!keyOk || !deliveryOk) ++violations;
        std::cerr << "paired " << lang << " ABBA blocks=40 keyAUs=" << a << " keyBUs=" << b
                  << " baseAUs=" << x << " baseBUs=" << y << " keyWithin10=" << keyOk
                  << " baseWithin80=" << deliveryOk << " synthetic provider only\n";
        {
            Fixture f(en,en?L"timer-en-disabled":L"timer-zh-disabled",false,populated);
            Population weights(f,populated);
            A::provider(f.s,{});
            T previous=0;
            for (int i=0; i<=blocks*2; ++i) {
                Event e{lang,i?"warm":"initial",i,0};
                f.request(e,false,false);
                require(!e.reads && !e.seen && e.done && !e.writes, "disabled query side effect");
                weights.prefix();
                std::cout << i << ",0,C,0,0,0,0,";
                e.print(previous);
                previous=e.started;
            }
            weights.verify(f);
        }
    }
    std::cerr << "paired qpcHz=" << hz << " missing=" << misses << " gateMisses=" << violations << "\n";
    return misses || violations ? 1 : 0;
}

// Change only files in the exclusive fixture. For the same-metadata tests,
// neither the file ID, times used in a revision, nor the length may change.
// An explicit forget of a missing term supplies a real same-byte replacement.
using Store=wangshu::WindowsPersonalStore;
using Snapshot=wangshu::LearningSnapshot;
using FileInfo=BY_HANDLE_FILE_INFORMATION;
struct SettingsFile {
    HANDLE handle=INVALID_HANDLE_VALUE;
    FileInfo info{};
    SettingsFile(const std::wstring& path,DWORD access,DWORD creation=OPEN_EXISTING) {
        namespace fs=std::filesystem;
        const fs::path p(path);
        const auto room=p.parent_path();
        require(room.parent_path()==fs::current_path() && fs::canonical(room)==room &&
                (p.filename()==L"personal.json.learning-v1.json" ||
                 p.filename()==L"personal.json.learning-v1.json.rollback-v8.json" ||
                 (p.filename()==L"personal.json" && creation==OPEN_EXISTING && access==GENERIC_READ)),
                "not a local fixture file");
        handle=CreateFileW(path.c_str(),access|FILE_READ_ATTRIBUTES,0,nullptr,creation,
                           FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        require(handle!=INVALID_HANDLE_VALUE,"open settings fixture");
        if (!GetFileInformationByHandle(handle,&info) || info.nNumberOfLinks!=1 ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))) {
            CloseHandle(handle);
            throw std::runtime_error("unexpected synthetic file type");
        }
    }
    ~SettingsFile(){CloseHandle(handle);}
    SettingsFile(const SettingsFile&)=delete;
    SettingsFile& operator=(const SettingsFile&)=delete;
};
static void writeFixture(const std::wstring& path, const std::string& bytes, bool create) {
    SettingsFile file(path,GENERIC_WRITE,create?CREATE_NEW:OPEN_EXISTING);
    DWORD written=0;
    require(!bytes.empty() && bytes.size()<=wangshu::LearningData::MaxBytes &&
            !file.info.nFileSizeHigh && file.info.nFileSizeLow==(create?0:bytes.size()) &&
            WriteFile(file.handle,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr) &&
            written==bytes.size(),"write isolated fixture");
}
static void checkIdentity(const std::wstring& path, const FileInfo& prior, bool replaced) {
    {
        SettingsFile file(path,FILE_WRITE_ATTRIBUTES);
        require(SetFileTime(file.handle,&prior.ftCreationTime,nullptr,&prior.ftLastWriteTime),
                "match settings timestamps");
    }
    auto now=SettingsFile(path,0).info;
    const bool sameId=prior.nFileIndexHigh==now.nFileIndexHigh && prior.nFileIndexLow==now.nFileIndexLow;
    require(sameId!=replaced && prior.dwVolumeSerialNumber==now.dwVolumeSerialNumber &&
            CompareFileTime(&prior.ftCreationTime,&now.ftCreationTime)==0 &&
            CompareFileTime(&prior.ftLastWriteTime,&now.ftLastWriteTime)==0 &&
            now.nFileSizeLow==prior.nFileSizeLow && now.nFileSizeHigh==prior.nFileSizeHigh,
            "settings identity control");
}

enum class Change { Stable, Disable, Damage, Edit, Replace, AddRecovery, EditRecovery };
static Snapshot seedSettings(Store& store, Change change) {
    auto old=store.readLearningFresh();
    auto snap=store.modifyLearning(old.revision,[change](wangshu::LearningData& data){
        const auto now=Store::learningNow();
        data.record("xian","先",now);
        if (change==Change::EditRecovery) data.record("xi'an","西安",now);
    });
    if (change==Change::EditRecovery) {
        require(snap.version8,"v8 seed");
        store.prepareLearningRollback(snap.revision);
        snap=store.readLearningFresh();
    }
    require(!snap.version8 && !snap.fromBackup && snap.data.builtinPredictions &&
            snap.usesRollback==(change==Change::EditRecovery) &&
            snap.data.entries.size()==(snap.usesRollback?2u:1u),"settings seed");
    return snap;
}
static void changeSettings(Store& store, const Snapshot& old, Change change) {
    const auto primary=store.learningPath();
    const auto recovery=primary+L".rollback-v8.json";
    const auto original=Store::readExternal(primary);
    auto data=old.data;
    switch (change) {
    case Change::Stable:
        require(store.readLearningFresh().revision==old.revision,"stable control");
        return;
    case Change::Disable:
        store.modifyLearning(old.revision,[](auto& settings){settings.builtinPredictions=false;});
        break;
    case Change::Damage: {
        auto broken=original;
        broken.at(0)='!';
        writeFixture(primary,broken,false);
        require(Store::readExternal(primary)==broken,"corruption not staged");
        break;
    }
    case Change::Edit:
    case Change::EditRecovery: {
        const auto& path=change==Change::Edit?primary:recovery;
        auto meta=SettingsFile(path,0).info;
        auto content=Store::readExternal(path);
        require(content==data.serialize(old.usesRollback),"synthetic canonical input");
        data.entries.back().count=2;
        auto changed=data.serialize(old.usesRollback);
        require(content!=changed && content.size()==changed.size(),"same-length edit");
        writeFixture(path,changed,false);
        checkIdentity(path,meta,false);
        require(Store::readExternal(path)==changed,"same-length readback");
        break;
    }
    case Change::Replace: {
        auto meta=SettingsFile(primary,0).info;
        store.forgetLearning(old.revision,"wu","无");
        checkIdentity(primary,meta,true);
        require(Store::readExternal(primary)==original,"replacement content");
        break;
    }
    case Change::AddRecovery:
        data.record("xi'an","西安",Store::learningNow());
        writeFixture(recovery,data.serialize(true),true);
        break;
    }
    auto fresh=store.readLearningFresh();
    require(fresh.revision!=old.revision && fresh.fromBackup==(change==Change::Damage) &&
            fresh.data.builtinPredictions==(change!=Change::Disable),"generation not changed");
    if (change==Change::AddRecovery || change==Change::EditRecovery)
        require(!fresh.version8 && fresh.usesRollback && fresh.data.entries.size()==2 &&
                fresh.data.entries.back().key=="xi'an" && Store::readExternal(primary)==original,
                "rollback projection changed main file");
    if (change==Change::Edit || change==Change::EditRecovery)
        require(fresh.data.entries.back().count==2,"changed bytes missed");
}

enum class Edge { Request, Worker, Reread, Extra, Click, Queue, InsertQuery, Final };
static HRESULT choose(Fixture& f, UINT index) {
    ITfCandidateListUIElementBehavior* ui=nullptr;
    require(f.m->element && SUCCEEDED(f.m->element->QueryInterface(
           IID_ITfCandidateListUIElementBehavior,reinterpret_cast<void**>(&ui))) && ui,
           "synthetic list interface");
    const auto selection=ui->SetSelection(index);
    const auto result=SUCCEEDED(selection)?ui->Finalize():selection;
    ui->Release();
    require(SUCCEEDED(selection),"list selection");
    return result;
}

// For each edge, the unchanged control must really append. A replacement
// must block the old action even when prediction stays enabled. Reopen an
// independent store to avoid priming any service-local cache from the test.
static bool settingsCase(Edge edge, Change change, const wchar_t* suite) {
    Fixture f(false,suite);
    Store store(A::storePath(f.s));
    auto old=seedSettings(store,change);
    const bool stable=change==Change::Stable;
    const bool extra=edge==Edge::Extra;
    if (!extra) A::provider(f.s,{});
    Event e{"zh","settings",0,0};
    submit(f,e);
    const auto text=f.c->doc.value;
    const auto caret=f.c->doc.cursor;
    const auto deadline=e.started+interval(1350);
    const bool before=edge==Edge::Request || edge==Edge::Worker || edge==Edge::Reread;
    if (edge==Edge::Worker || edge==Edge::Reread) {
        f.pump(e,deadline,false,false,true);
        require(A::work(f.s) && A::inTime(f.s) && !f.m->element && f.c->fullReads>0,
                "worker stage not reached");
    } else if (!before) {
        f.pump(e,deadline,false,extra);
        require(f.appears(0,L"是") && !A::enhanced(f.s) && A::pending(f.s)==extra,
                "base not shown");
    }
    if (edge==Edge::Queue) {
        f.c->deferred=true;
        require(SUCCEEDED(choose(f,0)) && f.c->queued.size()==1 && !f.c->doc.textAttempts,
                "expected one queued edit");
    }
    const auto reads=f.c->fullReads;
    bool changed=false;
    int matchedEnds=0;
    auto apply=[&]{
        changeSettings(store,old,change);
        changed=true;
    };
    if (edge==Edge::Reread) {
        f.c->doc.onRead=[&]{
            // Keep exceptions out of COM and don't count a timeout as a denial.
            try { apply(); changed=A::inTime(f.s); } catch (...) { changed=false; }
        };
    } else if (edge==Edge::Final) {
        // After the insertion query, arm on the next snapshot's GetText.
        // Then observe two CompareEnd results at the original caret:
        // captureChecked's final selection and sameCaret's insertion range.
        // The result is already set by the synthetic host when called.
        f.c->beforeInsertionQuery=[&]{
            f.c->doc.onRead=[&]{
                f.c->doc.onEndpoint=[&](LONG a,LONG b,LONG x,LONG y){
                    if (a!=caret || b!=caret || x!=caret || y!=caret ||
                        ++matchedEnds!=2 || f.c->doc.textAttempts) return;
                    try { apply(); } catch (...) { changed=false; }
                };
            };
        };
    } else if (edge==Edge::InsertQuery) {
        f.c->beforeInsertionQuery=[&]{
            try { apply(); } catch (...) { changed=false; }
        };
    } else {
        apply();
        if (before || extra) require(A::inTime(f.s),"generation timed out before change");
    }
    if (before || extra) {
        f.pump(e,deadline,false);
        f.c->doc.onRead={};
        require(!A::pending(f.s) && changed && !f.c->doc.textAttempts,"mutation or dispatch missed");
        if (edge==Edge::Reread)
            require(f.c->fullReads>reads,"no settings mutation inside re-read");
        else if (!stable)
            require(f.c->fullReads==reads,"obsolete generation read context");
    }

    HRESULT result=E_ABORT;
    if (edge==Edge::Queue) {
        // Context::flush invokes the retained session without setting the
        // synthetic lock. Model the same grant as RequestEditSession so a
        // failed control cannot be explained by missing write ownership.
        require(!f.c->writeClient,"queued write already owned");
        f.c->writeClient=409;
        auto outcomes=f.c->flush();
        f.c->writeClient.reset();
        require(outcomes.size()==1,"queued edit lost");
        result=outcomes.front();
    } else if (!stable && before) {
        require(e.base<0 && !f.m->element && !f.m->begins,"published stale list");
    } else {
        if (extra) require((e.extra>=0)==stable && A::enhanced(f.s)==stable,"stale enhancement");
        if (stable || !extra || f.m->element) {
            const UINT index=extra && stable?1:0;
            require(f.appears(index,index?L"市场":L"是"),"expected list row");
            result=choose(f,index);
        }
    }
    const auto expected=stable ? text+(extra?L"市场":L"是") : text;
    const bool correct=changed && (SUCCEEDED(result)==stable) && f.c->queued.empty() &&
        f.c->doc.value==expected && f.c->doc.cursor==(stable?static_cast<LONG>(expected.size()):caret) &&
        f.c->doc.textAttempts==int(stable) && f.c->doc.textWrites==int(stable);
    if (edge==Edge::Final) {
        f.c->doc.onEndpoint={};
        require(changed && matchedEnds>=2,"post-query endpoint not reached");
        std::cout << (correct?"PASS":"FAIL") << ",changedAtEndpoint=2,writes=" << f.c->doc.textWrites
                  << ",attempts=" << f.c->doc.textAttempts << ",accepted=" << SUCCEEDED(result) << '\n';
    }
    return correct;
}
static const char* const changes[]={"stable","disabled","damaged","same-time","replacement","add-v8","edit-v8"};
static int settingsFinal() {
    int errors=0;
    for (int j=0;j<7;++j) {
        const auto suite=L"settings-final-"+std::to_wstring(j);
        std::cout << "post-query," << changes[j] << ',' << std::flush;
        if (!settingsCase(Edge::Final,static_cast<Change>(j),suite.c_str())) ++errors;
        require(!objectCount && !predictionWindowCount,"final settings lifecycle leak");
    }
    std::cout << "post-query cases=7 failed=" << errors << '\n';
    return errors ? 1 : 0;
}
static void settingsChange() {
    const char* stages[]={"request","worker","reread","extra","click","queue","insert-query"};
    unsigned pass=0;
    for (int i=0;i<7;++i) for (int j=0;j<7;++j) {
        const auto suite=L"settings-"+std::to_wstring(i)+L"-"+std::to_wstring(j);
        std::cout << stages[i] << ',' << changes[j] << ',' << std::flush;
        require(settingsCase(static_cast<Edge>(i),static_cast<Change>(j),suite.c_str()),
                "unexpected settings-bound insertion");
        require(!objectCount && !predictionWindowCount,"settings lifecycle leak");
        ++pass;
        std::cout << "PASS,writes=" << (j==0) << '\n';
    }
    std::cout << "PASS settings cases=" << pass << " unchanged=7 denied=42\n";
}

// Each case owns a fresh synthetic field and storage directory. The first
// pair checks starting work, independently of whether a result is displayed.
// A retained exclusive read handle models an inaccessible file. It never
// changes security attributes or touches the user's store.
enum class Boundary { Start, Enhance, PhraseShow, PhraseChoose, PhraseFinal };
enum class Mutation { Keep, Disable, Corrupt, Lock, ChangePhrase, LockPhrase };

static bool boundaryCase(Boundary stage, Mutation change, const wchar_t* suite) {
    const bool keep=change==Mutation::Keep;
    const bool start=stage==Boundary::Start;
    const bool enhance=stage==Boundary::Enhance;
    const bool phrase=!start && !enhance;
    const bool show=stage==Boundary::PhraseShow;
    Fixture f(false,suite);
    Store store(A::storePath(f.s));
    const auto primary=store.learningPath();
    auto seed=store.readLearningFresh();
    if (phrase) {
        seed=store.modifyLearning(seed.revision,[](auto& data){
            data.builtinPredictions=false;
            data.phraseAssociations=true;
        });
    }
    // Keep an enabled backup. Damage or unreadability cannot grant permission
    // via that backup even though the original setting there remains on.
    auto saved=store.modifyLearning(seed.revision,[](auto& data){
        data.record("xian","先",Store::learningNow());
    });
    auto manual=store.readFresh();
    require(!saved.fromBackup && saved.data.builtinPredictions==!phrase &&
            saved.data.phraseAssociations==phrase && !manual.fromBackup &&
            manual.data.phrases.size()==1 && manual.data.phrases.front().text=="synthetic phrase",
            "boundary seed");

    std::unique_ptr<SettingsFile> held;
    int events=0;
    bool verified=false;
    auto mutate=[&]() noexcept {
        if (++events!=1) return;
        try {
            switch (change) {
            case Mutation::Keep:
                verified=store.readLearningFresh().revision==saved.revision &&
                    store.readFresh().revision==manual.revision;
                break;
            case Mutation::Disable: {
                auto off=store.modifyLearning(saved.revision,[](auto& data){
                    data.builtinPredictions=false;
                    data.phraseAssociations=false;
                });
                verified=!off.fromBackup && !off.data.phraseAssociations &&
                    !off.data.builtinPredictions && off.revision!=saved.revision;
                break;
            }
            case Mutation::Corrupt:
            case Mutation::Lock: {
                if (change==Mutation::Corrupt) {
                    auto broken=Store::readExternal(primary);
                    broken.at(0)='!';
                    writeFixture(primary,broken,false);
                } else held=std::make_unique<SettingsFile>(primary,GENERIC_READ);
                try {
                    auto backup=store.readLearningFresh();
                    verified=backup.fromBackup && (phrase?backup.data.phraseAssociations:
                                                   backup.data.builtinPredictions);
                } catch (const std::exception&) { verified=change==Mutation::Lock; }
                break;
            }
            case Mutation::ChangePhrase: {
                auto updated=store.modify(manual.revision,[](auto& data){
                    data.phrases.at(0).text="synthetic replacement";
                });
                verified=!updated.fromBackup && manual.revision!=updated.revision &&
                    updated.data.phrases.at(0).text=="synthetic replacement";
                break;
            }
            case Mutation::LockPhrase:
                held=std::make_unique<SettingsFile>(store.path(),GENERIC_READ);
                try { verified=store.readFresh().fromBackup; }
                catch (const std::exception&) { verified=true; }
                break;
            }
            if (!phrase && !A::inTime(f.s)) verified=false;
        } catch (...) { verified=false; }
    };
    auto calls=std::make_shared<std::atomic<unsigned>>(0);
    A::provider(f.s,enhance?A::synthetic(calls):A::Enhance{});
    Event event{"zh","boundary",0,0};
    bool passed=false;
    const auto& doc=f.c->doc;
    if (!phrase) {
        if (start) f.c->doc.onRead=mutate;
        else f.m->onBegin=mutate;
        submit(f,event);
        const auto original=doc.value;
        f.pump(event,event.started+interval(1350),false);
        require(!A::pending(f.s) && doc.value==original && !doc.textAttempts &&
                (start || (event.work>=0 && f.m->begins>0)), "incomplete launch control");
        const bool visible=event.base>=0 && f.appears(0,L"是");
        if (start) {
            passed=keep ? event.work>=0 && visible :
                event.work<0 && event.base<0 && !f.m->begins && !f.m->element;
        } else {
            passed=keep ? visible && calls->load()==1 && event.extra>=0 && f.appears(1,L"市场") :
                !calls->load() && event.extra<0 && !A::enhanced(f.s);
        }
    } else {
        const std::wstring prefix=L"synthetic ";
        f.c->doc.value=prefix;
        f.c->doc.cursor=static_cast<LONG>(prefix.size());
        f.c->doc.selectionEnd=-1;
        if (show) {
            // The phrase is already computed when the publication snapshot
            // starts. Mutate within that second host read, before BeginUIElement.
            f.c->doc.onRangeRead=[&](LONG,LONG){
                if (f.c->fullReads==2 && !events) mutate();
            };
        }
        ScriptedKeyboardState keys;
        BOOL eaten=TRUE;
        require(SUCCEEDED(f.s->OnTestKeyUp(f.c,VK_END,0,&eaten)) && !eaten &&
                !A::pending(f.s) && !doc.textAttempts,"phrase release");
        const bool visible=f.appears(0,L"phrase");
        if (show) {
            f.c->doc.onRangeRead={};
            passed=(keep?visible:!f.m->element && !f.m->begins) && doc.value==prefix;
        } else {
            require(visible,"saved phrase not available");
            int checks=0;
            if (stage==Boundary::PhraseChoose) mutate();
            else {
                // Same post-query endpoint as --settings-final, now using
                // the explicit phrase and its independent source revision.
                f.c->beforeInsertionQuery=[&]{
                    f.c->doc.onRead=[&]{
                        f.c->doc.onEndpoint=[&](LONG a,LONG b,LONG x,LONG y){
                            if (a==doc.cursor && a==b && a==x && a==y &&
                                ++checks==2 && !doc.textAttempts) mutate();
                        };
                    };
                };
            }
            const auto result=choose(f,0);
            f.c->doc.onEndpoint={};
            const auto expected=keep?prefix+L"phrase":prefix;
            passed=(SUCCEEDED(result)==keep) && doc.value==expected &&
                doc.cursor==static_cast<LONG>(expected.size()) &&
                doc.textAttempts==int(keep) && doc.textWrites==int(keep);
        }
    }
    require(events==1 && verified && f.c->queued.empty(),"boundary stimulus not verified");
    std::cout << (passed?"PASS":"FAIL") << ",work=" << (event.work>=0)
              << ",calls=" << calls->load() << ",lists=" << f.m->begins
              << ",attempts=" << doc.textAttempts << ",writes=" << doc.textWrites << '\n';
    return passed;
}

static int settingsBoundary() {
    const char* stages[]={"start","enhance","phrase-show","phrase-choose","phrase-final"};
    const char* mutations[]={"stable","disable","corrupt","not-readable","change-phrase","phrase-not-readable"};
    int total=0, failures=0;
    for (int i=0;i<5;++i) for (int j=0;j<(i<2?4:6);++j) {
        const auto suite=L"boundary-"+std::to_wstring(i)+L"-"+std::to_wstring(j);
        std::cout << stages[i] << ',' << mutations[j] << ',' << std::flush;
        if (!boundaryCase(static_cast<Boundary>(i),static_cast<Mutation>(j),suite.c_str())) ++failures;
        ++total;
        require(!objectCount && !predictionWindowCount,"boundary lifecycle leak");
    }
    std::cout << "boundary cases=" << total << " failed=" << failures << '\n';
    return failures ? 1 : 0;
}

} // namespace timer_fixture

int main(int argc,char** argv){
    using namespace timer_fixture;
    try{
        if(argc!=2)return 2;
        const std::string mode=argv[1];
        if(mode!="--sample"&&mode!="--smoke"&&mode!="--aba"&&mode!="--fallback"&&
           mode!="--lifecycle"&&mode!="--paired"&&mode!="--populated"&&mode!="--settings-change"&&
           mode!="--settings-final"&&mode!="--settings-boundary")return 2;
        bool sample=std::string(argv[1])=="--sample";
        isolated();
        LARGE_INTEGER frequency{};
        require(QueryPerformanceFrequency(&frequency)&&frequency.QuadPart>0,"frequency");
        hz=frequency.QuadPart;
        if(mode!="--smoke"&&mode!="--sample"){
            int result=0;
            if(mode=="--aba")timer_fixture::replay();
            else if(mode=="--fallback")timer_fixture::fallback();
            else if(mode=="--lifecycle")timer_fixture::lifecycle();
            else if(mode=="--settings-change")timer_fixture::settingsChange();
            else if(mode=="--settings-final")result=timer_fixture::settingsFinal();
            else if(mode=="--settings-boundary")result=timer_fixture::settingsBoundary();
            else result=timer_fixture::paired(mode=="--populated");
            require(objectCount==0,"objects");
            return result;
        }
        int missed=0;
        csvHeader();
        for(bool en:{true,false}){
            timer_fixture::Fixture f(en);
            auto trial=[&](const char* section,int n,int gap){
                std::vector<Event> series;
                series.reserve(n);
                for(int i=0;i<n;i++){
                    bool mid=gap && i+1<n;
                    Event e{en?"en":"zh",section,i,gap};
                    f.request(e,mid);
                    if(!mid&&(!e.done||!e.seen||e.base<0||(!en&&e.extra<0)))++missed;
                    series.push_back(e);
                    if(missed>=3)break;
                }
                T previous=0;
                for(auto& e:series){e.print(previous);previous=e.started;}
                std::cout.flush();
                require(missed<3,"stopped after three missing deliveries");
            };
            trial("first",1,0);
            trial("warm",sample?100:2,0);
            if(en)for(int gap:{40,48,64,96})trial("burst",sample?10:3,gap);
        }
        require(objectCount==0,"objects");
        std::cerr<<"qpcHz="<<hz<<" missing="<<missed<<" no physical UI; synthetic enhancement only\n";
        return missed?1:0;
    }catch(const std::exception& error){
        std::cerr<<"timing fixture stopped: "<<error.what()<<"\n";
        return 3;
    }
}
