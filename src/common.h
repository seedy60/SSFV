// Shared basics: windows, logging, UTF-8 and guarded reads.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <string>

namespace ssfv {

extern HMODULE g_self;
extern std::wstring g_dir;

std::wstring moduleDir();

std::string utf8(const std::wstring& wide);
std::wstring wide(const std::string& text);

void logInit(const std::wstring& path);
void logLine(const std::string& text);
void logLine(const std::wstring& text);
std::wstring logPath();

// A read that cannot take the game down. Every address in this mod came from
// reading the game's own pointers, so a stale one is expected on every screen
// change; a bad read must fail quietly.
bool readRaw(uintptr_t address, void* out, size_t size);

template <typename T>
bool readValue(uintptr_t address, T& out) {
    return readRaw(address, &out, sizeof(T));
}

inline bool plausiblePointer(uintptr_t value) {
    return value >= 0x10000 && value < 0x7FFFFFFFFFFFULL;
}

// The foreground window belongs to this process. Used to keep hotkeys from
// stealing Ctrl+Shift combinations from other programs.
bool gameHasFocus();

// The visible main window of this process (class UnrealWindow, or the window
// titled StreetFighterV). Other windows of the game process, such as hidden
// helper windows, are never returned.
HWND gameWindow();

// Class name, title and process ID of a window, for the log.
std::wstring windowLabel(HWND window);

// Makes sure the main game window is the foreground window and has keyboard
// focus. After Alt+Tab a helper window of the game process can be in front
// instead. Returns 1 if the window was already in front and focused, 2 if
// keyboard focus was moved to it, 3 if it was brought to the front, and 0 if
// it still is not in front and focused.
int repairGameFocus(HWND gameWindow);

// Sends a fresh foreground event for the game window, so a screen reader that
// missed the switch reads the new window.
void notifyForeground(HWND gameWindow);

}  // namespace ssfv
