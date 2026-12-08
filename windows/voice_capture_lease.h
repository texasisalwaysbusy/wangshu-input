#pragma once

#include <windows.h>
#include <utility>

namespace wangshu {

inline constexpr wchar_t VoiceCaptureName[] = L"Local\\Wangshu.VoiceCapture.7f952410-a323-44d4-b869-500cf8fd4224";
inline constexpr char VoiceCaptureBusyMessage[] = "Another Wangshu session is using the microphone";
inline constexpr wchar_t VoiceCaptureBusyHint[] = L"另一处望舒语音正在使用麦克风；结束后可重试";

// The named object's lifetime is the reservation. Using creation instead of
// owning a mutex also rejects a second request on a reentered COM thread.
class VoiceCaptureLease {
    HANDLE handle = nullptr;

    void close() noexcept {
        if (handle) CloseHandle(std::exchange(handle, nullptr));
    }

public:
    enum class Result { Acquired, Busy, Unavailable };

    VoiceCaptureLease() = default;
    ~VoiceCaptureLease() { close(); }
    VoiceCaptureLease(const VoiceCaptureLease&) = delete;
    VoiceCaptureLease& operator=(const VoiceCaptureLease&) = delete;
    VoiceCaptureLease(VoiceCaptureLease&& source) noexcept : handle(std::exchange(source.handle, nullptr)) {}
    VoiceCaptureLease& operator=(VoiceCaptureLease&& source) noexcept {
        if (this != &source) {
            close();
            handle = std::exchange(source.handle, nullptr);
        }
        return *this;
    }

    Result tryAcquire(const wchar_t* name = VoiceCaptureName) noexcept {
        if (handle) return Result::Busy;
        SetLastError(ERROR_SUCCESS);
        HANDLE created = CreateEventW(nullptr, TRUE, FALSE, name);
        const DWORD status = GetLastError();
        if (!created) return Result::Unavailable;
        if (status == ERROR_ALREADY_EXISTS) {
            CloseHandle(created);
            return Result::Busy;
        }
        handle = created;
        return Result::Acquired;
    }

    // Only the one-session recognition helper does this. Kernel teardown
    // releases the handle even when WinMM could not confirm a clean close.
    void holdUntilProcessExit() noexcept { handle = nullptr; }
};

}
