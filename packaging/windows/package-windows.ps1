<#
.SYNOPSIS
    Builds the portable Windows zip for mmoam.

.DESCRIPTION
    Runs after a Release build of the app on Windows and produces
    mmoam-<version>-windows-x86_64.zip.

    The script:
      1. locates the build directory and mmoam.exe,
      2. creates a staging directory next to it,
      3. runs windeployqt from the Qt 6 installation the build used, to
         collect the Qt DLLs, the platform plugin (qwindows) and the QML
         modules (QtQuick, QtQuick.Controls, QtQuick.Controls.Material,
         QtQuick.Layouts),
      4. copies LICENSE, the icon and the portable launcher,
      5. zips the staging directory.

    Nothing is installed on the machine and no installer is produced: the
    user unzips the archive anywhere and runs mmoam.cmd.

.PARAMETER BuildDir
    The CMake build directory. Defaults to "build" next to the repository
    root.

.PARAMETER SourceDir
    The repository root (where CMakeLists.txt, LICENSE and share/ live).
    Defaults to the parent of this script's directory.

.PARAMETER QtDir
    The Qt 6 installation to deploy from, e.g. C:\Qt\6.8.0\msvc2022_64.
    When omitted, the script asks CMake where Qt 6 was found, then falls
    back to CMAKE_PREFIX_PATH and then to the PATH.

.PARAMETER OutputDir
    Where the zip is written. Defaults to "<BuildDir>/packages".

.PARAMETER Version
    The version in the file name. Defaults to the project() version in
    CMakeLists.txt.

.EXAMPLE
    .\packaging\windows\package-windows.ps1
    Builds and zips into build\packages\mmoam-0.1.0-windows-x86_64.zip.

.EXAMPLE
    .\packaging\windows\package-windows.ps1 -QtDir C:\Qt\6.8.0\msvc2022_64
    Deploys from a specific Qt installation.
#>
[CmdletBinding()]
param(
    [string] $BuildDir,
    [string] $SourceDir,
    [string] $QtDir,
    [string] $OutputDir,
    [string] $Version
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $SourceDir) { $SourceDir = (Resolve-Path (Join-Path $scriptDir '..\..')).Path }
if (-not $BuildDir) { $BuildDir = Join-Path $SourceDir 'build' }
if (-not $OutputDir) { $OutputDir = Join-Path $BuildDir 'packages' }

# --- locate the built executable ------------------------------------------
$exeName = 'mmoam.exe'
$exePath = Join-Path $BuildDir $exeName
if (-not (Test-Path $exePath)) {
    # A multi-config generator (Visual Studio) puts the binary in a
    # per-configuration subdirectory.
    foreach ($config in @('Release', 'RelWithDebInfo', 'MinSizeRel')) {
        $candidate = Join-Path $BuildDir "$config\$exeName"
        if (Test-Path $candidate) { $exePath = $candidate; break }
    }
}
if (-not (Test-Path $exePath)) {
    throw "mmoam.exe not found under '$BuildDir'. Build the app first: cmake -S . -B build -DCMAKE_BUILD_TYPE=Release; cmake --build build --config Release"
}

# --- find the version ------------------------------------------------------
if (-not $Version) {
    $cmakeLists = Join-Path $SourceDir 'CMakeLists.txt'
    if (Test-Path $cmakeLists) {
        $match = Select-String -Path $cmakeLists -Pattern 'project\s*\(\s*\w+\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)' |
            Select-Object -First 1
        if ($match) { $Version = $match.Matches[0].Groups[1].Value }
    }
}
if (-not $Version) { $Version = '0.0.0' }

