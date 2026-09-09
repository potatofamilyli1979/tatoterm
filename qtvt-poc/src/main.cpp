#include <QApplication>

#include "termwidget.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    auto *term = new TermWidget();
    term->setWindowTitle(QStringLiteral("qtvt-poc"));
    term->resize(800, 500);
    term->show();

    // show() 之后再 start()——resizeEvent 已经先跑过一遍，widget 的真实像素
    // 尺寸已经确定，recalcGrid() 算出来的 cols/rows 才是准的。
    if (!term->start(QStringLiteral("/bin/bash")))
        return 1;

    return app.exec();
}
