// Production TSF key routing against synthetic text, without IME registration.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <functional>
#include <utility>
namespace batch_paint {
static thread_local std::function<void(HWND)> after;
static BOOL update(HWND window) {
    const BOOL result = ::UpdateWindow(window);
    if (after) std::exchange(after, {})(window);
    return result;
}
}
#define UpdateWindow batch_paint::update
#define main unused_basic_tsf
#include "../tests/tsf_edit_test.cpp"
#undef main
#undef UpdateWindow
#include "../tests/tsf_edit_record.h"

namespace {
// Use the same thread-local modifier snapshot as the basic editing tests.
// Host callbacks during a single synthetic key must see the same chord.
struct Keyboard {
    ScriptedKeyboardState keys;
    explicit Keyboard(bool chord, bool ctrlOnly = false)
        : keys(chord, chord || ctrlOnly) {}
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

static int releaseOwnershipSuite() {
    int failed = 0;
    for (bool undo : {false, true}) {
        for (const std::string stage : {"lock", "status", "scope", "read"}) {
            int boundary = 0;
            for (const std::string event : {"control", "escape", "escape-test", "focus", "next", "claim", "after-escape"}) {
                if (event == "after-escape" && stage != "lock") continue;
                if (undo && (event == "next" || event == "claim")) continue;
                Fixture f;
                Keyboard keys(true);
                auto* host = f.context;
                auto& doc = host->doc;
                if (!f.press() || (undo && !f.release())) return 2;
                const auto original = doc.value;
                const auto caret = doc.cursor;
                const auto writes = doc.textAttempts, moves = doc.selectionAttempts;
                const bool post = event == "after-escape";
                bool fired = false, accepted = false;
                int seen = 0;
                auto intervene = [&] {
                    if (fired) return;
                    fired = true;
                    if (event == "escape" || post) accepted = f.press(VK_ESCAPE, false, 5);
                    if (event == "escape-test") accepted = f.preflight(VK_ESCAPE, 5);
                    if (event == "focus") f.service->OnSetFocus(FALSE);
                    if (event == "next") accepted = f.press(VK_BACK, true, 6);
                    if (event == "claim") accepted = f.preflight(VK_BACK, 6);
                };
                auto hook = [&] {
                    if (doc.textAttempts == writes && !fired && ++seen == boundary) intervene();
                };
                std::function<void()> status;
                status = [&] { hook(); host->onStatus = status; };
                if (post) doc.afterWrite = intervene;
                else if (stage == "lock") host->onLockQuery = hook;
                else if (stage == "status") host->onStatus = status;
                else if (stage == "scope") host->onInputScope = hook;
                else doc.onRangeRead = [&](LONG, LONG) { hook(); };
                const bool consumed = undo ? f.press('Z') : f.release();
                host->onLockQuery = {}; host->onStatus = {}; host->onInputScope = {};
                doc.onRangeRead = {}; doc.afterWrite = {};
                if (event == "control") boundary = seen;
                const auto delta = doc.textAttempts - writes;
                const auto movement = doc.selectionAttempts - moves;
                const bool changed = doc.value != original;
                const bool positive = event == "control" || post;
                bool ok = consumed && boundary > 0 && (event == "control" || fired) &&
                    (event == "control" || event == "focus" || accepted);
                if (positive) {
                    ok &= delta == 1 && movement == 1 && doc.value == (undo ? L"beforeafter" : L"after") &&
                          doc.cursor == (undo ? 6 : 0);
                    if (!undo) ok &= f.press('Z') && doc.value == L"beforeafter" && doc.cursor == 6;
                } else {
                    ok &= !delta && !movement && !changed && doc.cursor == caret;
                    if (ok && event == "escape-test") ok &= f.dispatch(VK_ESCAPE, 5);
                    if (ok && !undo && event != "focus") {
                        if (event == "claim") ok &= f.dispatch(VK_BACK, 6);
                        else if (event != "next") ok &= f.press();
                        ok &= TextServiceTestAccess::batchPreview(f.service) && f.release() &&
                              doc.value == L"after" && doc.cursor == 0 && f.press('Z') &&
                              doc.value == L"beforeafter" && doc.cursor == 6;
                    }
                }
                std::cout << "OWN undo=" << undo << " stage=" << stage << " event=" << event
                          << " boundary=" << boundary << " fired=" << fired << " accepted=" << accepted
                          << " writes=" << delta << " changed=" << changed << " moves=" << movement
                          << " ok=" << ok << '\n';
                failed += !ok;
            }
        }
    }
    return failed;
}

static int missingEscapeDispatchSuite() {
    int failed = 0;
    for (const std::string timing : {"test-up", "direct-up", "both"}) {
        for (const std::string event : {"missing", "replaced", "fresh", "late", "unrelated", "repeat"}) {
            Fixture f;
            Keyboard keys(true);
            auto* c = f.context;
            auto& doc = c->doc;
            auto escapeUp = [&] {
                if (timing != "direct-up") f.preflightUp(VK_ESCAPE);
                if (timing != "test-up") {
                    BOOL consumed = FALSE;
                    check(f.service->OnKeyUp(c, VK_ESCAPE, 2, &consumed) == S_OK, "Escape up");
                }
            };
            auto untouched = [&] {
                return doc.value == L"beforeafter" && doc.cursor == 6 &&
                       !doc.textAttempts && !doc.selectionAttempts;
            };
            auto valid = [&] {
                return TextServiceTestAccess::batchPreview(f.service) && f.release() &&
                       doc.value == L"after" && doc.cursor == 0 && doc.textAttempts == 1 &&
                       doc.selectionAttempts == 1 && f.press('Z') && doc.value == L"beforeafter" &&
                       doc.cursor == 6 && doc.textAttempts == 2 && doc.selectionAttempts == 2;
            };
            if (!f.press()) return 2;
            bool ok = true;
            if (event == "missing") {
                ok = f.preflight(VK_ESCAPE, 5);
                escapeUp();
                ok = ok && f.release() && untouched();
            } else if (event == "replaced") {
                ok = f.preflight(VK_ESCAPE, 5) && f.press(VK_BACK, true, 6);
                escapeUp();
                ok = ok && f.dispatch(VK_ESCAPE, 5) && untouched() &&
                     TextServiceTestAccess::batchPreview(f.service) && f.release() && f.release() &&
                     f.press(VK_RETURN, true, 7) && doc.textAttempts == 1 && doc.value == L"after" &&
                     f.press('Z') && doc.value == L"beforeafter" && doc.textAttempts == 2;
            } else {
                bool fired = false, accepted = false;
                c->onStatus = [&] { fired = true; accepted = f.preflight(VK_ESCAPE, 5); };
                ok = f.release() && fired && accepted && untouched();
                c->onStatus = {};
                if (event != "repeat") escapeUp();
                if (event == "unrelated") {
                    Keyboard plain(false);
                    ok = ok && !f.preflight(VK_ESCAPE, 5) && untouched();
                } else {
                    ok = ok && f.press(VK_BACK, true, 6);
                    if (event == "late") ok = ok && f.dispatch(VK_ESCAPE, 5) && valid();
                    if (event == "repeat") {
                        ok = ok && f.preflight(VK_ESCAPE, 5) && f.dispatch(VK_ESCAPE, 5);
                        escapeUp();
                        ok = ok && valid();
                    }
                    if (event == "fresh")
                        ok = ok && f.press(VK_ESCAPE, false, 5) && f.release() && untouched();
                }
            }
            const auto writes = doc.textAttempts, moves = doc.selectionAttempts;
            if (ok && (event == "missing" || event == "unrelated" || event == "fresh"))
                ok = f.press() && valid();
            std::cout << "ESCAPE timing=" << timing << " event=" << event << " writes=" << writes
                      << " moves=" << moves << " final=" << doc.textAttempts << " ok=" << ok << '\n';
            failed += !ok;
        }
    }
    return failed;
}

static int undoPublicationSuite() {
    int bad = 0;
    for (const std::string phase : {"closing", "returned", "checking", "ready"}) {
        for (const std::string mode : {"normal", "empty", "own-text", "own-selection", "own-twice",
                                       "external-text", "external-selection", "scope", "unknown",
                                       "own-rewrite", "own-then-scope", "own-then-empty", "own-then-rewrite"}) {
            // With our own write lock still held, only our own end notification
            // (or a duplicate of it) is meaningful to this fixture.
            const bool own = mode.compare(0, 4, "own-") == 0;
            const bool ended = mode.compare(0, 9, "own-then-") == 0;
            if (phase == "closing" && (!own || ended || mode == "own-rewrite")) continue;
            if (mode == "own-rewrite" && phase == "returned") continue;
            Fixture f;
            auto* c = f.context;
            auto& doc = c->doc;
            c->supportsEditSink = true;
            f.service->OnSetFocus(TRUE);
            if (!c->editSink || !f.press()) return 1;
            int calls = 0;
            auto send = [&](bool selection, bool text, bool scope) {
                auto* record = new SelectionEditRecord(selection, text ? &doc : nullptr, scope ? &doc : nullptr);
                record->failUpdates = mode == "unknown";
                const auto result = c->editSink->OnEndEdit(c, 99, record);
                record->Release();
                if (result != S_OK) throw std::runtime_error("edit notification failed");
                ++calls;
            };
            auto notify = [&] {
                if (mode == "normal") return;
                const auto old = c->ownWriteSession;
                c->ownWriteSession = own && mode != "own-then-scope" && mode != "own-then-empty";
                if (ended || mode == "own-rewrite") {
                    // A new editor can replace text with identical contents.
                    if (c->ownWriteSession) doc.value = L"after";
                    send(false, c->ownWriteSession, mode == "own-then-scope");
                    c->ownWriteSession = old;
                    return;
                }
                if (mode == "own-twice" || (phase != "closing" && (own || mode == "external-text" ||
                                                                      mode == "external-selection"))) {
                    // A later editor operation goes away and returns to the
                    // exact state left by deletion. Both changes are reported.
                    const bool selection = mode == "own-selection" || mode == "external-selection";
                    if (selection) doc.cursor = 1;
                    else doc.value.at(0) = L'X';
                    send(selection, !selection, false);
                    if (mode == "own-twice") doc.cursor = 1;
                    if (selection) doc.cursor = 0;
                    else doc.value.at(0) = L'a';
                    if (mode == "own-twice") doc.cursor = 0;
                    send(selection || mode == "own-twice", !selection, false);
                } else {
                    send(mode == "own-selection", mode == "own-text", mode == "scope");
                }
                c->ownWriteSession = old;
            };
            bool reached = false;
            auto inject = [&] {
                if (reached || doc.textAttempts != 1 || doc.selectionAttempts != 1 ||
                    doc.value != L"after" || doc.cursor != 0) return;
                reached = true;
                notify();
            };
            std::function<void()> status;
            if (ended) c->beforeWriteUnlock = [&] { send(true, true, false); };
            if (phase == "closing") c->beforeWriteUnlock = inject;
            if (phase == "returned") c->afterWriteUnlock = inject;
            if (phase == "checking") {
                status = [&] {
                    if (!c->writeClient && doc.textAttempts == 1) inject();
                    else c->onStatus = status;
                };
                c->onStatus = status;
            }
            const bool released = f.release();
            c->onStatus = {};
            c->beforeWriteUnlock = {};
            c->afterWriteUnlock = {};
            if (phase == "ready") inject();
            const bool deletedOnce = released && reached && doc.textAttempts == 1 &&
                doc.selectionAttempts == 1 && doc.value == L"after" && doc.cursor == 0;
            const bool allow = mode == "normal" || mode == "empty" || mode == "own-then-empty" ||
                (phase == "closing" && mode != "own-twice");
            const bool consumed = f.press('Z');
            const bool ok = deletedOnce && (mode == "normal" ? calls == 0 : ended ? calls == 2 : calls > 0) &&
                (allow ? consumed && doc.textAttempts == 2 && doc.selectionAttempts == 2 &&
                         doc.value == L"beforeafter" && doc.cursor == 6 :
                         doc.textAttempts == 1 && doc.selectionAttempts == 1 &&
                         doc.value == L"after" && doc.cursor == 0);
            std::cout << "PUBLISH phase=" << phase << " mode=" << mode
                      << " notices=" << calls << " deleted=" << deletedOnce << " allow=" << allow
                      << " consumed=" << consumed << " writes=" << doc.textAttempts - 1
                      << " moves=" << doc.selectionAttempts - 1 << " ok=" << ok << '\n';
            if (!ok) ++bad;
        }
    }
    return bad;
}

// A service-owned end notification can also contain independent input-scope
// updates. The host may already be back to the same text by the next key.
static int closingScopeSuite() {
    int failed = 0;
    for (const std::string event : {"normal", "scope", "private", "unknown", "nested"}) {
        for (int mask = 0; mask < 4; ++mask) {
            Fixture f;
            auto* c = f.context;
            auto& doc = c->doc;
            c->supportsEditSink = true;
            f.service->OnSetFocus(TRUE);
            if (!c->editSink || !f.press()) {
                std::cerr << "CLOSING setup event=" << event << " mask=" << mask
                          << " sink=" << (c->editSink != nullptr) << '\n';
                ++failed;
                continue;
            }
            int delivered = 0, reads = 0, nested = 0;
            c->beforeWriteUnlock = [&] {
                const bool scope = event == "scope" || event == "private";
                if (scope) c->scope = event == "private" ? IS_PRIVATE : IS_URL;
                auto* record = new SelectionEditRecord((mask & 1) != 0,
                    mask & 2 ? &doc : nullptr, scope ? &doc : nullptr);
                record->failUpdates = event == "unknown";
                record->onSelection = [&] {
                    if (event != "nested" || nested) return;
                    auto* follow = new SelectionEditRecord(false, nullptr, &doc);
                    if (c->editSink->OnEndEdit(c, 99, follow) == S_OK) ++nested;
                    follow->Release();
                };
                doc.onRangeRead = [&](LONG, LONG) { ++reads; };
                if (c->editSink->OnEndEdit(c, 99, record) == S_OK) ++delivered;
                doc.onRangeRead = {};
                record->Release();
                // An ordinary scope at undo time cannot explain an intervening
                // field change. Keep the old suffix and selection identical.
                c->scope = IS_DEFAULT;
            };
            const bool released = f.release();
            c->beforeWriteUnlock = {};
            const bool deleted = released && doc.textAttempts == 1 && doc.textWrites == 1 &&
                doc.selectionAttempts == 1 && doc.value == L"after" && doc.cursor == 0;
            const bool accepted = f.press('Z');
            const bool allow = event == "normal";
            const bool ok = deleted && delivered == 1 && reads == 0 &&
                nested == (event == "nested" ? 1 : 0) &&
                (allow ? accepted && doc.textAttempts == 2 && doc.textWrites == 2 &&
                         doc.selectionAttempts == 2 && doc.value == L"beforeafter" && doc.cursor == 6 :
                         doc.textAttempts == 1 && doc.textWrites == 1 &&
                         doc.selectionAttempts == 1 && doc.value == L"after" && doc.cursor == 0);
            std::cout << "CLOSING event=" << event << " mask=" << mask << " sent=" << delivered
                      << " nested=" << nested << " reads=" << reads << " deleted=" << deleted
                      << " accepted=" << accepted << " attempts=" << doc.textAttempts - 1
                      << " writes=" << doc.textWrites - 1 << " moves=" << doc.selectionAttempts - 1
                      << " caret=" << doc.cursor << " restored=" << (doc.value == L"beforeafter")
                      << " ok=" << ok << '\n';
            if (!ok) ++failed;
        }
    }
    return failed;
}

// Pressing Z with Ctrl and Shift already held does not exercise either modifier's
// key routing. Model a complete second chord, including omitted dispatches.
static int batchChordSuite() {
    int failures = 0;
    for (int route = 0; route < 3; ++route) {
        for (int variant = 0; variant < 6; ++variant) {
            const WPARAM controls[] = {VK_CONTROL, VK_LCONTROL, VK_RCONTROL};
            const WPARAM shifts[] = {VK_SHIFT, VK_LSHIFT, VK_RSHIFT};
            const WPARAM control = controls[variant / 2];
            const WPARAM shiftKey = shifts[variant / 2];
            const bool shiftFirst = variant % 2 != 0;
            const WPARAM first = shiftFirst ? shiftKey : control;
            const WPARAM second = shiftFirst ? control : shiftKey;
            for (const std::string mode : {"held", "repress", "late", "queued-text", "queued-selection",
                                           "queued-empty", "own-scope", "own-text", "ready", "expired",
                                           "focus", "ordinary", "during-preview", "replay", "direct", "plain"}) {
                Fixture f;
                auto* c = f.context;
                auto& doc = c->doc;
                c->supportsEditSink = true;
                f.service->OnSetFocus(TRUE);
                if (!c->editSink || !f.press()) return 10000;
                bool ok = true;
                auto modifier = [&](WPARAM key, bool down, bool shift, bool ctrl) {
                    ScriptedKeyboardState keys(shift, ctrl);
                    if (route != 1) ok &= !(down ? f.preflight(key) : f.preflightUp(key));
                    if (route != 0) {
                        BOOL consumed = FALSE;
                        const HRESULT hr = down ? f.service->OnKeyDown(c, key, 1, &consumed)
                                                : f.service->OnKeyUp(c, key, 2, &consumed);
                        ok &= hr == S_OK && !consumed;
                    }
                };
                if (mode == "during-preview") {
                    modifier(second, false, shiftFirst, !shiftFirst);
                    ok &= f.release() && !doc.textAttempts && !doc.selectionAttempts &&
                          doc.value == L"beforeafter" && doc.cursor == 6;
                    std::cout << "CHORD route=" << route << " variant=" << variant << " mode=" << mode
                              << " writes=" << doc.textAttempts << " moves=" << doc.selectionAttempts
                              << " ok=" << ok << '\n';
                    failures += !ok;
                    continue;
                }
                bool queued = false;
                int notices = 0;
                auto send = [&](bool selection, bool text, bool scope) {
                    auto* record = new SelectionEditRecord(selection, text ? &doc : nullptr, scope ? &doc : nullptr);
                    ok &= c->editSink->OnEndEdit(c, 99, record) == S_OK;
                    record->Release();
                    ++notices;
                };
                const bool delayed = mode.compare(0, 7, "queued-") == 0;
                doc.onRangeRead = [&](LONG, LONG) {
                    if (delayed && c->writeClient && !doc.textAttempts) queued = true;
                };
                c->beforeWriteUnlock = [&] {
                    ok &= c->writeClient.has_value() && doc.textWrites == 1 && doc.value == L"after";
                    send(true, true, mode == "own-scope");
                    if (mode == "own-text") {
                        doc.value[0] = L'X';
                        send(false, true, false);
                        doc.value[0] = L'a';
                        send(false, true, false);
                    }
                };
                c->afterWriteUnlock = [&] {
                    ok &= !c->writeClient && queued == delayed;
                    if (!queued) return;
                    if (mode == "queued-empty") {
                        send(false, false, false);
                    } else {
                        const bool text = mode == "queued-text";
                        if (text) doc.value[0] = L'X'; else doc.cursor = 1;
                        send(!text, text, false);
                        if (text) doc.value[0] = L'a'; else doc.cursor = 0;
                        send(!text, text, false);
                    }
                };
                ok &= f.release();
                doc.onRangeRead = {};
                ok &= doc.textAttempts == 1 && doc.textWrites == 1 && doc.selectionAttempts == 1 &&
                      doc.value == L"after" && doc.cursor == 0 && !c->writeClient && queued == delayed;
                if (mode == "ready") {
                    doc.cursor = 1;
                    send(true, false, false);
                    doc.cursor = 0;
                    send(true, false, false);
                }
                const int expectedNotices = mode == "queued-empty" ? 2 :
                    delayed || mode == "own-text" || mode == "ready" ? 3 : 1;
                ok &= notices == expectedNotices;
                if (mode == "expired") TextServiceTestAccess::expireBatch(f.service);
                if (mode == "focus") {
                    f.service->OnSetFocus(FALSE);
                    f.service->OnSetFocus(TRUE);
                }
                if (mode == "ordinary") f.press(VK_LEFT, false);
                const bool late = mode == "late" || mode == "replay" || mode == "direct" || mode == "plain";
                if (late) {
                    Keyboard keys(true);
                    ok &= f.preflight('Z', 3);
                }
                int reads = 0;
                doc.onRangeRead = [&](LONG, LONG) { ++reads; };
                if (mode != "held") {
                    modifier(second, false, shiftFirst, !shiftFirst);
                    modifier(first, false, false, false);
                    modifier(first, true, shiftFirst, !shiftFirst);
                    modifier(second, true, true, true);
                }
                doc.onRangeRead = {};
                ok &= !reads && doc.textAttempts == 1 && doc.selectionAttempts == 1;
                bool swallowed = false;
                if (late) {
                    Keyboard keys(true);
                    swallowed = f.dispatch('Z', 3);
                    ok &= swallowed && doc.textAttempts == 1 && doc.selectionAttempts == 1 &&
                          doc.value == L"after" && doc.cursor == 0;
                    if (mode != "late") {
                        // No Z-up yet. Even a second non-repeat dispatch cannot
                        // revive a press whose modifiers have been released.
                        const bool replay = mode == "direct" ? f.dispatch('Z', 3) :
                            f.press('Z', mode != "plain", 3);
                        const bool plain = mode == "plain";
                        const int writes = plain ? 2 : 1;
                        const bool safe = replay && doc.textAttempts == writes &&
                            doc.textWrites == writes && doc.selectionAttempts == writes &&
                            doc.value == (plain ? L"zafter" : L"after") && doc.cursor == (plain ? 1 : 0);
                        std::cout << "REPLAY route=" << route << " variant=" << variant << " mode=" << mode
                                  << " consumed=" << replay << " writes=" << doc.textAttempts
                                  << " moves=" << doc.selectionAttempts << " ok=" << safe << '\n';
                        ok &= safe;
                    }
                    f.preflightUp('Z');
                }
                const bool restored = mode == "held" || mode == "repress" || (late && mode != "plain") ||
                                      mode == "queued-empty";
                const bool accepted = f.press('Z', true, 5);
                const int expected = restored || mode == "plain" ? 2 : 1;
                ok &= accepted == restored && doc.textAttempts == expected && doc.textWrites == expected &&
                      doc.selectionAttempts == expected && doc.value == (restored ? L"beforeafter" : mode == "plain" ? L"zafter" : L"after") &&
                      doc.cursor == (restored ? 6 : mode == "plain" ? 1 : 0);
                f.preflightUp('Z');
                const bool again = f.press('Z', true, 7);
                ok &= !again && doc.textAttempts == expected && doc.selectionAttempts == expected;
                std::cout << "CHORD route=" << route << " variant=" << variant << " mode=" << mode
                          << " queued=" << queued << " sent=" << notices << " reads=" << reads
                          << " late=" << swallowed << " expected=" << restored << " accepted=" << accepted
                          << " again=" << again << " writes=" << doc.textAttempts << " moves=" << doc.selectionAttempts
                          << " cursor=" << doc.cursor << " original=" << (doc.value == L"beforeafter")
                          << " ok=" << ok << '\n';
                failures += !ok;
            }
        }
    }
    return failures;
}

// An up dispatch can overtake a claimed down, even when the host
// never issues an up inquiry. It must not turn into a host deletion.
static int earlyDispatchSuite() {
    int failed = 0;
    for (int queries : {0, 1, 2}) {
        for (int prior : {0, 1, 2}) {
            for (const std::string mode : {"late", "no-modifiers", "drain-first", "omitted",
                                           "ordinary", "ctrl", "changed-focus", "repeat"}) {
                if (mode == "repeat" && prior != 1) continue;
                Fixture f;
                Keyboard keys(true);
                auto* c = f.context;
                auto& doc = c->doc;
                const bool repeat = mode == "repeat";
                const LPARAM message = repeat ? 0x40000001 : 1;
                auto up = [&] {
                    BOOL taken = FALSE;
                    return f.service->OnKeyUp(c, VK_BACK, 2, &taken) == S_OK && taken;
                };
                bool ok = true;
                for (int i = 0; i < prior; ++i) ok &= f.press();
                ok &= f.preflight(VK_BACK, message);
                for (int i = 0; i < queries; ++i) ok &= f.preflightUp(VK_BACK);
                const int before = c->fullReads;
                const bool consumed = up();
                auto drain = [&] {
                    if (!repeat) for (int i = 0; i < prior; ++i) ok &= up();
                };
                if (mode == "drain-first") drain();
                if (mode == "changed-focus") {
                    f.service->OnSetFocus(FALSE);
                    f.service->OnSetFocus(TRUE);
                }
                const bool ordinary = mode == "ordinary" || mode == "ctrl";
                const bool delayed = !ordinary && mode != "omitted";
                const int reads = c->fullReads;
                bool routed = false;
                if (delayed) {
                    Keyboard current(mode != "no-modifiers");
                    routed = f.dispatch(VK_BACK, message);
                    ok &= routed && c->fullReads == reads;
                }
                if (mode != "drain-first") drain();
                const int moves = doc.selectionAttempts;
                const int writes = doc.textAttempts;
                const int expected = repeat ? 1 : 0;
                const bool clean = consumed && !TextServiceTestAccess::batchPreview(f.service) &&
                    moves == expected && writes == expected && doc.textWrites == expected &&
                    doc.value == (repeat ? L"after" : L"beforeafter") && doc.cursor == (repeat ? 0 : 6) &&
                    (repeat || reads == before);
                if (ordinary) {
                    Keyboard current(false, mode == "ctrl");
                    routed = f.preflight(VK_BACK, message);
                    ok &= !routed && !doc.textAttempts && !doc.selectionAttempts;
                }
                const bool fresh = repeat || (f.press() && f.release());
                const bool recovered = fresh && doc.textAttempts == 1 && doc.selectionAttempts == 1 &&
                    doc.value == L"after" && doc.cursor == 0 && f.press('Z') &&
                    doc.value == L"beforeafter" && doc.cursor == 6 && doc.textAttempts == 2 &&
                    doc.selectionAttempts == 2 && !f.preflightUp(VK_BACK);
                ok &= clean && recovered;
                std::cout << "EARLY queries=" << queries << " prior=" << prior << " mode=" << mode
                          << " up=" << consumed << " delayed=" << delayed << " routed=" << routed
                          << " writes=" << writes << " moves=" << moves << " clean=" << clean
                          << " recovered=" << recovered << " ok=" << ok << '\n';
                failed += !ok;
            }
        }
    }
    return failed;
}

// An edit record may contain changes beyond the one prefix the service
// removed. The final suffix alone cannot identify that document version.
static int batchUpdateSuite() {
    int failed = 0;
    for (bool selection : {false, true}) {
        for (const std::string mode : {"start", "wide", "empty", "additional", "offset", "no-start",
                                       "error", "count", "unreported", "nested", "no-first", "bad-first"}) {
            Fixture f;
            auto* c = f.context;
            auto& doc = c->doc;
            c->supportsEditSink = true;
            f.service->OnSetFocus(TRUE);
            if (!c->editSink || !f.press()) return 100;
            const bool allow = mode == "start" || mode == "wide" || mode == "empty";
            int sent = 0, reads = 0, requests = 0, nested = 0;
            c->beforeWriteUnlock = [&] {
                if (mode == "additional" || mode == "offset") {
                    doc.value[2] = L'X';
                    doc.value[2] = L't';
                }
                doc.noFull = mode == "no-start";
                doc.onRangeRead = [&](LONG, LONG) { ++reads; };
                auto* record = new SelectionEditRecord(selection, &doc, nullptr);
                record->onTextNext = [&](ITfRange** out, ULONG* count) -> HRESULT {
                    if (++requests == 1) {
                        if (mode == "empty") return S_FALSE;
                        if (mode == "no-first") return E_FAIL;
                        if (mode == "bad-first") return S_OK;
                        *out = mode == "offset" ? new Range(doc, 2, 3) :
                            new Range(doc, 0, mode == "wide" ? static_cast<LONG>(doc.value.size()) : 0);
                        *count = 1;
                        return S_OK;
                    }
                    if (requests > 2 || mode == "error") return E_FAIL;
                    if (mode == "count") *count = 1;
                    if (mode == "nested") {
                        auto* other = new SelectionEditRecord(false, &doc, nullptr);
                        if (c->editSink->OnEndEdit(c, 99, other) == S_OK) ++nested;
                        other->Release();
                    }
                    if (mode == "additional" || mode == "unreported") {
                        *out = new Range(doc, 2, 3);
                        if (mode == "additional") {
                            *count = 1;
                            return S_OK;
                        }
                    }
                    return S_FALSE;
                };
                if (c->editSink->OnEndEdit(c, 99, record) == S_OK) ++sent;
                record->Release();
                doc.noFull = false;
                doc.onRangeRead = {};
            };
            const bool deleted = f.release() && doc.textAttempts == 1 && doc.textWrites == 1 &&
                doc.selectionAttempts == 1 && doc.value == L"after" && doc.cursor == 0;
            c->beforeWriteUnlock = {};
            const bool accepted = f.press('Z');
            const int expected = allow ? 2 : 1;
            const bool needsSecond = mode == "start" || mode == "wide" || mode == "additional" ||
                mode == "error" || mode == "count" || mode == "unreported" || mode == "nested";
            const bool safe = deleted && sent == 1 && !reads && accepted == allow &&
                doc.textAttempts == expected && doc.textWrites == expected && doc.selectionAttempts == expected &&
                doc.value == (allow ? L"beforeafter" : L"after") && doc.cursor == (allow ? 6 : 0);
            const bool ok = safe && requests == (needsSecond ? 2 : 1) && nested == (mode == "nested" ? 1 : 0);
            std::cout << "UPDATES selection=" << selection << " mode=" << mode << " sent=" << sent
                      << " requests=" << requests << " nested=" << nested << " reads=" << reads
                      << " allow=" << allow << " accepted=" << accepted << " writes=" << doc.textAttempts
                      << " moves=" << doc.selectionAttempts << " safe=" << safe << " ok=" << ok << '\n';
            failed += !ok;
        }
    }
    return failed;
}

// Compare every endpoint callback on the ordinary path, then separately
// exercise the last answer from each other kind of host query. Calibrate
// on this build so adding an earlier check cannot hide a late failure.
static int batchBoundarySuite(bool notify = false) {
    int cases = 0, failures = 0;
    for (bool undo : {false, true}) {
        for (const std::string phase : {"endpoint", "start", "selection", "origin", "extent",
                                        "head", "tail", "clone", "lock", "scope", "status", "read"}) {
            int boundary = 0;
            auto probe = [&](int index, const std::string& event) {
                Fixture f;
                Keyboard keys(true);
                auto* host = f.context;
                host->supportsStatus = notify;
                host->supportsEditSink = true;
                f.service->OnSetFocus(TRUE);
                if (!host->editSink) throw std::runtime_error("synthetic sink");
                auto& doc = host->doc;
                doc.tracked = std::make_shared<std::vector<Range*>>();
                if (!f.press() || (undo && !f.release())) throw std::runtime_error("batch setup");
                const int writes = doc.textAttempts, moves = doc.selectionAttempts;
                if (writes != int(undo)) throw std::runtime_error("batch baseline");
                const bool normal = event == "normal";
                int seen = 0, forbidden = 0, shifted = 0;
                bool changed = false;
                auto expected = doc.value;
                LONG position = doc.cursor, selection = doc.selectionEnd;
                auto interrupt = [&] {
                    if (doc.textAttempts != writes || ++seen != index || normal || changed) return;
                    changed = true;
                    if (event == "word") doc.value.front() = L'X';
                    if (event == "next") doc.value.back() = L'!';
                    if (event == "append") doc.value.push_back(L'!');
                    if (event == "trim") doc.value.pop_back();
                    if (event == "move") position = doc.cursor = undo ? 1 : 5;
                    if (event == "range") selection = doc.selectionEnd = position + 1;
                    if (event == "extra") host->extraRange = true;
                    if (event == "interim") host->selectionStyle.fInterimChar = TRUE;
                    if (event == "private") host->scope = IS_PRIVATE;
                    if (event == "readonly") host->documentStatus.dwDynamicFlags = TS_SD_READONLY;
                    if (event == "loading") host->documentStatus.dwDynamicFlags = TS_SD_LOADING;
                    if (event == "unlock") host->writeClient.reset();
                    if (notify) host->signalStatus();
                    if (event == "notice") {
                        auto* record = new SelectionEditRecord(true, nullptr, nullptr);
                        const auto result = host->editSink->OnEndEdit(host, 99, record);
                        record->Release();
                        if (result != S_OK) throw std::runtime_error("edit notification");
                    }
                    if (event == "drift") {
                        // Shift both live copies together, including the original
                        // caret for undo. Leave the actual selection alone.
                        for (auto* item : *doc.tracked) {
                            if (item->start == 0 && item->end == position) {
                                ++item->end;
                                ++shifted;
                            }
                        }
                    }
                    expected = doc.value;
                };
                std::function<void()> status;
                status = [&] { interrupt(); host->onStatus = status; };
                if (phase == "status") host->onStatus = status;
                if (phase == "lock") host->onLockQuery = interrupt;
                if (phase == "scope") host->onInputScope = interrupt;
                if (phase == "selection") doc.afterSelectionQuery = interrupt;
                if (phase == "origin") doc.afterDocumentStart = interrupt;
                if (phase == "extent") doc.afterDocumentEnd = interrupt;
                if (phase == "head") doc.afterHeadMove = interrupt;
                if (phase == "tail") doc.afterTailMove = interrupt;
                if (phase == "clone") doc.afterCopy = interrupt;
                if (phase == "start") doc.afterRangeStart = interrupt;
                if (phase == "endpoint") doc.onEndpoint = [&](LONG,LONG,LONG,LONG) { interrupt(); };
                doc.onRangeRead = [&](LONG, LONG) {
                    if (doc.textAttempts != writes) return;
                    if (changed && (event == "private" || event == "loading" ||
                                    event == "readonly" || event == "unlock")) ++forbidden;
                    if (phase == "read") interrupt();
                };
                const bool consumed = undo ? f.press('Z') : f.release();
                host->onStatus = {}; host->onLockQuery = {}; host->onInputScope = {};
                doc.afterSelectionQuery = {}; doc.afterDocumentStart = {}; doc.afterDocumentEnd = {};
                doc.afterHeadMove = {}; doc.afterTailMove = {}; doc.afterCopy = {};
                doc.afterRangeStart = {}; doc.onEndpoint = {}; doc.onRangeRead = {};
                if (normal) boundary = seen;
                const int delta = doc.textAttempts - writes, movement = doc.selectionAttempts - moves;
                const bool preserved = !delta && !movement && expected == doc.value &&
                                       doc.cursor == position && doc.selectionEnd == selection;
                const bool placed = delta == 1 && movement == 1 && doc.cursor == (undo ? 6 : 0) &&
                                    doc.value == (undo ? L"beforeafter" : L"after");
                bool stale = false;
                if (!undo && event == "word" && delta == 1 && f.press('Z')) {
                    stale = doc.value == L"beforeafter" && doc.textAttempts == writes + 2;
                }
                const bool ok = consumed && (normal ? placed : changed && preserved && !forbidden);
                ++cases;
                if (!ok) ++failures;
                std::cout << "BOUNDARY undo=" << undo << " phase=" << phase
                          << " trigger=" << index << " total=" << boundary << " event=" << event
                          << " fired=" << changed << " shifted=" << shifted << " reads=" << forbidden
                          << " writes=" << delta << " moves=" << movement << " stale=" << stale
                          << " consumed=" << consumed;
                if (notify) std::cout << " deliveries=" << host->statusDeliveries;
                std::cout << " ok=" << ok << "\n";
            };
            probe(0, "normal");
            if (boundary == 0) continue;
            for (int index = phase == "endpoint" ? 1 : boundary; index <= boundary; ++index) {
                if (notify) {
                    probe(index, "readonly");
                    probe(index, "loading");
                    continue;
                }
                for (const std::string event : {"word", "next", "append", "trim", "move", "range",
                                                "extra", "interim", "private", "readonly", "loading",
                                                "unlock", "notice"}) probe(index, event);
                if (index == boundary && phase != "head") probe(index, "drift");
            }
        }
    }
    std::cout << "BOUNDARY_RESULT count=" << cases << " failures=" << failures << "\n";
    return failures ? 1 : 0;
}

// The last query before a write is often later than the last query
// before a read. Locate the individual reads on a normal key path, then
// replay every injection in a new service and store. No real text is used.
static int batchReadSuite(bool notify = false) {
    int cases = 0, failures = 0;
    for (const std::string action : {"prepare", "delete", "undo"}) {
        const bool prepare = action == "prepare", undo = action == "undo";
        for (const std::string phase : {"selection", "scope", "status", "endpoint", "lock"}) {
            if (prepare && phase == "lock") continue;
            std::vector<int> markers;
            auto probe = [&](int slot, int index, const std::string& event) {
                Fixture f;
                Keyboard keys(true);
                auto* host = f.context;
                host->supportsStatus = notify;
                host->supportsEditSink = true;
                f.service->OnSetFocus(TRUE);
                if (!host->editSink) throw std::runtime_error("missing synthetic sink");
                auto& doc = host->doc;
                doc.tracked = std::make_shared<std::vector<Range*>>();
                if (!prepare && (!f.press() || (undo && !f.release())))
                    throw std::runtime_error("read probe setup");
                const int writes = doc.textAttempts, moves = doc.selectionAttempts;
                if (writes != int(undo)) throw std::runtime_error("wrong write baseline");
                const bool control = event == "control";
                const auto initial = doc.value;
                const LONG cursor = doc.cursor, end = doc.selectionEnd;
                int seen = 0, reads = 0, denied = 0;
                bool changed = false;
                auto interrupt = [&] {
                    if (doc.textAttempts != writes || ++seen != index || control || changed) return;
                    changed = true;
                    if (event == "private") host->scope = IS_PRIVATE;
                    if (event == "readonly") host->documentStatus.dwDynamicFlags = TS_SD_READONLY;
                    if (event == "loading") host->documentStatus.dwDynamicFlags = TS_SD_LOADING;
                    if (event == "unlock") host->writeClient.reset();
                    if (notify) host->signalStatus();
                };
                std::function<void()> status = [&] { interrupt(); host->onStatus = status; };
                if (phase == "selection") doc.afterSelectionQuery = interrupt;
                if (phase == "scope") host->onInputScope = interrupt;
                if (phase == "status") host->onStatus = status;
                if (phase == "lock") host->onLockQuery = interrupt;
                if (phase == "endpoint") doc.onEndpoint = [&](LONG,LONG,LONG,LONG) { interrupt(); };
                doc.onRangeRead = [&](LONG, LONG) {
                    if (doc.textAttempts != writes) return;
                    if (control) markers.push_back(seen);
                    ++reads;
                    if (changed) ++denied;
                };
                const bool consumed = prepare ? f.press() : undo ? f.press('Z') : f.release();
                host->onStatus = {}; host->onLockQuery = {}; host->onInputScope = {};
                doc.afterSelectionQuery = {}; doc.onEndpoint = {}; doc.onRangeRead = {};
                const int written = doc.textAttempts - writes, moved = doc.selectionAttempts - moves;
                const bool untouched = !written && !moved && doc.value == initial &&
                    doc.cursor == cursor && doc.selectionEnd == end;
                const bool normal = prepare ? untouched : written == 1 && moved == 1 &&
                    doc.value == (undo ? L"beforeafter" : L"after") && doc.cursor == (undo ? 6 : 0);
                // A preview rejected before the key is claimed must not
                // advertise an action. Report consumption independently.
                const bool refused = notify && prepare && !control && !consumed &&
                    !TextServiceTestAccess::batchPreview(f.service);
                const bool ok = (consumed || refused) &&
                    (control ? normal && reads : changed && untouched && !denied);
                ++cases;
                if (!ok) ++failures;
                std::cout << "PRE_READ action=" << action << " phase=" << phase
                          << " slot=" << slot << " trigger=" << index << " event=" << event
                          << " fired=" << changed << " reads=" << reads << " denied=" << denied
                          << " writes=" << written << " moves=" << moved << " consumed=" << consumed;
                if (notify) std::cout << " deliveries=" << host->statusDeliveries;
                std::cout << " ok=" << ok << "\n";
            };
            probe(0, 0, "control");
            int last = 0;
            for (size_t i = 0; i < markers.size(); ++i) {
                const int index = markers[i];
                // Only distinct, observed callbacks can be injected.
                if (index <= last) continue;
                last = index;
                for (const std::string event : {"private", "readonly", "loading", "unlock"}) {
                    if (notify && event != "readonly" && event != "loading") continue;
                    if (prepare && event == "unlock") continue;
                    probe(static_cast<int>(i + 1), index, event);
                }
            }
        }
    }
    std::cout << "PRE_READ_RESULT count=" << cases << " failures=" << failures << "\n";
    return failures ? 1 : 0;
}

// Supply the two context flags through the same interfaces used by TSF.
// The harness owns one reference for the duration of a synchronous key.
namespace {
struct TestFlag final : ITfCompartment {
    ULONG refs = 1;
    std::string mode;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != IID_ITfCompartment) return E_NOINTERFACE;
        *out = static_cast<ITfCompartment*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; }
    HRESULT STDMETHODCALLTYPE SetValue(TfClientId, const VARIANT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetValue(VARIANT* value) override {
        if (!value) return E_POINTER;
        VariantInit(value);
        if (mode == "unset") return S_FALSE;
        if (mode == "cleared") return E_UNEXPECTED;
        if (mode == "error") return E_ACCESSDENIED;
        if (mode == "empty-success") return S_OK;
        if (mode == "type") {
            value->vt = VT_BOOL;
            value->boolVal = VARIANT_TRUE;
            return S_OK;
        }
        value->vt = VT_I4;
        value->lVal = mode == "blocked" ? -1 : 0;
        return mode == "partial" ? S_FALSE : S_OK;
    }
};

struct TestFlags final : ITfCompartmentMgr {
    ULONG refs = 1;
    TestFlag flags[2];
    int field = -1;
    bool active = false, fired = false;
    std::string mode;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != IID_ITfCompartmentMgr) return E_NOINTERFACE;
        *out = static_cast<ITfCompartmentMgr*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; }
    HRESULT STDMETHODCALLTYPE ClearCompartment(TfClientId, REFGUID) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumCompartments(IEnumGUID**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCompartment(REFGUID id, ITfCompartment** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        const int which = id == GUID_COMPARTMENT_KEYBOARD_DISABLED ? 0 :
                          id == GUID_COMPARTMENT_EMPTYCONTEXT ? 1 : -1;
        if (which < 0) return E_INVALIDARG;
        const bool match = active && which == field;
        if (match) fired = true;
        if (match && mode == "lookup") return E_FAIL;
        if (match && mode == "null") return S_OK;
        if (match && mode == "null-partial") return S_FALSE;
        auto& flag = flags[which];
        flag.mode = match || mode == "unset" ? mode : "clear";
        *out = &flag;
        flag.AddRef();
        return match && mode == "lookup-partial" ? S_FALSE : S_OK;
    }
};
}

