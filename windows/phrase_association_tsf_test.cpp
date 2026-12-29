// Production TSF + synthetic text store and private per-test personal data.
// Prepared here; Windows build/runtime acceptance NOT_RUN in the Linux executor.
#define main unused_baseline_tsf_main
#include "../tests/tsf_edit_test.cpp"
#undef main
#include <functional>
struct WindowsPersonalTestAccess {
 static std::shared_ptr<const void> suggestionRequest(TextService* s){
     return s->predictionRequest;
 }
 static void requestSyntheticSuggestions(TextService* s, ITfContext* c){s->requestCalculation(c,false);}
 static bool protectedScope(TextService* s){return s->privateInput;}
 // The fixture never constructs a recognizer or starts a capture process.
 // These are three separate lifecycles, not a combined impossible state.
 static void seedVoiceFlags(TextService* s,const std::string& state) {
     if(state=="recording")s->listening=true;
     if(state=="review")s->voiceReview="pending";
     if(state=="recovery")s->voiceRecovery="saved";
 }
 static bool voiceFlagsMatch(TextService* s,ITfContext* context,
                             const std::string& state,bool preserve,bool stale=false) {
     const bool bound=preserve&&state!="recovery";
     return s->voiceTarget==(bound?context:nullptr)&&bool(s->voicePosition)==bound&&
         (!bound||s->voicePositionEdited==stale)&&s->listening==(preserve&&state=="recording")&&
         s->voiceReview==(preserve&&state=="review"?"pending":"")&&
         s->voiceRecovery==(preserve&&state=="recovery"?"saved":"")&&
         !s->localVoice.active()&&!s->recognizer&&!s->recoContext;
 }
 static void describeVoiceFlags(TextService* s) {
     std::cout<<" target="<<bool(s->voiceTarget)<<" position="<<bool(s->voicePosition)
              <<" listening="<<s->listening<<" review="<<!s->voiceReview.empty()
              <<" recovery="<<!s->voiceRecovery.empty();
 }
 // Model an already acknowledged insertion without starting an actual
 // capture, posting keys or requiring a popup timer in a headless host.
 static void seedAcknowledgedSpeech(TextService* s, ITfContext* context) {
     const wangshu::voice_position::Snapshot original{L"he",2};
     const wangshu::voice_position::Snapshot inserted{L"henew",5};
     auto owner=std::shared_ptr<ITfContext>(retain(context));
     s->voiceUndo=std::make_unique<TextService::VoiceUndo>(TextService::VoiceUndo{
         std::move(owner),inserted,{2,5,L"",original},GetTickCount64()+20000,{}});
     ++s->voiceUndoGeneration;
 }
 static void dispatchUndo(TextService* s, ITfContext* context) {
     s->undoVoiceWrite(context);
 }
 static bool voiceBound(TextService* s, ITfContext* context) {
     return s->voiceTarget==context&&s->voicePosition&&!s->voicePositionEdited;
 }
 static void store(TextService* s,const std::wstring& path){s->personalStore=std::make_unique<wangshu::WindowsPersonalStore>(path);}
 static void pause(TextService* s){s->noLearn=true;s->invalidatePending();}
 static void english(TextService* s){s->chinese=false;}
 static void math(TextService* s,bool enabled=true){s->math=enabled;}
 static bool pending(TextService* s){return static_cast<bool>(s->predictionRequest);}
 static void tick(TextService* s){
     if(!pending(s))return;
     s->predictionRequest->due = {};
     SendMessageW(s->predictionWindow,WM_TIMER,PredictionTimer,0);
 }
 static void expire(TextService* s){s->predictionRequest->expires=0;tick(s);}
 static bool calculating(TextService* s){return s->predictionWork!=nullptr;}
 static HWND dispatchWindow(TextService* s){return s->predictionWindow;}
 static const std::vector<wangshu::Candidate>& displayedPredictions(TextService* s){return s->builtinCandidates;}
 static void enhancer(TextService* s,wangshu::PredictionTask::Enhance provider){s->predictionProvider={std::move(provider),{}};}
 static void provider(TextService* s,wangshu::PredictionTask::Provider provider){s->predictionProvider=std::move(provider);}
 static void restricted(TextService* s){s->updateInputPrivacy(true);}
 static auto preparation(TextService* s){return s->predictionPreparation;}
 static void simulatePredictionPaint(TextService* s){s->paintedPredictionGeneration=s->calculationGeneration;}
 static void predictionMouse(HWND window,UINT message){
     TextService::WindowProc(window,message,0,MAKELPARAM(20,77));
 }
};
static int passed=0,failed=0;
static void expect(bool ok){if(!ok)throw std::runtime_error("phrase association contract");}
static void test(const char* name,const std::function<void()>& run){try{run();++passed;std::cout<<"PASS "<<name<<std::endl;}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<" :: "<<e.what()<<std::endl;}}
struct Fixture {
 TextService* s=new TextService;Manager* m=new Manager;Context* c=new Context;
 std::unique_ptr<wangshu::WindowsPersonalStore> store;
 explicit Fixture(bool observe=false,bool usePopup=false){moduleHandle=GetModuleHandleW(nullptr);GUID id{};CoCreateGuid(&id);wchar_t name[40];StringFromGUID2(id,name,40);auto folder=std::filesystem::path(modulePath()).parent_path()/L"phrase-association-fixtures"/name;store=std::make_unique<wangshu::WindowsPersonalStore>((folder/L"personal.json").wstring());wangshu::PersonalData data;data.phrases={{"",u8"你好世界"},{"","hello wonderful world"}};store->merge(data);m->supportsUI=true;m->document=new DocumentManager(c);c->documentManager=m->document;c->supportsEditSink=observe;expect(SUCCEEDED(s->ActivateEx(m,409,usePopup?0:TF_TMAE_UIELEMENTENABLEDONLY)));WindowsPersonalTestAccess::store(s,store->path());text(L"he");}
 ~Fixture(){c->flush();s->Deactivate();s->Release();c->Release();m->Release();}
 void text(const std::wstring& value){c->doc.value=value;c->doc.cursor=static_cast<LONG>(value.size());c->doc.selectionEnd=-1;}
 void enabled(bool value=true){auto old=store->readLearningFresh();store->modifyLearning(old.revision,[&](wangshu::LearningData& x){x.phraseAssociations=value;});}
 void builtin(bool value=true){
     auto old=store->readLearningFresh();
     store->modifyLearning(old.revision,[&](wangshu::LearningData& x){x.builtinPredictions=value;});
 }
 void numeric(bool value=true){
     auto old=store->readLearningFresh();
     store->modifyLearning(old.revision,[&](wangshu::LearningData& x){x.numericPredictions=value;});
 }
 void cursorPredictions(bool value){
     auto old=store->readLearningFresh();
     store->modifyLearning(old.revision,[&](wangshu::LearningData& x){x.cursorPredictions=value;});
 }
 void release(WPARAM key=VK_END){ScriptedKeyboardState state;BOOL eaten=TRUE;expect(SUCCEEDED(s->OnTestKeyUp(c,key,0,&eaten))&&!eaten);}
 void waitPrediction(){
     auto expires=GetTickCount64()+1200;
     while(WindowsPersonalTestAccess::pending(s)&&GetTickCount64()<expires){
         WindowsPersonalTestAccess::tick(s);
         if(WindowsPersonalTestAccess::pending(s))Sleep(2);
     }
     expect(!WindowsPersonalTestAccess::pending(s));
 }
 void waitBase(){
     auto expires=GetTickCount64()+700;
     while(!m->element&&WindowsPersonalTestAccess::pending(s)&&GetTickCount64()<expires){
         WindowsPersonalTestAccess::tick(s);
         if(!m->element)Sleep(2);
     }
     expect(m->element&&WindowsPersonalTestAccess::pending(s));
 }
 ITfCandidateListUIElementBehavior* ui(){ITfCandidateListUIElementBehavior* p=nullptr;expect(m->element&&SUCCEEDED(m->element->QueryInterface(IID_ITfCandidateListUIElementBehavior,reinterpret_cast<void**>(&p))));return p;}
 std::wstring at(UINT index){auto p=ui();BSTR b=nullptr;auto result=p->GetString(index,&b);p->Release();expect(SUCCEEDED(result));std::wstring value(b,SysStringLen(b));SysFreeString(b);return value;}
 std::wstring first(){return at(0);}
 HRESULT choose(){auto p=ui();auto h=p->Finalize();p->Release();return h;}
};

#include "../tests/tsf_edit_record.h"

namespace {

static void notifySelection(Context* context,bool changed=true,bool updated=false,bool scope=false,
                            std::function<void()> duringSelection={}){
    expect(context->editSink!=nullptr);
    const auto sink=retain(context->editSink);
    auto record=new SelectionEditRecord(changed,updated?&context->doc:nullptr,scope?&context->doc:nullptr);
    record->onSelection=std::move(duringSelection);
    const auto result=sink->OnEndEdit(context,99,record);
    record->Release();
    expect(SUCCEEDED(result));
}

static void dispatchHostChanges(){
    MSG message{};
    while(PeekMessageW(&message,nullptr,WM_APP,0xBFFF,PM_REMOVE))DispatchMessageW(&message);
}

static void startNextChoice(Fixture& f){
    f.builtin();
    WindowsPersonalTestAccess::english(f.s);
    f.text(L"THE WEATH");
    f.release('H');
    f.waitPrediction();
    expect(f.first()==L"ER");
}

static void nextAfterChoiceChecks(){
    test("builtin choice and external edit refresh the same next words",[]{
        std::wstring first;
        for(bool choose:{false,true}){
            Fixture f(true);
            f.cursorPredictions(false);
            startNextChoice(f);
            auto* element=f.ui();
            const auto stale=retain(element);
            element->Release();
            if(choose)expect(SUCCEEDED(stale->Finalize()));
            else{f.text(L"THE WEATHER");notifySelection(f.c,true,true);}
            expect(!WindowsPersonalTestAccess::pending(f.s));
            dispatchHostChanges();
            expect(f.c->doc.value==L"THE WEATHER"&&f.c->doc.cursor==11);
            if(!WindowsPersonalTestAccess::pending(f.s)){
                throw std::runtime_error(choose?"accepted suffix did not queue next words":"external edit did not queue next words");
            }
            f.waitPrediction();
            if(choose)expect(f.first()==first);
            else first=f.first();
            const int writes=f.c->doc.textWrites;
            expect(writes==(choose?1:0)&&FAILED(stale->Finalize())&&f.c->doc.textWrites==writes);
        }
    });
    test("builtin choice follow-up is discarded on focus loss before dispatch",[]{
        Fixture f(true);startNextChoice(f);
        expect(SUCCEEDED(f.choose())&&f.c->doc.textWrites==1);
        f.s->OnSetFocus(FALSE);dispatchHostChanges();f.waitPrediction();
        expect(!f.m->element&&f.c->doc.value==L"THE WEATHER"&&f.c->doc.textWrites==1);
    });
    test("successful caret callback at the wrong location cannot start a follow-up",[]{
        Fixture f(true);startNextChoice(f);
        f.c->afterSelection=[&]{f.c->doc.cursor=2;};
        expect(SUCCEEDED(f.choose())&&f.c->doc.value==L"THE WEATHER"&&f.c->doc.cursor==2);
        dispatchHostChanges();expect(!WindowsPersonalTestAccess::pending(f.s)&&f.c->doc.textWrites==1);
    });
    test("unreported replacement after choice prevents follow-up for the old edit",[]{
        Fixture f(true);startNextChoice(f);
        expect(SUCCEEDED(f.choose())&&f.c->doc.textWrites==1);
        f.text(L"THE WEATHXX");
        dispatchHostChanges();expect(!WindowsPersonalTestAccess::pending(f.s)&&f.c->doc.value==L"THE WEATHXX");
    });
    test("private scope after a choice prevents a follow-up text read",[]{
        Fixture f(true);startNextChoice(f);
        int reads=-1;
        f.c->afterSelection=[&]{f.c->scope=IS_PRIVATE;f.c->doc.noRead=true;reads=f.c->fullReads;};
        expect(SUCCEEDED(f.choose())&&f.c->doc.textWrites==1&&reads>=0);
        dispatchHostChanges();
        expect(!WindowsPersonalTestAccess::pending(f.s)&&f.c->fullReads==reads&&f.c->doc.value==L"THE WEATHER");
    });
    test("failed host acknowledgement does not trigger or replay a follow-up",[]{
        Fixture f(true);startNextChoice(f);
        f.c->doc.writeThenFail=true;
        expect(FAILED(f.choose())&&f.c->doc.textWrites==1);
        dispatchHostChanges();
        expect(!WindowsPersonalTestAccess::pending(f.s)&&f.c->doc.value==L"THE WEATHER"&&f.c->doc.textWrites==1);
    });
}

static void checkScopeNotifications(){
    test("property-only PRIVATE edit revokes speech review immediately",[]{
        Fixture f(true);
        expect(TextServiceTestAccess::stageVoice(f.s,f.c,"speech"));
        const auto before=f.c->doc.value;
        const int reads=f.c->fullReads;
        f.c->scope=IS_PRIVATE;
        notifySelection(f.c,false,false,true);
        expect(!TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.value==before&&f.c->fullReads==reads);
    });
    test("property-only PIN edit retires displayed personal suggestions",[]{
        Fixture f(true);
        f.enabled();
        f.release();
        expect(f.m->element&&f.first()==L"llo");
        auto* opened=f.ui();
        const auto old=retain(opened);
        opened->Release();
        const auto before=f.c->doc.value;
        f.c->scope=IS_NUMERIC_PIN;
        notifySelection(f.c,false,false,true);
        dispatchHostChanges();
        expect(!f.m->element&&FAILED(old->Finalize())&&f.c->doc.value==before);
    });
    test("pending speech does not survive PRIVATE to DEFAULT with the same caret",[]{
        Fixture f(true);
        expect(TextServiceTestAccess::stageVoice(f.s,f.c,"speech"));
        const auto before=f.c->doc.value;
        f.c->scope=IS_PRIVATE;
        notifySelection(f.c,false,false,true);
        f.c->scope=IS_DEFAULT;
        notifySelection(f.c,false,false,true);
        dispatchHostChanges();
        expect(!TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.value==before);
        expect(TextServiceTestAccess::stageVoice(f.s,f.c,"new speech"));
    });
    test("unreadable selection during scope notification discards speech",[]{
        Fixture f(true);
        expect(TextServiceTestAccess::stageVoice(f.s,f.c,"speech"));
        const auto before=f.c->doc.value;
        f.c->doc.noSelection=true;
        notifySelection(f.c,false,false,true);
        expect(!TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.value==before);
    });
    test("scope query from old editor cannot revoke replacement speech",[]{
        Fixture f(true);
        auto next=std::shared_ptr<Context>(new Context,[](Context* value){value->Release();});
        next->supportsEditSink=true;
        next->documentManager=f.m->document;
        next->doc.value=L"replacement";
        next->doc.cursor=11;
        expect(TextServiceTestAccess::stageVoice(f.s,f.c,"old speech"));
        f.c->scope=IS_PRIVATE;
        bool switched=false;
        f.c->onInputScope=[&]{
            if(std::exchange(switched,true))return;
            static_cast<DocumentManager*>(f.m->document)->setTop(next.get());
            f.s->OnSetFocus(f.m->document,f.m->document);
            expect(TextServiceTestAccess::stageVoice(f.s,next.get(),"new speech"));
        };
        notifySelection(f.c,false,false,true);
        f.c->onInputScope={};
        dispatchHostChanges();
        expect(switched&&TextServiceTestAccess::hasVoice(f.s)&&next->doc.value==L"replacement");
    });
    test("unchanged ordinary scope preserves active speech review",[]{
        Fixture f(true);
        expect(TextServiceTestAccess::stageVoice(f.s,f.c,"speech"));
        auto before=f.c->doc.value;
        notifySelection(f.c,false,false,true);
        dispatchHostChanges();
        expect(TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.value==before);
    });
}

static bool confirmVoice(Fixture& fixture) {
    BOOL eaten = FALSE;
    expect(SUCCEEDED(scriptedKeyDown(fixture.s, fixture.c, VK_RETURN, &eaten)));
    return eaten != FALSE;
}

static void voiceEditNotificationChecks() {
    test("returning to a previous caret does not revive a reviewed voice result", [] {
        Fixture f(true, true);
        expect(TextServiceTestAccess::stageVoice(f.s, f.c, "speech"));
        f.c->doc.cursor = 0;
        notifySelection(f.c);
        f.c->doc.cursor = 2;
        notifySelection(f.c);
        expect(confirmVoice(f));
        expect(f.c->doc.textWrites == 0 && f.c->doc.value == L"he");
        expect(TextServiceTestAccess::recovery(f.s));
        expect(TextServiceTestAccess::rebind(f.s, f.c) && confirmVoice(f));
        expect(f.c->doc.textWrites == 1 && f.c->doc.value == L"hespeech");
    });
    test("a restored document during capture requires explicit repositioning", [] {
        Fixture f(true, true);
        expect(TextServiceTestAccess::beginVoice(f.s, f.c));
        f.c->doc.value = L"XY";
        notifySelection(f.c, false, true);
        f.c->doc.value = L"he";
        notifySelection(f.c, false, true);
        TextServiceTestAccess::resultVoice(f.s, "speech");
        expect(!TextServiceTestAccess::hasVoice(f.s) && TextServiceTestAccess::recovery(f.s));
        expect(f.c->doc.textWrites == 0 && f.c->doc.value == L"he");
    });
    test("a returned selection cannot revive a voice undo", [] {
        Fixture f(true, true);
        expect(TextServiceTestAccess::stageVoice(f.s, f.c, "speech") && confirmVoice(f));
        expect(TextServiceTestAccess::canUndoSpeech(f.s));
        const LONG after = f.c->doc.cursor;
        f.c->doc.cursor = 2;
        notifySelection(f.c);
        f.c->doc.cursor = after;
        notifySelection(f.c);
        expect(!TextServiceTestAccess::canUndoSpeech(f.s));
        expect(f.c->doc.value == L"hespeech" && f.c->doc.textWrites == 1);
    });
    test("a claimed voice undo cannot delete after an external edit and restore", [] {
        Fixture f(true, true);
        expect(TextServiceTestAccess::stageVoice(f.s, f.c, "speech") && confirmVoice(f));
        ScriptedKeyboardState modifiers(true, true);
        BOOL eaten = FALSE;
        expect(SUCCEEDED(f.s->OnTestKeyDown(f.c, 'Z', 0, &eaten)) && eaten);
        f.c->doc.value = L"heOTHER!";
        notifySelection(f.c, false, true);
        f.c->doc.value = L"hespeech";
        notifySelection(f.c, false, true);
        expect(SUCCEEDED(f.s->OnKeyDown(f.c, 'Z', 0, &eaten)) && eaten);
        expect(f.c->doc.value == L"hespeech" && f.c->doc.textWrites == 1);
    });
    test("only the confirmed speech edit and empty notifications preserve its undo", [] {
        // Model the completion within the original write session. An update
        // covering the entire document matches only if the insert filled it.
        for (const bool whole : {false, true}) {
            Fixture f(true, true);
            const std::wstring original = whole ? L"" : L"he";
            f.text(original);
            expect(TextServiceTestAccess::stageVoice(f.s, f.c, "speech"));
            unsigned delivered = 0, ranges = 0;
            const LONG begin = static_cast<LONG>(original.size());
            f.c->beforeWriteUnlock = [&] {
                expect(f.c->writeClient && *f.c->writeClient == 409);
                expect(f.c->doc.value == original + L"speech" && f.c->doc.textWrites == 1);
                ++delivered;
                if (whole) {
                    notifySelection(f.c, true, true);
                    return;
                }
                const auto sink = retain(f.c->editSink);
                auto* record = new SelectionEditRecord(true, &f.c->doc, nullptr);
                record->onTextNext = [&](ITfRange** out, ULONG* count) -> HRESULT {
                    if (ranges++) return S_FALSE;
                    *out = new Range(f.c->doc, begin, begin + 6);
                    *count = 1;
                    return S_OK;
                };
                auto result = sink->OnEndEdit(f.c, 99, record);
                record->Release();
                expect(result == S_OK);
            };
            expect(confirmVoice(f) && delivered == 1 && (whole || ranges == 2));
            expect(TextServiceTestAccess::canUndoSpeech(f.s));
            notifySelection(f.c, false, false);
            expect(TextServiceTestAccess::canUndoSpeech(f.s));
            ScriptedKeyboardState modifiers(true, true);
            BOOL eaten = FALSE;
            expect(SUCCEEDED(f.s->OnTestKeyDown(f.c, 'Z', 0, &eaten)) && eaten);
            expect(SUCCEEDED(f.s->OnKeyDown(f.c, 'Z', 0, &eaten)) && eaten);
            expect(f.c->doc.value == original && f.c->doc.cursor == begin);
            expect(f.c->doc.textAttempts == 2 && f.c->doc.textWrites == 2);
            expect(!TextServiceTestAccess::canUndoSpeech(f.s));
        }

        // Preserve the old sequence as a separate conflict. It reports the
        // whole document, including the earlier "he", after the lock closed.
        // An identical rewrite and a delayed wide report look the same here.
        for (const std::string mode : {"wide", "rewrite", "claimed"}) {
            Fixture f(true, true);
            expect(TextServiceTestAccess::stageVoice(f.s, f.c, "speech") && confirmVoice(f));
            expect(!f.c->writeClient && TextServiceTestAccess::canUndoSpeech(f.s));
            ScriptedKeyboardState modifiers(true, true);
            BOOL eaten = FALSE;
            const bool claimed = mode == "claimed";
            if (claimed) expect(SUCCEEDED(f.s->OnTestKeyDown(f.c, 'Z', 0, &eaten)) && eaten);
            if (mode != "wide") f.c->doc.value.replace(0, 8, L"hespeech");
            f.c->ownWriteSession = true;
            notifySelection(f.c, true, true);
            f.c->ownWriteSession = false;
            notifySelection(f.c, false, false);
            expect(!TextServiceTestAccess::canUndoSpeech(f.s));
            if (claimed) {
                expect(SUCCEEDED(f.s->OnKeyDown(f.c, 'Z', 0, &eaten)) && eaten);
            } else {
                expect(SUCCEEDED(f.s->OnTestKeyDown(f.c, 'Z', 0, &eaten)) && !eaten);
            }
            expect(f.c->doc.value == L"hespeech" && f.c->doc.cursor == 8);
            expect(f.c->doc.textAttempts == 1 && f.c->doc.textWrites == 1);
        }
    });
}

static void selectionNotificationChecks(){
    test("host selection queues a read-only refresh after the callback",[]{
        Fixture f(true);f.enabled();f.cursorPredictions(true);
        f.c->doc.cursor=1;
        notifySelection(f.c);dispatchHostChanges();
        expect(!f.m->element);
        const auto reads=f.c->fullReads;
        f.c->doc.cursor=2;
        notifySelection(f.c);
        expect(!f.m->element&&f.c->fullReads==reads);
        dispatchHostChanges();
        expect(f.first()==L"llo"&&f.c->doc.value==L"he"&&f.c->doc.textWrites==0);
    });
    test("host selection invalidates a candidate even when cursor predictions are disabled",[]{
        Fixture f(true);f.enabled();f.cursorPredictions(false);f.release('E');
        expect(f.c->editSink!=nullptr);
        auto* item=f.ui();
        f.c->doc.cursor=1;notifySelection(f.c);
        f.c->doc.cursor=2;notifySelection(f.c);
        const auto selection=item->Finalize();item->Release();
        expect(FAILED(selection)&&f.c->doc.textWrites==0);
        expect(FAILED(f.choose())&&f.c->doc.textWrites==0);
        dispatchHostChanges();
        expect(!f.m->element&&f.c->doc.value==L"he");
    });
    test("same-position external text update refreshes with movement disabled",[]{
        Fixture f(true);f.enabled();f.cursorPredictions(false);f.release('E');
        expect(f.first()==L"llo");
        const auto reads=f.c->fullReads;
        f.c->doc.value=L"HE";
        notifySelection(f.c,false,true);
        expect(f.c->fullReads==reads);
        dispatchHostChanges();
        expect(f.first()==L"LLO"&&f.c->doc.value==L"HE"&&f.c->doc.textWrites==0);
    });
    test("own writes and unchanged selection cause no notification refresh",[]{
        Fixture f(true);f.enabled();f.cursorPredictions(true);
        const auto reads=f.c->fullReads;
        notifySelection(f.c,false);
        f.c->ownWriteSession=true;notifySelection(f.c);
        dispatchHostChanges();
        expect(!f.m->element&&f.c->fullReads==reads);
    });
    test("password selection notifications never read document text",[]{
        Fixture f(true);f.enabled();f.cursorPredictions(true);f.c->scope=IS_PASSWORD;
        const auto reads=f.c->fullReads;
        notifySelection(f.c);dispatchHostChanges();
        expect(!f.m->element&&f.c->fullReads==reads);
    });
    test("focus loss detaches the sink and cancels a queued refresh",[]{
        Fixture f(true);f.enabled();f.cursorPredictions(true);
        notifySelection(f.c);
        f.s->OnSetFocus(FALSE);dispatchHostChanges();
        expect(!f.c->editSink&&!f.m->element&&f.c->fullReads==0);
        f.s->OnSetFocus(TRUE);
        notifySelection(f.c);dispatchHostChanges();
        expect(f.first()==L"llo");
    });
    test("context push and pop bind only the current document top",[]{
        Fixture f(true);f.enabled();f.cursorPredictions(true);
        notifySelection(f.c);
        auto* document=static_cast<DocumentManager*>(f.m->document);
        auto* rawTop=new Context;
        auto top=retain(rawTop);rawTop->Release();
        top->supportsEditSink=true;top->documentManager=document;
        top->doc.value=L"你好";top->doc.cursor=2;
        document->setTop(top.get());
        f.s->OnPushContext(top.get());dispatchHostChanges();
        expect(!f.c->editSink&&!f.m->element);
        notifySelection(top.get());dispatchHostChanges();
        expect(f.first()==L"世界");
        document->setTop(f.c);
        f.s->OnPopContext(top.get());dispatchHostChanges();
        expect(!top->editSink);
        notifySelection(f.c);dispatchHostChanges();
        expect(f.first()==L"llo"&&f.c->doc.textWrites==0);
    });
}

constexpr wchar_t ModelText[]=L"竞争对手的价格远低于";
struct DelayedModel {
    std::atomic<bool> entered{false},release{false},finished{false};
    std::atomic<unsigned> signals{0};
    bool releaseOnCancel=false;
    static std::shared_ptr<DelayedModel> start(Fixture& f,bool releaseOnCancel=false){
        auto state=std::make_shared<DelayedModel>();
        state->releaseOnCancel=releaseOnCancel;
        WindowsPersonalTestAccess::enhancer(f.s,[state](const auto& base,const auto&,const auto&,
                wangshu::PredictionTask::Cancellation& cancellation){
            if(!cancellation.attach(state.get(),[](void* payload){
                auto* state=static_cast<DelayedModel*>(payload);
                ++state->signals;
                if(state->releaseOnCancel)state->release=true;
            }))return std::vector<wangshu::Candidate>{};
            const auto detach=[](wangshu::PredictionTask::Cancellation* bound){bound->detach();};
            std::unique_ptr<wangshu::PredictionTask::Cancellation,decltype(detach)> binding(&cancellation,detach);
            state->entered=true;
            const auto expires=GetTickCount64()+1000;
            while(!state->release.load()&&GetTickCount64()<expires)Sleep(1);
            auto items=base;
            items.insert(items.begin()+1,{"市场","模型下一词",0});
            state->finished=true;
            return items;
        });
        f.builtin();f.text(ModelText);f.release();f.waitBase();
        const auto deadline=GetTickCount64()+1000;
        while(!state->entered.load()&&GetTickCount64()<deadline)Sleep(1);
        expect(state->entered.load());
        expect(f.first()==L"是"&&f.at(1)==L"是乎");
        return state;
    }
    void waitFinished(){
        const auto expires=GetTickCount64()+1000;
        while(!finished.load()&&GetTickCount64()<expires)Sleep(1);
        expect(finished.load());
    }
    void finish(){
        release=true;
        waitFinished();
    }
};
}

