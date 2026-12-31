// Native WinUI 3 Settings UI Adapter for Windows Apple Music
// Embeds a collapsible native-styled "TitleScope" settings card at the bottom of
// Apple Music's General Settings page (GeneralSettingsPage), reusing native card styles.

#include "PluginApi.h"

#include <windows.h>

#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <atomic>
#include <functional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace titlescope {

namespace {

namespace Xaml = winrt::Microsoft::UI::Xaml;
namespace Controls = winrt::Microsoft::UI::Xaml::Controls;
namespace Media = winrt::Microsoft::UI::Xaml::Media;
namespace Automation = winrt::Microsoft::UI::Xaml::Automation;

constexpr wchar_t kRootCardName[] = L"TitleScopeSettingsRootCard";
constexpr wchar_t kDetailPanelName[] = L"TitleScopeSettingsDetailPanel";

std::atomic<bool> g_uiStopping{false};
std::atomic<bool> g_uiWorkerActive{false};
std::atomic<bool> g_uiHookInstalled{false};
std::atomic<HHOOK> g_uiMsgHook{nullptr};

bool IsChineseUi() {
    LANGID lang = GetUserDefaultUILanguage();
    return PRIMARYLANGID(lang) == LANG_CHINESE;
}

const wchar_t* L10n(const wchar_t* zh, const wchar_t* en) {
    return IsChineseUi() ? zh : en;
}

// Retrieve Apple Music's WinUI Window via AMP.Utils.dll!SharedUtils::GetAppProperty
// Critical x64 MSVC ABI: winrt::IInspectable has a non-trivial destructor, so it is
// returned via a hidden first pointer parameter (RCX).
Xaml::Window GetAppleMusicWindow(const wchar_t* propName) {
    HMODULE utils = GetModuleHandleW(L"AMP.Utils.dll");
    if (!utils) return nullptr;
    constexpr char kExport[] =
        "?GetAppProperty@SharedUtils@@YA?AUIInspectable@Foundation@Windows@winrt@@AEBUhstring@5@@Z";
    using GetAppPropertyFn = void**(__cdecl*)(void** outInspectable, const void* hstringPtr);
    auto fn = reinterpret_cast<GetAppPropertyFn>(GetProcAddress(utils, kExport));
    if (!fn) return nullptr;

    winrt::hstring name(propName);
    void* rawInsp = nullptr;
    void* nameAbi = winrt::get_abi(name);
    fn(&rawInsp, &nameAbi);
    if (!rawInsp) return nullptr;

    winrt::Windows::Foundation::IInspectable insp{rawInsp, winrt::take_ownership_from_abi};
    return insp.try_as<Xaml::Window>();
}

void FindGeneralSettingsPage(const Xaml::DependencyObject& node,
                             Xaml::DependencyObject& outPage,
                             int depth) {
    if (!node || outPage || depth > 28) return;

    // Skip our own controls and large virtualized lists
    if (auto fe = node.try_as<Xaml::FrameworkElement>()) {
        if (std::wstring_view(fe.Name()).starts_with(L"TitleScope")) return;
    }
    if (node.try_as<Controls::ItemsRepeater>()) return;

    if (auto page = node.try_as<Controls::Page>()) {
        std::wstring cls(winrt::get_class_name(node));
        if (cls.find(L"GeneralSettingsPage") != std::wstring::npos) {
            outPage = node;
            return;
        }
    }

    // Descend logical content for Frame / UserControl / ContentControl
    if (auto frame = node.try_as<Controls::Frame>()) {
        if (auto c = frame.Content().try_as<Xaml::DependencyObject>()) {
            FindGeneralSettingsPage(c, outPage, depth + 1);
            if (outPage) return;
        }
    } else if (auto uc = node.try_as<Controls::UserControl>()) {
        if (auto c = uc.Content().try_as<Xaml::DependencyObject>()) {
            FindGeneralSettingsPage(c, outPage, depth + 1);
            if (outPage) return;
        }
    }

    int count = Media::VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count && !outPage; ++i) {
        FindGeneralSettingsPage(Media::VisualTreeHelper::GetChild(node, i), outPage, depth + 1);
    }
}

