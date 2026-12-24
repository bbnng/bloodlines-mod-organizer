# Builds Bloodlines Mod Organizer from nothing: the other parts, Qt, the libraries, the program
# and the zip for a release. GitHub Actions uses it, and it works the same on any PC.
#
#   powershell -ExecutionPolicy Bypass -File packaging\build.ps1 -Root C:\bmo
#
# Needs Visual Studio 2026 (or 2022) with "Desktop development with C++", Git for Windows and
# 7-Zip. Everything is put into Root, about 15 GB; no spaces in its path or in the path of this
# repository. -Step runs only some of the steps, in this order:
#   sources, qt, libraries, usvfs, program, tests, package
param(
  [string]$Root = $(if ($env:BMO_ROOT) { $env:BMO_ROOT } else { 'C:\bmo' }),
  [string[]]$Step = @('sources', 'qt', 'libraries', 'usvfs', 'program', 'tests', 'package')
)
$ErrorActionPreference = 'Stop'
$Step = $Step -split ','  # one text when called with -File
$Root = [IO.Path]::GetFullPath($Root).TrimEnd('\')
$repo = [IO.Path]::GetFullPath("$PSScriptRoot\..").TrimEnd('\')
if ("$Root$repo" -match ' ') { throw 'No spaces in the paths, please.' }
$repos = "$Root\repos"; $build = "$Root\build"; $qt = "$Root\tools\qt\6.11.3\msvc2022_64"; $vcpkg = "$Root\tools\vcpkg"
$own = "$PSScriptRoot\vcpkg"
New-Item -ItemType Directory -Force $repos, $build, "$Root\tools" | Out-Null

function Run {
  $exe = $args[0]; $rest = @($args | Select-Object -Skip 1)
  & $exe @rest
  if ($LASTEXITCODE -ne 0) { throw "$exe ended with code $LASTEXITCODE" }
}

# vcpkg renames folders it has just unpacked, which fails now and then while a virus scanner
# still looks at them. What is already built is kept, so another try goes on from there.
function Retry([scriptblock]$what) {
  for ($try = 1; ; $try++) {
    try { & $what; return } catch { if ($try -ge 4) { throw }; Write-Warning "$_ - trying again"; Start-Sleep 5 }
  }
}

# the newest Visual Studio
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json | ConvertFrom-Json
if (!$vs) { throw 'No Visual Studio with C++ found.' }
$generator = if ($vs.installationVersion -like '18.*') { 'Visual Studio 18 2026' } else { 'Visual Studio 17 2022' }
cmd /c "`"$($vs.installationPath)\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
  if ($_ -match '^([^=]+)=(.*)$') { Set-Item "Env:$($matches[1])" $matches[2] }
}
$env:VCPKG_ROOT = $vcpkg
$env:QT_DIR = $qt
$env:PATH = "$qt\bin;$env:PATH"

# ---------------------------------------------------------------------------------------------
function Get-Sources {
  foreach ($line in Get-Content "$PSScriptRoot\sources.txt") {
    if (!$line -or $line.StartsWith('#')) { continue }
    $name, $url, $commit = $line -split ' '
    $dir = if ($name -eq 'vcpkg') { $vcpkg } else { "$repos\$name" }
    if (Test-Path "$dir\.git") {
      # never touch what is there: it may hold somebody's work
      $have = git -C $dir rev-parse HEAD
      if ($have -ne $commit) { Write-Warning "$name is at $have, a release uses $commit" }
      continue
    }
    Write-Host "== $name"
    Run git init -q $dir
    Run git -C $dir remote add origin $url
    Run git -C $dir fetch -q --depth 1 origin $commit
    Run git -C $dir -c advice.detachedHead=false checkout -q FETCH_HEAD
  }
  if (!(Test-Path "$vcpkg\vcpkg.exe")) { Run "$vcpkg\bootstrap-vcpkg.bat" -disableMetrics }
  if (!(Test-Path "$vcpkg\vcpkg.exe")) { throw 'vcpkg could not be set up' }
}

function Get-Qt {
  if (Test-Path "$qt\bin\qmake.exe") { return }
  Run "$env:ProgramFiles\Git\bin\bash.exe" "$PSScriptRoot/get_qt.sh".Replace('\', '/') "$Root/tools".Replace('\', '/')
}

function Build-Libraries {
  $common = @('install', '--triplet', 'x64-windows-static-md', '--host-triplet', 'x64-windows-static-md',
    "--overlay-triplets=$own\triplets", '--clean-after-build')
  Retry { Run "$vcpkg\vcpkg.exe" @common "--overlay-ports=$own\ports" "--x-manifest-root=$own" "--x-install-root=$build\vcpkg_installed" }
  # uibase is built from source (the prebuilt one is older than the main program)
  Retry { Run "$vcpkg\vcpkg.exe" @common '--x-feature=standalone' "--x-manifest-root=$repos\modorganizer-uibase" "--x-install-root=$build\vcpkg_uibase" }
}

# our build of the virtual file system, 64 and 32 bit in one folder
function Build-Usvfs {
  foreach ($a in @('64', 'x64', 'x64-windows-static-md', 'MultiThreadedDLL'), @('32', 'Win32', 'x86-windows-static', 'MultiThreaded')) {
    $dir = "$build\usvfs$($a[0])"
    Retry { Run cmake -S "$repos\usvfs" -B $dir -G $generator -A $a[1] "-DCMAKE_TOOLCHAIN_FILE=$vcpkg\scripts\buildsystems\vcpkg.cmake" `
      "-DVCPKG_TARGET_TRIPLET=$($a[2])" -DVCPKG_HOST_TRIPLET=x64-windows-static-md "-DVCPKG_OVERLAY_PORTS=$own\ports-usvfs" `
      "-DVCPKG_OVERLAY_TRIPLETS=$own\triplets" "-DVCPKG_INSTALLED_DIR=$build\vcpkg_usvfs$($a[0])" -DBUILD_TESTING=OFF `
      "-DCMAKE_MSVC_RUNTIME_LIBRARY=$($a[3])" '-DCMAKE_CXX_FLAGS=/EHsc /MP /W4 /DWIN32 /D_WINDOWS' "-DCMAKE_INSTALL_PREFIX=$build\usvfs_install" }
    Run cmake --build $dir --config Release
    Run cmake --install $dir --config Release
  }
}

function Build-Part($name, $source, $prefix, $libs, $extra) {
  Write-Host "== $name"
  $dir = "$build\$name"
  $slash = { param($p) $p.Replace('\', '/') }
  Run cmake -G Ninja -S $source -B $dir -DCMAKE_BUILD_TYPE=RelWithDebInfo '-DCMAKE_CXX_FLAGS=/EHsc /MP' `
    "-DCMAKE_TOOLCHAIN_FILE=$(& $slash $vcpkg)/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md `
    -DVCPKG_HOST_TRIPLET=x64-windows-static-md "-DVCPKG_OVERLAY_TRIPLETS=$(& $slash "$own\triplets")" -DVCPKG_MANIFEST_MODE=OFF `
    "-DVCPKG_INSTALLED_DIR=$(& $slash "$build\$libs")" "-DCMAKE_PREFIX_PATH=$(& $slash $qt)" "-DCMAKE_INSTALL_PREFIX=$(& $slash "$build\$prefix")" `
    "-Dmo2-cmake_DIR=$(& $slash "$repos\cmake_common")" -DCMAKE_POLICY_DEFAULT_CMP0177=NEW `
    "-Dmo2-uibase_DIR=$(& $slash "$build\uibase")/lib/cmake/mo2-uibase" "-Dmo2-bsatk_DIR=$(& $slash "$build\uibase")/lib/cmake/mo2-bsatk" `
    "-Dusvfs_DIR=$(& $slash "$build\usvfs_install")/lib/cmake/usvfs" @extra
  Run cmake --build $dir
  Run cmake --install $dir | Out-Null
}

function Build-Program {
  Build-Part 'modorganizer-uibase' "$repos\modorganizer-uibase" 'uibase' 'vcpkg_uibase' @('-DBUILD_TESTING=OFF')
  Build-Part 'modorganizer-bsatk' "$repos\modorganizer-bsatk" 'uibase' 'vcpkg_installed'
  Build-Part 'modorganizer' $repo 'install' 'vcpkg_installed' @('-DMO2_INSTALL_IS_BIN=ON', '-DMO2_SKIP_TUTORIALS_INSTALL=ON')
  foreach ($p in 'nxmhandler', 'helper', 'installer_manual', 'installer_quick', 'installer_bundle', 'installer_fomod', 'preview_base', 'tool_inieditor') {
    Build-Part "modorganizer-$p" "$repos\modorganizer-$p" 'install' 'vcpkg_installed'
  }
  # only for tests/ui/run.ps1, never in a release
  Build-Part 'bmo_uitest' "$repo\tests\ui" 'uitest' 'vcpkg_installed'
}

function Test-Rules { Run cmd /c "$repo\tests\vtmb\run.bat" }

# the finished program and its zip, always from an empty folder
function New-Package {
  $version = [regex]::Match((Get-Content "$repo\src\vtmb\vtmbapp.h" -Raw), 'AppVersion\[\]\s*=\s*"([^"]+)"').Groups[1].Value
  $out = "$Root\dist\Bloodlines Mod Organizer"; $zip = "$Root\dist\BloodlinesModOrganizer-$version.zip"
  if (Test-Path $out) { Remove-Item $out -Recurse -Force }
  if (Test-Path $zip) { Remove-Item $zip }
  New-Item -ItemType Directory -Force $out | Out-Null
  Get-ChildItem "$build\install" | Where-Object Name -notin 'bin', 'lib', 'pdb' | ForEach-Object { Copy-Item $_.FullName $out -Recurse }
  Copy-Item "$build\install\bin\*" $out -Recurse -Force
  Copy-Item "$PSScriptRoot\licenses" $out -Recurse -Force
  Copy-Item "$build\usvfs_install\bin\usvfs*" $out -Force
  Copy-Item "$repo\LICENSE" $out
  Copy-Item "$PSScriptRoot\readme.txt" $out
  Copy-Item "$qt\opengl32sw.dll" "$out\dlls"
  # Microsoft's C++ runtime, so that nothing else has to be installed
  $crt = Get-ChildItem "$env:VCToolsRedistDir\x64" -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
  foreach ($f in 'msvcp140', 'msvcp140_1', 'msvcp140_2', 'vcruntime140', 'vcruntime140_1') { Copy-Item "$($crt.FullName)\$f.dll" $out }

  foreach ($f in 'BloodlinesModOrganizer.exe', 'helper.exe', 'nxmhandler.exe', 'uibase.dll', 'archive.dll', 'usvfs_x64.dll', 'usvfs_x86.dll', 'usvfs_proxy_x64.exe',
      'usvfs_proxy_x86.exe', 'QtWebEngineProcess.exe', 'vcruntime140.dll', 'dlls\Qt6Core.dll', 'dlls\7zip.dll', 'platforms\qwindows.dll', 'plugins\inieditor.dll', 'plugins\installer_bundle.dll',
      'plugins\installer_fomod.dll', 'plugins\installer_manual.dll', 'plugins\installer_quick.dll', 'plugins\preview_base.dll', 'styles\qmodernwindowsstyle.dll',
      'licenses\GPL-v3.0.txt') {
    if (!(Test-Path "$out\$f")) { throw "missing in the package: $f" }
  }
  $wrong = Get-ChildItem $out -Recurse -File | Where-Object { $_.Name -match 'uitest|\.(pdb|log|sav|dmp|lib|exp)$|^(ModOrganizer|downloadhandler)\.ini$' }
  if ($wrong) { throw "does not belong into the package: $($wrong.FullName -join ', ')" }
  Push-Location "$Root\dist"
  try { Run 7z a -tzip -mx=9 -bso0 -bsp0 $zip 'Bloodlines Mod Organizer' } finally { Pop-Location }
  Get-Item $zip | Select-Object FullName, Length | Format-List
}

$steps = @{ sources = 'Get-Sources'; qt = 'Get-Qt'; libraries = 'Build-Libraries'; usvfs = 'Build-Usvfs'; program = 'Build-Program'; tests = 'Test-Rules'; package = 'New-Package' }
foreach ($s in $Step) { if (!$steps[$s]) { throw "There is no step '$s'." } }
foreach ($s in $Step) { Write-Host "=== $s  $(Get-Date -Format T)"; & $steps[$s] }