static int batchFlagSuite(bool nullOnly) {
    int cases = 0, failed = 0;
    for (const std::string action : {"prepare", "delete", "undo"}) {
        const bool prepare = action == "prepare", undo = action == "undo";
        int firstRead = 0, lastQuery = 0;
        auto run = [&](int trigger, int field, const std::string& mode) {
            TestFlags manager;
            manager.mode = mode;
            manager.field = field;
            Fixture f;
            Keyboard keys(true);
            auto* host = f.context;
            host->supportsEditSink = true;
            f.service->OnSetFocus(TRUE);
            auto& doc = host->doc;
            doc.tracked = std::make_shared<std::vector<Range*>>();
            if (!host->editSink || (!prepare && (!f.press() || (undo && !f.release()))))
                throw std::runtime_error("flag probe setup");
            const auto initial = doc.value;
            const LONG cursor = doc.cursor, end = doc.selectionEnd;
            const int writes = doc.textAttempts, moves = doc.selectionAttempts;
            int queries = 0, reads = 0, extra = 0;
            if (writes != int(undo)) throw std::runtime_error("flag probe baseline");
            host->queryFlags = [&](void** out) -> HRESULT {
                if (!out) return E_POINTER;
                *out = nullptr;
                if (doc.textAttempts == writes) ++queries;
                manager.active = trigger && queries == trigger && doc.textAttempts == writes;
                if (mode == "unsupported") return E_NOINTERFACE;
                if (manager.active && field < 0) {
                    manager.fired = true;
                    if (mode == "denied") return E_ACCESSDENIED;
                    if (mode == "null") return S_OK;
                    if (mode == "null-partial") return S_FALSE;
                }
                const HRESULT hr = manager.QueryInterface(IID_ITfCompartmentMgr, out);
                return manager.active && field < 0 && mode == "partial" ? S_FALSE : hr;
            };
            doc.onRangeRead = [&](LONG, LONG) {
                if (doc.textAttempts != writes) return;
                if (!reads && mode == "clear") firstRead = queries;
                ++reads;
                if (manager.fired) ++extra;
            };
            const bool consumed = prepare ? f.press() : undo ? f.press('Z') : f.release();
            host->queryFlags = {};
            doc.onRangeRead = {};
            if (mode == "clear") lastQuery = queries;
            const int written = doc.textAttempts - writes, moved = doc.selectionAttempts - moves;
            const bool balanced = manager.refs == 1 && manager.flags[0].refs == 1 && manager.flags[1].refs == 1;
            const bool untouched = !written && !moved && doc.value == initial &&
                                   doc.cursor == cursor && doc.selectionEnd == end;
            const bool normal = prepare ? untouched : written == 1 && moved == 1 &&
                doc.value == (undo ? L"beforeafter" : L"after") && doc.cursor == (undo ? 6 : 0);
            const bool ok = balanced && (trigger ? manager.fired && !extra && untouched :
                                         consumed && queries && reads && normal);
            ++cases;
            if (!ok) ++failed;
            std::cout << "FLAGS action=" << action << " slot=" << trigger << " field=" << field
                      << " mode=" << mode << " fired=" << manager.fired << " queries=" << queries
                      << " reads=" << reads << " extra=" << extra << " writes=" << written
                      << " moves=" << moved << " consumed=" << consumed << " balanced=" << balanced
                      << " ok=" << ok << "\n";
        };
        run(0, -1, "clear");
        if (firstRead <= 1 || lastQuery <= firstRead) throw std::runtime_error("flag calibration");
        if (!nullOnly) {
            run(0, -1, "unset");
            run(0, -1, "unsupported");
        }
        for (int slot : {1, firstRead, lastQuery}) {
            if (nullOnly) {
                for (int field : {-1, 0, 1}) {
                    run(slot, field, "null");
                    run(slot, field, "null-partial");
                }
            } else {
                run(slot, -1, "denied");
                run(slot, -1, "partial");
                for (int field : {0, 1})
                    for (const std::string mode : {"blocked", "lookup", "lookup-partial", "cleared",
                                                   "error", "empty-success", "type", "partial"})
                        run(slot, field, mode);
            }
        }
    }
    std::cout << "flag_cases=" << cases << " failed=" << failed << "\n";
    return failed ? 1 : 0;
}

