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
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <atomic>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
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
std::atomic<bool> g_loggedDispatcherBound{false};

bool IsChineseUi() {
    LANGID lang = GetUserDefaultUILanguage();
    return PRIMARYLANGID(lang) == LANG_CHINESE;
}

const wchar_t* L10n(const wchar_t* zh, const wchar_t* en) {
    return IsChineseUi() ? zh : en;
}

std::wstring FormatHr(HRESULT hr) {
    std::wostringstream ss;
    ss << L"0x" << std::hex << static_cast<std::uint32_t>(hr);
    return ss.str();
}

// Retrieve Apple Music's WinUI Window via AMP.Utils.dll!SharedUtils::GetAppProperty
using GetAppPropertyFn = winrt::Windows::Foundation::IInspectable(__cdecl*)(winrt::hstring const&);

GetAppPropertyFn ResolveGetAppProperty() {
    static std::atomic<GetAppPropertyFn> cached{nullptr};
    if (auto fn = cached.load(std::memory_order_acquire)) return fn;
    HMODULE utils = GetModuleHandleW(L"AMP.Utils.dll");
    if (!utils) return nullptr;
    constexpr char kExport[] =
        "?GetAppProperty@SharedUtils@@YA?AUIInspectable@Foundation@Windows@winrt@@AEBUhstring@5@@Z";
    auto fn = reinterpret_cast<GetAppPropertyFn>(GetProcAddress(utils, kExport));
    if (fn) {
        cached.store(fn, std::memory_order_release);
    }
    return fn;
}

Xaml::Window GetAppleMusicWindow(const wchar_t* propName) {
    auto fn = ResolveGetAppProperty();
    if (!fn || !propName || !propName[0]) return nullptr;
    try {
        auto insp = fn(winrt::hstring(propName));
        if (!insp) return nullptr;
        return insp.try_as<Xaml::Window>();
    } catch (const winrt::hresult_error& err) {
        if (err.code() == E_BOUNDS) return nullptr;
        static std::atomic<bool> loggedOnce{false};
        if (!loggedOnce.exchange(true)) {
            LogLine(L"[SettingsUI] GetAppProperty(" + std::wstring(propName) + L") failed hr=" +
                    FormatHr(err.code()) + L" msg=" + std::wstring(err.message()));
        }
        return nullptr;
    } catch (...) {
        return nullptr;
    }
}

void LogDiscoveredPageOnce(const std::wstring& cls) {
    static std::unordered_set<std::wstring> seen;
    if (seen.insert(cls).second) {
        LogLine(L"[SettingsUI] 发现页面: " + cls);
    }
}

void FindGeneralSettingsPage(const Xaml::DependencyObject& node,
                             Xaml::DependencyObject& outPage,
                             std::unordered_set<std::uintptr_t>& visited,
                             int depth) {
    if (!node || outPage || depth > 36) return;

    const auto identity = reinterpret_cast<std::uintptr_t>(winrt::get_abi(node));
    if (!identity || !visited.insert(identity).second) return;

    // Skip our own controls and large virtualized lists
    if (auto fe = node.try_as<Xaml::FrameworkElement>()) {
        if (std::wstring_view(fe.Name()).starts_with(L"TitleScope")) return;
    }
    if (node.try_as<Controls::ItemsRepeater>() || node.try_as<Controls::ItemsControl>()) return;

    if (auto page = node.try_as<Controls::Page>()) {
        std::wstring cls(winrt::get_class_name(node));
        LogDiscoveredPageOnce(cls);
        if (cls.find(L"GeneralSettings") != std::wstring::npos) {
            outPage = node;
            return;
        }
    }

    // Descend logical content for Frame / UserControl / ContentControl
    if (auto frame = node.try_as<Controls::Frame>()) {
        if (auto c = frame.Content().try_as<Xaml::DependencyObject>()) {
            FindGeneralSettingsPage(c, outPage, visited, depth + 1);
            if (outPage) return;
        }
    } else if (auto uc = node.try_as<Controls::UserControl>()) {
        if (auto c = uc.Content().try_as<Xaml::DependencyObject>()) {
            FindGeneralSettingsPage(c, outPage, visited, depth + 1);
            if (outPage) return;
        }
    } else if (auto cc = node.try_as<Controls::ContentControl>()) {
        if (auto c = cc.Content().try_as<Xaml::DependencyObject>()) {
            FindGeneralSettingsPage(c, outPage, visited, depth + 1);
            if (outPage) return;
        }
    }

    int count = Media::VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count && !outPage; ++i) {
        FindGeneralSettingsPage(Media::VisualTreeHelper::GetChild(node, i), outPage, visited, depth + 1);
    }
}

