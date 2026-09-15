# packaging/windows/package.ps1
#
# 打出 Windows 发布包，都放在 packaging/windows/dist/：
#   TatoTerm-<版本>-windows-x64.zip          便携版，解压即用
#   TatoTerm-<版本>-windows-x64-setup.exe    安装器(装了 Inno Setup 6 才出)
#
# 步骤，都不手工拷文件：
#   1. cmake --build   在已经配置好的构建目录里增量编译(默认 build-win)；
#   2. cmake --install 装到 packaging/windows/stage/TatoTerm-<版本>-windows-x64/
#                      ——包里有哪些文件完全由 cmake/InstallWindows.cmake 决定；
#   3. 打成 zip；
#   4. 找得到 Inno Setup 的 ISCC.exe 就用 packaging/windows/tatoterm.iss 把同一个目录做成安装器。
#
# 构建目录要先按 docs/PORTING_WINDOWS.md 第 8 节配置好(依赖路径、协议开关)，这个脚本
# 不替你配置——依赖装在哪台机器的哪个目录都不一样，猜错了只会得到一个缺协议的包。
#
# 本文件必须保存成 UTF-8 带 BOM：Windows PowerShell 5.1 读无 BOM 的脚本按系统代码页(GBK)
# 解码，中文会把引号吃掉，报一串 Unexpected token。
#
# 用法(PowerShell)：
#   powershell -ExecutionPolicy Bypass -File packaging\windows\package.ps1
#   powershell -ExecutionPolicy Bypass -File packaging\windows\package.ps1 -BuildDir D:\x\build-win -NoInstaller

param(
    [string]$BuildDir = "",
    [string]$Config = "RelWithDebInfo",
    [string]$CMake = "",
    [string]$Iscc = "",
    [switch]$NoInstaller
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

# 发布公钥(TATOTERM_RELEASE_PUBKEY)没配的构建，客户端不做程序内升级，只会给浏览器下载地址——
# 打出来能用，但装了这个包的用户以后都收不到自动升级。配置时加 -DTATOTERM_RELEASE_PUBKEY=<公钥>
# (跟服务器 .env 里 RELEASE_SIGNING_PUBLIC_KEY 是同一把)。
$pubkeyLine = Select-String -Path (Join-Path $BuildDir 'CMakeCache.txt') -Pattern '^TATOTERM_RELEASE_PUBKEY:STRING=(.*)$'
if (-not $pubkeyLine -or -not $pubkeyLine.Matches[0].Groups[1].Value.Trim()) {
    Write-Warning '构建目录没有配置发布公钥 TATOTERM_RELEASE_PUBKEY：这个包装上之后不能程序内自动升级'
}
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

if ($NoInstaller) { return }

# ISCC：参数 > PATH > 按用户安装的位置(winget --scope user) > 按机器安装的位置。
if (-not $Iscc) {
    $onPath = Get-Command ISCC -ErrorAction SilentlyContinue
    $candidates = @()
    if ($onPath) { $candidates += $onPath.Source }
    $candidates += "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
                   "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
                   "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
    $Iscc = $candidates | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
}
if (-not $Iscc) {
    Write-Host '== 没找到 Inno Setup 6(ISCC.exe)，跳过安装器；只出了便携版'
    return
}

$setup = Join-Path $dist "$name-setup.exe"
if (Test-Path $setup) { Remove-Item -Force $setup }
& $Iscc /Q "/DAppVersion=$version" "/DSourceDir=$stage" "/DOutputDir=$dist" (Join-Path $PSScriptRoot 'tatoterm.iss')
if ($LASTEXITCODE -ne 0) { throw "Inno Setup 编译失败（退出码 $LASTEXITCODE）" }
Write-Host ("== 安装器：{0}（{1:N1} MB）" -f $setup, ((Get-Item $setup).Length / 1MB))
