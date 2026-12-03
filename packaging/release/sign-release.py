#!/usr/bin/env python3
"""TatoTerm 升级包签名工具（Ed25519）。

**私钥只在发布者本地，永远不要上传到服务器、不要提交进仓库。** 服务器和客户端
都只持有公钥：服务器在上传时校验，客户端在下载后、安装前再校验一次。

用法：
  # 第一次：生成密钥对。私钥写到本地（权限 600），公钥打印出来——
  # 公钥要配到服务器的 RELEASE_SIGNING_PUBLIC_KEY，并内置进客户端。
  sign-release.py genkey

  # 每次发布：给安装包签名。输出一行 base64 签名（同时写进 <文件>.sig），
  # 在 Django admin 上传安装包时粘贴到"签名"那一栏。
  sign-release.py sign --version 0.2.0 packaging/linux/dist/TatoTerm-0.2.0-x86_64.AppImage
  sign-release.py sign --version 0.7.0 packaging/windows/dist/TatoTerm-0.7.0-windows-x64-setup.exe
  # 平台按格式推断（exe → windows-x86_64；dmg 按文件名里的 arm64/x86_64 判断；
  # 其余 → linux-x86_64），也可以用 --platform 指定。
  # Windows 安装器要先做完 Authenticode 代码签名（signtool）再跑这一步：代码签名会改写文件
  # 内容，先签这里的话 sha256 就对不上了。

  # 自查：用公钥验一遍
  sign-release.py verify --pubkey <公钥> --version 0.2.0 <文件>

依赖：pip install cryptography
"""

import argparse
import base64
import hashlib
import os
import sys
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey

MANIFEST_MAGIC = "tatoterm-release-v1"
DEFAULT_KEY = Path.home() / ".config" / "tatoterm-release" / "signing.key"


def manifest(version, platform, package_format, sha256_hex):
    """被签名的那段内容。**必须跟 server/releases/signing.py 的 manifest() 以及
    客户端的更新校验代码逐字节一致**，server/releases/tests.py 里有测试守着。"""
    return f"{MANIFEST_MAGIC}\n{version}\n{platform}\n{package_format}\n{sha256_hex.lower()}\n".encode("utf-8")


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def guess_format(path):
    name = path.name.lower()
    if name.endswith(".appimage"):
        return "appimage"
    if name.endswith(".deb"):
        return "deb"
    if name.endswith(".exe"):
        return "exe"
    if name.endswith(".dmg"):
        return "dmg"
    sys.exit(f"认不出安装包格式：{path.name}（用 --format 指定 appimage、deb、exe 或 dmg）")


def platform_for(package_format, path):
    """没给 --platform 时按格式推断：exe 只有 Windows 版，其余是 Linux；dmg 看
    文件名里的架构（产物名固定带 macos-x86_64 / macos-arm64）。"""
    if package_format == "exe":
        return "windows-x86_64"
    if package_format == "dmg":
        name = path.name.lower()
        if "arm64" in name:
            return "macos-arm64"
        return "macos-x86_64"
    return "linux-x86_64"


def public_b64(private_key):
    raw = private_key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    return base64.b64encode(raw).decode()


def load_private(path):
    try:
        raw = base64.b64decode(Path(path).read_text().strip(), validate=True)
        return Ed25519PrivateKey.from_private_bytes(raw)
    except FileNotFoundError:
        sys.exit(f"找不到私钥：{path}（先运行 genkey）")
    except ValueError:
        sys.exit(f"私钥文件格式不对：{path}")


def cmd_genkey(args):
    path = Path(args.key)
    if path.exists() and not args.force:
        sys.exit(f"私钥已经存在：{path}\n覆盖会让所有已发布的签名、以及内置了旧公钥的客户端全部失效。确定要换请加 --force。")
    path.parent.mkdir(parents=True, exist_ok=True)
    os.chmod(path.parent, 0o700)
    key = Ed25519PrivateKey.generate()
    raw = key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw, serialization.NoEncryption())
    # 先以 600 权限创建再写，不留"写完再 chmod"之间那一小段别人可读的窗口
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(base64.b64encode(raw).decode() + "\n")
    print(f"私钥已写入：{path}（权限 600，妥善备份，不要上传）")
    print(f"公钥：{public_b64(key)}")


def cmd_pubkey(args):
    print(public_b64(load_private(args.key)))


def cmd_sign(args):
    path = Path(args.file)
    fmt = args.format or guess_format(path)
    sha = sha256_file(path)
    platform = args.platform or platform_for(fmt, path)
    signature = base64.b64encode(load_private(args.key).sign(manifest(args.version, platform, fmt, sha))).decode()
    Path(str(path) + ".sig").write_text(signature + "\n")
    print(signature)
    print(f"# 版本 {args.version} · {platform} · {fmt} · sha256 {sha}", file=sys.stderr)
    print(f"# 签名同时写进了 {path}.sig", file=sys.stderr)


def cmd_verify(args):
    path = Path(args.file)
    fmt = args.format or guess_format(path)
    signature = args.signature or Path(str(path) + ".sig").read_text().strip()
    message = manifest(args.version, args.platform or platform_for(fmt, path), fmt, sha256_file(path))
    try:
        key = Ed25519PublicKey.from_public_bytes(base64.b64decode(args.pubkey, validate=True))
        key.verify(base64.b64decode(signature, validate=True), message)
    except (InvalidSignature, ValueError):
        sys.exit("校验失败")
    print("校验通过")


def main():
    parser = argparse.ArgumentParser(description="TatoTerm 升级包签名工具")
    parser.add_argument("--key", default=str(DEFAULT_KEY), help=f"私钥路径（默认 {DEFAULT_KEY}）")
    sub = parser.add_subparsers(dest="command", required=True)

    g = sub.add_parser("genkey", help="生成密钥对")
    g.add_argument("--force", action="store_true")
    g.set_defaults(func=cmd_genkey)

    p = sub.add_parser("pubkey", help="从私钥打印公钥")
    p.set_defaults(func=cmd_pubkey)

    for name, func in (("sign", cmd_sign), ("verify", cmd_verify)):
        s = sub.add_parser(name)
        s.add_argument("file")
        s.add_argument("--version", required=True, help="版本号，必须跟 admin 里建的发布一致")
        s.add_argument("--platform", help="默认按格式推断：exe → windows-x86_64，dmg 按文件名架构，其余 → linux-x86_64")
        s.add_argument("--format", choices=["appimage", "deb", "exe", "dmg"], help="默认按扩展名推断")
        if name == "verify":
            s.add_argument("--pubkey", required=True)
            s.add_argument("--signature", help="默认读同名 .sig 文件")
        s.set_defaults(func=func)

    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
