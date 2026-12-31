<h1 align="center">TitleScope for Windows</h1>

<p align="center">
  <strong>Windows 版 Apple Music 原地区标题增强独立插件</strong>
</p>

<p align="center">
  <a href="https://github.com/Tsukizheng/apple-music-title-scope-win/releases/latest"><img src="https://img.shields.io/github/v/release/Tsukizheng/apple-music-title-scope-win?style=flat-square&color=F45F6B" alt="Release" /></a>
  <a href="https://github.com/Tsukizheng/apple-music-title-scope-win/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/Tsukizheng/apple-music-title-scope-win/build.yml?style=flat-square&label=build" alt="Build" /></a>
  <img src="https://img.shields.io/badge/Windows-10%2F11%20x64-0078D4?style=flat-square&logo=windows&logoColor=white" alt="Windows 10/11 x64" />
  <img src="https://img.shields.io/badge/Windhawk-Not%20Required-3DDC84?style=flat-square" alt="No Windhawk Required" />
</p>

无需安装 Windhawk，以独立原生插件的形式直接增强 Windows 版 Apple Music，自动将罗马音或中文译名的歌曲、艺人、专辑还原为原地区官方名称，并将设置项原生内嵌到 Apple Music 的 **「设置 → 常规」** 页面中。

## 效果对比

### 专辑详情页

<div align="center">
<table>
  <tr>
    <th align="center" width="50%">修正前</th>
    <th align="center" width="50%">修正后</th>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/album-before.jpg" alt="专辑页修正前" width="100%" /></td>
    <td align="center"><img src="docs/images/album-after.jpg" alt="专辑页修正后" width="100%" /></td>
  </tr>
</table>
</div>

### 歌单列表页（歌名 · 艺人 · 专辑三列同步还原）

<div align="center">
<table>
  <tr>
    <th align="center" width="50%">修正前</th>
    <th align="center" width="50%">修正后</th>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/playlist-before.jpg" alt="歌单页修正前" width="100%" /></td>
    <td align="center"><img src="docs/images/playlist-after.jpg" alt="歌单页修正后" width="100%" /></td>
  </tr>
</table>
</div>

## 核心特性

- **客户端内 UI 原地修正**：播放栏、迷你播放器、歌单、专辑页、艺人页、推荐卡片与搜索结果实时还原原地区歌名、艺人名与专辑名，并自动原地刷新歌单三列。
- **SMTC 原地改写**：保留 Apple Music 原生 `SourceAppUserModelId`、封面与时间轴，Lyricify / LyricsBlossom / BetterLyrics 等歌词软件无感生效。
- **原生设置页内嵌**：直接在 Apple Music 的 **「设置 → 常规」** 页面底部嵌入原生风格的折叠设置卡片，自动适配深色/浅色主题，开关修改即时热生效。
- **零后台常驻**：借鉴 [AMExclusive](https://github.com/AntiOblivionis/AMExclusive) 的伴生计划任务机制，仅在 `AppleMusic.exe` 启动时由 Windows 事件触发器（`EventID=201`）自动拉起轻量注入器 `title-scope-loader.exe`，注入 `title-scope.dll` 后立即退出。
- **精准语言与地区识别**：
  - 支持语言白名单：日语 (`ja-JP`)、欧美英文原名 (`en-US`)、韩语 (`ko-KR`)、中文/华语 (`zh-Hans-CN`)、其他非拉丁语系。
  - 支持仅修正罗马音、还原日语简体中文译名（如 `米津玄师` → `米津玄師`、`Official胡子男dism` → `Official髭男dism`），以及中文译名还原为原始拉丁艺名（如 `宝儿` → `BoA`、`彩虹乐队` → `L'Arc-en-Ciel`）。
  - 严格区分日文假名与中文欧美译名间隔号（`・`），避免将欧美古典/流行艺人误判为日区。
  - 合作曲目拆分单艺人映射，避免重复拼接；过滤年份/发行类型副标题；防短歌名与 CJK → `en-US` 误匹配。
- **目录直查与限流保护**：
  - 优先读取 `IContentDescriptor::get_AdamId()` / `get_CanonicalId()` 直查 Apple Music 网页目录 API（自动提取匿名 ES256 Token），支持 `filter[isrc]` 多版本消歧与 `us` 全球兜底。
  - 搜索节流 + HTTP 429/403 退避 + 持久化负缓存（`negative.tsv`），避免重启后反复搜索。

## 快速安装

1. 从 [Releases](https://github.com/Tsukizheng/apple-music-title-scope-win/releases/latest) 下载 `TitleScope-Win-x64.zip` 并解压。
2. 双击运行 **`Install.cmd`**（无需管理员权限；若 Apple Music 正在运行，安装脚本会自动关闭并重启以加载新版插件）。
3. 打开 Apple Music：
   - 约 2 秒后自动生效，无需先播放歌曲。
   - 打开 **设置 → 常规**，滚动到底部即可看到 **「原地区标题增强 (TitleScope)」** 折叠卡片，点击卡片顶部栏或箭头即可展开/收起，随时调整语言白名单、罗马音策略、商店地区与清空缓存。

### 卸载

双击运行 **`Uninstall.cmd`** 即可移除伴生计划任务与 `%PUBLIC%\TitleScope` 安装目录。

## 配置与缓存位置

- **安装目录**：`%PUBLIC%\TitleScope\`（含 `title-scope.dll`、`title-scope-loader.exe`）
- **配置与缓存目录**（受 MSIX VFS 重定向）：
  `%LOCALAPPDATA%\Packages\AppleInc.AppleMusicWin_nzyj5cx40ttqa\LocalCache\Local\TitleScope\`
  - `config.ini`：插件设置
  - `cache.tsv` / `artists.tsv` / `artist_aliases.tsv` / `album_aliases.tsv` / `negative.tsv`：本地解析缓存
  - `title-scope.log`：运行与诊断日志（可在设置卡片中开关详细日志）

<details>
<summary><strong>从源码构建（Windows x64）</strong></summary>

<br />

需要 Visual Studio 2022（C++ 桌面开发工具）、CMake 3.24+ 与 Windows SDK（含 `cppwinrt.exe`）：

```powershell
# 1. 下载 WinUI 3 元数据（若本机已安装 Apple Music 也可省略，CMake 会自动探测）
./scripts/Get-WinUIMetadata.ps1 -OutputDirectory build/winui-meta

# 2. 配置并编译 Release
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DWINUI_METADATA_DIR="$PWD/build/winui-meta"
cmake --build build --config Release --parallel
```

构建产物位于 `build/Release/title-scope.dll` 与 `build/Release/title-scope-loader.exe`。

</details>

## 致谢

- 原地区解析策略源自 Android 端 [AM++](https://github.com/Zennmn/AM-plus-plus) 与 [title-scope-plugin](https://github.com/Tsukizheng/title-scope-plugin)。
- 伴生计划任务注入与 WinUI 3 设置页卡片适配思路参考了 [AntiOblivionis/AMExclusive](https://github.com/AntiOblivionis/AMExclusive)。
- Hook 引擎使用 [MinHook](https://github.com/TsudaKageyu/minhook)。
