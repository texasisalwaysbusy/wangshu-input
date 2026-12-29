// Separate synthetic executable. Never compile this into the text service.
#ifndef WANGSHU_ISOLATED_TSF_HOST
#error This test requires the isolated TSF host, synthetic clipboard and scripted keys
#endif

#include <filesystem>
#include <string>
#define main unused_basic_tsf
#include "tsf_edit_test.cpp"
#undef main
#include "tsf_edit_record.h"

namespace {
namespace fs = std::filesystem;

// The launcher supplies a new empty directory for each complete run. Do not
// fall back to any existing profile or let a test split its stores across roots.
fs::path isolatedDirectory() {
    const auto cwd = fs::current_path();
    const auto drive = cwd.root_name().native();
    if ((drive != L"E:" && drive != L"e:") || cwd == cwd.root_path())
        throw std::runtime_error("expected an isolated E: subdirectory");
    for (auto path = cwd; path != path.root_path(); path = path.parent_path()) {
        const auto attrs = GetFileAttributesW(path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
            (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("unexpected work directory");
    }
    for (auto key : {L"TEMP", L"TMP", L"TMPDIR", L"USERPROFILE", L"HOME",
                     L"APPDATA", L"LOCALAPPDATA", L"XDG_CACHE_HOME"}) {
        wchar_t value[32768];
        const DWORD n = GetEnvironmentVariableW(key, value, 32768);
        if (!n || n >= 32768 || fs::path(value) != cwd)
            throw std::runtime_error("test profiles and scratch must match cwd");
    }
    return cwd;
}

struct BatchHost {
    TextService* service = new TextService;
    Manager* manager = new Manager;
    Context* context = new Context;

    BatchHost() {
        moduleHandle = GetModuleHandleW(nullptr);
        manager->document = new DocumentManager(context);
        context->documentManager = manager->document;
        context->supportsEditSink = context->supportsStatus = true;
        if (FAILED(service->ActivateEx(manager, 917, 0)))
            throw std::runtime_error("synthetic activation failed");
        service->OnSetFocus(TRUE);
        if (!context->editSink || !context->statusSink)
            throw std::runtime_error("missing synthetic notification sink");
    }
    ~BatchHost() {
        context->doc.afterRangeStart = {};
        context->doc.onRangeRead = {};
        context->flush();
        service->Deactivate();
        service->Release();
        context->Release();
        manager->Release();
    }
    bool down(WPARAM key, LPARAM message = 1) {
        BOOL claimed = FALSE, taken = FALSE;
        return service->OnTestKeyDown(context, key, message, &claimed) == S_OK && claimed &&
               service->OnKeyDown(context, key, message, &taken) == S_OK && taken;
    }
    bool inquireUp(WPARAM key) {
        BOOL claimed = FALSE;
        if (service->OnTestKeyUp(context, key, 2, &claimed) != S_OK)
            throw std::runtime_error("key-up inquiry failed");
        return claimed != FALSE;
    }
    bool release() {
        BOOL taken = FALSE;
        return inquireUp(VK_BACK) && service->OnKeyUp(context, VK_BACK, 2, &taken) == S_OK && taken;
    }
    void notify(bool selection, bool text, bool scope) {
        auto* record = new SelectionEditRecord(selection, text ? &context->doc : nullptr,
                                                scope ? &context->doc : nullptr);
        const auto result = context->editSink->OnEndEdit(context, 99, record);
        record->Release();
        if (result != S_OK) throw std::runtime_error("edit notification failed");
    }
};

// Calibrate on the actual build, separately for key-up, a second confirmation
// after two overlapping presses, and session undo. Interrupt only after the
// last CompareStart answer has been populated and before the first SetText.
bool exercise(const std::string& action, const std::string& event, int& boundary) {
    BYTE changedKeys[256]{};
    ScriptedKeyboardState chord(true, true);
    BatchHost host;
    auto& context = *host.context;
    auto& doc = context.doc;
    const bool confirm = action == "confirm", undo = action == "undo";
    const bool control = event == "control", ordinary = control || event == "same";
    if (!host.down(VK_BACK) ||
        (confirm && (!host.inquireUp(VK_BACK) || !host.down(VK_BACK) || !host.release())) ||
        (undo && !host.release()) ||
        (undo ? !TextServiceTestAccess::batchUndoOffered(host.service)
              : !TextServiceTestAccess::batchPreview(host.service)) ||
        doc.textAttempts != int(undo) || doc.value != (undo ? L"after" : L"beforeafter"))
        throw std::runtime_error("batch setup failed");

    const int before = doc.textAttempts, moves = doc.selectionAttempts;
    const int status = context.statusDeliveries;
    int seen = 0, lateReads = 0, records = 0;
    bool fired = false;
    auto expected = doc.value;
    LONG position = doc.cursor;
    const LONG end = doc.selectionEnd;
    doc.onRangeRead = [&](LONG, LONG) {
        if (fired && !ordinary && doc.textAttempts == before) ++lateReads;
    };
    doc.afterRangeStart = [&] {
        if (fired || doc.textAttempts != before) return;
        ++seen;
        if (control || seen != boundary) return;
        fired = true;
        if (event == "text" || event == "silent-text") {
            expected.front() = L'X';
            doc.value = expected;
            if (event == "text") { host.notify(false, true, false); ++records; }
        } else if (event == "selection") {
            doc.cursor = position = undo ? 1 : 5;
            host.notify(true, false, false);
            ++records;
        } else if (event == "private" || event == "silent-private") {
            context.scope = IS_PRIVATE;
            if (event == "private") { host.notify(false, false, true); ++records; }
        } else if (event == "readonly" || event == "loading" || event == "silent-readonly") {
            const DWORD prior = context.documentStatus.dwDynamicFlags;
            context.documentStatus.dwDynamicFlags |= event == "loading" ? TS_SD_LOADING : TS_SD_READONLY;
            if (event != "silent-readonly") {
                context.signalStatus();
                context.documentStatus.dwDynamicFlags = prior;
                context.signalStatus();
            }
        } else {
            // Replace only the test's thread-local snapshot. Do not access
            // or change the user's key state, even during nested calls.
            if (event == "same" || event == "ctrl" || event == "alt" || event == "shift-up")
                changedKeys[VK_CONTROL] = 0x80;
            if (event == "same" || event == "shift" || event == "alt")
                changedKeys[VK_SHIFT] = 0x80;
            if (event == "alt") changedKeys[VK_MENU] = 0x80;
            tsf_fixture::scriptedKeys = changedKeys;
            if (event == "shift-up") host.inquireUp(VK_SHIFT);
        }
    };
    const bool consumed = undo ? host.down('Z') : confirm ? host.down(VK_RETURN, 3) : host.release();
    doc.afterRangeStart = {};
    doc.onRangeRead = {};
    if (control) boundary = seen;
    const int writes = doc.textAttempts - before, placements = doc.selectionAttempts - moves;
    const bool correct = ordinary
        ? writes == 1 && placements == 1 && doc.value == (undo ? L"beforeafter" : L"after") &&
          doc.cursor == (undo ? 6 : 0) &&
          (undo ? TextServiceTestAccess::batchUndoConfirmed(host.service)
                : TextServiceTestAccess::batchUndoOffered(host.service))
        : writes == 0 && placements == 0 && doc.value == expected &&
          doc.cursor == position && doc.selectionEnd == end && !lateReads &&
          !TextServiceTestAccess::batchUndoOffered(host.service);
    const int alerts = context.statusDeliveries - status;
    const bool ok = consumed && boundary > 0 && (control || fired) && correct &&
        alerts == ((event == "readonly" || event == "loading") ? 2 : 0) &&
        records == int(event == "selection" || event == "text" || event == "private");
    std::cout << "BATCH_KEYS action=" << action << " event=" << event
              << " trigger=" << boundary << " fired=" << fired << " notices=" << records
              << " alerts=" << alerts << " reads=" << lateReads << " writes=" << writes
              << " placements=" << placements << " consumed=" << consumed << " ok=" << ok << '\n';
    return ok;
}
} // namespace

int main(int argc, char** argv) {
    try {
        const bool silent = argc == 2 && std::string(argv[1]) == "--silent";
        if (argc != 1 && !silent) throw std::runtime_error("expected optional --silent");
        const auto cwd = isolatedDirectory();
        if (!fs::is_empty(cwd)) throw std::runtime_error("expected a fresh empty directory");
        int total = 0, failed = 0;
        for (const std::string action : {"release", "confirm", "undo"}) {
            int boundary = 0;
            auto run = [&](const char* event) {
                if (isolatedDirectory() != cwd) throw std::runtime_error("cwd changed");
                ++total;
                failed += !exercise(action, event, boundary);
            };
            run("control");
            if (silent) {
                for (auto event : {"silent-text", "silent-readonly", "silent-private"}) run(event);
            } else {
                for (auto event : {"same", "neutral", "ctrl", "shift", "alt", "shift-up",
                                   "text", "selection", "private", "readonly", "loading"}) run(event);
            }
        }
        if (isolatedDirectory() != cwd) throw std::runtime_error("cwd changed");
        std::cout << "BATCH_KEYS_RESULT silent=" << silent << " total=" << total
                  << " failures=" << failed << '\n';
        return failed ? 1 : 0;
    } catch (const std::exception& failure) {
        std::cerr << "BATCH_KEYS_ERROR " << failure.what() << '\n';
        return 2;
    }
}
