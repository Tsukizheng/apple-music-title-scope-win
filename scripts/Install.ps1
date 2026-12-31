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

# Stop Apple Music cleanly before replacing DLL
$wasRunning = $false
$amProcs = @(Get-Process -Name 'AppleMusic' -ErrorAction SilentlyContinue)
if ($amProcs.Count -gt 0) {
    $wasRunning = $true
    Write-Host "[TitleScope] 正在关闭运行中的 Apple Music 以更新插件..."
    $amProcs | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 2
}

Write-Host "[TitleScope] 安装目录: $InstallDirectory"
New-Item -ItemType Directory -Path $InstallDirectory -Force | Out-Null

# Configure directory ACL BEFORE copying so AppContainer AppleMusic.exe can read & execute the DLL
Write-Host "[TitleScope] 配置 AppContainer 读取权限..."
$userSid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
& icacls.exe $InstallDirectory /grant "*$($userSid):(OI)(CI)(F)" '*S-1-15-2-1:(OI)(CI)(RX)' /T /Q | Out-Null

$dllDst = Join-Path $InstallDirectory 'title-scope.dll'
$loaderDst = Join-Path $InstallDirectory 'title-scope-loader.exe'
Copy-Item -LiteralPath $dllSrc -Destination $dllDst -Force
Copy-Item -LiteralPath $loaderSrc -Destination $loaderDst -Force
& icacls.exe $dllDst /grant '*S-1-15-2-1:(RX)' /Q | Out-Null

# Register per-user Windows Scheduled Task triggered on AppleMusic.exe launch (EventID 201)
$taskName = "TitleScope-AppleMusic-$userSid"
Write-Host "[TitleScope] 注册随 Apple Music 启动的伴生计划任务 ($taskName)..."
$service = New-Object -ComObject Schedule.Service
$service.Connect()
$folder = $service.GetFolder('\')
$task = $service.NewTask(0)
$task.RegistrationInfo.Description = '随 Windows 版 Apple Music 启动 TitleScope 原地区标题增强插件，注入后立即退出，无后台常驻。'
$task.Principal.UserId = $userSid
$task.Principal.LogonType = 3 # TASK_LOGON_INTERACTIVE_TOKEN
$task.Principal.RunLevel = 0  # TASK_RUNLEVEL_LUA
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

$folder.RegisterTaskDefinition($taskName, $task, 6, $userSid, $null, 3, $null) | Out-Null

# Relaunch Apple Music and inject immediately
if ($wasRunning) {
    $pkg = Get-AppxPackage -Name 'AppleInc.AppleMusicWin' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($pkg) {
        Write-Host "[TitleScope] 正在重新启动 Apple Music..."
        Start-Process -FilePath "$env:WINDIR\explorer.exe" -ArgumentList "shell:AppsFolder\$($pkg.PackageFamilyName)!App"
        Start-Sleep -Seconds 3
        Start-Process -FilePath $loaderDst -ArgumentList '--inject-now' -Wait -WindowStyle Hidden
    }
}

Write-Host ""
Write-Host "[TitleScope] 安装完成！" -ForegroundColor Green
Write-Host "  - 打开 Apple Music 后自动生效（无需 Windhawk，无后台常驻）。"
Write-Host "  - 在 Apple Music 的「设置 -> 常规」页面底部可调整插件开关与语言白名单。"
Write-Host "  - 诊断日志位于: $env:LOCALAPPDATA\TitleScope\loader.log 与 title-scope.log"
