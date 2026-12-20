// Generated speech only; actual production TSF with a complete, mutable text-store fixture.
#define main unused_tsf_baseline
#include "../tests/tsf_edit_test.cpp"
#undef main
#include <functional>
static int passed=0,failed=0;
static void test(const char* name,const std::function<void()>& fn){try{fn();++passed;std::cout<<"PASS "<<name<<std::endl;}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<" :: "<<e.what()<<std::endl;}}
static void expect(bool ok){if(!ok)throw std::runtime_error("guard/host preservation assertion");}
struct Fixture {
 TextService* s=new TextService;Manager* m=new Manager;Context* c=new Context;
 Fixture(){moduleHandle=GetModuleHandleW(nullptr);m->supportsUI=true;m->document=new DocumentManager(c);c->documentManager=m->document;expect(SUCCEEDED(s->Activate(m,203)));}
 ~Fixture(){c->flush();s->Deactivate();s->Release();c->Release();m->Release();}
 void stage(){TextServiceTestAccess::stageVoice(s,c,"speech");}
 bool enter(){BOOL eat=FALSE;s->OnKeyDown(c,VK_RETURN,0,&eat);return eat;}
 void unchanged(){auto text=c->doc.value;auto cursor=c->doc.cursor;auto end=c->doc.selectionEnd;enter();expect(c->doc.value==text&&c->doc.cursor==cursor&&c->doc.selectionEnd==end);}
};
static void waitForPreview(Fixture& fixture,const std::filesystem::path& folder){
 expect(TextServiceTestAccess::beginVoicePreviewFixture(fixture.s,fixture.c,folder));
 const auto deadline=GetTickCount64()+5000;
 while(TextServiceTestAccess::voicePreview(fixture.s)!=L"你好"&&GetTickCount64()<deadline){
  TextServiceTestAccess::voiceTick(fixture.s);
  Sleep(10);
 }
 expect(TextServiceTestAccess::voicePreview(fixture.s)==L"你好");
}
static void livePreviewSuite(const std::filesystem::path& folder){
 test("live preview belongs to the speech session; modifier down and repeats do not finalize",[&]{
  Fixture f;waitForPreview(f,folder);
  expect(!f.m->element&&!TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.value==L"beforeafter");
  ScriptedKeyboardState chord(true,true);BOOL eat=TRUE;
  expect(SUCCEEDED(f.s->OnTestKeyDown(f.c,VK_CONTROL,0,&eat))&&!eat);
  expect(SUCCEEDED(f.s->OnTestKeyDown(f.c,VK_SHIFT,0,&eat))&&!eat);
  expect(SUCCEEDED(f.s->OnTestKeyDown(f.c,'V',0x40000000,&eat))&&eat);
  expect(SUCCEEDED(f.s->OnKeyDown(f.c,'V',0x40000000,&eat))&&eat);
  expect(TextServiceTestAccess::voicePreview(f.s)==L"你好");
  expect(SUCCEEDED(f.s->OnTestKeyDown(f.c,'V',0,&eat))&&eat);
  expect(SUCCEEDED(f.s->OnKeyDown(f.c,'V',0,&eat))&&eat);
  expect(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::Finishing);
  expect(TextServiceTestAccess::voicePreview(f.s).empty());
  const auto deadline=GetTickCount64()+5000;
  while(!TextServiceTestAccess::hasVoice(f.s)&&GetTickCount64()<deadline){
   TextServiceTestAccess::voiceTick(f.s);Sleep(10);
  }
  expect(TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.value==L"beforeafter");
  expect(f.enter()&&f.c->doc.value==L"beforefinishedafter");
  f.unchanged();
 });
 test("Escape consumes cancellation and clears uncommitted preview",[&]{
  Fixture f;waitForPreview(f,folder);BOOL eat=FALSE;
  expect(SUCCEEDED(scriptedTestKeyDown(f.s,f.c,VK_ESCAPE,&eat))&&eat);
  expect(SUCCEEDED(scriptedKeyDown(f.s,f.c,VK_ESCAPE,&eat))&&eat);
  TextServiceTestAccess::voiceTick(f.s);
  expect(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::Idle&&
         TextServiceTestAccess::voicePreview(f.s).empty()&&!TextServiceTestAccess::recovery(f.s)&&
         f.c->doc.value==L"beforeafter");
 });
 test("new top context erases partial and has no speech candidate or recovery",[&]{
  Fixture f;waitForPreview(f,folder);
  auto other=new Context;drop(f.m->document);f.m->document=new DocumentManager(other);
  f.s->OnPushContext(other);
  TextServiceTestAccess::voiceTick(f.s);
  expect(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::Idle&&
         TextServiceTestAccess::voicePreview(f.s).empty()&&!TextServiceTestAccess::recovery(f.s)&&
         f.c->doc.value==L"beforeafter"&&other->doc.value==L"beforeafter");
  other->Release();
 });
 test("private scope transition discards partial and stops the synthetic child",[&]{
  Fixture f;waitForPreview(f,folder);f.c->scope=IS_PASSWORD;
  TextServiceTestAccess::voiceTick(f.s);
  expect(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::Idle&&
         TextServiceTestAccess::voicePreview(f.s).empty()&&!TextServiceTestAccess::hasVoice(f.s)&&
         !TextServiceTestAccess::recovery(f.s)&&f.c->doc.value==L"beforeafter");
 });
}
static void waitForExitState(Fixture& f,const std::filesystem::path& folder,const wchar_t* mode){
 expect(TextServiceTestAccess::beginVoicePreviewFixture(f.s,f.c,folder,mode));
 auto deadline=GetTickCount64()+3000;
 while(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::Starting&&GetTickCount64()<deadline){
  TextServiceTestAccess::voiceTick(f.s);Sleep(5);
 }
 expect(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::Recording);
 ScriptedKeyboardState chord(true,true);BOOL eat=FALSE;
 expect(SUCCEEDED(f.s->OnTestKeyDown(f.c,'V',0,&eat))&&eat);
 expect(SUCCEEDED(f.s->OnKeyDown(f.c,'V',0,&eat))&&eat);
 deadline=GetTickCount64()+3000;
 while(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::Finishing&&GetTickCount64()<deadline){
  TextServiceTestAccess::voiceTick(f.s);Sleep(5);
 }
 expect(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::WaitingForExit);
}
static void exitConfirmationSuite(const std::filesystem::path& folder){
 test("helper RESULT cannot become a review before confirmed normal exit",[&]{
  Fixture f;waitForExitState(f,folder,L"--late-exit");
  expect(!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s)&&f.c->doc.textWrites==0);
  const auto deadline=GetTickCount64()+5000;
  while(!TextServiceTestAccess::hasVoice(f.s)&&GetTickCount64()<deadline){
   TextServiceTestAccess::voiceTick(f.s);Sleep(10);
  }
  expect(TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.textWrites==0);
  expect(f.enter()&&f.c->doc.value==L"beforepending-exitafter"&&f.c->doc.textWrites==1);
 });
 test("failed child exit does not create a review or recovery",[&]{
  Fixture f;waitForExitState(f,folder,L"--error-exit");
  const auto deadline=GetTickCount64()+3000;
  while(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::WaitingForExit&&GetTickCount64()<deadline){
   TextServiceTestAccess::voiceTick(f.s);Sleep(10);
  }
  expect(TextServiceTestAccess::voiceProcessState(f.s)==VoiceProcess::Idle&&
         !TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s)&&f.c->doc.textWrites==0);
 });
 test("new top context discards RESULT still awaiting child exit",[&]{
  Fixture f;waitForExitState(f,folder,L"--late-exit");
  auto other=new Context;drop(f.m->document);f.m->document=new DocumentManager(other);
  f.s->OnPushContext(other);
  const auto deadline=GetTickCount64()+1700;
  while(GetTickCount64()<deadline){TextServiceTestAccess::voiceTick(f.s);Sleep(10);}
  expect(!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s)&&
         f.c->doc.textWrites==0&&other->doc.textWrites==0);
  other->Release();
 });
}
static bool claimUndo(Fixture& fixture,LPARAM message=0){
 ScriptedKeyboardState chord(true,true);BOOL eat=FALSE;
 expect(SUCCEEDED(fixture.s->OnTestKeyDown(fixture.c,'Z',message,&eat)));
 return eat!=FALSE;
}
static bool dispatchUndo(Fixture& fixture,ITfContext* target,LPARAM message=0){
 ScriptedKeyboardState chord(true,true);BOOL eat=FALSE;
 expect(SUCCEEDED(fixture.s->OnKeyDown(target,'Z',message,&eat)));
 return eat!=FALSE;
}
static void voiceUndoSuite(){
 test("a later ordinary edit cannot be undone as speech",[]{
  bool safe=true;
  for(const std::string phase:{"ready","claimed","lock","status","scope"}){
   int last=0;
   for(const std::string mode:{"normal","same","different","applied-error"}){
    Fixture f;
    f.stage();
    expect(f.enter()&&TextServiceTestAccess::canUndoSpeech(f.s));
    auto& doc=f.c->doc;
    const bool normal=mode=="normal";
    const bool early=phase=="ready"||phase=="claimed";
    const std::string text=mode=="different"?"newtxt":"speech";
    const auto expected=mode=="different"?L"beforenewtxtafter":L"beforespeechafter";
    bool fired=false,inside=false,accepted=false;
    int hits=0,lateReads=0;
    const int attempts=doc.textAttempts, moves=doc.selectionAttempts;
    auto replace=[&]{
     fired=inside=true;
     // Same field, length and final caret. The new edit owns the replacement.
     doc.cursor=6;
     doc.selectionEnd=12;
     doc.writeThenFail=mode=="applied-error";
     accepted=TextServiceTestAccess::commitNow(f.s,f.c,text);
     doc.writeThenFail=false;
     doc.cursor=12;
     doc.selectionEnd=-1;
     inside=false;
    };
    if(phase=="ready"&&!normal)replace();
    const bool claimed=claimUndo(f,7);
    if(phase=="claimed"&&!normal)replace();
    auto invoke=[&]{
     if(inside||fired||!f.c->writeClient||doc.textAttempts!=attempts||++hits!=last)return;
     replace();
    };
    std::function<void()> status;
    status=[&]{invoke();f.c->onStatus=status;};
    if(phase=="lock")f.c->onLockQuery=invoke;
    if(phase=="scope")f.c->onInputScope=invoke;
    if(phase=="status")f.c->onStatus=status;
    doc.onRangeRead=[&](LONG,LONG){if(fired&&!inside)++lateReads;};
    const bool consumed=claimed&&dispatchUndo(f,f.c,7);
    f.c->onStatus={};
    f.c->onInputScope={};
    f.c->onLockQuery={};
    doc.onRangeRead={};
    if(normal)last=hits;
    const int writes=doc.textAttempts-attempts, selections=doc.selectionAttempts-moves;
    const bool kept=doc.value==expected&&doc.cursor==12&&doc.selectionEnd==-1;
    const bool route=phase=="ready"&&!normal?!claimed:consumed;
    const bool intact=normal?((early||last>0)&&doc.value==L"beforeafter"&&doc.cursor==6):
     (fired&&accepted==(mode!="applied-error")&&kept&&!lateReads&&selections==(accepted?1:0));
    const bool retired=!TextServiceTestAccess::canUndoSpeech(f.s);
    BOOL eaten=FALSE;
    f.s->OnKeyUp(f.c,'Z',7,&eaten);
    const auto baseline=doc.value;
    const auto anchor=doc.cursor;
    const bool fresh=TextServiceTestAccess::stageVoice(f.s,f.c,"new")&&f.enter()&&
     claimUndo(f,8)&&dispatchUndo(f,f.c,8)&&doc.value==baseline&&doc.cursor==anchor;
    const bool ok=route&&intact&&retired&&writes==1&&fresh;
    std::cout<<"VOICE_OWNER phase="<<phase<<" mode="<<mode<<" last="<<last
             <<" fired="<<fired<<" accepted="<<accepted<<" claimed="<<claimed
             <<" consumed="<<consumed<<" attempts="<<writes<<" moves="<<selections
             <<" later="<<lateReads<<" kept="<<kept<<" fresh="<<fresh<<" ok="<<ok<<"\n";
    safe&=ok;
   }
  }
  expect(safe);
 });
 test("voice undo removes only the latest confirmed UTF-16 insertion",[]{
  Fixture f;f.c->doc.value=L"语音原有语音";f.c->doc.cursor=4;
  expect(TextServiceTestAccess::stageVoice(f.s,f.c,u8"语音🎈")&&f.enter());
  expect(f.c->doc.value==L"语音原有语音🎈语音"&&TextServiceTestAccess::canUndoSpeech(f.s));
  expect(claimUndo(f)&&dispatchUndo(f,f.c)&&f.c->doc.value==L"语音原有语音"&&f.c->doc.cursor==4);
  expect(claimUndo(f,0x40000000)&&dispatchUndo(f,f.c,0x40000000));
  expect(!claimUndo(f)&&f.c->doc.textWrites==2);
 });
 test("mouse or programmatic selection and document changes refuse voice undo",[]{
  for(int scenario:{0,1,2}){
   Fixture f;f.stage();expect(f.enter()&&TextServiceTestAccess::canUndoSpeech(f.s));
   if(scenario==0)f.c->doc.cursor=1;
   if(scenario==1)f.c->doc.selectionEnd=2;
   if(scenario==2)f.c->doc.value[0]=L'X';
   const auto before=f.c->doc.value;
   expect(claimUndo(f)&&dispatchUndo(f,f.c)&&f.c->doc.value==before&&f.c->doc.textWrites==1);
  }
 });
 test("voice undo claimed in first field cannot dispatch in second",[]{
  Fixture f;f.stage();expect(f.enter()&&claimUndo(f));
  auto other=new Context;drop(f.m->document);f.m->document=new DocumentManager(other);
  f.s->OnSetFocus(FALSE);
  expect(dispatchUndo(f,other)&&other->doc.textWrites==0&&f.c->doc.textWrites==1);
  other->Release();
 });
 test("duplicate preflight and late dispatch cannot undo a newer voice write",[]{
  Fixture f;f.stage();expect(f.enter()&&claimUndo(f,4));
  f.s->OnSetFocus(FALSE);
  expect(TextServiceTestAccess::stageVoice(f.s,f.c,"new")&&f.enter());
  const auto newer=f.c->doc.value;
  expect(TextServiceTestAccess::canUndoSpeech(f.s)&&claimUndo(f,4)&&dispatchUndo(f,f.c,4));
  expect(f.c->doc.value==newer&&f.c->doc.textWrites==2&&TextServiceTestAccess::canUndoSpeech(f.s));
  expect(claimUndo(f,5)&&dispatchUndo(f,f.c,5)&&f.c->doc.value==L"beforespeechafter"&&f.c->doc.textWrites==3);
 });
 test("password transition refuses undo before reading any document text",[]{
  Fixture f;f.stage();expect(f.enter());
  const auto reads=f.c->fullReads;
  f.c->scope=IS_PASSWORD;
  expect(claimUndo(f)&&dispatchUndo(f,f.c)&&f.c->doc.textWrites==1&&f.c->fullReads==reads);
 });
 test("ambiguous undo write consumes the command without retry",[]{
  Fixture f;f.stage();expect(f.enter());f.c->doc.writeThenFail=true;
  expect(claimUndo(f)&&dispatchUndo(f,f.c)&&f.c->doc.value==L"beforeafter"&&f.c->doc.textWrites==2);
  expect(!claimUndo(f)&&!TextServiceTestAccess::canUndoSpeech(f.s));
 });
 test("host refusing caret placement suppresses possible voice undo",[]{
  Fixture f;f.stage();f.c->doc.denySelection=true;
  expect(f.enter()&&f.c->doc.value==L"beforespeechafter"&&!TextServiceTestAccess::canUndoSpeech(f.s));
 });
 test("only modifier keys preserve the shortcut until another text action",[]{
  Fixture f;f.stage();expect(f.enter());BOOL eat=TRUE;
  expect(SUCCEEDED(scriptedTestKeyDown(f.s,f.c,VK_SHIFT,&eat))&&!eat);
  expect(TextServiceTestAccess::canUndoSpeech(f.s));
  expect(SUCCEEDED(scriptedTestKeyDown(f.s,f.c,'N',&eat))&&eat);
  expect(!claimUndo(f)&&f.c->doc.value==L"beforespeechafter");
 });
}
static void formatSuite(const std::filesystem::path& folder){
 using Mode=wangshu::voice_format::Mode;
 test("bounded Windows number formatting matches Android reference pairs",[]{
  const std::wstring ambiguous=L"一点点，下午三点五分，一百二个，一万二个，二〇二三年二月二十九日，编号为零九号，型号A三米，001个";
  const std::wstring prose=L"他说等一等。已经看过了吗？";
  const std::pair<std::wstring,std::wstring> examples[]={
   {L"二〇二四年二月二十九日，称了两千零六克。",L"2024年2月29日，称了2006克。"},
   {L"序列号为〇〇四五，备件二十个。",L"序列号为0045，备件20个。"},
   {L"仓库里有两百零七个零件，缺口为零点五毫米。",L"仓库里有207个零件，缺口为0.5毫米。"},
   {L"它值一亿零五万元，另付十二点五元。",L"它值100050000元，另付12.5元。"},
   {L"包裹十二千克，样品两千零六克。",L"包裹12千克，样品2006克。"},
   {L"二〇二六年零二月零九日，增长百分之三点五。",L"2026年2月9日，增长3.5%。"},
   {L"规格是百分之三点五公斤，编号X_二〇二六年二月九日。",
    L"规格是百分之三点五公斤，编号X_二〇二六年二月九日。"},
   {L"编号 A_三米；旧值-负三摄氏度。",L"编号 A_三米；旧值-负三摄氏度。"},
   {L"差值为负两点五英里，编号 A_三英里。",L"差值为-2.5英里，编号 A_三英里。"},
   {L"建于一九八四年，编号一九八四年",L"建于1984年，编号一九八四年"},
   {L"步行一点五到两英里，气温在负三至两摄氏度。",L"步行1.5到2英里，气温在-3至2摄氏度。"},
   {L"张三到五公里外接人，周二到三公里外集合。",L"张三到5公里外接人，周二到3公里外集合。"},
   {L"直到一九八四年二月三十日；百分之六英里。",L"直到一九八四年二月三十日；百分之六英里。"},
   {L"比分为二十一比二十，球队连胜十五场的纪录。",L"比分为21比20，球队连胜15场的纪录。"},
   {L"比例为三比二，比分零三比二。提到连胜十五场地。",L"比例为三比二，比分零三比二。提到连胜十五场地。"},
   {L"资料名二〇二七年六月六日.pdf，实际日期二〇二七年六月六日。",
    L"资料名二〇二七年六月六日.pdf，实际日期2027年6月6日。"},
   {L"版本Ｖ百分之三点二，正文中写百分之三点二。",
    L"版本Ｖ百分之三点二，正文中写3.2%。"},
   {L"截止二〇二七年六月六日9点，版本是百分之五-v1，实际提高百分之五。",
    L"截止2027年6月6日9点，版本是百分之五-v1，实际提高5%。"},
   {L"培训日期为二〇二七年六月六日-8日。允许误差百分之零点一-0.5%。",
    L"培训日期为2027年6月6日-8日。允许误差0.1%-0.5%。"},
   {L"文件名是二〇二七年六月六日-8日.txt。文件名百分之五-8%.tsv。",
    L"文件名是二〇二七年六月六日-8日.txt。文件名百分之五-8%.tsv。"},
   {L"查询参数是二〇二七年六月六日?key=done。下次 sync 定在二〇二七年二月十号?OK, then.",
    L"查询参数是二〇二七年六月六日?key=done。下次 sync 定在2027年2月10号?OK, then."},
   {ambiguous,ambiguous},{prose,prose}};
  for(const auto& entry:examples)expect(wangshu::voice_format::numbers(entry.first)==entry.second);
 });
 test("format setting survives reopen, remains independent from math panel and binds per recording",[&]{
  const auto path=(folder/L"voice-format-personal.json").wstring();
  wangshu::WindowsPersonalStore store(path);
  auto base=store.readLearningFresh();
  expect(base.data.speechFormat==Mode::Raw);
  auto numbers=store.modifyLearning(base.revision,[](wangshu::LearningData& data){data.speechFormat=Mode::Numbers;});
  wangshu::WindowsPersonalStore reopened(path);
  expect(reopened.readLearningFresh().data.speechFormat==Mode::Numbers);
  Fixture numeric;expect(TextServiceTestAccess::beginVoice(numeric.s,numeric.c));
  TextServiceTestAccess::mathPanel(numeric.s,true);
  TextServiceTestAccess::loadSpeechFormat(numeric.s,path);
  auto math=reopened.modifyLearning(numbers.revision,[](wangshu::LearningData& data){data.speechFormat=Mode::Math;});
  const std::string datedRatio=u8"两千克，根号。二〇二六年零二月零九日，增长百分之三点五。比分三比二，连胜五场。建于一九八四年，步行六英里。";
  TextServiceTestAccess::recognizeSpeech(numeric.s,datedRatio);
  expect(numeric.enter()&&numeric.c->doc.value==L"before2千克，根号。2026年2月9日，增长3.5%。比分3比2，连胜5场。建于1984年，步行6英里。after");
  Fixture maths;expect(TextServiceTestAccess::beginVoice(maths.s,maths.c));
  TextServiceTestAccess::loadSpeechFormat(maths.s,path);
  const std::string spoken=u8"根号。比分三比二。";
  TextServiceTestAccess::recognizeSpeech(maths.s,spoken);
  expect(maths.enter()&&maths.c->doc.value==L"before√。比分三比二。after");
  auto raw=reopened.modifyLearning(math.revision,[](wangshu::LearningData& data){data.speechFormat=Mode::Raw;});
  expect(raw.revision!=base.revision&&
         wangshu::WindowsPersonalStore::readExternal(reopened.learningPath())==base.data.serialize());
  Fixture original;expect(TextServiceTestAccess::beginVoice(original.s,original.c));
  TextServiceTestAccess::mathPanel(original.s,true);
  TextServiceTestAccess::loadSpeechFormat(original.s,path);
  TextServiceTestAccess::recognizeSpeech(original.s,datedRatio);
  expect(original.enter()&&original.c->doc.value==L"before两千克，根号。二〇二六年零二月零九日，增长百分之三点五。比分三比二，连胜五场。建于一九八四年，步行六英里。after");
 });
}
// Exercise the real popup handler without sending input to a desktop window.
struct WindowsPersonalTestAccess {
    static void learningTick(TextService* service) {
        service->learningTimerActive=true;
        TextService::WindowProc(service->popup,WM_TIMER,LearningTimer,0);
        service->learningTimerActive=false;
    }
    static void openClipboard(TextService* service,ITfContext* context,
                              const std::shared_ptr<wangshu::ClipboardStore>& history) {
        service->clipboardStore=history;
        service->startClipboard(context);
    }
    static HWND popup(TextService* service) { return service->popup; }
    static void mouse(HWND window, UINT message, int y=56) {
        TextService::WindowProc(window,message,0,MAKELPARAM(20,y));
    }
};

