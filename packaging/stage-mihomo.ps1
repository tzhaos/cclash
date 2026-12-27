# Stages the official Windows x64 Mihomo (Clash Meta) kernel AND offline GeoIP / GeoSite databases
# into assets/core/ so cclash starts 100% offline out-of-the-box with zero network dependency.

param(
    [switch]$Force,
    [string]$Proxy = ""
)

$ErrorActionPreference = "Stop"
$Workspace = Resolve-Path (Join-Path $PSScriptRoot "..")
$CoreDir = Join-Path $Workspace "assets\core"
$CoreExe = Join-Path $CoreDir "mihomo.exe"

New-Item -ItemType Directory -Force -Path $CoreDir | Out-Null

$Headers = @{
    "User-Agent" = "cclash-Build-Stager"
    "Accept"     = "application/vnd.github+json"
}

function Invoke-WebWithProxyFallback {
    param(
        [string]$Uri,
        [string]$OutFile = "",
        [switch]$Json,
        [int]$TimeoutSec = 45
    )
    $proxies = @()
    if (-not [string]::IsNullOrWhiteSpace($Proxy)) {
        $proxies += $Proxy
    } else {
        $proxies += ""
        if (-not [string]::IsNullOrWhiteSpace($env:HTTPS_PROXY)) { $proxies += $env:HTTPS_PROXY }
        if (-not [string]::IsNullOrWhiteSpace($env:HTTP_PROXY)) { $proxies += $env:HTTP_PROXY }
        $proxies += "http://127.0.0.1:7890"
        $proxies += "http://127.0.0.1:7897"
    }
    $proxies = $proxies | Select-Object -Unique

    $lastErr = $null
    foreach ($p in $proxies) {
        try {
            $params = @{
                Uri        = $Uri
                Headers    = $Headers
                TimeoutSec = $TimeoutSec
            }
            if (-not [string]::IsNullOrWhiteSpace($p)) {
                $params["Proxy"] = $p
            }
            if ($Json) {
                return Invoke-RestMethod @params
            } else {
                $params["OutFile"] = $OutFile
                Invoke-WebRequest @params
                return $true
            }
        } catch {
            $lastErr = $_
            if ($OutFile -and (Test-Path $OutFile)) {
                Remove-Item -Force $OutFile -ErrorAction SilentlyContinue
            }
        }
    }
    throw "Failed to fetch $Uri : $lastErr"
}