// A host's two HRESULTs need not describe what the callback actually did.
// Keep all three observations separate, including a late retained callback.
static int batchRequestSuite() {
    int cases = 0, failures = 0;
    for (const std::string action : {"prepare", "delete", "undo"}) {
        const bool preparing = action == "prepare", undo = action == "undo";
        for (const std::string mode : {"normal", "partial", "failed", "partial-result",
                                      "failed-result", "skipped", "deferred", "masked", "applied-error"}) {
            if (preparing && mode == "applied-error") continue;
            Fixture f;
            Keyboard keyboard(true);
            auto* host = f.context;
            auto& doc = host->doc;
            if (!preparing && (!f.press() || (undo && !f.release())))
                throw std::runtime_error("request setup");
            const int baseline = doc.textAttempts, moves = doc.selectionAttempts;
            const auto initial = doc.value;
            const bool skipped = mode == "skipped", late = mode == "deferred";
            const bool masked = mode == "masked", applied = mode == "applied-error";
            const bool normal = mode == "normal";
            int replies = 0;
            HRESULT actual = E_UNEXPECTED;
            host->deferSynchronous = skipped || late;
            doc.noRead = masked;
            doc.writeThenFail = applied;
            host->sessionReply = [&](DWORD flags, HRESULT* result) -> HRESULT {
                const bool write = (flags & TF_ES_READWRITE) == TF_ES_READWRITE;
                if (write == preparing || replies) return S_OK;
                ++replies;
                actual = *result;
                if (skipped) {
                    auto retained = std::exchange(host->queued, {});
                    for (auto* call : retained) call->Release();
                }
                if (skipped || late || masked || applied) *result = S_OK;
                if (mode == "partial-result") *result = S_FALSE;
                if (mode == "failed-result") *result = E_FAIL;
                if (mode == "partial") return S_FALSE;
                return mode == "failed" ? E_FAIL : S_OK;
            };
            const bool consumed = preparing ? f.press() : undo ? f.press('Z') : f.release();
            host->sessionReply = {};
            host->deferSynchronous = doc.noRead = doc.writeThenFail = false;
            const int attempts = doc.textAttempts, placements = doc.selectionAttempts;
            const auto after = doc.value;
            const bool preview = TextServiceTestAccess::batchPreview(f.service);
            const bool offered = TextServiceTestAccess::batchUndoOffered(f.service);
            const bool success = TextServiceTestAccess::batchUndoConfirmed(f.service);
            const auto delayed = host->flush();
            const bool drained = delayed.size() == size_t(late) && (!late || delayed.front() == E_ABORT) &&
                doc.textAttempts == attempts && doc.selectionAttempts == placements && doc.value == after;
            const bool didWrite = !preparing && !skipped && !late && !masked;
            const bool exact = attempts == baseline + int(didWrite) &&
                placements == moves + int(didWrite && !applied) &&
                after == (didWrite ? (undo ? L"beforeafter" : L"after") : initial);
            // A host may independently arrive at the expected post-delete text.
            // A skipped/failed deletion must never resurrect the previous prefix.
            bool taken = false;
            if (!preparing && !undo) {
                doc.value = L"after";
                doc.cursor = 0;
                doc.selectionEnd = -1;
                taken = f.press('Z');
            }
            const bool restored = !preparing && !undo && doc.value == L"beforeafter";
            const bool realUndo = !preparing && !undo && normal;
            const bool ok = replies == 1 && drained && exact &&
                ((skipped || late) ? actual == TF_S_ASYNC : masked || applied ? FAILED(actual) : actual == S_OK) &&
                (preparing ? preview == normal : consumed) && offered == realUndo &&
                success == (normal && undo) && taken == realUndo && restored == realUndo &&
                doc.textAttempts == attempts + int(realUndo);
            ++cases;
            if (!ok) ++failures;
            std::cout << "REPLY action=" << action << " mode=" << mode << " calls=" << replies
                      << " actual=" << actual << " consumed=" << consumed << " preview=" << preview
                      << " offered=" << offered << " confirmed=" << success << " drained=" << drained
                      << " writes=" << attempts - baseline << " moves=" << placements - moves
                      << " exact=" << exact << " restored=" << restored << " ok=" << ok << "\n";
        }
    }
    std::cout << "REPLY_RESULT count=" << cases << " failures=" << failures << "\n";
    return failures ? 1 : 0;
}