static void speechPointerSuite() {
    using Access=WindowsPersonalTestAccess;
    auto paint=[](Fixture& f) {
        HWND window=Access::popup(f.s);
        expect(window&&IsWindow(window));
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
        return window;
    };
    auto key=[](Fixture& f,WPARAM value) {
        BOOL eaten=FALSE;
        expect(SUCCEEDED(scriptedTestKeyDown(f.s,f.c,value,&eaten))&&eaten);
        expect(SUCCEEDED(scriptedKeyDown(f.s,f.c,value,&eaten))&&eaten);
    };
    for (auto same : {true,false}) {
        test(same?"old press cannot accept a second identical review":
                  "old press cannot accept different speech in the same popup",[&] {
            Fixture f;
            f.m->allowOwnUI=true;
            f.stage();
            HWND window=paint(f);
            Access::mouse(window,WM_LBUTTONDOWN);
            key(f,VK_ESCAPE);
            const std::string next=same?"speech":"replacement";
            expect(TextServiceTestAccess::stageVoice(f.s,f.c,next));
            expect(paint(f)==window);
            Access::mouse(window,WM_LBUTTONUP);
            expect(f.c->doc.value==L"beforeafter"&&!f.c->doc.textAttempts&&
                !f.c->doc.selectionAttempts&&TextServiceTestAccess::hasVoice(f.s));
            Access::mouse(window,WM_LBUTTONDOWN);
            Access::mouse(window,WM_LBUTTONUP);
            expect(f.c->doc.textAttempts==1&&f.c->doc.value==L"before"+wide(next)+L"after");
        });
    }
    for (UINT cancel : {WM_CANCELMODE,WM_CAPTURECHANGED}) {
        test(cancel==WM_CANCELMODE?"cancelled speech press cannot choose pinyin":
                                  "capture change cannot redirect speech press to pinyin",[&] {
            Fixture f;
            f.m->allowOwnUI=true;
            f.stage();
            HWND window=paint(f);
            Access::mouse(window,WM_LBUTTONDOWN);
            Access::mouse(window,cancel);
            key(f,VK_ESCAPE);
            key(f,'N');
            key(f,'I');
            expect(paint(f)==window);
            const auto attempts=f.c->doc.textAttempts;
            const auto moves=f.c->doc.selectionAttempts;
            expect(f.c->doc.value==L"beforeniafter");
            Access::mouse(window,WM_LBUTTONUP);
            expect(f.c->doc.value==L"beforeniafter"&&f.c->doc.textAttempts==attempts&&
                f.c->doc.selectionAttempts==moves);
            key(f,VK_SPACE);
            expect(f.c->doc.value==L"before你after"&&f.c->doc.textAttempts==attempts+1);
        });
    }
    test("orphan or header press cannot accept speech and Enter still works",[&] {
        Fixture f;
        f.m->allowOwnUI=true;
        f.stage();
        HWND window=paint(f);
        Access::mouse(window,WM_LBUTTONUP);
        Access::mouse(window,WM_LBUTTONDOWN,18);
        Access::mouse(window,WM_LBUTTONUP);
        expect(f.c->doc.value==L"beforeafter"&&!f.c->doc.textAttempts&&!f.c->doc.selectionAttempts);
        key(f,VK_RETURN);
        expect(f.c->doc.textAttempts==1&&f.c->doc.value==L"beforespeechafter");
    });
}

