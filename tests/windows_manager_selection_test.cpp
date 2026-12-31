// Production ranking manager + file store, synthetic controls only.
// Pass a fresh direct child of the isolated working directory. Keep it for readback.
// --recovery <child> runs only the ranking backup confirmations and readbacks.
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace fixture {
struct Controls {
    int cursor = -1, failAt = -1;
    bool insertionFailed = false, cancelForget = false, wrongQuestion = false;
    int menus = 0, pickers = 0, previews = 0, forgets = 0;
    bool recovering = false, approveRecovery = false;
    int recoveryPrompts = 0;
    UINT recoveryFlags = 0;
    std::wstring recoveryMessage;
    std::wstring path, expectedWord;
    std::vector<std::wstring> rows;
    std::map<HWND, std::wstring> labels;
    std::map<HWND, int> choices;
    std::map<HWND, bool> disabled;
};
Controls ui;

HWND widget(HWND, int id) { return reinterpret_cast<HWND>(static_cast<INT_PTR>(id)); }
BOOL enable(HWND control, BOOL enabled) {
    ui.disabled[control] = !enabled;
    return TRUE;
}
LRESULT send(HWND control, UINT message, WPARAM option, LPARAM value) {
    if (control == widget(nullptr, 101) && message == CB_GETCURSEL) return 2;
    if (message == CB_SETCURSEL || message == BM_SETCHECK)
        return ui.choices[control] = static_cast<int>(option);
    if (message == CB_GETCURSEL || message == BM_GETCHECK) return ui.choices[control];
    if (control != widget(nullptr, 102)) return 0;
    switch (message) {
    case LB_RESETCONTENT:
        ui.rows.clear();
        ui.cursor = -1;
        return 0;
    case LB_GETCURSEL: return ui.cursor;
    case LB_SETCURSEL: return ui.cursor = static_cast<int>(option);
    case LB_GETCOUNT: return static_cast<LRESULT>(ui.rows.size());
    case LB_ADDSTRING:
        if (static_cast<int>(ui.rows.size()) == ui.failAt) {
            ui.failAt = -1;
            ui.insertionFailed = true;
            return LB_ERRSPACE;
        }
        ui.rows.emplace_back(reinterpret_cast<const wchar_t*>(value));
        return static_cast<LRESULT>(ui.rows.size() - 1);
    default: return 0;
    }
}
BOOL label(HWND control, const wchar_t* value) {
    ui.labels[control] = value;
    return TRUE;
}
int length(HWND control) { return static_cast<int>(ui.labels[control].size()); }
int get(HWND control, wchar_t* text, int capacity) {
    if (capacity <= 0) return 0;
    const auto count = ui.labels[control].copy(text, static_cast<size_t>(capacity - 1));
    text[count] = L'\0';
    return static_cast<int>(count);
}
BOOL bounds(HWND, RECT* out) {
    *out = RECT{0, 0, 800, 720};
    return TRUE;
}
UINT menu() {
    ++ui.menus;
    return 1; // first fuzzy-pinyin rule
}
BOOL openFile(OPENFILENAMEW* dialog) {
    ++ui.pickers;
    if (ui.path.empty() || ui.path.size() >= dialog->nMaxFile) return FALSE;
    ui.path.copy(dialog->lpstrFile, ui.path.size());
    dialog->lpstrFile[ui.path.size()] = L'\0';
    return TRUE;
}
int question(HWND, LPCWSTR message, LPCWSTR, UINT flags) {
    if (ui.recovering) {
        ++ui.recoveryPrompts;
        ui.recoveryMessage = message;
        ui.recoveryFlags = flags;
        const bool yesNo = (flags & MB_TYPEMASK) == MB_YESNO;
        if (!yesNo && (flags & MB_TYPEMASK) != MB_OKCANCEL) return IDCANCEL;
        // Press Enter on the actual default, or deliberately choose the first button.
        if (!ui.approveRecovery && (flags & MB_DEFMASK) == MB_DEFBUTTON2)
            return yesNo ? IDNO : IDCANCEL;
        return yesNo ? IDYES : IDOK;
    }
    if ((flags & MB_TYPEMASK) == MB_OKCANCEL) {
        ++ui.previews;
        return IDOK;
    }
    if ((flags & MB_TYPEMASK) == MB_YESNO) {
        ++ui.forgets;
        if (ui.expectedWord.empty() ||
            std::wstring(message).find(ui.expectedWord) == std::wstring::npos)
            ui.wrongQuestion = true;
        return ui.cancelForget || ui.wrongQuestion ? IDNO : IDYES;
    }
    return IDOK;
}
} // namespace fixture