unsigned CountSettingsControls(const Xaml::DependencyObject& node, int depth) {
    if (!node || depth > 12) return 0;
    unsigned score = 0;
    if (node.try_as<Controls::ToggleSwitch>() ||
        node.try_as<Controls::CheckBox>() ||
        node.try_as<Controls::ComboBox>() ||
        node.try_as<Controls::TextBox>() ||
        node.try_as<Controls::Button>()) {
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
    if (!node || depth > 18) return;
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

Media::Brush LookupThemeBrush(const wchar_t* key) {
    try {
        auto app = Xaml::Application::Current();
        if (!app) return nullptr;
        auto res = app.Resources();
        if (!res) return nullptr;
        auto boxedKey = winrt::box_value(key);
        if (res.HasKey(boxedKey)) {
            return res.Lookup(boxedKey).try_as<Media::Brush>();
        }
    } catch (...) {
    }
    return nullptr;
}

Controls::Border FindNativeCardBorderInSubtree(const Xaml::DependencyObject& node, int depth) {
    if (!node || depth > 5) return nullptr;
    if (auto b = node.try_as<Controls::Border>()) {
        if (b.Background() && b.BorderBrush() && b.ActualWidth() >= 300.0) {
            return b;
        }
    }
    int count = Media::VisualTreeHelper::GetChildrenCount(node);
    for (int i = 0; i < count; ++i) {
        if (auto found = FindNativeCardBorderInSubtree(Media::VisualTreeHelper::GetChild(node, i), depth + 1)) {
            return found;
        }
    }
    return nullptr;
}

Controls::Border FindNativeCardBorder(const Controls::StackPanel& panel) {
    auto children = panel.Children();
    uint32_t n = children.Size();
    for (uint32_t i = n; i > 0; --i) {
        if (auto found = FindNativeCardBorderInSubtree(children.GetAt(i - 1), 0)) {
            return found;
        }
    }
    return nullptr;
}

Controls::Border MakeDivider(const Media::Brush& dividerBrush) {
    Controls::Border line;
    line.Height(1.0);
    line.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);
    if (dividerBrush) {
        line.Background(dividerBrush);
    }
    return line;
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

Controls::Border MakeNativeCard(const Controls::Border& sampleCard,
                                const Xaml::FrameworkElement& nativeSibling,
                                const wchar_t* name,
                                const Xaml::UIElement& content) {
    Controls::Border card;
    card.Name(name);
    card.Child(content);
    card.Padding(Xaml::Thickness{0, 0, 0, 0});
    card.HorizontalAlignment(Xaml::HorizontalAlignment::Stretch);

    if (sampleCard) {
        card.Background(sampleCard.Background());
        card.BorderBrush(sampleCard.BorderBrush());
        auto bt = sampleCard.BorderThickness();
        if (bt.Left > 0 || bt.Top > 0 || bt.Right > 0 || bt.Bottom > 0) {
            card.BorderThickness(bt);
        } else {
            card.BorderThickness(Xaml::Thickness{1, 1, 1, 1});
        }
        auto cr = sampleCard.CornerRadius();
        if (cr.TopLeft > 0 || cr.TopRight > 0 || cr.BottomRight > 0 || cr.BottomLeft > 0) {
            card.CornerRadius(cr);
        } else {
            card.CornerRadius(Xaml::CornerRadius{6, 6, 6, 6});
        }
    } else {
        if (auto bg = LookupThemeBrush(L"CardBackgroundFillColorDefaultBrush")) {
            card.Background(bg);
        }
        if (auto br = LookupThemeBrush(L"CardStrokeColorDefaultBrush")) {
            card.BorderBrush(br);
        }
        card.BorderThickness(Xaml::Thickness{1, 1, 1, 1});
        card.CornerRadius(Xaml::CornerRadius{6, 6, 6, 6});
    }

    if (nativeSibling) {
        auto m = nativeSibling.Margin();
        card.Margin(Xaml::Thickness{m.Left, m.Top > 0 ? m.Top : 8.0, m.Right, m.Bottom > 0 ? m.Bottom : 8.0});
        double maxW = nativeSibling.MaxWidth();
        if (maxW > 300.0 && maxW < 10000.0) {
            card.MaxWidth(maxW);
        }
    } else {
        card.Margin(Xaml::Thickness{0, 8, 0, 8});
    }
    return card;
}

Controls::Grid MakeToggleRow(const wchar_t* titleText,
                             const wchar_t* descText,
                             bool initialVal,
                             const Media::Brush& secondaryBrush,
                             std::function<void(bool)> onChanged) {
    Controls::Grid row;
    row.Padding(Xaml::Thickness{16, 12, 16, 12});
    row.MinHeight(52.0);
    Controls::ColumnDefinition c0;
    c0.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Star});
    Controls::ColumnDefinition c1;
    c1.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Auto});
    row.ColumnDefinitions().Append(c0);
    row.ColumnDefinitions().Append(c1);

    Controls::StackPanel labels;
    labels.VerticalAlignment(Xaml::VerticalAlignment::Center);
    labels.Spacing(2.0);
    labels.Margin(Xaml::Thickness{0, 0, 16, 0});

    Controls::TextBlock title;
    title.Text(titleText);
    title.FontSize(14.0);
    title.TextWrapping(Xaml::TextWrapping::Wrap);
    labels.Children().Append(title);

    if (descText && descText[0]) {
        Controls::TextBlock desc;
        desc.Text(descText);
        desc.FontSize(12.0);
        desc.TextWrapping(Xaml::TextWrapping::Wrap);
        if (secondaryBrush) desc.Foreground(secondaryBrush);
        else desc.Opacity(0.68);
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

void AppendDetailRow(Controls::StackPanel& detailPanel,
                     const Media::Brush& dividerBrush,
                     const Xaml::UIElement& row) {
    detailPanel.Children().Append(MakeDivider(dividerBrush));
    detailPanel.Children().Append(row);
}

void UpdateSettingAndReload(std::function<void(PluginSettings&)> mutator, bool clearCache = false) {
    PluginSettings s = LoadPluginSettings();
    mutator(s);
    SavePluginSettings(s);
    ReloadEngineSettings(clearCache);
}

void MountSettingsCardOnGeneralPage(const Xaml::DependencyObject& generalPage) {
    if (auto fe = generalPage.try_as<Xaml::FrameworkElement>()) {
        if (!fe.IsLoaded()) return;
    }

    Controls::StackPanel targetPanel{nullptr};
    unsigned bestScore = 0;
    FindBestSettingsStackPanel(generalPage, targetPanel, bestScore, 0);
    if (!targetPanel) {
        static std::atomic<bool> loggedNoPanel{false};
        if (!loggedNoPanel.exchange(true)) {
            LogLine(L"[SettingsUI] 已找到常规设置页，但未找到可挂载的垂直 StackPanel");
        }
        return;
    }
    if (HasMountedCard(targetPanel)) return;

    Controls::Border sampleCard = FindNativeCardBorder(targetPanel);
    Xaml::FrameworkElement nativeSibling{nullptr};
    auto existingCount = targetPanel.Children().Size();
    if (existingCount > 0) {
        nativeSibling = targetPanel.Children().GetAt(existingCount - 1).try_as<Xaml::FrameworkElement>();
    }

    Media::Brush secondaryBrush = LookupThemeBrush(L"TextFillColorSecondaryBrush");
    Media::Brush dividerBrush = LookupThemeBrush(L"DividerStrokeColorDefaultBrush");
    if (!dividerBrush) {
        dividerBrush = sampleCard ? sampleCard.BorderBrush() : LookupThemeBrush(L"CardStrokeColorDefaultBrush");
    }

    PluginSettings cfg = LoadPluginSettings();

    // Outer container inside the native-styled card (full-bleed dividers, matching native SettingsExpander)
    Controls::StackPanel rootStack;
    rootStack.Spacing(0.0);

    // Header row: Title + Status + Master Toggle + Native Chevron Button
    Media::Brush transparentBrush = LookupThemeBrush(L"SubtleFillColorTransparentBrush");
    if (!transparentBrush) {
        transparentBrush = Media::SolidColorBrush{};
    }

    Controls::Grid headerGrid;
    headerGrid.Background(transparentBrush); // Required for WinUI hit-testing on blank header space
    headerGrid.Padding(Xaml::Thickness{16, 14, 12, 14});
    headerGrid.MinHeight(64.0);
    Controls::ColumnDefinition hc0;
    hc0.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Star});
    Controls::ColumnDefinition hc1;
    hc1.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Auto});
    headerGrid.ColumnDefinitions().Append(hc0);
    headerGrid.ColumnDefinitions().Append(hc1);

    Controls::StackPanel headerLabels;
    headerLabels.VerticalAlignment(Xaml::VerticalAlignment::Center);
    headerLabels.Spacing(2.0);
    headerLabels.Margin(Xaml::Thickness{0, 0, 12, 0});

    Controls::TextBlock headerTitle;
    headerTitle.Text(L10n(L"原地区标题增强 (TitleScope)", L"Original-Region Titles (TitleScope)"));
    headerTitle.FontSize(14.0);
    headerLabels.Children().Append(headerTitle);

    Controls::TextBlock statusText;
    statusText.Text(FormatCacheSummary());
    statusText.FontSize(12.0);
    statusText.TextWrapping(Xaml::TextWrapping::Wrap);
    if (secondaryBrush) statusText.Foreground(secondaryBrush);
    else statusText.Opacity(0.68);
    headerLabels.Children().Append(statusText);

    Controls::StackPanel headerRight;
    headerRight.Orientation(Controls::Orientation::Horizontal);
    headerRight.Spacing(8.0);
    headerRight.VerticalAlignment(Xaml::VerticalAlignment::Center);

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
    masterToggle.Tapped([](const auto&, const Xaml::Input::TappedRoutedEventArgs& e) {
        e.Handled(true);
    });

    Controls::FontIcon chevronIcon;
    chevronIcon.Glyph(L"\uE70D"); // ChevronDown
    chevronIcon.FontSize(12.0);

    Controls::Button expandBtn;
    expandBtn.Content(chevronIcon);
    expandBtn.Width(36.0);
    expandBtn.Height(32.0);
    expandBtn.Padding(Xaml::Thickness{0, 0, 0, 0});
    expandBtn.BorderThickness(Xaml::Thickness{0, 0, 0, 0});
    expandBtn.Background(transparentBrush);
    expandBtn.VerticalAlignment(Xaml::VerticalAlignment::Center);
    Automation::AutomationProperties::SetName(
        expandBtn, L10n(L"展开或收起 TitleScope 选项", L"Expand or collapse TitleScope options"));
    expandBtn.Tapped([](const auto&, const Xaml::Input::TappedRoutedEventArgs& e) {
        e.Handled(true);
    });

    headerRight.Children().Append(masterToggle);
    headerRight.Children().Append(expandBtn);

    Controls::Grid::SetColumn(headerLabels, 0);
    Controls::Grid::SetColumn(headerRight, 1);
    headerGrid.Children().Append(headerLabels);
    headerGrid.Children().Append(headerRight);
    rootStack.Children().Append(headerGrid);

    // Collapsible detail panel
    Controls::StackPanel detailPanel;
    detailPanel.Name(kDetailPanelName);
    detailPanel.Visibility(Xaml::Visibility::Collapsed);
    detailPanel.Spacing(0.0);

    // Wire expand/collapse on both chevron button and entire header blank space
    auto weakDetail = winrt::make_weak(detailPanel);
    auto weakStatus = winrt::make_weak(statusText);
    auto weakChevron = winrt::make_weak(chevronIcon);
    auto toggleExpand = [weakDetail, weakStatus, weakChevron]() {
        auto detail = weakDetail.get();
        if (!detail) return;
        bool opening = detail.Visibility() == Xaml::Visibility::Collapsed;
        detail.Visibility(opening ? Xaml::Visibility::Visible : Xaml::Visibility::Collapsed);
        if (auto icon = weakChevron.get()) {
            icon.Glyph(opening ? L"\uE70E" : L"\uE70D"); // ChevronUp : ChevronDown
        }
        if (auto st = weakStatus.get()) {
            st.Text(FormatCacheSummary());
        }
    };
    expandBtn.Click([toggleExpand](const auto&, const auto&) { toggleExpand(); });
    headerGrid.Tapped([toggleExpand](const auto&, const Xaml::Input::TappedRoutedEventArgs& e) {
        e.Handled(true);
        toggleExpand();
    });

    // Language whitelist toggles
    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"日语 (ja-JP)", L"Japanese (ja-JP)"),
        L10n(L"将罗马音或中文译名还原为日文原名（含假名/汉字与日区原艺名）",
             L"Restore romaji or translated titles/artists to original Japanese"),
        cfg.allowJapanese, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowJapanese = v; }); }));

    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"欧美英文原名 (en-US)", L"English (en-US)"),
        L10n(L"将中文译名还原为欧美英文原名", L"Restore localized titles to original English"),
        cfg.allowEnglish, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowEnglish = v; }); }));

    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"韩语 (ko-KR)", L"Korean (ko-KR)"),
        L10n(L"还原 K-Pop 韩文原名与韩区艺人名", L"Restore original Korean titles and artists"),
        cfg.allowKorean, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowKorean = v; }); }));

    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"中文 / 华语 (zh-Hans-CN)", L"Chinese (zh-Hans-CN)"),
        L10n(L"还原华语歌曲中文原名", L"Restore original Chinese titles"),
        cfg.allowChinese, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowChinese = v; }); }));

    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"其他非拉丁语系", L"Other non-Latin languages"),
        L10n(L"允许其他非拉丁语系原地区标题还原", L"Allow other non-Latin scripts"),
        cfg.allowOtherNonLatin, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.allowOtherNonLatin = v; }); }));

    // Behavior toggles
    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"仅修正罗马音", L"Romaji only"),
        L10n(L"仅当标题/艺人从拉丁字母或中文译名还原为原语种时才改写",
             L"Only rewrite when script differs from localized romaji/translation"),
        cfg.romajiOnly, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.romajiOnly = v; }); }));

    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"还原日语中文译名", L"Restore Japanese Kanji/Han titles"),
        L10n(L"还原简体中文译名（如「米津玄师」→「米津玄師」、「宝儿」→「BoA」）",
             L"Restore Simplified Chinese localized names to Japanese originals"),
        cfg.restoreJapaneseHanTitles, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.restoreJapaneseHanTitles = v; }); }));

    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"启用 Apple Music 网页目录 API", L"Use Apple Music Web Catalog API"),
        L10n(L"优先通过匿名 Token 获取精准 ISRC 与流派（推荐开启）",
             L"Use public web catalog API for ISRC & genre disambiguation"),
        cfg.enableWebCatalogApi, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.enableWebCatalogApi = v; }); }));

    AppendDetailRow(detailPanel, dividerBrush, MakeToggleRow(
        L10n(L"输出诊断日志", L"Enable debug logging"),
        L10n(L"输出详细解析日志到 title-scope.log 与 DebugView，便于排查问题",
             L"Write detailed resolver logs to title-scope.log and DebugView"),
        cfg.enableDebugLog, secondaryBrush,
        [](bool v) { UpdateSettingAndReload([v](PluginSettings& s) { s.enableDebugLog = v; }); }));

    // Account Storefront row (ComboBox)
    {
        Controls::Grid sfRow;
        sfRow.Padding(Xaml::Thickness{16, 12, 16, 12});
        sfRow.MinHeight(52.0);
        Controls::ColumnDefinition c0;
        c0.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Star});
        Controls::ColumnDefinition c1;
        c1.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Auto});
        sfRow.ColumnDefinitions().Append(c0);
        sfRow.ColumnDefinitions().Append(c1);

        Controls::StackPanel sfLabels;
        sfLabels.VerticalAlignment(Xaml::VerticalAlignment::Center);
        sfLabels.Spacing(2.0);
        sfLabels.Margin(Xaml::Thickness{0, 0, 16, 0});

        Controls::TextBlock sfLabel;
        sfLabel.Text(L10n(L"账号商店地区 (Storefront)", L"Account Storefront"));
        sfLabel.FontSize(14.0);
        sfLabels.Children().Append(sfLabel);

        Controls::TextBlock sfDesc;
        sfDesc.Text(L10n(L"用于查询曲目原始元数据与 ISRC 的基础商店区域",
                         L"Base Apple Music storefront used to look up track metadata & ISRC"));
        sfDesc.FontSize(12.0);
        sfDesc.TextWrapping(Xaml::TextWrapping::Wrap);
        if (secondaryBrush) sfDesc.Foreground(secondaryBrush);
        else sfDesc.Opacity(0.68);
        sfLabels.Children().Append(sfDesc);

        Controls::ComboBox sfBox;
        sfBox.Width(120.0);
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

        Controls::Grid::SetColumn(sfLabels, 0);
        Controls::Grid::SetColumn(sfBox, 1);
        sfRow.Children().Append(sfLabels);
        sfRow.Children().Append(sfBox);
        AppendDetailRow(detailPanel, dividerBrush, sfRow);
    }

    // Clear cache row (Button)
    {
        Controls::Grid cacheRow;
        cacheRow.Padding(Xaml::Thickness{16, 12, 16, 12});
        cacheRow.MinHeight(52.0);
        Controls::ColumnDefinition c0;
        c0.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Star});
        Controls::ColumnDefinition c1;
        c1.Width(Xaml::GridLength{1.0, Xaml::GridUnitType::Auto});
        cacheRow.ColumnDefinitions().Append(c0);
        cacheRow.ColumnDefinitions().Append(c1);

        Controls::StackPanel cacheLabels;
        cacheLabels.VerticalAlignment(Xaml::VerticalAlignment::Center);
        cacheLabels.Spacing(2.0);
        cacheLabels.Margin(Xaml::Thickness{0, 0, 16, 0});

        Controls::TextBlock cacheTitle;
        cacheTitle.Text(L10n(L"本地缓存", L"Local Cache"));
        cacheTitle.FontSize(14.0);
        cacheLabels.Children().Append(cacheTitle);

        Controls::TextBlock cacheHint;
        cacheHint.Text(L10n(L"清空本地曲目、艺人、专辑及负缓存并重新解析",
                            L"Clear all local track, artist, album, and negative caches"));
        cacheHint.FontSize(12.0);
        cacheHint.TextWrapping(Xaml::TextWrapping::Wrap);
        if (secondaryBrush) cacheHint.Foreground(secondaryBrush);
        else cacheHint.Opacity(0.68);
        cacheLabels.Children().Append(cacheHint);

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

        Controls::Grid::SetColumn(cacheLabels, 0);
        Controls::Grid::SetColumn(clearBtn, 1);
        cacheRow.Children().Append(cacheLabels);
        cacheRow.Children().Append(clearBtn);
        AppendDetailRow(detailPanel, dividerBrush, cacheRow);
    }

    rootStack.Children().Append(detailPanel);

    Controls::Border rootCard = MakeNativeCard(sampleCard, nativeSibling, kRootCardName, rootStack);
    targetPanel.Children().Append(rootCard);
    LogLine(L"[SettingsUI] 已在「常规 (General)」设置页挂载 TitleScope 原生设置卡片");
}

