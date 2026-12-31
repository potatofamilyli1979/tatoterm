#include "app/settingsremotedesktoppage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QSettings>
#include <QVBoxLayout>

#include "app/settingsswitch.h"
#include "remotedisplay/clipboardpolicy.h"
#include "rdp/rdpdesktopsize.h"
#include "app/settingswidgets.h"
#include "style/theme.h"

namespace
{
// 紧凑网格里下拉框的宽度。**别在这里写长选项文字**：固定 120px 放得下大约
// 6 个中文字（再长就会被截断，看起来像"控件挤在一起"）——实测踩过：RDP
// 的"分辨率"那一项原来写成"跟随本机 · 文字大小正常"，120px 里显示不下。
// 需要解释的取舍写到行下面的说明里（见下面那一项）。
constexpr int kCompactComboWidth = 120;

// RDP/SPICE/VNC 三个协议小节共用的"2 列网格，每格一个 label+control"布局。用 QCheckBox 而不是 SettingsSwitch：这一
// 组是紧凑网格里的行内勾选项，不是标准 SettingsRow 行(左名称右控件、
// 44px 行高)那种场景，跟 AccountSyncDialog 的"保持登录"是同一种用法。
QGridLayout *makeOptionsGrid(QWidget *parent)
{
    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(theme::kSpace4());
    grid->setVerticalSpacing(theme::kSpace2());
    Q_UNUSED(parent);
    return grid;
}

QComboBox *makeDropdownField(QWidget *parent, const QStringList &items, int width = kCompactComboWidth)
{
    auto *combo = new QComboBox(parent);
    combo->addItems(items);
    combo->setFixedWidth(width);
    return combo;
}
} // namespace

