// Production TSF key routing against synthetic text, without IME registration.
#define main unused_basic_tsf
#include "../tests/tsf_edit_test.cpp"
#undef main
#include "../tests/tsf_edit_record.h"

namespace {
struct Keyboard {
    BYTE saved[256]{};
    explicit Keyboard(bool chord, bool ctrlOnly = false) {
        BYTE keys[256]{};
        if (chord) keys[VK_SHIFT] = 0x80;
        if (chord || ctrlOnly) keys[VK_CONTROL] = 0x80;
        if (!GetKeyboardState(saved) || !SetKeyboardState(keys)) throw std::runtime_error("keyboard fixture");
    }
    ~Keyboard() { SetKeyboardState(saved); }
};

struct Fixture {
    TextService* service = new TextService;
    Manager* manager = new Manager;
    Context* context = new Context;

    explicit Fixture(DWORD flags = 0) {
        moduleHandle = GetModuleHandleW(nullptr);
        manager->document = new DocumentManager(context);
        context->documentManager = manager->document;
        if (FAILED(service->ActivateEx(manager, 917, flags))) throw std::runtime_error("activation");
    }
    ~Fixture() {
        context->flush();
        service->Deactivate();
        service->Release();
        context->Release();
        manager->Release();
    }
    bool preflight(WPARAM key, LPARAM message = 1, ITfContext* owner = nullptr) {
        BOOL consumed = FALSE;
        check(SUCCEEDED(service->OnTestKeyDown(owner ? owner : context, key, message, &consumed)), "key test");
        return consumed != FALSE;
    }
    bool dispatch(WPARAM key, LPARAM message = 1, ITfContext* owner = nullptr) {
        BOOL consumed = FALSE;
        check(SUCCEEDED(service->OnKeyDown(owner ? owner : context, key, message, &consumed)), "key down");
        return consumed != FALSE;
    }
    bool press(WPARAM key = VK_BACK, bool chord = true, LPARAM message = 1) {
        Keyboard keyboard(chord);
        return preflight(key, message) && dispatch(key, message);
    }
    bool preflightUp(WPARAM key, ITfContext* owner = nullptr) {
        BOOL consumed = FALSE;
        check(SUCCEEDED(service->OnTestKeyUp(owner ? owner : context, key, 2, &consumed)), "key up test");
        return consumed != FALSE;
    }
    bool release(bool chord = true, ITfContext* owner = nullptr, WPARAM key = VK_BACK) {
        Keyboard keyboard(chord);
        BOOL consumed = FALSE;
        if (!preflightUp(key, owner)) return false;
        check(SUCCEEDED(service->OnKeyUp(owner ? owner : context, key, 2, &consumed)), "key up");
        return consumed != FALSE;
    }
    void focus(Context* other) {
        drop(manager->document);
        manager->document = new DocumentManager(other);
        other->documentManager = manager->document;
        service->OnSetFocus(FALSE);
    }
};
}

static int observedSuite() {
    int bad=0, total=0;
    for (const std::string phase : {"delete-before-down", "delete-held", "delete-before-up",
                                    "undo-ready", "undo-before-down"}) {
        const bool undo=phase.compare(0,4,"undo")==0;
        for (const std::string mode : {"normal", "empty", "known-selection", "known-text",
                                       "lock-failed", "lock-partial", "updates-failed",
                                       "nested", "no-record", "lost-before-write"}) {
            Fixture f;
            auto* c=f.context;
            c->supportsEditSink=true;
            f.service->OnSetFocus(TRUE);
            if (!c->editSink) return 3;
            Keyboard keys(true);
            if (!f.preflight(VK_BACK)) return 4;
            if (phase!="delete-before-down" && !f.dispatch(VK_BACK)) return 5;
            if (undo && !f.release()) return 6;
            if (phase=="delete-before-up" && !f.preflightUp(VK_BACK)) return 7;
            if (phase=="undo-before-down" && !f.preflight('Z')) return 8;

            auto& doc=c->doc;
            const auto initial=doc.value;
            const auto cursor=doc.cursor;
            const int writes=doc.textAttempts, moves=doc.selectionAttempts;
            int notifications=0, nested=0, refused=0;
            auto send=[&](SelectionEditRecord* record){
                ++notifications;
                if (c->editSink->OnEndEdit(c,99,record)!=S_OK) throw std::runtime_error("notify failed");
                if (record) record->Release();
            };
            if (mode=="empty") send(new SelectionEditRecord(false,nullptr,nullptr));
            if (mode=="no-record") send(nullptr);
            if (mode=="known-selection" || mode=="lock-failed" || mode=="lock-partial") {
                // An external user selection actually moves twice, outside our write session.
                c->lockResult=mode=="known-selection"?S_OK:mode=="lock-failed"?E_FAIL:S_FALSE;
                for (LONG at : {LONG(1),cursor}) {
                    doc.cursor=at;
                    send(new SelectionEditRecord(true,nullptr,nullptr));
                }
                c->lockResult=S_OK;
            }
            if (mode=="known-text" || mode=="updates-failed" || mode=="nested") {
                for (const auto ch : {wchar_t('X'),initial.at(0)}) {
                    doc.value.at(0)=ch;
                    auto* record=new SelectionEditRecord(false,&doc,nullptr);
                    record->failUpdates=(mode!="known-text");
                    if (mode!="nested") send(record);
                    else {
                        auto* outer=new SelectionEditRecord(false,nullptr,nullptr);
                        outer->onSelection=[&]{++nested;send(record);};
                        send(outer);
                    }
                }
            }
            if (mode=="lost-before-write") {
                c->onLockQuery=[&]{
                    if (c->writeClient) { ++refused; c->writeClient.reset(); }
                };
            }
            if (doc.value!=initial || doc.cursor!=cursor || c->writeClient.has_value() ||
                writes!=doc.textAttempts || moves!=doc.selectionAttempts) return 9;
            bool consumed=false;
            if (phase=="delete-before-down") consumed=f.dispatch(VK_BACK) && f.release();
            if (phase=="delete-held") consumed=f.release();
            if (phase=="delete-before-up") {
                BOOL taken=FALSE;
                consumed=f.service->OnKeyUp(c,VK_BACK,2,&taken)==S_OK && taken;
            }
            if (phase=="undo-ready") consumed=f.press('Z');
            if (phase=="undo-before-down") consumed=f.dispatch('Z');
            c->onLockQuery={};
            const bool positive=mode=="normal" || mode=="empty";
            const bool fired=(mode!="lost-before-write" || refused>0) && (mode!="nested" || nested==2);
            const bool ok=consumed && fired && (positive ?
                doc.textAttempts==writes+1 && doc.selectionAttempts==moves+1 &&
                    doc.value==(undo?L"beforeafter":L"after") && doc.cursor==(undo?6:0) :
                doc.textAttempts==writes && doc.selectionAttempts==moves &&
                    doc.value==initial && doc.cursor==cursor);
            std::cout<<"WINDOW phase="<<phase<<" mode="<<mode<<" notified="<<notifications
                     <<" nested="<<nested<<" refused="<<refused<<" consumed="<<consumed
                     <<" attempts="<<doc.textAttempts-writes<<" moves="<<doc.selectionAttempts-moves
                     <<" changed="<<(doc.value!=initial)<<" cursor="<<doc.cursor<<" ok="<<ok<<std::endl;
            ++total;
            if (!ok) ++bad;
        }
    }
    std::cout<<"WINDOW_TOTAL n="<<total<<" bad="<<bad<<" leaks="<<objectCount<<std::endl;
    return bad || objectCount ? 1 : 0;
}

