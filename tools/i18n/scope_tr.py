#!/usr/bin/env python3
"""把某个文件里的 tr("…") 换成 QCoreApplication::translate("<Context>", "…")。

专门用于"没有 QObject 上下文"的地方（匿名命名空间里的自由函数、静态动作表等）——
这些位置用不了 tr()，但又要跟同类界面共用同一个翻译 context。

用法：python3 scope_tr.py <文件> <Context>
"""
import re
import sys

path, context = sys.argv[1], sys.argv[2]
src = open(path, encoding='utf-8').read()
new, count = re.subn(r'\btr\(', 'QCoreApplication::translate("%s", ' % context, src)
open(path, 'w', encoding='utf-8').write(new)
print(f"{path}: 替换 {count} 处 tr() -> context \"{context}\"")
