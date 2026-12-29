// Generated speech only; actual production TSF with a complete, mutable text-store fixture.
#define main unused_tsf_baseline
#include "../tests/tsf_edit_test.cpp"
#undef main
#include "../tests/tsf_edit_record.h"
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
// The same visible speech can belong to a later edit. Reproduce the
// notification independently of commitNow, which retires undo on its own.
static void voiceUndoNotifications(){
 test("only the original write may close the speech undo receipt",[]{
  bool safe=true;
  for(const std::string phase:{"closing","unlocked","ready","claimed"}){
   for(const std::string event:{"none","empty","selection","exact","both","prefix","wide",
                                "second","property","private","unknown","failed-next","nested","duplicate"}){
    Fixture f;
    f.c->supportsEditSink=true;
    f.s->OnSetFocus(TRUE);
    expect(f.c->editSink);
    auto& doc=f.c->doc;
    int delivered=0,reads=0,enumerated=0,changed=0;
    const bool closing=phase=="closing";
    const bool allow=event=="none"||event=="empty"||
      (closing&&(event=="selection"||event=="exact"||event=="both"));
    auto emit=[&]{
     if(event=="none")return;
     const auto previous=f.c->ownWriteSession;
     f.c->ownWriteSession=true;
     const bool scope=event=="property"||event=="private";
     const bool selection=event=="selection"||event=="both";
     const bool text=!scope&&event!="empty"&&event!="selection";
     if(scope)f.c->scope=event=="private"?IS_PRIVATE:IS_URL;
     if(!closing&&text){
      // A distinct transaction rewrites the six letters and restores the caret.
      doc.value.replace(6,6,L"speech");
      ++changed;
     }
     auto send=[&]{
      auto* record=new SelectionEditRecord(selection,text?&doc:nullptr,scope?&doc:nullptr);
      record->failUpdates=event=="unknown";
      int step=0;
      record->onTextNext=[&](ITfRange** out,ULONG* count)->HRESULT{
       ++enumerated;
       if(event=="failed-next")return E_FAIL;
       if(++step==1){
        *out=new Range(doc,event=="prefix"?0:6,event=="wide"?13:12);
       }else if(step==2&&event=="second"){
        *out=new Range(doc,1,2);
       }else return S_FALSE;
       *count=1;
       return S_OK;
      };
      if(event=="nested")record->onSelection=[&]{
       auto* follow=new SelectionEditRecord(false,nullptr,&doc);
       if(f.c->editSink->OnEndEdit(f.c,99,follow)==S_OK)++delivered;
       follow->Release();
      };
      if(f.c->editSink->OnEndEdit(f.c,99,record)==S_OK)++delivered;
      record->Release();
     };
     doc.onRangeRead=[&](LONG,LONG){++reads;};
     send();
     if(event=="duplicate")send();
     doc.onRangeRead={};
     f.c->scope=IS_DEFAULT;
     f.c->ownWriteSession=previous;
    };
    f.stage();
    if(closing)f.c->beforeWriteUnlock=emit;
    if(phase=="unlocked")f.c->afterWriteUnlock=emit;
    expect(f.enter());
    f.c->beforeWriteUnlock={};
    f.c->afterWriteUnlock={};
    if(phase=="ready")emit();
    const bool claimed=claimUndo(f,21);
    if(phase=="claimed")emit();
    const bool available=TextServiceTestAccess::canUndoSpeech(f.s);
    const bool consumed=claimed&&dispatchUndo(f,f.c,21);
    const bool preserved=doc.value==(allow?L"beforeafter":L"beforespeechafter")&&
      doc.cursor==(allow?6:12)&&doc.selectionEnd<0;
    const int writes=doc.textAttempts, applied=doc.textWrites;
    const bool retired=!TextServiceTestAccess::canUndoSpeech(f.s);
    BOOL eaten=FALSE;
    f.s->OnKeyUp(f.c,'Z',21,&eaten);
    const auto baseline=doc.value;
    const auto anchor=doc.cursor;
    const bool fresh=TextServiceTestAccess::stageVoice(f.s,f.c,"new")&&f.enter()&&
        claimUndo(f,22)&&dispatchUndo(f,f.c,22)&&doc.value==baseline&&doc.cursor==anchor;
    const bool ok=available==allow&&claimed==(allow||phase=="claimed")&&consumed==claimed&&
        preserved&&writes==(allow?2:1)&&applied==writes&&retired&&fresh&&reads==0&&
        delivered==(event=="none"?0:event=="nested"||event=="duplicate"?2:1);
    std::cout<<"SPEECH_END phase="<<phase<<" event="<<event<<" allow="<<allow
             <<" delivered="<<delivered<<" changed="<<changed<<" reads="<<reads<<" ranges="<<enumerated
             <<" available="<<available<<" claimed="<<claimed<<" consumed="<<consumed
             <<" writes="<<writes<<" applied="<<applied<<" kept="<<preserved
             <<" retired="<<retired<<" fresh="<<fresh<<" ok="<<ok<<"\n";
    safe&=ok;
   }
  }
  expect(safe);
 });
}
static void speechClosingOrder(){
 test("speech notification follows the matching edit, including queued clicks",[]{
  bool safe=true;
  for(const std::string mode:{"enter","click","queue"}){
   for(const std::string event:{"none","end","repeat","rewrite","later","claim","reentry","after-release"}){
    if(event=="after-release"&&mode!="queue")continue;
    Fixture f;
    auto* c=f.c;
    c->supportsEditSink=true;
    f.s->OnSetFocus(TRUE);
    expect(c->editSink);
    auto& doc=c->doc;
    int notifications=0,reads=0;
    bool running=false;
    auto send=[&](bool scope){
     const auto old=c->writeClient;
     if(scope)c->writeClient.reset();
     else c->writeClient=203;
     auto* record=new SelectionEditRecord(!scope,scope?nullptr:&doc,scope?&doc:nullptr);
     unsigned index=0;
     record->onTextNext=[&](ITfRange** out,ULONG* count)->HRESULT{
      if(index++)return S_FALSE;
      *out=new Range(doc,6,12);
      *count=1;
      return S_OK;
     };
     if(c->editSink->OnEndEdit(c,99,record)==S_OK)++notifications;
     record->Release();
     c->writeClient=old;
    };
    auto signal=[&](bool replace){
     if(replace)doc.value.replace(6,6,L"speech");
     doc.onRangeRead=[&](LONG,LONG){++reads;};
     if(event=="reentry")c->onLockQuery=[&]{
      if(!running){
       running=true;
       send(true);
      }
     };
     send(false);
     c->onLockQuery={};
     doc.onRangeRead={};
    };
    auto close=[&]{
     if(event=="end"||event=="repeat"||event=="rewrite"||event=="reentry")signal(false);
     if(event=="repeat")signal(false);
    };
    f.stage();
    if(mode=="queue"){
     c->deferred=true;
     expect(TextServiceTestAccess::click(f.s,c,"speech")&&c->queued.size()==1&&!doc.textAttempts);
     c->deferred=false;
     c->writeClient=203;
     auto* call=c->queued.front();
     c->queued.clear();
     const auto reply=call->DoEditSession(99);
     close();
     call->Release();
     if(event=="after-release")signal(false);
     c->writeClient.reset();
     expect(SUCCEEDED(reply));
    }else{
     c->beforeWriteUnlock=close;
     expect(mode=="enter"?f.enter():TextServiceTestAccess::click(f.s,c,"speech"));
     c->beforeWriteUnlock={};
    }
    const bool wrote=doc.textWrites==1&&doc.value==L"beforespeechafter"&&doc.cursor==12;
    if(event=="rewrite"||event=="later")signal(true);
    const bool claim=claimUndo(f,24);
    if(event=="claim")signal(true);
    const bool available=TextServiceTestAccess::canUndoSpeech(f.s);
    const bool consumed=claim&&dispatchUndo(f,c,24);
    const bool allow=event=="none"||event=="end"||event=="after-release";
    const int count=event=="none"?0:event=="repeat"||event=="rewrite"||event=="reentry"?2:1;
    const bool kept=doc.value==(allow?L"beforeafter":L"beforespeechafter")&&doc.cursor==(allow?6:12);
    const bool ok=wrote&&reads==0&&notifications==count&&kept&&available==allow&&
       claim==(allow||event=="claim")&&consumed==claim&&doc.textWrites==(allow?2:1)&&
       doc.textAttempts==doc.textWrites&&!TextServiceTestAccess::canUndoSpeech(f.s);
    std::cout<<"SPEECH_ORDER mode="<<mode<<" event="<<event<<" allow="<<allow
             <<" wrote="<<wrote<<" reads="<<reads<<" notified="<<notifications<<" available="<<available
             <<" claimed="<<claim<<" consumed="<<consumed<<" kept="<<kept
             <<" writes="<<doc.textWrites<<" ok="<<ok<<"\n";
    safe&=ok;
   }
  }
  expect(safe);
 });
}
static void speechDeleteBounds(){
 test("speech undo rechecks both comparisons before deleting",[]{
  bool safe=true;
  for(int which:{1,2}){
   for(const std::string change:{"none","inside","before","after","extend","move","selection",
                                 "extra","interim","private","readonly","loading","status","lock","notice"}){
    Fixture f;
    auto* c=f.c;
    c->supportsEditSink=true;
    f.s->OnSetFocus(TRUE);
    expect(c->editSink);
    auto& doc=c->doc;
    f.stage();
    expect(f.enter()&&claimUndo(f,31));
    const bool normal=change=="none";
    int comparisons=0,reads=0,forbidden=0;
    bool fired=false;
    auto expected=normal?std::wstring(L"beforeafter"):doc.value;
    LONG cursor=normal?6:12,selected=-1;
    doc.onRangeRead=[&](LONG,LONG){
     if(doc.textAttempts!=1)return;
     ++reads;
     if(fired&&(change=="private"||change=="lock"||change=="readonly"||
                change=="status"||change=="loading"))++forbidden;
    };
    doc.onEndpoint=[&](LONG a,LONG b,LONG m,LONG n){
     if(doc.textAttempts!=1||a!=6||b!=12||m!=a||n!=b||++comparisons!=which)return;
     fired=true;
     if(change=="inside")doc.value.replace(6,6,L"OTHER!");
     if(change=="before")doc.value[5]=L'_';
     if(change=="after")doc.value[12]=L'_';
     if(change=="extend")doc.value.push_back(L'_');
     if(change=="move")doc.cursor=cursor=11;
     if(change=="selection")doc.selectionEnd=selected=14;
     if(change=="extra")c->extraRange=true;
     if(change=="interim")c->selectionStyle.fInterimChar=TRUE;
     if(change=="private")c->scope=IS_PRIVATE;
     if(change=="readonly")c->documentStatus.dwDynamicFlags=TS_SD_READONLY;
     if(change=="loading")c->documentStatus.dwDynamicFlags=TS_SD_LOADING;
     if(change=="status")c->statusResult=E_FAIL;
     if(change=="lock")c->writeClient.reset();
     if(change=="notice"){
      auto* record=new SelectionEditRecord(true,nullptr,nullptr);
      expect(c->editSink->OnEndEdit(c,99,record)==S_OK);
      record->Release();
     }
     if(!normal)expected=doc.value;
    };
    const bool consumed=dispatchUndo(f,c,31);
    doc.onEndpoint={};
    doc.onRangeRead={};
    const int attempts=doc.textAttempts,writes=doc.textWrites;
    const bool kept=doc.value==expected&&doc.cursor==cursor&&doc.selectionEnd==selected;
    const bool retired=!TextServiceTestAccess::canUndoSpeech(f.s);
    BOOL eaten=FALSE;
    f.s->OnKeyUp(c,'Z',31,&eaten);
    const bool replay=claimUndo(f,32);
    if(replay)dispatchUndo(f,c,32);
    const bool ok=fired&&consumed&&attempts==1+normal&&writes==attempts&&
                  kept&&retired&&!replay&&doc.textAttempts==attempts&&!forbidden;
    std::cout<<"SPEECH_BOUNDS which="<<which<<" change="<<change<<" hit="<<fired
             <<" consumed="<<consumed<<" comparisons="<<comparisons<<" reads="<<reads
             <<" forbidden="<<forbidden<<" attempts="<<attempts<<" writes="<<writes
             <<" kept="<<kept<<" retired="<<retired<<" replay="<<replay<<" ok="<<ok<<"\n";
    safe&=ok;
   }
  }
  expect(safe);
 });
}
// Simulate replacement in two steps. Interior positions first collapse on
// removal, then attach to one side of the insertion. Other mock ranges
// deliberately keep fixed offsets, for the non-tracking comparison.
static void speechLockTransfer(){
 test("speech ownership at unlock and after a tracked replacement",[]{
  bool safe=true;
  for(const std::string mode:{"close","released","foreign","same","silent","claimed"}){
   for(const std::string event:{"selection","text","both"}){
    for(const std::string gravity:{"fixed","left","right"}){
     if((mode=="silent"||mode=="claimed")&&event!="text")continue;
     if((mode=="close"||event=="selection")&&gravity!="fixed")continue;
     Fixture f;
     auto* c=f.c;
     c->supportsEditSink=true;
     f.s->OnSetFocus(TRUE);
     expect(c->editSink);
     auto& doc=c->doc;
     doc.tracked=std::make_shared<std::vector<Range*>>();
     const bool allow=mode=="close";
     const bool changed=!allow&&event!="selection";
     int moved=0,delivered=0;
     auto update=[&]{
      if(changed){
       doc.value.erase(6,6);
       if(gravity!="fixed"){
        auto adjust=[&](LONG& offset){
         if(offset>6&&offset<12){
          ++moved;
          offset=gravity=="left"?6:12;
         }
        };
        for(auto* range:*doc.tracked){
         adjust(range->start);
         adjust(range->end);
        }
       }
       doc.value.insert(6,L"speech");
      }
      if(mode=="silent"||mode=="claimed")return;
      const auto previous=c->writeClient;
      if(mode=="same")c->writeClient=203;
      if(mode=="foreign")c->writeClient=929;
      auto* record=new SelectionEditRecord(event!="text",event=="selection"?nullptr:&doc,nullptr);
      unsigned count=0;
      record->onTextNext=[&](ITfRange** out,ULONG* fetched)->HRESULT{
       if(count++)return S_FALSE;
       *out=new Range(doc,6,12);
       *fetched=1;
       return S_OK;
      };
      if(c->editSink->OnEndEdit(c,99,record)==S_OK)++delivered;
      record->Release();
      c->writeClient=previous;
     };
     f.stage();
     if(allow)c->beforeWriteUnlock=update;
     else if(mode!="claimed"&&mode!="silent")c->afterWriteUnlock=update;
     expect(f.enter());
     if(mode=="silent")update();
     const bool claimed=claimUndo(f,33);
     if(mode=="claimed")update();
     const bool consumed=claimed&&dispatchUndo(f,c,33);
     const bool kept=doc.value==(allow?L"beforeafter":L"beforespeechafter")&&
                     doc.cursor==(allow?6:12)&&doc.selectionEnd<0;
     const int writes=doc.textWrites;
     const bool retired=!TextServiceTestAccess::canUndoSpeech(f.s);
     const bool ok=consumed==claimed&&(!allow||claimed)&&kept&&retired&&
         writes==1+allow&&doc.textAttempts==writes&&delivered==(mode!="silent"&&mode!="claimed");
     std::cout<<"SPEECH_TRANSFER mode="<<mode<<" event="<<event<<" gravity="<<gravity
              <<" delivered="<<delivered<<" moved="<<moved<<" claimed="<<claimed
              <<" consumed="<<consumed<<" writes="<<writes<<" kept="<<kept
              <<" retired="<<retired<<" ok="<<ok<<"\n";
     safe&=ok;
    }
   }
  }
  expect(safe);
 });
}
static void speechGrids(){
 test("speech undo tracks only boundaries inside complete graphemes",[]{
  bool safe=true;
  struct Example{const char* id;const char* speech;int first;};
  const Example examples[]={
   {"one",u8"你",0},{"two",u8"你好",1},{"astral",u8"🎈",0},{"emoji",u8"🎈a",2},
   {"joined",u8"👩‍💻",0},{"family",u8"👩‍💻啊",5},{"accent",u8"e\u0301",0},
   {"accented",u8"e\u0301b",2},{"flag",u8"🇨🇳!",4},{"english","speech",1}
  };
  for(auto item:examples){
   for(const std::string action:{"keep","release","rewrite-left","rewrite-right"}){
    if(!item.first&&action.find("rewrite")==0)continue;
    auto live=std::make_shared<std::vector<Range*>>();
    bool ok=false;
    int initial=0,remaining=0,writes=0;
    bool aligned=true;
    {
     Fixture f;
     auto& doc=f.c->doc;
     doc.tracked=live;
     expect(TextServiceTestAccess::stageVoice(f.s,f.c,item.speech)&&f.enter());
     const auto value=wide(item.speech);
     const LONG end=6+static_cast<LONG>(value.size());
     expect(doc.cursor==end&&doc.value==L"before"+value+L"after");
     initial=static_cast<int>(live->size());
     for(auto* r:*live)aligned&=item.first&&r->start==6+item.first&&r->end==r->start;
     if(action=="release"){
      f.s->OnSetFocus(FALSE);
     }else{
      const bool allow=action=="keep";
      expect(claimUndo(f,35));
      if(!allow){
       doc.value.erase(6,value.size());
       for(auto* r:*live){
        if(r->start>6&&r->start<end)r->start=action=="rewrite-left"?6:end;
        if(r->end>6&&r->end<end)r->end=action=="rewrite-left"?6:end;
       }
       doc.value.insert(6,value);
      }
      expect(dispatchUndo(f,f.c,35));
     }
     writes=doc.textWrites;
     const bool allow=action=="keep";
     remaining=static_cast<int>(live->size());
     ok=aligned&&initial==int(item.first!=0)&&!remaining&&doc.textAttempts==writes&&
        writes==1+allow&&doc.cursor==(allow?6:end)&&doc.selectionEnd<0&&
        doc.value==(allow?L"beforeafter":L"before"+value+L"after")&&
        !TextServiceTestAccess::canUndoSpeech(f.s);
    }
    ok&=live->empty();
    std::cout<<"SPEECH_GRID example="<<item.id<<" action="<<action<<" initial="<<initial
             <<" aligned="<<aligned<<" remaining="<<remaining<<" final="<<live->size()
             <<" writes="<<writes<<" ok="<<ok<<"\n";
    safe&=ok;
   }
  }
  expect(safe);
 });
}
// Recalibrate the actual final call in each path. The fixed-index cases
// above alone would miss callbacks introduced by a later implementation.
static void speechLastCallbacks(){
 test("speech undo under final host callbacks",[]{
  bool safe=true;
  for(const std::string phase:{"lock","status","scope","caret","read","bounds"}){
   int trigger=0;
   for(const std::string change:{"normal","word","next","move","range","readonly","private","unlock","notice"}){
    Fixture f;
    auto* c=f.c;
    c->supportsEditSink=true;
    f.s->OnSetFocus(TRUE);
    expect(c->editSink);
    auto& doc=c->doc;
    f.stage();
    expect(f.enter()&&claimUndo(f,36));
    const bool normal=change=="normal";
    int calls=0,forbidden=0,reads=0;
    bool changed=false;
    std::wstring expected=normal?L"beforeafter":doc.value;
    LONG cursor=normal?6:12,selection=-1;
    auto sample=[&]{
     if(doc.textAttempts!=1||++calls!=trigger||normal||changed)return;
     changed=true;
     if(change=="word")doc.value.replace(6,6,L"OTHER!");
     if(change=="next")doc.value[12]=L'_';
     if(change=="move")doc.cursor=cursor=11;
     if(change=="range")doc.selectionEnd=selection=13;
     if(change=="readonly")c->documentStatus.dwDynamicFlags=TS_SD_READONLY;
     if(change=="private")c->scope=IS_PRIVATE;
     if(change=="unlock")c->writeClient.reset();
     if(change=="notice"){
      auto* record=new SelectionEditRecord(true,nullptr,nullptr);
      expect(c->editSink->OnEndEdit(c,99,record)==S_OK);
      record->Release();
     }
     expected=doc.value;
    };
    std::function<void()> status;
    status=[&]{sample();c->onStatus=status;};
    if(phase=="status")c->onStatus=status;
    if(phase=="lock")c->onLockQuery=sample;
    if(phase=="scope")c->onInputScope=sample;
    doc.onEndpoint=[&](LONG a,LONG b,LONG m,LONG n){
     if(a!=m||b!=n)return;
     if((phase=="caret"&&a==12&&b==12)||(phase=="bounds"&&a==6&&b==12))sample();
    };
    doc.onRangeRead=[&](LONG,LONG){
     if(doc.textAttempts!=1)return;
     ++reads;
     if(changed&&(change=="readonly"||change=="private"||change=="unlock"))++forbidden;
     if(phase=="read")sample();
    };
    const bool consumed=dispatchUndo(f,c,36);
    doc.onEndpoint={};
    doc.onRangeRead={};
    c->onInputScope={};
    c->onStatus={};
    c->onLockQuery={};
    if(normal)trigger=calls;
    const bool preserved=doc.value==expected&&doc.cursor==cursor&&doc.selectionEnd==selection;
    const bool retired=!TextServiceTestAccess::canUndoSpeech(f.s);
    const bool ok=trigger>0&&changed!=normal&&preserved&&consumed&&retired&&
       doc.textAttempts==1+normal&&doc.textWrites==doc.textAttempts&&!forbidden;
    std::cout<<"SPEECH_LAST phase="<<phase<<" change="<<change<<" at="<<trigger
             <<" calls="<<calls<<" hit="<<changed<<" attempts="<<doc.textAttempts
             <<" writes="<<doc.textWrites<<" reads="<<reads<<" forbidden="<<forbidden
             <<" kept="<<preserved<<" retired="<<retired<<" ok="<<ok<<"\n";
    safe&=ok;
   }
  }
  expect(safe);
 });
}
static void speechWriteBoundary(){
 test("speech undo requires the selection and deletion range to agree",[]{
  bool safe=true;
  for(const std::string phase:{"lock","status","scope","caret","read","bounds",
                               "start","selection","extent","shift-head",
                               "shift-tail","origin","clone"}){
   int trigger=0;
   for(const std::string change:{"normal","word","next","move","range","readonly","private","unlock","notice",
                                  "append","trim","extra","interim","left","right","loading"}){
    Fixture f;
    auto* c=f.c;
    c->supportsEditSink=true;
    f.s->OnSetFocus(TRUE);
    expect(c->editSink);
    auto& doc=c->doc;
    doc.tracked=std::make_shared<std::vector<Range*>>();
    f.stage();
    expect(f.enter()&&claimUndo(f,36));
    const bool normal=change=="normal";
    int calls=0,forbidden=0,reads=0,shifted=0;
    bool changed=false;
    std::wstring expected=normal?L"beforeafter":doc.value;
    LONG cursor=normal?6:12,selection=-1;
    auto sample=[&]{
     if(doc.textAttempts!=1||++calls!=trigger||normal||changed)return;
     changed=true;
     if(change=="word")doc.value.replace(6,6,L"OTHER!");
     if(change=="next")doc.value[12]=L'_';
     if(change=="move")doc.cursor=cursor=11;
     if(change=="range")doc.selectionEnd=selection=13;
     if(change=="readonly")c->documentStatus.dwDynamicFlags=TS_SD_READONLY;
     if(change=="private")c->scope=IS_PRIVATE;
     if(change=="unlock")c->writeClient.reset();
     if(change=="append")doc.value.push_back(L'!');
     if(change=="trim")doc.value.pop_back();
     if(change=="extra")c->extraRange=true;
     if(change=="interim")c->selectionStyle.fInterimChar=TRUE;
     if(change=="loading")c->documentStatus.dwDynamicFlags=TS_SD_LOADING;
     if(change=="left"||change=="right"){
      // Move every matching live deletion range together. A second
      // comparison against a previously created twin can still succeed.
      for(auto* item:*doc.tracked){
       if(item->start!=6||item->end!=12)continue;
       ++shifted;
       if(change=="left")--item->start;
       else ++item->end;
      }
     }
     if(change=="notice"){
      auto* record=new SelectionEditRecord(true,nullptr,nullptr);
      expect(c->editSink->OnEndEdit(c,99,record)==S_OK);
      record->Release();
     }
     expected=doc.value;
    };
    std::function<void()> status;
    status=[&]{sample();c->onStatus=status;};
    if(phase=="status")c->onStatus=status;
    if(phase=="start")doc.afterRangeStart=sample;
    if(phase=="selection")doc.afterSelectionQuery=sample;
    if(phase=="extent")doc.afterDocumentEnd=sample;
    if(phase=="shift-head")doc.afterHeadMove=sample;
    if(phase=="shift-tail")doc.afterTailMove=sample;
    if(phase=="origin")doc.afterDocumentStart=sample;
    if(phase=="clone")doc.afterCopy=sample;
    if(phase=="lock")c->onLockQuery=sample;
    if(phase=="scope")c->onInputScope=sample;
    doc.onEndpoint=[&](LONG a,LONG b,LONG m,LONG n){
     if(a!=m||b!=n)return;
     if((phase=="caret"&&a==12&&b==12)||(phase=="bounds"&&a==6&&b==12))sample();
    };
    doc.onRangeRead=[&](LONG,LONG){
     if(doc.textAttempts!=1)return;
     ++reads;
     if(changed&&(change=="loading"||change=="readonly"||change=="private"||change=="unlock"))++forbidden;
     if(phase=="read")sample();
    };
    const bool consumed=dispatchUndo(f,c,36);
    doc.afterDocumentEnd={};
    doc.afterHeadMove={};
    doc.afterTailMove={};
    doc.afterDocumentStart={};
    doc.afterCopy={};
    doc.afterRangeStart={};
    doc.afterSelectionQuery={};
    doc.onEndpoint={};
    doc.onRangeRead={};
    c->onInputScope={};
    c->onStatus={};
    c->onLockQuery={};
    if(normal)trigger=calls;
    const bool preserved=doc.value==expected&&doc.cursor==cursor&&doc.selectionEnd==selection;
    const bool retired=!TextServiceTestAccess::canUndoSpeech(f.s);
    const bool shiftedIfNeeded=(change!="left"&&change!="right")||shifted>0;
    const int writes=doc.textWrites,attempts=doc.textAttempts;
    BOOL eaten=FALSE;
    f.s->OnKeyUp(c,'Z',36,&eaten);
    const bool replay=claimUndo(f,37);
    if(replay)dispatchUndo(f,c,37);
    const bool ok=trigger>0&&changed!=normal&&preserved&&consumed&&retired&&
       shiftedIfNeeded&&!replay&&writes==doc.textWrites&&attempts==doc.textAttempts&&
       doc.textAttempts==1+normal&&doc.textWrites==doc.textAttempts&&!forbidden;
    std::cout<<"SPEECH_WRITE phase="<<phase<<" change="<<change<<" at="<<trigger
             <<" calls="<<calls<<" hit="<<changed<<" attempts="<<doc.textAttempts
             <<" writes="<<doc.textWrites<<" reads="<<reads<<" forbidden="<<forbidden
             <<" shifted="<<shifted<<" replay="<<replay<<" kept="<<preserved<<" retired="<<retired<<" ok="<<ok<<"\n";
    safe&=ok;
   }
  }
  expect(safe);
 });
}
static void voiceUndoSuite(){
 speechWriteBoundary();
 speechGrids();
 speechLastCallbacks();
 speechDeleteBounds();
 speechLockTransfer();
 speechClosingOrder();
 voiceUndoNotifications();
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
   {L"另有一个疑问，出发前能解决吗？",L"另有一个疑问，出发前能解决吗？"},
   {L"我发现了一个变化。",L"我发现了一个变化。"},
   {L"能不能换一个角度看？",L"能不能换一个角度看？"},
   {L"她想到一个办法，但还需要一个人。",L"她想到一个办法，但还需要1个人。"},
   {L"能不能商量一件事？",L"能不能商量一件事？"},
   {L"他一个劲儿地摆手。",L"他一个劲儿地摆手。"},
   {L"她一个不小心弄洒了水。",L"她一个不小心弄洒了水。"},
   {L"我有\t一个 问题啊。",L"我有\t一个 问题啊。"},
   {L"我有一个建议，限领一件外套。",L"我有一个建议，限领1件外套。"},
   {L"他们总计提出了一个问题和两条建议。",L"他们总计提出了1个问题和两条建议。"},
   {L"提一个问题就够了。",L"提1个问题就够了。"},
   {L"我有一个问题清单。",L"我有1个问题清单。"},
   {L"我打算问十一个问题。",L"我打算问11个问题。"},
   {L"你有一个问题还是两个问题？",L"你有1个问题还是2个问题？"},
   {L"能不能只问一个问题？",L"能不能只问1个问题？"},
   {L"不能多问一个问题。",L"不能多问1个问题。"},
   {L"库里还缺一件件号以甲开头的备件。",L"库里还缺1件件号以甲开头的备件。"},
   {L"核对下来，只有一件件数标错的快递。",L"核对下来，只有1件件数标错的快递。"},
   {L"工人把包裹一件件数清，发现还差一件。",L"工人把包裹一件件数清，发现还差1件。"},
   {L"请把衣服一件件数完。",L"请把衣服一件件数完。"},
   {L"把清单上的物品一件件数。",L"把清单上的物品一件件数。"},
   {L"只寄出一件件号有误的包裹。",L"只寄出1件件号有误的包裹。"},
   {L"逐一检查，只发现一件件数不符的货物。",L"逐一检查，只发现1件件数不符的货物。"},
   {L"货架上有十一件件号相同的产品。",L"货架上有11件件号相同的产品。"},
   {L"那是一个熟悉的声音。",L"那是一个熟悉的声音。"},
   {L"这是一件好事。",L"这是一件好事。"},
   {L"春游是一个美好的回忆。",L"春游是一个美好的回忆。"},
   {L"她想一个人坐车。",L"她想一个人坐车。"},
   {L"习惯一个人走夜路。",L"习惯一个人走夜路。"},
   {L"一个人的时候先关门。",L"一个人的时候先关门。"},
   {L"我是一个人来的，带了一个袋子。",L"我是一个人来的，带了1个袋子。"},
   {L"我喜欢一个人读书。",L"我喜欢一个人读书。"},
   {L"请确认总数是一个。",L"请确认总数是1个。"},
   {L"这次活动总计一个人次。",L"这次活动总计1个人次。"},
   {L"这是一个小时的配额。",L"这是1个小时的配额。"},
   {L"那是一个月的库存。",L"那是1个月的库存。"},
   {L"这是一个还是两个？",L"这是1个还是2个？"},
   {L"这里能住十一个人。",L"这里能住11个人。"},
   {L"剩下一个人份的材料。",L"剩下1个人份的材料。"},
   {L"当日只收一件。",L"当日只收1件。"},
   {L"红色的一个，蓝色的两个，共计三个。",L"红色的1个，蓝色的2个，共计3个。"},
   {L"限开一个个人账户、两个企业账户。",L"限开1个个人账户、2个企业账户。"},
   {L"仓库里破损的一件，合格的五件，共六件。",L"仓库里破损的1件，合格的5件，共6件。"},
   {L"每人可领一个个性徽章和两个普通徽章。",L"每人可领1个个性徽章和2个普通徽章。"},
   {L"这一个个孩子笑得多开心。",L"这一个个孩子笑得多开心。"},
   {L"同一个人只能领取一个名额。",L"同一个人只能领取1个名额。"},
   {L"展厅只剩下一个座位。",L"展厅只剩下1个座位。"},
   {L"每一个名额都要核对。",L"每一个名额都要核对。"},
   {L"这一件比上一件便宜。",L"这一件比上一件便宜。"},
   {L"一个个地检查，发现一件次品。",L"一个个地检查，发现1件次品。"},
   {L"每一个袋子里只能装一个杯子。",L"每一个袋子里只能装1个杯子。"},
   {L"上一件退了，现在只补寄一件。",L"上一件退了，现在只补寄1件。"},
   {L"柜台上一个样品，橱窗里三个。",L"柜台上1个样品，橱窗里3个。"},
   {L"门前一个花盆，窗边两个。",L"门前1个花盆，窗边2个。"},
   {L"目前一个空座，等会儿还能腾出两个。",L"目前1个空座，等会儿还能腾出2个。"},
   {L"还剩下一个半小时。",L"还剩下1个半小时。"},
   {L"吃完饭后一个小时再来找我",L"吃完饭后1个小时再来找我"},
   {L"一个接一个进来，屋里还剩下一个空位。",L"一个接一个进来，屋里还剩下1个空位。"},
   {L"一件一件地核对，剩下一件。",L"一件一件地核对，剩下1件。"},
   {L"下一个窗口只剩下一个号。",L"下一个窗口只剩下1个号。"},
   {L"每十一个，核实。",L"每11个，核实。"},
   {L"每 一件都检查，另加一件。",L"每 一件都检查，另加1件。"},
   {L"一个也别落下。",L"一个也别落下。"},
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
    static void refreshHostEdit(TextService* service) {
        expect(service->popup != nullptr);
        TextService::WindowProc(service->popup, HostEditMessage, 0, 0);
    }
    static void paintPopup(HWND window) {
        expect(window && IsWindow(window));
        InvalidateRect(window, nullptr, FALSE);
#ifdef WANGSHU_ISOLATED_TSF_HOST
        // A message-only window can have an empty client rectangle. Requesting
        // UpdateWindow on an empty update region does not deliver WM_PAINT.
        // Exercise the same procedure as mouse(), without setting any service
        // state or showing a window on the desktop.
        expect(GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId());
        if (!GetUpdateRect(window, nullptr, FALSE)) {
            TextService::WindowProc(window, WM_PAINT, 0, 0);
            return;
        }
#endif
        UpdateWindow(window);
    }
    static void mouse(HWND window, UINT message, int y=56) {
        TextService::WindowProc(window,message,0,MAKELPARAM(20,y));
    }
};

