#define main unused_existing_tsf_main
#include "../tests/tsf_edit_test.cpp"
#undef main
#include <functional>
#include <fstream>
#include <thread>
struct LearningDocument {
    std::function<void()> onRangeRead;
    std::wstring text=L"beforeafter";LONG start=6,end=6;InputScope scope=IS_DEFAULT;
    int writes=0,selections=0;bool denyText=false,denySelection=false,transform=false,denyReadback=false,nullClone=false,passwordAfterWrite=false,privateAfterWrite=false;
};
class LearningRange final:public RangeStub {
public:
    LearningDocument& d;LONG first,last;
    LearningRange(LearningDocument& value,LONG a,LONG b):d(value),first(a),last(b){}
    HRESULT STDMETHODCALLTYPE SetText(TfEditCookie,DWORD,const WCHAR* text,LONG count)override{if(d.denyText)return E_ACCESSDENIED;if(count<0||first<0||last<first||static_cast<size_t>(last)>d.text.size())return E_INVALIDARG;std::wstring value(text,count);if(d.transform)value+=L"!";d.text.replace(first,last-first,value);last=first+static_cast<LONG>(value.size());++d.writes;if(d.passwordAfterWrite)d.scope=IS_PASSWORD;if(d.privateAfterWrite)d.scope=IS_PRIVATE;return S_OK;}
    // Bounded plain-text fixture movement used by exact snapshot verification.
    HRESULT STDMETHODCALLTYPE ShiftStart(TfEditCookie,LONG requested,LONG* actual,const TF_HALTCOND* halt)override{
        if(!actual)return E_POINTER;
        if(halt)return E_NOTIMPL;
        LONG next=static_cast<LONG>(std::max<long long>(0,std::min<long long>(last,static_cast<long long>(first)+requested)));
        *actual=next-first;first=next;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetText(TfEditCookie,DWORD flags,WCHAR* out,ULONG maximum,ULONG* count)override{if(d.denyReadback&&d.writes>0)return E_ACCESSDENIED;auto value=d.text.substr(first,last-first);*count=std::min<ULONG>(maximum,value.size());std::copy_n(value.data(),*count,out);if(flags&TF_TF_MOVESTART)first+=*count;
        if (d.onRangeRead) d.onRangeRead();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ShiftEndToRange(TfEditCookie,ITfRange* value,TfAnchor anchor)override{auto other=dynamic_cast<LearningRange*>(value);if(!other||&other->d!=&d)return E_INVALIDARG;last=anchor==TF_ANCHOR_END?other->last:other->first;if(first>last)first=last;return S_OK;}
    HRESULT STDMETHODCALLTYPE Clone(ITfRange** out)override{*out=d.nullClone?nullptr:new LearningRange(d,first,last);return S_OK;}
    HRESULT STDMETHODCALLTYPE Collapse(TfEditCookie,TfAnchor anchor)override{if(anchor==TF_ANCHOR_END)first=last;else last=first;return S_OK;}
    HRESULT compare(ITfRange* value,TfAnchor anchor,LONG* out,bool atEnd){auto* other=dynamic_cast<LearningRange*>(value);if(!other||&other->d!=&d||!out)return E_INVALIDARG;LONG a=atEnd?last:first,b=anchor==TF_ANCHOR_END?other->last:other->first;*out=a<b?-1:a>b?1:0;return S_OK;}
    HRESULT STDMETHODCALLTYPE CompareStart(TfEditCookie,ITfRange* value,TfAnchor anchor,LONG* out)override{return compare(value,anchor,out,false);}
    HRESULT STDMETHODCALLTYPE CompareEnd(TfEditCookie,ITfRange* value,TfAnchor anchor,LONG* out)override{return compare(value,anchor,out,true);}
};
class LearningContext final:public ContextStub {
public:
    LearningDocument doc;ITfDocumentMgr* owner=nullptr;bool deferred=false,duplicate=false;HRESULT duplicateResult=S_OK;std::vector<ITfEditSession*> queue;
    ~LearningContext(){for(auto* edit:queue)edit->Release();}
    HRESULT STDMETHODCALLTYPE GetStart(TfEditCookie,ITfRange** out)override{*out=new LearningRange(doc,0,0);return S_OK;}
    HRESULT STDMETHODCALLTYPE GetEnd(TfEditCookie,ITfRange** out)override{*out=new LearningRange(doc,doc.text.size(),doc.text.size());return S_OK;}
    HRESULT STDMETHODCALLTYPE GetDocumentMgr(ITfDocumentMgr** out)override{*out=owner;if(owner)owner->AddRef();return owner?S_OK:E_FAIL;}
    // A synthetic store can retain a synchronous request or change state
    // during an otherwise successful read. Never touch a real TSF document.
    bool retainRead = false, skipRead = false, interim = false, multiple = false;
    HRESULT dispatchResult = S_OK, readResult = S_OK, statusResult = S_OK;
    DWORD dynamic = 0;
    int selectionReads = 0, scopeReads = 0;
    std::function<void()> afterRead;
    HRESULT STDMETHODCALLTYPE GetAppProperty(REFGUID id, ITfReadOnlyProperty** out) override {
        if (id != GUID_PROP_INPUTSCOPE) return E_NOTIMPL;
        ++scopeReads;
        *out = new ScopeProperty(doc.scope);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSelection(TfEditCookie, ULONG, ULONG maximum,
                                            TF_SELECTION* out, ULONG* count) override {
        if (!maximum) return E_INVALIDARG;
        ++selectionReads;
        *count = 1;
        out->range = new LearningRange(doc, std::min(doc.start, doc.end), std::max(doc.start, doc.end));
        out->style = {TF_AE_END, interim ? TRUE : FALSE};
        if (multiple && maximum > 1) {
            *count = 2;
            out[1].range = new LearningRange(doc, 0, 0);
            out[1].style = {TF_AE_NONE, FALSE};
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetSelection(TfEditCookie,ULONG n,const TF_SELECTION* value)override{if(doc.denySelection)return E_ACCESSDENIED;if(n!=1)return E_INVALIDARG;auto* range=dynamic_cast<LearningRange*>(value->range);if(!range)return E_INVALIDARG;doc.start=range->first;doc.end=range->last;++doc.selections;return S_OK;}
    HRESULT STDMETHODCALLTYPE RequestEditSession(TfClientId, ITfEditSession* edit,
                                                  DWORD flags, HRESULT* result) override {
        const bool read = (flags & TF_ES_SYNC) && (flags & TF_ES_READWRITE) == TF_ES_READ;
        if ((read && retainRead) || (deferred && !(flags & TF_ES_SYNC))) {
            edit->AddRef();
            queue.push_back(edit);
            *result = TF_S_ASYNC;
        } else if (read && skipRead) {
            *result = S_OK;
        } else {
            *result = edit->DoEditSession(891);
            if (duplicate) duplicateResult = edit->DoEditSession(891);
            if (read && afterRead) std::exchange(afterRead, {})();
            if (read && readResult != S_OK) *result = readResult;
        }
        return read ? dispatchResult : S_OK;
    }
    HRESULT STDMETHODCALLTYPE InsertTextAtSelection(TfEditCookie,DWORD flags,const WCHAR*,LONG,ITfRange** out)override{if(!(flags&TF_IAS_QUERYONLY))return E_INVALIDARG;*out=new LearningRange(doc,std::min(doc.start,doc.end),std::max(doc.start,doc.end));return S_OK;}
    HRESULT STDMETHODCALLTYPE StartComposition(TfEditCookie,ITfRange* range,ITfCompositionSink* sink,ITfComposition** out)override{*out=new Composition(range,sink);return S_OK;}
    HRESULT STDMETHODCALLTYPE GetStatus(TF_STATUS* out) override {
        *out = {};
        out->dwDynamicFlags = dynamic;
        return statusResult;
    }
    std::vector<HRESULT> flush(){auto pending=queue;queue.clear();std::vector<HRESULT> results;for(auto* edit:pending){results.push_back(edit->DoEditSession(891));edit->Release();}return results;}
};
struct WindowsPersonalTestAccess {
    static void store(TextService* service,const std::wstring& path){service->personalStore=std::make_unique<wangshu::WindowsPersonalStore>(path);}
    static HRESULT action(TextService* service,ITfContext* c,size_t index,LearningCommand action){return service->requestLearningAction(c,index,action);}
    static CandidateProof snapshot(TextService* service){return service->displayed;}
    static HRESULT staleAction(TextService* service,ITfContext* context,size_t index,const CandidateProof& proof,const std::string& word){return service->requestLearningAction(context,index,LearningCommand::Pin,&proof,&word);}
    static std::shared_ptr<wangshu::ConfirmedLearningQueue> queue(TextService* service){return service->learningQueue;}
    static void idle(TextService* service){auto queue=service->learningQueue;if(!queue)return;ULONGLONG until=GetTickCount64()+6500;while((queue->stats().pending||queue->stats().callbacks)&&GetTickCount64()<until)Sleep(5);auto stats=queue->stats();if(stats.pending||stats.callbacks)throw std::runtime_error("Background learning did not drain within bound");service->pollLearningStatus();}
    static bool checkScope(TextService* service,ITfContext* context){return service->personalizationAllowed(context,891);}
    static bool paused(TextService* service){return service->noLearn;}
    static void refresh(TextService* service){service->update();}
    static std::string first(TextService* service){return service->candidates.empty()?"":service->candidates[0].text;}
    static bool saveWarning(TextService* service){return service->status.find(L"词频未保存")!=std::wstring::npos||service->status.find(L"个人排序未保存")!=std::wstring::npos;}
};
static int passed=0,failed=0;
static void expect(bool value,const char* why){if(!value)throw std::runtime_error(why);}
static void test(const char* label,const std::function<void()>& run){try{run();++passed;std::cout<<"PASS "<<label<<std::endl;}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<label<<" :: "<<e.what()<<std::endl;}}
struct Fixture {
    TextService* service=new TextService;Manager* manager=new Manager;LearningContext* context=new LearningContext;std::unique_ptr<wangshu::WindowsPersonalStore> store;
    explicit Fixture(bool enabled=true,DWORD flags=TF_TMAE_UIELEMENTENABLEDONLY){GUID id{};CoCreateGuid(&id);wchar_t name[40];StringFromGUID2(id,name,40);auto directory=std::filesystem::path(modulePath()).parent_path()/L"learning-tsf-fixtures"/name;std::filesystem::create_directories(directory);store=std::make_unique<wangshu::WindowsPersonalStore>((directory/L"personal.json").wstring());wangshu::PersonalData manual;manual.words={{"nihao","first"},{"nihao","second"}};store->merge(manual);if(enabled){auto state=store->readLearningFresh();store->modifyLearning(state.revision,[](wangshu::LearningData& data){data.enabled=true;});}manager->supportsUI=true;manager->document=new DocumentManager(context);context->owner=manager->document;expect(SUCCEEDED(service->ActivateEx(manager,117,flags)),"Production activation failed");WindowsPersonalTestAccess::store(service,store->path());}
    ~Fixture(){context->flush();auto queue=WindowsPersonalTestAccess::queue(service);service->Deactivate();service->Release();if(queue){ULONGLONG until=GetTickCount64()+6500;while((queue->stats().pending||queue->stats().callbacks)&&GetTickCount64()<until)Sleep(5);}context->Release();manager->Release();}
    void type(const std::string& input="nihao"){BOOL eaten=FALSE;for(char c:input){service->OnKeyDown(context,static_cast<WPARAM>(c>='a'&&c<='z'?c-'a'+'A':c),0,&eaten);expect(eaten,"Production rejected fixture input");}context->doc.writes=context->doc.selections=0;}
    BOOL key(WPARAM key){BOOL eaten=FALSE;service->OnKeyDown(context,key,0,&eaten);return eaten;}
    HRESULT choose(size_t index=1){ITfCandidateListUIElementBehavior* element=nullptr;expect(manager->element&&SUCCEEDED(manager->element->QueryInterface(IID_ITfCandidateListUIElementBehavior,reinterpret_cast<void**>(&element))),"Production candidate UIElement unavailable");element->SetSelection(static_cast<UINT>(index));auto result=element->Finalize();element->Release();return result;}
    unsigned count(const std::string& word){WindowsPersonalTestAccess::idle(service);for(auto& value:store->readLearningFresh().data.entries)if(value.key=="nihao"&&value.text==word)return value.count;return 0;}
};
struct LearningStorageHold {
    HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr),stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);bool owned=false;std::thread thread;
    explicit LearningStorageHold(const std::wstring& path):thread([&,path]{std::vector<wchar_t> full(32768);DWORD n=GetFullPathNameW(path.c_str(),full.size(),full.data(),nullptr);unsigned long long hash=1469598103934665603ULL;for(DWORD i=0;i<n&&i<full.size();++i){auto c=full[i];if(c>=L'A'&&c<=L'Z')c+=32;if(c==L'/')c=L'\\';hash^=static_cast<unsigned short>(c);hash*=1099511628211ULL;}auto name=L"Local\\WangshuImePersonal-"+std::to_wstring(hash);HANDLE mutex=n&&n<full.size()?CreateMutexW(nullptr,FALSE,name.c_str()):nullptr;if(mutex){auto result=WaitForSingleObject(mutex,1000);owned=result==WAIT_OBJECT_0||result==WAIT_ABANDONED;}SetEvent(ready);WaitForSingleObject(stop,10000);if(mutex){if(owned)ReleaseMutex(mutex);CloseHandle(mutex);}}){if(WaitForSingleObject(ready,2000)!=WAIT_OBJECT_0||!owned){unlock();CloseHandle(ready);CloseHandle(stop);throw std::runtime_error("Owned blocked-storage fixture unavailable");}}
    void unlock(){SetEvent(stop);if(thread.joinable())thread.join();}
    ~LearningStorageHold(){unlock();CloseHandle(ready);CloseHandle(stop);}
};
#ifndef WANGSHU_LEARNING_FIXTURES_ONLY
// Observe queue submission, live session state and the reopened store
// independently. A successful HRESULT alone proves none of these.
static int manualActionChecks() {
    int cases = 0, failures = 0;
    for (const std::string action : {"pin", "unpin", "forget", "pause", "resume"}) {
        for (const std::string event : {
                "normal", "duplicate", "late", "late-failed", "missing", "return-failed",
                "return-partial", "callback-failed", "callback-partial", "callback-async",
                "start-private", "start-password", "start-blocked", "start-loading",
                "start-readonly", "start-focus", "start-interim", "start-multiple",
                "read-focus", "read-status", "read-partial", "read-private", "read-readonly",
                "read-loading", "read-text", "read-caret", "read-multiple", "read-interim",
                "after-focus", "after-status", "after-partial", "after-private", "after-readonly",
                "after-loading", "after-text", "after-caret", "after-multiple", "after-interim"}) {
            Fixture f;
            auto* service = f.service;
            auto* host = f.context;
            auto& doc = host->doc;
            const bool pin = action == "pin", unpin = action == "unpin", forget = action == "forget";
            const bool persistent = pin || unpin || forget, resume = action == "resume";
            const bool valid = event == "normal" || event == "duplicate";
            const bool late = event == "late" || event == "late-failed";
            const auto command = pin ? LearningCommand::Pin : unpin ? LearningCommand::Unpin :
                forget ? LearningCommand::Forget : LearningCommand::Pause;
            if (unpin || forget) {
                auto state = f.store->readLearningFresh();
                f.store->modifyLearning(state.revision, [&](wangshu::LearningData& data) {
                    if (forget) data.record("nihao", "second", wangshu::WindowsPersonalStore::learningNow());
                    else data.pin("nihao", "second", true, wangshu::WindowsPersonalStore::learningNow());
                });
            }
            f.type();
            if (resume) {
                expect(WindowsPersonalTestAccess::action(service, host, 0, LearningCommand::Pause) == S_OK &&
                       WindowsPersonalTestAccess::paused(service), "Could not seed paused session");
                WindowsPersonalTestAccess::refresh(service);
            }
            const auto before = f.store->readLearningFresh();
            const auto index = unpin || forget ? 0u : 1u;
            expect(WindowsPersonalTestAccess::first(service) == (index ? "first" : "second"),
                   "Unexpected fixture ranking");
            auto* previous = f.manager->document;
            bool fired = false;
            int extra = 0;
            auto change = [&](const std::string& value) {
                fired = true;
                if (value == "focus") f.manager->document = nullptr;
                if (value == "private") doc.scope = IS_PRIVATE;
                if (value == "password") doc.scope = IS_PASSWORD;
                if (value == "status" || value == "blocked") host->statusResult = E_FAIL;
                if (value == "partial") host->statusResult = S_FALSE;
                if (value == "readonly") host->dynamic = TS_SD_READONLY;
                if (value == "loading") host->dynamic = TS_SD_LOADING;
                if (value == "multiple") host->multiple = true;
                if (value == "interim") host->interim = true;
                if (value == "text") doc.text[6] = L'x';
                if (value == "caret") doc.start = doc.end = 0;
            };
            if (event.find("start-") == 0) change(event.substr(6));
            if (event.find("after-") == 0) host->afterRead = [&] { change(event.substr(6)); };
            doc.onRangeRead = [&] {
                // A silent text replacement can require a second legal read to detect it.
                if (fired && event != "read-text" && event != "after-text") ++extra;
                if (!fired && event.find("read-") == 0) change(event.substr(5));
            };
            host->duplicate = event == "duplicate";
            host->retainRead = late;
            host->skipRead = event == "missing";
            if (event == "late-failed" || event == "return-failed") host->dispatchResult = E_FAIL;
            if (event == "return-partial") host->dispatchResult = S_FALSE;
            if (event == "callback-failed") host->readResult = E_FAIL;
            if (event == "callback-partial") host->readResult = S_FALSE;
            if (event == "callback-async") host->readResult = TF_S_ASYNC;
            const auto result = WindowsPersonalTestAccess::action(service, host, index, command);
            const auto selections = host->selectionReads, scopes = host->scopeReads;
            if (late) fired = true;
            const auto callbacks = host->flush();
            const int lateCalls = host->selectionReads - selections + host->scopeReads - scopes;
            host->afterRead = {};
            doc.onRangeRead = {};
            f.manager->document = previous;
            WindowsPersonalTestAccess::idle(service);
            const auto queue = WindowsPersonalTestAccess::queue(service);
            const auto saved = queue ? queue->stats().saved : 0;
            const bool paused = WindowsPersonalTestAccess::paused(service);
            wangshu::WindowsPersonalStore reopened(f.store->path());
            const auto after = reopened.readLearningFresh();
            const bool changed = before.revision != after.revision;
            const bool overwritten = changed || paused != resume;
            const bool expected = valid && persistent;
            const bool state = expected ? (pin ? after.data.pinned("nihao", "second") :
                after.data.entries.empty()) : !changed;
            const bool trigger = event.find("start-") == 0 || event.find("read-") == 0 ||
                event.find("after-") == 0 || late;
            const bool ok = fired == trigger && !doc.writes && !doc.selections &&
                !after.fromBackup && state && changed == expected && saved == unsigned(expected) &&
                bool(queue) == expected && paused == (valid && !persistent ? !resume : resume) &&
                (valid ? result == S_OK : FAILED(result)) && !extra &&
                (late ? callbacks.size() == 1 && FAILED(callbacks[0]) && !lateCalls : callbacks.empty()) &&
                (!host->duplicate || FAILED(host->duplicateResult));
            ++cases;
            failures += !ok;
            std::cout << "action=" << action << " event=" << event << " fired=" << fired
                      << " success=" << SUCCEEDED(result) << " extra=" << extra
                      << " lateCalls=" << lateCalls << " queue=" << bool(queue)
                      << " saved=" << saved << " disk=" << changed << " paused=" << paused
                      << " effect=" << overwritten << " writes=" << doc.writes
                      << " moves=" << doc.selections << " ok=" << ok << std::endl;
        }
    }
    std::cout << "cases=" << cases << " failures=" << failures << std::endl;
    return failures ? 1 : 0;
}

// Each stage runs in a fresh process, with a private, caller-owned test store.
static int manualRestartCheck(const std::filesystem::path& folder, int step) {
    expect(step >= 0 && step <= 5 && folder.is_absolute() &&
           folder.parent_path() == std::filesystem::path(modulePath()).parent_path() &&
           folder.filename().wstring().find(L"-learning-data") != std::wstring::npos,
           "Unexpected test folder or step");
    Fixture f(false);
    auto* service = f.service;
    auto* host = f.context;
    const auto path = (folder / L"reopen-test.json").wstring();
    f.store = std::make_unique<wangshu::WindowsPersonalStore>(path);
    if (step == 0) {
        expect(!std::filesystem::exists(path), "Reopen target already present");
        wangshu::PersonalData manual;
        manual.words = {{"nihao", "first"}, {"nihao", "second"}};
        f.store->merge(manual);
    }
    WindowsPersonalTestAccess::store(service, path);
    auto before = f.store->readLearningFresh();
    const bool pinned = step == 1 || step == 3;
    expect(!before.fromBackup && !before.data.enabled &&
           before.data.pinned("nihao", "second") == pinned &&
           !WindowsPersonalTestAccess::paused(service), "Prior process did not leave the intended state");
    f.type();
    expect(WindowsPersonalTestAccess::first(service) == (pinned ? "second" : "first"),
           "Prior change not visible in the live candidate list");
    if (step != 5) {
        auto command = step == 1 ? LearningCommand::Unpin : step == 3 ? LearningCommand::Forget :
            step == 4 ? LearningCommand::Pause : LearningCommand::Pin;
        expect(WindowsPersonalTestAccess::action(service, host, pinned ? 0u : 1u, command) == S_OK,
               "Action not accepted");
        WindowsPersonalTestAccess::idle(service);
    }
    const auto state = f.store->readLearningFresh();
    expect(!state.fromBackup && !state.data.enabled && !host->doc.writes && !host->doc.selections &&
           state.data.pinned("nihao", "second") == (step == 0 || step == 2) &&
           WindowsPersonalTestAccess::paused(service) == (step == 4) &&
           (state.revision != before.revision) == (step < 4), "Unexpected persisted action");
    std::cout << "step=" << step << " priorPin=" << pinned
              << " pin=" << state.data.pinned("nihao", "second")
              << " paused=" << WindowsPersonalTestAccess::paused(service)
              << " disk=" << (state.revision != before.revision) << " ok=1" << std::endl;
    return 0;
}

// The confirmation pass must not inherit a successful first pass.
// Exercise both a TSF composition and a local preedit over a live selection.
static int manualConfirmationChecks() {
    int failures = 0, cases = 0;
    for (bool selected : {false, true}) {
        for (bool pause : {false, true}) {
            for (const std::string event : {
                    "normal", "duplicate", "retained", "omitted", "failed", "partial",
                    "new-row", "focus", "denied", "read-private", "read-moved", "read-status",
                    "first-return-text", "first-return-private", "first-return-multiple"}) {
                Fixture f;
                auto* host = f.context;
                auto* service = f.service;
                auto& doc = host->doc;
                if (selected) doc.end = doc.start + 2;
                f.type();
                const auto original = doc.text;
                const auto before = f.store->readLearningFresh();
                auto* prior = f.manager->document;
                int passes = 0, reads = 0, lateReads = 0;
                bool fired = false, late = false;
                const bool valid = event == "normal" || event == "duplicate";
                doc.onRangeRead = [&] {
                    ++reads;
                    if (late) ++lateReads;
                    if (passes != 1 || fired || event.find("read-") != 0) return;
                    fired = true;
                    if (event == "read-private") doc.scope = IS_PRIVATE;
                    if (event == "read-moved") doc.start = doc.end = 0;
                    if (event == "read-status") host->statusResult = E_FAIL;
                };
                host->afterRead = [&] {
                    ++passes;
                    if (event.find("first-return-") == 0) {
                        fired = true;
                        if (event == "first-return-text") doc.text[6] = L'x';
                        if (event == "first-return-private") doc.scope = IS_PRIVATE;
                        if (event == "first-return-multiple") host->multiple = true;
                    }
                    if (event == "retained") fired = host->retainRead = true;
                    if (event == "omitted") fired = host->skipRead = true;
                    if (event == "duplicate") host->duplicate = true;
                    host->afterRead = [&] {
                        ++passes;
                        if (event == "failed") { host->dispatchResult = E_FAIL; fired = true; }
                        if (event == "partial") { host->readResult = S_FALSE; fired = true; }
                        if (event == "new-row") { WindowsPersonalTestAccess::refresh(service); fired = true; }
                        if (event == "focus") { f.manager->document = nullptr; fired = true; }
                        if (event == "denied") { host->statusResult = E_ACCESSDENIED; fired = true; }
                    };
                };
                const auto result = WindowsPersonalTestAccess::action(service, host, 1,
                    pause ? LearningCommand::Pause : LearningCommand::Pin);
                late = true;
                const auto callbacks = host->flush();
                host->afterRead = {};
                doc.onRangeRead = {};
                f.manager->document = prior;
                WindowsPersonalTestAccess::idle(service);
                wangshu::WindowsPersonalStore reopened(f.store->path());
                const auto after = reopened.readLearningFresh();
                const auto queue = WindowsPersonalTestAccess::queue(service);
                const bool disk = before.revision != after.revision;
                const bool paused = WindowsPersonalTestAccess::paused(service);
                const bool saved = valid && !pause;
                const bool ok = (valid ? result == S_OK && passes == 2 : FAILED(result) && fired) &&
                    !doc.writes && !doc.selections && (event == "first-return-text" || doc.text == original) &&
                    (!selected || original == L"beforeafter") && disk == saved &&
                    after.data.pinned("nihao", "second") == saved && bool(queue) == saved &&
                    (!queue || queue->stats().saved == 1) && paused == (valid && pause) && !lateReads &&
                    (event != "duplicate" || FAILED(host->duplicateResult)) &&
                    (event == "retained" ? callbacks.size() == 1 && FAILED(callbacks.front()) : callbacks.empty());
                ++cases;
                failures += !ok;
                std::cout << "selected=" << selected << " pause=" << pause << " event=" << event
                          << " passes=" << passes << " fired=" << fired << " reads=" << reads
                          << " late=" << lateReads << " disk=" << disk << " paused=" << paused
                          << " writes=" << doc.writes << " moves=" << doc.selections
                          << " ok=" << ok << std::endl;
            }
        }
    }
    std::cout << "cases=" << cases << " failures=" << failures << std::endl;
    return failures ? 1 : 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--confirmation") return manualConfirmationChecks();
    if (argc == 2 && std::string(argv[1]) == "--manual") return manualActionChecks();
    if (argc == 4 && std::string(argv[1]) == "--restart")
        return manualRestartCheck(std::filesystem::path(argv[2]), std::stoi(argv[3]));
    if (argc != 1) return 2;
    test("default-off selection commits text without creating ranking file",[]{Fixture f(false);f.type();expect(SUCCEEDED(f.choose())&&f.context->doc.text==L"beforesecondafter"&&!std::filesystem::exists(f.store->learningPath()),"Default-off selection learned or failed");});
    test("confirmed sync selection learns once and next lookup promotes term",[]{Fixture f;f.type();expect(f.key('2')&&f.count("second")==1&&f.context->doc.text==L"beforesecondafter","Confirmed key selection not learned");f.type();expect(WindowsPersonalTestAccess::first(f.service)=="second","Frequency absent from next actual TSF lookup");});
    test("queued selection does not learn until actual successful callback",[]{Fixture f;f.type();f.context->deferred=true;expect(SUCCEEDED(f.choose())&&f.count("second")==0,"Queueing learned prematurely");auto results=f.context->flush();expect(results.size()==1&&SUCCEEDED(results[0])&&f.count("second")==1&&f.context->doc.text==L"beforesecondafter","Async confirmed callback not learned exactly once");});
    test("repeated host DoEditSession cannot insert or learn twice",[]{Fixture f;f.type();f.context->duplicate=true;expect(f.key('2')&&f.count("second")==1&&f.context->doc.writes==1&&f.context->duplicateResult==E_ABORT,"Repeated callback repeated write/count");});
    test("rejected SetText does not learn and retry counts only once",[]{Fixture f;f.type();f.context->doc.denyText=true;auto before=f.context->doc.text;expect(!f.key('2')&&f.count("second")==0&&f.context->doc.text==before,"Refused write learned");f.context->doc.denyText=false;expect(f.key('2')&&f.count("second")==1,"Confirmed retry not counted once");});
    test("caret placement failure after applied text is consumed without learning",[]{Fixture f;f.type();f.context->doc.denySelection=true;expect(f.key('2')&&f.context->doc.text==L"beforesecondafter"&&f.count("second")==0&&f.context->doc.writes==1,"Caret refusal learned or forwarded applied key");});
    test("null cloned caret range is safe and does not learn",[]{Fixture f;f.type();f.context->doc.nullClone=true;expect(f.key('2')&&f.context->doc.text==L"beforesecondafter"&&f.count("second")==0,"Null range caused bad success/learning");});
    test("unreadable post-write text skips learning while consuming applied key",[]{Fixture f;f.type();f.context->doc.denyReadback=true;expect(f.key('2')&&f.context->doc.text==L"beforesecondafter"&&f.count("second")==0,"Unconfirmed insertion learned");});
    test("host-transformed insertion is not counted as selected term",[]{Fixture f;f.type();f.context->doc.transform=true;expect(f.key('2')&&f.context->doc.text==L"beforesecond!after"&&f.count("second")==0,"Transformed host text learned original choice");});
    test("password transition before callback refuses insertion and learning",[]{Fixture f;f.type();f.context->deferred=true;f.choose();auto before=f.context->doc.text;f.context->doc.scope=IS_PASSWORD;auto results=f.context->flush();expect(FAILED(results[0])&&f.context->doc.text==before&&f.count("second")==0,"Password candidate learned or inserted");});
    test("password transition during applied write prevents learning",[]{Fixture f;f.type();f.context->doc.passwordAfterWrite=true;expect(f.key('2')&&f.count("second")==0,"Post-write password transition learned");});
    test("secure console keyboard never records personal weights",[]{Fixture f(true,TF_TMAE_SECUREMODE|TF_TMAE_CONSOLE);f.type();expect(f.key(VK_SPACE)&&f.count("first")==0&&f.count("second")==0&&f.store->readLearningFresh().data.entries.empty(),"Secure activation learned personal input");});
    test("focus loss cancels queued selection without learning",[]{Fixture f;f.type();f.context->deferred=true;f.choose();auto before=f.context->doc.text;f.service->OnSetFocus(FALSE);auto results=f.context->flush();expect(!results.empty()&&results[0]==E_ABORT&&f.context->doc.text==before&&f.count("second")==0,"Focus-obsolete selection learned");});
    test("host edit after queue preserves fresh text and does not learn",[]{Fixture f;f.type();f.context->deferred=true;f.choose();f.context->doc.text.replace(6,5,L"fresh");auto before=f.context->doc.text;auto results=f.context->flush();expect(FAILED(results[0])&&f.context->doc.text==before&&f.count("second")==0,"Stale host edit was learned");});
    test("external preference revision disables old displayed selection",[]{Fixture f;f.type();auto state=f.store->readLearningFresh();f.store->modifyLearning(state.revision,[](wangshu::LearningData& data){data.enabled=false;});auto before=f.context->doc.text;expect(!f.key('2')&&f.context->doc.text==before&&f.count("second")==0,"Stale preference revision accepted");});
    test("temporary no-learn menu action pauses counts but keeps committed input",[]{Fixture f;f.type();expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Pause))&&WindowsPersonalTestAccess::paused(f.service),"Explicit pause action failed");expect(f.key('2')&&f.context->doc.text==L"beforesecondafter"&&f.count("second")==0&&f.store->readLearningFresh().data.enabled,"Pause changed persistent preference or learned");});
    test("pause invalidates queued selection and old response cannot learn",[]{Fixture f;f.type();f.context->deferred=true;f.choose();expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Pause)),"Pause action refused");auto before=f.context->doc.text;auto results=f.context->flush();expect(FAILED(results[0])&&f.context->doc.text==before&&f.count("second")==0,"Queued selection survived pause transition");});
    test("pin unpin and forget use exact active TSF candidate without text insertion",[]{Fixture f(false);f.type();auto before=f.context->doc.text;expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,1,LearningCommand::Pin)),"Pin enqueue failed");WindowsPersonalTestAccess::idle(f.service);WindowsPersonalTestAccess::refresh(f.service);expect(WindowsPersonalTestAccess::first(f.service)=="second"&&f.store->readLearningFresh().data.pinned("nihao","second"),"Pin not reflected in TSF");expect(f.context->doc.text==before&&f.context->doc.writes==0,"Pin inserted text");expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Unpin)),"Unpin enqueue failed");WindowsPersonalTestAccess::idle(f.service);WindowsPersonalTestAccess::refresh(f.service);expect(f.store->readLearningFresh().data.entries.empty(),"Unpin left overlay");expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,1,LearningCommand::Pin)),"Second pin enqueue failed");WindowsPersonalTestAccess::idle(f.service);WindowsPersonalTestAccess::refresh(f.service);expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Forget)),"Forget enqueue failed");WindowsPersonalTestAccess::idle(f.service);WindowsPersonalTestAccess::refresh(f.service);expect(f.store->readLearningFresh().data.entries.empty()&&f.store->readFresh().data.words.size()==2&&WindowsPersonalTestAccess::first(f.service)=="first","Forget deleted manual words or failed to refresh");});
    test("password field refuses explicit pin and temporary mode actions",[]{Fixture f;f.type();f.context->doc.scope=IS_PASSWORD;expect(FAILED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Pin))&&FAILED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Pause))&&f.store->readLearningFresh().data.entries.empty()&&!WindowsPersonalTestAccess::paused(f.service),"Private field allowed weight/mode mutation");});
    test("raw Enter and Escape do not treat composition as confirmed candidate",[]{Fixture f;f.type();expect(f.key(VK_RETURN)&&f.store->readLearningFresh().data.entries.empty(),"Raw Enter learned pinyin");f.type();expect(f.key(VK_ESCAPE)&&f.store->readLearningFresh().data.entries.empty(),"Escape learned cancelled input");});
    test("multiline shorthand phrase remains exact and is excluded from word learning",[]{Fixture f;wangshu::PersonalData manual;manual.phrases={{"thanks","First line\n数学 α 👩‍🔬"}};f.store->merge(manual);f.type("thanks");expect(f.key('1')&&f.context->doc.text==L"beforeFirst line\n数学 α 👩‍🔬after"&&f.store->readLearningFresh().data.entries.empty(),"Phrase changed or was retained as learned word");});
    test("no new unscoped CtrlShift shortcuts are swallowed",[]{Fixture f;BYTE old[256],keys[256];GetKeyboardState(old);std::copy_n(old,256,keys);keys[VK_CONTROL]|=0x80;keys[VK_SHIFT]|=0x80;SetKeyboardState(keys);bool passed=true;for(WPARAM key:{'P','F','N','L'}){BOOL eaten=TRUE;f.service->OnTestKeyDown(f.context,key,0,&eaten);passed&=!eaten;}SetKeyboardState(old);expect(passed,"New personal feature stole host shortcut");});
    test("resume from temporary no-learn counts only later confirmed selection",[]{Fixture f;f.type();WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Pause);f.key('2');expect(f.count("second")==0,"Paused selection counted");f.type();expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Pause))&&!WindowsPersonalTestAccess::paused(f.service),"Resume action failed");expect(f.key('2')&&f.count("second")==1,"Resume retroactively counted prior input or failed next count");});
    test("learning backup sharing failure consumes input and reports unsaved ranking",[]{Fixture f;auto state=f.store->readLearningFresh();state=f.store->modifyLearning(state.revision,[](wangshu::LearningData& data){data.pin("dummy","temporary",true,100);});f.store->modifyLearning(state.revision,[](wangshu::LearningData& data){data.forget("dummy","temporary");});f.type();auto before=wangshu::WindowsPersonalStore::readExternal(f.store->learningPath());HANDLE handle=CreateFileW((f.store->learningPath()+L".bak").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);expect(handle!=INVALID_HANDLE_VALUE,"Owned sharing-fault handle unavailable");BOOL inserted=f.key('2');WindowsPersonalTestAccess::idle(f.service);CloseHandle(handle);expect(inserted&&f.context->doc.text==L"beforesecondafter"&&f.count("second")==0&&wangshu::WindowsPersonalStore::readExternal(f.store->learningPath())==before&&WindowsPersonalTestAccess::saveWarning(f.service),"Write failure learned, reset source, duplicated input or reported successful save");});
    test("external ranking change after queue rejects old asynchronous selection",[]{Fixture f;f.type();f.context->deferred=true;f.choose();auto state=f.store->readLearningFresh();f.store->modifyLearning(state.revision,[](wangshu::LearningData& data){data.pin("nihao","first",true,100);});auto before=f.context->doc.text;auto result=f.context->flush();expect(FAILED(result[0])&&f.context->doc.text==before&&f.count("second")==0,"Queued selection ignored new ranking revision");});
    test("stale pin action after moved caret refuses overlay mutation",[]{Fixture f;f.type();f.context->doc.start=f.context->doc.end=2;expect(FAILED(WindowsPersonalTestAccess::action(f.service,f.context,1,LearningCommand::Pin))&&f.store->readLearningFresh().data.entries.empty(),"Pin trusted old candidate after caret moved");});
    test("turning auto-learning off preserves manual pin and existing weight",[]{Fixture f;f.type();expect(f.key('2')&&f.count("second")==1,"Initial confirmed background word did not finish saving");f.type();expect(WindowsPersonalTestAccess::first(f.service)=="second"&&SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Pin)),"Confirmed word was not pinned at the visible row");WindowsPersonalTestAccess::idle(f.service);auto state=f.store->readLearningFresh();f.store->modifyLearning(state.revision,[](wangshu::LearningData& data){data.enabled=false;});WindowsPersonalTestAccess::refresh(f.service);expect(WindowsPersonalTestAccess::first(f.service)=="second"&&f.key('1')&&f.count("second")==1&&f.store->readLearningFresh().data.pinned("nihao","second"),"Disabled learning reset previous data or increased count");});
    test("numeric password transition rejects queued learning selection",[]{Fixture f;f.type();f.context->deferred=true;f.choose();auto before=f.context->doc.text;f.context->doc.scope=IS_NUMERIC_PASSWORD;auto result=f.context->flush();expect(FAILED(result[0])&&f.context->doc.text==before&&f.count("second")==0,"Numeric password allowed candidate learning");});
    test("corrupt ranking fallback does not reset file or disable usable manual candidates",[]{Fixture f;{std::ofstream out(std::filesystem::path(f.store->learningPath()),std::ios::binary);out<<"owned broken ranking";}f.type();expect(f.key('2')&&f.context->doc.text==L"beforesecondafter"&&wangshu::WindowsPersonalStore::readExternal(f.store->learningPath())=="owned broken ranking"&&f.store->readFresh().data.words.size()==2,"Fallback reset corrupt data or broke ordinary input");});
    test("menu snapshot cannot apply pin to replacement candidate after modal reentry",[]{Fixture f(false);f.type();auto proof=WindowsPersonalTestAccess::snapshot(f.service);auto state=f.store->readLearningFresh();f.store->modifyLearning(state.revision,[](wangshu::LearningData& data){data.pin("nihao","second",true,100);});WindowsPersonalTestAccess::refresh(f.service);expect(FAILED(WindowsPersonalTestAccess::staleAction(f.service,f.context,1,proof,"second"))&&!f.store->readLearningFresh().data.pinned("nihao","first"),"Old menu acted on replacement row");});
    test("host edit returns while storage is blocked and focus cancels unclaimed learning",[]{Fixture f;f.type();LearningStorageHold hold(f.store->learningPath());auto began=GetTickCount64();bool inserted=f.key('2');auto elapsed=GetTickCount64()-began;auto queue=WindowsPersonalTestAccess::queue(f.service);bool background=queue&&queue->stats().pending>0;std::cout<<"OBSERVED generated_mock_host_key_elapsed_ms="<<elapsed<<std::endl;f.service->OnSetFocus(FALSE);hold.unlock();WindowsPersonalTestAccess::idle(f.service);expect(inserted&&background&&elapsed<3000&&f.context->doc.text==L"beforesecondafter"&&f.count("second")==0&&queue->stats().cancelled==1,"Host waited on storage or obsolete focus published learning");});
    test("temporary no-learn cancels already confirmed but unclaimed background word",[]{Fixture f;f.type();LearningStorageHold hold(f.store->learningPath());expect(f.key('2'),"First confirmed insertion failed");f.type();expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Pause)),"Pause with blocked pending storage failed");hold.unlock();WindowsPersonalTestAccess::idle(f.service);expect(f.count("second")==0&&WindowsPersonalTestAccess::paused(f.service)&&f.context->doc.text==L"beforesecondnihaoafter","Pending confirmed word survived privacy cancellation or text was rolled back");});
    test("forget from the visible menu wins over a prior unclaimed learned selection",[]{
        Fixture f;
        auto original=f.store->readLearningFresh();
        f.store->modifyLearning(original.revision,[](wangshu::LearningData& data){
            data.record("nihao","second",wangshu::WindowsPersonalStore::learningNow());
        });
        f.type();
        expect(WindowsPersonalTestAccess::first(f.service)=="second","Frequency fixture not visible");
        LearningStorageHold hold(f.store->learningPath());
        expect(f.key('1')&&f.context->doc.text==L"beforesecondafter","Selected text was not committed");
        f.type();
        expect(WindowsPersonalTestAccess::first(f.service)=="second","Forget target not at selected candidate");
        auto before=f.context->doc.text;
        expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,0,LearningCommand::Forget)),
               "Forget action rejected before the worker");
        hold.unlock();
        WindowsPersonalTestAccess::idle(f.service);
        auto stats=WindowsPersonalTestAccess::queue(f.service)->stats();
        expect(f.context->doc.text==before&&stats.saved==1&&stats.superseded==1&&!stats.cancelled&&!stats.conflicts&&
               !WindowsPersonalTestAccess::saveWarning(f.service)&&
               f.store->readLearningFresh().data.entries.empty(),
               "Background learning won or the explicit forget changed the host document");
    });
    test("manual action returns under blocked storage and focus cancels before claim",[]{Fixture f(false);f.type();auto before=f.store->readLearningFresh();LearningStorageHold hold(f.store->learningPath());auto began=GetTickCount64();auto result=WindowsPersonalTestAccess::action(f.service,f.context,1,LearningCommand::Pin);auto elapsed=GetTickCount64()-began;auto queue=WindowsPersonalTestAccess::queue(f.service);f.service->OnSetFocus(FALSE);hold.unlock();WindowsPersonalTestAccess::idle(f.service);expect(SUCCEEDED(result)&&elapsed<3000&&queue&&queue->stats().cancelled==1&&f.store->readLearningFresh().revision==before.revision,"manual focus cancellation blocked or published");});
    test("detected private or password scope cancels pending manual action",[]{for(InputScope scope:{IS_PRIVATE,IS_PASSWORD}){Fixture f(false);f.type();auto before=f.store->readLearningFresh();LearningStorageHold hold(f.store->learningPath());expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,1,LearningCommand::Pin)),"enqueue failed");f.context->doc.scope=scope;expect(!WindowsPersonalTestAccess::checkScope(f.service,f.context),"private scope accepted");hold.unlock();WindowsPersonalTestAccess::idle(f.service);expect(f.store->readLearningFresh().revision==before.revision&&WindowsPersonalTestAccess::queue(f.service)->stats().cancelled==1,"detected private transition published");}});
    test("manual write conflict reports unsaved and keeps actual data",[]{Fixture f(false);f.type();LearningStorageHold hold(f.store->learningPath());expect(SUCCEEDED(WindowsPersonalTestAccess::action(f.service,f.context,1,LearningCommand::Pin)),"enqueue failed");auto state=f.store->readLearningFresh();wangshu::LearningData changed=state.data;changed.pin("nihao","other",true,100);{std::ofstream out(std::filesystem::path(f.store->learningPath()),std::ios::binary);out<<changed.serialize();}hold.unlock();WindowsPersonalTestAccess::idle(f.service);auto actual=f.store->readLearningFresh();expect(WindowsPersonalTestAccess::saveWarning(f.service)&&actual.data.pinned("nihao","other")&&!actual.data.pinned("nihao","second"),"conflict was silent or replaced concurrent data");});
    test("all learning fixtures release TSF and deferred-session references",[]{expect(objectCount==0,"Learning fixture leaked COM state");});
    std::cout<<"RESULT passed="<<passed<<" failed="<<failed<<" total="<<(passed+failed)<<"; actual production PE TSF/mock host and Win32 persistence, management GUI/real Windows NOT_RUN"<<std::endl;return failed?1:0;
}

#endif // WANGSHU_LEARNING_FIXTURES_ONLY
