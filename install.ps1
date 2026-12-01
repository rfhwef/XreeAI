#Requires -Version 5.1
<#
  XreeAI installer.

  Latest release, straight into iex:
    irm https://raw.githubusercontent.com/rfhwef/XreeAI/main/install.ps1 | iex

  Direct:
    .\install.ps1 [-Version 1.1.0] [-InstallDir C:\Tools\XreeAI] [-NoLaunch] [-NoShortcuts]
#>
param(
    [string]$Version = "latest",
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA "XreeAI"),
    [switch]$NoLaunch,
    [switch]$NoShortcuts
)

$ErrorActionPreference = "Stop"
try { [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12 } catch {}

$repo = "rfhwef/XreeAI"
$ua = "XreeAI-Installer"

function Write-Step($msg) { Write-Host "  $msg" -ForegroundColor Cyan }

Write-Host ""
Write-Host "  XreeAI installer" -ForegroundColor White
Write-Host "  ----------------" -ForegroundColor DarkGray

if ($Version -eq "latest") {
    Write-Step "resolving latest release..."
    $api = "https://api.github.com/repos/$repo/releases/latest"
} else {
    $tag = $Version.TrimStart("v")
    Write-Step "resolving release v$tag..."
    $api = "https://api.github.com/repos/$repo/releases/tags/v$tag"
}

$headers = @{ "User-Agent" = $ua; "Accept" = "application/vnd.github+json" }
$release = Invoke-RestMethod -Uri $api -Headers $headers
$asset = $release.assets | Where-Object { $_.name -eq "XreeAI.exe" } | Select-Object -First 1
if (-not $asset) { $asset = $release.assets | Where-Object { $_.name -like "*.exe" } | Select-Object -First 1 }
if (-not $asset) { throw "release $($release.tag_name) has no XreeAI.exe asset" }

$tmp = Join-Path $env:TEMP ("xreeai-install-" + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Path $tmp -Force | Out-Null
$exe = Join-Path $tmp "XreeAI.exe"

Write-Step "downloading $($release.tag_name) ($([math]::Round($asset.size / 1MB, 1)) MB)..."
try {
    Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $exe -Headers @{ "User-Agent" = $ua } -UseBasicParsing
} catch {
    throw "download failed: $($_.Exception.Message)"
}

$expected = $asset.digest
if (-not $expected) { throw "release $($release.tag_name) publishes no SHA256 digest" }
$expected = ($expected -replace "^sha256:", "").ToLowerInvariant()
$actual = (Get-FileHash -Path $exe -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actual -ne $expected) {
    Remove-Item -Path $tmp -Recurse -Force -ErrorAction SilentlyContinue
    throw "SHA256 mismatch: expected $expected, got $actual"
}

$running = Get-Process -Name "XreeAI" -ErrorAction SilentlyContinue
if ($running) {
    Write-Step "closing running XreeAI..."
    $running | Stop-Process -Force
    Start-Sleep -Milliseconds 500
}

Write-Step "installing to $InstallDir ..."
New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
$target = Join-Path $InstallDir "XreeAI.exe"
Move-Item -Path $exe -Destination $target -Force
Remove-Item -Path $tmp -Recurse -Force -ErrorAction SilentlyContinue
try { Unblock-File -Path $target -ErrorAction SilentlyContinue } catch {}

if (-not $NoShortcuts) {
    try {
        $shell = New-Object -ComObject WScript.Shell
        $desktop = [Environment]::GetFolderPath("Desktop")
        $startMenu = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
        foreach ($dir in @($desktop, $startMenu)) {
            $lnkPath = Join-Path $dir "XreeAI.lnk"
            $lnk = $shell.CreateShortcut($lnkPath)
            $lnk.TargetPath = $target
            $lnk.WorkingDirectory = $InstallDir
            $lnk.IconLocation = "$target,0"
            $lnk.Description = "XreeAI - multi-provider AI router"
            $lnk.Save()
        }
        Write-Step "shortcuts added (Desktop, Start Menu)"
    } catch {
        Write-Host "  shortcut creation skipped: $($_.Exception.Message)" -ForegroundColor DarkYellow
    }
}

Write-Host "  installed $($release.tag_name)" -ForegroundColor Green
Write-Host "  $target" -ForegroundColor DarkGray

if (-not $NoLaunch) {
    Write-Step "launching..."
    Start-Process -FilePath $target -WorkingDirectory $InstallDir
}
Write-Host ""