// Exercise the last full read, including a host with a smaller transfer limit.
// Moving reads used for the initial snapshot keep their normal implementation.
static int batchTransferSuite(bool lateCopy) {
    int total = 0, failures = 0;
    for (bool undo : {false, true}) {
        for (const std::string mode : {"normal", "short", "empty", "partial", "over",
                                      "error", "changed", "secret", "large", "partial-secret",
                                      "short-front", "short-tail", "short-partial", "short-zero",
                                      "short-limited", "zero", "stale-copy", "copy-notice"}) {
            if (lateCopy != (mode == "stale-copy" || mode == "copy-notice")) continue;
            Fixture f;
            Keyboard keys(true);
            auto* host = f.context;
            host->supportsEditSink = true;
            f.service->OnSetFocus(TRUE);
            if (!host->editSink) throw std::runtime_error("transfer sink");
            auto& doc = host->doc;
            const std::wstring prefix = mode == "large" ? std::wstring(16384, L'甲') : L"before";
            const std::wstring suffix = mode == "empty" ? L"" :
                mode == "large" ? std::wstring(16384, L'乙') : L"after";
            doc.value = prefix + suffix;
            doc.cursor = static_cast<LONG>(prefix.size());
            if (!f.press() || (undo && !f.release())) throw std::runtime_error("transfer setup");
            const int start = doc.textAttempts, moves = doc.selectionAttempts;
            int calls = 0, extra = 0;
            bool secret = false;
            auto expected = doc.value;
            doc.onRangeRead = [&](LONG,LONG) { if (secret) ++extra; };
            bool partial = false;
            doc.afterTransfer = [&](DWORD flags, WCHAR* text, ULONG capacity, ULONG* count) {
                if (flags && !partial) return S_OK;
                if (flags && doc.textAttempts != start) return S_OK;
                ++calls;
                if (calls > 1) {
                    if (mode == "short-partial") return S_FALSE;
                    if (mode == "short-zero") *count = 0;
                    if (mode == "short-limited") *count = std::min<ULONG>(2, *count);
                    return S_OK;
                }
                if (lateCopy) {
                    expected.front() = doc.value.front() = L'!';
                    if (mode == "copy-notice") {
                        auto* record = new SelectionEditRecord(true, nullptr, nullptr);
                        const HRESULT hr = host->editSink->OnEndEdit(host, 99, record);
                        record->Release();
                        if (hr != S_OK) throw std::runtime_error("transfer notice");
                    }
                    return S_OK;
                }
                if (mode == "zero") *count = 0;
                if (mode.find("short-") == 0) {
                    partial = true;
                    *count = 2;
                    if (mode == "short-front") expected.front() = doc.value.front() = L'!';
                    if (mode == "short-tail") expected.back() = doc.value.back() = L'!';
                }
                if (mode == "error") return E_FAIL;
                if (mode == "partial") return S_FALSE;
                if (mode == "over") *count = capacity + 1;
                if (mode == "changed") expected.front() = doc.value.front() = text[0] = L'!';
                if (mode == "short" || mode == "partial-secret") *count = 2;
                if (mode == "secret" || mode == "partial-secret") {
                    secret = true;
                    host->scope = IS_PASSWORD;
                }
                return S_OK;
            };
            const bool consumed = undo ? f.press('Z') : f.release();
            doc.onRangeRead = {};
            doc.afterTransfer = {};
            const bool positive = mode == "normal" || mode == "short" || mode == "large" ||
                                  mode == "empty" || mode == "short-limited";
            const bool ok = consumed && calls >= 1 && !extra &&
                doc.textAttempts == start + int(positive) && doc.selectionAttempts == moves + int(positive) &&
                doc.value == (positive ? (undo ? prefix + suffix : suffix) : expected) &&
                TextServiceTestAccess::batchUndoOffered(f.service) == (positive && !undo);
            ++total;
            if (!ok) ++failures;
            std::cout << "TRANSFER undo=" << undo << " mode=" << mode << " calls=" << calls
                      << " extra=" << extra << " writes=" << doc.textAttempts - start
                      << " moves=" << doc.selectionAttempts - moves << " ok=" << ok << "\n";
        }
    }
    std::cout << "TRANSFER_RESULT count=" << total << " failures=" << failures << "\n";
    return failures ? 1 : 0;
}