unsigned CountSettingsControls(const Xaml::DependencyObject& node, int depth) {
    if (!node || depth > 10) return 0;
    unsigned score = 0;
    if (node.try_as<Controls::ToggleSwitch>() ||
        node.try_as<Controls::CheckBox>() ||
        node.try_as<Controls::ComboBox>()) {
        score += 1;
    }
    int count = Media::VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count; ++i) {
        score += CountSettingsControls(Media::VisualTreeHelper::GetChild(node, i), depth + 1);
    }
    return score;
}

void FindBestSettingsStackPanel(const Xaml::DependencyObject& node,
                                Controls::StackPanel& best,
                                unsigned& bestScore,
                                int depth) {
    if (!node || depth > 16) return;
    if (auto panel = node.try_as<Controls::StackPanel>()) {
        if (panel.Orientation() == Controls::Orientation::Vertical) {
            unsigned score = CountSettingsControls(panel, 0);
            if (score > bestScore) {
                bestScore = score;
                best = panel;
            }
        }
    }
    int count = Media::VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count; ++i) {
        FindBestSettingsStackPanel(Media::VisualTreeHelper::GetChild(node, i), best, bestScore, depth + 1);
    }
}

void FindSampleBorderAndTextBlocks(const Xaml::DependencyObject& node,
                                   Controls::Border& sampleBorder,
                                   std::vector<Controls::TextBlock>& sampleTexts,
                                   int depth) {
    if (!node || depth > 12) return;
    if (!sampleBorder) {
        if (auto b = node.try_as<Controls::Border>()) {
            if (b.Background() || b.BorderBrush()) {
                sampleBorder = b;
            }
        }
    }
    if (sampleTexts.size() < 2) {
        if (auto tb = node.try_as<Controls::TextBlock>()) {
            if (!tb.Text().empty() && tb.Style()) {
                sampleTexts.push_back(tb);
            }
        }
    }
    int count = Media::VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count; ++i) {
        FindSampleBorderAndTextBlocks(Media::VisualTreeHelper::GetChild(node, i), sampleBorder, sampleTexts, depth + 1);
    }
}

bool HasMountedCard(const Controls::StackPanel& panel) {
    auto children = panel.Children();
    uint32_t n = children.Size();
    for (uint32_t i = 0; i < n; ++i) {
        if (auto fe = children.GetAt(i).try_as<Xaml::FrameworkElement>()) {
            if (fe.Name() == kRootCardName) return true;
        }
    }
    return false;
}

std::wstring FormatCacheSummary() {
    CacheStats st = GetEngineCacheStats();
    if (IsChineseUi()) {
        return L"已缓存 " + std::to_wstring(st.trackCount) + L" 条曲目/专辑 · " +
               std::to_wstring(st.artistAliasCount) + L" 条艺人别名";
    }
    return L"Cached " + std::to_wstring(st.trackCount) + L" tracks/albums · " +
           std::to_wstring(st.artistAliasCount) + L" artist aliases";
}

Controls::Border MakeNativeCard(const Controls::Border& sample,
                                const wchar_t* name,
                                const Xaml::UIElement& content) {
    Controls::Border card;
    card.Name(name);
    card.Child(content);
    if (sample) {
        card.Background(sample.Background());
        card.BorderBrush(sample.BorderBrush());
        card.BorderThickness(sample.BorderThickness());
        card.CornerRadius(sample.CornerRadius());
        card.Padding(sample.Padding());
        card.Margin(sample.Margin());
        card.HorizontalAlignment(sample.HorizontalAlignment());
        card.MaxWidth(sample.MaxWidth());
    } else {
        card.CornerRadius(Xaml::CornerRadius{6, 6, 6, 6});
        card.Padding(Xaml::Thickness{16, 12, 16, 12});
        card.Margin(Xaml::Thickness{0, 8, 0, 8});
        card.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
    }
    return card;
}