static int pendingConfirmationSuite() {
    int failed = 0;
    for (const std::string mode : {"normal", "escape", "shift", "ctrl", "focus", "replacement",
                                   "replace-cancel", "claim", "old-escape", "duplicate", "settled", "escape-after-write", "enter-after-write"}) {
        for (const std::string timing : {"status", "read"}) {
            const bool post = mode == "settled" || mode == "escape-after-write" || mode == "enter-after-write";
            if ((mode == "normal" || mode == "old-escape" || post) && timing == "read") continue;
            Fixture f;
            Keyboard keys(true);
            auto* c = f.context;
            auto& doc = c->doc;
            auto push = [&] { return f.press() && f.preflightUp(VK_BACK); };
            auto confirm = [&] { return f.press(VK_RETURN, true, 3); };
            auto restore = [&] {
                return doc.textAttempts == 1 && doc.selectionAttempts == 1 && doc.value == L"after" &&
                    doc.cursor == 0 && f.press('Z') && doc.textAttempts == 2 && doc.selectionAttempts == 2 &&
                    doc.value == L"beforeafter" && doc.cursor == 6;
            };
            auto untouched = [&] {
                return !doc.textAttempts && !doc.selectionAttempts && doc.value == L"beforeafter" && doc.cursor == 6;
            };
            if (!push() || !f.press() || !f.release() || !TextServiceTestAccess::batchPreview(f.service))
                return 2;
            bool fired = false, accepted = false, nested = false;
            auto disturb = [&] {
                if (fired) return;
                fired = true;
                if (mode == "escape") nested = f.press(VK_ESCAPE, false);
                if (mode == "shift") f.release(false, nullptr, VK_SHIFT);
                if (mode == "ctrl") f.release(false, nullptr, VK_CONTROL);
                if (mode == "focus") f.service->OnSetFocus(FALSE);
                if (mode == "replacement" || mode == "replace-cancel") {
                    nested = f.press();
                    if (mode == "replace-cancel") nested = nested && f.press(VK_ESCAPE, false);
                }
                if (mode == "claim") nested = f.preflight(VK_BACK);
                if (mode == "duplicate" || mode == "enter-after-write") nested = confirm();
                if (mode == "escape-after-write") nested = f.press(VK_ESCAPE, false);
            };
            if (mode == "old-escape") {
                if (!f.preflight(VK_ESCAPE, 5) || !f.press()) return 3;
                accepted = f.dispatch(VK_ESCAPE, 5);
            } else {
                if (!f.preflight(VK_RETURN, 3)) return 4;
                if (post) doc.afterWrite = disturb;
                else if (timing == "read") doc.onRead = disturb;
                else c->onStatus = disturb;
                accepted = f.dispatch(VK_RETURN, 3);
                c->onStatus = {};
                doc.onRead = {};
                doc.afterWrite = {};
            }
            const int writes = doc.textAttempts, moves = doc.selectionAttempts;
            const bool preview = TextServiceTestAccess::batchPreview(f.service);
            const bool positive = mode == "normal" || post || mode == "duplicate";
            bool ok = accepted && (mode == "old-escape" || fired);
            if (positive) {
                ok = ok && !preview && restore();
                if (mode == "escape-after-write" || mode == "enter-after-write") ok = ok && nested;
            } else {
                ok = ok && untouched();
                if (mode == "replacement" || mode == "old-escape") {
                    ok = ok && (nested || mode == "old-escape") && preview && confirm() && restore();
                } else if (mode == "claim") {
                    ok = ok && nested && f.dispatch(VK_BACK) && confirm() && restore();
                } else if (mode != "focus") {
                    if (mode == "escape" || mode == "replace-cancel") ok = ok && nested;
                    ok = ok && !preview && f.press() && confirm() && restore();
                }
            }
            std::cout << "PENDING_CONFIRM mode=" << mode << " at=" << timing << " callback=" << fired
                      << " accepted=" << accepted << " nested=" << nested << " writes=" << writes
                      << " moves=" << moves << " preview=" << preview << " final=" << doc.textAttempts
                      << " ok=" << ok << std::endl;
            if (!ok) ++failed;
        }
    }
    return failed;
}

