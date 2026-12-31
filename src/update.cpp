#include "update.h"

#include "common.h"
#include "version.h"

#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>

namespace ssfv {
namespace update {
namespace {

constexpr wchar_t kApiUrl[] = L"https://api.github.com/repos/seedy60/SSFV/releases/latest";
constexpr wchar_t kDownloadBase[] = L"https://github.com/seedy60/SSFV/releases/download/";

std::atomic<bool> g_running{false};
std::atomic<bool> g_stop{false};
std::thread g_thread;

std::mutex g_lock;
bool g_checked = false;
bool g_available = false;
bool g_accepted = false;
std::wstring g_tag;
std::wstring g_downloadUrl;
std::wstring g_status = L"Update check has not finished.";

std::wstring displayVersion(const std::wstring& tag) {
    if (!tag.empty() && (tag[0] == L'v' || tag[0] == L'V')) return tag.substr(1);
    return tag;
}

// Minimal HTTPS GET. The release API answers with a small JSON document.
bool httpGet(const std::wstring& url, std::string& body) {
    if (url.rfind(L"https://", 0) != 0) return false;
    const std::wstring rest = url.substr(8);
    const size_t slash = rest.find(L'/');
    const std::wstring host = slash == std::wstring::npos ? rest : rest.substr(0, slash);
    const std::wstring path = slash == std::wstring::npos ? L"/" : rest.substr(slash);
    if (host.empty()) return false;

    HINTERNET session =
        WinHttpOpen(L"SSFV", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 5000, 5000, 8000, 8000);

    bool ok = false;
    HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (connect) {
        HINTERNET request =
            WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (request) {
            std::wstring headers = L"User-Agent: SSFV/";
            headers += kVersion;
            headers +=
                L"\r\nAccept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
            if (WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1),
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(request, nullptr)) {
                DWORD status = 0;
                DWORD size = sizeof(status);
                if (WinHttpQueryHeaders(request,
                                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                                        WINHTTP_NO_HEADER_INDEX) &&
                    status == 200) {
                    ok = true;
                    for (;;) {
                        DWORD availableBytes = 0;
                        if (!WinHttpQueryDataAvailable(request, &availableBytes)) {
                            ok = false;
                            break;
                        }
                        if (availableBytes == 0) break;
                        std::string chunk(availableBytes, '\0');
                        DWORD read = 0;
                        if (!WinHttpReadData(request, chunk.data(), availableBytes, &read)) {
                            ok = false;
                            break;
                        }
                        body.append(chunk.data(), read);
                        if (body.size() > 1024 * 1024) {
                            ok = false;
                            break;
                        }
                    }
                }
            }
            WinHttpCloseHandle(request);
        }
        WinHttpCloseHandle(connect);
    }
    WinHttpCloseHandle(session);
    return ok;
}

// Reads a JSON string value that follows a key.
bool jsonString(const std::string& body, const std::string& key, size_t from, size_t& at,
                std::string& out) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = body.find(needle, from);
    if (pos == std::string::npos) return false;
    pos = body.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < body.size() &&
           (body[pos] == ' ' || body[pos] == '\t' || body[pos] == '\r' || body[pos] == '\n')) {
        ++pos;
    }
    if (pos >= body.size() || body[pos] != '"') return false;
    ++pos;
    std::string value;
    while (pos < body.size()) {
        const char c = body[pos++];
        if (c == '"') {
            out = value;
            at = pos;
            return true;
        }
        if (c == '\\' && pos < body.size()) {
            const char e = body[pos++];
            if (e == 'n') value.push_back('\n');
            else if (e == 'r') value.push_back('\r');
            else if (e == 't') value.push_back('\t');
            else value.push_back(e);
        } else {
            value.push_back(c);
        }
    }
    return false;
}

std::string lower(std::string text) {
    for (char& c : text) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return text;
}

std::wstring findDownloadUrl(const std::string& body, const std::wstring& tag) {
    size_t at = 0;
    std::string url;
    while (jsonString(body, "browser_download_url", at, at, url)) {
        const std::string lowered = lower(url);
        if (lowered.size() >= 9 &&
            lowered.compare(lowered.size() - 9, 9, "/ssfv.zip") == 0) {
            return wide(url);
        }
    }
    // The project has always named its archive SSFV.zip; fall back to the
    // release download path when the asset list changes shape.
    return std::wstring(kDownloadBase) + tag + L"/SSFV.zip";
}

std::vector<int> versionParts(const std::string& tag) {
    std::vector<int> parts;
    int current = 0;
    bool haveDigit = false;
    for (char c : tag) {
        if (c >= '0' && c <= '9') {
            current = current * 10 + (c - '0');
            haveDigit = true;
        } else if (c == '.') {
            if (!haveDigit) return {};
            parts.push_back(current);
            current = 0;
            haveDigit = false;
        } else if (!parts.empty() || haveDigit) {
            break;  // suffix such as -beta
        }
        // Characters before the first number, such as a leading "v", are skipped.
    }
    if (haveDigit) parts.push_back(current);
    return parts;
}

