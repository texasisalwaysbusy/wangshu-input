#pragma once
// Test-only host adapter. Use real message delivery and COM range calls in
// the fixture, without opening a desktop UI or inheriting user input state.
#ifndef WANGSHU_ISOLATED_TSF_HOST
#error This header belongs only to the isolated TSF test executables
#endif
#include <windowsx.h>
#include <msctf.h>
#include <inputscope.h>
#include <sapi.h>
#include <cstring>

namespace tsf_fixture {
inline thread_local HWND shown = nullptr;

inline HWND messageWindow(DWORD, LPCWSTR type, LPCWSTR name, DWORD, int, int, int, int,
                          HWND, HMENU menu, HINSTANCE instance, LPVOID argument) {
    return ::CreateWindowExW(0, type, name, 0, 0, 0, 0, 0, HWND_MESSAGE, menu, instance, argument);
}
inline BOOL display(HWND window, int state) {
    const bool previous = shown == window;
    if (state != SW_HIDE) shown = window;
    else if (previous) shown = nullptr;
    return previous;
}
inline BOOL place(HWND window, HWND, int, int, int, int, UINT flags) {
    if (flags & SWP_SHOWWINDOW) display(window, SW_SHOWNOACTIVATE);
    if (flags & SWP_HIDEWINDOW) display(window, SW_HIDE);
    return TRUE;
}
inline BOOL destroy(HWND window) {
    if (window == shown) shown = nullptr;
    return ::DestroyWindow(window);
}
inline HANDLE noClipboard(UINT) { return nullptr; }
}

// Compile these adaptations only into the three synthetic hosts. The DLL
// and the voice helper are separate production translation units.
#define CreateWindowExW tsf_fixture::messageWindow
#define DestroyWindow tsf_fixture::destroy
#define SetWindowPos tsf_fixture::place
#define ShowWindow tsf_fixture::display
#define IsWindowVisible(window) ((window) && tsf_fixture::shown == (window))
#define GetForegroundWindow() (static_cast<HWND>(nullptr))
#define GetGUIThreadInfo(...) (FALSE)
#define GetCursorPos(...) (FALSE)
#define TrackPopupMenu(...) (FALSE)
#define GetAsyncKeyState(...) (0)
#define RegisterClipboardFormatW(...) (static_cast<UINT>(0))
#define GetClipboardOwner() (static_cast<HWND>(nullptr))
#define OpenClipboard(...) (FALSE)
#define CloseClipboard(...) (FALSE)
#define GetClipboardData tsf_fixture::noClipboard
#define GetClipboardSequenceNumber() (static_cast<DWORD>(0))
#define IsClipboardFormatAvailable(...) (FALSE)
#define AddClipboardFormatListener(...) (FALSE)
#define RemoveClipboardFormatListener(...) (FALSE)
#define CreateProcessW(...) (FALSE)
#define CoCreateInstance(...) (E_ACCESSDENIED)
#define RegCreateKeyExW(...) (ERROR_ACCESS_DENIED)
#define RegSetValueExW(...) (ERROR_ACCESS_DENIED)
#define RegDeleteTreeW(...) (ERROR_ACCESS_DENIED)
