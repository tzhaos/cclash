# Builds and packages cclash for Windows (with built-in Mihomo kernel and offline geodata):
#   dist/release/cclash-setup-windows-x64.exe      (Self-extracting Direct-EXE Setup with CCSETUP2 overlay)
#   dist/release/cclash-windows-x64-portable.zip   (cclash.exe + cclash-cli.exe + resources/core/* + portable.txt)
#   dist/release/cclash-windows-x64.msi            (Enterprise MSI via WiX v4/v5)
#   dist/release/SHA256SUMS.txt                    (SHA-256 manifest for all release artifacts)

param(
    [ValidateSet("x64", "arm64")]
    [string]$Arch = "x64",
    [string]$Version = "",
    [switch]$SkipBuild,
    [switch]$RequireMsi,
    [switch]$Checksums,
    [switch]$SkipChecksums
)

$ErrorActionPreference = "Stop"
$Workspace = Resolve-Path (Join-Path $PSScriptRoot "..")

# Stage Mihomo and offline GeoIP/GeoSite databases in assets/core/
& (Join-Path $PSScriptRoot "build-mihomo.ps1") -Arch $Arch
& (Join-Path $PSScriptRoot "stage-geodata.ps1")
$CoreDir = Join-Path $Workspace "assets\core"
$CoreAssets = @("mihomo.exe", "geoip.metadb", "geosite.dat", "country.mmdb", "geoip.dat")
foreach ($ca in $CoreAssets) {
    $p = Join-Path $CoreDir $ca
    if (-not (Test-Path $p)) { throw "Missing bundled core asset: $p" }
}

if ([string]::IsNullOrWhiteSpace($Version)) {
    $xmakeLua = Get-Content (Join-Path $Workspace "xmake.lua") -Raw
    if ($xmakeLua -match 'set_version\(\s*"([^"]+)"\s*\)') {
        $Version = $Matches[1]
    } else {
        throw "Could not resolve version from xmake.lua"
    }
}
$Version = $Version.TrimStart("v")
$WixArch = if ($Arch -eq "arm64") { "arm64" } else { "x64" }
$MsiVersion = ($Version -split '-')[0]

if (-not $SkipBuild) {
    Write-Host ">>> Building cclash v$Version (Release, XMAKE_CONFIGDIR=$($env:XMAKE_CONFIGDIR)) via xmake..."
    Push-Location $Workspace
    try {
        xmake f -p windows -a $Arch -m release -y
        if ($LASTEXITCODE -ne 0) { throw "xmake configure failed" }
        foreach ($t in @("cclash", "cclash-cli", "cclash-setup")) {
            xmake build $t
            if ($LASTEXITCODE -ne 0) { throw "xmake build $t failed" }
        }
    } finally {
        Pop-Location
    }
}

$CandidateDirs = @(
    (Join-Path $Workspace "build\win64\windows\$Arch\release"),
    (Join-Path $Workspace "build\windows\$Arch\release")
)
$BuildOut = $null
$LatestTime = [DateTime]::MinValue
foreach ($cand in $CandidateDirs) {
    $g = Join-Path $cand "cclash.exe"
    $c = Join-Path $cand "cclash-cli.exe"
    $s = Join-Path $cand "cclash-setup.exe"
    if ((Test-Path $g) -and (Test-Path $c) -and (Test-Path $s)) {
        $t = (Get-Item $g).LastWriteTimeUtc
        if ($t -gt $LatestTime) {
            $LatestTime = $t
            $BuildOut = $cand
        }
    }
}
if (-not $BuildOut) {
    throw "Missing Release binaries under $($CandidateDirs -join ' or ')"
}

$GuiExe = Join-Path $BuildOut "cclash.exe"
$CliExe = Join-Path $BuildOut "cclash-cli.exe"
$SetupStubExe = Join-Path $BuildOut "cclash-setup.exe"
Write-Host ">>> Using Release binaries from: $BuildOut"

# Stage offline geodata alongside build output (resources/core) so running directly works immediately
$BuildCoreDir = Join-Path $BuildOut "resources\core"
New-Item -ItemType Directory -Force -Path $BuildCoreDir | Out-Null
foreach ($ca in $CoreAssets) {
    Copy-Item (Join-Path $CoreDir $ca) (Join-Path $BuildCoreDir $ca) -Force
}

$DistDir = Join-Path $Workspace "dist\release"
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
$Utf8NoBom = [System.Text.UTF8Encoding]::new($false)

