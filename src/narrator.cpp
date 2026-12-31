#include "narrator.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "common.h"
#include "config.h"
#include "fight.h"
#include "hotkeys.h"
#include "keyconfig.h"
#include "macro.h"
#include "radar.h"
#include "scaleform.h"
#include "speech.h"
#include "update.h"

#include <memory>

namespace ssfv {
namespace narrator {
namespace {

using Clock = std::chrono::steady_clock;

Config g_config;
Reader g_reader{0};
std::unique_ptr<FightReader> g_fight;
std::unique_ptr<KeyConfigReader> g_keyConfig;
uintptr_t g_base = 0;
int g_lastTimer = -1;
int g_fightClock = -1;
std::wstring g_playerName;
bool g_timer99 = false;
Clock::time_point g_timer99Since;
Clock::time_point g_nextFightScan = Clock::time_point::min();
bool g_enabled = true;
bool g_running = false;
std::atomic<bool> g_stopRequested{false};
std::thread g_thread;

std::mutex g_actionsLock;
std::deque<Action> g_actions;

std::vector<std::wstring> g_lastLines;
int g_reviewIndex = -1;
std::wstring g_lastKey;
std::wstring g_lastSpokenSelection;
std::wstring g_lastSpokenPanelTitle;
std::wstring g_lastResultKey;
std::wstring g_pendingResult;
Clock::time_point g_pendingResultAt;
bool g_selectionMoved = false;
bool g_survivalCard = false;
std::wstring g_pendingKey;
std::wstring g_pendingGridKey;
Clock::time_point g_pendingGridAt;
std::wstring g_lastGridKey;
std::wstring g_pendingStageKey;
Clock::time_point g_pendingStageAt;
std::wstring g_lastStageKey;
std::wstring g_pendingRandomKey;
Clock::time_point g_pendingRandomAt;
std::wstring g_lastRandomKey;
Clock::time_point g_stageSelectSeen = Clock::time_point::min();
bool g_stageMoved = false;
float g_lastControllerX = -1.0f;
float g_lastControllerY = -1.0f;
float g_lastPauseX = -1.0f;
float g_lastPauseY = -1.0f;
bool g_storyGrid = false;
Clock::time_point g_storyGridAt = Clock::time_point::min();
std::wstring g_storyCardName;
std::vector<std::wstring> g_storyCardLines;
std::set<std::wstring> g_storyPageSlots;
std::set<std::wstring> g_storyAwaySlots;
float g_storyCardX = 0.0f;
float g_storyCardY = 0.0f;
bool g_storyCardAway = false;
bool g_storyCardFallbackDone = false;
Clock::time_point g_storyCardLostAt = Clock::time_point::min();
Clock::time_point g_pendingAt;
std::wstring g_lastFooter;
std::wstring g_lastOptionScreen;
std::wstring g_lastOptionLabel;
std::wstring g_lastOptionValue;
bool g_pendingOptionValueOnly = false;
std::set<std::wstring> g_previousShown;
std::set<std::wstring> g_creditsSpoken;
std::vector<std::wstring> g_pendingTexts;
Clock::time_point g_pendingTextsAt;
bool g_privacyAnnounced = false;
Clock::time_point g_privacyLastSeen = Clock::time_point::min();
bool g_noticeActive = false;
std::wstring g_noticeKey;
std::wstring g_noticeLastKey;
Clock::time_point g_noticeAt = Clock::time_point::min();
bool g_messageLogActive = false;
std::wstring g_messageLogKey;
std::wstring g_messageLogLastKey;
std::wstring g_messageLogTab;
Clock::time_point g_messageLogAt = Clock::time_point::min();
Clock::time_point g_messageLogSeenAt = Clock::time_point::min();
std::wstring g_mainMenuFocus;
std::wstring g_mainMenuFocusDesc;
std::wstring g_mainMenuPendingKey;
std::wstring g_mainMenuLastKey;
Clock::time_point g_mainMenuAt = Clock::time_point::min();
bool g_mainMenuActive = false;
Clock::time_point g_mainMenuSeenAt = Clock::time_point::min();
bool g_mainMenuEntrySpoken = false;
Clock::time_point g_lastSpokenAt;
std::wstring g_lastQuestion;
std::wstring g_lastPanelContext;
Clock::time_point g_lastChosenAt = Clock::now();
size_t g_shownCount = 0;
bool g_wasFocused = false;
bool g_startupFocusDone = false;
Clock::time_point g_startupFocusAt = Clock::time_point::min();
bool g_updateOfferSpoken = false;
bool g_loungeActive = false;
Clock::time_point g_loungeSeenAt = Clock::time_point::min();
bool g_loungeEntrySpoken = false;
std::wstring g_loungePendingKey;
Clock::time_point g_loungePendingAt = Clock::time_point::min();
std::wstring g_loungeStateKey;
struct LoungeCard;
std::vector<LoungeCard> g_loungeCards;
int g_loungePrivateSlots = 0;
std::wstring g_loungePendingFocus;
Clock::time_point g_loungeFocusAt = Clock::time_point::min();
std::wstring g_loungeLastFocus;
Clock::time_point g_loungeSpokenAt = Clock::time_point::min();
bool g_cfnTabActive = false;
Clock::time_point g_cfnSeenAt = Clock::time_point::min();
std::wstring g_cfnTabCurrent;

std::wstring trim(const std::wstring& text) {
    const size_t first = text.find_first_not_of(L" \t\r\n\u00A0");
    if (first == std::wstring::npos) return {};
    const size_t last = text.find_last_not_of(L" \t\r\n\u00A0");
    return text.substr(first, last - first + 1);
}

// What a screen reader should hear for one on-screen line: paragraphs joined,
// runs of whitespace collapsed, no newlines mid-sentence.
std::wstring spoken(const std::wstring& text) {
    std::wstring out;
    bool space = false;
    for (wchar_t c : text) {
        if (c == L'\r' || c == L'\n' || c == L'\t' || c == L' ' || c == L'\u00A0') {
            space = true;
            continue;
        }
        if (space && !out.empty()) out.push_back(L' ');
        space = false;
        out.push_back(c);
    }
    return trim(out);
}

// Arcade result screens put the loading counter before the tip quote, either
// as its own field or attached to it. Remove the counter prefix before speech
// can join it to the quote; keep the quote that follows it. A standalone
// GAME OVER line has no content the screen reader needs.
std::wstring stripStageOverlay(std::wstring text) {
    const std::wstring t = trim(text);
    if (t.rfind(L"GAME OVER", 0) != 0) return text;
    size_t i = t.find(L"TIP");
    if (i == std::wstring::npos) return {};
    i += 3;
    if (i < t.size() && t[i] == L'S') ++i;
    bool digits = false;
    while (i < t.size() && (iswdigit(t[i]) || t[i] == L' ')) {
        if (iswdigit(t[i])) digits = true;
        ++i;
    }
    if (!digits) return {};
    while (i < t.size() && (t[i] == L'.' || t[i] == L' ')) ++i;
    return t.substr(i);
}

std::wstring stripTrailingPeriods(std::wstring text) {
    while (!text.empty() && (text.back() == L'.' || text.back() == L' ')) text.pop_back();
    return text;
}

std::wstring join(const std::vector<std::wstring>& lines) {
    std::wstring out;
    for (const auto& line : lines) {
        if (line.empty()) continue;
        if (!out.empty()) {
            out += (out.back() == L'.' || out.back() == L'!' || out.back() == L'?') ? L" " : L". ";
        }
        out += line;
    }
    return out;
}

std::wstring keyFor(const Field& field) {
    return field.text + L"@" + std::to_wstring(static_cast<int>(field.x)) + L"," +
           std::to_wstring(static_cast<int>(field.y));
}

bool stageConditionLabel(const std::wstring& text, std::wstring& label) {
    const size_t bar = text.find(L'|');
    if (bar == std::wstring::npos) return false;
    label = trim(text.substr(0, bar));
    // Backing out of character select can leave the panel hidden with its
    // values not filled in yet. The label is still the screen's marker.
    return label == L"Weather" || label == L"Time" || label == L"Temperature";
}

// Steps from one object up to the nearest ancestor it shares with the other.
// Stage select draws the stage name twice, the favourite on the left and the
// one under the cursor beside the conditions. Tree distance picks the latter
// without relying on a fixed position.
int treeDistance(const std::vector<uintptr_t>& a, const std::vector<uintptr_t>& b) {
    int best = std::numeric_limits<int>::max();
    for (size_t i = 0; i < a.size(); ++i) {
        for (size_t j = 0; j < b.size(); ++j) {
            if (a[i] != b[j]) continue;
            best = std::min(best, static_cast<int>(i + j));
        }
    }
    return best;
}

bool stageNameSlot(const Field& field) {
    // The stage name is drawn once as the large right-hand title and once at
    // the left edge of the preview. Other ??? text is not the random stage.
    return (field.x >= 1000.0f && field.x < 1400.0f && field.y >= 540.0f &&
            field.y < 620.0f) ||
           (field.x < 100.0f && field.y >= 480.0f && field.y < 540.0f);
}

bool randomStageName(const Field& field) {
    return stageNameSlot(field) && trim(field.text) == L"???";
}

std::wstring stageNameLabel(const std::wstring& text) {
    return trim(text) == L"???" ? L"Random stage" : text;
}

// Arcade's automatic stage change draws the stage-select heading with a
// leading cursor mark ("*STAGE SELECT") instead of the plain title used in
// Battle Settings. Strip that decoration so both forms identify the screen.
bool isStageSelectHeading(const std::wstring& text) {
    std::wstring t = trim(text);
    while (!t.empty() && !iswalpha(t.front())) t.erase(t.begin());
    return t == L"STAGE SELECT";
}

// Training and Arcade draw the stage panel as one concatenated caption:
// "STAGE SELECT. Forgotten Waterfall. Weather | Clear. RYU. LV 99...".
// The caption marks the screen even when the plain heading was not painted
// separately.
bool stageSelectCaption(const std::wstring& text) {
    const std::wstring t = trim(text);
    size_t start = 0;
    while (start < t.size() && !iswalpha(t[start])) ++start;
    if (t.compare(start, 12, L"STAGE SELECT") != 0) return false;
    const size_t after = start + 12;
    if (after >= t.size()) return false;  // the plain heading
    return !iswalpha(t[after]);          // more text after the heading
}

bool readingOrder(const Field& a, const Field& b) {
    const long ay = std::lround(a.y / 12.0f);
    const long by = std::lround(b.y / 12.0f);
    if (ay != by) return ay < by;
    return a.x < b.x;
}

bool isCharacterSelect(const std::vector<Field>& shown);
bool survivalChoiceScreen(const std::vector<Field>& shown);

// The shared character/stage movie also shows a version-select panel with the
// same roster. Its hidden *STAGE SELECT tab must not make the stage panel
// look like it is returning while the player is still choosing a character.
bool isVersionSelect(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (field.tint[3] <= 0.01f) continue;
        if (trim(field.text) == L"VERSION SELECT") return true;
    }
    return false;
}

std::vector<Field> onScreen(const std::vector<Field>& fields) {
    std::vector<Field> shown;
    std::set<std::wstring> seen;
    auto add = [&](const Field& field) {
        if (!field.shown()) return;
        // A title drawn in three layers reads once.
        if (!seen.insert(keyFor(field)).second) return;
        shown.push_back(field);
    };
    for (const auto& field : fields) add(field);

    // Stage select and character select are panels of one movie. Backing out
    // of character select can leave stage select on screen while its
    // container still has the visible bit clear, so every field above is
    // filtered out and the narrator goes silent. Restore only the stage panel:
    // the fields hidden by the same containers as its weather/time conditions,
    // and no others. Conditions may still have empty values while hidden, so
    // the label alone identifies them.
    std::set<std::wstring> hiddenConditionLabels;
    std::set<uintptr_t> stagePanels;
    for (const auto& field : fields) {
        if (!field.hidden || !field.rooted || field.chain.size() < 2) continue;
        std::wstring label;
        if (!stageConditionLabel(field.text, label)) continue;
        hiddenConditionLabels.insert(label);
        for (uintptr_t parent : field.hiddenBy) stagePanels.insert(parent);
    }
    // A hidden STAGE SELECT heading or random-stage title is the fallback when
    // the conditions are not among the readable fields at all.
    if (hiddenConditionLabels.size() < 2) {
        for (const auto& field : fields) {
            if (!field.hidden || !field.rooted || field.chain.size() < 2) continue;
            if (!isStageSelectHeading(field.text) && !randomStageName(field)) continue;
            for (uintptr_t parent : field.hiddenBy) stagePanels.insert(parent);
        }
    }
    if (!stagePanels.empty()) {
        const bool characterVisible = isCharacterSelect(shown) || isVersionSelect(shown);
        bool stageVisible = false;
        bool opaqueShown = false;
        bool characterRemnant = false;
        for (const auto& field : shown) {
            const std::wstring text = trim(field.text);
            if (field.tint[3] > 0.01f) opaqueShown = true;
            if (isStageSelectHeading(field.text)) stageVisible = true;
            if (randomStageName(field)) stageVisible = true;
            std::wstring label;
            if (stageConditionLabel(field.text, label)) stageVisible = true;
            // These roster labels are left behind, faded, when character
            // select closes. They identify the return to stage select even
            // when a fighter name is the only other text on screen.
            if (text == L"2nd" || text == L"LEADER" || text == L"YOU") {
                characterRemnant = true;
            }
        }
        // Character select leaves fighter names and labels visible with zero
        // alpha after the stage panel comes back. They are not stage content,
        // so they do not block restoring the hidden panel; an actual character
        // select (heading or side badge) still does.
        if (!characterVisible &&
            (shown.empty() || stageVisible || !opaqueShown || characterRemnant)) {
            for (const auto& field : fields) {
                if (!field.hidden || !field.rooted || field.hiddenBy.empty()) continue;
                bool inStagePanel = false;
                for (uintptr_t object : field.chain) {
                    if (stagePanels.count(object)) {
                        inStagePanel = true;
                        break;
                    }
                }
                if (!inStagePanel) continue;
                bool onlyStageHidden = true;
                for (uintptr_t parent : field.hiddenBy) {
                    if (!stagePanels.count(parent)) {
                        onlyStageHidden = false;
                        break;
                    }
                }
                if (!onlyStageHidden) continue;
                Field restored = field;
                restored.hidden = false;
                restored.hiddenBy.clear();
                add(restored);
            }
        }
    }
    std::sort(shown.begin(), shown.end(), readingOrder);
    return shown;
}

// The privacy policy's long body is drawn with an effective alpha of zero
// while its buttons carry an opaque selection. That body is the screen, not a
// remnant of the previous one, so it must survive dropFaded.
bool privacyPolicyScreen(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        const std::wstring t = trim(field.text);
        // The heading drops when a gold button is focused; the link button
        // stays opaque and identifies the same screen.
        if (t == L"Privacy Policy" || t == L"View Privacy Policy") return true;
    }
    return false;
}

// Some screens draw their visible text with an effective alpha of zero. Once a
// screen also has a normal, opaque selection, any zero-alpha text left behind
// belongs to the screen it came from: the Arcade path cards were still being
// read as a prefix on the battle settings screen. On a screen with no opaque
// selection of its own (path select, character select), the zero-alpha text is
// the screen.
void dropFaded(std::vector<Field>& shown) {
    bool opaqueSelection = false;
    for (const auto& field : shown) {
        if (field.tint[3] <= 0.01f) continue;
        if (field.gold() || field.chosen) {
            opaqueSelection = true;
            break;
        }
    }
    if (!opaqueSelection) return;
    // On the privacy policy screen the long body is the content even at zero
    // alpha, while short faded labels still belong to the screen it came from.
    const bool privacy = privacyPolicyScreen(shown);
    // Survival keeps its chosen difficulty opaque gold while a fighter card's
    // name and records can be painted with zero alpha. That card is the
    // selection, so keep its gold text instead of dropping it as a remnant.
    const bool survival = survivalChoiceScreen(shown);
    shown.erase(std::remove_if(shown.begin(), shown.end(),
                              [privacy, survival](const Field& field) {
                                  if (field.tint[3] > 0.01f) return false;
                                  if (privacy) return field.text.size() < 80;
                                  if (survival && field.gold() && field.x >= 600.0f) return false;
                                  return true;
                              }),
                shown.end());
}

void say(const std::vector<std::wstring>& lines, bool interrupt) {
    std::vector<std::wstring> cleaned;
    for (const auto& line : lines) {
        std::wstring text = stripStageOverlay(spoken(line));
        if (!text.empty()) cleaned.push_back(text);
    }
    if (cleaned.empty()) return;
    g_lastLines = cleaned;
    g_reviewIndex = -1;
    g_lastSpokenAt = Clock::now();
    const std::wstring utterance = join(cleaned);
    speech::speak(utterance, interrupt);
    logLine(L"say: " + utterance);
}

// A dialog that redraws its buttons, or a screen that rebuilds a field, must
// not repeat something that was just said.
bool recentlySaid(const std::vector<std::wstring>& lines) {
    if (g_lastLines.empty()) return false;
    if (Clock::now() - g_lastSpokenAt > std::chrono::seconds(4)) return false;
    for (const auto& line : lines) {
        const std::wstring text = spoken(line);
        if (std::find(g_lastLines.begin(), g_lastLines.end(), text) == g_lastLines.end()) {
            return false;
        }
    }
    return true;
}

// A prompt whose buttons arrive one at a time can say "Yes" and then "No. Yes"
// as the second button appears. Adding a short label to something just said is
// a redraw, not a new screen.
bool recentlyCovered(const std::vector<std::wstring>& lines) {
    if (g_lastLines.empty()) return false;
    if (Clock::now() - g_lastSpokenAt > std::chrono::seconds(12)) return false;
    std::vector<std::wstring> cleaned;
    for (const auto& line : lines) cleaned.push_back(spoken(line));
    for (const auto& previous : g_lastLines) {
        if (std::find(cleaned.begin(), cleaned.end(), previous) == cleaned.end()) return false;
    }
    for (const auto& line : cleaned) {
        if (line.size() > 24 && std::find(g_lastLines.begin(), g_lastLines.end(), line) ==
                                   g_lastLines.end()) {
            return false;
        }
    }
    return true;
}

bool worthAnnouncing(const std::wstring& text);

// Character select's roster is pictures, so its fighter name is new text
// rather than a selection. That path normally waits half a second for a
// prompt's buttons to finish painting; on this screen the wait is what made
// the name arrive a beat after the cursor. It is not a prompt, so it can use
// the normal announcement delay.
bool isCharacterSelectHeading(const std::wstring& text) {
    return trim(text) == L"CHARACTER SELECT";
}

bool isPlayerBadge(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t == L"1P" || t == L"2P";
}

bool isCpuBadge(const std::wstring& text) {
    return trim(text) == L"CPU";
}

bool isSideBadge(const std::wstring& text) {
    return isPlayerBadge(text) || isCpuBadge(text);
}

bool isCharacterSelect(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (isCharacterSelectHeading(field.text)) return true;
        // The heading is not always in the readable set while the roster is
        // repainting. The side badges belong to this screen alone, and unlike
        // the heading they stay on screen throughout it.
        if (field.y >= 700.0f && field.y < 1000.0f && isSideBadge(field.text)) {
            return true;
        }
    }
    return false;
}

// After player one is chosen, Training opens the same character-select movie
// for the opponent. The CPU badge is dimmed on the P1 screen and bright once
// the opponent is choosing. Its position moves with the roster row, so neither
// its x nor its y can identify the screen; the active tint does.
bool isOpponentSelect(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (!isCpuBadge(field.text)) continue;
        if (field.tint[0] >= 0.9f && field.tint[1] >= 0.9f && field.tint[2] >= 0.9f) {
            return true;
        }
    }
    return false;
}

bool survivalDifficultyLabel(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t == L"EASY" || t == L"NORMAL" || t == L"HARD" || t == L"EXTREME";
}

// Survival chooses the course difficulty and the fighter on one screen, and
// its character select repeats the difficulty in the same gold as the chosen
// entry. Both draw a difficulty label beside the score and stages records (and
// Costume on the fighter screen), so reading order put "EASY" before the
// fighter's name and sometimes left the difficulty alone while the roster
// repainted.
bool survivalChoiceScreen(const std::vector<Field>& shown) {
    bool difficulty = false;
    bool records = false;
    bool costume = false;
    for (const auto& field : shown) {
        const std::wstring t = trim(field.text);
        if (survivalDifficultyLabel(t)) difficulty = true;
        if (t.find(L"STAGES CLEARED") != std::wstring::npos) records = true;
        if (t == L"Costume") costume = true;
    }
    return difficulty && (records || costume || isCharacterSelect(shown));
}

bool survivalFighterLine(const std::wstring& text) {
    const std::wstring t = trim(text);
    return !FightReader::knownName(t).empty() || t == L"Random select";
}


// Put the selected fighter ahead of the chosen difficulty. A difficulty on its
// own is the cursor on the difficulty list, so it stays as the line.
void orderSurvivalChoice(std::vector<std::wstring>& lines) {
    std::vector<std::wstring> fighters;
    std::vector<std::wstring> rest;
    std::wstring level;
    for (const auto& text : lines) {
        if (survivalFighterLine(text)) {
            fighters.push_back(text);
        } else if (survivalDifficultyLabel(text) && level.empty()) {
            level = text;
        } else {
            rest.push_back(text);
        }
    }
    if (fighters.empty() && level.empty()) return;
    lines.clear();
    for (const auto& text : fighters) lines.push_back(text);
    if (!level.empty()) lines.push_back(level);
    for (const auto& text : rest) lines.push_back(text);
}

// Player one's fighter name is drawn on the left of the character-select
// stage and the CPU's on the right. The CPU changes its pick on its own, and
// backing out can leave that side's name on screen; it is not the character
// the player is choosing. The CPU name sits at about x=932, so the old x=960
// boundary let it through. This filter must not run on opponent select, where
// the CPU-side name is exactly the choice being made.
bool characterSelectCpuName(const Field& field) {
    return field.x >= 700.0f && !FightReader::knownName(field.text).empty();
}

// The random tile is labelled "???" in a side panel. It has no letters, so the
// ordinary worthAnnouncing filter drops it; recognise it here before that
// filter runs. On P1 select only the left panel is the player's choice; on
// opponent select the right panel is.
bool isCharacterSelectRandom(const Field& field, bool opponentSelect) {
    return trim(field.text) == L"???" && (field.x < 700.0f || opponentSelect);
}

// The random-select tile can also reach the reader as a bare player badge
// while its "???" name is still painting. When that badge is the whole
// selection, name the slot; when a fighter name is present, the badge is only
// grid decoration. The CPU tag is always decoration: the fighter name is the
// selection. Returns true when the result is only the random tile, so the
// caller can wait for a fighter name that is still painting before saying it.
bool characterSelectLabels(std::vector<std::wstring>& lines) {
    if (lines.empty()) return false;
    bool onlyBadges = true;
    bool anyPlayerBadge = false;
    bool anyRandom = false;
    for (const auto& line : lines) {
        const std::wstring t = trim(line);
        if (isCharacterSelectHeading(t) || isCpuBadge(t)) {
            // The heading and CPU tag accompany ordinary roster navigation;
            // they must not turn a player badge into a random-tile call.
            onlyBadges = false;
            continue;
        }
        if (t == L"???") {
            anyRandom = true;
            onlyBadges = false;
            continue;
        }
        if (isPlayerBadge(t)) {
            anyPlayerBadge = true;
            continue;
        }
        onlyBadges = false;
    }
    lines.erase(std::remove_if(lines.begin(), lines.end(), [](const std::wstring& line) {
                     const std::wstring t = trim(line);
                     return isCharacterSelectHeading(t) || isSideBadge(t) || t == L"???";
                 }),
                 lines.end());
    if (anyRandom) {
        if (std::find(lines.begin(), lines.end(), L"Random select") == lines.end()) {
            lines.push_back(L"Random select");
        }
        return false;
    }
    if (onlyBadges && anyPlayerBadge) {
        lines.push_back(L"Random select");
        return true;
    }
    return false;
}

