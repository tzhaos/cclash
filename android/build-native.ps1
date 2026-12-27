param(
    [string]$Mode = "release",
    [string]$NdkDir = "F:\Android\Sdk\ndk\30.0.16248370",
    [string]$Abis = "arm64-v8a,x86_64",
    [string]$LogFile = ""
)

$ErrorActionPreference = "Stop"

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

function Stage-And-Verify-So(
    [string]$abi,
    [string]$targetName,
    [string]$soName,
    [string]$builtSo,
    [string]$dstDir,
    [int]$expectedJniCount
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
    & $stripExe --strip-all $dstSo
    if ($LASTEXITCODE -ne 0) {
        throw "llvm-strip --strip-all failed for $abi $soName (exit $LASTEXITCODE)"
    }

    $soSize = (Get-Item $dstSo).Length
    Write-Log "Staged $abi $soName ($preStripSize -> $soSize bytes after --strip-all; c++_static)"

    if (Test-Path $nmExe) {
        $dynSyms = & $nmExe -D --defined-only $dstSo
        $jniExports = $dynSyms | Select-String "(JNI_OnLoad|Java_dev_cclash_)"
        if ($jniExports.Count -ne $expectedJniCount) {
            throw "Unexpected JNI dynamic exports count in $abi $soName after --strip-all (expected $expectedJniCount, found $($jniExports.Count))"
        }
        Write-Log "  JNI Exports [$abi][$soName]: $($jniExports.Count) symbols intact"
    }

    if (Test-Path $readelf) {
        $needed = & $readelf -d $dstSo | Select-String "NEEDED"
        if ($needed -match "libc\+\+_shared\.so") {
            throw "Unexpected DT_NEEDED libc++_shared.so found in $abi $soName"
        }
    }

    if (Test-Path $objdump) {
        $ph = & $objdump -p $dstSo | Select-String "LOAD"
        $all16k = $true
        foreach ($line in $ph) {
            $txt = $line.Line.Trim()
            Write-Log "  ELF [$abi][$soName]: $txt"
            if ($txt -notmatch "align 2\*\*(1[4-9]|[2-9][0-9])") {
                $all16k = $false
            }
        }
        if (-not $all16k) {
            throw "16KB ELF LOAD alignment check FAILED for $abi $soName"
        }
        Write-Log "  16KB ELF Alignment [$abi][$soName]: PASS"
    }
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
        $cfgArgs = @("f", "-c", "-p", "android", "-a", $abi, "-m", $Mode, "-o", $abiBuildDir, "--ccache=n", "--ndk=$NdkDir", "--ndk_sdkver=29", "--runtimes=c++_static", "--ndk_cxxstl=c++_static", "-y")
        if ($LogFile) {
            & $xmakeExe @cfgArgs *>> $LogFile
        } else {
            & $xmakeExe @cfgArgs
        }
        if ($LASTEXITCODE -ne 0) { throw "xmake config failed for $abi (exit $LASTEXITCODE)" }

        foreach ($tgt in @("cclash_android", "cproxy_vpn")) {
            Write-Log "--- xmake build $tgt ($abi) ---"
            $buildArgs = @("build", $tgt)
            if ($LogFile) {
                & $xmakeExe @buildArgs *>> $LogFile
            } else {
                & $xmakeExe @buildArgs
            }
            if ($LASTEXITCODE -ne 0) { throw "xmake build $tgt failed for $abi (exit $LASTEXITCODE)" }
        }

        $dstDir = Join-Path $jniLibsRoot $abi
        New-Item -ItemType Directory -Force -Path $dstDir | Out-Null

        # Proactively remove any stale legacy .so files.
        foreach ($staleName in @("libc++_shared.so", "libmihomo.so", "libcckernel_vpn.so")) {
            $stalePath = Join-Path $dstDir $staleName
            if (Test-Path $stalePath) {
                Remove-Item -Force -LiteralPath $stalePath
                Write-Log "Removed stale $abi $staleName"
            }
        }

        $outBase = Join-Path $cclashRoot "build\android-$abi\android\$abi\$Mode"
        Stage-And-Verify-So $abi "cclash_android" "libcclash_android.so" (Join-Path $outBase "libcclash_android.so") $dstDir 27
        Stage-And-Verify-So $abi "cproxy_vpn" "libcproxy_vpn.so" (Join-Path $outBase "libcproxy_vpn.so") $dstDir 8
    }
} finally {
    $env:XMAKE_CONFIGDIR = $previousConfigDir
    Pop-Location
}