static void ordinaryPointerSuite() {
    using Access=WindowsPersonalTestAccess;
    for (const std::string name : {"extend","reopen","orphan","header","row","cancel","capture",
                                   "normal","repaint","retry","second-up","timer","nested-cancel","nested-next"}) {
        const auto label="ordinary candidate gesture "+name;
        test(label.c_str(),[&] {
            Fixture f;
            f.m->allowOwnUI=true;
            auto key=[&](WPARAM value) {
                BOOL eaten=FALSE;
                expect(SUCCEEDED(scriptedTestKeyDown(f.s,f.c,value,&eaten))&&eaten);
                expect(SUCCEEDED(scriptedKeyDown(f.s,f.c,value,&eaten))&&eaten);
            };
            key('N');
            key('I');
            const auto window=Access::popup(f.s);
            auto paint=[&] {
                expect(window==Access::popup(f.s)&&IsWindow(window));
                InvalidateRect(window,nullptr,FALSE);
                UpdateWindow(window);
            };
            paint();
            const bool valid=name=="normal"||name=="repaint"||name=="retry"||name=="second-up"||name=="timer";
            if (name!="orphan") Access::mouse(window,WM_LBUTTONDOWN,name=="header"?18:name=="row"?88:56);
            if (name=="timer") Access::learningTick(f.s);
            if (name=="nested-cancel"||name=="nested-next") {
                f.c->onStatus=[&] {
                    Access::mouse(window,name=="nested-next"?WM_LBUTTONDOWN:WM_CANCELMODE);
                };
            }
            if (name=="extend") key('N');
            if (name=="reopen") { key(VK_ESCAPE);key('N');key('I'); }
            if (name=="cancel"||name=="retry") Access::mouse(window,WM_CANCELMODE);
            if (name=="capture") Access::mouse(window,WM_CAPTURECHANGED);
            if (name=="retry") Access::mouse(window,WM_LBUTTONDOWN);
            if (name=="repaint"||name=="extend"||name=="reopen") paint();
            const auto before=f.c->doc.value;
            const auto cursor=f.c->doc.cursor,selection=f.c->doc.selectionEnd;
            const auto writes=f.c->doc.textAttempts,moves=f.c->doc.selectionAttempts;
            expect(before==(name=="extend"?L"beforeninafter":L"beforeniafter"));
            Access::mouse(window,WM_LBUTTONUP);
            if (!valid) {
                expect(f.c->doc.value==before&&f.c->doc.cursor==cursor&&f.c->doc.selectionEnd==selection&&
                    f.c->doc.textAttempts==writes&&f.c->doc.selectionAttempts==moves);
                paint();
                if (name!="nested-next") Access::mouse(window,WM_LBUTTONDOWN);
                Access::mouse(window,WM_LBUTTONUP);
            }
            if (name=="second-up") Access::mouse(window,WM_LBUTTONUP);
            expect(f.c->doc.textAttempts==writes+1&&f.c->doc.value==
                (name=="extend"?L"before您after":L"before你after"));
        });
    }
}