// Screens whose title sits above their option rows. The title is context, not
// part of the row, and repeating it on every cursor move is noise.
std::wstring optionScreenTitle(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        // The OPTIONS menu also contains rows named "Sound Settings" and
        // "Screen Settings", but those are at x~157. The real screen title
        // sits in the panel at x~410 and may have a suffix such as
        // "Screen Settings ( : Switch Samples)".
        if (field.x < 300.0f) continue;
        const std::wstring text = trim(field.text);
        if (text.rfind(L"Sound Settings", 0) == 0 ||
            text.rfind(L"Screen Settings", 0) == 0 ||
            text.rfind(L"Other Settings", 0) == 0 ||
            text.rfind(L"Graphics Settings", 0) == 0) {
            return text;
        }
    }
    return {};
}

// The Network Match Fight Request Settings screen opens over the pause menu
// (and from the main menu). Its title field sits in the left panel; the pause
// row that opened it stays gold behind the panel and has the same text, so do
// not repeat that title before every row.
bool networkFightRequestSettings(const std::vector<Field>& shown) {
    bool title = false;
    bool heading = false;
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        if (text == L"Network Match Fight Request Settings" && field.x < 300.0f &&
            field.y < 300.0f) {
            title = true;
        }
        if (text == L"Fight Request Settings" && field.x < 300.0f && field.y < 400.0f) {
            heading = true;
        }
    }
    return title && heading;
}

// Footer descriptions of the rows inside Network Match Fight Request Settings.
// They arrive a poll before the panel repaints, while the pause menu row that
// opened the screen is still the only gold field.
bool fightRequestSettingsFooter(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t.rfind(L"Set to \"ON\" to automatically search for opponents", 0) == 0 ||
           t.rfind(L"Specify your opponents' hardware.", 0) == 0 ||
           t.rfind(L"Limits opponents you are matched with", 0) == 0 ||
           t.rfind(L"Adjust the settings for accepting match-ups mid-battle", 0) == 0 ||
           t.rfind(L"Adjust the basic settings for the characters, stages, and titles",
                   0) == 0 ||
           t.rfind(L"Apply current settings and close the setting window.", 0) == 0;
}

// Skip the credits handler while an OPTIONS sub-screen is open. Its menu row
// "Credits" remains visible behind the panel, but its control labels are in
// the x>=300 panel area.
bool optionSubscreen(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (field.x < 300.0f) continue;
        const std::wstring text = trim(field.text);
        if (text.rfind(L"Sound Settings", 0) == 0 ||
            text.rfind(L"Screen Settings", 0) == 0 ||
            text.rfind(L"Graphics Settings", 0) == 0 ||
            text.rfind(L"Other Settings", 0) == 0 ||
            text == L"Adjust Upper HUD Position" ||
            text == L"Adjust Lower HUD Position" ||
            text == L"Restore Defaults") {
            return true;
        }
    }
    return false;
}

// Challenges > Demonstrations uses the screen heading "Demonstrations" above
// its volume and lesson rows. The heading is context, not part of every row.
bool isDemonstrationScreen(const std::vector<Field>& shown) {
    bool title = false;
    bool row = false;
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        if (text == L"Demonstrations") title = true;
        if (text.rfind(L"VOL. ", 0) == 0 ||
            (text.size() > 2 && text[0] == L'#' && iswdigit(text[1])) ||
            text == L"Start Demonstration" || text == L"Proceed" ||
            text == L"Return to Demonstration Select" ||
            text.rfind(L"DEMONSTRATION TIPS", 0) == 0) {
            row = true;
        }
    }
    return title && row;
}

// These battle-setting rows also pair a label with an editable value, but they
// are not under a Sound/Screen Settings title.
bool battleOptionLabel(const std::wstring& text) {
    return text == L"Round Settings" || text == L"Match Time Settings" ||
           text == L"CPU Difficulty" || text == L"Sponsor Display" ||
           text == L"Loading & Stage Ads";
}

struct OptionSelection {
    bool valid = false;
    std::wstring screen;
    std::wstring label;
    std::wstring value;
};

// Find the row carrying the cursor. The title and the row's label/value are
// separate fields, and the value can be outside the gold subset, so use the
// selected label's y position to find the value on the same line.
OptionSelection optionSelection(const std::vector<Field>& shown,
                                const std::vector<const Field*>& selectedFields) {
    OptionSelection selection;
    const Field* title = nullptr;
    selection.screen = optionScreenTitle(shown);
    if (!selection.screen.empty()) {
        for (const auto& field : shown) {
            if (trim(field.text) == selection.screen) {
                title = &field;
                break;
            }
        }
    }

    std::vector<const Field*> labels;
    if (title) {
        for (const Field* field : selectedFields) {
            if (!field || field == title) continue;
            if (trim(field->text).empty()) continue;
            if (field->y <= title->y + 10.0f || field->y >= 900.0f) continue;
            labels.push_back(field);
        }
    } else {
        for (const Field* field : selectedFields) {
            if (!field) continue;
            if (!battleOptionLabel(trim(field->text))) continue;
            labels.push_back(field);
        }
    }
    if (labels.empty()) return selection;
    std::sort(labels.begin(), labels.end(), [](const Field* a, const Field* b) {
        if (a->y != b->y) return a->y < b->y;
        return a->x < b->x;
    });

    const Field* label = labels.front();
    // A selected row normally contributes two fields: its label and its value.
    // If only the label is selected, look for the nearest text to its right on
    // the same line. That is where these option screens draw the value.
    const Field* value = nullptr;
    for (const Field* other : labels) {
        if (other == label) continue;
        if (std::fabs(other->y - label->y) > 5.0f) continue;
        if (other->x <= label->x) continue;
        if (!value || other->x < value->x) value = other;
    }
    if (!value) {
        for (const auto& other : shown) {
            if (&other == label || &other == title) continue;
            if (std::fabs(other.y - label->y) > 5.0f) continue;
            if (other.x <= label->x) continue;
            if (trim(other.text).empty()) continue;
            // Values are commonly bare numbers, so do not run the menu-text
            // filter here; a long field on the same line is a description.
            if (other.text.size() > 80) continue;
            if (!value || other.x < value->x) value = &other;
        }
    }
    selection.label = trim(label->text);
    if (value) {
        selection.value = trim(value->text);
    }
    // A few labels arrive as one string, such as "BGM Volume 4". Split the
    // last token only when it looks like a value, not part of a long name.
    if (selection.value.empty() && !selection.label.empty()) {
        const size_t split = selection.label.find_last_of(L' ');
        if (split != std::wstring::npos) {
            const std::wstring last = selection.label.substr(split + 1);
            bool numeric = !last.empty();
            for (wchar_t c : last) {
                if (!iswdigit(c) && c != L'%') {
                    numeric = false;
                    break;
                }
            }
            if (numeric || last == L"ON" || last == L"OFF") {
                selection.value = last;
                selection.label = trim(selection.label.substr(0, split));
            }
        }
    }
    selection.valid = !selection.label.empty() && !selection.value.empty();
    return selection;
}

// The main menu's bottom row of icons is text too, and it is not gold either.
// Its labels are short and stable, so it does not need a prompt's settle time.
bool isMainMenu(const std::vector<Field>& shown) {
    // Only one of the rail labels is drawn at a time, so look for one of them
    // plus the static cards behind the rail. Requiring all the labels at once
    // never matched, which is why the icon row kept the prompt settle.
    bool rail = false;
    bool arcade = false;
    bool story = false;
    bool shop = false;
    bool battleSettings = false;
    for (const auto& field : shown) {
        const std::wstring text = spoken(field.text);
        auto starts = [&](const wchar_t* label) { return text.rfind(label, 0) == 0; };
        if (starts(L"MESSAGE LOG") || starts(L"OPTIONS") || starts(L"GALLERY") ||
            starts(L"LOGIN") || starts(L"EXIT")) {
            rail = true;
        }
        if (starts(L"ARCADE")) arcade = true;
        if (starts(L"STORY")) story = true;
        if (starts(L"SHOP")) shop = true;
        if (starts(L"BATTLE SETTINGS")) battleSettings = true;
    }
    return (arcade && story) || (rail && (shop || battleSettings));
}

// The Character Story screen keeps its left-hand tab gold while the cursor is
// in the character grid. That makes the tab look like a selection when the
// grid is between cards, which the narrator read as a lone "Character Story".
bool isStoryTab(const Field& field) {
    return field.x < 400.0f && field.y >= 200.0f && field.y < 300.0f &&
           trim(field.text) == L"Character Story";
}

// The character cards fill the right-hand grid; the sidebar tab and the
// bottom description are outside it.
bool isStoryCardSlot(const Field& field) {
    return field.x >= 500.0f && field.x < 1800.0f && field.y >= 150.0f && field.y < 950.0f;
}

bool isCharacterStoryTab(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (isStoryTab(field) && field.gold()) return true;
    }
    return false;
}

bool hasCharacterStoryCard(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (!isStoryCardSlot(field)) continue;
        if (!FightReader::knownName(field.text).empty()) return true;
    }
    return false;
}

std::wstring storyCardName(const Field& field) {
    if (!isStoryCardSlot(field)) return {};
    return FightReader::knownName(field.text);
}

bool storyCardVisible(const std::vector<Field>& shown, const std::wstring& name) {
    if (name.empty()) return false;
    for (const auto& field : shown) {
        if (storyCardName(field) == name) return true;
    }
    return false;
}

std::set<std::wstring> storyPageSlots(const std::vector<Field>& shown) {
    std::set<std::wstring> slots;
    for (const auto& field : shown) {
        const std::wstring name = storyCardName(field);
        if (name.empty()) continue;
        slots.insert(name + L"@" + std::to_wstring(static_cast<int>(field.x)) + L"," +
                    std::to_wstring(static_cast<int>(field.y)));
    }
    return slots;
}

const Field* storyCardAtSlot(const std::vector<Field>& shown, float x, float y) {
    for (const auto& field : shown) {
        if (!storyCardName(field).empty() && field.x >= x - 4.0f && field.x <= x + 4.0f &&
            field.y >= y - 4.0f && field.y <= y + 4.0f) {
            return &field;
        }
    }
    return nullptr;
}

std::vector<std::wstring> storyCardLinesAt(const std::vector<Field>& shown,
                                           const Field& slot) {
    std::vector<const Field*> parts;
    for (const auto& field : shown) {
        if (field.x < slot.x - 8.0f || field.x > slot.x + 420.0f) continue;
        if (field.y < slot.y - 8.0f || field.y > slot.y + 80.0f) continue;
        if (trim(field.text).empty()) continue;
        parts.push_back(&field);
    }
    std::sort(parts.begin(), parts.end(), [](const Field* a, const Field* b) {
        if (a->y != b->y) return a->y < b->y;
        return a->x < b->x;
    });
    std::vector<std::wstring> lines;
    std::set<std::wstring> seen;
    for (const Field* field : parts) {
        if (seen.insert(field->text).second) lines.push_back(field->text);
    }
    return lines;
}

// The command list is a full panel with tabs across the top: a character
// name, the tab, the moves, and a footer. It is not a normal menu: the tab is
// drawn with a gold border image, so no text on the panel is gold. Detect it
// by that tab and footer rather than by the pause row that opened it.
bool isCommandTab(const std::wstring& text) {
    static const wchar_t* kTabs[] = {L"Special Move",  L"Special Moves", L"Unique Attacks",
                                     L"Unique Attack", L"V-Skill",       L"V-Trigger",
                                     L"Critical Art",  L"Command List"};
    for (const wchar_t* tab : kTabs) {
        if (text == tab) return true;
    }
    return false;
}

struct CommandPanel {
    std::wstring name;
    std::wstring tab;
    std::wstring footer;
    std::wstring key;
    std::vector<std::wstring> row;  // only the move row carrying the cursor
};

// The command list always has its tab strip above the moves. The tab is drawn
// with a border image rather than gold text, so it is the one reliable mark of
// this screen. The pause menu's own "Command List" row sits in the left
// column and is not mistaken for one.
bool isCommandScreen(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (field.tint[3] < 0.5f) continue;
        if (field.y >= 180.0f && field.y < 300.0f && field.x >= 600.0f && field.x < 1350.0f &&
            isCommandTab(field.text)) {
            return true;
        }
    }
    return false;
}

// Training's Controller Setting lists its actions down one column, each with
// the assigned button drawn as a picture. Both Training and Versus leave the
// menu that opened the overlay visible behind it, and that menu keeps its
// Controller Settings row gold. Reading every gold field interleaved that row
// with the action rows: "Light Punch. Controller Settings" and then
// "Controller Settings. Light Kick" where the row's y fell between them.
// Identify the overlay by its Controller Type heading and its action rows.
bool isControllerRow(const std::wstring& text) {
    static const wchar_t* kRows[] = {
        L"Light Punch", L"Medium Punch", L"Hard Punch", L"Light Kick", L"Medium Kick",
        L"Hard Kick",   L"Throw",        L"V-Skill",     L"V-Trigger", L"V-Shift",
        L"Button Combo 1", L"Button Combo 2", L"Button Combo 3", L"Button Combo 4",
    };
    for (const wchar_t* row : kRows) {
        if (text == row) return true;
    }
    return false;
}

bool isControllerSetting(const std::vector<Field>& shown) {
    bool heading = false;
    int rows = 0;
    for (const auto& field : shown) {
        if (trim(field.text) == L"Controller Type") heading = true;
        if (isControllerRow(trim(field.text))) ++rows;
    }
    return heading && rows >= 8;
}

// A greyed-out menu entry is drawn at 60% brightness instead of the bright
// white of a normal row. It cannot be selected, so the game can jump straight
// past it; remember the rows between two selections and report them as
// unavailable rather than silently dropping them.
bool isUnavailableRow(const Field& field) {
    const float level = field.tint[0];
    return !field.gold() && field.tint[3] > 0.5f && level >= 0.55f &&
           level <= 0.70f && std::fabs(field.tint[1] - level) < 0.02f &&
           std::fabs(field.tint[2] - level) < 0.02f;
}

// Collects the command panel if this screen is one. The active tab and the
// move row under the cursor are read; the pause menu behind the overlay is
// outside these columns.
bool commandPanelLines(const std::vector<Field>& shown, bool commandScreen, CommandPanel& panel) {
    panel = CommandPanel{};
    const Field* name = nullptr;
    const Field* tab = nullptr;
    const Field* footer = nullptr;
    std::vector<const Field*> body;
    for (const auto& field : shown) {
        if (field.tint[3] < 0.5f) continue;
        if (!footer && field.y >= 740.0f && field.x >= 250.0f && field.x < 1100.0f &&
            field.text.find(L"commands assume") != std::wstring::npos) {
            footer = &field;
            continue;
        }
        if (!tab && field.y >= 180.0f && field.y < 300.0f && field.x >= 600.0f &&
            field.x < 1350.0f && isCommandTab(field.text)) {
            tab = &field;
            continue;
        }
        if (!name && field.x >= 240.0f && field.x < 430.0f && field.y >= 200.0f &&
            field.y < 300.0f && !FightReader::knownName(field.text).empty()) {
            name = &field;
            continue;
        }
        if (field.x >= 430.0f && field.x < 520.0f && field.y >= 260.0f &&
            field.y < 740.0f && worthAnnouncing(field.text)) {
            body.push_back(&field);
        }
    }
    // The footer is fixed at the bottom of every tab. Without it, require a
    // known tab and several moves; a tab label alone is not a panel.
    if (body.empty()) return false;
    if (!footer && !commandScreen) return false;
    if (!footer && !tab && body.size() < 3) return false;

    if (name) {
        const std::wstring canonical = FightReader::knownName(name->text);
        panel.name = canonical.empty() ? name->text : canonical;
    }
    if (tab) panel.tab = tab->text;
    if (footer) panel.footer = footer->text;

    // markCommandRow found the one row with the cursor's part switched on.
    // If that rule has not landed yet, wait for the row rather than pouring
    // the whole list out at once.
    std::vector<const Field*> rowFields;
    uintptr_t row = 0;
    for (const Field* field : body) {
        if (!field->rowSelected) continue;
        if (!row) row = field->row;
        if (field->row == row) rowFields.push_back(field);
    }
    if (rowFields.empty()) return false;

    // The game sometimes draws the strength letter as its own field before
    // the coloured button. The button already says "medium", so drop it.
    for (size_t i = 0; i + 1 < rowFields.size();) {
        const std::wstring& line = rowFields[i]->text;
        const std::wstring& next = rowFields[i + 1]->text;
        const bool drop = (line == L"M" && next.rfind(L"medium ", 0) == 0) ||
                          (line == L"H" && next.rfind(L"heavy ", 0) == 0) ||
                          (line == L"L" && next.rfind(L"light ", 0) == 0);
        if (drop) {
            rowFields.erase(rowFields.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }

    panel.key = L"panel\x1f" + panel.name + L"\x1f" + panel.tab + L"\x1f";
    for (const Field* field : rowFields) {
        panel.row.push_back(field->text);
        panel.key += field->text + L"@" + std::to_wstring(static_cast<int>(field->y)) + L"\x1f";
    }
    for (const auto& badge : g_reader.commandBadges()) {
        if (std::find(panel.row.begin(), panel.row.end(), badge) != panel.row.end()) continue;
        panel.row.push_back(badge);
        panel.key += badge + L"\x1f";
    }
    return true;
}

// The two fighter names the fight display draws above the health bars. The
// left one is the player's side; SFV mirrors the display so it stays left.
std::pair<std::wstring, std::wstring> hudNames(const std::vector<Field>& shown) {
    std::vector<std::pair<float, std::wstring>> found;
    for (const auto& field : shown) {
        if (field.y > 300.0f) continue;
        const std::wstring name = FightReader::knownName(field.text);
        if (!name.empty()) found.push_back({field.x, name});
    }
    if (found.size() < 2) return {};
    std::sort(found.begin(), found.end());
    return {found.front().second, found.back().second};
}

// The round clock is the one or two digit text in the clock's slot at the
// top centre. The stage number sits just to its right, and on stage 10 it is
// also a two digit number; taking the first number in the whole top middle
// therefore reported the stage as the clock. The score sits to the left.
int hudTimer(const std::vector<Field>& shown) {
    int best = -1;
    for (const auto& field : shown) {
        if (field.y > 170.0f || field.x < 900.0f || field.x > 1220.0f) continue;
        // The stage indicator is at x 1009, y 53. It is not a round clock,
        // even when its number happens to be 10.
        if (field.y < 100.0f && field.x > 1000.0f) continue;
        if (field.text.size() < 1 || field.text.size() > 2) continue;
        bool digits = true;
        for (wchar_t c : field.text) {
            if (c < L'0' || c > L'9') {
                digits = false;
                break;
            }
        }
        if (!digits) continue;
        const int value =
            (field.text[0] - L'0') * 10 + (field.text.size() > 1 ? field.text[1] - L'0' : 0);
        // If a stage or an overlay leaves more than one number in the slot,
        // the round clock is the larger one: a clock only counts down from
        // its starting value, while the decorations around it are small.
        if (value > best) best = value;
    }
    return best;
}

// The labels over the two health bars. They are present in the final stage's
// fight even when no round clock text is (the clock is art there), so they are
// what keeps the radar and the fight reader awake when hudTimer finds nothing.
bool fightLabels(const std::vector<Field>& shown) {
    bool player = false;
    bool opponent = false;
    for (const auto& field : shown) {
        if (field.y > 170.0f) continue;
        const std::wstring text = trim(field.text);
        if (text == L"PLAYER 1" || text == L"PLAYER 2" || text == L"YOU") player = true;
        if (text == L"CPU" || text == L"PLAYER 2" || text == L"OPPONENT" || text == L"RIVAL") {
            opponent = true;
        }
    }
    return player && opponent;
}

// Arcade's and Survival's tips screens put the heading in one holder and the
// tip itself under the same holder, but the tip is not a selected row. The
// generic "new text" rule therefore spoke the heading and the "TIP" label and
// left the tip unread. Matching them by their container reads the whole thing.
bool tipsHeading(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t == L"ARCADE MODE TIPS" || t == L"SURVIVAL MODE TIPS" ||
           t == L"EXTRA BATTLE TIPS" || t == L"TIPS FOR TRIALS" ||
           t == L"DEMONSTRATION TIPS";
}

bool tipsLabel(const std::wstring& text) {
    std::wstring t = trim(text);
    for (wchar_t& c : t) {
        if (c == L'\u00A0') c = L' ';
    }
    if (t == L"TIP" || t == L"TIPS") return true;
    if (t.rfind(L"TIP ", 0) != 0 && t.rfind(L"TIPS ", 0) != 0) return false;
    for (size_t i = t.find(L' ') + 1; i < t.size(); ++i) {
        if (!iswdigit(t[i]) && t[i] != L' ') return false;
    }
    return true;
}

// A numbered TIP/TIPS label is a progress counter left behind by the loading
// or result overlay, not a tip. Leave a bare TIP/TIPS alone because that can
// be a real menu label.
bool tipCounter(const std::wstring& text) {
    const std::wstring t = trim(text);
    if (!tipsLabel(t)) return false;
    for (wchar_t c : t) {
        if (iswdigit(c)) return true;
    }
    return false;
}

bool creditsMenu(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (trim(field.text) == L"Credits") return true;
    }
    return false;
}

bool hasViewCreditsFooter(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (trim(field.text) == L"View Credits.") return true;
    }
    return false;
}

// The OPTIONS menu always has a visible description line at x~110, y~992.
// The active credits page does not, and this distinguishes it from merely
// moving the cursor to Graphics Settings (which also lacks the Credits
// description but is still the menu).
bool hasOptionFooter(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (field.x < 80.0f || field.x > 200.0f) continue;
        if (field.y < 950.0f || field.y > 1050.0f) continue;
        if (!trim(field.text).empty()) return true;
    }
    return false;
}

// The credits names are laid out in a tall strip outside the 1080p viewport;
// the movie scrolls that strip through a mask rather than moving the fields.
// On the active credits page the menu row remains but the "View Credits."
// footer is gone, so read the strip even when none of its fields happen to be
// inside the normal 1080p filter. Once one visible credit line appears, also
// accept the strip; the full-screen variant can hide the menu row.
bool handleCreditsScreen(const std::vector<Field>& shown) {
    if (optionSubscreen(shown)) {
        g_creditsSpoken.clear();
        return false;
    }
    const bool menu = creditsMenu(shown);
    const bool viewFooter = hasViewCreditsFooter(shown);
    const bool optionFooter = hasOptionFooter(shown);
    const auto fields = g_reader.read();
    bool visibleCredit = false;
    for (const auto& field : shown) {
        if (!field.rooted || field.x >= 100.0f) continue;
        if (trim(field.text).empty()) continue;
        if (field.y < 0.0f || field.y >= 1080.0f) continue;
        visibleCredit = true;
        break;
    }
    if (!menu && !visibleCredit) {
        g_creditsSpoken.clear();
        return false;
    }

    std::vector<std::pair<float, std::wstring>> parts;
    bool creditStrip = false;
    for (const auto& field : fields) {
        if (!field.rooted || field.x >= 100.0f) continue;
        // Skip the hidden clock/date fields: they also sit at x<100 and would
        // otherwise be prepended to the credits.
        if (field.y < 100.0f) continue;
        const std::wstring text = trim(field.text);
        if (text.empty()) continue;
        // A stage preview uses a run of W characters as a mask at this x.
        // It is decoration, not a credit line.
        size_t letters = 0;
        size_t ws = 0;
        for (wchar_t c : text) {
            if (iswspace(c)) continue;
            ++letters;
            if (c == L'w' || c == L'W') ++ws;
        }
        if (letters >= 8 && ws * 5 >= letters * 4) continue;
        parts.push_back({field.y, text});
        if (field.y >= 1080.0f) creditStrip = true;
    }
    // The active credits page loads this low-x strip even though all of its
    // fields are outside the normal viewport; the OPTIONS menu normally has
    // none of it. This is the reliable signal while the Credits row and its
    // footer are still drawn on top of the page.
    const bool active = menu && (creditStrip || (!viewFooter && !optionFooter));
    // A low-x field behind the OPTIONS menu is background art, not the active
    // credits page. The menu-less full-screen credits roll is the tall strip
    // outside the viewport; stage select's left-edge panel is inside it.
    if (!active && (!creditStrip || !visibleCredit || parts.size() < 10)) {
        if (menu) g_creditsSpoken.clear();
        return false;
    }
    std::sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return a.second < b.second;
    });
    std::vector<std::wstring> lines;
    for (const auto& [y, text] : parts) {
        (void)y;
        if (!g_creditsSpoken.insert(text).second) continue;
        lines.push_back(text);
    }
    if (!lines.empty()) say(lines, true);
    return true;
}

