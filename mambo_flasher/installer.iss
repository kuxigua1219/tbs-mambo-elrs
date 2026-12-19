; Mambo 刷写工具（Mambo Flasher）Windows 安装版构建脚本（Inno Setup 6）
; 与便携版（dist\MamboFlasher\）保持 100% 逐文件一致，额外提供标准安装向导、
; 快捷方式、开始菜单「打开固件目录」入口、可选 ST-Link 驱动安装及系统卸载。

#define MyAppName "Mambo 刷写工具"
#define MyAppEnName "MamboFlasher"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "TBS Mambo 第三方社区工具"
#define MyAppExeName "MamboFlasher.exe"
#define DistDir "dist\MamboFlasher"
#ifndef OutputDirPath
  #define OutputDirPath "dist\installer"
#endif
#ifndef OutputBaseName
  #define OutputBaseName "MamboFlasher-Setup"
#endif

[Setup]
AppId={{8F54C73E-6B91-4B8F-9C1B-2E9D6A4E3F10}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppEnName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
AllowNoIcons=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDirPath}
OutputBaseFilename={#OutputBaseName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
InfoBeforeFile={#DistDir}\使用说明.txt
UninstallDisplayIcon={app}\{#MyAppExeName}
UninstallDisplayName={#MyAppName} ({#MyAppEnName})
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "chinesesimp"; MessagesFile: "compiler:Default.isl"

[Messages]
SetupWindowTitle=安装 - %1
WelcomeLabel1=欢迎使用 [name] 安装向导
WelcomeLabel2=本程序将在您的计算机上安装 [name/ver]（内置双系统固件与便携 ST-LINK_CLI 工具，开箱即用）。%n%n安装前建议关闭已打开的 Mambo 刷写工具。
WizardInfoBefore=重要使用说明
InfoBeforeLabel=安装前请先阅读以下重要注意事项：
InfoBeforeClickLabel=阅读完毕后，点击「下一步」继续安装。
WizardSelectDir=选择安装位置
SelectDirDesc=您想将 [name] 安装在什么位置？
SelectDirLabel3=安装程序将把 [name] 安装到以下文件夹中。
SelectDirBrowseLabel=点击「下一步」继续。如需选择其他目录，请点击「浏览」。
WizardSelectTasks=选择附加任务
SelectTasksDesc=您希望安装程序执行哪些附加任务？
SelectTasksLabel2=选择安装 [name] 时要执行的附加任务，然后点击「下一步」。
WizardReady=准备安装
ReadyLabel1=安装程序现已准备好在您的计算机上安装 [name]。
ReadyLabel2a=点击「安装」继续此安装程序，如需查看或修改设置请点击「上一步」。
WizardInstalling=正在安装
InstallingLabel=正在安装 [name]（包含内置固件与便携 ST-LINK 工具），请稍候…
FinishedHeadingLabel=[name] 安装完成
FinishedLabelNoIcons=安装程序已完成 [name] 的安装。
FinishedLabel=安装程序已完成 [name] 的安装。您可以通过桌面或开始菜单快捷方式启动本程序。
ClickFinish=点击「完成」退出安装向导。
ButtonBack=< 上一步(&B)
ButtonNext=下一步(&N) >
ButtonInstall=安装(&I)
ButtonCancel=取消
ButtonFinish=完成(&F)
ButtonBrowse=浏览(&R)...
ButtonYes=是(&Y)
ButtonNo=否(&N)
ButtonOK=确定
ExitSetupTitle=退出安装
ExitSetupMessage=安装尚未完成。如果现在退出，程序将不会被安装。%n%n确定要退出安装向导吗？
ConfirmUninstall=确定要彻底卸载 %1 及其所有组件吗？（您自行放入 firmware 或 backups 目录的文件不会被删除。）
UninstallStatusLabel=正在卸载 %1，请稍候…
UninstalledAll=%1 已成功从您的计算机中移除。

[CustomMessages]
AdditionalIcons=附加快捷方式：
CreateDesktopIcon=创建桌面快捷方式
OpenFirmwareFolder=打开内置固件目录 (firmware)
OpenReadme=查看使用说明
UninstallApp=卸载 Mambo 刷写工具
LaunchApp=立即启动 Mambo 刷写工具
InstallSTLinkDriver=安装 ST-Link USB 驱动（仅新电脑首次使用 ST-Link 需要）

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Dirs]
; 开放 firmware / backups / logs 普通用户写权限，便于直接往 firmware\ 拖放更新固件
Name: "{app}\firmware"; Permissions: users-modify
Name: "{app}\backups"; Permissions: users-modify
Name: "{app}\logs"; Permissions: users-modify

[Files]
; 主程序与使用说明（与便携版逐文件一致，绝不包含 logs / backups / *.log）
Source: "{#DistDir}\{#MyAppExeName}"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#DistDir}\使用说明.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#DistDir}\_internal\*"; DestDir: "{app}\_internal"; Flags: ignoreversion recursesubdirs createallsubdirs
; 专用内置固件目录（仅包含当前这 1 个内置固件）
Source: "{#DistDir}\firmware\Mambo_FTX1.3.0_ELRS3.5.6_S8.bin"; DestDir: "{app}\firmware"; Flags: ignoreversion
; 便携 ST-LINK_CLI、运行库、FlashLoader 与官方驱动包
Source: "{#DistDir}\tools\stlink\*"; DestDir: "{app}\tools\stlink"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\{cm:OpenFirmwareFolder}"; Filename: "{app}\firmware"
Name: "{group}\{cm:OpenReadme}"; Filename: "{app}\使用说明.txt"
Name: "{group}\{cm:UninstallApp}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\tools\stlink\driver\dpinst_amd64.exe"; Description: "{cm:InstallSTLinkDriver}"; Flags: postinstall shellexec skipifsilent unchecked
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchApp}"; Flags: nowait postinstall shellexec skipifsilent