Controls::Grid MakeToggleRow(const wchar_t* titleText,
                             const wchar_t* descText,
                             bool initialVal,
                             const std::vector<Controls::TextBlock>& sampleTexts,
                             std::function<void(bool)> onChanged) {
    Controls::Grid row;
    row.Margin(Xaml::Thickness{0, 4, 0, 4});
    Controls::ColumnDefinition c0;
    c0.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Star});
    Controls::ColumnDefinition c1;
    c1.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Auto});
    row.ColumnDefinitions().Append(c0);
    row.ColumnDefinitions().Append(c1);

    Controls::StackPanel labels;
    labels.VerticalAlignment(Xaml::VerticalAlignment::Center);
    labels.Margin(Xaml::Thickness{0, 0, 16, 0});

    Controls::TextBlock title;
    title.Text(titleText);
    title.TextWrapping(Xaml::TextWrapping::Wrap);
    if (!sampleTexts.empty()) title.Style(sampleTexts[0].Style());
    labels.Children().Append(title);

    if (descText && descText[0]) {
        Controls::TextBlock desc;
        desc.Text(descText);
        desc.TextWrapping(Xaml::TextWrapping::Wrap);
        desc.Opacity(0.75);
        if (sampleTexts.size() > 1) desc.Style(sampleTexts[1].Style());
        else desc.FontSize(12.0);
        labels.Children().Append(desc);
    }

    Controls::ToggleSwitch sw;
    sw.IsOn(initialVal);
    sw.MinWidth(0);
    sw.OnContent(winrt::box_value(L""));
    sw.OffContent(winrt::box_value(L""));
    sw.VerticalAlignment(Xaml::VerticalAlignment::Center);
    Automation::AutomationProperties::SetName(sw, titleText);
    sw.Toggled([cb = std::move(onChanged)](const auto& sender, const auto&) {
        if (auto toggle = sender.template try_as<Controls::ToggleSwitch>()) {
            cb(toggle.IsOn());
        }
    });

    Controls::Grid::SetColumn(labels, 0);
    Controls::Grid::SetColumn(sw, 1);
    row.Children().Append(labels);
    row.Children().Append(sw);
    return row;
}

void UpdateSettingAndReload(std::function<void(PluginSettings&)> mutator, bool clearCache = false) {
    PluginSettings s = LoadPluginSettings();
    mutator(s);
    SavePluginSettings(s);
    ReloadEngineSettings(clearCache);
}

