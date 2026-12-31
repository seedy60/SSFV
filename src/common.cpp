#include "common.h"

#include <cstdio>
#include <iterator>
#include <mutex>

namespace ssfv {

HMODULE g_self = nullptr;
std::wstring g_dir;

namespace {
std::mutex g_logLock;
FILE* g_log = nullptr;
std::wstring g_logPath;
}  // namespace

std::wstring moduleDir() {
    if (!g_dir.empty()) return g_dir;
    wchar_t path[MAX_PATH * 2]{};
    DWORD len = GetModuleFileNameW(g_self, path, static_cast<DWORD>(std::size(path)));
    if (!len) return L".";
    std::wstring full(path, len);
    const size_t slash = full.find_last_of(L"\\/");
    g_dir = slash == std::wstring::npos ? L"." : full.substr(0, slash);
    return g_dir;
}

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int need = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                   nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), need, nullptr, nullptr);
    return out;
}

std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    int need = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (need <= 0) return {};
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), need);
    return out;
}

std::wstring logPath() {
    return g_logPath;
}

void logInit(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_logLock);
    g_logPath = path;
    g_log = _wfopen(path.c_str(), L"a, ccs=UTF-8");
    if (g_log) {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        fwprintf(g_log, L"\n=== SSFV Native %04d-%02d-%02d %02d:%02d:%02d ===\n",
                 now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        fflush(g_log);
    }
}

void logLine(const std::string& text) {
    logLine(wide(text));
}

void logLine(const std::wstring& text) {
    {
        std::lock_guard<std::mutex> lock(g_logLock);
        if (g_log) {
            // Every line is timestamped: a failed screen is usually reported
            // with what happened just before it.
            SYSTEMTIME now{};
            GetLocalTime(&now);
            fwprintf(g_log, L"[%02d:%02d:%02d.%03d] %ls\n", now.wHour, now.wMinute, now.wSecond,
                     now.wMilliseconds, text.c_str());
            fflush(g_log);
            if (ferror(g_log)) clearerr(g_log);
            if (ftell(g_log) > 4 * 1024 * 1024) {
                fclose(g_log);
                g_log = _wfopen(g_logPath.c_str(), L"w, ccs=UTF-8");
            }
        }
    }
    OutputDebugStringW((L"SSFV: " + text + L"\n").c_str());
}

bool readRaw(uintptr_t address, void* out, size_t size) {
    if (!out || !size || !plausiblePointer(address)) return false;
    __try {
        memcpy(out, reinterpret_cast<const void*>(address), size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool gameHasFocus() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(foreground, &pid);
    return pid == GetCurrentProcessId();
}

namespace {
struct WindowSearch {
    HWND unreal = nullptr;
    HWND titled = nullptr;
};

BOOL CALLBACK findMainWindow(HWND window, LPARAM param) {
    auto* search = reinterpret_cast<WindowSearch*>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    // Only the visible main window counts. Hidden helper windows often share
    // the process and must not take the focus repair.
    if (pid != GetCurrentProcessId() || !IsWindowVisible(window)) return TRUE;
    wchar_t cls[64]{};
    GetClassNameW(window, cls, 63);
    if (wcscmp(cls, L"UnrealWindow") == 0) {
        search->unreal = window;
        return FALSE;
    }
    if (!search->titled) {
        wchar_t title[128]{};
        GetWindowTextW(window, title, 127);
        if (wcscmp(title, L"StreetFighterV") == 0) search->titled = window;
    }
    return TRUE;
}

// Keyboard focus is on the main window when the foreground input queue's focus
// window is the main window or one of its child windows. GetGUIThreadInfo(0)
// looks at the foreground thread, not at stale state of another game thread.
bool windowHasKeyboardFocus(HWND gameWindow) {
    if (GetForegroundWindow() != gameWindow) return false;
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (!GetGUIThreadInfo(0, &info)) return false;
    return info.hwndFocus && GetAncestor(info.hwndFocus, GA_ROOT) == gameWindow;
}
}  // namespace

HWND gameWindow() {
    WindowSearch search;
    EnumWindows(findMainWindow, reinterpret_cast<LPARAM>(&search));
    if (search.unreal) return search.unreal;
    return search.titled;
}

std::wstring windowLabel(HWND window) {
    if (!window || !IsWindow(window)) return L"none";
    wchar_t cls[128]{};
    GetClassNameW(window, cls, 127);
    wchar_t title[128]{};
    GetWindowTextW(window, title, 127);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return std::wstring(L"class ") + cls + L", title \"" + title + L"\", pid " +
           std::to_wstring(pid);
}

int repairGameFocus(HWND gameWindow) {
    if (!gameWindow || !IsWindow(gameWindow)) return 0;
    const DWORD thread = GetWindowThreadProcessId(gameWindow, nullptr);
    if (!thread) return 0;
    const HWND foreground = GetForegroundWindow();
    const bool inFront = foreground == gameWindow;
    if (inFront && windowHasKeyboardFocus(gameWindow)) return 1;
    // SetFocus and SetForegroundWindow only change another thread's input
    // state while the input queues are attached.
    const DWORD self = GetCurrentThreadId();
    const DWORD foregroundThread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    const bool attachGame = thread != self && AttachThreadInput(self, thread, TRUE) != FALSE;
    const bool attachForeground =
            foregroundThread && foregroundThread != self && foregroundThread != thread &&
            AttachThreadInput(self, foregroundThread, TRUE) != FALSE;
    if (!inFront) {
        SetForegroundWindow(gameWindow);
        BringWindowToTop(gameWindow);
        if (GetForegroundWindow() != gameWindow) {
            // Windows often refuses SetForegroundWindow from a process that is
            // not in front. The shell's switch path still brings the window
            // forward, for example while the game is logging in.
            SwitchToThisWindow(gameWindow, TRUE);
        }
    }
    SetFocus(gameWindow);
    if (attachForeground) AttachThreadInput(self, foregroundThread, FALSE);
    if (attachGame) AttachThreadInput(self, thread, FALSE);
    if (!windowHasKeyboardFocus(gameWindow)) return 0;
    return inFront ? 2 : 3;
}

void notifyForeground(HWND gameWindow) {
    if (!gameWindow || !IsWindow(gameWindow)) return;
    NotifyWinEvent(EVENT_SYSTEM_FOREGROUND, gameWindow, OBJID_WINDOW, CHILDID_SELF);
}

}  // namespace ssfv