static void interruptedPointerSuite() {
    using Access=WindowsPersonalTestAccess;
    for (const std::string mode : {"hide", "leave", "cancel", "capture", "replace",
                                   "read-cancel", "read-replace", "repaint"}) {
        test(("speech pointer during "+mode).c_str(),[&] {
            Fixture f;
            f.m->allowOwnUI=true;
            f.stage();
            HWND window=Access::popup(f.s);
            auto paint=[&] {
                expect(window&&IsWindow(window));
                InvalidateRect(window,nullptr,FALSE);
                UpdateWindow(window);
            };
            paint();
            Access::mouse(window,WM_LBUTTONDOWN);
            bool interrupted=false;
            auto interrupt=[&] {
                interrupted=true;
                if (mode=="hide") {
                    expect(f.m->element!=nullptr);
                    f.m->element->Show(FALSE);
                    f.m->element->Show(TRUE);
                    paint();
                } else if (mode=="leave") Access::mouse(window,WM_MOUSELEAVE);
                else if (mode=="repaint") paint();
                else if (mode=="capture") Access::mouse(window,WM_CAPTURECHANGED);
                else if (mode=="replace"||mode=="read-replace") Access::mouse(window,WM_LBUTTONDOWN);
                else Access::mouse(window,WM_CANCELMODE);
            };
            if (mode=="cancel"||mode=="capture"||mode=="replace") f.c->onStatus=interrupt;
            else if (mode.rfind("read-",0)==0) f.c->doc.onRead=interrupt;
            else interrupt();
            Access::mouse(window,WM_LBUTTONUP);
            expect(interrupted);
            if (mode!="repaint") {
                expect(!f.c->doc.textAttempts&&!f.c->doc.selectionAttempts&&
                       f.c->doc.value==L"beforeafter"&&TextServiceTestAccess::hasVoice(f.s));
                if (mode!="replace"&&mode!="read-replace") Access::mouse(window,WM_LBUTTONDOWN);
                Access::mouse(window,WM_LBUTTONUP);
            }
            expect(f.c->doc.value==L"beforespeechafter"&&f.c->doc.textAttempts==1);
        });
    }
    for (const std::string action : {"cancel", "replace", "valid", "after-write"}) {
        test(("deferred speech pointer "+action).c_str(),[&] {
            Fixture f;
            f.m->allowOwnUI=true;
            f.stage();
            HWND window=Access::popup(f.s);
            auto paint=[&] {
                expect(window&&IsWindow(window));
                InvalidateRect(window,nullptr,FALSE);
                UpdateWindow(window);
            };
            paint();
            f.c->deferred=true;
            Access::mouse(window,WM_LBUTTONDOWN);
            Access::mouse(window,WM_LBUTTONUP);
            expect(!f.c->doc.textAttempts);
            paint();
            if (action=="cancel") Access::mouse(window,WM_CANCELMODE);
            if (action=="replace") Access::mouse(window,WM_LBUTTONDOWN);
            bool afterWrite=false;
            if (action=="after-write") f.c->doc.afterWrite=[&] {
                afterWrite=true;
                Access::mouse(window,WM_CANCELMODE);
            };
            expect(!f.c->writeClient&&f.c->queued.size()==1);
            f.c->writeClient=203; // The synthetic TSF client activated by Fixture.
            const auto results=f.c->flush();
            f.c->writeClient.reset();
            f.c->deferred=false;
            expect(results.size()==1);
            if (action=="cancel"||action=="replace") {
                expect(results[0]==E_ABORT&&!f.c->doc.textAttempts&&!f.c->doc.selectionAttempts&&
                       f.c->doc.value==L"beforeafter"&&TextServiceTestAccess::hasVoice(f.s));
                if (action=="cancel") Access::mouse(window,WM_LBUTTONDOWN);
                Access::mouse(window,WM_LBUTTONUP);
            } else expect(SUCCEEDED(results[0]));
            if (action=="after-write") expect(afterWrite);
            Access::mouse(window,WM_LBUTTONUP);
            expect(f.c->doc.value==L"beforespeechafter"&&f.c->doc.textAttempts==1);
        });
    }
}