// Calibrate again on each executable. A first transfer and a final one
// are separate tests even when the provider currently sees just one.
static int batchTransactionSuite() {
    int total = 0, failures = 0;
    for (bool undo : {false, true}) {
        for (const std::string stage : {"copy", "transfer", "selection", "start", "endpoint",
                                        "extent", "scope", "lock", "wrote", "placed", "closing"}) {
            int last = 0;
            auto probe = [&](const std::string& event, bool first = false) {
                Fixture f;
                Keyboard keys(true);
                auto* host = f.context;
                host->supportsEditSink = host->supportsTransactions = true;
                f.service->OnSetFocus(TRUE);
                auto& doc = host->doc;
                if (!host->editSink || !host->transactions || !f.press() || (undo && !f.release()))
                    throw std::runtime_error("batch transaction setup");
                const int writes = doc.textAttempts, moves = doc.selectionAttempts;
                auto expected = doc.value;
                const bool normal = event == "normal";
                const bool closing = stage == "closing";
                const bool written = stage == "wrote" || stage == "placed" || closing;
                int calls = 0, extra = 0;
                bool fired = false;
                auto interrupt = [&] {
                    if ((!written && doc.textAttempts != writes) || ++calls != (first ? 1 : last) ||
                        normal || fired) return;
                    fired = true;
                    if (event == "other") {
                        auto* other = new Context;
                        host->boundary(false, other);
                        other->Release();
                        return;
                    }
                    if (event == "silent" || event == "replace")
                        expected.front() = doc.value.front() = L'!';
                    if (event == "silent") return;
                    if (event == "private") host->scope = IS_PASSWORD;
                    if (event != "start") host->boundary(false);
                    if (event != "end") host->boundary(true);
                };
                doc.onRangeRead = [&](LONG, LONG) {
                    if (fired && event == "private") ++extra;
                };
                doc.afterTransfer = [&](DWORD flags, WCHAR*, ULONG, ULONG*) {
                    if (stage == "transfer" || (stage == "copy" && !flags)) interrupt();
                    return S_OK;
                };
                if (stage == "selection") doc.afterSelectionQuery = interrupt;
                if (stage == "start") doc.afterRangeStart = interrupt;
                if (stage == "endpoint") doc.onEndpoint = [&](LONG,LONG,LONG,LONG) { interrupt(); };
                if (stage == "extent") doc.afterDocumentEnd = interrupt;
                if (stage == "scope") host->onInputScope = interrupt;
                if (stage == "lock") host->onLockQuery = interrupt;
                if (stage == "wrote") doc.afterWrite = interrupt;
                if (stage == "placed") host->afterSelection = interrupt;
                if (closing) host->beforeWriteUnlock = [&] {
                    if (event != "classify") interrupt();
                    auto* record = new SelectionEditRecord(true, &doc, nullptr);
                    if (event == "classify") {
                        record->onTextNext = [&](ITfRange**, ULONG*) -> HRESULT {
                            interrupt();
                            return S_FALSE;
                        };
                    }
                    const auto hr = host->editSink->OnEndEdit(host, 99, record);
                    record->Release();
                    if (hr != S_OK) throw std::runtime_error("end edit");
                };
                const bool consumed = undo ? f.press('Z') : f.release();
                doc.afterTransfer = {};
                doc.onRangeRead = {}; doc.afterSelectionQuery = {}; doc.afterRangeStart = {};
                doc.onEndpoint = {}; doc.afterDocumentEnd = {}; doc.afterWrite = {};
                host->onInputScope = {}; host->onLockQuery = {}; host->afterSelection = {};
                host->beforeWriteUnlock = {};
                if (normal) last = calls;
                const bool accept = normal || event == "other";
                const bool offered = TextServiceTestAccess::batchUndoOffered(f.service);
                const int delta = doc.textAttempts - writes, moved = doc.selectionAttempts - moves;
                const bool mustWrite = accept || written;
                const bool mustMove = accept || closing || stage == "placed";
                const bool ok = last && consumed && (normal || fired) && !extra &&
                    delta == int(mustWrite) && moved == int(mustMove) &&
                    doc.value == (mustWrite ? (undo ? L"beforeafter" : L"after") : expected) &&
                    (!mustMove || doc.cursor == (undo ? 6 : 0)) && offered == (accept && !undo);
                ++total;
                if (!ok) ++failures;
                std::cout << "TX undo=" << undo << " stage=" << stage << " event=" << event
                          << " first=" << first << " last=" << last << " fired=" << fired
                          << " extra=" << extra << " consumed=" << consumed << " writes=" << delta
                          << " moves=" << moved << " offered=" << offered << " ok=" << ok << "\n";
            };
            if (undo && stage == "closing") continue;
            for (const auto* event : {"normal", "other", "start", "end", "rollover"}) probe(event);
            if (stage == "closing") probe("classify");
            if (stage == "copy" || stage == "transfer") {
                for (const auto* event : {"silent", "replace", "private", "rollover"}) {
                    probe(event, true);
                    probe(event);
                }
            }
        }
    }
    std::cout << "TX_RESULT count=" << total << " failures=" << failures << "\n";
    return failures ? 1 : 0;
}

