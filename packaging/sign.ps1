#Requires -Version 5.1
<#
  Code-signs XreeAI.exe with signtool.

  Needs an Authenticode code-signing certificate in the current user's store.
  Check what you have:
    Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Format-Table Subject, Thumbprint

    .\packaging\sign.ps1 -Thumbprint <THUMBPRINT>
    .\packaging\sign.ps1 -Thumbprint <THUMBPRINT> -Exe .\build\XreeAI.exe -Verify

  Or sign from a .pfx:
    .\packaging\sign.ps1 -Pfx .\cert.pfx -PfxPassword <password>

  FILL: a code-signing certificate. Without one, signtool has nothing to sign with.
#>
param(
    [string]$Exe = (Join-Path (Split-Path -Parent $PSScriptRoot) "build\XreeAI.exe"),
    [string]$Thumbprint,
    [string]$Pfx,
    [string]$PfxPassword,
    [string]$TimestampUrl = "http://timestamp.digicert.com",
    [switch]$Verify
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $Exe)) { throw "exe not found: $Exe" }
if (-not $Thumbprint -and -not $Pfx) {
    throw "no certificate given — pass -Thumbprint <thumbprint> or -Pfx <path> (FILL: certificate required)"
}

function Find-SignTool {
    $onPath = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    $roots = @(
        "${env:ProgramFiles(x86)}\Windows Kits\10\bin",
        "$env:ProgramFiles\Windows Kits\10\bin"
    )
    foreach ($r in $roots) {
        if (-not (Test-Path $r)) { continue }
        $hit = Get-ChildItem -Path $r -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\x64\\' } |
            Sort-Object FullName -Descending |
            Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    return $null
}

$signtool = Find-SignTool
if (-not $signtool) { throw "signtool.exe not found — install the Windows SDK signing tools" }

$args = @("sign", "/fd", "SHA256", "/tr", $TimestampUrl, "/td", "SHA256")
if ($Pfx) {
    $args += @("/f", $Pfx)
    if ($PfxPassword) { $args += @("/p", $PfxPassword) }
} else {
    $args += @("/sha1", $Thumbprint)
}
$args += $Exe

Write-Host "  signing $Exe"
& $signtool @args
if ($LASTEXITCODE -ne 0) { throw "signtool exited $LASTEXITCODE" }

$sig = Get-AuthenticodeSignature -FilePath $Exe
Write-Host "  status   $($sig.Status)"
Write-Host "  signer   $($sig.SignerCertificate.Subject)"

if ($Verify) {
    & $signtool verify /pa /v $Exe
}
