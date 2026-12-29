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
}

int main() {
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
