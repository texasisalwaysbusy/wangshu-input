// Isolated synthetic regressions only. No registration, device, system input or UI.
#ifndef WANGSHU_ISOLATED_TSF_HOST
#error isolated message-only test adapter required
#endif
#define main unused_generic_fixture_main
#include "tsf_edit_test.cpp"
#undef main
#include "tsf_edit_record.h"
#include <filesystem>
#include <iostream>

struct WindowsPersonalTestAccess {
    static bool clean(TextService* s) {
        return !s->pendingRevision && s->buffer.empty() && !s->selectedPreedit &&
               !s->composition && !s->composingContext && s->compositionText.empty();
    }
    static bool owned(TextService* s, Context* c, const std::string& wanted, bool selected) {
        if (wanted.empty()) return clean(s);
        return s->pendingRevision == 0 && s->buffer == wanted &&
               s->composingContext == c && bool(s->selectedPreedit) == selected &&
               bool(s->composition) != selected &&
               s->compositionText == wide(s->compositionInput(wanted));
    }
    static std::wstring first(TextService* s) {
        return s->candidates.empty() ? std::wstring{} : wide(s->candidates.front().text);
    }
    static bool click(TextService* s, Context* c) { return s->selectCandidate(c, 0, true); }
    static bool pending(TextService* s) { return s->pendingRevision != 0; }

    static void store(TextService* s,const std::wstring& p) {
        s->personalStore=std::make_unique<wangshu::WindowsPersonalStore>(p);
    }
    static bool ready(TextService* s) {
        return !s->noLearn && s->displayed.autoLearn && s->displayed.input=="nihao" &&
            !s->candidates.empty() && s->candidates[0].text=="first";
    }
    static bool pause(TextService* s) {
        // Exercise the existing authorized action body directly. Do not open a
        // menu, interact with a physical keyboard or read system-wide state.
        const auto proof=s->displayed;
        return s->applyLearningAction(proof,LearningCommand::Pause,"")==S_OK && s->noLearn;
    }
    static bool current(TextService* s,Context* c){
        return s->textEditContext==c && s->manager && s->loaded;
    }
    static std::shared_ptr<wangshu::ConfirmedLearningQueue> queue(TextService* s){
        return s->learningQueue;
    }
    static bool idle(TextService* s){
        auto q=queue(s);
        if(!q)return true;
        auto end=GetTickCount64()+6500;
        while((q->stats().pending || q->stats().callbacks) && GetTickCount64()<end)Sleep(5);
        auto stats=q->stats();
        if(stats.pending||stats.callbacks)return false;
        s->pollLearningStatus();
        return !stats.failed&&!stats.overflow&&!stats.conflicts;
    }
};

// The caller must supply a new, empty directory and set all writable roots
// to that directory. Never fall back to the active user's personal store.
static bool isolatedRoom() {
    namespace fs = std::filesystem;
    const auto here = fs::canonical(fs::current_path());
    if (here == here.root_path() || !fs::is_empty(here)) return false;
    for (auto* key : {L"LOCALAPPDATA", L"APPDATA", L"HOME", L"USERPROFILE", L"TMP", L"TEMP"}) {
        wchar_t path[32768]{};
        const DWORD n = GetEnvironmentVariableW(key, path, 32768);
        if (!n || n >= 32768 || fs::canonical(path) != here) return false;
    }
    return true;
}