static void speechPointerSuite() {
    using Access=WindowsPersonalTestAccess;
    auto paint=[](Fixture& f) {
        HWND window=Access::popup(f.s);
        expect(window&&IsWindow(window));
        Access::paintPopup(window);
        return window;
    };
    auto key=[](Fixture& f,WPARAM value) {
        BOOL eaten=FALSE;
        expect(SUCCEEDED(scriptedTestKeyDown(f.s,f.c,value,&eaten))&&eaten);
        expect(SUCCEEDED(scriptedKeyDown(f.s,f.c,value,&eaten))&&eaten);
    };
#ifdef WANGSHU_ISOLATED_TSF_HOST
    test("an unpainted speech row cannot be clicked", [] {
        Fixture f;
        f.m->allowOwnUI = true;
        f.stage();
        HWND window = Access::popup(f.s);
        expect(window && IsWindow(window));
        InvalidateRect(window, nullptr, FALSE);
        const bool pending = GetUpdateRect(window, nullptr, FALSE);
        UpdateWindow(window);
        // A nonempty update region may already have dispatched the paint.
        std::cout << "ISOLATED_PAINT update_region=" << pending << '\n';
        if (!pending) {
            Access::mouse(window, WM_LBUTTONDOWN);
            Access::mouse(window, WM_LBUTTONUP);
            expect(!f.c->doc.textAttempts && !f.c->doc.selectionAttempts &&
                   TextServiceTestAccess::hasVoice(f.s));
        }
        Access::paintPopup(window);
        Access::mouse(window, WM_LBUTTONDOWN);
        Access::mouse(window, WM_LBUTTONUP);
        expect(f.c->doc.textAttempts == 1 && f.c->doc.value == L"beforespeechafter");
    });
#endif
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
                Access::paintPopup(window);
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
                Access::paintPopup(window);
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
                Access::paintPopup(window);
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
        Access::paintPopup(window);
        BOOL eaten=FALSE;
        expect(SUCCEEDED(scriptedTestKeyDown(f.s,f.c,'2',&eaten))&&eaten);
        expect(SUCCEEDED(scriptedKeyDown(f.s,f.c,'2',&eaten))&&eaten);
        Access::mouse(window,WM_LBUTTONDOWN);
        Access::paintPopup(window);
        Access::mouse(window,WM_LBUTTONUP);
        expect(f.c->doc.value==L"beforeafter"&&!f.c->doc.textAttempts&&!f.c->doc.selectionAttempts);
        Access::mouse(window,WM_LBUTTONDOWN);
        Access::mouse(window,WM_LBUTTONUP);
        expect(f.c->doc.value==L"beforeHiafter"&&f.c->doc.textAttempts==1);
        Access::paintPopup(window);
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


// A synchronous request can arrive late, or lose its document while
// collecting the full text and the prefix in several bounded reads.
static int voiceReadChecks() {
    int cases = 0, failures = 0;
    for (bool result : {false, true}) {
        auto probe = [&](int slot, const std::string& change) {
            Fixture f;
            auto* host = f.c;
            host->supportsEditSink = true;
            f.s->OnSetFocus(TRUE);
            expect(host->editSink);
            auto& doc = host->doc;
            doc.value.assign(4400, L'x');
            doc.cursor = 3050;
            const auto original = doc.value;
            if (result) expect(TextServiceTestAccess::beginVoice(f.s, host));
            const bool normal = change == "normal", late = change == "late";
            int reads = 0, extra = 0, queries = 0, rejected = 0;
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
                if (change == "notice") {
                    auto* record = new SelectionEditRecord(true, nullptr, nullptr);
                    expect(host->editSink->OnEndEdit(host, 99, record) == S_OK);
                    record->Release();
                }
            };
            host->queryFlags = [&](void** value) -> HRESULT {
                *value = nullptr;
                ++queries;
                if (fired && change == "denied" && !rejected) {
                    ++rejected;
                    return E_ACCESSDENIED;
                }
                return E_NOINTERFACE;
            };
            if (slot == 0) doc.afterSelectionQuery = interrupt;
            if (slot == 6) host->afterRead = interrupt;
            doc.onRangeRead = [&](LONG, LONG) {
                if (fired) ++extra;
                if (++reads == slot) interrupt();
            };
            host->deferSynchronous = late;
            bool accepted;
            if (result) {
                TextServiceTestAccess::resultVoice(f.s, "speech");
                accepted = TextServiceTestAccess::hasVoice(f.s);
            } else {
                accepted = TextServiceTestAccess::beginVoice(f.s, host);
            }
            host->deferSynchronous = false;
            if (late) interrupt();
            const auto callbacks = host->flush();
            f.m->document = previous;
            host->queryFlags = {};
            host->afterRead = {};
            doc.afterSelectionQuery = {};
            doc.onRangeRead = {};
            const bool recovery = TextServiceTestAccess::recovery(f.s);
            const bool ok = fired != normal && accepted == normal && !extra &&
                (!normal || reads == 5) && (!late || (callbacks.size() == 1 && FAILED(callbacks[0]))) &&
                (!result || change != "scope" || !recovery) &&
                !doc.textAttempts && !doc.selectionAttempts && original == doc.value && doc.cursor == 3050;
            ++cases;
            if (!ok) ++failures;
            std::cout << "VOICE_READ action=" << (result ? "review" : "bind") << " slot=" << slot
                      << " event=" << change << " fired=" << fired << " reads=" << reads
                      << " extra=" << extra << " accepted=" << accepted << " recovery=" << recovery
                      << " queries=" << queries << " denied=" << rejected << " delayed=" << callbacks.size()
                      << " writes=" << doc.textAttempts << " moves=" << doc.selectionAttempts
                      << " ok=" << ok << "\n";
        };
        probe(-1, "normal");
        probe(-1, "late");
        for (int slot = 0; slot <= 6; ++slot)
            for (const std::string change : {"readonly", "loading", "status", "partial", "scope",
                                             "focus", "notice", "denied"})
                probe(slot, change);
    }
    std::cout << "voice_read_cases=" << cases << " failed=" << failures << "\n";
    return failures ? 1 : 0;
}