static void clipboardPointerSuite(const std::filesystem::path& folder) {
    using Access=WindowsPersonalTestAccess;
    test("unpainted split rows cannot take the previous history click",[&] {
        Fixture f;
        f.m->allowOwnUI=true;
        const auto now=wangshu::WindowsPersonalStore::learningNow();
        auto store=std::make_shared<wangshu::ClipboardStore>((folder/L"pointer-fixture.dat").wstring(),
            wangshu::ClipboardStore::Protection{
                [](const std::string& text){return "TEST:"+text;},
                [](const std::string& data){return data.substr(5);}});
        store->configure("",true,7,now);
        expect(store->record([]{return std::optional<std::string>("Hi there");},now));
        store->configure(store->read(now).revision,false,7,now);
        expect(!store->read(now).recording);
        Access::openClipboard(f.s,f.c,store);
        HWND window=Access::popup(f.s);
        expect(window&&IsWindow(window));
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
        BOOL eaten=FALSE;
        expect(SUCCEEDED(scriptedTestKeyDown(f.s,f.c,'2',&eaten))&&eaten);
        expect(SUCCEEDED(scriptedKeyDown(f.s,f.c,'2',&eaten))&&eaten);
        Access::mouse(window,WM_LBUTTONDOWN);
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
        Access::mouse(window,WM_LBUTTONUP);
        expect(f.c->doc.value==L"beforeafter"&&!f.c->doc.textAttempts&&!f.c->doc.selectionAttempts);
        Access::mouse(window,WM_LBUTTONDOWN);
        Access::mouse(window,WM_LBUTTONUP);
        expect(f.c->doc.value==L"beforeHiafter"&&f.c->doc.textAttempts==1);
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
        Access::mouse(window,WM_LBUTTONDOWN);
        bool fired=false;
        f.c->doc.onRead=[&] {
            fired=true;
            Access::mouse(window,WM_LBUTTONDOWN);
        };
        Access::mouse(window,WM_LBUTTONUP);
        expect(fired&&f.c->doc.value==L"beforeHiafter"&&f.c->doc.textAttempts==1);
        Access::mouse(window,WM_LBUTTONUP);
        expect(f.c->doc.value==L"beforeafter"&&f.c->doc.textAttempts==2);
    });
}