namespace firstKey {
struct FirstKeyFixture {
    TextService* service = new TextService;
    Manager* manager = new Manager;
    Context* context = new Context;
    FirstKeyFixture(){
        moduleHandle=GetModuleHandleW(nullptr);
        manager->supportsUI=true;
        manager->document=new DocumentManager(context);
        context->documentManager=manager->document;
        context->supportsEditSink=context->supportsStatus=true;
        if(FAILED(service->ActivateEx(manager,917,TF_TMAE_UIELEMENTENABLEDONLY)))
            throw std::runtime_error("isolated fixture activation failed");
        service->OnSetFocus(TRUE);
        if(!context->editSink||!context->statusSink)
            throw std::runtime_error("missing fixture event sink");
    }
    ~FirstKeyFixture(){
        context->flush();
        service->Deactivate();
        service->Release();
        context->Release();
        manager->Release();
    }
    void changed(bool scope=false) {
        auto* r=new SelectionEditRecord(!scope,nullptr,scope?&context->doc:nullptr);
        auto hr=context->editSink->OnEndEdit(context,99,r);
        r->Release();
        if(hr!=S_OK)throw std::runtime_error("synthetic event rejected");
    }
};

bool auditFirstKey(const std::string& mode){
    FirstKeyFixture f;
    auto* c=f.context;
    auto& d=c->doc;
    const auto base=d.value;
    BOOL claimed=FALSE,eaten=FALSE;
    const auto tested=scriptedTestKeyDown(f.service,c,'N',&claimed);
    int injected=0;
    auto outOfDate=[&]{
        ++injected;
        d.cursor=2;d.selectionEnd=5;
        f.changed();
    };
    auto readonly=[&]{
        ++injected;
        c->documentStatus.dwDynamicFlags=TS_SD_READONLY;
        c->statusSink->OnStatusChange(c,TS_SD_READONLY);
    };
    if(mode=="write-then-fail")d.writeThenFail=true;
    if(mode=="denied")d.denyText=true;
    if(mode=="outer-error"||mode=="reported-error")
        c->sessionReply=[&](DWORD flags,HRESULT* reported){
            if((flags&TF_ES_READWRITE)!=TF_ES_READWRITE)return S_OK;
            ++injected;
            if(mode=="outer-error")return E_FAIL;
            *reported=E_FAIL;return S_OK;
        };
    if(mode=="before-dispatch")outOfDate();
    if(mode=="during-start")c->beforeCompositionReturn=outOfDate;
    if(mode=="silent-selection")c->beforeCompositionReturn=[&]{
        ++injected;d.cursor=2;d.selectionEnd=5;
    };
    if(mode=="silent-caret")c->beforeCompositionReturn=[&]{
        ++injected;d.cursor=1;d.selectionEnd=-1;
    };
    if(mode=="silent-private")c->beforeCompositionReturn=[&]{
        ++injected;c->scope=IS_PASSWORD;
    };
    if(mode=="during-start-private")c->beforeCompositionReturn=[&]{
        ++injected;c->scope=IS_PASSWORD;f.changed(true);
    };
    if(mode=="during-start-status")c->beforeCompositionReturn=readonly;
    if(mode=="after-write-selection")d.afterWrite=outOfDate;
    if(mode=="after-write-status")d.afterWrite=readonly;
    if(mode=="sync-deferred")c->deferSynchronous=true;
    const auto down=scriptedKeyDown(f.service,c,'N',&eaten);
    const auto queued=c->queued.size();
    if(mode=="sync-deferred"){
        c->deferSynchronous=false;
        d.cursor=2;d.selectionEnd=-1;
        ++injected;f.changed();
        c->flush();
    }
    const auto pending=TextServiceTestAccess::pendingText(f.service);
    const bool moved=mode.find("silent-")==0||mode=="during-start"||mode=="during-start-private"||
            mode=="during-start-status"||mode=="before-dispatch"||mode=="sync-deferred";
    const bool after=mode=="after-write-status"||mode=="after-write-selection";
    const bool control=mode=="normal";
    const bool callback=mode!="normal"&&mode!="denied"&&mode!="write-then-fail";
    bool ok=SUCCEEDED(tested)&&SUCCEEDED(down)&&claimed&&eaten&&(!callback||injected>0);
    if (mode=="sync-deferred") ok=ok&&queued==1;
    if (mode=="denied") ok=ok&&d.textAttempts==1&&d.textWrites==0&&d.value==base&&
            d.selectionAttempts==0&&pending.empty();
    else if(moved)ok=ok&&d.textAttempts==0&&d.textWrites==0&&d.value==base&&d.selectionAttempts==0;
    else ok=ok&&d.textAttempts==1&&d.textWrites==1&&d.value!=base;
    if(control)ok=ok&&d.selectionAttempts==1&&pending=="n";
    if(after)ok=ok&&d.selectionAttempts==0;
    std::cout<<(ok?"PASS ":"FAIL ")<<mode
        <<" claimed="<<claimed<<" eaten="<<eaten<<" injected="<<injected
        <<" attempts="<<d.textAttempts<<" writes="<<d.textWrites
        <<" selectionAttempts="<<d.selectionAttempts<<" pendingLen="<<pending.size()
        <<" cursor="<<d.cursor<<" end="<<d.selectionEnd
        <<" original="<<(base==d.value)<<" queued="<<queued<<"\n";
    return ok;
}
int run(){
    int failed=0;
    for(const char* mode:{"normal","denied","silent-selection","silent-caret","silent-private","write-then-fail","outer-error",
        "reported-error","before-dispatch","during-start","during-start-private",
        "during-start-status","after-write-selection","after-write-status","sync-deferred"})
        if(!auditFirstKey(mode))++failed;
    std::cout<<"AUDIT-TSF rows=15 failures="<<failed<<"\n";
    return failed?1:0;
}
} // namespace firstKey