SettingsRemoteDesktopPage::SettingsRemoteDesktopPage(QWidget *parent) : QWidget(parent)
{
    QSettings settings;

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpace6(), theme::kSpace6(), theme::kSpace6(), theme::kSpace6());
    root->setSpacing(theme::kSpace4());

    // ── 通用（四项都接了真实实现，见头文件注释）──
    auto *generalSection = new QVBoxLayout();
    generalSection->setSpacing(theme::kSpace2());
    generalSection->addWidget(settingswidgets::makeSectionHeading(this, tr("通用")));
    auto *generalRows = new QVBoxLayout();
    generalRows->setContentsMargins(0, 0, 0, 0);
    generalRows->setSpacing(0);

    // 真实接生效——RemoteDisplayView::frameRect() 按这个值决定画面占的矩形，
    // paintEvent 和两个坐标换算函数都走它，见那边的注释。
    const QStringList scaleKeys{QStringLiteral("stretch"), QStringLiteral("actual"),
                                 QStringLiteral("keepAspect")};
    auto *scaleSeg = settingswidgets::makeSegmented(
        this, {tr("自适应窗口"), QStringLiteral("1:1"), tr("保持比例")},
        qMax(0, scaleKeys.indexOf(settings.value(QStringLiteral("remoteDesktop/scaleMode"),
                                                  QStringLiteral("stretch")).toString())),
        [scaleKeys](int index) {
            QSettings().setValue(QStringLiteral("remoteDesktop/scaleMode"), scaleKeys.value(index));
        });
    generalRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("默认缩放"), tr("对新建的会话生效"), scaleSeg));

    // 真实接生效——SPICE 和 VNC 都按它判两个方向，见
    // remotedisplay/clipboardpolicy.h。RDP 还没有剪贴板通道(cliprdr)，不受
    // 这个设置影响，副标题里如实说明。
    const QStringList clipboardKeys{QStringLiteral("bidirectional"), QStringLiteral("localToRemote"),
                                     QStringLiteral("disabled")};
    const int clipboardIndex = clipboardpolicy::current() == clipboardpolicy::Mode::LocalToRemote ? 1
                               : clipboardpolicy::current() == clipboardpolicy::Mode::Disabled    ? 2
                                                                                                  : 0;
    auto *clipboardSeg = settingswidgets::makeSegmented(
        this, {tr("双向"), tr("仅本机→远端"), tr("关闭")}, clipboardIndex,
        [clipboardKeys](int index) {
            QSettings().setValue(QStringLiteral("remoteDesktop/clipboardMode"), clipboardKeys.value(index));
        });
    generalRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("剪贴板"), tr("SPICE 与 VNC 生效；RDP 还没有剪贴板通道"),
        clipboardSeg));

    // 真实接生效——SessionWindow 切 tab 时调 SessionView::setRenderingPaused()，
    // 远程桌面会话转发给 RemoteDisplayView（连接不断，只是不再重绘）。
    auto *pauseSwitch = new SettingsSwitch(this);
    pauseSwitch->setChecked(settings.value(QStringLiteral("remoteDesktop/pauseWhenHidden"), true).toBool());
    connect(pauseSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("remoteDesktop/pauseWhenHidden"), checked);
    });
    generalRows->addWidget(settingswidgets::makeSettingsRow(
        this, tr("切走 tab 时暂停渲染"), tr("保持连接，只停画面，省 CPU"), pauseSwitch));

    // 真实接生效——RemoteDisplayView::focusInEvent() 按这个值决定要不要抓，
    // 进出全屏时 SessionWindow 会再推一把（见 handleWindowFullscreenChanged()）。
    const QStringList grabKeys{QStringLiteral("onFocus"), QStringLiteral("fullscreenOnly")};
    auto *grabSeg = settingswidgets::makeSegmented(
        this, {tr("获得焦点即抓取"), tr("仅全屏时")},
        qMax(0, grabKeys.indexOf(settings.value(QStringLiteral("remoteDesktop/captureMode"),
                                                 QStringLiteral("onFocus")).toString())),
        [grabKeys](int index) {
            QSettings().setValue(QStringLiteral("remoteDesktop/captureMode"), grabKeys.value(index));
        });
    auto *grabRow = settingswidgets::makeSettingsRow(
        this, tr("键鼠抓取"), tr("释放键固定为 Ctrl+Alt+Enter，不可改"), grabSeg);
    settingswidgets::markLastRow(grabRow);
    generalRows->addWidget(grabRow);

    generalSection->addLayout(generalRows);
    root->addLayout(generalSection);

    // ── RDP ──
    auto *rdpSection = new QVBoxLayout();
    rdpSection->setSpacing(theme::kSpace2());
    rdpSection->addWidget(settingswidgets::makeSectionHeading(this, QStringLiteral("RDP · FreeRDP 3")));
    auto *rdpGrid = makeOptionsGrid(this);
    rdpGrid->addWidget(new QLabel(tr("色深"), this), 0, 0);
    // 真实接生效——rdpworker.cpp 里 FreeRDP_ColorDepth 这个设置项本来就在用，
    // 之前硬编码成了 32，见那边的注释。
    auto *rdpColorDepthCombo = makeDropdownField(this, {QStringLiteral("32 bpp"), QStringLiteral("16 bpp")});
    rdpColorDepthCombo->setCurrentIndex(
        settings.value(QStringLiteral("remoteDesktop/rdpColorDepth"), 32).toInt() == 16 ? 1 : 0);
    connect(rdpColorDepthCombo, &QComboBox::currentIndexChanged, this, [](int index) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpColorDepth"), index == 1 ? 16 : 32);
    });
    rdpGrid->addWidget(rdpColorDepthCombo, 0, 1);
    rdpGrid->addWidget(new QLabel(tr("网络质量"), this), 0, 2);
    // 真实接生效——freerdp_set_connection_type()，它会按档位把一整组性能标志
    // 一起设好（墙纸/主题/字体平滑/桌面合成…），跟 xfreerdp /network:lan 同路。
    const QStringList netKeys{QStringLiteral("auto"), QStringLiteral("lan"), QStringLiteral("wan")};
    auto *rdpNetworkCombo = makeDropdownField(
        this, {tr("自动"), tr("局域网"), tr("广域网")});
    rdpNetworkCombo->setCurrentIndex(qMax(0, netKeys.indexOf(settings.value(
        QStringLiteral("remoteDesktop/rdpNetwork"), QStringLiteral("auto")).toString())));
    connect(rdpNetworkCombo, &QComboBox::currentIndexChanged, this, [netKeys](int index) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpNetwork"), netKeys.value(index));
    });
    rdpGrid->addWidget(rdpNetworkCombo, 0, 3);
    // 真实接生效——rdpworker.cpp 的 applyUserSettings()，握手前设好那几个能力位。
    auto *rdpAudioOutCheck = new QCheckBox(tr("远程音频（远端声音在本机播放）"), this);
    rdpAudioOutCheck->setChecked(settings.value(QStringLiteral("remoteDesktop/rdpAudioOut"), true).toBool());
    connect(rdpAudioOutCheck, &QCheckBox::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpAudioOut"), checked);
    });
    rdpGrid->addWidget(rdpAudioOutCheck, 1, 0, 1, 2);
    // 本地音频默认关：开着等于把本机麦克风交给远端机器，得是用户明确选的。
    auto *rdpAudioInCheck = new QCheckBox(tr("本地音频（本机麦克风送到远端）"), this);
    rdpAudioInCheck->setChecked(settings.value(QStringLiteral("remoteDesktop/rdpAudioIn"), false).toBool());
    connect(rdpAudioInCheck, &QCheckBox::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpAudioIn"), checked);
    });
    rdpGrid->addWidget(rdpAudioInCheck, 4, 0, 1, 2);
    auto *rdpFontSmoothingCheck = new QCheckBox(tr("字体平滑"), this);
    rdpFontSmoothingCheck->setToolTip(tr("对应 FreeRDP 的 /fonts（AllowFontSmoothing）：允许服务端使用 ClearType；远端 Windows 也需启用字体平滑/ ClearType；下次连接生效"));
    rdpFontSmoothingCheck->setChecked(settings.value(QStringLiteral("remoteDesktop/rdpFontSmoothing"), true).toBool());
    connect(rdpFontSmoothingCheck, &QCheckBox::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpFontSmoothing"), checked);
    });
    rdpGrid->addWidget(rdpFontSmoothingCheck, 1, 2, 1, 2);
    auto *rdpDesktopCompositionCheck = new QCheckBox(tr("桌面合成"), this);
    rdpDesktopCompositionCheck->setChecked(settings.value(QStringLiteral("remoteDesktop/rdpDesktopComposition"), false).toBool());
    connect(rdpDesktopCompositionCheck, &QCheckBox::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpDesktopComposition"), checked);
    });
    rdpGrid->addWidget(rdpDesktopCompositionCheck, 2, 2, 1, 2);

    // 驱动器重定向：**必须让用户自己选共享哪个目录**。默认共享家目录是个有
    // 后果的默认值——那等于把整个家目录暴露给一台远程 Windows。没选目录时
    // 勾选框本身就打不开。
    auto *rdpDriveCheck = new QCheckBox(tr("驱动器重定向"), this);
    rdpDriveCheck->setChecked(settings.value(QStringLiteral("remoteDesktop/rdpDrive"), false).toBool());
    connect(rdpDriveCheck, &QCheckBox::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpDrive"), checked);
    });
    auto *driveRow = new QWidget(this);
    auto *driveLayout = new QHBoxLayout(driveRow);
    driveLayout->setContentsMargins(0, 0, 0, 0);
    driveLayout->setSpacing(theme::kSpace2());
    driveLayout->addWidget(rdpDriveCheck);
    auto *drivePathLabel = new QLabel(driveRow);
    drivePathLabel->setObjectName(QStringLiteral("SftpFooter")); // 借用同一档次的弱化文字
    auto *drivePickButton = new QPushButton(tr("选择目录…"), driveRow);
    theme::styleButton(drivePickButton, theme::ButtonVariant::Ghost);
    auto syncDriveRow = [rdpDriveCheck, drivePathLabel]() {
        const QString path = QSettings().value(QStringLiteral("remoteDesktop/rdpDrivePath")).toString();
        drivePathLabel->setText(path.isEmpty() ? tr("（未选择共享目录）") : path);
        rdpDriveCheck->setEnabled(!path.isEmpty());
        if (path.isEmpty() && rdpDriveCheck->isChecked()) {
            rdpDriveCheck->setChecked(false);
            QSettings().setValue(QStringLiteral("remoteDesktop/rdpDrive"), false);
        }
    };
    connect(drivePickButton, &QPushButton::clicked, this, [this, syncDriveRow]() {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("选择要共享给远端的目录"));
        if (dir.isEmpty())
            return;
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpDrivePath"), dir);
        syncDriveRow();
    });
    driveLayout->addWidget(drivePathLabel, 1);
    driveLayout->addWidget(drivePickButton);
    syncDriveRow();
    rdpGrid->addWidget(driveRow, 2, 0, 1, 2);
    // 图形管线。原来 SupportGraphicsPipeline 是硬编码 FALSE 的，服务端退回
    // 传统 bitmap 路径；用户实测 xfreerdp 的 /gfx:RFX 画质明显更好，所以接上
    // 并**默认 RemoteFX**。服务端不支持 GFX 时 FreeRDP 会自己退回老路径。
    rdpGrid->addWidget(new QLabel(tr("图形管线"), this), 3, 0);
    // 没有 H.264 这一档：实测在真实 Windows 10 上选 H.264 是**黑屏**（画面
    // 采样到 0 个非黑点）——本机 FreeRDP 这个构建拿不到能用的 H.264 解码器。
    // 留一个必然黑屏的选项比没有更糟，等哪天验过能用再加回来。
    const QStringList gfxKeys{QStringLiteral("rfx"), QStringLiteral("off")};
    auto *rdpGfxCombo =
        makeDropdownField(this, {QStringLiteral("RemoteFX"), tr("关闭")});
    rdpGfxCombo->setCurrentIndex(qMax(0, gfxKeys.indexOf(settings.value(
        QStringLiteral("remoteDesktop/rdpGfx"), QStringLiteral("rfx")).toString())));
    connect(rdpGfxCombo, &QComboBox::currentIndexChanged, this, [gfxKeys](int index) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpGfx"), gfxKeys.value(index));
    });
    rdpGrid->addWidget(rdpGfxCombo, 3, 1);

    // 安全层。默认自动协商（NLA → TLS → RDP），绝大多数情况不该动；强制指定
    // 是给老服务器和排查用的。对应 xfreerdp 的 /sec:。
    rdpGrid->addWidget(new QLabel(tr("安全层"), this), 3, 2);
    const QStringList secKeys{QStringLiteral("auto"), QStringLiteral("nla"), QStringLiteral("tls"),
                               QStringLiteral("rdp")};
    auto *rdpSecCombo = makeDropdownField(this, {tr("自动协商"), tr("仅 NLA"),
                                                  tr("仅 TLS"), tr("仅 RDP")});
    rdpSecCombo->setCurrentIndex(qMax(0, secKeys.indexOf(settings.value(
        QStringLiteral("remoteDesktop/rdpSecurity"), QStringLiteral("auto")).toString())));
    connect(rdpSecCombo, &QComboBox::currentIndexChanged, this, [secKeys](int index) {
        QSettings().setValue(QStringLiteral("remoteDesktop/rdpSecurity"), secKeys.value(index));
    });
    rdpGrid->addWidget(rdpSecCombo, 3, 3);

    // 分辨率。**这一项决定了远程桌面的文字看起来多大**，取舍见
    // rdp/rdpdesktopsize.h：以前恒按主屏物理像素请求，而本机是 1:1 按物理像素
    // 画的，所以 2 倍缩放的屏幕上远程文字只有正常大小的一半（Win7 目标上尤其
    // 明显——Win7 服务端不支持 DesktopScaleFactor 那套 DPI 缩放，只能靠"请求
    // 小一点 + 本机放大"）。默认给的是**大小正确**那一档，想要 1:1 清晰度是一次
    // 显式选择。
    // **行号看清楚**：第 4 行已经被"本地音频"勾选框占了（`4, 0, 1, 2`，在上面
    // 远程音频那一块），QGridLayout 不报错、直接把两个控件叠在同一格里画，表现
    // 出来就是"新加的这一项跟别的挤在一起"（实测撞过：分辨率与本地音频重叠，
    // 文字互相盖住）。这一项只能放在真正空着的第 5 行。
    rdpGrid->addWidget(new QLabel(tr("分辨率"), this), 5, 0);
    QStringList resolutionKeys{QString::fromLatin1(rdpdesktopsize::kModeFollowLogical),
                               QString::fromLatin1(rdpdesktopsize::kModeFollowPhysical)};
    resolutionKeys += rdpdesktopsize::fixedSizeOptions();
    // 标签要短：下拉框是固定 120px 的（见 kCompactComboWidth），取舍写在下面
    // 那行说明里。固定尺寸不写 "1280 × 800" 那种带空格的写法——那三个带空格的
    // 标签在 120px 里已经贴到边（tools/unit-tests/settings_layout.cpp 会拦住）。
    auto *rdpResolutionCombo = makeDropdownField(this, {tr("跟随本机"), tr("物理分辨率"),
                                                       QStringLiteral("1280×800"),
                                                       QStringLiteral("1600×900"),
                                                       QStringLiteral("1920×1080")});
    rdpResolutionCombo->setCurrentIndex(qMax(
        0, resolutionKeys.indexOf(settings
                                      .value(QString::fromLatin1(rdpdesktopsize::kSettingsKey),
                                             QString::fromLatin1(rdpdesktopsize::kModeFollowLogical))
                                      .toString())));
    connect(rdpResolutionCombo, &QComboBox::currentIndexChanged, this, [resolutionKeys](int index) {
        QSettings().setValue(QString::fromLatin1(rdpdesktopsize::kSettingsKey),
                             resolutionKeys.value(index));
    });
    rdpGrid->addWidget(rdpResolutionCombo, 5, 1);
    // 说明文字**占满整行**（跨 4 列），不要塞进第 4 列——那一列只有 120px 宽
    // （跟上面的下拉框对齐），两行中文会挤成一坨。第二列右边留空是故意的：
    // 这一项要解释的取舍比其它几项多，宁可空一格也不要挤。
    auto *rdpResolutionHint = new QLabel(
        tr("本机开了 HiDPI 缩放时（比如 200%）选“跟随本机”，远程文字才是正常大小；"
           "选“物理分辨率”则 1:1 更清晰但字偏小。初始和窗口缩放/全屏都跟随 RDP 显示区域尺寸；"
           "Win8.1+ 可动态改分辨率，Win7 不支持 DPI 缩放和动态分辨率，会自动重连换尺寸。"
           "下次连接生效。"),
        this);
    rdpResolutionHint->setObjectName(QStringLiteral("RowHint"));
    rdpResolutionHint->setWordWrap(true);
    rdpGrid->addWidget(rdpResolutionHint, 6, 0, 1, 4);

    rdpSection->addLayout(rdpGrid);
    root->addLayout(rdpSection);

    // ── SPICE ──
    auto *spiceSection = new QVBoxLayout();
    spiceSection->setSpacing(theme::kSpace2());
    spiceSection->addWidget(settingswidgets::makeSectionHeading(this, QStringLiteral("SPICE · spice-client-glib")));
    auto *spiceGrid = makeOptionsGrid(this);
    spiceGrid->addWidget(new QLabel(tr("视频编码"), this), 0, 0);
    // 真实接生效——display channel 连上时调
    // spice_display_channel_change_preferred_video_codec_type()。这是**偏好**：
    // 服务端不支持就继续用它原来那种，见 spiceclient.cpp 那处的注释。
    auto *spiceCodecCombo = makeDropdownField(this, {QStringLiteral("h264"), QStringLiteral("vp8")});
    spiceCodecCombo->setCurrentIndex(
        settings.value(QStringLiteral("remoteDesktop/spiceVideoCodec"), QStringLiteral("h264")).toString()
                == QStringLiteral("vp8")
            ? 1
            : 0);
    connect(spiceCodecCombo, &QComboBox::currentIndexChanged, this, [](int index) {
        QSettings().setValue(QStringLiteral("remoteDesktop/spiceVideoCodec"),
                             index == 1 ? QStringLiteral("vp8") : QStringLiteral("h264"));
    });
    spiceGrid->addWidget(spiceCodecCombo, 0, 1);
    spiceGrid->addWidget(new QLabel(tr("USB 重定向"), this), 0, 2);
    // 真实接生效——"关闭"关掉 session 的 enable-usbredir，"自动"打开设备管理器
    // 的 auto-connect，"询问"是默认(通道开着，等用户在 USB 对话框里点)。
    const QStringList usbKeys{QStringLiteral("ask"), QStringLiteral("auto"), QStringLiteral("off")};
    auto *spiceUsbCombo =
        makeDropdownField(this, {tr("询问"), tr("自动"), tr("关闭")});
    spiceUsbCombo->setCurrentIndex(qMax(0, usbKeys.indexOf(settings.value(
        QStringLiteral("remoteDesktop/spiceUsbPolicy"), QStringLiteral("ask")).toString())));
    connect(spiceUsbCombo, &QComboBox::currentIndexChanged, this, [usbKeys](int index) {
        QSettings().setValue(QStringLiteral("remoteDesktop/spiceUsbPolicy"), usbKeys.value(index));
    });
    spiceGrid->addWidget(spiceUsbCombo, 0, 3);
    // SPICE 小节原来还有一个"剪贴板"整体开关。去掉了：现在通用那一节的三态
    // 就管着 SPICE，同一件事留两个控件、改一个另一个不动，用户没法知道哪个
    // 说了算。老的 remoteDesktop/spiceClipboardEnabled 键还在被读——作为没设
    // 过新键时的兜底，见 clipboardpolicy.h。
    // 真实接生效——SpiceView::resizeEvent()/SpiceSession 里 agent 就绪补发
    // 那处的分辨率跟随，本来就在工作，之前没有开关(恒开)。
    auto *spiceResolutionSwitch = new SettingsSwitch(this);
    spiceResolutionSwitch->setChecked(
        settings.value(QStringLiteral("remoteDesktop/spiceDynamicResolution"), true).toBool());
    connect(spiceResolutionSwitch, &SettingsSwitch::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("remoteDesktop/spiceDynamicResolution"), checked);
    });
    spiceGrid->addWidget(new QLabel(tr("动态分辨率（agent）"), this), 1, 0);
    spiceGrid->addWidget(spiceResolutionSwitch, 1, 1);
    spiceSection->addLayout(spiceGrid);
    root->addLayout(spiceSection);

    // ── VNC ──
    auto *vncSection = new QVBoxLayout();
    vncSection->setSpacing(theme::kSpace2());
    vncSection->addWidget(settingswidgets::makeSectionHeading(this, QStringLiteral("VNC")));
    auto *vncGrid = makeOptionsGrid(this);
    vncGrid->addWidget(new QLabel(tr("压缩"), this), 0, 0);
    // 真实接生效——vncworker.cpp 里 appData.encodingsString/compressLevel/
    // qualityLevel，握手时就要发出去，见那边的注释。
    auto *vncCompressionCombo = makeDropdownField(this, {QStringLiteral("Tight · 6"), QStringLiteral("ZRLE")});
    vncCompressionCombo->setCurrentIndex(
        settings.value(QStringLiteral("remoteDesktop/vncEncoding"), QStringLiteral("tight")).toString()
                == QStringLiteral("zrle")
            ? 1
            : 0);
    connect(vncCompressionCombo, &QComboBox::currentIndexChanged, this, [](int index) {
        QSettings().setValue(QStringLiteral("remoteDesktop/vncEncoding"),
                             index == 1 ? QStringLiteral("zrle") : QStringLiteral("tight"));
    });
    vncGrid->addWidget(vncCompressionCombo, 0, 1);
    // 真实接生效——vncworker.cpp 的 applyInputEvents() 直接不发出向输入。
    auto *vncViewOnlyCheck = new QCheckBox(tr("仅查看模式"), this);
    vncViewOnlyCheck->setChecked(settings.value(QStringLiteral("remoteDesktop/vncViewOnly"), false).toBool());
    connect(vncViewOnlyCheck, &QCheckBox::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("remoteDesktop/vncViewOnly"), checked);
    });
    vncGrid->addWidget(vncViewOnlyCheck, 0, 2, 1, 2);
    vncSection->addLayout(vncGrid);
    root->addLayout(vncSection);

    root->addStretch(1);
}