static int actionAccessChecks(const std::filesystem::path& folder) {
    using Access = WindowsPersonalTestAccess;
    const auto now = wangshu::WindowsPersonalStore::learningNow();
    auto store = std::make_shared<wangshu::ClipboardStore>((folder / L"action-fixture.dat").wstring(),
        wangshu::ClipboardStore::Protection{
            [](const std::string& text){ return "TEST:" + text; },
            [](const std::string& data){ return data.substr(5); }});
    store->configure("", true, 7, now);
    expect(store->record([]{ return std::optional<std::string>("Hi there"); }, now));
    store->configure(store->read(now).revision, false, 7, now);
    expect(!store->read(now).recording);
    int cases = 0, failures = 0;
    for (const std::string action : {"voice", "undo", "ordinary", "paste", "withdraw"}) {
        const bool undo = action == "undo", withdraw = action == "withdraw";
        const bool clipboard = withdraw || action == "paste";
        int before = 0, total = 0;
        std::vector<int> slots;
        auto probe = [&](int slot) {
            Fixture f;
            auto* host = f.c;
            auto& doc = host->doc;
            auto press = [&](WPARAM key) {
                BOOL eaten = FALSE;
                expect(SUCCEEDED(scriptedTestKeyDown(f.s, host, key, &eaten)));
                if (!eaten) return false;
                expect(SUCCEEDED(scriptedKeyDown(f.s, host, key, &eaten)));
                return eaten != FALSE;
            };
            if (action == "voice" || undo) {
                expect(TextServiceTestAccess::stageVoice(f.s, host, "speech"));
                if (undo) expect(f.enter() && claimUndo(f, 36));
            }
            if (clipboard) {
                f.m->allowOwnUI = true;
                Access::openClipboard(f.s, host, store);
                if (withdraw) expect(press('2') && press('1') && doc.value == L"beforeHiafter");
            }
            const auto initial = doc.value;
            const auto cursor = doc.cursor;
            const int writes = doc.textAttempts, moves = doc.selectionAttempts;
            int queries = 0, reads = 0, extra = 0, at = -1, movedAt = -1;
            bool denied = false;
            host->queryFlags = [&](void** value) -> HRESULT {
                *value = nullptr;
                ++queries;
                if (!slot && doc.textAttempts == writes) before = queries;
                if (queries == slot) {
                    denied = true;
                    at = doc.textAttempts - writes;
                    movedAt = doc.selectionAttempts - moves;
                    return E_ACCESSDENIED;
                }
                return E_NOINTERFACE;
            };
            doc.onRangeRead = [&](LONG, LONG) {
                ++reads;
                if (denied) ++extra;
                if (!slot) slots.push_back(queries);
            };
            const bool consumed = undo ? dispatchUndo(f, host, 36) :
                press(clipboard ? '1' : action == "voice" ? VK_RETURN : 'N');
            host->queryFlags = {};
            doc.onRangeRead = {};
            const int written = doc.textAttempts - writes, moved = doc.selectionAttempts - moves;
            const bool canUndo = TextServiceTestAccess::canUndoSpeech(f.s);
            const bool unchanged = initial == doc.value && cursor == doc.cursor;
            const auto expected = action == "voice" ? L"beforespeechafter" :
                action == "paste" ? L"beforeHi thereafter" : L"beforeafter";
            const bool normal = consumed && written == 1 && (action == "ordinary" ?
                TextServiceTestAccess::pendingText(f.s) == "n" : doc.value == expected);
            const bool ok = !slot ? normal && queries :
                denied && !extra && written == at && moved == movedAt && (at || unchanged) && !canUndo;
            if (!slot) total = queries;
            ++cases;
            if (!ok) ++failures;
            std::cout << "ACCESS action=" << action << " slot=" << slot << " before=" << before
                      << " hit=" << denied << " at=" << at << " movedAt=" << movedAt
                      << " reads=" << reads << " extra=" << extra << " calls=" << queries
                      << " writes=" << written << " moves=" << moved << " same=" << unchanged
                      << " consumed=" << consumed << " undo=" << canUndo << " ok=" << ok << "\n";
        };
        probe(0);
        for (int value : {1, before, before + 1, total}) slots.push_back(value);
        std::sort(slots.begin(), slots.end());
        slots.erase(std::unique(slots.begin(), slots.end()), slots.end());
        for (int slot : slots)
            if (slot > 0 && slot <= total) probe(slot);
    }
    std::cout << "access_cases=" << cases << " failed=" << failures << "\n";
    return failures ? 1 : 0;
}

