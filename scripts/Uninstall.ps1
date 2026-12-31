[CmdletBinding()]
param(
    [string]$InstallDirectory = (Join-Path $env:PUBLIC 'TitleScope'),
    [switch]$RemoveCache
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)

$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$taskName = "TitleScope-AppleMusic-$sid"

Write-Host "[TitleScope] 移除伴生计划任务 ($taskName)..."
try {
    $service = New-Object -ComObject Schedule.Service
    $service.Connect()
    $folder = $service.GetFolder('\')
    $folder.DeleteTask($taskName, 0)
    Write-Host "[TitleScope] 已移除计划任务。"
} catch {
    Write-Host "[TitleScope] 计划任务不存在或已移除。"
}

if (Test-Path -LiteralPath $InstallDirectory) {
    Write-Host "[TitleScope] 清理安装目录: $InstallDirectory"
    try {
        Remove-Item -LiteralPath $InstallDirectory -Recurse -Force
    } catch {
        Write-Warning "部分文件正在被 Apple Music 占用，请完全退出 Apple Music 后再运行一次 Uninstall.cmd 或手动删除 $InstallDirectory。"
    }
}

if ($RemoveCache) {
    $cacheDir = Join-Path $env:LOCALAPPDATA 'TitleScope'
    if (Test-Path -LiteralPath $cacheDir) {
        Remove-Item -LiteralPath $cacheDir -Recurse -Force
        Write-Host "[TitleScope] 已清理配置与缓存目录: $cacheDir"
    }
}

Write-Host ""
Write-Host "[TitleScope] 卸载完成。" -ForegroundColor Green