static int overlapSuite() {
    int failures = 0;
    for (const std::string mode : {"normal", "direct", "ordered", "repeated", "escaped", "expired",
            "replace", "old-first", "old-last", "no-old", "direct-overlap", "expired-overlap",
            "cancel-overlap", "drained", "nested", "twice", "three", "stale-enter", "requery",
            "wrong-owner", "release-shift", "escape", "timeout", "changed", "repeat-enter", "plain",
            "released-enter", "mismatched", "restore", "untouched"}) {
        Fixture f;
        Keyboard keys(true);
        auto* c = f.context;
        auto& doc = c->doc;
        auto dispatchUp = [&] {
            BOOL eaten = FALSE;
            return f.service->OnKeyUp(c, VK_BACK, 2, &eaten) == S_OK && eaten;
        };
        auto keyUp = [&] { return f.preflightUp(VK_BACK) && dispatchUp(); };
        auto clean = [&] { return !doc.textAttempts && !doc.selectionAttempts &&
            doc.cursor == 6 && doc.value == L"beforeafter"; };
        auto undo = [&] {
            return doc.textAttempts == 1 && doc.selectionAttempts == 1 && doc.cursor == 0 &&
                doc.value == L"after" && f.press('Z') && doc.value == L"beforeafter" &&
                doc.cursor == 6 && doc.textAttempts == 2 && doc.selectionAttempts == 2;
        };
        auto press = [&] { return f.press() && f.preflightUp(VK_BACK); };
        const bool normal = mode == "normal" || mode == "direct" || mode == "ordered" ||
            mode == "repeated" || mode == "escaped" || mode == "expired";
        bool ok = false;
        bool hint = false;
        int first = 0;
        int moves = 0;
        int reads = 0;
        if (mode == "untouched") {
            ok = !f.preflight(VK_RETURN) && clean();
        } else if (normal) {
            if (!f.press()) return 2;
            if (mode == "repeated" && (!f.press(VK_BACK, true, 0x40000001) || !f.preflightUp(VK_BACK))) return 3;
            if (mode == "escaped" || mode == "expired" || mode == "ordered") {
                if (mode == "expired") TextServiceTestAccess::expireBatch(f.service);
                if (mode == "escaped" && !f.press(VK_ESCAPE, false)) return 4;
                if (mode == "ordered") {
                    if (!keyUp() || !undo()) return 5;
                    f.release(true, nullptr, 'Z');
                    if (!f.press() || !keyUp()) return 6;
                    ok = doc.textAttempts == 3 && doc.selectionAttempts == 3 && doc.value == L"after";
                } else if (!keyUp() || !clean() || !f.press()) return 7;
            }
            if (mode != "ordered")
                ok = clean() && (mode == "direct" ? dispatchUp() : keyUp()) && undo();
        } else {
            if (mode == "nested") {
                if (!f.preflight(VK_BACK)) return 8;
                bool nested = false;
                c->onStatus = [&]{ nested = f.preflightUp(VK_BACK) && f.press(); };
                if (!f.dispatch(VK_BACK) || !nested) return 9;
                c->onStatus = {};
            } else {
                if (mode == "direct-overlap" ? !f.press() : !press()) return 10;
                if (mode == "cancel-overlap" && !f.press(VK_ESCAPE, false)) return 11;
                if (mode == "expired-overlap") TextServiceTestAccess::expireBatch(f.service);
                if (mode == "three" && !press()) return 12;
                if (!f.press()) return 13;
            }
            hint = TextServiceTestAccess::batchPreview(f.service);
            if (mode == "old-first" || mode == "direct-overlap" || mode == "nested") {
                dispatchUp();
                if (!clean()) hint = false;
            }
            const auto before = c->fullReads;
            const bool firstClaim = keyUp();
            first = doc.textAttempts;
            moves = doc.selectionAttempts;
            reads = c->fullReads - before;
            const bool safe = firstClaim && !first && !moves && !reads && clean() && hint;
            if (mode == "old-last" || mode == "drained" || mode == "three" || mode == "restore")
                dispatchUp();
            if (mode == "three") dispatchUp();
            if (safe && (mode == "twice" || mode == "replace")) {
                if (mode == "twice") f.press(VK_ESCAPE, false);
                if (!f.press()) return 14;
                f.preflightUp(VK_BACK);
                dispatchUp();
                dispatchUp();
            }
            if (!safe) {
                ok = false;
            } else if (mode == "drained") {
                f.press(VK_ESCAPE, false);
                ok = safe && clean() && f.press() && keyUp() && undo();
            } else if (mode == "wrong-owner" || mode == "stale-enter" || mode == "mismatched" ||
                       mode == "released-enter") {
                auto* other = new Context;
                const bool claimed = f.preflight(VK_RETURN, 3);
                if (mode == "stale-enter") f.press();
                if (mode == "released-enter") f.preflightUp(VK_RETURN);
                const bool taken = f.dispatch(VK_RETURN, mode == "mismatched" ? 4 : 3,
                    mode == "wrong-owner" ? other : c);
                ok = safe && claimed && taken && clean() && !other->doc.textAttempts;
                other->Release();
            } else if (mode == "release-shift" || mode == "escape" || mode == "timeout" ||
                       mode == "changed" || mode == "repeat-enter" || mode == "plain") {
                if (mode == "release-shift") f.release(false, nullptr, VK_SHIFT);
                if (mode == "escape") f.press(VK_ESCAPE, false);
                if (mode == "timeout") TextServiceTestAccess::expireBatch(f.service);
                if (mode == "changed") doc.value = L"secondFIELD";
                const bool taken = f.press(VK_RETURN, mode != "plain", mode == "repeat-enter" ? 0x40000001 : 3);
                ok = safe && !doc.textAttempts && !doc.selectionAttempts && doc.cursor == 6 &&
                    doc.value == (mode == "changed" ? L"secondFIELD" : L"beforeafter") &&
                    ((mode != "plain" && mode != "escape" && mode != "release-shift") || !taken);
            } else {
                if (mode == "requery") f.preflight(VK_RETURN, 3);
                const bool confirmed = f.press(VK_RETURN, true, 3);
                if (mode == "no-old") dispatchUp();
                ok = safe && confirmed && undo();
                if (mode == "restore") {
                    f.release(true, nullptr, VK_RETURN);
                    f.release(true, nullptr, 'Z');
                    ok = ok && f.press() && keyUp() && doc.textAttempts == 3 && doc.value == L"after";
                }
            }
        }
        std::cout << "OVERLAP mode=" << mode << " preview=" << hint << " first=" << first
                  << " moves=" << moves << " reads=" << reads << " final=" << doc.textAttempts
                  << " ok=" << ok << std::endl;
        if (!ok) ++failures;
    }
    return failures;
}

