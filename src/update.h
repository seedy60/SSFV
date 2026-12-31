#pragma once

#include <string>

namespace ssfv {
namespace update {

// Starts the background check of the project's GitHub releases. When enabled
// is false, nothing is fetched and no update offer is made.
void start(bool enabled);

// Safe to call from DllMain; it only touches atomics.
void requestStop();

// True when the latest release is newer than this build.
bool available();

// True after the user accepted the offer. The helper then installs the
// release when the game process closes.
bool accepted();

// Spoken offer, such as "SSFV update 8.1 is available. Press Control Shift U
// to install it when you close the game." keyLabel is the spoken update
// hotkey, such as "Control Shift U". When it is empty, the offer names no key.
std::wstring offerText(const std::wstring& keyLabel);

// Spoken confirmation after accepting the offer.
std::wstring acceptedText();

// Short state for the status hotkey, ending with a period.
std::wstring statusText();

// Starts the installer helper that waits for this game process to close and
// then installs the release. Returns false if no release is available or the
// helper could not start.
bool accept();

}  // namespace update
}  // namespace ssfv
