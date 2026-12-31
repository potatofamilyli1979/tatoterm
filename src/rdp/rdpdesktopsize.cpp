#include "rdp/rdpdesktopsize.h"

#include <QtGlobal>

namespace rdpdesktopsize
{
namespace
{
// 拿不到主屏、或者设置值坏掉时的兜底尺寸。跟协议默认值（rdpworker.cpp 里
// desktopWidth <= 0 时的 1280x800）保持一致，不要出现两套"默认"。
constexpr int kFallbackWidth = 1280;
constexpr int kFallbackHeight = 800;

// RDP 服务端能接受的尺寸范围。宽高必须是 200..8192 之间的整数（协议里
// 是 uint16，理论能到 65535，但服务端普遍拒绝过小/过大的值）。用户手填的
// 固定尺寸落在这个范围外就退回兜底值，而不是把坏数字发过去让握手失败。
constexpr int kMinSide = 200;
constexpr int kMaxSide = 8192;

bool parseFixedSize(const QString &mode, QSize *out)
{
    const int separator = mode.indexOf(QLatin1Char('x'), 0, Qt::CaseInsensitive);
    if (separator <= 0)
        return false;
    bool okWidth = false;
    bool okHeight = false;
    const int width = mode.left(separator).trimmed().toInt(&okWidth);
    const int height = mode.mid(separator + 1).trimmed().toInt(&okHeight);
    if (!okWidth || !okHeight)
        return false;
    if (width < kMinSide || height < kMinSide || width > kMaxSide || height > kMaxSide)
        return false;
    *out = QSize(width, height);
    return true;
}
} // namespace

QStringList fixedSizeOptions()
{
    // 挑这三个的理由：1280x800 是老笔记本/虚拟机常见分辨率，1600x900 在
    // 2 倍缩放的屏上正好是"内容量接近 1080p、文字大小翻倍"，1920x1080 给
    // 想要多一点内容的 HiDPI 用户。别的值用户可以自己改 QSettings，不为了
    // 这个再做一个自定义输入框。
    return {QStringLiteral("1280x800"), QStringLiteral("1600x900"), QStringLiteral("1920x1080")};
}

QSize requestedSize(const QString &mode, const QSize &screenLogical, qreal devicePixelRatio)
{
    const QSize fallback(kFallbackWidth, kFallbackHeight);
    const QSize logical = (screenLogical.isValid() && !screenLogical.isEmpty()) ? screenLogical : fallback;

    if (mode.compare(QLatin1String(kModeFollowPhysical), Qt::CaseInsensitive) == 0) {
        const qreal ratio = devicePixelRatio > 0.0 ? devicePixelRatio : 1.0;
        // qRound 而不是截断：1.5 倍缩放（不少 Wayland 环境是 150%）下
        // 1280*1.5=1920 应当是 1920，截断会因为浮点误差变成 1919。
        return QSize(qRound(logical.width() * ratio), qRound(logical.height() * ratio));
    }

    QSize fixed;
    if (parseFixedSize(mode, &fixed))
        return fixed;

    // kModeFollowLogical 与"取值不认识"都走这里：**默认宁可文字大小正确**，
    // 而不是清晰。想清晰是一次显式选择（physical）。
    return logical;
}

DynamicRequest dynamicRequest(const QString &mode, const QSize &viewLogical,
                              qreal devicePixelRatio, bool displayControlAvailable)
{
    DynamicRequest request;
    if (!viewLogical.isValid() || viewLogical.isEmpty())
        return request;

    const bool physicalMode =
        mode.compare(QLatin1String(kModeFollowPhysical), Qt::CaseInsensitive) == 0;
    QSize fixed;
    if (!physicalMode && parseFixedSize(mode, &fixed))
        return request; // 固定尺寸：尊重静态选择，不跟随窗口

    const qreal ratio = devicePixelRatio > 0.0 ? devicePixelRatio : 1.0;
    const QSize physical(qRound(viewLogical.width() * ratio),
                         qRound(viewLogical.height() * ratio));

    request.valid = true;
    if (physicalMode) {
        request.size = physical;
        request.scaleFactor = 100;
        request.needsReconnect = !displayControlAvailable;
        return request;
    }

    // logical（以及不认识的值，见 requestedSize()；固定尺寸已在上面返回）
    if (displayControlAvailable) {
        // Win8.1+：按物理像素渲染 + 把本机 DPI 缩放告诉服务端，清晰度和字号兼顾。
        request.size = physical;
        request.scaleFactor = qRound(ratio * 100.0);
    } else {
        // Win7 等不支持 Display Control：只能按逻辑像素请求，由本机放大。
        request.size = viewLogical;
        request.scaleFactor = 100;
        request.needsReconnect = true;
    }
    return request;
}

} // namespace rdpdesktopsize