bool handleTipsScreen(const std::vector<Field>& shown, Clock::time_point now) {
    const Field* heading = nullptr;
    for (const auto& field : shown) {
        if (tipsHeading(field.text)) {
            heading = &field;
            break;
        }
    }
    if (!heading) return false;

    const uintptr_t holder = heading->chain.size() >= 2 ? heading->chain[1] : 0;
    const Field* tip = nullptr;
    for (const auto& field : shown) {
        if (&field == heading || tipsLabel(field.text) || trim(field.text).empty()) continue;
        if (holder && std::find(field.chain.begin(), field.chain.end(), holder) ==
                          field.chain.end()) {
            continue;
        }
        if (!tip || field.text.size() > tip->text.size()) tip = &field;
    }

    if (!tip) {
        // The tip arrives a fraction of a second after its heading. Wait for
        // it rather than announcing the label alone; a real heading with no
        // body still gets said after two seconds.
        const std::wstring key = L"tips\x1f" + heading->text;
        if (g_pendingKey != key) {
            g_pendingKey = key;
            g_pendingAt = now + std::chrono::seconds(2);
            return true;
        }
        if (now < g_pendingAt || key == g_lastKey) return true;
        say({heading->text}, true);
        g_lastKey = key;
        return true;
    }

    const std::wstring key = L"tips\x1f" + heading->text + L"\x1f" + tip->text;
    if (key != g_pendingKey) {
        g_pendingKey = key;
        g_pendingAt = now + std::chrono::milliseconds(
                                 g_config.announceDelayMs < 500 ? 500 : g_config.announceDelayMs);
        return true;
    }
    if (now < g_pendingAt || key == g_lastKey) return true;
    say({heading->text, tip->text}, true);
    g_pendingTexts.clear();
    g_lastKey = key;
    return true;
}

// The Message Log list draws each notice's date and title in one field in
// the left column. The open notice's header sits at x~425 in the text-only
// detail panel; list rows are always in the list column.
bool messageLogRowField(const Field& field) {
    if (field.x < 250.0f || field.x > 400.0f) return false;
    if (field.y < 200.0f || field.y > 800.0f) return false;
    const std::wstring t = trim(field.text);
    return t.size() > 3 && t.front() == L'[' && t.find(L'\n') != std::wstring::npos;
}

bool messageLogBodyField(const Field& field) {
    if (field.x < 250.0f || field.x > 1700.0f) return false;
    if (field.y < 200.0f || field.y > 930.0f) return false;
    return trim(field.text).size() >= 8;
}

// The Message Log list marks the cursor by swapping the row's two normal
// background pieces for one highlight piece, so no field is gold or carries
// the usual list highlight. Read the selected notice, and read every detail
// panel in full, including bodies longer than the generic path takes.
bool handleMessageLog(const std::vector<Field>& shown, Clock::time_point now) {
    const Field* tab = nullptr;
    for (const auto& field : shown) {
        if (field.x < 600.0f || field.x > 800.0f) continue;
        if (field.y < 160.0f || field.y > 190.0f) continue;
        const std::wstring t = trim(field.text);
        if (t.empty() || t.size() > 40) continue;
        tab = &field;
        break;
    }
    std::vector<const Field*> rows;
    const Field* empty = nullptr;
    const Field* header = nullptr;
    std::vector<const Field*> bodies;
    // Some notices open a boxed dialog over the list instead of replacing it.
    // The box has its text at (520, 440) with the buttons along the bottom,
    // and its heading is hidden or drawn elsewhere, so the list row under the
    // cursor names it.
    std::vector<const Field*> dialogBodies;
    std::vector<const Field*> dialogButtons;
    std::vector<const Field*> dialogTitles;
    for (const auto& field : shown) {
        const std::wstring t = trim(field.text);
        if (t.empty()) continue;
        if (t == L"No entries found." && field.x < 500.0f &&
            field.y >= 200.0f && field.y <= 400.0f) {
            empty = &field;
            continue;
        }
        if (messageLogRowField(field)) {
            rows.push_back(&field);
            continue;
        }
        const bool bracketHeader = field.x >= 400.0f && field.x <= 520.0f &&
                                   field.y >= 180.0f && field.y <= 260.0f &&
                                   t.front() == L'[' &&
                                   t.find(L'\n') != std::wstring::npos;
        const bool titleBar = field.x >= 550.0f && field.x <= 1400.0f &&
                              field.y >= 90.0f && field.y <= 145.0f;
        if (bracketHeader || titleBar) {
            if (!header || bracketHeader) header = &field;
            continue;
        }
        if (field.x >= 480.0f && field.x <= 620.0f && field.y >= 400.0f &&
            field.y <= 500.0f && t.size() >= 8) {
            dialogBodies.push_back(&field);
        }
        const bool dialogButton = (t == L"Close" || t.rfind(L"View ", 0) == 0) &&
                                  field.x >= 400.0f && field.y >= 600.0f;
        if (dialogButton) {
            dialogButtons.push_back(&field);
            continue;
        }
        if (field.x >= 1400.0f && field.y >= 400.0f && field.y <= 500.0f &&
            t.size() < 60) {
            dialogTitles.push_back(&field);
            continue;
        }
        if (messageLogBodyField(field)) bodies.push_back(&field);
    }
    const bool dialog = header == nullptr && !dialogBodies.empty();
    const bool detail = header != nullptr || dialog || !bodies.empty();
    if (!tab || (rows.empty() && !empty && !detail)) {
        if (g_messageLogActive &&
            now - g_messageLogSeenAt <= std::chrono::milliseconds(1500)) {
            g_pendingTexts.clear();
            return true;
        }
        g_messageLogActive = false;
        g_messageLogKey.clear();
        g_messageLogLastKey.clear();
        g_messageLogTab.clear();
        g_messageLogAt = Clock::time_point::min();
        g_messageLogSeenAt = Clock::time_point::min();
        return false;
    }
    g_messageLogActive = true;
    g_messageLogSeenAt = now;
    g_pendingTexts.clear();
    const std::wstring tabText = spoken(tab->text);

    const Field* selected = nullptr;
    for (const Field* row : rows) {
        if (g_reader.messageLogRowSelected(*row)) {
            selected = row;
            break;
        }
    }

    if (detail) {
        if (!header && !dialog) return true;
        std::wstring body;
        for (const Field* field : (dialog ? dialogBodies : bodies)) {
            const std::wstring text = spoken(field->text);
            if (text.empty()) continue;
            if (!body.empty()) body += L" ";
            body += text;
        }
        std::wstring title;
        if (header) {
            title = spoken(header->text);
        } else if (selected) {
            title = spoken(selected->text);
        } else if (!dialogTitles.empty()) {
            title = spoken(dialogTitles.front()->text);
        }
        std::wstring buttonsLine;
        if (dialog) {
            std::vector<std::wstring> buttons;
            for (const Field* button : dialogButtons) {
                const std::wstring text = spoken(button->text);
                if (!text.empty()) buttons.push_back(text);
            }
            buttonsLine = join(buttons);
        }
        std::wstring key = L"msgdetail\x1f" + title;
        if (!body.empty()) key += L"\x1f" + body;
        if (!buttonsLine.empty()) key += L"\x1f" + buttonsLine;
        if (key != g_messageLogKey) {
            g_messageLogKey = key;
            g_messageLogAt = now + std::chrono::milliseconds(
                                     body.empty()
                                         ? 1500
                                         : std::max(300, g_config.announceDelayMs));
            return true;
        }
        if (now < g_messageLogAt || key == g_messageLogLastKey) return true;
        std::vector<std::wstring> lines;
        if (!title.empty()) lines.push_back(title);
        if (!body.empty()) lines.push_back(body);
        if (!buttonsLine.empty()) lines.push_back(buttonsLine);
        say(lines, true);
        g_messageLogLastKey = key;
        g_pendingTexts.clear();
        return true;
    }

    if (!selected && !empty) return true;
    const std::wstring key = selected
                                 ? L"msglist\x1f" + tabText + L"\x1f" + selected->text
                                 : L"msgempty\x1f" + tabText;
    if (key != g_messageLogKey) {
        g_messageLogKey = key;
        g_messageLogAt = now + std::chrono::milliseconds(g_config.announceDelayMs);
        return true;
    }
    if (now < g_messageLogAt || key == g_messageLogLastKey) return true;
    std::vector<std::wstring> lines;
    if (tabText != g_messageLogTab) lines.push_back(tabText);
    lines.push_back(selected ? selected->text : L"No entries found.");
    say(lines, true);
    g_messageLogLastKey = key;
    g_messageLogTab = tabText;
    g_pendingTexts.clear();
    return true;
}

// A policy body is one long block. Automatic narration says only its first
// screenful: one or two sentences up to about 420 characters, ending on a
// sentence boundary. Read All has the full text.
std::wstring policyExcerpt(const std::wstring& text) {
    const std::wstring t = spoken(text);
    if (t.empty()) return t;
    const size_t cap = 420;
    size_t end = 0;
    for (size_t i = 40; i < t.size() && i < cap; ++i) {
        if (t[i] != L'.' && t[i] != L'!' && t[i] != L'?') continue;
        size_t next = i + 1;
        while (next < t.size() && t[next] == L' ') ++next;
        const bool boundary =
            next == t.size() || iswupper(t[next]) || iswdigit(t[next]);
        if (!boundary) continue;
        if (next > cap) break;
        end = next;
        if (end >= 200) break;
    }
    if (end != 0) return trim(t.substr(0, end));
    if (t.size() <= cap) return t;
    size_t cut = t.rfind(L' ', cap);
    if (cut == std::wstring::npos || cut < 40) cut = cap;
    return trim(t.substr(0, cut));
}

void resetMainMenuBanner() {
    g_mainMenuFocus.clear();
    g_mainMenuFocusDesc.clear();
    g_mainMenuPendingKey.clear();
    g_mainMenuLastKey.clear();
    g_mainMenuAt = Clock::time_point::min();
    g_mainMenuActive = false;
    g_mainMenuSeenAt = Clock::time_point::min();
    g_mainMenuEntrySpoken = false;
}

// Two fields belong to the same panel when their chains meet within the
// panel's few levels above them.
bool sharesPanel(const Field& a, const Field& b) {
    const size_t limitA = std::min<size_t>(a.chain.size(), 6);
    const size_t limitB = std::min<size_t>(b.chain.size(), 6);
    for (size_t i = 1; i < limitA; ++i) {
        if (!a.chain[i]) continue;
        for (size_t j = 1; j < limitB; ++j) {
            if (a.chain[i] == b.chain[j]) return true;
        }
    }
    return false;
}

std::vector<std::vector<std::wstring>> noticeBlocks(const std::wstring& text) {
    std::vector<std::vector<std::wstring>> blocks;
    std::vector<std::wstring> block;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find_first_of(L"\r\n", start);
        if (end == std::wstring::npos) end = text.size();
        const std::wstring line = trim(text.substr(start, end - start));
        if (line.empty()) {
            if (!block.empty()) {
                blocks.push_back(block);
                block.clear();
            }
        } else {
            block.push_back(line);
        }
        if (end == text.size()) break;
        start = end + 1;
        if (start < text.size() && (text[start] == L'\r' || text[start] == L'\n') &&
            text[start] != text[end]) {
            ++start;
        }
    }
    if (!block.empty()) blocks.push_back(block);
    return blocks;
}

std::wstring joinAnd(const std::vector<std::wstring>& names) {
    if (names.empty()) return {};
    if (names.size() == 1) return names[0];
    std::wstring out;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i) out += (i + 1 == names.size() ? L" and " : L", ");
        out += names[i];
    }
    return out;
}

// The brief of a login notice: its title, each entry's name (once), whose
// costumes an Extra Battle offers, and its Close button. Deadlines and
// rewards stay in the text for Read All.
std::vector<std::wstring> noticeBrief(const std::wstring& title, const std::wstring& body,
                                      const std::wstring& closeText) {
    std::vector<std::wstring> lines;
    if (!title.empty()) lines.push_back(title);
    struct Entry {
        std::wstring name;
        std::vector<std::wstring> owners;
    };
    std::vector<Entry> entries;
    for (const auto& block : noticeBlocks(body)) {
        if (block.empty()) continue;
        const std::wstring name = spoken(block[0]);
        if (name.empty()) continue;
        Entry* entry = nullptr;
        for (auto& existing : entries) {
            if (existing.name == name) {
                entry = &existing;
                break;
            }
        }
        if (!entry) {
            entries.push_back({name, {}});
            entry = &entries.back();
        }
        for (size_t i = 1; i < block.size(); ++i) {
            if (block[i].rfind(L"Costume:", 0) != 0) continue;
            const std::wstring rest = trim(block[i].substr(8));
            const size_t colon = rest.find(L':');
            if (colon == std::wstring::npos) continue;
            const std::wstring owner = trim(rest.substr(0, colon));
            if (!owner.empty() &&
                std::find(entry->owners.begin(), entry->owners.end(), owner) ==
                    entry->owners.end()) {
                entry->owners.push_back(owner);
            }
        }
    }
    for (const auto& entry : entries) {
        lines.push_back(entry.name);
        if (!entry.owners.empty()) lines.push_back(L"For " + joinAnd(entry.owners));
    }
    if (entries.empty()) {
        std::wstring first = spoken(body);
        if (first.size() > 300) {
            const size_t cut = first.rfind(L' ', 300);
            first = first.substr(0, cut == std::wstring::npos ? 300 : cut);
        }
        if (!first.empty()) lines.push_back(first);
    }
    if (!closeText.empty()) lines.push_back(closeText);
    return lines;
}

// After a server login, two notice panels follow over the main menu. Each has
// a title drawn at zero alpha, one scrolling text of entries with DEADLINE
// lines, and one plain Close button. Read the brief once while the panel is up
// and hold the main menu behind it until it closes.
bool handleNoticeScreen(const std::vector<Field>& stageShown, Clock::time_point now) {
    const Field* list = nullptr;
    const Field* close = nullptr;
    for (const auto& field : stageShown) {
        if (field.text.find(L"DEADLINE:") == std::wstring::npos) continue;
        for (const auto& other : stageShown) {
            if (trim(other.text) != L"Close") continue;
            if (!sharesPanel(field, other)) continue;
            list = &field;
            close = &other;
            break;
        }
        if (list) break;
    }
    if (!list) {
        // The notice text can paint a poll before its Close button joins the
        // same panel. Keep its paragraph out of the generic path meanwhile.
        for (const auto& field : stageShown) {
            if (field.text.find(L"DEADLINE:") == std::wstring::npos) continue;
            if (field.y >= 400.0f && field.y <= 480.0f && field.x >= 400.0f &&
                field.x < 800.0f) {
                g_pendingTexts.clear();
                return true;
            }
        }
        if (g_noticeActive) {
            g_noticeActive = false;
            g_noticeKey.clear();
            g_noticeLastKey.clear();
            g_noticeAt = Clock::time_point::min();
            g_lastKey.clear();
            g_pendingKey.clear();
            g_pendingTexts.clear();
            resetMainMenuBanner();
        }
        return false;
    }
    g_noticeActive = true;
    resetMainMenuBanner();

    std::wstring title;
    const uintptr_t holder = list->chain.size() >= 2 ? list->chain[1] : 0;
    if (holder) {
        for (const auto& field : stageShown) {
            if (&field == list || &field == close) continue;
            if (std::find(field.chain.begin(), field.chain.end(), holder) ==
                field.chain.end()) {
                continue;
            }
            const std::wstring t = trim(field.text);
            if (t.empty() || t.size() > 80 || t.find_first_of(L"\r\n") != std::wstring::npos)
                continue;
            if (!worthAnnouncing(t)) continue;
            title = spoken(t);
            break;
        }
    }
    const std::vector<std::wstring> lines =
        noticeBrief(title, list->text, close ? trim(close->text) : std::wstring());
    if (lines.empty()) return true;
    const std::wstring key = join(lines);
    if (key != g_noticeKey) {
        g_noticeKey = key;
        g_noticeAt = now + std::chrono::milliseconds(
                               g_config.announceDelayMs < 500 ? 500 : g_config.announceDelayMs);
        return true;
    }
    if (now < g_noticeAt || key == g_noticeLastKey) return true;
    say(lines, true);
    g_noticeLastKey = key;
    g_pendingTexts.clear();
    return true;
}

// --- Battle Lounge waiting room -----------------------------------------
//
// The screen after a lounge opens has no gold text. Its player cards and
// private-slot boxes carry a highlight frame instead, the rules sit in a
// footer line of bracketed codes, and the cursor moves between the cards.
// The generic new-text path read this screen late and in pieces, or dropped
// it when more than four lines painted at once. Read the room as one summary
// on entry, then each card under the cursor, and announce players who join,
// leave, ready up or gain wins. The Sub Menu and prompts over the room keep
// the normal selection paths.

struct LoungeCard {
    uintptr_t container = 0;
    std::wstring name;
    std::wstring level;
    int wins = -1;
    std::wstring status;
    float x = 0.0f;
    float y = 0.0f;
};

struct LoungeRoom {
    uintptr_t listParent = 0;
    std::vector<LoungeCard> cards;
    int privateSlots = 0;
    std::wstring rulesRaw;
};

bool loungeRulesField(const Field& field) {
    if (field.x > 400.0f || field.y < 950.0f || field.y > 1060.0f) return false;
    const std::wstring t = trim(field.text);
    return t.rfind(L"Rule Settings [", 0) == 0 &&
           t.find(L"Hardware Settings [") != std::wstring::npos;
}

bool loungeWinsField(const std::wstring& text, int& wins) {
    const std::wstring t = trim(text);
    if (t.size() < 6) return false;
    if (t.compare(t.size() - 5, 5, L" WINS") != 0) return false;
    const std::wstring digits = trim(t.substr(0, t.size() - 5));
    if (digits.empty() || digits.size() > 6) return false;
    int value = 0;
    for (wchar_t c : digits) {
        if (!iswdigit(c)) return false;
        value = value * 10 + static_cast<int>(c - L'0');
    }
    wins = value;
    return true;
}

bool loungeLevelField(const std::wstring& text, std::wstring& level) {
    const std::wstring t = trim(text);
    if (t.size() < 4 || t.compare(0, 3, L"Lv.") != 0) return false;
    const std::wstring digits = t.substr(3);
    for (wchar_t c : digits) {
        if (!iswdigit(c)) return false;
    }
    level = digits;
    return true;
}

bool loungeStatusField(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t == L"STANDBY" || t == L"READY" || t == L"MENU";
}

// The Sub Menu over a card draws its items in a narrow column beside it.
bool loungeSubMenuItem(const Field& field) {
    if (field.x < 450.0f || field.x > 720.0f) return false;
    if (field.y < 180.0f || field.y > 560.0f) return false;
    if (field.gold()) return true;
    const std::wstring t = trim(field.text);
    if (t.empty() || t.size() > 40) return false;
    return t == L"Invite" || t == L"Go to Back of Queue" ||
           t == L"Change Battle Lounge settings" || t == L"Reset Win Count" ||
           t == L"Battle Settings" || t == L"Dismantle Battle Lounge" ||
           t == L"View Fighter Profiles";
}

// The card's win and level labels stay at the right of the card while the
// room is up, including while a Sub Menu or prompt sits over it.
bool loungeCardFieldsPresent(const std::vector<Field>& shown) {
    bool wins = false;
    bool level = false;
    for (const auto& field : shown) {
        if (field.x < 600.0f || field.x >= 950.0f) continue;
        if (field.y < 40.0f || field.y >= 470.0f) continue;
        int w = 0;
        std::wstring lv;
        if (loungeWinsField(field.text, w)) wins = true;
        if (loungeLevelField(field.text, lv)) level = true;
    }
    return wins && level;
}

// Fill the room from the screen. The rules footer is the room's marker. The
// cards and private-slot boxes are sibling containers of one list; their
// fields share the list as a common ancestor three levels up.
bool loungeRoomFrom(const std::vector<Field>& shown, LoungeRoom& room) {
    const Field* rules = nullptr;
    for (const auto& field : shown) {
        if (loungeRulesField(field)) {
            rules = &field;
            break;
        }
    }
    if (!rules) return false;
    room.rulesRaw = trim(rules->text);

    uintptr_t listParent = 0;
    for (const auto& field : shown) {
        int w = 0;
        std::wstring lv;
        if (!loungeWinsField(field.text, w) && !loungeLevelField(field.text, lv)) continue;
        if (field.chain.size() > 3) {
            listParent = field.chain[3];
            break;
        }
    }
    if (!listParent) {
        for (const auto& field : shown) {
            if (trim(field.text) != L"Private Slots") continue;
            if (field.chain.size() > 3) {
                listParent = field.chain[3];
                break;
            }
        }
    }
    room.listParent = listParent;
    if (!listParent) return true;

    std::map<uintptr_t, std::vector<const Field*>> groups;
    for (const auto& field : shown) {
        if (field.chain.size() > 3 && field.chain[3] == listParent) {
            groups[field.chain[2]].push_back(&field);
        }
    }
    for (const auto& [container, fields] : groups) {
        LoungeCard card;
        card.container = container;
        bool hasName = false;
        bool privateSlot = false;
        for (const Field* field : fields) {
            int w = 0;
            std::wstring lv;
            if (loungeWinsField(field->text, w)) {
                card.wins = w;
                continue;
            }
            if (loungeLevelField(field->text, lv)) {
                card.level = lv;
                continue;
            }
            const std::wstring t = trim(field->text);
            if (t == L"Private Slots") {
                privateSlot = true;
                continue;
            }
            if (loungeStatusField(t)) {
                if (card.status.empty()) card.status = t;
                continue;
            }
            if (!hasName && field->x >= 250.0f && field->x < 700.0f) {
                card.name = t;
                card.x = field->x;
                card.y = field->y;
                hasName = true;
            }
        }
        if (privateSlot && !hasName) {
            ++room.privateSlots;
        } else if (hasName && (card.wins >= 0 || !card.level.empty() || !card.status.empty())) {
            room.cards.push_back(card);
        }
    }
    std::sort(room.cards.begin(), room.cards.end(), [](const LoungeCard& a, const LoungeCard& b) {
        if (a.y != b.y) return a.y < b.y;
        return a.x < b.x;
    });
    return true;
}

std::wstring loungeBracket(const std::wstring& raw, const wchar_t* label) {
    const std::wstring key = std::wstring(label) + L" [";
    const size_t at = raw.find(key);
    if (at == std::wstring::npos) return {};
    const size_t start = at + key.size();
    const size_t end = raw.find(L']', start);
    if (end == std::wstring::npos) return {};
    return trim(raw.substr(start, end - start));
}

std::wstring loungeLower(std::wstring text) {
    for (wchar_t& c : text) c = static_cast<wchar_t>(towlower(c));
    return text;
}

bool loungeDashes(const std::wstring& text) {
    for (wchar_t c : text) {
        if (c != L'-' && c != L' ' && c != L'\u2014') return false;
    }
    return true;
}

std::wstring loungeWinsWords(int wins) {
    return std::to_wstring(wins) + (wins == 1 ? L" win" : L" wins");
}

std::wstring loungeStatusWords(const std::wstring& status) {
    if (status == L"STANDBY") return L"Standby";
    if (status == L"READY") return L"Ready";
    if (status == L"MENU") return L"In menu";
    if (status.empty()) return {};
    std::wstring out = loungeLower(status);
    out[0] = static_cast<wchar_t>(towupper(out[0]));
    return out;
}

