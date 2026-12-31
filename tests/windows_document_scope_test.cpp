// Production TSF routes under a context with a public caret and a restricted span.
// Use only the isolated host. No UI, real microphone, or system clipboard.
#ifndef WANGSHU_ISOLATED_TSF_HOST
#error This test requires the isolated text store.
#endif
#define main unused_basic_tsf
#include "tsf_edit_test.cpp"
#undef main

namespace {
struct ScopeFixture {
    TextService* service = new TextService;
    Manager* manager = new Manager;
    Context* host = new Context;

    ScopeFixture() {
        moduleHandle = GetModuleHandleW(nullptr);
        manager->document = new DocumentManager(host);
        host->documentManager = manager->document;
        if (service->ActivateEx(manager, 917, 0) != S_OK) throw std::runtime_error("activation");
    }
    ~ScopeFixture() {
        host->scopeForRange = {};
        host->doc.onRangeRead = {};
        host->beforeWriteSession = {};
        host->flush();
        service->Deactivate();
        service->Release();
        host->Release();
        manager->Release();
    }
    bool key(WPARAM code, bool chord = false) {
        ScriptedKeyboardState keys(chord, chord);
        BOOL seen = FALSE, consumed = FALSE;
        if (service->OnTestKeyDown(host, code, 1, &seen) != S_OK || !seen) return false;
        return service->OnKeyDown(host, code, 1, &consumed) == S_OK && consumed;
    }
};

bool exercise(std::string action, std::string region, std::string policy) {
    using Access = TextServiceTestAccess;
    ScopeFixture f;
    auto* service = f.service;
    auto* host = f.host;
    auto& doc = host->doc;
    const bool erase = action == "backspace" || action == "backspace-write";
    const bool send = action == "commit";
    const bool undo = action == "undo";
    const bool writes = erase || send || undo;
    if (erase) {
        doc.value = L"before\u0301after";
        doc.cursor = 7;
    }
    if (region == "next-chunk") doc.value.append(2112, L'x');
    const auto original = doc.value;
    if (send || undo) {
        if (!Access::stageVoice(service, host, "say")) throw std::runtime_error("voice setup");
        if (undo && (!f.key(VK_RETURN) || !Access::canUndoSpeech(service)))
            throw std::runtime_error("voice undo setup");
    }

    const auto text = doc.value;
    const LONG caret = doc.cursor;
    const auto attempts = doc.textAttempts, moves = doc.selectionAttempts;
    const bool blocked = policy != "ordinary";
    const bool duringWrite = action == "backspace-write";
    bool active = !duringWrite && region != "next-chunk";
    int queries = 0, reads = 0, unexpected = 0;
    const LONG target = region == "head" ? 1 : region == "neighbor" ? caret - 1 :
        region == "tail" ? caret + 2 : static_cast<LONG>(text.size()) - 1;
    auto overlaps = [&](LONG start, LONG end) { return start <= target && target < end; };
    if (duringWrite) host->beforeWriteSession = [&] { active = true; };
    host->scopeForRange = [&](LONG start, LONG end, InputScope& scope) -> HRESULT {
        if (!active || !overlaps(start, end)) return S_OK;
        ++queries;
        if (policy == "mixed") return S_FALSE;
        if (policy == "failure") return E_FAIL;
        if (policy == "denied") return E_ACCESSDENIED;
        if (policy == "private") scope = IS_PRIVATE;
        if (policy == "pin") scope = IS_NUMERIC_PIN;
        if (policy == "password") scope = IS_PASSWORD;
        return S_OK;
    };
    doc.onRangeRead = [&](LONG start, LONG end) {
        ++reads;
        if (blocked && active && overlaps(start, end)) ++unexpected;
        // The first 2048 units were allowed. Refuse the *next* transfer.
        if (region == "next-chunk" && end - start > 2048) active = true;
    };

    bool accepted = false;
    if (action == "prediction") accepted = Access::capturePrediction(service, host);
    else if (action == "capital") accepted = Access::captureCapital(service, host);
    else if (action == "clipboard") accepted = Access::verifyClipboardPosition(service, host);
    else if (action == "voice") accepted = Access::beginVoice(service, host);
    else if (action == "editor") accepted = f.key('E', true) && Access::editorOpen(service);
    else if (writes) {
        if (send) f.key(VK_RETURN);
        if (undo) f.key('Z', true);
        if (erase) f.key(VK_BACK);
        accepted = doc.textAttempts != attempts;
    } else throw std::runtime_error("unknown route");

    const bool unchanged = doc.value == text && doc.cursor == caret &&
        doc.textAttempts == attempts && doc.selectionAttempts == moves;
    const auto wanted = erase ? text.substr(0, 5) + text.substr(7) :
        send ? text.substr(0, caret) + L"say" + text.substr(caret) : original;
    const LONG finalCaret = erase ? 5 : send ? caret + 3 : 6;
    const bool expected = writes ? doc.value == wanted && doc.cursor == finalCaret &&
        doc.textAttempts == attempts + 1 : unchanged;
    const bool ok = blocked ? active && queries && !unexpected && !accepted && unchanged :
        accepted && reads && expected;
    std::cout << "route=" << action << " region=" << region << " policy=" << policy
              << " reads=" << reads << " restricted=" << unexpected << " queries=" << queries
              << " accepted=" << accepted << " writes=" << doc.textAttempts - attempts
              << " unchanged=" << unchanged << " ok=" << ok << '\n';
    return ok;
}

// A selected draft has not written any composition. It may retain an original
// only if every portion of the read, including the next chunk, is permitted.
bool selectedDraft(const std::string& stage, const std::string& policy) {
    ScopeFixture f;
    auto& doc = f.host->doc;
    doc.value.assign(2110, L'x');
    doc.cursor = 2;
    doc.selectionEnd = 2107;
    const auto original = doc.value;
    bool active = false;
    const bool allow = policy == "ordinary" || policy == "missing" || policy == "legacy";
    int chunks = 0, denied = 0, queries = 0, reads = 0;
    auto guard = [&] {
        if (policy == "missing") f.host->appPropertyResult = S_FALSE;
        if (policy == "legacy") f.host->appPropertyResult = E_NOTIMPL;
        f.host->scopeForRange = [&](LONG start, LONG end, InputScope& scope) -> HRESULT {
            if (!active || start > 2050 || end <= 2050) return S_OK;
            ++queries;
            if (policy == "mixed") return S_FALSE;
            if (policy == "failure") return E_FAIL;
            if (policy == "denied") return E_ACCESSDENIED;
            if (policy == "private") scope = IS_PRIVATE;
            if (policy == "password") scope = IS_PASSWORD;
            if (policy == "pin") scope = IS_NUMERIC_PIN;
            return S_OK;
        };
        doc.onRangeRead = [&](LONG start, LONG end) {
            if (start == 2050 && end == 2107) ++chunks;
            if (active && !allow && start <= 2050 && end > 2050) ++denied;
            if (start == 2 && end == 2107 && ++reads == (stage == "second" ? 2 : 1)) active = true;
        };
    };
    if (stage == "begin") guard();
    const bool typed = f.key('N');
    const bool intact = doc.value == original && doc.cursor == 2 && doc.selectionEnd == 2107 &&
                        doc.textAttempts == 0 && doc.selectionAttempts == 0;
    if (stage != "begin") guard();
    const bool commit = f.key(VK_RETURN);
    const bool unchanged = doc.value == original && doc.cursor == 2 && doc.selectionEnd == 2107 &&
                           doc.textAttempts == 0 && doc.selectionAttempts == 0;
    const bool inserted = doc.value == L"xxnxxx" && doc.cursor == 3 && doc.textWrites == 1;
    const bool ok = typed && intact && active && denied == 0 &&
                    (allow ? commit && inserted && chunks > 0 : unchanged && queries > 0);
    std::cout << "PICK stage=" << stage << " scope=" << policy << " typed=" << typed
              << " intact=" << intact << " commit=" << commit << " active=" << active
              << " queries=" << queries << " chunks=" << chunks << " denied=" << denied
              << " attempts=" << doc.textAttempts << " inserted=" << inserted << " ok=" << ok << '\n';
    return ok;
}

// Own preedit is still allowed in explicitly private fields, but an existing
// property giving a mixed or incomplete answer cannot vouch for that range.
bool composing(const std::string& policy) {
    ScopeFixture f;
    auto& doc = f.host->doc;
    if (policy == "missing") f.host->appPropertyResult = S_FALSE;
    if (policy == "legacy") f.host->appPropertyResult = E_NOTIMPL;
    if (policy == "private") f.host->scope = IS_PRIVATE;
    if (!f.key('N') || doc.value != L"beforenafter") throw std::runtime_error("first key");
    const auto attempts = doc.textAttempts;
    const auto moves = doc.selectionAttempts;
    const bool allow = policy == "ordinary" || policy == "private" || policy == "missing" || policy == "legacy";
    int reads = 0, queries = 0;
    f.host->scopeForRange = [&](LONG start, LONG end, InputScope& value) -> HRESULT {
        if (start != 6 || end != 7) return S_OK;
        ++queries;
        if (policy == "mixed") return S_FALSE;
        if (policy == "failure") return E_FAIL;
        if (policy == "denied") return E_ACCESSDENIED;
        if (policy == "password") value = IS_PASSWORD;
        if (policy == "pin") value = IS_NUMERIC_PIN;
        return S_OK;
    };
    doc.onRangeRead = [&](LONG start, LONG end) {
        if (start <= 6 && end >= 7) ++reads;
    };
    const bool typed = f.key('I');
    const bool continued = doc.value == L"beforeniafter" && doc.cursor == 8;
    const bool protectedText = doc.value == L"beforenafter" && doc.cursor == 7 &&
            doc.textAttempts == attempts && doc.selectionAttempts == moves && queries && !reads;
    const bool ok = typed && (allow ? continued : protectedText);
    std::cout << "PREEDIT scope=" << policy << " key=" << typed << " queries=" << queries
              << " reads=" << reads << " attempts=" << doc.textAttempts - attempts
              << " continued=" << continued << " ok=" << ok << '\n';
    return ok;
}

bool bindReply(std::string route, int slot, std::string reply) {
    ScopeFixture f;
    auto& doc = f.host->doc;
    int count = 0;
    bool hit = false;
    f.host->sessionReply = [&](DWORD flags, HRESULT* answer) -> HRESULT {
        if ((flags & TF_ES_READWRITE) == TF_ES_READ && ++count == slot) {
            hit = true;
            if (reply == "outer") return S_FALSE;
            if (reply == "failure") return E_FAIL;
            if (reply == "inner") *answer = S_FALSE;
        }
        return S_OK;
    };
    if (reply == "partial") doc.afterTransfer = [](DWORD, WCHAR*, ULONG, ULONG*) {
        return S_FALSE;
    };
    using Access = TextServiceTestAccess;
    const bool accepted = route == "voice" ? Access::beginVoice(f.service, f.host) :
        Access::capturePrediction(f.service, f.host);
    f.host->sessionReply = {};
    doc.afterTransfer = {};
    const bool allow = reply == "ordinary" || reply == "partial";
    const bool ok = hit && accepted == allow && doc.textAttempts == 0 && doc.selectionAttempts == 0;
    std::cout << "BIND route=" << route << " request=" << slot << " reply=" << reply
              << " count=" << count << " hit=" << hit << " accepted=" << accepted
              << " writes=" << doc.textAttempts << " ok=" << ok << '\n';
    return ok;
}

// Reject plausible range outputs that the host did not confirm. The fault
// occurs once in a real route. A second attempt must not adopt the first one.
bool rangeAcknowledgement(const std::string& route, const std::string& operation, bool partial) {
    using Access = TextServiceTestAccess;
    ScopeFixture f;
    auto& doc = f.host->doc;
    const bool writing = route == "backspace" || route == "commit" || route == "undo";
    if (route == "backspace") {
        doc.value = L"before\u0301after";
        doc.cursor = 7;
    }
    if (route == "commit" || route == "undo") {
        if (!Access::stageVoice(f.service, f.host, "say")) throw std::runtime_error("speech");
        if (route == "undo" && (!f.key(VK_RETURN) || !Access::canUndoSpeech(f.service)))
            throw std::runtime_error("undo");
    }
    const auto text = doc.value;
    const LONG caret = doc.cursor;
    const int attempts = doc.textAttempts, moves = doc.selectionAttempts;
    bool active = !writing, hit = false;
    if (writing) f.host->beforeWriteSession = [&] { active = true; };
    auto reply = [&](const char* method) -> HRESULT {
        if (!active || hit || operation != method || doc.textAttempts != attempts) return S_OK;
        hit = true;
        return partial ? S_FALSE : S_OK;
    };
    doc.rangeReply = reply;
    doc.afterTransfer = [&](DWORD flags, WCHAR*, ULONG, ULONG*) -> HRESULT {
        if (!(flags & TF_TF_MOVESTART)) return S_OK;
        // A nonstandard success code must not be treated as a short transfer.
        return reply("MoveStatus") == S_OK ? S_OK : static_cast<HRESULT>(2);
    };
    bool accepted = false;
    if (route == "voice") accepted = Access::beginVoice(f.service, f.host);
    else if (route == "prediction") accepted = Access::capturePrediction(f.service, f.host);
    else if (route == "clipboard") accepted = Access::verifyClipboardPosition(f.service, f.host);
    else if (writing) {
        if (route == "backspace") f.key(VK_BACK);
        if (route == "commit") f.key(VK_RETURN);
        if (route == "undo") f.key('Z', true);
        accepted = doc.textAttempts != attempts;
    } else throw std::runtime_error("unrecognized route");
    doc.afterTransfer = {};
    doc.rangeReply = {};
    const bool untouched = doc.value == text && doc.cursor == caret &&
        doc.textAttempts == attempts && doc.selectionAttempts == moves;
    const auto wanted = route == "commit" ? L"beforesayafter" :
                        route == "backspace" ? L"beforafter" : L"beforeafter";
    const bool wrote = doc.value == wanted && doc.textAttempts == attempts + 1 &&
        doc.cursor == (route == "commit" ? 9 : route == "backspace" ? 5 : 6);
    const bool ok = hit && (partial ? !accepted && untouched : accepted && (writing ? wrote : untouched));
    std::cout << "RANGE route=" << route << " operation=" << operation << " partial=" << partial
              << " hit=" << hit << " accepted=" << accepted << " writes=" << doc.textAttempts - attempts
              << " moves=" << doc.selectionAttempts - moves << " ok=" << ok << '\n';
    return ok;
}

int rangeChecks() {
    int count = 0, failed = 0;
    for (const char* route : {"voice", "prediction", "clipboard", "backspace", "commit", "undo"}) {
        for (const char* operation : {"CompareStart", "CompareEnd", "Clone", "ShiftStart",
                                      "ShiftEndToRange", "GetStart", "GetEnd", "MoveStatus"}) {
            for (bool partial : {false, true}) {
                ++count;
                if (!rangeAcknowledgement(route, operation, partial)) ++failed;
            }
        }
    }
    std::cout << "RANGE_ACK cases=" << count << " failed=" << failed << " objects=" << objectCount << '\n';
    return count != 96 || failed || objectCount ? 1 : 0;
}

// A first pinyin key and a continuation have distinct failure modes. A
// selected draft must not convert a refused read into a replacement later.
bool draftReply(const std::string& stage, const std::string& operation, bool partial) {
    ScopeFixture f;
    auto* host = f.host;
    auto& doc = host->doc;
    if (stage == "second" && (!f.key('N') || doc.value != L"beforenafter"))
        throw std::runtime_error("preedit setup");
    if (stage == "selected") doc.selectionEnd = 10;
    const auto text = doc.value;
    const auto start = doc.cursor, end = doc.selectionEnd;
    const int attempts = doc.textAttempts, moves = doc.selectionAttempts;
    bool hit = false, active = false;
    host->beforeWriteSession = [&] { active = true; };
    auto reply = [&](const char* method) -> HRESULT {
        if (active && !hit && operation == method) {
            hit = true;
            if (partial) return S_FALSE;
        }
        return S_OK;
    };
    doc.rangeReply = reply;
    doc.afterTransfer = [&](DWORD flags, WCHAR*, ULONG, ULONG*) -> HRESULT {
        return (flags & TF_TF_MOVESTART) ? S_OK : reply("ReadComposition");
    };
    const bool multi = operation == "Additional" || operation == "Interim";
    if (multi) {
        hit = true;
        host->extraRange = partial && operation == "Additional";
        host->selectionStyle.fInterimChar = partial && operation == "Interim";
    }
    const bool key = f.key(stage == "second" ? 'I' : 'N');
    if (stage == "selected") f.key(VK_RETURN);
    doc.afterTransfer = {};
    doc.rangeReply = {};
    const auto wanted = stage == "selected" ? L"beforenr" :
                        stage == "second" ? L"beforeniafter" : L"beforenafter";
    const bool unchanged = doc.value == text && doc.cursor == start && doc.selectionEnd == end &&
                           doc.textAttempts == attempts && doc.selectionAttempts == moves;
    const bool positive = key && doc.value == wanted && doc.textAttempts == attempts + 1 &&
                          doc.cursor == (stage == "second" ? 8 : 7);
    const bool ok = hit && (partial ? unchanged : positive);
    std::cout << "DRAFT_ACK stage=" << stage << " operation=" << operation << " partial=" << partial
              << " hit=" << hit << " key=" << key << " unchanged=" << unchanged
              << " writes=" << doc.textAttempts - attempts << " ok=" << ok << '\n';
    return ok;
}

int draftReplies() {
    int count = 0, failed = 0;
    auto check = [&](const char* stage, const char* operation) {
        for (bool partial : {false, true}) {
            ++count;
            if (!draftReply(stage, operation, partial)) ++failed;
        }
    };
    for (const char* stage : {"first", "second", "selected"})
        for (const char* operation : {"GetSelection", "CompareStart", "Additional", "Interim"})
            check(stage, operation);
    check("first", "QueryInsertion");
    check("second", "ReadComposition");
    check("second", "CompareEnd");
    check("selected", "Clone");
    check("selected", "CompareEnd");
    std::cout << "DRAFT_REPLIES cases=" << count << " failed=" << failed << " objects=" << objectCount << '\n';
    return count != 34 || failed || objectCount ? 1 : 0;
}

// Exercise a proposed insertion which disagrees with the field at entry.
// A direct punctuation commit and a first pinyin key share the same host,
// but only a pre-existing selection may open a local replacement draft.
bool insertionTarget(const std::string& route, const std::string& selection, const std::string& change) {
    using Access = TextServiceTestAccess;
    ScopeFixture f;
    auto* host = f.host;
    auto& doc = host->doc;
    if (selection == "forward") doc.selectionEnd = 10;
    if (selection == "backward") { doc.cursor = 10; doc.selectionEnd = 6; }
    const bool draft = route == "pinyin";
    const auto original = doc.value;
    const bool okInput = change == "valid" || (draft && change == "collapse");
    bool entered = false, injected = false;
    auto switchTop = [&] {
        auto* other = new Context;
        static_cast<DocumentManager*>(f.manager->document)->setTop(other);
        other->Release();
        injected = true;
    };
    host->beforeWriteSession = [&] {
        entered = true;
        if (change == "additional") host->extraRange = true;
        if (change == "interim") host->selectionStyle.fInterimChar = TRUE;
        if (change == "partial") host->partialEnumeration = true;
        if (change == "refuse") host->refuseEnumeration = true;
        if (change == "empty") host->emptyEnumeration = true;
        if (change == "collapse") host->queryCollapsed = true;
        if (change == "redirect") host->proposedInsertionCaret = 0;
        if (change == "composeFocus") host->beforeCompositionReturn = switchTop;
        host->beforeInsertionQuery = [&] {
            if (change == "focus") switchTop();
            if (change == "noFocus") {
                host->documentManager = nullptr;
                f.manager->document->Release();
                f.manager->document = nullptr;
                injected = true;
            }
            if (change == "moved") { doc.cursor = 0; doc.selectionEnd = -1; injected = true; }
            if (change == "expanded") { doc.selectionEnd = doc.cursor == 6 ? 8 : 7; injected = true; }
            if (change == "second") { host->extraRange = true; injected = true; }
        };
        host->scopeForRange = [&](LONG, LONG, InputScope&) -> HRESULT {
            if (change == "scopeMove" && !injected) {
                doc.cursor = 1;
                doc.selectionEnd = -1;
                injected = true;
            }
            return S_OK;
        };
    };
    doc.rangeReply = [&](const char* operation) -> HRESULT {
        if (entered && change == operation && !injected) {
            injected = true;
            return S_FALSE;
        }
        return S_OK;
    };
    bool accepted = route == "direct" ? Access::commitNow(f.service, host, "，") :
                    f.key(draft ? 'N' : VK_OEM_COMMA);
    const bool staged = !Access::pendingText(f.service).empty();
    if (draft && staged) {
        // A nonempty selection can be staged despite a host that collapses
        // QUERYONLY, but explicit confirmation must wait for a matching range.
        if (change == "collapse") {
            if (!f.key(VK_RETURN) || doc.textAttempts || doc.selectionAttempts ||
                    doc.value != original || Access::pendingText(f.service) != "n") return false;
            host->queryCollapsed = false;
        }
        f.key(VK_RETURN);
    }
    host->beforeInsertionQuery = {};
    host->scopeForRange = {};
    doc.rangeReply = {};
    const auto expected = std::wstring(L"before") + (draft ? L"n" : L"，") +
            (selection == "caret" ? L"after" : L"r");
    const bool needsHook = change == "moved" || change == "expanded" || change == "second" ||
            change == "scopeMove" || change == "CompareStart" || change == "CompareEnd" ||
            change == "QueryInsertion" || change == "focus" ||
            change == "noFocus" || change == "composeFocus";
    const bool valid = accepted && doc.value == expected && doc.cursor == 7 &&
            doc.textAttempts == (draft && selection == "caret" ? 2 : 1);
    // A claimed key must not fall through to the application. A failed
    // direct API call, in contrast, must not claim a successful insertion.
    const bool refused = (route == "direct" ? !accepted : accepted) && !staged &&
            doc.value == original && doc.textAttempts == 0 && doc.selectionAttempts == 0;
    const bool ok = entered && (!needsHook || injected) && (okInput ? valid : refused);
    std::cout << "INSERT route=" << route << " selection=" << selection << " change=" << change
              << " entered=" << entered << " injected=" << injected << " accepted=" << accepted
              << " staged=" << staged << " writes=" << doc.textAttempts
              << " positions=" << doc.selectionAttempts << " ok=" << ok << '\n';
    return ok;
}

int insertionTargets() {
    int count = 0, failed = 0;
    for (const char* route : {"direct", "comma", "pinyin"}) {
        for (std::string selection : {"caret", "forward", "backward"}) {
            const bool initialDraft = std::string(route) == "pinyin" && selection != "caret";
            for (std::string change : {"valid", "additional", "interim", "partial", "empty",
                                       "refuse", "collapse", "redirect", "moved", "expanded",
                                       "second", "scopeMove", "QueryInsertion", "CompareStart", "CompareEnd",
                                       "focus", "noFocus", "composeFocus"}) {
                if (change == "composeFocus" && std::string(route) != "pinyin") continue;
                if (initialDraft && change != "valid" && change != "collapse") continue;
                if (change == "collapse" && selection == "caret") continue;
                ++count;
                if (!insertionTarget(route, selection, change)) ++failed;
            }
        }
    }
    std::cout << "INSERT_TARGETS cases=" << count << " failed=" << failed << " objects=" << objectCount << '\n';
    return count != 121 || failed || objectCount ? 1 : 0;
}

// An application can move its selection inside a successful SetText.
// Do not dispatch another edit or move this selection back to our endpoint.
bool placementAfterWrite(const std::string& route, const std::string& change) {
    using Access = TextServiceTestAccess;
    ScopeFixture f;
    auto* host = f.host;
    auto& doc = host->doc;
    const bool comma = route == "comma" || route == "replace";
    const bool selected = route == "selected" || route == "replace";
    if (selected) doc.selectionEnd = 10;
    if ((route == "second" || route == "finish" || route == "selected") && !f.key('N'))
        throw std::runtime_error("placement setup");
    const auto attempts = doc.textAttempts;
    const auto moves = doc.selectionAttempts;
    const bool normal = change == "prior" || change == "end";
    const LONG end = route == "second" ? 8 : 7;
    auto start = doc.cursor, stop = doc.selectionEnd;
    bool applied = false;
    doc.afterWrite = [&] {
        applied = true;
        if (change == "end") { doc.cursor = end; doc.selectionEnd = -1; }
        if (change == "move") { doc.cursor = 1; doc.selectionEnd = -1; }
        if (change == "range") { doc.cursor = 0; doc.selectionEnd = 2; }
        if (change == "additional") host->extraRange = true;
        if (change == "interim") host->selectionStyle.fInterimChar = TRUE;
        if (change == "partial") host->partialEnumeration = true;
        if (change == "password") host->scope = IS_PASSWORD;
        if (change == "focus") {
            auto* other = new Context;
            static_cast<DocumentManager*>(f.manager->document)->setTop(other);
            other->Release();
        }
        start = doc.cursor;
        stop = doc.selectionEnd;
    };
    const bool consumed = f.key(comma ? VK_OEM_COMMA :
            (route == "first" ? 'N' : route == "second" ? 'I' : VK_RETURN));
    const auto expected = std::wstring(L"before") + (comma ? L"，" : route == "second" ? L"ni" : L"n") +
            (selected ? L"r" : L"after");
    const bool kept = doc.selectionAttempts == moves && start == doc.cursor && stop == doc.selectionEnd;
    const bool placed = doc.cursor == end && doc.selectionEnd < 0 && doc.selectionAttempts - moves <= 1;
    const bool safe = applied && consumed && doc.value == expected && doc.textAttempts == attempts + 1 &&
                      (normal ? placed : kept);
    std::cout << "PLACEMENT route=" << route << " change=" << change << " applied=" << applied
              << " consumed=" << consumed << " writes=" << doc.textAttempts - attempts
              << " positions=" << doc.selectionAttempts - moves << " kept=" << kept
              << " pending=" << Access::pendingText(f.service).size() << " ok=" << safe << '\n';
    return safe;
}

int placementChecks() {
    int count = 0, failed = 0;
    for (const char* route : {"comma", "replace", "first", "second", "finish", "selected"}) {
        for (const char* change : {"prior", "end", "move", "range", "additional", "interim",
                                   "partial", "password", "focus"}) {
            ++count;
            if (!placementAfterWrite(route, change)) ++failed;
        }
    }
    std::cout << "PLACEMENT cases=" << count << " failed=" << failed << " objects=" << objectCount << '\n';
    return count != 54 || failed || objectCount ? 1 : 0;
}

int preeditChecks() {
    int count = 0, failed = 0;
    for (std::string policy : {"ordinary", "private", "missing", "legacy",
                               "password", "pin", "mixed", "failure", "denied"}) {
        for (std::string stage : {"begin", "first", "second"}) {
            ++count;
            if (!selectedDraft(stage, policy)) ++failed;
        }
        ++count;
        if (!composing(policy)) ++failed;
    }
    for (std::string route : {"voice", "prediction"}) {
        for (int slot : {1, 2}) {
            for (std::string reply : {"ordinary", "outer", "failure", "inner", "partial"}) {
                ++count;
                if (!bindReply(route, slot, reply)) ++failed;
            }
        }
    }
    std::cout << "DRAFT cases=" << count << " failed=" << failed << " objects=" << objectCount << '\n';
    return count != 56 || failed || objectCount ? 1 : 0;
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "placement") return placementChecks();
    if (argc == 2 && std::string(argv[1]) == "insertion-targets") return insertionTargets();
    if (argc == 2 && std::string(argv[1]) == "range-replies") return rangeChecks();
    if (argc == 2 && std::string(argv[1]) == "draft-replies") return draftReplies();
    if (argc == 2 && std::string(argv[1]) == "preedit") return preeditChecks();
    if (argc != 1) return 2;
    int count = 0, failed = 0;
    for (std::string action : {"voice", "prediction", "capital", "clipboard", "editor",
                               "backspace", "backspace-write", "commit", "undo"}) {
        for (std::string region : {"head", "neighbor", "tail", "next-chunk"}) {
            if (action == "backspace-write" && region == "next-chunk") continue;
            for (const char* policy : {"ordinary", "password", "pin", "private", "mixed", "failure", "denied"}) {
                ++count;
                if (!exercise(action, region, policy)) ++failed;
            }
        }
    }
    std::cout << "SCOPE cases=" << count << " failed=" << failed << '\n';
    return failed ? 1 : 0;
}