// A successful outer HRESULT alone cannot prove that undo actually ran.
static int speechUndoReplyChecks() {
    int cases = 0, failures = 0;
    for (const std::string mode : {"normal", "partial", "failed", "partial-result",
                                   "failed-result", "skipped", "deferred", "masked-read",
                                   "masked-write", "applied-error", "masked-placement"}) {
        Fixture f;
        f.stage();
        expect(f.enter() && claimUndo(f, 36));
        auto* host = f.c;
        auto& doc = host->doc;
        const auto initial = doc.value;
        const int attempts = doc.textAttempts, moves = doc.selectionAttempts;
        const bool skip = mode == "skipped", late = mode == "deferred";
        const bool noRead = mode == "masked-read", noWrite = mode == "masked-write";
        const bool applied = mode == "applied-error", placement = mode == "masked-placement";
        const bool normal = mode == "normal";
        expect(initial == L"beforespeechafter" && doc.textWrites == 1);
        int replies = 0;
        HRESULT actual = E_UNEXPECTED;
        host->deferSynchronous = skip || late;
        doc.noRead = noRead;
        doc.denyText = noWrite;
        doc.writeThenFail = applied;
        doc.denySelection = placement;
        host->sessionReply = [&](DWORD flags, HRESULT* result) -> HRESULT {
            if ((flags & TF_ES_READWRITE) != TF_ES_READWRITE) return S_OK;
            ++replies;
            actual = *result;
            if (skip) {
                auto queued = std::exchange(host->queued, {});
                for (auto* call : queued) call->Release();
            }
            if (skip || late || noRead || noWrite || applied || placement) *result = S_OK;
            if (mode == "partial-result") *result = S_FALSE;
            if (mode == "failed-result") *result = E_FAIL;
            if (mode == "partial") return S_FALSE;
            return mode == "failed" ? E_FAIL : S_OK;
        };
        const bool consumed = dispatchUndo(f, host, 36);
        host->sessionReply = {};
        host->deferSynchronous = doc.noRead = doc.denyText = doc.writeThenFail = doc.denySelection = false;
        const bool confirmed = TextServiceTestAccess::speechUndoConfirmed(f.s);
        const bool attempted = !skip && !late && !noRead;
        const bool wrote = attempted && !noWrite;
        const auto after = doc.value;
        const int writes = doc.textAttempts, placements = doc.selectionAttempts;
        const auto delayed = host->flush();
        const bool drained = delayed.size() == size_t(late) && (!late || delayed.front() == E_ABORT);
        const bool retry = claimUndo(f, 37);
        const bool exact = doc.textWrites == 1 + int(wrote) && writes == attempts + int(attempted) &&
            placements == moves + int(wrote && !applied) && doc.value == after &&
            after == (wrote ? L"beforeafter" : initial) && writes == doc.textAttempts &&
            placements == doc.selectionAttempts && (!normal || doc.cursor == 6);
        const bool ran = skip || late ? actual == TF_S_ASYNC :
            noRead || noWrite || applied || placement ? FAILED(actual) : actual == S_OK;
        const bool ok = replies == 1 && ran && consumed && !retry && drained && exact && confirmed == normal;
        ++cases;
        failures += !ok;
        std::cout << "SPEECH_REPLY mode=" << mode << " replies=" << replies << " ran=" << ran
                  << " consumed=" << consumed << " retry=" << retry << " drained=" << drained
                  << " attempts=" << writes-attempts << " moves=" << placements-moves
                  << " exact=" << exact << " confirmed=" << confirmed << " ok=" << ok << std::endl;
    }
    std::cout << "SPEECH_REPLY_TOTAL cases=" << cases << " failures=" << failures << std::endl;
    return failures != 0;
}

