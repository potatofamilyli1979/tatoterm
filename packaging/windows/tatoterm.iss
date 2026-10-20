; packaging/windows/tatoterm.iss
;
; Inno Setup 6 安装脚本，由 packaging/windows/package.ps1 调用：
;   ISCC /DAppVersion=0.7.0 /DSourceDir=<cmake --install 的目录> /DOutputDir=<dist> tatoterm.iss
;
; 装进去的就是 cmake --install 产出的那个目录，整个原样打包——这里**不列文件清单**，
; 包里有什么仍然只由 cmake/InstallWindows.cmake 决定。
;
; 本文件必须保存成 UTF-8 带 BOM(里面有中文注释/文字)。

#ifndef AppVersion
  #error 需要 /DAppVersion=<版本号>
#endif
#ifndef SourceDir
  #error 需要 /DSourceDir=<cmake --install 产出的目录>
#endif
#ifndef OutputDir
  #define OutputDir "dist"
#endif

[Setup]
; AppId 永远不要改：覆盖升级、卸载项只保留一条都靠它认出"是同一个程序"。
AppId={{8F3A6C2E-5B7D-4E19-9A4C-2D6E8B1F7C35}
AppName=TatoTerm
AppVersion={#AppVersion}
AppVerName=TatoTerm {#AppVersion}
AppPublisher=TatoTerm
DefaultDirName={autopf}\TatoTerm
DefaultGroupName=TatoTerm
DisableProgramGroupPage=yes
; 默认只给当前用户装(不需要管理员权限，装到 %LOCALAPPDATA%\Programs)；向导里可以改成
; 为所有用户安装(那时才要管理员)。
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; 包里不带 UCRT(api-ms-win-crt-*)，Windows 10 起系统自带。
MinVersion=10.0
OutputDir={#OutputDir}
OutputBaseFilename=TatoTerm-{#AppVersion}-windows-x64-setup
SetupIconFile=..\..\assets\icons\tatoterm.ico
UninstallDisplayIcon={app}\tatoterm.exe
UninstallDisplayName=TatoTerm
WizardStyle=modern
; 只有一种语言匹配、或者系统语言跟两种都不沾边时直接按语言装，不再先弹"选择语言"——
; 中文 Windows 上安装向导从标题到按钮全是中文，英文系统仍然拿到英文。
ShowLanguageDialog=auto
Compression=lzma2/max
SolidCompression=yes
; 升级时 TatoTerm 还开着(包括只驻留在托盘里)：用 Restart Manager 提示关闭，不然 exe 和 DLL
; 被占用、替换不了。
CloseApplications=yes
RestartApplications=no

[Languages]
; 中文包不是 Inno Setup 官方随附的(6 版的 Languages 目录里没有，7 版才带)，所以把
; 6.5.0+ 那份翻译原件放进仓库(见该文件头的维护者信息，296 条消息与 6.5/7 的 Default.isl
; 完全一致)，跟着脚本走——换台机器打包不用先手动装语言包。
; 中文放第一条：系统语言一个都对不上时，Inno 回退到第一条。
Name: "chinesesimplified"; MessagesFile: "languages\ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[InstallDelete]
; 覆盖升级前先清掉上一版的 DLL 和插件目录：新版不再需要的 DLL 如果留在目录里，可能被
; Windows 加载器或 Qt/GStreamer 的插件扫描捡到，出现"只在升级过的机器上才有"的问题。
; 用户数据不在这里(设置在注册表 HKCU\Software\TatoTerm，数据库/日志在 %APPDATA%\TatoTerm)。
Type: files; Name: "{app}\*.dll"
Type: filesandordirs; Name: "{app}\platforms"
Type: filesandordirs; Name: "{app}\styles"
Type: filesandordirs; Name: "{app}\imageformats"
Type: filesandordirs; Name: "{app}\iconengines"
Type: filesandordirs; Name: "{app}\sqldrivers"
Type: filesandordirs; Name: "{app}\tls"
Type: filesandordirs; Name: "{app}\networkinformation"
Type: filesandordirs; Name: "{app}\translations"
Type: filesandordirs; Name: "{app}\gstreamer-1.0"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\TatoTerm"; Filename: "{app}\tatoterm.exe"
Name: "{autodesktop}\TatoTerm"; Filename: "{app}\tatoterm.exe"; Tasks: desktopicon

[Registry]
; 卸载时删掉"设置 · 开机自动启动"写的 Run 值(src/app/autostart.cpp)。不删的话卸载之后每次
; 登录 Explorer 还会去启动一个已经不存在的 exe。安装时不创建它(ValueType: none)。
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: none; ValueName: "TatoTerm"; Flags: uninsdeletevalue dontcreatekey

[Run]
Filename: "{app}\tatoterm.exe"; Description: "{cm:LaunchProgram,TatoTerm}"; Flags: nowait postinstall skipifsilent
; 在线升级(src/update/updateinstaller.cpp)静默装完之后重新打开 TatoTerm。只认客户端传的 /RELAUNCH=1：
; 管理员自己 /SILENT 批量部署时不该凭空弹出程序。runasoriginaluser：给所有用户安装时安装器是提权
; 运行的，程序不能跟着以管理员身份启动。
Filename: "{app}\tatoterm.exe"; Flags: nowait runasoriginaluser; Check: ShouldRelaunch

[Code]
function ShouldRelaunch: Boolean;
begin
  Result := WizardSilent and (ExpandConstant('{param:RELAUNCH|0}') = '1');
end;