// A temporary status transition can leave the same flags, text and
// selection as before. Count actual edits separately from notification.
static int batchStatusSuite() {
    int cases = 0, failures = 0;
    for (bool undo : {false, true}) {
        for (const std::string stage : {"ordinary", "other", "unsupported", "pending", "test",
                                        "transfer", "wrote", "placed", "unlock", "return"}) {
            Fixture f;
            Keyboard keys(true);
            auto* host = f.context;
            host->supportsEditSink = host->supportsTransactions = true;
            host->supportsStatus = stage != "unsupported";
            f.service->OnSetFocus(TRUE);
            if (!host->editSink || !host->transactions || !f.press() || (undo && !f.release()))
                throw std::runtime_error("status setup");
            auto& doc = host->doc;
            const auto initial = doc.value;
            const int writes = doc.textAttempts, moves = doc.selectionAttempts;
            bool fired = false;
            int extra = 0;
            auto flip = [&] {
                if (fired) return;
                fired = true;
                if (stage == "other") {
                    auto* other = new Context;
                    host->signalStatus(other);
                    other->Release();
                    return;
                }
                host->documentStatus.dwDynamicFlags = TS_SD_READONLY;
                host->signalStatus();
                host->documentStatus.dwDynamicFlags = 0;
                host->signalStatus();
            };
            if (stage == "pending" || stage == "other") flip();
            if (stage == "transfer") doc.afterTransfer = [&](DWORD, WCHAR*, ULONG, ULONG*) {
                flip();
                return S_OK;
            };
            if (stage == "wrote") doc.afterWrite = flip;
            if (stage == "placed") host->afterSelection = flip;
            if (stage == "unlock") host->beforeWriteUnlock = flip;
            if (stage == "return") host->afterWriteUnlock = flip;
            doc.onRangeRead = [&](LONG,LONG) { if (fired && stage != "other") ++extra; };
            bool consumed = false;
            if (stage == "test") {
                const bool claimed = undo ? f.preflight('Z') : f.preflightUp(VK_BACK);
                flip();
                BOOL handled = FALSE;
                const bool sent = undo ? f.dispatch('Z') :
                    SUCCEEDED(f.service->OnKeyUp(host, VK_BACK, 2, &handled)) && handled;
                consumed = claimed && sent;
            } else {
                consumed = undo ? f.press('Z') : f.release();
            }
            doc.afterTransfer = {}; doc.afterWrite = {}; doc.onRangeRead = {};
            host->afterSelection = {}; host->beforeWriteUnlock = {}; host->afterWriteUnlock = {};
            const bool normal = stage == "ordinary" || stage == "other" || stage == "unsupported";
            const bool placed = normal || stage == "placed" || stage == "unlock" || stage == "return";
            const bool written = placed || stage == "wrote";
            const bool offered = TextServiceTestAccess::batchUndoOffered(f.service);
            const bool confirmed = TextServiceTestAccess::batchUndoConfirmed(f.service);
            const int delta = doc.textAttempts - writes, moved = doc.selectionAttempts - moves;
            const bool ok = consumed && (normal || fired) && extra == 0 &&
                delta == int(written) && moved == int(placed) &&
                doc.value == (written ? (undo ? L"beforeafter" : L"after") : initial) &&
                offered == (normal && !undo) && confirmed == (normal && undo);
            ++cases;
            if (!ok) ++failures;
            std::cout << "STATUS undo=" << undo << " stage=" << stage
                      << " deliveries=" << host->statusDeliveries << " consumed=" << consumed
                      << " extra=" << extra << " writes=" << delta << " moves=" << moved
                      << " offered=" << offered << " confirmed=" << confirmed << " ok=" << ok << "\n";
        }
    }
    for (const std::string stage : {"normal", "unsupported", "reentry", "denied"}) {
        Fixture f;
        auto* host = f.context;
        host->supportsEditSink = host->supportsTransactions = true;
        host->supportsStatus = stage != "unsupported";
        host->rejectStatus = stage == "denied";
        if (stage == "reentry") host->duringStatusAdvice = [&] { f.service->OnSetFocus(FALSE); };
        f.service->OnSetFocus(TRUE);
        const bool present = host->statusSink != nullptr;
        const bool bound = host->editSink && host->transactions;
        f.service->OnSetFocus(FALSE);
        const bool ok = present == (stage == "normal") && bound == (stage != "reentry") &&
            !host->statusSink && !host->transactions && !host->editSink &&
            host->statusDetached == int(stage == "normal" || stage == "reentry");
        ++cases;
        if (!ok) ++failures;
        std::cout << "SUBSCRIPTION stage=" << stage << " present=" << present
                  << " detached=" << host->statusDetached << " bound=" << bound << " ok=" << ok << "\n";
    }
    std::cout << "STATUS_RESULT count=" << cases << " failures=" << failures << "\n";
    return failures ? 1 : 0;
}