std::wstring loungeRulesLine(const std::wstring& raw) {
    std::wstring out;
    auto add = [&out](const std::wstring& part) {
        if (part.empty()) return;
        if (!out.empty()) out += L' ';
        out += part;
    };
    const std::wstring rule = loungeBracket(raw, L"Rule Settings");
    if (!rule.empty()) {
        std::wstring body;
        size_t start = 0;
        while (start <= rule.size()) {
            const size_t slash = rule.find(L'/', start);
            const std::wstring part = trim(rule.substr(
                start, slash == std::wstring::npos ? std::wstring::npos : slash - start));
            std::wstring words;
            if (part.size() >= 2 && (part[0] == L'R' || part[0] == L'r')) {
                bool digits = true;
                for (size_t i = 1; i < part.size(); ++i) {
                    if (!iswdigit(part[i])) digits = false;
                }
                if (digits) {
                    const std::wstring n = part.substr(1);
                    words = n + (n == L"1" ? L" round" : L" rounds");
                }
            }
            if (words.empty()) {
                const std::wstring low = loungeLower(part);
                const size_t sec = low.find(L"sec");
                if (sec != std::wstring::npos && sec > 0 && trim(low.substr(sec)) == L"sec") {
                    const std::wstring n = trim(low.substr(0, sec));
                    bool digits = !n.empty();
                    for (wchar_t c : n) {
                        if (!iswdigit(c)) digits = false;
                    }
                    if (digits) words = n + (n == L"1" ? L" second" : L" seconds");
                }
            }
            if (words.empty()) {
                const std::wstring low = loungeLower(part);
                if (low.rfind(L"first to ", 0) == 0) words = low;
            }
            if (words.empty()) words = part;
            if (!body.empty()) body += L", ";
            body += words;
            if (slash == std::wstring::npos) break;
            start = slash + 1;
        }
        if (!body.empty()) add(L"Rule settings: " + body + L".");
    }
    const std::wstring hardware = loungeBracket(raw, L"Hardware Settings");
    if (!hardware.empty()) add(L"Hardware settings: " + loungeLower(hardware) + L".");
    const std::wstring characters = loungeBracket(raw, L"Character Select");
    if (!characters.empty()) add(L"Character select: " + loungeLower(characters) + L".");
    const std::wstring password = loungeBracket(raw, L"Password");
    if (!password.empty()) {
        if (password == L"None" || loungeDashes(password)) {
            add(L"No password.");
        } else {
            std::wstring spaced;
            for (wchar_t c : password) {
                if (iswspace(c)) continue;
                if (!spaced.empty()) spaced += L' ';
                spaced += c;
            }
            add(L"Password: " + spaced + L".");
        }
    }
    const std::wstring comment = loungeBracket(raw, L"Comment");
    if (!comment.empty()) {
        if (comment == L"None" || loungeDashes(comment)) {
            add(L"No comment.");
        } else {
            add(L"Comment: " + comment + L".");
        }
    }
    const std::wstring connection = loungeBracket(raw, L"Connection Restrictions");
    if (!connection.empty()) {
        const std::wstring low = loungeLower(connection);
        if (low == L"none") {
            add(L"No connection restrictions.");
        } else {
            std::wstring value;
            for (wchar_t c : low) {
                if (c == L'-') value += L" to ";
                else value += c;
            }
            add(L"Connection restrictions: " + value + L".");
        }
    }
    return out;
}

std::wstring loungeCardLine(const LoungeCard& card) {
    std::wstring out = card.name;
    if (!card.level.empty()) out += L". Level " + card.level;
    if (card.wins >= 0) out += L". " + loungeWinsWords(card.wins);
    if (!card.status.empty()) out += L". " + loungeStatusWords(card.status);
    out += L".";
    return out;
}

std::vector<std::wstring> loungeSummary(const LoungeRoom& room) {
    std::vector<std::wstring> lines;
    lines.push_back(L"Battle Lounge.");
    for (const auto& card : room.cards) lines.push_back(loungeCardLine(card));
    if (room.privateSlots > 0) {
        lines.push_back(std::to_wstring(room.privateSlots) +
                        (room.privateSlots == 1 ? L" private slot." : L" private slots."));
    }
    const std::wstring rules = loungeRulesLine(room.rulesRaw);
    if (!rules.empty()) lines.push_back(rules);
    lines.push_back(L"Sub Menu. Chat.");
    return lines;
}

std::wstring loungeRoomKey(const LoungeRoom& room) {
    std::wstring key = room.rulesRaw;
    for (const auto& card : room.cards) {
        key += L"\x1f" + card.name + L"|" + card.level + L"|" +
               std::to_wstring(card.wins) + L"|" + card.status + L"|" +
               std::to_wstring(static_cast<int>(card.container));
    }
    return key;
}

std::vector<std::wstring> loungeChanges(const LoungeRoom& room) {
    std::vector<std::wstring> lines;
    for (const auto& card : room.cards) {
        const LoungeCard* old = nullptr;
        for (const auto& prev : g_loungeCards) {
            if (prev.name == card.name) {
                old = &prev;
                break;
            }
        }
        if (!old) {
            std::wstring line = card.name + L" joined.";
            if (!card.level.empty()) line += L" Level " + card.level + L".";
            if (card.wins >= 0) line += L" " + loungeWinsWords(card.wins) + L".";
            if (!card.status.empty()) line += L" " + loungeStatusWords(card.status) + L".";
            lines.push_back(line);
            continue;
        }
        if (card.status != old->status && !card.status.empty() && !old->status.empty() &&
            card.status != L"MENU" && old->status != L"MENU") {
            if (card.status == L"READY") lines.push_back(card.name + L" is ready.");
            else if (card.status == L"STANDBY") lines.push_back(card.name + L" is on standby.");
            else lines.push_back(card.name + L" is " + loungeStatusWords(card.status) + L".");
        }
        if (card.wins >= 0 && old->wins >= 0 && card.wins != old->wins) {
            lines.push_back(card.name + L" now has " + loungeWinsWords(card.wins) + L".");
        }
    }
    for (const auto& prev : g_loungeCards) {
        bool still = false;
        for (const auto& card : room.cards) {
            if (card.name == prev.name) {
                still = true;
                break;
            }
        }
        if (!still) lines.push_back(prev.name + L" left.");
    }
    return lines;
}

bool loungeOnlyRoomFields(const std::vector<Field>& shown, const LoungeRoom& room) {
    for (const auto& field : shown) {
        if (loungeRulesField(field)) continue;
        if (room.listParent && field.chain.size() > 3 &&
            field.chain[3] == room.listParent) {
            continue;
        }
        const std::wstring t = trim(field.text);
        if (field.x >= 1400.0f && field.y >= 900.0f &&
            (t == L"Sub Menu" || t == L"Chat")) {
            continue;
        }
        if (field.y >= 930.0f && field.y < 960.0f && field.x >= 100.0f && field.x < 400.0f &&
            (t == L"Top User" || t == L"All User" || t == L"Active User")) {
            continue;
        }
        if (field.y >= 930.0f && field.y < 960.0f && field.x >= 700.0f && field.x < 950.0f &&
            (t == L"Fight Request OFF" || t == L"Fight Request ON")) {
            continue;
        }
        return false;
    }
    return true;
}

std::wstring loungeFocusId(const LoungeRoom& room, const std::vector<Field>& shown,
                           std::wstring& line) {
    for (const auto& field : shown) {
        if (!field.listSelected) continue;
        if (field.chain.size() > 2) {
            for (const auto& card : room.cards) {
                if (field.chain[2] == card.container) {
                    line = loungeCardLine(card);
                    return L"card:" + card.name;
                }
            }
        }
        const std::wstring t = trim(field.text);
        if (t.empty()) continue;
        line = t == L"Private Slots" ? L"Private slot." : t;
        return L"slot:" + std::to_wstring(static_cast<int>(field.y)) + L":" + t;
    }
    return {};
}

void resetLounge() {
    g_loungeActive = false;
    g_loungeEntrySpoken = false;
    g_loungePendingKey.clear();
    g_loungePendingAt = Clock::time_point::min();
    g_loungeStateKey.clear();
    g_loungeCards.clear();
    g_loungePrivateSlots = 0;
    g_loungePendingFocus.clear();
    g_loungeFocusAt = Clock::time_point::min();
    g_loungeLastFocus.clear();
}

bool handleBattleLoungeRoom(std::vector<Field>& shown, Clock::time_point now) {
    LoungeRoom room;
    const bool hasFooter = loungeRoomFrom(shown, room);
    bool subMenu = false;
    for (const auto& field : shown) {
        if (loungeSubMenuItem(field)) {
            subMenu = true;
            break;
        }
    }
    const bool roomLike = hasFooter || subMenu || loungeCardFieldsPresent(shown);
    if (!roomLike) {
        if (g_loungeActive && g_loungeSeenAt != Clock::time_point::min() &&
            now - g_loungeSeenAt > std::chrono::milliseconds(1500)) {
            resetLounge();
        }
        return false;
    }
    g_loungeSeenAt = now;
    if (!g_loungeActive) {
        g_loungeActive = true;
        g_loungeEntrySpoken = false;
        g_loungePendingKey.clear();
        g_loungeStateKey.clear();
        g_loungeCards.clear();
        g_loungePrivateSlots = 0;
        g_loungePendingFocus.clear();
        g_loungeLastFocus.clear();
    }
    bool chosen = false;
    bool gold = false;
    for (const auto& field : shown) {
        if (field.chosen) chosen = true;
        if (field.gold()) gold = true;
    }
    // A prompt over the room, or the Sub Menu itself, keeps the normal paths.
    if (!hasFooter || subMenu || chosen || gold) return false;
    if (room.listParent && !loungeOnlyRoomFields(shown, room)) return false;

    g_reader.markListFocus(shown);
    g_pendingTexts.clear();
    g_lastFooter = room.rulesRaw;
    g_lastKey.clear();
    g_pendingKey.clear();
    const std::wstring key = loungeRoomKey(room);

    if (!g_loungeEntrySpoken) {
        // Wait for the cards to paint. A room whose cards stay missing still
        // reads its rules after five seconds.
        const std::wstring waiting = L"waitcards";
        if (room.cards.empty()) {
            if (g_loungePendingKey != waiting) {
                g_loungePendingKey = waiting;
                g_loungePendingAt = now + std::chrono::seconds(5);
                return true;
            }
            if (now < g_loungePendingAt) return true;
        } else if (key != g_loungePendingKey) {
            g_loungePendingKey = key;
            g_loungePendingAt = now + std::chrono::milliseconds(600);
            return true;
        } else if (now < g_loungePendingAt) {
            return true;
        }
        const std::vector<std::wstring> lines = loungeSummary(room);
        say(lines, true);
        logLine(L"lounge: entry " + join(lines));
        g_loungeEntrySpoken = true;
        g_loungeStateKey = key;
        g_loungeCards = room.cards;
        g_loungePrivateSlots = room.privateSlots;
        g_loungePendingKey.clear();
        g_loungeSpokenAt = now;
        std::wstring line;
        g_loungeLastFocus = loungeFocusId(room, shown, line);
        g_loungePendingFocus.clear();
        return true;
    }

    if (key != g_loungeStateKey) {
        // A card that repaints without all its labels is not a departure.
        if (room.cards.empty() && !g_loungeCards.empty()) return true;
        if (key != g_loungePendingKey) {
            g_loungePendingKey = key;
            g_loungePendingAt = now + std::chrono::milliseconds(500);
            return true;
        }
        if (now < g_loungePendingAt) return true;
        const std::vector<std::wstring> changes = loungeChanges(room);
        g_loungeStateKey = key;
        g_loungeCards = room.cards;
        g_loungePrivateSlots = room.privateSlots;
        g_loungePendingKey.clear();
        if (!changes.empty()) {
            say(changes, true);
            logLine(L"lounge: change " + join(changes));
            g_loungeSpokenAt = now;
        }
        return true;
    }

    std::wstring focusLine;
    const std::wstring focus = loungeFocusId(room, shown, focusLine);
    if (!focus.empty() && focus != g_loungeLastFocus) {
        if (focus != g_loungePendingFocus) {
            g_loungePendingFocus = focus;
            g_loungeFocusAt = now + std::chrono::milliseconds(
                                       g_config.announceDelayMs < 30 ? 30
                                                                      : g_config.announceDelayMs);
            return true;
        }
        if (now < g_loungeFocusAt) return true;
        if (!focusLine.empty()) say({focusLine}, true);
        g_loungeLastFocus = focus;
        g_loungePendingFocus.clear();
        g_loungeSpokenAt = now;
        return true;
    }
    if (focus == g_loungeLastFocus) g_loungePendingFocus.clear();
    return true;
}

// --- Capcom Fighters Network tab bar -------------------------------------
//
// CFN's main menu is a horizontal row of icon tabs. Only the selected tab's
// label is drawn, in a fixed slot above the icons, and the bottom line
// describes it. The row has no gold text, so the generic new-text path took
// each move for a prompt: it held it 500 ms, and quick moves piled old names
// into one late line or said nothing when the cursor came back. Read a tab
// change like a menu selection and keep the label out of the generic queue.

bool cfnTabName(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t == L"Favorites" || t == L"Replays" || t == L"Rival Search" ||
           t == L"Replay Search" || t == L"Ranking" || t == L"Tournament" ||
           t == L"Pending CFN Friend Requests" || t == L"Blacklist";
}

bool cfnTabLabel(const Field& field) {
    if (field.x > 200.0f || field.y < 660.0f || field.y > 790.0f) return false;
    return cfnTabName(field.text);
}

// The bar also shows the Sub Menu hint on the right and a description line
// along the bottom; both tell it apart from another list item named so.
bool cfnBarOnScreen(const std::vector<Field>& shown) {
    bool tab = false;
    for (const auto& field : shown) {
        if (cfnTabLabel(field)) {
            tab = true;
            break;
        }
    }
    if (!tab) return false;
    for (const auto& field : shown) {
        const std::wstring t = trim(field.text);
        if (field.y >= 900.0f && field.x >= 1200.0f && t == L"Sub Menu") return true;
        if (field.y >= 960.0f && field.x >= 100.0f && field.x < 400.0f &&
            field.text.size() >= 12) {
            return true;
        }
    }
    return false;
}

void resetCfnTabs() {
    g_cfnTabActive = false;
    g_cfnSeenAt = Clock::time_point::min();
    g_cfnTabCurrent.clear();
}

bool handleCfnTabs(const std::vector<Field>& shown, Clock::time_point now) {
    if (!cfnBarOnScreen(shown)) {
        if (g_cfnTabActive && g_cfnSeenAt != Clock::time_point::min() &&
            now - g_cfnSeenAt > std::chrono::milliseconds(1500)) {
            resetCfnTabs();
        }
        return false;
    }
    g_cfnTabActive = true;
    g_cfnSeenAt = now;
    std::wstring name;
    for (const auto& field : shown) {
        if (cfnTabLabel(field)) {
            name = trim(field.text);
            break;
        }
    }
    if (name.empty()) return false;
    // Speak the first time the new label is seen. A wait for a second poll
    // would drop quick presses: one read on this screen can take longer than
    // the poll interval.
    if (name != g_cfnTabCurrent) {
        const bool move = !g_cfnTabCurrent.empty();
        g_cfnTabCurrent = name;
        // A cursor move makes the old tab's queued text stale. The first
        // label of a screen keeps what was queued while the screen painted,
        // such as the timeline line under the tabs.
        if (move) g_pendingTexts.clear();
        say({name}, true);
        logLine(L"cfn tab: " + name);
    }
    return false;
}

bool mainMenuItemName(const std::wstring& text) {
    std::wstring t = trim(text);
    for (wchar_t& c : t) c = static_cast<wchar_t>(towupper(c));
    static const wchar_t* kNames[] = {
        L"ARCADE",        L"STORY",        L"VERSUS",  L"CHALLENGES",
        L"TRAINING",      L"BATTLE SETTINGS", L"CFN",  L"SHOP",
        L"BATTLE LOUNGE", L"RANKED MATCH", L"CASUAL MATCH", L"OPTIONS",
        L"GALLERY",       L"MESSAGE LOG",  L"LOGIN",   L"EXIT",
    };
    for (const wchar_t* name : kNames) {
        if (t == name) return true;
    }
    return false;
}

bool mainMenuBannerField(const Field& field) {
    return std::fabs(field.y - 452.0f) <= 3.0f && field.x >= 500.0f && field.x < 1100.0f;
}

bool mainMenuDescriptionField(const Field& field) {
    return field.x >= 80.0f && field.x < 220.0f && field.y >= 960.0f && field.y < 1040.0f;
}

// An advert title in the banner or its date line along the top. Neither is a
// menu move, and the rotating adverts must never be spoken.
bool mainMenuAdvertField(const Field& field) {
    const std::wstring t = trim(field.text);
    if (t.empty()) return false;
    if (mainMenuBannerField(field)) return !mainMenuItemName(t);
    if (std::fabs(field.y - 191.0f) <= 4.0f) return true;
    return false;
}

// Keep the main menu visit across repaints, and start a fresh one after a real
// absence so the entry line is said again when returning to the menu.
void noteMainMenu(const std::vector<Field>& shown, Clock::time_point now) {
    if (isMainMenu(shown)) {
        if (!g_mainMenuActive) {
            g_mainMenuActive = true;
            g_mainMenuFocus.clear();
            g_mainMenuFocusDesc.clear();
            g_mainMenuPendingKey.clear();
            g_mainMenuLastKey.clear();
            g_mainMenuAt = Clock::time_point::min();
            g_mainMenuEntrySpoken = false;
        }
        g_mainMenuSeenAt = now;
    } else if (g_mainMenuActive &&
               now - g_mainMenuSeenAt > std::chrono::milliseconds(1500)) {
        resetMainMenuBanner();
    }
}

// The main menu's cursor can start on the advert banner (after the login
// notices close) or on the icon row, where no mode is gold. Only a real mode
// or icon name with its description is spoken; an advert and its rotating
// date and description are never read. The top icon in that row (the
// megaphone, which opens the Information section) shows only adverts in the
// banner, so it has no name of its own in the field; it is read as
// "Information" instead. Say "Main menu." once on entry when an advert is
// what the banner shows.
bool handleMainMenuBanner(const std::vector<Field>& shown, Clock::time_point now) {
    if (!isMainMenu(shown)) return false;
    if (!g_mainMenuActive) noteMainMenu(shown, now);
    const Field* banner = nullptr;
    const Field* description = nullptr;
    for (const auto& field : shown) {
        const std::wstring t = trim(field.text);
        if (t.empty() || !worthAnnouncing(t)) continue;
        if (mainMenuBannerField(field)) {
            if (!banner || t.size() > trim(banner->text).size()) banner = &field;
        } else if (mainMenuDescriptionField(field)) {
            if (!description) description = &field;
        }
    }
    if (!banner) return true;
    const std::wstring bannerText = spoken(banner->text);
    const std::wstring descText = description ? spoken(description->text) : L"";
    if (g_config.logFields) {
        static std::wstring loggedBanner;
        const std::wstring sig = bannerText + L" | " + descText;
        if (sig != loggedBanner) {
            loggedBanner = sig;
            logLine(L"main menu banner: " + sig);
        }
    }
    // There is no gold row here. Clear the selection key so a mode row can be
    // read again when the cursor comes back to it from the icon column.
    g_lastKey.clear();
    const int settleMs = g_config.announceDelayMs;
    if (mainMenuItemName(bannerText)) {
        const std::wstring key = bannerText + L"\x1f" + descText;
        if (key != g_mainMenuPendingKey) {
            g_mainMenuPendingKey = key;
            g_mainMenuAt = now + std::chrono::milliseconds(settleMs);
            g_lastFooter.clear();
            g_lastSpokenSelection.clear();
            g_survivalCard = false;
            return true;
        }
        if (now < g_mainMenuAt) return true;
        if (bannerText == g_mainMenuFocus && key == g_mainMenuLastKey) {
            g_mainMenuEntrySpoken = true;
            return true;
        }
        std::vector<std::wstring> lines{bannerText};
        if (!descText.empty()) lines.push_back(descText);
        if (!recentlySaid(lines)) say(lines, true);
        g_mainMenuFocus = bannerText;
        g_mainMenuFocusDesc = descText;
        g_mainMenuLastKey = key;
        g_mainMenuEntrySpoken = true;
        g_lastFooter = descText;
        g_lastSpokenSelection = bannerText;
        g_survivalCard = false;
        g_pendingTexts.clear();
        return true;
    }
    // The banner shows an advert. While a named icon stays under the cursor,
    // its name is replaced by rotating adverts and the description stays the
    // same. That is not a move to Information.
    if (!g_mainMenuFocus.empty() && g_mainMenuFocus != L"Information" &&
        descText == g_mainMenuFocusDesc) {
        return true;
    }
    if (g_mainMenuFocus == L"Information") {
        // Sitting on the Information icon: its adverts keep rotating, so do
        // not say it again until the cursor leaves and comes back.
        return true;
    }
    if (!g_mainMenuEntrySpoken) {
        g_mainMenuEntrySpoken = true;
        std::vector<std::wstring> entry{L"Main menu."};
        entry.push_back(L"Information.");
        say(entry, true);
        g_pendingTexts.clear();
        g_mainMenuFocus = L"Information";
        g_mainMenuFocusDesc = descText;
        g_mainMenuPendingKey.clear();
        g_mainMenuLastKey.clear();
        g_lastFooter.clear();
        g_lastSpokenSelection.clear();
        g_survivalCard = false;
        return true;
    }
    // Reached from a mode or a named icon: the advert banner with no name is
    // the Information icon. Wait for its description to settle before saying
    // so, in case another icon's name is about to paint.
    const std::wstring key = L"Information\x1f" + descText;
    if (key != g_mainMenuPendingKey) {
        g_mainMenuPendingKey = key;
        g_mainMenuAt = now + std::chrono::milliseconds(settleMs);
        g_lastFooter.clear();
        g_lastSpokenSelection.clear();
        g_survivalCard = false;
        return true;
    }
    if (now < g_mainMenuAt) return true;
    say({L"Information."}, true);
    g_mainMenuFocus = L"Information";
    g_mainMenuFocusDesc = descText;
    g_mainMenuLastKey = key;
    g_lastFooter.clear();
    g_lastSpokenSelection = L"Information";
    g_survivalCard = false;
    g_pendingTexts.clear();
    return true;
}

// The privacy policy's body is the same long text field that was already on
// the EULA screen, so it never looks new and was only read when a button took
// focus. Read its first paragraph on entry instead, then leave the buttons to
// the normal focus path; g_lastQuestion keeps the body from being repeated as
// their prompt.
bool handlePrivacyPolicy(const std::vector<Field>& shown, Clock::time_point now) {
    if (!privacyPolicyScreen(shown)) {
        // A repaint can drop the title or buttons for a poll. Only a screen
        // that is really gone should allow the body to be read again.
        if (g_privacyAnnounced && g_privacyLastSeen != Clock::time_point::min() &&
            now - g_privacyLastSeen > std::chrono::seconds(1)) {
            g_privacyAnnounced = false;
            g_privacyLastSeen = Clock::time_point::min();
        }
        return false;
    }
    g_privacyLastSeen = now;
    if (g_privacyAnnounced) return false;

    const Field* body = nullptr;
    std::wstring title;
    std::vector<std::wstring> buttons;
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        if (field.text.size() > 400) {
            if (!body || field.text.size() > body->text.size()) body = &field;
            continue;
        }
        if (text == L"Privacy Policy") {
            title = text;
        } else if (text == L"I Agree" || text == L"I Disagree" ||
                   text == L"View Privacy Policy") {
            if (std::find(buttons.begin(), buttons.end(), text) == buttons.end()) {
                buttons.push_back(text);
            }
        }
    }
    if (!body) return false;

    const std::wstring key = L"privacy\x1f" + body->text;
    if (key != g_pendingKey) {
        g_pendingKey = key;
        g_pendingAt = now + std::chrono::milliseconds(
                                 g_config.announceDelayMs < 500 ? 500
                                                               : g_config.announceDelayMs);
        return true;
    }
    if (now < g_pendingAt) return true;

    std::vector<std::wstring> lines;
    if (!title.empty()) lines.push_back(title);
    lines.push_back(policyExcerpt(body->text));
    for (const auto& text : buttons) lines.push_back(text);
    say(lines, true);
    g_lastQuestion = join({body->text});
    g_pendingTexts.clear();
    // These fields were just read; only a genuinely new prompt over this
    // screen should go through the new-text path.
    for (const auto& field : shown) g_previousShown.insert(keyFor(field));
    g_privacyAnnounced = true;
    return true;
}

// The match result screen gives each side a column: the side's name, WIN or
// LOSE, Wins and Win Streak, and below them both fighters and the win ratio.
// Reading the columns as new screen text produced a contradiction after a
// loss ("RESULT. PLAYER 1. WIN", the loser's name joined with the winner's
// mark); filtering them by alpha made the screen read only when that alpha
// happened to be non-zero. Read the columns as one summary instead, once they
// are complete, and keep their raw labels out of the generic text path.
bool resultHeading(const std::wstring& text) {
    return trim(text) == L"RESULT";
}

bool resultOutcome(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t == L"WIN" || t == L"LOSE";
}

