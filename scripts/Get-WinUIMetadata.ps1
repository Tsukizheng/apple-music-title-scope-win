[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$OutputDirectory
)

$ErrorActionPreference = 'Stop'

# Download Microsoft.UI.Xaml.winmd and its metadata closure from official NuGet packages
# so CMake + cppwinrt.exe can generate C++/WinRT projections on any Windows machine or CI runner.
$packages = @(
    @{ Id = 'microsoft.windowsappsdk.winui'; Version = '1.8.251222000'; Entries = @(
        'metadata/Microsoft.UI.Xaml.winmd',
        'metadata/Microsoft.UI.Text.winmd') },
    @{ Id = 'microsoft.windowsappsdk.interactiveexperiences'; Version = '1.8.251217001'; Entries = @(
        'metadata/10.0.17763.0/Microsoft.UI.winmd',
        'metadata/10.0.17763.0/Microsoft.Foundation.winmd',
        'metadata/10.0.17763.0/Microsoft.Graphics.winmd') },
    @{ Id = 'microsoft.windowsappsdk.foundation'; Version = '1.8.251220000'; Entries = @(
        'metadata/Microsoft.Windows.ApplicationModel.Resources.winmd') },
    @{ Id = 'microsoft.web.webview2'; Version = '1.0.3179.45'; Entries = @(
        'lib/Microsoft.Web.WebView2.Core.winmd') }
)

$output = New-Item -ItemType Directory -Path $OutputDirectory -Force
Add-Type -AssemblyName System.IO.Compression.FileSystem

foreach ($pkg in $packages) {
    $uri = "https://api.nuget.org/v3-flatcontainer/$($pkg.Id)/$($pkg.Version)/$($pkg.Id).$($pkg.Version).nupkg"
    $archive = Join-Path ([IO.Path]::GetTempPath()) ("ts-winui-" + [Guid]::NewGuid().ToString('N') + '.nupkg')
    try {
        Write-Host "Downloading $($pkg.Id) $($pkg.Version)..."
        Invoke-WebRequest -Uri $uri -OutFile $archive -TimeoutSec 300
        $zip = [IO.Compression.ZipFile]::OpenRead($archive)
        try {
            foreach ($entryPath in $pkg.Entries) {
                $entry = $zip.GetEntry($entryPath)
                if (-not $entry) { throw "Missing entry $entryPath in $($pkg.Id)" }
                $dest = Join-Path $output.FullName ([IO.Path]::GetFileName($entryPath))
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
            }
        } finally {
            $zip.Dispose()
        }
    } finally {
        if (Test-Path -LiteralPath $archive) { Remove-Item -LiteralPath $archive -Force }
    }
}

Write-Host "WinUI metadata extracted to $($output.FullName)"