namespace reentrant {
using Access = WindowsPersonalTestAccess;
struct Fixture {
    TextService* s=new TextService;
    Manager* m=new Manager;
    Context* c=new Context;
    Document& doc=c->doc;
    Fixture(){
        moduleHandle=GetModuleHandleW(nullptr);
        m->supportsUI=true;
        m->document=new DocumentManager(c);
        c->documentManager=m->document;
        c->supportsEditSink=c->supportsStatus=true;
        if(FAILED(s->ActivateEx(m,917,TF_TMAE_UIELEMENTENABLEDONLY)))
            throw std::runtime_error("fixture activation");
        s->OnSetFocus(TRUE);
        if(!c->editSink || !c->statusSink)throw std::runtime_error("missing synthetic sink");
    }
    void discard(){
        auto q=std::move(c->queued);c->queued.clear();
        for(auto* edit:q)edit->Release();
    }
    ~Fixture(){
        c->sessionReply={};c->beforeWriteUnlock={};c->afterWriteUnlock={};
        c->deferred=false;c->deferSynchronous=false;
        discard();s->Deactivate();s->Release();c->Release();m->Release();
    }
    bool key(WPARAM k) {
        BOOL claim=FALSE,eaten=FALSE;
        if(scriptedTestKeyDown(s,c,k,&claim)!=S_OK||!claim)return false;
        return scriptedKeyDown(s,c,k,&eaten)==S_OK&&eaten;
    }
    bool start(bool selection) {
        if(selection){doc.cursor=2;doc.selectionEnd=5;}
        return key('N') && key('I') && Access::owned(s,c,"ni",selection) && !Access::first(s).empty();
    }
};
struct Report {
    int n=0,bad=0;
    void put(const std::string& name,bool ok,Fixture& f,int entered,int priorWrites,
             bool invariant,bool replay=false) {
        ++n;if(!ok)++bad;
        std::cout<<(ok?"PASS ":"FAIL ")<<name<<" injected="<<entered
                 <<" writesDelta="<<(f.doc.textWrites-priorWrites)
                 <<" pendingLen="<<TextServiceTestAccess::pendingText(f.s).size()
                 <<" waiting="<<Access::pending(f.s)<<" invariant="<<invariant
                 <<" replay="<<replay<<" queued="<<f.c->queued.size()<<"\n";
    }
};
void afterEdit(Report& log,bool click,bool unlocked,const std::string& op,bool inWrite=false) {
    Fixture f;
    const auto name=std::string(click?"click-":"sync-")+(inWrite?"in-write-":unlocked?"after-":"before-")+op;
    const bool ready=f.start(false);
    const auto before=f.doc.textWrites;
    const auto accepted=L"before"+Access::first(f.s);
    const auto expected=accepted+L"after";
    int entered=0;
    bool innerOK=true;
    auto interrupt=[&]{
        ++entered;
        if(op=="inquiry"){
            BOOL claim=FALSE;
            innerOK=scriptedTestKeyDown(f.s,f.c,VK_LEFT,&claim)==S_OK;
        } else if(op=="return" || op=="letter"){
            // Direct delivery is allowed by OnKeyDown. No second synthetic
            // inquiry should be needed to stop a replay of the previous buffer.
            BOOL consumed=FALSE;
            innerOK=scriptedKeyDown(f.s,f.c,op=="return"?VK_RETURN:'H',&consumed)==S_OK;
        }
    };
    if(op!="normal") {
        if (inWrite) f.doc.afterWrite=interrupt;
        else if(unlocked)f.c->afterWriteUnlock=interrupt;
        else f.c->beforeWriteUnlock=interrupt;
    }
    const bool submitted=ready&&(click?Access::click(f.s,f.c):f.key(VK_SPACE));
    f.c->beforeWriteUnlock={};f.c->afterWriteUnlock={};
    // A new letter may become a separate owned composition, or be
    // suppressed while the outer request is confirming. Never replay ni.
    const bool clean=Access::clean(f.s)&&f.doc.value==expected&&f.doc.textWrites==before+1;
    const bool fresh=op=="letter"&&Access::owned(f.s,f.c,"h",false)&&
        f.doc.value==accepted+L"hafter"&&f.doc.textWrites==before+2;
    const bool invariant=clean||fresh;
    const bool stale=TextServiceTestAccess::pendingText(f.s)=="ni";
    bool replay=false,followOK=true;
    if(op=="inquiry"){
        const auto writes=f.doc.textWrites;
        BOOL claim=FALSE,eaten=FALSE;
        followOK=scriptedTestKeyDown(f.s,f.c,VK_RETURN,&claim)==S_OK;
        if(followOK&&claim)followOK=scriptedKeyDown(f.s,f.c,VK_RETURN,&eaten)==S_OK && eaten;
        replay=f.doc.textWrites!=writes||f.doc.value!=expected;
        followOK=followOK&&!replay&&Access::clean(f.s);
    }else replay=f.doc.value==accepted+L"niafter";
    log.put(name,ready&&submitted&&innerOK&&entered==(op=="normal"?0:1)&&
            invariant&&!stale&&followOK,f,entered,before,invariant,replay);
}
void selectedRefusal(Report& log,const std::string& operation,bool outer) {
    Fixture f;
    const auto original=f.doc.value;
    f.doc.cursor=2;f.doc.selectionEnd=5;
    const bool first=operation=="first";
    const bool ready=first||f.start(true);
    const int writes=f.doc.textWrites;
    const auto prior=Access::first(f.s);
    int injected=0;
    f.c->sessionReply=[&](DWORD flags,HRESULT* body)->HRESULT{
        if((flags&TF_ES_READWRITE)!=TF_ES_READWRITE || injected || *body!=S_OK)return S_OK;
        ++injected;
        if(outer)return E_FAIL;
        *body=E_FAIL;return S_OK;
    };
    const bool eaten=ready&&f.key(first?'N':operation=="insert"?'H':VK_BACK);
    f.c->sessionReply={};
    const bool restored=Access::owned(f.s,f.c,first?"":"ni",!first) &&
        f.doc.textWrites==0 && f.doc.cursor==2 && f.doc.selectionEnd==5 && f.doc.value==original;
    // Require retry of the same pre-existing candidate, not a silent change
    // of its composition proof or a fallback to raw, unconverted letters.
    bool retry=first?f.start(true):Access::first(f.s)==prior;
    const auto chosen=Access::first(f.s);
    auto final=original;
    final.replace(2,3,chosen);
    retry=retry && !chosen.empty() && f.key(VK_SPACE) && f.doc.value==final &&
          f.doc.textWrites==1 && Access::clean(f.s);
    log.put("selected-"+operation+(outer?"-outer":"-reported"),
            ready&&eaten&&injected==1&&restored&&retry,f,injected,writes,restored);
}
void deferredClick(Report& log,const std::string& mode) {
    Fixture f;
    const bool ready=f.start(false);
    const int writes=f.doc.textWrites;
    const auto original=f.doc.value;
    const auto expected=L"before"+Access::first(f.s)+L"after";
    f.c->deferred=true;
    const bool queued=ready && Access::click(f.s,f.c) && f.c->queued.size()==1 && Access::pending(f.s);
    f.c->deferred=false;
    bool preserved=false,ok=false;
    if(queued && mode=="duplicate"){
        auto* edit=f.c->queued.front();f.c->queued.clear();
        const HRESULT first=edit->DoEditSession(99);
        const HRESULT again=edit->DoEditSession(99);
        edit->Release();
        preserved=first==S_OK && again==E_ABORT && Access::clean(f.s);
        ok=preserved && f.doc.value==expected && f.doc.textWrites==writes+1;
    }else if(queued && mode=="stale"){
        const bool next=f.key('H');
        const auto changed=f.doc.value;
        auto replies=f.c->flush();
        preserved=next && replies.size()==1 && replies[0]==E_ABORT &&
                Access::owned(f.s,f.c,"nih",false);
        ok=preserved&&changed==L"beforenihafter"&&f.doc.value==changed&&f.doc.textWrites==writes+1;
    }else if(queued){
        bool refusal=true;
        if(mode=="release")f.discard();
        else{
            f.doc.denyText=mode=="deny";
            f.doc.writeThenFail=mode=="uncertain";
            const auto replies=f.c->flush();
            refusal=replies.size()==1&&FAILED(replies[0]);
            f.doc.denyText=f.doc.writeThenFail=false;
        }
        if(mode=="uncertain"){
            preserved=refusal&&Access::clean(f.s);
            ok=preserved&&f.doc.value==expected&&f.doc.textWrites==writes+1;
        }else{
            preserved=refusal&&Access::owned(f.s,f.c,"ni",false)&&
                    f.doc.value==original&&f.doc.textWrites==writes;
            ok=preserved&&f.key(VK_SPACE)&&Access::clean(f.s)&&
                    f.doc.value==expected&&f.doc.textWrites==writes+1;
        }
    }
    log.put("deferred-"+mode,queued&&ok,f,queued?1:0,writes,preserved);
}
int run(){
    try{
        Report report;
        for(bool click:{false,true}){
            afterEdit(report,click,true,"normal");
            for(bool unlocked:{false,true})
                for(const char* op:{"inquiry","return","letter"})afterEdit(report,click,unlocked,op);
        }
        for (bool click : {false,true})
            for (const char* op : {"inquiry","return","letter"}) afterEdit(report,click,false,op,true);
        for(bool outer:{false,true})for(const char* op:{"first","insert","back"})
            selectedRefusal(report,op,outer);
        for(const char* op:{"release","deny","uncertain","duplicate","stale"})deferredClick(report,op);
        std::cout<<"REENTRY rows="<<report.n<<" failures="<<report.bad<<"\n";
        return report.n==31 && !report.bad?0:1;
    }catch(...){std::cerr<<"synthetic fixture not completed\n";return 2;}
}
} // namespace reentrant