// Exercise the last non-moving transfer separately from the earlier
// snapshot reads. A copied buffer can predate the host's return.
static void speechUndoTransferChecks() {
    test("speech undo verifies complete, short and stale transfers", [] {
        int errors = 0;
        for (const std::string mode : {"whole", "short", "single", "partial", "failed",
                                       "zero", "oversized", "corrupt", "notice", "silent"}) {
            Fixture f;
            auto* c = f.c;
            c->supportsEditSink = true;
            f.s->OnSetFocus(TRUE);
            expect(c->editSink);
            f.stage();
            expect(f.enter() && claimUndo(f, 36));
            auto& doc = c->doc;
            int calls = 0;
            const bool valid = mode == "whole" || mode == "short" || mode == "single";
            const bool replaced = mode == "notice" || mode == "silent";
            doc.afterTransfer = [&](DWORD flags, WCHAR* data, ULONG limit, ULONG* count) -> HRESULT {
                if (flags || doc.textAttempts != 1) return S_OK;
                ++calls;
                if (mode == "short" || mode == "single")
                    *count = std::min<ULONG>(*count, mode == "single" ? 1 : 4);
                if (mode == "partial") return S_FALSE;
                if (mode == "failed") return E_FAIL;
                if (mode == "zero") *count = 0;
                if (mode == "oversized") *count = limit + 1;
                if (mode == "corrupt" && *count) data[0] = L'?';
                if (replaced && calls == 1) {
                    doc.value.replace(6, 6, L"OTHER!");
                    if (mode == "notice") {
                        auto* record = new SelectionEditRecord(true, nullptr, nullptr);
                        expect(c->editSink->OnEndEdit(c, 99, record) == S_OK);
                        record->Release();
                    }
                }
                return S_OK;
            };
            const bool consumed = dispatchUndo(f, c, 36);
            doc.afterTransfer = {};
            const bool confirmed = TextServiceTestAccess::speechUndoConfirmed(f.s);
            const bool retry = claimUndo(f, 37);
            const bool kept = doc.value == (valid ? L"beforeafter" :
                replaced ? L"beforeOTHER!after" : L"beforespeechafter") && doc.cursor == (valid ? 6 : 12);
            const bool ok = calls > 0 && consumed && !retry && kept && confirmed == valid &&
                doc.textAttempts == 1 + int(valid) && doc.textWrites == doc.textAttempts;
            errors += !ok;
            std::cout << "SPEECH_COPY mode=" << mode << " calls=" << calls << " attempts=" << doc.textAttempts
                      << " kept=" << kept << " confirmed=" << confirmed << " retry=" << retry
                      << " ok=" << ok << std::endl;
        }
        expect(!errors);
    });
}

// Host results, callback execution, and read-back are independent.
// Run retained callbacks with a valid write lock so a missing lock cannot
// conceal an operation that outlived the original request.
static int speechSubmitChecks() {
    int cases = 0, failures = 0;
    for (const std::string route : {"enter", "space", "click"}) {
        for (const std::string mode : {"normal", "partial", "failed", "partial-result",
                                      "failed-result", "async-result", "masked-read",
                                      "masked-write", "applied-error", "masked-placement",
                                      "skipped", "retained", "queue", "queue-partial",
                                      "queue-error", "inside-success", "inside-error", "split-key"}) {
            Fixture f;
            auto* c = f.c;
            auto& doc = c->doc;
            f.stage();
            const bool click = route == "click";
            const bool dropped = mode == "skipped";
            const bool retained = mode == "retained";
            const bool postpone = dropped || retained || mode == "queue" ||
                                  mode == "queue-partial" || mode == "queue-error";
            const bool queued = click && mode == "queue";
            const bool split = mode == "split-key";
            const bool nested = mode == "inside-success" || mode == "inside-error" || split;
            const bool success = queued || mode == "normal" || mode == "inside-success" || split;
            const bool deny = mode == "masked-write";
            const bool noRead = mode == "masked-read";
            const bool attempt = (!postpone || queued) && !noRead;
            const bool inserted = attempt && !deny;
            bool pressed = false, swallowed = false;
            int replies = 0;
            HRESULT actual = E_UNEXPECTED;
            c->deferSynchronous = postpone;
            doc.noRead = noRead;
            doc.denyText = deny;
            doc.denySelection = mode == "masked-placement";
            doc.writeThenFail = mode == "applied-error";
            c->sessionReply = [&](DWORD flags, HRESULT* result) -> HRESULT {
                if ((flags & TF_ES_READWRITE) != TF_ES_READWRITE || replies) return S_OK;
                ++replies;
                actual = *result;
                if (nested) {
                    pressed = claimUndo(f, 62);
                    if (pressed && !split) swallowed = dispatchUndo(f, c, 62);
                }
                if (dropped) {
                    auto discarded = std::exchange(c->queued, {});
                    for (auto* call : discarded) call->Release();
                }
                if (retained || dropped || noRead || deny || doc.denySelection || doc.writeThenFail)
                    *result = S_OK;
                if (mode == "partial-result") *result = S_FALSE;
                if (mode == "failed-result") *result = E_FAIL;
                if (mode == "async-result") *result = TF_S_ASYNC;
                if (mode == "partial" || mode == "queue-partial") return S_FALSE;
                if (mode == "failed" || mode == "queue-error" || mode == "inside-error") return E_FAIL;
                return S_OK;
            };
            BOOL eat = FALSE;
            bool taken = false;
            if (click) taken = TextServiceTestAccess::click(f.s, c, "speech");
            else {
                f.s->OnKeyDown(c, route == "enter" ? VK_RETURN : VK_SPACE, 0, &eat);
                taken = eat != FALSE;
            }
            c->sessionReply = {};
            c->deferSynchronous = doc.noRead = doc.denyText = doc.denySelection = doc.writeThenFail = false;
            if (split && pressed) swallowed = dispatchUndo(f, c, 62);
            if (pressed) f.s->OnKeyUp(c, 'Z', 62, &eat);
            const bool early = doc.textAttempts != int(attempt && !queued);
            const bool wait = TextServiceTestAccess::speechPending(f.s);
            const bool pre = !postpone || (!doc.textAttempts && TextServiceTestAccess::hasVoice(f.s) &&
                                          !TextServiceTestAccess::canUndoSpeech(f.s));
            c->writeClient = 203;
            const auto late = c->flush();
            c->writeClient.reset();
            const bool drained = late.size() == size_t(postpone && !dropped) &&
                (late.empty() || late.front() == (queued ? S_OK : E_ABORT));
            const bool undo = TextServiceTestAccess::canUndoSpeech(f.s);
            const bool review = TextServiceTestAccess::hasVoice(f.s);
            const bool saved = TextServiceTestAccess::recovery(f.s);
            const bool unconfirmed = TextServiceTestAccess::speechUnconfirmed(f.s);
            const bool pending = TextServiceTestAccess::speechPending(f.s);
            const int tries = doc.textAttempts, writes = doc.textWrites;
            const bool body = doc.value == (inserted ? L"beforespeechafter" : L"beforeafter");
            const bool state = success ? !review && !saved && undo && !unconfirmed :
                attempt ? review && !saved && !undo && unconfirmed :
                (review || saved) && !undo && !unconfirmed;
            const bool callback = postpone ? actual == TF_S_ASYNC :
                noRead || deny || mode == "masked-placement" || mode == "applied-error" ?
                    FAILED(actual) : actual == S_OK;
            bool follow = false;
            if (success) {
                follow = claimUndo(f, 63) && dispatchUndo(f, c, 63) && doc.textAttempts == 2 &&
                    doc.value == L"beforeafter" && doc.cursor == 6 && !TextServiceTestAccess::canUndoSpeech(f.s);
            } else if (attempt) {
                const auto before = doc.value;
                f.enter();
                TextServiceTestAccess::click(f.s, c, "speech");
                follow = doc.textAttempts == tries && doc.value == before;
            } else {
                if (!review && saved) TextServiceTestAccess::rebind(f.s, c);
                follow = f.enter() && doc.textAttempts == 1 && doc.value == L"beforespeechafter";
            }
            const bool ok = replies == 1 && callback && taken == (!click || success) &&
                !early && wait == queued && pre && drained && !pending && body && state && follow &&
                tries == int(attempt) && writes == int(inserted) && (!pressed || swallowed);
            ++cases;
            failures += !ok;
            std::cout << "SUBMIT route=" << route << " mode=" << mode << " replies=" << replies
                      << " callback=" << callback << " taken=" << taken << " early=" << early
                      << " pre=" << pre << " wait=" << wait << " drained=" << drained
                      << " attempts=" << tries << " writes=" << writes << " body=" << body
                      << " review=" << review << " saved=" << saved << " undo=" << undo
                      << " uncertain=" << unconfirmed << " pending=" << pending << " state=" << state
                      << " follow=" << follow << " pressed=" << pressed << " consumed=" << swallowed
                      << " ok=" << ok << std::endl;
        }
    }
    std::cout << "SUBMIT_TOTAL cases=" << cases << " failures=" << failures << std::endl;
    return failures != 0;
}