# 1. Portable ZIP (cclash.exe + cclash-cli.exe + resources/core/* + portable.txt)
$StageDir = Join-Path $Workspace "build\package-stage\cclash-windows-$Arch"
if (Test-Path $StageDir) { Remove-Item -Recurse -Force $StageDir }
New-Item -ItemType Directory -Force -Path (Join-Path $StageDir "resources\core") | Out-Null
Copy-Item $GuiExe (Join-Path $StageDir "cclash.exe")
Copy-Item $CliExe (Join-Path $StageDir "cclash-cli.exe")
foreach ($ca in $CoreAssets) {
    Copy-Item (Join-Path $CoreDir $ca) (Join-Path $StageDir "resources\core\$ca")
}

[System.IO.File]::WriteAllText(
    (Join-Path $StageDir "portable.txt"),
    "cclash portable mode marker.`n",
    $Utf8NoBom
)

$ZipPath = Join-Path $DistDir "cclash-windows-$Arch-portable.zip"
if (Test-Path $ZipPath) { Remove-Item -Force $ZipPath }
Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $ZipPath -CompressionLevel Optimal
Write-Host ">>> Portable ZIP (with built-in Mihomo kernel + offline Geodata): $ZipPath"

# 2. Self-Contained Direct-EXE Setup (embeds the complete compressed ZIP bundle into CCSETUP2 Overlay)
$SetupExePath = Join-Path $DistDir "cclash-setup-windows-$Arch.exe"
if (Test-Path $SetupExePath) { Remove-Item -Force $SetupExePath }
$packProc = Start-Process -FilePath $SetupStubExe `
    -ArgumentList @("--pack-setup", $SetupStubExe, $ZipPath, $SetupExePath) `
    -Wait -PassThru -NoNewWindow
if ($packProc.ExitCode -ne 0 -or -not (Test-Path $SetupExePath)) {
    throw "cclash-setup --pack-setup failed (exit code $($packProc.ExitCode))"
}
Write-Host ">>> Direct-EXE Setup (with built-in Mihomo kernel + offline Geodata): $SetupExePath"

# 3. Enterprise Windows Installer MSI via WiX v4/v5
$BuiltArtifacts = @($SetupExePath, $ZipPath)
$MsiPath = Join-Path $DistDir "cclash-windows-$Arch.msi"
$WixPdbPath = Join-Path $DistDir "cclash-windows-$Arch.wixpdb"
if (Test-Path $MsiPath) { Remove-Item -Force $MsiPath }
if (Test-Path $WixPdbPath) { Remove-Item -Force $WixPdbPath }

$WixExePath = $null
$WixCmd = Get-Command wix -ErrorAction SilentlyContinue
if ($null -ne $WixCmd) {
    $WixExePath = $WixCmd.Source
} else {
    $DotnetToolsWix = Join-Path $env:USERPROFILE ".dotnet\tools\wix.exe"
    if (Test-Path $DotnetToolsWix) {
        $WixExePath = $DotnetToolsWix
    }
}

if ($null -ne $WixExePath) {
    $AppIcon = Join-Path $Workspace "assets\app-icon\cclash.ico"
    $WxsPath = Join-Path $PSScriptRoot "cclash.wxs"
    & $WixExePath build $WxsPath `
        -arch $WixArch `
        -d "ProductVersion=$MsiVersion" `
        -d "GuiExe=$GuiExe" `
        -d "CliExe=$CliExe" `
        -d "CoreDir=$CoreDir" `
        -d "AppIcon=$AppIcon" `
        -o $MsiPath
    if ($LASTEXITCODE -ne 0) { throw "wix build failed" }
    if (Test-Path $WixPdbPath) { Remove-Item -Force $WixPdbPath }
    Write-Host ">>> Enterprise Windows MSI (with built-in Mihomo kernel + offline Geodata): $MsiPath"
    $BuiltArtifacts += $MsiPath
} elseif ($RequireMsi) {
    throw "WiX v4/v5 CLI ('wix') not found and -RequireMsi was specified."
} else {
    Write-Host ">>> Skipping optional enterprise MSI ('wix' CLI not found); Direct-EXE Setup & Portable ZIP are complete."
}

# 4. SHA256SUMS.txt (generated by default unless -SkipChecksums is passed)
$GenerateChecksums = (-not $SkipChecksums) -or $Checksums
if ($GenerateChecksums) {
    $sumLines = @()
    foreach ($f in $BuiltArtifacts) {
        $hash = (Get-FileHash -Path $f -Algorithm SHA256).Hash.ToLowerInvariant()
        $sumLines += "$hash  $(Split-Path -Leaf $f)"
    }
    $SumPath = Join-Path $DistDir "SHA256SUMS.txt"
    [System.IO.File]::WriteAllLines($SumPath, $sumLines, $Utf8NoBom)
    Write-Host ">>> Checksums: $SumPath"
}
