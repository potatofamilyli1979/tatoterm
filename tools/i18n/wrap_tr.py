#!/usr/bin/env python3
"""把 .cpp/.h 里"用户可见的中文字符串字面量"包成 tr()（i18n 批量转换用）。

只做机械包装，判断规则保守——宁可漏（留给人工复查 leftovers 列表），不误伤：
  * 只动含 CJK 的字面量，且跳过注释/字符字面量里的内容；
  * 含 ASCII 的 : / ; # { } \\ < > | = 或 \\n \\t 的跳过（路径、QSS、正则、键值、
    格式串；这个项目里用户可见的中文串用的是全角标点）；
  * 所在行含日志宏 / QSettings / setObjectName / setProperty / setStyleSheet /
    QRegularExpression / value( / setValue( / itemData( / findData( / setData( 的跳过；
  * 已经在 tr()/translate() 里的跳过；
  * 相邻字面量（`"a" "b"`，含 `QStringLiteral(\n "a"\n "b")`）当成**一条**整体
    包成 `tr("a" "b")`——只包其中一段会产出非法 C++。

用法：
    python3 wrap_tr.py --dry-run <文件...>     # 只列出打算改哪些
    python3 wrap_tr.py --apply   <文件...>     # 真正改写，并列出被跳过的候选
"""
import re
import sys

CJK = re.compile('[\u3400-\u4dbf\u4e00-\u9fff\uf900-\ufaff]')
BAD = re.compile(r'[:/;#{}\\<>|=]|\\n|\\t')
SKIP_LINE = re.compile(r'qDebug|qInfo|qWarning|qCritical|qFatal|qCInfo|qCWarning|qCDebug'
                       r'|QSettings|setObjectName|setProperty|setStyleSheet|setStyleHint'
                       r'|QRegularExpression|\.value\(|setValue\(|itemData\(|findData\(|setData\(')
# 三目分支里的字面量：包完会把 `cond ? char* : QString` 变成两边都 QString，
# 外面又套着 QString::fromUtf8(...) 之类的转换就会编不过。这种一律留给人工
# （列在 skipped 里），宁可漏也不生成坏代码。
TERNARY = re.compile(r'[?:]\s*$')


def scan(src):
    """走一遍源码，返回 (edits, skipped)。
    edits   = [(start, end, new_text, lineno, inner)]  待替换
    skipped = [(lineno, inner)]                        含 CJK 但按规则没动的（注释除外）
    """
    edits, skipped = [], []
    i, n = 0, len(src)
    state = 'code'
    lit_start = -1
    while i < n:
        c = src[i]
        nxt = src[i + 1] if i + 1 < n else ''
        if state == 'code':
            if c == '/' and nxt == '/':
                state = 'line'
                i += 2
                continue
            if c == '/' and nxt == '*':
                state = 'block'
                i += 2
                continue
            if c == '"':
                state = 'string'
                lit_start = i
                i += 1
                continue
            if c == "'":
                state = 'char'
                i += 1
                continue
            i += 1
            continue
        if state == 'line':
            if c == '\n':
                state = 'code'
            i += 1
            continue
        if state == 'block':
            if c == '*' and nxt == '/':
                state = 'code'
                i += 2
                continue
            i += 1
            continue
        if state == 'char':
            if c == '\\':
                i += 2
                continue
            if c == "'":
                state = 'code'
            i += 1
            continue
        # state == 'string'
        if c == '\\':
            i += 2
            continue
        if c == '"':
            text = src[lit_start:i + 1]
            fragments = [text[1:-1]]
            lineno = src.count('\n', 0, lit_start) + 1
            line_start = src.rfind('\n', 0, lit_start) + 1
            line_end = src.find('\n', lit_start)
            line = src[line_start:line_end if line_end >= 0 else n]
            # `QStringLiteral(\n    "…")` 这种换行写法很常见，所以判定前缀时先去掉
            # 尾部的空白，否则会漏掉外层的 QStringLiteral( 而包成
            # QStringLiteral(tr("…"))（编不过）。偏移量要把去掉的空白长度补回来，
            # 不然会从前缀中间开始删（曾把 QStringLiteral( 删成 QStringLitr(）。
            raw_prefix = src[max(0, lit_start - 40):lit_start]
            prefix = raw_prefix.rstrip(' \t\r\n')
            gap = len(raw_prefix) - len(prefix)
            already = re.search(r'(?:tr|translate)\(\s*$', prefix) or re.search(
                r'translate\([^()]*,\s*$', prefix)
            # 相邻字面量由编译器拼成一条，必须**整段**一起包：`QStringLiteral("a" tr("b"))`
            # 和 `tr("a") tr("b")` 都不是合法 C++，只有 `tr("a" "b")` 才是。
            run_end = i + 1
            while True:
                j = run_end
                while j < n and src[j] in ' \t\r\n':
                    j += 1
                if j >= n or src[j] != '"':
                    break
                k = j + 1
                while k < n and src[k] != '"':
                    k += 2 if src[k] == '\\' else 1
                fragments.append(src[j + 1:k])
                run_end = k + 1
            run_text = src[lit_start:run_end]
            inner = ''.join(fragments)
            wrap_start = lit_start
            wrap_end = run_end
            # 这两层包装包完就该去掉：QStringLiteral("…") 和
            # QString::fromUtf8("…") 里面不能再包一个 QString 表达式。
            for wrapper in ('QStringLiteral(', 'QString::fromUtf8('):
                if prefix.endswith(wrapper):
                    wrap_start = lit_start - gap - len(wrapper)
                    # 结尾那个 ')' 也要一起吃掉，否则替换完会多出一个 ')'
                    j = run_end
                    while j < n and src[j] in ' \t':
                        j += 1
                    if j < n and src[j] == ')':
                        wrap_end = j + 1
                    break
            if CJK.search(inner):
                if already:
                    pass  # 已包过
                elif BAD.search(inner) or SKIP_LINE.search(line) or TERNARY.search(prefix):
                    skipped.append((lineno, inner))
                else:
                    edits.append((wrap_start, wrap_end, 'tr(%s)' % run_text, lineno, inner))
            state = 'code'
            i = run_end
            continue
        # 字符串里的普通字符：往前挪一格（少了这一句会死循环）
        i += 1
    return edits, skipped


def apply_edits(src, edits):
    out = src
    for start, end, new_text, _lineno, _inner in sorted(edits, key=lambda e: e[0], reverse=True):
        out = out[:start] + new_text + out[end:]
    return out


def main():
    mode = sys.argv[1]
    for path in sys.argv[2:]:
        src = open(path, encoding='utf-8').read()
        edits, skipped = scan(src)
        print(f"=== {path}: 包 {len(edits)} 处，跳过 {len(skipped)} 处 ===")
        for _s, _e, _t, lineno, inner in edits:
            print(f"  tr  {lineno:5d}  {inner}")
        if mode == '--apply':
            open(path, 'w', encoding='utf-8').write(apply_edits(src, edits))
            for lineno, inner in skipped:
                print(f"  跳过 {lineno:5d}  {inner}")


if __name__ == '__main__':
    main()