static void speechSubmissionOwnership() {
    test("missing or abandoned async request keeps its review", [] {
        for (const bool abandon : {false, true}) {
            Fixture f;
            f.stage();
            auto* c = f.c;
            auto release = [&] {
                auto held = std::exchange(c->queued, {});
                expect(held.size() == 1);
                held.front()->Release();
            };
            c->deferSynchronous = true;
            c->sessionReply = [&](DWORD flags, HRESULT*) -> HRESULT {
                if (!abandon && (flags & TF_ES_READWRITE) == TF_ES_READWRITE) release();
                return S_OK;
            };
            const bool submitted = TextServiceTestAccess::click(f.s, c, "speech");
            c->sessionReply = {};
            c->deferSynchronous = false;
            expect(submitted == abandon && TextServiceTestAccess::speechPending(f.s) == abandon);
            if (abandon) release();
            expect(!TextServiceTestAccess::speechPending(f.s) && TextServiceTestAccess::hasVoice(f.s) &&
                   !TextServiceTestAccess::canUndoSpeech(f.s) && c->doc.textAttempts == 0);
            expect(f.enter() && c->doc.textAttempts == 1 && c->doc.value == L"beforespeechafter");
        }
    });
    test("outer result cannot consume a later speech preview", [] {
        for (const bool click : {false, true}) {
            for (const bool fail : {false, true}) {
                Fixture f;
                f.stage();
                auto* c = f.c;
                bool staged = false;
                c->sessionReply = [&](DWORD flags, HRESULT*) -> HRESULT {
                    if ((flags & TF_ES_READWRITE) != TF_ES_READWRITE || staged) return S_OK;
                    staged = true;
                    expect(TextServiceTestAccess::stageVoice(f.s, c, "new"));
                    return fail ? E_FAIL : S_OK;
                };
                if (click) TextServiceTestAccess::click(f.s, c, "speech");
                else expect(f.enter());
                c->sessionReply = {};
                expect(staged && c->doc.textAttempts == 1 && c->doc.value == L"beforespeechafter" &&
                       TextServiceTestAccess::hasVoice(f.s) && !TextServiceTestAccess::canUndoSpeech(f.s) &&
                       !TextServiceTestAccess::speechPending(f.s));
                expect(f.enter() && c->doc.textAttempts == 2 && c->doc.value == L"beforespeechnewafter");
            }
        }
    });
}

// Calibrate against the current implementation. The last transfer can
// return bytes from before a reentrant change. Keep that adversarial case
// visible even when an earlier sampled transfer now has an independent check.
static int speechUndoSamplingChecks() {
    int errors = 0, cases = 0;
    for (ULONG cap : {0u, 4u, 1u}) {
        int normalCalls = 0;
        for (const std::string point : {"clean", "first", "last", "query", "proposed"}) {
            for (const std::string change : {"none", "word", "suffix", "append", "trim",
                                             "move", "select", "notify", "away", "readonly", "private"}) {
                if ((point == "clean" || point == "proposed") && change != "none") continue;
                if ((point == "first" || point == "last") && change == "none") continue;
                Fixture f;
                auto* context = f.c;
                context->supportsEditSink = true;
                f.s->OnSetFocus(TRUE);
                expect(context->editSink);
                auto& doc = context->doc;
                f.stage();
                expect(f.enter() && claimUndo(f, 43));
                const bool normal = change == "none" && point != "proposed";
                std::wstring expected = normal ? L"beforeafter" : doc.value;
                LONG caret = normal ? 6 : 12, other = -1;
                bool fired = false;
                int calls = 0, forbidden = 0;
                auto perturb = [&] {
                    if (fired || doc.textAttempts != 1) return;
                    fired = true;
                    if (change == "word") doc.value.replace(6, 6, L"OTHER!");
                    if (change == "suffix") doc.value[12] = L'_';
                    if (change == "append") doc.value.push_back(L'!');
                    if (change == "trim") doc.value.pop_back();
                    if (change == "move") doc.cursor = caret = 10;
                    if (change == "select") doc.selectionEnd = other = 13;
                    if (change == "away") context->writeClient.reset();
                    if (change == "readonly") context->documentStatus.dwDynamicFlags = TS_SD_READONLY;
                    if (change == "private") context->scope = IS_PRIVATE;
                    if (change == "notify") {
                        auto* record = new SelectionEditRecord(true, nullptr, nullptr);
                        expect(context->editSink->OnEndEdit(context, 99, record) == S_OK);
                        record->Release();
                    }
                    if (!normal) expected = doc.value;
                };
                if (point == "query") context->beforeInsertionQuery = perturb;
                if (point == "proposed") context->proposedInsertionCaret = 7;
                doc.onRangeRead = [&](LONG, LONG) {
                    if (fired && doc.textAttempts == 1 &&
                            (change == "away" || change == "private" || change == "readonly")) ++forbidden;
                };
                doc.afterTransfer = [&](DWORD flags, WCHAR*, ULONG, ULONG* count) -> HRESULT {
                    if (flags || doc.textAttempts != 1) return S_OK;
                    if (cap) *count = std::min(*count, cap);
                    ++calls;
                    if ((point == "first" && calls == 1) ||
                        (point == "last" && calls == normalCalls)) perturb();
                    return S_OK;
                };
                const bool consumed = dispatchUndo(f, context, 43);
                doc.afterTransfer = {};
                doc.onRangeRead = {};
                context->beforeInsertionQuery = {};
                if (point == "clean") normalCalls = calls;
                const bool confirmed = TextServiceTestAccess::speechUndoConfirmed(f.s);
                const bool retired = !TextServiceTestAccess::canUndoSpeech(f.s);
                BOOL up = FALSE;
                f.s->OnKeyUp(context, 'Z', 43, &up);
                const bool replay = claimUndo(f, 44);
                if (replay) dispatchUndo(f, context, 44);
                const bool kept = doc.value == expected && doc.cursor == caret && doc.selectionEnd == other;
                const bool reached = point == "clean" || point == "proposed" || fired;
                const bool ok = normalCalls > 0 && reached && consumed && retired && !replay && !forbidden &&
                    confirmed == normal && kept && doc.textAttempts == 1 + int(normal) &&
                    doc.textAttempts == doc.textWrites;
                std::cout << "SPEECH_SAMPLE cap=" << cap << " point=" << point << " change=" << change
                          << " at=" << normalCalls << " calls=" << calls << " hit=" << reached
                          << " attempts=" << doc.textAttempts << " forbidden=" << forbidden
                          << " kept=" << kept << " confirmed=" << confirmed << " replay=" << replay
                          << " ok=" << ok << std::endl;
                ++cases;
                errors += !ok;
            }
        }
    }
    std::cout << "SAMPLE cases=" << cases << " failures=" << errors << std::endl;
    return errors ? 1 : 0;
}

// Independently find the last query and last range comparison. In
// particular a provider may return a result it calculated before reentry.
// A refusal from a late edit cannot be counted as a successful undo.
static int speechUndoTailChecks() {
    int errors = 0, cases = 0;
    for (const std::string phase : {"insertion", "comparison", "transfer"}) {
        int last = 0;
        for (const std::string change : {"clean", "word", "suffix", "extend", "trim", "move",
                                         "select", "extra", "interim", "notice", "unlock", "private", "readonly"}) {
            Fixture f;
            auto* context = f.c;
            context->supportsEditSink = true;
            f.s->OnSetFocus(TRUE);
            expect(context->editSink);
            auto& doc = context->doc;
            f.stage();
            expect(f.enter() && claimUndo(f, 45));
            const bool normal = change == "clean";
            int calls = 0, forbidden = 0;
            bool triggered = false;
            auto expected = normal ? std::wstring(L"beforeafter") : doc.value;
            LONG caret = normal ? 6 : 12, selection = -1;
            auto sample = [&] {
                if (doc.textAttempts != 1 || ++calls != last || normal || triggered) return;
                triggered = true;
                if (change == "word") doc.value.replace(6, 6, L"OTHER!");
                if (change == "suffix") doc.value[12] = L'_';
                if (change == "extend") doc.value.push_back(L'!');
                if (change == "trim") doc.value.pop_back();
                if (change == "move") doc.cursor = caret = 11;
                if (change == "select") doc.selectionEnd = selection = 14;
                if (change == "extra") context->extraRange = true;
                if (change == "interim") context->selectionStyle.fInterimChar = TRUE;
                if (change == "unlock") context->writeClient.reset();
                if (change == "private") context->scope = IS_PRIVATE;
                if (change == "readonly") context->documentStatus.dwDynamicFlags = TS_SD_READONLY;
                if (change == "notice") {
                    auto* record = new SelectionEditRecord(true, nullptr, nullptr);
                    expect(context->editSink->OnEndEdit(context, 99, record) == S_OK);
                    record->Release();
                }
                expected = doc.value;
            };
            std::function<void()> query;
            query = [&] { sample(); context->beforeInsertionQuery = query; };
            if (phase == "insertion") context->beforeInsertionQuery = query;
            if (phase == "comparison") doc.onEndpoint = [&](LONG, LONG, LONG, LONG) { sample(); };
            if (phase == "transfer")
                doc.afterTransfer = [&](DWORD, WCHAR*, ULONG, ULONG*) -> HRESULT { sample(); return S_OK; };
            doc.onRangeRead = [&](LONG, LONG) {
                if (triggered && doc.textAttempts == 1 &&
                       (change == "readonly" || change == "private" || change == "unlock")) ++forbidden;
            };
            const bool consumed = dispatchUndo(f, context, 45);
            context->beforeInsertionQuery = {};
            doc.onEndpoint = {};
            doc.afterTransfer = {};
            doc.onRangeRead = {};
            if (normal) last = calls;
            const bool confirmed = TextServiceTestAccess::speechUndoConfirmed(f.s);
            const bool retired = !TextServiceTestAccess::canUndoSpeech(f.s);
            BOOL eaten = FALSE;
            f.s->OnKeyUp(context, 'Z', 45, &eaten);
            const bool replay = claimUndo(f, 46);
            if (replay) dispatchUndo(f, context, 46);
            const bool kept = doc.value == expected && doc.cursor == caret && doc.selectionEnd == selection;
            const bool ok = last > 0 && triggered != normal && kept && retired && consumed && !forbidden &&
                !replay && confirmed == normal && doc.textAttempts == 1 + int(normal) &&
                doc.textWrites == doc.textAttempts;
            std::cout << "SPEECH_TAIL phase=" << phase << " change=" << change << " at=" << last
                      << " calls=" << calls << " hit=" << triggered << " kept=" << kept
                      << " attempts=" << doc.textAttempts << " confirmed=" << confirmed
                      << " forbidden=" << forbidden << " replay=" << replay << " ok=" << ok << std::endl;
            ++cases;
            errors += !ok;
        }
    }
    std::cout << "TAIL cases=" << cases << " failures=" << errors << std::endl;
    return errors ? 1 : 0;
}

