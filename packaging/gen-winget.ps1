#Requires -Version 5.1
<#
  Fills the winget manifests with the version and SHA256 of a built exe.

    .\packaging\gen-winget.ps1 -Exe .\build\XreeAI.exe
    .\packaging\gen-winget.ps1 -Exe .\build\XreeAI.exe -Version 1.3.0 -Validate

  Version defaults to the project() line in CMakeLists.txt. The installer URL is
  rewritten to the matching GitHub release so the manifests can be submitted to
  microsoft/winget-pkgs as-is.
#>
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$Version,
    [switch]$Validate
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dir = Join-Path $PSScriptRoot "winget"

if (-not (Test-Path $Exe)) { throw "exe not found: $Exe" }
if (-not $Version) {
    $cm = Get-Content (Join-Path $root "CMakeLists.txt") -Raw
    if ($cm -match 'project\(XreeAI\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
        $Version = $Matches[1]
    } else {
        throw "could not read version from CMakeLists.txt; pass -Version"
    }
}

$hash = (Get-FileHash -Path $Exe -Algorithm SHA256).Hash
$url = "https://github.com/rfhwef/XreeAI/releases/download/v$Version/XreeAI.exe"

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$files = Get-ChildItem -Path $dir -Filter "rfhwef.XreeAI*.yaml"
foreach ($f in $files) {
    $text = [IO.File]::ReadAllText($f.FullName)
    $text = $text.TrimStart([char]0xFEFF)
    $text = $text -replace '(?m)^PackageVersion:.*$', "PackageVersion: $Version"
    if ($f.Name -like "*.installer.yaml") {
        $text = $text -replace '(?m)^    InstallerUrl:.*$', "    InstallerUrl: $url"
        $text = $text -replace '(?m)^    InstallerSha256:.*$', "    InstallerSha256: $hash"
    }
    [IO.File]::WriteAllText($f.FullName, $text, $utf8NoBom)
}

Write-Host "  version  $Version"
Write-Host "  sha256   $hash"
Write-Host "  url      $url"
Write-Host "  wrote    $($files.Count) manifest(s) in $dir"

if ($Validate) {
    if (Get-Command winget -ErrorAction SilentlyContinue) {
        winget validate --manifest $dir
    } else {
        Write-Host "  winget not installed; skipped validation" -ForegroundColor DarkYellow
    }
}
