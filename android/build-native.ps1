param(
    [string]$Mode = "release",
    [string]$NdkDir = "F:\Android\Sdk\ndk\30.0.16248370",
    [string]$Abis = "arm64-v8a,x86_64",
    [string]$LogFile = ""
)

$ErrorActionPreference = "Stop"

if ($LogFile) {
    $LogFile = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($LogFile)
}

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$cclashRoot = Split-Path -Parent $scriptDir
$jniLibsRoot = Join-Path $scriptDir "app\src\main\jniLibs"
$xmakeExe = "C:\Users\Tian\xmake\xmake.exe"
if (-not (Test-Path $xmakeExe)) {
    $xmakeExe = (Get-Command xmake -ErrorAction Stop).Source
}

$ndkBin = Join-Path $NdkDir "toolchains\llvm\prebuilt\windows-x86_64\bin"
$objdump = Join-Path $ndkBin "llvm-objdump.exe"
$stripExe = Join-Path $ndkBin "llvm-strip.exe"
$readelf = Join-Path $ndkBin "llvm-readelf.exe"
$nmExe = Join-Path $ndkBin "llvm-nm.exe"

$abiToTriple = @{
    "arm64-v8a" = "aarch64-linux-android"
    "x86_64"    = "x86_64-linux-android"
}

function Write-Log([string]$msg) {
    Write-Output $msg
    if ($LogFile) {
        Add-Content -Path $LogFile -Value $msg -Encoding UTF8
    }
}

function Build-Mihomo-Android-So([string]$abi, [string]$mihomoOutSo) {
    $goArch = switch ($abi) {
        "arm64-v8a" { "arm64" }
        "x86_64"    { "amd64" }
        default     { throw "Unsupported ABI: $abi" }
    }
    $ccPath = Join-Path $ndkBin "$($abiToTriple[$abi])29-clang.cmd"
    if (-not (Test-Path -LiteralPath $ccPath)) { throw "NDK compiler not found: $ccPath" }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $mihomoOutSo) | Out-Null
    $goArgs = @(
        "build", "-buildmode=c-shared", "-tags", "with_gvisor,cmfa", "-trimpath",
        "-ldflags=-s -w -X github.com/metacubex/mihomo/constant.Version=v1.19.36",
        "-o", $mihomoOutSo, "./android"
    )
    Write-Log "--- go build mihomo_vpn ($abi) ---"
    $savedEnv = @{}
    foreach ($name in @("GOWORK", "GOOS", "GOARCH", "CGO_ENABLED", "CC", "CGO_LDFLAGS", "GOEXPERIMENT")) {
        $savedEnv[$name] = [Environment]::GetEnvironmentVariable($name)
    }
    Push-Location (Join-Path $cclashRoot "core\mihomo")
    try {
        $env:GOWORK = "off"
        $env:GOOS = "android"
        $env:GOARCH = $goArch
        $env:CGO_ENABLED = "1"
        $env:CC = $ccPath
        $env:CGO_LDFLAGS = "-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384"
        $env:GOEXPERIMENT = "nogreenteagc"
        if ($LogFile) {
            & go @goArgs *>> $LogFile
        } else {
            & go @goArgs
        }
        if ($LASTEXITCODE -ne 0) { throw "go build mihomo_vpn failed for $abi (exit $LASTEXITCODE)" }
    } finally {
        Pop-Location
        foreach ($name in $savedEnv.Keys) {
            if ($null -eq $savedEnv[$name]) {
                Remove-Item -LiteralPath "Env:$name" -ErrorAction SilentlyContinue
            } else {
                [Environment]::SetEnvironmentVariable($name, $savedEnv[$name])
            }
        }
    }
}