// A transaction boundary is disqualifying evidence. A shared transaction
// or a matching client alone cannot prove who owns the most recent text.
static int transactionChecks() {
    int cases = 0, failures = 0;
    auto record = [&](const std::string& mode, const std::string& phase, const std::string& effect,
                      bool bound, bool fired, bool claimed, bool confirmed, bool kept, int writes, bool ok) {
        ++cases;
        if (!ok) ++failures;
        std::cout << "TX mode=" << mode << " phase=" << phase << " effect=" << effect
                  << " bound=" << bound << " fired=" << fired << " claimed=" << claimed
                  << " confirmed=" << confirmed << " kept=" << kept << " writes=" << writes
                  << " ok=" << ok << std::endl;
    };
    for (const std::string mode : {"enter", "click", "queue"}) {
        for (const std::string phase : {"close", "empty", "other", "unsupported", "switched",
                "end", "start", "lock", "selection", "enumerate", "late", "placement", "readback", "duplicate"}) {
            for (const std::string event : {"selection", "text", "both"}) {
                if (event == "selection" && phase == "enumerate") continue;
                Fixture f;
                auto* c = f.c;
                c->supportsEditSink = true;
                c->supportsTransactions = phase != "unsupported";
                f.s->OnSetFocus(TRUE);
                expect(c->editSink);
                const bool bound = c->transactions != nullptr;
                const bool allow = phase == "close" || phase == "other" ||
                                   phase == "empty" || phase == "unsupported";
                const bool text = event != "selection";
                const bool pending = phase == "placement" || phase == "readback";
                const LONG expectedCaret = phase == "placement" ? 6 : 12;
                bool triggered = false;
                bool accepted = false;
                int placements = -1;
                LONG atChange = -1;
                int messages = 0;
                auto& doc = c->doc;
                auto interrupt = [&] {
                    if (triggered) return;
                    triggered = true;
                    placements = doc.selectionAttempts;
                    atChange = doc.cursor;
                    if (text) doc.value.replace(6, 6, L"speech");
                    if (phase != "start") c->boundary(false);
                    if (phase != "end") c->boundary(true);
                };
                auto send = [&] {
                    const auto prior = c->writeClient;
                    c->writeClient = 203;
                    auto* update = new SelectionEditRecord(event != "text", text ? &doc : nullptr, nullptr);
                    int index = 0;
                    update->onTextNext = [&](ITfRange** out, ULONG* count) -> HRESULT {
                        if (index++) return S_FALSE;
                        *out = new Range(doc, 6, 12);
                        *count = 1;
                        if (phase == "enumerate") interrupt();
                        return S_OK;
                    };
                    if (phase == "selection") update->onSelection = interrupt;
                    if (phase == "lock") c->onLockQuery = interrupt;
                    expect(c->editSink->OnEndEdit(c, 99, update) == S_OK);
                    ++messages;
                    c->onLockQuery = {};
                    update->Release();
                    c->writeClient = prior;
                };
                auto close = [&] {
                    if (phase == "other") {
                        auto* other = new Context;
                        c->boundary(false, other);
                        c->boundary(true, other);
                        other->Release();
                    }
                    if (phase == "start" || phase == "end" || phase == "switched") interrupt();
                    if (phase != "late") send();
                    if (phase == "duplicate") send();
                };
                auto late = [&] {
                    if (phase == "late") {
                        interrupt();
                        send();
                    }
                };
                f.stage();
                if (pending)
                    doc.afterTransfer = [&](DWORD, WCHAR*, ULONG, ULONG*) -> HRESULT {
                        if (doc.textAttempts == 1 && doc.value == L"beforespeechafter" &&
                            doc.cursor == expectedCaret) interrupt();
                        return S_OK;
                    };
                if (mode == "queue") {
                    c->deferred = true;
                    expect(TextServiceTestAccess::click(f.s, c, "speech") && c->queued.size() == 1);
                    c->deferred = false;
                    c->writeClient = 203;
                    auto* call = c->queued.front();
                    c->queued.clear();
                    c->boundary(true);
                    accepted = call->DoEditSession(99) == S_OK;
                    close();
                    c->boundary(false);
                    c->writeClient.reset();
                    late();
                    call->Release();
                } else {
                    c->beforeWriteUnlock = close;
                    c->afterWriteUnlock = late;
                    accepted = mode == "enter" ? f.enter() : TextServiceTestAccess::click(f.s, c, "speech");
                }
                doc.afterTransfer = {};
                if (phase == "empty") {
                    c->boundary(true);
                    c->boundary(false);
                }
                const bool wrote = doc.textAttempts == 1 && doc.textWrites == 1 &&
                                   doc.value == L"beforespeechafter" && doc.cursor == expectedCaret;
                const bool uncertain = TextServiceTestAccess::speechUnconfirmed(f.s);
                const bool safeResponse = pending ?
                    (atChange == expectedCaret && doc.selectionAttempts == placements &&
                     uncertain && (mode == "enter" ? accepted : !accepted)) : accepted;
                if (pending)
                    std::cout << "TX_REPLY mode=" << mode << " phase=" << phase << " effect=" << event
                              << " accepted=" << accepted << " uncertain=" << uncertain << " at=" << atChange
                              << " cursor=" << doc.cursor << " selections=" << placements
                              << " final=" << doc.selectionAttempts << " safe=" << safeResponse << std::endl;
                const bool claim = claimUndo(f, 52);
                const bool consumed = claim && dispatchUndo(f, c, 52);
                const bool confirmed = TextServiceTestAccess::speechUndoConfirmed(f.s);
                const bool kept = doc.value == (allow ? L"beforeafter" : L"beforespeechafter") &&
                                  doc.cursor == (allow ? 6 : expectedCaret) && doc.selectionEnd == -1;
                const bool ok = wrote && safeResponse && claim == allow && consumed == claim && kept &&
                    confirmed == allow && doc.textAttempts == 1 + int(allow) &&
                    doc.textWrites == doc.textAttempts && !TextServiceTestAccess::canUndoSpeech(f.s) &&
                    triggered == (!allow && phase != "duplicate") && messages == 1 + int(phase == "duplicate");
                record(mode, phase, event, bound, triggered, claim, confirmed, kept, doc.textAttempts, ok);
            }
        }
    }

    // Calibrate each last callback on the unchanged path for this binary.
    for (const std::string phase : {"comparison", "transfer", "selection", "permission"}) {
        int last = 0;
        for (const std::string effect : {"clean", "word", "same", "move", "permission", "other"}) {
            Fixture f;
            auto* c = f.c;
            c->supportsEditSink = c->supportsTransactions = true;
            f.s->OnSetFocus(TRUE);
            expect(c->editSink);
            auto& doc = c->doc;
            f.stage();
            expect(f.enter() && claimUndo(f, 53));
            int calls = 0;
            bool fired = false;
            const bool allow = effect == "clean" || effect == "other";
            auto expected = allow ? std::wstring(L"beforeafter") : doc.value;
            LONG caret = allow ? 6 : 12;
            auto change = [&] {
                if (doc.textAttempts != 1 || ++calls != last || fired || effect == "clean") return;
                fired = true;
                if (effect == "other") {
                    auto* other = new Context;
                    c->boundary(false, other);
                    other->Release();
                    return;
                }
                c->boundary(false);
                c->boundary(true);
                if (effect == "word") doc.value.replace(6, 6, L"OTHER!");
                if (effect == "same") doc.value.replace(6, 6, L"speech");
                if (effect == "move") doc.cursor = caret = 11;
                if (effect == "permission") c->scope = IS_PRIVATE;
                expected = doc.value;
            };
            if (phase == "comparison") doc.onEndpoint = [&](LONG, LONG, LONG, LONG) { change(); };
            if (phase == "selection") doc.afterSelectionQuery = change;
            if (phase == "permission") c->onLockQuery = change;
            if (phase == "transfer")
                doc.afterTransfer = [&](DWORD, WCHAR*, ULONG, ULONG*) -> HRESULT { change(); return S_OK; };
            const bool consumed = dispatchUndo(f, c, 53);
            doc.onEndpoint = {};
            doc.afterTransfer = {};
            doc.afterSelectionQuery = {};
            c->onLockQuery = {};
            if (effect == "clean") last = calls;
            const bool confirmed = TextServiceTestAccess::speechUndoConfirmed(f.s);
            const bool kept = doc.value == expected && doc.cursor == caret && doc.selectionEnd == -1;
            BOOL eaten = FALSE;
            f.s->OnKeyUp(c, 'Z', 53, &eaten);
            const bool replay = claimUndo(f, 54);
            if (replay) dispatchUndo(f, c, 54);
            const bool ok = last > 0 && consumed && fired == (effect != "clean") &&
                confirmed == allow && kept && doc.textAttempts == 1 + int(allow) &&
                doc.textWrites == doc.textAttempts && !replay && !TextServiceTestAccess::canUndoSpeech(f.s);
            record("undo", phase, effect, c->transactions != nullptr, fired, true,
                   confirmed, kept, doc.textAttempts, ok);
        }
    }
    for (const std::string phase : {"focus", "reentry", "unsupported"}) {
        Fixture f;
        auto* c = f.c;
        c->supportsEditSink = true;
        c->supportsTransactions = phase != "unsupported";
        if (phase == "reentry") c->duringTransactionAdvice = [&] { f.s->OnSetFocus(FALSE); };
        f.s->OnSetFocus(TRUE);
        const bool bound = c->transactions != nullptr;
        const bool first = phase == "focus" ? (bound && c->editSink) :
            phase == "unsupported" ? (!bound && c->editSink) : (!bound && !c->editSink);
        f.s->OnSetFocus(FALSE);
        const bool detached = !c->transactions && !c->editSink;
        c->supportsTransactions = true;
        f.s->OnSetFocus(TRUE);
        const bool rebound = c->transactions && c->editSink;
        f.s->OnSetFocus(FALSE);
        const bool ok = first && detached && rebound && !c->transactions && !c->editSink &&
            c->unadvised == (phase == "unsupported" ? 1 : 2);
        record("binding", phase, "lifecycle", bound, false, false, false, detached, 0, ok);
    }
    std::cout << "TX_RESULT cases=" << cases << " failures=" << failures
              << " objects=" << objectCount << std::endl;
    return failures || objectCount ? 1 : 0;
}