bool isNewer(const std::vector<int>& remote, const std::vector<int>& local) {
    const size_t count = std::max(remote.size(), local.size());
    for (size_t i = 0; i < count; ++i) {
        const int a = i < remote.size() ? remote[i] : 0;
        const int b = i < local.size() ? local[i] : 0;
        if (a != b) return a > b;
    }
    return false;
}

void checkForUpdate() {
    Sleep(3000);
    if (g_stop.load()) return;
    logLine(L"update: checking " + std::wstring(kApiUrl));
    std::string body;
    if (!httpGet(kApiUrl, body)) {
        {
            std::lock_guard<std::mutex> lock(g_lock);
            g_checked = true;
            g_status = L"Update check failed.";
        }
        logLine(L"update: check failed");
        return;
    }
    size_t at = 0;
    std::string tag;
    if (!jsonString(body, "tag_name", 0, at, tag) || tag.empty()) {
        {
            std::lock_guard<std::mutex> lock(g_lock);
            g_checked = true;
            g_status = L"Update check failed.";
        }
        logLine(L"update: release tag not found in the reply");
        return;
    }
    const std::wstring wideTag = wide(tag);
    const std::wstring url = findDownloadUrl(body, wideTag);
    const bool newer = isNewer(versionParts(tag), versionParts(utf8(kVersion)));
    const std::wstring display = displayVersion(wideTag);
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_checked = true;
        g_tag = wideTag;
        g_downloadUrl = url;
        g_available = newer;
        if (newer) {
            g_status = L"Update " + display + L" is available.";
        } else {
            g_status = L"Up to date.";
        }
    }
    if (newer) {
        logLine(L"update: release " + wideTag + L" is newer than " + kVersion);
    } else {
        logLine(L"update: release " + wideTag + L" is not newer than " + kVersion);
    }
}

std::string safeName(const std::wstring& tag) {
    std::string out;
    for (wchar_t c : tag) {
        if (iswalnum(c) || c == L'.' || c == L'-' || c == L'_') {
            out.push_back(static_cast<char>(c));
        }
    }
    return out.empty() ? "latest" : out;
}

// Runs after the user accepts. It downloads and unpacks the release while the
// game is still open, waits for the game process to exit, and only then copies
// the new DLLs into the game folder. The user's ssfv.ini is left alone.
constexpr char kHelperScript[] = R"PS(
param(
    [int]$GamePid,
    [string]$Url,
    [string]$ZipPath,
    [string]$Target,
    [string]$LogPath,
    [string]$Tag
)
$ErrorActionPreference = 'Stop'
function Write-Log([string]$Message) {
    try {
        Add-Content -LiteralPath $LogPath -Value ("[{0}] {1}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $Message) -Encoding UTF8
    } catch {}
}
try {
    Write-Log "Update $Tag helper started for game process $GamePid"
    $folder = Split-Path -Parent $ZipPath
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force }
    Write-Log "Downloading $Url"
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri $Url -OutFile $ZipPath -UseBasicParsing -Headers @{ 'User-Agent' = 'SSFV-updater' }
    Write-Log ("Downloaded {0} bytes" -f (Get-Item -LiteralPath $ZipPath).Length)
    $extract = Join-Path $folder 'files'
    if (Test-Path -LiteralPath $extract) { Remove-Item -LiteralPath $extract -Recurse -Force }
    Expand-Archive -LiteralPath $ZipPath -DestinationPath $extract -Force
    $newDll = Get-ChildItem -LiteralPath $extract -Recurse -Filter 'xinput1_3.dll' | Select-Object -First 1
    $newPrism = Get-ChildItem -LiteralPath $extract -Recurse -Filter 'prism.dll' | Select-Object -First 1
    if (-not $newDll -or -not $newPrism) { throw 'The update archive is missing xinput1_3.dll or prism.dll.' }
    Write-Log 'Waiting for Street Fighter V to close'
    if ($GamePid -gt 0) {
        $deadline = (Get-Date).AddHours(24)
        while ((Get-Date) -lt $deadline) {
            $proc = Get-Process -Id $GamePid -ErrorAction SilentlyContinue
            if (-not $proc) { break }
            Start-Sleep -Milliseconds 500
        }
    }
    Start-Sleep -Milliseconds 1200
    if (-not (Test-Path -LiteralPath $Target)) { throw "The game folder was not found: $Target" }
    $dllDest = Join-Path $Target 'xinput1_3.dll'
    $prismDest = Join-Path $Target 'prism.dll'
    $marker = Join-Path $Target 'xinput1_3.dll.ssfv'
    $legacy = Join-Path $Target 'xinput1_3.dll.sfvaccess'
    if ((Test-Path -LiteralPath $dllDest) -and -not (Test-Path -LiteralPath $marker) -and -not (Test-Path -LiteralPath $legacy)) {
        $backup = "$dllDest.before-ssfv"
        if (-not (Test-Path -LiteralPath $backup)) { Copy-Item -LiteralPath $dllDest -Destination $backup -Force }
    }
    for ($i = 1; $i -le 40; $i++) {
        try {
            Copy-Item -LiteralPath $newDll.FullName -Destination $dllDest -Force
            Copy-Item -LiteralPath $newPrism.FullName -Destination $prismDest -Force
            if (-not (Test-Path -LiteralPath $marker)) { New-Item -ItemType File -Path $marker -Force | Out-Null }
            if (Test-Path -LiteralPath $legacy) { Remove-Item -LiteralPath $legacy -Force }
            Write-Log "Installed update $Tag into $Target"
            break
        } catch {
            if ($i -eq 40) { throw }
            Start-Sleep -Milliseconds 500
        }
    }
    Remove-Item -LiteralPath $extract -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $ZipPath -Force -ErrorAction SilentlyContinue
} catch {
    Write-Log ("Update failed: " + $_.Exception.Message)
} finally {
    Remove-Item -LiteralPath $PSCommandPath -Force -ErrorAction SilentlyContinue
}
)PS";

