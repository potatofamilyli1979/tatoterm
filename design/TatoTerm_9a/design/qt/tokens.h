#pragma once
// TatoTerm 设计令牌 —— 由 Industry 设计系统导出，勿手改数值。
// 尺寸单位为逻辑像素 @1×；QSS 里同名数值必须与此一致。

namespace tt::tokens {

// ── 颜色（浅色主题）────────────────────────────────
namespace light {
inline constexpr auto Bg          = "#f2f2f3";  // 窗口底、激活 tab
inline constexpr auto Surface     = "#e9e9ea";  // 标题栏、状态栏、详情面板
inline constexpr auto Text        = "#1d1f20";
inline constexpr auto Divider     = "#1d1f2029"; // text @16%
inline constexpr auto RowLine     = "#1d1f2014"; // text @8%
inline constexpr auto Accent      = "#5980a6";  // 选中、主按钮、激活标识
inline constexpr auto AccentText  = "#416180";  // accent-700：小字与图标上的强调色
inline constexpr auto AccentTint  = "#eef6ff";  // accent-100：选中行底
inline constexpr auto Muted       = "#7a7a7d";  // neutral-600：次要文字
}

// ── 颜色（深色主题）────────────────────────────────
namespace dark {
inline constexpr auto Bg          = "#17191a";
inline constexpr auto Surface     = "#1f2123";
inline constexpr auto Text        = "#e9e9ea";
inline constexpr auto Divider     = "#e9e9ea2b";
inline constexpr auto RowLine      = "#e9e9ea14";
inline constexpr auto Accent      = "#5980a6";
inline constexpr auto AccentText  = "#94bce3";  // accent-400：深底上的强调色
inline constexpr auto AccentTint  = "#2c455d";  // accent-800
inline constexpr auto Muted       = "#98989b";
}

// ── 终端墨底（两种主题一致）─────────────────────────
inline constexpr auto TermBg      = "#1d2d3d";  // accent-900
inline constexpr auto TermFg      = "#f2f2f3";
inline constexpr auto TermPrompt  = "#94bce3";  // accent-400
inline constexpr auto TermHi      = "#d6ebff";  // accent-200：光标
inline constexpr auto TermSel     = "#5980a6";  // 选区底

// ── 间距（--space-* 取整）───────────────────────────
inline constexpr int Space1 = 3;
inline constexpr int Space2 = 7;   // 元素间 gap
inline constexpr int Space3 = 10;  // 面板内边距
inline constexpr int Space4 = 14;  // 卡片内边距
inline constexpr int Space6 = 20;  // 分区间距
inline constexpr int Space8 = 27;

// ── 结构尺寸 ───────────────────────────────────────
inline constexpr int WindowDefaultW = 1280;
inline constexpr int WindowDefaultH = 768;
inline constexpr int WindowMinW     = 960;
inline constexpr int WindowMinH     = 600;

inline constexpr int TitleBarH      = 40;  // tab 条即标题栏
inline constexpr int StatusBarH     = 28;
inline constexpr int IconRailW      = 54;
inline constexpr int IconButton     = 38;  // 图标栏按钮，图标 17
inline constexpr int GroupPanelW    = 236;
inline constexpr int DocListW       = 268; // 知识库文档列表
inline constexpr int TeamListW      = 300; // 团队列表（我的团队 + 搜索结果）
inline constexpr int DetailPanelW   = 266;
inline constexpr int ListMinW       = 520; // 中间列保底

inline constexpr int TabMinW        = 140;
inline constexpr int TabMaxW        = 260;
inline constexpr int TabConnectW    = 90;  // 「连接」tab；有会话时收成 36
inline constexpr int TabConnectMinW = 36;
inline constexpr int TabActiveMark  = 2;   // 顶部 accent 实线

inline constexpr int RowH1          = 29;  // 分组面板一级行
inline constexpr int RowH2          = 26;  // 二级行（缩进 32）
inline constexpr int RowIndent2     = 32;
inline constexpr int TableRowH      = 30;
inline constexpr int TableHeaderH   = 26;
inline constexpr int InputH         = 36;
inline constexpr int ButtonH        = 32;
inline constexpr int MenuItemH      = 29;
inline constexpr int BadgeH         = 14; // 图标栏数字角标，9px mono，为 0 不画
inline constexpr int BadgeDot       = 7;  // 图标栏方块角标（新版本）
inline constexpr int UnreadDot      = 5;  // 消息未读方块 / tab 状态点
inline constexpr int ProgressH      = 6;  // 同步与下载进度条

// 设置窗口
inline constexpr int SettingsW      = 960;
inline constexpr int SettingsH      = 660;
inline constexpr int SettingsNavW   = 194; // 侧栏
inline constexpr int SettingsPad    = 20;  // 内容区内边距 = --space-6
inline constexpr int SettingsFootH  = 44;  // 底栏
inline constexpr int SettingsRowH   = 44;  // 条目行；密集分页 40
inline constexpr int SettingsRowDense = 40;
inline constexpr int SwitchW        = 32;  // 开关
inline constexpr int SwitchH        = 18;
inline constexpr int SwitchKnob     = 14;
inline constexpr int SliderTrack    = 2;
inline constexpr int SliderHandle   = 12;
inline constexpr int SwatchSize     = 40;  // 终端配色方案色块（宽 64 的列内）

// SFTP 远程文件面板（仅 SSH 会话）
inline constexpr int SftpPanelW     = 340; // 默认宽
inline constexpr int SftpPanelMinW  = 260;
inline constexpr int SftpPanelMaxW  = 560;
inline constexpr int SftpToolbarH   = 34; // 面板工具条
inline constexpr int SftpCrumbH     = 32; // 面包屑 + 跟随 cd
inline constexpr int SftpFooterH    = 26;
inline constexpr int SftpRowH       = 26; // 文件树行；每级缩进 18
inline constexpr int SftpIndent     = 18;
inline constexpr int StatusToggleH  = 20; // 状态栏「文件」开关，内边距 6，图标 12
inline constexpr int StatusBarProgW = 80; // 状态栏传输进度条宽，高 4
inline constexpr int ToolbarH       = 40;  // 远程桌面悬浮工具条，距顶 16
inline constexpr int OverlayTop     = 16;

// ── 折叠断点 ───────────────────────────────────────
inline constexpr int BreakDetail    = 1120; // < 收起详情面板
inline constexpr int BreakGroups    = 900;  // < 分组面板变浮层

// ── 圆角 ───────────────────────────────────────────
inline constexpr int Radius = 0; // 全部方角

// ── 字号 ───────────────────────────────────────────
inline constexpr int FsWindowTitle = 15; // Barlow Condensed 600
inline constexpr int FsSection     = 20;
inline constexpr int FsGroupHead   = 13; // 大写 + 0.08em
inline constexpr int FsBody        = 14;
inline constexpr int FsList        = 13; // 列表 / 表格
inline constexpr int FsTag         = 11;
inline constexpr int FsMono        = 12; // 地址、端口、计时
inline constexpr int FsTerminal    = 14; // 用户可调 12–20
inline constexpr int FsTerminalMin = 12;
inline constexpr int FsTerminalMax = 20;

} // namespace tt::tokens
