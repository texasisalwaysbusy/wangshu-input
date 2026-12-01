"""Run the actual registration export control flow against in-memory Windows/TSF doubles."""
import argparse
from hashlib import file_digest
import json
import os
from pathlib import Path
import subprocess

PROJECT = Path(__file__).resolve().parents[1]

DOUBLES = r'''
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <iostream>
#include <iterator>
#include <new>
#include <string>
#include <string_view>
#include <vector>

#define __declspec(...)
#define __stdcall
using HRESULT = int32_t;
using LSTATUS = int32_t;
using HKEY = int*;
using BYTE = unsigned char;
using DWORD = uint32_t;
using ULONG = unsigned long;
constexpr HRESULT S_OK = 0;
constexpr HRESULT S_FALSE = 1;
constexpr HRESULT E_FAIL = -1;
constexpr HRESULT E_ACCESSDENIED = -2;
constexpr HRESULT E_OUTOFMEMORY = -3;
constexpr HRESULT RPC_E_CHANGED_MODE = -4;
constexpr HRESULT E_INVALIDARG = -5;
constexpr int ERROR_SUCCESS = 0;
constexpr int ERROR_FILE_NOT_FOUND = 2;
constexpr int ERROR_ACCESS_DENIED = 5;
constexpr int ERROR_MORE_DATA = 234;
constexpr int ERROR_UNSUPPORTED_TYPE = 1630;
constexpr int ERROR_REVISION_MISMATCH = 1306;
constexpr int COINIT_APARTMENTTHREADED = 1;
constexpr int CLSCTX_INPROC_SERVER = 1;
constexpr int CLSID_TF_InputProcessorProfiles = 1;
constexpr int CLSID_TF_CategoryMgr = 2;
constexpr int IID_ITfInputProcessorProfiles = 1;
constexpr int IID_ITfCategoryMgr = 2;
constexpr int CLSID_Wangshu = 3;
constexpr int PROFILE_Wangshu = 4;
constexpr int GUID_TFCAT_TIP_KEYBOARD = 5;
constexpr int Chinese = 0x804;
constexpr int KEY_SET_VALUE = 1;
constexpr int REG_SZ = 1;
constexpr int RRF_RT_REG_SZ = 2;
constexpr int RRF_NOEXPAND = 0x10000000;
constexpr int TRUE = 1;
int fakeKey = 0;
HKEY HKEY_CURRENT_USER = &fakeKey;

bool SUCCEEDED(HRESULT value) { return value >= 0; }
bool FAILED(HRESULT value) { return !SUCCEEDED(value); }
HRESULT HRESULT_FROM_WIN32(LSTATUS value) { return value ? -100 - value : S_OK; }

struct TestState {
    HRESULT apartment = S_OK;
    HRESULT getProfiles = S_OK;
    HRESULT getCategories = S_OK;
    HRESULT addProfile = S_OK;
    HRESULT addCategory = S_OK;
    HRESULT removeCategory = S_OK;
    HRESULT removeProfiles = S_OK;
    LSTATUS setValue = ERROR_SUCCESS;
    LSTATUS deleteClass = ERROR_SUCCESS;
    std::wstring dll = L"E:\\candidate\\wangshu-ime-x64.dll";
    std::wstring registered = L"E:\\candidate\\wangshu-ime-x64.dll";
    LSTATUS readServer = ERROR_SUCCESS;
    bool replaceAfterManagers = false;
    bool replaceAfterCategory = false;
    bool replaceAfterProfiles = false;
    std::vector<std::string_view> trace;
    bool correctTargets = true;
} state;

std::wstring modulePath() { return state.dll; }
std::wstring guidString(int id) {
    state.correctTargets &= id == CLSID_Wangshu;
    return L"{wangshu-test-clsid}";
}
template<class T> static void drop(T*& value) {
    if (value) { value->Release(); value = nullptr; }
}
HRESULT CoInitializeEx(void*, int flags) {
    state.correctTargets &= flags == COINIT_APARTMENTTHREADED;
    state.trace.push_back("initialize");
    return state.apartment;
}
void CoUninitialize() { state.trace.push_back("uninitialize"); }

struct ITfInputProcessorProfiles {
    HRESULT Register(int service) {
        state.correctTargets &= service == CLSID_Wangshu;
        state.trace.push_back("register-service");
        return S_OK;
    }
    HRESULT AddLanguageProfile(int service, int lang, int profile, const wchar_t* title,
                               ULONG titleLength, const wchar_t* icon, ULONG iconLength, int iconIndex) {
        state.correctTargets &= service == CLSID_Wangshu && lang == Chinese && profile == PROFILE_Wangshu &&
            titleLength > 0 && titleLength == wcslen(title) && iconLength == state.dll.size() &&
            icon == state.dll && iconIndex == 0;
        state.trace.push_back("add-profile");
        return state.addProfile;
    }
    HRESULT EnableLanguageProfile(int service, int lang, int profile, int enabled) {
        state.correctTargets &= service == CLSID_Wangshu && lang == Chinese && profile == PROFILE_Wangshu &&
            enabled == TRUE;
        state.trace.push_back("enable-profile");
        return S_OK;
    }
    HRESULT Unregister(int service) {
        state.correctTargets &= service == CLSID_Wangshu;
        state.trace.push_back("unregister-profiles");
        if (state.replaceAfterProfiles) state.registered = L"E:\\previous\\wangshu-ime-x64.dll";
        return state.removeProfiles;
    }
    void Release() { state.trace.push_back("release-profiles"); }
} profiles;

struct ITfCategoryMgr {
    void check(int service, int category, int item) {
        state.correctTargets &= service == CLSID_Wangshu && category == GUID_TFCAT_TIP_KEYBOARD &&
            item == CLSID_Wangshu;
    }
    HRESULT RegisterCategory(int service, int category, int item) {
        check(service, category, item);
        state.trace.push_back("register-category");
        return state.addCategory;
    }
    HRESULT UnregisterCategory(int service, int category, int item) {
        check(service, category, item);
        state.trace.push_back("unregister-category");
        if (state.replaceAfterCategory) state.registered = L"E:\\previous\\wangshu-ime-x64.dll";
        return state.removeCategory;
    }
    void Release() { state.trace.push_back("release-categories"); }
} categories;

HRESULT CoCreateInstance(int cls, void*, int context, int iid, void** result) {
    state.correctTargets &= context == CLSCTX_INPROC_SERVER && cls == iid;
    *result = nullptr;
    if (cls == CLSID_TF_InputProcessorProfiles) {
        state.trace.push_back("open-profiles");
        if (SUCCEEDED(state.getProfiles)) *result = &profiles;
        return state.getProfiles;
    }
    if (cls == CLSID_TF_CategoryMgr) {
        state.trace.push_back("open-categories");
        if (state.replaceAfterManagers) state.registered = L"E:\\previous\\wangshu-ime-x64.dll";
        if (SUCCEEDED(state.getCategories)) *result = &categories;
        return state.getCategories;
    }
    return E_INVALIDARG;
}

constexpr auto classKey = L"Software\\Classes\\CLSID\\{wangshu-test-clsid}";
LSTATUS RegCreateKeyExW(HKEY root, const wchar_t* key, DWORD, wchar_t*, DWORD,
                      DWORD access, void*, HKEY* result, DWORD*) {
    auto subkey = std::wstring(classKey) + L"\\InprocServer32";
    state.correctTargets &= root == HKEY_CURRENT_USER && access == KEY_SET_VALUE &&
        (key == std::wstring_view(classKey) || key == subkey);
    state.trace.push_back("create-class-key");
    *result = &fakeKey;
    return ERROR_SUCCESS;
}
LSTATUS RegSetValueExW(HKEY key, const wchar_t* name, DWORD, DWORD type, const BYTE* data, DWORD bytes) {
    state.correctTargets &= key == &fakeKey && type == REG_SZ && data && bytes > sizeof(wchar_t) &&
        (!name || std::wstring_view(name) == L"ThreadingModel");
    state.trace.push_back("set-class-value");
    return state.setValue;
}
LSTATUS RegGetValueW(HKEY root, const wchar_t* key, const wchar_t* name, DWORD flags,
                       DWORD* type, void* buffer, DWORD* bytes) {
    const auto inproc = std::wstring(classKey) + L"\\InprocServer32";
    state.correctTargets &= root == HKEY_CURRENT_USER && key == inproc && !name &&
        flags == (RRF_RT_REG_SZ | RRF_NOEXPAND) && !type && buffer && bytes;
    state.trace.push_back("read-registered-path");
    if (state.readServer != ERROR_SUCCESS) return state.readServer;
    const DWORD available = *bytes;
    *bytes = static_cast<DWORD>((state.registered.size() + 1) * sizeof(wchar_t));
    if (*bytes > available) return ERROR_MORE_DATA;
    std::memcpy(buffer, state.registered.c_str(), *bytes);
    return ERROR_SUCCESS;
}
void RegCloseKey(HKEY key) { state.correctTargets &= key == &fakeKey; }
LSTATUS RegDeleteTreeW(HKEY key, const wchar_t* target) {
    state.correctTargets &= key == HKEY_CURRENT_USER && target == std::wstring_view(classKey);
    state.trace.push_back("delete-class");
    return state.deleteClass;
}
'''