// An editor can service a key while registering either optional sink.
// A delivered transition must retire that preview even before AdviseSink
// has returned its cookie. Neither another document nor an earlier event
// should poison a new, deliberate command.
static int batchAdviceSuite() {
    int cases = 0, failures = 0;
    for (bool status : {false, true}) {
        for (bool undo : {false, true}) {
            for (const std::string event : {"quiet", "other", "before", "during", "returned"}) {
                Fixture f;
                auto* host = f.context;
                host->supportsEditSink = host->supportsTransactions = host->supportsStatus = true;
                auto& doc = host->doc;
                int delivered = 0;
                bool entered = false, armed = false;
                auto pulse = [&] {
                    auto* other = event == "other" ? new Context : nullptr;
                    if (status) {
                        if (!host->statusSink) throw std::runtime_error("no status sink");
                        const auto before = host->statusDeliveries;
                        host->documentStatus.dwDynamicFlags = TS_SD_READONLY;
                        host->signalStatus(other);
                        host->documentStatus.dwDynamicFlags = 0;
                        host->signalStatus(other);
                        delivered += host->statusDeliveries - before;
                    } else {
                        if (!host->transactions) throw std::runtime_error("no transaction sink");
                        host->boundary(true, other);
                        host->boundary(false, other);
                        delivered += 2;
                    }
                    if (other) other->Release();
                };
                auto& callback = status ? host->duringStatusAdvice : host->duringTransactionAdvice;
                callback = [&] {
                    entered = true;
                    if (event == "before") pulse();
                    armed = f.press() && (!undo || f.release());
                    if (event == "during" || event == "other") pulse();
                };
                f.service->OnSetFocus(TRUE);
                if (event == "returned") pulse();
                const bool stale = event == "during" || event == "returned";
                const bool setup = entered && armed && host->statusSink && host->transactions &&
                    delivered == (event == "quiet" ? 0 : 2) &&
                    doc.value == (undo ? L"after" : L"beforeafter");
                const int before = doc.textAttempts, placed = doc.selectionAttempts;
                int reads = 0;
                doc.onRangeRead = [&](LONG, LONG) { ++reads; };
                const bool consumed = undo ? f.press('Z') : f.release();
                doc.onRangeRead = {};
                const int writes = doc.textAttempts - before, moves = doc.selectionAttempts - placed;
                const bool offered = TextServiceTestAccess::batchUndoOffered(f.service);
                const bool confirmed = TextServiceTestAccess::batchUndoConfirmed(f.service);
                const bool ok = setup && consumed && (!stale || reads == 0) &&
                    writes == int(!stale) && moves == int(!stale) &&
                    doc.value == ((undo != stale) ? L"beforeafter" : L"after") &&
                    offered == (!stale && !undo) && confirmed == (!stale && undo);
                ++cases;
                if (!ok) ++failures;
                std::cout << "ADVICE kind=" << (status ? "status" : "transaction")
                          << " undo=" << undo << " event=" << event << " delivered=" << delivered
                          << " setup=" << setup << " consumed=" << consumed << " reads=" << reads
                          << " writes=" << writes << " moves=" << moves << " offered=" << offered
                          << " confirmed=" << confirmed << " ok=" << ok << "\n";
            }
        }
    }
    std::cout << "ADVICE_RESULT count=" << cases << " failures=" << failures << "\n";
    return failures ? 1 : 0;
}

static int batchPaintSuite() {
    int failures = 0;
    for (const std::string stage : {"ordinary", "stale", "other", "replace"}) {
        Fixture f;
        Keyboard keys(true);
        auto* host = f.context;
        host->supportsEditSink = host->supportsStatus = true;
        f.service->OnSetFocus(TRUE);
        if (!host->statusSink) throw std::runtime_error("status sink required");
        bool fired = false;
        HWND popup = nullptr;
        batch_paint::after = [&](HWND window) {
            popup = window;
            fired = true;
            if (stage == "ordinary") return;
            if (stage == "other") {
                auto* other = new Context;
                host->signalStatus(other);
                other->Release();
                return;
            }
            host->documentStatus.dwDynamicFlags = TS_SD_LOADING;
            host->signalStatus();
            host->documentStatus.dwDynamicFlags = 0;
            host->signalStatus();
        };
        const bool consumed = f.press();
        batch_paint::after = {};
        const bool armed = TextServiceTestAccess::batchPreview(f.service);
        const bool active = stage == "ordinary" || stage == "other";
        const bool released = f.release();
        const bool safeFirst = host->doc.textAttempts == int(active) &&
            host->doc.selectionAttempts == int(active) &&
            host->doc.value == (active ? L"after" : L"beforeafter");
        bool next = true;
        int refreshed = 0;
        if (stage == "replace") {
            next = f.press() && TextServiceTestAccess::batchPreview(f.service);
            MSG msg{};
            while (popup && refreshed < 8 &&
                   PeekMessageW(&msg, popup, HostEditMessage, HostEditMessage, PM_REMOVE)) {
                ++refreshed;
                DispatchMessageW(&msg);
            }
            next = next && refreshed > 0 && TextServiceTestAccess::batchPreview(f.service) &&
                f.release() && host->doc.textAttempts == 1 && host->doc.value == L"after";
        }
        const bool ok = consumed && released && fired && popup && armed == active && safeFirst && next &&
            host->statusDeliveries == (active ? int(stage == "other") : 2);
        if (!ok) ++failures;
        std::cout << "PAINT stage=" << stage << " fired=" << fired << " armed=" << armed
                  << " refreshed=" << refreshed << " next=" << next << " firstSafe=" << safeFirst
                  << " deliveries=" << host->statusDeliveries << " ok=" << ok << "\n";
    }
    std::cout << "PAINT_RESULT count=4 failures=" << failures << "\n";
    return failures ? 1 : 0;
}