function Stage-And-Verify-So(
    [string]$abi,
    [string]$targetName,
    [string]$soName,
    [string]$builtSo,
    [string]$dstDir,
    [int]$expectedJniCount,
    [string]$stripArgs = "--strip-all"
) {
    if (-not (Test-Path $builtSo)) {
        throw "Expected output not found for ${targetName}: $builtSo"
    }
    $dstSo = Join-Path $dstDir $soName
    Copy-Item -Force -Path $builtSo -Destination $dstSo

    $preStripSize = (Get-Item $dstSo).Length
    if (-not (Test-Path $stripExe)) {
        throw "NDK llvm-strip.exe not found: $stripExe"
    }
    & $stripExe $stripArgs $dstSo
    if ($LASTEXITCODE -ne 0) {
        throw "llvm-strip $stripArgs failed for $abi $soName (exit $LASTEXITCODE)"
    }

    $soSize = (Get-Item $dstSo).Length
    Write-Log "Staged $abi $soName ($preStripSize -> $soSize bytes after $stripArgs)"

    $dynSyms = & $nmExe -D --defined-only $dstSo
    if ($LASTEXITCODE -ne 0) { throw "llvm-nm failed for $abi $soName (exit $LASTEXITCODE)" }
    $jniExports = @($dynSyms | Select-String "(JNI_OnLoad|Java_dev_cclash_)")
    if ($jniExports.Count -ne $expectedJniCount) {
        throw "Unexpected JNI dynamic exports count in $abi $soName after $stripArgs (expected $expectedJniCount, found $($jniExports.Count))"
    }
    Write-Log "  JNI Exports [$abi][$soName]: $($jniExports.Count) symbols intact"

    $needed = & $readelf -d $dstSo | Select-String "NEEDED"
    if ($LASTEXITCODE -ne 0) { throw "llvm-readelf failed for $abi $soName (exit $LASTEXITCODE)" }
    if ($needed -match "libc\+\+_shared\.so") {
        throw "Unexpected DT_NEEDED libc++_shared.so found in $abi $soName"
    }

    $ph = & $objdump -p $dstSo | Select-String "LOAD"
    if ($LASTEXITCODE -ne 0 -or -not $ph) { throw "Cannot read ELF LOAD segments for $abi $soName" }
    foreach ($line in $ph) {
        $txt = $line.Line.Trim()
        Write-Log "  ELF [$abi][$soName]: $txt"
        if ($txt -notmatch "align 2\*\*(1[4-9]|[2-9][0-9])") {
            throw "16KB ELF LOAD alignment check FAILED for $abi $soName"
        }
    }
    Write-Log "  16KB ELF Alignment [$abi][$soName]: PASS"
}

$abiList = $Abis.Split(",") | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne "" }

$previousConfigDir = $env:XMAKE_CONFIGDIR
Push-Location $cclashRoot
try {
    foreach ($abi in $abiList) {
        $triple = $abiToTriple[$abi]
        if (-not $triple) { throw "Unsupported ABI: $abi" }

        # Keep Clang module caches separate across Android targets.
        $env:XMAKE_CONFIGDIR = Join-Path $cclashRoot ".xmake-android-$abi"
        Write-Log "=== Building Android native libraries ($abi, mode=$Mode) ==="
        $abiBuildDir = "build/android-$abi"
        $cfgArgs = @("f", "-P", $cclashRoot, "-c", "-p", "android", "-a", $abi, "-m", $Mode, "-o", $abiBuildDir, "--ccache=n", "--ndk=$NdkDir", "--ndk_sdkver=29", "--runtimes=c++_static", "--ndk_cxxstl=c++_static", "-y")
        if ($LogFile) {
            & $xmakeExe @cfgArgs *>> $LogFile
        } else {
            & $xmakeExe @cfgArgs
        }
        if ($LASTEXITCODE -ne 0) { throw "xmake config failed for $abi (exit $LASTEXITCODE)" }

        foreach ($tgt in @("cclash_android")) {
            Write-Log "--- xmake build $tgt ($abi) ---"
            $buildArgs = @("build", "-P", $cclashRoot, $tgt)
            if ($LogFile) {
                & $xmakeExe @buildArgs *>> $LogFile
            } else {
                & $xmakeExe @buildArgs
            }
            if ($LASTEXITCODE -ne 0) { throw "xmake build $tgt failed for $abi (exit $LASTEXITCODE)" }
        }

        $mihomoOutSo = Join-Path $cclashRoot "build\android-mihomo\$abi\libmihomo_vpn.so"
        Build-Mihomo-Android-So $abi $mihomoOutSo

        $dstDir = Join-Path $jniLibsRoot $abi
        New-Item -ItemType Directory -Force -Path $dstDir | Out-Null

        # Proactively remove any stale legacy .so files.
        foreach ($staleName in @("libc++_shared.so", "libmihomo.so", "libcckernel_vpn.so", "libcproxy_vpn.so")) {
            $stalePath = Join-Path $dstDir $staleName
            if (Test-Path $stalePath) {
                Remove-Item -Force -LiteralPath $stalePath
                Write-Log "Removed stale $abi $staleName"
            }
        }

        $outBase = Join-Path $cclashRoot "build\android-$abi\android\$abi\$Mode"
        Stage-And-Verify-So $abi "cclash_android" "libcclash_android.so" (Join-Path $outBase "libcclash_android.so") $dstDir 25
        Stage-And-Verify-So $abi "mihomo_vpn" "libmihomo_vpn.so" $mihomoOutSo $dstDir 8 "--strip-unneeded"
    }
} finally {
    $env:XMAKE_CONFIGDIR = $previousConfigDir
    Pop-Location
}
