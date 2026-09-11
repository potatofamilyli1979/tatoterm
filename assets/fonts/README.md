# 随包分发的字体

`BarlowCondensed-{Regular,Medium,SemiBold,Bold}.ttf` —— 设计稿指定的界面字体。

**为什么随包带**：Barlow Condensed 基本不会预装，靠 `headingFont()` 的候选族
兜底（Barlow → Arial Narrow → sans-serif）在多数机器上都会落到一个完全不同
观感的字体上，设计稿的字重/字宽关系就没了。启动时用
`QFontDatabase::addApplicationFont()` 注册，不依赖系统是否安装。

只带四个字重（Regular/Medium/SemiBold/Bold），够 UI 用；斜体和其余字重不带，
省体积。

**许可**：SIL Open Font License 1.1，允许随软件分发，全文见同目录 `OFL.txt`
（不要删）。

**中文不在这里**：中文字体动辄十几 MB，且授权各不相同，不随包分发。中文族由
用户在"设置 · 外观 · 中文字体"里选本机已装的，拼在 Barlow Condensed 后面做
按字符回退——拉丁字符走 Barlow Condensed，中文走用户选的那款。