// Distinguish the status transition from the later sink delivery.
static int deliverySuite(bool pinned) {
    int cases = 0, failed = 0;
    for (const std::string action : {"preview", "delete", "undo"}) {
        const bool preview = action == "preview", undo = action == "undo";
        for (const std::string point : {"read", "extent", "selection", "compare", "scope", "lock", "status"}) {
            const bool reading = point == "read";
            if (preview && !reading) continue;
            int boundary = 0, fixed = 0;
            auto probe = [&](int index, const std::string& state, const std::string& timing) {
                Fixture f;
                Keyboard keys(true);
                auto* host = f.context;
                host->supportsTransactions = host->supportsEditSink = true;
                host->supportsStatus = timing != "unsupported";
                f.service->OnSetFocus(TRUE);
                if (!host->editSink || !host->transactions ||
                    (host->statusSink != nullptr) != host->supportsStatus)
                    throw std::runtime_error("delivery setup");
                auto& doc = host->doc;
                doc.tracked = std::make_shared<std::vector<Range*>>();
                if (!preview && (!f.press() || (undo && !f.release())))
                    throw std::runtime_error("delivery precondition");
                const int writes = doc.textAttempts, moves = doc.selectionAttempts;
                const auto initial = doc.value;
                const LONG caret = doc.cursor, end = doc.selectionEnd;
                const bool normal = state == "normal", other = state == "other";
                const bool lateChange = timing == "post", legal = normal || other;
                int seen = 0, reads = 0, denied = 0, readAfter = 0;
                int tick = 0, change = 0, delivery = 0, firstRead = 0, write = 0, move = 0;
                int readsAtChange = 0, readsAtDelivery = 0;
                auto deliver = [&] {
                    if (!change || delivery || timing == "never" || timing == "unsupported") return;
                    delivery = ++tick;
                    readsAtDelivery = reads;
                    if (other) {
                        auto* foreign = new Context;
                        host->signalStatus(foreign);
                        foreign->Release();
                    } else host->signalStatus();
                };
                auto changeNow = [&] {
                    change = ++tick;
                    readsAtChange = reads;
                    if (!other)
                        host->documentStatus.dwDynamicFlags = state == "readonly" ? TS_SD_READONLY : TS_SD_LOADING;
                    if (timing == "now" || lateChange) deliver();
                };
                auto interrupt = [&] {
                    if (write || (reading && reads)) return;
                    ++seen;
                    if (normal || lateChange || change || seen != index) return;
                    changeNow();
                };
                std::function<void()> status = [&] { interrupt(); host->onStatus = status; };
                if (point == "status") host->onStatus = status;
                if (point == "scope" || reading) host->onInputScope = interrupt;
                if (point == "lock") host->onLockQuery = interrupt;
                if (point == "extent") doc.afterDocumentEnd = interrupt;
                if (point == "selection") doc.afterSelectionQuery = interrupt;
                if (point == "compare") doc.afterRangeStart = interrupt;
                doc.onRangeRead = [&](LONG, LONG) {
                    ++reads;
                    if (!firstRead) firstRead = ++tick;
                    if (reading && normal && reads == 1) boundary = seen;
                    if (change && !legal) ++denied;
                    if (delivery && !legal) ++readAfter;
                };
                doc.afterTransfer = [&](DWORD, WCHAR*, ULONG, ULONG*) {
                    if (reading && timing == "access") deliver();
                    return S_OK;
                };
                doc.afterWrite = [&] {
                    write = ++tick;
                    if (!reading && normal) boundary = seen;
                    if (lateChange) changeNow();
                    if (!reading && timing == "access") deliver();
                };
                host->afterSelection = [&] { move = ++tick; };
                host->afterWriteUnlock = [&] { if (timing == "unlock") deliver(); };
                host->afterRead = [&] { if (timing == "unlock") deliver(); };
                const bool consumed = preview ? f.press() : undo ? f.press('Z') : f.release();
                const int returned = ++tick;
                if (timing == "return") deliver();
                // If the action stopped early, deliver the queued update after return.
                const bool drained = change && !delivery && timing != "never" && timing != "unsupported";
                if (drained) deliver();
                host->onInputScope = {}; host->onLockQuery = {}; host->onStatus = {};
                host->afterRead = {}; host->afterWriteUnlock = {}; host->afterSelection = {};
                doc.afterRangeStart = {}; doc.afterSelectionQuery = {}; doc.afterDocumentEnd = {};
                doc.onRangeRead = {}; doc.afterTransfer = {}; doc.afterWrite = {};
                const int attempted = doc.textAttempts - writes, moved = doc.selectionAttempts - moves;
                const bool shown = TextServiceTestAccess::batchPreview(f.service);
                const bool offered = TextServiceTestAccess::batchUndoOffered(f.service);
                const bool confirmed = TextServiceTestAccess::batchUndoConfirmed(f.service);
                const bool untouched = !attempted && !moved && doc.value == initial &&
                    doc.cursor == caret && doc.selectionEnd == end;
                const bool placed = attempted == 1 && moved == 1 &&
                    doc.value == (undo ? L"beforeafter" : L"after") && doc.cursor == (undo ? 6 : 0);
                const bool key = consumed || (preview && !legal && !shown);
                const bool response = legal ? (preview ? shown && untouched :
                    placed && offered == !undo && confirmed == undo) :
                    !shown && !offered && !confirmed &&
                    (lateChange ? attempted == 1 && !moved &&
                        doc.value == (undo ? L"beforeafter" : L"after") : untouched);
                const bool ok = key && response && denied == 0 && readAfter == 0;
                if (normal ? !boundary : !change) throw std::runtime_error("unreached event");
                if (host->statusDeliveries != int(delivery != 0) || attempted != int(write != 0) ||
                    moved != int(move != 0)) throw std::runtime_error("trace mismatch");
                ++cases;
                failed += !ok;
                std::cout << "DELIVERY action=" << action << " point=" << point << " state=" << state
                    << " timing=" << timing << " index=" << index << " boundary=" << boundary
                    << " change=" << change << " delivery=" << delivery << " drain=" << drained
                    << " first=" << firstRead << " write=" << write << " move=" << move
                    << " returned=" << returned << " reads=" << reads << " before=" << readsAtChange
                    << " sent=" << readsAtDelivery << " denied=" << denied << " after=" << readAfter
                    << " writes=" << attempted << " moves=" << moved << " consumed=" << consumed
                    << " shown=" << shown << " offered=" << offered << " confirmed=" << confirmed
                    << " untouched=" << untouched << " placed=" << placed << " ok=" << ok << "\n";
            };
            probe(0, "normal", "none");
            if (action == "preview" && point == "read") fixed = 4;
            if (action == "delete" && point == "read") fixed = 4;
            if (action == "delete" && point == "extent") fixed = 3;
            if (action == "delete" && point == "selection") fixed = 28;
            if (action == "delete" && point == "compare") fixed = 41;
            if (action == "delete" && point == "scope") fixed = 18;
            if (action == "delete" && point == "lock") fixed = 34;
            if (action == "delete" && point == "status") fixed = 28;
            if (action == "undo" && point == "read") fixed = 4;
            if (action == "undo" && point == "extent") fixed = 3;
            if (action == "undo" && point == "selection") fixed = 19;
            if (action == "undo" && point == "compare") fixed = 23;
            if (action == "undo" && point == "scope") fixed = 12;
            if (action == "undo" && point == "lock") fixed = 22;
            if (action == "undo" && point == "status") fixed = 19;
            const int trigger = pinned ? fixed : boundary;
            if (trigger <= 0) throw std::runtime_error("missing delivery index");
            probe(trigger, "other", "now");
            for (const std::string state : {"readonly", "loading"}) {
                for (const std::string timing : {"now", "access", "unlock", "return", "never", "unsupported"})
                    probe(trigger, state, timing);
                if (point == "compare") probe(trigger, state, "post");
            }
        }
    }
    std::cout << "DELIVERY_RESULT count=" << cases << " failures=" << failed << "\n";
    return failed ? 1 : 0;
}

// The caret may have an ordinary scope even if a wider range crosses a
// protected field. Never transfer that range just to decide whether to edit.
static int batchRangeScopeSuite() {
    int failed = 0, total = 0;
    for (const std::string phase : {"preview", "release", "undo"}) {
        for (const std::string region : {"prefix", "tail", "second-chunk"}) {
            if (phase == "undo" && region == "prefix") continue;
            for (const std::string policy : {"ordinary", "private", "password", "pin",
                                             "url", "mixed", "denied", "failed"}) {
                Fixture f;
                auto* host = f.context;
                auto& doc = host->doc;
                if (region == "second-chunk") doc.value.append(2300, L'x');
                const auto original = doc.value;
                const bool undo = phase == "undo", preview = phase == "preview";
                if (!preview && !f.press()) return 3;
                if (undo && (!f.release() || doc.value != original.substr(6))) return 4;
                const auto before = doc.value;
                const auto caret = doc.cursor;
                const auto attempts = doc.textAttempts, selections = doc.selectionAttempts;
                const LONG sensitive = region == "prefix" ? 1 :
                    region == "tail" ? caret + 2 : static_cast<LONG>(before.size()) - 1;
                int deniedReads = 0, queries = 0;
                const bool blocked = policy != "ordinary";
                auto overlaps = [&](LONG start, LONG end) {
                    return start <= sensitive && sensitive < end;
                };
                doc.onRangeRead = [&](LONG start, LONG end) {
                    if (blocked && overlaps(start, end)) ++deniedReads;
                };
                host->scopeForRange = [&](LONG start, LONG end, InputScope& scope) -> HRESULT {
                    if (!overlaps(start, end)) return S_OK;
                    ++queries;
                    if (policy == "mixed") return S_FALSE;
                    if (policy == "denied") return E_ACCESSDENIED;
                    if (policy == "failed") return E_FAIL;
                    if (policy == "password") scope = IS_PASSWORD;
                    if (policy == "private") scope = IS_PRIVATE;
                    if (policy == "pin") scope = IS_NUMERIC_PIN;
                    if (policy == "url") scope = IS_URL;
                    return S_OK;
                };
                bool started = true;
                if (preview) started = f.press();
                if (undo) f.press('Z');
                else if (started) f.release();
                const bool unchanged = before == doc.value && caret == doc.cursor &&
                    doc.textAttempts == attempts && doc.selectionAttempts == selections;
                const bool applied = doc.value == (undo ? original : original.substr(6)) &&
                    doc.cursor == (undo ? 6 : 0) && doc.textAttempts == attempts + 1;
                const bool ok = blocked ? !deniedReads && unchanged : applied;
                std::cout << "RANGE_SCOPE " << phase << "/" << region << "/" << policy
                          << " reads=" << deniedReads << " queries=" << queries
                          << " writes=" << doc.textAttempts - attempts << " ok=" << ok << "\n";
                ++total;
                if (!ok) ++failed;
                host->scopeForRange = {};
                doc.onRangeRead = {};
            }
        }
    }
    std::cout << "RANGE_SCOPE_RESULT total=" << total << " failed=" << failed << "\n";
    return failed ? 1 : 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "advice") return batchAdviceSuite();
    if (argc == 2 && std::string(argv[1]) == "range-scope") return batchRangeScopeSuite();
    if (argc == 2 && std::string(argv[1]) == "delivery") return deliverySuite(false);
    if (argc == 2 && std::string(argv[1]) == "pinned") return deliverySuite(true);
    if (argc == 2 && std::string(argv[1]) == "paint") return batchPaintSuite();
    if (argc == 2 && std::string(argv[1]) == "status") return batchStatusSuite();
    if (argc == 2 && std::string(argv[1]) == "status-read") return batchReadSuite(true);
    if (argc == 2 && std::string(argv[1]) == "status-write") return batchBoundarySuite(true);
    if (argc == 2 && std::string(argv[1]) == "transactions") return batchTransactionSuite();
    if (argc == 2 && std::string(argv[1]) == "transfer") return batchTransferSuite(false);
    if (argc == 2 && std::string(argv[1]) == "late-copy") return batchTransferSuite(true);
    if (argc == 2 && std::string(argv[1]) == "reply") return batchRequestSuite();
    if (argc == 2 && std::string(argv[1]) == "flags") return batchFlagSuite(false);
    if (argc == 2 && std::string(argv[1]) == "flags-null") return batchFlagSuite(true);
    if (argc == 2 && std::string(argv[1]) == "read-boundary") return batchReadSuite();
    if (argc == 2 && std::string(argv[1]) == "boundary") return batchBoundarySuite();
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
        test("batch undo cannot inherit unrelated or uncertain update ranges", []{
            check(batchUpdateSuite() == 0, "batch end notification ownership");
        });
        test("an actual release before down dispatch consumes the late Backspace", []{
            check(earlyDispatchSuite() == 0, "late batch key dispatch");
        });
        test("modifier routing preserves a fresh undo and rejects a broken chord", []{
            check(batchChordSuite() == 0, "batch undo chord ownership");
        });
        test("coalesced scope updates invalidate batch undo", []{
            check(closingScopeSuite() == 0, "batch undo scope boundary");
        });
        test("undo cannot adopt notifications after an unrelated edit", []{
            check(undoPublicationSuite() == 0, "batch undo publication boundary");
        });
        test("missing Escape dispatch does not cancel or authorize a later press", []{
            check(missingEscapeDispatchSuite() == 0, "released Escape ownership");
        });
        test("ordinary release and undo keep their own cancellation boundary", []{
            check(releaseOwnershipSuite() == 0, "in-flight batch ownership");
        });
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
