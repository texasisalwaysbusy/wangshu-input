// Only production TSF key and host-candidate routes against synthetic text stores.
#ifndef WANGSHU_ISOLATED_TSF_HOST
#error This test requires the isolated TSF host
#endif
#define main unused_basic_tsf
#include "tsf_edit_test.cpp"
#undef main
#include <tuple>

namespace {
void requireMixed(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

bool freshRoom() {
    namespace fs = std::filesystem;
    const auto room = fs::canonical(fs::current_path());
    if (room == room.root_path() || !fs::is_empty(room)) return false;
    for (const auto* name : {L"LOCALAPPDATA", L"APPDATA", L"HOME", L"USERPROFILE",
                             L"TEMP", L"TMP", L"TMPDIR"}) {
        wchar_t value[32768]{};
        auto n = GetEnvironmentVariableW(name, value, 32768);
        if (!n || n >= 32768 || fs::canonical(value) != room) return false;
    }
    return true;
}

auto snapshotOf(const Document& d) {
    return std::make_tuple(d.value, d.cursor, d.selectionEnd, d.textAttempts,
                           d.textWrites, d.selectionAttempts);
}

struct MixedHost {
    TextService* service = new TextService;
    Manager* manager = new Manager;
    Context* first = new Context;
    Context* second = new Context;
    Context* field = first;
    DocumentManager* document = new DocumentManager(first);

    void start() {
        moduleHandle = GetModuleHandleW(nullptr);
        manager->supportsUI = true;
        manager->document = document;
        for (auto* c : {first, second}) {
            c->documentManager = document;
            c->supportsEditSink = c->supportsStatus = true;
        }
        requireMixed(service->ActivateEx(manager, 917, TF_TMAE_UIELEMENTENABLEDONLY) == S_OK &&
                     service->OnSetFocus(TRUE) == S_OK, "activate isolated UI-element host");
    }
    ~MixedHost() {
        first->flush();
        second->flush();
        service->Deactivate();
        service->Release();
        manager->Release();
        first->Release();
        second->Release();
    }
    void inquiry(WPARAM key) {
        BOOL claimed = FALSE;
        requireMixed(service->OnTestKeyDown(field, key, 1, &claimed) == S_OK && claimed, "inquiry");
    }
    void down(WPARAM key) {
        BOOL consumed = FALSE;
        requireMixed(service->OnKeyDown(field, key, 1, &consumed) == S_OK && consumed, "dispatch");
    }
    void press(WPARAM key, bool shift = false) {
        ScriptedKeyboardState keys(shift);
        inquiry(key);
        down(key);
    }
    void type(const std::string& text) {
        auto expected = field->doc.value;
        const auto at = field->doc.cursor;
        std::wstring shown;
        for (char ch : text) {
            if (ch != '`') shown += ch;
            const auto key = ch == '`' ? VK_OEM_3 : ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
            press(key, ch >= 'A' && ch <= 'Z');
        }
        expected.insert(at, shown);
        requireMixed(TextServiceTestAccess::pendingText(service) == text && field->doc.value == expected &&
                     field->doc.cursor == at + static_cast<LONG>(shown.size()), "literal and spelling buffer");
    }
    auto menu() {
        ITfCandidateListUIElementBehavior* raw = nullptr;
        requireMixed(manager->element && manager->element->QueryInterface(
            IID_ITfCandidateListUIElementBehavior, reinterpret_cast<void**>(&raw)) == S_OK && raw,
            "TSF candidate list");
        auto ui = retain(raw);
        drop(raw);
        BOOL shown = TRUE;
        requireMixed(ui->IsShown(&shown) == S_OK && !shown &&
                     !TextServiceTestAccess::ownCandidateUI(service), "host-owned candidates");
        return ui;
    }
    void confirm(WPARAM key, const std::wstring& preedit, const std::wstring& word) {
        auto& d = field->doc;
        requireMixed(d.cursor >= static_cast<LONG>(preedit.size()) && d.selectionEnd < 0,
                     "preedit caret");
        const auto begin = d.cursor - preedit.size();
        auto expected = d.value;
        requireMixed(expected.substr(begin, preedit.size()) == preedit, "visible preedit");
        expected.replace(begin, preedit.size(), word);
        const auto attempts = d.textAttempts, writes = d.textWrites;
        press(key);
        requireMixed(d.value == expected && d.cursor == static_cast<LONG>(begin + word.size()) &&
                     d.selectionEnd < 0 && d.textAttempts == attempts + 1 && d.textWrites == writes + 1 &&
                     TextServiceTestAccess::pendingText(service).empty(), "one exact candidate commit");
    }
};

void mixedKeys() {
    MixedHost host;
    host.start();
    const std::wstring choices = L"见先县现线显仙弦献";
    for (UINT n = 0; n < choices.size(); ++n) {
        host.type("`USB`xian");
        auto ui = host.menu();
        UINT count = 0;
        requireMixed(ui->GetCount(&count) == S_OK && count == choices.size(), "nine rows");
        BSTR text = nullptr;
        requireMixed(ui->GetString(n, &text) == S_OK && text, "read row");
        const std::wstring actual(text, SysStringLen(text));
        SysFreeString(text);
        const auto wanted = std::wstring(L"USB") + choices[n];
        requireMixed(actual == wanted, "candidate rank");
        host.confirm('1' + n, L"USBxian", wanted);
    }

    // An open literal takes a digit as text even with a nine-row menu.
    host.type("ban`Q5");
    host.confirm(VK_RETURN, L"banQ5", L"banQ5");
    host.type("`A`ni`B`ni`C`ni`D`ni`E`");
    const auto empty = snapshotOf(host.first->doc);
    requireMixed(!host.manager->element, "over eight segments have no menu");
    host.press('5');
    requireMixed(snapshotOf(host.first->doc) == empty &&
                 TextServiceTestAccess::pendingText(host.service) == "`A`ni`B`ni`C`ni`D`ni`E`",
                 "unavailable digit cannot commit text");
    host.press(VK_ESCAPE);

    host.type("`USB`xian");
    auto old = host.menu();
    ScriptedKeyboardState keys;
    host.inquiry('5');
    const auto left = snapshotOf(host.first->doc);
    requireMixed(host.service->OnSetFocus(FALSE) == S_OK, "lose first field");
    host.document->setTop(host.second);
    host.field = host.second;
    requireMixed(host.service->OnSetFocus(TRUE) == S_OK, "focus second field");
    host.type("`OS`ban");
    const auto right = snapshotOf(host.second->doc);
    requireMixed(old->Finalize() == E_UNEXPECTED, "retired menu");
    host.down('5');
    requireMixed(snapshotOf(host.first->doc) == left && snapshotOf(host.second->doc) == right &&
                 TextServiceTestAccess::pendingText(host.service) == "`OS`ban",
                 "old number key cannot confirm another field");
    host.confirm('5', L"OSban", L"OS版");
    requireMixed(snapshotOf(host.first->doc) == left, "second field commit stays local");
}
}

int main() {
    try {
        requireMixed(freshRoom(), "expected a fresh isolated profile");
        mixedKeys();
        requireMixed(objectCount == 0, "release isolated TSF objects");
        std::cout << "PASS mixed: ranks=9 literal=1 unavailable=1 stale-key=1 retired-menu=1 fresh=1\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL mixed: " << error.what() << '\n';
        return 1;
    }
}