void TryScanAndMountOnUiThread(const Xaml::Window& win) noexcept {
    if (g_uiStopping.load() || !win) return;
    try {
        std::unordered_set<std::uintptr_t> visited;
        Xaml::DependencyObject generalPage{nullptr};

        if (auto content = win.Content().try_as<Xaml::DependencyObject>()) {
            FindGeneralSettingsPage(content, generalPage, visited, 0);
        }

        if (!generalPage) {
            try {
                auto popups = Media::VisualTreeHelper::GetOpenPopups(win);
                for (const auto& popup : popups) {
                    if (auto child = popup.Child().try_as<Xaml::DependencyObject>()) {
                        FindGeneralSettingsPage(child, generalPage, visited, 0);
                        if (generalPage) break;
                    }
                }
            } catch (...) {
            }
        }

        if (generalPage) {
            MountSettingsCardOnGeneralPage(generalPage);
        }
    } catch (const winrt::hresult_error& err) {
        static std::atomic<bool> loggedUiErr{false};
        if (!loggedUiErr.exchange(true)) {
            LogLine(L"[SettingsUI] 扫描/挂载异常 hr=" + FormatHr(err.code()) + L" msg=" +
                    std::wstring(err.message()));
        }
    } catch (...) {
        static std::atomic<bool> loggedUnknownErr{false};
        if (!loggedUnknownErr.exchange(true)) {
            LogLine(L"[SettingsUI] 扫描/挂载发生未知异常");
        }
    }
}

} // namespace

