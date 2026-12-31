# TitleScope for Windows Apple Music（独立原生插件版）

无需安装 Windhawk，以独立原生插件的形式直接增强 Windows 版 Apple Music：

- **客户端内 UI 原地修正**：播放栏、迷你播放器、歌单、专辑页、艺人页、推荐卡片与搜索结果实时还原原地区歌名、艺人名与专辑名。
- **SMTC 原地改写**：保留 Apple Music 原生 `SourceAppUserModelId`、封面与时间轴，Lyricify / LyricsBlossom / BetterLyrics 等歌词软件无感生效。
- **原生设置页内嵌**：直接在 Apple Music 的 **「设置 → 常规 (General)」** 页面底部嵌入原生风格的折叠设置卡片，自动适配深色/浅色主题，开关修改即时热生效。
- **零后台常驻**：借鉴 [AMExclusive](https://github.com/AntiOblivionis/AMExclusive) 的伴生计划任务机制，仅在 `AppleMusic.exe` 启动时由 Windows 事件触发器（`EventID=201`）自动拉起轻量注入器 `title-scope-loader.exe`，注入 `title-scope.dll` 后立即退出。

---

## 快速安装

1. 从 [Releases](https://github.com/Tsukizheng/apple-music-title-scope-win/releases)（或 Actions 产物）下载 `TitleScope-Win-x64.zip` 并解压。
2. 双击运行 **`Install.cmd`**（无需管理员权限；若 Apple Music 正在运行，建议先退出再覆盖更新）。
3. 打开 Apple Music：
   - 约 2 秒后自动生效，无需先播放歌曲。
   - 打开 **设置 → 常规**，滚动到底部即可看到 **「原地区标题增强 (TitleScope)」** 卡片，点击 **「展开选项」** 调整语言白名单、罗马音策略、商店地区与清空缓存。

### 卸载

双击运行 **`Uninstall.cmd`** 即可移除计划任务与 `%PUBLIC%\TitleScope` 安装目录。

---

## 核心特性

- **语言白名单**：日语 (`ja-JP`)、欧美英文原名 (`en-US`)、韩语 (`ko-KR`)、中文/华语 (`zh-Hans-CN`)、其他非拉丁语系。
- **智能还原策略**：
  - 支持仅修正罗马音、还原日语简体中文译名（如 `米津玄师` → `米津玄師`、`Official胡子男dism` → `Official髭男dism`）。
  - 支持中文译名还原为原始拉丁艺名（如 `宝儿` → `BoA`、`彩虹乐队` → `L'Arc-en-Ciel`）。
  - 合作曲目拆分单艺人映射，避免重复拼接；过滤年份/发行类型副标题；防短歌名与 CJK → `en-US` 误匹配。
- **目录直查与限流保护**：
  - 优先读取 `IContentDescriptor::get_AdamId()` / `get_CanonicalId()` 直查 Apple Music 网页目录 API（自动提取匿名 ES256 Token），支持 `filter[isrc]` 多版本消歧与 `us` 全球兜底。
  - 搜索节流 + HTTP 429/403 退避 + 持久化负缓存（`negative.tsv`），避免重启后反复搜索。

---

## 配置与缓存位置

- 安装目录：`%PUBLIC%\TitleScope\`（含 `title-scope.dll`、`title-scope-loader.exe`）
- 配置与缓存：`%LOCALAPPDATA%\TitleScope\`
  - `config.ini`：插件设置
  - `cache.tsv` / `artists.tsv` / `artist_aliases.tsv` / `negative.tsv`：本地解析缓存

---

## 从源码构建（Windows x64）

需要 Visual Studio 2022（C++ 桌面开发工具）、CMake 3.24+ 与 Windows SDK（含 `cppwinrt.exe`）：

```powershell
# 1. 下载 WinUI 3 元数据（若本机已安装 Apple Music 也可省略，CMake 会自动探测）
./scripts/Get-WinUIMetadata.ps1 -OutputDirectory build/winui-meta

# 2. 配置并编译 Release
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DWINUI_METADATA_DIR="$PWD/build/winui-meta"
cmake --build build --config Release --parallel
```

构建产物位于 `build/Release/title-scope.dll` 与 `build/Release/title-scope-loader.exe`。

## 致谢

- 原地区解析策略源自 Android 端 [AM++](https://github.com/Zennmn/AM-plus-plus) 与 [title-scope-plugin](https://github.com/Tsukizheng/title-scope-plugin)。
- 伴生计划任务注入与 WinUI 3 设置页卡片适配思路参考了 [AntiOblivionis/AMExclusive](https://github.com/AntiOblivionis/AMExclusive)。
- Hook 引擎使用 [MinHook](https://github.com/TsudaKageyu/minhook)。
