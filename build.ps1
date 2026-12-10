# Build the mod as Win32/x86 (Ninja + vcvars32). The POST_BUILD step deploys into <game>\_mods\dark_messiah_vr.
# Usage: .\build.ps1 [-Config Release] [-GameDir "D:\SteamLibrary\steamapps\common\Dark Messiah Might and Magic Single Player"]
param([string]$Config = "Release", [string]$GameDir = "", [string]$DeployDir = "")
$vsw = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$bt = & $vsw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $bt) { throw "Visual Studio / Build Tools with the C++ x86 toolset not found." }
$cm = "$bt\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$nj = "$bt\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
$src = $PSScriptRoot; $out = Join-Path $src "build"
$extra = ""
if ($GameDir)   { $extra += " -DDM_GAME_DIR=`"$GameDir`"" }
if ($DeployDir) { $extra += " -DDM_DEPLOY_DIR=`"$DeployDir`"" }
cmd /c "`"$bt\VC\Auxiliary\Build\vcvars32.bat`" >nul && `"$cm`" -S `"$src`" -B `"$out`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$nj`" -DCMAKE_BUILD_TYPE=$Config$extra && `"$cm`" --build `"$out`""
exit $LASTEXITCODE
