// Run in the synthetic working directory created by PortableSettingsExchange.
// One architecture applies --merge, the other verifies --reopen in a new process.
#include "../windows/personal_store.h"
#include <filesystem>
#include <windows.h>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using wangshu::LearningData;
using wangshu::PortableSettings;
using wangshu::WindowsPersonalStore;

void require(bool ok) {
    if (!ok) throw std::runtime_error("Unexpected portable settings");
}

std::string readExport(const fs::path& path) {
    require(fs::is_regular_file(fs::symlink_status(path)) && fs::canonical(path) == path &&
            fs::hard_link_count(path) == 1 && fs::file_size(path) <= 1024);
    return WindowsPersonalStore::readExternal(path.wstring());
}

void verify(const LearningData& value, int n, bool phrase) {
    require(static_cast<int>(value.speechFormat) == n / 8);
    require(value.builtinPredictions == bool(n & 1) && value.cursorPredictions == bool(n & 2));
    require(value.numericPredictions == bool(n & 4));
    require(value.enabled && value.phraseAssociations == phrase && value.fuzzyMask == 3);
    require(value.entries.size() == 1 && value.pinned("ceshi", "测试"));
}

void applyVector(LearningData& data, int mask) {
    data.speechFormat = static_cast<decltype(data.speechFormat)>(mask / 8);
    data.builtinPredictions = (mask & 1) != 0;
    data.cursorPredictions = (mask & 2) != 0;
    data.numericPredictions = (mask & 4) != 0;
}

void exercise(const fs::path& folder, bool merge, int n) {
    auto suffix = "-" + std::to_string(n) + ".tsv";
    auto path = [&](const char* key) { return folder / (key + suffix); };
    auto phone = readExport(path("phone"));
    auto incoming = PortableSettings::parse(phone);
    require(!incoming.windowsPhraseAssociations && incoming.numericPredictions.has_value());
    const int changed = ((n / 8 + 1) % 3) * 8 + 7 - n % 8;
    const bool phrase = n % 3 == 1;
    auto room = folder / ("store-" + std::to_string(n));
    if (merge) require(fs::create_directory(room));
    require(fs::is_directory(fs::symlink_status(room)) && fs::canonical(room) == room);
    for (const auto& item : fs::directory_iterator(room))
        require(fs::is_regular_file(item.symlink_status()) && fs::hard_link_count(item.path()) == 1);
    WindowsPersonalStore store((room / L"synthetic.json").wstring());
    auto before = store.readLearningFresh();
    require(!before.fromBackup);
    if (merge) {
        auto local = store.modifyLearning(before.revision, [&](LearningData& data) {
            applyVector(data, changed);
            data.enabled = true;
            data.fuzzyMask = 3;
            data.phraseAssociations = phrase;
            require(data.pin("ceshi", "测试", true, WindowsPersonalStore::learningNow()));
        });
        verify(local.data, changed, phrase);
        auto applied = store.modifyLearning(local.revision, [&](LearningData& data) { incoming.apply(data); });
        verify(applied.data, n, phrase);
        auto latest = store.modifyLearning(applied.revision, [&](LearningData& data) {
            applyVector(data, changed);
        });
        verify(latest.data, changed, phrase);
        // A preview taken before the second change must no longer be applicable.
        bool refused = false;
        try {
            store.modifyLearning(applied.revision, [&](LearningData& data) { incoming.apply(data); });
        } catch (const wangshu::LearningDiscarded&) { refused = true; }
        require(refused && store.readLearningFresh().revision == latest.revision);
        store.exportPortableSettingsNew(path("desk").wstring());
        auto legacy = PortableSettings::from(latest.data);
        legacy.numericPredictions.reset();
        const auto bytes = legacy.serialize();
        HANDLE file = CreateFileW(path("legacy").c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        require(file != INVALID_HANDLE_VALUE);
        DWORD written = 0;
        const BOOL saved = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()),
                                     &written, nullptr);
        require(CloseHandle(file) && saved && written == bytes.size());
    } else {
        verify(before.data, changed, phrase);
        auto returned = PortableSettings::parse(readExport(path("back")));
        require(!returned.windowsPhraseAssociations && returned.numericPredictions.has_value());
        auto local = before.data;
        applyVector(local, n);
        returned.apply(local);
        verify(local, changed, phrase);
    }
    auto current = store.readLearningFresh();
    require(!current.fromBackup);
    verify(current.data, changed, phrase);
    auto desk = readExport(path("desk"));
    require(desk == PortableSettings::from(current.data).serialize());
    auto legacy = PortableSettings::parse(readExport(path("legacy")));
    auto target = current.data;
    applyVector(target, n);
    require(!legacy.numericPredictions);
    legacy.apply(target);
    verify(target, changed ^ 4, phrase);
    for (const std::string& invalid : {desk + "keyboard\tvoiceOutputMode\ti\t1\n",
             desk + "clipboard\tenabled\tb\ttrue\n", desk + "\n", desk.substr(0, 23)}) {
        bool rejected = false;
        try { PortableSettings::parse(invalid); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected);
    }
    require(store.readLearningFresh().revision == current.revision);
}
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string mode = argv[1];
    const bool merge = mode == "--merge";
    if (!merge && mode != "--reopen") return 2;
    try {
        const auto base = fs::current_path() / "exchange";
        require(fs::is_directory(fs::symlink_status(base)) && fs::canonical(base) == base);
        for (int n = 0; n < 24; ++n) {
            exercise(base, merge, n);
            std::cout << "PASS desktop " << mode << " " << n << std::endl;
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
