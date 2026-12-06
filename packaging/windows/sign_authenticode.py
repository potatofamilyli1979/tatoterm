#!/usr/bin/env python3
"""Windows Authenticode 签名辅助（P2-5）。

只负责构造/执行 signtool 命令，证书本身由 CA 签发并放在 Windows 证书存储
或 PFX 里。跨平台可运行（Linux 上用 --dry-run 检查命令），真正签名要在
Windows 上装 Windows SDK 的 signtool.exe。

用法：
  # 证书在 CurrentUser\\My（按 SHA1 指纹选）
  python sign_authenticode.py --signtool signtool.exe --sha1 <thumbprint> \\
      --timestamp http://timestamp.digicert.com tatoterm.exe setup.exe

  # PFX + 密码（密码从环境变量读，避免进命令行历史）
  TATOTERM_PFX_PASSWORD=... python sign_authenticode.py --signtool signtool.exe \\
      --pfx cert.pfx --password-env TATOTERM_PFX_PASSWORD setup.exe

  # 只打印命令，不执行
  python sign_authenticode.py --dry-run --sha1 deadbeef setup.exe
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from typing import Iterable, Optional

DEFAULT_TIMESTAMP = "http://timestamp.digicert.com"


def build_sign_command(
    signtool: str,
    files: Iterable[str],
    *,
    thumbprint: Optional[str] = None,
    pfx: Optional[str] = None,
    password: Optional[str] = None,
    timestamp_url: str = DEFAULT_TIMESTAMP,
    digest: str = "SHA256",
    description: Optional[str] = None,
) -> list[str]:
    """构造 signtool sign 命令。password 只放在返回列表里，调用方打印前要脱敏。"""
    file_list = list(files)
    if not file_list:
        raise ValueError("至少给一个待签名文件")
    if not thumbprint and not pfx:
        raise ValueError("必须给 --sha1 或 --pfx 之一")

    command = [signtool, "sign", "/fd", digest]
    if thumbprint:
        command += ["/sha1", thumbprint]
    else:
        command += ["/f", pfx]
        if password:
            command += ["/p", password]
    command += ["/tr", timestamp_url, "/td", digest]
    if description:
        command += ["/d", description]
    command += file_list
    return command


def build_verify_command(signtool: str, files: Iterable[str]) -> list[str]:
    file_list = list(files)
    if not file_list:
        raise ValueError("至少给一个待验证文件")
    return [signtool, "verify", "/pa", "/all"] + file_list


def redact(command: Iterable[str]) -> str:
    """打印用：把 /p 后面的密码替换成 ***。"""
    result: list[str] = []
    redact_next = False
    for part in command:
        if redact_next:
            result.append("***")
            redact_next = False
            continue
        result.append(part)
        if part == "/p":
            redact_next = True
    return " ".join(result)


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Windows Authenticode 签名辅助")
    parser.add_argument("--signtool", default="signtool.exe", help="signtool.exe 路径")
    identity = parser.add_mutually_exclusive_group(required=True)
    identity.add_argument("--sha1", help="证书 SHA1 指纹（证书存储）")
    identity.add_argument("--pfx", help="PFX 文件路径")
    parser.add_argument("--password-env", help="从该环境变量读 PFX 密码")
    parser.add_argument("--timestamp", default=DEFAULT_TIMESTAMP, help="RFC 3161 时间戳地址")
    parser.add_argument("--digest", default="SHA256", help="文件摘要算法，默认 SHA256")
    parser.add_argument("--description", help="写入签名描述")
    parser.add_argument("--dry-run", action="store_true", help="只打印命令，不执行")
    parser.add_argument("--skip-verify", action="store_true", help="签名后不跑 signtool verify")
    parser.add_argument("files", nargs="+", help="待签名文件")
    args = parser.parse_args(argv)

    password = None
    if args.pfx and args.password_env:
        password = os.environ.get(args.password_env)
        if password is None:
            parser.error(f"环境变量 {args.password_env} 未设置")

    try:
        command = build_sign_command(
            args.signtool,
            args.files,
            thumbprint=args.sha1,
            pfx=args.pfx,
            password=password,
            timestamp_url=args.timestamp,
            digest=args.digest,
            description=args.description,
        )
    except ValueError as error:
        parser.error(str(error))

    print(redact(command))
    if args.dry_run:
        return 0

    resolved = shutil.which(args.signtool) or args.signtool
    try:
        subprocess.run([resolved] + command[1:], check=True)
        if not args.skip_verify:
            subprocess.run(build_verify_command(resolved, args.files), check=True)
    except FileNotFoundError:
        print("找不到 signtool；请在 Windows SDK 环境里运行，或先用 --dry-run。", file=sys.stderr)
        return 2
    except subprocess.CalledProcessError as error:
        return error.returncode or 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
