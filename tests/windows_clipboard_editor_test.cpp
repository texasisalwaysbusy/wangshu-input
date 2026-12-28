// Production TSF key, candidate and edit routes against synthetic text stores.
#define main existing_tsf_main
#include "tsf_edit_test.cpp"
#undef main
#include "tsf_edit_record.h"

struct WindowsClipboardTestAccess {
    static void store(TextService* service,std::shared_ptr<wangshu::ClipboardStore> store) {
        service->clipboardStore=std::move(store);
    }
    static void open(TextService* service,ITfContext* context) {service->startClipboard(context);}
    static bool visible(TextService* service) {return static_cast<bool>(service->clipboardPanel);}
    static HRESULT scope(TextService* service,ITfContext* context) {
        return service->runSynchronousEdit(context,TF_ES_READ,[&](TfEditCookie cookie){
            return service->clipboardScope(context,cookie,true);
        });
    }
};

namespace {
std::string fixtureSeal(const std::string& text) {return "FIXTURE:"+text;}
std::string fixtureOpen(const std::string& bytes) {
    if (bytes.rfind("FIXTURE:",0)!=0) throw std::runtime_error("invalid fixture");
    return bytes.substr(8);
}
}

int main(int argc,char** argv) {
    try {
        if (argc!=2) return 2;
        const auto dir=std::filesystem::absolute(std::filesystem::path(argv[1]));
        if (dir.root_name()!=L"E:") return 2;
        const auto now=wangshu::WindowsPersonalStore::learningNow();
        auto history=std::make_shared<wangshu::ClipboardStore>((dir/L"synthetic-clipboard.dat").wstring(),
            wangshu::ClipboardStore::Protection{fixtureSeal,fixtureOpen});
        history->configure("",true,7,now);
        const std::string sample=u8"Hi 中 Hi 👩🏽‍💻\r\n";
        auto record=[&]{return history->record([&]{return std::optional<std::string>(sample);},now);};
        check(record(),"create owned clipboard fixture without system clipboard access");

        moduleHandle=GetModuleHandleW(nullptr);
        auto* service=new TextService;
        auto* manager=new Manager;
        auto* first=new Context;
        auto* second=new Context;
        manager->supportsUI=true;
        auto focus=[&](Context* target) {
            if (manager->document) service->OnSetFocus(FALSE);
            first->documentManager=second->documentManager=nullptr;
            drop(manager->document);
            manager->document=new DocumentManager(target);
            target->documentManager=manager->document;
        };
        focus(first);
        check(SUCCEEDED(service->ActivateEx(manager,411,TF_TMAE_UIELEMENTENABLEDONLY)),
              "activate clipboard route with host-owned candidate interface");
        WindowsClipboardTestAccess::store(service,history);
        auto reset=[&] {
            focus(first);
            first->doc=Document{};
            first->doc.value=L"Hi AZ";
            first->doc.cursor=4;
            first->scope=IS_DEFAULT;
            first->selections=first->fullReads=0;
        };
        auto preflight=[&](Context* context,WPARAM key) {
            BOOL eaten=FALSE;
            if (FAILED(scriptedTestKeyDown(service,context,key,&eaten))) throw std::runtime_error("key preflight failed");
            return eaten!=FALSE;
        };
        auto dispatch=[&](Context* context,WPARAM key) {
            BOOL eaten=FALSE;
            if (FAILED(scriptedKeyDown(service,context,key,&eaten))) throw std::runtime_error("key dispatch failed");
            return eaten!=FALSE;
        };
        auto press=[&](Context* context,WPARAM key){return preflight(context,key)&&dispatch(context,key);};
        auto panel=[&]{WindowsClipboardTestAccess::open(service,first);return WindowsClipboardTestAccess::visible(service);};
        auto candidate=[&] {
            ITfCandidateListUIElementBehavior* element=nullptr;
            if(!manager->element||FAILED(manager->element->QueryInterface(IID_ITfCandidateListUIElementBehavior,
                reinterpret_cast<void**>(&element)))) throw std::runtime_error("candidate interface missing");
            return element;
        };
        auto candidateText=[&](ITfCandidateListUIElementBehavior* element,UINT index) {
            BSTR text=nullptr;
            if (FAILED(element->GetString(index,&text))||!text) throw std::runtime_error("candidate text missing");
            std::wstring result(text,SysStringLen(text));
            SysFreeString(text);
            return result;
        };

        bool ownership = true;
        // These keys must have no previous claim. Run before the inquiry,
        // release and focus cases, which deliberately leave retired slots.
        for (bool split : {false,true}) {
            for (WPARAM key : std::initializer_list<WPARAM>{
                     '1',VK_RETURN,VK_SPACE,VK_BACK,VK_ESCAPE,VK_NEXT,VK_PRIOR}) {
                reset();
                if (!panel() || (split && (!press(first,'2') || !press(first,'1'))))
                    throw std::runtime_error("unpaired menu key setup");
                auto& doc = first->doc;
                const auto body = doc.value;
                const auto caret = doc.cursor;
                const auto selection = doc.selectionEnd;
                const int writes = doc.textAttempts, moves = doc.selectionAttempts;
                const int begins = manager->begins, ends = manager->ends;
                // In split mode '1' repeats an already dispatched insertion.
                const bool used = dispatch(first,key);
                const bool intact = used && WindowsClipboardTestAccess::visible(service) &&
                    manager->element && manager->begins == begins && manager->ends == ends &&
                    doc.value == body && doc.cursor == caret && doc.selectionEnd == selection &&
                    doc.textAttempts == writes && doc.selectionAttempts == moves;
                const auto expected = split ? std::wstring(L"Hi AZ") : L"Hi A" + wide(sample) + L"Z";
                const bool fresh = press(first,'1') && doc.textAttempts == writes + 1 && doc.value == expected;
                const bool ok = intact && fresh;
                std::cout << "CLIP_DIRECT split=" << split << " key=" << key << " consumed=" << used
                          << " intact=" << intact << " fresh=" << fresh << " ok=" << ok << "\n";
                ownership &= ok;
            }
        }
        for (WPARAM key : std::initializer_list<WPARAM>{'1',VK_BACK,VK_ESCAPE,VK_RETURN,VK_SPACE}) {
            reset();
            auto& doc = first->doc;
            const bool paste = key != VK_BACK && key != VK_ESCAPE;
            const bool initial = panel() && press(first,key) && !WindowsClipboardTestAccess::visible(service)
                    && doc.textAttempts == int(paste) && doc.value == (paste ? L"Hi A"+wide(sample)+L"Z" : L"Hi AZ");
            const auto body = doc.value;
            const LONG caret = doc.cursor, selection = doc.selectionEnd;
            const int writes = doc.textAttempts, moves = doc.selectionAttempts;
            const bool voice = key == VK_RETURN || key == VK_SPACE;
            if (voice && !TextServiceTestAccess::stageVoice(service,first,"sample"))
                throw std::runtime_error("synthetic voice review setup");
            const bool safe = dispatch(first,key) && doc.value == body && doc.cursor == caret
                    && doc.selectionEnd == selection && doc.textAttempts == writes && doc.selectionAttempts == moves
                    && (!voice || TextServiceTestAccess::hasVoice(service));
            const bool fresh = voice ? press(first,key) && !TextServiceTestAccess::hasVoice(service)
                    && doc.textAttempts == writes + 1
                    : panel() && press(first,key) && !WindowsClipboardTestAccess::visible(service)
                      && doc.textAttempts == writes + int(paste);
            const bool ok = initial && safe && fresh;
            std::cout << "CLIP_CLOSED key=" << key << " initial=" << initial << " safe=" << safe
                      << " fresh=" << fresh << " ok=" << ok << "\n";
            ownership &= ok;
        }
        reset();
        const bool letter = panel() && dispatch(first,'N') && !WindowsClipboardTestAccess::visible(service)
                && TextServiceTestAccess::pendingText(service) == "n" && first->doc.value == L"Hi AnZ"
                && first->doc.textAttempts == 1;
        std::cout << "CLIP_LETTER ok=" << letter << "\n";
        ownership &= letter;
        for (WPARAM key : std::initializer_list<WPARAM>{'1', VK_SPACE, VK_RETURN}) {
            for (const std::string mode : {"fresh", "again", "next", "next-up", "released",
                                           "voice-test-up", "voice-up", "voice-other"}) {
                const bool voice = mode.find("voice-") == 0;
                if (voice && key == '1') continue;
                reset();
                second->doc = Document{};
                second->doc.value = L"Second";
                second->doc.cursor = 6;
                second->scope = IS_DEFAULT;
                if (!panel() || !preflight(first, key))
                    throw std::runtime_error("cannot claim the first history action");
                BOOL eaten = FALSE;
                if (mode == "voice-test-up" || mode == "released")
                    service->OnTestKeyUp(first, key, 0, &eaten);
                if (mode == "voice-up")
                    service->OnKeyUp(first, key, 0, &eaten);
                if (mode == "voice-other" && !preflight(first, VK_NEXT))
                    throw std::runtime_error("cannot queue a page key");
                focus(second);
                if (voice) {
                    if (!TextServiceTestAccess::stageVoice(service, second, "sample"))
                        throw std::runtime_error("cannot stage synthetic voice");
                } else {
                    WindowsClipboardTestAccess::open(service, second);
                    if (!WindowsClipboardTestAccess::visible(service))
                        throw std::runtime_error("cannot open the second history");
                }
                if (mode == "next" || mode == "next-up") {
                    if (!preflight(second, VK_NEXT))
                        throw std::runtime_error("cannot preflight the other key");
                    if (mode == "next-up") service->OnTestKeyUp(second, VK_NEXT, 0, &eaten);
                }
                if (mode == "fresh") service->OnTestKeyUp(second, key, 0, &eaten);
                const bool repeat = mode == "again" || mode == "next" || mode == "next-up";
                const bool routed = mode == "fresh" ||
                    ((!repeat || preflight(second, key)) && dispatch(second, key));
                const auto lateWrites = second->doc.textWrites;
                const bool changed = second->doc.value != L"Second";
                const bool confirmed = voice && second->doc.value == L"Secondsample";
                const bool intact = first->doc.value == L"Hi AZ" && !first->doc.textAttempts &&
                    second->doc.value == L"Second" && !second->doc.textAttempts &&
                    !second->doc.selectionAttempts && second->doc.cursor == 6 &&
                    (voice ? TextServiceTestAccess::hasVoice(service)
                           : WindowsClipboardTestAccess::visible(service));
                service->OnKeyUp(second, VK_NEXT, 0, &eaten);
                service->OnKeyUp(second, key, 0, &eaten);
                const bool fresh = intact && press(second, key) && second->doc.textAttempts == 1 &&
                    second->doc.value == (voice ? L"Secondsample" : L"Second" + wide(sample));
                const bool ok = routed && intact && fresh;
                std::cout << "OWNER key=" << key << " mode=" << mode << " consumed=" << routed
                          << " writes=" << lateWrites << " changed=" << changed << " voiceCommit=" << confirmed
                          << " intact=" << intact << " fresh=" << fresh << " ok=" << ok << "\n";
                ownership &= ok;
            }
        }
        second->doc = Document{};

        reset();
        bool typed=true;
        for(WPARAM key:std::initializer_list<WPARAM>{VK_OEM_5,VK_OEM_5,'C','L','I','P'})
            typed=press(first,key)&&typed;
        check(typed&&TextServiceTestAccess::pendingText(service)==wangshu::clipboard_edit::Command,
              "scripted keyboard inputs the clipboard alias into the owned composition");
        check(press(first,VK_RETURN)&&WindowsClipboardTestAccess::visible(service)&&
              first->doc.value==L"Hi AZ"&&first->doc.cursor==4,
              "keyboard command opens history and removes only its own composition");
        auto* previous=candidate();
        check(candidateText(previous,0).find(L"插入")!=std::wstring::npos&&
              candidateText(previous,1).find(L"拆词")!=std::wstring::npos,
              "host candidate UI receives whole-insert and split actions");
        check(press(first,'2')&&first->doc.value==L"Hi AZ","split opens without writing text");
        check(previous->Finalize()==E_UNEXPECTED,"retired history candidate cannot select a newly displayed block");
        previous->Release();
        auto* tokens=candidate();
        UINT count=0;
        tokens->GetCount(&count);
        check(count==8&&candidateText(tokens,0)==L"Hi"&&candidateText(tokens,2)==L"中"&&
              candidateText(tokens,6)==L"👩🏽‍💻"&&candidateText(tokens,7)==L"〔换行〕",
              "token list preserves ASCII words, Chinese, emoji sequence and CRLF");
        tokens->Release();
        check(press(first,'1')&&press(first,'7')&&press(first,'5')&&
              first->doc.value==L"Hi AHi👩🏽‍💻HiZ",
              "split inserts blocks in selection order without replacing surrounding text");
        check(press(first,'1')&&first->doc.value==L"Hi A👩🏽‍💻HiZ"&&
              first->doc.cursor==static_cast<LONG>(std::wstring(L"Hi A👩🏽‍💻Hi").size()),
              "deselecting the first duplicate removes its own middle span and restores the caret");
        check(press(first,'1')&&first->doc.value==L"Hi A👩🏽‍💻HiHiZ",
              "selecting a removed token again appends at the new time");
        check(press(first,VK_BACK)&&WindowsClipboardTestAccess::visible(service)&&first->doc.value==L"Hi A👩🏽‍💻HiHiZ",
              "return to history retains already inserted blocks");
        check(press(first,VK_ESCAPE)&&!WindowsClipboardTestAccess::visible(service),
              "closing history preserves committed text");

        reset();
        check(panel()&&press(first,'1')&&first->doc.value==L"Hi AHi 中 Hi 👩🏽‍💻\r\nZ"&&
              first->doc.textWrites==1&&!WindowsClipboardTestAccess::visible(service),
              "whole insertion preserves exact clipboard text, prefix and suffix in one write");
        reset();
        first->doc.selectionEnd=1;
        check(SUCCEEDED(WindowsClipboardTestAccess::scope(service,first)),
              "explicit normal scope can be checked while the host has a selection");
        check(!panel()&&first->doc.textWrites==0,"noncollapsed selection cannot open an unverified insertion session");
        reset();
        first->scope=IS_PASSWORD;
        check(FAILED(WindowsClipboardTestAccess::scope(service,first))&&!panel()&&
              first->fullReads==0&&first->doc.textWrites==0,
              "password scope rejects the panel before any document read");
        reset();
        check(panel(),"open before scope changes");
        first->scope=IS_PRIVATE;
        check(press(first,'1')&&first->doc.textWrites==0&&!WindowsClipboardTestAccess::visible(service),
              "private scope appearing after open blocks insertion");
        reset();
        check(panel()&&preflight(first,'1'),"claim a clipboard key before focus changes");
        const auto secondText=second->doc.value;
        focus(second);
        check(dispatch(second,'1')&&first->doc.textWrites==0&&second->doc.value==secondText&&second->doc.textWrites==0,
              "stale key dispatch is consumed without writing either field");
        reset();
        check(panel()&&preflight(first,'1'),"reserve a history key before the candidate view changes");
        auto* historyView=candidate();
        const bool splitSelected=SUCCEEDED(historyView->SetSelection(1))&&SUCCEEDED(historyView->Finalize());
        historyView->Release();
        check(splitSelected&&preflight(first,'1')&&dispatch(first,'1')&&first->doc.textWrites==0&&
              first->doc.value==L"Hi AZ"&&WindowsClipboardTestAccess::visible(service),
              "repeated preflight cannot turn an old whole-paste key into a split insertion");
        reset();
        check(panel()&&preflight(first,'1'),"reserve a history key before another field opens its panel");
        focus(second);
        second->doc=Document{};
        second->doc.value=L"Second";
        second->doc.cursor=6;
        second->scope=IS_DEFAULT;
        WindowsClipboardTestAccess::open(service,second);
        check(WindowsClipboardTestAccess::visible(service)&&preflight(second,'1')&&dispatch(second,'1')&&
              first->doc.textWrites==0&&second->doc.textWrites==0&&second->doc.value==L"Second",
              "repeated preflight consumes a retired field key without pasting into the new field");
        if(WindowsClipboardTestAccess::visible(service)){
            BOOL keyUpEaten=TRUE;
            service->OnTestKeyUp(second,'1',0,&keyUpEaten);
            check(!keyUpEaten&&press(second,'1')&&second->doc.textWrites==1&&
                  second->doc.value==L"SecondHi 中 Hi 👩🏽‍💻\r\n",
                  "a new key after release can paste in the new field exactly once");
        }
        second->doc=Document{};
        second->doc.value=secondText;

        reset();
        check(panel()&&preflight(first,'1'),"claim a key that the host will release without dispatching");
        focus(second);
        second->doc.cursor=0;
        WindowsClipboardTestAccess::open(service,second);
        BOOL releasedKeyEaten=TRUE;
        service->OnTestKeyUp(second,'1',0,&releasedKeyEaten);
        check(!releasedKeyEaten&&press(second,'1')&&second->doc.textWrites==1,
              "key release discards an undelivered claim before a fresh press");
        second->doc=Document{};
        second->doc.value=secondText;
        reset();
        check(panel()&&press(first,'2')&&press(first,'1'),"open and insert a token before caret moves");
        first->doc.cursor=1;
        check(press(first,'1')&&first->doc.value==L"Hi AHiZ"&&first->doc.textWrites==1,
              "caret move blocks undo even when the same token exists elsewhere");
        reset();
        check(panel(),"open before same-position external document change");
        first->doc.value=L"Hi BZ";
        check(press(first,'1')&&first->doc.value==L"Hi BZ"&&first->doc.textWrites==0,
              "same-offset document change rejects a pending paste");
        auto lateBodyChange=[&](const std::wstring& changed, bool splitUndo) {
            reset();
            check(panel(),"open before final input-scope verification");
            if(splitUndo) {
                check(press(first,'2')&&press(first,'1')&&first->doc.value==L"Hi AHiZ",
                      "insert an owned block before testing late withdrawal");
            }
            const auto initialWrites=first->doc.textWrites;
            const auto captureTarget=first->fullReads+2; // verification and read/write capture
            const auto caret=first->doc.cursor;
            bool changedDuringScope=false;
            first->onInputScope=[&] {
                if(changedDuringScope||first->fullReads!=captureTarget)return;
                changedDuringScope=true;
                first->doc.value=changed;
            };
            const bool acceptedKey=press(first,'1');
            first->onInputScope={};
            const bool preserved=first->doc.value==changed&&first->doc.cursor==caret&&
                first->doc.textWrites==initialWrites&&!WindowsClipboardTestAccess::visible(service);
            std::cout<<"LATE "<<(splitUndo?"withdraw":"insert")<<" callback="<<changedDuringScope
                     <<" body_preserved="<<(first->doc.value==changed)
                     <<" additional_writes="<<(first->doc.textWrites-initialWrites)<<" panel_closed="
                     <<!WindowsClipboardTestAccess::visible(service)<<'\n';
            check(acceptedKey&&changedDuringScope,"fixture applies same-offset change at the final scope query");
            return preserved;
        };
        const bool withdrawalPreserved=lateBodyChange(L"Hi AXXZ",true);
        const bool insertionPreserved=lateBodyChange(L"Hi BZ",false);
        check(withdrawalPreserved,"late host replacement survives obsolete split withdrawal");
        check(insertionPreserved,"late host edit rejects whole insertion before SetText");

        auto suffixChange=[&](bool duringScope,bool withdraw) {
            reset();
            check(panel(),"open panel before trailing text changes");
            if(withdraw) check(press(first,'2')&&press(first,'1'),"insert a block before changing the suffix");
            const auto caret=first->doc.cursor;
            const auto writes=first->doc.textWrites;
            const auto expected=first->doc.value.substr(0,caret)+L"Q";
            const auto target=first->fullReads+3;
            bool prefixRead=false,changed=false;
            auto mutate=[&] {
                if(!prefixRead||changed)return;
                changed=true;
                first->doc.value=expected;
            };
            first->doc.onRangeRead=[&](LONG left,LONG right) {
                if(first->fullReads==target&&left==0&&right==caret) {
                    prefixRead=true;
                    if(!duringScope)mutate();
                }
            };
            first->onInputScope=mutate;
            const bool accepted=press(first,'1');
            first->onInputScope={};
            first->doc.onRangeRead={};
            std::cout<<"SUFFIX scope="<<duringScope<<" withdraw="<<withdraw<<" changed="<<changed
                     <<" writes="<<first->doc.textWrites-writes<<'\n';
            return accepted&&changed&&first->doc.textWrites==writes&&first->doc.value==expected&&
                   first->doc.cursor==caret&&!WindowsClipboardTestAccess::visible(service);
        };
        bool suffixSafe=true;
        for(bool scope:{false,true})for(bool withdraw:{false,true})
            suffixSafe=suffixChange(scope,withdraw)&&suffixSafe;
        check(suffixSafe,"clipboard suffix change at the final prefix or following scope stops paste and withdrawal");

        auto lateStateChange=[&](const std::function<void()>& change) {
            reset();
            check(panel(),"open before late host state change");
            const auto target=first->fullReads+2;
            bool invoked=false;
            first->onInputScope=[&] {
                if(invoked||first->fullReads!=target)return;
                invoked=true;
                change();
            };
            const bool accepted=press(first,'1');
            first->onInputScope={};
            const bool stopped=accepted&&invoked&&first->doc.value==L"Hi AZ"&&
                first->doc.textWrites==0&&!WindowsClipboardTestAccess::visible(service);
            first->doc.noFull=first->doc.noRead=false;
            return stopped;
        };
        check(lateStateChange([&]{first->doc.selectionEnd=1;}),
              "late noncollapsed selection rejects the original insertion range");
        check(lateStateChange([&]{first->doc.cursor=1;}),
              "late caret movement stops insertion without restoring the old caret");
        check(lateStateChange([&]{first->scope=IS_PRIVATE;}),
              "late private scope rejects insertion");
        check(lateStateChange([&]{first->doc.noFull=true;}),
              "late snapshot failure stops before SetText");
        check(lateStateChange([&]{first->doc.noRead=true;}),
              "late text read failure stops before SetText");
        check(lateStateChange([&]{focus(second);focus(first);})&&second->doc.value==secondText&&
              second->doc.textWrites==0,
              "focus away and back during final scope query retires the old session");

        reset();
        check(panel(),"open before successful write with unreadable result");
        auto* unconfirmed=candidate();
        first->doc.afterWrite=[&]{first->doc.noRead=true;};
        check(press(first,'1')&&first->doc.textWrites==1&&!WindowsClipboardTestAccess::visible(service),
              "successful write with failed readback closes the clipboard session");
        check(unconfirmed->Finalize()==E_UNEXPECTED&&first->doc.textWrites==1,
              "unconfirmed clipboard write cannot be replayed by its old candidate");
        unconfirmed->Release();

        reset();
        check(panel(),"open before another instance replaces a history identity");
        auto state=history->read(now);
        history->remove(state.revision,state.items[0].id,now);
        check(record()&&press(first,'1')&&first->doc.textWrites==0,
              "recreated text with a new stable identifier cannot use the old candidate");

        reset();
        check(panel(),"open before the host delays a synchronous transaction");
        first->afterRead=[&]{first->deferSynchronous=true;};
        check(press(first,'1')&&first->flush()==std::vector<HRESULT>{E_ABORT}&&first->doc.textWrites==0,
              "retained asynchronous callback is disarmed without a paste");
        first->deferSynchronous=false;
        reset();
        check(panel(),"open before host partial-write failure");
        first->doc.writeThenFail=true;
        check(press(first,'1')&&first->doc.textWrites==1&&first->selections==0&&
              !WindowsClipboardTestAccess::visible(service),"partial write is never replayed and closes the session");
        reset();
        check(panel(),"open before reentrant focus loss during SetText");
        first->doc.afterWrite=[&]{focus(second);};
        check(press(first,'1')&&first->doc.textWrites==1&&first->selections==0&&
              second->doc.value==secondText&&second->doc.textWrites==0,
              "focus loss inside write cannot move selection or edit the next field");

        auto changeScopeDuringRead=[&](const char* phase,int readsUntilPhase,int expectedWrites,
                                       int expectedSelections,bool shortText,bool finalPrefix=false) {
            reset();
            first->doc.value=shortText?L"Text":std::wstring(4200,L'A');
            first->doc.cursor=shortText?0:2200;
            const auto original=first->doc.value;
            if(readsUntilPhase>0) check(panel(),"open synthetic clipboard before changing scope during a read");
            const auto target=first->fullReads+std::max(1,readsUntilPhase);
            bool changed=false;
            int subsequentReads=0;
            first->doc.onRangeRead=[&](LONG left,LONG right) {
                if(changed) {
                    ++subsequentReads;
                } else if((readsUntilPhase < 4 && first->fullReads==target&&(!finalPrefix||(left==2048&&right==2200))) ||
                          (readsUntilPhase == 4 && first->doc.textWrites == 1 && first->selections == 0) ||
                          (readsUntilPhase == 5 && first->doc.textWrites == 1 && first->selections == 1)) {
                    changed=true;
                    first->scope=IS_PASSWORD;
                }
            };
            const bool accepted=readsUntilPhase==0||press(first,'1');
            if(readsUntilPhase==0) panel();
            first->doc.onRangeRead={};
            const bool closed=!WindowsClipboardTestAccess::visible(service);
            const auto expected=expectedWrites?original.substr(0,2200)+wide(sample)+original.substr(2200):original;
            const bool safe=accepted&&changed&&subsequentReads==0&&closed&&first->doc.value==expected&&
                first->doc.textWrites==expectedWrites&&first->selections==expectedSelections;
            std::cout<<"PRIVATE "<<phase<<" changed="<<changed<<" later_reads="<<subsequentReads
                     <<" text_writes="<<first->doc.textWrites<<" selection_writes="<<first->selections
                     <<" panel_closed="<<closed<<" safe="<<safe<<'\n';
            return safe;
        };
        const bool openGuard=changeScopeDuringRead("open",0,0,0,false);
        const bool singleGuard=changeScopeDuringRead("single-read-open",0,0,0,true);
        const bool verifyGuard=changeScopeDuringRead("verify",1,0,0,false);
        const bool initialGuard=changeScopeDuringRead("initial-write",2,0,0,false);
        const bool finalGuard=changeScopeDuringRead("final-write",3,0,0,false);
        check(changeScopeDuringRead("last-prefix",3,0,0,false,true),
              "clipboard privacy transition during the last prefix chunk prevents insertion");
        check(changeScopeDuringRead("last-empty-prefix",3,0,0,true),
              "clipboard privacy transition at the start of a short field prevents insertion");
        const bool placeGuard=changeScopeDuringRead("caret-placement",4,1,0,false);
        const bool confirmGuard=changeScopeDuringRead("result-confirmation",5,1,1,false);
        check(openGuard&&singleGuard&&verifyGuard&&initialGuard&&finalGuard&&placeGuard&&confirmGuard,
              "clipboard privacy transition does not read additional text or continue a retired action");

        reset();
        first->doc.value=std::wstring(4200,L'A');
        first->doc.cursor=2200;
        check(panel()&&press(first,'1')&&first->doc.textWrites==1&&first->selections==1&&
              first->doc.value==std::wstring(2200,L'A')+wide(sample)+std::wstring(2000,L'A')&&
              first->doc.cursor==2200+static_cast<LONG>(wide(sample).size()),
              "ordinary multi-chunk clipboard insertion preserves exact text and selection");

        bool reliable = true;
        for (int mode = 0; mode < 3; ++mode) {
            for (const std::string event : {"normal", "loading", "status", "lock", "lost", "late-private",
                    "replace", "pin", "roundtrip", "focus", "new-caret", "selection", "readback",
                    "automatic", "extra", "partial", "scope-lock", "scope-status", "drift"}) {
                if (event == "drift" && mode != 2) continue;
                reset();
                first->supportsEditSink = true;
                service->OnSetFocus(TRUE);
                if (!panel() || (mode && !press(first,'2')) || (mode == 2 && !press(first,'1')))
                    throw std::runtime_error("clipboard regression setup failed");
                if (!preflight(first,'1')) throw std::runtime_error("clipboard action not claimed");
                auto& doc = first->doc;
                const int writing = first->fullReads + 2;
                const auto original = doc.value;
                const int writes = doc.textAttempts, moves = doc.selectionAttempts;
                const bool post = event == "new-caret" || event == "selection" || event == "readback";
                const bool control = event == "normal" || event == "automatic" || event == "pin";
                const auto expected = mode == 0 ? L"Hi A" + wide(sample) + L"Z" :
                                      mode == 1 ? L"Hi AHiZ" : L"Hi AZ";
                const auto destination = static_cast<LONG>(expected.size()) - 1;
                bool fired = event == "normal", replaced = false;
                int readsAfterLoss = 0, copies = 0;
                if (event == "extra") { first->extraRange = true; fired = true; }
                if (event == "partial") { first->partialEnumeration = true; fired = true; }
                if (event == "scope-lock" || event == "scope-status") {
                    first->onInputScope = [&] {
                        if (!fired && first->writeClient && first->fullReads >= writing) {
                            if (event == "scope-lock") first->writeClient.reset();
                            else first->documentStatus.dwDynamicFlags = TS_SD_LOADING;
                            fired = true;
                        }
                    };
                }
                if (event == "loading") { first->documentStatus.dwDynamicFlags = TS_SD_LOADING; fired = true; }
                if (event == "status") { first->statusResult = E_FAIL; fired = true; }
                if (event == "lock") { first->lockResult = E_FAIL; fired = true; }
                if (event == "roundtrip") {
                    if (!first->editSink) throw std::runtime_error("synthetic sink not bound");
                    const auto caret = doc.cursor;
                    for (LONG pos : {1L,caret}) {
                        doc.cursor = pos;
                        auto* change = new SelectionEditRecord(true,nullptr,nullptr);
                        first->editSink->OnEndEdit(first,99,change);
                        change->Release();
                    }
                    fired = true;
                }
                if (event == "late-private") {
                    first->onInputScope = [&] {
                        if (!fired && first->writeClient && first->fullReads >= writing) {
                            first->onStatus = [&] { first->scope = IS_PRIVATE; fired = true; };
                        }
                    };
                }
                doc.onRangeRead = [&](LONG, LONG) {
                    if (fired && (event == "scope-lock" || event == "scope-status" || event == "late-private"))
                        ++readsAfterLoss;
                    if (fired || !first->writeClient) return;
                    if (event == "lost") { first->writeClient.reset(); fired = true; }
                    if (event == "focus") { focus(second); focus(first); fired = true; }
                    if (event == "readback" && doc.textAttempts > writes) { doc.cursor = 1; fired = true; }
                    if (event == "replace" || event == "pin") {
                        const auto current = history->read(now);
                        const auto item = current.items.at(0);
                        if (event == "pin") history->pin(current.revision,item.id,!item.pinned,now);
                        else {
                            history->remove(current.revision,item.id,now);
                            replaced = record() && history->read(now).items.at(0).id != item.id;
                        }
                        fired = true;
                    }
                };
                if (event == "drift") {
                    doc.afterClone = [&](LONG& begin, LONG& end) {
                        // Both live ranges drift after their snapshots were taken.
                        if (doc.textAttempts == writes && begin == 4 && end == 6 && (++copies % 2)) {
                            begin = 5;
                            fired = true;
                        }
                    };
                }
                if (event == "new-caret" || event == "selection" || event == "automatic") {
                    doc.afterWrite = [&] {
                        doc.cursor = event == "automatic" ? destination : 1;
                        if (event == "selection") doc.selectionEnd = 3;
                        fired = true;
                    };
                }
                const bool consumed = dispatch(first,'1');
                first->documentStatus = {};
                first->extraRange = first->partialEnumeration = false;
                first->lockResult = first->statusResult = S_OK;
                first->onInputScope = {};
                first->onStatus = {};
                doc.onRangeRead = {};
                doc.afterClone = {};
                doc.afterWrite = {};
                const int delta = doc.textAttempts - writes;
                const int moved = doc.selectionAttempts - moves;
                const bool kept = doc.value == (post || control ? expected : original);
                if (event == "drift") std::cout << "CLIP_SPAN copies=" << copies
                    << " retained=" << std::string(doc.value.begin(),doc.value.end()) << "\n";
                const bool ok = fired && consumed && kept && delta == int(post || control) &&
                    moved == int(control && event != "automatic") &&
                    (!post || (doc.cursor == 1 && doc.selectionEnd == (event == "selection" ? 3 : -1))) &&
                    (!control || doc.cursor == destination) && !readsAfterLoss &&
                    WindowsClipboardTestAccess::visible(service) == (control && mode != 0) &&
                    (event != "replace" || replaced) && second->doc.value == secondText && !second->doc.textAttempts;
                std::cout << "CLIP_EDIT mode=" << mode << " event=" << event << " fired=" << fired
                          << " consumed=" << consumed << " reads=" << readsAfterLoss << " writes=" << delta
                          << " selections=" << moved << " preserved=" << kept << " ok=" << ok << "\n";
                reliable &= ok;
            }
        }
        if (!reliable) std::cerr << "FAIL clipboard writes need a live target, current item and uninterrupted authority\n";

        service->Deactivate();
        service->Release();
        manager->Release();
        first->Release();
        second->Release();
        check(objectCount==0,"clipboard UI and edit sessions release both synthetic editors");
        check(ownership, "an unrelated key or an early release cannot transfer a clipboard press");
        if (!reliable) return 1;
        std::cout<<"PASS "<<checks<<" clipboard editor assertions\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"FAIL "<<e.what()<<'\n';
        return 1;
    }
}