# --- find the Qt 6 installation --------------------------------------------
function Find-QtDir {
    param([string] $BuildDirectory, [string] $Explicit)

    if ($Explicit) {
        if (-not (Test-Path $Explicit)) { throw "Qt directory '$Explicit' does not exist." }
        return (Resolve-Path $Explicit).Path
    }

    # 1. Ask the build tree where Qt 6 was found: Qt6_DIR points at
    #    <qt>/lib/cmake/Qt6, so the root is three levels up.
    $cache = Join-Path $BuildDirectory 'CMakeCache.txt'
    if (Test-Path $cache) {
        $qt6Dir = (Select-String -Path $cache -Pattern '^Qt6_DIR:PATH=(.*)$' | Select-Object -First 1)
        if ($qt6Dir) {
            $cmakeQt = $qt6Dir.Matches[0].Groups[1].Value.Trim()
            if ($cmakeQt) {
                $root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $cmakeQt))
                if ($root -and (Test-Path (Join-Path $root 'bin\windeployqt.exe'))) {
                    Write-Host "==> Qt 6 from the build tree: $root"
                    return $root
                }
            }
        }
    }

    # 2. CMAKE_PREFIX_PATH, the usual way to point CMake at an online
    #    installer or a self-built Qt.
    $prefix = $env:CMAKE_PREFIX_PATH
    if ($prefix) {
        foreach ($entry in ($prefix -split [IO.Path]::PathSeparator)) {
            if (-not $entry) { continue }
            $root = $entry.TrimEnd('\/')
            if (Test-Path (Join-Path $root 'bin\windeployqt.exe')) {
                Write-Host "==> Qt 6 from CMAKE_PREFIX_PATH: $root"
                return $root
            }
        }
    }

    # 3. The PATH, for a Qt that was added to the environment.
    $onPath = Get-Command 'windeployqt.exe' -ErrorAction SilentlyContinue
    if ($onPath) {
        $root = Split-Path -Parent (Split-Path -Parent $onPath.Source)
        Write-Host "==> Qt 6 from PATH: $root"
        return $root
    }

    throw "windeployqt.exe not found. Pass -QtDir <qt-root> (the directory that holds bin\windeployqt.exe)."
}

$qtRoot = Find-QtDir -BuildDirectory $BuildDir -Explicit $QtDir
$windeployqt = Join-Path $qtRoot 'bin\windeployqt.exe'
if (-not (Test-Path $windeployqt)) {
    throw "windeployqt.exe not found in '$qtRoot\bin'."
}

# --- staging directory -----------------------------------------------------
$stageRoot = Join-Path $BuildDir 'windows-portable'
$stage = Join-Path $stageRoot 'mmoam'
if (Test-Path $stageRoot) { Remove-Item -Recurse -Force $stageRoot }
New-Item -ItemType Directory -Path $stage -Force | Out-Null

Write-Host "==> Staging in $stage"
Copy-Item -Path $exePath -Destination (Join-Path $stage $exeName) -Force

# --- deploy the Qt runtime -------------------------------------------------
# --dir makes windeployqt deploy into the staging directory instead of next
# to the executable it is given, so the build tree stays clean.
# --qmldir tells windeployqt which QML imports to resolve, so it copies the
# QtQuick, QtQuick.Controls, QtQuick.Controls.Material and QtQuick.Layouts
# modules the views import. --no-translations keeps the archive small; the
# app ships its own en/da catalogs as Qt resources.
$deployArgs = @(
    '--release',
    '--no-translations',
    '--no-opengl-sw',
    '--no-system-d3d-compiler',
    '--no-system-dxc-compiler',
    '--dir', $stage,
    '--qmldir', (Join-Path $SourceDir 'src'),
    $exePath
)

Write-Host "==> windeployqt $exePath -> $stage"
& $windeployqt @deployArgs
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt failed with exit code $LASTEXITCODE."
}

# windeployqt puts the Qt DLLs next to the executable and the plugins in
# plugins/ and qml/; the app's own resources are compiled into the binary, so
# nothing else is needed there.

# The platform plugin is the one thing the app cannot start without, so make
# sure it really landed in the staging tree.
$qwindows = Join-Path $stage 'platforms\qwindows.dll'
if (-not (Test-Path $qwindows)) {
    throw "windeployqt did not deploy the Windows platform plugin ($qwindows is missing)."
}

