// Exercise the production launcher with owned pipe-protocol children.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>

namespace fs = std::filesystem;

static bool simulateArchitecture = false;
static WORD simulatedArchitecture = PROCESSOR_ARCHITECTURE_UNKNOWN;

[[maybe_unused]] static void WINAPI fixtureNativeSystemInfo(LPSYSTEM_INFO info) {
    GetNativeSystemInfo(info);
    if (simulateArchitecture) {
        info->wProcessorArchitecture = simulatedArchitecture;
    }
}

#define GetNativeSystemInfo fixtureNativeSystemInfo
#include "../windows/voice_process.h"
#undef GetNativeSystemInfo

static int child() {
    std::wstring module(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (size == 0 || size >= module.size()) {
        return 3;
    }
    module.resize(size);
    std::error_code error;
    const auto folder = fs::path(module).parent_path();
    const bool currentIsChildFolder = fs::equivalent(fs::current_path(), folder, error);
    if (error || !currentIsChildFolder) {
        std::cout << "ERROR wrong child working directory\n";
        return 4;
    }
    std::cout << "READY\nRESULT " << (sizeof(void*) == 4 ? "x86" : "x64") << '\n';
    return 0;
}

static bool selected(const fs::path& folder, const char* expected) {
    VoiceProcess process;
    if (!process.start(folder, L"--fixture-child")) {
        return false;
    }
    const ULONGLONG until = GetTickCount64() + 5000;
    while (process.active() && GetTickCount64() < until) {
        process.poll();
        Sleep(10);
    }
    return process.state == VoiceProcess::Complete && process.text == expected && process.processId() == 0;
}

static bool missing(const fs::path& folder) {
    VoiceProcess process;
    return !process.start(folder, L"--fixture-child") && process.state == VoiceProcess::Failed &&
        process.error == "Local voice helper absent" && process.processId() == 0;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        return 2;
    }
    if (std::wstring(argv[1]) == L"--fixture-child") {
        return child();
    }
    const fs::path root(argv[1]);
    unsigned total = 0;
    unsigned failures = 0;
    const auto check = [&](bool passed, const char* name) {
        std::cout << (passed ? "PASS " : "FAIL ") << name << '\n';
        ++total;
        failures += !passed;
    };
    SYSTEM_INFO native{};
    GetNativeSystemInfo(&native);
    if (native.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) {
        check(selected(root / L"both", "x64"), "actual x64 Windows selects x64 helper");
    }

    simulateArchitecture = true;
    simulatedArchitecture = PROCESSOR_ARCHITECTURE_INTEL;
    check(VoiceProcess::inspectPack(root / L"x86-only") == VoiceProcess::Pack::Present, "native x86 preflight discovers its model without a root model");
    check(VoiceProcess::inspectPack(root / L"x64-only") == VoiceProcess::Pack::Incomplete, "native x86 preflight ignores the root x64 model");
    check(selected(root / L"both", "x86"), "native x86 selects x86 beside both helpers");
    check(selected(root / L"x86-only", "x86"), "native x86 selects optional x86 helper");
    check(missing(root / L"x64-only"), "native x86 cannot start the root x64 helper");
    check(missing(root / L"x86-directory"), "native x86 refuses a directory in place of the helper");

    simulatedArchitecture = PROCESSOR_ARCHITECTURE_AMD64;
    check(VoiceProcess::inspectPack(root / L"x64-only") == VoiceProcess::Pack::Present, "native x64 preflight discovers its existing root model");
    check(VoiceProcess::inspectPack(root / L"x86-only") == VoiceProcess::Pack::Incomplete, "native x64 preflight ignores the optional x86 model");
    check(selected(root / L"both", "x64"), "native x64 selects the existing root helper");
    check(selected(root / L"x64-only", "x64"), "native x64 works without an optional companion");
    check(missing(root / L"x86-only"), "native x64 does not substitute the optional x86 helper");
    std::cout << "TOTAL " << total - failures << " PASS " << failures << " FAIL\n";
    return failures ? 1 : 0;
}