CASES = r'''
bool called(std::string_view event) {
    return std::find(state.trace.begin(), state.trace.end(), event) != state.trace.end();
}
bool before(std::string_view a, std::string_view b) {
    const auto first = std::find(state.trace.begin(), state.trace.end(), a);
    const auto second = std::find(state.trace.begin(), state.trace.end(), b);
    return first != state.trace.end() && second != state.trace.end() && first < second;
}
bool untouched() {
    return !called("create-class-key") && !called("register-service") && !called("unregister-category") &&
        !called("unregister-profiles") && !called("delete-class");
}

int main() {
    int passed = 0, failed = 0;
    auto check = [&](bool success, const char* label) {
        success = success && state.correctTargets;
        std::cout << (success ? "PASS " : "FAIL ") << label << "\n";
        if (success) ++passed;
        else {
            ++failed;
            for (auto event : state.trace) std::cout << "  " << event << "\n";
        }
        state = TestState{};
    };
    state.dll.clear();
    check(DllRegisterServer() == E_FAIL && state.trace.empty(), "missing module path prevents registration");
    state.apartment = E_ACCESSDENIED;
    check(DllRegisterServer() == E_ACCESSDENIED && untouched() && !called("uninitialize"),
        "failed apartment setup leaves installation unchanged");
    state.getProfiles = E_ACCESSDENIED;
    check(DllRegisterServer() == E_ACCESSDENIED && untouched() && called("uninitialize"),
        "unavailable profile manager leaves installation unchanged");
    state.getCategories = E_FAIL;
    check(DllRegisterServer() == E_FAIL && untouched() && called("release-profiles"),
        "unavailable category manager leaves installation unchanged");
    state.setValue = ERROR_ACCESS_DENIED;
    check(DllRegisterServer() == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) && !called("register-service") &&
        before("release-categories", "uninitialize"), "class write denial stops TSF changes and releases interfaces");
    state.addProfile = E_ACCESSDENIED;
    check(DllRegisterServer() == E_ACCESSDENIED && !called("register-category") && !called("enable-profile"),
        "profile failure stops before category registration and enablement");
    state.addCategory = E_ACCESSDENIED;
    check(DllRegisterServer() == E_ACCESSDENIED && !called("enable-profile"),
        "category failure does not enable the incomplete profile");
    check(DllRegisterServer() == S_OK && before("open-categories", "create-class-key") &&
        before("set-class-value", "register-service") && before("add-profile", "register-category") &&
        before("register-category", "enable-profile") && before("release-profiles", "uninitialize"),
        "successful install publishes an enabled profile only after its prerequisites");
    state.registered = L"E:\\previous\\wangshu-ime-x64.dll";
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH) &&
        untouched() && !called("initialize"), "uninstall from a retained package leaves the registered version active");
    state.registered = L"E:\\a-much-longer-previous-version\\wangshu-ime-x64.dll";
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH) &&
        untouched() && !called("initialize"), "longer registered path is also recognized as a different owner");
    state.readServer = ERROR_FILE_NOT_FOUND;
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) &&
        untouched() && !called("initialize"), "missing registration path stops teardown");
    state.readServer = ERROR_ACCESS_DENIED;
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) &&
        untouched() && !called("initialize"), "unreadable registered path stops teardown");
    state.readServer = ERROR_UNSUPPORTED_TYPE;
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_UNSUPPORTED_TYPE) &&
        untouched() && !called("initialize"), "unsupported registration value type stops teardown");
    state.registered = state.dll + std::wstring(L"\0suffix", 7);
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH) &&
        untouched() && !called("initialize"), "embedded-NUL path is not accepted as the owner");
    state.dll.clear();
    check(DllUnregisterServer() == E_FAIL && untouched() && !called("initialize"),
        "missing executing module path stops teardown");
    state.replaceAfterManagers = true;
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH) && untouched(),
        "ownership changes while opening COM prevent all teardown");
    state.replaceAfterCategory = true;
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH) &&
        called("unregister-category") && !called("unregister-profiles") && !called("delete-class"),
        "observed ownership changes after category removal stop later teardown");
    state.replaceAfterProfiles = true;
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH) &&
        called("unregister-profiles") && !called("delete-class"),
        "observed ownership changes after profile removal preserve the new COM entry");
    state.apartment = E_ACCESSDENIED;
    check(DllUnregisterServer() == E_ACCESSDENIED && untouched() && !called("uninitialize"),
        "failed apartment setup leaves uninstallation unchanged");
    state.getProfiles = E_ACCESSDENIED;
    check(DllUnregisterServer() == E_ACCESSDENIED && untouched(),
        "unavailable profile manager leaves both registrations intact");
    state.getCategories = E_ACCESSDENIED;
    check(DllUnregisterServer() == E_ACCESSDENIED && untouched() && called("release-profiles"),
        "unavailable category manager leaves both registrations intact");
    state.removeCategory = E_ACCESSDENIED;
    check(DllUnregisterServer() == E_ACCESSDENIED && !called("unregister-profiles") && !called("delete-class"),
        "failed category cleanup preserves the profiles and server");
    state.removeProfiles = E_ACCESSDENIED;
    check(DllUnregisterServer() == E_ACCESSDENIED && called("unregister-category") && !called("delete-class"),
        "failed profile cleanup preserves the server");
    state.deleteClass = ERROR_ACCESS_DENIED;
    check(DllUnregisterServer() == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) &&
        before("unregister-profiles", "delete-class"), "class deletion failure is visible after TSF cleanup");
    state.deleteClass = ERROR_FILE_NOT_FOUND;
    check(DllUnregisterServer() == S_OK && called("delete-class"),
        "successful TSF cleanup also tolerates an absent class key");
    state.apartment = S_FALSE;
    check(DllUnregisterServer() == S_OK && before("unregister-category", "unregister-profiles") &&
        before("unregister-profiles", "delete-class") && before("release-categories", "uninitialize"),
        "uninstall balances an existing STA reference");
    state.apartment = RPC_E_CHANGED_MODE;
    check(DllRegisterServer() == S_OK && called("enable-profile") && !called("uninitialize"),
        "installation can use an existing COM apartment without releasing it");
    std::cout << "TOTAL " << passed << " PASS, " << failed << " FAIL; in-memory API doubles\n";
    return failed ? 1 : 0;
}
'''