namespace {
struct PreparationProbe {
    std::atomic<unsigned> starts{0},calls{0};
    std::atomic<bool> released{false},finished{false};
    static std::shared_ptr<PreparationProbe> install(Fixture& f){
        auto state=std::make_shared<PreparationProbe>();
        WindowsPersonalTestAccess::provider(f.s,{
            [state](const auto& base,const auto&,const auto&,auto&){
                ++state->calls;
                auto result=base;
                result.insert(result.begin()+1,{"市场","模型下一词",0});
                return result;
            },
            [state]{
                ++state->starts;
                const auto deadline=GetTickCount64()+3000;
                while(!state->released&&GetTickCount64()<deadline)Sleep(1);
                state->finished=true;
            }
        });
        return state;
    }
    void waitStarted(){
        const auto deadline=GetTickCount64()+1000;
        while(!starts&&GetTickCount64()<deadline)Sleep(1);
        expect(starts==1);
    }
    void finish(){
        released=true;
        const auto deadline=GetTickCount64()+1000;
        while(!finished&&GetTickCount64()<deadline)Sleep(1);
        expect(finished);
    }
};
}

static int preparationSuite(){
 test("activation, disabled, English, numeric, paused, private and secure input skip preparation",[]{
     for(int mode=0;mode<8;++mode){
         Fixture f;expect(!WindowsPersonalTestAccess::preparation(f.s));
         auto work=PreparationProbe::install(f);
         if(mode)f.builtin();
         if(mode==1)WindowsPersonalTestAccess::english(f.s);
         if(mode==2){f.numeric();WindowsPersonalTestAccess::math(f.s);}
         if(mode==3)WindowsPersonalTestAccess::pause(f.s);
         if(mode==4)WindowsPersonalTestAccess::restricted(f.s);
         if(mode>=5){
             const DWORD flags[]={TF_TMAE_SECUREMODE,TF_TMAE_COMLESS,TF_TMAE_CONSOLE};
             expect(SUCCEEDED(f.s->Deactivate()));
             expect(SUCCEEDED(f.s->ActivateEx(f.m,409,flags[mode-5])));
             WindowsPersonalTestAccess::store(f.s,f.store->path());
             work=PreparationProbe::install(f);
         }
         f.text(ModelText);f.release();f.waitPrediction();
         expect(!WindowsPersonalTestAccess::preparation(f.s)&&!work->starts&&!work->calls);
     }
 });
 test("preparation needs no editor read and does not delay base words",[]{
     Fixture f;auto work=PreparationProbe::install(f);
     f.builtin();f.text(ModelText);
     unsigned reads=0;
     f.c->doc.onRangeRead=[&](LONG,LONG){++reads;};
     f.release();work->waitStarted();
     expect(reads==0&&!work->calls);
     f.waitBase();expect(reads&&f.at(1)==L"是乎"&&!work->calls);
     const auto atBase=reads;
     WindowsPersonalTestAccess::tick(f.s);expect(reads==atBase);
     f.c->doc.onRangeRead={};
     work->finish();f.waitPrediction();
     expect(work->calls==1&&f.at(1)==L"市场"&&f.c->doc.textWrites==0);
 });
 test("expiry, further typing and focus loss retain only the text-free preparation",[]{
     Fixture f;auto work=PreparationProbe::install(f);
     f.builtin();f.text(ModelText);f.release();work->waitStarted();
     auto task=WindowsPersonalTestAccess::preparation(f.s);
     f.waitBase();WindowsPersonalTestAccess::expire(f.s);
     expect(f.at(1)==L"是乎"&&!work->calls);
     f.release();f.release();f.s->OnSetFocus(FALSE);
     expect(!WindowsPersonalTestAccess::pending(f.s)&&!f.m->element);
     f.s->OnSetFocus(TRUE);f.release();f.waitBase();
     expect(WindowsPersonalTestAccess::preparation(f.s)==task&&!work->calls);
     work->finish();f.waitPrediction();
     expect(work->starts==1&&work->calls==1&&f.at(1)==L"市场");
 });
 test("disabling suggestions before preparation finishes prevents a text query",[]{
     Fixture f;auto work=PreparationProbe::install(f);
     f.builtin();f.text(ModelText);f.release();work->waitStarted();
     f.waitBase();f.builtin(false);work->finish();f.waitPrediction();
     expect(!work->calls&&FAILED(f.choose())&&f.c->doc.textWrites==0);
 });
 test("deactivation does not wait for preparation or leak it into reactivation",[]{
     Fixture f;auto prior=PreparationProbe::install(f);
     f.builtin();f.text(ModelText);f.release();prior->waitStarted();
     auto old=WindowsPersonalTestAccess::preparation(f.s);
     expect(SUCCEEDED(f.s->Deactivate())&&!prior->finished&&!WindowsPersonalTestAccess::preparation(f.s));
     expect(!WindowsPersonalTestAccess::pending(f.s)&&!WindowsPersonalTestAccess::dispatchWindow(f.s));
     expect(SUCCEEDED(f.s->ActivateEx(f.m,409,TF_TMAE_UIELEMENTENABLEDONLY)));
     WindowsPersonalTestAccess::store(f.s,f.store->path());
     auto next=PreparationProbe::install(f);
     f.release();next->waitStarted();f.waitBase();
     expect(WindowsPersonalTestAccess::preparation(f.s)!=old);
     prior->finish();WindowsPersonalTestAccess::tick(f.s);
     expect(!prior->calls&&!next->calls&&f.at(1)==L"是乎");
     next->finish();f.waitPrediction();
     expect(next->calls==1&&f.at(1)==L"市场"&&f.c->doc.textWrites==0);
 });
 test("preparation fixtures release COM and timer references",[]{expect(objectCount==0&&predictionWindowCount==0);});
 std::cout<<"RESULT "<<passed<<" passed, "<<failed<<" failed; text-free model preparation under mock TSF"<<std::endl;
 return failed?1:0;
}

static int enhancementSuite(){
 test("reentrant speech requires a distinct attached and readable editor", [] {
     for (const std::string change : {"same", "private", "unattached", "readonly", "ordinary"}) {
         Fixture f(true);
         auto next = std::shared_ptr<Context>(new Context, [](Context* value) { value->Release(); });
         next->supportsEditSink = change != "unattached";
         next->documentManager = f.m->document;
         next->doc.value = L"second";
         next->doc.cursor = 6;
         if (change == "private") next->scope = IS_PRIVATE;
         if (change == "readonly") next->documentStatus.dwDynamicFlags = TS_SD_READONLY;
         auto* target = change == "same" ? f.c : next.get();
         bool called = false, accepted = false;
         int reads = 0;
         target->doc.onRangeRead = [&](LONG, LONG) { ++reads; };
         notifySelection(f.c, false, false, false, [&] {
             called = true;
             if (target != f.c) {
                 static_cast<DocumentManager*>(f.m->document)->setTop(target);
                 f.s->OnSetFocus(f.m->document, f.m->document);
             }
             accepted = TextServiceTestAccess::stageVoice(f.s, target, "review");
         });
         target->doc.onRangeRead = {};
         expect(called && accepted == (change == "ordinary") &&
                (accepted ? reads > 0 : reads == 0) &&
                !f.c->doc.textAttempts && !next->doc.textAttempts);
     }
 });
 test("cancelled worker cannot deliver a completed result",[]{
     auto task=wangshu::PredictionTask::enhance(
         [](const auto& base,const auto&,const auto&,auto&){return base;},{{"word","",0}},"a","");
     expect(bool(task));
     const auto deadline=GetTickCount64()+1000;
     while(!task->ready()&&GetTickCount64()<deadline)Sleep(1);
     expect(task->ready());
     task->cancel();
     expect(task->take().empty());
 });
 test("base precedes slow model; retired TSF UI cannot insert a newly reordered row",[]{
     Fixture f;auto work=DelayedModel::start(f);
     auto old=f.ui();expect(SUCCEEDED(old->SetSelection(1)));
     work->finish();f.waitPrediction();
     expect(FAILED(old->Finalize()));old->Release();
     expect(f.c->doc.value==ModelText&&f.first()==L"是"&&f.at(1)==L"市场");
     auto ui=f.ui();expect(SUCCEEDED(ui->SetSelection(1))&&SUCCEEDED(ui->Finalize()));ui->Release();
     expect(f.c->doc.value==std::wstring(ModelText)+L"市场");
 });
 test("mouse release cannot choose a different word after the model reorders rows",[]{
     Fixture f;auto work=DelayedModel::start(f);
     // Use a hidden message target distinct from the timer-only window.
     auto destroy=[](std::remove_pointer_t<HWND>* w){if(w)DestroyWindow(w);};
     std::unique_ptr<std::remove_pointer_t<HWND>,decltype(destroy)> window(
         CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,moduleHandle,nullptr),destroy);
     expect(static_cast<bool>(window));
     SetWindowLongPtrW(window.get(),GWLP_USERDATA,reinterpret_cast<LONG_PTR>(f.s));
     WindowsPersonalTestAccess::simulatePredictionPaint(f.s);
     WindowsPersonalTestAccess::predictionMouse(window.get(),WM_LBUTTONDOWN);
     work->finish();f.waitPrediction();
     WindowsPersonalTestAccess::simulatePredictionPaint(f.s);
     WindowsPersonalTestAccess::predictionMouse(window.get(),WM_LBUTTONUP);
     expect(f.c->doc.value==ModelText&&f.at(1)==L"市场");
     WindowsPersonalTestAccess::predictionMouse(window.get(),WM_LBUTTONDOWN);
     WindowsPersonalTestAccess::predictionMouse(window.get(),WM_LBUTTONUP);
     expect(f.c->doc.value==std::wstring(ModelText)+L"市场");
 });
 test("model deadline keeps the base list and does not block a later base request",[]{
     Fixture f;auto work=DelayedModel::start(f);
     WindowsPersonalTestAccess::expire(f.s);
     expect(f.at(1)==L"是乎"&&!WindowsPersonalTestAccess::pending(f.s));
     WindowsPersonalTestAccess::english(f.s);
     f.text(L"THE WEATH");f.release();f.waitPrediction();
     expect(f.first()==L"ER");
     work->finish();WindowsPersonalTestAccess::tick(f.s);
     expect(f.first()==L"ER"&&f.c->doc.value==L"THE WEATH");
 });
 test("model result is discarded after a caret change without a notification",[]{
     Fixture f;auto work=DelayedModel::start(f);
     f.c->doc.cursor=1;work->finish();f.waitPrediction();
     expect(f.at(1)==L"是乎"&&FAILED(f.choose())&&f.c->doc.value==ModelText);
 });
 test("model result is discarded after focus loss",[]{
     Fixture f;auto work=DelayedModel::start(f,true);
     f.s->OnSetFocus(FALSE);work->waitFinished();f.waitPrediction();
     expect(work->signals==1&&!f.m->element&&f.c->doc.value==ModelText);
 });
 test("an eligible replacement runs after the retired enhancement releases its slot",[]{
     Fixture f;auto prior=DelayedModel::start(f);
     WindowsPersonalTestAccess::expire(f.s);
     expect(prior->signals==1&&!prior->finished);
     auto calls=std::make_shared<std::atomic<unsigned>>(0);
     WindowsPersonalTestAccess::enhancer(f.s,[calls](const auto& base,const auto&,const auto&,auto&){
         ++*calls;
         auto result=base;
         result.insert(result.begin()+1,{"预算","模型下一词",0});
         return result;
     });
     f.release();f.waitBase();
     expect(f.at(1)==L"是乎"&&calls->load()==0&&!prior->finished);
     prior->finish();
     f.waitPrediction();
     expect(prior->signals==1&&calls->load()==1&&f.at(1)==L"预算"&&f.c->doc.value==ModelText);
 });
 test("selection cancels a pending model before the deferred edit runs",[]{
     Fixture f;auto work=DelayedModel::start(f);
     f.c->deferred=true;expect(SUCCEEDED(f.choose()));
     work->finish();f.waitPrediction();
     // The deferred fixture calls DoEditSession directly. Emulate the host's
     // write lock here and test the missing-lock case independently below.
     f.c->ownWriteSession=true;
     auto result=f.c->flush();
     f.c->ownWriteSession=false;
     expect(result.size()==1&&SUCCEEDED(result[0])&&f.c->doc.value==std::wstring(ModelText)+L"是");
 });
 test("deferred candidate without write permission cannot read or edit", [] {
     Fixture f;
     f.enabled();
     f.release();
     expect(f.first() == L"llo");
     f.c->deferred = true;
     expect(SUCCEEDED(f.choose()));
     bool read = false;
     f.c->doc.onRead = [&] { read = true; };
     const auto result = f.c->flush();
     f.c->doc.onRead = {};
     expect(result.size() == 1 && FAILED(result.front()) && !read &&
            !f.c->doc.textAttempts && !f.c->doc.selectionAttempts && f.c->doc.value == L"he");
 });
 test("applied candidate survives late host changes without retry or caret movement", [] {
     for (const std::string change : {"focus", "lock", "private", "notice", "readonly", "failed"}) {
         Fixture f(true);
         f.enabled();
         f.release();
         expect(f.first() == L"llo");
         auto* saved = f.m->document;
         auto& doc = f.c->doc;
         doc.afterWrite = [&] {
             if (change == "focus") f.m->document = nullptr;
             if (change == "lock") f.c->lockResult = E_FAIL;
             if (change == "private") f.c->scope = IS_PRIVATE;
             if (change == "notice") notifySelection(f.c);
             if (change == "readonly") f.c->documentStatus.dwDynamicFlags = TS_SD_READONLY;
             if (change == "failed") doc.writeThenFail = true;
         };
         auto* old = f.ui();
         old->Finalize();
         old->Finalize();
         old->Release();
         f.m->document = saved;
         expect(doc.value == L"hello" && doc.textAttempts == 1 && doc.textWrites == 1 &&
                doc.selectionAttempts == 0 && f.c->queued.empty());
     }
 });
 test("an enhancement that drops a base next word leaves the base display selectable",[]{
     Fixture f;f.builtin();f.text(ModelText);
     WindowsPersonalTestAccess::enhancer(f.s,[](const auto& base,const auto&,const auto&,auto&){
         return std::vector<wangshu::Candidate>{base.front(),{"市场","模型下一词",0}};
     });
     f.release();f.waitBase();auto original=f.ui();f.waitPrediction();
     expect(f.at(1)==L"是乎"&&SUCCEEDED(original->SetSelection(1))&&SUCCEEDED(original->Finalize()));
     original->Release();
     expect(f.c->doc.value==std::wstring(ModelText)+L"是乎"&&f.c->doc.textWrites==1);
 });
 test("prediction fixtures release COM references and windows",[]{expect(objectCount==0&&predictionWindowCount==0);});
 std::cout<<"RESULT "<<passed<<" passed, "<<failed<<" failed; two-stage Windows prediction, mock TSF only"<<std::endl;
 return failed?1:0;
}

