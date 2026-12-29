// Use the real TSF key path with bounded in-memory editor fixtures.
#define main existing_tsf_tests_main
#include "tsf_edit_test.cpp"
#undef main

#include "tsf_edit_record.h"

int main(int argc, char** argv) {
    // The original probe assumed unknown status still allowed a first
    // letter. Keep that expectation reproducible for historical comparisons.
    const bool legacy = argc == 2 && std::string(argv[1]) == "--legacy-first-key";
    if (argc != 1 && !legacy) return 2;
    try {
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
        check(SUCCEEDED(service->ActivateEx(manager,410,TF_TMAE_UIELEMENTENABLEDONLY)),
              "activate production TSF key service in the fixture");

        constexpr LPARAM message=0x000e0001;
        auto preflight=[&](Context* context, bool shift=false) {
            const ScriptedKeyboardState keyState(shift);
            BOOL eaten=FALSE;
            if (FAILED(service->OnTestKeyDown(context,VK_BACK,message,&eaten)))
                throw std::runtime_error("backspace preflight failed");
            return eaten!=FALSE;
        };
        auto dispatch=[&](Context* context, bool shift=false) {
            const ScriptedKeyboardState keyState(shift);
            BOOL eaten=FALSE;
            if (FAILED(service->OnKeyDown(context,VK_BACK,message,&eaten)))
                throw std::runtime_error("backspace dispatch failed");
            return eaten!=FALSE;
        };
        auto set=[&](std::wstring text,LONG caret) {
            first->doc=Document{};
            first->doc.value=std::move(text);
            first->doc.cursor=caret;
            first->scope=IS_DEFAULT;
            first->selections=0;
            first->fullReads=0;
        };
        auto complex=[&] {set(L"Ae\u0301Z",3);};
        const std::wstring accent=L"Ae\u0301Z";
        unsigned failures=0;
        for(const std::string mode:{"repeat","replace","caret","focus","return","notify","message",
                                    "released","released-direct","fresh","nested-ask","nested-down",
                                    "nested-change","key-up","probe-up","probe-down","probe-repeat",
                                    "probe-plain","queued-before","queued-after"}){
            first->supportsEditSink=second->supportsEditSink=true;
            focus(first);
            service->OnSetFocus(TRUE);
            complex();
            second->doc=Document{};
            second->doc.value=accent;
            second->doc.cursor=3;
            const ScriptedKeyboardState keys;
            auto* target=first;
            BOOL ignored=FALSE;
            bool reached=true,inner=true;
            auto release=[&](bool test){
                if(test)service->OnTestKeyUp(target,VK_BACK,0,&ignored);
                else service->OnKeyUp(target,VK_BACK,0,&ignored);
            };
            if(mode=="probe-plain")set(L"ABC",2);
            if(mode.rfind("probe-",0)==0){
                reached=false;
                first->doc.onRead=[&]{
                    reached=true;
                    if(mode=="probe-down")inner=dispatch(first);
                    else if(mode=="probe-repeat")inner=preflight(first);
                    else release(true);
                };
            }
            const bool claimed=preflight(first);
            bool asked=true;
            if(mode=="replace"||mode=="fresh"||mode=="queued-before")first->doc.value=L"Bo\u0301Z";
            if(mode=="caret"){first->doc.value=L"Ae\u0301o\u0301";first->doc.cursor=5;}
            if(mode=="focus"||mode=="return"){
                focus(second);target=second;
                if(mode=="return"){focus(first);target=first;}
            }
            if(mode=="notify"||mode=="queued-before"){
                auto* rec=new SelectionEditRecord(true,&first->doc,nullptr);
                first->editSink->OnEndEdit(first,99,rec);
                rec->Release();
            }
            if(mode=="released"||mode=="fresh")release(true);
            if(mode=="released-direct")release(false);
            if(mode=="message") {
                BOOL answer=FALSE;
                service->OnTestKeyDown(first,VK_BACK,message+1,&answer);
                asked=answer;
            }
            if(mode=="repeat"||mode=="replace"||mode=="caret"||mode=="focus"||
               mode=="return"||mode=="notify"||mode=="fresh")asked=preflight(target);
            if(mode=="nested-ask"||mode=="nested-down"||mode=="nested-change"||mode=="key-up"){
                reached=false;
                first->onStatus=[&]{
                    reached=true;
                    if(mode=="key-up")release(false);
                    else if(mode=="nested-down")inner=dispatch(first);
                    else if(mode=="nested-change")inner=preflight(second);
                    else inner=preflight(first);
                };
            }
            const auto value=first->doc.value;
            const auto cursor=first->doc.cursor;
            bool consumed=claimed&&dispatch(target);
            const bool allowed=mode=="repeat"||mode=="fresh"||mode=="nested-ask"||
                               mode=="probe-repeat"||mode=="queued-after";
            bool ok=reached&&inner&&asked&&consumed&&!second->doc.textAttempts&&!second->doc.selectionAttempts;
            if(mode=="probe-plain")ok=!claimed&&!first->doc.textAttempts&&first->doc.value==L"ABC";
            else if(allowed)ok=ok&&first->doc.value==(mode=="fresh"?L"BZ":L"AZ")&&first->doc.cursor==1&&
                                  first->doc.textAttempts==1&&first->doc.selectionAttempts==1;
            else ok=ok&&first->doc.value==value&&first->doc.cursor==cursor&&
                       !first->doc.textAttempts&&!first->doc.selectionAttempts;
            if(mode=="queued-after"){
                // An independent update can become visible once the write session returns.
                ok=ok&&!first->writeClient;
                first->doc.value=L"next";
                first->doc.cursor=4;
                auto* rec=new SelectionEditRecord(true,&first->doc,nullptr);
                first->editSink->OnEndEdit(first,99,rec);
                rec->Release();
                ok=ok&&first->doc.value==L"next"&&first->doc.textAttempts==1;
            }
            std::cout<<"PRESS "<<mode<<" claimed="<<claimed<<" inner="<<inner<<" consumed="<<consumed
                     <<" first="<<first->doc.textAttempts<<" second="<<second->doc.textAttempts
                     <<" reached="<<reached<<" ok="<<ok<<std::endl;
            failures+=!ok;
            release(true);
            release(false);
        }
        focus(first);
        service->OnSetFocus(TRUE);
        complex();
        check(preflight(first)&&dispatch(first)&&first->doc.value==L"AZ","independent key after stale callbacks");
        check(!failures,"a repeated backspace inquiry cannot move a pending press to another range");
        // The editor may relocate a live write range independently of the
        // clone returned to the verifier. Use repeated text so merely checking
        // the cluster contents would not detect a move to its neighbour.
        unsigned anchorErrors=0;
        for (std::string fault : {"stable","previous","short-left","short-right","both","empty"}) {
            const std::wstring repeated=L"Ae\u0301e\u0301Z";
            set(repeated,5);
            bool seen=false,fired=false;
            const bool claimed=preflight(first);
            first->doc.onRangeRead=[&](LONG left,LONG right) {
                if (left==3 && right==5) seen=true;
            };
            first->doc.afterClone=[&](LONG& left,LONG& right) {
                if(fired || !seen || left!=3 || right!=5 || first->doc.textWrites)return;
                fired=true;
                if(fault=="previous"){left=1;right=3;}
                if(fault=="short-left")left=4;
                if(fault=="short-right")right=4;
                if(fault=="both")left=1;
                if(fault=="empty")left=right;
            };
            const bool consumed=claimed&&dispatch(first);
            first->doc.afterClone={};
            first->doc.onRangeRead={};
            const bool stable=fault=="stable";
            const bool ok=fired&&consumed&&first->doc.textAttempts==int(stable)&&
                first->doc.textWrites==int(stable)&&first->doc.selectionAttempts==int(stable)&&
                first->doc.value==(stable?L"Ae\u0301Z":repeated)&&first->doc.cursor==(stable?3:5);
            std::cout<<"ANCHOR mode="<<fault<<" fired="<<fired<<" consumed="<<consumed
                     <<" writes="<<first->doc.textAttempts<<" selection="<<first->doc.selectionAttempts
                     <<" ok="<<ok<<"\n";
            if(!ok)++anchorErrors;
        }
        check(!anchorErrors,"only the two verified anchors may be edited");

        // A retained caret can be repaired only with the planned empty span.
        unsigned repairErrors=0;
        for(std::string fault:{"normal","shift","expand","empty-start"}){
            set(L"Ae\u0301e\u0301Z",5);
            bool fired=false;
            const bool claimed=preflight(first);
            first->doc.afterCollapse=[&](LONG& left,LONG& right) {
                if(first->doc.textWrites!=1||left!=3||right!=3)return;
                first->doc.onRangeRead=[&](LONG,LONG) {
                    if(fired)return;
                    fired=true;
                    if(fault=="shift")left=right=1;
                    if(fault=="expand")left=1;
                    if(fault=="empty-start")left=right=0;
                };
            };
            const bool consumed=claimed&&dispatch(first);
            first->doc.afterCollapse={};
            first->doc.onRangeRead={};
            const bool normal=fault=="normal";
            const bool ok=fired&&consumed&&first->doc.value==L"Ae\u0301Z"&&
                first->doc.textAttempts==1&&first->doc.textWrites==1&&
                first->doc.selectionAttempts==int(normal)&&first->doc.cursor==(normal?3:5);
            std::cout<<"REPAIR mode="<<fault<<" fired="<<fired<<" consumed="<<consumed
                     <<" writes="<<first->doc.textAttempts<<" selection="<<first->doc.selectionAttempts
                     <<" ok="<<ok<<"\n";
            if(!ok)++repairErrors;
        }
        check(!repairErrors,"a changed range cannot redirect post-delete caret repair");

        auto deletes=[&](const std::wstring& cluster,const char* label) {
            const std::wstring original=L"A"+cluster+L"Z";
            set(original,static_cast<LONG>(1+cluster.size()));
            check(preflight(first)&&first->doc.textWrites==0&&first->doc.value==original,
                  "TSF preflight claims a grapheme without changing text");
            check(dispatch(first)&&first->doc.value==L"AZ"&&first->doc.cursor==1&&
                  first->doc.textWrites==1&&first->selections==1,label);
        };
        deletes(L"e\u0301","combining accent is deleted as one cluster and the suffix is preserved");
        deletes(L"\U0001f469\U0001f3fd\u200d\U0001f4bb","emoji modifier and ZWJ sequence are deleted together");
        deletes(L"\U0001f1e8\U0001f1e6","regional-indicator flag is deleted as one cluster");
        deletes(L"\r\n","CRLF is deleted as one cluster");
        deletes(L"\u1100\u1161\u11a8","Hangul Jamo cluster is deleted together");
        deletes(L"\u0915\u094d\u0937","Indic conjunct is deleted together");

        // A read-only store can deny SetText. Count attempts even when it refuses.
        unsigned postwriteFailures=0;
        for (bool autoCaret : {false,true}) {
            for (std::string mode : {"unchanged","extended","appended","unreadable","private","lost-lock","selected","moved","second-chunk"}) {
                const bool longField=mode=="second-chunk";
                const std::wstring suffix=longField ? std::wstring(4096,L'x') : L"";
                set(accent+suffix,3);
                bool fired=false;
                unsigned reads=0;
                first->doc.onRangeRead=[&](LONG,LONG) {
                    if(!first->doc.textWrites)return;
                    ++reads;
                    if(longField && reads==1)first->scope=IS_PASSWORD;
                };
                first->doc.afterWrite=[&] {
                    fired=true;
                    if(autoCaret)first->doc.cursor=1;
                    if(mode=="extended")first->doc.value[1]=L'\u0302';
                    if(mode=="appended")first->doc.value+=L'Q';
                    if(mode=="unreadable")first->doc.noRead=true;
                    if(mode=="private")first->scope=IS_PASSWORD;
                    if(mode=="lost-lock")first->writeClient.reset();
                    if(mode=="selected"){first->doc.cursor=0;first->doc.selectionEnd=2;}
                    if(mode=="moved")first->doc.cursor=0;
                };
                const bool consumed=preflight(first)&&dispatch(first);
                first->doc.afterWrite={};
                first->doc.onRangeRead={};
                const bool clean=mode=="unchanged";
                const bool correct=clean&&!autoCaret;
                const bool noRead=mode=="private"||mode=="lost-lock"||mode=="selected"||mode=="moved";
                const auto expected=mode=="extended"?std::wstring(L"A\u0302"):mode=="appended"?std::wstring(L"AZQ"):L"AZ"+suffix;
                const LONG caret=mode=="selected"||mode=="moved"?0:autoCaret||clean?1:3;
                const bool valid=fired&&consumed&&first->doc.textAttempts==1&&first->doc.textWrites==1&&
                    first->doc.selectionAttempts==int(correct)&&first->selections==int(correct)&&
                    first->doc.value==expected&&first->doc.cursor==caret&&
                    first->doc.selectionEnd==(mode=="selected"?2:-1)&&
                    (!noRead||reads==0)&&(!longField||reads==1)&&(!clean||reads>0);
                std::cout<<"POSTCHECK auto="<<autoCaret<<" mode="<<mode<<" fired="<<fired
                         <<" consumed="<<consumed<<" writes="<<first->doc.textWrites
                         <<" selections="<<first->doc.selectionAttempts<<" reads="<<reads<<" ok="<<valid<<"\n";
                if(!valid)++postwriteFailures;
            }
        }
        check(!postwriteFailures,"verify post-write content before moving a retained caret and leave an automatic caret alone");

        unsigned gapFailures = 0;
        for (HRESULT injected : {E_FAIL, S_FALSE, TF_E_DISCONNECTED, S_OK}) {
            for (std::string stage : {"initial","after-read","claimed","after-write"}) {
                complex();
                unsigned triggered=0;
                auto change=[&]{ ++triggered; first->statusResult=injected; };
                if(stage=="initial")change();
                if(stage=="after-read")first->afterRead=change;
                if(stage=="after-write")first->doc.afterWrite=change;
                const bool claimed=preflight(first);
                if(stage=="claimed")change();
                const bool eaten=claimed&&dispatch(first);
                const bool normal=injected==S_OK;
                const bool text=normal||stage=="after-write";
                const bool control=text||stage=="claimed";
                const bool valid=triggered==1 && claimed==control && eaten==control &&
                    first->doc.textAttempts==int(text)&&first->doc.textWrites==int(text)&&
                    first->doc.selectionAttempts==int(normal)&&first->selections==int(normal)&&
                    first->doc.value==(text?L"AZ":accent);
                std::cout<<"GAP hr="<<std::hex<<injected<<std::dec<<" stage="<<stage
                         <<" triggered="<<triggered<<" claimed="<<claimed<<" consumed="<<eaten
                         <<" text="<<first->doc.textAttempts<<"/"<<first->doc.textWrites
                         <<" selection="<<first->doc.selectionAttempts<<"/"<<first->selections
                         <<" ok="<<valid<<"\n";
                if(!valid)++gapFailures;
                first->statusResult=S_OK;
                first->doc.afterWrite={};
                first->afterRead={};
            }
            complex();
            first->statusResult=injected;
            BOOL letter=FALSE,arrow=FALSE;
            const ScriptedKeyboardState keyState(false);
            const HRESULT a=service->OnTestKeyDown(first,'A',message,&letter);
            const HRESULT b=service->OnTestKeyDown(first,VK_LEFT,message,&arrow);
            std::cout<<"CONTROL hr="<<std::hex<<injected<<std::dec<<" A="<<letter<<" LEFT="<<arrow<<"\n";
            const bool expectedLetter = legacy || injected == S_OK;
            if (a != S_OK || b != S_OK || bool(letter) != expectedLetter || arrow ||
                first->doc.textAttempts || first->doc.selectionAttempts ||
                first->doc.value != accent) ++gapFailures;
            first->statusResult=S_OK;
        }
        check(!gapFailures, legacy ? "legacy letter routing under unknown status" :
              "first letters and cluster edits require confirmed status, arrows stay with the editor");

        // Host capability and the actual number of selections are distinct.
        for (const std::string mode:{"one","two","late","empty","partial","denied"}) {
            complex();
            first->documentStatus.dwStaticFlags=TS_SS_DISJOINTSEL;
            first->extraRange=mode=="two";
            first->emptyEnumeration=mode=="empty";
            first->partialEnumeration=mode=="partial";
            first->refuseEnumeration=mode=="denied";
            const bool claimed=preflight(first);
            if(mode=="late")first->extraRange=true;
            const bool consumed=claimed&&dispatch(first);
            const bool accept=mode=="one";
            check(claimed==(accept||mode=="late")&&claimed==consumed&&
                  first->doc.textAttempts==int(accept)&&first->doc.selectionAttempts==int(accept)&&
                  first->doc.value==(accept?L"AZ":accent),"only one confirmed selection may receive backspace");
            first->extraRange=first->emptyEnumeration=first->partialEnumeration=first->refuseEnumeration=false;
            first->documentStatus={};
        }
        unsigned statusErrors = 0;
        for (auto stage : {"initial", "after-read", "claimed", "after-write", "disjoint", "writable"}) {
            complex();
            const std::string when(stage);
            first->documentStatus = {};
            auto readOnly = [&] {
                first->documentStatus.dwDynamicFlags |= TS_SD_READONLY;
                first->doc.denyText = true;
                first->doc.denySelection = true;
            };
            if (when == "initial") readOnly();
            if (when == "after-read") first->afterRead = readOnly;
            if (when == "after-write") first->doc.afterWrite = readOnly;
            if (when == "disjoint") {
                first->documentStatus.dwStaticFlags = TS_SS_DISJOINTSEL;
                first->extraRange = true;
            }
            if (when == "writable") {
                first->documentStatus.dwDynamicFlags = TS_SD_TKBPREDICTIONENABLE;
                first->documentStatus.dwStaticFlags = TS_SS_NOHIDDENTEXT;
            }
            const bool claimed = preflight(first);
            if (when == "claimed") readOnly();
            const bool consumed = claimed && dispatch(first);
            const bool written = when == "after-write" || when == "writable";
            const bool expectClaim = written || when == "claimed";
            const bool selected = when == "writable";
            const bool blocked = !!(first->documentStatus.dwDynamicFlags & TS_SD_READONLY);
            const bool valid = claimed == expectClaim && consumed == expectClaim &&
                first->doc.textAttempts == int(written) && first->doc.textWrites == int(written) &&
                first->doc.selectionAttempts == int(selected) && first->selections == int(selected) &&
                first->doc.value == (written ? L"AZ" : accent) &&
                blocked == (when != "disjoint" && when != "writable");
            std::cout << "STATUS_FLAG " << when << " claimed=" << claimed << " consumed=" << consumed
                      << " text=" << first->doc.textAttempts << "/" << first->doc.textWrites
                      << " selection=" << first->doc.selectionAttempts << "/" << first->selections
                      << " ok=" << valid << "\n";
            if (!valid) ++statusErrors;
            first->extraRange = false;
            first->afterRead = {};
            first->doc.afterWrite = {};
            first->documentStatus = {};
        }
        check(!statusErrors, "dynamic read-only transitions stop further writes and preserve disjoint-selection protection");

        complex();
        bool shifted = false;
        unsigned neighborhoodReads = 0;
        first->doc.afterShiftEnd = [&] {
            shifted = true;
            first->scope = IS_PASSWORD;
        };
        first->doc.onRead = [&] { ++neighborhoodReads; };
        const bool claimedPrivate = preflight(first);
        std::cout << "PRIVATE_NEIGHBOR shifted=" << shifted << " reads=" << neighborhoodReads << "\n";
        check(shifted && !claimedPrivate && !neighborhoodReads && !first->doc.textWrites,
              "password transition while extending the probe prevents the first read");
        set(L"ABC",2);
        first->doc.noFull=true;
        check(!preflight(first)&&!dispatch(first)&&first->doc.textWrites==0&&first->fullReads==0,
              "ordinary ASCII backspace remains owned by the editor without a full document read");
        set(L"A中Z",2);
        check(!preflight(first)&&!dispatch(first)&&first->doc.textWrites==0&&first->fullReads==0,
              "ordinary Han backspace remains owned by the editor without a full document read");
        complex();
        first->doc.selectionEnd=1;
        check(!preflight(first)&&!dispatch(first)&&first->doc.value==accent,
              "noncollapsed selection remains owned by the editor");
        complex();
        {
            check(!preflight(first,true)&&!dispatch(first,true)&&first->doc.value==accent,
                  "modified backspace remains owned by the editor");
            const ScriptedKeyboardState previousShift(true);
            deletes(L"e\u0301","plain key is isolated from previous thread modifiers");
#ifdef WANGSHU_ISOLATED_TSF_HOST
            const auto shift = tsf_fixture::keyState(VK_SHIFT);
#else
            const auto shift = GetKeyState(VK_SHIFT);
#endif
            check((shift & 0x8000) != 0, "restore the fixture thread modifier after dispatch");
        }
        complex();
        first->scope=IS_PASSWORD;
        unsigned privateReads=0;
        first->doc.onRead=[&] {++privateReads;};
        check(!preflight(first)&&!dispatch(first)&&privateReads==0&&first->doc.textWrites==0,
              "password scope delegates before reading document text");
        complex();
        first->doc.noFull=true;
        check(!preflight(first)&&!dispatch(first)&&first->doc.textWrites==0,
              "unavailable full snapshot delegates without an IME write");
        set(accent+std::wstring(32768,L'x'),3);
        check(!preflight(first)&&!dispatch(first)&&first->doc.textWrites==0,
              "text beyond the proof limit delegates without an IME write");
        complex();
        first->doc.ignoreMove=true;
        check(!preflight(first)&&!dispatch(first)&&first->doc.textWrites==0,
              "inconsistent moving read delegates without an IME write");
        set(std::wstring(L"Ae\u0301")+static_cast<wchar_t>(0xd800)+L"Z",3);
        check(!preflight(first)&&!dispatch(first)&&first->doc.textWrites==0,
              "malformed UTF-16 is never used to authorize a write");
        set(accent,2);
        check(preflight(first)&&dispatch(first)&&first->doc.value==accent&&first->doc.textWrites==0,
              "caret inside a combining cluster blocks partial deletion");
        set(L"A\U0001f4bbZ",2);
        check(preflight(first)&&dispatch(first)&&first->doc.value==L"A\U0001f4bbZ"&&first->doc.textWrites==0,
              "caret inside a surrogate pair blocks partial deletion");

        complex();
        check(preflight(first),"claim before moving the caret");
        first->doc.cursor=1;
        check(dispatch(first)&&first->doc.value==accent&&first->doc.textWrites==0,
              "selection move expires the edit proof without replaying backspace");
        complex();
        check(preflight(first),"claim before replacing surrounding text");
        first->doc.value=L"Be\u0301Z";
        check(dispatch(first)&&first->doc.value==L"Be\u0301Z"&&first->doc.textWrites==0,
              "same-offset document change invalidates the pending edit");
        complex();
        check(preflight(first),"claim before input scope changes");
        first->scope=IS_PASSWORD;
        first->doc.onRead=[&] {++privateReads;};
        check(dispatch(first)&&first->doc.value==accent&&first->doc.textWrites==0&&privateReads==0,
              "scope change after preflight stops the edit before any text read");
        complex();
        check(preflight(first),"claim before changing the focused editor");
        focus(second);
        const auto untouched=second->doc.value;
        check(dispatch(second)&&first->doc.value==accent&&second->doc.value==untouched&&
              first->doc.textWrites==0&&second->doc.textWrites==0,
              "stale key cannot edit either old or new editor");
        focus(first);
        complex();
        first->doc.onRead=[&] {focus(second);};
        check(!preflight(first)&&first->doc.value==accent&&second->doc.value==untouched&&first->fullReads==0,
              "focus lost during the neighborhood probe prevents the full document read");
        focus(first);

        complex();
        check(preflight(first), "claim before edit session scope queries");
        int scopeQueries = 0;
        const std::wstring replacement = L"Ao\u0301Z";
        first->onInputScope = [&] {
            if (++scopeQueries == 2) first->doc.value = replacement;
        };
        check(dispatch(first) && scopeQueries >= 2, "late grapheme scope query reached");
        first->onInputScope = {};
        std::cout << "OBSERVED late grapheme writes=" << first->doc.textWrites << "\n";
        check(first->doc.value == replacement && first->doc.cursor == 3 &&
              first->doc.textWrites == 0 && first->selections == 0,
              "late replacement at the same offset remains intact");

        // The final prefix and full reads can reenter after the deletion range is ready.
        for (int phase = 0; phase < 3; ++phase) {
            std::cout << "Read phase " << phase << "\n";
            const auto lateRangeChange = [&](auto change, const std::wstring& expected, LONG caret,
                                             LONG end, const char* description) {
                complex();
                check(preflight(first), "claim before the deletion range is read");
                unsigned readsAfterChange = 0;
                bool changed = false, rangeSeen=false, prefixSeen=false;
                first->doc.onRangeRead = [&](LONG left, LONG right) {
                    if (changed) {
                        ++readsAfterChange;
                        return;
                    }
                    if(left==1 && right==3)rangeSeen=true;
                    if(rangeSeen && left==0 && right==3)prefixSeen=true;
                    if ((phase==0 && rangeSeen) || (phase==1 && prefixSeen) ||
                        (phase==2 && prefixSeen && left==0 && right==4)) {
                        change();
                        changed = true;
                    }
                };
                const bool consumed = dispatch(first);
                first->doc.onRangeRead = {};
                std::cout << "OBSERVED " << description << " callback=" << changed
                          << " later reads=" << readsAfterChange << " text writes=" << first->doc.textWrites
                          << " selection writes=" << first->selections << "\n";
                return changed && consumed && first->doc.textWrites == 0 && first->selections == 0 &&
                       first->doc.value == expected && first->doc.cursor == caret &&
                       first->doc.selectionEnd == end && (first->scope != IS_PASSWORD || readsAfterChange == 0);
            };
            const bool lateCaret = lateRangeChange([&] { first->doc.cursor = 1; }, accent, 1, -1,
                                                   "caret moves while reading the deletion range");
            const bool lateSelection = lateRangeChange([&] { first->doc.selectionEnd = 4; }, accent,
                                                       3, 4, "selection expands while reading the deletion range");
            const std::wstring extended = L"Ae\u0301\u0302";
            const bool lateCluster = lateRangeChange([&] { first->doc.value = extended; }, extended,
                                                     3, -1, "following text extends the deletion cluster");
            const bool lateScope = lateRangeChange([&] { first->scope = IS_PASSWORD; }, accent,
                                                   3, -1, "input scope becomes private while reading the deletion range");
            check(lateCaret && lateSelection && lateCluster && lateScope,
                  "deletion-range reentry consumes the key and leaves the changed field intact");
        }

        first->supportsEditSink = true;
        service->OnSetFocus(TRUE);
        check(first->editSink != nullptr, "synthetic editor has a real TSF edit sink");
        enum class Event { OwnWrite, NestedKey, FailedQuery, MissingRecord, Empty };
        for (auto event : {Event::OwnWrite, Event::NestedKey, Event::FailedQuery,
                           Event::MissingRecord, Event::Empty}) {
            complex();
            check(preflight(first), "claim before inspecting a host notification");
            bool consumed = false;
            auto* record = new SelectionEditRecord(event == Event::NestedKey, nullptr, nullptr);
            first->ownWriteSession = event == Event::OwnWrite;
            if (event == Event::NestedKey) record->onSelection = [&] { consumed = dispatch(first); };
            record->failUpdates = event == Event::FailedQuery;
            auto* sink = first->editSink;
            sink->AddRef();
            auto result = sink->OnEndEdit(first, 99, event == Event::MissingRecord ? nullptr : record);
            sink->Release();
            record->Release();
            first->ownWriteSession = false;
            if (event != Event::NestedKey) consumed = dispatch(first);
            if (event == Event::Empty) {
                check(SUCCEEDED(result) && consumed && first->doc.textWrites == 1 && first->selections == 1 &&
                      first->doc.value == L"AZ" && first->doc.cursor == 1,
                      "normal deletion resumes after nested and uncertain notifications");
            } else {
                check(SUCCEEDED(result) && consumed && !first->doc.textWrites && !first->selections &&
                      first->doc.value == accent && first->doc.cursor == 3,
                      "nested and uncertain notifications prevent writes");
            }
        }
        auto notify = [&](bool selection, bool text, bool scope) {
            auto* record = new SelectionEditRecord(selection, text ? &first->doc : nullptr,
                                                   scope ? &first->doc : nullptr);
            auto* sink = first->editSink;
            sink->AddRef();
            auto result = sink->OnEndEdit(first, 99, record);
            sink->Release();
            record->Release();
            if (FAILED(result)) throw std::runtime_error("edit notification failed");
        };
        for (int mode = 0; mode < 4; ++mode) {
            complex();
            check(preflight(first), "claim before a same-offset host notification");
            notify(mode == 1, mode == 2, mode == 3);
            const bool consumed = dispatch(first);
            const bool preserved = first->doc.value == accent && first->doc.textWrites == 0 &&
                                   first->selections == 0 && first->doc.cursor == 3;
            const bool normal = first->doc.value == L"AZ" && first->doc.textWrites == 1 &&
                                first->selections == 1 && first->doc.cursor == 1;
            check(consumed && (mode ? preserved : normal),
                  "only a meaningful edit notification cancels a pending deletion");
        }
        enum class Signal { Notice, Unlock, Unknown };
        for (auto signal : {Signal::Notice, Signal::Unlock, Signal::Unknown}) {
            for (bool status : {false, true}) {
                for (bool extend : {false, true}) {
                    set(accent, 3);
                    check(preflight(first), "claim before final scope callback");
                    const std::wstring expected = extend ? L"Ae\u0301\u0302" : replacement;
                    bool rangeSeen = false, prefixSeen = false, triggered = false;
                    auto change = [&] {
                        if (triggered || first->doc.textWrites) return;
                        triggered = true;
                        first->doc.value = expected;
                        if (signal == Signal::Notice) notify(false, true, false);
                        if (signal == Signal::Unlock) first->writeClient.reset();
                        if (signal == Signal::Unknown) first->lockResult = E_FAIL;
                    };
                    first->doc.onRangeRead = [&](LONG left, LONG right) {
                        if (left == 1 && right == 3) rangeSeen = true;
                        if (rangeSeen && left == 0 && right == 3) prefixSeen = true;
                        if (prefixSeen && left == 0 && right == 4 && !triggered) {
                            if (status) first->onStatus = change;
                            else first->onInputScope = change;
                        }
                    };
                    const bool consumed = dispatch(first);
                    first->doc.onRangeRead = {};
                    first->onStatus = {};
                    first->onInputScope = {};
                    first->lockResult = S_OK;
                    check(!first->writeClient && triggered && consumed && first->doc.value == expected && first->doc.cursor == 3 &&
                          first->doc.textWrites == 0 && first->selections == 0,
                          "a final notification or lost write lock cancels the deletion");
                }
            }
        }
        complex();
        first->doc.afterWrite = [&] { first->writeClient.reset(); };
        check(preflight(first) && dispatch(first) && first->doc.value == L"AZ" &&
              first->doc.textWrites == 1 && !first->selections && !first->writeClient,
              "losing the write lock after deletion prevents caret writes and replay");
        complex();
        first->lockResult = E_FAIL;
        check(preflight(first) && dispatch(first) && first->doc.value == accent &&
              !first->doc.textWrites && !first->selections && !first->writeClient,
              "a failed lock query prevents deletion even if the returned flag is true");
        first->lockResult = S_OK;
        deletes(L"e\u0301", "a fresh locked session can delete after a lock failure");

        service->OnSetFocus(FALSE);
        first->supportsEditSink = false;
        service->OnSetFocus(TRUE);
        // Reenter at every write-lock query. Treat text writes already made
        // as final and never move the replacement selection or read private text.
        complex();
        unsigned beforeText = 0, beforeSelectionLock = 0;
        first->onLockQuery = [&] {
            if (!first->doc.textWrites) ++beforeText;
            else if (!first->selections) ++beforeSelectionLock;
        };
        const bool lockedDeletion = preflight(first) && dispatch(first);
        first->onLockQuery = {};
        check(lockedDeletion && beforeText && beforeSelectionLock && first->selections == 1,
              "discover lock checks before both writes");
        unsigned lockFailures = 0;
        for (bool afterText : {false, true}) {
            const auto queries = afterText ? beforeSelectionLock : beforeText;
            for (bool makePrivate : {false, true}) {
                for (unsigned trigger = 1; trigger <= queries; ++trigger) {
                    complex();
                    unsigned index = 0, reads = 0;
                    bool fired = false;
                    first->onLockQuery = [&] {
                        if (first->selections || bool(first->doc.textWrites) != afterText ||
                            ++index != trigger) return;
                        fired = true;
                        if (makePrivate) first->scope = IS_PASSWORD;
                        else first->doc.cursor = 0;
                    };
                    first->doc.onRangeRead = [&](LONG, LONG) {
                        if (fired && makePrivate) ++reads;
                    };
                    const bool consumed = preflight(first) && dispatch(first);
                    first->onLockQuery = {};
                    first->doc.onRangeRead = {};
                    if (consumed && fired && !reads && !first->selections &&
                        first->doc.value == (afterText ? L"AZ" : accent) &&
                        first->doc.textWrites == int(afterText) && (makePrivate || !first->doc.cursor)) continue;
                    ++lockFailures;
                    std::cout << "LOCK_CHANGE written=" << afterText << " private=" << makePrivate
                              << " query=" << trigger << " fired=" << fired << " reads=" << reads
                              << " writes=" << first->doc.textWrites << " selections=" << first->selections << "\n";
                }
            }
        }
        std::cout << "LOCK_CHECKS before=" << beforeText << " after=" << beforeSelectionLock
                  << " failures=" << lockFailures << "\n";
        check(!lockFailures, "lock callbacks cannot redirect text, selection or private reads");

        const std::wstring longText = accent + std::wstring(4096, L'x');
        // Invalidate the lock during each multi-step part of the deletion.
        // After SetSelection the first write is final, so test for further reads.
        enum class Stage { Snapshot, Target, AfterText, AfterSelection };
        enum class Fault { Lost, Error, Ambiguous, Private };
        unsigned violations = 0;
        for (auto stage : {Stage::Snapshot, Stage::Target, Stage::AfterText, Stage::AfterSelection}) {
            for (auto fault : {Fault::Lost, Fault::Error, Fault::Ambiguous, Fault::Private}) {
                set(longText, 3);
                check(preflight(first), "claim before lock or scope changes");
                bool fired = false;
                unsigned laterReads = 0;
                auto revoke = [&] {
                    fired = true;
                    switch (fault) {
                        case Fault::Lost: first->writeClient.reset(); break;
                        case Fault::Error: first->lockResult = E_FAIL; break;
                        case Fault::Ambiguous: first->lockResult = S_FALSE; break;
                        case Fault::Private: first->scope = IS_PASSWORD; break;
                    }
                };
                first->doc.onRangeRead = [&](LONG left, LONG right) {
                    if (fired) {
                        ++laterReads;
                    } else if ((stage == Stage::Snapshot && left == 0 && right == 4100) ||
                               (stage == Stage::Target && left == 1 && right == 3) ||
                               (stage == Stage::AfterSelection && first->selections)) {
                        revoke();
                    }
                };
                if (stage == Stage::AfterText) first->doc.afterWrite = revoke;
                const bool consumed = dispatch(first);
                first->doc.onRangeRead = {};
                first->doc.afterWrite = {};
                first->lockResult = S_OK;
                const bool written = stage == Stage::AfterText || stage == Stage::AfterSelection;
                const auto expected = written ? longText.substr(0, 1) + longText.substr(3) : longText;
                std::cout << "LOCK stage=" << static_cast<int>(stage) << " fault=" << static_cast<int>(fault)
                          << " fired=" << fired << " later=" << laterReads << " writes=" << first->doc.textWrites
                          << " selections=" << first->selections << "\n";
                if (!fired || !consumed || laterReads || first->writeClient || first->doc.value != expected ||
                    first->doc.textWrites != int(written) || first->selections != int(stage == Stage::AfterSelection))
                    ++violations;
            }
        }
        check(!violations, "no more reads, writes or retries after lock or scope loss");

        // A status callback can make the field private after a successful
        // scope check, before the next chunk of the same read.
        unsigned privateAfterStatus = 0;
        for (bool inPreflight : {true, false}) {
            set(longText, 3);
            if (!inPreflight) check(preflight(first), "claim before status changes scope");
            bool armed = false, switched = false;
            unsigned reads = 0;
            first->doc.onRangeRead = [&](LONG left, LONG right) {
                if (switched) ++reads;
                if (armed || left != 0 || right != static_cast<LONG>(longText.size())) return;
                armed = true;
                first->onInputScope = [&] {
                    if (!switched) first->onStatus = [&] {
                        switched = true;
                        first->scope = IS_PASSWORD;
                    };
                };
            };
            const bool result = inPreflight ? preflight(first) : dispatch(first);
            first->doc.onRangeRead = {};
            first->onStatus = {};
            first->onInputScope = {};
            std::cout << "PRIVATE_STATUS preflight=" << inPreflight << " switched=" << switched
                      << " reads=" << reads << " writes=" << first->doc.textWrites << "\n";
            check(armed && switched && result != inPreflight && !first->doc.textWrites &&
                  !first->selections && first->doc.value == longText,
                  "status callback switching to password cancels deletion");
            privateAfterStatus += reads;
        }
        check(!privateAfterStatus, "status change to password blocks the next text read");

        unsigned totalPrivateReads = 0;
        for (bool inPreflight : {true, false}) {
            set(longText, 3);
            if (!inPreflight) check(preflight(first), "claim before initial full read");
            unsigned reads = 0;
            bool switched = false;
            first->doc.onRangeRead = [&](LONG left, LONG right) {
                if (switched) { ++reads; return; }
                if (left == 0 && right == static_cast<LONG>(longText.size())) {
                    switched = true;
                    first->scope = IS_PASSWORD;
                }
            };
            const bool result = inPreflight ? preflight(first) : dispatch(first);
            first->doc.onRangeRead = {};
            std::cout << "initial preflight=" << inPreflight << " switched=" << switched
                      << " additional reads=" << reads << " writes=" << first->doc.textWrites << "\n";
            check(switched && result != inPreflight && !first->doc.textWrites &&
                  !first->selections && first->doc.value == longText, "scope transition cancels initial read");
            totalPrivateReads += reads;
        }
        check(!totalPrivateReads, "initial snapshots stop reading when scope changes");
        set(longText, 3);
        check(preflight(first), "claim before a multi-chunk read");
        bool rangeSeen = false, privateNow = false;
        unsigned subsequentReads = 0;
        first->doc.onRangeRead = [&](LONG left, LONG right) {
            if (privateNow) { ++subsequentReads; return; }
            if (left == 1 && right == 3) rangeSeen = true;
            if (rangeSeen && left == 0 && right == static_cast<LONG>(longText.size())) {
                first->scope = IS_PASSWORD;
                privateNow = true;
            }
        };
        const bool consumed = dispatch(first);
        first->doc.onRangeRead = {};
        check(consumed && privateNow && !subsequentReads && first->doc.value == longText &&
              first->doc.textWrites == 0 && first->selections == 0,
              "private scope stops the next chunk and prevents deletion");
        set(longText, 3);
        check(preflight(first) && dispatch(first) && first->doc.value == L"AZ" + std::wstring(4096, L'x') &&
              first->doc.textWrites == 1 && first->selections == 1,
              "ordinary multi-chunk confirmation deletes only the intended cluster");

        // A successful SetText may call into the editor before the TSF selection is set.
        complex();
        first->doc.afterWrite=[&] { first->doc.cursor=0; first->doc.selectionEnd=2; };
        bool moved=preflight(first)&&dispatch(first);
        bool preserved=moved&&first->doc.value==L"AZ"&&first->doc.textWrites==1&&first->selections==0&&
            first->doc.cursor==0&&first->doc.selectionEnd==2;
        std::cout<<"OBSERVED changed selection after write consumed="<<moved<<" selections="<<first->selections<<"\n";

        complex();
        first->doc.afterWrite=[&] { first->scope=IS_PASSWORD; };
        bool switched=preflight(first)&&dispatch(first);
        bool protectedAfterWrite=switched&&first->doc.value==L"AZ"&&first->doc.textWrites==1&&first->selections==0;
        std::cout<<"OBSERVED private after write consumed="<<switched<<" selections="<<first->selections<<"\n";

        set(longText,3);
        unsigned postWriteReads=0;
        first->doc.onRangeRead=[&](LONG,LONG) {
            if (!first->selections) return;
            if (++postWriteReads==1) first->scope=IS_PASSWORD;
        };
        bool readback=preflight(first)&&dispatch(first);
        first->doc.onRangeRead={};
        std::cout<<"OBSERVED private final readback consumed="<<readback<<" later reads="<<(postWriteReads-1)<<"\n";
        check(preserved,"a selection made during deletion survives the post-write callback");
        check(protectedAfterWrite,"no selection write in an editor that became private during deletion");
        check(readback&&postWriteReads==1&&first->doc.textWrites==1&&first->selections==1,
              "post-delete verification stops on the first change to a private scope");

        // Discover every post-write query before selection. Inject independently
        // at each input-scope and status callback, including the last of each kind.
        complex();
        unsigned scopes=0,statuses=0;
        auto beforeSelection=[&] { return first->doc.textWrites==1 && !first->selections; };
        first->onInputScope=[&] { if(beforeSelection())++scopes; };
        std::function<void()> countStatus=[&] {
            if(beforeSelection())++statuses;
            first->onStatus=countStatus;
        };
        first->onStatus=countStatus;
        bool normal=preflight(first)&&dispatch(first);
        first->onInputScope={};
        first->onStatus={};
        check(normal&&scopes&&statuses&&first->selections==1,
              "post-write scope and status queries precede the final caret update");
        bool stable=true;
        for(bool viaStatus : {false,true}) {
            for(unsigned trigger=1;trigger<=(viaStatus?statuses:scopes);++trigger) {
                for(int event=0;event<3;++event) {
                    complex();
                    unsigned queries=0,postSwitchReads=0;
                    bool fired=false;
                    auto change=[&] {
                        if(!beforeSelection()||++queries!=trigger)return;
                        fired=true;
                        if(event==0){first->doc.cursor=0;first->doc.selectionEnd=2;}
                        if(event==1)first->doc.cursor=0;
                        if(event==2)first->scope=IS_PASSWORD;
                    };
                    first->doc.onRangeRead=[&](LONG,LONG){if(fired)++postSwitchReads;};
                    std::function<void()> changeOnStatus=[&] {
                        change();
                        first->onStatus=changeOnStatus;
                    };
                    if(viaStatus)first->onStatus=changeOnStatus;
                    else first->onInputScope=change;
                    bool eaten=preflight(first)&&dispatch(first);
                    first->onInputScope={};
                    first->onStatus={};
                    first->doc.onRangeRead={};
                    bool ok=eaten&&fired&&first->doc.value==L"AZ"&&first->doc.textWrites==1&&
                            first->selections==0&&postSwitchReads==0;
                    std::cout<<"POST-WRITE status="<<viaStatus<<" query="<<trigger<<" event="<<event
                             <<" fired="<<fired<<" selections="<<first->selections<<" laterReads="<<postSwitchReads<<"\n";
                    stable=stable&&ok;
                }
            }
        }
        check(stable,"scope/status reentry cannot overwrite a new selection or read the changed field");

        complex();
        first->doc.denyText=true;
        check(preflight(first)&&dispatch(first)&&first->doc.value==accent&&first->doc.textWrites==0,
              "host write refusal consumes the claim without a fallback write");
        complex();
        first->doc.writeThenFail=true;
        check(preflight(first)&&dispatch(first)&&first->doc.value==L"AZ"&&first->doc.textWrites==1&&
              first->selections==0,"partial host success is not replayed or followed by a selection change");
        complex();
        first->doc.denySelection=true;
        check(preflight(first)&&dispatch(first)&&first->doc.value==L"AZ"&&first->doc.textWrites==1&&
              first->selections==0,"selection refusal after deletion never repeats the text write");
        complex();
        first->doc.afterWrite=[&] {focus(second);};
        check(preflight(first)&&dispatch(first)&&first->doc.value==L"AZ"&&first->doc.textWrites==1&&
              first->selections==0&&second->doc.value==untouched,
              "focus lost during write never sends a selection to the old or new editor");
        focus(first);
        complex();
        first->deferSynchronous=true;
        check(!preflight(first)&&first->flush()==std::vector<HRESULT>{E_ABORT}&&first->doc.textWrites==0,
              "a deferred read callback is disarmed");
        first->deferSynchronous=false;
        check(preflight(first),"claim before host delays the write callback");
        first->deferSynchronous=true;
        check(dispatch(first)&&first->flush()==std::vector<HRESULT>{E_ABORT}&&first->doc.value==accent&&
              first->doc.textWrites==0,"a deferred write callback cannot mutate the document");
        first->deferSynchronous=false;

        bool extentSafe = true;
        for (const std::string event : {"lock", "status", "scope"}) {
            int last = 0;
            for (const std::string mode : {"control", "append", "shorten", "prepend"}) {
                set(L"Ae\u0301Z", 3);
                check(preflight(first), "claim backspace for the extent check");
                auto& doc = first->doc;
                std::wstring expected = doc.value;
                bool fired = false;
                int hits = 0, reads = 0;
                auto change = [&] {
                    if (doc.textAttempts || fired || ++hits != last) return;
                    fired = true;
                    if (mode == "append") expected += L"\u0301";
                    if (mode == "shorten") expected.pop_back();
                    if (mode == "prepend") expected.insert(0, L"x");
                    doc.value = expected;
                };
                std::function<void()> status;
                status = [&] { change(); first->onStatus = status; };
                if (event == "status") first->onStatus = status;
                if (event == "lock") first->onLockQuery = change;
                if (event == "scope") first->onInputScope = change;
                doc.onRangeRead = [&](LONG, LONG) { if (fired) ++reads; };
                const bool consumed = dispatch(first);
                first->onStatus = {};
                first->onLockQuery = {};
                first->onInputScope = {};
                doc.onRangeRead = {};
                if (mode == "control") last = hits;
                const bool ok = consumed && (mode == "control"
                    ? last > 0 && doc.textAttempts == 1 && doc.value == L"AZ"
                    : fired && !reads && !doc.textAttempts && !doc.selectionAttempts &&
                      doc.value == expected);
                std::cout << "KEY_EXTENT at=" << event << " mode=" << mode << " fired=" << fired
                          << " reads=" << reads << " writes=" << doc.textAttempts << " ok=" << ok << "\n";
                extentSafe &= ok;
            }
        }
        check(extentSafe, "stale backspace range after a change in document length");
        service->Deactivate();
        service->Release();
        manager->Release();
        first->Release();
        second->Release();
        check(objectCount==0,"TSF service releases ownership of both fixture editors");
        std::cout<<"PASS "<<checks<<" production TSF grapheme backspace assertions\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr<<"FAIL "<<error.what()<<'\n';
        return 1;
    }
}