#define GetDlgItem fixture::widget
#define SendMessageW fixture::send
#define EnableWindow fixture::enable
#define SetWindowTextW fixture::label
#define GetWindowTextLengthW fixture::length
#define GetWindowTextW fixture::get
#define MessageBoxW fixture::question
#define GetOpenFileNameW fixture::openFile
#define GetSaveFileNameW(...) FALSE
#define CommDlgExtendedError() 0
#define GetClientRect fixture::bounds
#define GetWindowRect fixture::bounds
#define SetScrollInfo(...) 0
#define CreatePopupMenu() reinterpret_cast<HMENU>(static_cast<INT_PTR>(1))
#define AppendMenuW(...) TRUE
#define TrackPopupMenu(...) fixture::menu()
#define DestroyMenu(...) TRUE
#define SetFocus(...) nullptr
#define ShowWindow(...) TRUE
#define MoveWindow(...) TRUE
#define CreateWindowExW(...) (static_cast<HWND>(nullptr))
#define RegisterClassExW(...) 0
#define GetForegroundWindow() (static_cast<HWND>(nullptr))
#include "personal_settings.cpp"

namespace {
namespace fs = std::filesystem;
using fixture::ui;
using Store = wangshu::WindowsPersonalStore;
using Data = wangshu::LearningData;
using Mode = wangshu::voice_format::Mode;

void require(bool valid, const char* reason) {
    if (!valid) throw std::runtime_error(reason);
}

struct Page {
    App app;
    Store writer;
    explicit Page(const fs::path& directory) : writer((directory / L"fixture.json").wstring()) {
        ui = {};
        app.store = std::make_unique<Store>(writer.path());
        ui.path = (directory / L"synthetic.tsv").wstring();
        writer.modifyLearning(writer.readLearningFresh().revision, [](Data& data) {
            const auto now = Store::learningNow();
            data.pin("jia", "Alpha", true, now);
            data.pin("yi", "Bravo", true, now);
            data.record("bing", "Charlie", now);
            data.pin("bing", "Charlie", true, now);
        });
    }