namespace learning {
using Access = WindowsPersonalTestAccess;
// Same synthetic document identity throughout, even if focus changes during
// GetTop. One notification only. Never trigger deactivation in a callback.
class HookDocument final:public ITfDocumentMgr {
    LONG refs=1;
    ITfContext* c;
public:
    std::function<void()> duringTop;
    explicit HookDocument(ITfContext* ctx):c(ctx){c->AddRef();}
    ~HookDocument(){c->Release();}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out)override{
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown&&id!=IID_ITfDocumentMgr)return E_NOINTERFACE;
        *out=static_cast<ITfDocumentMgr*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release()override{auto n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE CreateContext(TfClientId,DWORD,IUnknown*,ITfContext**,TfEditCookie*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Push(ITfContext*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Pop(DWORD)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetTop(ITfContext** out)override{
        if(!out)return E_POINTER;
        *out=c;c->AddRef();
        if(duringTop)std::exchange(duringTop,{})();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBase(ITfContext** out)override{return GetTop(out);}
    HRESULT STDMETHODCALLTYPE EnumContexts(IEnumTfContexts**)override{return E_NOTIMPL;}
};
struct Fixture {
    TextService* s=new TextService;
    Manager* m=new Manager;
    Context* c=new Context;
    HookDocument* document=new HookDocument(c);
    std::unique_ptr<wangshu::WindowsPersonalStore> store;
    Fixture(int id) {
        namespace fs=std::filesystem;
        const auto base=fs::current_path();
        const auto room=base/(L"synthetic-learn-"+std::to_wstring(id));
        if(!fs::create_directory(room)||fs::canonical(room)!=room)
            throw std::runtime_error("synthetic folder");
        store=std::make_unique<wangshu::WindowsPersonalStore>((room/L"personal.json").wstring());
        wangshu::PersonalData manual;
        manual.words={{"nihao","first"},{"nihao","second"}};
        store->merge(manual);
        auto old=store->readLearningFresh();
        if(old.fromBackup||old.data.enabled||!old.data.entries.empty())
            throw std::runtime_error("non-empty learning fixture");
        store->modifyLearning(old.revision,[](wangshu::LearningData& data){data.enabled=true;});
        moduleHandle=GetModuleHandleW(nullptr);
        m->supportsUI=true;
        m->document=document;
        c->documentManager=document;
        c->supportsEditSink=c->supportsStatus=true;
        if(FAILED(s->ActivateEx(m,917,TF_TMAE_UIELEMENTENABLEDONLY)))
            throw std::runtime_error("activation");
        Access::store(s,store->path());
        s->OnSetFocus(TRUE);
        if(!c->editSink||!c->statusSink)throw std::runtime_error("mock sinks");
    }
    void discard(){
        auto q=std::move(c->queued);c->queued.clear();
        for(auto* edit:q)edit->Release();
    }
    void resetHooks(){
        c->sessionReply={};c->beforeWriteUnlock={};c->afterWriteUnlock={};
        c->doc.afterWrite={};document->duringTop={};c->deferred=false;
    }
    ~Fixture(){
        resetHooks();discard();
        auto q=Access::queue(s);
        s->Deactivate();s->Release();
        if(q){
            auto end=GetTickCount64()+6500;
            while((q->stats().pending || q->stats().callbacks) && GetTickCount64()<end)Sleep(5);
        }
        c->Release();m->Release();
    }
    bool key(WPARAM k){
        BOOL claim=FALSE,eat=FALSE;
        return scriptedTestKeyDown(s,c,k,&claim)==S_OK && claim &&
               scriptedKeyDown(s,c,k,&eat)==S_OK && eat;
    }
    bool setup(){
        for(unsigned char k:std::string("NIHAO"))if(!key(k))return false;
        return c->doc.value==L"beforenihaoafter"&&Access::ready(s)&&!Access::queue(s);
    }
    bool notify(bool scope,bool text){
        BOOL own=FALSE;
        const bool owns=c->InWriteSession(917,&own)==S_OK&&own;
        auto* event=new SelectionEditRecord(text,text?&c->doc:nullptr,scope?&c->doc:nullptr);
        auto answer=c->editSink?c->editSink->OnEndEdit(c,99,event):E_FAIL;
        event->Release();
        return owns&&answer==S_OK;
    }
};
struct Report {
    int count=0,failures=0;
    void run(const std::string& mode,bool click){
        const bool delayed=mode.rfind("queued-",0)==0;
        const bool accept=mode=="normal"||mode=="own-empty"||mode=="own-write"||
                          mode=="queued-duplicate";
        const bool noWrite=mode=="queued-pause"||mode=="queued-drop";
        Fixture f(++count);
        const bool ready=f.setup();
        auto& doc=f.c->doc;
        const auto before=doc.textWrites;
        const auto initial=doc.value;
        int injected=0;
        bool reached=true;
        auto armTop=[&]{
            // The last input letter has finished. Arm exactly one GetTop
            // only after the host saw the final successful write callback.
            f.document->duringTop=[&]{
                ++injected;
                if(mode=="top-pause"){
                    reached=Access::pause(f.s);
                }else{
                    const HRESULT lost=f.s->OnSetFocus(FALSE);
                    const HRESULT back=f.s->OnSetFocus(TRUE);
                    reached=lost==S_OK && back==S_OK && Access::current(f.s,f.c);
                }
            };
        };
        if(mode=="own-empty"||mode=="own-write"||mode=="own-private"){
            f.c->beforeWriteUnlock=[&]{
                ++injected;
                if(mode=="own-private")f.c->scope=IS_PASSWORD;
                reached=f.notify(mode=="own-private",mode=="own-write");
            };
        }
        if(mode=="write-private")doc.afterWrite=[&]{++injected;f.c->scope=IS_PASSWORD;};
        if(mode=="outer"||mode=="reported"||mode=="top-pause"||mode=="top-rebind"){
            f.c->sessionReply=[&](DWORD flags,HRESULT* output)->HRESULT{
                if((flags&TF_ES_READWRITE)!=TF_ES_READWRITE||*output!=S_OK||injected)return S_OK;
                if(mode=="top-pause"||mode=="top-rebind"){armTop();return S_OK;}
                ++injected;
                if(mode=="outer")return E_FAIL;
                *output=E_FAIL;
                return S_OK;
            };
        }
        f.c->deferred=delayed;
        const bool submitted=ready&&(click?Access::click(f.s,f.c):f.key(VK_SPACE));
        f.c->deferred=false;
        if(delayed){
            reached=submitted&&f.c->queued.size()==1&&Access::pending(f.s)&&
                    doc.textWrites==before&&!Access::queue(f.s);
            if(reached){
                ++injected;
                if(mode=="queued-drop")f.discard();
                else if(mode=="queued-pause"){
                    const bool pause=Access::pause(f.s);
                    auto res=f.c->flush();
                    reached=pause&&res.size()==1&&res[0]==E_ABORT;
                }else{
                    auto* pending=f.c->queued.front();f.c->queued.clear();
                    const auto first=pending->DoEditSession(99);
                    const auto repeat=pending->DoEditSession(99);
                    pending->Release();
                    reached=first==S_OK&&repeat==E_ABORT;
                }
            }
        }
        f.resetHooks();
        const bool idle=Access::idle(f.s);
        auto queue=Access::queue(f.s);
        unsigned long long saved=0,discarded=0;
        if(queue){
            const auto stats=queue->stats();
            saved=stats.saved;
            discarded=stats.cancelled+stats.superseded;
        }
        const auto state=f.store->readLearningFresh();
        const auto& entries=state.data.entries;
        const bool correctLearn=accept
            ?entries.size()==1&&entries[0].key=="nihao"&&entries[0].text=="first"&&
                 entries[0].count==1&&saved==1
            :entries.empty()&&saved==0;
        const bool textOK=doc.textWrites==before+(noWrite?0:1)&&
                 doc.value==(noWrite?initial:L"beforefirstafter");
        const bool exercised=injected==(mode=="normal"?0:1)&&reached&&(!accept||submitted);
        const bool ok=ready&&exercised&&idle&&textOK&&correctLearn&&!discarded&&
                !state.fromBackup&&state.data.enabled&&!Access::pending(f.s)&&f.c->queued.empty();
        if(!ok)++failures;
        std::cout<<(ok?"PASS ":"FAIL ")<<(click?"click-":"sync-")<<mode
                 <<" ready="<<ready<<" injected="<<injected<<" exercised="<<exercised
                 <<" textOK="<<textOK<<" writeDelta="<<(doc.textWrites-before)
                 <<" saved="<<saved<<" cancelled="<<discarded<<" entries="<<entries.size()
                 <<" expected="<<int(accept)<<" idle="<<idle<<" waiting="<<Access::pending(f.s)<<"\n";
    }
};
int run(){
    try{
        Report report;
        for(bool click:{false,true})
            for(const char* mode:{"normal","own-empty","own-write","own-private","write-private",
                                  "outer","reported","top-pause","top-rebind"})
                report.run(mode,click);
        for(const char* mode:{"queued-duplicate","queued-pause","queued-drop"})
            report.run(mode,true);
        std::cout<<"LEARN rows="<<report.count<<" failures="<<report.failures<<"\n";
        return report.count==21 && !report.failures?0:1;
    }catch(...){std::cerr<<"synthetic learning fixture not completed\n";return 2;}
}
} // namespace learning

int main() {
    try {
        if (!isolatedRoom()) {
            std::cerr << "Require an empty isolated application and temporary directory\n";
            return 2;
        }
        const int a = firstKey::run();
        const int b = reentrant::run();
        const int c = learning::run();
        return (std::max)({a,b,c});
    } catch (...) {
        std::cerr << "Candidate test fixture could not complete\n";
        return 2;
    }
}