# --- the QML module layout ------------------------------------------------
# windeployqt deploys the QML modules under <stage>\qml, but Qt looks for
# them under QLibraryInfo::QmlImportsPath, which follows the Qt install's
# layout. The official Qt installers use <prefix>\qml; MSYS2 (and other
# distro builds) use <prefix>\share\qt6\qml. Once unzipped, the prefix is the
# directory that holds the Qt DLLs - the app directory - so mirror the Qt
# install's layout in the staging tree. Without this the engine only finds
# the qmldir embedded in the Qt DLLs (in a shared build those have no
# statically linked plugin) and the app fails with
# 'module "QtQuick.Controls" plugin "qtquickcontrols2plugin" not found'.
$deployedQml = Join-Path $stage 'qml'
if ((Test-Path $deployedQml) -and (Test-Path (Join-Path $qtRoot 'share\qt6\qml'))) {
    $shareQt6 = Join-Path $stage 'share\qt6'
    New-Item -ItemType Directory -Path $shareQt6 -Force | Out-Null
    Move-Item -Path $deployedQml -Destination (Join-Path $shareQt6 'qml')
    Write-Host '==> QML modules moved to share\qt6\qml (MSYS2 Qt layout)'
}

# --- the MinGW runtime -----------------------------------------------------
# windeployqt deploys the Qt DLLs and their dependencies, but not the MinGW
# runtime the executable itself links against (its compiler-runtime pass only
# covers the MSVC redistributable). A UCRT64/MinGW build needs these three
# next to mmoam.exe, or it exits with STATUS_DLL_NOT_FOUND before main().
foreach ($runtimeDll in @('libgcc_s_seh-1.dll', 'libstdc++-6.dll', 'libwinpthread-1.dll')) {
    $candidates = @(Join-Path $qtRoot "bin\$runtimeDll")
    $onPath = Get-Command $runtimeDll -ErrorAction SilentlyContinue
    if ($onPath) { $candidates += $onPath.Source }
    $source = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if ($source) {
        Copy-Item -Path $source -Destination (Join-Path $stage $runtimeDll) -Force
        Write-Host "==> MinGW runtime: $runtimeDll"
    } elseif (-not (Test-Path (Join-Path $stage $runtimeDll))) {
        Write-Warning "MinGW runtime $runtimeDll not found; the zip may not start on a machine without MinGW installed."
    }
}

# --- the data files --------------------------------------------------------
$license = Join-Path $SourceDir 'LICENSE'
if (Test-Path $license) {
    Copy-Item -Path $license -Destination (Join-Path $stage 'LICENSE') -Force
} else {
    Write-Warning "LICENSE not found in '$SourceDir'; the zip will have no license file."
}

$icon = Join-Path $SourceDir 'share\mmoam.svg'
if (Test-Path $icon) {
    Copy-Item -Path $icon -Destination (Join-Path $stage 'mmoam.svg') -Force
} else {
    Write-Warning "share\mmoam.svg not found; the zip will have no icon."
}

$launcher = Join-Path $scriptDir 'mmoam.cmd'
if (Test-Path $launcher) {
    Copy-Item -Path $launcher -Destination (Join-Path $stage 'mmoam.cmd') -Force
} else {
    throw "The launcher 'mmoam.cmd' is missing from '$scriptDir'."
}

# The portable marker: logging::stateDir() looks for a file with this name
# next to the executable and then keeps the state directory there.
Set-Content -Path (Join-Path $stage 'portable') -Value 'portable' -NoNewline -Encoding ascii

# A README for the person who receives the zip.
@"
MMO Addon Manager (mmoam) - portable Windows build

Unzip this folder anywhere (for example C:\Tools\mmoam) and run mmoam.cmd.

Everything the app writes stays in this folder:
  data\config   settings.json and the key bindings
  data\state    mmoam.log, ttc.log, installer.log
  data\cache    the add-on catalog cache

The add-ons themselves are installed into Elder Scrolls Online's AddOns
folder, which the app finds in your Documents folder. Nothing else is
written to your system.

mmoam.exe can also be started directly; the portable marker file next to it
keeps the state directory in this folder either way.
"@ | Set-Content -Path (Join-Path $stage 'README.txt') -Encoding utf8

# --- zip it ----------------------------------------------------------------
New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
$zipName = "mmoam-$Version-windows-x86_64.zip"
$zipPath = Join-Path $OutputDir $zipName
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }

Write-Host "==> Zipping into $zipPath"
# Compress-Archive keeps the "mmoam" folder as the single top-level entry,
# so unzipping creates mmoam\ rather than scattering the files.
Compress-Archive -Path $stage -DestinationPath $zipPath -CompressionLevel Optimal

$size = [math]::Round((Get-Item $zipPath).Length / 1MB, 1)
Write-Host "==> Done: $zipPath ($size MB)"