    Data reopen() const {
        const auto snapshot = Store(writer.path()).readLearningFresh();
        require(!snapshot.fromBackup, "reading backup instead of current ranking");
        return snapshot.data;
    }
    bool shows(const Data& expected) const {
        if (ui.rows.size() != expected.entries.size()) return false;
        for (size_t i = 0; i < ui.rows.size(); ++i)
            if (ui.rows[i].find(wide(expected.entries[i].text)) == std::wstring::npos) return false;
        return true;
    }
    void open() {
        app.loadSafely();
        require(!ui.disabled[app.item(List)] && shows(reopen()), "ranking list not loaded");
    }
    void select(int row) {
        ui.cursor = row;
        app.select();
        ui.expectedWord = ui.labels[app.item(Text)];
        require(!ui.expectedWord.empty() && ui.rows.at(row).find(ui.expectedWord) != std::wstring::npos,
                "selected row disagrees with visible detail");
    }
    void changeSetting(bool portable) {
        if (portable) {
            // Create the import through the real exporter, in this fixture's directory.
            Store sender(ui.path + L".sender.json");
            sender.modifyLearning(sender.readLearningFresh().revision, [](Data& data) {
                data.speechFormat = Mode::Numbers;
            });
            sender.exportPortableSettingsNew(ui.path);
            app.importPortableSettings();
        } else {
            app.changeFuzzyRules();
        }
    }
    void checkChange(bool portable, Data expected) const {
        if (portable) {
            require(ui.pickers == 1 && ui.previews == 1, "missing portable preview");
            expected.speechFormat = Mode::Numbers;
        } else {
            require(ui.menus == 1, "missing fuzzy menu");
            expected.fuzzyMask = 1;
        }
        require(reopen().serialize() == expected.serialize(), "wrong setting or unrelated change");
    }
};

void refreshedSelection(Page& page, bool portable, bool sameSize, bool forget) {
    page.open();
    page.select(0);
    require(ui.expectedWord == L"Alpha", "initial selection");
    auto current = page.writer.forgetLearning(page.writer.readLearningFresh().revision, "jia", "Alpha");
    if (sameSize) {
        page.writer.modifyLearning(current.revision, [](Data& data) {
            data.pin("ding", "Delta", true, Store::learningNow());
        });
    }
    const auto changed = page.reopen();
    require(changed.entries.size() == (sameSize ? 3u : 2u) && changed.entries.front().text == "Bravo",
            "second writer failed");
    page.changeSetting(portable);
    page.checkChange(portable, changed);
    const auto saved = page.reopen();
    const bool aligned = page.shows(saved);
    const bool retired = ui.cursor == -1 && ui.labels[page.app.item(Text)].empty();
    // If the old selection still looks actionable, try the displayed operation.
    // Never agree to forget a word other than the one the user selected.
    if (!ui.disabled[page.app.item(forget ? Delete : Save)]) {
        try {
            if (forget) page.app.remove();
            else page.app.save();
        } catch (const std::runtime_error&) { /* Empty or retired forms may reject the click. */ }
    }
    require(page.reopen().serialize() == saved.serialize(), "stale click changed a different ranking entry");
    require(!ui.wrongQuestion, "forget prompt names another word");
    require(aligned && retired, "new ranking and old displayed rows or selection mixed");
    page.select(0);
    require(ui.expectedWord == L"Bravo" && !ui.disabled[page.app.item(forget ? Delete : Save)],
            "fresh selection missing");
    if (forget) page.app.remove();
    else page.app.save();
    require(!ui.wrongQuestion && (!forget || ui.forgets == 1), "incorrect confirmation after refresh");
    auto expected = saved;
    expected.entries.erase(expected.entries.begin());
    require(page.reopen().serialize() == expected.serialize(), "fresh click after refresh failed");
}

void unchangedDraft(Page& page, bool portable) {
    page.open();
    page.app.newEntry();
    ui.labels[page.app.item(Key)] = L"ding";
    ui.labels[page.app.item(Text)] = L"Delta";
    const auto initial = page.reopen();
    page.changeSetting(portable);
    page.checkChange(portable, initial);
    require(ui.labels[page.app.item(Key)] == L"ding" && ui.labels[page.app.item(Text)] == L"Delta",
            "a setting alone erased an unsaved new pin");
    page.app.save();
    const auto saved = page.reopen();
    require(saved.entries.size() == 4 && saved.pinned("ding", "Delta"), "draft did not save");
}

void ordinary(Page& page, int row, bool forget, bool cancel) {
    page.open();
    page.select(row);
    auto expected = page.reopen();
    require(!ui.disabled[page.app.item(forget ? Delete : Save)], "fresh action disabled");
    ui.cancelForget = cancel;
    if (forget) {
        page.app.remove();
        require(ui.forgets == 1 && !ui.wrongQuestion, "incorrect confirmation");
    } else page.app.save();
    if (!cancel) {
        if (forget || !expected.entries[row].count) expected.entries.erase(expected.entries.begin() + row);
        else expected.entries[row].pinned = false;
    }
    require(page.reopen().serialize() == expected.serialize(), "wrong persisted ranking after action");
}

void failedList(Page& page, int index, bool direct) {
    if (direct) {
        page.open();
        page.select(0);
    }
    const auto before = page.reopen();
    ui.failAt = index;
    if (direct) {
        try { page.app.reload(); }
        catch (const std::exception&) { /* Inspect the state left for the caller. */ }
    } else page.app.loadSafely();
    require(ui.insertionFailed, "did not reach the injected insertion failure");
    const bool partial = !ui.rows.empty() && !page.shows(before) && !ui.disabled[page.app.item(List)];
    if (partial && static_cast<size_t>(index) < ui.rows.size()) {
        ui.cursor = index;
        page.app.select();
    }
    if (!page.shows(before) && !ui.disabled[page.app.item(Save)]) {
        try { page.app.save(); }
        catch (const std::runtime_error&) { /* A rejected edit must preserve the ranking. */ }
    }
    require(page.reopen().serialize() == before.serialize(), "partial list edited the wrong row");
    require(!partial, "incomplete list remained interactive");
    page.open();
    page.select(0);
    require(ui.expectedWord == L"Alpha", "refresh did not recover after insertion failure");
}

void recoverRanking(Page& page, bool enabled, bool approve) {
    // Generate the previous generation through the real writer. The donor's
    // latest switch is the opposite of the one the user would recover.
    auto saved = page.writer.modifyLearning(page.writer.readLearningFresh().revision, [&](Data& data) {
        data.enabled = enabled;
        data.speechFormat = Mode::Numbers;
        data.fuzzyMask = 1;
    });
    page.writer.modifyLearning(saved.revision, [&](Data& data) { data.enabled = !enabled; });
    const auto bytes = Store::readExternal(page.writer.learningPath() + L".bak");
    require(bytes == saved.data.serialize(), "unexpected donor backup");

    // Only create new files in this case's directory. The donor stays intact.
    const auto dir = fs::path(page.writer.path()).parent_path();
    const auto path = (dir / L"recovery.json").wstring();
    page.app.store = std::make_unique<Store>(path);
    const auto primary = page.app.store->learningPath();
    const auto backup = primary + L".bak";
    const std::string damaged = "unreadable synthetic ranking";
    wangshu::local_store_io::writeCreated(primary, damaged);
    wangshu::local_store_io::writeCreated(backup, bytes);
    page.app.loadSafely();
    require(Store(path).readLearningFresh().fromBackup && page.shows(saved.data) &&
            !ui.disabled[page.app.item(Recover)], "backup recovery is not available");

    ui.recovering = true;
    ui.approveRecovery = approve;
    page.app.recover();
    ui.recovering = false;
    const auto fresh = Store(path).readLearningFresh();
    const auto body = Store::readExternal(primary);
    require(Store::readExternal(backup) == bytes, "recovery changed the backup");
    int archives = 0;
    for (const auto& file : fs::directory_iterator(dir)) {
        if (file.path().extension() != L".invalid") continue;
        ++archives;
        require(Store::readExternal(file.path().wstring()) == damaged, "damaged original not preserved");
    }

    const auto type = ui.recoveryFlags & MB_TYPEMASK;
    const bool safeDefault = (type == MB_OKCANCEL || type == MB_YESNO) &&
                             (ui.recoveryFlags & MB_DEFMASK) == MB_DEFBUTTON2;
    const bool saysOn = ui.recoveryMessage.find(L"恢复后自动学习将开启") != std::wstring::npos;
    const bool saysOff = ui.recoveryMessage.find(L"恢复后自动学习将关闭") != std::wstring::npos;
    require(ui.recoveryPrompts == 1, "expected exactly one ranking recovery question");
    require(fresh.data.enabled == enabled && fresh.data.serialize() == bytes, "wrong backup state");
    if (approve) {
        require(!fresh.fromBackup && body == bytes && archives == 1, "confirmed recovery did not persist");
        require(ui.choices[page.app.item(LearnEnabled)] == (enabled ? BST_CHECKED : BST_UNCHECKED),
                "learning control differs from recovered state");
    } else {
        require(fresh.fromBackup && body == damaged && archives == 0, "default action changed the primary");
    }
    require(safeDefault, "ranking recovery must default to cancellation");
    require(saysOn == enabled && saysOff != enabled, "recovery question omits or misstates automatic learning");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    const bool recovery = argc > 1 && std::wstring(argv[1]) == L"--recovery";
    if (argc != (recovery ? 3 : 2)) return 2;
    const auto root = fs::absolute(argv[argc - 1]).lexically_normal();
    if (root.parent_path() != fs::current_path() || !fs::create_directory(root)) return 2;
    int count = 0, failures = 0;
    auto run = [&](const std::string& name, auto check) {
        ++count;
        try {
            const auto dir = root / name;
            require(fs::create_directory(dir), "fixture already exists");
            Page page(dir);
            check(page);
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& e) {
            ++failures;
            std::cout << "FAIL " << name << " " << e.what() << '\n';
        }
    };
    if (recovery) {
        for (bool enabled : {false, true}) {
            for (bool approve : {false, true}) {
                const std::string state = enabled ? "on" : "off";
                run(state + (approve ? "-confirm" : "-default"),
                    [&](Page& p) { recoverRanking(p, enabled, approve); });
            }
        }
        std::cout << "RANKING_RECOVERY cases=" << count << " failed=" << failures << '\n';
        return failures ? 1 : 0;
    }
    run("unpin-zero", [](Page& p) { ordinary(p, 0, false, false); });
    run("unpin-weighted", [](Page& p) { ordinary(p, 2, false, false); });
    run("forget-weighted", [](Page& p) { ordinary(p, 2, true, false); });
    run("forget-cancel", [](Page& p) { ordinary(p, 2, true, true); });
    for (bool portable : {false, true}) {
        const std::string kind = portable ? "portable" : "fuzzy";
        run(kind + "-draft", [&](Page& p) { unchangedDraft(p, portable); });
        for (bool sameSize : {false, true}) {
            for (bool forget : {false, true}) {
                const auto name = kind + (sameSize ? "-same-size" : "-shorter") + (forget ? "-forget" : "-unpin");
                run(name, [&](Page& p) { refreshedSelection(p, portable, sameSize, forget); });
            }
        }
    }
    for (bool direct : {false, true}) {
        for (int index : {0, 1}) {
            const std::string name = direct ? "reload-" : "open-";
            run(name + std::to_string(index), [&](Page& p) { failedList(p, index, direct); });
        }
    }
    std::cout << "RANKING_SELECTION cases=" << count << " failed=" << failures << '\n';
    return failures ? 1 : 0;
}
