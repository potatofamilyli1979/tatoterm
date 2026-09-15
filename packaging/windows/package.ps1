# packaging/windows/package.ps1
#
# 打出 Windows 便携版：packaging/windows/dist/TatoTerm-<版本>-windows-x64.zip
#
# 做三件事，都不手工拷文件：
#   1. cmake --build   在已经配置好的构建目录里增量编译(默认 build-win)；
#   2. cmake --install 装到 packaging/windows/stage/TatoTerm-<版本>-windows-x64/
#                      ——包里有哪些文件完全由 cmake/InstallWindows.cmake 决定；
#   3. 打成 zip。
#
# 构建目录要先按 docs/PORTING_WINDOWS.md 第 8 节配置好(依赖路径、协议开关)，这个脚本
# 不替你配置——依赖装在哪台机器的哪个目录都不一样，猜错了只会得到一个缺协议的包。
#
# 用法(PowerShell)：
#   powershell -ExecutionPolicy Bypass -File packaging\windows\package.ps1
#   powershell -ExecutionPolicy Bypass -File packaging\windows\package.ps1 -BuildDir D:\x\build-win

param(
    [string]$BuildDir = "",
    [string]$Config = "RelWithDebInfo",
    [string]$CMake = ""
)

$ErrorActionPreference = 'Stop'

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $BuildDir) { $BuildDir = Join-Path $repo 'build-win' }
if (-not (Test-Path (Join-Path $BuildDir 'CMakeCache.txt'))) {
    throw "构建目录还没配置：$BuildDir（先按 docs/PORTING_WINDOWS.md 第 8 节配置）"
}

# cmake：优先用参数，其次 PATH，最后 Qt 自带的那份。
if (-not $CMake) {
    $onPath = Get-Command cmake -ErrorAction SilentlyContinue
    $CMake = if ($onPath) { $onPath.Source } else { 'D:\Qt\Tools\CMake_64\bin\cmake.exe' }
}
if (-not (Test-Path $CMake)) { throw "找不到 cmake：$CMake" }

# 编译要 MSVC 环境(cl/link 靠 vcvars 设的 INCLUDE/LIB)。按版本号从新到旧找 vcvars64.bat。
$vcvars = Get-ChildItem 'C:\Program Files\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat' -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1
if (-not $vcvars) { throw '找不到 vcvars64.bat（需要安装 Visual Studio 的 C++ 桌面开发组件）' }

$version = (Select-String -Path (Join-Path $repo 'CMakeLists.txt') -Pattern 'project\(tatoterm VERSION ([0-9.]+)').Matches[0].Groups[1].Value
$name = "TatoTerm-$version-windows-x64"
$stageRoot = Join-Path $PSScriptRoot 'stage'
$stage = Join-Path $stageRoot $name
$dist = Join-Path $PSScriptRoot 'dist'
$zip = Join-Path $dist "$name.zip"

Write-Host "== 版本 $version，构建目录 $BuildDir，配置 $Config"

# 每次从空目录装：上一次装进去、这一次已经不需要的 DLL 不能留在包里。只删自己的 stage。
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force $stage | Out-Null
New-Item -ItemType Directory -Force $dist | Out-Null

$cmd = "call `"$($vcvars.FullName)`" >nul && `"$CMake`" --build `"$BuildDir`" --config $Config && `"$CMake`" --install `"$BuildDir`" --config $Config --prefix `"$stage`""
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw "构建或安装失败（退出码 $LASTEXITCODE）" }

$files = Get-ChildItem $stage -Recurse -File
$sizeMb = ($files | Measure-Object Length -Sum).Sum / 1MB
Write-Host ("== 安装目录：{0} 个文件，{1:N1} MB" -f $files.Count, $sizeMb)

if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path $stage -DestinationPath $zip -CompressionLevel Optimal
Write-Host ("== 便携版：{0}（{1:N1} MB）" -f $zip, ((Get-Item $zip).Length / 1MB))
