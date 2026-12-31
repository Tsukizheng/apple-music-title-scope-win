#pragma once

#include <windows.h>

#include <cstddef>
#include <string>

namespace titlescope {

struct PluginSettings {
    bool enableInAppUiRewrite = true;
    bool allowJapanese = true;
    bool allowEnglish = true;
    bool allowKorean = false;
    bool allowChinese = false;
    bool allowOtherNonLatin = false;
    bool romajiOnly = true;
    bool restoreJapaneseHanTitles = true;
    bool enableWebCatalogApi = true;
    bool preserveArtistAlbumDash = false;
    bool enableDebugLog = false;
    std::wstring accountStorefront = L"cn";
};

struct CacheStats {
    size_t trackCount = 0;
    size_t artistAliasCount = 0;
    size_t negativeCount = 0;
};

// Shared logging (writes to OutputDebugStringW for DbgView / DbgViewMini)
void LogLine(const std::wstring& msg);

// Persistent INI settings (%LOCALAPPDATA%\TitleScope\config.ini)
std::wstring GetDataDirectory();
std::wstring GetConfigIniPath();
PluginSettings LoadPluginSettings();
bool SavePluginSettings(const PluginSettings& s);

// Engine lifecycle & hot-reload (implemented in TitleScopeEngine.cpp)
void StartEngine();
void StopEngine();
void ReloadEngineSettings(bool clearCache);
CacheStats GetEngineCacheStats();

// Native Apple Music Settings UI adapter (implemented in SettingsUiAdapter.cpp)
void StartSettingsUiAdapter();
void StopSettingsUiAdapter();

} // namespace titlescope