bool resultLabel(const std::wstring& text) {
    const std::wstring t = trim(text);
    return resultHeading(t) || resultOutcome(t) || t == L"PLAYER 1" || t == L"PLAYER 2" ||
           t == L"CPU" || t == L"DRAW" || t == L"Wins" || t == L"Win Streak" ||
           t == L"Win Ratio";
}

// The side names are labels in the raw text path but the names the summary
// pairs with each column.
bool resultSideName(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t == L"PLAYER 1" || t == L"PLAYER 2" || t == L"CPU" || t == L"YOU";
}

bool resultHeadingVisible(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (resultHeading(field.text)) return true;
    }
    return false;
}

// Survival's result screen has no WIN or LOSE column. Down the left it puts
// SURVIVAL with the course difficulty under it, STAGES CLEARED, CLEAR TIME
// when the run was finished, and SCORE with NEW for a record. The generic
// result path clears its text every poll while it waits for an outcome that
// never comes, so this screen needs its own summary.
bool survivalResultScreen(const std::vector<Field>& shown) {
    bool heading = false;
    bool survival = false;
    bool stages = false;
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        if (resultHeading(text)) heading = true;
        if (text == L"SURVIVAL") survival = true;
        if (text == L"STAGES CLEARED") stages = true;
    }
    return heading && survival && stages;
}

// The values under a label in the result screen's left column.
std::vector<const Field*> survivalValuesUnder(const std::vector<Field>& shown,
                                              const std::wstring& label) {
    const Field* anchor = nullptr;
    for (const auto& field : shown) {
        if (field.x >= 700.0f || trim(field.text) != label) continue;
        anchor = &field;
        break;
    }
    std::vector<const Field*> values;
    if (!anchor) return values;
    for (const auto& field : shown) {
        if (field.x >= 700.0f) continue;
        const float below = field.y - anchor->y;
        if (below <= 0.0f || below > 60.0f) continue;
        if (trim(field.text).empty()) continue;
        values.push_back(&field);
    }
    std::sort(values.begin(), values.end(), [](const Field* a, const Field* b) {
        if (a->y != b->y) return a->y < b->y;
        return a->x < b->x;
    });
    return values;
}

// "0:01'03''650" as "1 minute 3.650 seconds". False for the dashes shown when
// a run was not finished.
bool survivalTimeWords(const std::wstring& text, std::wstring& words) {
    const std::wstring t = trim(text);
    const size_t colon = t.find(L':');
    if (colon == 0 || colon == std::wstring::npos) return false;
    const size_t quote = t.find(L'\'', colon + 1);
    const size_t doubleQuote =
        quote == std::wstring::npos ? std::wstring::npos : t.find(L"''", quote + 1);
    if (quote == std::wstring::npos || doubleQuote == std::wstring::npos) return false;
    const std::wstring hoursText = t.substr(0, colon);
    const std::wstring minutesText = t.substr(colon + 1, quote - colon - 1);
    const std::wstring secondsText = t.substr(quote + 1, doubleQuote - quote - 1);
    const std::wstring fraction = t.substr(doubleQuote + 2);
    if (hoursText.size() > 3 || minutesText.size() != 2 || secondsText.size() != 2 ||
        fraction.empty()) {
        return false;
    }
    for (wchar_t c : hoursText) {
        if (!iswdigit(c)) return false;
    }
    for (wchar_t c : minutesText) {
        if (!iswdigit(c)) return false;
    }
    for (wchar_t c : secondsText) {
        if (!iswdigit(c)) return false;
    }
    for (wchar_t c : fraction) {
        if (!iswdigit(c)) return false;
    }
    auto number = [](const std::wstring& s) {
        int value = 0;
        for (wchar_t c : s) value = value * 10 + (c - L'0');
        return value;
    };
    const int hours = number(hoursText);
    const int minutes = number(minutesText);
    const int seconds = number(secondsText);
    words.clear();
    if (hours > 0) {
        words = std::to_wstring(hours) + (hours == 1 ? L" hour" : L" hours");
    }
    if (minutes > 0) {
        if (!words.empty()) words += L" ";
        words += std::to_wstring(minutes) + (minutes == 1 ? L" minute" : L" minutes");
    }
    if (!words.empty()) words += L" ";
    words += std::to_wstring(seconds) + L"." + fraction + L" seconds";
    return true;
}

void readSurvivalResult(const std::vector<Field>& shown, std::wstring& line) {
    line.clear();
    if (!survivalResultScreen(shown)) return;
    const auto stages = survivalValuesUnder(shown, L"STAGES CLEARED");
    const auto score = survivalValuesUnder(shown, L"SCORE");
    if (stages.empty() || score.empty()) return;

    std::vector<std::wstring> parts;
    std::wstring first = L"Survival result";
    const auto difficulty = survivalValuesUnder(shown, L"SURVIVAL");
    if (!difficulty.empty()) first += L", " + spoken(difficulty.front()->text);
    parts.push_back(first);
    parts.push_back(L"Stages cleared " + spoken(stages.front()->text));

    std::wstring time;
    for (const Field* value : survivalValuesUnder(shown, L"CLEAR TIME")) {
        if (survivalTimeWords(value->text, time)) break;
        time.clear();
    }
    if (!time.empty()) parts.push_back(L"Clear time " + time);

    bool record = false;
    for (const auto& field : shown) {
        if (field.x >= 700.0f) continue;
        if (trim(field.text) == L"NEW") {
            record = true;
            break;
        }
    }
    std::wstring scoreText;
    for (const Field* value : score) {
        const std::wstring text = spoken(value->text);
        if (text.empty() || text == L"NEW") continue;
        scoreText = text;
        break;
    }
    if (!scoreText.empty()) {
        parts.push_back(L"Score " + scoreText + (record ? L", a new record" : L""));
    }
    for (const auto& field : shown) {
        if (trim(field.text).rfind(L"Press any button", 0) == 0) {
            parts.push_back(L"Press any button");
            break;
        }
    }
    line = join(parts) + L".";
}

bool resultNumber(const std::wstring& text) {
    const std::wstring t = trim(text);
    bool digit = false;
    for (wchar_t c : t) {
        if (iswdigit(c)) {
            digit = true;
            continue;
        }
        if (c == L',' || c == L'+' || c == L'-') continue;
        return false;
    }
    return digit;
}

bool resultCount(const std::wstring& text, int& value) {
    const std::wstring t = trim(text);
    if (t.empty() || t.size() > 4) return false;
    for (wchar_t c : t) {
        if (!iswdigit(c)) return false;
    }
    value = std::stoi(t);
    return true;
}

bool resultPercent(const std::wstring& text, double& value) {
    const std::wstring t = trim(text);
    if (t.size() < 2 || t.back() != L'%') return false;
    double number = 0.0;
    double place = 0.0;
    bool dot = false;
    bool digit = false;
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        const wchar_t c = t[i];
        if (iswdigit(c)) {
            digit = true;
            if (dot) {
                place = place == 0.0 ? 0.1 : place * 0.1;
                number += (c - L'0') * place;
            } else {
                number = number * 10 + (c - L'0');
            }
        } else if (c == L'.' && !dot) {
            dot = true;
        } else {
            return false;
        }
    }
    if (!digit) return false;
    value = number;
    return true;
}

std::wstring percentWords(double value) {
    wchar_t buffer[32]{};
    swprintf_s(buffer, L"%.2f", value);
    std::wstring text = buffer;
    while (!text.empty() && text.back() == L'0') text.pop_back();
    if (!text.empty() && text.back() == L'.') text.pop_back();
    return text.empty() ? L"0" : text;
}

// The fields of the result movie, or of the whole screen when its heading and
// columns are drawn by different movies. A previous match's movie is left
// behind cut loose; it is not rooted, so onScreen has already dropped it.
bool resultScreenFields(const std::vector<Field>& shown, std::vector<Field>& fields,
                        uintptr_t& movie) {
    fields.clear();
    movie = 0;
    for (const auto& field : shown) {
        if (!resultHeading(field.text) || field.chain.empty()) continue;
        const uintptr_t root = field.chain.back();
        for (const auto& other : shown) {
            if (other.chain.empty() || other.chain.back() != root) continue;
            if (!resultOutcome(other.text)) continue;
            movie = root;
            break;
        }
        if (movie) break;
    }
    if (movie) {
        for (const auto& field : shown) {
            if (!field.chain.empty() && field.chain.back() == movie) fields.push_back(field);
        }
        return true;
    }
    bool heading = false;
    bool outcome = false;
    for (const auto& field : shown) {
        if (resultHeading(field.text)) heading = true;
        if (resultOutcome(field.text)) outcome = true;
    }
    if (!heading || !outcome) return false;
    fields = shown;
    return true;
}

// The columns, summed up: "PLAYER 1 loses. Wins 1 to 2. Win streak 0 to 1.
// Win ratio 33.33 to 66.67 percent." The outcome and names arrive first; the
// wins, streak and ratio follow, so the line is built only when what it needs
// is on screen.
void readResultScreen(const std::vector<Field>& fields, std::wstring& line) {
    line.clear();
    std::vector<const Field*> sides;
    for (const auto& field : fields) {
        if (!resultOutcome(field.text)) continue;
        bool duplicate = false;
        for (const Field* side : sides) {
            if (std::fabs(side->x - field.x) <= 3.0f &&
                std::fabs(side->y - field.y) <= 3.0f) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) sides.push_back(&field);
    }
    if (sides.empty() || sides.size() > 2) return;
    std::sort(sides.begin(), sides.end(),
              [](const Field* a, const Field* b) { return a->x < b->x; });

    auto sideOf = [&](const Field& field) -> int {
        int best = -1;
        int bestDistance = std::numeric_limits<int>::max();
        bool tie = false;
        for (size_t i = 0; i < sides.size(); ++i) {
            const int distance = treeDistance(field.chain, sides[i]->chain);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = static_cast<int>(i);
                tie = false;
            } else if (distance == bestDistance) {
                tie = true;
            }
        }
        return tie ? -1 : best;
    };

    std::vector<std::wstring> names(sides.size());
    for (size_t i = 0; i < sides.size(); ++i) {
        const Field* best = nullptr;
        float bestDistance = std::numeric_limits<float>::max();
        for (const auto& field : fields) {
            if (&field == sides[i]) continue;
            const std::wstring text = trim(field.text);
            if (text.empty() || resultNumber(text)) continue;
            if (resultLabel(text) && !resultSideName(text)) continue;
            double percent = 0.0;
            if (resultPercent(text, percent)) continue;
            if (!worthAnnouncing(text)) continue;
            if (field.y >= sides[i]->y) continue;
            // A name and its outcome share a column; a wide tolerance would
            // pair the loser's name with the winner's mark.
            if (std::fabs(field.x - sides[i]->x) > 300.0f) continue;
            const float distance = std::fabs(field.x - sides[i]->x) + (sides[i]->y - field.y);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = &field;
            }
        }
        if (best) names[i] = trim(best->text);
    }
    for (const auto& name : names) {
        if (name.empty()) return;
    }
    // With one outcome on screen, trust it only when the column names the
    // side (PLAYER 1, CPU and so on). A stray fighter name would make the
    // other side's mark look like this side's.
    if (sides.size() == 1 && names[0] != L"PLAYER 1" && names[0] != L"PLAYER 2" &&
        names[0] != L"YOU" && names[0] != L"CPU") {
        return;
    }

    std::vector<int> wins(sides.size(), -1);
    std::vector<int> streaks(sides.size(), -1);
    auto counts = [&](const wchar_t* label, std::vector<int>& values) {
        for (const auto& field : fields) {
            if (trim(field.text) != label) continue;
            const int side = sideOf(field);
            if (side < 0) continue;
            for (const auto& other : fields) {
                int value = 0;
                if (!resultCount(other.text, value)) continue;
                if (other.x <= field.x || other.x - field.x > 600.0f) continue;
                if (std::fabs(other.y - field.y) > 20.0f) continue;
                if (sideOf(other) != side) continue;
                values[static_cast<size_t>(side)] = value;
                break;
            }
        }
    };
    counts(L"Wins", wins);
    counts(L"Win Streak", streaks);

    // A two-column result arrives a piece at a time. Wait for the second
    // column when the screen carries one, and for the numbers when their
    // labels are there, so the match is summed up once rather than growing.
    bool columns = false;
    bool winsLabel = false;
    bool streakLabel = false;
    for (const auto& field : fields) {
        const std::wstring text = trim(field.text);
        if (text == L"Wins") winsLabel = true;
        if (text == L"Win Streak") streakLabel = true;
        if (text == L"Wins" || text == L"Win Streak" || text == L"Win Ratio") {
            columns = true;
        }
    }
    if (columns && sides.size() < 2) return;
    if (winsLabel && (wins[0] < 0 || wins[1] < 0)) return;
    if (streakLabel && (streaks[0] < 0 || streaks[1] < 0)) return;

    size_t first = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        if (names[i] == L"PLAYER 1") first = i;
    }
    const size_t second = names.size() > 1 ? 1 - first : first;
    std::vector<std::wstring> outcomes;
    for (const Field* side : sides) outcomes.push_back(trim(side->text));

    std::vector<std::wstring> parts;
    if (outcomes.size() > 1 && outcomes[0] != outcomes[1]) {
        parts.push_back(names[first] + (outcomes[first] == L"WIN" ? L" wins" : L" loses"));
    } else {
        for (size_t i = 0; i < outcomes.size(); ++i) {
            parts.push_back(names[i] + (outcomes[i] == L"WIN" ? L" wins" : L" loses"));
        }
    }
    if (sides.size() > 1 && wins[first] >= 0 && wins[second] >= 0) {
        parts.push_back(L"Wins " + std::to_wstring(wins[first]) + L" to " +
                        std::to_wstring(wins[second]));
    }
    if (sides.size() > 1 && streaks[first] >= 0 && streaks[second] >= 0) {
        parts.push_back(L"Win streak " + std::to_wstring(streaks[first]) + L" to " +
                        std::to_wstring(streaks[second]));
    }
    if (sides.size() > 1 && wins[0] >= 0 && wins[1] >= 0) {
        std::vector<std::pair<double, float>> percentages;
        for (const auto& field : fields) {
            double value = 0.0;
            if (resultPercent(trim(field.text), value)) percentages.push_back({value, field.x});
        }
        if (percentages.size() == 2) {
            std::sort(percentages.begin(), percentages.end(),
                      [](const auto& a, const auto& b) { return a.second < b.second; });
            const double a = percentages[0].first;
            const double b = percentages[1].first;
            const int total = wins[0] + wins[1];
            double sideZero = -1.0;
            if (std::fabs(a - b) < 0.005) {
                sideZero = a;
            } else if (total > 0) {
                const double expected = 100.0 * wins[0] / total;
                if (std::fabs(a - expected) <= 0.011 &&
                    std::fabs(b - (100.0 - expected)) <= 0.011) {
                    sideZero = a;
                } else if (std::fabs(b - expected) <= 0.011 &&
                           std::fabs(a - (100.0 - expected)) <= 0.011) {
                    sideZero = b;
                }
            }
            if (sideZero >= 0.0) {
                const double playerRatio = first == 0 ? sideZero : 100.0 - sideZero;
                parts.push_back(L"Win ratio " + percentWords(playerRatio) + L" to " +
                                percentWords(100.0 - playerRatio) + L" percent");
            }
        }
    }
    if (parts.empty()) return;
    line = join(parts) + L".";
}

// GAME OVER is drawn both as a standalone field and as the final-stage
// loading overlay's "GAME OVER. TIPS 1" label. The game's announcer already
// says game over, so the reader should not repeat the heading. If the field
// also carries a tip quote, stripStageOverlay leaves that quote for speech.
bool gameOverOverlay(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t.rfind(L"GAME OVER", 0) == 0 && stripStageOverlay(t).empty();
}

// The login and title screens draw a legal copyright line alongside the
// server status. It has no navigation value and was being collected with the
// status text, so skip it without suppressing the status or its buttons.
bool copyrightNotice(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t.find(L"CAPCOM CO., LTD.") != std::wstring::npos &&
           t.find(L"ALL RIGHTS RESERVED") != std::wstring::npos;
}

// The build number is painted near the title and can briefly appear as new
// text while a screen changes. It is not a menu item.
bool versionLabel(const std::wstring& text) {
    const std::wstring t = trim(text);
    if (t.rfind(L"Ver.", 0) != 0 || t.size() <= 4) return false;
    for (size_t i = 4; i < t.size(); ++i) {
        if (!iswdigit(t[i]) && t[i] != L'.') return false;
    }
    return true;
}

// The launcher paints its title-update status over the boot logo. It arrives
// a moment after the logo and is not a menu item.
bool titleUpdateNotice(const std::wstring& text) {
    const std::wstring t = trim(text);
    return t.rfind(L"Applying Title Update", 0) == 0;
}

// HUD counters, damage totals and lone symbols are not menu text. Reading
// every new two- or three-digit field made a fight announce "500", "600" and
// "70" over the action. A line with no letters and only a few characters is
// an instrument, not an announcement.
bool worthAnnouncing(const std::wstring& text) {
    const std::wstring trimmed = trim(text);
    if (trimmed == L"invisible") return false;
    // Scaleform font masks are strings of W and M used to size text.
    size_t maskLetters = 0;
    bool mask = true;
    for (wchar_t c : trimmed) {
        if (iswspace(c)) continue;
        const wchar_t upper = static_cast<wchar_t>(towupper(c));
        if (upper != L'W' && upper != L'M') {
            mask = false;
            break;
        }
        ++maskLetters;
    }
    if (mask && maskLetters >= 8) return false;
    if (gameOverOverlay(text) || copyrightNotice(text) || versionLabel(text) ||
        titleUpdateNotice(text) || tipCounter(text)) {
        return false;
    }
    bool allDigits = true;
    for (wchar_t c : text) {
        if (iswalpha(c)) return true;
        if (!iswdigit(c)) allDigits = false;
    }
    // A long score is still worth saying. A clock such as 9:99:99.99 or a
    // symbol such as the infinity marker is not.
    return allDigits && text.size() > 6;
}

// A confirmation's buttons are plain white, while the menu behind them can
// stay gold. Recognise the Yes/No pair before markChoices has settled so a
// repaint gap cannot expose the menu row and its footer as the selection.
bool confirmationPrompt(const std::vector<Field>& shown) {
    bool yes = false;
    bool no = false;
    bool yesGold = false;
    bool noGold = false;
    for (const auto& field : shown) {
        if (field.tint[3] <= 0.01f) continue;
        const std::wstring text = trim(field.text);
        if (text == L"Yes") {
            yes = true;
            yesGold = field.gold();
        } else if (text == L"No") {
            no = true;
            noGold = field.gold();
        }
    }
    return yes && no && !yesGold && !noGold;
}

// The prompt's question is longer-lived than its Yes/No labels, which can be
// missing for a poll while the game rebuilds the focused button. A question
// mark also distinguishes the prompt from the pause menu's descriptive footer.
bool confirmationQuestion(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (field.tint[3] <= 0.01f || field.gold()) continue;
        if (field.text.size() < 24) continue;
        if (field.text.find(L'?') == std::wstring::npos) continue;
        if (!worthAnnouncing(field.text)) continue;
        return true;
    }
    return false;
}

