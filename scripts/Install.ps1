[CmdletBinding()]
param(
    [string]$SourceDirectory = (Split-Path -Parent $PSScriptRoot),
    [string]$InstallDirectory = (Join-Path $env:PUBLIC 'TitleScope')
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)

$dllSrc = Join-Path $SourceDirectory 'title-scope.dll'
$loaderSrc = Join-Path $SourceDirectory 'title-scope-loader.exe'

if (-not (Test-Path -LiteralPath $dllSrc) -or -not (Test-Path -LiteralPath $loaderSrc)) {
    throw "未找到 title-scope.dll 或 title-scope-loader.exe，请先下载 Release 压缩包或完成编译。"
}

Write-Host "[TitleScope] 安装目录: $InstallDirectory"
New-Item -ItemType Directory -Path $InstallDirectory -Force | Out-Null

# If Apple Music is running and holds an older DLL, warn and copy safely
$dllDst = Join-Path $InstallDirectory 'title-scope.dll'
$loaderDst = Join-Path $InstallDirectory 'title-scope-loader.exe'

try {
    Copy-Item -LiteralPath $dllSrc -Destination $dllDst -Force
    Copy-Item -LiteralPath $loaderSrc -Destination $loaderDst -Force
} catch {
    Write-Warning "无法覆盖正在使用的 DLL，请先完全退出 Apple Music 后重新运行 Install.cmd。"
    throw
}

# Grant ALL APPLICATION PACKAGES (S-1-15-2-1) Read & Execute so AppContainer AppleMusic.exe can load the DLL
Write-Host "[TitleScope] 配置 AppContainer 读取权限..."
& icacls.exe $InstallDirectory /grant '*S-1-15-2-1:(OI)(CI)(RX)' /T /Q | Out-Null

# Register per-user Windows Scheduled Task triggered on AppleMusic.exe launch (EventID 201)
$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$taskName = "TitleScope-AppleMusic-$sid"

Write-Host "[TitleScope] 注册随 Apple Music 启动的伴生计划任务 ($taskName)..."
$service = New-Object -ComObject Schedule.Service
$service.Connect()
$folder = $service.GetFolder('\')
$task = $service.NewTask(0)
$task.RegistrationInfo.Description = '随 Windows 版 Apple Music 启动 TitleScope 原地区标题增强插件，注入后立即退出，无后台常驻。'
$task.Principal.UserId = $sid
$task.Principal.LogonType = 3 # TASK_LOGON_INTERACTIVE_TOKEN
$task.Principal.RunLevel = 0  # TASK_RUNLEVEL_LUA (standard user)
$task.Settings.MultipleInstances = 3 # TASK_INSTANCES_STOP_EXISTING
$task.Settings.Hidden = $true
$task.Settings.AllowHardTerminate = $true
$task.Settings.DisallowStartIfOnBatteries = $false
$task.Settings.StopIfGoingOnBatteries = $false
$task.Settings.ExecutionTimeLimit = 'PT1M'
$task.Settings.StartWhenAvailable = $false
$task.Settings.AllowDemandStart = $true

$trigger = $task.Triggers.Create(0) # TASK_TRIGGER_EVENT
$trigger.Enabled = $true
$trigger.Subscription = @'
<QueryList><Query Id="0" Path="Microsoft-Windows-AppModel-Runtime/Admin"><Select Path="Microsoft-Windows-AppModel-Runtime/Admin">*[System[Provider[@Name='Microsoft-Windows-AppModel-Runtime'] and EventID=201] and EventData[Data[@Name='ImageName']='AppleMusic.exe' and Data[@Name='ApplicationName']='AppleInc.AppleMusicWin_nzyj5cx40ttqa!App']]</Select></Query></QueryList>
'@

$action = $task.Actions.Create(0) # TASK_ACTION_EXEC
$action.Path = $loaderDst
$action.WorkingDirectory = $InstallDirectory

$folder.RegisterTaskDefinition($taskName, $task, 6, $sid, $null, 3, $null) | Out-Null

# If AppleMusic.exe is already running, inject immediately
if (Get-Process -Name 'AppleMusic' -ErrorAction SilentlyContinue) {
    Write-Host "[TitleScope] 检测到 Apple Music 正在运行，尝试立即注入..."
    Start-Process -FilePath $loaderDst -ArgumentList '--inject-now' -Wait -WindowStyle Hidden
}

Write-Host ""
Write-Host "[TitleScope] 安装完成！" -ForegroundColor Green
Write-Host "  - 打开或重启 Apple Music 后自动生效（无需安装 Windhawk，平时无后台常驻）。"
Write-Host "  - 在 Apple Music 的「设置 -> 通用」页面底部即可直接调整插件开关与语言白名单。"
