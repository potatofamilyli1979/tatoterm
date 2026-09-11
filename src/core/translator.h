#pragma once

#include <QString>
#include <QVector>

class QApplication;

// 界面语言（i18n）。**源码里的字符串本身就是简体中文**——`tr()` 的源文是中文，
// 所以 zh_CN 不需要翻译文件（什么都不装就是这个样子），另外两种语言各一份 .qm：
//   translations/tatoterm_zh_TW.ts、translations/tatoterm_en.ts
// 由 CMake 的 qt_add_translations() 编译成 .qm 并打进资源 `:/i18n/`，运行时用
// QTranslator 装载（见 install()）。*.ts 是**要提交进仓库**的（译文在里面）；
// *.qm 是构建产物，不提交。
//
// 切换语言跟"缩放/界面字体"一样是**改动后需重启应用**：全局 QSS、绝大多数界面
// 元素都是启动期一次性构造出来的，热切换要逐个接 changeEvent/retranslate，代价
// 远大于收益（设置页那一行旁边配了"立即重启应用"按钮）。
namespace translator
{

// 一个可选项。取值存进 QSettings 的 `app/language`（跟设置页"通用"分页其它
// 开关同一个前缀——**不能**用 "general/"，那个组名会踩 QSettings 的历史遗留
// 怪癖，见 translator.cpp 里的说明）。
struct Language
{
    QString code;       // "system" / "zh_CN" / "zh_TW" / "en"
    QString nativeName; // 下拉框里的显示名——**用该语言自己的说法**（简体中文/
                        // 繁體中文/English），这样界面是英文时用户也能找到自己的
                        // 语言；只有"跟随系统"这一项跟着当前界面语言走。
};

QVector<Language> availableLanguages();

QString languageCode();                        // 当前设置值，默认 "system"
void setLanguageCode(const QString &code);

// 把设置值（可能是 "system"）解析成实际语言代码，**永不返回 "system"**：
// 系统是中文就 zh_CN/zh_TW，其它一律落 en（我们只有这三种）。
QString resolvedLanguageCode();

// 创建 QApplication **之后**、构造任何界面之前调用一次（main.cpp）。
// 装的不只是我们自己的 .qm，还有 Qt 自带的 qtbase_*.qm——标准对话框的
// Yes/No、QFileDialog 里的按钮文字都在那里面，不装的话界面翻译一半英文一半
// 中文。同时把 QLocale 的默认值跟着语言走，日期/数字/文件大小格式才不会
// 出现"界面英文、日期还是本地格式"。
void install(QApplication &app);

} // namespace translator