void StartSettingsUiAdapter() {
    g_uiStopping.store(false);
    g_uiWorkerActive.store(true);
    std::thread([]() {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (...) {
        }
        LogLine(L"[SettingsUI] 设置页适配器线程已启动");

        while (!g_uiStopping.load()) {
            Sleep(800);
            if (g_uiStopping.load()) break;
            if (GetModuleHandleW(L"AMP.Utils.dll") == nullptr) continue;

            try {
                auto win = GetAppleMusicWindow(L"MainWindow");
                if (!win) continue;
                auto dispatcher = win.DispatcherQueue();
                if (!dispatcher) continue;

                if (!g_loggedDispatcherBound.exchange(true)) {
                    LogLine(L"[SettingsUI] 已获取 MainWindow DispatcherQueue，开始监听「常规」设置页");
                }

                auto weakWin = winrt::make_weak(win);
                dispatcher.TryEnqueue([weakWin]() noexcept {
                    if (g_uiStopping.load()) return;
                    if (auto liveWin = weakWin.get()) {
                        TryScanAndMountOnUiThread(liveWin);
                    }
                });
            } catch (const winrt::hresult_error& err) {
                static std::atomic<bool> loggedPollErr{false};
                if (!loggedPollErr.exchange(true)) {
                    LogLine(L"[SettingsUI] DispatcherQueue 调度失败 hr=" + FormatHr(err.code()) +
                            L" msg=" + std::wstring(err.message()));
                }
            } catch (...) {
            }
        }
        g_uiWorkerActive.store(false);
    }).detach();
}

void StopSettingsUiAdapter() {
    g_uiStopping.store(true);
    for (int i = 0; i < 30 && g_uiWorkerActive.load(); ++i) {
        Sleep(50);
    }
}

} // namespace titlescope