int main() {
    int passed = 0;
    int failed=0;
    auto test = [&](const char* name, auto checkBehavior) {
        try { checkBehavior(); }
        catch(const std::exception& e){
            ++failed;
            std::cerr<<"FAIL "<<name<<" / "<<e.what()<<"\n";
            return;
        }
        ++passed;
        std::cout << "PASS " << name << "\n";
    };
    try {
        test("confirmation yields to cancellation or a new operation before mutation", []{
            check(pendingConfirmationSuite() == 0, "pending batch confirmation");
        });
        test("a late release cannot approve another batch prompt", []{
            check(overlapSuite() == 0, "overlap confirmation and recovery");
        });
        test("an early key-up inquiry cannot approve an unseen batch preview", []{
            for (const bool nested : {false, true}) {
                Fixture f;
                Keyboard keys(true);
                auto* context = f.context;
                auto& doc = context->doc;
                check(f.preflight(VK_BACK), "batch press claimed");
                bool queried = false;
                auto inquire = [&] {
                    queried = !TextServiceTestAccess::batchPreview(f.service) && f.preflightUp(VK_BACK);
                };
                if (nested) context->onStatus = inquire;
                else inquire();
                const bool pressed = f.dispatch(VK_BACK);
                context->onStatus = {};
                check(pressed && queried, "release queried before preview");
                const auto reads = context->fullReads;
                BOOL taken = FALSE;
                check(f.service->OnKeyUp(context, VK_BACK, 2, &taken) == S_OK && taken &&
                      !doc.textAttempts && !doc.selectionAttempts && context->fullReads == reads &&
                      doc.value == L"beforeafter" && doc.cursor == 6 &&
                      !TextServiceTestAccess::batchPreview(f.service), "no edit from an early release");
                check(f.press() && f.release() && doc.value == L"after" && doc.cursor == 0 &&
                      doc.textAttempts == 1 && doc.selectionAttempts == 1 &&
                      f.press('Z') && doc.value == L"beforeafter" && doc.cursor == 6 &&
                      doc.textAttempts == 2 && doc.selectionAttempts == 2, "fresh press, release and undo");
            }
        });
        test("preview, repeat and key-up preflight are read-only", []{
            Fixture f;
            Keyboard keyboard(true);
            check(f.preflight(VK_BACK) && f.preflight(VK_BACK) && f.dispatch(VK_BACK), "claim preview");
            check(f.press(VK_BACK, true, 0x40000001) && f.preflightUp(VK_BACK) &&
                  f.context->doc.textWrites == 0 && f.context->doc.value == L"beforeafter", "no preview write");
            check(f.release() && f.context->doc.value == L"after" && f.context->doc.cursor == 0 &&
                  f.context->doc.textWrites == 1 && !f.release(), "release deletes once");
        });
        test("preview stops before reading a field made private by a status callback", []{
            bool complete = true;
            for (int leading : {0, 1}) {
                Fixture f;
                auto* context = f.context;
                auto& doc = context->doc;
                doc.value.assign(5000, L'A');
                doc.cursor = 4100;
                bool armed = false, changed = false;
                int reads = 0, late = 0;
                doc.onRangeRead = [&](LONG, LONG) {
                    ++reads;
                    if (changed) ++late;
                };
                context->onInputScope = [&] {
                    if (armed || !context->fullReads || reads < leading) return;
                    armed = true;
                    context->onStatus = [&] {
                        changed = true;
                        context->scope = IS_PASSWORD;
                    };
                };
                const bool claimed = f.press();
                context->onInputScope = {};
                context->onStatus = {};
                doc.onRangeRead = {};
                const bool ok = changed && !claimed && !late && !doc.textAttempts && !doc.selectionAttempts;
                std::cout << "PREVIEW_SCOPE prior=" << leading << " changed=" << changed
                          << " late=" << late << " ok=" << ok << "\n";
                complete = complete && ok;
            }
            check(complete, "status-triggered privacy switch before first or next text chunk");
        });
        test("expired claim cannot display a preview or delete", []{
            Fixture f;
            Keyboard keyboard(true);
            check(f.preflight(VK_BACK), "claim");
            TextServiceTestAccess::expireBatch(f.service);
            check(f.dispatch(VK_BACK) && !TextServiceTestAccess::batchPreview(f.service), "stale prompt");
            f.release();
            check(!f.context->doc.textAttempts && !f.context->doc.selectionAttempts, "expired mutation");
        });
        test("undo restores only the removed prefix and original cursor", []{
            Fixture f;
            const auto prefix = std::wstring(L"A\U0001f469\U0001f3fd\x200d\U0001f4bb" L"e\x301");
            f.context->doc.value = prefix + L"tail";
            f.context->doc.cursor = static_cast<LONG>(prefix.size());
            check(f.press() && f.release() && f.context->doc.value == L"tail", "whole UTF-16 prefix removal");
            check(f.press('Z') && f.context->doc.value == prefix + L"tail" &&
                  f.context->doc.cursor == static_cast<LONG>(prefix.size()), "restore snapshot");
            check(f.press('Z', true, 0x40000001) && f.context->doc.textWrites == 2, "undo repeat absorbed");
            f.release(true, nullptr, 'Z');
            check(!f.press('Z') && f.context->doc.textWrites == 2, "undo is single-use");
        });
        test("ordinary Backspace, word deletion and application undo stay with the host", []{
            Fixture f;
            check(!f.press(VK_BACK, false), "ordinary plain text backspace");
            Keyboard ctrlOnly(false, true);
            check(!f.preflight(VK_BACK) && !f.preflight('Z'), "word deletion and application undo routes retained");
        });
        test("Escape and releasing a modifier first both cancel", []{
            Fixture f;
            check(f.press() && f.press(VK_ESCAPE, false) && f.release() && !f.context->doc.textWrites, "escape");
            check(f.press() && !f.release(false, nullptr, VK_SHIFT) && f.release(false) &&
                  !f.context->doc.textWrites, "modifier key-up");
        });
        test("another key cancels preview and an intervening edit invalidates undo", []{
            Fixture f;
            check(f.press() && f.press('A', false) && f.release() && f.context->doc.textWrites == 1, "ordinary input only");
            check(f.press(VK_RETURN, false), "finish composition");
            check(f.press() && f.release(), "new delete after composition");
            const int writes = f.context->doc.textWrites;
            f.press(VK_LEFT, false);
            check(!f.press('Z') && f.context->doc.textWrites == writes, "movement invalidates undo");
        });
        test("focus changes before dispatch or while held leave both fields intact", []{
            Fixture f;
            auto* other = new Context;
            Keyboard keyboard(true);
            check(f.preflight(VK_BACK), "capture first field");
            f.focus(other);
            check(f.preflight(VK_BACK, 1, other) && f.dispatch(VK_BACK, 1, other) &&
                  f.release(true, other) && !other->doc.textWrites && !f.context->doc.textWrites, "late dispatch blocked");
            check(f.preflight(VK_BACK, 3, other) && f.dispatch(VK_BACK, 3, other), "arm second field");
            f.focus(f.context);
            check(f.release() && !other->doc.textWrites && !f.context->doc.textWrites, "late release blocked");
            other->Release();
        });
        test("changed text, moved caret and noncollapsed selection block release", []{
            Fixture f;
            check(f.press(), "arm before host changes text");
            f.context->doc.value[0] = L'Z';
            check(f.release() && !f.context->doc.textWrites, "body changed");
            check(f.press(), "rearm after change");
            --f.context->doc.cursor;
            check(f.release() && !f.context->doc.textWrites, "caret moved");
            check(f.press(), "rearm for selection");
            f.context->doc.selectionEnd = 1;
            check(f.release() && !f.context->doc.textWrites, "selection changed");
        });
        test("undo rejects an external edit or stale focus", []{
            Fixture f;
            check(f.press() && f.release(), "batch delete before external body edit");
            f.context->doc.value[0] = L'Z';
            check(f.press('Z') && f.context->doc.textWrites == 1 && f.context->doc.value == L"Zfter", "no overwrite");
            f.release(true, nullptr, 'Z');
            f.context->doc.cursor = 1;
            check(f.press() && f.release(), "new batch delete");
            Keyboard keyboard(true);
            check(f.preflight('Z', 3), "claim undo");
            auto* other = new Context;
            f.focus(other);
            check(f.dispatch('Z', 3, other) && !other->doc.textWrites && f.context->doc.textWrites == 2,
                  "late undo cannot write either field");
            other->Release();
        });
        test("privacy, incompatible UI and missing snapshot refuse the operation", []{
            Fixture f;
            f.context->scope = IS_PASSWORD;
            check(!f.press() && !f.context->doc.textWrites && !f.context->fullReads, "no password snapshot");
            f.context->scope = IS_DEFAULT;
            f.context->doc.noFull = true;
            check(!f.press() && !f.context->doc.textWrites, "unavailable full text");
            f.context->doc.noFull = false;
            check(f.press(), "arm in ordinary context");
            f.context->scope = IS_PRIVATE;
            check(f.release() && !f.context->doc.textWrites, "scope changed while held");
            Fixture noPopup(TF_TMAE_UIELEMENTENABLEDONLY);
            check(!noPopup.press() && !noPopup.context->fullReads, "host-only UI refuses before text capture");
        });
        test("empty prefix, mid-cluster caret and initial selection refuse preview", []{
            Fixture f;
            f.context->doc.cursor = 0;
            check(!f.press(), "no prefix");
            f.context->doc.value = L"Ae\x301" L"Z";
            f.context->doc.cursor = 2;
            check(!f.press(), "inside combining cluster");
            f.context->doc.cursor = 3;
            f.context->doc.selectionEnd = 4;
            check(!f.press() && !f.context->doc.textWrites, "initial range");
        });
        test("failed write or caret placement cannot generate an undo", []{
            for (bool afterWrite : {false, true}) {
                Fixture f;
                check(f.press(), "arm before host failure");
                f.context->doc.denySelection = !afterWrite;
                f.context->doc.writeThenFail = afterWrite;
                check(f.release() && f.context->doc.textWrites == 1 && !f.press('Z') &&
                      !f.release(), "uncertain write never repeated or reversible");
            }
        });
        test("unexpected asynchronous write is disarmed", []{
            Fixture f;
            check(f.press(), "initial synchronous read");
            f.context->deferSynchronous = true;
            check(f.release() && f.context->doc.textWrites == 0, "refuse deferred write");
            check(f.context->flush() == std::vector<HRESULT>{E_ABORT} && !f.context->doc.textWrites,
                  "retained callback cannot edit later");
        });
        test("reentrant focus loss during release prevents a pending write", []{
            Fixture f;
            check(f.press(), "start with stable context");
            f.context->doc.onRead = [&]{ f.service->OnSetFocus(FALSE); };
            check(f.release() && !f.context->doc.textWrites && !f.press('Z'), "read invalidated before mutation");
        });
        test("late scope queries cannot authorize deletion or undo against changed text", []{
            Fixture deleting;
            check(deleting.press(), "arm batch deletion");
            int deleteScopes = 0;
            deleting.context->onInputScope = [&]{
                if (++deleteScopes == 2) deleting.context->doc.value = L"BEFOREafter";
            };
            check(deleting.release() && deleteScopes >= 2, "late deletion callback reached");
            deleting.context->onInputScope = {};

            Fixture restoring;
            check(restoring.press() && restoring.release(), "confirm batch deletion before undo");
            int undoScopes = 0;
            restoring.context->onInputScope = [&]{
                if (++undoScopes == 2) restoring.context->doc.value = L"AFTER";
            };
            check(restoring.press('Z') && undoScopes >= 2, "late undo callback reached");
            restoring.context->onInputScope = {};
            std::cout << "OBSERVED late deletion writes=" << deleting.context->doc.textWrites
                      << " late undo writes=" << restoring.context->doc.textWrites - 1 << "\n";
            check(deleting.context->doc.value == L"BEFOREafter" && deleting.context->doc.cursor == 6 &&
                  deleting.context->doc.textWrites == 0 && deleting.context->selections == 0 &&
                  !deleting.press('Z'), "same-offset replacement during deletion is preserved without undo");
            check(restoring.context->doc.value == L"AFTER" && restoring.context->doc.cursor == 0 &&
                  restoring.context->doc.textWrites == 1 && restoring.context->selections == 1,
                  "same-offset replacement during undo is preserved without a new write");
        });
        test("late editor callbacks protect batch preview, deletion, undo and readback", []{
            bool safe = true;
            {
                Fixture f;
                f.context->doc.value.assign(4102, L'x');
                bool switched = false;
                int extraReads = 0;
                f.context->doc.onRangeRead = [&](LONG, LONG) {
                    if (switched) { ++extraReads; return; }
                    switched = true;
                    f.context->scope = IS_PASSWORD;
                };
                const bool consumed = f.press();
                std::cout << "OBSERVED preview-password reached=" << switched
                          << " extra_reads=" << extraReads << " writes=" << f.context->doc.textWrites << "\n";
                safe &= switched && !consumed && extraReads == 0 && f.context->doc.textWrites == 0;
            }
            for (bool password : {false, true}) {
                Fixture f;
                check(f.press(), "arm before final prefix");
                int prefixes = 0;
                int extraReads = 0;
                bool changed = false;
                f.context->doc.onRangeRead = [&](LONG start, LONG end) {
                    if (changed && password) ++extraReads;
                    if (start != 0 || end != 6 || ++prefixes != 3) return;
                    changed = true;
                    if (password) f.context->scope = IS_PASSWORD;
                    else f.context->doc.value.replace(6, 5, L"OTHER");
                };
                const bool consumed = f.release();
                std::cout << "OBSERVED delete-final-prefix password=" << password << " reached=" << changed
                          << " extra_reads=" << extraReads << " writes=" << f.context->doc.textWrites << "\n";
                safe &= consumed && changed && extraReads == 0 && f.context->doc.textWrites == 0 &&
                        f.context->selections == 0 && f.context->doc.cursor == 6 &&
                        f.context->doc.value == (password ? L"beforeafter" : L"beforeOTHER");
            }
            {
                Fixture f;
                check(f.press() && f.release(), "delete before late undo privacy change");
                int bodies = 0;
                int extraReads = 0;
                bool switched = false;
                f.context->doc.onRangeRead = [&](LONG start, LONG end) {
                    if (switched) { ++extraReads; return; }
                    if (start != 0 || end != 5 || ++bodies != 2) return;
                    switched = true;
                    f.context->scope = IS_PASSWORD;
                };
                const bool consumed = f.press('Z');
                std::cout << "OBSERVED undo-password reached=" << switched << " extra_reads=" << extraReads
                          << " writes=" << f.context->doc.textWrites - 1 << "\n";
                safe &= consumed && switched && extraReads == 0 && f.context->doc.textWrites == 1 &&
                        f.context->selections == 1 && f.context->doc.value == L"after" && f.context->doc.cursor == 0;
            }
            for (bool undo : {false, true}) {
                Fixture f;
                check(f.press(), "arm before readback scope change");
                if (undo) check(f.release(), "delete before undo readback");
                const int writes = f.context->doc.textWrites;
                const int selections = f.context->selections;
                int extraReads = 0;
                bool switched = false;
                f.context->doc.onRangeRead = [&](LONG, LONG) {
                    if (switched) { ++extraReads; return; }
                    if (f.context->doc.textWrites != writes + 1) return;
                    switched = true;
                    f.context->scope = IS_PASSWORD;
                };
                const bool consumed = undo ? f.press('Z') : f.release();
                f.context->doc.onRangeRead = {};
                f.context->scope = IS_DEFAULT;
                f.release(true, nullptr, undo ? 'Z' : VK_BACK);
                const bool undoOffered = f.press('Z');
                std::cout << "OBSERVED readback-password undo=" << undo << " reached=" << switched
                          << " extra_reads=" << extraReads << " writes=" << f.context->doc.textWrites - writes
                          << " selections=" << f.context->selections - selections << " offered=" << undoOffered << "\n";
                safe &= consumed && switched && extraReads == 0 && !undoOffered &&
                        f.context->doc.textWrites == writes + 1 && f.context->selections == selections &&
                        f.context->doc.value == (undo ? L"beforeafter" : L"after");
            }
            check(safe, "late batch callbacks must stop protected reads and prevent unconfirmed writes or undo");
        });
        test("batch mutation respects a host selection made during write or readback", [] {
            bool safe = true;
            for (bool undo : {false, true}) {
                for (int event=0; event<5; ++event) {
                    Fixture f;
                    auto& doc=f.context->doc;
                    check(f.press() && (!undo || f.release()), "prepare batch selection probe");
                    const int count=f.context->selections, writes=doc.textWrites;
                    int reads=0;
                    auto change=[&] {
                        doc.cursor=2;
                        if (event==0 || event==2) doc.selectionEnd=4;
                    };
                    doc.afterWrite=[&] {
                        if (event<2) change();
                        if (event==4) doc.cursor=undo ? 6 : 0;
                    };
                    doc.onRangeRead=[&](LONG,LONG) {
                        if (doc.textWrites>writes && f.context->selections==count && ++reads==1 &&
                            (event==2 || event==3)) change();
                    };
                    const bool key=undo ? f.press('Z') : f.release();
                    doc.onRangeRead={};
                    const bool control=event==4;
                    const bool ok=key && doc.textWrites==writes+1 && doc.value==(undo?L"beforeafter":L"after") &&
                        f.context->selections==count &&
                        (control ? doc.cursor==(undo?6:0) : (doc.cursor==2 && doc.selectionEnd==(event%2==0?4:-1) &&
                         reads==(event<2?0:1) && !f.press('Z')));
                    std::cout<<"BATCH undo="<<undo<<" event="<<event<<" reads="<<reads
                             <<" selectionWrites="<<f.context->selections-count<<" ok="<<ok<<"\n";
                    safe=safe&&ok;
                }
            }
            check(safe,"no stale batch selection or undo after the host moves the caret");
        });
        test("batch undo remains bound to the preflight operation", []{
            bool safe = true;
            for (int mode = 0; mode < 9; ++mode) {
                Fixture f;
                Keyboard keyboard(true);
                auto* other = new Context;
                check(f.press() && f.release() && f.preflight('Z', 3), "claim original undo");
                const bool replacement = mode != 0;
                auto* target = f.context;
                if (replacement) {
                    if (mode != 1) {
                        f.focus(other);
                        f.service->OnSetFocus(TRUE);
                        target = other;
                        if (mode == 2) {
                            f.focus(f.context);
                            f.service->OnSetFocus(TRUE);
                            target = f.context;
                        }
                    }
                    target->doc.value = L"otherTAIL";
                    target->doc.cursor = 5;
                    check(f.preflight(VK_BACK, 1, target) && f.dispatch(VK_BACK, 1, target) &&
                          f.release(true, target) && target->doc.value == L"TAIL", "delete replacement prefix");
                }
                const bool afterRelease = mode == 7 || mode == 8;
                if (mode == 7) f.preflightUp('Z', target);
                if (mode == 8) {
                    BOOL consumed = FALSE;
                    check(SUCCEEDED(f.service->OnKeyUp(target, 'Z', 2, &consumed)), "explicit release");
                }
                const LPARAM message = mode == 5 || mode == 6 ? 4 : 3;
                if (mode == 0 || mode == 4 || mode == 5 || afterRelease)
                    check(f.preflight('Z', message, target), "repeat or fresh preflight");
                const bool fresh = !replacement || afterRelease;
                const auto writes = target->doc.textWrites;
                const auto selections = target->selections;
                const auto fullReads = target->fullReads;
                const bool consumed = f.dispatch('Z', message, target);
                const int changed = target->doc.textWrites - writes;
                bool ok = consumed && changed == int(fresh) &&
                    target->selections == selections + int(fresh) &&
                    target->doc.value == (!replacement ? L"beforeafter" : fresh ? L"otherTAIL" : L"TAIL") &&
                    target->doc.cursor == (!replacement ? 6 : fresh ? 5 : 0) &&
                    (fresh || target->fullReads == fullReads);
                if (target != f.context)
                    ok = ok && f.context->doc.value == L"after" && f.context->doc.textWrites == 1;
                if (!fresh) {
                    f.preflightUp('Z', target);
                    const bool retried = f.preflight('Z', 5, target) && f.dispatch('Z', 5, target);
                    ok = ok && retried && target->doc.textWrites == writes + 1 &&
                        target->selections == selections + 1 && target->doc.value == L"otherTAIL" &&
                        target->doc.cursor == 5;
                }
                std::cout << "UNDO_BIND mode=" << mode << " consumed=" << consumed
                          << " writes=" << changed << " ok=" << ok << "\n";
                safe = safe && ok;
                other->Release();
            }
            check(safe, "a delayed press cannot restore or discard a different undo");
        });
        test("a batch must not span a change in the host selection or authority", []{
            bool safe=true;
            for (bool undo:{false,true}) for (const std::string fault:{"second","lost","unknown","loading","roundtrip"}) {
                Fixture f;
                auto* c=f.context;
                auto& doc=c->doc;
                c->supportsEditSink=true;
                f.service->OnSetFocus(TRUE);
                check(f.press() && (!undo||f.release()),"prepare guarded batch");
                const auto before=doc.value;
                const int writes=doc.textAttempts, moves=doc.selectionAttempts;
                bool fired=false;
                if(fault=="second"){c->extraRange=true;fired=true;}
                if(fault=="loading"){c->documentStatus.dwDynamicFlags=TS_SD_LOADING;fired=true;}
                if(fault=="unknown"){c->lockResult=E_FAIL;fired=true;}
                if(fault=="lost")doc.onRead=[&]{c->writeClient.reset();fired=true;};
                if(fault=="roundtrip"){
                    check(c->editSink!=nullptr,"bound synthetic text sink");
                    auto notify=[&]{
                        auto record=new SelectionEditRecord(true,nullptr,nullptr);
                        c->editSink->OnEndEdit(c,99,record);
                        record->Release();
                    };
                    const auto original=doc.cursor;
                    doc.cursor=1;notify();
                    doc.cursor=original;notify();
                    fired=true;
                }
                const bool consumed=undo?f.press('Z'):f.release();
                doc.onRead={};
                const bool ok=fired&&doc.value==before&&doc.textAttempts==writes&&doc.selectionAttempts==moves;
                std::cout<<"BATCH_STOP undo="<<undo<<" mode="<<fault<<" consumed="<<consumed
                         <<" writes="<<doc.textAttempts-writes<<" ok="<<ok<<"\n";
                safe=safe&&ok;
            }
            check(safe,"host changes cannot be hidden by a matching later snapshot");
        });
        test("batch edits must use the exact live range inspected before SetText", [] {
            Fixture f;
            auto& doc = f.context->doc;
            check(f.press() && !doc.textAttempts, "preview is read only");
            bool prefixSeen = false, redirected = false;
            doc.onRangeRead = [&](LONG start, LONG end) {
                if (!start && end == 6) prefixSeen = true;
            };
            doc.afterClone = [&](LONG& start, LONG& end) {
                // The copy remains [0,6]. Only its live source moves to [2,6].
                if (prefixSeen && !redirected && start == 0 && end == 6) {
                    start = 2;
                    redirected = true;
                }
            };
            const bool up = f.release();
            doc.onRangeRead = {};
            doc.afterClone = {};
            check(up && redirected && !doc.textAttempts && !doc.selectionAttempts &&
                  doc.value == L"beforeafter", "drifting live range must not be written");
        });
        test("ambiguous notifications cannot authorize a later deletion or undo", [] {
            check(observedSuite() == 0, "preserve batch notification boundary");
        });
        test("late extent changes cancel batch deletion and undo without another text read", []{
            bool safe = true;
            for (bool undo : {false, true}) {
                for (const std::string event : {"lock", "status", "scope"}) {
                    int last = 0;
                    for (const std::string mode : {"control", "append", "shorten", "prepend"}) {
                        Fixture f;
                        check(f.press() && (!undo || f.release()), "prepare batch extent check");
                        auto* context = f.context;
                        auto& doc = context->doc;
                        const int attempts = doc.textAttempts, moves = doc.selectionAttempts;
                        std::wstring expected = doc.value;
                        bool fired = false;
                        int hits = 0, reads = 0;
                        auto change = [&] {
                            if (doc.textAttempts != attempts || fired || ++hits != last) return;
                            fired = true;
                            if (mode == "append") expected += L"\u0301";
                            if (mode == "shorten") expected.pop_back();
                            if (mode == "prepend") expected.insert(0, L"x");
                            doc.value = expected;
                        };
                        std::function<void()> status;
                        status = [&] { change(); context->onStatus = status; };
                        if (event == "status") context->onStatus = status;
                        if (event == "lock") context->onLockQuery = change;
                        if (event == "scope") context->onInputScope = change;
                        doc.onRangeRead = [&](LONG, LONG) { if (fired) ++reads; };
                        const bool consumed = undo ? f.press('Z') : f.release();
                        context->onStatus = {};
                        context->onLockQuery = {};
                        context->onInputScope = {};
                        doc.onRangeRead = {};
                        if (mode == "control") last = hits;
                        const bool ok = consumed && (mode == "control"
                            ? last > 0 && doc.textAttempts == attempts + 1 &&
                              doc.value == (undo ? L"beforeafter" : L"after")
                            : fired && !reads && doc.textAttempts == attempts &&
                              doc.selectionAttempts == moves && doc.value == expected);
                        std::cout << "BATCH_EXTENT undo=" << undo << " at=" << event << " mode=" << mode
                                  << " fired=" << fired << " reads=" << reads << " writes="
                                  << doc.textAttempts - attempts << " ok=" << ok << "\n";
                        safe &= ok;
                    }
                }
            }
            check(safe, "changed document extent invalidates the batch snapshot");
        });
        test("same-length edits can move the caret and both live ranges", []{
            bool safe = true;
            for (const std::string action : {"delete", "undo", "cluster"}) {
                const bool cluster = action == "cluster";
                const bool undo = action == "undo";
                for (const std::string event : {"lock", "status", "scope"}) {
                    int last = 0;
                    for (LONG shift : {0L, 1L, 2L}) {
                        Fixture f;
                        auto* context = f.context;
                        auto& doc = context->doc;
                        doc.tracked = std::make_shared<std::vector<Range*>>();
                        if (cluster) {
                            doc.value = L"Ae\u0301XYZ";
                            doc.cursor = 3;
                            Keyboard plain(false);
                            check(f.preflight(VK_BACK), "claim a combining backspace");
                        } else {
                            check(f.press() && (!undo || f.release()), "prepare live batch ranges");
                        }
                        const int attempts = doc.textAttempts, moves = doc.selectionAttempts;
                        const auto initialCaret = doc.cursor;
                        auto expected = doc.value;
                        int hits = 0, reads = 0;
                        bool fired = false;
                        auto change = [&] {
                            if (doc.textAttempts != attempts || fired || ++hits != last) return;
                            fired = true;
                            // Insert at the front and remove the same number of UTF-16
                            // units at the tail. All existing ranges follow the edit.
                            expected = std::wstring(shift, L'_') + expected.substr(0, expected.size() - shift);
                            doc.value = expected;
                            doc.cursor += shift;
                            for (auto* live : *doc.tracked) {
                                const LONG end = static_cast<LONG>(expected.size());
                                live->start = std::min(end, live->start + shift);
                                live->end = std::min(end, live->end + shift);
                            }
                        };
                        std::function<void()> status;
                        status = [&] { change(); context->onStatus = status; };
                        if (event == "status") context->onStatus = status;
                        if (event == "lock") context->onLockQuery = change;
                        if (event == "scope") context->onInputScope = change;
                        doc.onRangeRead = [&](LONG, LONG) { if (fired) ++reads; };
                        bool consumed = false;
                        if (cluster) {
                            Keyboard plain(false);
                            consumed = f.dispatch(VK_BACK);
                        } else {
                            consumed = undo ? f.press('Z') : f.release();
                        }
                        context->onStatus = {};
                        context->onLockQuery = {};
                        context->onInputScope = {};
                        doc.onRangeRead = {};
                        if (!shift) last = hits;
                        const bool ok = consumed && (!shift
                            ? last > 0 && doc.textAttempts == attempts + 1 &&
                              doc.value == (cluster ? L"AXYZ" : undo ? L"beforeafter" : L"after") &&
                              doc.cursor == (cluster ? 1 : undo ? 6 : 0)
                            : fired && !reads && doc.textAttempts == attempts &&
                              doc.selectionAttempts == moves && doc.value == expected &&
                              doc.cursor == initialCaret + shift);
                        std::cout << "LIVE action=" << action << " event=" << event << " shift=" << shift
                                  << " last=" << last << " fired=" << fired << " reads=" << reads
                                  << " writes=" << doc.textAttempts - attempts << " moves=" << doc.selectionAttempts - moves
                                  << " changed=" << (doc.value != expected) << " ok=" << ok << "\n";
                        safe &= ok;
                    }
                }
            }
            check(safe, "co-moving ranges cannot transfer an old edit");
        });
        test("a nested same-service commit retires pending destructive edits", []{
            bool safe = true;
            for (const std::string action : {"delete", "undo", "back"}) {
                const bool undo = action == "undo", plain = action == "back";
                for (const std::string event : {"lock", "status", "scope"}) {
                    int last = 0;
                    for (const std::string mode : {"normal", "nested", "applied-error"}) {
                        Fixture f;
                        auto* c = f.context;
                        auto& doc = c->doc;
                        if (plain) {
                            doc.value = L"Ae\u0301e\u0301Z";
                            doc.cursor = 5;
                        }
                        if (!plain && (!f.press() || (undo && !f.release())))
                            throw std::runtime_error("prepare the batch operation");
                        Keyboard keys(!plain);
                        if (plain && !f.preflight(VK_BACK))
                            throw std::runtime_error("prepare the grapheme operation");
                        const int attempts = doc.textAttempts, moves = doc.selectionAttempts;
                        const LONG anchor = doc.cursor;
                        const std::wstring expected = plain ? L"Ae\u0301o\u0301Z" :
                            undo ? L"XYter" : L"befoXYafter";
                        int hits = 0, lateReads = 0;
                        bool fired = false, inside = false, accepted = false;
                        auto inject = [&] {
                            if (inside || fired || !c->writeClient || doc.textAttempts != attempts ||
                                ++hits != last) return;
                            fired = inside = true;
                            // Replace two units via the real synchronous edit session.
                            // The host restores the same caret before the outer call resumes.
                            doc.cursor = undo ? 0 : anchor - 2;
                            doc.selectionEnd = doc.cursor + 2;
                            doc.writeThenFail = mode == "applied-error";
                            accepted = TextServiceTestAccess::commitNow(f.service, c, plain ? "o\xcc\x81" : "XY");
                            doc.writeThenFail = false;
                            doc.cursor = anchor;
                            doc.selectionEnd = -1;
                            inside = false;
                        };
                        std::function<void()> status;
                        status = [&] { inject(); c->onStatus = status; };
                        if (event == "lock") c->onLockQuery = inject;
                        if (event == "status") c->onStatus = status;
                        if (event == "scope") c->onInputScope = inject;
                        doc.onRangeRead = [&](LONG, LONG) { if (fired && !inside) ++lateReads; };
                        const bool consumed = plain ? f.dispatch(VK_BACK) : undo ? f.press('Z') : f.release();
                        c->onStatus = {};
                        c->onLockQuery = {};
                        c->onInputScope = {};
                        doc.onRangeRead = {};
                        const bool normal = mode == "normal";
                        if (normal) last = hits;
                        const auto control = plain ? L"Ae\u0301Z" : undo ? L"beforeafter" : L"after";
                        const int writes = doc.textAttempts - attempts;
                        const bool ok = consumed && writes == 1 && !lateReads && (normal ?
                            last > 0 && doc.value == control && doc.cursor == (plain ? 3 : undo ? 6 : 0) :
                            fired && accepted == (mode == "nested") && doc.value == expected &&
                            doc.cursor == anchor && doc.selectionEnd == -1 &&
                            doc.selectionAttempts == moves + (accepted ? 1 : 0));
                        std::cout << "NEST action=" << action << " at=" << event << " mode=" << mode
                                  << " last=" << last << " fired=" << fired << " accepted=" << accepted
                                  << " attempts=" << writes << " selections=" << doc.selectionAttempts - moves
                                  << " late=" << lateReads << " kept=" << (doc.value == expected)
                                  << " ok=" << ok << "\n";
                        safe &= ok;
                    }
                }
            }
            check(safe, "a nested ordinary write, even one reporting failure, supersedes the old action");
        });
        test("a replacement owns identical text after preflight", []{
            bool safe = true;
            for (const std::string action : {"delete", "undo", "back"}) {
                for (const std::string mode : {"normal", "same", "applied-error"}) {
                    const bool undo = action == "undo", plain = action == "back";
                    const bool normal = mode == "normal";
                    Fixture f;
                    auto& doc = f.context->doc;
                    if (plain) {
                        doc.value = L"Ae\u0301e\u0301Z";
                        doc.cursor = 5;
                    }
                    Keyboard keys(!plain);
                    if (plain ? !f.preflight(VK_BACK) :
                        !f.press() || (undo && (!f.release() || !f.preflight('Z'))))
                        throw std::runtime_error("prepare the pending action");
                    const auto initial = doc.value;
                    const LONG anchor = doc.cursor;
                    const int attempts = doc.textAttempts, moves = doc.selectionAttempts;
                    bool accepted = false;
                    if (!normal) {
                        doc.cursor = undo ? 0 : anchor - 2;
                        doc.selectionEnd = doc.cursor + 2;
                        doc.writeThenFail = mode == "applied-error";
                        accepted = TextServiceTestAccess::commitNow(f.service, f.context,
                            plain ? "e\xcc\x81" : undo ? "af" : "re");
                        doc.writeThenFail = false;
                        doc.cursor = anchor;
                        doc.selectionEnd = -1;
                    }
                    const bool consumed = plain ? f.dispatch(VK_BACK) : undo ? f.dispatch('Z') : f.release();
                    const auto control = plain ? L"Ae\u0301Z" : undo ? L"beforeafter" : L"after";
                    const int writes = doc.textAttempts - attempts;
                    const int selections = doc.selectionAttempts - moves;
                    const bool kept = doc.value == initial && doc.cursor == anchor && doc.selectionEnd == -1;
                    const bool ok = consumed && writes == 1 && (normal ?
                        doc.value == control && doc.cursor == (plain ? 3 : undo ? 6 : 0) :
                        kept && accepted == (mode == "same") && selections == (accepted ? 1 : 0));
                    std::cout << "PENDING action=" << action << " mode=" << mode
                              << " accepted=" << accepted << " attempts=" << writes << " moves=" << selections
                              << " consumed=" << consumed << " kept=" << kept << " ok=" << ok << "\n";
                    safe &= ok;
                }
            }
            check(safe, "pending deletion or undo cannot edit replacement text");
        });
        std::cout << passed << " scoped batch deletion checks passed\n";
        return failed?1:0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << "\n";
        return 1;
    }
}
