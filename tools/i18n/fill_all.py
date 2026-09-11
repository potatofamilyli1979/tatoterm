#!/usr/bin/env python3
"""把 translations/tatoterm_{en,zh_TW}.ts 的译文按词典 + opencc 生成/补齐。

译文来源有两个：
  * tools/i18n/dicts/*.py 里的 EN / TW 字典（人工维护，按批次一个文件）；
  * 繁体其余条目由 opencc s2twp 从简体源文生成（opencc 只做简繁字形转换，
    地区用词由字典里的 TW 覆盖）。

**默认只填"还没翻译"的条目**（type="unfinished" 或空译文）——在 .ts 里手工
校对过的译文不会被覆盖。要整份重建（换 opencc 版本、修译文生成逻辑时才需要）
加 --force，注意那会冲掉所有人工改动。

用法：
    python3 tools/i18n/fill_all.py            # 只补未翻译的
    python3 tools/i18n/fill_all.py --force    # 全部重写
"""
import ast
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

TS_FILES = (("translations/tatoterm_en.ts", True),
            ("translations/tatoterm_zh_TW.ts", False))
DICTS_DIR = Path(__file__).resolve().parent / "dicts"


def load_dicts():
    """把 dicts/ 下所有 .py 里的 EN / TW 字典合并成一个。

    用 ast 只取字典字面量、**不执行**这些文件——它们以前是"能被当脚本跑"的，
    import 进来会连带重写 .ts 并刷一屏无关输出（踩过一次）。

    词典里的多行/制表文案写成转义（`\\n`、`\\t`）更好读，而 lupdate 在 .ts 里
    写的是真实字符，所以这里统一还原一次再拿去比对和写回。

    同一个源文在不同上下文需要不同译文时，键写成 `("Context", "源文")`
    （例如消息中心的按钮「接受」= Accept，审计日志的结果值「接受」= Accepted）；
    查词时先找带上下文的键，再退回只看源文的键。
    """
    en, tw = {}, {}
    for path in sorted(DICTS_DIR.glob("*.py")):
        tree = ast.parse(path.read_text(encoding="utf-8"))
        for node in tree.body:
            if not (isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name)):
                continue
            target = node.targets[0].id
            if target == "EN":
                en.update({_key(k): _unescape(v) for k, v in ast.literal_eval(node.value).items()})
            elif target == "TW":
                tw.update({_key(k): _unescape(v) for k, v in ast.literal_eval(node.value).items()})
    return en, tw


def lookup(table, context, source):
    """先查 (上下文, 源文)，再退回源文。"""
    if (context, source) in table:
        return table[(context, source)]
    return table.get(source)


def _key(key):
    if isinstance(key, tuple):
        return (key[0], _unescape(key[1]))
    return _unescape(key)


def _unescape(text):
    """把词典里写的 `\\n` / `\\t` 还原成真实字符。

    别反着做（别把真实换行转成转义再写进 .ts）：lupdate 生成的就是真实字符，
    .ts 里两种形式 Qt 都认，但混着写会让"生成结果和 lupdate 的产物能不能
    对齐"这件事变得没法验证。
    """
    return text.replace("\\n", "\n").replace("\\t", "\t")


def opencc_one(text):
    """单条转换。

    **必须逐条**：早先是把源文按行喂给 opencc 再按行 zip 回来，而 .ts 里的多行
    文案（含真实换行）会把输出撑成多行，导致后面的条目整体错位（实测"下划线"
    被填成了"回滾行數"）。这里先把真实换行转义成 \\n、转完再还原。
    """
    escaped = text.replace("\n", "\\n")
    proc = subprocess.run(["opencc", "-c", "s2twp.json"], input=escaped.encode(),
                          capture_output=True)
    if proc.returncode != 0:
        proc = subprocess.run(["opencc", "-c", "s2twp"], input=escaped.encode(),
                              capture_output=True)
    out = proc.stdout.decode().rstrip("\n").replace("\\n", "\n")
    # opencc 偶尔在中文字之间插一个空格（"這 一款"），收拾掉
    return re.sub(r"(?<=[\u4e00-\u9fff])\s+(?=[\u4e00-\u9fff])", "", out)


def needs_fill(message):
    translation = message.find("translation")
    if (translation.get("type") or "") == "unfinished":
        return True
    return not (translation.text or "").strip()


def main():
    force = "--force" in sys.argv
    en, tw = load_dicts()
    print(f"词典：EN {len(en)} 条，繁体人工覆盖 {len(tw)} 条；"
          f"模式：{'整份重建' if force else '只补未翻译'}")

    missing = []
    for path, is_english in TS_FILES:
        tree = ET.parse(path)
        root = tree.getroot()
        filled = 0
        for context in root.findall("context"):
            # .ts 里上下文名是子元素 <name>，不是属性——写成 context.get("name")
            # 会永远拿到 None，带上下文的词条就全部退化成只看源文了。
            ctx_name = context.findtext("name")
            for message in context.findall("message"):
                if not force and not needs_fill(message):
                    continue
                source = message.findtext("source")
                translation = message.find("translation")
                if is_english:
                    english = lookup(en, ctx_name, source)
                    if english is None:
                        missing.append((ctx_name, source))
                        continue
                    translation.text = english
                else:
                    translation.text = lookup(tw, ctx_name, source) or opencc_one(source)
                translation.attrib.pop("type", None)
                filled += 1
        tree.write(path, encoding="utf-8", xml_declaration=True)
        print(f"{path}: 处理 {filled} 条")

    if missing:
        print(f"词典里缺 {len(missing)} 条英文（这几条先留着源文/原样）：")
        for ctx_name, source in missing:
            print(f"    [{ctx_name}] {source!r}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
