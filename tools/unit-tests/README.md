# 单元测试（纯函数，不需要服务端、不需要真机）

目前只有一个：`rdp_desktop_size.cpp`。

## `rdp_desktop_size.cpp` —— RDP 请求的桌面尺寸

`src/rdp/rdpdesktopsize.{h,cpp}` 决定"向服务端请求多大的桌面"，而这一项决定的
正是**远程桌面的文字看起来多大**。它是从 Rdpsession 里抽出来的纯函数，就是为了
能被这样直接测——因为"要不要乘 devicePixelRatio"这一步很容易搞反，搞反了不报错、
不崩，只在 HiDPI 笔记本上表现为"远程文字只有一半大"（用户实测反馈过：Win7 目标 +
本机 200% 缩放，分辨率太高、字看不清）。

```bash
tools/build_against_app.sh tools/unit-tests/rdp_desktop_size.cpp /tmp/rdp_desktop_size
/tmp/rdp_desktop_size
```

覆盖：1x 屏上两档一致、2x 屏上"跟随本机"不乘缩放比而"物理分辨率"乘、1.5x 要
四舍五入（截断会少一像素）、固定尺寸与屏幕无关、坏值（0x0 / 99999x99999 / 缺高度）
一律兜底 1280x800 而不是把坏数字发给服务端、拿不到屏幕不崩、取值不认识时退回
"文字大小正确"那一档。

## 用哪个脚本编

`tools/build_against_app.sh`（**通用**，不是 assist 专属）：它复用
`build/CMakeFiles/tatoterm.dir/` 里 CMake 生成的编译/链接参数，只把 `main.cpp.o`
换成测试自己的 main——链接的是同一份目标代码，不存在"测试里编的是另一份源码"
这种假通过。前提是先跑过一次 `cmake --build build`。

需要真服务端的两套端到端测试在 `tools/assist-tests/`，跑法见那边的 README。
