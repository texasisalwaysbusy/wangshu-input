#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#include "../windows/personal_store.h"
#include "../windows/clipboard_store.h"
#include "../windows/local_store_io.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
using namespace wangshu;
static int count=0;
static void check(bool value,const char* label){if(!value)throw std::runtime_error(label);++count;std::cout<<"PASS "<<label<<std::endl;}
static std::wstring guid(){GUID id{};if(FAILED(CoCreateGuid(&id)))throw std::runtime_error("Test GUID unavailable");wchar_t out[40];StringFromGUID2(id,out,40);return out;}
static void writeOwned(const std::wstring& path,const std::string& bytes){HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Owned test write unavailable");DWORD done;bool ok=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&done,nullptr)&&done==bytes.size()&&FlushFileBuffers(file);CloseHandle(file);if(!ok)throw std::runtime_error("Owned test fixture write failed");}
static std::string utf8(const std::wstring& value){return wangshu::utf8(std::u16string(value.begin(),value.end()));}
static PersonalData one(const std::string& value){PersonalData data;data.words.push_back({"sync",value});return data;}
static int checkRecoveryFaults(const std::filesystem::path& folder) {
    using wangshu::local_store_io::Handle;
    const auto rejected = [](const auto& action) {
        try { action(); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    const auto read = WindowsPersonalStore::readExternal;
    const auto noTemporary = [](const auto& directory) {
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            if (entry.path().extension() == L".tmp") return false;
        return true;
    };
    unsigned failures = 0;
    const auto report = [&](bool passed, const char* text) {
        std::cout << (passed ? "PASS " : "FAIL ") << text << std::endl;
        failures += !passed;
    };
    for (const bool learning : {false, true}) {
        auto directory = folder / (learning ? L"ranking" : L"words");
        std::filesystem::create_directories(directory);
        WindowsPersonalStore store((directory / L"personal.json").wstring());
        const auto main = learning ? store.learningPath() : store.path();
        const auto backup = main + L".bak";
        if (learning) {
            auto initial = store.readLearningFresh();
            auto first = store.modifyLearning(initial.revision, [](LearningData& data) { data.enabled = true; });
            store.modifyLearning(first.revision, [](LearningData& data) { data.numericPredictions = true; });
        } else {
            store.merge(one("first"));
            store.merge(one("second"));
        }
        const auto before = read(main);
        const auto previous = read(backup);
        if (before == previous) throw std::runtime_error("Fixture needs distinct generations");
        const auto save = [&] {
            if (learning) {
                store.modifyLearning(store.readLearningFresh().revision, [](LearningData& data) {
                    data.cursorPredictions = false;
                });
            } else {
                store.merge(one("third"));
            }
        };
        bool stopped = false;
        {
            Handle lock(CreateFileW(main.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (lock.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Fixture lock unavailable");
            stopped = rejected(save);
        }
        const bool keptBackup = read(backup) == previous;
        report(stopped && read(main) == before,
               learning ? "ranking rejected locked main; canonical unchanged" :
                          "words rejected locked main; canonical unchanged");
        report(keptBackup && noTemporary(directory),
               learning ? "ranking preserved previous backup and discarded staged files" :
                          "words preserved previous backup and discarded staged files");
        if (keptBackup) {
            save();
            report(read(backup) == before && read(main) != before && noTemporary(directory),
                   learning ? "ranking retry rotates exact prior canonical and publishes new settings" :
                              "words retry rotates exact prior canonical and publishes new terms");
        }
    }
    auto path = (folder / L"fallback.json").wstring();
    WindowsPersonalStore fallback(path);
    auto first = fallback.merge(one("first"));
    fallback.merge(one("second"));
    const std::string broken = "corrupt canonical, retained verbatim";
    writeOwned(path, broken);
    const auto prior = read(path + L".bak");
    auto recoveryPreview = fallback.previewImport(one("external"));
    report(recoveryPreview.usesLocalBackup() && !recoveryPreview.repair() && read(path) == broken,
           "import preview discloses recovery from a valid local backup without publishing");
    const bool editStopped = rejected([&] {
        fallback.modify(first.revision, [](PersonalData& data) { data.words.push_back({"sync", "unconfirmed"}); });
    });
    report(editStopped && fallback.readFresh().fromBackup && read(path) == broken
                      && read(path + L".bak") == prior,
           "stale edit with matching backup revision cannot implicitly repair canonical");
    if (editStopped) {
        report(rejected([&] { fallback.merge(one("unconfirmed")); }) &&
                   read(path) == broken && read(path + L".bak") == prior,
               "ordinary merge requires explicit recovery while using backup");
        const auto oldReview=fallback.previewBackup(first.revision);
        const auto nextFault=broken+"!";
        writeOwned(path,nextFault);
        report(rejected([&]{fallback.restoreBackup(oldReview);})&&
                   read(path)==nextFault&&read(path+L".bak")==prior,
               "new damaged primary cannot be overwritten by an old restore confirmation");
        writeOwned(path,broken);
        const auto restored = fallback.restoreBackup(fallback.previewBackup(fallback.readFresh().revision));
        report(!restored.fromBackup && restored.data.words.size() == 1 &&
                   restored.data.words.front().text == "first" && read(path + L".bak") == prior,
               "explicit restore brings back prior terms and preserves the known-good backup");
    }
    auto lateDir = folder / L"late-backup";
    std::filesystem::create_directories(lateDir);
    WindowsPersonalStore settings((lateDir / L"personal.json").wstring());
    auto initial = settings.readLearningFresh();
    auto oneSave = settings.modifyLearning(initial.revision, [](LearningData& data) { data.enabled = true; });
    auto previousSettings = settings.modifyLearning(oneSave.revision, [](LearningData& data) { data.numericPredictions = true; });
    auto lateBackup = settings.learningPath() + L".bak";
    const auto oldBytes = read(lateBackup);
    const auto currentBytes = read(settings.learningPath());
    LearningWriteGate cancelPublication;
    cancelPublication.claim = [] { return false; };
    const auto changeSettings = [](LearningData& data) { data.cursorPredictions = false; };
    report(rejected([&] {
               settings.modifyLearning(previousSettings.revision, changeSettings, &cancelPublication);
           }) && read(settings.learningPath()) == currentBytes && read(lateBackup) == oldBytes
              && noTemporary(lateDir),
           "cancelled learning publication preserves both generations and discards staging");
    LearningWriteGate blockPromotion;
    blockPromotion.claim = [&] {
        if (!SetFileAttributesW(lateBackup.c_str(), FILE_ATTRIBUTE_READONLY))
            throw std::runtime_error("Fault injection could not mark the owned backup read-only");
        return true;
    };
    std::string message;
    try {
        settings.modifyLearning(previousSettings.revision, changeSettings, &blockPromotion);
    } catch (const std::runtime_error& failure) { message = failure.what(); }
    if (!SetFileAttributesW(lateBackup.c_str(), FILE_ATTRIBUTE_NORMAL))
        throw std::runtime_error("Could not restore attributes on the owned fixture");
    auto reopened = WindowsPersonalStore(settings.path()).readLearningFresh();
    report(message.find("backup rotation was not confirmed") != std::string::npos
               && !reopened.fromBackup && !reopened.data.cursorPredictions
               && read(lateBackup) == oldBytes && noTemporary(lateDir),
           "late backup rotation failure preserves older backup and reports committed settings");
    std::cout << "RECOVERY FAULTS " << failures << " FAIL" << std::endl;
    return failures ? 1 : 0;
}

static int checkStorageSchemas(const std::filesystem::path& parent) {
    auto folder = parent / guid();
    std::filesystem::create_directories(folder);
    auto rejected = [](const auto& action) {
        try { action(); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    const auto data = one("preserve").serialize();
    auto duplicate = data;
    duplicate.pop_back();
    duplicate += R"(,"\u0077ords":[]})";
    check(rejected([&] { WindowsPersonalStore::parseImport(duplicate); }), "escaped repeated collection");
    check(rejected([&] { PersonalData::parse(data + '\0' + data); }), "zero byte before another document");
    auto normal = one("one");
    normal.words.push_back({"sync","two"});
    check(PersonalData::parse(normal.serialize()).words.size() == 2, "separate objects can share fields");
    LearningData learning;
    learning.pin("xi'an","西安",true,1);
    auto ranking = learning.serialize();
    check(rejected([&] { LearningData::parse(ranking + '\0'); }), "zero byte in ranking");
    ranking.pop_back();
    ranking += R"(,"entries":[]})";
    check(rejected([&] { LearningData::parse(ranking); }), "duplicate ranking cannot erase segmented pins");
    auto erasePin = learning.serialize();
    erasePin.insert(erasePin.find("\"pinned\":"), R"("\u0070inned":false,)");
    check(rejected([&] { LearningData::parse(erasePin); }), "repeated nested pin");

    auto path = (folder / L"synthetic-history.json").wstring();
    auto plain = [](const std::string& bytes) { return bytes; };
    ClipboardStore history(path, {plain, plain});
    history.configure(history.read(100).revision, false, 7, 100);
    auto valid = WindowsPersonalStore::readExternal(path);
    check(!history.read(100).recording, "normal disabled history");
    valid.pop_back();
    valid += R"(,"\u0072ecording":true})";
    writeOwned(path, valid);
    int accesses = 0;
    bool refused = rejected([&] {
        history.record([&] { ++accesses; return std::optional<std::string>{"fixture"}; }, 101);
    });
    check(refused && accesses == 0 && WindowsPersonalStore::readExternal(path) == valid,
          "ambiguous capture flag stops before read and preserves bytes");
    std::cout << "SCHEMA " << count << " PASS" << std::endl;
    return 0;
}

static int checkPersonalUpgrade(const std::filesystem::path& parent) {
    const auto folder = parent / guid();
    std::filesystem::create_directories(folder);
    const auto path = (folder / L"terms.json").wstring();
    const auto backup = path + L".bak";
    const auto receipt = path + L".nfc-v1";
    const auto bytes = WindowsPersonalStore::readExternal;
    const auto legacy = one("earlier");
    const auto special = one(u8"A\U0010FFFFe\u0301");
    const auto foreign = special.serialize();
    const auto good = legacy.serialize();
    const auto rejected = [](const auto& action) {
        try { action(); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    writeOwned(path, foreign);
    writeOwned(backup, good);
    WindowsPersonalStore store(path);
    const auto loaded = store.read();
    check(loaded.legacyFallback && loaded.fromBackup && loaded.revision == good,
          "first load preserves old backup selection");
    check(rejected([&] { store.merge(one("new")); }) &&
          rejected([&] { store.modify(loaded.revision, [](PersonalData&) {}); }),
          "no silent writes before confirmation");
    const auto preview = store.previewImport(one("append"));
    check(preview.legacyFallback() && preview.usesLocalBackup() &&
          preview.addedWords() == 1 && bytes(path) == foreign && bytes(backup) == good &&
          !std::filesystem::exists(receipt), "preview without confirmation has no side effects");
    writeOwned(backup, one("changed").serialize());
    check(rejected([&] { store.confirmImport(preview); }) && bytes(path) == foreign,
          "edited local backup invalidates a pending merge");
    writeOwned(backup, good);
    const auto selected = store.previewImport(WindowsPersonalStore::parseImport(foreign));
    const auto saved = store.confirmImport(selected);
    auto current = WindowsPersonalStore(path).readFresh();
    check(!current.fromBackup && current.data.words.size() == 2 &&
          current.data.words.front().text == "earlier" &&
          current.data.words.back().text == u8"A\U0010FFFF\u00e9" &&
          saved.revision == current.revision && bytes(backup) == good,
          "confirmed selection merges both generations and normalizes only ordinary spans");
    bool kept = false;
    for (const auto& f : std::filesystem::directory_iterator(folder))
        if (f.path().extension() == L".invalid") kept |= bytes(f.path().wstring()) == foreign;
    check(kept, "original unnormalized primary is retained intact");
    const auto validReceipt = bytes(receipt);
    const auto before = bytes(path);
    const auto pending = store.previewImport(one("new"));
    writeOwned(receipt, std::string(validReceipt.size(), 'X'));
    check(rejected([&] { store.confirmImport(pending); }) && bytes(path) == before &&
          bytes(backup) == good && store.readFresh().fromBackup,
          "malformed proof never authorizes an older preview");
    writeOwned(receipt, validReceipt);
    {
        wangshu::local_store_io::Handle lock(CreateFileW(path.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        check(lock.value != INVALID_HANDLE_VALUE && rejected([&] { store.merge(one("busy")); }) &&
              bytes(path) == before && bytes(backup) == good, "interrupted publication preserves both inputs");
    }
    check(!WindowsPersonalStore(path).readFresh().fromBackup && bytes(path) == before,
          "old proof remains valid after the failed rename");
    const auto after = store.merge(one("again"));
    check(!after.fromBackup && after.data.words.size() == 3 && bytes(backup) == before,
          "retry writes the next generation once");
    size_t archives = 0;
    for (const auto& f : std::filesystem::directory_iterator(folder))
        if (f.path().filename().wstring().find(L".legacy-") != std::wstring::npos) {
            ++archives;
            check(bytes(f.path().wstring()) == good, "retained backup reads back byte for byte");
        }
    check(archives == 1, "failed publication and retry retain a single copy");
    const auto copy = (folder / L"copied.json").wstring();
    writeOwned(copy, bytes(path));
    writeOwned(copy + L".bak", good);
    writeOwned(copy + L".nfc-v1", bytes(receipt));
    check(WindowsPersonalStore(copy).readFresh().fromBackup,
          "copying even identical bytes and proof cannot switch a different file");
    const auto cold = (folder / L"cold.json").wstring();
    writeOwned(cold, good);
    WindowsPersonalStore normal(cold);
    normal.merge(one("normal"));
    check(!std::filesystem::exists(cold + L".nfc-v1") && bytes(cold + L".bak") == good,
          "ordinary files use their existing backup protocol");
    std::cout << "UPGRADE " << count << " PASS" << std::endl;
    return 0;
}

static int checkPersonalExact(const std::filesystem::path& parent) {
    const auto folder = parent / guid();
    std::filesystem::create_directories(folder);
    const auto path = (folder / L"local.json").wstring();
    const auto selected = (folder / L"full.json").wstring();
    const auto legacy = (folder / L"compat.json").wstring();
    const auto read = WindowsPersonalStore::readExternal;
    const auto rejected = [](const auto& action) {
        try { action(); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    WindowsPersonalStore store(path);
    auto earlier = one("removed");
    earlier.phrases.push_back({"old", "earlier"});
    earlier.favorites.push_back(u8"😀");
    const auto current = store.merge(earlier);
    const auto original = read(path);
    const auto incoming = one("kept");
    WindowsPersonalStore::exportLegacyNew(legacy, incoming);
    WindowsPersonalStore::exportFullNew(selected, incoming);
    check(rejected([&] { store.previewExact(read(legacy)); }),
          "V1 missing favorites cannot clear a local favorites list");
    check(rejected([&] { WindowsPersonalStore::exportFullNew(legacy, incoming); }) &&
          WindowsPersonalStore::parseImport(read(legacy)).words.size() == 1,
          "export cannot overwrite a previous backup");
    const auto specialPath = (folder / L"unsupported.json").wstring();
    check(rejected([&] { WindowsPersonalStore::exportLegacyNew(specialPath, one(u8"字\uFDD0段")); }) &&
          !std::filesystem::exists(specialPath), "legacy export refuses noncharacters without publishing");
    const auto preview = store.previewExact(read(selected));
    check(preview.addedWords() == 1 && preview.removedWords() == 1 &&
          preview.removedPhrases() == 1 && preview.removedFavorites() == 1 &&
          preview.data().favorites.empty() && read(path) == original,
          "empty V2 lists preview all removals without changing the main file");
    const auto otherPath = (folder / L"other.json").wstring();
    check(rejected([&] { WindowsPersonalStore(otherPath).confirmExact(preview); }) &&
          !std::filesystem::exists(otherPath), "exact restore cannot change destinations");
    const auto updated = store.merge(one("concurrent"));
    const auto before = read(path);
    const auto previous = read(path + L".bak");
    check(rejected([&] { store.confirmExact(preview); }) && read(path) == before &&
          read(path + L".bak") == previous, "an intervening save invalidates exact restore");
    const auto accepted = store.previewExact(read(selected));
    const auto restored = store.confirmExact(accepted);
    check(restored.revision == incoming.serialize() &&
          WindowsPersonalStore(path).readFresh().revision == incoming.serialize(),
          "exact restoration removes stale terms, phrases and favorites on reopen");
    check(rejected([&] { store.confirmExact(accepted); }), "a confirmation cannot be replayed");
    bool savedMain = false, savedBackup = false;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        const auto name = entry.path().wstring();
        if (name.find(L".before-restore.json") != std::wstring::npos)
            savedMain |= store.previewExact(read(name)).data().serialize() == updated.revision;
        if (name.find(L".before-restore.bak") != std::wstring::npos)
            savedBackup |= read(name) == previous;
    }
    check(savedMain && savedBackup && read(path + L".bak") == before,
          "explicit recovery keeps the displaced main and the older backup");
    check(current.revision == earlier.serialize() && store.previewImport(earlier).data().words.size() == 2,
          "merge still preserves existing entries after an exact restore");
    // Local V1 can represent an empty set, but only full V2 can request clearing it.
    const auto fullAgain = (folder / L"full-again.json").wstring();
    WindowsPersonalStore::exportFullNew(fullAgain, restored.data);
    check(read(path) == read(legacy) && read(fullAgain) == read(selected),
          "an empty local V1 re-exports as an explicit empty V2 backup");
    check(rejected([&] { store.modify(updated.revision, [](PersonalData& data) {
              data.setFavorite(u8"😀", true);
          }); }) && read(path) == read(legacy) && read(path + L".bak") == before,
          "an editor opened before clearing cannot put an old favorite back");
    WindowsPersonalStore reopened(path);
    const auto edited = reopened.modify(restored.revision, [](PersonalData& data) {
        data.phrases.push_back({"again", "after restore"});
    });
    const auto fresh = WindowsPersonalStore(path).readFresh();
    check(!edited.fromBackup && !fresh.fromBackup && fresh.data.favorites.empty() &&
          fresh.data.phrases.size() == 1 && fresh.data.phrases.front().text == "after restore" &&
          fresh.revision == edited.revision && read(path + L".bak") == read(legacy),
          "the next ordinary save rotates the cleared generation without reviving favorites");
    const auto merged = reopened.confirmImport(reopened.previewImport(
        WindowsPersonalStore::parseImport(read(legacy))));
    check(merged.data.favorites.empty() && merged.data.phrases.size() == 1 &&
          WindowsPersonalStore(path).readFresh().revision == edited.revision,
          "merging legacy V1 after an edit preserves the cleared set and newer phrase");
    std::cout << "EXACT " << count << " PASS" << std::endl;
    return 0;
}

static int checkPersonalGenerations(const std::filesystem::path& parent) {
    using wangshu::local_store_io::Handle;
    namespace fs = std::filesystem;
    const fs::path folder = parent / guid();
    if (!fs::create_directory(folder)) throw std::runtime_error("Synthetic folder must be new");
    const auto bytes = WindowsPersonalStore::readExternal;
    const auto rejected = [](const auto& callback) {
        try { callback(); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    const auto id = [](const std::wstring& path) {
        Handle h(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if (h.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(h.value, &info) ||
            (!info.nFileIndexHigh && !info.nFileIndexLow))
            throw std::runtime_error("File generation unavailable");
        return std::to_string(info.dwVolumeSerialNumber) + ":" +
            std::to_string(info.nFileIndexHigh) + ":" + std::to_string(info.nFileIndexLow);
    };
    const auto files = [](const fs::path& dir) {
        size_t total = 0;
        for (const auto& item : fs::directory_iterator(dir)) {
            if (!item.is_regular_file()) throw std::runtime_error("Unexpected test directory");
            ++total;
        }
        return total;
    };
    unsigned failures = 0, checked = 0;
    const auto report = [&](bool ok, const std::string& label) {
        std::cout << (ok ? "PASS " : "FAIL ") << label << std::endl;
        ++checked;
        if (!ok) ++failures;
    };
    for (const std::string op : {"import", "edit", "merge", "special"}) {
        const auto dir = folder / op;
        fs::create_directory(dir);
        const auto main = (dir / "personal.json").wstring();
        const auto bak = main + L".bak";
        const auto proof = main + L".nfc-v1";
        WindowsPersonalStore store(main);
        auto first = store.merge(one("earlier"));
        auto more = one(op == "special" ? u8"A\U0010FFFF\u00E9" : "newer");
        more.phrases.push_back({"again", "after restore"});
        more.setFavorite(u8"😀", true);
        auto live = store.merge(more);
        const auto a = id(main), b = id(bak);
        const auto n = files(dir);
        const auto receipt = op == "special" ? id(proof) : "";
        auto preview = store.previewImport(more);
        auto stale = store.previewImport(one("pending"));
        if (preview.addedWords() || preview.addedPhrases() || preview.addedFavorites() ||
                first.revision == live.revision || bytes(bak) != first.revision)
            throw std::runtime_error("Invalid generation fixture");
        auto result = op == "edit" ? store.modify(live.revision, [](PersonalData&) {}) :
            op == "merge" ? store.merge(more) : store.confirmImport(preview);
        auto reopened = WindowsPersonalStore(main).readFresh();
        report(!result.fromBackup && !reopened.fromBackup && result.revision == live.revision &&
               reopened.revision == live.revision && bytes(main) == live.revision &&
               id(main) == a, op + " same main generation");
        report(bytes(bak) == first.revision && id(bak) == b, op + " previous distinct backup");
        report(files(dir) == n && (op != "special" || id(proof) == receipt),
               op + " no extra archives or replaced proof");
        auto changed = store.confirmImport(store.previewImport(one("third")));
        report(changed.revision != live.revision && bytes(main) == changed.revision &&
               bytes(bak) == live.revision, op + " real change still rotates");
        report(rejected([&] { store.confirmImport(stale); }) && bytes(main) == changed.revision &&
               bytes(bak) == live.revision, op + " intervening change rejects preview");
    }
    const auto main = (folder / L"canonical.json").wstring();
    const auto backup = main + L".bak";
    WindowsPersonalStore store(main);
    const auto empty = store.confirmImport(store.previewImport(PersonalData{}));
    report(bytes(main) == empty.revision, "first empty import creates a primary");
    const auto current = store.merge(one("same"));
    const auto before = bytes(backup);
    auto plan = store.previewImport(one("same"));
    {
        Handle lock(CreateFileW(backup.c_str(), GENERIC_READ, FILE_SHARE_READ,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (lock.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Test backup lock unavailable");
        report(rejected([&] { store.confirmImport(plan); }), "backup reservation still required");
    }
    writeOwned(backup, one("external").serialize());
    report(rejected([&] { store.confirmImport(plan); }) && bytes(main) == current.revision &&
           bytes(backup) == one("external").serialize(), "backup change invalidates zero-add preview");
    writeOwned(backup, before);
    report(rejected([&] { store.modify(empty.revision, [](PersonalData&) {}); }),
           "empty edit still checks revision");
    const auto original = current.revision + " \n";
    writeOwned(main, original);
    const auto canonical = store.confirmImport(store.previewImport(one("same")));
    report(bytes(main) == current.revision && canonical.revision == current.revision &&
           bytes(backup) == original, "same parsed data still migrates noncanonical bytes");
    const auto full = (folder / L"full.json").wstring();
    WindowsPersonalStore::exportFullNew(full, canonical.data);
    const auto exact = store.previewExact(bytes(full));
    const auto generation = id(main);
    const auto restored = store.confirmExact(exact);
    report(restored.revision == canonical.revision && id(main) != generation &&
           rejected([&] { store.confirmExact(exact); }), "identical exact restore consumes confirmation");
    const auto special = one(u8"A\U0010FFFF\u00E9");
    const auto unverified = (folder / L"new-format.json").wstring();
    writeOwned(unverified, special.serialize());
    WindowsPersonalStore upgrade(unverified);
    auto upgraded = upgrade.confirmImport(upgrade.previewImport(special));
    report(!upgraded.fromBackup && fs::exists(unverified + L".nfc-v1") &&
           bytes(unverified) == special.serialize(), "missing special-word proof is still published");
    writeOwned(main, "{broken");
    writeOwned(backup, "{damaged");
    const auto repair = store.previewImport(PersonalData{});
    auto fixed = store.confirmImport(repair);
    report(repair.repair() && !fixed.fromBackup && bytes(main) == empty.revision,
           "damaged primary and backup still require repair");
    const auto learning = store.readLearningFresh();
    const auto enabled = store.modifyLearning(learning.revision, [](LearningData& v) { v.enabled = true; });
    const auto forgotten = store.forgetLearning(enabled.revision, "sync", "same");
    report(forgotten.revision != enabled.revision &&
           rejected([&] { store.modifyLearning(enabled.revision, [](LearningData& v) { v.enabled = false; }); }),
           "forget invalidates old writer even without an existing weight");
    std::cout << "GENERATIONS " << checked << " CHECKS " << failures << " FAIL" << std::endl;
    return failures ? 1 : 0;
}

int wmain(int argc,wchar_t** argv){try{
    if (argc == 3 && std::wstring(argv[1]) == L"--personal-generations")
        return checkPersonalGenerations(std::filesystem::path(argv[2]));
    if (argc == 3 && std::wstring(argv[1]) == L"--personal-exact")
        return checkPersonalExact(std::filesystem::path(argv[2]));
    if (argc == 3 && std::wstring(argv[1]) == L"--personal-upgrade")
        return checkPersonalUpgrade(std::filesystem::path(argv[2]));
    if (argc == 3 && std::wstring(argv[1]) == L"--storage-schemas")
        return checkStorageSchemas(std::filesystem::path(argv[2]));
    if(argc==3&&std::wstring(argv[1])==L"--recovery-faults"){
        auto output=std::filesystem::path(argv[2])/guid();
        std::filesystem::create_directories(output);
        return checkRecoveryFaults(output);
    }
    if(argc==4&&std::wstring(argv[1])==L"--append"){WindowsPersonalStore child(argv[2]);for(int i=0;i<10;i++)child.merge(one(utf8(argv[3])+std::to_string(i)));return 0;}
    if(argc<2)throw std::runtime_error("Owned test evidence directory required");
    auto folder=std::filesystem::path(argv[1])/guid();std::filesystem::create_directories(folder);auto path=(folder/L"personal-v1.json").wstring();WindowsPersonalStore store(path);
    check(store.read().data.words.empty()&&!std::filesystem::exists(path),"missing personal file yields empty overlay without creating user data");
    auto before=store.read();auto saved=store.modify(before.revision,[](PersonalData& data){data.words.push_back({"WANG'SHU","望舒"});data.phrases.push_back({"THANKS","谢谢\nThank you 👩‍🔬"});});check(saved.data.words.size()==1&&saved.data.words[0].pinyin=="wangshu","native atomic save validates and normalizes full pinyin");
    check(WindowsPersonalStore(path).read().data.phrases[0].text=="谢谢\nThank you 👩‍🔬","fresh Win32 file reader preserves multiline non-BMP phrase");
    auto nfc=PersonalData{};nfc.words={{"accent","e\xcc\x81"},{"accent","\xc3\xa9"},{"symbol","𝕏"},{"symbol","X"}};nfc.phrases={{"raw","e\xcc\x81"}};auto normalized=WindowsPersonalStore::normalizeWords(nfc);check(normalized.words.size()==3&&normalized.words[0].text=="\xc3\xa9","word NFC deduplicates canonically equivalent forms");check(normalized.words[1].text=="𝕏"&&normalized.words[2].text=="X","NFC retains mathematical compatibility distinction instead of NFKC folding");check(normalized.phrases[0].text=="e\xcc\x81","phrase bytes are not Unicode-normalized");
    auto fromTsv=WindowsPersonalStore::parseImport("\xef\xbb\xbfpinyin\ttext\r\n\r\n# synthetic comment\r\nWANG'SHU\t望舒\r\n");check(fromTsv.words.size()==1&&fromTsv.words[0].pinyin=="wangshu","UTF8 BOM/header/blank/comment/CRLF TSV accepted as two columns");
    bool invalid=false;try{WindowsPersonalStore::parseImport("nihao\t你好\t100\n");}catch(const std::exception& e){invalid=std::string(e.what()).find("row 1")!=std::string::npos;}check(invalid,"third TSV column refused with row number rather than ignored");
    invalid=false;try{WindowsPersonalStore::parseImport("pinyin\ttext\nnihao\t你好\nbad1\t错误\n");}catch(const std::exception& e){invalid=std::string(e.what()).find("row 3")!=std::string::npos;}check(invalid,"invalid pinyin reports the original physical TSV row including header");
    invalid=false;try{WindowsPersonalStore::parseImport("nihao\t你好\nbad\t\xff\n");}catch(const std::exception& e){invalid=std::string(e.what()).find("row 2")!=std::string::npos;}check(invalid,"malformed UTF8 word reports its TSV row without replacing bytes");
    invalid=false;try{WindowsPersonalStore::parseImport("nihao\t你好\nlong\t"+std::string(201,'x')+"\n");}catch(const std::exception& e){invalid=std::string(e.what()).find("row 2")!=std::string::npos;}check(invalid,"overlong TSV word reports its own row rather than a generic merge failure");
    invalid=false;try{WindowsPersonalStore::parseImport("nihao\t你好\n# invalid comment \xff\n");}catch(const std::exception& e){invalid=std::string(e.what()).find("row 2")!=std::string::npos;}check(invalid,"strict UTF8 validation includes skipped TSV comment lines");
    auto stable=WindowsPersonalStore::readExternal(path);invalid=false;try{store.merge(WindowsPersonalStore::parseImport("nihao\t你好\nbad-row\n"));}catch(...){invalid=true;}check(invalid&&WindowsPersonalStore::readExternal(path)==stable,"invalid later import row leaves entire canonical store unchanged");
    store.merge(fromTsv);check(store.read().data.words.size()==1,"same-key same-text additive import is idempotent");
    WindowsPersonalStore other(path);auto stale=store.read();other.merge(one("concurrent"));invalid=false;try{store.modify(stale.revision,[](PersonalData& data){data.words.clear();});}catch(...){invalid=true;}check(invalid&&store.read().data.words.size()==2,"stale editor revision cannot overwrite another process update");
    auto backup=path+L".bak";HANDLE locked=CreateFileW(backup.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);check(locked!=INVALID_HANDLE_VALUE,"test owns an exclusive prior-backup handle without permission changes");stable=WindowsPersonalStore::readExternal(path);invalid=false;try{auto snapshot=store.read();store.modify(snapshot.revision,[](PersonalData& data){data.words.push_back({"failure","must not publish"});});}catch(...){invalid=true;}CloseHandle(locked);check(invalid&&WindowsPersonalStore::readExternal(path)==stable&&store.read().data.words.size()==2,"backup-sharing failure preserves canonical and in-memory state");
    auto exportPath=(folder/L"backup-中国.json").wstring();WindowsPersonalStore::exportNew(exportPath,store.read().data);check(WindowsPersonalStore::parseImport(WindowsPersonalStore::readExternal(exportPath)).phrases[0].text=="谢谢\nThank you 👩‍🔬","explicit new-file export is Android-compatible JSON with Unicode path");stable=WindowsPersonalStore::readExternal(exportPath);invalid=false;try{WindowsPersonalStore::exportNew(exportPath,PersonalData{});}catch(...){invalid=true;}check(invalid&&WindowsPersonalStore::readExternal(exportPath)==stable,"export refuses an existing output without overwriting it");
    auto recoverPath=(folder/L"recover.json").wstring();WindowsPersonalStore recovery(recoverPath);recovery.merge(one("first"));recovery.merge(one("second"));writeOwned(recoverPath,"incomplete corrupt canonical");auto recovered=recovery.read();check(recovered.fromBackup&&recovered.data.words.size()==1&&recovered.data.words[0].text=="first","corrupt canonical loads previous valid backup without resetting either file");check(WindowsPersonalStore::readExternal(recoverPath)=="incomplete corrupt canonical","read-only fallback does not silently rewrite corrupt canonical");recovery.restoreBackup(recovery.previewBackup(recovered.revision));check(!recovery.read().fromBackup&&recovery.read().data.words.size()==1,"explicit backup restore commits a valid canonical");bool archived=false;for(const auto& entry:std::filesystem::directory_iterator(folder))if(entry.path().extension()==L".invalid")archived|=WindowsPersonalStore::readExternal(entry.path().wstring())=="incomplete corrupt canonical";check(archived,"recovery preserves damaged canonical in an independently named archive");
    auto brokenPath=(folder/L"broken.json").wstring();writeOwned(brokenPath,"invalid owned test JSON");writeOwned(brokenPath+L".bak","invalid owned backup JSON");WindowsPersonalStore broken(brokenPath);invalid=false;try{broken.read();}catch(...){invalid=true;}check(invalid&&WindowsPersonalStore::readExternal(brokenPath)=="invalid owned test JSON","unrecoverable invalid file is reported and never replaced with empty data");
    auto overPath=(folder/L"capacity.json").wstring();WindowsPersonalStore capacity(overPath);PersonalData capacityData;for(int i=0;i<2000;i++)capacityData.words.push_back({"capacity","word"+std::to_string(i)});capacity.merge(capacityData);auto capacityBefore=WindowsPersonalStore::readExternal(overPath);invalid=false;try{capacity.previewImport(one("extra"));}catch(...){invalid=true;}check(invalid&&WindowsPersonalStore::readExternal(overPath)==capacityBefore,"over-capacity preview refuses rather than offering destructive repair of valid data");auto duplicate=capacity.previewImport(capacityData);check(!duplicate.repair()&&duplicate.data().words.size()==2000,"capacity-sized duplicate import previews idempotent additive merge");
    auto importPath=(folder/L"import-confirm.json").wstring();
    WindowsPersonalStore importStore(importPath),otherWindow(importPath);
    importStore.merge(one("original"));
    auto importBefore=WindowsPersonalStore::readExternal(importPath);
    auto incoming=one("displayed");
    auto importPlan=importStore.previewImport(incoming);
    check(!importPlan.repair()&&importPlan.data().words.size()==2&&WindowsPersonalStore::readExternal(importPath)==importBefore,
          "merge preview computes the exact result without writing the store");
    otherWindow.merge(one("changed in other window"));
    auto expectedAfterChange=WindowsPersonalStore::readExternal(importPath);
    invalid=false;try{importStore.confirmImport(importPlan);}catch(...){invalid=true;}
    check(invalid&&WindowsPersonalStore::readExternal(importPath)==expectedAfterChange,"changed data refuses stale merge instead of recomputing");
    auto freshPlan=importStore.previewImport(incoming);
    incoming.words.front().text="not displayed";
    check(importStore.confirmImport(freshPlan).data.serialize()==freshPlan.data().serialize()&&
          WindowsPersonalStore(importPath).read().data.words.back().text=="displayed",
          "confirmation writes only the frozen result and persists across reopen");
    auto replacePath=(folder/L"became-readable.json").wstring();
    writeOwned(replacePath,"bad before repair");
    WindowsPersonalStore replaceStore(replacePath);
    auto oldRepair=replaceStore.previewImport(one("must not replace valid data"));
    writeOwned(replacePath,one("now readable").serialize());
    invalid=false;try{replaceStore.confirmImport(oldRepair);}catch(...){invalid=true;}
    check(oldRepair.repair()&&invalid&&replaceStore.readFresh().data.words.front().text=="now readable",
          "repair refuses to replace a concurrently readable store");
    auto repairPlan=broken.previewImport(one("explicit repair"));
    check(repairPlan.repair(),"unreadable store offers explicitly labeled backup repair preview");
    writeOwned(brokenPath+L".bak","changed owned backup JSON");
    invalid=false;try{broken.confirmImport(repairPlan);}catch(...){invalid=true;}
    check(invalid&&WindowsPersonalStore::readExternal(brokenPath)=="invalid owned test JSON"&&
          WindowsPersonalStore::readExternal(brokenPath+L".bak")=="changed owned backup JSON",
          "changed damaged backup invalidates repair preview without replacing either file");
    broken.confirmImport(broken.previewImport(one("explicit repair")));
    check(broken.read().data.words.size()==1&&broken.read().data.words[0].text=="explicit repair","explicit confirmed import repairs an otherwise unreadable store");
    bool brokenArchived=false;for(const auto& entry:std::filesystem::directory_iterator(folder))if(entry.path().extension()==L".invalid")brokenArchived|=WindowsPersonalStore::readExternal(entry.path().wstring())=="invalid owned test JSON";check(brokenArchived,"explicit external-backup repair retains every unreadable canonical file");
    bool invalidBackupArchived=false;for(const auto& entry:std::filesystem::directory_iterator(folder))if(entry.path().extension()==L".invalid")invalidBackupArchived|=WindowsPersonalStore::readExternal(entry.path().wstring())=="changed owned backup JSON";check(invalidBackupArchived,"explicit repair archives unreadable backup independently before later backup rotation");
    auto oversizedPath=(folder/L"oversized-damaged.json").wstring();
    std::string oversized(1024*1024+1,'x');
    writeOwned(oversizedPath,oversized);
    WindowsPersonalStore oversizedStore(oversizedPath);
    auto oversizedPlan=oversizedStore.previewImport(one("oversized recovery"));
    oversized.back()='y';
    writeOwned(oversizedPath,oversized);
    invalid=false;try{oversizedStore.confirmImport(oversizedPlan);}catch(...){invalid=true;}
    check(oversizedPlan.repair()&&invalid&&std::filesystem::file_size(oversizedPath)==oversized.size(),
          "oversized damaged file stays repairable but a same-size change invalidates the preview");
    oversizedStore.confirmImport(oversizedStore.previewImport(one("oversized recovery")));
    bool oversizedArchived=false;
    for(const auto& entry:std::filesystem::directory_iterator(folder))
        if(entry.path().extension()==L".invalid"&&std::filesystem::file_size(entry.path())==oversized.size()){
            std::ifstream evidence(entry.path(),std::ios::binary);
            evidence.seekg(-1,std::ios::end);
            oversizedArchived=evidence.get()=='y';
        }
    check(oversizedArchived&&oversizedStore.readFresh().data.words.front().text=="oversized recovery",
          "explicit repair preserves the oversized original and publishes the validated candidate");
    std::vector<wchar_t> executable(32768);DWORD length=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));if(!length||length>=executable.size())throw std::runtime_error("Test executable path unavailable");auto concurrentPath=(folder/L"two-process.json").wstring();PROCESS_INFORMATION processes[2]{};for(int i=0;i<2;i++){auto command=L"\""+std::wstring(executable.data(),length)+L"\" --append \""+concurrentPath+L"\" "+(i?L"childb":L"childa");STARTUPINFOW startup{};startup.cb=sizeof(startup);std::vector<wchar_t> mutableCommand(command.begin(),command.end());mutableCommand.push_back(0);if(!CreateProcessW(executable.data(),mutableCommand.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&processes[i]))throw std::runtime_error("Owned child test unavailable");}
    bool children=true;for(auto& process:processes){DWORD result=WaitForSingleObject(process.hProcess,30000),code=1;if(result==WAIT_OBJECT_0)GetExitCodeProcess(process.hProcess,&code);else TerminateProcess(process.hProcess,99);children&=result==WAIT_OBJECT_0&&code==0;CloseHandle(process.hThread);CloseHandle(process.hProcess);}check(children,"both owned PE writer processes finish normally within bounded wait");check(WindowsPersonalStore(concurrentPath).read().data.words.size()==20,"cross-process named lock prevents lost additive updates");
    if(argc>=3){auto android=WindowsPersonalStore::parseImport(WindowsPersonalStore::readExternal(argv[2]));check(android.words.size()>=2&&android.phrases.size()==1&&android.phrases[0].text=="First line\n数学 α + 👩‍🔬","actual Android AtomicFile synthetic fixture is consumed intact by Windows wrapper");}
    std::cout<<"TOTAL "<<count<<" PASS; Win32 files/normalization/processes with synthetic data, GUI NOT_RUN"<<std::endl;return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<std::endl;return 1;}}