void MountSettingsCardOnGeneralPage(const Xaml::DependencyObject& generalPage) {
    Controls::StackPanel targetPanel{nullptr};
    unsigned bestScore = 0;
    FindBestSettingsStackPanel(generalPage, targetPanel, bestScore, 0);
    if (!targetPanel || HasMountedCard(targetPanel)) return;

    Controls::Border sampleBorder{nullptr};
    std::vector<Controls::TextBlock> sampleTexts;
    FindSampleBorderAndTextBlocks(targetPanel, sampleBorder, sampleTexts, 0);

    PluginSettings cfg = LoadPluginSettings();

    // Outer container inside the native-styled card
    Controls::StackPanel rootStack;
    rootStack.Spacing(8.0);

    // Header row: Title + Status + Expand Button + Master Toggle
    Controls::Grid headerGrid;
    Controls::ColumnDefinition hc0;
    hc0.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Star});
    Controls::ColumnDefinition hc1;
    hc1.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Auto});
    headerGrid.ColumnDefinitions().Append(hc0);
    headerGrid.ColumnDefinitions().Append(hc1);

    Controls::StackPanel headerLabels;
    headerLabels.VerticalAlignment(Xaml::VerticalAlignment::Center);
    headerLabels.Margin(Xaml::Thickness{0, 0, 12, 0});

    Controls::TextBlock headerTitle;
    headerTitle.Text(L10n(L"原地区标题增强 (TitleScope)", L"Original-Region Titles (TitleScope)"));
    headerTitle.FontSize(15.0);
    if (!sampleTexts.empty()) headerTitle.Style(sampleTexts[0].Style());
    headerLabels.Children().Append(headerTitle);

    Controls::TextBlock statusText;
    statusText.Text(FormatCacheSummary());
    statusText.Opacity(0.75);
    statusText.TextWrapping(Xaml::TextWrapping::Wrap);
    if (sampleTexts.size() > 1) statusText.Style(sampleTexts[1].Style());
    else statusText.FontSize(12.0);
    headerLabels.Children().Append(statusText);

    Controls::StackPanel headerRight;
    headerRight.Orientation(Controls::Orientation::Horizontal);
    headerRight.Spacing(10.0);
    headerRight.VerticalAlignment(Xaml::VerticalAlignment::Center);

    Controls::Button expandBtn;
    expandBtn.Content(winrt::box_value(L10n(L"展开选项 ▾", L"Options ▾")));
    expandBtn.VerticalAlignment(Xaml::VerticalAlignment::Center);

    Controls::ToggleSwitch masterToggle;
    masterToggle.IsOn(cfg.enableInAppUiRewrite);
    masterToggle.MinWidth(0);
    masterToggle.OnContent(winrt::box_value(L""));
    masterToggle.OffContent(winrt::box_value(L""));
    masterToggle.VerticalAlignment(Xaml::VerticalAlignment::Center);
    Automation::AutomationProperties::SetName(
        masterToggle, L10n(L"启用客户端内 UI 标题修正", L"Enable In-App UI Title Rewrite"));
    masterToggle.Toggled([](const auto& sender, const auto&) {
        if (auto sw = sender.template try_as<Controls::ToggleSwitch>()) {
            bool on = sw.IsOn();
            UpdateSettingAndReload([on](PluginSettings& s) { s.enableInAppUiRewrite = on; });
        }
    });

    headerRight.Children().Append(expandBtn);
    headerRight.Children().Append(masterToggle);

    Controls::Grid::SetColumn(headerLabels, 0);
    Controls::Grid::SetColumn(headerRight, 1);
    headerGrid.Children().Append(headerLabels);
    headerGrid.Children().Append(headerRight);
    rootStack.Children().Append(headerGrid);

    // Collapsible detail panel
    Controls::StackPanel detailPanel;
    detailPanel.Name(kDetailPanelName);
    detailPanel.Visibility(Xaml::Visibility::Collapsed);
    detailPanel.Spacing(6.0);
    detailPanel.Margin(Xaml::Thickness{0, 8, 0, 0});

    // Wire expand/collapse button
    auto weakDetail = winrt::make_weak(detailPanel);
    auto weakStatus = winrt::make_weak(statusText);
    expandBtn.Click([weakDetail, weakStatus](const auto& sender, const auto&) {
        auto detail = weakDetail.get();
        auto btn = sender.template try_as<Controls::Button>();
        if (!detail || !btn) return;
        bool opening = detail.Visibility() == Xaml::Visibility::Collapsed;
        detail.Visibility(opening ? Xaml::Visibility::Visible : Xaml::Visibility::Collapsed);
        btn.Content(winrt::box_value(opening ? L10n(L"收起选项 ▴", L"Hide ▴")
                                             : L10n(L"展开选项 ▾", L"Options ▾")));
        if (auto st = weakStatus.get()) {
            st.Text(FormatCacheSummary());
        }
    });

    // Language whitelist toggles
    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"日语 (ja-JP)", L"Japanese (ja-JP)"),
        L10n(L"将罗马音或中文译名还原为日文原名（含假名/汉字与日区原艺名）",
             L"Restore romaji or translated titles/artists to original Japanese"),
        cfg.allowJapanese, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowJapanese = v; }); }));

    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"欧美英文原名 (en-US)", L"English (en-US)"),
        L10n(L"将中文译名还原为欧美英文原名", L"Restore localized titles to original English"),
        cfg.allowEnglish, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowEnglish = v; }); }));

    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"韩语 (ko-KR)", L"Korean (ko-KR)"),
        L10n(L"还原 K-Pop 韩文原名与韩区艺人名", L"Restore original Korean titles and artists"),
        cfg.allowKorean, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowKorean = v; }); }));

    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"中文 / 华语 (zh-Hans-CN)", L"Chinese (zh-Hans-CN)"),
        L10n(L"还原华语歌曲中文原名", L"Restore original Chinese titles"),
        cfg.allowChinese, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowChinese = v; }); }));

    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"其他非拉丁语系", L"Other non-Latin languages"),
        L10n(L"允许其他非拉丁语系原地区标题还原", L"Allow other non-Latin scripts"),
        cfg.allowOtherNonLatin, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowOtherNonLatin = v; }); }));

    // Behavior toggles
    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"仅修正罗马音", L"Romaji only"),
        L10n(L"仅当标题/艺人从拉丁字母或中文译名还原为原语种时才改写",
             L"Only rewrite when script differs from localized romaji/translation"),
        cfg.romajiOnly, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.romajiOnly = v; }); }));

    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"还原日语中文译名", L"Restore Japanese Kanji/Han titles"),
        L10n(L"还原简体中文译名（如「米津玄师」→「米津玄師」、「宝儿」→「BoA」）",
             L"Restore Simplified Chinese localized names to Japanese originals"),
        cfg.restoreJapaneseHanTitles, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.restoreJapaneseHanTitles = v; }); }));

    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"启用 Apple Music 网页目录 API", L"Use Apple Music Web Catalog API"),
        L10n(L"优先通过匿名 Token 获取精准 ISRC 与流派（推荐开启）",
             L"Use public web catalog API for ISRC & genre disambiguation"),
        cfg.enableWebCatalogApi, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.enableWebCatalogApi = v; }); }));

    detailPanel.Children().Append(MakeToggleRow(
        L10n(L"输出诊断日志 (DebugView)", L"Enable debug logging (DebugView)"),
        L10n(L"通过 OutputDebugString 输出详细解析日志，便于排查问题",
             L"Emit detailed resolver logs via OutputDebugString"),
        cfg.enableDebugLog, sampleTexts,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.enableDebugLog = v; }); }));

    // Account Storefront row (ComboBox)
    {
        Controls::Grid sfRow;
        sfRow.Margin(Xaml::Thickness{0, 6, 0, 4});
        Controls::ColumnDefinition c0;
        c0.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Star});
        Controls::ColumnDefinition c1;
        c1.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Auto});
        sfRow.ColumnDefinitions().Append(c0);
        sfRow.ColumnDefinitions().Append(c1);

        Controls::TextBlock sfLabel;
        sfLabel.Text(L10n(L"账号商店地区 (Storefront)", L"Account Storefront"));
        sfLabel.VerticalAlignment(Xaml::VerticalAlignment::Center);
        if (!sampleTexts.empty()) sfLabel.Style(sampleTexts[0].Style());

        Controls::ComboBox sfBox;
        sfBox.Width(130.0);
        sfBox.VerticalAlignment(Xaml::VerticalAlignment::Center);
        static const wchar_t* kStorefronts[] = {L"cn", L"hk", L"tw", L"us", L"jp", L"kr", L"gb"};
        int selectedIdx = 0;
        for (int i = 0; i < static_cast<int>(std::size(kStorefronts)); ++i) {
            sfBox.Items().Append(winrt::box_value(kStorefronts[i]));
            if (_wcsicmp(cfg.accountStorefront.c_str(), kStorefronts[i]) == 0) {
                selectedIdx = i;
            }
        }
        sfBox.SelectedIndex(selectedIdx);
        sfBox.SelectionChanged([](const auto& sender, const auto&) {
            if (auto box = sender.template try_as<Controls::ComboBox>()) {
                if (auto item = box.SelectedItem().template try_as<winrt::hstring>()) {
                    std::wstring sf(*item);
                    UpdateSettingAndReload([sf](PluginSettings& s) { s.accountStorefront = sf; });
                }
            }
        });

        Controls::Grid::SetColumn(sfLabel, 0);
        Controls::Grid::SetColumn(sfBox, 1);
        sfRow.Children().Append(sfLabel);
        sfRow.Children().Append(sfBox);
        detailPanel.Children().Append(sfRow);
    }

    // Clear cache row (Button)
    {
        Controls::Grid cacheRow;
        cacheRow.Margin(Xaml::Thickness{0, 8, 0, 2});
        Controls::ColumnDefinition c0;
        c0.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Star});
        Controls::ColumnDefinition c1;
        c1.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Auto});
        cacheRow.ColumnDefinitions().Append(c0);
        cacheRow.ColumnDefinitions().Append(c1);

        Controls::TextBlock cacheHint;
        cacheHint.Text(L10n(L"清空本地标题/艺人/负缓存并重新解析", L"Clear all local title, artist, and negative caches"));
        cacheHint.VerticalAlignment(Xaml::VerticalAlignment::Center);
        cacheHint.Opacity(0.75);
        cacheHint.TextWrapping(Xaml::TextWrapping::Wrap);
        if (sampleTexts.size() > 1) cacheHint.Style(sampleTexts[1].Style());

        Controls::Button clearBtn;
        clearBtn.Content(winrt::box_value(L10n(L"清空本地缓存", L"Clear Cache")));
        clearBtn.VerticalAlignment(Xaml::VerticalAlignment::Center);
        clearBtn.Click([weakStatus](const auto&, const auto&) {
            ReloadEngineSettings(/*clearCache=*/true);
            if (auto st = weakStatus.get()) {
                st.Text(L10n(L"已清空全部本地缓存，重新浏览页面即可生效",
                             L"Local cache cleared. Revisit pages to re-resolve."));
            }
        });

        Controls::Grid::SetColumn(cacheHint, 0);
        Controls::Grid::SetColumn(clearBtn, 1);
        cacheRow.Children().Append(cacheHint);
        cacheRow.Children().Append(clearBtn);
        detailPanel.Children().Append(cacheRow);
    }

    rootStack.Children().Append(detailPanel);

    Controls::Border rootCard = MakeNativeCard(sampleBorder, kRootCardName, rootStack);
    targetPanel.Children().Append(rootCard);
    LogLine(L"[SettingsUI] 已在「通用 (General)」设置页挂载 TitleScope 原生设置卡片");
}