# 1. Stage official Mihomo kernel
$NeedCore = $Force -or (-not (Test-Path $CoreExe))
if (-not $NeedCore) {
    $verOut = & $CoreExe -v 2>&1 | Out-String
    if ($LASTEXITCODE -eq 0 -and $verOut -match "(?i)mihomo|clash") {
        Write-Host ">>> Bundled Mihomo kernel already staged: $($verOut.Trim().Split("`n")[0])"
    } else {
        $NeedCore = $true
    }
}

if ($NeedCore) {
    Write-Host ">>> Fetching latest official MetaCubeX/mihomo release metadata..."
    $Release = Invoke-WebWithProxyFallback -Uri "https://api.github.com/repos/MetaCubeX/mihomo/releases/latest" -Json -TimeoutSec 30
    $Asset = $Release.assets | Where-Object {
        $_.name -match "^mihomo-windows-amd64-compatible-v.*\.zip$" -and $_.name -notmatch "go120|go122|alpha"
    } | Select-Object -First 1
    if ($null -eq $Asset) {
        $Asset = $Release.assets | Where-Object {
            $_.name -match "^mihomo-windows-amd64-v[0-9].*\.zip$" -and $_.name -notmatch "go120|go122|alpha"
        } | Select-Object -First 1
    }
    if ($null -eq $Asset) {
        throw "Could not find Windows amd64 ZIP asset in MetaCubeX/mihomo release $($Release.tag_name)"
    }

    $TmpDir = Join-Path ([System.IO.Path]::GetTempPath()) "cclash-mihomo-stage-$PID"
    New-Item -ItemType Directory -Force -Path $TmpDir | Out-Null
    try {
        $ZipFile = Join-Path $TmpDir $Asset.name
        Write-Host ">>> Downloading $($Asset.name) ($($Release.tag_name))..."
        Invoke-WebWithProxyFallback -Uri $Asset.browser_download_url -OutFile $ZipFile -TimeoutSec 120 | Out-Null
        $ExtractDir = Join-Path $TmpDir "extracted"
        Expand-Archive -Path $ZipFile -DestinationPath $ExtractDir -Force
        $FoundExe = Get-ChildItem -Path $ExtractDir -Recurse -Filter "*.exe" | Select-Object -First 1
        if ($null -eq $FoundExe) { throw "Extracted archive contained no .exe" }
        $TmpDest = "$CoreExe.tmp"
        Copy-Item -Path $FoundExe.FullName -Destination $TmpDest -Force
        Move-Item -Path $TmpDest -Destination $CoreExe -Force
    } finally {
        if (Test-Path $TmpDir) { Remove-Item -Recurse -Force $TmpDir -ErrorAction SilentlyContinue }
    }

    $verOut = & $CoreExe -v 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { throw "Staged mihomo.exe -v failed with exit code $LASTEXITCODE" }
    Write-Host ">>> Verified staged Mihomo kernel: $($verOut.Trim().Split("`n")[0])"
}

# 2. Stage offline GeoIP & GeoSite databases
$GeoMap = @(
    @{ LocalName = "geoip.metadb"; RemoteAsset = "geoip.metadb"; CdnName = "geoip.metadb" },
    @{ LocalName = "geosite.dat";  RemoteAsset = "geosite.dat";  CdnName = "geosite.dat" },
    @{ LocalName = "country.mmdb"; RemoteAsset = "country-lite.mmdb"; CdnName = "country-lite.mmdb" },
    @{ LocalName = "geoip.dat";    RemoteAsset = "geoip-lite.dat";    CdnName = "geoip-lite.dat" }
)

$MissingGeo = @()
foreach ($g in $GeoMap) {
    $dest = Join-Path $CoreDir $g.LocalName
    if ($Force -or (-not (Test-Path $dest)) -or ((Get-Item $dest).Length -lt 1024)) {
        $MissingGeo += $g
    }
}

if ($MissingGeo.Count -gt 0) {
    Write-Host ">>> Staging offline GeoIP/GeoSite databases into $CoreDir..."
    $GeoRel = $null
    try {
        $GeoRel = Invoke-WebWithProxyFallback -Uri "https://api.github.com/repos/MetaCubeX/meta-rules-dat/releases/latest" -Json -TimeoutSec 25
    } catch {
        Write-Host ">>> GitHub API unreachable; falling back to jsDelivr CDN..."
    }

    foreach ($g in $MissingGeo) {
        $dest = Join-Path $CoreDir $g.LocalName
        $tmpDest = "$dest.tmp"
        $urls = @()
        if ($null -ne $GeoRel) {
            $matched = $GeoRel.assets | Where-Object { $_.name -eq $g.RemoteAsset } | Select-Object -First 1
            if ($null -ne $matched) { $urls += $matched.browser_download_url }
        }
        $urls += "https://cdn.jsdelivr.net/gh/MetaCubeX/meta-rules-dat@release/$($g.CdnName)"
        $urls += "https://fastly.jsdelivr.net/gh/MetaCubeX/meta-rules-dat@release/$($g.CdnName)"

        $downloaded = $false
        foreach ($u in $urls) {
            try {
                Write-Host ">>> Downloading $($g.LocalName) from $u ..."
                Invoke-WebWithProxyFallback -Uri $u -OutFile $tmpDest -TimeoutSec 60 | Out-Null
                if ((Test-Path $tmpDest) -and ((Get-Item $tmpDest).Length -gt 1024)) {
                    Move-Item -Path $tmpDest -Destination $dest -Force
                    $downloaded = $true
                    break
                }
            } catch {
                if (Test-Path $tmpDest) { Remove-Item -Force $tmpDest -ErrorAction SilentlyContinue }
            }
        }
        if (-not $downloaded) {
            throw "Failed to stage geodata file $($g.LocalName)"
        }
    }
} else {
    Write-Host ">>> Offline GeoIP/GeoSite databases already staged."
}
