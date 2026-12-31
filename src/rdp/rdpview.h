#pragma once

#include "remotedisplay/remotedisplayview.h"

class RdpClient;

// RemoteDisplayView 的 RDP 实现——画面/光标形状/坐标换算/滚轮累积/显式抓取
// 这些通用逻辑都在基类里，这里只处理 RDP 协议专属的部分：PC/AT Set-1 扫描码
// 键盘转发(跟 SpiceView 同一套 nativeScanCode()-8 技巧，因为 SPICE 和 RDP
// 巧合地要的是同一种扫描码——见 keyPressEvent() 的注释)、RDP 自己的
// PTR_FLAGS_* 按钮/滚轮位定义。光标形状渲染(RDP 的 Pointer_New/Pointer_Set
// 回调体系)暂时没接，本地会显示系统默认指针——不在 Phase 4 路线图范围内，
// 留作后续打磨项。
class RdpView : public RemoteDisplayView
{
    Q_OBJECT

public:
    explicit RdpView(RdpClient *client, QWidget *parent = nullptr);

signals:
    void viewportResized(QSize size);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void sendPointerPosition(int vmX, int vmY, int buttonMask) override;
    void sendButtonPress(PointerButton button, int buttonMask) override;
    void sendButtonRelease(PointerButton button, int buttonMask) override;
    void sendWheelClick(bool up, int buttonMask) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    // Ctrl+Alt+End(交互规格固定组合)——RDP 主机上标准的 Ctrl+Alt+Del
    // 组合键序列。
    void sendCtrlAltDelete() override;

private:
    RdpClient *m_client = nullptr;
    // Shift+Tab 被 Qt 归一成 Key_Backtab 后，修饰键要我们自己补发（见 .cpp 里那段）——
    // 这个标记用来保证松开时补发的顺序对得上。
    bool m_backtabSynthesized = false;
};