void TryScanAndMountOnUiThread() noexcept {
    if (g_uiStopping.load()) return;
    try {
        static const wchar_t* kWindowProps[] = {L"MainWindow", L"SettingsWindow"};
        for (const wchar_t* prop : kWindowProps) {
            auto win = GetAppleMusicWindow(prop);
            if (!win) continue;
            auto content = win.Content().try_as<Xaml::DependencyObject>();
            if (!content) continue;
            Xaml::DependencyObject generalPage{nullptr};
            FindGeneralSettingsPage(content, generalPage, 0);
            if (generalPage) {
                MountSettingsCardOnGeneralPage(generalPage);
            }
        }
    } catch (...) {
        // Never let a WinRT exception escape into AppleMusic's message loop
    }
}

constexpr UINT WM_APP_TS_SETTINGS_SCAN = WM_APP + 215;

LRESULT CALLBACK SettingsUiGetMsgProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code >= 0 && lParam && !g_uiStopping.load()) {
        auto* msg = reinterpret_cast<MSG*>(lParam);
        if (msg->message == WM_APP_TS_SETTINGS_SCAN) {
            TryScanAndMountOnUiThread();
        }
    }
    HHOOK h = g_uiMsgHook.load();
    return CallNextHookEx(h, code, wParam, lParam);
}