def sha(path):
    with path.open("rb") as file:
        return file_digest(file, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--cxx", type=Path, required=True)
    parser.add_argument("--source", type=Path, default=PROJECT / "windows/text_service.cpp")
    args = parser.parse_args()
    output = args.output.resolve()
    cxx = args.cxx.resolve(strict=True)
    source = args.source.resolve(strict=True)
    if os.name != "nt" or any(path.drive.upper() != "E:" for path in (output, cxx, source)):
        parser.error("provide a Windows compiler, source and new output directory on E:")
    output.mkdir()
    home = output / "home"
    home.mkdir()
    env = os.environ | {name: str(home) for name in
                       ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP")}
    production = source.read_text(encoding="utf-8")
    suffix = production[production.index("static HRESULT registryValue("):]
    fixture = output / "registration_exports.cpp"
    fixture.write_text(DOUBLES + suffix + CASES, encoding="utf-8", newline="\n")
    executable = output / "registration_exports.exe"
    steps = {}
    for label, command in (
        ("compile", [str(cxx), "/nologo", "/std:c++17", "/EHsc", "/MT", "/utf-8",
                     "/Fe" + str(executable), str(fixture)]),
        ("exercise", [str(executable)]),
    ):
        log = output / (label + ".log")
        with log.open("xb") as file:
            run = subprocess.run(command, cwd=output, env=env, stdout=file,
                                 stderr=subprocess.STDOUT, timeout=120)
        steps[label] = {"exit": run.returncode, "log_sha256": sha(log)}
        print(log.read_text(encoding="utf-8", errors="replace"), end="")
        if run.returncode:
            break
    receipt = {"source_sha256": sha(source), "compiler_sha256": sha(cxx),
               "fixture_sha256": sha(fixture), "scope": "In-memory registration and COM doubles",
               "steps": steps, "real_registration": "NOT_RUN"}
    (output / "RESULT.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    raise SystemExit(run.returncode)


if __name__ == "__main__":
    main()