// The title-screen close prompt can lose one of its two buttons for a poll
// while the focused one is rebuilt. The question identifies the prompt even
// when only one of Yes/No is on screen, so the gold EXIT row behind it is not
// read in the gap.
bool closeConfirmation(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (field.tint[3] <= 0.01f || field.gold()) continue;
        if (spoken(field.text).find(L"close the application") != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

// Arcade path select keeps the selected path's lore in one wide field on the
// right, outside the gold card. The field is not selected, so the normal
// selection path never reads it.
bool isArcadePathScreen(const std::vector<Field>& shown) {
    bool path = false;
    bool battles = false;
    bool prompt = false;
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        if (text.rfind(L"STREET FIGHTER", 0) == 0) path = true;
        if (text.rfind(L"NO. OF BATTLES", 0) == 0) battles = true;
        if (text.rfind(L"Please select a path", 0) == 0) prompt = true;
    }
    return path && battles && prompt;
}

bool isArcadePathBlurb(const Field& field) {
    if (field.x < 1000.0f || field.y < 300.0f || field.y >= 950.0f) return false;
    const std::wstring text = trim(field.text);
    return text.size() >= 40 && worthAnnouncing(text);
}

std::vector<std::wstring> arcadePathBlurbs(const std::vector<Field>& shown) {
    std::vector<const Field*> parts;
    for (const auto& field : shown) {
        if (isArcadePathBlurb(field)) parts.push_back(&field);
    }
    std::sort(parts.begin(), parts.end(), [](const Field* a, const Field* b) {
        if (a->y != b->y) return a->y < b->y;
        return a->x < b->x;
    });
    std::vector<std::wstring> lines;
    std::set<std::wstring> seen;
    for (const Field* field : parts) {
        if (seen.insert(field->text).second) lines.push_back(field->text);
    }
    return lines;
}

bool isBattleSettingItem(const std::wstring& text) {
    static const wchar_t* kItems[] = {
        L"Favorite Character", L"Favorite Stage", L"Random Stage Settings",
        L"Battle BGM Settings", L"Title",
    };
    for (const wchar_t* item : kItems) {
        if (text == item) return true;
    }
    return false;
}

bool isBattleGridHeader(const std::wstring& text) {
    return text == L"ALL" || text.find(L"Additional Stages") != std::wstring::npos;
}

// The Battle Settings landing screen (not one of its grids) has the title in
// the left panel and the settings rows beneath it.
bool isBattleSettingsScreen(const std::vector<Field>& shown) {
    for (const auto& field : shown) {
        if (field.x >= 700.0f || field.y >= 220.0f) continue;
        if (trim(field.text) == L"Battle Settings") return true;
    }
    return false;
}

bool battleSettingsGrid(const std::vector<Field>& shown, std::wstring& line);

// The Random Stage Settings row is sometimes the only bright row on the
// Battle Settings landing screen but the generic selection path does not see
// it, so read the row directly rather than relying on that path.
bool handleRandomStageOption(const std::vector<Field>& shown, Clock::time_point now) {
    if (!isBattleSettingsScreen(shown)) {
        g_pendingRandomKey.clear();
        g_lastRandomKey.clear();
        return false;
    }
    // A Battle Settings grid or stage picker can leave the landing rows
    // visible behind it. Let those handlers read the grid instead.
    bool stageConditions = false;
    int conditionCount = 0;
    for (const auto& field : shown) {
        if (isStageSelectHeading(field.text)) return false;
        if (randomStageName(field)) return false;
        std::wstring condition;
        if (stageConditionLabel(field.text, condition)) ++conditionCount;
    }
    stageConditions = conditionCount >= 2;
    std::wstring gridLine;
    if (stageConditions || battleSettingsGrid(shown, gridLine)) return false;

    const Field* random = nullptr;
    for (const auto& field : shown) {
        if (trim(field.text) != L"Random Stage Settings") continue;
        if (field.gold() || field.listSelected) {
            random = &field;
            break;
        }
    }
    const Field* footer = nullptr;
    for (const auto& field : shown) {
        if (field.x >= 400.0f || field.y < 960.0f) continue;
        if (trim(field.text).empty()) continue;
        footer = &field;
        break;
    }
    const bool described =
        footer && footer->text.find(L"Adjust which stages can be picked") != std::wstring::npos;
    if (!random && !described) {
        g_pendingRandomKey.clear();
        g_lastRandomKey.clear();
        return false;
    }
    std::vector<std::wstring> lines{L"Random Stage Settings"};
    // During a transition the bottom-left field can still hold the Battle
    // Settings description. Only append the Random row's own description.
    if (described && footer) lines.push_back(footer->text);
    const std::wstring key = join(lines);
    if (key != g_pendingRandomKey) {
        g_pendingRandomKey = key;
        g_pendingRandomAt = now + std::chrono::milliseconds(g_config.announceDelayMs);
        return true;
    }
    if (now < g_pendingRandomAt || key == g_lastRandomKey) return true;
    say(lines, true);
    // This row bypasses the normal selection path. Mark that the cursor moved
    // so returning to the previous row (Favorite Stage) is read again instead
    // of being mistaken for the same row redrawing.
    g_selectionMoved = true;
    g_lastRandomKey = key;
    return true;
}

// Character select's costume and version panels draw the row's title gold
// beside the choice it names: "Costume. DEFAULT", "V-Skill. I - MATADOR
// TURN". Both lines are selected, but the title is context, not the option,
// so repeating it on every move is noise. Only the value is spoken once the
// row has one; a lone title, while the panel is still painting, is kept.
bool characterPanelLabel(const std::wstring& text) {
    std::wstring t = trim(text);
    for (wchar_t& c : t) c = static_cast<wchar_t>(towlower(c));
    return t == L"costume" || t == L"color" || t == L"v-comment" ||
           t == L"v-skill" || t == L"v-trigger";
}

// The preview panel beside these grids repeats the same labels on every
// screen. They are not grid entries and can sit close enough to a row to be
// mistaken for the bright one.
bool isStatusLabel(const std::wstring& text) {
    static const wchar_t* kLabels[] = {
        L"V-Skill", L"V-TRIGGER", L"V-Comment", L"Costume", L"Color", L"Character",
        L"Stage",   L"Health",    L"Range",     L"Power",   L"Techniques", L"Mobility",
    };
    for (const wchar_t* label : kLabels) {
        if (text == label) return true;
    }
    return false;
}

// Battle Settings' submenus are grids of pictures. Their labels are not gold,
// so the selection path only saw the left-hand setting name and said nothing
// when the cursor moved. The grid draws every label at 75% brightness except
// the cursor's, which is full brightness. Reading the one bright label in a
// row of dim labels gives the cursor's item without dumping the whole grid.
bool battleSettingsGrid(const std::vector<Field>& shown, std::wstring& line) {
    line.clear();
    // The main menu's mode labels and bottom status row ("Top User", "Fight
    // Request OFF", "Fighter Profile") can line up like a picture grid and
    // carry a cell mark, which made the icon column read as a Battle Settings
    // grid and swallowed the whole menu. The main menu is never a grid.
    if (isMainMenu(shown)) return false;
    // During login the main menu header and status row paint before its mode
    // labels, so isMainMenu does not recognise the screen yet. Their labels
    // also line up like a row of cells; never take them for a picture grid.
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        if (text == L"Fight Request OFF" || text == L"Fighter Profile" ||
            text.rfind(L"Welcome to Street Fighter V", 0) == 0) {
            return false;
        }
    }
    // The Command List has rows of labels too; its own reader handles it.
    for (const auto& field : shown) {
        if (field.text.find(L"commands assume") != std::wstring::npos) return false;
    }
    bool goldSetting = false;
    bool header = false;
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        if (field.gold() && field.x < 700.0f && isBattleSettingItem(text)) goldSetting = true;
        if (field.y >= 210.0f && field.y < 270.0f && field.x >= 950.0f &&
            isBattleGridHeader(text)) {
            header = true;
        }
    }

    // A grid row has at least three short labels at the same height, spread
    // across the screen. Exactly one is bright; the rest are dimmed.
    for (const auto& field : shown) {
        if (field.text.size() > 40) continue;
        if (isStatusLabel(trim(field.text))) continue;
        if (!worthAnnouncing(field.text)) continue;
        std::vector<const Field*> row;
        for (const auto& other : shown) {
            if (other.text.size() > 40) continue;
            if (isStatusLabel(trim(other.text))) continue;
            if (!worthAnnouncing(other.text)) continue;
            if (std::fabs(other.y - field.y) > 1.5f) continue;
            row.push_back(&other);
        }
        if (row.size() < 3) continue;
        std::sort(row.begin(), row.end(),
                  [](const Field* a, const Field* b) { return a->x < b->x; });
        int spread = 1;
        for (size_t i = 1; i < row.size(); ++i) {
            if (row[i]->x - row[i - 1]->x >= 60.0f) ++spread;
        }
        if (spread < 3) continue;

        const Field* bright = nullptr;
        int brightCount = 0;
        int dimCount = 0;
        for (const Field* item : row) {
            const bool isBright =
                item->tint[0] >= 0.95f && item->tint[1] >= 0.95f && item->tint[2] >= 0.95f;
            const bool isDim =
                item->tint[0] <= 0.85f && item->tint[1] <= 0.85f && item->tint[2] <= 0.85f;
            if (isBright) {
                bright = item;
                ++brightCount;
            } else if (isDim) {
                ++dimCount;
            }
        }
        if (brightCount == 1 && dimCount >= 2) {
            line = bright->text;
            return true;
        }
        // Some grids leave every label bright and mark the cursor with a
        // checkmark inside its cell instead.
        if (brightCount == static_cast<int>(row.size())) {
            const Field* chosen = nullptr;
            int count = 0;
            for (const Field* item : row) {
                if (g_reader.gridChosen(*item)) {
                    chosen = item;
                    ++count;
                }
            }
            if (count == 1) {
                line = chosen->text;
                return true;
            }
        }
    }

    // The stage grids have no labels. The stage under the cursor is the
    // rightmost value under the preview's Stage row; the value on the left is
    // the current favourite, which stays put while the cursor moves.
    if (goldSetting && header) {
        const Field* stage = nullptr;
        for (const auto& field : shown) {
            if (trim(field.text) == L"Stage" && field.x >= 950.0f && field.y >= 700.0f &&
                field.y < 800.0f) {
                stage = &field;
                break;
            }
        }
        if (stage) {
            const Field* value = nullptr;
            for (const auto& field : shown) {
                if (field.x < stage->x + 10.0f) continue;
                if (field.y < stage->y + 30.0f || field.y >= stage->y + 80.0f) continue;
                if (field.tint[0] < 0.9f || field.tint[1] < 0.9f || field.tint[2] < 0.9f) continue;
                if (field.text.size() > 60 || !worthAnnouncing(field.text)) continue;
                if (!value || field.x > value->x) value = &field;
            }
            if (value) {
                line = value->text;
                return true;
            }
        }
    }
    return false;
}

bool isStageSelect(const std::vector<Field>& shown) {
    // Two conditions identify the screen even while its heading blinks out
    // during the stage-change transition.
    std::set<std::wstring> labels;
    for (const auto& field : shown) {
        if (isStageSelectHeading(field.text)) return true;
        if (stageSelectCaption(field.text)) return true;
        if (randomStageName(field)) return true;
        std::wstring label;
        if (stageConditionLabel(field.text, label)) labels.insert(label);
    }
    return labels.size() >= 2;
}

// Stage select has no gold text and no cursor field. It draws the stage name
// twice, the favourite on the left and the one under the cursor beside the
// conditions; the name nearest the conditions in the display tree is the one
// being offered. Moving says just the name; Read All still gives the details.
bool stageSelectLine(const std::vector<Field>& shown, std::wstring& line) {
    line.clear();
    std::set<std::wstring> labels;
    std::vector<const Field*> conditions;
    for (const auto& field : shown) {
        std::wstring label;
        if (!stageConditionLabel(field.text, label)) continue;
        labels.insert(label);
        conditions.push_back(&field);
    }
    bool random = false;
    for (const auto& field : shown) {
        if (randomStageName(field)) {
            random = true;
            break;
        }
    }
    // Training's stage select shows only one condition, so a single label is
    // enough to look for the stage title. The random stage has none.
    if (labels.empty()) {
        if (random) {
            line = L"Random stage";
            return true;
        }
        return false;
    }

    // The large right-hand title is the stage under the cursor. The copy at
    // the left edge of the preview is the favourite and can arrive truncated
    // ("Union" for "Union Station"), so prefer the right-hand slot.
    const Field* name = nullptr;
    for (const auto& field : shown) {
        if (field.x < 1000.0f || field.x >= 1400.0f) continue;
        if (field.y < 540.0f || field.y >= 620.0f) continue;
        const std::wstring text = trim(field.text);
        if (text.empty() || text == L"???" || !worthAnnouncing(text)) continue;
        std::wstring ignored;
        if (stageConditionLabel(text, ignored) || stageSelectCaption(text)) continue;
        name = &field;
        break;
    }
    if (!name) {
        int nearest = std::numeric_limits<int>::max();
        for (const auto& field : shown) {
            const std::wstring text = trim(field.text);
            if (text.empty() || isStageSelectHeading(text) || !worthAnnouncing(text)) continue;
            // The concatenated caption repeats the whole panel; it is not the
            // stage title under the cursor.
            if (stageSelectCaption(text)) continue;
            std::wstring ignored;
            if (stageConditionLabel(text, ignored)) continue;
            for (const Field* condition : conditions) {
                const int distance = treeDistance(field.chain, condition->chain);
                if (distance < nearest) {
                    nearest = distance;
                    name = &field;
                }
            }
        }
    }
    if (!name) return false;
    line = stageNameLabel(trim(name->text));
    return !line.empty();
}

void clearStageSelectState() {
    g_pendingStageKey.clear();
    g_lastStageKey.clear();
    g_stageMoved = false;
    g_stageSelectSeen = Clock::time_point::min();
}

bool handleStageSelect(const std::vector<Field>& shown, Clock::time_point now) {
    if (!isStageSelect(shown)) {
        // Character select is a different screen at once; clear so coming back
        // announces the stage again. Otherwise hold through a one-poll hidden
        // or repainted panel rather than clearing the line and repeating it.
        if (isCharacterSelect(shown)) {
            clearStageSelectState();
            return false;
        }
        if (g_stageSelectSeen != Clock::time_point::min() &&
            now - g_stageSelectSeen < std::chrono::milliseconds(750)) {
            g_pendingTexts.clear();
            return true;
        }
        clearStageSelectState();
        return false;
    }
    g_stageSelectSeen = now;

    std::wstring line;
    if (!stageSelectLine(shown, line)) {
        // The conditions can be up for a poll before the name paints. Hold the
        // screen rather than falling through to generic text. Text collected
        // while the panel was still painting must not leak out as menu text
        // when the screen closes.
        g_pendingStageKey.clear();
        g_pendingTexts.clear();
        return true;
    }
    const std::wstring key = L"stage\x1f" + line;
    if (key != g_pendingStageKey) {
        if (key != g_lastStageKey) g_stageMoved = true;
        g_pendingStageKey = key;
        g_pendingStageAt = now + std::chrono::milliseconds(g_config.announceDelayMs);
        return true;
    }
    if (now < g_pendingStageAt) return true;
    if (key == g_lastStageKey && !g_stageMoved) return true;

    // Moving away and straight back is a real move even when it lands on the
    // stage that was last spoken, so do not let the repeat guard swallow it.
    const bool returned = key == g_lastStageKey;
    if (!returned && recentlySaid({line})) {
        g_lastStageKey = key;
        g_stageMoved = false;
        return true;
    }
    say({line}, true);
    g_lastStageKey = key;
    g_stageMoved = false;
    g_pendingTexts.clear();
    return true;
}

bool handleBattleGrid(const std::vector<Field>& shown, Clock::time_point now) {
    std::wstring line;
    if (!battleSettingsGrid(shown, line)) return false;
    line = spoken(line);
    if (line.empty()) return false;
    const std::wstring key = L"battleGrid\x1f" + line;
    if (key != g_pendingGridKey) {
        g_pendingGridKey = key;
        g_pendingGridAt = now + std::chrono::milliseconds(g_config.announceDelayMs);
        return true;
    }
    if (now < g_pendingGridAt || key == g_lastGridKey) return true;
    if (!recentlySaid({line})) say({line}, true);
    g_lastGridKey = key;
    g_pendingTexts.clear();
    return true;
}

bool isVersusModeScreen(const std::vector<Field>& shown) {
    bool modeItem = false;
    bool preMatch = false;
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        if (text == L"PLAYER 1 VS PLAYER 2" || text == L"CPU VS PLAYER 1" ||
            text == L"PLAYER 1 VS CPU" ||
            text.find(L"Fight in a 1 vs 1 battle") != std::wstring::npos) {
            modeItem = true;
        }
        if (text == L"Proceed to Match" || text == L"Round Settings" || text == L"Ready" ||
            text.find(L"When Player 1 is ready") != std::wstring::npos) {
            preMatch = true;
        }
    }
    return modeItem && !preMatch;
}

bool readFightGauges(Gauges& left, Gauges& right, bool& matched) {
    const auto shown = onScreen(g_reader.read());
    const auto [leftName, rightName] = hudNames(shown);
    if (!leftName.empty()) {
        const std::wstring canonical = FightReader::knownName(leftName);
        g_playerName = canonical.empty() ? leftName : canonical;
    }
    if (!g_fight->found() && !g_fight->scan()) {
        g_nextFightScan = Clock::now() + std::chrono::seconds(5);
        say({L"No fight to read."}, true);
        return false;
    }
    if (!g_fight->read(leftName, rightName, left, right, matched)) {
        say({L"No fight to read."}, true);
        return false;
    }
    if (g_playerName.empty()) {
        const std::wstring recordCharacter = g_fight->playerCharacter();
        if (!recordCharacter.empty()) g_playerName = recordCharacter;
    }
    return true;
}

void announceStats(bool opponent) {
    Gauges left, right;
    bool matched = false;
    if (!readFightGauges(left, right, matched)) return;
    if (opponent) {
        say({right.words(matched ? L"Opponent" : L"Player 2")}, true);
    } else {
        say({left.words(matched ? L"You" : L"Player 1")}, true);
    }
}

void announceClock() {
    const auto shown = onScreen(g_reader.read());
    const bool display = fightLabels(shown);
    int timer = g_reader.clockSeconds(shown);
    if (timer < 0) timer = hudTimer(shown);
    if (timer < 0 && !display) {
        say({L"No fight to read."}, true);
        return;
    }
    if (timer < 0) timer = g_lastTimer;
    if (timer < 0) {
        say({L"The fight clock is not on screen."}, true);
        return;
    }
    const std::wstring unit = timer == 1 ? L" second." : L" seconds.";
    say({L"Fight clock, " + std::to_wstring(timer) + unit}, true);
}