#ifdef WANGSHU_NEXT_WORD_DEV
static int bundledModelSuite(){
 test("pinned runtime and model execute through production TSF prediction",[]{
     Fixture f;f.builtin();f.text(ModelText);f.release();f.waitBase();f.waitPrediction();
     expect(f.first()==L"是"&&f.at(1)==L"市场"&&f.at(2)==L"是乎");
     auto ui=f.ui();expect(SUCCEEDED(ui->SetSelection(1))&&SUCCEEDED(ui->Finalize()));ui->Release();
     expect(f.c->doc.value==std::wstring(ModelText)+L"市场");
 });
 test("invalid optional bundle leaves base words selectable",[]{
     Fixture f;auto absent=std::filesystem::path(modulePath()).parent_path()/L"missing-model-fixture";
     WindowsPersonalTestAccess::provider(f.s,wangshu::makeBundledNextWord(absent));
     f.builtin();f.text(ModelText);f.release();f.waitBase();f.waitPrediction();
     expect(f.first()==L"是"&&f.at(1)==L"是乎");
 });
 std::cout<<"RESULT "<<passed<<" passed, "<<failed<<" failed; pinned model with production code under mock TSF"<<std::endl;
 return failed?1:0;
}
#endif

static int lateCandidateSuite(){
 for(int mode=0;mode<3;++mode){
     const char* name=mode==0?"caret moved during insertion query":
                      mode==1?"same-length replacement during insertion query":
                              "selection expanded during insertion query";
     test(name,[mode]{
         Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);
         f.text(L"You can see the p");f.release('P');f.waitPrediction();
         expect(f.first()==L"oint");
         auto ui=f.ui();
         bool queried=false;
         f.c->beforeInsertionQuery=[&]{
             queried=true;
             auto& doc=f.c->doc;
             if(mode==0)doc.cursor=3;
             if(mode==1)doc.value.back()=L'x';
             if(mode==2){doc.cursor=4;doc.selectionEnd=7;}
         };
         ui->Finalize();ui->Release();
         const auto& doc=f.c->doc;
         expect(queried&&doc.textWrites==0);
         expect(doc.value==(mode==1?L"You can see the x":L"You can see the p"));
         expect(doc.cursor==(mode==0?3:mode==1?17:4));
         expect(doc.selectionEnd==(mode==2?7:-1));
     });
 }
 std::cout<<"RESULT "<<passed<<" passed, "<<failed<<" failed; late candidate queries, mock TSF only"<<std::endl;
 return failed?1:0;
}

static int builtinSuite(){
 test("built-in flag persists independently and can return to legacy format",[]{
     Fixture f;f.enabled();auto old=f.store->readLearningFresh();
     expect(old.data.phraseAssociations&&!old.data.builtinPredictions);
     f.store->modifyLearning(old.revision,[](wangshu::LearningData& data){data.pin("nihao","你好",true,100);});
     f.builtin();
     wangshu::WindowsPersonalStore reopened(f.store->path());
     auto saved=reopened.readLearningFresh();
     expect(saved.data.phraseAssociations&&saved.data.builtinPredictions&&!saved.data.numericPredictions&&saved.data.pinned("nihao","你好"));
     expect(wangshu::WindowsPersonalStore::readExternal(reopened.learningPath()).find("\"version\":7")!=std::string::npos);
     f.builtin(false);
     auto restored=reopened.readLearningFresh();
     expect(restored.data.phraseAssociations&&!restored.data.builtinPredictions&&restored.data.pinned("nihao","你好"));
     expect(wangshu::WindowsPersonalStore::readExternal(reopened.learningPath()).find("\"version\":2")!=std::string::npos);
 });
 test("default off does not request editor text",[]{
     Fixture f;bool read=false;f.c->doc.onRead=[&]{read=true;};
     f.release();f.waitPrediction();expect(!read&&!f.m->element);
 });
 test("disabled caret preference persists and legacy defaults preserve navigation behavior",[]{
     Fixture f;f.enabled();f.builtin();f.numeric();auto previous=f.store->readLearningFresh();
     expect(previous.data.cursorPredictions&&wangshu::WindowsPersonalStore::readExternal(f.store->learningPath()).find("\"version\":3")!=std::string::npos);
     f.cursorPredictions(false);
     wangshu::WindowsPersonalStore reopened(f.store->path());auto changed=reopened.readLearningFresh();
     expect(!changed.data.cursorPredictions&&changed.data.builtinPredictions&&changed.data.phraseAssociations&&
            wangshu::WindowsPersonalStore::readExternal(reopened.learningPath()).find("\"version\":4")!=std::string::npos);
     f.cursorPredictions(true);
     auto restored=reopened.readLearningFresh();
     expect(restored.revision!=previous.revision&&
            wangshu::WindowsPersonalStore::readExternal(reopened.learningPath())==previous.data.serialize());
 });
 test("disabled movement avoids provider reads but ordinary input still refreshes",[]{
     Fixture f;f.builtin();f.cursorPredictions(false);WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");
     bool read=false;f.c->doc.onRead=[&]{read=true;};
     for(auto key:{VK_LEFT,VK_RIGHT,VK_UP,VK_DOWN,VK_HOME,VK_END})f.release(key);
     expect(!read&&!f.m->element&&!WindowsPersonalTestAccess::pending(f.s));
     f.release('H');f.waitPrediction();expect(read&&f.first()==L"ER");
 });
 test("turned-off cursor setting rejects a queued movement choice",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");
     f.release(VK_DOWN);f.waitPrediction();expect(f.first()==L"ER");
     f.c->deferred=true;expect(SUCCEEDED(f.choose()));f.cursorPredictions(false);
     auto outcome=f.c->flush();expect(outcome.size()==1&&FAILED(outcome[0])&&f.c->doc.value==L"THE WEATH");
 });
 test("disabling movement during a saved-phrase snapshot prevents publication",[]{
     Fixture f;f.enabled();bool disabled=false;
     f.c->doc.onRead=[&]{if(!disabled){disabled=true;f.cursorPredictions(false);}};
     f.release(VK_RIGHT);expect(disabled&&!f.m->element);
     f.release('E');expect(f.first()==L"llo");
 });
 test("independent exact arithmetic remains available with movement prediction off",[]{
     Fixture f;f.builtin();f.cursorPredictions(false);WindowsPersonalTestAccess::math(f.s);f.text(L"2+2=");
     f.release(VK_LEFT);expect(f.first()==L"4"&&!WindowsPersonalTestAccess::pending(f.s));
 });
 test("English completion is computed after key-up and selected row is appended",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");
     bool read=false;f.c->doc.onRead=[&]{read=true;};f.release();
     expect(!read&&!f.m->element&&WindowsPersonalTestAccess::pending(f.s));
     f.waitPrediction();expect(read&&f.first()==L"ER");
     const auto second=f.at(1);
     expect(!second.empty()&&second!=L"ER");
     auto p=f.ui();expect(SUCCEEDED(p->SetSelection(1)));auto committed=p->Finalize();p->Release();
     expect(SUCCEEDED(committed)&&f.c->doc.value==L"THE WEATH"+second);
 });
 test("Chinese next-word choice preserves separated right-side text",[]{
     Fixture f;f.builtin();f.text(L"你想不想，之后再说");f.c->doc.cursor=4;f.release();
     f.waitPrediction();
     const auto& candidates=WindowsPersonalTestAccess::displayedPredictions(f.s);
     auto retained=std::find_if(candidates.begin(),candidates.end(),[](const auto& row){
         return row.text=="一起"&&row.annotation=="语料下一词";
     });
     expect(retained!=candidates.end()&&f.c->doc.textWrites==0);
     const auto choice=static_cast<UINT>(retained-candidates.begin());
     expect(f.at(choice)==L"一起");
     auto p=f.ui();expect(SUCCEEDED(p->SetSelection(choice)));auto committed=p->Finalize();p->Release();
     expect(SUCCEEDED(committed));
     expect(f.c->doc.value==L"你想不想一起，之后再说"&&f.c->doc.textWrites==1&&f.c->doc.cursor==6);
 });
 test("Chinese completion and next-word lanes both arrive through the native worker",[]{
     Fixture f;f.builtin();f.text(L"一个小，之后");f.c->doc.cursor=3;f.release();
     f.waitPrediction();
     const auto& values=WindowsPersonalTestAccess::displayedPredictions(f.s);
     expect(values.size()>=2&&values.size()<=8&&values[0].annotation=="语料补全"&&
            values[1].annotation=="语料下一词"&&values[1].text=="男孩");
     const auto alternate=f.at(1);
     expect(alternate==wide(values[1].text)&&f.c->doc.value==L"一个小，之后");
     auto p=f.ui();expect(SUCCEEDED(p->SetSelection(1)));
     auto result=p->Finalize();p->Release();
     expect(SUCCEEDED(result)&&f.c->doc.value==L"一个小"+alternate+L"，之后"&&
            f.c->doc.textWrites==1&&f.c->doc.cursor==5);
 });
 test("queued alternate-lane selection cannot insert after the caret changes",[]{
     Fixture f;f.builtin();f.text(L"一个小，之后");f.c->doc.cursor=3;f.release();f.waitPrediction();
     auto p=f.ui();expect(SUCCEEDED(p->SetSelection(1)));f.c->deferred=true;
     expect(SUCCEEDED(p->Finalize()));p->Release();
     f.c->doc.cursor=1;auto result=f.c->flush();
     expect(result.size()==1&&FAILED(result[0])&&f.c->doc.value==L"一个小，之后");
 });
 test("English completion after a sentence period preserves the following sentence",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);
     const std::wstring prefix=L"The note ended. THE WEATH";
     f.text(prefix+L". Thanks.");f.c->doc.cursor=static_cast<LONG>(prefix.size());
     f.release();f.waitPrediction();expect(f.first()==L"ER");
     expect(SUCCEEDED(f.choose())&&f.c->doc.value==prefix+L"ER. Thanks.");
 });
 test("native timer dispatch publishes without taking focus",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");
     auto focus=GetFocus();f.release();
     auto window=WindowsPersonalTestAccess::dispatchWindow(f.s);
     expect(window&&FindWindowExW(HWND_MESSAGE,nullptr,PredictionWindowClass,nullptr)==window&&!IsWindowVisible(window));
     auto expires=GetTickCount64()+1000;
     while(WindowsPersonalTestAccess::pending(f.s)&&GetTickCount64()<expires){
         MSG message{};
         if(PeekMessageW(&message,window,WM_TIMER,WM_TIMER,PM_REMOVE))DispatchMessageW(&message);
         else Sleep(2);
     }
     expect(!WindowsPersonalTestAccess::pending(f.s)&&f.first()==L"ER");
     expect(GetFocus()==focus&&f.c->doc.value==L"THE WEATH");
 });
 test("personal phrase takes precedence when both flags are on",[]{
     Fixture f;f.enabled();f.builtin();f.release();expect(f.first()==L"llo"&&!WindowsPersonalTestAccess::pending(f.s));
 });
 test("exact arithmetic takes precedence over built-in predictions",[]{
     Fixture f;WindowsPersonalTestAccess::math(f.s);f.text(L"2+2=");
     f.release();expect(f.first()==L"4"&&!WindowsPersonalTestAccess::pending(f.s));
 });
 test("numeric mode appends a date unit without modifying digits or right-side text",[]{
     Fixture f;f.numeric();WindowsPersonalTestAccess::math(f.s);f.text(L"日期：2026，备注");
     f.c->doc.cursor=7;f.release();f.waitPrediction();
     expect(f.first()==L"年"&&f.c->doc.value==L"日期：2026，备注");
     expect(SUCCEEDED(f.choose())&&f.c->doc.value==L"日期：2026年，备注");
 });
 test("ordinary and numeric predictions have independent opt-in and scope",[]{
     Fixture f;f.builtin();f.text(L"Time: 09");f.release();f.waitPrediction();expect(!f.m->element);
     WindowsPersonalTestAccess::math(f.s);f.release();f.waitPrediction();expect(!f.m->element);
     f.numeric();f.builtin(false);f.release();f.waitPrediction();expect(f.first()==L":");
     WindowsPersonalTestAccess::math(f.s,false);WindowsPersonalTestAccess::english(f.s);
     f.text(L"THE WEATH");f.release();f.waitPrediction();expect(!f.m->element);
     f.builtin();f.release();f.waitPrediction();expect(f.first()==L"ER");
 });
 test("restricted number field has no date suggestion",[]{
     Fixture f;f.numeric();WindowsPersonalTestAccess::math(f.s);f.c->scope=IS_DIGITS;
     f.text(L"日期：2026");f.release();f.waitPrediction();expect(!f.m->element);
 });
 test("mode change after numeric selection rejects a queued suffix",[]{
     Fixture f;f.numeric();WindowsPersonalTestAccess::math(f.s);f.text(L"日期：2026");
     f.release();f.waitPrediction();expect(f.first()==L"年");
     f.c->deferred=true;expect(SUCCEEDED(f.choose()));WindowsPersonalTestAccess::math(f.s,false);
     auto outcome=f.c->flush();expect(outcome.size()==1&&FAILED(outcome[0])&&f.c->doc.value==L"日期：2026");
 });
 test("disabling numeric predictions rejects a queued date suffix",[]{
     Fixture f;f.builtin();f.numeric();WindowsPersonalTestAccess::math(f.s);f.text(L"日期：2026");
     f.release();f.waitPrediction();expect(f.first()==L"年");
     f.c->deferred=true;expect(SUCCEEDED(f.choose()));f.numeric(false);
     auto outcome=f.c->flush();expect(outcome.size()==1&&FAILED(outcome[0])&&f.c->doc.value==L"日期：2026");
     f.c->deferred=false;f.text(L"1/3+1/6=");f.release();expect(f.first()==L"1/2");
 });
 test("restricted scopes refuse before requesting editor text",[]{
     for(auto scope:{IS_PASSWORD,IS_PRIVATE,IS_URL,IS_EMAIL_SMTPEMAILADDRESS,IS_DIGITS}){
         Fixture f;f.builtin();f.c->scope=scope;bool read=false;f.c->doc.onRead=[&]{read=true;};
         f.release();f.waitPrediction();expect(!read&&!f.m->element);
     }
 });
 test("moving the caret while the worker is active discards publication",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");
     f.release();WindowsPersonalTestAccess::tick(f.s);expect(WindowsPersonalTestAccess::calculating(f.s));
     f.c->doc.cursor=4;f.waitPrediction();expect(!f.m->element&&f.c->doc.value==L"THE WEATH");
 });
 test("switching focus cancels the running suggestion",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");
     f.release();WindowsPersonalTestAccess::tick(f.s);expect(WindowsPersonalTestAccess::calculating(f.s));
     f.s->OnSetFocus(FALSE);f.waitPrediction();expect(!f.m->element&&f.c->doc.value==L"THE WEATH");
 });
 test("focus reentry during snapshot capture cannot start a worker",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");
     f.release();f.c->afterRead=[&]{f.s->OnSetFocus(FALSE);};
     f.waitPrediction();expect(!f.m->element&&!WindowsPersonalTestAccess::calculating(f.s));
 });
 test("same caret with changed right-side text rejects queued insertion",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH, later");
     f.c->doc.cursor=9;f.release();f.waitPrediction();expect(f.first()==L"ER");
     f.c->deferred=true;expect(SUCCEEDED(f.choose()));f.c->doc.value=L"THE WEATH, again";
     auto outcome=f.c->flush();expect(outcome.size()==1&&FAILED(outcome[0])&&f.c->doc.value==L"THE WEATH, again");
 });
 test("switching preference off rejects an already queued insertion",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");f.release();f.waitPrediction();
     f.c->deferred=true;expect(SUCCEEDED(f.choose()));f.builtin(false);
     auto outcome=f.c->flush();expect(outcome.size()==1&&FAILED(outcome[0])&&f.c->doc.value==L"THE WEATH");
 });
 test("expiration invalidates a running request and never inserts",[]{
     Fixture f;f.builtin();WindowsPersonalTestAccess::english(f.s);f.text(L"THE WEATH");
     f.release();WindowsPersonalTestAccess::tick(f.s);expect(WindowsPersonalTestAccess::calculating(f.s));
     WindowsPersonalTestAccess::expire(f.s);f.waitPrediction();
     expect(!f.m->element&&f.c->doc.value==L"THE WEATH");
 });
 test("fixtures release COM references and timer windows",[]{expect(objectCount==0&&predictionWindowCount==0);});
 std::cout<<"RESULT "<<passed<<" passed, "<<failed<<" failed; Windows native prediction, mock TSF only"<<std::endl;
 return failed?1:0;
}