struct FindUiWndCtx {
    DWORD pid;
    HWND bestHwnd;
};

BOOL CALLBACK EnumUiWndProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<FindUiWndCtx*>(lParam);
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    RECT rc{};
    if (GetWindowRect(hwnd, &rc) && (rc.right - rc.left) >= 200 && (rc.bottom - rc.top) >= 150) {
        ctx->bestHwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}

} // namespace

void StartSettingsUiAdapter() {
    g_uiStopping.store(false);
    g_uiWorkerActive.store(true);
    std::thread([]() {
        while (!g_uiStopping.load()) {
            Sleep(1200);
            if (g_uiStopping.load()) break;
            if (GetModuleHandleW(L"AMP.Utils.dll") == nullptr) continue;

            FindUiWndCtx ctx{GetCurrentProcessId(), nullptr};
            EnumWindows(EnumUiWndProc, reinterpret_cast<LPARAM>(&ctx));
            if (!ctx.bestHwnd) continue;

            DWORD uiTid = GetWindowThreadProcessId(ctx.bestHwnd, nullptr);
            if (!uiTid) continue;

            if (!g_uiHookInstalled.load()) {
                HHOOK h = SetWindowsHookExW(WH_GETMESSAGE, SettingsUiGetMsgProc, nullptr, uiTid);
                if (h) {
                    g_uiMsgHook.store(h);
                    g_uiHookInstalled.store(true);
                }
            }
            if (g_uiHookInstalled.load()) {
                PostMessageW(ctx.bestHwnd, WM_APP_TS_SETTINGS_SCAN, 0, 0);
            }
        }
        HHOOK old = g_uiMsgHook.exchange(nullptr);
        if (old) UnhookWindowsHookEx(old);
        g_uiHookInstalled.store(false);
        g_uiWorkerActive.store(false);
    }).detach();
}

void StopSettingsUiAdapter() {
    g_uiStopping.store(true);
    HHOOK old = g_uiMsgHook.exchange(nullptr);
    if (old) UnhookWindowsHookEx(old);
    for (int i = 0; i < 30 && g_uiWorkerActive.load(); ++i) {
        Sleep(50);
    }
}

} // namespace titlescope