// The pause overlay leaves the fight HUD, including both health labels, on
// screen, so the live-round check below still looks like a fight. Its rows are
// the reliable marker: Resume, Controller Setting and Command List are pause
// menu entries, and their descriptions arrive as separate fields. Stop the
// radar as soon as one of those rows is visible.
bool isPauseMenu(const std::vector<Field>& shown) {
    static const wchar_t* kRows[] = {
        L"Resume", L"RESUME", L"PAUSE", L"PAUSE MENU", L"Controller Setting",
        L"Command List", L"Training Settings", L"Sound Settings",
        L"Button Configuration", L"Return to Main Menu", L"Go to Main Menu",
        L"Return to Demonstration Select",
    };
    for (const auto& field : shown) {
        const std::wstring text = trim(field.text);
        for (const wchar_t* row : kRows) {
            if (text == row) return true;
        }
        if (text.find(L"Change controller settings") != std::wstring::npos ||
            text.find(L"View Character's Commands") != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

// Round starts and round ends, from the clock and the gauges. Silent until a
// fight's clock is on screen, so the menus are unaffected.
void updateFight(const std::vector<Field>& shown) {
    if (isPauseMenu(shown)) {
        radar::update(false);
        return;
    }
    if (isStageSelect(shown)) {
        // Stage select can carry character portraits and a stray number, but
        // it is not a round. Clear any fight state so the menu reader is not
        // suppressed by a clock it mistook for the HUD.
        g_fightClock = -1;
        g_lastTimer = -1;
        g_playerName.clear();
        g_timer99 = false;
        radar::update(false);
        return;
    }
    const bool display = fightLabels(shown);
    int timer = g_reader.clockSeconds(shown);
    if (timer < 0) timer = hudTimer(shown);
    g_fightClock = timer;
    // The final stage draws its clock as art, so hudTimer finds no field
    // there. Its health-bar labels do show, and they are enough to tell that
    // a fight is on screen; don't switch the radar off just for a missing
    // clock.
    if (timer < 0 && !display) {
        g_lastTimer = -1;
        g_playerName.clear();
        g_timer99 = false;
        radar::update(false);
        return;
    }
    const auto now = Clock::now();
    if (timer == 99) {
        if (!g_timer99) {
            g_timer99 = true;
            g_timer99Since = now;
        }
    } else {
        g_timer99 = false;
    }
    if (!g_fight->found()) {
        if (now < g_nextFightScan) {
            radar::update(false);
            return;
        }
        if (!g_fight->scan()) {
            g_nextFightScan = now + std::chrono::seconds(5);
            radar::update(false);
            return;
        }
    }
    const auto [leftName, rightName] = hudNames(shown);
    if (!leftName.empty()) {
        const std::wstring canonical = FightReader::knownName(leftName);
        g_playerName = canonical.empty() ? leftName : canonical;
    }
    Gauges left, right;
    bool matched = false;
    if (!g_fight->read(leftName, rightName, left, right, matched)) {
        radar::update(false);
        return;
    }

    // A live round is anything but the opening countdown. Training leaves the
    // clock at 99, so after four seconds there it counts as live too; a normal
    // countdown reaches 98 well before that. With no clock text, as in the
    // final stage, both health bars still being up means the fight is live.
    const bool fighting = left.health > 0 && right.health > 0;
    const bool roundLive =
        timer > 0
            ? (timer < 99 || (g_timer99 && now - g_timer99Since > std::chrono::seconds(4)))
            : fighting;
    g_fightClock = roundLive ? 1 : timer;
    radar::update(roundLive);
    // The HUD can show only one fighter name in training, and the radar name
    // can lag a character switch. The fight record knows which record belongs
    // to the player, so use it first; otherwise the macro keeps the previous
    // fighter's section and runs the wrong sequence.
    const std::wstring recordCharacter = g_fight->playerCharacter();
    if (!recordCharacter.empty()) {
        g_playerName = recordCharacter;
    } else {
        const std::wstring radarCharacter = radar::playerCharacter();
        if (!radarCharacter.empty()) g_playerName = radarCharacter;
    }

    // The game's own announcer calls the round and the knockout, and the
    // health bars are visible, so the automatic round summary is redundant.
    // The fight reader hotkey still gives the full health/gauge readout.
    if (g_lastTimer > 0 && timer == 0) {
        say({L"Time."}, true);
    }
    g_lastTimer = timer;
}

void status() {
    std::wstring text = L"SSFV. " + std::to_wstring(g_shownCount) + L" text fields on screen, " +
                        std::to_wstring(g_reader.fieldCount()) + L" known";
    if (g_reader.scanMillis() > 0) {
        text += L". Sweep " + std::to_wstring(g_reader.scanMillis()) + L" milliseconds";
    }
    text += L". Speech " + speech::backendName() + L". Narration " + (g_enabled ? L"on" : L"off") +
            L". " + radar::status() + L". " + update::statusText();
    say({text}, true);
}

void snapshot() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t name[64]{};
    swprintf_s(name, L"snapshot-%04d%02d%02d-%02d%02d%02d.txt", now.wYear, now.wMonth, now.wDay,
               now.wHour, now.wMinute, now.wSecond);
    const std::wstring path = moduleDir() + L"\\" + name;
    FILE* file = _wfopen(path.c_str(), L"w, ccs=UTF-8");
    if (!file) {
        say({L"Could not save a snapshot."}, true);
        return;
    }
    const auto fields = g_reader.read();
    const auto shown = onScreen(fields);
    fwprintf(file, L"SSFV snapshot, %04d-%02d-%02d %02d:%02d:%02d\n", now.wYear, now.wMonth,
             now.wDay, now.wHour, now.wMinute, now.wSecond);
    fwprintf(file, L"%zu fields read, %zu on screen\n", fields.size(), shown.size());
    for (const auto& field : fields) {
        fwprintf(file, L"%s %7.0f,%7.0f tint %.2f %.2f %.2f %.2f%s%s%s%s %ls\n",
                 field.shown() ? L"*" : L" ", field.x, field.y, field.tint[0], field.tint[1],
                 field.tint[2], field.tint[3], field.hidden ? L" hidden" : L"",
                 field.rooted ? L"" : L" loose", field.chosen ? L" chosen" : L"",
                 field.button ? L" button" : L"", field.text.c_str());
    }
    fclose(file);
    logLine(L"snapshot written to " + path);
    say({L"Snapshot saved."}, true);
}

// Startup screens that show the game is reaching the server, or that hold the
// game before it can connect until the player acts: the license agreement and
// privacy policy screens and prompts. When one of them appears, the mod takes
// focus to the main game window so the player does not have to Alt+Tab back.
// Returns the screen name for the log, or an empty string if none is up.
std::wstring startupFocusScreen(const std::vector<Field>& fields) {
    bool eulaTitle = false;
    bool eulaButton = false;
    bool privacy = false;
    bool eulaPrompt = false;
    for (const auto& field : fields) {
        std::wstring t = trim(field.text);
        for (wchar_t& c : t) c = static_cast<wchar_t>(towupper(c));
        if (t.rfind(L"LOGGING INTO THE SERVER", 0) == 0 ||
            t.rfind(L"CONNECTING TO SERVER", 0) == 0 ||
            t.rfind(L"CONNECTING TO THE SERVER", 0) == 0) {
            return L"server connection screen";
        }
        if (t == L"END USER LICENSE AGREEMENT") eulaTitle = true;
        if (t == L"PRIVACY POLICY" || t == L"VIEW PRIVACY POLICY") privacy = true;
        if (t == L"I AGREE" || t == L"I DISAGREE" || t == L"VIEW TERMS" ||
            t == L"VIEW TERMS OF AGREEMENT") {
            eulaButton = true;
        }
        if (t.find(L"YOU MUST REVIEW AND AGREE") != std::wstring::npos ||
            (t.find(L"END USER LICENSE AGREEMENT") != std::wstring::npos &&
             t.find(L"DO YOU AGREE") != std::wstring::npos)) {
            eulaPrompt = true;
        }
    }
    if (privacy) return L"privacy policy screen";
    if (eulaPrompt || (eulaTitle && eulaButton)) return L"license agreement screen";
    return {};
}

// Places focus on the main game window and returns true when the window has
// focus afterwards. Sends a fresh foreground event when the window is in front.
bool focusOnStartupScreen(const std::wstring& screen) {
    const HWND game = gameWindow();
    if (!game) {
        logLine(L"focus: " + screen + L", main game window not found, foreground: " +
                windowLabel(GetForegroundWindow()));
        return false;
    }
    const HWND before = GetForegroundWindow();
    const int fix = repairGameFocus(game);
    const bool front = GetForegroundWindow() == game;
    if (front) notifyForeground(game);
    const wchar_t* result = L"focus repair failed";
    if (fix == 1) result = L"already in front and focused";
    if (fix == 2) result = L"keyboard focus moved to the game";
    if (fix == 3) result = L"main game window brought to the front";
    logLine(L"focus: " + screen + L", " + result +
            L"; main: " + windowLabel(game) + L"; before: " + windowLabel(before) +
            (front ? L"; foreground event sent" : L"; main window not in front, no event sent"));
    return fix != 0;
}

void noteStartupFocus(const std::vector<Field>& fields) {
    const std::wstring screen = startupFocusScreen(fields);
    if (screen.empty()) {
        g_startupFocusDone = false;
        g_startupFocusAt = Clock::time_point::min();
        return;
    }
    if (g_startupFocusDone) return;
    const auto now = Clock::now();
    if (now < g_startupFocusAt) return;
    // Retry once a second while the screen is up, in case another window takes
    // the foreground back before the game is ready.
    g_startupFocusAt = now + std::chrono::seconds(1);
    g_startupFocusDone = focusOnStartupScreen(screen);
}

void poll(std::vector<Field> shown) {
    g_reader.markChoices(shown);
    g_reader.markCommandRow(shown);
    // Stage select's caption arrives faded while the character preview drawn
    // by the same movie stays bright. Keep the unfiltered copy for the stage
    // handler so the panel is recognized and held instead of being dumped as
    // new menu text.
    const std::vector<Field> stageShown = shown;
    noteStartupFocus(stageShown);
    dropFaded(shown);
    // The result screen's columns are not a menu. Sum them up once they are
    // stable and keep their raw labels out of the generic text path; the gold
    // Results Menu that follows them stays readable. The heading alone is
    // enough to suppress: it stays on screen while the columns animate and
    // after the outcome has gone, and its labels were otherwise said late,
    // long after the movie. The match's own YOU WIN/YOU LOSE call is kept.
    // The unfiltered copy: a zero-alpha heading must still hold the screen
    // while the continue prompt's gold selection would otherwise drop it.
    const bool resultVisible = resultHeadingVisible(stageShown);
    std::vector<Field> resultFields;
    uintptr_t resultMovie = 0;
    if (resultScreenFields(shown, resultFields, resultMovie) || resultVisible) {
        // The heading and the side name can be read a poll before the outcome
        // arrives, and would otherwise be queued and spoken later.
        g_pendingTexts.clear();
        std::wstring summary;
        if (!resultFields.empty()) readResultScreen(resultFields, summary);
        if (summary.empty() && resultFields.empty()) readSurvivalResult(shown, summary);
        const auto resultNow = Clock::now();
        if (summary.empty()) {
            g_pendingResult.clear();
            if (!resultFields.empty()) {
                // A result layout whose columns cannot be paired yet is worth
                // one log line, so the fields it was made of are visible.
                static std::wstring logged;
                std::wstring layout;
                for (const auto& field : resultFields) {
                    if (layout.size() > 400) break;
                    if (!layout.empty()) layout += L" | ";
                    layout += trim(field.text);
                }
                if (layout != logged) {
                    logged = layout;
                    logLine(L"result: no summary from " + layout);
                }
            }
        } else if (summary != g_pendingResult) {
            // A fading WIN from the previous match can show for a poll before
            // the current LOSE paints. Let the outcome settle before saying it.
            g_pendingResult = summary;
            g_pendingResultAt = resultNow + std::chrono::milliseconds(800);
        } else if (summary != g_lastResultKey && resultNow >= g_pendingResultAt) {
            say({summary}, true);
            g_lastResultKey = summary;
        }
        shown.erase(std::remove_if(shown.begin(), shown.end(),
                                   [](const Field& field) {
                                       if (field.gold() || field.chosen ||
                                           field.listSelected) {
                                           return false;
                                       }
                                       // Only the result's own labels. Scores,
                                       // next-opponent cards and the Results Menu
                                       // keep reading as before.
                                       return resultLabel(field.text);
                                   }),
                    shown.end());
    } else {
        g_lastResultKey.clear();
        g_pendingResult.clear();
    }
    g_shownCount = shown.size();
    if (shown.empty()) {
        g_previousShown.clear();
        g_pendingTexts.clear();
        // Keep stage select's keys until the screen is definitely gone. A
        // hidden panel can produce an empty poll just before it is restored.
        return;
    }

    // Stage select and character select draw their panels at the left edge,
    // where the credits reader looks for its strip. Letting it run there
    // dumps the whole panel and reads truncated preview names such as
    // "Union" from "Union Station".
    const bool castingScreen = isStageSelect(stageShown) || isCharacterSelect(stageShown);
    if (castingScreen) g_creditsSpoken.clear();

    // Credits are a masked, scrolling strip outside the normal viewport, so
    // they need their own reader before the generic selection path sees the
    // Credits menu row.
    if (!castingScreen && handleCreditsScreen(shown)) return;

    // A tips screen has a heading and a body under one holder, with no
    // selected row. Read the pair as one announcement before the generic
    // "new text" path can say the heading and its TIP label alone.
    if (handleTipsScreen(shown, Clock::now())) return;

    // The Message Log's cursor is a highlight piece on the row, not a gold
    // text tint, and its detail bodies can be longer than the generic path
    // accepts. Read them before the privacy policy or generic paths.
    if (handleMessageLog(shown, Clock::now())) return;

    // The policy body is the same long field that was already on the EULA
    // screen, so the new-text path never sees it appear. Read the screen once
    // on entry, body before its buttons.
    if (handlePrivacyPolicy(shown, Clock::now())) return;

    // Login notices sit over the main menu with their own title, list and
    // Close button. Read them before the menu or generic path can see them.
    if (handleNoticeScreen(stageShown, Clock::now())) return;

    // The Battle Lounge waiting room has no gold row: read its cards, rules
    // and cursor moves as one room, but leave the Sub Menu and prompts to the
    // normal selection paths.
    if (handleBattleLoungeRoom(shown, Clock::now())) return;

    // Track the main menu visit before any selection path can return early.
    noteMainMenu(shown, Clock::now());

    // Read the Random Stage Settings row before the grid/stage handlers can
    // consume it as a grid or stage-preview transition.
    if (handleRandomStageOption(shown, Clock::now())) return;

    // Battle Settings' picture grids mark the cursor with brightness rather
    // than the gold used by ordinary menu rows.
    if (handleBattleGrid(shown, Clock::now())) return;
    if (handleStageSelect(stageShown, Clock::now())) return;

    // The Character Story tab is gold for the whole screen. Once the card
    // grid has painted, treat the tab as context rather than as the selected
    // item. The grid's fields are rebuilt as it scrolls and disappear from
    // the reader for a poll or two; keep the story state across that gap so
    // the tab is not announced alone between cards.
    const auto storyNow = Clock::now();
    const bool storyTab = isCharacterStoryTab(shown);
    if (hasCharacterStoryCard(shown)) {
        g_storyGrid = true;
        g_storyGridAt = storyNow;
    }
    if (!storyTab ||
        (g_storyGrid && storyNow - g_storyGridAt > std::chrono::seconds(5))) {
        g_storyGrid = false;
    }
    const bool characterStory = storyTab && g_storyGrid;
    if (!g_storyGrid) {
        g_storyCardName.clear();
        g_storyCardLines.clear();
        g_storyPageSlots.clear();
        g_storyAwaySlots.clear();
        g_storyCardX = 0.0f;
        g_storyCardY = 0.0f;
        g_storyCardAway = false;
        g_storyCardFallbackDone = false;
        g_storyCardLostAt = Clock::time_point::min();
    }

    // A prompt marks its chosen button by structure, not by gold. When one is
    // present it is the selection, even if a menu behind it is still gold.
    uintptr_t chosenGroup = 0;
    uintptr_t chosenPanel = 0;
    for (const auto& field : shown) {
        if (field.chosen) {
            chosenGroup = field.group;
            chosenPanel = field.panel;
            break;
        }
    }
    const bool anyChosen = chosenGroup != 0;
    const bool pauseMenu = isPauseMenu(shown);
    if (!anyChosen &&
        (confirmationPrompt(shown) || closeConfirmation(shown) ||
         (pauseMenu && confirmationQuestion(shown)))) {
        // The prompt is between repaints, or its replacement button has not
        // been marked yet. Hold instead of reading the gold menu row that is
        // still visible behind it. Once the structural choice returns, the
        // normal prompt path reads the question and the Yes/No button. The
        // question is the fallback marker because one Yes/No label can vanish
        // while the other is being redrawn.
        g_pendingTexts.clear();
        return;
    }
    if (anyChosen) {
        g_lastChosenAt = Clock::now();
    } else if (!privacyPolicyScreen(shown) && !g_lastQuestion.empty() &&
               Clock::now() - g_lastChosenAt > std::chrono::milliseconds(1500)) {
        // The prompt is gone. The same question reopened later is news again.
        g_lastQuestion.clear();
    }

    // A disabled menu item has no gold text; its cursor is a full-row
    // highlight. When nothing is gold or chosen, ask the reader to find that
    // highlight so greyed entries such as General Story still speak. The
    // Controller Settings overlay leaves the previous row gold while a
    // disabled row carries the highlight, so identify the overlay first and
    // look for the highlight even when that gold row is present.
    const bool controllerSetting = isControllerSetting(shown);
    const bool commandPanelVisible = isCommandScreen(shown);
    if (!anyChosen) {
        bool anyGold = false;
        for (const auto& field : shown) {
            if (field.gold()) {
                anyGold = true;
                break;
            }
        }
        // A pause menu keeps its last selectable row gold while the cursor is
        // on a disabled row, so the absence of gold is not enough to find the
        // full-row highlight those rows use.
        if (!anyGold || controllerSetting || (pauseMenu && !commandPanelVisible)) {
            g_reader.markListFocus(shown);
        }
        // The pause menu's right-hand value column can expose a visible part
        // that looks like a row highlight even while a normal left row is
        // gold. Only a grey row is a valid pause-menu cursor target, so drop
        // any other shape match before it can become a second announcement.
        if (pauseMenu && !commandPanelVisible) {
            bool greyFocus = false;
            for (const auto& field : shown) {
                if (field.listSelected && isUnavailableRow(field)) {
                    greyFocus = true;
                    break;
                }
            }
            if (!greyFocus) {
                for (auto& field : shown) field.listSelected = false;
            }
        }
    }

    // The pause menu item that opened Controller Setting stays gold behind the
    // overlay, and its y falls between two rows. Leave that one item out; the
    // rows, the bottom actions and any confirmation dialog still read.
    const bool versusMode = isVersusModeScreen(shown);
    const bool characterSelect = isCharacterSelect(shown);
    const bool opponentSelect = characterSelect && isOpponentSelect(shown);

    std::vector<std::wstring> selected;
    std::vector<const Field*> selectedFields;
    std::set<std::wstring> selectedTexts;
    const Field* selectedField = nullptr;
    bool unavailableFocus = false;
    if (controllerSetting || (pauseMenu && !commandPanelVisible)) {
        for (const auto& field : shown) {
            if (field.listSelected && isUnavailableRow(field)) {
                unavailableFocus = true;
                break;
            }
        }
    }
    const Field* footer = nullptr;
    for (const auto& field : shown) {
        if (gameOverOverlay(field.text) || copyrightNotice(field.text) ||
            tipCounter(field.text)) continue;
        if (controllerSetting &&
            ((field.x < 700.0f &&
              (trim(field.text) == L"Controller Setting" ||
               trim(field.text) == L"Controller Settings")) ||
             trim(field.text) == L"Controller")) {
            continue;
        }
        if (versusMode && trim(field.text) == L"Controller Settings") continue;
        const bool lit =
            anyChosen ? field.chosen
                      : ((controllerSetting || pauseMenu) && unavailableFocus
                             ? field.listSelected
                             : (field.gold() || field.listSelected));
        // "BEST SCORE ---" is a label with no score behind it. The path name
        // and battle count are the useful part of the card.
        if (lit && field.text.rfind(L"BEST SCORE", 0) == 0 &&
            field.text.find(L"---") != std::wstring::npos) {
            continue;
        }
        const bool mainMenuNonChoice =
            isMainMenu(shown) &&
            (mainMenuAdvertField(field) || mainMenuDescriptionField(field));
        if (lit && !mainMenuNonChoice) {
            if (versionLabel(field.text)) continue;
            if (characterStory && g_storyGrid && isStoryTab(field)) continue;
            // Character select's heading and CPU tag are labels on the screen,
            // not the fighter under the cursor. Only the fighter name is read.
            if (characterSelect &&
                (isCharacterSelectHeading(field.text) || isCpuBadge(field.text))) {
                continue;
            }
            if (characterSelect && !opponentSelect && characterSelectCpuName(field)) continue;
            if (!selectedField) selectedField = &field;
            // The screen draws each row's assigned button as a picture, so the
            // layout has to be read from the screen's game object. Its binding
            // is part of the announcement and of the change key, which makes
            // an edit read back as soon as it is made.
            std::wstring text = field.text;
            if (controllerSetting) {
                const std::wstring binding = g_keyConfig ? g_keyConfig->binding(text) : L"";
                if (!binding.empty()) text += L", " + binding;
            }
            if ((controllerSetting || pauseMenu) && isUnavailableRow(field)) {
                text += L", unavailable";
            }
            selectedFields.push_back(&field);
            if (selectedTexts.insert(text).second) selected.push_back(text);
        }
        if (!anyChosen && !footer && field.y >= 960.0f && field.x < 400.0f &&
            !copyrightNotice(field.text) && !versionLabel(field.text) &&
            !gameOverOverlay(field.text) && !tipCounter(field.text)) {
            footer = &field;
        }
    }
    if (g_config.logFields && isMainMenu(shown)) {
        std::wstring sig = L"main menu state: selected [" + join(selected) + L"] footer [" +
                          (footer ? footer->text : L"") + L"] lit";
        for (const auto& field : shown) {
            if (!(field.gold() || field.listSelected || field.chosen)) continue;
            sig += L" {" + std::to_wstring(static_cast<int>(field.x)) + L"," +
                   std::to_wstring(static_cast<int>(field.y));
            if (field.gold()) sig += L" gold";
            if (field.listSelected) sig += L" list";
            if (field.chosen) sig += L" chosen";
            sig += L" " + trim(field.text).substr(0, 40) + L"}";
        }
        static std::wstring lastMenuState;
        if (sig != lastMenuState) {
            lastMenuState = sig;
            logLine(sig);
        }
    }
    // Random Stage Settings can be drawn as a bright row while the generic
    // gold/list-focus selection path misses it. It is a real Battle Settings
    // row, so make sure the bright row is in the selected set.
    if (isBattleSettingsScreen(shown)) {
        for (const auto& field : shown) {
            if (!field.gold() && !field.listSelected) continue;
            const std::wstring text = trim(field.text);
            if (text != L"Random Stage Settings") continue;
            if (std::find(selected.begin(), selected.end(), text) != selected.end()) break;
            selected.push_back(text);
            selectedFields.push_back(&field);
            if (!selectedField) selectedField = &field;
            break;
        }
    }
    // On the Controller Settings overlay, moving onto a disabled entry can
    // remove every gold marker. The disabled row is then the only grey row in
    // the bottom action column, so use it as the cursor when no row is
    // selected. This is the state in which Restore Previous Settings silently
    // disappeared from the reader.
    if (controllerSetting && selected.empty()) {
        for (const auto& field : shown) {
            if (!isUnavailableRow(field)) continue;
            if (field.x >= 400.0f || field.y < 700.0f) continue;
            if (!worthAnnouncing(field.text)) continue;
            selected.push_back(field.text + L", unavailable");
            selectedField = &field;
            break;
        }
    }
    bool characterSelectRandomOnly = false;
    if (characterSelect) characterSelectRandomOnly = characterSelectLabels(selected);
    const bool survivalChoice = survivalChoiceScreen(shown);
    // The gold difficulty label can briefly be the only selection while the
    // roster repaints. Recognise it even when the records that usually mark
    // the Survival screen have dropped out of the field list.
    bool difficultySelected = false;
    for (const auto& text : selected) {
        if (survivalDifficultyLabel(text)) {
            difficultySelected = true;
            break;
        }
    }
    if (survivalChoice || difficultySelected) orderSurvivalChoice(selected);
    bool survivalDifficultyOnly = false;
    if (difficultySelected) {
        survivalDifficultyOnly = true;
        for (const auto& text : selected) {
            if (!survivalDifficultyLabel(text)) {
                survivalDifficultyOnly = false;
                break;
            }
        }
    }
    // "Costume. DEFAULT" and "V-Skill. I - MATADOR TURN" are one row: the
    // panel's title and the value under the cursor. Moving sideways changes
    // only the value, so the title is context and is left out. Moving to the
    // other panel (V-Skill to V-TRIGGER, Costume to Color) changes the option
    // itself, so that title is read once with its value.
    bool panelRowSelected = false;
    for (const Field* label : selectedFields) {
        if (!label || !characterPanelLabel(label->text)) continue;
        for (const Field* value : selectedFields) {
            if (!value || value == label || characterPanelLabel(value->text)) continue;
            const bool sameHolder = label->chain.size() > 1 && value->chain.size() > 1 &&
                                    label->chain[1] == value->chain[1];
            if (sameHolder || std::fabs(label->y - value->y) <= 6.0f) {
                panelRowSelected = true;
                break;
            }
        }
        if (panelRowSelected) break;
    }
    if (!panelRowSelected) g_lastSpokenPanelTitle.clear();
    std::vector<std::wstring> unavailable;
    const bool listMenu = controllerSetting || pauseMenu;
    const float lastListX = controllerSetting ? g_lastControllerX : g_lastPauseX;
    const float lastListY = controllerSetting ? g_lastControllerY : g_lastPauseY;
    if (!controllerSetting) {
        g_lastControllerX = -1.0f;
        g_lastControllerY = -1.0f;
    }
    if (!pauseMenu || controllerSetting) {
        g_lastPauseX = -1.0f;
        g_lastPauseY = -1.0f;
    }
    // Moving past the top or bottom wraps to the other end. The rows between
    // the old and new y positions were not crossed, so do not announce them as
    // skipped when the cursor wraps.
    const bool pauseWrapped = pauseMenu && selectedField && lastListY >= 0.0f &&
                              std::fabs(selectedField->y - lastListY) > 400.0f;
    // Pause-menu grey rows can receive focus and are read then. Adding them as
    // skipped notes when the cursor jumps over one is noise there, for example
    // "Network Match Fight Request Settings, unavailable" between two ordinary
    // rows. The Controller Settings overlay still needs the notes because its
    // disabled actions can otherwise vanish silently.
    // Do not prepend a disabled row that the cursor merely passed over. The
    // selected row itself still reads with ", unavailable" when focused.
    const bool skippedNotes = !pauseMenu && !controllerSetting;
    if (skippedNotes && listMenu && selectedField && lastListX >= 0.0f && lastListY >= 0.0f &&
        !pauseWrapped && std::fabs(selectedField->x - lastListX) < 60.0f &&
        std::fabs(selectedField->y - lastListY) > 1.0f) {
        const float low = std::min(selectedField->y, lastListY);
        const float high = std::max(selectedField->y, lastListY);
        for (const auto& field : shown) {
            if (&field == selectedField || !isUnavailableRow(field)) continue;
            if (std::fabs(field.x - selectedField->x) >= 60.0f) continue;
            if (field.y <= low || field.y >= high) continue;
            if (!worthAnnouncing(field.text)) continue;
            const std::wstring note = field.text + L", unavailable";
            if (std::find(unavailable.begin(), unavailable.end(), note) == unavailable.end()) {
                unavailable.push_back(note);
            }
        }
    }
    std::wstring footerText = footer ? footer->text : L"";
    if (controllerSetting && trim(footerText) == L"Controller") footerText.clear();

    // On the Sound Settings and Screen Settings screens a left/right change
    // alters only the value. Remember the row so that a value change is spoken
    // alone, while moving to a different row still reads its label.
    OptionSelection option;
    bool optionValueOnly = false;
    const std::wstring optionTitle = optionScreenTitle(shown);
    const bool fightRequestScreen = networkFightRequestSettings(shown);
    // While the Network Match Fight Request Settings panel opens or repaints,
    // the pause row behind it can be the only gold field, while the footer
    // already shows the new row's description. Hold that intermediate state
    // so the title is not said with a description that belongs to another row.
    if (selected.size() == 1 &&
        trim(selected[0]) == L"Network Match Fight Request Settings" &&
        (fightRequestScreen || fightRequestSettingsFooter(footerText))) {
        g_pendingTexts.clear();
        return;
    }
    if (!selected.empty()) {
        option = optionSelection(shown, selectedFields);
    }
    if (option.valid) {
        optionValueOnly = g_lastOptionScreen == option.screen &&
                          g_lastOptionLabel == option.label &&
                          !g_lastOptionValue.empty() && g_lastOptionValue != option.value;
        g_lastOptionScreen = option.screen;
        g_lastOptionLabel = option.label;
        g_lastOptionValue = option.value;
    } else {
        g_lastOptionScreen.clear();
        g_lastOptionLabel.clear();
        g_lastOptionValue.clear();
        g_pendingOptionValueOnly = false;
    }

    // What is new since the previous read. A dialog's text arrives this way;
    // a selection move changes these keys too, but is spoken from the
    // selection below, which does not care about text that fades in and out.
    std::vector<std::wstring> appeared;
    std::set<std::wstring> current;
    for (const auto& field : shown) {
        const std::wstring key = keyFor(field);
        current.insert(key);
        if (!g_previousShown.count(key)) appeared.push_back(field.text);
    }
    g_previousShown = std::move(current);

    const auto now = Clock::now();
    if (g_config.logFields && isMainMenu(shown)) {
        logLine(L"menu: " + std::to_wstring(selected.size()) + L" selected, " +
                std::to_wstring(appeared.size()) + L" appeared");
        if (!appeared.empty()) logLine(L"menu text: " + join(appeared));
    }

    // While the card grid scrolls, its cursor tint can drop permanently. The
    // game leaves the cards visible but dim, so there is no gold selection to
    // read even after the page comes back. Keep the card the cursor last had
    // and restore it when that card is visible again.
    bool storyRestored = false;
    if (characterStory && g_storyGrid && !selected.empty()) {
        std::wstring card;
        const Field* cardField = nullptr;
        bool manyCards = false;
        for (const auto& field : shown) {
            if (!(field.gold() || field.listSelected)) continue;
            if (isStoryTab(field)) continue;
            const std::wstring name = storyCardName(field);
            if (name.empty()) continue;
            if (!card.empty() && card != name) {
                manyCards = true;
                break;
            }
            if (card.empty()) cardField = &field;
            card = name;
        }
        if (!manyCards && !card.empty() && cardField) {
            g_storyCardName = card;
            g_storyCardLines = selected;
            g_storyPageSlots = storyPageSlots(shown);
            g_storyAwaySlots.clear();
            g_storyCardX = cardField->x;
            g_storyCardY = cardField->y;
            g_storyCardAway = false;
            g_storyCardFallbackDone = false;
            g_storyCardLostAt = Clock::time_point::min();
        }
    } else if (characterStory && g_storyGrid) {
        const auto currentSlots = storyPageSlots(shown);
        size_t pageMatches = 0;
        for (const auto& slot : currentSlots) {
            if (g_storyPageSlots.count(slot)) ++pageMatches;
        }
        const bool pageBack =
            storyCardVisible(shown, g_storyCardName) || pageMatches >= 3;
        if (!pageBack) {
            if (currentSlots == g_storyAwaySlots) {
                g_lastKey.clear();
                g_pendingTexts.clear();
                return;
            }
            const Field* next = storyCardAtSlot(shown, g_storyCardX, g_storyCardY);
            const std::wstring nextName = next ? storyCardName(*next) : L"";
            if (!nextName.empty() && nextName != g_storyCardName) {
                std::vector<std::wstring> lines = storyCardLinesAt(shown, *next);
                if (lines.empty()) lines.push_back(nextName);
                selected = lines;
                storyRestored = true;
                g_storyAwaySlots = currentSlots;
                g_storyCardAway = false;
                g_storyCardFallbackDone = false;
                g_storyCardLostAt = Clock::time_point::min();
                g_lastKey.clear();
                logLine(L"story card page: " + join(selected));
            } else {
                g_storyCardAway = true;
                g_storyCardFallbackDone = false;
                g_storyCardLostAt = Clock::time_point::min();
                g_lastKey.clear();
                g_pendingTexts.clear();
                return;
            }
        }
        if (pageBack) {
            g_storyAwaySlots.clear();
            if (!g_storyCardFallbackDone &&
                g_storyCardLostAt == Clock::time_point::min()) {
                g_storyCardLostAt = storyNow;
            }
            const bool held =
                storyNow - g_storyCardLostAt >= std::chrono::milliseconds(300);
            const bool quiet = g_lastSpokenAt == Clock::time_point::min() ||
                               storyNow - g_lastSpokenAt >= std::chrono::milliseconds(1200);
            if (!g_storyCardFallbackDone && !g_storyCardAway && (!held || !quiet)) {
                g_pendingTexts.clear();
                return;
            }
            if (!g_storyCardFallbackDone && !g_storyCardLines.empty()) {
                selected = g_storyCardLines;
                storyRestored = true;
                g_storyCardAway = false;
                g_storyCardFallbackDone = true;
                g_storyCardLostAt = Clock::time_point::min();
                g_lastKey.clear();
                logLine(L"story card fallback: " + join(selected));
            }
        }
        if (selected.empty()) {
            g_lastKey.clear();
            g_pendingTexts.clear();
            return;
        }
    }

    // The command list draws its tab with a gold border image, not gold text,
    // so the normal selected-row path has nothing to hold onto. Read the
    // panel itself; a tab change is a new screen and reads its own moves.
    {
        const bool commandScreen = isCommandScreen(shown);
        CommandPanel panel;
        if (commandPanelLines(shown, commandScreen, panel)) {
            const std::wstring context = panel.name + L"\x1f" + panel.tab;
            const bool contextChanged = context != g_lastPanelContext;
            if (panel.key != g_pendingKey) {
                g_pendingKey = panel.key;
                // The moves paint a frame before the name and the tab. Hold
                // the first panel or a tab change long enough to collect all
                // three. A row move within the same tab is just cursor
                // navigation; the full-panel settle there is heard as lag.
                const int settle =
                    contextChanged
                        ? (g_config.announceDelayMs < 500 ? 500 : g_config.announceDelayMs)
                        : g_config.announceDelayMs;
                g_pendingAt = now + std::chrono::milliseconds(settle);
                return;
            }
            if (now < g_pendingAt || panel.key == g_lastKey) return;

            // Say the character, tab and footer when the panel or its tab
            // changes. Moving the cursor down a row says only that move.
            std::vector<std::wstring> lines;
            if (contextChanged && !panel.name.empty()) lines.push_back(panel.name);
            if (contextChanged && !panel.tab.empty()) lines.push_back(panel.tab);
            for (const auto& text : panel.row) {
                if (std::find(lines.begin(), lines.end(), text) == lines.end()) {
                    lines.push_back(text);
                }
            }
            if (contextChanged && !panel.footer.empty()) lines.push_back(panel.footer);
            if (!lines.empty() && !recentlySaid(lines)) {
                say(lines, true);
                logLine(L"  command row: " + std::to_wstring(panel.row.size()) + L" lines");
            }
            g_lastPanelContext = context;
            g_lastKey = panel.key;
            g_pendingTexts.clear();
            return;
        }
        // The tab strip is on screen but the cursor row has not painted yet.
        // Wait for it: reading the body here is what dumped the whole list.
        if (commandScreen) return;
    }

    if (!selected.empty()) {
        // The question belongs to the prompt, not to the focused button.
        // Gather it on every pass and remember the text: a move between Yes
        // and No then says only the button that changed. Other buttons are
        // left out by kind and by length, so both are never read as one line.
        std::vector<std::wstring> question;
        if (anyChosen) {
            for (const auto& field : shown) {
                if (gameOverOverlay(field.text) || copyrightNotice(field.text) ||
                    tipCounter(field.text)) {
                    continue;
                }
                if (field.chosen || field.button) continue;
                if (field.text.size() <= 24) continue;
                if (std::find(field.chain.begin(), field.chain.end(), chosenPanel) ==
                    field.chain.end()) {
                    continue;
                }
                if (std::find(field.chain.begin(), field.chain.end(), chosenGroup) !=
                    field.chain.end()) {
                    continue;
                }
                if (std::find(question.begin(), question.end(), field.text) == question.end()) {
                    question.push_back(field.text);
                }
            }
        }
        const std::wstring questionKey = join(question);
        const bool newQuestion =
            anyChosen && !questionKey.empty() && questionKey != g_lastQuestion;

        std::vector<std::wstring> blurbs;
        if (g_config.readBlurbs && isArcadePathScreen(shown)) {
            blurbs = arcadePathBlurbs(shown);
        }

        std::wstring key = join(selected);
        key += L"\x1f";
        key += footerText;
        for (const auto& text : blurbs) {
            key += L"\x1f";
            key += text;
        }
        if (anyChosen) {
            key += L"\x1f" + std::to_wstring(chosenGroup) + L"\x1f" + questionKey;
        }
        if (option.valid) {
            key += L"\x1foption\x1f" + option.screen + L"\x1f" + option.label + L"\x1f" +
                   option.value;
        }

        // A lone difficulty right after a fighter card was spoken is the
        // roster repainting between cards, so hold it so a card change stays
        // quiet. A difficulty move changes the footer description and has no
        // fighter in the last selection, so it reads at once.
        const bool survivalCardRepaint =
            survivalDifficultyOnly && g_survivalCard &&
            (footerText.empty() || footerText == g_lastFooter);
        if (storyRestored) {
            // The grid only exposes the synthesized card for one poll. Do not
            // wait for the normal second poll before speaking it.
            g_pendingKey = key;
        } else {
            if (key != g_pendingKey) {
                if (g_config.logFields && isMainMenu(shown)) {
                    logLine(L"menu selected: " + key);
                }
                // Remember that the row actually changed. Moving down and
                // straight back up must read the row again instead of being
                // swallowed by the g_lastKey/recentlySaid redraw guards.
                if (join(selected) != g_lastSpokenSelection) {
                    g_selectionMoved = true;
                }
                g_pendingKey = key;
                // Keep "only the value" through the settle delay. The next
                // poll has the same value, so recomputing it there would fall
                // back to the whole row.
                g_pendingOptionValueOnly = optionValueOnly;
                // A badge-only poll can be the random tile, or it can be the
                // player tag that paints a frame before a fighter's name. Give
                // the name time to arrive before naming the random slot.
                const int settle =
                    (characterSelect && characterSelectRandomOnly)
                        ? std::max(900, g_config.announceDelayMs)
                        : (survivalCardRepaint
                               ? std::max(1200, g_config.announceDelayMs)
                               : g_config.announceDelayMs);
                g_pendingAt = now + std::chrono::milliseconds(settle);
                return;
            }
            // While the card grid loads a new page its fields keep arriving.
            // Keep holding a lone difficulty until the page stops changing.
            // Never shorten the hold that is already pending.
            if (survivalCardRepaint && !appeared.empty()) {
                const auto extend = now + std::chrono::milliseconds(500);
                if (extend > g_pendingAt) g_pendingAt = extend;
                return;
            }
            // A prompt draws its question a moment after its first button.
            // Hold that first announcement until the panel stops changing;
            // later moves between its buttons are not held.
            if (newQuestion && !appeared.empty()) {
                g_pendingAt = now + std::chrono::milliseconds(500);
                return;
            }
            if (now < g_pendingAt || (key == g_lastKey && !g_selectionMoved)) return;
        }

        std::vector<std::wstring> lines;
        std::wstring panelTitle;
        const bool onlyValue = option.valid && (optionValueOnly || g_pendingOptionValueOnly);
        if (onlyValue) {
            lines.push_back(option.value);
        } else {
            if (newQuestion) {
                lines = question;
                g_lastQuestion = questionKey;
            }
            for (const auto& text : unavailable) {
                if (std::find(lines.begin(), lines.end(), text) == lines.end()) {
                    lines.push_back(text);
                }
            }
            const bool demonstrationScreen = isDemonstrationScreen(shown);
            for (const auto& text : selected) {
                // The Demonstrations heading is context for the volume and
                // lesson rows below it, not a prefix for every announcement.
                if (demonstrationScreen && selected.size() > 1 &&
                    trim(text) == L"Demonstrations") {
                    continue;
                }
                // The pause-menu row that opened the fight request settings
                // screen stays gold behind it. Do not repeat that screen
                // title before every setting row.
                if (fightRequestScreen && selected.size() > 1 &&
                    trim(text) == L"Network Match Fight Request Settings") {
                    continue;
                }
                // On Sound/Screen Settings the title is already the screen
                // name; do not repeat it before every row. The panel title can
                // have a suffix, while the OPTIONS menu row behind it is just
                // "Screen Settings", so suppress both forms.
                if (!optionTitle.empty() && selected.size() > 1 &&
                    (text == optionTitle || text.rfind(L"Sound Settings", 0) == 0 ||
                     text.rfind(L"Screen Settings", 0) == 0 ||
                     text.rfind(L"Other Settings", 0) == 0 ||
                     text.rfind(L"Graphics Settings", 0) == 0)) {
                    continue;
                }
                if (characterPanelLabel(text)) {
                    // This panel's title was said on entering it; say it again
                    // only when the cursor moved to a different panel.
                    if (text == g_lastSpokenPanelTitle) continue;
                    panelTitle = text;
                }
                if (std::find(lines.begin(), lines.end(), text) == lines.end()) {
                    lines.push_back(text);
                }
            }
            for (const auto& text : blurbs) {
                if (std::find(lines.begin(), lines.end(), text) == lines.end()) {
                    lines.push_back(text);
                }
            }
            if (!footerText.empty() && footerText != g_lastFooter) lines.push_back(footerText);
        }
        const bool repeated = !storyRestored && !g_selectionMoved && recentlySaid(lines);
        if (!repeated) say(lines, true);
        if (isMainMenu(shown)) {
            g_mainMenuEntrySpoken = true;
            g_mainMenuFocus = selectedField ? trim(selectedField->text) : L"";
            g_mainMenuFocusDesc = footerText;
            g_mainMenuPendingKey.clear();
            g_mainMenuLastKey.clear();
            g_mainMenuAt = Clock::time_point::min();
        }
        if (!panelTitle.empty()) g_lastSpokenPanelTitle = panelTitle;
        if (controllerSetting && selectedField) {
            g_lastControllerX = selectedField->x;
            g_lastControllerY = selectedField->y;
        }
        if (pauseMenu && !controllerSetting && selectedField) {
            g_lastPauseX = selectedField->x;
            g_lastPauseY = selectedField->y;
        }
        if (repeated) return;
        g_pendingTexts.clear();
        g_lastKey = key;
        g_lastSpokenSelection = join(selected);
        g_survivalCard = false;
        if (survivalChoice) {
            for (const auto& text : selected) {
                if (survivalFighterLine(text)) {
                    g_survivalCard = true;
                    break;
                }
            }
        }
        g_selectionMoved = false;
        g_pendingOptionValueOnly = false;
        g_lastFooter = footerText;
        if (g_config.logFields) {
            for (const auto& field : shown) {
                logLine(L"  field " + std::to_wstring(static_cast<int>(field.x)) + L"," +
                        std::to_wstring(static_cast<int>(field.y)) + L" " + field.text);
            }
        }
        return;
    }

    // CFN's horizontal tab bar is a cursor row without gold text. Read its tab
    // changes at menu speed; the rest of the CFN screen keeps its own paths.
    if (handleCfnTabs(shown, now)) return;

    // A live fight clock means the HUD is drawing counters and damage numbers.
    // They are not menu text, and the round and knockout calls come from
    // updateFight. Stay quiet here until the clock is gone.
    if (g_fightClock > 0) {
        g_pendingTexts.clear();
        return;
    }

    // The main menu with the cursor on the advert banner or icon row has no
    // gold row; read the banner and its description instead of dropping the
    // menu text.
    if (handleMainMenuBanner(shown, now)) return;

    // Nothing selected: this is a prompt, a toast or a status line. Collect
    // what appears and speak once the screen has stopped changing, so a menu
    // building itself is not read out one word at a time. A menu's footer is
    // skipped: it arrives a moment before the gold entry on the same screen,
    // and would otherwise be read alone and again with the entry.
    const bool quickMenu = characterSelect || isMainMenu(shown);
    const bool arcadePath = isArcadePathScreen(shown);
    const bool cfnBar = cfnBarOnScreen(shown);
    bool promptBodyPending = false;
    for (const auto& field : shown) {
        if (field.y >= 960.0f && field.x < 400.0f) continue;
        if (cfnBar && cfnTabLabel(field)) continue;
        // A Survival difficulty label is always part of the selection and is
        // read there. While the roster repaints with no gold row it is not new
        // screen text to read.
        if (survivalDifficultyLabel(field.text)) continue;
        // The login popup body sits in a fixed panel and can run past 400
        // characters (for example the Network Battles and Dojos notices).
        const bool popupBodySlot = field.x >= 300.0f && field.x < 600.0f &&
                                   field.y >= 600.0f && field.y < 680.0f;
        if (field.text.size() > (popupBodySlot ? 700u : 400u)) continue;
        const std::wstring trimmed = trim(field.text);
        // The main menu's bottom status row ("Fight Request OFF") and the login
        // notice's heading paint before the mode labels, when isMainMenu does
        // not match yet. They are not new screen text: the notice handler
        // reads the heading with the missions once the panel is complete.
        if (trimmed == L"Top User" || trimmed == L"All User" || trimmed == L"Active User" ||
            trimmed == L"Fight Request OFF" || trimmed == L"Fight Request ON" ||
            trimmed == L"Current Missions") {
            continue;
        }
        if (!g_config.readBlurbs && arcadePath && isArcadePathBlurb(field)) continue;
        if (controllerSetting &&
            (trim(field.text) == L"Controller Setting" ||
             trim(field.text) == L"Controller Settings" ||
             trim(field.text) == L"Controller")) {
            continue;
        }
        if (versusMode && trim(field.text) == L"Controller Settings") continue;
        // The random tile's "???" is real content, but has no letters for the
        // usual worthAnnouncing filter, so translate it before that filter.
        // Only new text counts; otherwise an unchanged tile would be repeated
        // after every poll.
        if (characterSelect && isCharacterSelectRandom(field, opponentSelect)) {
            if (std::find(appeared.begin(), appeared.end(), field.text) != appeared.end() &&
                std::find(g_pendingTexts.begin(), g_pendingTexts.end(), L"Random select") ==
                    g_pendingTexts.end()) {
                g_pendingTexts.push_back(L"Random select");
            }
            continue;
        }
        if (!worthAnnouncing(field.text)) continue;
        // CPU, 1P and 2P are roster labels, not new screen text. The CPU's own
        // fighter name is not the pick the player is making on the P1 screen,
        // but it is the pick on opponent select.
        if (characterSelect && isSideBadge(field.text)) continue;
        if (characterSelect && !opponentSelect && characterSelectCpuName(field)) continue;
        if (std::find(appeared.begin(), appeared.end(), field.text) == appeared.end()) continue;
        if (std::find(g_pendingTexts.begin(), g_pendingTexts.end(), field.text) ==
            g_pendingTexts.end()) {
            g_pendingTexts.push_back(field.text);
            if (field.x >= 480.0f && field.x < 600.0f && std::fabs(field.y - 440.0f) <= 5.0f &&
                field.tint[3] > 0.01f && field.tint[3] < 0.95f) {
                promptBodyPending = true;
            }
        }
    }
    if (!appeared.empty()) {
        // Prompts build themselves a button at a time; give them longer to
        // finish than a menu entry needs. A character name, a menu icon or a
        // short menu label is not a prompt: waiting half a second there is
        // heard as the cursor lagging. A long line means a question or a
        // description is still arriving, so keep the longer settle for it.
        bool longLine = false;
        for (const auto& line : g_pendingTexts) {
            if (line.size() >= 24) {
                longLine = true;
                break;
            }
        }
        int settle = (quickMenu && !longLine)
                         ? g_config.announceDelayMs
                         : (g_config.announceDelayMs < 500 ? 500 : g_config.announceDelayMs);
        // A prompt's Close button can paint later than 500 ms. Wait longer
        // before the generic path reads the question alone, so the prompt
        // path can read the question and the button once.
        if (promptBodyPending && settle < 1000) settle = 1000;
        if (g_config.logFields && quickMenu) {
            logLine(L"menu settle: " + std::to_wstring(settle) + L" ms for " +
                    join(g_pendingTexts));
        }
        g_pendingTextsAt = now + std::chrono::milliseconds(settle);
    }
    if (g_pendingTexts.empty() || now < g_pendingTextsAt) return;
    std::vector<std::wstring> lines = g_pendingTexts;
    g_pendingTexts.clear();
    if (characterSelect) characterSelectLabels(lines);
    if (survivalChoice) orderSurvivalChoice(lines);
    if (lines.size() > 4) {
        // A login popup's paragraph can arrive in the same poll as the main
        // menu header labels. Keep the long text and drop only the labels.
        std::vector<std::wstring> bodies;
        for (const auto& line : lines) {
            if (line.size() >= 60) bodies.push_back(line);
        }
        if (bodies.empty() || bodies.size() > 4) return;
        lines.swap(bodies);
    }
    if (!recentlySaid(lines) && !recentlyCovered(lines)) say(lines, true);
    g_lastKey.clear();
}

void handle(Action action) {
    switch (action) {
        case Action::Repeat:
            if (g_lastLines.empty()) {
                say({L"Nothing to repeat."}, true);
            } else {
                say(g_lastLines, true);
            }
            break;
        case Action::NextLine:
        case Action::PreviousLine: {
            if (g_lastLines.empty()) {
                say({L"Nothing to review."}, true);
                break;
            }
            const int count = static_cast<int>(g_lastLines.size());
            if (g_reviewIndex < 0) {
                g_reviewIndex = action == Action::NextLine ? 0 : count - 1;
            } else {
                g_reviewIndex += action == Action::NextLine ? 1 : -1;
                g_reviewIndex = std::clamp(g_reviewIndex, 0, count - 1);
            }
            const std::wstring prefix = L"Line " + std::to_wstring(g_reviewIndex + 1) + L" of " +
                                        std::to_wstring(count) + L". ";
            speech::speak(prefix + g_lastLines[static_cast<size_t>(g_reviewIndex)], true);
            logLine(L"review: " + prefix + g_lastLines[static_cast<size_t>(g_reviewIndex)]);
            break;
        }
        case Action::ReadAll: {
            auto shown = onScreen(g_reader.read());
            dropFaded(shown);
            const bool characterSelect = isCharacterSelect(shown);
            const bool stageSelect = isStageSelect(shown);
            std::vector<std::wstring> lines;
            std::set<std::wstring> seen;
            for (const auto& field : shown) {
                if (gameOverOverlay(field.text) || copyrightNotice(field.text) ||
                    tipCounter(field.text)) {
                    continue;
                }
                std::wstring text = field.text;
                if (stageSelect && randomStageName(field)) text = L"Random stage";
                if (!seen.insert(text).second) continue;
                lines.push_back(text);
                if (lines.size() >= 60) break;
            }
            if (characterSelect) characterSelectLabels(lines);
            if (lines.empty()) {
                say({L"Nothing to read yet."}, true);
            } else {
                say(lines, true);
            }
            break;
        }
        case Action::Toggle:
            g_enabled = !g_enabled;
            if (!g_enabled) radar::update(false);
            speech::speak(g_enabled ? L"Narration on." : L"Narration off.", true);
            logLine(g_enabled ? L"narration on" : L"narration off");
            break;
        case Action::Status:
            status();
            break;
        case Action::Snapshot:
            snapshot();
            break;
        case Action::Silence:
            speech::stop();
            break;
        case Action::YourStats:
            announceStats(false);
            break;
        case Action::OpponentStats:
            announceStats(true);
            break;
        case Action::FightClock:
            announceClock();
            break;
        case Action::ToggleRadar:
            radar::setEnabled(!radar::enabled());
            speech::speak(radar::enabled() ? L"Radar on." : L"Radar off.", true);
            break;
        case Action::DescribeRadar:
            say({radar::describe()}, true);
            break;
        case Action::MacroCritical:
        case Action::MacroVSkill:
        case Action::MacroVTrigger: {
            const macro::Kind kind = action == Action::MacroCritical   ? macro::Kind::Critical
                                     : action == Action::MacroVSkill ? macro::Kind::VSkill
                                                                     : macro::Kind::VTrigger;
            const std::wstring line =
                macro::trigger(kind, g_playerName, radar::playerFacingRight(), g_config);
            say({line}, true);
            break;
        }
        case Action::InstallUpdate: {
            if (update::accepted()) {
                say({update::acceptedText()}, true);
            } else if (update::available()) {
                if (update::accept()) {
                    say({update::acceptedText()}, true);
                } else {
                    say({L"Could not start the update installer."}, true);
                }
            } else {
                say({L"No update is available."}, true);
            }
            break;
        }
    }
}

// A newer release is offered once on the main menu, after the menu speech has
// been quiet for a moment so the offer is not cut off. Accepting with the
// update hotkey lets the helper install it when the game closes.
void maybeOfferUpdate(const std::vector<Field>& shown) {
    if (g_updateOfferSpoken || update::accepted() || !update::available()) return;
    if (!isMainMenu(shown) || !g_mainMenuEntrySpoken) return;
    // Login notices and the Message Log can sit over the main menu fields.
    // Wait until they are gone so they do not interrupt the offer.
    if (g_noticeActive || g_messageLogActive) return;
    const auto now = Clock::now();
    if (now - g_lastSpokenAt < std::chrono::milliseconds(3000)) return;
    if (!g_pendingTexts.empty() || !g_pendingResult.empty()) return;
    const std::wstring offer = update::offerText(hotkeys::updateKeySpoken());
    if (offer.empty()) return;
    g_updateOfferSpoken = true;
    say({offer}, true);
    logLine(L"update: offer spoken");
}

void loop() {
    auto nextScan = Clock::now();
    int emptyScans = 0;
    bool sawForeground = false;
    while (g_running && !g_stopRequested) {
        {
            std::deque<Action> actions;
            {
                std::lock_guard<std::mutex> lock(g_actionsLock);
                actions.swap(g_actions);
            }
            for (Action action : actions) handle(action);
        }

        const bool focused = gameHasFocus();
        if (focused && !sawForeground) {
            // After Alt+Tab the game window can be in front while keyboard
            // focus stays behind, and a screen reader can miss the switch.
            // Fix both as soon as the game window comes to the front. The
            // main window is the target, so a helper window cannot take it.
            const HWND game = gameWindow();
            if (game) {
                const HWND before = GetForegroundWindow();
                const int fix = repairGameFocus(game);
                const bool front = GetForegroundWindow() == game;
                // A screen reader drops a foreground event for a window that is
                // not the foreground window, so send it only when it is there.
                if (front) notifyForeground(game);
                const wchar_t* result = L"focus repair failed";
                if (fix == 1) result = L"already in front and focused";
                if (fix == 2) result = L"keyboard focus moved to the game";
                if (fix == 3) result = L"main game window brought to the front";
                logLine(std::wstring(L"focus: game window came to front, ") + result +
                        L"; main: " + windowLabel(game) + L"; before: " + windowLabel(before) +
                        (front ? L"; foreground event sent" : L"; main window not in front, no event sent"));
            } else {
                logLine(L"focus: main game window not found, foreground: " +
                        windowLabel(GetForegroundWindow()));
            }
        }
        sawForeground = focused;
        if (!focused && !g_config.narrateInBackground) {
            if (g_wasFocused) {
                // Dropping the last screen means coming back announces where
                // the cursor is rather than staying silent.
                g_lastKey.clear();
                g_lastFooter.clear();
                g_previousShown.clear();
                g_pendingTexts.clear();
                speech::stop();
                radar::update(false);
            }
            g_wasFocused = false;
            // The game can be logging in while another window is in front,
            // or waiting for the license agreement or privacy policy to be
            // accepted. Watch for those screens and take focus then, so the
            // player does not have to Alt+Tab back to the game.
            const auto idleNow = Clock::now();
            if (idleNow >= nextScan) {
                g_reader.scan(false);
                if (g_reader.fieldCount() == 0 && ++emptyScans >= 2) {
                    g_reader.scan(true);
                    emptyScans = 0;
                }
                nextScan = Clock::now() + std::chrono::milliseconds(g_config.scanMs);
                noteStartupFocus(onScreen(g_reader.read()));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            continue;
        }
        if (!g_wasFocused) g_lastKey.clear();
        g_wasFocused = true;

        const auto now = Clock::now();
        if (now >= nextScan) {
            g_reader.scan(false);
            if (g_reader.fieldCount() == 0 && ++emptyScans >= 2) {
                g_reader.scan(true);
                emptyScans = 0;
            }
            nextScan = Clock::now() + std::chrono::milliseconds(g_config.scanMs);
        }
        if (g_enabled) {
            const auto frameStart = Clock::now();
            auto shown = onScreen(g_reader.read());
            updateFight(shown);
            poll(shown);
            maybeOfferUpdate(shown);
            const auto frameMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     Clock::now() - frameStart)
                                     .count();
            if (frameMs >= 150) {
                logLine(L"slow: read, fight and poll took " + std::to_wstring(frameMs) +
                        L" ms for " + std::to_wstring(shown.size()) + L" fields");
            }
        } else {
            radar::update(false);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(g_config.pollMs));
    }
}

}  // namespace

void start() {
    if (g_running) return;
    g_config = loadConfig();
    g_enabled = g_config.enabled;

    speech::init(g_config.rate, g_config.speechBackend);

    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    g_reader = Reader(g_base);
    g_fight = std::make_unique<FightReader>(g_base);
    g_keyConfig = std::make_unique<KeyConfigReader>(g_base);
    if (!g_reader.verifyBuild()) {
        logLine(L"this executable does not match the mod's offsets; narration is off");
        speech::speak(L"SSFV: this version of Street Fighter V is not supported yet.", true);
        return;
    }
    radar::start(g_base, g_config);

    g_running = true;
    g_thread = std::thread(loop);
    // Detached: the game exits without unloading the DLL, and a joinable
    // std::thread destroyed by the CRT at process exit calls terminate.
    g_thread.detach();
    update::start(g_config.checkUpdates);
    logLine(L"narrator started");
}

void post(Action action) {
    {
        std::lock_guard<std::mutex> lock(g_actionsLock);
        g_actions.push_back(action);
    }
}

void requestStop() {
    g_stopRequested = true;
    g_running = false;
    macro::requestStop();
    radar::requestStop();
}

void shutdown() {
    if (!g_running) return;
    requestStop();
    if (g_thread.joinable()) g_thread.join();
    speech::shutdown();
    logLine(L"narrator stopped");
}

}  // namespace narrator
}  // namespace ssfv