// A status pulse is visible even when the final text, caret and status match.
// The old shortcut must not erase a silent same-position replacement.
static int speechStatusChecks() {
    int total = 0, errors = 0;
    for (const std::string trigger : {"enter", "click", "deferred"}) {
        for (const std::string phase : {"ready", "claimed", "inquired-again", "grant"}) {
            for (const std::string event : {"normal", "foreign", "read-only", "loading", "unchanged"}) {
                ++total;
                bool ok = false;
                std::cout << "UNDO_STATUS trigger=" << trigger << " phase=" << phase << " event=" << event;
                try {
                    Fixture f;
                    auto* c = f.c;
                    c->supportsEditSink = c->supportsStatus = true;
                    f.s->OnSetFocus(TRUE);
                    expect(c->statusSink && c->editSink);
                    auto& doc = c->doc;
                    f.stage();
                    if (trigger == "enter") expect(f.enter());
                    else {
                        c->deferred = trigger == "deferred";
                        expect(TextServiceTestAccess::click(f.s, c, "speech"));
                        if (c->deferred) {
                            c->deferred = false;
                            expect(c->queued.size() == 1);
                            c->writeClient = 203;
                            const auto results = c->flush();
                            c->writeClient.reset();
                            expect(results.size() == 1 && results.front() == S_OK);
                        }
                    }
                    expect(doc.value == L"beforespeechafter" && doc.cursor == 12 &&
                           doc.textWrites == 1 && TextServiceTestAccess::canUndoSpeech(f.s));
                    const bool allow = event == "normal" || event == "foreign";
                    bool fired = false;
                    auto pulse = [&] {
                        fired = true;
                        if (event == "normal") return;
                        auto* target = event == "foreign" ? new Context : nullptr;
                        c->documentStatus.dwDynamicFlags = event == "loading" ? TS_SD_LOADING : TS_SD_READONLY;
                        c->signalStatus(target);
                        if (!allow && event != "unchanged") {
                            doc.value.erase(6, 6);
                            doc.value.insert(6, L"speech");
                        }
                        c->documentStatus.dwDynamicFlags = 0;
                        c->signalStatus(target);
                        if (target) target->Release();
                    };
                    if (phase == "ready") pulse();
                    const bool claimed = claimUndo(f, 131);
                    if (phase == "claimed" || phase == "inquired-again") pulse();
                    const bool repeated = phase != "inquired-again" || claimUndo(f, 131);
                    if (phase == "grant") c->beforeWriteSession = pulse;
                    const bool taken = claimed && dispatchUndo(f, c, 131);
                    c->beforeWriteSession = {};
                    const bool intact = doc.value == (allow ? L"beforeafter" : L"beforespeechafter") &&
                        doc.cursor == (allow ? 6 : 12) && doc.selectionEnd < 0 &&
                        doc.textAttempts == 1 + allow && doc.textWrites == doc.textAttempts;
                    const bool expired = !TextServiceTestAccess::canUndoSpeech(f.s);
                    BOOL eaten = FALSE;
                    f.s->OnKeyUp(c, 'Z', 131, &eaten);
                    const auto saved = doc.value;
                    const auto position = doc.cursor;
                    const bool retry = TextServiceTestAccess::stageVoice(f.s, c, "retry") && f.enter() &&
                        claimUndo(f, 132) && dispatchUndo(f, c, 132) &&
                        doc.value == saved && doc.cursor == position;
                    ok = fired && repeated && (claimed || (!allow && phase == "ready")) &&
                        taken == claimed && intact && expired && retry &&
                        c->statusDeliveries == (event == "normal" ? 0 : 2);
                    std::cout << " claimed=" << claimed << " taken=" << taken << " intact=" << intact
                              << " retired=" << expired << " fresh=" << retry;
                } catch (const std::exception& error) {
                    std::cout << " fixture=" << error.what();
                }
                if (!ok) ++errors;
                std::cout << " ok=" << ok << std::endl;
            }
        }
    }
    for (const std::string when : {"before-key", "after-claim", "after-replace"}) {
        ++total;
        bool ok = false;
        try {
            Fixture f;
            f.c->supportsEditSink = f.c->supportsStatus = true;
            f.s->OnSetFocus(TRUE);
            f.stage();
            expect(f.enter() && TextServiceTestAccess::canUndoSpeech(f.s));
            if (when == "after-claim") expect(claimUndo(f, 133));
            f.c->documentStatus.dwDynamicFlags = TS_SD_READONLY;
            f.c->signalStatus();
            f.c->documentStatus.dwDynamicFlags = 0;
            f.c->signalStatus();
            if (when == "after-replace") {
                expect(TextServiceTestAccess::stageVoice(f.s, f.c, "fresh") && f.enter());
                expect(TextServiceTestAccess::canUndoSpeech(f.s));
            }
            WindowsPersonalTestAccess::refreshHostEdit(f.s);
            if (when == "before-key") expect(!claimUndo(f, 133));
            if (when == "after-claim") expect(dispatchUndo(f, f.c, 133));
            if (when == "after-replace") expect(claimUndo(f, 134) && dispatchUndo(f, f.c, 134));
            const auto& doc = f.c->doc;
            ok = !TextServiceTestAccess::canUndoSpeech(f.s) && doc.value == L"beforespeechafter" &&
                doc.cursor == 12 && doc.selectionEnd < 0 && doc.textWrites == (when == "after-replace" ? 3 : 1);
        } catch (const std::exception&) {}
        std::cout << "UNDO_REFRESH when=" << when << " ok=" << ok << std::endl;
        if (!ok) ++errors;
    }
    std::cout << "UNDO_STATUS_TOTAL cases=" << total << " failures=" << errors
              << " objects=" << objectCount << std::endl;
    return errors || total != 63 || objectCount ? 1 : 0;
}

#ifdef WANGSHU_ISOLATED_TSF_HOST
// A claimed key can outlive a transaction, even when the next editor restores
// both the same text and the same selection. Only the ordinary enclosing
// transaction may start between requesting the undo and receiving its cookie.
static int speechUndoEntryChecks() {
    int total = 0, failures = 0;
    for (const std::string trigger : {"enter", "click", "queue"}) {
        for (const std::string phase : {"claimed", "repeated", "status", "grant"}) {
            for (const std::string event : {"normal", "unsupported", "foreign", "prior-empty",
                                            "interrupted", "same-text"}) {
                ++total;
                bool ok = false;
                const bool allow = event != "interrupted" && event != "same-text";
                std::cout << "UNDO_ENTRY trigger=" << trigger << " phase=" << phase
                          << " event=" << event << " allow=" << allow;
                try {
                    Fixture f;
                    auto* c = f.c;
                    auto& doc = c->doc;
                    c->supportsEditSink = true;
                    c->supportsTransactions = event != "unsupported";
                    f.s->OnSetFocus(TRUE);
                    expect(c->editSink && bool(c->transactions) == c->supportsTransactions);
                    f.stage();
                    if (trigger == "enter") expect(f.enter());
                    else {
                        c->deferred = trigger == "queue";
                        expect(TextServiceTestAccess::click(f.s, c, "speech"));
                        if (c->deferred) {
                            c->deferred = false;
                            expect(c->queued.size() == 1);
                            c->writeClient = 203;
                            c->boundary(true);
                            const auto result = c->flush();
                            c->boundary(false);
                            c->writeClient.reset();
                            expect(result.size() == 1 && result.front() == S_OK);
                        }
                    }
                    expect(doc.value == L"beforespeechafter" && doc.cursor == 12 &&
                           doc.selectionEnd < 0 && doc.textAttempts == 1 && doc.textWrites == 1 &&
                           TextServiceTestAccess::canUndoSpeech(f.s));
                    if (event == "prior-empty") {
                        c->boundary(true);
                        c->boundary(false);
                    }

                    int fired = 0;
                    auto interrupt = [&] {
                        ++fired;
                        if (event == "normal" || event == "prior-empty") return;
                        if (event == "foreign") {
                            auto* other = new Context;
                            c->boundary(true, other);
                            c->boundary(false, other);
                            other->Release();
                            return;
                        }
                        // RequestEditSession has already opened the enclosing
                        // transaction at grant. Close it and open its successor.
                        const bool atGrant = phase == "grant";
                        c->boundary(!atGrant);
                        if (event == "same-text") doc.value.replace(6, 6, L"speech");
                        c->boundary(atGrant);
                    };
                    const auto moves = doc.selectionAttempts;
                    const bool claimed = claimUndo(f, 141);
                    if (phase == "claimed" || phase == "repeated") interrupt();
                    const bool repeated = phase != "repeated" || claimUndo(f, 141);
                    if (phase == "status") c->onStatus = interrupt;
                    if (phase == "grant") c->beforeWriteSession = interrupt;
                    const bool consumed = claimed && dispatchUndo(f, c, 141);
                    c->onStatus = {};
                    c->beforeWriteSession = {};
                    const bool kept = doc.value == (allow ? L"beforeafter" : L"beforespeechafter") &&
                        doc.cursor == (allow ? 6 : 12) && doc.selectionEnd < 0 &&
                        (allow || doc.selectionAttempts == moves);
                    const int writes = doc.textWrites;
                    const bool confirmed = TextServiceTestAccess::speechUndoConfirmed(f.s);
                    const bool retired = !TextServiceTestAccess::canUndoSpeech(f.s);
                    const bool once = doc.textAttempts == writes && writes == 1 + int(allow);
                    BOOL eaten = FALSE;
                    f.s->OnKeyUp(c, 'Z', 141, &eaten);
                    const auto saved = doc.value;
                    const auto position = doc.cursor;
                    const bool fresh = TextServiceTestAccess::stageVoice(f.s, c, "fresh") &&
                        f.enter() && claimUndo(f, 142) && dispatchUndo(f, c, 142) &&
                        doc.textAttempts == writes + 2 && doc.textWrites == writes + 2 &&
                        doc.value == saved && doc.cursor == position && doc.selectionEnd < 0 &&
                        !TextServiceTestAccess::canUndoSpeech(f.s);
                    ok = fired == 1 && claimed && repeated && consumed && kept && once &&
                        confirmed == allow && retired && fresh;
                    std::cout << " fired=" << fired << " claimed=" << claimed << " repeated=" << repeated
                              << " consumed=" << consumed << " confirmed=" << confirmed << " kept=" << kept
                              << " writes=" << writes << " retired=" << retired << " fresh=" << fresh;
                } catch (const std::exception& error) {
                    std::cout << " fixture=" << error.what();
                }
                std::cout << " ok=" << ok << std::endl;
                if (!ok) ++failures;
            }
        }
    }
    std::cout << "UNDO_ENTRY_TOTAL cases=" << total << " failures=" << failures
              << " objects=" << objectCount << std::endl;
    return total == 72 && !failures && !objectCount ? 0 : 1;
}
#endif

int main(int argc,char** argv){
#ifdef WANGSHU_ISOLATED_TSF_HOST
 if (argc == 3 && std::string(argv[2]) == "undo-entry") return speechUndoEntryChecks();
#endif
 if (argc == 3 && std::string(argv[2]) == "undo-status") return speechStatusChecks();
 // Exercise formatter persistence and the undo contract without the helper
 // process, pointer suites, clipboard, or a real TSF context.
 if (argc == 3 && (std::string(argv[2]) == "format" || std::string(argv[2]) == "undo")) {
     if (std::string(argv[2]) == "format") formatSuite(std::filesystem::path(argv[1]));
     else voiceUndoSuite();
     std::cout << "VOICE_" << argv[2] << " passed=" << passed << " failed=" << failed
               << " objects=" << objectCount << std::endl;
     return !passed || failed || objectCount ? 1 : 0;
 }

 if(argc==3&&std::string(argv[2])=="transaction")return transactionChecks();
 if(argc==3&&std::string(argv[2])=="sample") {
     const int sample = speechUndoSamplingChecks();
     const int tail = speechUndoTailChecks();
     return sample || tail;
 }
 if(argc==3&&std::string(argv[2])=="submit")return speechSubmitChecks();
 if(argc==3&&std::string(argv[2])=="confirm")return speechUndoReplyChecks();
 if(argc==3&&std::string(argv[2])=="voice-read")return voiceReadChecks();
 if(argc==3&&std::string(argv[2])=="access")return actionAccessChecks(std::filesystem::path(argv[1]));
 speechSubmissionOwnership();
 speechUndoTransferChecks();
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
