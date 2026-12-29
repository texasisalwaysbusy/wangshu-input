// Deny stale physical and deferred actions after the active document has
// temporarily become read-only, even if the host reports writable again.
#ifndef WANGSHU_ISOLATED_TSF_HOST
#error Use the synthetic TSF host, not a desktop keyboard
#endif
#define main unused_status_fixture
#include "tsf_edit_test.cpp"
#undef main

namespace {
struct StatusHost {
    TextService* service = new TextService;
    Context* host = new Context;
    Manager* manager = new Manager;
    StatusHost() {
        moduleHandle = GetModuleHandleW(nullptr);
        manager->supportsUI = true;
        manager->document = new DocumentManager(host);
        host->documentManager = manager->document;
        host->supportsEditSink = host->supportsStatus = true;
        if (FAILED(service->ActivateEx(manager, 471, TF_TMAE_UIELEMENTENABLEDONLY)))
            throw std::runtime_error("fixture activation");
        service->OnSetFocus(TRUE);
        if (!host->statusSink || !host->editSink) throw std::runtime_error("missing status sink");
    }
    ~StatusHost() {
        host->flush();
        service->Deactivate();
        service->Release();
        host->Release();
        manager->Release();
    }
    bool dispatch(WPARAM key) {
        BOOL eaten = FALSE;
        if (scriptedKeyDown(service, host, key, &eaten) != S_OK) throw std::runtime_error("dispatch");
        return eaten;
    }
    void inquire(WPARAM key) {
        BOOL eaten = FALSE;
        if (scriptedTestKeyDown(service, host, key, &eaten) != S_OK || !eaten)
            throw std::runtime_error("missing preflight");
    }
    void setup(const std::string& action) {
        if (action == "voice" || action == "voice-click") {
            if (!TextServiceTestAccess::stageVoice(service, host, "meeting"))
                throw std::runtime_error("stage voice");
        } else if (action != "first") {
            if (!dispatch('N') || !dispatch('I') || host->doc.value != L"beforeniafter")
                throw std::runtime_error("composition setup");
        }
    }
    bool control(const std::string& mode) {
        if (mode == "normal") return true;
        if (mode == "foreign") {
            auto* foreign = new Context;
            host->signalStatus(foreign);
            foreign->Release();
            return true;
        }
        if (mode == "failed") host->statusResult = E_FAIL;
        else if (mode == "partial") host->statusResult = S_FALSE;
        else if (mode == "loading") host->documentStatus.dwDynamicFlags = TS_SD_LOADING;
        else if (mode == "readonly") host->documentStatus.dwDynamicFlags = TS_SD_READONLY;
        else if (mode == "pulse") {
            host->documentStatus.dwDynamicFlags = TS_SD_READONLY;
            host->signalStatus();
            host->documentStatus.dwDynamicFlags = 0;
            host->signalStatus();
        } else if (mode == "reentrant") {
            host->onStatus = [this] { control("pulse"); };
        } else if (mode == "lock-pulse" || mode == "lock-loading") {
            host->beforeWriteSession = [this, mode] { control(mode == "lock-pulse" ? "pulse" : "loading"); };
        } else if (mode == "written") {
            host->doc.afterWrite = [this] { control("pulse"); };
        } else throw std::runtime_error("mode");
        return false;
    }
};
}

int main() {
    int total = 0, failures = 0;
    for (std::string action : {"first", "candidate", "click", "voice", "voice-click"}) {
        for (std::string mode : {"normal","foreign","failed","partial","loading","readonly","pulse","reentrant",
                                 "lock-pulse","lock-loading","written"}) {
            const bool click = action == "click" || action == "voice-click";
            if (click && mode.rfind("lock-", 0) == 0) continue;
            bool ok = false;
            std::cout << "STATUS action=" << action << " mode=" << mode;
            try {
                StatusHost fixture;
                fixture.setup(action);
                auto* host = fixture.host;
                const auto key = action == "voice" ? VK_RETURN : action == "first" ? 'N' : VK_SPACE;
                auto& doc = host->doc;
                const auto value = doc.value;
                const auto writes = doc.textAttempts, moves = doc.selectionAttempts;
                const auto caret = doc.cursor, tail = doc.selectionEnd;
                if (click) {
                    host->deferred = true;
                    ITfCandidateListUIElementBehavior* choices = nullptr;
                    if (!fixture.manager->element || fixture.manager->element->QueryInterface(
                            IID_ITfCandidateListUIElementBehavior,
                            reinterpret_cast<void**>(&choices)) != S_OK || !choices)
                        throw std::runtime_error("missing candidate UI");
                    const auto status = choices->Finalize();
                    choices->Release();
                    if (status != S_OK) throw std::runtime_error("queue");
                } else fixture.inquire(key);
                const bool allow = fixture.control(mode);
                bool consumed = true;
                if (click) {
                    // The synthetic host grants its write lock only during
                    // delivery, exactly as it does for the synchronous path.
                    host->writeClient = 471;
                    const auto results = host->flush();
                    host->writeClient.reset();
                    if (results.size() != 1) throw std::runtime_error("queue size");
                } else consumed = fixture.dispatch(key);
                host->onStatus = {};
                const bool afterWrite = mode == "written";
                const bool signalled = mode == "pulse" || mode == "reentrant" || mode == "lock-pulse" || afterWrite;
                const bool triggered = (!signalled || host->statusDeliveries == 2) && !host->beforeWriteSession;
                const bool stable = doc.textAttempts == writes && doc.selectionAttempts == moves &&
                    doc.value == value && doc.cursor == caret && doc.selectionEnd == tail;
                const bool applied = doc.textAttempts == writes + 1 && doc.value != value;
                ok = triggered && consumed && (afterWrite ? applied && doc.selectionAttempts == moves :
                                              allow ? applied : stable);
                std::cout << " deliveries=" << host->statusDeliveries << " write=" << doc.textAttempts-writes
                          << " move=" << doc.selectionAttempts-moves << " changed=" << (doc.value != value)
                          << " consumed=" << consumed;
                if (stable && !allow && !afterWrite) {
                    // A fresh physical action is independent of the rejected one.
                    host->deferred = false;
                    host->statusResult = S_OK;
                    host->documentStatus.dwDynamicFlags = 0;
                    const auto fresh = action == "voice-click" ? VK_RETURN : key;
                    BOOL up = FALSE;
                    fixture.service->OnKeyUp(host, fresh, 2, &up);
                    fixture.inquire(fresh);
                    const bool taken = fixture.dispatch(fresh);
                    const bool retry = taken && doc.textAttempts == writes + 1 && doc.value != value;
                    std::cout << " retry=" << retry;
                    ok = ok && retry;
                }
            } catch (const std::exception& error) { std::cout << " setup=" << error.what(); }
            ++total;
            if (!ok) ++failures;
            std::cout << " ok=" << ok << std::endl;
        }
    }
    std::cout << "Status checks " << total << " failures " << failures << std::endl;
    return failures ? 1 : 0;
}