// Claim one review through preflight. A different review must not inherit the key.
static int voiceConfirmClaimSuite(){
    const ScriptedKeyboardState keys;
    for(WPARAM key:{VK_RETURN,VK_SPACE}){
        for(int scenario=0;scenario<22;++scenario){
            Fixture f(true);
            const LPARAM message=scenario==9?0x40000001:1;
            const auto original=f.c->doc.value;
            bool changed=false;
            auto replace=[&]{
                changed=TextServiceTestAccess::stageVoice(f.s,f.c,scenario==2?"old":"new");
            };
            expect(TextServiceTestAccess::stageVoice(f.s,f.c,"old"));
            BOOL claimed=FALSE,consumed=FALSE;
            if(scenario==3)f.c->onStatus=replace;
            if(scenario<10||scenario>=12)expect(f.s->OnTestKeyDown(f.c,key,message,&claimed)==S_OK&&claimed);
            if(scenario==1||scenario==2||scenario==4||scenario==6)replace();
            if(scenario==4||scenario==7)
                expect(f.s->OnTestKeyDown(f.c,key,message,&claimed)==S_OK&&claimed);
            if(scenario==5||scenario==10)f.c->onStatus=replace;
            if(scenario==12||scenario==13)f.c->onStatus=[&]{
                f.c->onStatus=[&]{
                    changed=TextServiceTestAccess::stageVoice(f.s,f.c,scenario==12?"new":"old");
                };
            };
            if(scenario>=14){
                const WPARAM other=key==VK_RETURN?VK_SPACE:VK_RETURN;
                BOOL extra=FALSE;
                if(scenario==14||scenario==17||scenario>=20)replace();
                if(scenario==16||scenario==18||scenario==21)
                    expect(f.s->OnTestKeyDown(f.c,key,message+1,&extra)==S_OK&&extra);
                else
                    expect(f.s->OnTestKeyDown(f.c,other,message,&extra)==S_OK&&extra);
                if(scenario==15||scenario==16)replace();
                if(scenario==17||scenario==19){
                    BOOL up=FALSE;
                    expect(f.s->OnKeyUp(f.c,other,2,&up)==S_OK);
                }
            }
            if(scenario==6){
                BOOL up=FALSE;
                expect(f.s->OnTestKeyUp(f.c,key,2,&up)==S_OK);
                expect(f.s->OnTestKeyDown(f.c,key,message,&claimed)==S_OK&&claimed);
            }
            expect(f.s->OnKeyDown(f.c,key,(scenario==8||scenario==21)?message+1:message,&consumed)==S_OK);
            const bool fresh=scenario==0||scenario==6||scenario==7||scenario==11||scenario==19;
            const bool pending=TextServiceTestAccess::hasVoice(f.s);
            bool ok=consumed&&changed==((scenario>=1&&scenario<=6)||scenario==10||(scenario>=12&&scenario<=17)||scenario>=20)&&
                (fresh?(!pending&&f.c->doc.textWrites==1&&
                        f.c->doc.value==original+(scenario==6?L"new":L"old")):
                       (pending&&!f.c->doc.textWrites&&f.c->doc.value==original));
            if(scenario==20){
                BOOL second=FALSE;
                const WPARAM other=key==VK_RETURN?VK_SPACE:VK_RETURN;
                ok=ok&&f.s->OnKeyDown(f.c,other,message,&second)==S_OK&&second&&
                   !TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.textWrites==1&&
                   f.c->doc.value==original+L"new";
            }
            std::cout<<"CONFIRM key="<<key<<" scenario="<<scenario<<" changed="<<changed
                     <<" writes="<<f.c->doc.textWrites<<" pending="<<pending<<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    return failed||objectCount?1:0;
}

static int voiceRangeSuite(){
    const ScriptedKeyboardState keys;
    for(const auto key:{VK_RETURN,VK_SPACE})
    for(const std::string stage:{"single","supported","at-bind","after-bind","after-claim",
                                "denied","partial","empty","write-read","after-write","read-only","loading","status-failed","status-unknown","direct"}){
        Fixture f(true);
        auto* c=f.c;
        const auto before=c->doc.value;
        if(stage=="supported"||stage=="at-bind")c->documentStatus.dwStaticFlags=TS_SS_DISJOINTSEL;
        if(stage=="at-bind")c->extraRange=true;
        const bool ready=TextServiceTestAccess::stageVoice(f.s,c,"speech");
        const int readsBefore=c->fullReads;
        if(stage=="after-bind")c->extraRange=true;
        if(stage=="denied")c->refuseEnumeration=true;
        if(stage=="partial")c->partialEnumeration=true;
        if(stage=="empty")c->emptyEnumeration=true;
        BOOL claimed=FALSE,consumed=FALSE;
        bool triggered=false;
        if(ready){
            if(stage!="direct")expect(scriptedTestKeyDown(f.s,c,key,&claimed)==S_OK);
            if(stage=="after-claim")c->extraRange=true;
            if(stage=="write-read")c->doc.onRead=[&]{c->extraRange=true;triggered=true;};
            if(stage=="after-write")c->doc.afterWrite=[&]{c->extraRange=true;triggered=true;};
            if(stage=="read-only"||stage=="direct")c->documentStatus.dwDynamicFlags=TS_SD_READONLY;
            if(stage=="loading")c->documentStatus.dwDynamicFlags=TS_SD_LOADING;
            if(stage=="status-failed")c->statusResult=E_FAIL;
            if(stage=="status-unknown")c->statusResult=S_FALSE;
            if(claimed||stage=="direct")expect(scriptedKeyDown(f.s,c,key,&consumed)==S_OK);
        }
        c->doc.onRead={};c->doc.afterWrite={};
        const bool accept=stage=="single"||stage=="supported";
        const bool writes=accept||stage=="after-write";
        const bool changedDuring=stage=="write-read"||stage=="after-write";
        const bool initialRejection=stage=="after-bind"||stage=="after-claim"||
            stage=="denied"||stage=="partial"||stage=="empty";
        const bool ok=ready==(stage!="at-bind")&&(!ready||
            (stage=="direct"?(!claimed&&!consumed):(claimed&&consumed)))&&
            triggered==changedDuring&&(!initialRejection||c->fullReads==readsBefore)&&
            c->doc.textAttempts==int(writes)&&c->doc.textWrites==int(writes)&&
            c->doc.selectionAttempts==int(accept)&&c->selections==int(accept)&&
            c->doc.value==(writes?before+L"speech":before)&&
            (!accept||!TextServiceTestAccess::hasVoice(f.s));
        std::cout<<"RANGES "<<stage<<" key="<<key<<" ready="<<ready<<" claim="<<claimed<<" consumed="<<consumed
            <<" reads="<<c->fullReads-readsBefore<<" attempts="<<c->doc.textAttempts
            <<" selections="<<c->doc.selectionAttempts<<" triggered="<<triggered<<" ok="<<ok<<std::endl;
        if(!ok)++failed;
    }
    return failed?1:0;
}

static int voiceEndpointSuite(){
    const ScriptedKeyboardState keys;
    for(const auto key:{VK_RETURN,VK_SPACE}){
        for(const std::string stage:{"plain","at-end","moved","selected","replaced",
                                     "private","readonly","second","rewritten"}){
            Fixture f(true);
            auto* c=f.c;
            f.text(L"AZ");
            c->doc.cursor=1;
            expect(TextServiceTestAccess::stageVoice(f.s,c,"speech"));
            BOOL claimed=FALSE,consumed=FALSE;
            expect(scriptedTestKeyDown(f.s,c,key,&claimed)==S_OK&&claimed);
            bool entered=false;
            int postReads=0;
            c->doc.onRangeRead=[&](LONG,LONG){if(entered)++postReads;};
            c->doc.afterWrite=[&]{
                entered=true;
                if(stage=="at-end")c->doc.cursor=7;
                if(stage=="moved")c->doc.cursor=0;
                if(stage=="selected"){c->doc.cursor=0;c->doc.selectionEnd=1;}
                if(stage=="replaced")c->doc.value=L"BspeechZ";
                if(stage=="rewritten")c->doc.value=L"Aother!Z";
                if(stage=="private")c->scope=IS_PASSWORD;
                if(stage=="readonly")c->documentStatus.dwDynamicFlags=TS_SD_READONLY;
                if(stage=="second")c->extraRange=true;
            };
            expect(scriptedKeyDown(f.s,c,key,&consumed)==S_OK);
            c->doc.onRangeRead={};c->doc.afterWrite={};
            const bool place=stage=="plain"||stage=="at-end";
            const auto expected=stage=="replaced"?L"BspeechZ":stage=="rewritten"?L"Aother!Z":L"AspeechZ";
            const auto cursor=place?7:(stage=="moved"||stage=="selected")?0:1;
            const bool ok=entered&&consumed&&c->doc.textAttempts==1&&c->doc.textWrites==1&&
                c->doc.value==expected&&c->doc.cursor==cursor&&c->doc.selectionEnd==(stage=="selected"?1:-1)&&
                c->doc.selectionAttempts==int(stage=="plain")&&c->selections==int(stage=="plain")&&
                (stage!="private"||!postReads);
            std::cout<<"ENDPOINT "<<stage<<" key="<<key<<" commit="<<consumed<<" cursor="<<c->doc.cursor
                     <<" writes="<<c->doc.textAttempts<<" selections="<<c->doc.selectionAttempts
                     <<" afterReads="<<postReads<<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    return failed?1:0;
}

static int voiceUndoScopeSuite(){
    const ScriptedKeyboardState keys;
    for(const std::string mode:{"normal","auto","moved","selected","changed","private-after",
        "lock-after","readonly-after","multi-after","moved-read","selected-read","change-read",
        "private-read","lock-read","readonly-read","multi-read","private-check","lock-check",
        "readonly-check","multi-check","notify","failed-write","rejected","lock-before"}){
        Fixture f(true,true);
        auto* c=f.c;
        auto& doc=c->doc;
        const std::wstring tail=std::wstring(4200,L'x');
        const std::wstring before=L"AB"+tail, inserted=L"ABspeech"+tail;
        f.text(before);
        doc.cursor=2;
        expect(TextServiceTestAccess::stageVoice(f.s,c,"speech")&&confirmVoice(f));
        expect(doc.value==inserted&&doc.cursor==8&&TextServiceTestAccess::canUndoSpeech(f.s));
        ScriptedKeyboardState modifiers(true,true);
        BOOL claimed=FALSE,eaten=FALSE;
        expect(f.s->OnTestKeyDown(c,'Z',0,&claimed)==S_OK&&claimed);
        const int writes=doc.textWrites, attempts=doc.textAttempts, placements=doc.selectionAttempts;
        bool fired=false,restricted=false;
        int staleReads=0;
        auto inject=[&]{
            fired=true;
            if(mode=="auto")doc.cursor=2;
            if(mode=="moved"||mode=="moved-read")doc.cursor=1;
            if(mode=="selected"||mode=="selected-read"){doc.cursor=0;doc.selectionEnd=1;}
            if(mode=="changed"){doc.value[0]=L'Q';}
            if(mode=="change-read"){doc.value[2]=L'Q';}
            if(mode=="private-read"||mode=="private-after"||mode=="private-check"){
                c->scope=IS_PASSWORD;restricted=true;
            }
            if(mode=="lock-read"||mode=="lock-after"||mode=="lock-check"){
                c->writeClient.reset();restricted=true;
            }
            if(mode=="readonly-after"||mode=="readonly-read"||mode=="readonly-check"){
                c->documentStatus.dwDynamicFlags=TS_SD_READONLY;restricted=true;
            }
            if(mode=="multi-after"||mode=="multi-read"||mode=="multi-check"){
                c->extraRange=true;restricted=true;
            }
            if(mode=="notify")notifySelection(c,true,true);
        };
        if(mode=="lock-before"){c->lockResult=E_FAIL;restricted=fired=true;}
        if(mode=="failed-write"){doc.writeThenFail=true;fired=true;}
        if(mode=="rejected"){doc.denyText=true;fired=true;}
        const bool during=mode.find("-read")!=std::string::npos||mode=="notify";
        const bool verifying=mode.find("-check")!=std::string::npos;
        doc.onRangeRead=[&](LONG,LONG){
            if(restricted)++staleReads;
            if(!fired&&((during&&doc.textWrites==writes)||(verifying&&doc.textWrites>writes)))inject();
        };
        doc.afterWrite=[&]{if(!fired&&!verifying)inject();};
        expect(f.s->OnKeyDown(c,'Z',0,&eaten)==S_OK);
        doc.afterWrite={};doc.onRangeRead={};
        const bool attempt=!during&&mode!="lock-before";
        const bool applied=attempt&&mode!="rejected";
        const bool place=mode=="normal";
        const bool atStart=place||mode=="auto";
        std::wstring expected=applied?before:inserted;
        if(mode=="changed")expected[0]=L'Q';
        if(mode=="change-read")expected[2]=L'Q';
        const auto cursor=mode=="selected"||mode=="selected-read"?0:
            mode=="moved"||mode=="moved-read"?1:atStart?2:8;
        const auto end=mode=="selected"||mode=="selected-read"?1:-1;
        const bool ok=fired&&claimed&&eaten&&!staleReads&&doc.value==expected&&doc.cursor==cursor&&
            doc.selectionEnd==end&&doc.textWrites==writes+applied&&doc.textAttempts==attempts+attempt&&
            doc.selectionAttempts==placements+place&&!TextServiceTestAccess::canUndoSpeech(f.s);
        std::cout<<"UNDO "<<mode<<" fired="<<fired<<" consumed="<<eaten
                 <<" writes="<<doc.textWrites-writes<<" attempts="<<doc.textAttempts-attempts
                 <<" placements="<<doc.selectionAttempts-placements<<" cursor="<<doc.cursor
                 <<" end="<<doc.selectionEnd<<" staleReads="<<staleReads<<" ok="<<ok<<std::endl;
        if(!ok)++failed;
    }
    return failed||objectCount?1:0;
}

// A host callback at a matching endpoint may invalidate the edit even if
// the reported coordinates and text do not change.
static int voiceReentrySuite(){
    const ScriptedKeyboardState keys;
    for(const auto key:{VK_RETURN,VK_SPACE}){
        {
            Fixture f(true,true);
            auto* c=f.c;
            f.text(L"AZ");
            c->doc.cursor=1;
            const WPARAM other=key==VK_SPACE?VK_RETURN:VK_SPACE;
            expect(TextServiceTestAccess::stageVoice(f.s,c,"old"));
            BOOL claimed=FALSE,second=FALSE,first=FALSE,late=FALSE;
            c->doc.afterWrite=[&]{expect(f.s->OnTestKeyDown(c,other,1,&second)==S_OK);};
            expect(f.s->OnTestKeyDown(c,key,1,&claimed)==S_OK&&claimed);
            expect(f.s->OnKeyDown(c,key,1,&first)==S_OK&&first);
            expect(second&&c->doc.value==L"AoldZ"&&c->doc.cursor==4);
            expect(TextServiceTestAccess::stageVoice(f.s,c,"new"));
            const auto selections=c->doc.selectionAttempts;
            expect(f.s->OnKeyDown(c,other,1,&late)==S_OK);
            const bool ok=late&&TextServiceTestAccess::hasVoice(f.s)&&c->doc.value==L"AoldZ"&&
                c->doc.textAttempts==1&&c->doc.selectionAttempts==selections;
            std::cout<<"REENTRY cross-key key="<<key<<" claimed="<<second<<" consumed="<<late
                     <<" writes="<<c->doc.textWrites<<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
        {
            Fixture f(true,true);
            auto* c=f.c;
            f.text(L"AZ");
            c->doc.cursor=1;
            expect(TextServiceTestAccess::stageVoice(f.s,c,"speech"));
            BOOL claimed=FALSE,eaten=FALSE;
            expect(f.s->OnTestKeyDown(c,key,1,&claimed)==S_OK&&claimed);
            auto* record=new SelectionEditRecord(true,nullptr,nullptr);
            record->onSelection=[&]{expect(f.s->OnKeyDown(c,key,1,&eaten)==S_OK);};
            const auto sink=retain(c->editSink);
            expect(sink->OnEndEdit(c,99,record)==S_OK);
            record->Release();
            const bool ok=eaten&&c->doc.value==L"AZ"&&!c->doc.textAttempts&&!c->doc.selectionAttempts;
            std::cout<<"REENTRY notification key="<<key<<" consumed="<<eaten
                     <<" writes="<<c->doc.textWrites<<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
        for(const std::string mode:{"endpoint","on-write","on-read","rebind","cancel","other","pressed","late-lock","status","status-read"}){
            Fixture f(true,true);
            auto* c=f.c;
            f.text(L"AZ");
            c->doc.cursor=1;
            expect(TextServiceTestAccess::stageVoice(f.s,c,"speech"));
            BOOL claimed=FALSE,eaten=FALSE;
            expect(f.s->OnTestKeyDown(c,key,1,&claimed)==S_OK&&claimed);
            bool fired=false;
            if(mode=="endpoint"){
                c->doc.onEndpoint=[&](LONG left,LONG right,LONG a,LONG b){
                    if(fired||!c->doc.textWrites||left!=7||right!=7||a!=7||b!=7)return;
                    fired=true;
                    notifySelection(c,true,true);
                };
            }else if(mode=="on-write"){
                c->doc.afterWrite=[&]{fired=true;notifySelection(c,true,true);};
            }else if(mode=="on-read"){
                c->doc.onRead=[&]{fired=true;notifySelection(c,true,true);};
            }else if(mode=="rebind"){
                fired=TextServiceTestAccess::stageVoice(f.s,c,"speech");
            }else if(mode=="cancel"){
                BOOL escaped=FALSE;
                expect(scriptedKeyDown(f.s,c,VK_ESCAPE,&escaped)==S_OK&&escaped);
                fired=!TextServiceTestAccess::hasVoice(f.s);
            }else if(mode=="other"){
                fired=true;
            }else if(mode=="pressed"){
                fired=true;
                expect(f.s->OnTestKeyDown(c,key,2,&claimed)==S_OK&&claimed);
            }else if(mode=="late-lock"){
                c->doc.onRead=[&]{c->writeClient.reset();fired=true;};
            }else if(mode=="status"){
                c->onStatus=[&]{c->documentStatus.dwDynamicFlags=TS_SD_READONLY;fired=true;};
            }else{
                c->doc.onRead=[&]{c->documentStatus.dwDynamicFlags=TS_SD_READONLY;fired=true;};
            }
            auto* target=mode=="other"?new Context:c;
            expect(f.s->OnKeyDown(target,key,1,&eaten)==S_OK);
            const bool applied=mode=="endpoint"||mode=="on-write";
            const bool ok=fired&&eaten&&c->doc.textAttempts==int(applied)&&c->doc.textWrites==int(applied)&&
                c->doc.selectionAttempts==0&&c->doc.cursor==1&&c->doc.value==(applied?L"AspeechZ":L"AZ")&&
                !TextServiceTestAccess::canUndoSpeech(f.s)&&
                (target==c||(!target->doc.textAttempts&&!target->doc.selectionAttempts))&&
                (mode!="rebind"||TextServiceTestAccess::hasVoice(f.s));
            c->doc.onEndpoint={};
            if(target!=c)target->Release();
            std::cout<<"REENTRY "<<mode<<" key="<<key<<" fired="<<fired<<" consumed="<<eaten
                     <<" writes="<<c->doc.textWrites<<" selection="<<c->doc.selectionAttempts
                     <<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    return failed||objectCount?1:0;
}

static int rolloverSuite(){
    const ScriptedKeyboardState keys;
    for(int testCase=0;testCase<14;++testCase){
        Fixture f(true);
        BOOL taken=FALSE;
        auto ask=[&](WPARAM k){
            expect(f.s->OnTestKeyDown(f.c,k,1,&taken)==S_OK&&taken);
        };
        auto deliver=[&](WPARAM k){
            expect(f.s->OnKeyDown(f.c,k,1,&taken)==S_OK&&taken);
        };
        const bool pending=testCase%2!=0;
        if(pending)deliver('S');
        const auto initial=f.c->doc.value;
        const auto original=TextServiceTestAccess::pendingText(f.s);
        bool allLetters=true;
        if(testCase<8){
            ask('N');
            ask('I');
            if(testCase>=2)ask('H');
            if(testCase>=4)ask(VK_OEM_COMMA);
            if(testCase>=6)notifySelection(f.c,true,false);
            deliver('N');
            deliver('I');
            if(testCase>=2)deliver('H');
            if(testCase>=4){
                allLetters=TextServiceTestAccess::pendingText(f.s)==original+"nih"&&
                           f.c->doc.value==initial+L"nih";
                deliver(VK_OEM_COMMA);
            }
        }else{
            if(testCase<10){
                notifySelection(f.c,false,true,false,[&]{ask('I');});
            }else{
                ask('I');
                if(testCase<12){
                    f.c->onStatus=[&]{notifySelection(f.c,true,false);};
                }else{
                    f.c->onStatus=[&]{notifySelection(f.c,false,true);};
                }
            }
            deliver('I');
        }
        const auto after=TextServiceTestAccess::pendingText(f.s);
        const bool ok=testCase<2 ? (after==original+"ni"&&f.c->doc.value==initial+L"ni"):
            testCase<4 ? (after==original+"nih"&&f.c->doc.value==initial+L"nih"):
            testCase<6 ? (allLetters&&after.empty()&&f.c->doc.value.size()>=4&&
                          f.c->doc.value.substr(0,2)==L"he"&&f.c->doc.value.back()==L'，') :
            (after==original&&f.c->doc.value==initial);
        std::cout<<"ROLLOVER case="<<testCase<<" pending="<<pending<<" remaining="<<after.size()
                 <<" size="<<f.c->doc.value.size()<<" ok="<<ok<<std::endl;
        if(!ok)++failed;
    }
    return failed||objectCount?1:0;
}

static int inputDispatchSuite(){
    // Simulate an accepted key whose delivery is delayed until a different
    // editor or composition is live, without obtaining system key state.
    rolloverSuite();
    const ScriptedKeyboardState keys;
    for (WPARAM key : {WPARAM('I'), WPARAM(VK_OEM_COMMA), WPARAM(VK_SPACE),
                       WPARAM(VK_RETURN), WPARAM('1'), WPARAM(VK_ESCAPE), WPARAM(VK_BACK)}){
        for (int testCase=0;testCase<12;++testCase){
            const bool printable=key=='I'||key==VK_OEM_COMMA;
            if (!printable && (testCase==8||testCase==9)) continue;
            Fixture f(true);
            auto next=std::shared_ptr<Context>(new Context,[](Context* p){p->Release();});
            next->supportsEditSink=true;
            next->documentManager=f.m->document;
            next->doc.value=L"next";
            next->doc.cursor=4;
            auto* field=f.c;
            auto typed=[&](WPARAM letter){
                BOOL taken=FALSE;
                expect(f.s->OnKeyDown(field,letter,1,&taken)==S_OK&&taken);
            };
            if (testCase!=8&&testCase!=9) typed('N');
            if (testCase==5) field->onStatus=[&]{typed('A');};
            BOOL accepted=FALSE,handled=FALSE;
            auto ask=[&]{
                expect(f.s->OnTestKeyDown(field,key,1,&accepted)==S_OK&&accepted);
            };
            ask();
            if (testCase==1||testCase==2||testCase==8){
                field=next.get();
                static_cast<DocumentManager*>(f.m->document)->setTop(field);
                expect(f.s->OnSetFocus(f.m->document,f.m->document)==S_OK);
                typed('H');
                if (testCase==2) ask();
            }
            if (testCase==3) typed('A');
            if (testCase==4||testCase==11) notifySelection(field,true,false);
            if (testCase==7) ask();
            if (testCase==11) {
                f.release(key);
                ask();
            }
            auto text=field->doc.value;
            auto composition=TextServiceTestAccess::pendingText(f.s);
            auto writes=field->doc.textWrites;
            auto placements=field->selections;
            auto cursor=field->doc.cursor;
            auto end=field->doc.selectionEnd;
            int calls=0;
            auto deliver=[&]{
                ++calls;
                expect(f.s->OnKeyDown(field,key,1,&handled)==S_OK);
            };
            if (testCase==6||testCase==10){
                notifySelection(field,testCase==6,testCase==10,false,deliver);
            } else deliver();
            const bool fresh=testCase==0||testCase==7||testCase==9||testCase==11;
            const auto after=TextServiceTestAccess::pendingText(f.s);
            const bool unchanged=field->doc.value==text&&after==composition&&
                field->doc.textWrites==writes&&field->selections==placements&&
                field->doc.cursor==cursor&&field->doc.selectionEnd==end;
            const bool valid=key=='I' ? (after==composition+"i"&&field->doc.value==text+L"i") :
                (after.empty()&&field->doc.textWrites==writes+1&&
                 (key==VK_OEM_COMMA ? !field->doc.value.empty()&&field->doc.value.back()==L'，' :
                  key==VK_BACK||key==VK_ESCAPE ? field->doc.value==L"he" :
                  key==VK_RETURN ? field->doc.value==text : field->doc.value!=text));
            const bool ok=calls==1&&accepted&&handled&&(fresh?valid:unchanged);
            std::cout<<"DISPATCH key="<<key<<" case="<<testCase<<" calls="<<calls
                     <<" fresh="<<fresh<<" consumed="<<handled<<" writes="<<field->doc.textWrites-writes
                     <<" selections="<<field->selections-placements<<" changed="<<!unchanged
                     <<" ok="<<ok<<std::endl;
            if(!ok) ++failed;
        }
    }
    return failed||objectCount?1:0;
}

static int lateKeySuite(){
    const ScriptedKeyboardState keys;
    for(const WPARAM key:{WPARAM('I'),WPARAM(VK_OEM_COMMA),WPARAM(VK_SPACE),WPARAM(VK_RETURN),
                          WPARAM('1'),WPARAM(VK_ESCAPE),WPARAM(VK_BACK)}){
        for(const std::string mode:{"test-up","key-up","reclaim","message","shift","unknown","unchanged"}){
            Fixture f(true);
            BOOL eaten=FALSE,claimed=FALSE,up=FALSE;
            auto type=[&](WPARAM letter){
                BOOL handled=FALSE;
                expect(f.s->OnKeyDown(f.c,letter,1,&handled)==S_OK&&handled);
            };
            auto ask=[&]{expect(f.s->OnTestKeyDown(f.c,key,1,&claimed)==S_OK&&claimed);};
            type('N');
            ask();
            if(mode=="test-up"||mode=="key-up"||mode=="reclaim"){
                if(mode=="key-up")expect(f.s->OnKeyUp(f.c,key,2,&up)==S_OK);
                else expect(f.s->OnTestKeyUp(f.c,key,2,&up)==S_OK);
                type('A');
                if(mode=="reclaim")ask();
            }else if(mode=="unknown"){
                expect(f.c->editSink&&f.c->editSink->OnEndEdit(f.c,99,nullptr)==S_OK);
            }else if(mode=="unchanged"){
                notifySelection(f.c,false,false);
            }
            const auto text=f.c->doc.value;
            const auto composition=TextServiceTestAccess::pendingText(f.s);
            const auto writes=f.c->doc.textAttempts;
            const auto moves=f.c->doc.selectionAttempts;
            {
                ScriptedKeyboardState modifier(mode=="shift");
                expect(f.s->OnKeyDown(f.c,key,mode=="message"?2:1,&eaten)==S_OK);
            }
            const bool fresh=mode=="unchanged"||mode=="reclaim";
            const bool intact=f.c->doc.value==text&&composition==TextServiceTestAccess::pendingText(f.s)&&
                moves==f.c->doc.selectionAttempts;
            const bool ok=eaten&&f.c->doc.textAttempts-writes==int(fresh)&&(fresh||intact);
            std::cout<<"LATE_KEY key="<<key<<" mode="<<mode<<" consumed="<<eaten
                     <<" attempts="<<f.c->doc.textAttempts-writes<<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    for(const WPARAM key:{WPARAM(VK_RETURN),WPARAM(VK_SPACE)}){
        for(bool retry:{false,true}){
            Fixture f(true);
            BOOL asked=FALSE,eaten=FALSE,up=FALSE;
            expect(TextServiceTestAccess::stageVoice(f.s,f.c,"old"));
            expect(f.s->OnTestKeyDown(f.c,key,1,&asked)==S_OK&&asked);
            expect(f.s->OnKeyUp(f.c,key,2,&up)==S_OK);
            expect(TextServiceTestAccess::stageVoice(f.s,f.c,"new"));
            if(retry)expect(f.s->OnTestKeyDown(f.c,key,1,&asked)==S_OK&&asked);
            expect(f.s->OnKeyDown(f.c,key,1,&eaten)==S_OK);
            const bool ok=eaten&&f.c->doc.textAttempts==int(retry)&&
                f.c->doc.value==(retry?L"henew":L"he")&&TextServiceTestAccess::hasVoice(f.s)!=retry;
            std::cout<<"LATE_VOICE key="<<key<<" retry="<<retry<<" attempts="<<f.c->doc.textAttempts
                     <<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    return failed||objectCount?1:0;
}
enum class CapsPattern { Neutral, Action, Letter, Unstable };

static int orderedKeysSuite(CapsPattern pattern=CapsPattern::Neutral){
    for(WPARAM action:{WPARAM(VK_RETURN),WPARAM(VK_SPACE),WPARAM('1'),WPARAM(VK_BACK),
                       WPARAM(VK_ESCAPE),WPARAM(VK_OEM_COMMA),WPARAM(VK_F1)}){
        for(bool first:{false,true}){
            struct State {
                std::wstring text;
                std::string pending;
                int writes;
                bool same(const State& that) const {
                    return text==that.text&&pending==that.pending&&writes==that.writes;
                }
            };
            auto run=[&](bool queued,State& middle){
                Fixture f(true);
                BOOL taken=FALSE;
                // Give serial and queued calls the same scripted modifiers per key.
                auto caps=[&](WPARAM k,bool delivery){
                    return (pattern==CapsPattern::Action && k==action) ||
                           (pattern==CapsPattern::Letter && k=='I') ||
                           (pattern==CapsPattern::Unstable && k=='I' && delivery);
                };
                auto ask=[&](WPARAM k){
                    const ScriptedKeyboardState state(false,false,caps(k,false));
                    expect(f.s->OnTestKeyDown(f.c,k,1,&taken)==S_OK&&bool(taken)==(k!=VK_F1));
                };
                auto deliver=[&](WPARAM k){
                    const ScriptedKeyboardState state(false,false,caps(k,true));
                    if(k!=VK_F1)expect(f.s->OnKeyDown(f.c,k,1,&taken)==S_OK&&taken);
                };
                auto snapshot=[&]{
                    return State{f.c->doc.value,TextServiceTestAccess::pendingText(f.s),int(f.c->doc.textWrites)};
                };
                deliver('N');
                WPARAM a=first?action:'I',b=first?'I':action;
                ask(a);
                if(queued)ask(b);
                deliver(a);
                middle=snapshot();
                if(!queued)ask(b);
                deliver(b);
                return snapshot();
            };
            State middle{},observed{};
            const State expected=run(false,middle);
            const State actual=run(true,observed);
            bool ok=observed.same(middle)&&actual.same(expected);
            if (!first) {
                const std::string pending=pattern==CapsPattern::Letter ? "nI" :
                    pattern==CapsPattern::Unstable ? "n" : "ni";
                ok=ok && observed.pending==pending &&
                    observed.text==L"he"+std::wstring(pending.begin(),pending.end());
            } else if (pattern==CapsPattern::Unstable) {
                ok=ok && actual.same(observed);
            }
            std::cout<<"ORDER key="<<action<<" first="<<first
                     <<" mid="<<observed.pending<<" want="<<middle.pending
                     <<" final="<<actual.pending<<" expected="<<expected.pending
                     <<" size="<<actual.text.size()<<" ref="<<expected.text.size()
                     <<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    return failed||objectCount?1:0;
}

// Empty, changed and unknown own-session callbacks, then letter/Enter/
// Backspace repeats in their original editor, after focus, and after a
// fresh inquiry. The last two cases cover scope and failed enumeration.
static int repeatKeySuite(){
    const ScriptedKeyboardState keys;
    const LPARAM again=(LPARAM(1)<<30)|1;
    for(int trial=0;trial<14;trial++){
        Fixture f(true);
        auto next=std::shared_ptr<Context>(new Context,[](Context* p){p->Release();});
        next->supportsEditSink=true;
        next->documentManager=f.m->document;
        next->doc.value=L"next";
        next->doc.cursor=4;
        Context* c=f.c;
        BOOL eaten=FALSE;
        auto type=[&](WPARAM k,LPARAM l=1){expect(f.s->OnKeyDown(c,k,l,&eaten)==S_OK&&eaten);};
        auto test=[&](WPARAM k,LPARAM l=1){expect(f.s->OnTestKeyDown(c,k,l,&eaten)==S_OK&&eaten);};
        type('N');
        const WPARAM key=(trial<6||trial>=12)?'I':(trial<9?VK_RETURN:VK_BACK);
        test(key);
        if(trial<3||trial>=12){
            c->ownWriteSession=true;
            if(trial==13){
                auto* notice=new SelectionEditRecord(false,nullptr,nullptr);
                notice->failUpdates=true;
                expect(c->editSink&&c->editSink->OnEndEdit(c,99,notice)==S_OK);
                notice->Release();
            }else notifySelection(c,trial==1,trial==2,trial==12);
            c->ownWriteSession=false;
        }else if(trial%3!=2)test(key,again);
        if(trial>=3&&trial<12&&trial%3==1){
            c=next.get();
            static_cast<DocumentManager*>(f.m->document)->setTop(c);
            expect(f.s->OnSetFocus(f.m->document,f.m->document)==S_OK);
            type('H');
        }
        const auto old=c->doc.value;
        const auto before=TextServiceTestAccess::pendingText(f.s);
        const auto attempts=c->doc.textAttempts;
        type(key);
        if(trial>=3&&trial<12){
            if(trial%3==2){
                if(trial>=6)type('H');
                test(key,again);
            }
            expect(f.s->OnKeyDown(c,key,again,&eaten)==S_OK&&eaten);
        }
        const auto after=TextServiceTestAccess::pendingText(f.s);
        const bool safe=trial>=12||(trial>=3&&trial%3==1)||(trial>0&&trial<3);
        const bool ok=safe?after==before&&old==c->doc.value&&attempts==c->doc.textAttempts:
            trial==0?after=="ni":trial<6?after=="nii":
            trial==6||trial==9?after.empty()&&c->doc.textAttempts==attempts+1:
            after.empty()&&c->doc.textAttempts==attempts+3;
        std::cout<<"REPEAT trial="<<trial<<" key="<<key<<" before="<<before<<" after="<<after
                 <<" attempts="<<c->doc.textAttempts-attempts<<" ok="<<ok<<std::endl;
        if(!ok)++failed;
    }
    return failed||objectCount?1:0;
}

// The edit notification is observable even if its details cannot be read.
// The host can replace the text and return to the same collapsed caret.
static int incompleteEditSuite(){
    const ScriptedKeyboardState neutral;
    for(const std::string path:{"undo","claimed","review","result"}){
        for(const std::string mode:{"none","empty","own","scope","text","selection",
                                    "lock-fail","lock-false","updates-fail","missing","focus"}){
            Fixture f(true,true);
            auto* c=f.c;
            auto& doc=c->doc;
            const bool undo=path=="undo"||path=="claimed";
            const bool preserve=mode=="none"||mode=="empty"||mode=="own"||mode=="scope";
            auto ask=[&](LPARAM message){
                const ScriptedKeyboardState modifiers(true,true);
                BOOL eaten=FALSE;
                expect(f.s->OnTestKeyDown(c,'Z',message,&eaten)==S_OK);
                return eaten!=FALSE;
            };
            auto execute=[&](LPARAM message){
                const ScriptedKeyboardState modifiers(true,true);
                BOOL eaten=FALSE;
                expect(f.s->OnKeyDown(c,'Z',message,&eaten)==S_OK);
                return eaten!=FALSE;
            };
            if(path=="result")expect(TextServiceTestAccess::beginVoice(f.s,c));
            else expect(TextServiceTestAccess::stageVoice(f.s,c,"speech"));
            if(undo)expect(confirmVoice(f)&&TextServiceTestAccess::canUndoSpeech(f.s));
            const bool claimed=path=="claimed";
            if(claimed)expect(ask(1));
            const auto before=doc.value;
            const auto cursor=doc.cursor;
            const auto attempts=doc.textAttempts;
            const auto selections=doc.selectionAttempts;
            const auto reads=c->fullReads;
            if(mode!="none"){
                if(!preserve){
                    if(mode=="selection")doc.cursor=0;
                    else doc.value.assign(before.size(),L'X');
                    doc.value=before;
                    doc.cursor=cursor;
                }
                const auto sink=retain(c->editSink);
                expect(sink!=nullptr);
                const bool text=mode!="selection"&&mode!="empty"&&mode!="scope";
                auto* record=new SelectionEditRecord(mode=="selection",text?&doc:nullptr,
                                                     mode=="scope"?&doc:nullptr);
                record->failUpdates=mode=="updates-fail";
                c->ownWriteSession=mode=="own";
                if(mode=="lock-fail")c->lockResult=E_FAIL;
                if(mode=="lock-false")c->lockResult=S_FALSE;
                auto* document=f.m->document;
                if(mode=="focus")f.m->document=nullptr;
                const auto result=sink->OnEndEdit(c,99,mode=="missing"?nullptr:record);
                f.m->document=document;
                c->ownWriteSession=false;
                c->lockResult=S_OK;
                record->Release();
                expect(result==S_OK);
            }
            bool ok=true;
            if(undo){
                const bool accepted=claimed||ask(1);
                const bool consumed=accepted&&execute(1);
                ok=accepted==(claimed||preserve)&&consumed==accepted&&
                   !TextServiceTestAccess::canUndoSpeech(f.s);
            }else{
                if(path=="result")TextServiceTestAccess::resultVoice(f.s,"speech");
                if(TextServiceTestAccess::hasVoice(f.s))ok=confirmVoice(f);
                if(!preserve)ok=ok&&TextServiceTestAccess::recovery(f.s);
            }
            const auto expected=preserve?(undo?L"he":L"hespeech"):before;
            const auto count=doc.textAttempts-attempts;
            const auto inspected=c->fullReads-reads;
            ok=ok&&doc.value==expected&&doc.cursor==static_cast<LONG>(expected.size())&&
               doc.selectionEnd==-1&&count==int(preserve)&&
               (preserve||(doc.selectionAttempts==selections&&(!undo||inspected==0)));
            const auto stable=doc.value;
            const bool fresh=TextServiceTestAccess::stageVoice(f.s,c,"new")&&confirmVoice(f)&&
                doc.value==stable+L"new"&&ask(2)&&execute(2)&&doc.value==stable;
            std::cout<<"NOTICE path="<<path<<" mode="<<mode<<" attempts="<<count
                     <<" reads="<<inspected<<" expected="<<int(preserve)
                     <<" fresh="<<fresh<<" ok="<<(ok&&fresh)<<std::endl;
            if(!ok||!fresh)++failed;
        }
    }
    return failed||objectCount?1:0;
}
// A host can report an edit during the first read, before voiceTarget
// exists. A later identical snapshot cannot disprove an intervening edit.
static int voiceBindNoticeSuite(){
    for(const std::string timing:{"read","after-read"}){
        for(const std::string mode:{"empty","own","scope","text","selection",
                                    "lock-fail","lock-false","missing","updates-fail"}){
            Fixture f(true);
            auto* c=f.c;
            auto& doc=c->doc;
            const bool preserve=mode=="empty"||mode=="own"||mode=="scope";
            int events=0;
            auto event=[&]{
                ++events;
                if(!preserve){
                    if(mode=="selection")doc.cursor=0;
                    else doc.value=L"XX";
                    doc.value=L"he";
                    doc.cursor=2;
                }
                const auto sink=retain(c->editSink);
                expect(sink!=nullptr);
                const bool text=mode!="empty"&&mode!="scope"&&mode!="selection";
                auto* record=new SelectionEditRecord(mode=="selection",text?&doc:nullptr,
                                                     mode=="scope"?&doc:nullptr);
                record->failUpdates=mode=="updates-fail";
                c->ownWriteSession=mode=="own";
                if(mode=="lock-fail")c->lockResult=E_FAIL;
                if(mode=="lock-false")c->lockResult=S_FALSE;
                const auto result=sink->OnEndEdit(c,99,mode=="missing"?nullptr:record);
                record->Release();
                c->lockResult=S_OK;
                c->ownWriteSession=false;
                expect(result==S_OK);
            };
            if(timing=="read")doc.onRead=event;
            else c->afterRead=event;
            const auto writes=doc.textAttempts;
            const auto moves=doc.selectionAttempts;
            const bool bound=TextServiceTestAccess::beginVoice(f.s,c);
            const bool current=WindowsPersonalTestAccess::voiceBound(f.s,c);
            const bool once=events==1;
            doc.onRead={};
            c->afterRead={};
            const bool fresh=TextServiceTestAccess::beginVoice(f.s,c)&&
                WindowsPersonalTestAccess::voiceBound(f.s,c);
            const bool ok=once&&bound==preserve&&current==preserve&&fresh&&
                doc.textAttempts==writes&&doc.selectionAttempts==moves&&
                doc.value==L"he"&&doc.cursor==2&&doc.selectionEnd==-1;
            std::cout<<"BIND timing="<<timing<<" mode="<<mode<<" events="<<events
                     <<" bound="<<bound<<" current="<<current<<" expect="<<preserve
                     <<" fresh="<<fresh<<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }

    // An old notification can reenter the service while its details are
    // being classified. Never revoke the newer proof in the same context.
    for(const std::string path:{"new-bind","new-undo","old-undo"}){
        for(const std::string mode:{"empty","scope","text","selection","updates-fail"}){
            Fixture f(true);
            auto* c=f.c;
            auto& doc=c->doc;
            const bool bind=path=="new-bind",replace=path=="new-undo";
            const bool valid=mode=="empty"||mode=="scope";
            if(bind)expect(TextServiceTestAccess::beginVoice(f.s,c));
            else{
                f.text(L"henew");
                WindowsPersonalTestAccess::seedAcknowledgedSpeech(f.s,c);
            }
            const auto sink=retain(c->editSink);
            expect(sink!=nullptr);
            auto* record=new SelectionEditRecord(mode=="selection",mode=="text"?&doc:nullptr,
                                                 mode=="scope"?&doc:nullptr);
            record->failUpdates=mode=="updates-fail";
            int events=0;
            bool created=false;
            const auto writes=doc.textAttempts;
            const auto moves=doc.selectionAttempts;
            record->onSelection=[&]{
                ++events;
                if(bind)created=TextServiceTestAccess::beginVoice(f.s,c);
                if(replace)WindowsPersonalTestAccess::seedAcknowledgedSpeech(f.s,c);
            };
            const auto notified=sink->OnEndEdit(c,99,record);
            record->Release();
            const bool okBefore=notified==S_OK&&events==1&&doc.textAttempts==writes&&
                doc.selectionAttempts==moves;
            const bool keep=replace||valid;
            const bool present=bind?WindowsPersonalTestAccess::voiceBound(f.s,c):
                TextServiceTestAccess::canUndoSpeech(f.s);
            const auto reads=c->fullReads;
            if(!bind)WindowsPersonalTestAccess::dispatchUndo(f.s,c);
            const bool ok=okBefore&&(bind?
                created&&present&&doc.value==L"he"&&doc.cursor==2&&doc.textAttempts==writes:
                present==keep&&!TextServiceTestAccess::canUndoSpeech(f.s)&&
                doc.value==(keep?L"he":L"henew")&&doc.cursor==(keep?2:5)&&
                doc.textAttempts-writes==int(keep)&&(keep||c->fullReads==reads));
            std::cout<<"REENTER path="<<path<<" mode="<<mode<<" events="<<events
                     <<" present="<<present<<" writes="<<(doc.textAttempts-writes)
                     <<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    return failed||objectCount?1:0;
}

// The first GetFocus may succeed even though the scope read reenters
// and a second GetFocus cannot confirm the same foreground document.
static int voiceScopeNoticeSuite(){
    for(const std::string path:{"bound","undo"}){
        for(const std::string mode:{"ordinary","sensitive","first-focus","second-focus","with-text"}){
            Fixture f(true);
            auto* c=f.c;
            auto& doc=c->doc;
            const bool undo=path=="undo";
            const bool preserve=mode=="ordinary";
            if(undo){
                f.text(L"henew");
                WindowsPersonalTestAccess::seedAcknowledgedSpeech(f.s,c);
            }else expect(TextServiceTestAccess::beginVoice(f.s,c));
            const auto sink=retain(c->editSink);
            expect(sink!=nullptr);
            const auto writes=doc.textAttempts;
            const auto moves=doc.selectionAttempts;
            auto* document=f.m->document;
            c->scope=preserve?IS_DEFAULT:IS_PRIVATE;
            int queries=0;
            c->onInputScope=[&]{
                ++queries;
                if(mode=="second-focus"||mode=="with-text")f.m->document=nullptr;
            };
            if(mode=="first-focus")f.m->document=nullptr;
            auto signal=[&](bool text){
                auto* record=new SelectionEditRecord(false,text?&doc:nullptr,&doc);
                const auto result=sink->OnEndEdit(c,99,record);
                record->Release();
                expect(result==S_OK);
            };
            signal(mode=="with-text");
            f.m->document=document;
            c->onInputScope={};
            c->scope=IS_DEFAULT;
            signal(false);
            const bool present=undo?TextServiceTestAccess::canUndoSpeech(f.s):
                WindowsPersonalTestAccess::voiceBound(f.s,c);
            const bool stable=doc.textAttempts==writes&&doc.selectionAttempts==moves;
            const auto reads=c->fullReads;
            if(undo)WindowsPersonalTestAccess::dispatchUndo(f.s,c);
            const bool ok=(mode=="first-focus"?queries==0:queries>0)&&stable&&
                present==preserve&&doc.textAttempts-writes==int(undo&&preserve)&&
                doc.value==(undo&&!preserve?L"henew":L"he")&&
                doc.cursor==(undo&&!preserve?5:2)&&(preserve||c->fullReads==reads);
            std::cout<<"SCOPE path="<<path<<" mode="<<mode<<" queries="<<queries
                     <<" present="<<present<<" writes="<<doc.textAttempts-writes
                     <<" reads="<<c->fullReads-reads<<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    // An invalidated write position alone is insufficient in a private field.
    // Inspect the state immediately and once more after ordinary scope returns.
    for(const std::string state:{"recording","review","recovery"}){
        for(const std::string mode:{"ordinary","sensitive","first-focus","second-focus","with-text"}){
            Fixture f(true);
            auto* c=f.c;
            const auto sink=retain(c->editSink);
            expect(sink!=nullptr);
            if(state!="recovery")expect(TextServiceTestAccess::beginVoice(f.s,c));
            WindowsPersonalTestAccess::seedVoiceFlags(f.s,state);
            expect(WindowsPersonalTestAccess::voiceFlagsMatch(f.s,c,state,true));
            const bool preserve=mode=="ordinary";
            const auto writes=c->doc.textAttempts;
            const auto moves=c->doc.selectionAttempts;
            const auto reads=c->fullReads;
            auto* document=f.m->document;
            auto signal=[&](bool text){
                auto* record=new SelectionEditRecord(false,text?&c->doc:nullptr,&c->doc);
                const auto result=sink->OnEndEdit(c,99,record);
                record->Release();
                expect(result==S_OK);
            };
            int queries=0;
            c->scope=preserve?IS_DEFAULT:IS_PRIVATE;
            c->onInputScope=[&]{
                ++queries;
                if(mode=="second-focus"||mode=="with-text")f.m->document=nullptr;
            };
            if(mode=="first-focus")f.m->document=nullptr;
            signal(mode=="with-text");
            const bool immediate=WindowsPersonalTestAccess::voiceFlagsMatch(f.s,c,state,preserve);
            f.m->document=document;
            c->onInputScope={};
            c->scope=IS_DEFAULT;
            signal(false);
            const bool after=WindowsPersonalTestAccess::voiceFlagsMatch(f.s,c,state,preserve);
            const bool ok=(mode=="first-focus"?queries==0:queries>0)&&immediate&&after&&
                c->doc.value==L"he"&&c->doc.cursor==2&&c->doc.selectionEnd==-1&&
                c->doc.textAttempts==writes&&c->doc.selectionAttempts==moves&&c->fullReads==reads;
            std::cout<<"FLAGS state="<<state<<" mode="<<mode<<" queries="<<queries;
            WindowsPersonalTestAccess::describeVoiceFlags(f.s);
            std::cout<<" immediate="<<immediate<<" after="<<after<<" ok="<<ok<<std::endl;
            if(!ok)++failed;
        }
    }
    return failed||objectCount?1:0;
}

// The editor reported an edit but the change details are incomplete.
// Re-read the current scope only. The text and caret remain unchanged.
static int voiceUnknownScopeSuite(){
    for(const std::string state:{"recording","review","recovery"}){
        for(const std::string field:{"ordinary","private","password"}){
            for(const std::string mode:{"missing","lock-fail","lock-false","updates-fail",
                                        "selected","first-focus","second-focus","empty","own"}){
                const bool known=mode=="empty"||mode=="own";
                const bool lost=mode=="first-focus"||mode=="second-focus";
                if((known&&field!="ordinary")||(lost&&field!="private"))continue;
                Fixture f(true);
                auto* c=f.c;
                const auto sink=retain(c->editSink);
                expect(sink!=nullptr);
                if(state!="recovery")expect(TextServiceTestAccess::beginVoice(f.s,c));
                WindowsPersonalTestAccess::seedVoiceFlags(f.s,state);
                expect(WindowsPersonalTestAccess::voiceFlagsMatch(f.s,c,state,true));
                const auto writes=c->doc.textAttempts;
                const auto moves=c->doc.selectionAttempts;
                const auto reads=c->fullReads;
                auto* document=f.m->document;
                auto* record=new SelectionEditRecord(mode=="selected",nullptr,
                                                     known?nullptr:&c->doc);
                record->failUpdates=mode=="updates-fail"||mode=="selected"||lost;
                c->scope=field=="private"?IS_PRIVATE:field=="password"?IS_PASSWORD:IS_DEFAULT;
                c->ownWriteSession=mode=="own";
                if(mode=="lock-fail")c->lockResult=E_FAIL;
                if(mode=="lock-false")c->lockResult=S_FALSE;
                int queries=0;
                c->onInputScope=[&]{
                    ++queries;
                    if(mode=="second-focus")f.m->document=nullptr;
                };
                if(mode=="first-focus")f.m->document=nullptr;
                const auto status=sink->OnEndEdit(c,99,mode=="missing"?nullptr:record);
                record->Release();
                const bool keep=field=="ordinary";
                auto matches=[&]{
                    return WindowsPersonalTestAccess::voiceFlagsMatch(f.s,c,state,keep,!known);
                };
                const bool immediate=matches();
                f.m->document=document;
                c->onInputScope={};
                c->lockResult=S_OK;
                c->ownWriteSession=false;
                c->scope=IS_DEFAULT;
                notifySelection(c,false,false,true);
                const bool restored=matches();
                const bool ok=status==S_OK&&immediate&&restored&&(!known||queries==0)&&
                    c->doc.value==L"he"&&c->doc.cursor==2&&c->doc.selectionEnd==-1&&
                    c->doc.textAttempts==writes&&c->doc.selectionAttempts==moves&&c->fullReads==reads;
                std::cout<<"UNKNOWN state="<<state<<" field="<<field<<" mode="<<mode
                         <<" queries="<<queries;
                WindowsPersonalTestAccess::describeVoiceFlags(f.s);
                std::cout<<" immediate="<<immediate<<" restored="<<restored<<" ok="<<ok<<std::endl;
                if(!ok)++failed;
            }
        }
    }
    return failed||objectCount?1:0;
}

// Same final document and caret do not prove continuous observation. A
// foreground refresh can detach our sink while GetSelectionStatus reenters.
static int interruptedBindingSuite(){
    const ScriptedKeyboardState neutral;
    int failures=0;
    for(const std::string path:{"undo","claimed","bound","binding"}){
        for(const std::string mode:{"empty","steady","reported","rebound","unavailable","other","fresh"}){
            if(path=="binding"&&mode=="fresh")continue;
            Fixture f(true);
            auto* c=f.c;
            auto& doc=c->doc;
            const bool undo=path=="undo"||path=="claimed";
            const bool keep=mode=="empty"||mode=="steady"||mode=="fresh";
            const bool claimed=path=="claimed";
            if(undo){
                f.text(L"henew");
                WindowsPersonalTestAccess::seedAcknowledgedSpeech(f.s,c);
            }else if(path=="bound")expect(TextServiceTestAccess::beginVoice(f.s,c));
            if(claimed){
                const ScriptedKeyboardState modifiers(true,true);
                BOOL eat=FALSE;
                expect(f.s->OnTestKeyDown(c,'Z',1,&eat)==S_OK&&eat);
            }
            const auto before=doc.value;
            const auto cursor=doc.cursor;
            const auto attempts=doc.textAttempts;
            const auto selections=doc.selectionAttempts;
            auto* document=f.m->document;
            int callbacks=0;
            auto notify=[&]{
                const bool text=mode!="empty"&&mode!="steady";
                notifySelection(c,false,text,false,[&]{
                    ++callbacks;
                    if(mode=="empty"||mode=="reported")return;
                    auto* other=mode=="other"?new Context:nullptr;
                    if(other){
                        other->supportsEditSink=true;
                        f.m->document=new DocumentManager(other);
                        other->documentManager=f.m->document;
                    }else if(mode!="steady")f.m->document=nullptr;
                    expect(f.s->OnSetFocus(TRUE)==S_OK);
                    if(mode!="steady"){
                        expect(!c->editSink);
                        doc.value.assign(before.size(),L'X');
                        doc.value=before;
                        doc.cursor=cursor;
                    }
                    if(other){
                        auto* alternate=f.m->document;
                        f.m->document=document;
                        expect(f.s->OnSetFocus(TRUE)==S_OK);
                        expect(!other->editSink&&!other->doc.textAttempts);
                        alternate->Release();
                        other->Release();
                    }else if(mode!="unavailable"){
                        f.m->document=document;
                        expect(f.s->OnSetFocus(TRUE)==S_OK);
                    }
                    if(mode=="fresh"){
                        if(undo)WindowsPersonalTestAccess::seedAcknowledgedSpeech(f.s,c);
                        else expect(TextServiceTestAccess::beginVoice(f.s,c));
                    }
                });
            };
            bool created=false;
            if(path=="binding"){
                doc.onRead=notify;
                created=TextServiceTestAccess::beginVoice(f.s,c);
                doc.onRead={};
            }else notify();
            if(mode=="unavailable"){
                f.m->document=document;
                expect(f.s->OnSetFocus(TRUE)==S_OK);
            }
            const auto reads=c->fullReads;
            const bool present=undo?TextServiceTestAccess::canUndoSpeech(f.s):
                WindowsPersonalTestAccess::voiceBound(f.s,c);
            if(claimed){
                const ScriptedKeyboardState modifiers(true,true);
                BOOL eat=FALSE;
                expect(f.s->OnKeyDown(c,'Z',1,&eat)==S_OK&&eat);
            }else if(undo)WindowsPersonalTestAccess::dispatchUndo(f.s,c);
            const bool write=undo&&keep&&!(claimed&&mode=="fresh");
            const auto changes=doc.textAttempts-attempts;
            const bool ok=callbacks==1&&c->editSink&&present==keep&&
                (path!="binding"||created==keep)&&changes==int(write)&&
                doc.value==(write?L"he":before)&&doc.cursor==(write?2:cursor)&&
                (write||(doc.selectionAttempts==selections&&c->fullReads==reads));
            std::cout<<"REBOUND path="<<path<<" mode="<<mode
                     <<" events="<<callbacks<<" present="<<present<<" created="<<created
                     <<" writes="<<changes<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
        }
    }
    return failures||objectCount?1:0;
}

// The scope can change while the edit sink is being replaced. Test the
// session itself, not only whether its previous insertion point is stale.
static int interruptedScopeSuite(){
    int failures=0;
    for(const std::string state:{"recording","review","recovery"}){
        for(const std::string field:{"ordinary","private","password"}){
            for(const std::string mode:{"steady","rebound","partial","during-scope","missing",
                                        "unavailable","fresh"}){
                const bool fresh=mode=="fresh", lost=mode=="unavailable";
                if(fresh&&field!="private")continue;
                const bool steady=mode=="steady";
                const bool during=mode=="during-scope"||mode=="missing";
                const bool keep=field=="ordinary"&&!lost;
                Fixture f(true);
                auto* c=f.c;
                auto& doc=c->doc;
                const auto sink=retain(c->editSink);
                expect(sink!=nullptr);
                if(state!="recovery")expect(TextServiceTestAccess::beginVoice(f.s,c));
                WindowsPersonalTestAccess::seedVoiceFlags(f.s,state);
                expect(WindowsPersonalTestAccess::voiceFlagsMatch(f.s,c,state,true));
                auto* document=f.m->document;
                const auto writes=doc.textAttempts, moves=doc.selectionAttempts;
                const auto reads=c->fullReads;
                int callbacks=0, queries=0;
                c->scope=field=="private"?IS_PRIVATE:field=="password"?IS_PASSWORD:IS_DEFAULT;
                auto refresh=[&]{
                    if(callbacks)return;
                    ++callbacks;
                    if(!steady)f.m->document=nullptr;
                    expect(f.s->OnSetFocus(TRUE)==S_OK);
                    if(!steady)expect(!c->editSink);
                    if(!lost&&!steady){
                        f.m->document=document;
                        expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
                    }
                    if(fresh){
                        c->scope=IS_DEFAULT;
                        expect(TextServiceTestAccess::beginVoice(f.s,c));
                        WindowsPersonalTestAccess::seedVoiceFlags(f.s,"review");
                    }
                };
                c->onInputScope=[&]{
                    ++queries;
                    if(during)refresh();
                };
                auto* record=new SelectionEditRecord(false,nullptr,&doc);
                record->failUpdates=mode=="partial";
                if(!during)record->onSelection=refresh;
                const auto status=sink->OnEndEdit(c,99,mode=="missing"?nullptr:record);
                record->Release();
                auto matches=[&]{
                    return WindowsPersonalTestAccess::voiceFlagsMatch(
                        f.s,c,fresh?"review":state,keep||fresh,!fresh&&!steady);
                };
                const bool immediate=matches();
                c->onInputScope={};
                if(lost){
                    f.m->document=document;
                    expect(f.s->OnSetFocus(TRUE)==S_OK);
                }
                c->scope=IS_DEFAULT;
                notifySelection(c,false,false,true);
                const bool restored=matches();
                const bool ok=status==S_OK&&callbacks==1&&immediate&&restored&&
                    doc.value==L"he"&&doc.cursor==2&&doc.selectionEnd==-1&&
                    doc.textAttempts==writes&&doc.selectionAttempts==moves&&
                    (fresh||c->fullReads==reads);
                std::cout<<"INTSCOPE state="<<state<<" field="<<field<<" mode="<<mode
                         <<" queries="<<queries<<" reads="<<(c->fullReads-reads);
                WindowsPersonalTestAccess::describeVoiceFlags(f.s);
                std::cout<<" immediate="<<immediate<<" restored="<<restored<<" ok="<<ok<<std::endl;
                if(!ok)++failures;
            }
        }
    }
    // An ordinary text edit is not a scope change. A second interruption
    // during the one retry, however, cannot establish an ordinary scope.
    for(const std::string state:{"recording","review","recovery"}){
        for(const std::string mode:{"text-only","repeat","switch","next"}){
            Fixture f(true);
            auto* c=f.c;
            if(state!="recovery")expect(TextServiceTestAccess::beginVoice(f.s,c));
            WindowsPersonalTestAccess::seedVoiceFlags(f.s,state);
            const auto writes=c->doc.textAttempts, moves=c->doc.selectionAttempts;
            const auto reads=c->fullReads;
            const bool text=mode=="text-only", repeat=mode=="repeat", fresh=mode=="next";
            auto* document=f.m->document;
            auto* other=mode=="switch"||fresh?new Context:nullptr;
            auto* alternate=other?new DocumentManager(other):nullptr;
            if(other){
                other->supportsEditSink=true;
                other->documentManager=alternate;
            }
            int changes=0, queries=0;
            auto refresh=[&]{
                ++changes;
                f.m->document=alternate;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&!c->editSink);
                if(!other){
                    f.m->document=document;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
                }else if(fresh){
                    expect(TextServiceTestAccess::beginVoice(f.s,other));
                    WindowsPersonalTestAccess::seedVoiceFlags(f.s,"review");
                }
            };
            c->scope=other?IS_PRIVATE:IS_DEFAULT;
            c->onInputScope=[&]{
                ++queries;
                if(repeat&&queries<=3)refresh();
            };
            notifySelection(c,false,text,!text,[&]{if(!repeat)refresh();});
            c->onInputScope={};
            const bool kept=WindowsPersonalTestAccess::voiceFlagsMatch(
                f.s,fresh?other:c,fresh?"review":state,text||fresh,text);
            const bool ok=kept&&changes==(repeat?2:1)&&queries==(repeat?2:0)&&
                c->doc.textAttempts==writes&&c->doc.selectionAttempts==moves&&c->fullReads==reads&&
                c->doc.value==L"he"&&c->doc.cursor==2&&c->doc.selectionEnd==-1&&
                (!other||(other->editSink&&!other->doc.textAttempts&&!other->doc.selectionAttempts&&
                          other->fullReads==int(fresh)));
            std::cout<<"INTSCOPE state="<<state<<" field="<<(other?"alternate":"ordinary")
                     <<" mode="<<mode<<" queries="<<queries<<" changes="<<changes;
            WindowsPersonalTestAccess::describeVoiceFlags(f.s);
            std::cout<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
            if(other){
                f.m->document=document;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&!other->editSink);
                alternate->Release();
                other->Release();
            }
        }
    }
    return failures||objectCount?1:0;
}

static int suggestionProbe64(){
    int failures=0;
    for(const std::string mode:{"ordinary","private","password","private-return","text"}){
        for(const std::string stage:{"steady","rebound","during-scope"}){
            const bool text=mode=="text", during=stage=="during-scope";
            if(text&&during)continue;
            Fixture f(true);
            f.enabled();
            auto* c=f.c;
            WindowsPersonalTestAccess::requestSyntheticSuggestions(f.s,c);
            if(!f.m->element||f.first()!=L"llo"){
                std::cout<<"SETUP no synthetic candidate"<<std::endl;
                return 1;
            }
            auto* opened=f.ui();
            const auto old=retain(opened);
            opened->Release();
            const auto writes=c->doc.textAttempts, moves=c->doc.selectionAttempts;
            const auto reads=c->fullReads;
            const bool rebound=stage!="steady";
            const bool keep=mode=="ordinary";
            const bool restricted=mode=="private"||mode=="password";
            auto* document=f.m->document;
            int changes=0, queries=0;
            auto refresh=[&]{
                if(changes)return;
                ++changes;
                if(rebound)f.m->document=nullptr;
                expect(f.s->OnSetFocus(TRUE)==S_OK);
                if(text||mode=="private-return"){
                    c->doc.value=L"xx";
                    c->doc.value=L"he";
                }
                if(rebound){
                    expect(!c->editSink);
                    f.m->document=document;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
                }
            };
            c->scope=mode=="password"?IS_PASSWORD:keep||text?IS_DEFAULT:IS_PRIVATE;
            c->onInputScope=[&]{
                ++queries;
                if(during)refresh();
            };
            notifySelection(c,false,text,!text,[&]{if(!during)refresh();});
            c->onInputScope={};
            const bool marked=WindowsPersonalTestAccess::protectedScope(f.s);
            const auto notifyReads=c->fullReads-reads;
            if(mode=="private-return"){
                c->scope=IS_DEFAULT;
                notifySelection(c,false,false,true);
            }
            dispatchHostChanges();
            const bool visible=bool(f.m->element);
            const HRESULT result=old->Finalize();
            const bool ok=changes==1&&(!restricted||marked)&&(!restricted||!visible)&&
                (keep?SUCCEEDED(result)&&c->doc.textAttempts>writes&&c->doc.value==L"hello":
                      FAILED(result)&&c->doc.textAttempts==writes&&c->doc.selectionAttempts==moves&&c->doc.value==L"he");
            std::cout<<"SUGGEST mode="<<mode<<" stage="<<stage<<" queries="<<queries
                     <<" markedPrivate="<<marked<<" visible="<<visible<<" accepted="<<SUCCEEDED(result)
                     <<" readsInNotice="<<notifyReads<<" writes="<<c->doc.textAttempts-writes
                     <<" size="<<c->doc.value.size()<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
        }
    }
    return failures||objectCount?1:0;
}

// A later notification must not retire a replacement suggestion, even
// if the replacement has identical spelling and the same document owner.
static int suggestionOwnerSuite(){
    int failures=0;
    for(const std::string mode:{"ordinary","private","selection","text","partial"}){
        for(const std::string stage:{"same","other","next","gone","again","steady","continuous"}){
            const bool continuous=stage=="continuous", same=stage=="same"||continuous;
            const bool next=stage=="next", fresh=same||next;
            const bool alternate=stage=="other"||next, again=stage=="again";
            const bool steady=stage=="steady"||continuous, lost=stage=="gone";
            const bool selected=mode=="selection", text=mode=="text", partial=mode=="partial";
            if(again&&(selected||text))continue;
            Fixture f(true);
            f.enabled();
            auto* c=f.c;
            WindowsPersonalTestAccess::requestSyntheticSuggestions(f.s,c);
            expect(f.m->element&&f.first()==L"llo");
            auto* opened=f.ui();
            const auto old=retain(opened);
            opened->Release();
            const auto writes=c->doc.textAttempts, moves=c->doc.selectionAttempts;
            const auto reads=c->fullReads;
            auto* document=f.m->document;
            auto* other=alternate?new Context:nullptr;
            auto* replacement=other?new DocumentManager(other):nullptr;
            if(other){
                other->supportsEditSink=true;
                other->documentManager=replacement;
                other->doc.value=L"he";
                other->doc.cursor=2;
            }
            auto published=retain(static_cast<ITfCandidateListUIElementBehavior*>(nullptr));
            int changes=0, queries=0;
            auto refresh=[&]{
                ++changes;
                if(!steady)f.m->document=replacement;
                expect(f.s->OnSetFocus(TRUE)==S_OK);
                if(!steady)expect(!c->editSink);
                if(selected)c->doc.cursor=0;
                if(text||partial)c->doc.value=L"xx";
                c->doc.value=L"he";
                c->doc.cursor=2;
                if(!alternate&&!lost&&!steady){
                    f.m->document=document;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
                }
                if(fresh){
                    if(same)c->scope=IS_DEFAULT;
                    WindowsPersonalTestAccess::requestSyntheticSuggestions(f.s,next?other:c);
                    if(f.m->element)published.reset(f.ui());
                }
            };
            c->scope=mode=="private"?IS_PRIVATE:IS_DEFAULT;
            c->onInputScope=[&]{
                ++queries;
                if(again&&queries<=3)refresh();
            };
            const auto sink=retain(c->editSink);
            auto* record=new SelectionEditRecord(selected,text?&c->doc:nullptr,
                                                 selected||text?nullptr:&c->doc);
            record->failUpdates=partial;
            if(!again)record->onSelection=refresh;
            const auto status=sink->OnEndEdit(c,99,record);
            record->Release();
            c->onInputScope={};
            const auto noExtraReads=same||c->fullReads==reads;
            dispatchHostChanges();
            const bool visible=bool(f.m->element);
            const bool keep=steady&&!fresh&&mode=="ordinary";
            const bool privateNow=WindowsPersonalTestAccess::protectedScope(f.s);
            const bool held=!fresh||(visible&&f.first()==L"llo"&&!privateNow);
            if((alternate&&!next)||lost){
                f.m->document=document;
                expect(f.s->OnSetFocus(TRUE)==S_OK);
            }
            if(mode=="private"&&!fresh){
                c->scope=IS_DEFAULT;
                notifySelection(c,false,false,true);
                dispatchHostChanges();
            }
            const auto accepted=SUCCEEDED(old->Finalize());
            const bool replacementOk=!fresh||(held&&published&&SUCCEEDED(published->Finalize()));
            const bool insert=keep||same;
            const bool ok=status==S_OK&&noExtraReads&&changes==(again?2:1)&&
                (!again||queries==2)&&accepted==keep&&replacementOk&&held&&
                (fresh||steady||!visible)&&c->doc.textAttempts==writes+int(insert)&&
                c->doc.value==(insert?L"hello":L"he")&&c->doc.cursor==(insert?5:2)&&
                (insert||c->doc.selectionAttempts==moves)&&
                (!other||(other->doc.value==(next?L"hello":L"he")&&
                          other->doc.textAttempts==int(next)&&(!other->fullReads||next)));
            std::cout<<"OWNER mode="<<mode<<" stage="<<stage<<" changes="<<changes
                     <<" queries="<<queries<<" visible="<<visible<<" private="<<privateNow
                     <<" old="<<accepted<<" replacement="<<replacementOk
                     <<" writes="<<c->doc.textAttempts-writes
                     <<" elsewhere="<<(other?other->doc.textAttempts:0)<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
            if(other){
                f.m->document=document;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&!other->editSink);
                replacement->Release();
                other->Release();
            }
        }
    }
    return failures||objectCount?1:0;
}

// Exercise requests before their timer fires. No prediction model is
// needed to check ownership of the pending English suggestion.
static int suggestionPendingSuite(){
    int failures=0;
    for(const std::string mode:{"ordinary","private","password","selection","text",
                                "partial","missing","fresh"}){
        Fixture f(true);
        f.builtin();
        WindowsPersonalTestAccess::english(f.s);
        auto* c=f.c;
        WindowsPersonalTestAccess::requestSyntheticSuggestions(f.s,c);
        const auto previous=WindowsPersonalTestAccess::suggestionRequest(f.s);
        expect(previous!=nullptr);
        const bool fresh=mode=="fresh", missing=mode=="missing";
        const bool text=mode=="text"||fresh, selected=mode=="selection";
        const bool restricted=mode=="private"||mode=="password";
        auto* document=f.m->document;
        int changes=0;
        auto refresh=[&]{
            if(changes)return;
            ++changes;
            f.m->document=nullptr;
            expect(f.s->OnSetFocus(TRUE)==S_OK&&!c->editSink);
            f.m->document=document;
            expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
            if(fresh)WindowsPersonalTestAccess::requestSyntheticSuggestions(f.s,c);
        };
        c->scope=mode=="private"?IS_PRIVATE:mode=="password"?IS_PASSWORD:IS_DEFAULT;
        const auto reads=c->fullReads;
        if(missing)c->onInputScope=refresh;
        const auto sink=retain(c->editSink);
        auto* record=new SelectionEditRecord(selected,text?&c->doc:nullptr,
                                             selected||text?nullptr:&c->doc);
        record->failUpdates=mode=="partial";
        if(!missing)record->onSelection=refresh;
        const auto status=sink->OnEndEdit(c,99,missing?nullptr:record);
        record->Release();
        c->onInputScope={};
        const auto pending=WindowsPersonalTestAccess::suggestionRequest(f.s);
        const bool ok=status==S_OK&&changes==1&&
            (fresh?pending&&pending!=previous:mode=="ordinary"?pending==previous:!pending)&&
            WindowsPersonalTestAccess::protectedScope(f.s)==restricted&&
            c->fullReads==reads&&!c->doc.textAttempts&&!c->doc.selectionAttempts&&
            c->doc.value==L"he"&&c->doc.cursor==2;
        std::cout<<"PENDING mode="<<mode<<" changes="<<changes<<" old="<<(pending==previous)
                 <<" pending="<<bool(pending)<<" ok="<<ok<<std::endl;
        if(!ok)++failures;
    }
    return failures||objectCount?1:0;
}

// A host may dispatch a stale suggestion action while classifying an edit.
// Test immediate execution and a queued async callback independently.
static int suggestionDuringNoticeSuite(){
    int failures=0;
    for(const std::string mode:{"ordinary","text","selection","partial","rebound","private"}){
        for(const std::string delivery:{"immediate","queued","early"}){
            const bool early=delivery=="early", defer=delivery!="immediate";
            Fixture f(true);
            f.enabled();
            auto* c=f.c;
            WindowsPersonalTestAccess::requestSyntheticSuggestions(f.s,c);
            expect(f.m->element&&f.first()==L"llo");
            auto* opened=f.ui();
            const auto old=retain(opened);
            opened->Release();
            const auto writes=c->doc.textAttempts, moves=c->doc.selectionAttempts;
            const auto reads=c->fullReads;
            auto* document=f.m->document;
            const bool ordinary=mode=="ordinary";
            const bool text=mode=="text"||mode=="rebound";
            const bool selected=mode=="selection";
            const bool priv=mode=="private";
            const auto sink=retain(c->editSink);
            auto* record=new SelectionEditRecord(selected,text?&c->doc:nullptr,priv?&c->doc:nullptr);
            record->failUpdates=mode=="partial";
            c->scope=priv?IS_PRIVATE:IS_DEFAULT;
            c->deferred=defer;
            int attempts=0;
            HRESULT action=E_UNEXPECTED;
            auto confirm=[&]{
                ++attempts;
                action=old->Finalize();
            };
            if(early)confirm();
            if(!ordinary)record->onSelection=[&]{
                if(mode=="rebound"){
                    f.m->document=nullptr;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&!c->editSink);
                }
                if(selected)c->doc.cursor=0;
                if(text||mode=="partial")c->doc.value=L"xx";
                c->doc.value=L"he";
                c->doc.cursor=2;
                if(mode=="rebound"){
                    f.m->document=document;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
                }
                if(early)expect(c->flush().size()==1);
                else confirm();
            };
            const auto status=sink->OnEndEdit(c,99,record);
            record->Release();
            const auto during=c->doc.textAttempts-writes;
            const auto inspected=c->fullReads-reads;
            if(ordinary&&!early)confirm();
            c->deferred=false;
            // flush() dispatches directly, outside RequestEditSession.
            c->ownWriteSession=true;
            const auto queued=c->flush();
            c->ownWriteSession=false;
            const bool ok=status==S_OK&&attempts==1&&during==0&&inspected==0&&
                c->doc.textAttempts==writes+int(ordinary)&&
                c->doc.value==(ordinary?L"hello":L"he")&&c->doc.cursor==(ordinary?5:2)&&
                (ordinary?SUCCEEDED(action):c->doc.selectionAttempts==moves);
            std::cout<<"LATE mode="<<mode<<" delivery="<<delivery<<" claimed="<<SUCCEEDED(action)
                     <<" during="<<during<<" queued="<<queued.size()<<" reads="<<inspected
                     <<" writes="<<c->doc.textAttempts-writes<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
        }
    }
    return failures||objectCount?1:0;
}

// An equal-looking selection after a host edit no longer belongs to the
// old local preedit. Neither a queued confirmation nor the previous UI may
// replace it. Ordinary empty notifications still permit one confirmation.
static int selectedNoticeSuite(){
    const ScriptedKeyboardState neutral;
    int failures=0;
    for(bool queued:{false,true}){
        for(const std::string mode:{"plain","empty","own","ordinary","moved","returned","edited",
                                    "missing","unknown","private","password","rebound","other","fresh"}){
            Fixture f(true);
            auto* c=f.c;
            auto& doc=c->doc;
            f.text(L"AfooBfooC");doc.cursor=1;doc.selectionEnd=4;
            auto type=[&]{
                for(WPARAM k:{'N','I'}){
                    BOOL taken=FALSE;
                    expect(scriptedKeyDown(f.s,c,k,&taken)==S_OK&&taken);
                }
                expect(TextServiceTestAccess::pendingText(f.s)=="ni"&&doc.textAttempts==0);
            };
            type();
            auto* old=f.ui();
            if(queued){
                c->deferred=true;
                expect(SUCCEEDED(old->Finalize()));
                c->deferred=false;
            }
            const bool keep=mode=="plain"||mode=="empty"||mode=="own"||mode=="ordinary";
            const auto moves=doc.selectionAttempts;
            int reads=0;
            doc.onRangeRead=[&](LONG,LONG){++reads;};
            if(mode=="empty"||mode=="own"){
                c->ownWriteSession=mode=="own";
                notifySelection(c,mode=="own",mode=="own");
                c->ownWriteSession=false;
            }else if(mode=="ordinary"||mode=="private"||mode=="password"){
                c->scope=mode=="private"?IS_PRIVATE:mode=="password"?IS_PASSWORD:IS_DEFAULT;
                notifySelection(c,false,false,true);
                c->scope=IS_DEFAULT;
                if(mode!="ordinary")notifySelection(c,false,false,true);
            }else if(mode=="moved"||mode=="returned"||mode=="fresh"){
                doc.cursor=5;doc.selectionEnd=8;
                notifySelection(c);
                if(mode!="moved"){
                    doc.cursor=1;doc.selectionEnd=4;
                    notifySelection(c);
                }
            }else if(mode=="edited"){
                doc.value=L"AnewBfooC";notifySelection(c,false,true);
                doc.value=L"AfooBfooC";notifySelection(c,false,true);
            }else if(mode=="missing"||mode=="unknown"){
                auto sink=retain(c->editSink);
                auto* record=new SelectionEditRecord(false,nullptr,nullptr);
                record->failUpdates=true;
                expect(sink->OnEndEdit(c,99,mode=="missing"?nullptr:record)==S_OK);
                record->Release();
            }else if(mode=="rebound"||mode=="other"){
                auto* document=f.m->document;
                auto* other=mode=="other"?new Context:nullptr;
                notifySelection(c,true,false,false,[&]{
                    if(other)other->supportsEditSink=true;
                    f.m->document=other?new DocumentManager(other):nullptr;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&!c->editSink);
                    auto* transient=f.m->document;
                    f.m->document=document;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
                    if(other){
                        expect(!other->doc.textAttempts&&!other->editSink);
                        transient->Release();
                        other->Release();
                    }
                });
            }
            doc.onRangeRead={};
            const auto current=TextServiceTestAccess::pendingText(f.s);
            const bool retired=current.empty();
            const bool fresh=mode=="fresh"&&retired;
            if(fresh)type(); // before the previous UI invalidation message is delivered
            if(queued)c->flush();
            else old->Finalize();
            old->Release();
            dispatchHostChanges();
            const auto attempts=doc.textAttempts;
            const bool inserted=doc.value==L"A你BfooC"&&doc.cursor==2&&doc.selectionEnd==-1;
            const bool preserved=doc.value==L"AfooBfooC"&&doc.cursor==(mode=="moved"?5:1)&&
                doc.selectionEnd==(mode=="moved"?8:4)&&doc.selectionAttempts==moves;
            bool ok=!reads&&(keep?current=="ni"&&attempts==1&&inserted:
                retired&&attempts==0&&preserved&&!f.m->element);
            if(mode=="fresh"){
                ok=fresh&&!reads&&attempts==0&&preserved&&f.m->element&&
                    TextServiceTestAccess::pendingText(f.s)=="ni"&&SUCCEEDED(f.choose())&&
                    doc.textAttempts==1&&doc.value==L"A你BfooC"&&doc.cursor==2&&doc.selectionEnd==-1;
            }
            std::cout<<"SELECTION queued="<<queued<<" mode="<<mode
                     <<" retired="<<retired<<" reads="<<reads<<" attempts="<<attempts
                     <<" fresh="<<fresh<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
        }
    }
    return failures||objectCount?1:0;
}

static int selectedNestedSuite(){
    const ScriptedKeyboardState neutral;
    int failures=0;
    for(bool queued:{false,true}){
        for(const std::string mode:{"during-empty","during-selection","detached"}){
            Fixture f(true);
            auto* c=f.c;
            auto& doc=c->doc;
            f.text(L"AfooZ");doc.cursor=1;doc.selectionEnd=4;
            for(WPARAM k:{'N','I'}){
                BOOL taken=FALSE;
                expect(scriptedKeyDown(f.s,c,k,&taken)==S_OK&&taken);
            }
            auto* old=f.ui();
            if(queued){
                c->deferred=true;
                expect(SUCCEEDED(old->Finalize()));
                c->deferred=false;
            }
            int reads=0;
            doc.onRangeRead=[&](LONG,LONG){++reads;};
            auto confirm=[&]{if(queued)c->flush();else old->Finalize();};
            if(mode=="detached"){
                auto* saved=f.m->document;
                f.m->document=nullptr;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&!c->editSink);
                f.m->document=saved;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
                confirm();
            }else notifySelection(c,mode=="during-selection",false,false,confirm);
            old->Release();
            doc.onRangeRead={};
            dispatchHostChanges();
            const auto attempts=doc.textAttempts;
            bool ok=!reads&&!attempts&&doc.value==L"AfooZ"&&doc.cursor==1&&doc.selectionEnd==4;
            if(mode=="during-empty"){
                ok=ok&&TextServiceTestAccess::pendingText(f.s)=="ni"&&f.m->element&&
                    SUCCEEDED(f.choose())&&doc.value==L"A你Z"&&doc.textAttempts==1;
            }else ok=ok&&TextServiceTestAccess::pendingText(f.s).empty()&&!f.m->element;
            std::cout<<"NESTED queued="<<queued<<" mode="<<mode
                     <<" reads="<<reads<<" attempts="<<attempts<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
        }
    }
    return failures||objectCount?1:0;
}

// Scripted key tests use the synthetic TSF state throughout each case.
static int selectedQueueSuite(){
    const ScriptedKeyboardState neutral;
    int failures=0;
    for(const WPARAM key:{WPARAM('I'),WPARAM(VK_SPACE),WPARAM(VK_RETURN),WPARAM('1')}){
        for(const std::string mode:{"plain","empty","ordinary","own-empty","returned",
                                    "edited","missing","private","rebound","fresh","nested","pair","pair-scope"}){
            const bool pair=mode=="pair"||mode=="pair-scope";
            if((pair||mode=="own-empty")&&key!='I')continue;
            Fixture f(true);
            auto* c=f.c;
            auto& doc=c->doc;
            f.text(L"AfooBfooC");doc.cursor=1;doc.selectionEnd=4;
            const bool letter=key=='I';
            auto type=[&]{
                BOOL taken=FALSE;
                expect(f.s->OnKeyDown(c,'N',1,&taken)==S_OK&&taken);
                if(!letter)expect(f.s->OnKeyDown(c,'I',1,&taken)==S_OK&&taken);
                expect(TextServiceTestAccess::pendingText(f.s)==(letter?"n":"ni")&&!doc.textAttempts);
            };
            type();
            auto* opened=f.ui();
            const auto old=retain(opened);
            opened->Release();
            BOOL taken=FALSE;
            expect(f.s->OnTestKeyDown(c,key,1,&taken)==S_OK&&taken);
            if(pair)expect(f.s->OnTestKeyDown(c,VK_SPACE,1,&taken)==S_OK&&taken);
            const bool keep=pair||mode=="plain"||mode=="empty"||mode=="ordinary"||mode=="own-empty";
            const bool fresh=mode=="fresh"||mode=="nested";
            const auto beforeMoves=doc.selectionAttempts;
            if(mode=="ordinary"||mode=="private"||mode=="pair-scope"){
                c->scope=mode=="private"?IS_PRIVATE:IS_DEFAULT;
                notifySelection(c,false,false,true);
                c->scope=IS_DEFAULT;
            }else if(mode=="empty"||mode=="own-empty"){
                c->ownWriteSession=mode=="own-empty";
                notifySelection(c,false,false);
                c->ownWriteSession=false;
            }else if(mode=="returned"||mode=="fresh"){
                doc.cursor=5;doc.selectionEnd=8;notifySelection(c);
                doc.cursor=1;doc.selectionEnd=4;notifySelection(c);
            }else if(mode=="edited"){
                doc.value=L"AbarBfooC";notifySelection(c,false,true);
                doc.value=L"AfooBfooC";notifySelection(c,false,true);
            }else if(mode=="nested"){
                notifySelection(c,false,false,true,[&]{
                    doc.cursor=5;doc.selectionEnd=8;notifySelection(c);
                    doc.cursor=1;doc.selectionEnd=4;notifySelection(c);
                });
            }else if(mode=="missing")expect(c->editSink->OnEndEdit(c,99,nullptr)==S_OK);
            else if(mode=="rebound"){
                auto* document=f.m->document;
                f.m->document=nullptr;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&!c->editSink);
                f.m->document=document;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
            }
            if(fresh)type();
            const auto result=f.s->OnKeyDown(c,key,1,&taken);
            if(pair)expect(f.s->OnKeyDown(c,VK_SPACE,1,&taken)==S_OK&&taken);
            dispatchHostChanges();
            const auto current=TextServiceTestAccess::pendingText(f.s);
            const bool write=keep&&(!letter||pair);
            const auto expected=write?(key==VK_RETURN?L"AniBfooC":L"A你BfooC"):L"AfooBfooC";
            const auto pending=fresh?(letter?"n":"ni"):keep&&letter&&!pair?"ni":"";
            const bool ok=result==S_OK&&taken&&current==pending&&doc.textAttempts==int(write)&&
                doc.value==expected&&(write||(doc.selectionAttempts==beforeMoves&&doc.cursor==1&&doc.selectionEnd==4))&&
                (!fresh||(FAILED(old->Finalize())&&f.m->element&&SUCCEEDED(f.choose())&&doc.textAttempts==1));
            std::cout<<"SELKEY key="<<key<<" mode="<<mode<<" pending="<<current
                     <<" writes="<<doc.textAttempts<<" consumed="<<taken<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
        }
    }
    return failures||objectCount?1:0;
}

// A callback can interrupt the first read, before the selection proof has
// been published, as well as the final read before writing the selection.
static int selectionReadSuite(){
    const ScriptedKeyboardState neutral;
    int failures=0;
    for(const bool binding:{true,false}){
        for(const std::string mode:{"steady","empty","missing","failed","rebound","away"}){
            Fixture f(true);
            auto* c=f.c;
            auto& doc=c->doc;
            f.text(L"AfooBfooC");doc.cursor=1;doc.selectionEnd=4;
            const bool keep=mode=="steady"||mode=="empty";
            BOOL consumed=FALSE;
            auto type=[&]{
                expect(f.s->OnKeyDown(c,'N',1,&consumed)==S_OK);
            };
            auto* document=f.m->document;
            auto* other=mode=="away"?new Context:nullptr;
            auto* alternate=other?new DocumentManager(other):nullptr;
            if(other){
                other->supportsEditSink=true;
                other->documentManager=alternate;
            }
            if(!binding)type();
            int calls=0;
            doc.onRangeRead=[&](LONG,LONG){
                if(calls)return;
                ++calls;
                if(mode=="steady")return;
                if(mode=="empty"){notifySelection(c,false,false);return;}
                if(mode=="rebound"||other){
                    f.m->document=alternate;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&!c->editSink);
                }
                doc.value=L"AbarBfooC";
                doc.value=L"AfooBfooC";
                if(other)return;
                if(mode=="rebound"){
                    f.m->document=document;
                    expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
                }else if(mode=="failed"){
                    c->lockResult=E_FAIL;
                    notifySelection(c,false,true);
                    c->lockResult=S_OK;
                }else expect(c->editSink->OnEndEdit(c,99,nullptr)==S_OK);
            };
            if(binding)type();
            if(binding&&other){
                f.m->document=document;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink);
            }
            const auto moves=doc.selectionAttempts;
            const bool chosen=f.m->element&&SUCCEEDED(f.choose());
            doc.onRangeRead={};
            if(other){
                f.m->document=document;
                expect(f.s->OnSetFocus(TRUE)==S_OK&&c->editSink&&!other->editSink);
                expect(!other->doc.textAttempts&&!other->doc.selectionAttempts);
                alternate->Release();
                other->Release();
            }
            dispatchHostChanges();
            const bool original=consumed&&calls==1&&chosen==keep&&doc.textAttempts==int(keep)&&
                (keep||(doc.value==L"AfooBfooC"&&doc.cursor==1&&doc.selectionEnd==4&&
                        moves==doc.selectionAttempts));
            const bool delivered=consumed;
            const auto writes=doc.textAttempts;
            bool fresh=keep;
            if(!keep&&!chosen&&TextServiceTestAccess::pendingText(f.s).empty()){
                type();
                BOOL eaten=FALSE;
                fresh=consumed&&f.s->OnKeyDown(c,'I',1,&eaten)==S_OK&&eaten&&f.m->element&&
                    SUCCEEDED(f.choose())&&doc.value==L"A你BfooC"&&doc.textAttempts==1;
            }
            const bool ok=original&&fresh;
            std::cout<<"SELREAD binding="<<binding<<" mode="<<mode<<" calls="<<calls
                     <<" chosen="<<chosen<<" writes="<<writes<<" consumed="<<delivered
                     <<" fresh="<<fresh<<" ok="<<ok<<std::endl;
            if(!ok)++failures;
        }
    }
    return failures||objectCount?1:0;
}


// Exercise the real navigation, timer and candidate UI paths. A rejected
// document must not supply the next chunk or receive any write or caret move.
static int candidateAccessChecks() {
    int cases = 0, failures = 0;
    for (const std::string kind : {"builtin", "phrase", "math"}) {
        for (bool choose : {false, true}) {
            auto probe = [&](int slot, const std::string& change) {
                Fixture f(true);
                auto* host = f.c;
                auto& doc = host->doc;
                std::wstring suffix;
                if (kind == "builtin") {
                    f.builtin();
                    WindowsPersonalTestAccess::english(f.s);
                    f.text(L"THE WEATH");
                    suffix = L"ER";
                } else if (kind == "phrase") {
                    f.enabled();
                    suffix = L"llo";
                } else {
                    WindowsPersonalTestAccess::math(f.s);
                    f.text(L"2+2=");
                    suffix = L"4";
                }
                const auto original = doc.value;
                const auto cursor = doc.cursor;
                auto publish = [&] {
                    f.release();
                    f.waitPrediction();
                };
                if (choose) {
                    publish();
                    expect(f.m->element && f.first() == suffix);
                }
                const bool normal = change == "normal", late = change == "late";
                int reads = 0, extra = 0, denied = 0;
                bool fired = false;
                auto* previous = f.m->document;
                auto interrupt = [&] {
                    if (fired || normal) return;
                    fired = true;
                    if (change == "readonly") host->documentStatus.dwDynamicFlags = TS_SD_READONLY;
                    if (change == "loading") host->documentStatus.dwDynamicFlags = TS_SD_LOADING;
                    if (change == "status") host->statusResult = E_FAIL;
                    if (change == "partial") host->statusResult = S_FALSE;
                    if (change == "scope") host->scope = IS_PRIVATE;
                    if (change == "focus") f.m->document = nullptr;
                    if (change == "notice") notifySelection(host);
                    if (change == "lock") host->lockResult = E_FAIL;
                };
                host->queryFlags = [&](void** value) -> HRESULT {
                    *value = nullptr;
                    if (fired && change == "denied" && !denied) {
                        ++denied;
                        return E_ACCESSDENIED;
                    }
                    return E_NOINTERFACE;
                };
                if (slot == 0) doc.afterDocumentStart = interrupt;
                if (slot == 5) {
                    if (choose) host->beforeInsertionQuery = interrupt;
                    else host->afterRead = interrupt;
                }
                doc.onRangeRead = [&](LONG, LONG) {
                    if (fired) ++extra;
                    if (++reads == slot) interrupt();
                };
                host->deferSynchronous = late;
                HRESULT result = S_OK;
                if (choose) result = f.choose();
                else publish();
                host->deferSynchronous = false;
                if (late) interrupt();
                const auto callbacks = host->flush();
                f.m->document = previous;
                host->queryFlags = {};
                host->afterRead = {};
                host->beforeInsertionQuery = {};
                doc.afterDocumentStart = {};
                doc.onRangeRead = {};
                const bool published = !choose && f.m->element;
                const bool applied = choose && doc.value == original + suffix;
                const bool unchanged = !doc.textWrites && !doc.selectionAttempts &&
                    doc.value == original && doc.cursor == cursor;
                const bool positive = (choose ? applied && SUCCEEDED(result) && doc.textWrites == 1 :
                    published && f.first() == suffix && unchanged);
                const bool ok = fired != normal && !extra && (normal ? positive && reads == 4 :
                    unchanged && !published) && (!late || (callbacks.size() == 1 && FAILED(callbacks[0])));
                ++cases;
                failures += !ok;
                std::cout << "kind=" << kind << " choose=" << choose << " slot=" << slot
                          << " change=" << change << " fired=" << fired << " denied=" << denied
                          << " reads=" << reads << " extra=" << extra << " published=" << published
                          << " applied=" << applied << " writes=" << doc.textWrites
                          << " moves=" << doc.selectionAttempts << " callbacks=" << callbacks.size()
                          << " ok=" << ok << std::endl;
            };
            probe(-1, "normal");
            if (!choose) probe(-1, "late");
            for (int slot = 0; slot <= 5; ++slot) {
                for (const auto* change : {"focus", "readonly", "loading", "status", "partial",
                                           "denied", "scope", "notice"}) probe(slot, change);
                if (choose) probe(slot, "lock");
            }
        }
    }
    std::cout << "cases=" << cases << " failures=" << failures << std::endl;
    return failures ? 1 : 0;
}

// Exercise the production saved-phrase path using the same synthetic document,
// per-test store and explicit-click contract as the default suite.
static int savedPhraseChecks() {
    using wangshu::phrase_association::suggest;
    const std::vector<std::wstring> phrases{
        L"hello wonderful world", L"won't forget", L"don't worry", L"你好世界",
        L"hello whole team", L"明天上午开会", L"上午好", L"再见", L"你好呀"
    };
    auto probe = [&](const char* label, std::wstring before, std::wstring after,
                     std::wstring expected = {}) {
        test(label, [&] {
            auto result = suggest(before + after, before.size(), phrases);
            expect(expected.empty() ? !result : result && *result == expected);
        });
    };
    probe("suffix in a sentence", L"I said he", L"", L"llo");
    probe("word start after punctuation", L"Now,HE", L"", L"LLO");
    probe("word start on a new line", L"https://x.y\nhe", L"", L"llo");
    probe("apostrophe belongs to word", L"I won'", L"", L"t");
    probe("word including apostrophe", L"do", L"", L"n't");
    probe("next word after contraction", L"We don't ", L"!", L"worry");
    probe("prefer the longest matching prefix", L"Well hello wo", L"", L"nderful");
    probe("case folded next word", L"HELLO ", L"", L"WONDERFUL");
    probe("Chinese saved suffix after text", L"他说你好", L"", L"世界");
    probe("Chinese prefer longer match", L"明天上午", L"", L"开会");
    probe("Chinese separated suffix", L"你好", L"，请进", L"世界");
    probe("same length retains saved order", L"你好", L"", L"世界");
    probe("middle of sentence after clear boundary", L"Please he", L" there", L"llo");
    probe("no one Han trigger", L"你", L"");
    probe("no one letter trigger", L"h", L"");
    probe("no crossing line", L"hello\n", L"");
    probe("complete word awaits explicit space", L"hello", L"");
    probe("no mid-token rewrite", L"he", L"lp");
    probe("no URL token", L"https://he", L"");
    probe("no mail", L"office@he", L"");
    probe("no programming context", L"call(x, he", L" ");
    probe("no dot in active token", L"file.he", L"");
    probe("no terminal filename extension", L"he", L".txt");
    probe("no split English word", L"the", L"");
    probe("no split Chinese word in the middle", L"他说你好", L"，请进");
    probe("no split after apostrophe", L"d'he", L"");
    probe("no split after combining mark", L"a\u0301he", L"");
    probe("right already has word", L"he", L", HELLO!");
    probe("right already has suffix", L"你好", L" … 世界");
    probe("right already has full phrase", L"你好", L"。你好世界");
    probe("right still has combining mark", L"he", L"\u0301");
    probe("unknown right boundary", L"he", L"\u200d");
    probe("overlong document", std::wstring(1023, L' ') + L"he", L"");
    test("reject overlong output and malformed saved words", [&] {
        expect(!suggest(L"he", 2, {std::wstring(L"he") + std::wstring(33, L'a'),
                                     L"he''ll", L"he  he", L"he\nhello", L"he\tllo"}));
    });
    test("reject bad caret and oversize store", [&] {
        expect(!suggest(L"he", 3, {L"hello"}));
        expect(!suggest(L"he", 2, std::vector<std::wstring>(2001, L"hello")));
    });
    test("supplementary Han needs two characters, not two code units", [] {
        const std::wstring one = L"\U00020000", two = one + L"好";
        const std::vector<std::wstring> saved{two + L"世界"};
        expect(!suggest(one, one.size(), saved));
        expect(suggest(two, two.size(), saved) == L"世界");
        expect(!suggest(one + L"好", 1, saved));
    });
    test("no repeating the last part of a finished phrase", [] {
        expect(!suggest(L"你好你好", 4, {L"你好你好"}));
    });
    test("blocked long match cannot fall back to a short one", [] {
        for (const std::vector<std::wstring> values : {
                std::vector<std::wstring>{L"world", L"hello wonderful"},
                std::vector<std::wstring>{L"hello wonderful", L"world"}}) {
            expect(!suggest(L"hello wo wonderful", 8, values));
        }
    });
    auto middle = [](Fixture& f) {
        f.enabled();
        f.text(L"Please he there");
        f.c->doc.cursor = 9;
        f.release();
        expect(f.first() == L"llo" && f.c->doc.textWrites == 0);
    };
    test("TSF appends at caret without touching the rest", [&] {
        Fixture f;
        middle(f);
        expect(SUCCEEDED(f.choose()) && f.c->doc.value == L"Please hello there" &&
               f.c->doc.cursor == 12 && f.c->doc.textWrites == 1);
    });
    test("TSF Chinese preserves right side", [] {
        Fixture f;
        f.enabled();
        f.text(L"你好，请进");
        f.c->doc.cursor = 2;
        f.release();
        expect(f.first() == L"世界" && SUCCEEDED(f.choose()) &&
               f.c->doc.value == L"你好世界，请进" && f.c->doc.cursor == 4 &&
               f.c->doc.textWrites == 1);
    });
    test("TSF stale right side rejects deferred choice", [&] {
        Fixture f;
        middle(f);
        f.c->deferred = true;
        expect(SUCCEEDED(f.choose()));
        f.c->doc.value = L"Please he now";
        f.c->flush();
        expect(f.c->doc.textWrites == 0 && f.c->doc.value == L"Please he now");
    });
    test("TSF changed personal revision rejects deferred choice", [&] {
        Fixture f;
        middle(f);
        f.c->deferred = true;
        expect(SUCCEEDED(f.choose()));
        auto current = f.store->readFresh();
        f.store->modify(current.revision, [](wangshu::PersonalData& data) {
            data.phrases[1].text = "help";
        });
        f.c->flush();
        expect(f.c->doc.textWrites == 0 && f.c->doc.value == L"Please he there");
    });
    test("TSF cursor predictions off cannot publish on movement", [] {
        Fixture f;
        f.enabled();
        f.cursorPredictions(false);
        f.c->doc.noRead = true;
        f.release();
        expect(!f.m->element && f.c->doc.textWrites == 0);
    });
    test("TSF numeric off skips personal prediction", [] {
        Fixture f;
        f.enabled();
        f.numeric(false);
        WindowsPersonalTestAccess::math(f.s);
        f.release();
        expect(!f.m->element && f.c->doc.textWrites == 0);
    });
    test("TSF numeric on may suggest a saved phrase", [] {
        Fixture f;
        f.enabled();
        f.numeric();
        WindowsPersonalTestAccess::math(f.s);
        f.release();
        expect(f.first() == L"llo" && SUCCEEDED(f.choose()) && f.c->doc.value == L"hello");
    });
    test("TSF changing numeric preference invalidates phrase", [] {
        Fixture f;
        f.enabled();
        f.numeric();
        WindowsPersonalTestAccess::math(f.s);
        f.release();
        expect(f.first() == L"llo");
        f.numeric(false);
        expect(FAILED(f.choose()) && f.c->doc.textWrites == 0);
    });
    test("TSF turning off predictions keeps exact calculation", [] {
        Fixture f;
        f.enabled();
        f.numeric(false);
        WindowsPersonalTestAccess::math(f.s);
        f.text(L"1+2=");
        f.release();
        expect(f.first() == L"3" && f.c->doc.textWrites == 0);
    });
    test("saved-phrase fixtures released", [] { expect(objectCount == 0); });
    std::cout << "SAVED " << passed << " passed " << failed << " failed" << std::endl;
    return failed ? 1 : 0;
}

int main(int argc,char** argv){
 if(argc==2&&std::string(argv[1])=="--saved-phrases")return savedPhraseChecks();
 if(argc==2&&std::string(argv[1])=="--candidate-access")return candidateAccessChecks();
 if(argc==2&&std::string(argv[1])=="--selection-queue")return selectedQueueSuite();
 if(argc==2&&std::string(argv[1])=="--selection-read")return selectionReadSuite();
 if(argc==2&&std::string(argv[1])=="--selected-notices")return selectedNoticeSuite();
 if(argc==2&&std::string(argv[1])=="--selected-nested")return selectedNestedSuite();
 if(argc==2&&std::string(argv[1])=="--suggestion-during-notice")return suggestionDuringNoticeSuite();
 if(argc==2&&std::string(argv[1])=="--suggestion-pending")return suggestionPendingSuite();
 if(argc==2&&std::string(argv[1])=="--suggestion-owner")return suggestionOwnerSuite();
 if(argc==2&&std::string(argv[1])=="--suggestion-probe")return suggestionProbe64();
 if(argc==2&&std::string(argv[1])=="--interrupted-scope")return interruptedScopeSuite();
 if(argc==2&&std::string(argv[1])=="--interrupted-binding")return interruptedBindingSuite();
 if(argc==2&&std::string(argv[1])=="--voice-unknown-scope")return voiceUnknownScopeSuite();
 if(argc==2&&std::string(argv[1])=="--voice-scope-notices")return voiceScopeNoticeSuite();
 if(argc==2&&std::string(argv[1])=="--voice-bind-notices")return voiceBindNoticeSuite();
 if(argc==2&&std::string(argv[1])=="--incomplete-edit")return incompleteEditSuite();
 if(argc==2&&std::string(argv[1])=="--repeat-key")return repeatKeySuite();
 if(argc==2&&std::string(argv[1])=="--ordered-keys")return orderedKeysSuite();
 if(argc==2&&std::string(argv[1])=="--caps-order"){
     int result=0;
     for (auto pattern : {CapsPattern::Action,CapsPattern::Letter,CapsPattern::Unstable}) {
         std::cout<<"CAPS "<<(pattern==CapsPattern::Action?"action":
             pattern==CapsPattern::Letter?"letter":"unstable")<<std::endl;
         result|=orderedKeysSuite(pattern);
     }
     return result;
 }
 if(argc==2&&std::string(argv[1])=="--late-key")return lateKeySuite();
 if(argc==2&&std::string(argv[1])=="--input-dispatch")return inputDispatchSuite();
 if(argc==2&&std::string(argv[1])=="--voice-reentry")return voiceReentrySuite();
 if(argc==2&&std::string(argv[1])=="--voice-confirm-claim")return voiceConfirmClaimSuite();
 if(argc==2&&std::string(argv[1])=="--voice-ranges")return voiceRangeSuite();
 if(argc==2&&std::string(argv[1])=="--voice-endpoint")return voiceEndpointSuite();
 if(argc==2&&std::string(argv[1])=="--voice-undo-scope")return voiceUndoScopeSuite();
 if(argc==2&&std::string(argv[1])=="--late-candidate")return lateCandidateSuite();
 if(argc==2&&std::string(argv[1])=="--builtin")return builtinSuite();
 if(argc==2&&std::string(argv[1])=="--preparation")return preparationSuite();
 if(argc==2&&std::string(argv[1])=="--enhancement")return enhancementSuite();
#ifdef WANGSHU_NEXT_WORD_DEV
 if(argc==2&&std::string(argv[1])=="--bundled-model")return bundledModelSuite();
#endif
 if(argc!=1)return 2;
 checkScopeNotifications();
 nextAfterChoiceChecks();
 test("default off creates no candidate",[]{Fixture f;f.release();expect(!f.m->element&&f.c->doc.value==L"he");});
 test("explicit setting enables English suffix",[]{Fixture f;f.enabled();f.release();expect(f.first()==L"llo"&&f.c->doc.value==L"he");});
 test("explicit TSF choice appends",[]{Fixture f;f.enabled();f.release();expect(SUCCEEDED(f.choose())&&f.c->doc.value==L"hello");});
 test("Chinese saved phrase remainder",[]{Fixture f;f.enabled();f.text(L"你好");f.release();expect(f.first()==L"世界"&&SUCCEEDED(f.choose())&&f.c->doc.value==L"你好世界");});
 test("English uppercase suffix",[]{Fixture f;f.enabled();f.text(L"HE");f.release();expect(f.first()==L"LLO");});
 test("English next word after space",[]{Fixture f;f.enabled();f.text(L"hello ");f.release();expect(f.first()==L"wonderful");});
 test("one letter does not trigger",[]{Fixture f;f.enabled();f.text(L"h");f.release();expect(!f.m->element);});
 test("middle caret does not trigger",[]{Fixture f;f.enabled();f.text(L"hello");f.c->doc.cursor=2;f.release();expect(!f.m->element);});
 test("password no preview",[]{Fixture f;f.enabled();f.c->scope=IS_PASSWORD;f.c->doc.noRead=true;f.release();expect(!f.m->element);});
 test("temporary no-learn no preview",[]{Fixture f;f.enabled();WindowsPersonalTestAccess::pause(f.s);f.release();expect(!f.m->element);});
 test("setting change rejects old selection",[]{Fixture f;f.enabled();f.release();f.enabled(false);expect(FAILED(f.choose())&&f.c->doc.value==L"he");});
 test("phrase change rejects old selection",[]{Fixture f;f.enabled();f.release();auto old=f.store->readFresh();f.store->modify(old.revision,[](wangshu::PersonalData& d){d.phrases[1].text="help";});expect(FAILED(f.choose())&&f.c->doc.value==L"he");});
 test("async caret change rejects",[]{Fixture f;f.enabled();f.release();f.c->deferred=true;expect(SUCCEEDED(f.choose()));f.c->doc.cursor=1;auto result=f.c->flush();expect(result.size()==1&&FAILED(result[0])&&f.c->doc.value==L"he");});
 test("focus loss rejects queued choice",[]{Fixture f;f.enabled();f.release();f.c->deferred=true;expect(SUCCEEDED(f.choose()));f.s->OnSetFocus(FALSE);auto result=f.c->flush();expect(result.size()==1&&FAILED(result[0])&&f.c->doc.value==L"he");});
 test("Space and Enter do not select association",[]{Fixture f;f.enabled();f.release();BOOL eaten=TRUE;scriptedTestKeyDown(f.s,f.c,VK_SPACE,&eaten);expect(!eaten&&f.c->doc.value==L"he");f.release();scriptedTestKeyDown(f.s,f.c,VK_RETURN,&eaten);expect(!eaten&&f.c->doc.value==L"he");});
 selectionNotificationChecks();
 voiceEditNotificationChecks();
 test("fixture releases COM objects",[]{expect(objectCount==0);});
 std::cout<<"RESULT "<<passed<<" passed, "<<failed<<" failed; production Windows PE/mock TSF, no real device"<<std::endl;return failed?1:0;
}
