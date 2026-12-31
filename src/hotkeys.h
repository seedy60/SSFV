#pragma once

#include <string>

namespace ssfv {
namespace hotkeys {
void start();
void requestStop();
void shutdown();

// The registered update hotkey in words, such as "Control Shift U". Empty
// when the configured key could not be registered.
std::wstring updateKeySpoken();
}  // namespace hotkeys
}  // namespace ssfv
