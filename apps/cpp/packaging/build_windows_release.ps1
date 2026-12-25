<#
.SYNOPSIS
    Build and package Not Powerful Translator (C++ / Qt 6.12) for Windows x64.
.DESCRIPTION
    1. Compiles MSVC x64 Release binary & C++ contract tests with CMake + Ninja.
    2. Runs offline C++ contract tests.
    3. Stages runtime dependencies via windeployqt into build\release-stage.
    4. Optionally Authenticode-signs the binary (and installer) if SignCertPfx or SignCertThumbprint is provided.
    5. Produces portable .zip, per-user Inno Setup .exe (when ISCC.exe is present), and SHA256SUMS.txt in dist\.
#>
[CmdletBinding()]
param(
    [string]$QtPrefix = $(if ($env:QT_PREFIX) { $env:QT_PREFIX } else { "D:\Qt\6.12.0\msvc2022_64" }),
    [string]$Version = "3.3.0",
    [string]$SignCertPfx = "",
    [string]$SignCertPassword = "",
    [string]$SignCertThumbprint = "",
    [string]$TimestampUrl = "http://timestamp.digicert.com",
    [string]$IsccPath = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..")).Path
$CppDir = Join-Path $RepoRoot "apps\cpp"
$BuildDir = Join-Path $RepoRoot "build\cpp-win-release"
$StageDir = Join-Path $RepoRoot "build\release-stage"
$DistDir = Join-Path $RepoRoot "dist"

if (-not (Test-Path (Join-Path $QtPrefix "lib\cmake\Qt6\Qt6Config.cmake"))) {
    throw "Qt 6.12 SDK not found at '$QtPrefix'. Pass -QtPrefix or set QT_PREFIX."
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Please install Visual Studio with C++ Desktop tools."
}
$vsInstall = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsInstall) {
    throw "Visual Studio with VC.Tools.x86.x64 not found."
}
$vcvars = Join-Path $vsInstall "VC\Auxiliary\Build\vcvars64.bat"
$cmakeExe = Join-Path $vsInstall "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninjaExe = Join-Path $vsInstall "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
if (-not (Test-Path $cmakeExe)) { $cmakeExe = (Get-Command cmake).Source }
if (-not (Test-Path $ninjaExe)) { $ninjaExe = (Get-Command ninja).Source }

function Invoke-SignFile([string]$FilePath) {
    if (-not $SignCertPfx -and -not $SignCertThumbprint) { return }
    $signtool = Get-Command signtool.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    if (-not $signtool) {
        $signtool = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
    }
    if (-not $signtool) { throw "signtool.exe not found in PATH or Windows SDK." }
    $signArgs = @("sign", "/fd", "SHA256", "/tr", $TimestampUrl, "/td", "SHA256")
    if ($SignCertPfx) {
        $signArgs += @("/f", $SignCertPfx)
        if ($SignCertPassword) { $signArgs += @("/p", $SignCertPassword) }
    } else {
        $signArgs += @("/sha1", $SignCertThumbprint)
    }
    $signArgs += $FilePath
    Write-Host "Signing $FilePath ..."
    & $signtool @signArgs
    if ($LASTEXITCODE -ne 0) { throw "signtool failed for $FilePath" }
}

Write-Host "== 1. Configure & Build MSVC x64 Release =="
$cmdLine = "call `"$vcvars`" >nul && `"$cmakeExe`" -S `"$CppDir`" -B `"$BuildDir`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$ninjaExe`" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=`"$QtPrefix`" && `"$cmakeExe`" --build `"$BuildDir`" --parallel"
cmd.exe /c $cmdLine
if ($LASTEXITCODE -ne 0) { throw "CMake/Ninja build failed." }

Write-Host "== 2. Run C++ offline contract tests =="
$env:PATH = "$(Join-Path $QtPrefix 'bin');$env:PATH"
$env:QT_QPA_PLATFORM = "offscreen"
& (Join-Path $BuildDir "npt_cpp_tests.exe")
if ($LASTEXITCODE -ne 0) { throw "npt_cpp_tests.exe failed." }
Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue

Write-Host "== 3. Stage portable directory via windeployqt =="
if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $StageDir | Out-Null
$exeDest = Join-Path $StageDir "not-powerful-translator.exe"
Copy-Item (Join-Path $BuildDir "not-powerful-translator.exe") $exeDest

& (Join-Path $QtPrefix "bin\windeployqt.exe") `
    --release `
    --compiler-runtime `
    --no-translations `
    --no-opengl-sw `
    --no-system-d3d-compiler `
    --dir $StageDir `
    $exeDest
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed." }

# Remove vc_redist installer exe if copied; keep lightweight app-local CRT DLLs if present
$redistExe = Get-ChildItem $StageDir -Filter "vc_redist*.exe" -ErrorAction SilentlyContinue
if ($redistExe) { Remove-Item $redistExe.FullName -Force }

# Bundle MSVC x64 runtime DLLs locally so portable zip runs on clean Win11 without VC++ Redist
$crtDir = Get-ChildItem "$vsInstall\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
if ($crtDir) {
    Copy-Item (Join-Path $crtDir "*.dll") $StageDir -Force
}

Invoke-SignFile $exeDest

Write-Host "== 4. Package portable .zip and optional Inno Setup installer =="
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
$portableZip = Join-Path $DistDir "not-powerful-translator-v$Version-win64-portable.zip"
if (Test-Path $portableZip) { Remove-Item $portableZip -Force }
Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $portableZip -CompressionLevel Optimal

if (-not $IsccPath) {
    $candidates = @(
        "D:\Tools\InnoSetup6\ISCC.exe",
        "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
        "C:\Program Files (x86)\Inno Setup 6\ISCC.exe"
    )
    $IsccPath = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}

$artifacts = @($portableZip)
if ($IsccPath -and (Test-Path $IsccPath)) {
    Write-Host "Building Inno Setup installer with $IsccPath ..."
    $issFile = Join-Path $PSScriptRoot "installer.iss"
    & $IsccPath "/DAppVersion=$Version" "/DStageDir=$StageDir" "/DOutputDir=$DistDir" $issFile
    if ($LASTEXITCODE -ne 0) { throw "ISCC failed." }
    $setupExe = Join-Path $DistDir "not-powerful-translator-v$Version-win64-setup.exe"
    if (Test-Path $setupExe) {
        Invoke-SignFile $setupExe
        $artifacts += $setupExe
    }
} else {
    Write-Warning "ISCC.exe not found; skipped Setup .exe build (portable .zip created)."
}

Write-Host "== 5. Generate SHA256SUMS.txt =="
$sumLines = foreach ($file in $artifacts) {
    $hash = (Get-FileHash -Path $file -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $(Split-Path $file -Leaf)"
}
Set-Content -Path (Join-Path $DistDir "SHA256SUMS.txt") -Value $sumLines -Encoding ASCII

Write-Host "=== Release artifacts ready in $DistDir ==="
Get-ChildItem $DistDir | Select-Object Name, @{N='SizeMB';E={[math]::Round($_.Length/1MB,2)}} | Format-Table -AutoSize