int main(int argc,char** argv){
 interruptedPointerSuite();
 if(argc==2)clipboardPointerSuite(std::filesystem::path(argv[1]));
 speechPointerSuite();
 ordinaryPointerSuite();
 test("unchanged preview commits once",[]{Fixture f;f.stage();expect(f.enter()&&f.c->doc.value==L"beforespeechafter");});
 test("caret moved before original position refuses old speech",[]{Fixture f;f.stage();f.c->doc.cursor=1;f.unchanged();});
 test("caret moved after original position refuses old speech",[]{Fixture f;f.stage();f.c->doc.cursor=10;f.unchanged();});
 test("new forward selection cannot be overwritten by speech",[]{Fixture f;f.stage();f.c->doc.cursor=1;f.c->doc.selectionEnd=4;f.unchanged();});
 test("new reverse selection cannot be overwritten by speech",[]{Fixture f;f.stage();f.c->doc.cursor=9;f.c->doc.selectionEnd=7;f.unchanged();});
 test("same length prefix edit rejects stale speech",[]{Fixture f;f.stage();f.c->doc.value[0]=L'X';f.unchanged();});
 test("suffix edit rejects stale speech",[]{Fixture f;f.stage();f.c->doc.value+=L"!";f.unchanged();});
 test("unavailable complete host state refuses speech",[]{Fixture f;f.stage();f.c->doc.noFull=true;f.unchanged();});
 test("unreadable host text refuses speech",[]{Fixture f;f.stage();f.c->doc.noRead=true;f.unchanged();});
 test("non advancing range refuses speech",[]{Fixture f;f.stage();f.c->doc.ignoreMove=true;f.unchanged();});
 test("async callback checks caret at actual execution",[]{Fixture f;f.stage();f.c->deferred=true;expect(TextServiceTestAccess::click(f.s,f.c,"speech"));f.c->doc.cursor=2;auto before=f.c->doc.value;auto result=f.c->flush();expect(result.size()==1&&FAILED(result[0])&&f.c->doc.value==before);});
 test("async callback checks text at actual execution",[]{Fixture f;f.stage();f.c->deferred=true;expect(TextServiceTestAccess::click(f.s,f.c,"speech"));f.c->doc.value[0]=L'Z';auto before=f.c->doc.value;auto result=f.c->flush();expect(result.size()==1&&FAILED(result[0])&&f.c->doc.value==before);});
 test("write refusal does not discard valid review",[]{Fixture f;f.stage();f.c->doc.denyText=true;f.unchanged();expect(TextServiceTestAccess::hasVoice(f.s));});
 test("beginning-of-listening snapshot survives until recognition result",[]{Fixture f;expect(TextServiceTestAccess::beginVoice(f.s,f.c));f.c->doc.cursor=2;auto before=f.c->doc.value;TextServiceTestAccess::resultVoice(f.s,"heard");expect(!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s)&&f.c->doc.value==before);});
 test("start refuses unsupported complete context",[]{Fixture f;f.c->doc.noFull=true;expect(!TextServiceTestAccess::beginVoice(f.s,f.c));});
 test("start refuses noncollapsed selection",[]{Fixture f;f.c->doc.selectionEnd=8;expect(!TextServiceTestAccess::beginVoice(f.s,f.c));});
 test("start refuses oversized context without truncating",[]{Fixture f;f.c->doc.value.assign(32769,L'x');expect(!TextServiceTestAccess::beginVoice(f.s,f.c));});
 test("exact 32768-unit context remains supported",[]{Fixture f;f.c->doc.value.assign(32768,L'x');expect(TextServiceTestAccess::stageVoice(f.s,f.c,"ok")&&f.enter()&&f.c->doc.value.size()==32770);});
 test("complete empty context supports speech",[]{Fixture f;f.c->doc.value.clear();f.c->doc.cursor=0;expect(TextServiceTestAccess::stageVoice(f.s,f.c,"ok")&&f.enter()&&f.c->doc.value==L"ok");});
 test("non BMP and combining context is preserved",[]{Fixture f;f.c->doc.value=L"𝕏ésuffix";f.c->doc.cursor=4;expect(TextServiceTestAccess::stageVoice(f.s,f.c,"ok")&&f.enter()&&f.c->doc.value==L"𝕏éoksuffix");});
 test("caret splitting surrogate pair refuses capture",[]{Fixture f;f.c->doc.value=L"𝕏suffix";f.c->doc.cursor=1;expect(!TextServiceTestAccess::beginVoice(f.s,f.c));});
 test("embedded rich object refuses plain text position assumption",[]{Fixture f;f.c->doc.value=L"ab\ufffccd";f.c->doc.cursor=2;expect(!TextServiceTestAccess::beginVoice(f.s,f.c));});
 test("mismatch retains result but repeated Enter cannot submit it",[]{Fixture f;f.stage();f.c->doc.cursor=2;f.unchanged();expect(TextServiceTestAccess::recovery(f.s)&&!TextServiceTestAccess::hasVoice(f.s));f.unchanged();});
 test("voice confirmation refuses a host-proposed range at a different caret", []{
  Fixture f;
  f.stage();
  f.c->proposedInsertionCaret=2;
  expect(f.enter());
  expect(f.c->doc.textWrites==0&&f.c->doc.value==L"beforeafter"&&f.c->doc.cursor==6);
  expect(!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s));
 });
 test("voice confirmation refuses same-offset text replaced during insertion query", []{
  Fixture f;
  f.stage();
  f.c->beforeInsertionQuery=[&]{f.c->doc.value=L"BEFOREafter";};
  expect(f.enter());
  expect(f.c->doc.textWrites==0&&f.c->doc.value==L"BEFOREafter"&&f.c->doc.cursor==6);
  expect(!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s));
 });
 test("final voice confirmation catches replacement after the caret during prefix read", []{
  Fixture f;
  f.stage();
  bool checkingWrite=false,replaced=false;
  int prefixes=0;
  f.c->beforeInsertionQuery=[&]{checkingWrite=true;};
  f.c->doc.onRangeRead=[&](LONG start,LONG end){
   if(checkingWrite&&start==0&&end==6&&++prefixes==2){
    f.c->doc.value.replace(6,5,L"OTHER");
    replaced=true;
   }
  };
  const bool consumed=f.enter();
  std::cout<<"EVIDENCE final-prefix fired="<<replaced<<" writes="<<f.c->doc.textWrites<<"\n";
  expect(consumed&&replaced&&f.c->doc.textWrites==0&&f.c->doc.value==L"beforeOTHER");
  expect(!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s));
 });
 test("voice write snapshot stops reading and writing after a late password transition", []{
  Fixture f;
  f.stage();
  bool checkingWrite=false,changed=false;
  int bodies=0,extraReads=0;
  f.c->beforeInsertionQuery=[&]{checkingWrite=true;};
  f.c->doc.onRangeRead=[&](LONG start,LONG end){
   if(changed){++extraReads;return;}
   if(checkingWrite&&start==0&&end==11&&++bodies==2){
    f.c->scope=IS_PASSWORD;
    changed=true;
   }
  };
  const bool consumed=f.enter();
  std::cout<<"EVIDENCE final-scope fired="<<changed<<" extra_reads="<<extraReads
           <<" writes="<<f.c->doc.textWrites<<"\n";
  expect(consumed&&changed&&extraReads==0&&f.c->doc.textWrites==0&&f.c->doc.value==L"beforeafter");
  expect(!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));
 });
 test("initial voice binding stops reading remaining blocks after password transition", []{
  Fixture f;
  f.c->doc.value.assign(4102,L'x');
  bool changed=false;
  int extraReads=0;
  f.c->doc.onRangeRead=[&](LONG,LONG){
   if(changed){++extraReads;return;}
   changed=true;
   f.c->scope=IS_PASSWORD;
  };
  const bool bound=TextServiceTestAccess::beginVoice(f.s,f.c);
  std::cout<<"EVIDENCE binding-scope fired="<<changed<<" extra_reads="<<extraReads<<"\n";
  expect(!bound&&changed&&extraReads==0&&f.c->doc.textWrites==0);
 });
 test("voice write readback stops after password transition without replay or undo", []{
  Fixture f;
  f.stage();
  bool changed=false;
  int extraReads=0;
  f.c->doc.onRangeRead=[&](LONG,LONG){
   if(changed){++extraReads;return;}
   if(f.c->doc.textWrites==1){
    changed=true;
    f.c->scope=IS_PASSWORD;
   }
  };
  const bool consumed=f.enter();
  std::cout<<"EVIDENCE readback-scope fired="<<changed<<" extra_reads="<<extraReads
           <<" writes="<<f.c->doc.textWrites<<"\n";
  expect(consumed&&changed&&extraReads==0&&f.c->doc.textWrites==1&&f.c->doc.value==L"beforespeechafter");
  expect(!TextServiceTestAccess::canUndoSpeech(f.s)&&!TextServiceTestAccess::recovery(f.s));
 });
 test("voice undo preserves text replaced during the last scope query", []{
  Fixture f;
  f.stage();
  expect(f.enter()&&TextServiceTestAccess::canUndoSpeech(f.s)&&claimUndo(f));
  const int previousReads=f.c->fullReads;
  bool replaced=false;
  f.c->onInputScope=[&]{
   if(!replaced&&f.c->fullReads>previousReads){
    f.c->doc.value.replace(6,6,L"OTHER!");
    replaced=true;
   }
  };
  expect(dispatchUndo(f,f.c));
  expect(replaced&&f.c->doc.textWrites==1&&f.c->doc.value==L"beforeOTHER!after"&&f.c->doc.cursor==12);
 });
 test("an old privacy callback cannot clear speech in a newly focused editor", []{
  Fixture f;
  f.stage();
  f.c->deferred=true;
  expect(TextServiceTestAccess::click(f.s,f.c,"speech"));
  f.c->scope=IS_PRIVATE;
  auto other=std::unique_ptr<Context,void(*)(Context*)>(new Context,[](Context* c){c->Release();});
  bool reentered=false;
  f.c->onInputScope=[&]{
   if(reentered)return;
   reentered=true;
   f.s->OnSetFocus(FALSE);
   drop(f.m->document);
   f.m->document=new DocumentManager(other.get());
   other->documentManager=f.m->document;
   expect(TextServiceTestAccess::stageVoice(f.s,other.get(),"new"));
  };
  const auto results=f.c->flush();
  expect(reentered&&results.size()==1&&FAILED(results[0]));
  expect(TextServiceTestAccess::hasVoice(f.s)&&f.c->doc.textWrites==0&&other->doc.textWrites==0);
  BOOL eat=FALSE;
  f.s->OnKeyDown(other.get(),VK_RETURN,0,&eat);
  expect(eat&&other->doc.value==L"beforenewafter");
 });
 test("explicit rebind does not insert; separate confirm inserts at new position",[]{Fixture f;f.stage();f.c->doc.cursor=2;f.unchanged();auto before=f.c->doc.value;expect(TextServiceTestAccess::rebind(f.s,f.c)&&f.c->doc.value==before);expect(f.enter()&&f.c->doc.value==L"bespeechforeafter");});
 test("unreadable rebind preserves result and refuses insertion",[]{Fixture f;f.stage();f.c->doc.cursor=2;f.unchanged();f.c->doc.noFull=true;expect(!TextServiceTestAccess::rebind(f.s,f.c)&&TextServiceTestAccess::recovery(f.s));f.unchanged();});
 test("private rebind clears result without reading host text",[]{Fixture f;f.stage();f.c->doc.cursor=2;f.unchanged();f.c->scope=IS_PRIVATE;f.c->doc.noRead=true;expect(!TextServiceTestAccess::rebind(f.s,f.c)&&!TextServiceTestAccess::recovery(f.s));f.unchanged();});
 test("focus loss unbinds and retains only recognized result",[]{Fixture f;f.stage();f.s->OnSetFocus(FALSE);expect(!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s));f.unchanged();expect(TextServiceTestAccess::rebind(f.s,f.c)&&f.enter());});
 test("old queued result cannot consume new voice session",[]{Fixture f;f.stage();f.c->deferred=true;expect(TextServiceTestAccess::click(f.s,f.c,"speech"));expect(TextServiceTestAccess::stageVoice(f.s,f.c,"new"));auto before=f.c->doc.value;auto results=f.c->flush();expect(results.size()==1&&FAILED(results[0])&&f.c->doc.value==before&&TextServiceTestAccess::hasVoice(f.s));f.c->deferred=false;expect(f.enter()&&f.c->doc.value==L"beforenewafter");});
 test("Escape explicitly discards recognized and recoverable text",[]{Fixture f;f.stage();BOOL eat=FALSE;f.s->OnKeyDown(f.c,VK_ESCAPE,0,&eat);expect(eat&&!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));});
 test("rejected confirmation stays consumed instead of forwarding Enter",[]{Fixture f;f.stage();f.c->doc.cursor=2;expect(f.enter());});
 test("write refusal confirmation does not forward Space or Enter",[]{Fixture f;f.stage();f.c->doc.denyText=true;expect(f.enter()&&TextServiceTestAccess::hasVoice(f.s));});
 test("write applied but error returned is never blindly duplicated",[]{
  Fixture f;f.stage();f.c->doc.writeThenFail=true;f.enter();const auto after=f.c->doc.value;
  f.c->doc.writeThenFail=false;f.enter();
  expect(f.c->doc.value==after&&after==L"beforespeechafter"&&f.c->doc.textWrites==1&&
         TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));
 });
 test("write error with old text still visible allows only one dispatch",[]{
  Fixture f;f.stage();
  std::wstring queued;
  f.c->doc.afterWrite=[&]{queued=f.c->doc.value;f.c->doc.value=L"beforeafter";};
  f.c->doc.writeThenFail=true;
  expect(f.enter()&&queued==L"beforespeechafter"&&f.c->doc.textWrites==1);
  f.c->doc.writeThenFail=false;
  expect(f.enter()&&f.c->doc.textWrites==1&&f.c->doc.value==L"beforeafter");
 });
 test("reentrant confirmation during SetText does not dispatch twice",[]{
  Fixture f;f.stage();
  bool consumed=false;
  f.c->doc.afterWrite=[&]{
   const auto accepted=f.c->doc.value;
   f.c->doc.value=L"beforeafter";
   consumed=f.enter();
   f.c->doc.value=accepted;
  };
  expect(f.enter()&&consumed&&f.c->doc.textWrites==1&&f.c->doc.value==L"beforespeechafter");
 });
 test("successful write reply with old text visible keeps read-only speech",[]{
  Fixture f;f.stage();
  f.c->doc.afterWrite=[&]{f.c->doc.value=L"beforeafter";};
  expect(f.enter()&&TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));
  expect(f.enter()&&f.c->doc.textWrites==1);
 });
 test("focus loss during dispatched write cannot make speech rebindable",[]{
  Fixture f;f.stage();
  f.c->doc.afterWrite=[&]{f.s->OnSetFocus(FALSE);};
  expect(f.enter()&&f.c->doc.value==L"beforespeechafter"&&f.c->doc.textWrites==1);
  expect(!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));
 });
 test("deferred confirmation without the requested write lock preserves speech and never writes",[]{
  for(bool foreign:{false,true}){
   Fixture f;f.stage();f.c->deferred=true;
   expect(TextServiceTestAccess::click(f.s,f.c,"speech"));
   if(foreign)f.c->writeClient=204;
   const auto replies=f.c->flush();
   f.c->writeClient.reset();
   expect(replies.size()==1&&FAILED(replies.front()));
   expect(!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s));
   expect(f.c->doc.textWrites==0&&f.c->doc.value==L"beforeafter"&&f.c->doc.cursor==6);
  }
 });
 test("failed async confirmation cannot be clicked again and Escape releases the next review",[]{
  Fixture f;f.stage();f.c->deferred=true;
  f.c->doc.afterWrite=[&]{f.c->doc.value=L"beforeafter";};
  f.c->doc.writeThenFail=true;
  expect(TextServiceTestAccess::click(f.s,f.c,"speech"));
  // Only this delayed read-write edit has been granted our TSF client lock.
  expect(!f.c->writeClient && f.c->queued.size()==1);
  f.c->writeClient=203;
  const auto replies=f.c->flush();
  f.c->writeClient.reset();
  expect(f.c->doc.textWrites==1&&f.c->doc.value==L"beforeafter");
  expect(replies.size()==1&&FAILED(replies.front())&&TextServiceTestAccess::hasVoice(f.s));
  expect(!TextServiceTestAccess::click(f.s,f.c,"speech")&&f.c->flush().empty()&&f.c->doc.textWrites==1);
  BOOL eat=FALSE;
  expect(SUCCEEDED(f.s->OnKeyDown(f.c,VK_ESCAPE,0,&eat))&&eat&&!TextServiceTestAccess::hasVoice(f.s));
  f.c->doc.writeThenFail=false;
  expect(TextServiceTestAccess::stageVoice(f.s,f.c,"new")&&f.enter());
  expect(f.c->doc.value==L"beforenewafter"&&f.c->doc.textWrites==2);
 });
 test("private scope after dispatch clears the review before checking text",[]{
  for(bool reject:{false,true}){
   Fixture f;f.stage();f.c->doc.writeThenFail=reject;
   f.c->doc.afterWrite=[&]{f.c->scope=IS_PASSWORD;f.c->doc.noRead=true;};
   expect(f.enter()&&f.c->doc.value==L"beforespeechafter"&&f.c->doc.textWrites==1);
   expect(!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));
  }
 });
 test("focus callback during capture invalidates new binding",[]{Fixture f;bool fired=false;f.c->afterRead=[&]{fired=true;f.s->OnSetFocus(FALSE);};expect(!TextServiceTestAccess::beginVoice(f.s,f.c)&&fired);});
 test("focus reentry during completion read retains result without dereference",[]{Fixture f;expect(TextServiceTestAccess::beginVoice(f.s,f.c));bool fired=false;f.c->doc.onRead=[&]{fired=true;f.s->OnSetFocus(FALSE);};TextServiceTestAccess::resultVoice(f.s,"heard");expect(fired&&!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s)&&f.c->doc.value==L"beforeafter");});
 test("focus reentry during write-cookie snapshot refuses old speech",[]{Fixture f;f.stage();bool fired=false;f.c->doc.onRead=[&]{fired=true;f.s->OnSetFocus(FALSE);};f.unchanged();expect(fired&&!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s));});
 test("unreported context focus change rejects previous target",[]{Fixture f;f.stage();auto other=new Context;drop(f.m->document);f.m->document=new DocumentManager(other);other->Release();f.unchanged();expect(TextServiceTestAccess::recovery(f.s));});
 test("private scope at recognition completion clears generated result",[]{Fixture f;expect(TextServiceTestAccess::beginVoice(f.s,f.c));f.c->scope=IS_PRIVATE;f.c->doc.noRead=true;TextServiceTestAccess::resultVoice(f.s,"heard");expect(!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));});
 test("scope becoming PRIVATE during capture clears active review",[]{Fixture f;f.stage();bool fired=false;f.c->doc.onRead=[&]{fired=true;f.c->scope=IS_PRIVATE;};f.unchanged();expect(fired&&!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));});
 test("PRIVATE change during initial capture refuses binding",[]{Fixture f;bool fired=false;f.c->doc.onRead=[&]{fired=true;f.c->scope=IS_PRIVATE;};expect(!TextServiceTestAccess::beginVoice(f.s,f.c)&&fired);});
 test("PRIVATE change during completion capture discards recognized result",[]{Fixture f;expect(TextServiceTestAccess::beginVoice(f.s,f.c));bool fired=false;f.c->doc.onRead=[&]{fired=true;f.c->scope=IS_PRIVATE;};TextServiceTestAccess::resultVoice(f.s,"heard");expect(fired&&!TextServiceTestAccess::hasVoice(f.s)&&!TextServiceTestAccess::recovery(f.s));});
 test("unreadable selection is unknown and retains recoverable result",[]{Fixture f;f.stage();f.c->doc.noSelection=true;f.unchanged();expect(!TextServiceTestAccess::hasVoice(f.s)&&TextServiceTestAccess::recovery(f.s));});
 if(argc==2){const std::filesystem::path folder(argv[1]);livePreviewSuite(folder);exitConfirmationSuite(folder);voiceUndoSuite();formatSuite(folder);}
 test("fixture COM references release",[]{expect(objectCount==0);});
 std::cout<<"RESULT passed="<<passed<<" failed="<<failed<<" total="<<passed+failed<<"; production PE/mock TSF, generated speech; real Windows/microphone NOT_RUN"<<std::endl;return failed?1:0;
}
