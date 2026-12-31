#include "PluginApi.h"

#include <MinHook.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

namespace titlescope {

namespace {

std::atomic<bool> g_started{false};
std::mutex g_iniMutex;
std::mutex g_logMutex;
bool g_logTruncated = false;

constexpr wchar_t kIniSection[] = L"TitleScope";

std::string WideToUtf8Log(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

int ReadIniBool(const std::wstring& path, const wchar_t* key, bool defVal) {
    return GetPrivateProfileIntW(kIniSection, key, defVal ? 1 : 0, path.c_str()) != 0 ? 1 : 0;
}

void WriteIniBool(const std::wstring& path, const wchar_t* key, bool val) {
    WritePrivateProfileStringW(kIniSection, key, val ? L"1" : L"0", path.c_str());
}

} // namespace

void LogLine(const std::wstring& msg) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t ts[32] = {};
    swprintf_s(ts, L"%02u:%02u:%02u.%03u ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::wstring line = std::wstring(ts) + L"[TitleScope] " + msg + L"\n";
    OutputDebugStringW(line.c_str());

    std::wstring dir = GetDataDirectory();
    if (!dir.empty()) {
        std::lock_guard<std::mutex> lock(g_logMutex);
        auto mode = std::ios::binary | (g_logTruncated ? std::ios::app : std::ios::trunc);
        g_logTruncated = true;
        std::ofstream out(std::filesystem::path(dir + L"\\title-scope.log"), mode);
        if (out) {
            std::string u8 = WideToUtf8Log(line);
            out.write(u8.data(), static_cast<std::streamsize>(u8.size()));
        }
    }
}

std::wstring GetDataDirectory() {
    wchar_t buf[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
        std::wstring dir = std::wstring(buf) + L"\\TitleScope";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L"";
}

std::wstring GetConfigIniPath() {
    std::wstring dir = GetDataDirectory();
    if (dir.empty()) return L"";
    return dir + L"\\config.ini";
}

PluginSettings LoadPluginSettings() {
    PluginSettings s;
    std::wstring path = GetConfigIniPath();
    if (path.empty()) return s;

    std::lock_guard<std::mutex> lock(g_iniMutex);
    s.enableInAppUiRewrite = ReadIniBool(path, L"enableInAppUiRewrite", true) != 0;
    s.allowJapanese = ReadIniBool(path, L"allowJapanese", true) != 0;
    s.allowEnglish = ReadIniBool(path, L"allowEnglish", true) != 0;
    s.allowKorean = ReadIniBool(path, L"allowKorean", false) != 0;
    s.allowChinese = ReadIniBool(path, L"allowChinese", false) != 0;
    s.allowOtherNonLatin = ReadIniBool(path, L"allowOtherNonLatin", false) != 0;
    s.romajiOnly = ReadIniBool(path, L"romajiOnly", true) != 0;
    s.restoreJapaneseHanTitles = ReadIniBool(path, L"restoreJapaneseHanTitles", true) != 0;
    s.enableWebCatalogApi = ReadIniBool(path, L"enableWebCatalogApi", true) != 0;
    s.preserveArtistAlbumDash = ReadIniBool(path, L"preserveArtistAlbumDash", false) != 0;
    s.enableDebugLog = ReadIniBool(path, L"enableDebugLog", false) != 0;

    wchar_t sf[32] = {};
    GetPrivateProfileStringW(kIniSection, L"accountStorefront", L"cn", sf, 32, path.c_str());
    s.accountStorefront = sf[0] ? std::wstring(sf) : L"cn";
    return s;
}

bool SavePluginSettings(const PluginSettings& s) {
    std::wstring path = GetConfigIniPath();
    if (path.empty()) return false;

    std::lock_guard<std::mutex> lock(g_iniMutex);
    WriteIniBool(path, L"enableInAppUiRewrite", s.enableInAppUiRewrite);
    WriteIniBool(path, L"allowJapanese", s.allowJapanese);
    WriteIniBool(path, L"allowEnglish", s.allowEnglish);
    WriteIniBool(path, L"allowKorean", s.allowKorean);
    WriteIniBool(path, L"allowChinese", s.allowChinese);
    WriteIniBool(path, L"allowOtherNonLatin", s.allowOtherNonLatin);
    WriteIniBool(path, L"romajiOnly", s.romajiOnly);
    WriteIniBool(path, L"restoreJapaneseHanTitles", s.restoreJapaneseHanTitles);
    WriteIniBool(path, L"enableWebCatalogApi", s.enableWebCatalogApi);
    WriteIniBool(path, L"preserveArtistAlbumDash", s.preserveArtistAlbumDash);
    WriteIniBool(path, L"enableDebugLog", s.enableDebugLog);
    WritePrivateProfileStringW(kIniSection, L"accountStorefront",
                               s.accountStorefront.empty() ? L"cn" : s.accountStorefront.c_str(),
                               path.c_str());
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
    return true;
}

} // namespace titlescope

namespace {

DWORD WINAPI BootstrapThreadProc(LPVOID) {
    titlescope::LogLine(L"title-scope.dll attached to PID " + std::to_wstring(GetCurrentProcessId()));
    if (MH_Initialize() != MH_OK) {
        titlescope::LogLine(L"MH_Initialize failed");
        return 1;
    }
    titlescope::StartEngine();
    titlescope::StartSettingsUiAdapter();
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        if (!titlescope::g_started.exchange(true)) {
            HANDLE hThread = CreateThread(nullptr, 0, BootstrapThreadProc, nullptr, 0, nullptr);
            if (hThread) {
                CloseHandle(hThread);
            }
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH && lpReserved == nullptr) {
        titlescope::StopSettingsUiAdapter();
        titlescope::StopEngine();
        MH_Uninitialize();
    }
    return TRUE;
}
