[CmdletBinding()]
param(
    [ValidateSet("x64", "arm64")]
    [string]$Arch = "x64",
    [switch]$Force
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$ModuleDir = Join-Path $Root "core/mihomo"
$CoreExe = Join-Path $Root "assets/core/mihomo.exe"
$GoArch = if ($Arch -eq "arm64") { "arm64" } else { "amd64" }
$Version = "v1.19.36"
$VersionPattern = "^Mihomo Meta $([regex]::Escape($Version)) windows/$GoArch\s"

function Get-MihomoVersion {
    try {
        $OutputText = & $CoreExe -v 2>&1
        if ($LASTEXITCODE -eq 0 -and $OutputText -match $VersionPattern) {
            return $OutputText
        }
    } catch {
        Write-Verbose $_.Exception.Message
    }
}

if (-not $Force -and (Test-Path -LiteralPath $CoreExe -PathType Leaf)) {
    $BuiltAt = (Get-Item -LiteralPath $CoreExe).LastWriteTimeUtc
    $Scan = [System.IO.EnumerationOptions]::new()
    $Scan.RecurseSubdirectories = $true
    $Scan.AttributesToSkip = [System.IO.FileAttributes]::ReparsePoint
    $Newer = [System.IO.DirectoryInfo]::new($ModuleDir).EnumerateFiles("*", $Scan) |
        Where-Object { $_.LastWriteTimeUtc -gt $BuiltAt } | Select-Object -First 1
    if (-not $Newer) {
        $Existing = Get-MihomoVersion
        if ($Existing) {
            Write-Output $Existing
            return
        }
    }
}

New-Item -ItemType Directory -Force -Path (Split-Path -Parent $CoreExe) | Out-Null
$PreviousEnv = @($env:GOWORK, $env:GOOS, $env:GOARCH, $env:CGO_ENABLED)
Push-Location -LiteralPath $ModuleDir
try {
    $env:GOWORK = "off"
    $env:GOOS = "windows"
    $env:GOARCH = $GoArch
    $env:CGO_ENABLED = "0"
    go build -tags with_gvisor -trimpath -ldflags="-s -w -X github.com/metacubex/mihomo/constant.Version=$Version" -o "$CoreExe" ./cmd/mihomo
    if ($LASTEXITCODE -ne 0) {
        throw "go build failed with exit code $LASTEXITCODE"
    }
} finally {
    Pop-Location
    $env:GOWORK, $env:GOOS, $env:GOARCH, $env:CGO_ENABLED = $PreviousEnv
}

$Built = Get-MihomoVersion
if (-not $Built) {
    throw "Could not verify $CoreExe -v (expected Mihomo Meta $Version windows/$GoArch)."
}
Write-Output $Built