bool startHelper(const std::wstring& url, const std::wstring& tag) {
    wchar_t tempPath[MAX_PATH * 2]{};
    const DWORD tempLen = GetTempPathW(static_cast<DWORD>(std::size(tempPath)), tempPath);
    if (!tempLen) {
        logLine(L"update: no temp folder for the installer helper");
        return false;
    }
    const std::wstring folder = std::wstring(tempPath) + L"ssfv-update";
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::wstring scriptPath = folder + L"\\install-update.ps1";
    FILE* script = _wfopen(scriptPath.c_str(), L"wb");
    if (!script) {
        logLine(L"update: could not write the installer helper script");
        return false;
    }
    fwrite(kHelperScript, 1, std::strlen(kHelperScript), script);
    fclose(script);

    const std::wstring zipPath =
        folder + L"\\" + wide(safeName(tag)) + L"-SSFV.zip";
    const std::wstring target = moduleDir();
    const std::wstring logPath = target + L"\\ssfv-update.log";

    wchar_t sysRoot[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"SystemRoot", sysRoot, static_cast<DWORD>(std::size(sysRoot)))) {
        logLine(L"update: SystemRoot is not set");
        return false;
    }
    const std::wstring powershell =
        std::wstring(sysRoot) + L"\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring command = L"\"" + powershell + L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" +
                           scriptPath + L"\" -GamePid " + std::to_wstring(GetCurrentProcessId()) +
                           L" -Url \"" + url + L"\" -ZipPath \"" + zipPath + L"\" -Target \"" +
                           target + L"\" -LogPath \"" + logPath + L"\" -Tag \"" + tag + L"\"";
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(powershell.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        logLine(L"update: could not start the installer helper (error " +
                std::to_wstring(GetLastError()) + L")");
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

}  // namespace

void start(bool enabled) {
    if (!enabled) {
        logLine(L"update: automatic checks are off");
        return;
    }
    if (g_running.exchange(true)) return;
    g_stop.store(false);
    g_thread = std::thread([] {
        checkForUpdate();
        g_running.store(false);
    });
    // Detached for the same reason as the other workers: a joinable thread
    // still alive at process exit terminates the process.
    g_thread.detach();
    logLine(L"update: checker started");
}

void requestStop() {
    g_stop.store(true);
    g_running.store(false);
}

bool available() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_available && !g_accepted;
}

bool accepted() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_accepted;
}

std::wstring offerText(const std::wstring& keyLabel) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_available || g_tag.empty()) return {};
    std::wstring text = L"SSFV update " + displayVersion(g_tag) + L" is available. ";
    if (keyLabel.empty()) {
        text += L"The update can be installed when you close the game.";
    } else {
        text += L"Press " + keyLabel + L" to install it when you close the game.";
    }
    return text;
}

std::wstring acceptedText() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_tag.empty()) return L"The update will be installed when you close the game.";
    return L"Update " + displayVersion(g_tag) +
           L" will be installed when you close the game.";
}

std::wstring statusText() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_status;
}

bool accept() {
    std::wstring url;
    std::wstring tag;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_available) return false;
        if (g_accepted) return true;
        url = g_downloadUrl;
        tag = g_tag;
    }
    if (!startHelper(url, tag)) return false;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_accepted = true;
        g_status = L"Update " + displayVersion(tag) +
                   L" will be installed when you close the game.";
    }
    logLine(L"update: install on close accepted for " + tag + L" (" + url + L")");
    return true;
}

}  // namespace update
}  // namespace ssfv
